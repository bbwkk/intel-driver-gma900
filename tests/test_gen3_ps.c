/*
 * tests/test_gen3_ps.c - D3D9 ps_2_0 -> Gen3 microcode compiler tests
 * (umd/gen3_ps.c).  The expected Gen3 words are verified against the
 * preview.122/123 encodings (core/gen3_3d.h, docs/reference/i915_reg_3d.h).
 */
#include "framework.h"

#include "../core/gma900_cmd.h"
#include "../core/gen3_3d.h"
#include "../umd/gen3_ps.h"

#include <string.h>

/* D3D9 ps_2_0 token builders (d3d9types.h) */
#define PS_VER 0xFFFF0200u
#define PS_REG_TEMP 0u
#define PS_REG_INPUT 1u
#define PS_REG_CONST 2u
#define PS_REG_TEXTURE 3u
#define PS_REG_COLOROUT 8u
#define PS_REG_SAMPLER 10u
#define PS_NOSWIZZLE 0xE4u

static uint32_t t_op(uint32_t opcode, uint32_t len)
{
    return (opcode & 0xFFFFu) | ((len & 0xFu) << 24);
}

static uint32_t t_dst(uint32_t regtype, uint32_t nr, uint32_t wmask,
                      uint32_t dmod)
{
    return (nr & 0x7FFu) | ((wmask & 0xFu) << 16) | ((dmod & 0xFu) << 20) |
           ((regtype & 7u) << 28) | (((regtype >> 3) & 3u) << 11);
}

static uint32_t t_src(uint32_t regtype, uint32_t nr, uint32_t swz,
                      uint32_t smod)
{
    return (nr & 0x7FFu) | ((swz & 0xFFu) << 16) | ((smod & 0xFu) << 24) |
           ((regtype & 7u) << 28) | (((regtype >> 3) & 3u) << 11);
}

static uint32_t f2bits(float f)
{
    uint32_t u;

    memcpy(&u, &f, 4);
    return u;
}

TEST_CASE(test_gen3_ps_mov_diffuse)
{
    const uint32_t shader[] = {
        PS_VER,
        t_op(1u, 3u), t_dst(PS_REG_COLOROUT, 0u, 0xFu, 0u),
        t_src(PS_REG_INPUT, 0u, PS_NOSWIZZLE, 0u),
        0x0000FFFFu,
    };
    gen3_ps_program p;
    uint32_t ps1[GMA900_3D_PS1_DWORDS];

    CHECK(gen3_ps_compile(shader, sizeof(shader) / sizeof(shader[0]), &p));
    CHECK_EQ_U32(p.num_insns, 2u);
    CHECK_EQ_U32(p.uses_diffuse, 1);
    CHECK_EQ_U32(p.texcoord_mask, 0u);
    CHECK_EQ_U32(p.sampler_mask, 0u);
    gma900_3d_build_ps1(ps1);
    CHECK_EQ_U32(p.dwords[0], ps1[0]); /* DCL t8 */
    CHECK_EQ_U32(p.dwords[1], ps1[1]);
    CHECK_EQ_U32(p.dwords[2], ps1[2]);
    CHECK_EQ_U32(p.dwords[3], ps1[3]); /* MOV oC, t8 */
    CHECK_EQ_U32(p.dwords[4], ps1[4]);
    CHECK_EQ_U32(p.dwords[5], ps1[5]);

    /* the fixed-function preset builds the same program */
    CHECK(gen3_ps_build_ff_diffuse(&p));
    CHECK_EQ_U32(p.num_insns, 2u);
    CHECK_EQ_U32(p.dwords[0], 0x190A3C00u);
    CHECK_EQ_U32(p.dwords[3], 0x02203CA0u);
    CHECK_EQ_U32(p.dwords[4], 0x01230000u);
}

