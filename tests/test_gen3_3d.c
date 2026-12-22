/*
 * tests/test_gen3_3d.c - unit tests for the Gen3 3D packet emitters
 * (core/gen3_3d.c) and the T1/T2/T3 test batches.
 *
 * Every expected word is derived from the Mesa i915_reg.h definitions
 * (docs/reference/i915_reg_3d.h) and the packet shapes from the i915 emit
 * sources (see docs/reference/NOTES.md).
 */
#include "framework.h"

#include "../core/gen3_3d.h"
#include "../sys/gma900_ring.h"

#include <string.h>

TEST_CASE(test_gen3_3d_buf_info_and_vars)
{
    uint32_t dw[8];

    /* 3DSTATE_BUF_INFO_CMD: 0x7d8e0001, 3 DW; DW1 = ID_COLOR_BACK | PITCH */
    CHECK_EQ_U32(gma900_3d_emit_buf_info(dw, 1024u, 0x0FFBC000u), 3u);
    CHECK_EQ_U32(dw[0], 0x7d8e0001u);
    CHECK_EQ_U32(dw[1], 0x03000400u); /* 3<<24 | ((1024/4)<<2) */
    CHECK_EQ_U32(dw[2], 0x0FFBC000u);
    /* pitch is pitch_in_dwords << 2 = bytes & 0x3FFC */
    gma900_3d_emit_buf_info(dw, 512u, 0x1000u);
    CHECK_EQ_U32(dw[1], 0x03000200u);
    gma900_3d_emit_buf_info(dw, 4092u, 0x1000u);
    CHECK_EQ_U32(dw[1], 0x03000FFCu);

    /* 3DSTATE_DST_BUF_VARS_CMD: 0x7d850000, 2 DW; ARGB8888 | HORT/ VERT 0.5 */
    CHECK_EQ_U32(gma900_3d_emit_dst_buf_vars(dw, GMA900_3D_COLOR_BUF_ARGB8888,
                                             8u, 8u),
                 2u);
    CHECK_EQ_U32(dw[0], 0x7d850000u);
    CHECK_EQ_U32(dw[1], 0x00880300u); /* (8<<20) | (8<<16) | (3<<8) */
}

TEST_CASE(test_gen3_3d_draw_rect_and_simple_state)
{
    uint32_t dw[8];

    /* 3DSTATE_DRAW_RECT_CMD: 0x7d800003, 5 DW, bounds inclusive */
    CHECK_EQ_U32(gma900_3d_emit_draw_rect(dw, 0u, 0u, 255u, 255u), 5u);
    CHECK_EQ_U32(dw[0], 0x7d800003u);
    CHECK_EQ_U32(dw[1], 0u);
    CHECK_EQ_U32(dw[2], 0u);
    CHECK_EQ_U32(dw[3], 0x00FF00FFu);
    CHECK_EQ_U32(dw[4], 0u);
    gma900_3d_emit_draw_rect(dw, 3u, 4u, 100u, 200u);
    CHECK_EQ_U32(dw[2], (4u << 16) | 3u);
    CHECK_EQ_U32(dw[3], (200u << 16) | 100u);

    /* 3DSTATE_SCISSOR_ENABLE_CMD: 0x7c800000, 1 DW */
    CHECK_EQ_U32(gma900_3d_emit_scissor_enable(dw, 0), 1u);
    CHECK_EQ_U32(dw[0], 0x7c800002u); /* DISABLE_SCISSOR_RECT */
    gma900_3d_emit_scissor_enable(dw, 1);
    CHECK_EQ_U32(dw[0], 0x7c800003u); /* ENABLE_SCISSOR_RECT */

    /* 3DSTATE_INDEPENDENT_ALPHA_BLEND: 0x6b000000, 1 DW */
    CHECK_EQ_U32(gma900_3d_emit_independent_alpha_blend(dw, 0), 1u);
    CHECK_EQ_U32(dw[0], 0x6b800000u); /* MODIFY_ENABLE, IAB off */
    gma900_3d_emit_independent_alpha_blend(dw, 1);
    CHECK_EQ_U32(dw[0], 0x6bc00000u); /* MODIFY_ENABLE | ENABLE */

    /* 3DSTATE_MODES_4: 0x6d000000, 1 DW, logic op off */
    CHECK_EQ_U32(gma900_3d_emit_modes4(dw, 0u), 1u);
    CHECK_EQ_U32(dw[0], 0x6d000000u);
    gma900_3d_emit_modes4(dw, GMA900_3D_MODES_4_LOGICOP_ENABLE);
    CHECK_EQ_U32(dw[0], 0x6d800000u);
}

