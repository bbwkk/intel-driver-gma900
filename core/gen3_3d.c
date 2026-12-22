/*
 * core/gen3_3d.c - Intel GMA 900 (Gen3) 3D packet emitters.
 *
 * Constant values: Mesa i915_reg.h (MIT, docs/reference/i915_reg_3d.h).
 * Packet shapes: Mesa i915_state_immediate.c / i915_state_emit.c /
 * i915_fpc_emit.c / i915_fpc_translate.c / i915_state_sampler.c /
 * i915_prim_emit.c.
 */
#include "gen3_3d.h"

#include <string.h>

/* integer IEEE-754 float32 encoder: n * 2^(exp_bias - 127) (exact for the
 * small integer coordinates used here; no x87/SSE instructions). */
uint32_t gma900_u32_to_f32_bits_bias(uint32_t n, uint32_t exp_bias)
{
    uint32_t msb = 0;
    uint32_t tmp = n;
    uint32_t exp, mant;

    if (n == 0u) {
        return 0u;
    }
    while (tmp >>= 1) {
        msb++;
    }
    exp = exp_bias + msb;
    mant = (msb <= 23u) ? (n << (23u - msb)) : (n >> (msb - 23u));
    return ((exp & 0xFFu) << 23) | (mant & 0x7FFFFFu);
}

/* ---- Mesa i915 invariant state (i915_state_emit.c, invariant_state[]) ---- */
uint32_t gma900_3d_emit_invariant(uint32_t *dw)
{
    uint32_t *p = dw;
    uint32_t i;

    /* _3DSTATE_AA_CMD | AA_LINE_ECAAR_WIDTH_ENABLE |
     * AA_LINE_ECAAR_WIDTH_1_0 | AA_LINE_REGION_WIDTH_ENABLE |
     * AA_LINE_REGION_WIDTH_1_0 */
    *p++ = 0x66000000u | (1u << 16) | (1u << 14) | (1u << 8) | (1u << 6);
    /* _3DSTATE_DFLT_DIFFUSE_CMD, 0 */
    *p++ = 0x7d990000u;
    *p++ = 0u;
    /* _3DSTATE_DFLT_SPEC_CMD, 0 */
    *p++ = 0x7d9a0000u;
    *p++ = 0u;
    /* _3DSTATE_DFLT_Z_CMD, 0 */
    *p++ = 0x7d980000u;
    *p++ = 0u;
    /* _3DSTATE_COORD_SET_BINDINGS | CSB_TCB(i, i) for i = 0..7 */
    {
        uint32_t v = 0x76000000u;

        for (i = 0; i < 8u; i++) {
            v |= i << (i * 3u);
        }
        *p++ = v;
    }
    /* _3DSTATE_RASTER_RULES_CMD | ENABLE_POINT_RASTER_RULE |
     * OGL_POINT_RASTER_RULE | ENABLE_LINE_STRIP_PROVOKE_VRTX |
     * ENABLE_TRI_FAN_PROVOKE_VRTX | LINE_STRIP_PROVOKE_VRTX(1) |
     * TRI_FAN_PROVOKE_VRTX(2) | ENABLE_TEXKILL_3D_4D | TEXKILL_4D */
    *p++ = 0x67000000u | (1u << 15) | (1u << 13) | (1u << 8) | (1u << 5) |
           (1u << 6) | (2u << 3) | (1u << 10) | (1u << 9);
    /* _3DSTATE_DEPTH_SUBRECT_DISABLE */
    *p++ = 0x7c880002u;
    /* preview.123: no _3DSTATE_LOAD_INDIRECT here - it is not on the
     * user-mode whitelist (the default state is "no indirect state") */
    return (uint32_t)(p - dw);
}

uint32_t gma900_3d_emit_buf_info(uint32_t *dw, uint32_t pitch_bytes,
                                 uint32_t dst_gtt)
{
    dw[0] = GMA900_3D_BUF_INFO_CMD;
    dw[1] = GMA900_3D_BUF_3D_ID_COLOR_BACK |
            GMA900_3D_BUF_3D_PITCH(pitch_bytes);
    dw[2] = GMA900_3D_BUF_3D_ADDR(dst_gtt);
    return 3u;
}

