/*
 * tests/test_umd_3d.c - hardware 3D batch builder tests (umd/umd_3d.c):
 * every generated 'G9CM' buffer must pass gma900_cmd_validate and every
 * patch entry must pass gma900_cmd_validate_patch_offset.
 */
#include "framework.h"

#include "../core/gen3_3d.h"
#include "../umd/gen3_ps.h"
#include "../umd/umd_3d.h"
#include "../umd/sw_rast.h"

#include <string.h>
#include <stdlib.h>

#define TEST_BUF 32768u
#define TEST_ALLOCS 16u
#define TEST_PATCHES 16u

typedef struct test_cb {
    umd_cmd_state s;
    uint8_t buf[TEST_BUF];
    umd_cmd_alloc_entry allocs[TEST_ALLOCS];
    umd_cmd_patch_entry patches[TEST_PATCHES];
    int flushes;
    uint8_t last_buf[TEST_BUF];
    uint32_t last_used;
} test_cb;

static int test_flush_cb(void *ctx)
{
    test_cb *t = (test_cb *)ctx;
    t->flushes++;
    if (t->s.cmd_used_bytes > 0u) {
        memcpy(t->last_buf, t->s.cmd_buf, t->s.cmd_used_bytes);
        t->last_used = t->s.cmd_used_bytes;
    }
    return 0;
}

static void test_cb_init(test_cb *t, uint32_t buf_size)
{
    memset(t, 0, sizeof(*t));
    t->s.cmd_buf = t->buf;
    t->s.cmd_size = buf_size;
    t->s.alloc_list = t->allocs;
    t->s.alloc_list_size = TEST_ALLOCS;
    t->s.patch_list = t->patches;
    t->s.patch_list_size = TEST_PATCHES;
    t->s.hContext = (void *)1;
    t->s.flush_cb = test_flush_cb;
    t->s.flush_ctx = t;
    umd_cmd_reset(&t->s);
    memset(t->buf, 0, sizeof(t->buf));
}

static int validate_buffer(test_cb *t, const uint8_t *buf, uint32_t used,
                           uint16_t *cnt_out)
{
    const gma900_cmd_hdr *h = (const gma900_cmd_hdr *)buf;
    uint32_t cnt = 0, i;
    if (used <= sizeof(*h)) return 0;
    if (h->magic != GMA900_CMD_MAGIC || h->version != GMA900_CMD_VERSION) return 0;
    if ((uint32_t)sizeof(*h) + h->cmd_bytes != used) return 0;
    if (!gma900_cmd_validate((const uint32_t *)(buf + sizeof(*h)), h->cmd_bytes / 4u, &cnt)) return 0;
    if (cnt_out) *cnt_out = (uint16_t)cnt;
    for (i = 0; i < t->s.patch_used; i++) {
        if (!gma900_cmd_validate_patch_offset((const uint32_t *)(buf + sizeof(*h)),
                                              h->cmd_bytes / 4u,
                                              t->s.patch_list[i].PatchOffset - 16u)) return 0;
    }
    return 1;
}

static void make_verts(umd_3d_vertex *v, uint32_t n, int tex)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        int k = (int)(i % 3u);
        memset(&v[i], 0, sizeof(v[i]));
        v[i].x = (k == 0) ? 31.5f : ((k == 1) ? 223.5f : 223.5f);
        v[i].y = (k == 0) ? 31.5f : ((k == 1) ? 31.5f : 223.5f);
        v[i].z = 0.5f;
        v[i].diffuse = 0xFFFF4080u;
        if (tex) {
            v[i].u[0] = (float)(k == 0 ? 40 : 200) / 256.0f;
            v[i].v[0] = (float)(k == 1 ? 40 : 200) / 256.0f;
        }
    }
}