TEST_CASE(test_gen3_ps_texld_and_mov)
{
    const uint32_t shader[] = {
        PS_VER,
        t_op(31u, 3u), 0x00000000u, t_dst(PS_REG_TEXTURE, 0u, 0xFu, 0u),
        t_op(31u, 3u), (2u << 27), t_dst(PS_REG_SAMPLER, 0u, 0xFu, 0u),
        t_op(66u, 4u), t_dst(PS_REG_TEMP, 0u, 0xFu, 0u),
        t_src(PS_REG_TEXTURE, 0u, PS_NOSWIZZLE, 0u),
        t_src(PS_REG_SAMPLER, 0u, PS_NOSWIZZLE, 0u),
        t_op(1u, 3u), t_dst(PS_REG_COLOROUT, 0u, 0xFu, 0u),
        t_src(PS_REG_TEMP, 0u, PS_NOSWIZZLE, 0u),
        0x0000FFFFu,
    };
    gen3_ps_program p;

    CHECK(gen3_ps_compile(shader, sizeof(shader) / sizeof(shader[0]), &p));
    CHECK_EQ_U32(p.num_insns, 4u);
    CHECK_EQ_U32(p.texcoord_mask, 1u);
    CHECK_EQ_U32(p.sampler_mask, 1u);
    /* DCL t0 = 0x19083C00; DCL s0 = 0x19180000 */
    CHECK_EQ_U32(p.dwords[0], 0x19083C00u);
    CHECK_EQ_U32(p.dwords[3], 0x19180000u);
    /* TEXLD r0, t0, s0: T0_TEXLD | dest R0; T1 = t0 */
    CHECK_EQ_U32(p.dwords[6], 0x15000000u);
    CHECK_EQ_U32(p.dwords[7], 0x01000000u);
    CHECK_EQ_U32(p.dwords[8], 0u);
    /* MOV oC, r0 */
    CHECK_EQ_U32(p.dwords[9], 0x02203C00u);
    CHECK_EQ_U32(p.dwords[10], 0x01230000u);
    CHECK_EQ_U32(p.dwords[11], 0u);
}

TEST_CASE(test_gen3_ps_def_and_mad_saturate)
{
    const uint32_t shader[] = {
        PS_VER,
        t_op(31u, 3u), 0x00000000u, t_dst(PS_REG_TEXTURE, 0u, 0xFu, 0u),
        t_op(31u, 3u), (2u << 27), t_dst(PS_REG_SAMPLER, 0u, 0xFu, 0u),
        t_op(81u, 6u), t_dst(PS_REG_CONST, 0u, 0xFu, 0u),
        f2bits(0.5f), f2bits(0.5f), f2bits(0.5f), f2bits(1.0f),
        t_op(66u, 4u), t_dst(PS_REG_TEMP, 0u, 0xFu, 0u),
        t_src(PS_REG_TEXTURE, 0u, PS_NOSWIZZLE, 0u),
        t_src(PS_REG_SAMPLER, 0u, PS_NOSWIZZLE, 0u),
        t_op(4u, 5u), t_dst(PS_REG_COLOROUT, 0u, 0xFu, 1u /* SATURATE */),
        t_src(PS_REG_TEMP, 0u, PS_NOSWIZZLE, 0u),
        t_src(PS_REG_CONST, 0u, PS_NOSWIZZLE, 0u),
        t_src(PS_REG_INPUT, 0u, PS_NOSWIZZLE, 0u),
        0x0000FFFFu,
    };
    gen3_ps_program p;

    CHECK(gen3_ps_compile(shader, sizeof(shader) / sizeof(shader[0]), &p));
    CHECK_EQ_U32(p.def_mask, 1u);
    CHECK_EQ_U32(p.def_consts[0][0] == 0.5f, 1);
    CHECK_EQ_U32(p.def_consts[0][3] == 1.0f, 1);
    CHECK_EQ_U32(p.num_insns, 5u); /* DCL t0, DCL s0, DCL t8, TEXLD, MAD */
    CHECK_EQ_U32(p.uses_diffuse, 1);
    /* MAD oC, r0, c0, t8 with SATURATE:
     * A0 = A0_MAD | OC<<19 | 0xF<<10 | SATURATE | R0 src0 */
    CHECK_EQ_U32(p.dwords[(p.num_insns - 1u) * 3u + 0u], 0x04603C00u);
    CHECK_EQ_U32(p.dwords[(p.num_insns - 1u) * 3u + 1u], 0x01234001u);
    CHECK_EQ_U32(p.dwords[(p.num_insns - 1u) * 3u + 2u], 0x23280123u);
}