uint32_t gma900_3d_emit_dst_buf_vars(uint32_t *dw, uint32_t format,
                                     uint32_t hort_bias, uint32_t vert_bias)
{
    dw[0] = GMA900_3D_DST_BUF_VARS_CMD;
    dw[1] = format | GMA900_3D_DSTORG_HORT_BIAS(hort_bias) |
            GMA900_3D_DSTORG_VERT_BIAS(vert_bias);
    return 2u;
}

uint32_t gma900_3d_emit_draw_rect(uint32_t *dw, uint32_t xmin, uint32_t ymin,
                                  uint32_t xmax, uint32_t ymax)
{
    dw[0] = GMA900_3D_DRAW_RECT_CMD;
    dw[1] = 0u;
    dw[2] = GMA900_3D_DRAW_YMIN(ymin) | GMA900_3D_DRAW_XMIN(xmin);
    dw[3] = GMA900_3D_DRAW_YMAX(ymax) | GMA900_3D_DRAW_XMAX(xmax);
    dw[4] = GMA900_3D_DRAW_YORG(ymin) | GMA900_3D_DRAW_XORG(xmin);
    return 5u;
}

uint32_t gma900_3d_emit_scissor_enable(uint32_t *dw, int enable)
{
    dw[0] = GMA900_3D_SCISSOR_ENABLE_CMD |
            (enable ? GMA900_3D_SCISSOR_ENABLE : GMA900_3D_SCISSOR_DISABLE);
    return 1u;
}

uint32_t gma900_3d_emit_independent_alpha_blend(uint32_t *dw, int enable)
{
    dw[0] = GMA900_3D_INDEPENDENT_ALPHA_BLEND_CMD |
            GMA900_3D_IAB_MODIFY_ENABLE |
            (enable ? GMA900_3D_IAB_ENABLE : 0u);
    return 1u;
}

uint32_t gma900_3d_emit_modes4(uint32_t *dw, uint32_t flags)
{
    dw[0] = GMA900_3D_MODES_4_CMD | flags;
    return 1u;
}

uint32_t gma900_3d_emit_load_state(uint32_t *dw, const uint32_t *s,
                                   uint32_t s_mask)
{
    uint32_t *p = dw;
    uint32_t n = 0;
    uint32_t i;

    for (i = 0; i < 8u; i++) {
        if ((s_mask & (1u << i)) != 0u) {
            n++;
        }
    }
    if (n == 0u) {
        return 0u;
    }
    *p++ = GMA900_3D_LOAD_STATE_IMMEDIATE_1 | (s_mask << 4) | (n - 1u);
    for (i = 0; i < 8u; i++) {
        if ((s_mask & (1u << i)) != 0u) {
            *p++ = s[i];
        }
    }
    return (uint32_t)(p - dw);
}

uint32_t gma900_3d_emit_map_state(uint32_t *dw, uint32_t src_gtt,
                                  uint32_t width, uint32_t height,
                                  uint32_t pitch_bytes)
{
    uint32_t ms3 = ((height - 1u) << GMA900_3D_MS3_HEIGHT_SHIFT) |
                   ((width - 1u) << GMA900_3D_MS3_WIDTH_SHIFT) |
                   GMA900_3D_MAPSURF_32BIT | GMA900_3D_MT_32BIT_ARGB8888;
    uint32_t ms4 = (((pitch_bytes / 4u) - 1u) << GMA900_3D_MS4_PITCH_SHIFT) |
                   GMA900_3D_MS4_CUBE_FACE_ENA_MASK;

    dw[0] = GMA900_3D_MAP_STATE | 3u; /* 2 + 3 * 1 = 5 dwords */
    dw[1] = GMA900_3D_MAP_STATE_ENABLE;
    dw[2] = src_gtt;
    dw[3] = ms3;
    dw[4] = ms4;
    return 5u;
}

