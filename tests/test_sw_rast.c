/*
 * tests/test_sw_rast.c - unit tests for the portable software rasterizer
 * (umd/sw_rast.c): vs_2_0 + ps_2_0 textured quad with alpha blending and
 * scissor, run under ASan/UBSan by scripts/build_and_test.sh.
 */
#include "framework.h"

#include "../umd/sw_rast.h"

#include <string.h>

/* ---- shader token helpers (same encoding as the D3D9 bytecode) ---- */
#define I_END   0x0000FFFFu
#define I_DCL(l) ((l) << 24 | 31u)
#define I_MOV(l) ((l) << 24 | 1u)
#define I_MUL(l) ((l) << 24 | 5u)
#define I_TEX(l) ((l) << 24 | 66u)

#define P_INPUT(n)   ((1u << 28) | (uint32_t)(n))
#define P_TEMP(n)    ((0u << 28) | (uint32_t)(n))
#define P_TEXREG(n)  ((3u << 28) | (uint32_t)(n))
#define P_SAMPLER(n) ((2u << 28) | 0x00000800u | (uint32_t)(n))
#define P_CONST(n)   ((2u << 28) | (uint32_t)(n))
#define P_RASTOUT(n) ((4u << 28) | (uint32_t)(n))
#define P_TEXOUT(n)  ((6u << 28) | (uint32_t)(n))
#define P_COLOROUT(n) (0x00000800u | (uint32_t)(n))
#define SWZ_ID 0x00E40000u /* swizzle x,y,z,w */

/* vs_2_0: dcl_position v0; dcl_texcoord v1; mov oPos, v0; mov oT0, v1; end */
static const uint32_t g_vs[] = {
    I_DCL(2), 0x00000000u, P_INPUT(0),      /* dcl_position v0 */
    I_DCL(2), 0x00000005u, P_INPUT(1),      /* dcl_texcoord v1 */
    I_MOV(2), P_RASTOUT(0) | 0x000F0000u, P_INPUT(0) | SWZ_ID,
    I_MOV(2), P_TEXOUT(0) | 0x000F0000u, P_INPUT(1) | SWZ_ID,
    I_END
};

/* ps_2_0: dcl t0; dcl_2d s0; texld r0, t0, s0; mov oC0, r0; end */
static const uint32_t g_ps[] = {
    I_DCL(2), P_TEXREG(0), 0x00000000u,
    I_DCL(2), P_SAMPLER(0), 0x00000000u,
    I_TEX(3), P_TEMP(0) | 0x000F0000u, P_TEXREG(0) | SWZ_ID,
    P_SAMPLER(0),
    I_MOV(2), P_COLOROUT(0) | 0x000F0000u, P_TEMP(0) | SWZ_ID,
    I_END
};

typedef struct {
    float x, y, z, w;
    float u, v;
} test_vertex;


/* vs_2_0: dcl_position v0; dcl_texcoord v1; mov oPos, v0; mov oT1, v1; end */
static const uint32_t g_vs_t1[] = {
    I_DCL(2), 0x00000000u, P_INPUT(0),
    I_DCL(2), 0x00000005u, P_INPUT(1),
    I_MOV(2), P_RASTOUT(0) | 0x000F0000u, P_INPUT(0) | SWZ_ID,
    I_MOV(2), P_TEXOUT(1) | 0x000F0000u, P_INPUT(1) | SWZ_ID,
    I_END
};

/* ps_2_0 (96-byte DWM style): dcl t1; dcl_2d s0; texld r0, t1, s0;
 * mov r0.w, c0.x; mov oC0, r0; end */
static const uint32_t g_ps_t1[] = {
    I_DCL(2), P_TEXREG(1), 0x00000000u,
    I_DCL(2), P_SAMPLER(0), 0x00000000u,
    I_TEX(3), P_TEMP(0) | 0x000F0000u, P_TEXREG(1) | SWZ_ID, P_SAMPLER(0),
    I_MOV(2), P_TEMP(0) | 0x00080000u, P_CONST(0),
    I_MOV(2), P_COLOROUT(0) | 0x000F0000u, P_TEMP(0) | SWZ_ID,
    I_END
};

