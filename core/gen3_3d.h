/*
 * core/gen3_3d.h - Intel GMA 900 (Gen3, 915G/915GM Alviso) 3D engine:
 * command words, bitfields and packet emitters.
 *
 * Every constant is verified against the Mesa i915 driver register header
 * (src/gallium/drivers/i915/i915_reg.h, MIT; the verbatim excerpt is in
 * docs/reference/i915_reg_3d.h) and the packet shapes against the i915
 * emit sources (i915_state_immediate.c, i915_state_emit.c, i915_fpc_emit.c,
 * i915_fpc_translate.c, i915_state_sampler.c, i915_prim_emit.c).
 *
 * Portable C (compiles in gma900.sys and in the Linux host unit tests).
 */
#ifndef GMA900_GEN3_3D_H
#define GMA900_GEN3_3D_H

#include <stdint.h>

/* ---- 3D command words (i915_reg.h) ---- */
#define GMA900_3D_CMD_3D 0x60000000u /* CMD_3D = 3 << 29 */

/* 3DSTATE_BUF_INFO_CMD: DW0 = 0x7d8e0001, DW1 = id | pitch, DW2 = address */
#define GMA900_3D_BUF_INFO_CMD 0x7d8e0001u
#define GMA900_3D_BUF_3D_ID_COLOR_BACK (3u << 24)
#define GMA900_3D_BUF_3D_PITCH(x) (((x) / 4u) << 2)
#define GMA900_3D_BUF_3D_ADDR(x) ((x) & ~3u)

/* 3DSTATE_DST_BUF_VARS_CMD: DW0 = 0x7d850000, DW1 = format | bias */
#define GMA900_3D_DST_BUF_VARS_CMD 0x7d850000u
#define GMA900_3D_COLOR_BUF_ARGB8888 (3u << 8)
#define GMA900_3D_DSTORG_HORT_BIAS(x) ((x) << 20)
#define GMA900_3D_DSTORG_VERT_BIAS(x) ((x) << 16)

/* 3DSTATE_DRAW_RECT_CMD: DW0 = 0x7d800003, DW1 = 0, DW2 = min, DW3 = max
 * (inclusive), DW4 = origin */
#define GMA900_3D_DRAW_RECT_CMD 0x7d800003u
#define GMA900_3D_DRAW_YMIN(x) ((x) << 16)
#define GMA900_3D_DRAW_XMIN(x) (x)
#define GMA900_3D_DRAW_YMAX(x) ((x) << 16)
#define GMA900_3D_DRAW_XMAX(x) (x)
#define GMA900_3D_DRAW_YORG(x) ((x) << 16)
#define GMA900_3D_DRAW_XORG(x) (x)
#define GMA900_3D_DRAW_RECT_DIS_DEPTH_OFS (1u << 30)

/* 3DSTATE_SCISSOR_ENABLE_CMD: base 0x7c800000, enable = 3, disable = 2 */
#define GMA900_3D_SCISSOR_ENABLE_CMD 0x7c800000u
#define GMA900_3D_SCISSOR_ENABLE 0x00000003u
#define GMA900_3D_SCISSOR_DISABLE 0x00000002u

/* 3DSTATE_INDEPENDENT_ALPHA_BLEND: base 0x6b000000, 1 DW */
#define GMA900_3D_INDEPENDENT_ALPHA_BLEND_CMD 0x6b000000u
#define GMA900_3D_IAB_MODIFY_ENABLE (1u << 23)
#define GMA900_3D_IAB_ENABLE (1u << 22)

/* 3DSTATE_MODES_4: base 0x6d000000, 1 DW; logic op enable = bit 23 */
#define GMA900_3D_MODES_4_CMD 0x6d000000u
#define GMA900_3D_MODES_4_LOGICOP_ENABLE (1u << 23)

/* 3DSTATE_LOAD_STATE_IMMEDIATE_1: DW0 = 0x7d040000 | (s_mask << 4) |
 * (popcount(s_mask) - 1); dwords follow in ascending S order. */
#define GMA900_3D_LOAD_STATE_IMMEDIATE_1 0x7d040000u
#define GMA900_3D_I1_LOAD_S(n) (1u << (4u + (n)))