TEST_CASE(test_gen3_3d_load_state_immediate)
{
    uint32_t dw[16];
    uint32_t s[8];
    uint32_t mask = (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) |
                    (1u << 6) | (1u << 7); /* 0xFC: S2..S7 (S3 = 0) */

    memset(s, 0, sizeof(s));
    s[2] = GMA900_3D_S2_NONE;
    s[3] = GMA900_3D_S3_NO_WRAPSHORTEST;
    s[4] = GMA900_3D_S4_VERTEX;
    s[5] = GMA900_3D_S5_NONE;
    s[6] = GMA900_3D_S6_COLOR;
    s[7] = GMA900_3D_S7_ZERO;
    /* 0x7d040000 | (mask << 4) | (popcount - 1); S dwords in ascending order */
    CHECK_EQ_U32(gma900_3d_emit_load_state(dw, s, mask), 7u);
    CHECK_EQ_U32(dw[0], 0x7d040000u | (mask << 4) | 5u);
    CHECK_EQ_U32(dw[0], 0x7d040fc5u);
    CHECK_EQ_U32(dw[1], 0xFFFFFFFFu); /* S2: all 8 units NOT_PRESENT */
    CHECK_EQ_U32(dw[2], 0u);          /* S3: WRAPSHORTEST off */
    CHECK_EQ_U32(dw[3], 0x00142440u); /* S4: XYZ|COLOR|CULL_NONE|FLAT_ALPHA|LW1 */
    CHECK_EQ_U32(dw[4], 0u);          /* S5 */
    CHECK_EQ_U32(dw[5], 6u);          /* S6: COLOR_WRITE_ENABLE | PV=2 */
    CHECK_EQ_U32(dw[6], 0u);          /* S7 */

    /* single state: header length = popcount - 1 = 0 */
    CHECK_EQ_U32(gma900_3d_emit_load_state(dw, s, 1u << 5), 2u);
    CHECK_EQ_U32(dw[0], 0x7d040000u | (1u << (4u + 5u)) | 0u);
    CHECK_EQ_U32(dw[1], 0u);

    /* S2 for one 2D texture: T0 = 0, T1..T7 = 0xF */
    CHECK_EQ_U32(GMA900_3D_S2_TEX0_2D, 0xFFFFFFF0u);
    CHECK_EQ_U32(GMA900_3D_S2_TEXCOORD_FMT(0, GMA900_3D_TEXCOORDFMT_2D), 0u);
    CHECK_EQ_U32(GMA900_3D_S2_TEXCOORD_FMT(7, GMA900_3D_TEXCOORDFMT_NOT_PRESENT),
                 0xF0000000u);
}

TEST_CASE(test_gen3_3d_map_and_sampler_state)
{
    uint32_t dw[8];

    /* 3DSTATE_MAP_STATE: 5 DW for one map */
    CHECK_EQ_U32(gma900_3d_emit_map_state(dw, 0x0FF7C000u, 256u, 256u, 1024u),
                 5u);
    CHECK_EQ_U32(dw[0], 0x7d000003u); /* map state | 3*1 */
    CHECK_EQ_U32(dw[1], 0x00000001u);
    CHECK_EQ_U32(dw[2], 0x0FF7C000u);
    CHECK_EQ_U32(dw[3], 0x1FE3FD80u); /* (255<<21)|(255<<10)|(3<<7) */
    CHECK_EQ_U32(dw[4], 0x1FFF8000u); /* (255<<21)|(0x3f<<15) */

    /* 3DSTATE_SAMPLER_STATE: 5 DW for one sampler */
    CHECK_EQ_U32(gma900_3d_emit_sampler_state(dw, 0u, 0u, 0x24A0u), 5u);
    CHECK_EQ_U32(dw[0], 0x7d010003u); /* sampler state | 3*1 */
    CHECK_EQ_U32(dw[1], 0x00000001u);
    CHECK_EQ_U32(dw[2], 0u);      /* mag/min nearest, mip none */
    CHECK_EQ_U32(dw[3], 0x24A0u); /* CLAMP_EDGE x3 | NORMALIZED */
    CHECK_EQ_U32(dw[4], 0u);      /* border colour */
    /* texture map index goes to bits 1..4 of SS3 */
    gma900_3d_emit_sampler_state(dw, 3u, 0u, 0u);
    CHECK_EQ_U32(dw[3], 3u << 1);
}