TEST_CASE(test_gen3_ps_lrp_expansion)
{
    const uint32_t shader[] = {
        PS_VER,
        t_op(18u, 5u), t_dst(PS_REG_COLOROUT, 0u, 0xFu, 0u),
        t_src(PS_REG_CONST, 0u, PS_NOSWIZZLE, 0u),
        t_src(PS_REG_TEMP, 0u, PS_NOSWIZZLE, 0u),
        t_src(PS_REG_TEMP, 1u, PS_NOSWIZZLE, 0u),
        0x0000FFFFu,
    };
    gen3_ps_program p;

    CHECK(gen3_ps_compile(shader, sizeof(shader) / sizeof(shader[0]), &p));
    CHECK_EQ_U32(p.num_insns, 2u);
    /* ADD r15, r0, -r1: dest R15, src1 negated */
    CHECK_EQ_U32(p.dwords[0] & 0xFF000000u, 0x01000000u); /* A0_ADD */
    CHECK_EQ_U32(p.dwords[0] & (0xFu << 14), 15u << 14);
    CHECK_EQ_U32(p.dwords[1], 0x01230189u); /* .xyzw swizzle + neg src1 */
    CHECK_EQ_U32(p.dwords[2], 0xAB000000u); /* src1 Z/W negated */
    /* MAD oC, c0, r15, r1 */
    CHECK_EQ_U32(p.dwords[3] & 0xFF000000u, 0x04000000u); /* A0_MAD */
    CHECK_EQ_U32(p.dwords[4], 0x01230000u | (15u << 8) | 0x0001u);
    CHECK_EQ_U32(p.dwords[5],
                 (2u << 28) | (3u << 24) | (1u << 16) | 0x123u);
}

TEST_CASE(test_gen3_ps_blur_shader)
{
    /* 8-tap blur-like shader: 8 x texld + mad + lrp (DWM / Aero Glass style) */
    uint32_t sh[128];
    uint32_t n = 0;
    uint32_t i;
    gen3_ps_program p;
    uint32_t cmd[3u + GEN3_PS_MAX_DWORDS + 2u];
    uint32_t ndw;

    sh[n++] = PS_VER;
    sh[n++] = t_op(31u, 3u);
    sh[n++] = 0x00000000u;
    sh[n++] = t_dst(PS_REG_TEXTURE, 0u, 0xFu, 0u);
    sh[n++] = t_op(31u, 3u);
    sh[n++] = (2u << 27);
    sh[n++] = t_dst(PS_REG_SAMPLER, 0u, 0xFu, 0u);
    sh[n++] = t_op(81u, 6u);
    sh[n++] = t_dst(PS_REG_CONST, 0u, 0xFu, 0u);
    sh[n++] = f2bits(0.125f);
    sh[n++] = f2bits(0.125f);
    sh[n++] = f2bits(0.125f);
    sh[n++] = f2bits(0.0f);
    for (i = 0; i < 8u; i++) {
        sh[n++] = t_op(66u, 4u);
        sh[n++] = t_dst(PS_REG_TEMP, i == 0u ? 0u : 1u, 0xFu, 0u);
        sh[n++] = t_src(PS_REG_TEXTURE, 0u, PS_NOSWIZZLE, 0u);
        sh[n++] = t_src(PS_REG_SAMPLER, 0u, PS_NOSWIZZLE, 0u);
        if (i > 0u) {
            sh[n++] = t_op(4u, 5u); /* mad r0, r0, c0, r1 */
            sh[n++] = t_dst(PS_REG_TEMP, 0u, 0xFu, 0u);
            sh[n++] = t_src(PS_REG_TEMP, 0u, PS_NOSWIZZLE, 0u);
            sh[n++] = t_src(PS_REG_CONST, 0u, PS_NOSWIZZLE, 0u);
            sh[n++] = t_src(PS_REG_TEMP, 1u, PS_NOSWIZZLE, 0u);
        }
    }
    sh[n++] = t_op(18u, 5u); /* lrp oC0, c0, r0, r1 */
    sh[n++] = t_dst(PS_REG_COLOROUT, 0u, 0xFu, 0u);
    sh[n++] = t_src(PS_REG_CONST, 0u, PS_NOSWIZZLE, 0u);
    sh[n++] = t_src(PS_REG_TEMP, 0u, PS_NOSWIZZLE, 0u);
    sh[n++] = t_src(PS_REG_TEMP, 1u, PS_NOSWIZZLE, 0u);
    sh[n++] = 0x0000FFFFu;

    CHECK(gen3_ps_compile(sh, n, &p));
    CHECK(p.num_insns > 0u);
    CHECK(p.num_insns <= GEN3_PS_MAX_INSNS);
    CHECK_EQ_U32(p.def_mask, 1u);
    /* the program packet must pass the KMD's command whitelist */
    ndw = gma900_3d_emit_ps_program(cmd, p.dwords, p.num_insns);
    cmd[ndw++] = GMA900_3D_MI_FLUSH;
    {
        uint32_t cnt = 0;

        CHECK(gma900_cmd_validate(cmd, ndw, &cnt));
        CHECK_EQ_U32(cnt, 2u);
    }
}