uint32_t gma900_3d_emit_sampler_state(uint32_t *dw, uint32_t map_index,
                                      uint32_t ss2, uint32_t ss3)
{
    dw[0] = GMA900_3D_SAMPLER_STATE | 3u; /* 2 + 3 * 1 = 5 dwords */
    dw[1] = GMA900_3D_SAMPLER_STATE_ENABLE;
    dw[2] = ss2;
    dw[3] = ss3 | (map_index << GMA900_3D_SS3_TEXTUREMAP_INDEX_SHIFT);
    dw[4] = 0u; /* border colour */
    return 5u;
}

uint32_t gma900_3d_emit_ps_program(uint32_t *dw, const uint32_t *insns,
                                   uint32_t n_insns)
{
    uint32_t *p = dw;
    uint32_t i;

    *p++ = GMA900_3D_PIXEL_SHADER_PROGRAM | (n_insns * 3u - 1u);
    for (i = 0; i < n_insns * 3u; i++) {
        *p++ = insns[i];
    }
    return (uint32_t)(p - dw);
}

uint32_t gma900_3d_emit_prim_trilist(uint32_t *dw, const uint32_t *verts,
                                     uint32_t n_vertex_dwords)
{
    uint32_t i;

    dw[0] = GMA900_3D_PRIM3D_INLINE | GMA900_3D_PRIM3D_TRILIST |
            (n_vertex_dwords + 1u - 2u);
    for (i = 0; i < n_vertex_dwords; i++) {
        dw[1u + i] = verts[i];
    }
    return 1u + n_vertex_dwords;
}

uint32_t gma900_3d_emit_mi_flush(uint32_t *dw, uint32_t flags)
{
    dw[0] = GMA900_3D_MI_FLUSH | flags;
    return 1u;
}

/* ---- pixel shader instruction constructors ---- */
void gma900_3d_ps_dcl(uint32_t *insn, uint32_t type, uint32_t nr,
                      uint32_t channels, uint32_t sample_type)
{
    insn[0] = GMA900_3D_D0_DCL | (type << GMA900_3D_D0_TYPE_SHIFT) |
              (nr << GMA900_3D_D0_NR_SHIFT) | channels |
              (sample_type << GMA900_3D_D0_SAMPLE_TYPE_SHIFT);
    insn[1] = 0u;
    insn[2] = 0u;
}

void gma900_3d_ps_mov(uint32_t *insn, uint32_t dst_type, uint32_t dst_nr,
                      uint32_t mask, uint32_t src0_type, uint32_t src0_nr)
{
    insn[0] = GMA900_3D_A0_MOV |
              (dst_type << GMA900_3D_A0_DEST_TYPE_SHIFT) |
              (dst_nr << GMA900_3D_A0_DEST_NR_SHIFT) | mask |
              (src0_type << GMA900_3D_A0_SRC0_TYPE_SHIFT) |
              (src0_nr << GMA900_3D_A0_SRC0_NR_SHIFT);
    insn[1] = GMA900_3D_A1_SWIZZLE_XYZW;
    insn[2] = 0u;
}

void gma900_3d_ps_texld(uint32_t *insn, uint32_t dst_type, uint32_t dst_nr,
                        uint32_t sampler, uint32_t coord_type,
                        uint32_t coord_nr)
{
    insn[0] = GMA900_3D_T0_TEXLD |
              (dst_type << GMA900_3D_T0_DEST_TYPE_SHIFT) |
              (dst_nr << GMA900_3D_T0_DEST_NR_SHIFT) |
              (sampler << GMA900_3D_T0_SAMPLER_NR_SHIFT);
    insn[1] = (coord_type << GMA900_3D_T1_ADDRESS_REG_TYPE_SHIFT) |
              (coord_nr << GMA900_3D_T1_ADDRESS_REG_NR_SHIFT);
    insn[2] = 0u;
}

