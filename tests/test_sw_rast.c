/*
 * tests/test_sw_rast.c - unit tests for the portable software rasterizer
 * (umd/sw_rast.c): vs_2_0 + ps_2_0 textured quad with alpha blending and
 * scissor, run under ASan/UBSan by scripts/build_and_test.sh.
 */
#include "framework.h"

#include "../umd/sw_rast.h"

#include <string.h>
#include <stdio.h>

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


/* Helper: build a ps_2_0 program matching the Aero Glass 8-tap blur
 * signature (8 mov, 8 texld, mul, 7 mad, mov, mov) with weights in c0..c7. */
static int build_blur_ps(uint32_t *out, int glass)
{
    static const int wreg[8] = { 1, 0, 2, 3, 4, 5, 6, 7 };
    int n = 0, i;
    /* def c8 = (1,0,0,0) */
    out[n++] = (5u << 24) | 0x51u;
    out[n++] = P_CONST(8);
    out[n++] = 0x3F800000u; out[n++] = 0; out[n++] = 0; out[n++] = 0;
    /* dcl t1..t4, dcl_2d s0 */
    for (i = 1; i <= 4; i++) { out[n++] = I_DCL(2); out[n++] = P_TEXREG(i); out[n++] = 0; }
    out[n++] = I_DCL(2); out[n++] = P_SAMPLER(0); out[n++] = 0;
    /* 8 movs: r0.x=t1.z r0.y=t1.w r1.x=t2.z r1.y=t2.w ... */
    for (i = 1; i <= 4; i++) {
        out[n++] = I_MOV(2); out[n++] = P_TEMP(i - 1) | 0x00010000u;
        out[n++] = P_TEXREG(i) | 0x00AA0000u;              /* .zzzz */
        out[n++] = I_MOV(2); out[n++] = P_TEMP(i - 1) | 0x00020000u;
        out[n++] = P_TEXREG(i) | 0x00FF0000u;              /* .wwww */
    }
    /* 8 texlds */
    out[n++] = I_TEX(3); out[n++] = P_TEMP(0) | 0x000F0000u;
    out[n++] = P_TEXREG(0) | SWZ_ID; out[n++] = P_SAMPLER(0);
    out[n++] = I_TEX(3); out[n++] = P_TEMP(4) | 0x000F0000u;
    out[n++] = P_TEXREG(1) | SWZ_ID; out[n++] = P_SAMPLER(0);
    out[n++] = I_TEX(3); out[n++] = P_TEMP(5) | 0x000F0000u;
    out[n++] = P_TEXREG(2) | SWZ_ID; out[n++] = P_SAMPLER(0);
    out[n++] = I_TEX(3); out[n++] = P_TEMP(1) | 0x000F0000u;
    out[n++] = P_TEMP(1) | SWZ_ID; out[n++] = P_SAMPLER(0);
    out[n++] = I_TEX(3); out[n++] = P_TEMP(6) | 0x000F0000u;
    out[n++] = P_TEXREG(3) | SWZ_ID; out[n++] = P_SAMPLER(0);
    out[n++] = I_TEX(3); out[n++] = P_TEMP(2) | 0x000F0000u;
    out[n++] = P_TEMP(2) | SWZ_ID; out[n++] = P_SAMPLER(0);
    out[n++] = I_TEX(3); out[n++] = P_TEMP(7) | 0x000F0000u;
    out[n++] = P_TEXREG(4) | SWZ_ID; out[n++] = P_SAMPLER(0);
    out[n++] = I_TEX(3); out[n++] = P_TEMP(3) | 0x000F0000u;
    out[n++] = P_TEMP(3) | SWZ_ID; out[n++] = P_SAMPLER(0);
    /* mul r0.xyz, r0, c1 */
    out[n++] = I_MUL(3); out[n++] = P_TEMP(0) | 0x00070000u;
    out[n++] = P_TEMP(0) | SWZ_ID; out[n++] = P_CONST(1) | SWZ_ID;
    /* 7 mads: c0*r4, c2*r5, c3*r1, c4*r6, c5*r2, c6*r7, c7*r3 */
    for (i = 0; i < 7; i++) {
        int r = (i == 0) ? 4 : (i == 1) ? 5 : (i == 2) ? 1 : (i == 3) ? 6 :
                (i == 4) ? 2 : (i == 5) ? 7 : 3;
        out[n++] = (4u << 24) | 4u; /* MAD */
        out[n++] = P_TEMP(0) | 0x00070000u;
        out[n++] = P_CONST(wreg[i]) | SWZ_ID;
        out[n++] = P_TEMP(r) | SWZ_ID;
        out[n++] = P_TEMP(0) | SWZ_ID;
    }
    if (glass) {
        /* mul r0.w, r0.yyyy, c11.x ; mad r0.w, r0.xxxx, c11.y, r0.w ;
         * mad r0.w, r0.zzzz, c11.z, r0.w */
        out[n++] = I_MUL(3); out[n++] = P_TEMP(0) | 0x00080000u;
        out[n++] = P_TEMP(0) | 0x00550000u; out[n++] = P_CONST(11) | 0x00E40000u;
        out[n++] = (4u << 24) | 4u; out[n++] = P_TEMP(0) | 0x00080000u;
        out[n++] = P_TEMP(0) | 0x00000000u; out[n++] = P_CONST(11) | 0x00550000u;
        out[n++] = P_TEMP(0) | 0x00FF0000u;
        out[n++] = (4u << 24) | 4u; out[n++] = P_TEMP(0) | 0x00080000u;
        out[n++] = P_TEMP(0) | 0x00AA0000u; out[n++] = P_CONST(11) | 0x00AA0000u;
        out[n++] = P_TEMP(0) | 0x00FF0000u;
        /* mul r0.xyz, r0, c9 ; mad r0.xyz, r0.wwww, c8, r0 ; add r0.xyz, r0, c10 */
        out[n++] = I_MUL(3); out[n++] = P_TEMP(0) | 0x00070000u;
        out[n++] = P_TEMP(0) | SWZ_ID; out[n++] = P_CONST(9) | SWZ_ID;
        out[n++] = (4u << 24) | 4u; out[n++] = P_TEMP(0) | 0x00070000u;
        out[n++] = P_TEMP(0) | 0x00FF0000u; out[n++] = P_CONST(8) | SWZ_ID;
        out[n++] = P_TEMP(0) | SWZ_ID;
        out[n++] = (3u << 24) | 2u; out[n++] = P_TEMP(0) | 0x00070000u;
        out[n++] = P_TEMP(0) | SWZ_ID; out[n++] = P_CONST(10) | SWZ_ID;
        /* mov r0.w, c11.w */
        out[n++] = I_MOV(2); out[n++] = P_TEMP(0) | 0x00080000u;
        out[n++] = P_CONST(11) | 0x00FF0000u;
    } else {
        /* mov r0.w, c8.x */
        out[n++] = I_MOV(2); out[n++] = P_TEMP(0) | 0x00080000u;
        out[n++] = P_CONST(8) | 0x00000000u;
    }
    out[n++] = I_MOV(2); out[n++] = P_COLOROUT(0) | 0x000F0000u;
    out[n++] = P_TEMP(0) | SWZ_ID;
    out[n++] = I_END;
    return n;
}

