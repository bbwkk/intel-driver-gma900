/*
 * core/bar.c - PCI BAR decoding and validation, see core/bar.h.
 */
#include "bar.h"

#include "format.h"
#include "regs.h"

/* Minimum sizes that still make sense for this hardware. */
#define BAR_MIN_GMADR_SIZE (64u * 1024u * 1024u)

gma900_pci_bar gma900_bar_decode(uint32_t bar_raw, uint32_t bar_raw_next,
                                 uint64_t probed_size)
{
    gma900_pci_bar bar;

    bar.kind = GMA900_BAR_KIND_NONE;
    bar.prefetchable = false;
    bar.is_64bit = false;
    bar.base = 0;
    bar.size = probed_size;

    if ((bar_raw & 0x1u) != 0) {
        bar.kind = GMA900_BAR_KIND_IO;
        bar.base = (uint64_t)(bar_raw & ~0x3u);
        return bar;
    }

    bar.kind = GMA900_BAR_KIND_MEM;
    bar.prefetchable = (bar_raw & (1u << 3)) != 0;
    bar.is_64bit = ((bar_raw >> 1) & 0x3u) == 0x2u;
    bar.base = (uint64_t)(bar_raw & ~0xFu);
    if (bar.is_64bit) {
        bar.base |= ((uint64_t)bar_raw_next) << 32;
    }
    return bar;
}

bool gma900_bar_ranges_overlap(uint64_t a_base, uint64_t a_size,
                               uint64_t b_base, uint64_t b_size)
{
    if (a_size == 0 || b_size == 0) {
        return false;
    }
    return a_base < b_base + b_size && b_base < a_base + a_size;
}

static bool aligned(uint64_t base, uint64_t size)
{
    if (size == 0) {
        size = 4096; /* page granularity fallback */
    }
    /*
     * PCI BAR sizes are always powers of two, so the modulo can be a mask.
     * Avoiding 64 bit division keeps the Windows kernel build free of libgcc
     * helpers (__umoddi3), which the freestanding driver does not link.
     */
    if ((size & (size - 1u)) != 0) {
        return false; /* not a legal BAR size */
    }
    return (base & (size - 1u)) == 0;
}

static void check_window(const gma900_bar_layout *layout, unsigned index,
                         uint32_t err_missing, uint32_t err_kind,
                         uint32_t err_size, uint32_t err_align,
                         uint64_t minimum_size, uint64_t expected_size,
                         uint32_t warn_trimmed, uint32_t warn_larger,
                         gma900_bar_report *report)
{
    const gma900_pci_bar *bar = &layout->bar[index];

    if (bar->kind == GMA900_BAR_KIND_NONE) {
        report->errors |= err_missing;
        return;
    }
    if (bar->kind != GMA900_BAR_KIND_MEM) {
        report->errors |= err_kind;
        return;
    }
    if (bar->size < minimum_size) {
        report->errors |= err_size;
    } else if (expected_size != 0 && bar->size != expected_size) {
        if (bar->size > expected_size && warn_larger != 0) {
            report->warnings |= warn_larger;
        } else if (bar->size >= minimum_size && warn_trimmed != 0) {
            report->warnings |= warn_trimmed;
        }
    }
    if (!aligned(bar->base, bar->size == 0 ? minimum_size : bar->size)) {
        report->errors |= err_align;
    }
}

