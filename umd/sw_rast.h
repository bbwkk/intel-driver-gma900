/*
 * umd/sw_rast.h - portable software 2D rasterizer + SM 2.0 shader
 * interpreter used by gma900umd.dll.  No Windows API dependencies: the same
 * file is compiled into the UMD and into the Linux unit tests
 * (tests/test_sw_rast.c) under ASan/UBSan.
 */
#ifndef GMA900_SW_RAST_H
#define GMA900_SW_RAST_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SW_RAST_MAX_TEX      8
#define SW_RAST_MAX_STREAM   16
#define SW_RAST_MAX_ELEMENTS 32
#define SW_RAST_MAX_VS_CONST 256
#define SW_RAST_MAX_PS_CONST 32

typedef struct sw_rast_tex {
    const uint8_t *data;
    int width, height, pitch;
    int format;                 /* D3DDDIFMT (21/22/28/50/51/...) */
    int addr_u, addr_v;         /* 0 wrap, 1 mirror, 2 clamp, 3 border, 4 mirroronce */
    int min_filter, mag_filter; /* 0 point, 1 linear */
} sw_rast_tex;

typedef struct sw_rast_stream {
    const uint8_t *base;
    int stride;
} sw_rast_stream;

typedef struct sw_rast_element {
    int stream, offset, type, usage, usage_index;
} sw_rast_element;

typedef struct sw_rast_context {
    uint8_t *rt;
    int rt_width, rt_height, rt_pitch, rt_format;
    int vp_x, vp_y, vp_w, vp_h;
    int scissor_enable, sc_left, sc_top, sc_right, sc_bottom;
    int blend_enable, src_blend, dest_blend, blend_op;
    int separate_alpha, src_blend_alpha, dest_blend_alpha, blend_op_alpha;
    uint32_t blend_factor;
    int color_write_enable;
    const uint32_t *vs_code;
    int vs_len;
    const uint32_t *ps_code;
    int ps_len;
    float vs_const[SW_RAST_MAX_VS_CONST][4];
    float ps_const[SW_RAST_MAX_PS_CONST][4];
    int vs_const_i[16][4];
    int ps_const_i[16][4];
    int ps_const_b[16];
    sw_rast_stream streams[SW_RAST_MAX_STREAM];
    sw_rast_element elements[SW_RAST_MAX_ELEMENTS];
    int element_count;
    sw_rast_tex tex[SW_RAST_MAX_TEX];
    /* statistics (reset by the caller before a draw if needed) */
    uint32_t stat_pixels;
    uint32_t stat_triangles;
    uint32_t stat_draws;
    uint32_t stat_fast;
    /* preview.111: bounding box (half-open) of pixels written by the draw */
    int bbox_x0, bbox_y0, bbox_x1, bbox_y1;
} sw_rast_context;

/*
 * Draw `primitive_count` primitives of `primitive_type` (D3DPT_* values:
 * 4 = triangle list, 5 = triangle strip, 6 = triangle fan).  `indices` is an
 * optional array of vertex indices (NULL = sequential from `base_vertex`).
 * Returns 0 on success, negative if a shader failed to parse.
 */
int sw_rast_draw(sw_rast_context *c, int primitive_type,
                 int primitive_count, const uint32_t *indices,
                 int base_vertex);

/* Shader introspection for diagnostics/logging: fills `seen[opcode] = 1`
 * (array of 128 entries) and returns the number of instructions. */
int sw_rast_collect_opcodes(const uint32_t *code, int len,
                            unsigned char *seen /* 0x10000? use 256 */);

/* Formats the opcode sequence ("31,31,1,1,65535") for diagnostics. */
int sw_rast_format_opcodes(const uint32_t *code, int len, char *buf, int cap);

/* Test hook: when non-zero all fast paths (quad, blur, light) are bypassed
 * and the generic float interpreter is used. */
extern int sw_rast_no_fast_override;

/* preview.124: evaluate one vertex of the current pipeline (same transform
 * as the software rasterizer): clip-space position, diffuse, specular and
 * all 8 texcoords.  Used by the hardware 3D path. */
int sw_rast_decl_is_positiont(const sw_rast_context *c);

int sw_rast_vertex_eval(const sw_rast_context *c, int vtx, float pos[4],
                        float d0[4], float d1[4], float t[8][4]);

/* Transforms one vertex and returns its clip position and t0 (diagnostics). */
int sw_rast_debug_vertex(const sw_rast_context *c, int vtx, float pos[4],
                         float t0[4], float vin[4][4]);

/* Fast-path classification of a pixel shader program (for stats/tests). */
enum {
    SW_PS_GENERIC = 0,
    SW_PS_SOLID   = 1,
    SW_PS_TEX     = 2,
    SW_PS_TEX_MUL_CONST = 3
};
int sw_rast_ps_classify(const uint32_t *code, int len);

#ifdef __cplusplus
}
#endif

#endif /* GMA900_SW_RAST_H */