/* PS1: DCL t8 (diffuse, all channels); MOV oC.xyzw, t8.xyzw */
void gma900_3d_build_ps1(uint32_t *program)
{
    gma900_3d_ps_dcl(program + 0, GMA900_3D_REG_TYPE_T, GMA900_3D_T_DIFFUSE,
                     GMA900_3D_D0_CHANNEL_ALL, GMA900_3D_D0_SAMPLE_TYPE_2D);
    gma900_3d_ps_mov(program + 3, GMA900_3D_REG_TYPE_OC, 0u,
                     GMA900_3D_A0_DEST_CHANNEL_ALL, GMA900_3D_REG_TYPE_T,
                     GMA900_3D_T_DIFFUSE);
}

/* PS2: DCL s0 (2D sampler); DCL t0 (texcoord, all channels);
 *      TEXLD oC, s0, t0 */
void gma900_3d_build_ps2(uint32_t *program)
{
    gma900_3d_ps_dcl(program + 0, GMA900_3D_REG_TYPE_S, 0u, 0u,
                     GMA900_3D_D0_SAMPLE_TYPE_2D);
    gma900_3d_ps_dcl(program + 3, GMA900_3D_REG_TYPE_T, GMA900_3D_T_TEX0,
                     GMA900_3D_D0_CHANNEL_ALL, GMA900_3D_D0_SAMPLE_TYPE_2D);
    gma900_3d_ps_texld(program + 6, GMA900_3D_REG_TYPE_OC, 0u, 0u,
                       GMA900_3D_REG_TYPE_T, GMA900_3D_T_TEX0);
}

/* common 3D state prefix: invariant set, render target, draw rect (full
 * 256x256 surface), scissor/IAB/logicop off, S2/S4/S5/S6/S7 */
static uint32_t emit_common_state(uint32_t *dw, uint32_t dst_gtt,
                                  uint32_t pitch_bytes, uint32_t s2)
{
    uint32_t *p = dw;
    uint32_t s[8];
    uint32_t mask;

    memset(s, 0, sizeof(s));
    p += gma900_3d_emit_invariant(p);
    p += gma900_3d_emit_buf_info(p, pitch_bytes, dst_gtt);
    p += gma900_3d_emit_dst_buf_vars(p, GMA900_3D_COLOR_BUF_ARGB8888, 0x8u,
                                     0x8u);
    p += gma900_3d_emit_draw_rect(p, 0u, 0u, 255u, 255u);
    p += gma900_3d_emit_scissor_enable(p, 0);
    p += gma900_3d_emit_independent_alpha_blend(p, 0);
    p += gma900_3d_emit_modes4(p, 0u);
    s[2] = s2;
    s[3] = GMA900_3D_S3_NO_WRAPSHORTEST; /* preview.123: kill WRAPSHORTEST */
    s[4] = GMA900_3D_S4_VERTEX;
    s[5] = GMA900_3D_S5_NONE;
    s[6] = GMA900_3D_S6_COLOR;
    s[7] = GMA900_3D_S7_ZERO;
    mask = (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6) |
           (1u << 7); /* 0xFC */
    p += gma900_3d_emit_load_state(p, s, mask);
    return (uint32_t)(p - dw);
}

static void put_vertex_no_tex(uint32_t *v, uint32_t x_bits, uint32_t y_bits,
                              uint32_t z_bits, uint32_t argb)
{
    v[0] = x_bits;
    v[1] = y_bits;
    v[2] = z_bits;
    v[3] = argb;
}

static void put_vertex_tex0(uint32_t *v, uint32_t x_bits, uint32_t y_bits,
                            uint32_t z_bits, uint32_t argb, uint32_t u_bits,
                            uint32_t v_bits)
{
    v[0] = x_bits;
    v[1] = y_bits;
    v[2] = z_bits;
    v[3] = argb;
    v[4] = u_bits;
    v[5] = v_bits;
}