void gma900_bar_validate(const gma900_bar_layout *layout, bool is_64bit_os,
                         gma900_bar_report *report)
{
    const gma900_pci_bar *mmio;
    const gma900_pci_bar *gmadr;
    const gma900_pci_bar *gtt;
    const gma900_pci_bar *io;

    report->errors = 0;
    report->warnings = 0;

    mmio = &layout->bar[0];
    io = &layout->bar[1];
    gmadr = &layout->bar[2];
    gtt = &layout->bar[3];

    /* BAR0: MMIO register window. */
    check_window(layout, 0, GMA900_BAR_ERR_MMIO_MISSING,
                 GMA900_BAR_ERR_MMIO_KIND, GMA900_BAR_ERR_MMIO_SIZE,
                 GMA900_BAR_ERR_MMIO_ALIGN, GMA900_MMIO_SIZE, GMA900_MMIO_SIZE,
                 0, GMA900_BAR_WARN_MMIO_LARGER, report);

    /* BAR1: I/O ports, only the type is relevant (WDDM uses MMIO only). */
    if (io->kind != GMA900_BAR_KIND_NONE) {
        if (io->kind != GMA900_BAR_KIND_IO) {
            report->errors |= GMA900_BAR_ERR_IO_KIND;
        } else if (io->size != 0 && io->size < GMA900_IO_SIZE) {
            report->errors |= GMA900_BAR_ERR_IO_SIZE;
        }
    }

    /* BAR2: GMADR aperture. */
    check_window(layout, 2, GMA900_BAR_ERR_GMADR_MISSING,
                 GMA900_BAR_ERR_GMADR_KIND, GMA900_BAR_ERR_GMADR_SIZE,
                 GMA900_BAR_ERR_GMADR_ALIGN, BAR_MIN_GMADR_SIZE,
                 GMA900_GMADR_SIZE, GMA900_BAR_WARN_GMADR_TRIMMED, 0, report);

    /* BAR3: GTT. */
    check_window(layout, 3, GMA900_BAR_ERR_GTT_MISSING,
                 GMA900_BAR_ERR_GTT_KIND, GMA900_BAR_ERR_GTT_SIZE,
                 GMA900_BAR_ERR_GTT_ALIGN, GMA900_GTT_SIZE, GMA900_GTT_SIZE,
                 0, 0, report);

    /* The three MMIO/aperture windows must be physically disjoint. */
    if (gma900_bar_ranges_overlap(mmio->base, mmio->size, gmadr->base,
                                  gmadr->size)) {
        report->errors |= GMA900_BAR_ERR_OVERLAP;
    }
    if (gma900_bar_ranges_overlap(mmio->base, mmio->size, gtt->base,
                                  gtt->size)) {
        report->errors |= GMA900_BAR_ERR_OVERLAP;
    }
    if (gma900_bar_ranges_overlap(gmadr->base, gmadr->size, gtt->base,
                                  gtt->size)) {
        report->errors |= GMA900_BAR_ERR_OVERLAP;
    }

    /* A 32 bit Windows cannot map a window that ends above 4 GiB. */
    if (!is_64bit_os) {
        const gma900_pci_bar *windows[3] = {mmio, gmadr, gtt};
        for (unsigned i = 0; i < 3; i++) {
            uint64_t end = windows[i]->base + windows[i]->size;
            if (windows[i]->size != 0 && end > 0x100000000ull) {
                report->errors |= GMA900_BAR_ERR_ABOVE_4G;
            }
        }
    }
}

const char *gma900_bar_bit_name(uint32_t bit)
{
    switch (bit) {
    case GMA900_BAR_ERR_MMIO_MISSING:
        return "BAR0 (MMIO) missing";
    case GMA900_BAR_ERR_MMIO_KIND:
        return "BAR0 (MMIO) is not memory space";
    case GMA900_BAR_ERR_MMIO_SIZE:
        return "BAR0 (MMIO) size is not 512 KiB";
    case GMA900_BAR_ERR_MMIO_ALIGN:
        return "BAR0 (MMIO) base is not aligned to its size";
    case GMA900_BAR_ERR_IO_KIND:
        return "BAR1 is not I/O space";
    case GMA900_BAR_ERR_IO_SIZE:
        return "BAR1 (I/O) is smaller than 8 bytes";
    case GMA900_BAR_ERR_GMADR_MISSING:
        return "BAR2 (GMADR) missing";
    case GMA900_BAR_ERR_GMADR_KIND:
        return "BAR2 (GMADR) is not memory space";
    case GMA900_BAR_ERR_GMADR_SIZE:
        return "BAR2 (GMADR) is smaller than 64 MiB";
    case GMA900_BAR_ERR_GMADR_ALIGN:
        return "BAR2/BAR3 base is not aligned to its size";
    case GMA900_BAR_ERR_GTT_MISSING:
        return "BAR3 (GTT) missing";
    case GMA900_BAR_ERR_GTT_KIND:
        return "BAR3 (GTT) is not memory space";
    case GMA900_BAR_ERR_GTT_SIZE:
        return "BAR3 (GTT) is smaller than 512 KiB";
    case GMA900_BAR_ERR_GTT_ALIGN:
        return "BAR3 (GTT) base is not aligned to its size";
    case GMA900_BAR_ERR_OVERLAP:
        return "MMIO/GMADR/GTT windows overlap";
    case GMA900_BAR_ERR_ABOVE_4G:
        return "window ends above 4 GiB on a 32 bit OS";
    case GMA900_BAR_WARN_GMADR_TRIMMED:
        return "GMADR aperture is not 256 MiB (trimmed by firmware)";
    case GMA900_BAR_WARN_MMIO_LARGER:
        return "BAR0 is larger than the documented 512 KiB";
    default:
        return "unknown status bit";
    }
}

void gma900_bar_describe(const gma900_bar_report *report, char *buffer,
                         uint32_t cap)
{
    size_t used = 0;

    if (buffer == NULL || cap == 0) {
        return;
    }
    buffer[0] = '\0';

    for (unsigned pass = 0; pass < 2; pass++) {
        uint32_t mask = pass == 0 ? report->errors : report->warnings;
        for (uint32_t bit = 1; bit != 0; bit <<= 1) {
            const char *name;
            const char *separator;
            int needed;

            if ((mask & bit) == 0) {
                continue;
            }
            if (used >= cap) {
                break;
            }
            name = gma900_bar_bit_name(bit);
            separator = used == 0 ? "" : "; ";
            needed = gma900_snprintf(buffer + used, cap - used, "%s%s",
                                     separator, name);
            used += (size_t)needed;
        }
    }
    if (report->errors == 0 && report->warnings == 0) {
        gma900_snprintf(buffer, cap, "BAR layout looks sane");
    }
}