TEST_CASE(test_umd_3d_positiont_and_d3dcolor)
{
    sw_rast_context c;
    float pos[4], d0[4], d1[4], t[8][4];
    sw_rast_element el[3];
    uint8_t vb[28];
    float f0[4] = { 31.5f, 31.5f, 0.5f, 1.0f };
    uint32_t col = 0x80FF4020u;
    float uv[2] = { 0.25f, 0.75f };
    uint32_t r, g, b, a, packed;

    memset(&c, 0, sizeof(c));
    memset(el, 0, sizeof(el));
    memset(vb, 0, sizeof(vb));
    memcpy(vb, f0, 16);
    memcpy(vb + 16, &col, 4);
    memcpy(vb + 20, uv, 8);
    c.streams[0].base = vb;
    c.streams[0].stride = 28;
    c.element_count = 3;
    el[0].usage = 9; el[0].type = 3; el[0].offset = 0; /* POSITIONT FLOAT4 */
    el[1].usage = 10; el[1].type = 4; el[1].offset = 16; /* COLOR D3DCOLOR */
    el[2].usage = 5; el[2].usage_index = 0; el[2].type = 1; el[2].offset = 20; /* TEXCOORD0 FLOAT2 */
    memcpy(c.elements, el, sizeof(el));
    CHECK_EQ_U32(sw_rast_decl_is_positiont(&c), 1);
    CHECK_EQ_U32(sw_rast_vertex_eval(&c, 0, pos, d0, d1, t), 0);
    CHECK_EQ_U32((uint32_t)(pos[0] * 2.0f), 63u);
    CHECK_EQ_U32((uint32_t)(pos[1] * 2.0f), 63u);
    CHECK_EQ_U32((uint32_t)(pos[2] * 2.0f), 1u);
    /* d0 = {1.0, 64/255, 32/255, 128/255} */
    CHECK_EQ_U32((uint32_t)(d0[0] * 255.0f + 0.5f), 255u);
    CHECK_EQ_U32((uint32_t)(d0[1] * 255.0f + 0.5f), 64u);
    CHECK_EQ_U32((uint32_t)(d0[2] * 255.0f + 0.5f), 32u);
    CHECK_EQ_U32((uint32_t)(d0[3] * 255.0f + 0.5f), 128u);
    /* round-trip packing A,R,G,B -> exactly 0x80FF4020 */
    r = (uint32_t)(d0[0] * 255.0f + 0.5f);
    g = (uint32_t)(d0[1] * 255.0f + 0.5f);
    b = (uint32_t)(d0[2] * 255.0f + 0.5f);
    a = (uint32_t)(d0[3] * 255.0f + 0.5f);
    packed = (a << 24) | (r << 16) | (g << 8) | b;
    CHECK_EQ_U32(packed, 0x80FF4020u);
    CHECK_EQ_U32(packed, col);
    CHECK_EQ_U32((uint32_t)(t[0][0] * 4.0f), 1u);
    CHECK_EQ_U32((uint32_t)(t[0][1] * 4.0f), 3u);
    /* with a VS the declaration is not POSITIONT */
    c.vs_code = (const uint32_t *)1;
    CHECK_EQ_U32(sw_rast_decl_is_positiont(&c), 0);
}

TEST_CASE(test_umd_3d_solid_quad)
{
    test_cb t;
    gen3_ps_program ps;
    umd_3d_vertex v[6];
    umd_3d_draw d;
    uint16_t cnt = 0;

    test_cb_init(&t, TEST_BUF);
    CHECK(gen3_ps_build_ff_diffuse(&ps));
    make_verts(v, 6, 0);
    memset(&d, 0, sizeof(d));
    d.hRt = 0x1234; d.rt_w = 256; d.rt_h = 256; d.rt_pitch = 1024;
    d.ps = &ps; d.verts = v; d.num_tris = 2;
    CHECK_EQ_U32(umd_3d_emit_draw(&t.s, &d), 1);
    CHECK_EQ_U32(t.s.cmd_has_3d, 1u);
    CHECK(t.s.cmd_used_bytes < 30720u);
    CHECK_EQ_U32(t.s.patch_used, 1u);
    CHECK(umd_cmd_flush(&t.s) == 0);
    CHECK_EQ_U32(t.s.cmd_used_bytes, 0u);
    {
        const gma900_cmd_hdr *h = (const gma900_cmd_hdr *)t.last_buf;
        CHECK_EQ_U32(h->flags & GMA900_CMD_FLAG_HAS_3D, GMA900_CMD_FLAG_HAS_3D);
        CHECK(validate_buffer(&t, t.last_buf, t.last_used, &cnt));
    }
    CHECK(t.flushes >= 1);
}