/* S2 : texture coordinate formats, 4 bits per unit (T0..T7) */
#define GMA900_3D_TEXCOORDFMT_2D 0x0u
#define GMA900_3D_TEXCOORDFMT_NOT_PRESENT 0xfu
#define GMA900_3D_S2_TEXCOORD_FMT(unit, fmt) ((fmt) << ((unit) * 4u))
#define GMA900_3D_S2_NONE 0xFFFFFFFFu /* all 8 units NOT_PRESENT */
#define GMA900_3D_S2_TEX0_2D 0xFFFFFFF0u /* T0 = 2D, T1..T7 = NOT_PRESENT */

/* S4 : vertex format / rasterization */
#define GMA900_3D_S4_VFMT_XYZ (1u << 6)
#define GMA900_3D_S4_VFMT_COLOR (1u << 10)
#define GMA900_3D_S4_CULLMODE_NONE (1u << 13)
#define GMA900_3D_S4_FLATSHADE_ALPHA (1u << 18)
#define GMA900_3D_S4_LINE_WIDTH_ONE (0x2u << 19)
#define GMA900_3D_S4_POINT_WIDTH_SHIFT 23
/* 3DSTATE_PIXEL_SHADER_CONSTANTS: base | (4 * N) */
#define GMA900_3D_PIXEL_SHADER_CONSTANTS 0x7d060000u

#define GMA900_3D_S4_VERTEX                                                    \
    (GMA900_3D_S4_VFMT_XYZ | GMA900_3D_S4_VFMT_COLOR |                        \
     GMA900_3D_S4_CULLMODE_NONE | GMA900_3D_S4_FLATSHADE_ALPHA |              \
     GMA900_3D_S4_LINE_WIDTH_ONE)

/* S5 : all tests disabled (write enables on, no stencil/dither) */
#define GMA900_3D_S5_NONE 0u

/* S6 : color write enable (bit 2), tristrip provoker vertex = 2 */
#define GMA900_3D_S6_COLOR_WRITE_ENABLE (1u << 2)
#define GMA900_3D_S6_TRISTRIP_PV_SHIFT 0
#define GMA900_3D_S6_COLOR (GMA900_3D_S6_COLOR_WRITE_ENABLE | (2u << 0))

/* S7 : depth offset constant */
#define GMA900_3D_S7_ZERO 0u

/* S3 : texture coordinate wrap-shortest control - must be loaded as 0 so
 * the U/V coordinates are interpolated linearly (otherwise WRAPSHORTEST
 * flips a coordinate delta > 0.5 on the U axis: preview.123) */
#define GMA900_3D_S3_NO_WRAPSHORTEST 0u

/* float32 bits of 0.5f (z of the test vertices); integer coordinates and
 * x/256 are built by gma900_u32_to_f32_bits_bias (no x87 in the kernel) */
#define GMA900_3D_F32_HALF 0x3F000000u

#define GMA900_3D_VERTEX_NO_TEX_DWORDS 4u /* x, y, z, argb */
#define GMA900_3D_VERTEX_TEX0_DWORDS 6u   /* x, y, z, argb, u, v */