static void sw_test_blur(int glass, int vs_t1)
{
    enum { W = 8, H = 8 };
    uint32_t rt[W * H];
    uint32_t texdata[4] = { 0xFF3366CCu, 0xFFCC6633u, 0xFF11AA55u, 0xFFFFFFFFu };
    uint32_t ps[512];
    int pslen = build_blur_ps(ps, glass);
    test_vertex vb[4];
    sw_rast_context c;
    int i;

    for (i = 0; i < 4; i++) {
        memset(&vb[i], 0, sizeof(vb[i]));
        vb[i].z = 0.0f; vb[i].w = 1.0f;
        vb[i].u = 0.5f; vb[i].v = 0.5f; /* centre texel (1,1) = white */
    }
    vb[0].x = -1; vb[0].y = -1; vb[1].x = 1; vb[1].y = -1;
    vb[2].x = 1;  vb[2].y = 1;  vb[3].x = -1; vb[3].y = 1;
    memset(rt, 0, sizeof(rt));
    memset(&c, 0, sizeof(c));
    c.rt = (uint8_t *)rt; c.rt_width = W; c.rt_height = H;
    c.rt_pitch = W * 4; c.rt_format = 21;
    c.vp_x = 0; c.vp_y = 0; c.vp_w = W; c.vp_h = H;
    c.color_write_enable = 0xF;
    c.vs_code = vs_t1 ? g_vs_t1 : g_vs;
    c.vs_len = (int)((vs_t1 ? sizeof(g_vs_t1) : sizeof(g_vs)) / 4);
    c.ps_code = ps; c.ps_len = pslen;
    c.streams[0].base = (const uint8_t *)vb;
    c.streams[0].stride = (int)sizeof(test_vertex);
    c.elements[0].stream = 0; c.elements[0].offset = 0; c.elements[0].type = 3;
    c.elements[0].usage = 0; c.elements[0].usage_index = 0;
    c.elements[1].stream = 0; c.elements[1].offset = 16; c.elements[1].type = 1;
    c.elements[1].usage = 5; c.elements[1].usage_index = 0;
    c.element_count = 2;
    c.tex[0].data = (const uint8_t *)texdata;
    c.tex[0].width = 2; c.tex[0].height = 2; c.tex[0].pitch = 8; c.tex[0].format = 21;
    c.tex[0].addr_u = 2; c.tex[0].addr_v = 2; /* clamp: fixed-point blur loop */
    for (i = 0; i < 8; i++) {
        int k = (i == 0) ? 1 : i; /* wreg: index0->c1, others->c{i} */
        c.ps_const[k][0] = 0.125f; c.ps_const[k][1] = 0.125f;
        c.ps_const[k][2] = 0.125f; c.ps_const[k][3] = 0.125f;
    }
    c.ps_const[8][0] = 1.0f;
    /* 604B uses mul r0.xyz, r0, c9.x: only c9.x matters (y/z are 0) */
    c.ps_const[9][0] = 0.6f; c.ps_const[9][1] = 0.0f; c.ps_const[9][2] = 0.0f;
    c.ps_const[10][0] = 0.0f; c.ps_const[10][1] = 0.0f; c.ps_const[10][2] = 0.0f;
    c.ps_const[11][0] = 0.7152f; c.ps_const[11][1] = 0.2126f;
    c.ps_const[11][2] = 0.0722f; c.ps_const[11][3] = 1.0f;

    CHECK_EQ_U32((uint32_t)sw_rast_draw(&c, 5, 2, NULL, 0), 0u);
    CHECK(c.stat_fast > 0);                 /* blur fast path used */
    CHECK_EQ_U32((uint32_t)c.stat_pixels, 64u);
    /* tap0 (c1=1/8) samples t0=(0.5,0.5) -> texel (1,1)=white; tap1 uses
     * c0=0 (not set in the test) and taps 2..7 (c2..c6=1/8, c7 unset) read
     * t1..t4=(0,0) -> texel (0,0)=0x3366CC */
    /* all taps read t1..t4 = (0,0) -> texel (0,0) = 0x3366CC (weight 7*1/8) */
    if (vs_t1 && !glass) {
        /* VS writes oT1 = (0.5,0.5): tap0 = t1.zw and tap1 = t1.xy both
         * read the white texel; a wrong tap0 = t0.xy would give 0xFF2C59B2 */
        CHECK_EQ_U32(rt[0], 0xFF2861A3u);
    } else if (!glass) {
        CHECK_EQ_U32(rt[0], 0xFF2C59B2u);
    } else {
        /* luma = 86; rgb = rgb*c9.x(0.6) + luma*c8(1,0,0) */
        CHECK_EQ_U32(rt[0], 0xFF70356Bu);
    }
}
TEST_CASE(test_sw_rast_blur8) { sw_test_blur(0, 0); }
TEST_CASE(test_sw_rast_blur8_glass) { sw_test_blur(1, 0); }
TEST_CASE(test_sw_rast_blur8_tap0_t1zw) { sw_test_blur(0, 1); }


