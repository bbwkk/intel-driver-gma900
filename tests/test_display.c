/*
 * tests/test_display.c - unit tests for the BIOS display state snapshot.
 */
#include "framework.h"

#include "mock_mmio.h"

#include "../core/display.h"
#include "../core/regs.h"

#include <string.h>

static bool log_contains_only_reads(const gma900_mock_mmio *mock)
{
    for (size_t i = 0; i < mock->log_count; i++) {
        if (mock->log[i].is_write) {
            return false;
        }
    }
    return true;
}

TEST_CASE(test_display_reads_lvds_1280x800)
{
    gma900_mock_mmio mock;
    gma900_display_state state;
    gma900_mode mode;

    mock_mmio_load_bios_lvds_1280x800(&mock);
    gma900_display_read(&mock.hal, &state);

    CHECK_EQ_U32((uint32_t)state.active_pipe, GMA900_PIPE_A);
    CHECK(state.pipes[GMA900_PIPE_A].enabled);
    CHECK(state.pipes[GMA900_PIPE_A].plane_enabled);
    CHECK(state.pipes[GMA900_PIPE_A].src_valid);
    CHECK_EQ_U32(state.pipes[GMA900_PIPE_A].src_width, 1280u);
    CHECK_EQ_U32(state.pipes[GMA900_PIPE_A].src_height, 800u);
    CHECK_EQ_U32(state.pipes[GMA900_PIPE_A].htotal, 1328u);
    CHECK_EQ_U32(state.pipes[GMA900_PIPE_A].vtotal, 808u);
    CHECK_EQ_U32(state.pipes[GMA900_PIPE_A].plane_addr, 0x80000000u);
    CHECK_EQ_U32(state.pipes[GMA900_PIPE_A].plane_stride, 1280u * 4u);
    CHECK_EQ_U32(state.pipes[GMA900_PIPE_A].plane_width, 1280u);
    CHECK_EQ_U32(state.pipes[GMA900_PIPE_A].plane_height, 800u);

    CHECK(state.lvds_enabled);
    CHECK(!state.adpa_enabled);
    CHECK_EQ_U32((uint32_t)state.lvds_pipe, GMA900_PIPE_A);
    CHECK((state.pp_status & GMA900_PP_STATUS_ON) != 0);

    CHECK(gma900_display_bios_mode(&state, &mode));
    CHECK_EQ_U32(mode.width, 1280u);
    CHECK_EQ_U32(mode.height, 800u);
    CHECK_EQ_U32(mode.refresh_hz, 0u); /* Stage 1 does not decode the DPLL */

    CHECK(gma900_pipe_timing_sane(&state.pipes[GMA900_PIPE_A]));

    /* Reading state must never write registers or sleep. */
    CHECK_EQ_U32(mock.delay_calls, 0u);
    CHECK(log_contains_only_reads(&mock));
    CHECK_EQ_U32(mock.out_of_range_reads + mock.out_of_range_writes, 0u);
}

TEST_CASE(test_display_reads_vga_on_pipe_b)
{
    gma900_mock_mmio mock;
    gma900_display_state state;
    gma900_mode mode;

    mock_mmio_load_bios_vga_1024x768(&mock);
    gma900_display_read(&mock.hal, &state);

    CHECK_EQ_U32((uint32_t)state.active_pipe, GMA900_PIPE_B);
    CHECK(!state.pipes[GMA900_PIPE_A].enabled);
    CHECK(state.pipes[GMA900_PIPE_B].enabled);
    CHECK(state.adpa_enabled);
    CHECK(!state.lvds_enabled);
    CHECK_EQ_U32((uint32_t)state.lvds_pipe, (uint32_t)GMA900_PIPE_NONE);

    CHECK(gma900_display_bios_mode(&state, &mode));
    CHECK_EQ_U32(mode.width, 1024u);
    CHECK_EQ_U32(mode.height, 768u);
}

TEST_CASE(test_display_pipe_a_wins_when_both_enabled)
{
    gma900_mock_mmio mock;
    gma900_display_state state;

    mock_mmio_load_bios_lvds_1280x800(&mock);
    mock_mmio_poke(&mock, GMA900_PIPECONF_B, GMA900_PIPECONF_ENABLE);
    gma900_display_read(&mock.hal, &state);

    CHECK_EQ_U32((uint32_t)state.active_pipe, GMA900_PIPE_A);
}

TEST_CASE(test_display_no_pipe_enabled)
{
    gma900_mock_mmio mock;
    gma900_display_state state;
    gma900_mode mode;

    mock_mmio_init(&mock);
    mock_mmio_reset(&mock);
    gma900_display_read(&mock.hal, &state);

    CHECK_EQ_U32((uint32_t)state.active_pipe, (uint32_t)GMA900_PIPE_NONE);
    CHECK(!gma900_display_bios_mode(&state, &mode));
    CHECK(!state.lvds_enabled);
}

TEST_CASE(test_display_falls_back_to_timing_when_pipesrc_bogus)
{
    gma900_mock_mmio mock;
    gma900_display_state state;
    gma900_mode mode;

    mock_mmio_load_bios_lvds_1280x800(&mock);
    /* Better than 4096 pixels is treated as an uninitialised register. */
    mock_mmio_poke(&mock, GMA900_PIPESRC_A, ((5000u - 1u) << 16) | (5000u - 1u));
    gma900_display_read(&mock.hal, &state);

    CHECK(!state.pipes[GMA900_PIPE_A].src_valid);
    CHECK(gma900_display_bios_mode(&state, &mode));
    CHECK_EQ_U32(mode.width, 1280u);
    CHECK_EQ_U32(mode.height, 800u);
}

TEST_CASE(test_display_double_wide_flag)
{
    gma900_mock_mmio mock;
    gma900_display_state state;

    mock_mmio_load_bios_lvds_1280x800(&mock);
    mock_mmio_poke(&mock, GMA900_PIPECONF_A,
                   GMA900_PIPECONF_ENABLE | GMA900_PIPECONF_DOUBLE_WIDE);
    gma900_display_read(&mock.hal, &state);

    CHECK(state.pipes[GMA900_PIPE_A].double_wide);
}

TEST_CASE(test_display_describe_contains_mode)
{
    gma900_mock_mmio mock;
    gma900_display_state state;
    char text[256];

    mock_mmio_load_bios_lvds_1280x800(&mock);
    gma900_display_read(&mock.hal, &state);
    gma900_pipe_describe(&state.pipes[GMA900_PIPE_A], text, sizeof(text));

    CHECK(strstr(text, "1280x800") != NULL);
    CHECK(strstr(text, "enabled=1") != NULL);
}

TEST_CASE(test_display_timing_sane_rejects_garbage)
{
    gma900_pipe_state pipe;
    gma900_mode mode;

    /* A zeroed pipe state carries no usable mode; the sanity check must
     * reject it instead of handing garbage to the OS. */
    memset(&pipe, 0, sizeof(pipe));
    CHECK(!gma900_pipe_timing_sane(&pipe));
    CHECK(!gma900_pipe_mode(&pipe, &mode));
    CHECK_EQ_U32(mode.width, 0u);
    CHECK_EQ_U32(mode.height, 0u);

    /* Plausible size but broken blanking must be rejected as well. */
    pipe.hdisplay = 640;
    pipe.vdisplay = 480;
    pipe.htotal = 800;
    pipe.vtotal = 525;
    pipe.hblank_start = 700;
    pipe.hblank_end = 640;
    CHECK(!gma900_pipe_timing_sane(&pipe));
}