/* ---- pixel shader instruction fields (i915_reg.h) ---- */
#define GMA900_3D_REG_TYPE_R 0u
#define GMA900_3D_REG_TYPE_T 1u
#define GMA900_3D_REG_TYPE_CONST 2u
#define GMA900_3D_REG_TYPE_S 3u
#define GMA900_3D_REG_TYPE_OC 4u
#define GMA900_3D_REG_TYPE_OD 5u
#define GMA900_3D_REG_TYPE_U 6u
#define GMA900_3D_T_TEX0 0u
#define GMA900_3D_T_DIFFUSE 8u
#define GMA900_3D_SRC_X 0u
#define GMA900_3D_SRC_Y 1u
#define GMA900_3D_SRC_Z 2u
#define GMA900_3D_SRC_W 3u
#define GMA900_3D_D0_DCL (0x19u << 24)
#define GMA900_3D_D0_SAMPLE_TYPE_SHIFT 22u
#define GMA900_3D_D0_SAMPLE_TYPE_2D (0x0u << 22)
#define GMA900_3D_D0_TYPE_SHIFT 19u
#define GMA900_3D_D0_NR_SHIFT 14u
#define GMA900_3D_D0_CHANNEL_X (1u << 10)
#define GMA900_3D_D0_CHANNEL_Y (2u << 10)
#define GMA900_3D_D0_CHANNEL_ALL (0xFu << 10)
#define GMA900_3D_A0_ADD (0x1u << 24)
#define GMA900_3D_A0_MOV (0x2u << 24)
#define GMA900_3D_A0_MUL (0x3u << 24)
#define GMA900_3D_A0_MAD (0x4u << 24)
#define GMA900_3D_A0_DP3 (0x6u << 24)
#define GMA900_3D_A0_DP4 (0x7u << 24)
#define GMA900_3D_A0_FRC (0x8u << 24)
#define GMA900_3D_A0_RCP (0x9u << 24)
#define GMA900_3D_A0_RSQ (0xau << 24)
#define GMA900_3D_A0_MIN (0xeu << 24)
#define GMA900_3D_A0_MAX (0xfu << 24)
#define GMA900_3D_A0_DEST_SATURATE (1u << 22)
#define GMA900_3D_A0_DEST_TYPE_SHIFT 19u
#define GMA900_3D_A0_DEST_NR_SHIFT 14u
#define GMA900_3D_A0_DEST_CHANNEL_ALL (0xFu << 10)
#define GMA900_3D_A0_SRC0_TYPE_SHIFT 7u
#define GMA900_3D_A0_SRC0_NR_SHIFT 2u
#define GMA900_3D_A1_SWIZZLE_XYZW 0x01230000u /* .xyzw channel swizzle word */
#define GMA900_3D_T0_TEXLD (0x15u << 24)
#define GMA900_3D_T0_DEST_TYPE_SHIFT 19u
#define GMA900_3D_T0_DEST_NR_SHIFT 14u
#define GMA900_3D_T0_SAMPLER_NR_SHIFT 0u
#define GMA900_3D_T1_ADDRESS_REG_TYPE_SHIFT 24u
#define GMA900_3D_T1_ADDRESS_REG_NR_SHIFT 17u

/* ---- 3DSTATE_MAP_STATE (5 DW for one map) ---- */
#define GMA900_3D_MAP_STATE 0x7d000000u
#define GMA900_3D_MAP_STATE_ENABLE 0x00000001u
#define GMA900_3D_MS3_HEIGHT_SHIFT 21u
#define GMA900_3D_MS3_WIDTH_SHIFT 10u
#define GMA900_3D_MAPSURF_32BIT (3u << 7)
#define GMA900_3D_MT_32BIT_ARGB8888 (0u << 3)
#define GMA900_3D_MS4_PITCH_SHIFT 21u
#define GMA900_3D_MS4_CUBE_FACE_ENA_MASK (0x3Fu << 15)

/* ---- 3DSTATE_SAMPLER_STATE (5 DW for one sampler) ---- */
#define GMA900_3D_SAMPLER_STATE 0x7d010000u
#define GMA900_3D_SAMPLER_STATE_ENABLE 0x00000001u
#define GMA900_3D_SS2_MIP_FILTER_SHIFT 20u
#define GMA900_3D_SS2_MAG_FILTER_SHIFT 17u
#define GMA900_3D_SS2_MIN_FILTER_SHIFT 14u
#define GMA900_3D_FILTER_NEAREST 0u
#define GMA900_3D_MIPFILTER_NONE 0u
#define GMA900_3D_SS3_TCX_ADDR_MODE_SHIFT 12u
#define GMA900_3D_SS3_TCY_ADDR_MODE_SHIFT 9u
#define GMA900_3D_SS3_TCZ_ADDR_MODE_SHIFT 6u
#define GMA900_3D_TEXCOORDMODE_CLAMP_EDGE 2u
#define GMA900_3D_SS3_NORMALIZED_COORDS (1u << 5)
#define GMA900_3D_SS3_TEXTUREMAP_INDEX_SHIFT 1u

/* ---- 3DSTATE_PIXEL_SHADER_PROGRAM : DW0 = base | (3*N - 1) ---- */
#define GMA900_3D_PIXEL_SHADER_PROGRAM 0x7d050000u

/* ---- 3DPRIMITIVE / PRIM3D_INLINE ---- */
#define GMA900_3D_PRIM3D_INLINE 0x7f000000u /* _3DPRIMITIVE | (0x1f << 24) */
#define GMA900_3D_PRIM3D_TRILIST (0x0u << 18)