/* T1: solid quad [x0..x1, y0..y1) with a constant vertex colour */
uint32_t gma900_3d_build_solid_quad(uint32_t *dw, uint32_t dst_gtt,
                                    uint32_t pitch_bytes, uint32_t x0,
                                    uint32_t y0, uint32_t x1, uint32_t y1,
                                    uint32_t color, uint32_t z_bits)
{
    uint32_t *p = dw;
    uint32_t ps[GMA900_3D_PS1_DWORDS];
    uint32_t v[6u * GMA900_3D_VERTEX_NO_TEX_DWORDS];
    uint32_t bx0 = gma900_u32_to_f32_bits_bias(x0, 127u);
    uint32_t by0 = gma900_u32_to_f32_bits_bias(y0, 127u);
    uint32_t bx1 = gma900_u32_to_f32_bits_bias(x1, 127u);
    uint32_t by1 = gma900_u32_to_f32_bits_bias(y1, 127u);

    p += emit_common_state(p, dst_gtt, pitch_bytes, GMA900_3D_S2_NONE);
    gma900_3d_build_ps1(ps);
    p += gma900_3d_emit_ps_program(p, ps, 2u);
    put_vertex_no_tex(v + 0u * 4u, bx0, by0, z_bits, color);
    put_vertex_no_tex(v + 1u * 4u, bx1, by0, z_bits, color);
    put_vertex_no_tex(v + 2u * 4u, bx1, by1, z_bits, color);
    put_vertex_no_tex(v + 3u * 4u, bx0, by0, z_bits, color);
    put_vertex_no_tex(v + 4u * 4u, bx1, by1, z_bits, color);
    put_vertex_no_tex(v + 5u * 4u, bx0, by1, z_bits, color);
    p += gma900_3d_emit_prim_trilist(p, v, 6u * GMA900_3D_VERTEX_NO_TEX_DWORDS);
    p += gma900_3d_emit_mi_flush(p, 0u);
    return (uint32_t)(p - dw);
}

/* T2: Gouraud triangle (32,224) red, (224,224) green, (128,32) blue */
uint32_t gma900_3d_build_shaded_triangle(uint32_t *dw, uint32_t dst_gtt,
                                         uint32_t pitch_bytes)
{
    uint32_t *p = dw;
    uint32_t ps[GMA900_3D_PS1_DWORDS];
    uint32_t v[3u * GMA900_3D_VERTEX_NO_TEX_DWORDS];

    p += emit_common_state(p, dst_gtt, pitch_bytes, GMA900_3D_S2_NONE);
    gma900_3d_build_ps1(ps);
    p += gma900_3d_emit_ps_program(p, ps, 2u);
    put_vertex_no_tex(v + 0u * 4u, 0x42000000u, 0x43600000u, 0x3F000000u,
                      0xFFFF0000u); /* (32, 224, 0.5) */
    put_vertex_no_tex(v + 1u * 4u, 0x43600000u, 0x43600000u, 0x3F000000u,
                      0xFF00FF00u); /* (224, 224, 0.5) */
    put_vertex_no_tex(v + 2u * 4u, 0x43000000u, 0x42000000u, 0x3F000000u,
                      0xFF0000FFu); /* (128, 32, 0.5) */
    p += gma900_3d_emit_prim_trilist(p, v, 3u * GMA900_3D_VERTEX_NO_TEX_DWORDS);
    p += gma900_3d_emit_mi_flush(p, 0u);
    return (uint32_t)(p - dw);
}

/* T3: textured quad [x0..x1, y0..y1) sampling a 256x256 ARGB8888 source
 * with u = x/256, v = y/256 (nearest, clamp edge, normalized coords) */