TEST_CASE(test_umd_3d_textured_quad)
{
    test_cb t;
    gen3_ps_program ps;
    umd_3d_vertex v[6];
    umd_3d_draw d;
    uint16_t cnt = 0;
    uint32_t consts[32][4];
    static const uint32_t shader[] = {
        0xFFFF0200u,
        0x0300001Fu, 0x00000000u, 0x300F0000u, /* dcl t0 */
        0x0300001Fu, 0x10000000u, 0x200F0800u, /* dcl_2d s0 */
        0x04000042u, 0x000F0000u, 0x30E40000u, 0x20E40800u, /* texld r0,t0,s0 */
        0x03000001u, 0x000F0800u, 0x00E40000u, /* mov oC0, r0 */
        0x0000FFFFu };

    test_cb_init(&t, TEST_BUF);
    memset(consts, 0, sizeof(consts));
    CHECK(gen3_ps_compile(shader, (uint32_t)(sizeof(shader) / 4u), &ps));
    make_verts(v, 6, 1);
    memset(&d, 0, sizeof(d));
    d.hRt = 0x1000; d.rt_w = 256; d.rt_h = 256; d.rt_pitch = 1024;
    d.tex[0].hAlloc = 0x2000; d.tex[0].width = 256; d.tex[0].height = 256;
    d.tex[0].pitch = 1024; d.tex[0].mag_filter = 1; d.tex[0].min_filter = 1;
    d.tex[0].addr_u = 3; d.tex[0].addr_v = 3;
    d.ps = &ps; d.ps_consts = (const float (*)[4])consts; d.verts = v;
    d.num_tris = 2;
    CHECK_EQ_U32(umd_3d_emit_draw(&t.s, &d), 1);
    CHECK_EQ_U32(t.s.patch_used, 2u); /* RT + texture */
    CHECK(umd_cmd_flush(&t.s) == 0);
    CHECK(validate_buffer(&t, t.last_buf, t.last_used, &cnt));
}

TEST_CASE(test_umd_3d_ps_consts_and_blend)
{
    test_cb t;
    gen3_ps_program ps;
    umd_3d_vertex v[6];
    umd_3d_draw d;
    uint16_t cnt = 0;
    uint32_t consts[32][4];
    static const uint32_t shader[] = {
        0xFFFF0200u,
        0x0300001Fu, 0x00000000u, 0x300F0000u,
        0x0300001Fu, 0x10000000u, 0x200F0800u,
        0x06000051u, 0x200F0001u, 0x3E800000u, 0x00000000u, 0x3E000000u, 0x00000000u,
        0x04000042u, 0x000F0000u, 0x30E40000u, 0x20E40800u,
        0x05000004u, 0x001F0800u, 0x00E40000u, 0x20E40000u, 0x20E40001u,
        0x0000FFFFu };
    test_cb_init(&t, TEST_BUF);
    memset(consts, 0, sizeof(consts));
    CHECK(gen3_ps_compile(shader, (uint32_t)(sizeof(shader) / 4u), &ps));
    make_verts(v, 6, 1);
    memset(&d, 0, sizeof(d));
    d.hRt = 0x1000; d.rt_w = 256; d.rt_h = 256; d.rt_pitch = 1024;
    d.tex[0].hAlloc = 0x2000; d.tex[0].width = 256; d.tex[0].height = 256;
    d.tex[0].pitch = 1024; d.tex[0].mag_filter = 1; d.tex[0].min_filter = 1;
    d.tex[0].addr_u = 1; d.tex[0].addr_v = 1;
    d.ps = &ps; d.ps_consts = (const float (*)[4])consts; d.verts = v;
    d.num_tris = 2;
    d.blend_enable = 1; d.src_blend = 5; d.dest_blend = 6;
    d.blend_op = 1; d.blend_factor = 0x80402010u;
    d.scissor_enable = 1; d.sc_xmin = 0; d.sc_ymin = 0; d.sc_xmax = 256; d.sc_ymax = 256;
    CHECK_EQ_U32(umd_3d_emit_draw(&t.s, &d), 1);
    CHECK(umd_cmd_flush(&t.s) == 0);
    CHECK(validate_buffer(&t, t.last_buf, t.last_used, &cnt));
    /* unsupported blend -> reject before emitting anything */
    test_cb_init(&t, TEST_BUF);
    d.src_blend = 99;
    CHECK_EQ_U32(umd_3d_emit_draw(&t.s, &d), 0);
    CHECK_EQ_U32(t.s.cmd_used_bytes, 0u);
}

TEST_CASE(test_umd_3d_chunking_and_flush)
{
    test_cb t;
    gen3_ps_program ps;
    umd_3d_vertex *v = (umd_3d_vertex *)malloc(400u * 3u * sizeof(umd_3d_vertex));
    umd_3d_draw d;
    uint16_t cnt = 0;

    CHECK(v != NULL);
    test_cb_init(&t, TEST_BUF);
    CHECK(gen3_ps_build_ff_diffuse(&ps));
    make_verts(v, 400u * 3u, 0);
    memset(&d, 0, sizeof(d));
    d.hRt = 0x1000; d.rt_w = 256; d.rt_h = 256; d.rt_pitch = 1024;
    d.ps = &ps; d.verts = v; d.num_tris = 400;
    CHECK_EQ_U32(umd_3d_emit_draw(&t.s, &d), 1);
    CHECK(umd_cmd_flush(&t.s) == 0);
    CHECK(validate_buffer(&t, t.last_buf, t.last_used, &cnt));
    CHECK(t.last_used <= 30720u);
    CHECK(t.flushes >= 1);
    free(v);
}