/* ---- MI_FLUSH ---- */
#define GMA900_3D_MI_FLUSH 0x02000000u
#define GMA900_3D_MI_FLUSH_MAP_CACHE (1u << 0)
#define GMA900_3D_MI_FLUSH_INHIBIT_RENDER_CACHE (1u << 2)

/* ---- emit helpers (each returns the number of dwords written) ---- */
uint32_t gma900_u32_to_f32_bits_bias(uint32_t n, uint32_t exp_bias);
uint32_t gma900_3d_emit_invariant(uint32_t *dw); /* 12 DW: Mesa invariant set */
uint32_t gma900_3d_emit_buf_info(uint32_t *dw, uint32_t pitch_bytes,
                                 uint32_t dst_gtt); /* 3 DW */
uint32_t gma900_3d_emit_dst_buf_vars(uint32_t *dw, uint32_t format,
                                     uint32_t hort_bias,
                                     uint32_t vert_bias); /* 2 DW */
uint32_t gma900_3d_emit_draw_rect(uint32_t *dw, uint32_t xmin, uint32_t ymin,
                                  uint32_t xmax, uint32_t ymax); /* 5 DW */
uint32_t gma900_3d_emit_scissor_enable(uint32_t *dw, int enable); /* 1 DW */
uint32_t gma900_3d_emit_independent_alpha_blend(uint32_t *dw, int enable);
uint32_t gma900_3d_emit_modes4(uint32_t *dw, uint32_t flags); /* 1 DW */
uint32_t gma900_3d_emit_load_state(uint32_t *dw, const uint32_t *s,
                                   uint32_t s_mask); /* 1 + popcount DW */
uint32_t gma900_3d_emit_map_state(uint32_t *dw, uint32_t src_gtt,
                                  uint32_t width, uint32_t height,
                                  uint32_t pitch_bytes); /* 5 DW */
uint32_t gma900_3d_emit_sampler_state(uint32_t *dw, uint32_t map_index,
                                      uint32_t ss2, uint32_t ss3); /* 5 DW */
uint32_t gma900_3d_emit_ps_program(uint32_t *dw, const uint32_t *insns,
                                   uint32_t n_insns); /* 1 + 3*N DW */
uint32_t gma900_3d_emit_prim_trilist(uint32_t *dw, const uint32_t *verts,
                                     uint32_t n_vertex_dwords); /* 1 + N */
uint32_t gma900_3d_emit_mi_flush(uint32_t *dw, uint32_t flags); /* 1 DW */

/* pixel shader 3-DW instruction constructors */
void gma900_3d_ps_dcl(uint32_t *insn, uint32_t type, uint32_t nr,
                      uint32_t channels, uint32_t sample_type);
void gma900_3d_ps_mov(uint32_t *insn, uint32_t dst_type, uint32_t dst_nr,
                      uint32_t mask, uint32_t src0_type, uint32_t src0_nr);
void gma900_3d_ps_texld(uint32_t *insn, uint32_t dst_type, uint32_t dst_nr,
                        uint32_t sampler, uint32_t coord_type,
                        uint32_t coord_nr);

/* standard programs: PS1 = DCL t8; MOV oC, t8 (6 DW),
 *                     PS2 = DCL s0; DCL t0; TEXLD oC, s0, t0 (9 DW) */
#define GMA900_3D_PS1_DWORDS 6u
#define GMA900_3D_PS2_DWORDS 9u
void gma900_3d_build_ps1(uint32_t *program); /* 6 DW, no header */
void gma900_3d_build_ps2(uint32_t *program); /* 9 DW, no header */

/* complete 3D batches (state + primitive(s) + MI_FLUSH); return dwords */
uint32_t gma900_3d_build_solid_quad(uint32_t *dw, uint32_t dst_gtt,
                                    uint32_t pitch_bytes, uint32_t x0,
                                    uint32_t y0, uint32_t x1, uint32_t y1,
                                    uint32_t color, uint32_t z_bits);
uint32_t gma900_3d_build_shaded_triangle(uint32_t *dw, uint32_t dst_gtt,
                                         uint32_t pitch_bytes);
uint32_t gma900_3d_build_textured_quad(uint32_t *dw, uint32_t dst_gtt,
                                       uint32_t pitch_bytes, uint32_t src_gtt,
                                       uint32_t tex_pitch_bytes, uint32_t x0,
                                       uint32_t y0, uint32_t x1, uint32_t y1);

#endif /* GMA900_GEN3_3D_H */
