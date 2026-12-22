/*
 * umd/umd_3d.c - Gen3 3D DMA batch builder (see umd_3d.h).
 */
#include "umd_3d.h"

#include <string.h>
#include <stdlib.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static int g_hw3d_enabled = -1; /* -1 unknown, 0 off, 1 on */

int umd_hw3d_is_enabled(void)
{
#ifdef _WIN32
    char buf[16];
    char exe[260];
    DWORD n;
    size_t len;
    const char *p;

    if (g_hw3d_enabled >= 0) {
        return g_hw3d_enabled;
    }
    n = GetEnvironmentVariableA("GMA900_HW3D", buf, (DWORD)sizeof(buf));
    if (n > 0 && n < sizeof(buf)) {
        if (buf[0] == '0') {
            g_hw3d_enabled = 0;
            return 0;
        }
        if (buf[0] == '1') {
            g_hw3d_enabled = 1;
            return 1;
        }
    }
    if (GetFileAttributesA("C:\\Users\\Public\\gma900_hw3d.off") !=
        INVALID_FILE_ATTRIBUTES) {
        g_hw3d_enabled = 0;
        return 0;
    }
    n = GetModuleFileNameA(NULL, exe, (DWORD)sizeof(exe));
    if (n > 0 && n < sizeof(exe)) {
        p = exe + n;
        while (p > exe && p[-1] != '\\' && p[-1] != '/') {
            p--;
        }
        len = (size_t)(exe + n - p);
        if (len == 7u && _stricmp(p, "dwm.exe") == 0) {
            g_hw3d_enabled =
                (GetFileAttributesA("C:\\Users\\Public\\gma900_hw3d_dwm.on") !=
                 INVALID_FILE_ATTRIBUTES)
                    ? 1
                    : 0;
            return g_hw3d_enabled;
        }
    }
    g_hw3d_enabled = 1;
    return 1;
#else
    g_hw3d_enabled = 0;
    return 0;
#endif
}

/* D3DBLEND -> Gen3 BLENDFACT (i915_reg.h) */
static int umd_3d_blend_fact(uint32_t b, uint32_t *out)
{
    switch (b) {
    case 1: *out = 0x1u; return 1;  /* ZERO -> BLENDFACT_ZERO */
    case 2: *out = 0x2u; return 1;  /* ONE */
    case 3: *out = 0x3u; return 1;  /* SRCCOLOR */
    case 4: *out = 0x4u; return 1;  /* INVSRCCOLOR */
    case 5: *out = 0x5u; return 1;  /* SRCALPHA */
    case 6: *out = 0x6u; return 1;  /* INVSRCALPHA */
    case 7: *out = 0x7u; return 1;  /* DESTALPHA */
    case 8: *out = 0x8u; return 1;  /* INVDESTALPHA */
    case 9: *out = 0x9u; return 1;  /* DESTCOLOR */
    case 10: *out = 0xau; return 1; /* INVDESTCOLOR */
    case 14: *out = 0xcu; return 1; /* BLENDFACTOR -> CONST_COLOR */
    case 15: *out = 0xdu; return 1; /* INVBLENDFACTOR -> INV_CONST_COLOR */
    default: return 0;
    }
}

static int umd_3d_blend_func(uint32_t op, uint32_t *out)
{
    switch (op) {
    case 0: *out = 0u; return 1; /* default D3DBLENDOP_ADD */
    case 1: *out = 0u; return 1; /* ADD */
    case 2: *out = 1u; return 1; /* SUBTRACT */
    case 3: *out = 2u; return 1; /* REVSUBTRACT */
    case 4: *out = 3u; return 1; /* MIN */
    case 5: *out = 4u; return 1; /* MAX */
    default: return 0;
    }
}

static uint32_t umd_3d_filt(uint32_t f)
{
    if (f == 0u || f == 1u) {
        return 0u; /* NONE/POINT -> FILTER_NEAREST */
    }
    return 1u; /* LINEAR -> FILTER_LINEAR */
}

static uint32_t umd_3d_addr(uint32_t a)
{
    switch (a) {
    case 1: return 0u; /* WRAP */
    case 2: return 1u; /* MIRROR */
    default: return 2u; /* CLAMP */
    }
}

static uint32_t popcount32(uint32_t v)
{
    uint32_t c = 0;

    while (v != 0u) {
        c += v & 1u;
        v >>= 1;
    }
    return c;
}