/* ---- preview.109: quad validation regression tests ---- */
static void sw_render(uint32_t *rt, int W, int H, const uint32_t *vs, int vslen,
                      const uint32_t *ps, int pslen, const void *vb,
                      const sw_rast_element *els, int nels, int stride,
                      const uint32_t *texdata, int tw, int th,
                      const uint32_t *idx, int ptype, int pcount,
                      unsigned long *stat_fast, unsigned long *stat_px,
                      int blend_on, int src_blend, int dest_blend)
{
    sw_rast_context c;
    memset(rt, 0, (size_t)W * (size_t)H * 4u);
    memset(&c, 0, sizeof(c));
    c.rt = (uint8_t *)rt; c.rt_width = W; c.rt_height = H;
    c.rt_pitch = W * 4; c.rt_format = 21;
    c.vp_x = 0; c.vp_y = 0; c.vp_w = W; c.vp_h = H;
    c.color_write_enable = 0xF;
    c.blend_enable = blend_on ? 1 : 0;
    c.src_blend = src_blend;
    c.dest_blend = dest_blend;
    c.vs_code = vs; c.vs_len = vslen;
    c.ps_code = ps; c.ps_len = pslen;
    c.streams[0].base = (const uint8_t *)vb;
    c.streams[0].stride = stride;
    memcpy(c.elements, els, sizeof(sw_rast_element) * (size_t)nels);
    c.element_count = nels;
    if (texdata != NULL) {
        c.tex[0].data = (const uint8_t *)texdata;
        c.tex[0].width = tw; c.tex[0].height = th;
        c.tex[0].pitch = tw * 4; c.tex[0].format = 21;
        c.tex[0].addr_u = 0; c.tex[0].addr_v = 0;
    }
    sw_rast_draw(&c, ptype, pcount, idx, 0);
    if (stat_fast != NULL) *stat_fast = c.stat_fast;
    if (stat_px != NULL) *stat_px = c.stat_pixels;
}

static int sw_max_diff(const uint32_t *a, const uint32_t *b, int n)
{
    int i, mx = 0;
    for (i = 0; i < n; i++) {
        int ch;
        for (ch = 0; ch < 4; ch++) {
            int d = (int)((a[i] >> (ch * 8)) & 0xFFu) -
                    (int)((b[i] >> (ch * 8)) & 0xFFu);
            if (d < 0) d = -d;
            if (d > mx) mx = d;
        }
    }
    return mx;
}

static void sw_set_vertex(test_vertex *v, float ndc_x, float ndc_y, float u, float v2)
{
    memset(v, 0, sizeof(*v));
    v->x = ndc_x; v->y = ndc_y; v->z = 0.0f; v->w = 1.0f;
    v->u = u; v->v = v2;
}

