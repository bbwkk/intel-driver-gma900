/*
 * core/bar.h - decoding and validation of the i915GM PCI BAR window layout.
 *
 * Why this exists: the single most common way a hand written GMA 900 driver
 * fails on real hardware is mapping the wrong BAR window (or the right window
 * with the wrong size), which produces either a BSOD inside the kernel or a
 * silent black screen.  The rules below are therefore checked before any
 * register is touched:
 *
 *   BAR0 : MMIO register window, exactly 512 KiB, 4 KiB aligned
 *   BAR1 : legacy I/O ports, 8 bytes, I/O space
 *   BAR2 : GMADR aperture, 256 MiB on 915GM (BIOS may shrink it, >= 64 MiB
 *          is accepted with a warning), must be aligned to its own size
 *   BAR3 : GTT, 256 KiB (915 family; 1 KiB per MiB of aperture)
 *
 * BAR0/BAR2/BAR3 must not overlap each other: a GMADR/GTT overlap means the
 * firmware did not program the apertures, and mapping them would alias the
 * register file, again ending in memory corruption or a BSOD.
 */
#ifndef GMA900_CORE_BAR_H
#define GMA900_CORE_BAR_H

#include <stdbool.h>
#include <stdint.h>

typedef enum gma900_bar_kind {
    GMA900_BAR_KIND_NONE = 0,
    GMA900_BAR_KIND_IO = 1,
    GMA900_BAR_KIND_MEM = 2
} gma900_bar_kind;

typedef struct gma900_pci_bar {
    gma900_bar_kind kind;
    bool prefetchable;
    bool is_64bit;
    uint64_t base; /* as programmed by the firmware */
    uint64_t size; /* probed size, 0 when unknown */
} gma900_pci_bar;

/* One entry per BAR slot of the (single function) device, index = BAR number. */
typedef struct gma900_bar_layout {
    gma900_pci_bar bar[4];
} gma900_bar_layout;

/* Errors block driver start (DxgkDdiStartDevice returns an error). */
enum {
    GMA900_BAR_OK = 0u,
    GMA900_BAR_ERR_MMIO_MISSING = 1u << 0,
    GMA900_BAR_ERR_MMIO_KIND = 1u << 1,
    GMA900_BAR_ERR_MMIO_SIZE = 1u << 2,
    GMA900_BAR_ERR_MMIO_ALIGN = 1u << 3,
    GMA900_BAR_ERR_IO_KIND = 1u << 4,
    GMA900_BAR_ERR_IO_SIZE = 1u << 5,
    GMA900_BAR_ERR_GMADR_MISSING = 1u << 6,
    GMA900_BAR_ERR_GMADR_KIND = 1u << 7,
    GMA900_BAR_ERR_GMADR_SIZE = 1u << 8,
    GMA900_BAR_ERR_GMADR_ALIGN = 1u << 9,
    GMA900_BAR_ERR_GTT_MISSING = 1u << 10,
    GMA900_BAR_ERR_GTT_KIND = 1u << 11,
    GMA900_BAR_ERR_GTT_SIZE = 1u << 12,
    GMA900_BAR_ERR_GTT_ALIGN = 1u << 13,
    GMA900_BAR_ERR_OVERLAP = 1u << 14,
    GMA900_BAR_ERR_ABOVE_4G = 1u << 15
};

/* Warnings do not block start, but are reported in the driver log. */
enum {
    GMA900_BAR_WARN_NONE = 0u,
    /* Warning bits live in the upper half so that they never collide with the
     * error bits above (gma900_bar_bit_name() maps either kind). */
    GMA900_BAR_WARN_GMADR_TRIMMED = 1u << 16, /* != 256 MiB */
    GMA900_BAR_WARN_MMIO_LARGER = 1u << 17    /* > 512 KiB */
};

typedef struct gma900_bar_report {
    uint32_t errors;
    uint32_t warnings;
} gma900_bar_report;

/*
 * Decode one raw PCI config space BAR register value.
 *   bar_raw      : 32 bit value read at config offset 0x10 + 4*n
 *   bar_raw_next : the next BAR slot (needed only when bit 2 (64 bit) is set),
 *                  pass 0 otherwise
 *   probed_size  : window size, normally obtained by writing all ones to the
 *                  BAR and reading it back, or from the OS resource list
 */
gma900_pci_bar gma900_bar_decode(uint32_t bar_raw, uint32_t bar_raw_next,
                                 uint64_t probed_size);

/*
 * Validate a full layout. `is_64bit_os` selects whether addresses above 4 GiB
 * are legal (Windows 7 x86 cannot map them, Windows 7 x64 can).
 */
void gma900_bar_validate(const gma900_bar_layout *layout, bool is_64bit_os,
                         gma900_bar_report *report);

/* Stable, human readable name of a single error/warning bit (for logs/tests). */
const char *gma900_bar_bit_name(uint32_t bit);

/* Append a human readable explanation of a report to `buffer`. */
void gma900_bar_describe(const gma900_bar_report *report, char *buffer,
                         uint32_t cap);

/* True when [a_base, a_base+a_size) intersects [b_base, b_base+b_size). */
bool gma900_bar_ranges_overlap(uint64_t a_base, uint64_t a_size,
                               uint64_t b_base, uint64_t b_size);

#endif /* GMA900_CORE_BAR_H */