int umd_3d_emit_draw(umd_cmd_state *cb, const umd_3d_draw *d)
{
    uint32_t num_tex = 0;
    uint32_t floats_per_vert;
    uint32_t s2, s6, sampler_mask;
    uint32_t blend_src_f, blend_dst_f, blend_func;
    uint32_t blend_color = 0;
    int have_bc = 0;
    uint32_t const_mask, const_count;
    uint32_t max_tris, tris_left;
    uint32_t vertex_index = 0;
    uint32_t i;

    if (cb == NULL || d == NULL || d->ps == NULL || d->verts == NULL ||
        d->ps->num_insns == 0u || d->ps->num_insns > GEN3_PS_MAX_INSNS ||
        d->num_tris == 0u || d->hRt == 0u || d->rt_pitch == 0u ||
        d->rt_pitch > 0x3FFCu || (d->rt_pitch & 3u) != 0u) {
        return 0;
    }
    if ((d->ps->texcoord_mask & ~0xFu) != 0u) {
        return 0;
    }
    while (num_tex < 4u && (d->ps->texcoord_mask & (1u << num_tex)) != 0u) {
        num_tex++;
    }
    /* texcoords must be contiguous from slot 0 for the vertex layout */
    if (num_tex > 0u &&
        (d->ps->texcoord_mask != ((1u << num_tex) - 1u))) {
        return 0;
    }
    sampler_mask = d->ps->sampler_mask & 0xFFu;
    for (i = 0; i < 8u; i++) {
        if ((sampler_mask & (1u << i)) != 0u &&
            d->tex[i].hAlloc == 0u) {
            return 0;
        }
    }
    /* blend mapping */
    s6 = GMA900_3D_S6_COLOR;
    if (d->blend_enable) {
        if (!umd_3d_blend_fact(d->src_blend, &blend_src_f) ||
            !umd_3d_blend_fact(d->dest_blend, &blend_dst_f) ||
            !umd_3d_blend_func(d->blend_op, &blend_func)) {
            return 0;
        }
        s6 |= (1u << 15) | (blend_func << 12) | (blend_src_f << 8) |
              (blend_dst_f << 4);
        if (d->src_blend == 14u || d->src_blend == 15u ||
            d->dest_blend == 14u || d->dest_blend == 15u) {
            have_bc = 1;
            blend_color = d->blend_factor;
        }
    }
    floats_per_vert = 4u + 2u * num_tex;
    s2 = 0xFFFFFFFFu;
    for (i = 0; i < num_tex; i++) {
        s2 &= ~(0xFu << (i * 4u));
    }
    const_mask = d->ps->const_mask & 0xFFFFFFFFu;
    const_count = popcount32(const_mask);
    max_tris = UMD_3D_MAX_TRIS_PER_BATCH;
    if (3u * floats_per_vert * max_tris > 4095u) {
        max_tris = 4095u / (3u * floats_per_vert);
        if (max_tris == 0u) {
            return 0;
        }
    }
    tris_left = d->num_tris;
    while (tris_left > 0u) {
        uint32_t chunk = (tris_left > max_tris) ? max_tris : tris_left;
        uint32_t state_dw = 12u + 3u + 2u + 5u + (d->scissor_enable ? 4u : 0u) +
                            1u + 1u + (have_bc ? 2u : 0u) + 7u +
                            (sampler_mask != 0u ? 10u : 0u) +
                            1u + 3u * d->ps->num_insns +
                            (const_mask != 0u ? 2u + 4u * const_count : 0u);
        uint32_t prim_dw = 1u + 3u * chunk * floats_per_vert;
        uint32_t total_dw = state_dw + prim_dw + 1u; /* + MI_FLUSH */
        uint32_t start;
        uint32_t *dw;
        uint32_t off;
        int rt_idx;

        if (cb->cmd_used_bytes == 0u) {
            start = (uint32_t)sizeof(gma900_cmd_hdr);
        } else {
            start = cb->cmd_used_bytes;
        }
        if (cb->cmd_buf == NULL ||
            start + total_dw * 4u > cb->cmd_size ||
            start + total_dw * 4u > UMD_3D_MAX_BATCH_BYTES ||
            cb->patch_used + 1u + popcount32(sampler_mask) >
                cb->patch_list_size) {
            if (umd_cmd_flush(cb) != 0) {
                return 0;
            }
            start = (uint32_t)sizeof(gma900_cmd_hdr);
            if (cb->cmd_buf == NULL ||
                start + total_dw * 4u > cb->cmd_size ||
                start + total_dw * 4u > UMD_3D_MAX_BATCH_BYTES) {
                return 0;
            }
        }
        rt_idx = umd_cmd_add_alloc(cb, d->hRt, 1);
        if (rt_idx < 0) {
            if (umd_cmd_flush(cb) != 0) {
                return 0;
            }
            start = (uint32_t)sizeof(gma900_cmd_hdr);
            rt_idx = umd_cmd_add_alloc(cb, d->hRt, 1);
            if (rt_idx < 0) {
                return 0;
            }
        }
        dw = (uint32_t *)(cb->cmd_buf + start);
        off = 0;
        /* 1) invariant state (12 DW) */
        off += gma900_3d_emit_invariant(dw + off);
        /* 2) render target */
        {
            uint32_t bi = off;

            off += gma900_3d_emit_buf_info(dw + off, d->rt_pitch, 0u);
            cb->patch_list[cb->patch_used].AllocationIndex = (uint32_t)rt_idx;
            cb->patch_list[cb->patch_used].Value = 0;
            cb->patch_list[cb->patch_used].DriverId = 0;
            cb->patch_list[cb->patch_used].AllocationOffset = 0;
            cb->patch_list[cb->patch_used].PatchOffset = start + (bi + 2u) * 4u;
            cb->patch_list[cb->patch_used].SplitOffset = 0;
            cb->patch_used++;
        }
        off += gma900_3d_emit_dst_buf_vars(dw + off,
                                            GMA900_3D_COLOR_BUF_ARGB8888, 0x8u,
                                            0x8u);
        off += gma900_3d_emit_draw_rect(dw + off, 0u, 0u, d->rt_w - 1u,
                                        d->rt_h - 1u);
        if (d->scissor_enable) {
            uint32_t x0 = d->sc_xmin, y0 = d->sc_ymin;
            uint32_t x1 = d->sc_xmax, y1 = d->sc_ymax;

            if (x1 <= x0 || y1 <= y0) {
                return 0;
            }
            if (x1 > d->rt_w) x1 = d->rt_w;
            if (y1 > d->rt_h) y1 = d->rt_h;
            if (x1 <= x0 || y1 <= y0) {
                return 0;
            }
            dw[off++] = 0x7D810001u; /* SCISSOR_RECT_0 */
            dw[off++] = (y0 << 16) | (x0 & 0xFFFFu);
            dw[off++] = ((y1 - 1u) << 16) | ((x1 - 1u) & 0xFFFFu);
            off += gma900_3d_emit_scissor_enable(dw + off, 1);
        } else {
            off += gma900_3d_emit_scissor_enable(dw + off, 0);
        }
        off += gma900_3d_emit_independent_alpha_blend(dw + off, 0);
        off += gma900_3d_emit_modes4(dw + off, 0u);
        if (have_bc) {
            dw[off++] = 0x7D880000u; /* CONST_BLEND_COLOR */
            dw[off++] = blend_color;
        }
        {
            uint32_t s[8];

            memset(s, 0, sizeof(s));
            s[2] = s2;
            s[3] = GMA900_3D_S3_NO_WRAPSHORTEST;
            s[4] = GMA900_3D_S4_VERTEX;
            s[5] = GMA900_3D_S5_NONE;
            s[6] = s6;
            s[7] = GMA900_3D_S7_ZERO;
            off += gma900_3d_emit_load_state(
                dw + off, s,
                (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6) |
                    (1u << 7));
        }
        if (sampler_mask != 0u) {
            uint32_t map_off = off;
            uint32_t k = 0;

            dw[off++] = 0x7D000000u | (3u * popcount32(sampler_mask));
            dw[off++] = sampler_mask;
            for (i = 0; i < 8u; i++) {
                int t_idx;

                if ((sampler_mask & (1u << i)) == 0u) {
                    continue;
                }
                t_idx = umd_cmd_add_alloc(cb, d->tex[i].hAlloc, 0);
                if (t_idx < 0) {
                    return 0;
                }
                /* MS2 = address (patched), MS3, MS4 */
                {
                    uint32_t ms3 = ((d->tex[i].height - 1u) << 21) |
                                   ((d->tex[i].width - 1u) << 10) |
                                   GMA900_3D_MAPSURF_32BIT |
                                   GMA900_3D_MT_32BIT_ARGB8888;
                    uint32_t ms4 =
                        (((d->tex[i].pitch / 4u) - 1u) << 21) |
                        GMA900_3D_MS4_CUBE_FACE_ENA_MASK;
                    uint32_t addr_pos = off;

                    dw[off++] = 0u; /* patched GTT address */
                    dw[off++] = ms3;
                    dw[off++] = ms4;
                    cb->patch_list[cb->patch_used].AllocationIndex =
                        (uint32_t)t_idx;
                    cb->patch_list[cb->patch_used].Value = 0;
                    cb->patch_list[cb->patch_used].DriverId = 0;
                    cb->patch_list[cb->patch_used].AllocationOffset = 0;
                    cb->patch_list[cb->patch_used].PatchOffset =
                        start + addr_pos * 4u;
                    cb->patch_list[cb->patch_used].SplitOffset = 0;
                    cb->patch_used++;
                }
                k++;
            }
            /* 3DSTATE_SAMPLER_STATE */
            dw[off++] = 0x7D010000u | (3u * popcount32(sampler_mask));
            dw[off++] = sampler_mask;
            for (i = 0; i < 8u; i++) {
                uint32_t ss2, ss3;

                if ((sampler_mask & (1u << i)) == 0u) {
                    continue;
                }
                ss2 = (umd_3d_filt(d->tex[i].mag_filter) << 17) |
                      (umd_3d_filt(d->tex[i].min_filter) << 14);
                ss3 = (umd_3d_addr(d->tex[i].addr_u) << 12) |
                      (umd_3d_addr(d->tex[i].addr_v) << 9) |
                      (umd_3d_addr(d->tex[i].addr_v) << 6) |
                      GMA900_3D_SS3_NORMALIZED_COORDS |
                      (i << GMA900_3D_SS3_TEXTUREMAP_INDEX_SHIFT);
                dw[off++] = ss2;
                dw[off++] = ss3;
                dw[off++] = 0u;
            }
            (void)map_off;
        }
        off += gma900_3d_emit_ps_program(dw + off, d->ps->dwords,
                                         d->ps->num_insns);
        if (const_mask != 0u) {
            dw[off++] = 0x7D060000u | (4u * const_count);
            dw[off++] = const_mask;
            for (i = 0; i < 32u; i++) {
                uint32_t j;

                if ((const_mask & (1u << i)) == 0u) {
                    continue;
                }
                for (j = 0; j < 4u; j++) {
                    float f = 0.0f;
                    uint32_t bits;

                    if ((d->ps->def_mask & (1u << i)) != 0u) {
                        f = d->ps->def_consts[i][j];
                    } else if (d->ps_consts != NULL) {
                        f = d->ps_consts[i][j];
                    }
                    memcpy(&bits, &f, 4u);
                    dw[off++] = bits;
                }
            }
        }
        /* 3DPRIMITIVE (PRIM3D_INLINE | TRILIST) */
        {
            uint32_t nv = chunk * 3u;
            uint32_t v;

            dw[off++] = GMA900_3D_PRIM3D_INLINE | GMA900_3D_PRIM3D_TRILIST |
                        (nv * floats_per_vert + 1u - 2u);
            for (v = 0; v < nv; v++) {
                const umd_3d_vertex *vx = &d->verts[vertex_index + v];
                uint32_t b;

                memcpy(&b, &vx->x, 4u);
                dw[off++] = b;
                memcpy(&b, &vx->y, 4u);
                dw[off++] = b;
                memcpy(&b, &vx->z, 4u);
                dw[off++] = b;
                dw[off++] = vx->diffuse;
                for (i = 0; i < num_tex; i++) {
                    memcpy(&b, &vx->u[i], 4u);
                    dw[off++] = b;
                    memcpy(&b, &vx->v[i], 4u);
                    dw[off++] = b;
                }
            }
        }
        off += gma900_3d_emit_mi_flush(dw + off, 0u);
        cb->cmd_used_bytes = start + off * 4u;
        cb->cmd_has_3d = 1;
        cb->cmd_has_blt = 1;
        vertex_index += chunk * 3u;
        tris_left -= chunk;
    }
    return 1;
}