TEST_CASE(test_sw_rast_fast_t1_trianglelist_two_quads)
{
    enum { W = 8, H = 8 };
    uint32_t rt[W * H];
    uint32_t texdata[4] = { 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFFFFu };
    test_vertex vb[8];
    uint32_t idx[12] = { 0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7 };
    sw_rast_context c;
    int q, k;

    for (q = 0; q < 2; q++) {
        float x0 = (q == 0) ? -1.0f : 0.0f;
        float x1 = (q == 0) ? 0.0f : 1.0f;
        int b = q * 4;
        vb[b + 0].x = x0; vb[b + 0].y = -1.0f; vb[b + 0].z = 0.0f; vb[b + 0].w = 1.0f;
        vb[b + 0].u = 0.0f; vb[b + 0].v = 0.0f;
        vb[b + 1].x = x1; vb[b + 1].y = -1.0f; vb[b + 1].z = 0.0f; vb[b + 1].w = 1.0f;
        vb[b + 1].u = 1.0f; vb[b + 1].v = 0.0f;
        vb[b + 2].x = x1; vb[b + 2].y = 1.0f; vb[b + 2].z = 0.0f; vb[b + 2].w = 1.0f;
        vb[b + 2].u = 1.0f; vb[b + 2].v = 1.0f;
        vb[b + 3].x = x0; vb[b + 3].y = 1.0f; vb[b + 3].z = 0.0f; vb[b + 3].w = 1.0f;
        vb[b + 3].u = 0.0f; vb[b + 3].v = 1.0f;
    }
    memset(rt, 0, sizeof(rt));
    memset(&c, 0, sizeof(c));
    c.rt = (uint8_t *)rt;
    c.rt_width = W; c.rt_height = H; c.rt_pitch = W * 4; c.rt_format = 21;
    c.vp_x = 0; c.vp_y = 0; c.vp_w = W; c.vp_h = H;
    c.color_write_enable = 0xF;
    c.vs_code = g_vs_t1; c.vs_len = (int)(sizeof(g_vs_t1) / 4);
    c.ps_code = g_ps_t1; c.ps_len = (int)(sizeof(g_ps_t1) / 4);
    c.ps_const[0][0] = 1.0f; c.ps_const[0][1] = 1.0f;
    c.ps_const[0][2] = 1.0f; c.ps_const[0][3] = 1.0f;
    c.streams[0].base = (const uint8_t *)vb;
    c.streams[0].stride = (int)sizeof(test_vertex);
    c.elements[0].stream = 0; c.elements[0].offset = 0; c.elements[0].type = 3;
    c.elements[0].usage = 0; c.elements[0].usage_index = 0;
    c.elements[1].stream = 0; c.elements[1].offset = 16; c.elements[1].type = 1;
    c.elements[1].usage = 5; c.elements[1].usage_index = 0;
    c.element_count = 2;
    c.tex[0].data = (const uint8_t *)texdata;
    c.tex[0].width = 2; c.tex[0].height = 2; c.tex[0].pitch = 8; c.tex[0].format = 21;
    c.tex[0].addr_u = 0; c.tex[0].addr_v = 0;

    CHECK_EQ_U32((uint32_t)sw_rast_draw(&c, 4 /* triangle list */, 4, idx, 0), 0u);
    CHECK(c.stat_fast >= 2);              /* two quads took the fast path */
    CHECK_EQ_U32((uint32_t)c.stat_pixels, 64u); /* 8x8 = W*H */
    for (k = 0; k < 64; k++) {
        CHECK((rt[k] >> 24) == 0xFFu);    /* alpha overridden to 1.0 by c0 */
    }
    CHECK_EQ_U32(rt[0] >> 16 & 0xFFu, 0xFFu); /* red texel, no colour swap */
}


/* vs_2_0: dcl_position v0; dcl_texcoord v1; dcl_texcoord1 v2;
 * mov oPos, v0; mov oT1, v1; mov oT2, v2; end */
static const uint32_t g_vs_t2[] = {
    I_DCL(2), 0x00000000u, P_INPUT(0),
    I_DCL(2), 0x00000005u, P_INPUT(1),
    I_DCL(2), 0x00010005u, P_INPUT(2),
    I_MOV(2), P_RASTOUT(0) | 0x000F0000u, P_INPUT(0) | SWZ_ID,
    I_MOV(2), P_TEXOUT(1) | 0x000F0000u, P_INPUT(1) | SWZ_ID,
    I_MOV(2), P_TEXOUT(2) | 0x000F0000u, P_INPUT(2) | SWZ_ID,
    I_END
};

/* ps_2_0 (88-byte DWM style): dcl t1; dcl_2d s0; texld r0, t1, s0;
 * mul r0, r0, t2; mov oC0, r0; end */
