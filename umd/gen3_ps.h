/*
 * umd/gen3_ps.h - D3D9 pixel shader (ps_2_0) -> Intel 915G (Gen3) 3-DWORD
 * microcode compiler.
 *
 * Independent & host-testable (no D3D / WDDM dependencies).  Every Gen3
 * encoding is taken from core/gen3_3d.h / docs/reference/i915_reg_3d.h
 * (verified in preview.122/123).
 */
#ifndef GMA900_UMD_GEN3_PS_H
#define GMA900_UMD_GEN3_PS_H

#include <stdint.h>

#define GEN3_PS_MAX_INSNS 123u
#define GEN3_PS_MAX_DWORDS (GEN3_PS_MAX_INSNS * 3u)
#define GEN3_PS_MAX_CONSTS 32u

typedef struct gen3_ps_program {
    uint32_t dwords[GEN3_PS_MAX_DWORDS]; /* 3-DW instructions, no header */
    uint32_t num_insns;
    uint32_t def_mask;                     /* bit N: def cN present */
    uint32_t const_mask;                   /* bit N: cN referenced/defined */
    float def_consts[GEN3_PS_MAX_CONSTS][4];
    uint32_t sampler_mask;                 /* s0..s7 used */
    uint32_t texcoord_mask;                /* t0..t7 used */
    int uses_diffuse;                      /* v0 -> T_DIFFUSE (8) */
    int uses_specular;                     /* v1 -> T_SPECULAR (9) */
} gen3_ps_program;

/* Compile a D3D9 ps_2_0 token stream (first token = D3DPS_VERSION(2,0)).
 * Returns 1 on success; 0 on any unsupported opcode/modifier/register or a
 * malformed/short stream (the caller must fall back to the CPU rasterizer). */
int gen3_ps_compile(const uint32_t *tokens, uint32_t num_tokens,
                    gen3_ps_program *out);

/* fixed-function presets (PS = NULL) */
int gen3_ps_build_ff_diffuse(gen3_ps_program *out);
int gen3_ps_build_ff_tex0_modulate(gen3_ps_program *out);
int gen3_ps_build_ff_tex0_replace(gen3_ps_program *out);

#endif /* GMA900_UMD_GEN3_PS_H */