TEST_CASE(test_gen3_ps_unsupported)
{
    gen3_ps_program p;
    /* texkill (65) is not supported -> compiler must refuse */
    const uint32_t texkill[] = {
        PS_VER,
        t_op(65u, 2u), t_dst(PS_REG_TEMP, 0u, 0xFu, 0u),
        0x0000FFFFu,
    };
    /* pow (32) unsupported */
    const uint32_t pow_sh[] = {
        PS_VER,
        t_op(32u, 5u), t_dst(PS_REG_COLOROUT, 0u, 0xFu, 0u),
        t_src(PS_REG_TEMP, 0u, PS_NOSWIZZLE, 0u),
        t_src(PS_REG_TEMP, 1u, PS_NOSWIZZLE, 0u),
        t_src(PS_REG_TEMP, 2u, PS_NOSWIZZLE, 0u),
        0x0000FFFFu,
    };
    /* BIAS source modifier unsupported */
    const uint32_t bias[] = {
        PS_VER,
        t_op(1u, 3u), t_dst(PS_REG_COLOROUT, 0u, 0xFu, 0u),
        t_src(PS_REG_INPUT, 0u, PS_NOSWIZZLE, 2u /* BIAS */),
        0x0000FFFFu,
    };
    /* r14 is the compiler temporary */
    const uint32_t r14[] = {
        PS_VER,
        t_op(1u, 3u), t_dst(PS_REG_COLOROUT, 0u, 0xFu, 0u),
        t_src(PS_REG_TEMP, 14u, PS_NOSWIZZLE, 0u),
        0x0000FFFFu,
    };
    /* not ps_2_0 */
    const uint32_t vs_ver[] = { 0xFFFE0300u, 0x0000FFFFu };

    CHECK(!gen3_ps_compile(texkill, sizeof(texkill) / 4u, &p));
    CHECK(!gen3_ps_compile(pow_sh, sizeof(pow_sh) / 4u, &p));
    CHECK(!gen3_ps_compile(bias, sizeof(bias) / 4u, &p));
    CHECK(!gen3_ps_compile(r14, sizeof(r14) / 4u, &p));
    CHECK(!gen3_ps_compile(vs_ver, sizeof(vs_ver) / 4u, &p));
    CHECK(!gen3_ps_compile(NULL, 0u, &p));
}