static const uint32_t g_ps_t2[] = {
    I_DCL(2), P_TEXREG(1), 0x00000000u,
    I_DCL(2), P_SAMPLER(0), 0x00000000u,
    I_TEX(3), P_TEMP(0) | 0x000F0000u, P_TEXREG(1) | SWZ_ID, P_SAMPLER(0),
    I_MUL(3), P_TEMP(0) | 0x000F0000u, P_TEMP(0) | SWZ_ID, P_TEXREG(2) | SWZ_ID,
    I_MOV(2), P_COLOROUT(0) | 0x000F0000u, P_TEMP(0) | SWZ_ID,
    I_END
};

TEST_CASE(test_sw_rast_fast_mul_t2)
{
    enum { W = 8, H = 8 };
    uint32_t rt[W * H];
    uint32_t texdata[4] = { 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFFFFu };
    struct { float x, y, z, w, u, v, r, g, b, a; } vb[4];
    sw_rast_context c;

    for (int i = 0; i < 4; i++) {
        memset(&vb[i], 0, sizeof(vb[i]));
        vb[i].z = 0.0f; vb[i].w = 1.0f;
        vb[i].r = 0.5f; vb[i].g = 0.5f; vb[i].b = 0.5f; vb[i].a = 1.0f;
    }
    /* full quad: clip -1..1, uv from v1, colour from v2 (t2 = 0.5,0.5,0.5,1) */
    vb[0].x = -1; vb[0].y = -1; vb[0].u = 0; vb[0].v = 0;
    vb[1].x = 1;  vb[1].y = -1; vb[1].u = 1; vb[1].v = 0;
    vb[2].x = 1;  vb[2].y = 1;  vb[2].u = 1; vb[2].v = 1;
    vb[3].x = -1; vb[3].y = 1;  vb[3].u = 0; vb[3].v = 1;
    memset(rt, 0, sizeof(rt));
    memset(&c, 0, sizeof(c));
    c.rt = (uint8_t *)rt; c.rt_width = W; c.rt_height = H;
    c.rt_pitch = W * 4; c.rt_format = 21;
    c.vp_x = 0; c.vp_y = 0; c.vp_w = W; c.vp_h = H;
    c.color_write_enable = 0xF;
    c.vs_code = g_vs_t2; c.vs_len = (int)(sizeof(g_vs_t2) / 4);
    c.ps_code = g_ps_t2; c.ps_len = (int)(sizeof(g_ps_t2) / 4);
    c.streams[0].base = (const uint8_t *)vb;
    c.streams[0].stride = (int)sizeof(vb[0]);
    c.elements[0].stream = 0; c.elements[0].offset = 0; c.elements[0].type = 3;
    c.elements[0].usage = 0; c.elements[0].usage_index = 0;
    c.elements[1].stream = 0; c.elements[1].offset = 16; c.elements[1].type = 1;
    c.elements[1].usage = 5; c.elements[1].usage_index = 0;
    c.elements[2].stream = 0; c.elements[2].offset = 24; c.elements[2].type = 3;
    c.elements[2].usage = 5; c.elements[2].usage_index = 1;
    c.element_count = 3;
    c.tex[0].data = (const uint8_t *)texdata;
    c.tex[0].width = 2; c.tex[0].height = 2; c.tex[0].pitch = 8; c.tex[0].format = 21;
    c.tex[0].addr_u = 0; c.tex[0].addr_v = 0;

    CHECK_EQ_U32((uint32_t)sw_rast_draw(&c, 5 /* strip */, 2, NULL, 0), 0u);
    CHECK(c.stat_fast >= 1);
    CHECK_EQ_U32((uint32_t)c.stat_pixels, 64u);
    /* red texel 0xFF x 0.5 -> 0x80 */
    CHECK((rt[0] >> 16 & 0xFFu) == 0x80u || (rt[0] >> 16 & 0xFFu) == 0x7Fu);
}

TEST_CASE(test_sw_rast_classify)
{
    CHECK_EQ_U32((uint32_t)sw_rast_ps_classify(g_ps, (int)(sizeof(g_ps) / 4)),
                 (uint32_t)SW_PS_TEX);
}