TEST_CASE(test_sw_rast_unrelated_triangles_not_merged)
{
    enum { W = 8, H = 8 };
    uint32_t rt[W * H], ref[W * H];
    uint32_t tex[4] = { 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFFFFu };
    test_vertex vb[6];
    sw_rast_element els[2];
    unsigned long fast = 0, px = 0;
    int i;
    /* two separate triangles: (0,0)-(3,0)-(0,3) and (6,6)-(8,6)-(8,8) */
    sw_set_vertex(&vb[0], -1.0f, 1.0f, 0.0f, 0.0f);
    sw_set_vertex(&vb[1], -0.25f, 1.0f, 1.0f, 0.0f);
    sw_set_vertex(&vb[2], -1.0f, 0.25f, 0.0f, 1.0f);
    sw_set_vertex(&vb[3], 0.5f, -0.5f, 0.0f, 0.0f);
    sw_set_vertex(&vb[4], 1.0f, -0.5f, 1.0f, 0.0f);
    sw_set_vertex(&vb[5], 1.0f, -1.0f, 1.0f, 1.0f);
    memset(els, 0, sizeof(els));
    els[0].stream = 0; els[0].offset = 0; els[0].type = 3; els[0].usage = 0; els[0].usage_index = 0;
    els[1].stream = 0; els[1].offset = 16; els[1].type = 1; els[1].usage = 5; els[1].usage_index = 0;
    sw_render(rt, W, H, g_vs, (int)(sizeof(g_vs) / 4), g_ps, (int)(sizeof(g_ps) / 4),
              vb, els, 2, (int)sizeof(test_vertex), tex, 2, 2, NULL, 4, 2, &fast, &px,
              0, 2, 6);
    sw_rast_no_fast_override = 1;
    sw_render(ref, W, H, g_vs, (int)(sizeof(g_vs) / 4), g_ps, (int)(sizeof(g_ps) / 4),
              vb, els, 2, (int)sizeof(test_vertex), tex, 2, 2, NULL, 4, 2, NULL, NULL,
              0, 2, 6);
    sw_rast_no_fast_override = 0;
    /* the gap between the triangles must stay untouched */
    CHECK_EQ_U32(rt[5 + 2 * W], 0u);
    CHECK_EQ_U32(rt[3 + 4 * W], 0u);
    CHECK(rt[1 + 1 * W] != 0u);
    CHECK(rt[7 + 7 * W] != 0u);
    /* normal result must equal the float reference */
    CHECK(sw_max_diff(rt, ref, W * H) <= 2);
    (void)i; (void)fast; (void)px;
}

TEST_CASE(test_sw_rast_rotated_uv_quad_rejected)
{
    enum { W = 8, H = 8 };
    uint32_t rt[W * H], ref[W * H];
    uint32_t tex[4] = { 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFFFFu };
    test_vertex vb[4];
    sw_rast_element els[2];
    /* strip TL, TR, BL, BR with u varying along y and v along x */
    sw_set_vertex(&vb[0], -1.0f, 1.0f, 0.0f, 0.0f);   /* TL u=0 v=0 */
    sw_set_vertex(&vb[1], 1.0f, 1.0f, 0.0f, 1.0f);    /* TR u=0 v=1 */
    sw_set_vertex(&vb[2], -1.0f, -1.0f, 1.0f, 0.0f);  /* BL u=1 v=0 */
    sw_set_vertex(&vb[3], 1.0f, -1.0f, 1.0f, 1.0f);   /* BR u=1 v=1 */
    memset(els, 0, sizeof(els));
    els[0].stream = 0; els[0].offset = 0; els[0].type = 3; els[0].usage = 0; els[0].usage_index = 0;
    els[1].stream = 0; els[1].offset = 16; els[1].type = 1; els[1].usage = 5; els[1].usage_index = 0;
    sw_render(rt, W, H, g_vs, (int)(sizeof(g_vs) / 4), g_ps, (int)(sizeof(g_ps) / 4),
              vb, els, 2, (int)sizeof(test_vertex), tex, 2, 2, NULL, 5, 2, NULL, NULL,
              0, 2, 6);
    sw_rast_no_fast_override = 1;
    sw_render(ref, W, H, g_vs, (int)(sizeof(g_vs) / 4), g_ps, (int)(sizeof(g_ps) / 4),
              vb, els, 2, (int)sizeof(test_vertex), tex, 2, 2, NULL, 5, 2, NULL, NULL,
              0, 2, 6);
    sw_rast_no_fast_override = 0;
    CHECK(sw_max_diff(rt, ref, W * H) <= 2);
    /* u = y/8 -> texel column, v = x/8 -> texel row:
     * texdata[row*2 + col] with row = x>>2, col = y>>2 */
    CHECK_EQ_U32(rt[2 + 2 * W], tex[0]); /* red   */
    CHECK_EQ_U32(rt[6 + 2 * W], tex[2]); /* blue  */
    CHECK_EQ_U32(rt[2 + 6 * W], tex[1]); /* green */
    CHECK_EQ_U32(rt[6 + 6 * W], tex[3]); /* white */
}

TEST_CASE(test_sw_rast_broken_br_uv_quad_rejected)
{
    enum { W = 8, H = 8 };
    uint32_t rt[W * H], ref[W * H];
    uint32_t tex[4] = { 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFFFFu };
    test_vertex vb[4];
    sw_rast_element els[2];
    sw_set_vertex(&vb[0], -1.0f, 1.0f, 0.0f, 0.0f);
    sw_set_vertex(&vb[1], 1.0f, 1.0f, 1.0f, 0.0f);
    sw_set_vertex(&vb[2], -1.0f, -1.0f, 0.0f, 1.0f);
    sw_set_vertex(&vb[3], 1.0f, -1.0f, 1.0f, 0.3f); /* BR v broken (was 1.0) */
    memset(els, 0, sizeof(els));
    els[0].stream = 0; els[0].offset = 0; els[0].type = 3; els[0].usage = 0; els[0].usage_index = 0;
    els[1].stream = 0; els[1].offset = 16; els[1].type = 1; els[1].usage = 5; els[1].usage_index = 0;
    sw_render(rt, W, H, g_vs, (int)(sizeof(g_vs) / 4), g_ps, (int)(sizeof(g_ps) / 4),
              vb, els, 2, (int)sizeof(test_vertex), tex, 2, 2, NULL, 5, 2, NULL, NULL,
              0, 2, 6);
    sw_rast_no_fast_override = 1;
    sw_render(ref, W, H, g_vs, (int)(sizeof(g_vs) / 4), g_ps, (int)(sizeof(g_ps) / 4),
              vb, els, 2, (int)sizeof(test_vertex), tex, 2, 2, NULL, 5, 2, NULL, NULL,
              0, 2, 6);
    sw_rast_no_fast_override = 0;
    CHECK(sw_max_diff(rt, ref, W * H) <= 2);
}

