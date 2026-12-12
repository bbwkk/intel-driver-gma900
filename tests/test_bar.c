/*
 * tests/test_bar.c - unit tests for PCI BAR decoding and validation.
 */
#include "framework.h"

#include "mock_mmio.h"

#include "../core/bar.h"
#include "../core/regs.h"

#include <string.h>

static gma900_bar_layout valid_layout(void)
{
    gma900_bar_layout layout;

    memset(&layout, 0, sizeof(layout));

    layout.bar[0].kind = GMA900_BAR_KIND_MEM;
    layout.bar[0].base = 0xE0000000ull;
    layout.bar[0].size = GMA900_MMIO_SIZE;

    layout.bar[1].kind = GMA900_BAR_KIND_IO;
    layout.bar[1].base = 0xE000ull;
    layout.bar[1].size = GMA900_IO_SIZE;

    layout.bar[2].kind = GMA900_BAR_KIND_MEM;
    layout.bar[2].base = 0xD0000000ull;
    layout.bar[2].size = GMA900_GMADR_SIZE;

    layout.bar[3].kind = GMA900_BAR_KIND_MEM;
    layout.bar[3].base = 0xE0100000ull;
    layout.bar[3].size = GMA900_GTT_SIZE;

    return layout;
}

TEST_CASE(test_bar_valid_layout_passes)
{
    gma900_bar_layout layout = valid_layout();
    gma900_bar_report report;
    char text[256];

    gma900_bar_validate(&layout, false, &report);

    CHECK_EQ_U32(report.errors, 0u);
    CHECK_EQ_U32(report.warnings, 0u);

    gma900_bar_describe(&report, text, sizeof(text));
    CHECK(strcmp(text, "BAR layout looks sane") == 0);
}

TEST_CASE(test_bar_missing_mmio)
{
    gma900_bar_layout layout = valid_layout();
    gma900_bar_report report;

    layout.bar[0].kind = GMA900_BAR_KIND_NONE;
    gma900_bar_validate(&layout, false, &report);

    CHECK_EQ_U32(report.errors, GMA900_BAR_ERR_MMIO_MISSING);
}

TEST_CASE(test_bar_wrong_mmio_size)
{
    gma900_bar_layout layout = valid_layout();
    gma900_bar_report report;

    layout.bar[0].size = GMA900_MMIO_SIZE / 2;
    gma900_bar_validate(&layout, false, &report);

    CHECK_EQ_U32(report.errors, GMA900_BAR_ERR_MMIO_SIZE);
}

TEST_CASE(test_bar_mmio_is_io_space)
{
    gma900_bar_layout layout = valid_layout();
    gma900_bar_report report;

    layout.bar[0].kind = GMA900_BAR_KIND_IO;
    gma900_bar_validate(&layout, false, &report);

    CHECK_EQ_U32(report.errors, GMA900_BAR_ERR_MMIO_KIND);
}

TEST_CASE(test_bar_io_bar_is_memory)
{
    gma900_bar_layout layout = valid_layout();
    gma900_bar_report report;

    layout.bar[1].kind = GMA900_BAR_KIND_MEM;
    gma900_bar_validate(&layout, false, &report);

    CHECK_EQ_U32(report.errors, GMA900_BAR_ERR_IO_KIND);
}

TEST_CASE(test_bar_gmadr_too_small)
{
    gma900_bar_layout layout = valid_layout();
    gma900_bar_report report;

    layout.bar[2].size = 32u * 1024u * 1024u;
    layout.bar[2].base = 0xD0000000ull;
    gma900_bar_validate(&layout, false, &report);

    CHECK_EQ_U32(report.errors, GMA900_BAR_ERR_GMADR_SIZE);
}

TEST_CASE(test_bar_gmadr_trimmed_is_warning_only)
{
    gma900_bar_layout layout = valid_layout();
    gma900_bar_report report;

    layout.bar[2].size = 128u * 1024u * 1024u;
    gma900_bar_validate(&layout, false, &report);

    CHECK_EQ_U32(report.errors, 0u);
    CHECK_EQ_U32(report.warnings, GMA900_BAR_WARN_GMADR_TRIMMED);
}