uint32_t gma900_3d_build_textured_quad(uint32_t *dw, uint32_t dst_gtt,
                                       uint32_t pitch_bytes, uint32_t src_gtt,
                                       uint32_t tex_pitch_bytes, uint32_t x0,
                                       uint32_t y0, uint32_t x1, uint32_t y1)
{
    uint32_t *p = dw;
    uint32_t ps[GMA900_3D_PS2_DWORDS];
    uint32_t v[6u * GMA900_3D_VERTEX_TEX0_DWORDS];
    uint32_t bx0 = gma900_u32_to_f32_bits_bias(x0, 127u);
    uint32_t by0 = gma900_u32_to_f32_bits_bias(y0, 127u);
    uint32_t bx1 = gma900_u32_to_f32_bits_bias(x1, 127u);
    uint32_t by1 = gma900_u32_to_f32_bits_bias(y1, 127u);
    /* symmetric UV: u = x/256, v = y/256 (preview.123); with S3 = 0 and the
     * 0.5 DSTORG biases the pixel centre lands on texel (x, y). */
    uint32_t u0 = gma900_u32_to_f32_bits_bias(x0, 119u);
    uint32_t v0 = gma900_u32_to_f32_bits_bias(y0, 119u);
    uint32_t u1 = gma900_u32_to_f32_bits_bias(x1, 119u);
    uint32_t v1 = gma900_u32_to_f32_bits_bias(y1, 119u);
    uint32_t ss2 = (GMA900_3D_FILTER_NEAREST << GMA900_3D_SS2_MAG_FILTER_SHIFT) |
                   (GMA900_3D_FILTER_NEAREST << GMA900_3D_SS2_MIN_FILTER_SHIFT) |
                   (GMA900_3D_MIPFILTER_NONE << GMA900_3D_SS2_MIP_FILTER_SHIFT);
    uint32_t ss3 = (GMA900_3D_TEXCOORDMODE_CLAMP_EDGE
                    << GMA900_3D_SS3_TCX_ADDR_MODE_SHIFT) |
                   (GMA900_3D_TEXCOORDMODE_CLAMP_EDGE
                    << GMA900_3D_SS3_TCY_ADDR_MODE_SHIFT) |
                   (GMA900_3D_TEXCOORDMODE_CLAMP_EDGE
                    << GMA900_3D_SS3_TCZ_ADDR_MODE_SHIFT) |
                   GMA900_3D_SS3_NORMALIZED_COORDS;

    /* the CPU filled the texture source: invalidate the map cache before the
     * sampler reads it (Mesa: MI_FLUSH | FLUSH_MAP_CACHE after texture
     * uploads) */
    p += gma900_3d_emit_mi_flush(p, GMA900_3D_MI_FLUSH_MAP_CACHE);
    p += emit_common_state(p, dst_gtt, pitch_bytes, GMA900_3D_S2_TEX0_2D);
    p += gma900_3d_emit_map_state(p, src_gtt, 256u, 256u, tex_pitch_bytes);
    p += gma900_3d_emit_sampler_state(p, 0u, ss2, ss3);
    gma900_3d_build_ps2(ps);
    p += gma900_3d_emit_ps_program(p, ps, 3u);
    put_vertex_tex0(v + 0u * 6u, bx0, by0, 0x3F000000u, 0xFFFFFFFFu, u0, v0);
    put_vertex_tex0(v + 1u * 6u, bx1, by0, 0x3F000000u, 0xFFFFFFFFu, u1, v0);
    put_vertex_tex0(v + 2u * 6u, bx1, by1, 0x3F000000u, 0xFFFFFFFFu, u1, v1);
    put_vertex_tex0(v + 3u * 6u, bx0, by0, 0x3F000000u, 0xFFFFFFFFu, u0, v0);
    put_vertex_tex0(v + 4u * 6u, bx1, by1, 0x3F000000u, 0xFFFFFFFFu, u1, v1);
    put_vertex_tex0(v + 5u * 6u, bx0, by1, 0x3F000000u, 0xFFFFFFFFu, u0, v1);
    p += gma900_3d_emit_prim_trilist(p, v, 6u * GMA900_3D_VERTEX_TEX0_DWORDS);
    p += gma900_3d_emit_mi_flush(p, 0u);
    return (uint32_t)(p - dw);
}