TEST_CASE(test_sw_rast_light_tri_gradient_t2)
{
    enum { W = 8, H = 8 };
    struct gv { float x, y, z, w, u, v, r, g, b, a; };
    struct gv vb[3];
    uint32_t rt[W * H], ref[W * H];
    uint32_t tex[4] = { 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFFFFu };
    sw_rast_element els[3];
    int i;
    for (i = 0; i < 3; i++) {
        memset(&vb[i], 0, sizeof(vb[i]));
        vb[i].w = 1.0f;
    }
    /* one triangle with per-vertex t2 colour (gradient) */
    vb[0].x = -1.0f; vb[0].y = 1.0f; vb[0].u = 0.0f; vb[0].v = 0.0f;
    vb[0].r = 1.0f; vb[0].g = 0.0f; vb[0].b = 0.0f; vb[0].a = 1.0f;
    vb[1].x = 1.0f; vb[1].y = 1.0f; vb[1].u = 1.0f; vb[1].v = 0.0f;
    vb[1].r = 0.0f; vb[1].g = 1.0f; vb[1].b = 0.0f; vb[1].a = 1.0f;
    vb[2].x = 1.0f; vb[2].y = -1.0f; vb[2].u = 1.0f; vb[2].v = 1.0f;
    vb[2].r = 0.0f; vb[2].g = 0.0f; vb[2].b = 1.0f; vb[2].a = 1.0f;
    memset(els, 0, sizeof(els));
    els[0].stream = 0; els[0].offset = 0; els[0].type = 3; els[0].usage = 0; els[0].usage_index = 0;
    els[1].stream = 0; els[1].offset = 16; els[1].type = 1; els[1].usage = 5; els[1].usage_index = 0;
    els[2].stream = 0; els[2].offset = 24; els[2].type = 3; els[2].usage = 5; els[2].usage_index = 1;
    sw_render(rt, W, H, g_vs_t2, (int)(sizeof(g_vs_t2) / 4), g_ps_t2,
              (int)(sizeof(g_ps_t2) / 4), vb, els, 3, (int)sizeof(vb[0]),
              tex, 2, 2, NULL, 4, 1, NULL, NULL, 0, 2, 6);
    sw_rast_no_fast_override = 1;
    sw_render(ref, W, H, g_vs_t2, (int)(sizeof(g_vs_t2) / 4), g_ps_t2,
              (int)(sizeof(g_ps_t2) / 4), vb, els, 3, (int)sizeof(vb[0]),
              tex, 2, 2, NULL, 4, 1, NULL, NULL, 0, 2, 6);
    sw_rast_no_fast_override = 0;
    CHECK(sw_max_diff(rt, ref, W * H) <= 2);
}