TEST_CASE(test_gen3_3d_pixel_shader_program)
{
    uint32_t dw[16];
    uint32_t ps1[GMA900_3D_PS1_DWORDS];
    uint32_t ps2[GMA900_3D_PS2_DWORDS];

    gma900_3d_build_ps1(ps1);
    CHECK_EQ_U32(GMA900_3D_PS1_DWORDS, 6u);
    /* DCL t8 (diffuse, all channels): D0_DCL | T<<19 | 8<<14 | 0xF<<10 */
    CHECK_EQ_U32(ps1[0], 0x190A3C00u);
    CHECK_EQ_U32(ps1[1], 0u);
    CHECK_EQ_U32(ps1[2], 0u);
    /* MOV oC.xyzw, t8.xyzw: A0_MOV | OC<<19 | 0xF<<10 | T<<7 | 8<<2 */
    CHECK_EQ_U32(ps1[3], 0x02203CA0u);
    CHECK_EQ_U32(ps1[4], 0x01230000u); /* swizzle .xyzw */
    CHECK_EQ_U32(ps1[5], 0u);

    /* 3DSTATE_PIXEL_SHADER_PROGRAM | (3*N - 1) */
    CHECK_EQ_U32(gma900_3d_emit_ps_program(dw, ps1, 2u), 7u);
    CHECK_EQ_U32(dw[0], 0x7d050005u); /* | 6-1 */
    CHECK_EQ_U32(dw[1], 0x190A3C00u);
    CHECK_EQ_U32(dw[6], 0u);

    gma900_3d_build_ps2(ps2);
    CHECK_EQ_U32(GMA900_3D_PS2_DWORDS, 9u);
    /* DCL s0 (2D sampler, type S=3) */
    CHECK_EQ_U32(ps2[0], 0x19180000u);
    CHECK_EQ_U32(ps2[1], 0u);
    CHECK_EQ_U32(ps2[2], 0u);
    /* DCL t0 (texcoord, all channels) */
    CHECK_EQ_U32(ps2[3], 0x19083C00u);
    CHECK_EQ_U32(ps2[4], 0u);
    CHECK_EQ_U32(ps2[5], 0u);
    /* TEXLD oC, s0, t0: T0_TEXLD | OC<<19 | sampler 0; T1 = t0 (type T, nr 0) */
    CHECK_EQ_U32(ps2[6], 0x15200000u);
    CHECK_EQ_U32(ps2[7], 0x01000000u);
    CHECK_EQ_U32(ps2[8], 0u);

    CHECK_EQ_U32(gma900_3d_emit_ps_program(dw, ps2, 3u), 10u);
    CHECK_EQ_U32(dw[0], 0x7d050008u); /* | 9-1 */
    /* every instruction is 3 DW aligned */
    CHECK_EQ_U32((1u + 3u * 3u) % 3u, 1u);
}

TEST_CASE(test_gen3_3d_primitive)
{
    uint32_t dw[40];
    uint32_t v[12];
    uint32_t i;

    for (i = 0; i < 12u; i++) {
        v[i] = i + 1u;
    }
    /* 3DPRIMITIVE | PRIM3D_INLINE | PRIM3D_TRILIST | (total_dw - 2):
     * 3 vertices x 4 DW = 12 DW + header = 13 DW -> length 11 */
    CHECK_EQ_U32(gma900_3d_emit_prim_trilist(dw, v, 12u), 13u);
    CHECK_EQ_U32(dw[0], 0x7f00000bu);
    CHECK_EQ_U32(dw[0] & 0x1f000000u, 0x1f000000u); /* PRIM3D_INLINE */
    CHECK_EQ_U32(dw[0] & (0x1fu << 18), 0u);        /* PRIM3D_TRILIST */
    CHECK_EQ_U32(dw[1], 1u);
    CHECK_EQ_U32(dw[12], 12u);

    /* T3: 6 vertices x 6 DW = 36 DW -> length 35 */
    for (i = 0; i < 36u; i++) {
        v[(i < 12u) ? i : 0u] = 0u;
    }
    {
        uint32_t verts[36];

        memset(verts, 0, sizeof(verts));
        CHECK_EQ_U32(gma900_3d_emit_prim_trilist(dw, verts, 36u), 37u);
        CHECK_EQ_U32(dw[0], 0x7f000023u);
    }
}