TEST_CASE(test_sw_rast_textured_quad_alpha_scissor)
{
    enum { W = 8, H = 8 };
    uint32_t rt[W * H];
    uint32_t texdata[4] = {
        0xFFFF0000u, /* 0,0 red   */
        0xFF00FF00u, /* 1,0 green */
        0xFF0000FFu, /* 0,1 blue  */
        0xFFFFFFFFu  /* 1,1 white */
    };
    test_vertex vb[4];
    sw_rast_context c;
    unsigned char seen[128];

    /* clip-space quad covering the whole 8x8 target */
    vb[0].x = -1.0f; vb[0].y = -1.0f; vb[0].z = 0.0f; vb[0].w = 1.0f;
    vb[0].u = 0.0f; vb[0].v = 0.0f;
    vb[1].x = 1.0f; vb[1].y = -1.0f; vb[1].z = 0.0f; vb[1].w = 1.0f;
    vb[1].u = 1.0f; vb[1].v = 0.0f;
    vb[2].x = 1.0f; vb[2].y = 1.0f; vb[2].z = 0.0f; vb[2].w = 1.0f;
    vb[2].u = 1.0f; vb[2].v = 1.0f;
    vb[3].x = -1.0f; vb[3].y = 1.0f; vb[3].z = 0.0f; vb[3].w = 1.0f;
    vb[3].u = 0.0f; vb[3].v = 1.0f;

    memset(rt, 0, sizeof(rt));
    memset(&c, 0, sizeof(c));
    c.rt = (uint8_t *)rt;
    c.rt_width = W;
    c.rt_height = H;
    c.rt_pitch = W * 4;
    c.rt_format = 21;
    c.vp_x = 0; c.vp_y = 0; c.vp_w = W; c.vp_h = H;
    c.scissor_enable = 1;
    c.sc_left = 0; c.sc_top = 0; c.sc_right = 4; c.sc_bottom = H;
    c.blend_enable = 1;
    c.src_blend = 5;   /* D3DBLEND_SRCALPHA */
    c.dest_blend = 6;  /* D3DBLEND_INVSRCALPHA */
    c.blend_op = 1;    /* ADD */
    c.color_write_enable = 0xF;
    c.vs_code = g_vs;
    c.vs_len = (int)(sizeof(g_vs) / 4);
    c.ps_code = g_ps;
    c.ps_len = (int)(sizeof(g_ps) / 4);
    c.streams[0].base = (const uint8_t *)vb;
    c.streams[0].stride = (int)sizeof(test_vertex);
    c.elements[0].stream = 0;
    c.elements[0].offset = 0;
    c.elements[0].type = 3;      /* FLOAT4 */
    c.elements[0].usage = 0;     /* POSITION */
    c.elements[0].usage_index = 0;
    c.elements[1].stream = 0;
    c.elements[1].offset = 16;
    c.elements[1].type = 1;      /* FLOAT2 */
    c.elements[1].usage = 5;     /* TEXCOORD */
    c.elements[1].usage_index = 0;
    c.element_count = 2;
    c.tex[0].data = (const uint8_t *)texdata;
    c.tex[0].width = 2;
    c.tex[0].height = 2;
    c.tex[0].pitch = 8;
    c.tex[0].format = 21;
    c.tex[0].addr_u = 0; /* wrap */
    c.tex[0].addr_v = 0;
    c.tex[0].min_filter = 0; /* point */
    c.tex[0].mag_filter = 0;

    CHECK_EQ_U32((uint32_t)sw_rast_draw(&c, 5 /* triangle strip */, 2, NULL, 0),
                 0u);
    CHECK(c.stat_triangles >= 2);
    /* 1:1 coverage: every scissor pixel (x 0..3, y 0..7 including the
     * bottom/right edges) must be shaded exactly once */
    CHECK_EQ_U32((uint32_t)c.stat_pixels, 32u);
    CHECK(rt[0] != 0u);
    CHECK(rt[3 + 7 * W] != 0u);
    CHECK_EQ_U32(rt[4 + 7 * W], 0u);
    /* scissor: columns 4..7 untouched */
    CHECK_EQ_U32(rt[5 + 3 * W], 0u);
    /* clip-space y is flipped: screen bottom (y=7) has texcoord v=0 and
     * screen top (y=0) has v=1.  Pixel (2,2): u=0.375, v=0.625 -> texel
     * (0,1) = blue; pixel (2,5): v=0.25 -> texel (0,0) = red. */
    CHECK(rt[2 + 2 * W] != 0u);
    CHECK_EQ_U32(rt[2 + 2 * W] & 0xFFu, 0xFFu);            /* blue */
    CHECK_EQ_U32(rt[2 + 5 * W] >> 16 & 0xFFu, 0xFFu);      /* red */

    memset(seen, 0, sizeof(seen));
    CHECK(sw_rast_collect_opcodes(g_ps, (int)(sizeof(g_ps) / 4),
                                  (unsigned char *)seen) > 0);
    CHECK(seen[66] != 0); /* texld */
}
