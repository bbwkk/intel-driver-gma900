/*
 * tests/test_mmio.c - unit tests for the mock MMIO HAL.
 */
#include "framework.h"

#include "mock_mmio.h"

#include <string.h>

TEST_CASE(test_mmio_read_write_roundtrip)
{
    gma900_mock_mmio mock;
    uint32_t value;

    mock_mmio_init(&mock);

    gma900_write32(&mock.hal, GMA900_HTOTAL_A, 0x12345678u);
    value = gma900_read32(&mock.hal, GMA900_HTOTAL_A);

    CHECK_EQ_U32(value, 0x12345678u);
    CHECK_EQ_U32(mock.log_count, 2u);
    CHECK_EQ_U32(mock.log[0].reg, GMA900_HTOTAL_A);
    CHECK(mock.log[0].is_write);
    CHECK_EQ_U32(mock.log[0].value, 0x12345678u);
    CHECK_EQ_U32(mock.log[1].reg, GMA900_HTOTAL_A);
    CHECK(!mock.log[1].is_write);
    CHECK_EQ_U32(mock.out_of_range_reads + mock.out_of_range_writes, 0u);
}

TEST_CASE(test_mmio_poke_is_silent)
{
    gma900_mock_mmio mock;

    mock_mmio_init(&mock);
    mock_mmio_poke(&mock, GMA900_LVDS, 0x80000000u);

    CHECK_EQ_U32(mock.log_count, 0u);
    CHECK_EQ_U32(mock_mmio_peek(&mock, GMA900_LVDS), 0x80000000u);
}

TEST_CASE(test_mmio_update_bits)
{
    gma900_mock_mmio mock;

    mock_mmio_init(&mock);
    mock_mmio_poke(&mock, GMA900_PIPECONF_A, 0x00000001u);

    gma900_update_bits(&mock.hal, GMA900_PIPECONF_A, 0x0000000Fu, 0x000000A0u);

    CHECK_EQ_U32(mock_mmio_peek(&mock, GMA900_PIPECONF_A), 0x000000A0u);
    /* one read + one write to the same register */
    CHECK_EQ_U32(mock_mmio_access_count(&mock, GMA900_PIPECONF_A), 2u);
    CHECK_EQ_U32(mock_mmio_write_count(&mock, GMA900_PIPECONF_A), 1u);
}

TEST_CASE(test_mmio_out_of_range_is_flagged)
{
    gma900_mock_mmio mock;
    uint32_t value;

    mock_mmio_init(&mock);

    value = gma900_read32(&mock.hal, GMA900_MMIO_SIZE);
    CHECK_EQ_U32(value, 0xFFFFFFFFu);
    CHECK_EQ_U32(mock.out_of_range_reads, 1u);

    gma900_write32(&mock.hal, GMA900_MMIO_SIZE + 0x10u, 0x1u);
    CHECK_EQ_U32(mock.out_of_range_writes, 1u);
}

TEST_CASE(test_mmio_unaligned_is_flagged)
{
    gma900_mock_mmio mock;

    mock_mmio_init(&mock);

    gma900_write32(&mock.hal, GMA900_HTOTAL_A + 2u, 0x1u);
    (void)gma900_read32(&mock.hal, GMA900_HTOTAL_A + 3u);

    CHECK_EQ_U32(mock.unaligned_writes, 1u);
    CHECK_EQ_U32(mock.unaligned_reads, 1u);
}

TEST_CASE(test_mmio_delay_accumulates)
{
    gma900_mock_mmio mock;

    mock_mmio_init(&mock);

    gma900_delay_us(&mock.hal, 100u);
    gma900_delay_us(&mock.hal, 20u);

    CHECK_EQ_U32(mock.delay_calls, 2u);
    CHECK_EQ_U32((uint32_t)mock.delay_us_total, 120u);
}

TEST_CASE(test_mmio_log_capacity)
{
    gma900_mock_mmio mock;

    mock_mmio_init(&mock);
    for (unsigned i = 0; i < GMA900_MOCK_LOG_CAP + 10u; i++) {
        gma900_write32(&mock.hal, GMA900_PIPECONF_A, i);
    }

    CHECK_EQ_U32(mock.log_count, GMA900_MOCK_LOG_CAP);
    CHECK_EQ_U32(mock.log_dropped, 10u);
    CHECK_EQ_U32(mock_mmio_write_count(&mock, GMA900_PIPECONF_A),
                 (uint32_t)GMA900_MOCK_LOG_CAP);
}

TEST_CASE(test_mmio_log_sink_captures_message)
{
    gma900_mock_mmio mock;

    mock_mmio_init(&mock);
    gma900_logf(&mock.hal, GMA900_LOG_INFO, "bar0=%08x", 0xE0000000u);

    CHECK_EQ_U32(mock.log_count_messages, 1u);
    CHECK_EQ_U32((uint32_t)mock.last_log_level, (uint32_t)GMA900_LOG_INFO);
    CHECK(strcmp(mock.last_log, "bar0=e0000000") == 0);
}

TEST_CASE(test_mmio_reset_clears_state)
{
    gma900_mock_mmio mock;

    mock_mmio_init(&mock);
    gma900_write32(&mock.hal, GMA900_HTOTAL_A, 0xdeadbeefu);
    gma900_delay_us(&mock.hal, 5u);

    mock_mmio_reset(&mock);

    CHECK_EQ_U32(mock_mmio_peek(&mock, GMA900_HTOTAL_A), 0u);
    CHECK_EQ_U32(mock.log_count, 0u);
    CHECK_EQ_U32((uint32_t)mock.delay_us_total, 0u);
}