TEST_CASE(test_sw_rast_scaled_quad_fast_vs_float)
{
    enum { W = 32, H = 24 };
    uint32_t rt[W * H], ref[W * H];
    uint32_t tex[64];
    test_vertex vb[4];
    sw_rast_element els[2];
    unsigned long fast = 0, px = 0;
    int i;
    /* 8x8 texture with a bright horizontal/vertical pattern */
    for (i = 0; i < 64; i++) {
        uint32_t r = (uint32_t)((i & 7) * 32);
        uint32_t g = (uint32_t)(((i >> 3) & 7) * 32);
        uint32_t b = ((i & 7) == ((i >> 3) & 7)) ? 255u : 0u;
        tex[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    /* full 32x24 quad, uv 0..1 */
    /* slight uv offset so no pixel lands exactly on a texel boundary */
    sw_set_vertex(&vb[0], -1.0f, 1.0f, 0.03f, 0.03f);
    sw_set_vertex(&vb[1], 1.0f, 1.0f, 0.97f, 0.03f);
    sw_set_vertex(&vb[2], -1.0f, -1.0f, 0.03f, 0.97f);
    sw_set_vertex(&vb[3], 1.0f, -1.0f, 0.97f, 0.97f);
    memset(els, 0, sizeof(els));
    els[0].stream = 0; els[0].offset = 0; els[0].type = 3; els[0].usage = 0; els[0].usage_index = 0;
    els[1].stream = 0; els[1].offset = 16; els[1].type = 1; els[1].usage = 5; els[1].usage_index = 0;
    /* blend off */
    sw_render(rt, W, H, g_vs, (int)(sizeof(g_vs) / 4), g_ps, (int)(sizeof(g_ps) / 4),
              vb, els, 2, (int)sizeof(test_vertex), tex, 8, 8, NULL, 5, 2,
              &fast, &px, 0, 2, 6);
    sw_rast_no_fast_override = 1;
    sw_render(ref, W, H, g_vs, (int)(sizeof(g_vs) / 4), g_ps, (int)(sizeof(g_ps) / 4),
              vb, els, 2, (int)sizeof(test_vertex), tex, 8, 8, NULL, 5, 2,
              NULL, NULL, 0, 2, 6);
    sw_rast_no_fast_override = 0;
    CHECK(fast >= 1);
    CHECK(sw_max_diff(rt, ref, W * H) <= 2);
    /* the texture row must be constant along x: pixel (x, y) samples
     * texel (x*8/32, y*8/24); horizontal pattern varies only with x */
    for (i = 0; i < W; i++) {
        CHECK(rt[i] == ref[i]);
    }
    (void)px;
}

TEST_CASE(test_sw_rast_scaled_quad_blend_t2_fast_vs_float)
{
    enum { W = 32, H = 24 };
    struct gv { float x, y, z, w, u, v, r, g, b, a; };
    struct gv vb[4];
    uint32_t rt[W * H], ref[W * H];
    uint32_t tex[64];
    sw_rast_element els[3];
    unsigned long fast = 0;
    int i;
    for (i = 0; i < 64; i++) {
        uint32_t r = (uint32_t)((i & 7) * 32);
        uint32_t g = (uint32_t)(((i >> 3) & 7) * 32);
        uint32_t b = ((i & 7) == ((i >> 3) & 7)) ? 255u : 0u;
        tex[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    for (i = 0; i < 4; i++) {
        memset(&vb[i], 0, sizeof(vb[i]));
        vb[i].w = 1.0f;
        vb[i].r = 0.6f; vb[i].g = 0.6f; vb[i].b = 0.6f; vb[i].a = 0.6f;
    }
    vb[0].x = -1.0f; vb[0].y = 1.0f; vb[0].u = 0.03f; vb[0].v = 0.03f;
    vb[1].x = 1.0f; vb[1].y = 1.0f; vb[1].u = 0.97f; vb[1].v = 0.03f;
    vb[2].x = -1.0f; vb[2].y = -1.0f; vb[2].u = 0.03f; vb[2].v = 0.97f;
    vb[3].x = 1.0f; vb[3].y = -1.0f; vb[3].u = 0.97f; vb[3].v = 0.97f;
    memset(els, 0, sizeof(els));
    els[0].stream = 0; els[0].offset = 0; els[0].type = 3; els[0].usage = 0; els[0].usage_index = 0;
    els[1].stream = 0; els[1].offset = 16; els[1].type = 1; els[1].usage = 5; els[1].usage_index = 0;
    els[2].stream = 0; els[2].offset = 24; els[2].type = 3; els[2].usage = 5; els[2].usage_index = 1;
    /* 88B tex*t2 with premultiplied blend ONE/INVSRCALPHA */
    sw_render(rt, W, H, g_vs_t2, (int)(sizeof(g_vs_t2) / 4), g_ps_t2,
              (int)(sizeof(g_ps_t2) / 4), vb, els, 3, (int)sizeof(vb[0]),
              tex, 8, 8, NULL, 5, 2, &fast, NULL, 1, 2, 6);
    sw_rast_no_fast_override = 1;
    sw_render(ref, W, H, g_vs_t2, (int)(sizeof(g_vs_t2) / 4), g_ps_t2,
              (int)(sizeof(g_ps_t2) / 4), vb, els, 3, (int)sizeof(vb[0]),
              tex, 8, 8, NULL, 5, 2, NULL, NULL, 1, 2, 6);
    sw_rast_no_fast_override = 0;
    CHECK(fast >= 1);
    {
        int x2, y2, bad = 0;
        for (y2 = 0; y2 < H; y2++) {
            for (x2 = 0; x2 < W; x2++) {
                float dg = (float)(x2 + 0.5f) / (float)W +
                           (float)(y2 + 0.5f) / (float)H - 1.0f;
                int ch;
                if (dg < 0) dg = -dg;
                if (dg < 0.05f) continue; /* diagonal between the 2 triangles */
                for (ch = 0; ch < 4; ch++) {
                    int dd = (int)((rt[x2 + y2 * W] >> (ch * 8)) & 0xFFu) -
                             (int)((ref[x2 + y2 * W] >> (ch * 8)) & 0xFFu);
                    if (dd < 0) dd = -dd;
                    if (dd > 2) bad++;
                }
            }
        }
        CHECK(bad == 0);
    }
}


/* ps_2_0 (112-byte DWM style): def c1=(1,0,0,0); dcl t1; dcl_2d s0;
 * texld r0, t1, s0; mov r0.w, c1.x; mul r0, r0, c0.wwww; mov oC0, r0; end */
static const uint32_t g_ps_112[] = {
    (5u << 24) | 0x51u, P_CONST(1), 0x3F800000u, 0u, 0u, 0u,
    I_DCL(2), P_TEXREG(1), 0x00000000u,
    I_DCL(2), P_SAMPLER(0), 0x00000000u,
    I_TEX(3), P_TEMP(0) | 0x000F0000u, P_TEXREG(1) | SWZ_ID, P_SAMPLER(0),
    I_MOV(2), P_TEMP(0) | 0x00080000u, P_CONST(1),
    I_MUL(3), P_TEMP(0) | 0x000F0000u, P_TEMP(0) | SWZ_ID,
    P_CONST(0) | 0x00FF0000u,
    I_MOV(2), P_COLOROUT(0) | 0x000F0000u, P_TEMP(0) | SWZ_ID,
    I_END
};

TEST_CASE(test_sw_rast_fast_112b_mul_wwww)
{
    enum { W = 8, H = 8 };
    uint32_t rt[W * H], ref[W * H];
    uint32_t tex[4] = { 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFFFFu };
    test_vertex vb[4];
    sw_rast_element els[2];
    sw_rast_context c;
    unsigned long fast = 0;
    int i;
    sw_set_vertex(&vb[0], -1.0f, 1.0f, 0.0f, 0.0f);
    sw_set_vertex(&vb[1], 1.0f, 1.0f, 1.0f, 0.0f);
    sw_set_vertex(&vb[2], -1.0f, -1.0f, 0.0f, 1.0f);
    sw_set_vertex(&vb[3], 1.0f, 1.0f + 0.0f, 1.0f, 1.0f);
    sw_set_vertex(&vb[2], -1.0f, -1.0f, 0.0f, 1.0f);
    sw_set_vertex(&vb[3], 1.0f, -1.0f, 1.0f, 1.0f);
    memset(els, 0, sizeof(els));
    els[0].stream = 0; els[0].offset = 0; els[0].type = 3; els[0].usage = 0; els[0].usage_index = 0;
    els[1].stream = 0; els[1].offset = 16; els[1].type = 1; els[1].usage = 5; els[1].usage_index = 0;
    memset(&c, 0, sizeof(c));
    c.rt = (uint8_t *)rt; c.rt_width = W; c.rt_height = H;
    c.rt_pitch = W * 4; c.rt_format = 21;
    c.vp_x = 0; c.vp_y = 0; c.vp_w = W; c.vp_h = H;
    c.color_write_enable = 0xF;
    c.vs_code = g_vs_t1; c.vs_len = (int)(sizeof(g_vs_t1) / 4);
    c.ps_code = g_ps_112; c.ps_len = (int)(sizeof(g_ps_112) / 4);
    c.streams[0].base = (const uint8_t *)vb;
    c.streams[0].stride = (int)sizeof(test_vertex);
    memcpy(c.elements, els, sizeof(els));
    c.element_count = 2;
    c.tex[0].data = (const uint8_t *)tex;
    c.tex[0].width = 2; c.tex[0].height = 2; c.tex[0].pitch = 8; c.tex[0].format = 21;
    c.tex[0].addr_u = 0; c.tex[0].addr_v = 0;
    c.ps_const[0][0] = 0.0f; c.ps_const[0][1] = 0.0f;
    c.ps_const[0][2] = 0.0f; c.ps_const[0][3] = 0.5f;
    c.ps_const[1][0] = 1.0f;
    memset(rt, 0, sizeof(rt));
    sw_rast_draw(&c, 5, 2, NULL, 0);
    fast = c.stat_fast;
    CHECK(fast >= 1);
    /* RGBA: texel * 0.5, alpha = (1.0 * 0.5) = 127 or 128 */
    CHECK((rt[0] >> 24) == 127u || (rt[0] >> 24) == 128u);
    CHECK(((rt[0] >> 16) & 0xFFu) >= 127u);
    /* compare against the float interpreter */
    memset(&c, 0, sizeof(c));
    c.rt = (uint8_t *)ref; c.rt_width = W; c.rt_height = H;
    c.rt_pitch = W * 4; c.rt_format = 21;
    c.vp_x = 0; c.vp_y = 0; c.vp_w = W; c.vp_h = H;
    c.color_write_enable = 0xF;
    c.vs_code = g_vs_t1; c.vs_len = (int)(sizeof(g_vs_t1) / 4);
    c.ps_code = g_ps_112; c.ps_len = (int)(sizeof(g_ps_112) / 4);
    c.streams[0].base = (const uint8_t *)vb;
    c.streams[0].stride = (int)sizeof(test_vertex);
    memcpy(c.elements, els, sizeof(els));
    c.element_count = 2;
    c.tex[0].data = (const uint8_t *)tex;
    c.tex[0].width = 2; c.tex[0].height = 2; c.tex[0].pitch = 8; c.tex[0].format = 21;
    c.tex[0].addr_u = 0; c.tex[0].addr_v = 0;
    c.ps_const[0][3] = 0.5f;
    c.ps_const[1][0] = 1.0f;
    memset(ref, 0, sizeof(ref));
    sw_rast_no_fast_override = 1;
    sw_rast_draw(&c, 5, 2, NULL, 0);
    sw_rast_no_fast_override = 0;
    CHECK(sw_max_diff(rt, ref, W * H) <= 2);
    (void)i;
}


/* vs_2_0: dcl_position v0; dcl_texcoord v1; mov oPos, v0; mov oT0..oT4, v1 */
static const uint32_t g_vs_allt[] = {
    I_DCL(2), 0x00000000u, P_INPUT(0),
    I_DCL(2), 0x00000005u, P_INPUT(1),
    I_MOV(2), P_RASTOUT(0) | 0x000F0000u, P_INPUT(0) | SWZ_ID,
    I_MOV(2), P_TEXOUT(0) | 0x000F0000u, P_INPUT(1) | SWZ_ID,
    I_MOV(2), P_TEXOUT(1) | 0x000F0000u, P_INPUT(1) | SWZ_ID,
    I_MOV(2), P_TEXOUT(2) | 0x000F0000u, P_INPUT(1) | SWZ_ID,
    I_MOV(2), P_TEXOUT(3) | 0x000F0000u, P_INPUT(1) | SWZ_ID,
    I_MOV(2), P_TEXOUT(4) | 0x000F0000u, P_INPUT(1) | SWZ_ID,
    I_END
};

TEST_CASE(test_sw_rast_blur8_glass_horizontal_smooth)
{
    enum { W = 16, H = 8 };
    uint32_t rt[W * H];
    uint32_t tex[4 * 8];
    uint32_t ps[512];
    struct tv { float x, y, z, w, u, v, u2, v2; };
    struct tv vb[4];
    sw_rast_element els[2];
    sw_rast_context c;
    int pslen = build_blur_ps(ps, 1);
    int col, row, x, i;
    unsigned long fast = 0;
    for (col = 0; col < 4; col++) {
        uint32_t v = (uint32_t)(col * 85);
        for (row = 0; row < 8; row++) {
            tex[row * 4 + col] = 0xFF000000u | (v << 16) | (v << 8) | v;
        }
    }
    for (i = 0; i < 4; i++) { memset(&vb[i], 0, sizeof(vb[i])); vb[i].w = 1.0f; }
    vb[0].x = -1.0f; vb[0].y = 1.0f;  vb[0].u = 0.0f; vb[0].v = 0.0f;
    vb[1].x = 1.0f;  vb[1].y = 1.0f;  vb[1].u = 1.0f; vb[1].v = 0.0f;
    vb[2].x = -1.0f; vb[2].y = -1.0f; vb[2].u = 0.0f; vb[2].v = 1.0f;
    vb[3].x = 1.0f;  vb[3].y = -1.0f; vb[3].u = 1.0f; vb[3].v = 1.0f;
    for (i = 0; i < 4; i++) { vb[i].u2 = vb[i].u; vb[i].v2 = vb[i].v; }
    memset(els, 0, sizeof(els));
    els[0].stream = 0; els[0].offset = 0; els[0].type = 3; els[0].usage = 0; els[0].usage_index = 0;
    els[1].stream = 0; els[1].offset = 16; els[1].type = 2; els[1].usage = 5; els[1].usage_index = 0;
    memset(&c, 0, sizeof(c));
    c.rt = (uint8_t *)rt; c.rt_width = W; c.rt_height = H;
    c.rt_pitch = W * 4; c.rt_format = 21;
    c.vp_x = 0; c.vp_y = 0; c.vp_w = W; c.vp_h = H;
    c.color_write_enable = 0xF;
    c.vs_code = g_vs_allt; c.vs_len = (int)(sizeof(g_vs_allt) / 4);
    c.ps_code = ps; c.ps_len = pslen;
    c.streams[0].base = (const uint8_t *)vb;
    c.streams[0].stride = (int)sizeof(vb[0]);
    memcpy(c.elements, els, sizeof(els));
    c.element_count = 2;
    c.tex[0].data = (const uint8_t *)tex;
    c.tex[0].width = 4; c.tex[0].height = 8; c.tex[0].pitch = 16; c.tex[0].format = 21;
    c.tex[0].addr_u = 2; c.tex[0].addr_v = 2;
    c.tex[0].min_filter = 1; c.tex[0].mag_filter = 1;
    for (i = 0; i < 8; i++) {
        c.ps_const[i][0] = 0.125f; c.ps_const[i][1] = 0.125f;
        c.ps_const[i][2] = 0.125f; c.ps_const[i][3] = 0.125f;
    }
    c.ps_const[8][0] = 0.0f;  /* no luma add */
    c.ps_const[9][0] = 1.0f;  /* identity */
    c.ps_const[10][0] = 0.0f; c.ps_const[10][1] = 0.0f; c.ps_const[10][2] = 0.0f;
    memset(rt, 0, sizeof(rt));
    sw_rast_draw(&c, 5, 2, NULL, 0);
    fast = c.stat_fast;
    CHECK(fast > 0);
    /* expected bilinear column mix: u = x/16, tx = floor(u*4 - 0.5), fx = frac*256 */
    for (x = 0; x < W; x++) {
        int uu = (int)(((float)x / 16.0f) * 4.0f * 65536.0f) - 32768;
        int txn = uu >> 16;
        int fx = (uu >> 8) & 0xFF;
        int c0v = txn < 0 ? 0 : (txn > 3 ? 3 : txn);
        int c1v = (txn + 1) < 0 ? 0 : ((txn + 1) > 3 ? 3 : (txn + 1));
        int exp = c0v * 85 + (((c1v - c0v) * 85 * fx) >> 8);
        int got = (int)((rt[x + 2 * W] >> 16) & 0xFFu);
        int d = got - exp;
        if (d < 0) d = -d;
        CHECK(d <= 2);
    }
    /* smoothness: no run of 4 identical pixels along x */
    for (x = 0; x + 3 < W; x++) {
        uint32_t a = (rt[x] >> 16) & 0xFFu, b = (rt[x + 1] >> 16) & 0xFFu;
        uint32_t e = (rt[x + 2] >> 16) & 0xFFu, f = (rt[x + 3] >> 16) & 0xFFu;
        CHECK(!(a == b && b == e && e == f));
    }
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