TEST_CASE(test_gen3_ps_ff_presets)
{
    gen3_ps_program p;

    CHECK(gen3_ps_build_ff_tex0_replace(&p));
    CHECK_EQ_U32(p.num_insns, 3u);
    CHECK_EQ_U32(p.dwords[0], 0x19083C00u); /* DCL t0 */
    CHECK_EQ_U32(p.dwords[3], 0x19180000u); /* DCL s0 */
    CHECK_EQ_U32(p.dwords[6], 0x15200000u); /* TEXLD oC, s0, t0 */
    CHECK_EQ_U32(p.dwords[7], 0x01000000u);

    CHECK(gen3_ps_build_ff_tex0_modulate(&p));
    CHECK_EQ_U32(p.num_insns, 5u);
    CHECK_EQ_U32(p.texcoord_mask, 1u);
    CHECK_EQ_U32(p.sampler_mask, 1u);
    CHECK_EQ_U32(p.uses_diffuse, 1);
    /* last instruction: MUL oC, r0, t8 */
    CHECK_EQ_U32(p.dwords[12] & 0xFF000000u, 0x03000000u);
    CHECK_EQ_U32(p.dwords[12] & (0xFu << 14), 0u);
}

/* preview.124: the exact ps_2_0 bytecodes used by d3d9_3d_test.exe T3/T4
 * (token bit 31 set on every parameter token, INSTLENGTH = params after the
 * opcode, mad_sat into r1 then mov oC0, r1) */
TEST_CASE(test_gen3_ps_runtime_bytecodes)
{
    static const uint32_t ps_tex_t3[] = {
        0xffff0200u,
        0x0200001fu, 0x80000000u, 0xb00f0000u,
        0x0200001fu, 0x90000000u, 0xa00f0800u,
        0x03000042u, 0x800f0000u, 0xb0e40000u, 0xa0e40800u,
        0x02000001u, 0x800f0800u, 0x80e40000u,
        0x0000ffffu };
    static const uint32_t ps_mad_t4[] = {
        0xffff0200u,
        0x05000051u, 0xa00f0001u,
        0x3e800000u, 0x00000000u, 0x3e000000u, 0x00000000u,
        0x0200001fu, 0x80000000u, 0xb00f0000u,
        0x0200001fu, 0x90000000u, 0xa00f0800u,
        0x03000042u, 0x800f0000u, 0xb0e40000u, 0xa0e40800u,
        0x02000001u, 0x800f0001u, 0xa0e40001u,
        0x04000004u, 0x801f0001u, 0x80e40000u, 0xa0e40000u, 0x80e40001u,
        0x02000001u, 0x800f0800u, 0x80e40001u,
        0x0000ffffu };
    gen3_ps_program p;
    uint32_t cmd[3u + GEN3_PS_MAX_DWORDS + 2u];
    uint32_t ndw, cnt = 0;

    CHECK(gen3_ps_compile(ps_tex_t3, sizeof(ps_tex_t3) / 4u, &p));
    CHECK_EQ_U32(p.sampler_mask, 0x1u);
    CHECK_EQ_U32(p.texcoord_mask, 0x1u);
    CHECK_EQ_U32(p.const_mask, 0u);
    ndw = gma900_3d_emit_ps_program(cmd, p.dwords, p.num_insns);
    cmd[ndw++] = GMA900_3D_MI_FLUSH;
    CHECK(gma900_cmd_validate(cmd, ndw, &cnt));

    CHECK(gen3_ps_compile(ps_mad_t4, sizeof(ps_mad_t4) / 4u, &p));
    CHECK_EQ_U32(p.sampler_mask, 0x1u);
    CHECK_EQ_U32(p.texcoord_mask, 0x1u);
    CHECK_EQ_U32(p.def_mask, 0x2u);
    CHECK_EQ_U32(p.const_mask, 0x3u);
    ndw = gma900_3d_emit_ps_program(cmd, p.dwords, p.num_insns);
    cmd[ndw++] = GMA900_3D_MI_FLUSH;
    CHECK(gma900_cmd_validate(cmd, ndw, &cnt));
}
