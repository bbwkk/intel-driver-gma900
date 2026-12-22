/*
 * umd/umd_3d.h - hardware 3D draw path: Gen3 3D DMA batch builder.
 *
 * Platform independent (host-testable).  Works on top of umd_cmd_state
 * (umd/umd_cmd.h): emits the full Gen3 3D state + 3DPRIMITIVE TRIANGLELIST
 * into the 'G9CM' command buffer, with patch entries for the render target
 * (3DSTATE_BUF_INFO_CMD DW2, write) and textures (3DSTATE_MAP_STATE MS2,
 * read).
 */
#ifndef GMA900_UMD_UMD_3D_H
#define GMA900_UMD_UMD_3D_H

#include <stdint.h>
#include "umd_cmd.h"
#include "gen3_ps.h"
#include "../core/gen3_3d.h"

#define UMD_3D_MAX_TEX 8u
#define UMD_3D_MAX_TRIS_PER_BATCH 150u
#define UMD_3D_MAX_BATCH_BYTES 30720u

typedef struct umd_3d_tex {
    uint32_t hAlloc;
    uint32_t width, height, pitch;
    uint32_t mag_filter, min_filter; /* D3DTEXF_* */
    uint32_t addr_u, addr_v;         /* D3DTADDRESS_* */
} umd_3d_tex;

typedef struct umd_3d_vertex {
    float x, y, z;
    uint32_t diffuse;
    float u[4], v[4];
} umd_3d_vertex;

typedef struct umd_3d_draw {
    uint32_t hRt;
    uint32_t rt_w, rt_h, rt_pitch;
    umd_3d_tex tex[UMD_3D_MAX_TEX];
    const gen3_ps_program *ps;
    const float (*ps_consts)[4];
    int blend_enable;
    uint32_t src_blend, dest_blend, blend_op, blend_factor;
    int scissor_enable;
    uint32_t sc_xmin, sc_ymin, sc_xmax, sc_ymax;
    const umd_3d_vertex *verts; /* num_tris * 3 */
    uint32_t num_tris;
} umd_3d_draw;

/* 1 = hardware 3D allowed in this process (cached; GMA900_HW3D env /
 * gma900_hw3d.off marker / dwm.exe opt-in), 0 = fall back to sw_rast */
int umd_hw3d_is_enabled(void);

/* Emit the draw; returns 1 on success, 0 when unsupported (caller falls
 * back to sw_rast; nothing is emitted in that case). */
int umd_3d_emit_draw(umd_cmd_state *cb, const umd_3d_draw *d);

#endif /* GMA900_UMD_UMD_3D_H */