TEST_CASE(test_bar_overlap_detected)
{
    gma900_bar_layout layout = valid_layout();
    gma900_bar_report report;

    /* GMADR pointing at the MMIO window: firmware did not program it. */
    layout.bar[2].base = 0xE0000000ull;
    gma900_bar_validate(&layout, false, &report);

    CHECK((report.errors & GMA900_BAR_ERR_OVERLAP) != 0);
}

TEST_CASE(test_bar_gtt_unaligned)
{
    gma900_bar_layout layout = valid_layout();
    gma900_bar_report report;

    layout.bar[3].base = 0xE0140000ull; /* 512 KiB region, not 512 KiB aligned */
    gma900_bar_validate(&layout, false, &report);

    CHECK_EQ_U32(report.errors, GMA900_BAR_ERR_GTT_ALIGN);
}

TEST_CASE(test_bar_above_4g_only_on_32bit_os)
{
    gma900_bar_layout layout = valid_layout();
    gma900_bar_report report;

    layout.bar[2].base = 0x100000000ull;
    layout.bar[2].size = GMA900_GMADR_SIZE;

    gma900_bar_validate(&layout, false, &report);
    CHECK((report.errors & GMA900_BAR_ERR_ABOVE_4G) != 0);

    gma900_bar_validate(&layout, true, &report);
    CHECK_EQ_U32(report.errors, 0u);
}

TEST_CASE(test_bar_decode_memory_bar)
{
    /* bit 0 = 0 (memory), bits 2:1 = 0 (32 bit), bit 3 = 1 (prefetchable) */
    gma900_pci_bar bar = gma900_bar_decode(0xD0000008u, 0u, GMA900_GMADR_SIZE);

    CHECK_EQ_U32((uint32_t)bar.kind, (uint32_t)GMA900_BAR_KIND_MEM);
    CHECK(bar.prefetchable);
    CHECK(!bar.is_64bit);
    CHECK_EQ_U32((uint32_t)bar.base, 0xD0000000u);
    CHECK_EQ_U32((uint32_t)bar.size, GMA900_GMADR_SIZE);
}

TEST_CASE(test_bar_decode_io_bar)
{
    gma900_pci_bar bar = gma900_bar_decode(0x0000C001u, 0u, GMA900_IO_SIZE);

    CHECK_EQ_U32((uint32_t)bar.kind, (uint32_t)GMA900_BAR_KIND_IO);
    CHECK_EQ_U32((uint32_t)bar.base, 0x0000C000u);
    CHECK_EQ_U32((uint32_t)bar.size, GMA900_IO_SIZE);
}

TEST_CASE(test_bar_decode_64bit_bar)
{
    /* bits 2:1 = 2 (64 bit), upper half in the next BAR slot */
    gma900_pci_bar bar = gma900_bar_decode(0x0000000Cu, 0x00000007u, 0x10000000u);

    CHECK_EQ_U32((uint32_t)bar.kind, (uint32_t)GMA900_BAR_KIND_MEM);
    CHECK(bar.is_64bit);
    CHECK(bar.base == 0x0000000700000000ull);
}

TEST_CASE(test_bar_overlap_helper)
{
    CHECK(!gma900_bar_ranges_overlap(0, 0x100, 0x100, 0x100));
    CHECK(gma900_bar_ranges_overlap(0, 0x101, 0x100, 0x100));
    CHECK(!gma900_bar_ranges_overlap(0, 0, 0x100, 0x100));
}

TEST_CASE(test_bar_describe_lists_errors)
{
    gma900_bar_layout layout = valid_layout();
    gma900_bar_report report;
    char text[512];

    layout.bar[0].kind = GMA900_BAR_KIND_NONE;
    gma900_bar_validate(&layout, false, &report);
    gma900_bar_describe(&report, text, sizeof(text));

    CHECK(strstr(text, "BAR0") != NULL);
}