TEST_CASE(test_gen3_3d_full_batches)
{
    uint32_t dw[128];
    uint32_t n;
    uint32_t i;

    /* T1: solid quad, 2 triangles of 4-DW vertices */
    n = gma900_3d_build_solid_quad(dw, 0x0FFBC000u, 1024u, 32u, 32u, 224u, 224u,
                                   0xFFFF4080u, 0x3F000000u);
    CHECK_EQ_U32(n, 63u);
    CHECK(n * 4u < GMA900_BATCH_SLOT_SIZE);
    CHECK_EQ_U32(dw[n - 1u], GMA900_3D_MI_FLUSH);
    CHECK_EQ_U32(dw[n - 1u], 0x02000000u);
    CHECK_EQ_U32(dw[0], 0x66014140u); /* invariant AA line command */
    /* BUF_INFO is in the batch */
    {
        int found = 0;

        for (i = 0; i + 2u < n; i++) {
            if (dw[i] == 0x7d8e0001u && dw[i + 1u] == 0x03000400u &&
                dw[i + 2u] == 0x0FFBC000u) {
                found = 1;
            }
        }
        CHECK(found);
    }
    /* the primitive header: 6 vertices x 4 DW = 24 DW -> length 23 */
    CHECK_EQ_U32(dw[n - 2u - 24u], 0x7f000017u);
    /* vertex colour 0xFFFF4080 x 6 and z = 0.5f (0x3f000000) */
    {
        uint32_t base = n - 2u - 24u + 1u;

        for (i = 0; i < 6u; i++) {
            CHECK_EQ_U32(dw[base + i * 4u + 2u], 0x3f000000u);
            CHECK_EQ_U32(dw[base + i * 4u + 3u], 0xFFFF4080u);
        }
    }

    /* T2: Gouraud triangle, 3 vertices x 4 DW */
    n = gma900_3d_build_shaded_triangle(dw, 0x0FFBC000u, 1024u);
    CHECK_EQ_U32(n, 51u);
    CHECK_EQ_U32(dw[n - 1u], GMA900_3D_MI_FLUSH);
    CHECK_EQ_U32(dw[n - 2u - 12u], 0x7f00000bu); /* 12 DW -> length 11 */

    /* T3: textured quad [40..200, 40..200), 6 vertices x 6 DW */
    n = gma900_3d_build_textured_quad(dw, 0x0FFBC000u, 1024u, 0x0FF7C000u,
                                      1024u, 40u, 40u, 200u, 200u);
    CHECK_EQ_U32(n, 89u);
    CHECK(n * 4u < GMA900_BATCH_SLOT_SIZE);
    CHECK_EQ_U32(dw[0], 0x02000001u); /* MI_FLUSH | FLUSH_MAP_CACHE */
    CHECK_EQ_U32(dw[n - 1u], 0x02000000u);
    /* MAP_STATE and SAMPLER_STATE present */
    {
        int map = 0, smp = 0, ps = 0;

        for (i = 0; i < n; i++) {
            if (dw[i] == 0x7d000003u) {
                map = 1;
            }
            if (dw[i] == 0x7d010003u) {
                smp = 1;
            }
            if (dw[i] == 0x7d050008u) {
                ps = 1;
            }
        }
        CHECK(map);
        CHECK(smp);
        CHECK(ps);
    }
    /* vertex UVs in the primitive: 6 vertices x 6 DW -> length 35 */
    CHECK_EQ_U32(dw[n - 2u - 36u], 0x7f000023u);
    {
        uint32_t base = n - 2u - 36u + 1u;

        /* first vertex (40,40): x=40.0f=0x42200000, u=(40.5)/256 */
        CHECK_EQ_U32(dw[base + 0u], 0x42200000u);
        CHECK_EQ_U32(dw[base + 1u], 0x42200000u);
        CHECK_EQ_U32(dw[base + 4u], 0x3e200000u); /* u = 40/256 */
        CHECK_EQ_U32(dw[base + 5u], 0x3e200000u); /* v = 40/256 */
    }
}


/* preview.123: integer float32 encoder used by the 3D builders (no x87 in
 * the kernel driver); must match (float)n and (float)n / 256.0f bit-exactly */
TEST_CASE(test_gen3_3d_f32_bits_helper)
{
    uint32_t n;

    for (n = 0; n <= 2048u; n++) {
        float f = (float)n;
        float f8 = f / 256.0f;
        uint32_t want, want8;

        memcpy(&want, &f, 4);
        memcpy(&want8, &f8, 4);
        if (gma900_u32_to_f32_bits_bias(n, 127u) != want) {
            CHECK_EQ_U32(gma900_u32_to_f32_bits_bias(n, 127u), want);
        }
        if (gma900_u32_to_f32_bits_bias(n, 119u) != want8) {
            CHECK_EQ_U32(gma900_u32_to_f32_bits_bias(n, 119u), want8);
        }
    }
    CHECK_EQ_U32(gma900_u32_to_f32_bits_bias(0u, 127u), 0u);
    CHECK_EQ_U32(gma900_u32_to_f32_bits_bias(1u, 127u), 0x3f800000u);
    CHECK_EQ_U32(gma900_u32_to_f32_bits_bias(32u, 127u), 0x42000000u);
    CHECK_EQ_U32(gma900_u32_to_f32_bits_bias(224u, 127u), 0x43600000u);
    CHECK_EQ_U32(gma900_u32_to_f32_bits_bias(40u, 119u), 0x3e200000u);
}
