/*
 * umd/gen3_ps.c - D3D9 ps_2_0 -> Gen3 pixel shader microcode compiler.
 *
 * Supported: def, dcl, mov, add, sub, mad, mul, rcp, rsq, dp3, dp4, min,
 * max, frc, lrp (2 instructions), texld, nop, comment, phase, end.
 * Source modifiers: NEG; destination: SATURATE; full swizzle + write mask.
 * Anything else returns 0 (fallback to the CPU rasterizer - never compile
 * "approximately").
 */
#include "gen3_ps.h"

#include <string.h>

#include "../core/gen3_3d.h"

/* D3D9 shader token definitions (d3d9types.h) */
#define PS_OPCODE(t) ((t) & 0xFFFFu)
#define PS_DST_REGTYPE(t) \
    ((((t) >> 28) & 7u) | ((((t) >> 11) & 3u) << 3))
#define PS_DST_REGNUM(t) ((t) & 0x7FFu)
#define PS_WRITEMASK(t) (((t) >> 16) & 0xFu)
#define PS_DSTMOD(t) (((t) >> 20) & 0xFu)
#define PS_DSTSHIFT(t) (((t) >> 24) & 0xFu)
#define PS_SRC_SWIZZLE(t) (((t) >> 16) & 0xFFu)
#define PS_SRC_MOD(t) (((t) >> 24) & 0xFu)
#define PS_ADDRMODE(t) (((t) >> 13) & 1u)
#define PS_RELTYPE2(t) (((t) >> 11) & 3u)

#define PS_DCL_USAGE(t) ((t) & 0xFu)
#define PS_DCL_TRUETYPE(t) (((t) >> 27) & 0xFu)

#define PS_D3DSPR_TEMP 0u
#define PS_D3DSPR_INPUT 1u
#define PS_D3DSPR_CONST 2u
#define PS_D3DSPR_TEXTURE 3u
#define PS_D3DSPR_COLOROUT 8u
#define PS_D3DSPR_SAMPLER 10u

#define PS_D3DSIO_NOP 0u
#define PS_D3DSIO_MOV 1u
#define PS_D3DSIO_ADD 2u
#define PS_D3DSIO_SUB 3u
#define PS_D3DSIO_MAD 4u
#define PS_D3DSIO_MUL 5u
#define PS_D3DSIO_RCP 6u
#define PS_D3DSIO_RSQ 7u
#define PS_D3DSIO_DP3 8u
#define PS_D3DSIO_DP4 9u
#define PS_D3DSIO_MIN 10u
#define PS_D3DSIO_MAX 11u
#define PS_D3DSIO_LRP 18u
#define PS_D3DSIO_FRC 19u
#define PS_D3DSIO_DCL 31u
#define PS_D3DSIO_TEXLD 66u
#define PS_D3DSIO_DEF 81u
#define PS_D3DSIO_PHASE 0xFFFDu
#define PS_D3DSIO_COMMENT 0xFFFEu
#define PS_D3DSIO_END 0xFFFFu

#define PS_D3DSPDM_NONE 0u
#define PS_D3DSPDM_SATURATE 1u
#define PS_D3DSPDM_PARTIALPRECISION 2u
#define PS_D3DSPSM_NONE 0u
#define PS_D3DSPSM_NEG 1u

#define PS_T_DIFFUSE 8u
#define PS_T_SPECULAR 9u

typedef struct ps_reg {
    uint32_t type; /* GEN3 REG_TYPE_* */
    uint32_t nr;
    uint32_t sw[4]; /* 0=X 1=Y 2=Z 3=W */
    int neg;
} ps_reg;

static uint32_t chan_nib(uint32_t sel, int neg)
{
    return (sel & 7u) | (neg ? 8u : 0u);
}

/* emit one 3-DW ALU/texture instruction; returns 1 on success */
static int ps_emit(gen3_ps_program *p, uint32_t a0, uint32_t a1, uint32_t a2)
{
    if (p->num_insns >= GEN3_PS_MAX_INSNS) {
        return 0;
    }
    p->dwords[p->num_insns * 3u + 0u] = a0;
    p->dwords[p->num_insns * 3u + 1u] = a1;
    p->dwords[p->num_insns * 3u + 2u] = a2;
    p->num_insns++;
    return 1;
}

static uint32_t dest_mask_bits(uint32_t wmask)
{
    return ((wmask & 1u) ? GMA900_3D_D0_CHANNEL_X : 0u) |
           ((wmask & 2u) ? GMA900_3D_D0_CHANNEL_Y : 0u) |
           ((wmask & 4u) ? (4u << 10) : 0u) |
           ((wmask & 8u) ? (8u << 10) : 0u);
}

/* build the 3 DW of an arithmetic instruction.
 * s1/s2 may be NULL (unused -> registers R0 with zero swizzle like Mesa). */
static int ps_emit_arith(gen3_ps_program *p, uint32_t opcode,
                         uint32_t dest_type, uint32_t dest_nr,
                         uint32_t dest_wmask, int saturate,
                         const ps_reg *s0, const ps_reg *s1,
                         const ps_reg *s2)
{
    uint32_t a0, a1 = 0, a2 = 0;
    ps_reg zero;

    memset(&zero, 0, sizeof(zero));
    if (s1 == NULL) {
        s1 = &zero;
    }
    if (s2 == NULL) {
        s2 = &zero;
    }
    a0 = opcode | (dest_type << GMA900_3D_A0_DEST_TYPE_SHIFT) |
         (dest_nr << GMA900_3D_A0_DEST_NR_SHIFT) | dest_mask_bits(dest_wmask) |
         (saturate ? GMA900_3D_A0_DEST_SATURATE : 0u) |
         (s0->type << GMA900_3D_A0_SRC0_TYPE_SHIFT) |
         (s0->nr << GMA900_3D_A0_SRC0_NR_SHIFT);
    a1 = chan_nib(s0->sw[0], s0->neg) << 28 |
         chan_nib(s0->sw[1], s0->neg) << 24 |
         chan_nib(s0->sw[2], s0->neg) << 20 |
         chan_nib(s0->sw[3], s0->neg) << 16 |
         (s1->type << 13) | (s1->nr << 8) |
         chan_nib(s1->sw[0], s1->neg) << 4 |
         chan_nib(s1->sw[1], s1->neg) << 0;
    a2 = chan_nib(s1->sw[2], s1->neg) << 28 |
         chan_nib(s1->sw[3], s1->neg) << 24 |
         (s2->type << 21) | (s2->nr << 16) |
         chan_nib(s2->sw[0], s2->neg) << 12 |
         chan_nib(s2->sw[1], s2->neg) << 8 |
         chan_nib(s2->sw[2], s2->neg) << 4 |
         chan_nib(s2->sw[3], s2->neg) << 0;
    return ps_emit(p, a0, a1, a2);
}

/* DCL: type/nr with channel mask (T) or sampler type (S) */
static int ps_emit_dcl(gen3_ps_program *p, uint32_t type, uint32_t nr,
                       uint32_t channels, uint32_t sample_type)
{
    uint32_t a0 = GMA900_3D_D0_DCL | (type << GMA900_3D_D0_TYPE_SHIFT) |
                  (nr << GMA900_3D_D0_NR_SHIFT) | channels |
                  (sample_type << GMA900_3D_D0_SAMPLE_TYPE_SHIFT);

    return ps_emit(p, a0, 0u, 0u);
}

static int ps_emit_texld(gen3_ps_program *p, uint32_t dest_type,
                         uint32_t dest_nr, uint32_t sampler,
                         const ps_reg *coord)
{
    uint32_t a0 = GMA900_3D_T0_TEXLD |
                  (dest_type << GMA900_3D_T0_DEST_TYPE_SHIFT) |
                  (dest_nr << GMA900_3D_T0_DEST_NR_SHIFT) |
                  (sampler << GMA900_3D_T0_SAMPLER_NR_SHIFT);
    uint32_t a1 = (coord->type << GMA900_3D_T1_ADDRESS_REG_TYPE_SHIFT) |
                  (coord->nr << GMA900_3D_T1_ADDRESS_REG_NR_SHIFT);

    return ps_emit(p, a0, a1, 0u);
}

/* translate a D3D source token; sets the used masks; returns 1 ok */
static int ps_parse_src(gen3_ps_program *p, uint32_t tok, ps_reg *out)
{
    uint32_t rtype = PS_DST_REGTYPE(tok);
    uint32_t nr = PS_DST_REGNUM(tok);
    uint32_t sw = PS_SRC_SWIZZLE(tok);
    uint32_t mod = PS_SRC_MOD(tok);
    uint32_t i;

    memset(out, 0, sizeof(*out));
    if (PS_ADDRMODE(tok) != 0u) {
        return 0; /* relative addressing unsupported */
    }
    if (mod != PS_D3DSPSM_NONE && mod != PS_D3DSPSM_NEG) {
        return 0;
    }
    out->neg = (mod == PS_D3DSPSM_NEG);
    for (i = 0; i < 4u; i++) {
        out->sw[i] = (sw >> (2u * i)) & 3u;
    }
    switch (rtype) {
    case PS_D3DSPR_TEMP:
        if (nr > 13u) {
            return 0; /* r14/r15 are the compiler temporaries */
        }
        out->type = GMA900_3D_REG_TYPE_R;
        out->nr = nr;
        return 1;
    case PS_D3DSPR_INPUT:
        if (nr == 0u) {
            out->type = GMA900_3D_REG_TYPE_T;
            out->nr = PS_T_DIFFUSE;
            p->uses_diffuse = 1;
            return 1;
        }
        if (nr == 1u) {
            out->type = GMA900_3D_REG_TYPE_T;
            out->nr = PS_T_SPECULAR;
            p->uses_specular = 1;
            return 1;
        }
        return 0;
    case PS_D3DSPR_TEXTURE:
        if (nr > 7u) {
            return 0;
        }
        out->type = GMA900_3D_REG_TYPE_T;
        out->nr = nr;
        p->texcoord_mask |= 1u << nr;
        return 1;
    case PS_D3DSPR_CONST:
        if (nr >= GEN3_PS_MAX_CONSTS) {
            return 0;
        }
        out->type = GMA900_3D_REG_TYPE_CONST;
        out->nr = nr;
        p->const_mask |= 1u << nr;
        return 1;
    default:
        return 0;
    }
}

/* translate a D3D destination token; returns 1 ok */
static int ps_parse_dest(gen3_ps_program *p, uint32_t tok, uint32_t *type,
                         uint32_t *nr, uint32_t *wmask, int *saturate)
{
    uint32_t rtype = PS_DST_REGTYPE(tok);
    uint32_t rn = PS_DST_REGNUM(tok);
    uint32_t mod = PS_DSTMOD(tok);

    (void)p;
    if (PS_ADDRMODE(tok) != 0u) {
        return 0;
    }
    if (PS_DSTSHIFT(tok) != 0u) {
        return 0;
    }
    /* D3D9 runtime FF shaders use dstmod 3 (SATURATE|PARTIALPRECISION) */
    if ((mod & ~0x3u) != 0u) {
        return 0;
    }
    *saturate = (mod & 1u) != 0u;
    *wmask = PS_WRITEMASK(tok);
    if (*wmask == 0u) {
        *wmask = 0xFu;
    }
    switch (rtype) {
    case PS_D3DSPR_TEMP:
        if (rn > 13u) {
            return 0;
        }
        *type = GMA900_3D_REG_TYPE_R;
        *nr = rn;
        return 1;
    case PS_D3DSPR_COLOROUT:
        if (rn != 0u) {
            return 0;
        }
        *type = GMA900_3D_REG_TYPE_OC;
        *nr = 0u;
        return 1;
    default:
        return 0;
    }
}

static int ps_src_is_t(const ps_reg *r)
{
    return r->type == GMA900_3D_REG_TYPE_T;
}

int gen3_ps_compile(const uint32_t *tokens, uint32_t num_tokens,
                    gen3_ps_program *out)
{
    uint32_t pos = 0;
    uint32_t dcl_t_mask = 0, dcl_s_mask = 0;
    int dcl_diffuse = 0, dcl_specular = 0;
    gen3_ps_program tmp;

    if (tokens == NULL || out == NULL || num_tokens < 2u) {
        return 0;
    }
    if ((tokens[0] & 0xFFFF0000u) != 0xFFFF0000u ||
        (tokens[0] & 0xFFFFu) != 0x0200u) {
        return 0; /* only ps_2_0 */
    }
    memset(&tmp, 0, sizeof(tmp));
    pos = 1u;
    while (pos < num_tokens) {
        uint32_t opcode = PS_OPCODE(tokens[pos]);

        if (opcode == PS_D3DSIO_END) {
            break;
        }
        if (opcode == PS_D3DSIO_COMMENT) {
            uint32_t len = (tokens[pos] >> 16) & 0x7FFFu;

            if (pos + 1u + len > num_tokens) {
                return 0;
            }
            pos += 1u + len;
            continue;
        }
        if (opcode == PS_D3DSIO_PHASE || opcode == PS_D3DSIO_NOP) {
            pos++;
            continue;
        }
        switch (opcode) {
        case PS_D3DSIO_DEF: {
            uint32_t nr;
            uint32_t i;

            if (pos + 6u > num_tokens) {
                return 0;
            }
            if (PS_DST_REGTYPE(tokens[pos + 1u]) != PS_D3DSPR_CONST) {
                return 0;
            }
            nr = PS_DST_REGNUM(tokens[pos + 1u]);
            if (nr >= GEN3_PS_MAX_CONSTS) {
                return 0;
            }
            for (i = 0; i < 4u; i++) {
                memcpy(&tmp.def_consts[nr][i], &tokens[pos + 2u + i], 4u);
            }
            tmp.def_mask |= 1u << nr;
            tmp.const_mask |= 1u << nr;
            pos += 6u;
            continue;
        }
        case PS_D3DSIO_DCL: {
            uint32_t decl, d, rtype, rnr, usage, true_type;

            if (pos + 3u > num_tokens) {
                return 0;
            }
            decl = tokens[pos + 1u];
            d = tokens[pos + 2u];
            rtype = PS_DST_REGTYPE(d);
            rnr = PS_DST_REGNUM(d);
            usage = PS_DCL_USAGE(decl);
            true_type = PS_DCL_TRUETYPE(decl);
            if (rtype == PS_D3DSPR_TEXTURE) {
                if (rnr > 7u) {
                    return 0;
                }
                dcl_t_mask |= 1u << rnr;
                tmp.texcoord_mask |= 1u << rnr;
            } else if (rtype == PS_D3DSPR_INPUT) {
                if (rnr == 0u) {
                    dcl_diffuse = 1;
                    tmp.uses_diffuse = 1;
                } else if (rnr == 1u) {
                    dcl_specular = 1;
                    tmp.uses_specular = 1;
                } else {
                    return 0;
                }
                (void)usage;
            } else if (rtype == PS_D3DSPR_SAMPLER) {
                if (rnr > 7u) {
                    return 0;
                }
                if (true_type != 2u) {
                    return 0; /* only 2D samplers */
                }
                dcl_s_mask |= 1u << rnr;
                tmp.sampler_mask |= 1u << rnr;
            } else {
                return 0;
            }
            pos += 3u;
            continue;
        }
        case PS_D3DSIO_MOV:
        case PS_D3DSIO_RCP:
        case PS_D3DSIO_RSQ:
        case PS_D3DSIO_FRC: {
            uint32_t dtype, dnr, wm;
            int sat;
            ps_reg s0;
            uint32_t gop = opcode == PS_D3DSIO_MOV   ? GMA900_3D_A0_MOV
                           : opcode == PS_D3DSIO_RCP ? (0x9u << 24)
                           : opcode == PS_D3DSIO_RSQ ? (0xau << 24)
                                                     : GMA900_3D_A0_FRC;

            if (pos + 3u > num_tokens) {
                return 0;
            }
            if (!ps_parse_dest(&tmp, tokens[pos + 1u], &dtype, &dnr, &wm,
                               &sat)) {
                return 0;
            }
            if (!ps_parse_src(&tmp, tokens[pos + 2u], &s0)) {
                return 0;
            }
            if (!ps_emit_arith(&tmp, gop, dtype, dnr, wm, sat, &s0, NULL,
                               NULL)) {
                return 0;
            }
            pos += 3u;
            continue;
        }
        case PS_D3DSIO_ADD:
        case PS_D3DSIO_SUB:
        case PS_D3DSIO_MUL:
        case PS_D3DSIO_DP3:
        case PS_D3DSIO_DP4:
        case PS_D3DSIO_MIN:
        case PS_D3DSIO_MAX: {
            uint32_t dtype, dnr, wm;
            int sat;
            ps_reg s0, s1;
            uint32_t gop;

            if (pos + 4u > num_tokens) {
                return 0;
            }
            if (!ps_parse_dest(&tmp, tokens[pos + 1u], &dtype, &dnr, &wm,
                               &sat)) {
                return 0;
            }
            if (!ps_parse_src(&tmp, tokens[pos + 2u], &s0) ||
                !ps_parse_src(&tmp, tokens[pos + 3u], &s1)) {
                return 0;
            }
            switch (opcode) {
            case PS_D3DSIO_ADD:
                gop = 0x1u << 24;
                break;
            case PS_D3DSIO_SUB:
                gop = 0x1u << 24;
                s1.neg = !s1.neg; /* sub = add with negated src1 */
                break;
            case PS_D3DSIO_MUL:
                gop = 0x3u << 24;
                break;
            case PS_D3DSIO_DP3:
                gop = 0x6u << 24;
                break;
            case PS_D3DSIO_DP4:
                gop = 0x7u << 24;
                break;
            case PS_D3DSIO_MIN:
                gop = 0xeu << 24;
                break;
            default:
                gop = 0xfu << 24; /* MAX */
                break;
            }
            if (!ps_emit_arith(&tmp, gop, dtype, dnr, wm, sat, &s0, &s1,
                               NULL)) {
                return 0;
            }
            pos += 4u;
            continue;
        }
        case PS_D3DSIO_MAD: {
            uint32_t dtype, dnr, wm;
            int sat;
            ps_reg s0, s1, s2;

            if (pos + 5u > num_tokens) {
                return 0;
            }
            if (!ps_parse_dest(&tmp, tokens[pos + 1u], &dtype, &dnr, &wm,
                               &sat)) {
                return 0;
            }
            if (!ps_parse_src(&tmp, tokens[pos + 2u], &s0) ||
                !ps_parse_src(&tmp, tokens[pos + 3u], &s1) ||
                !ps_parse_src(&tmp, tokens[pos + 4u], &s2)) {
                return 0;
            }
            if (!ps_emit_arith(&tmp, 0x4u << 24, dtype, dnr, wm, sat, &s0,
                               &s1, &s2)) {
                return 0;
            }
            pos += 5u;
            continue;
        }
        case PS_D3DSIO_LRP: {
            uint32_t dtype, dnr, wm;
            int sat;
            ps_reg s0, s1, s2;
            ps_reg tmpreg;

            if (pos + 5u > num_tokens) {
                return 0;
            }
            if (!ps_parse_dest(&tmp, tokens[pos + 1u], &dtype, &dnr, &wm,
                               &sat)) {
                return 0;
            }
            if (!ps_parse_src(&tmp, tokens[pos + 2u], &s0) ||
                !ps_parse_src(&tmp, tokens[pos + 3u], &s1) ||
                !ps_parse_src(&tmp, tokens[pos + 4u], &s2)) {
                return 0;
            }
            /* lrp(dst, s0, s1, s2) = s0*s1 + (1-s0)*s2
             *   -> tmp = s1 - s2 ; dst = mad(s0, tmp, s2) */
            memset(&tmpreg, 0, sizeof(tmpreg));
            tmpreg.type = GMA900_3D_REG_TYPE_R;
            tmpreg.nr = 15u;
            tmpreg.sw[0] = 0u;
            tmpreg.sw[1] = 1u;
            tmpreg.sw[2] = 2u;
            tmpreg.sw[3] = 3u;
            {
                ps_reg s2neg = s2;

                s2neg.neg = !s2.neg;
                if (!ps_emit_arith(&tmp, 0x1u << 24, GMA900_3D_REG_TYPE_R,
                                   15u, 0xFu, 0, &s1, &s2neg, NULL)) {
                    return 0;
                }
            }
            if (!ps_emit_arith(&tmp, 0x4u << 24, dtype, dnr, wm, sat, &s0,
                               &tmpreg, &s2)) {
                return 0;
            }
            pos += 5u;
            continue;
        }
        case PS_D3DSIO_TEXLD: {
            uint32_t dtype, dnr, wm;
            int sat;
            ps_reg coord, smp;
            uint32_t sampler;

            if (pos + 4u > num_tokens) {
                return 0;
            }
            if (!ps_parse_dest(&tmp, tokens[pos + 1u], &dtype, &dnr, &wm,
                               &sat)) {
                return 0;
            }
            if (!ps_parse_src(&tmp, tokens[pos + 2u], &coord)) {
                return 0;
            }
            /* src1 = sampler token */
            if (PS_DST_REGTYPE(tokens[pos + 3u]) != PS_D3DSPR_SAMPLER) {
                return 0;
            }
            sampler = PS_DST_REGNUM(tokens[pos + 3u]);
            if (sampler > 7u) {
                return 0;
            }
            tmp.sampler_mask |= 1u << sampler;
            (void)smp;
            /* Gen3 TEXLD: destination must be a plain register (R or OC),
             * no swizzle on the coord source; resolve collisions / masks
             * through the temporary r14 */
            if (coord.neg || coord.type == GMA900_3D_REG_TYPE_R) {
                /* the TEXLD address register cannot be a temp with a
                 * modifier: unused here, only the T register (t0..t7) */
            }
            if (coord.neg || !ps_src_is_t(&coord)) {
                return 0;
            }
            if (dtype == GMA900_3D_REG_TYPE_R && dnr == 0u) {
                /* no special case */
            }
            if (sat || wm != 0xFu || (dtype == GMA900_3D_REG_TYPE_T &&
                                      dnr == coord.nr)) {
                /* TEXLD into r14, then MOV to the real destination */
                ps_reg tmpreg;

                memset(&tmpreg, 0, sizeof(tmpreg));
                tmpreg.type = GMA900_3D_REG_TYPE_R;
                tmpreg.nr = 14u;
                tmpreg.sw[0] = 0u;
                tmpreg.sw[1] = 1u;
                tmpreg.sw[2] = 2u;
                tmpreg.sw[3] = 3u;
                if (!ps_emit_texld(&tmp, GMA900_3D_REG_TYPE_R, 14u, sampler,
                                   &coord)) {
                    return 0;
                }
                if (!ps_emit_arith(&tmp, GMA900_3D_A0_MOV, dtype, dnr, wm,
                                   sat, &tmpreg, NULL, NULL)) {
                    return 0;
                }
            } else {
                if (!ps_emit_texld(&tmp, dtype, dnr, sampler, &coord)) {
                    return 0;
                }
            }
            pos += 4u;
            continue;
        }
        default:
            return 0; /* unsupported opcode */
        }
    }
    /* the Gen3 program starts with all DCL instructions */
    {
        gen3_ps_program res;
        uint32_t i;

        memset(&res, 0, sizeof(res));
        res.def_mask = tmp.def_mask;
        res.const_mask = tmp.const_mask;
        memcpy(res.def_consts, tmp.def_consts, sizeof(res.def_consts));
        res.uses_diffuse = tmp.uses_diffuse || dcl_diffuse;
        res.uses_specular = tmp.uses_specular || dcl_specular;
        res.texcoord_mask = tmp.texcoord_mask | dcl_t_mask;
        res.sampler_mask = tmp.sampler_mask | dcl_s_mask;
        for (i = 0; i < 8u; i++) {
            if ((res.texcoord_mask & (1u << i)) != 0u) {
                if (!ps_emit_dcl(&res, GMA900_3D_REG_TYPE_T, i,
                                 GMA900_3D_D0_CHANNEL_ALL,
                                 GMA900_3D_D0_SAMPLE_TYPE_2D)) {
                    return 0;
                }
            }
        }
        if (res.uses_diffuse) {
            if (!ps_emit_dcl(&res, GMA900_3D_REG_TYPE_T, PS_T_DIFFUSE,
                             GMA900_3D_D0_CHANNEL_ALL,
                             GMA900_3D_D0_SAMPLE_TYPE_2D)) {
                return 0;
            }
        }
        if (res.uses_specular) {
            if (!ps_emit_dcl(&res, GMA900_3D_REG_TYPE_T, PS_T_SPECULAR,
                             GMA900_3D_D0_CHANNEL_ALL,
                             GMA900_3D_D0_SAMPLE_TYPE_2D)) {
                return 0;
            }
        }
        for (i = 0; i < 8u; i++) {
            if ((res.sampler_mask & (1u << i)) != 0u) {
                if (!ps_emit_dcl(&res, GMA900_3D_REG_TYPE_S, i, 0u,
                                 GMA900_3D_D0_SAMPLE_TYPE_2D)) {
                    return 0;
                }
            }
        }
        if (res.num_insns + tmp.num_insns > GEN3_PS_MAX_INSNS) {
            return 0;
        }
        memcpy(res.dwords + res.num_insns * 3u, tmp.dwords,
               (size_t)tmp.num_insns * 3u * 4u);
        res.num_insns += tmp.num_insns;
        *out = res;
    }
    return 1;
}

int gen3_ps_build_ff_diffuse(gen3_ps_program *out)
{
    ps_reg r;

    if (out == NULL) {
        return 0;
    }
    memset(out, 0, sizeof(*out));
    memset(&r, 0, sizeof(r));
    r.type = GMA900_3D_REG_TYPE_T;
    r.nr = PS_T_DIFFUSE;
    r.sw[0] = 0u;
    r.sw[1] = 1u;
    r.sw[2] = 2u;
    r.sw[3] = 3u;
    out->uses_diffuse = 1;
    if (!ps_emit_dcl(out, GMA900_3D_REG_TYPE_T, PS_T_DIFFUSE,
                     GMA900_3D_D0_CHANNEL_ALL, GMA900_3D_D0_SAMPLE_TYPE_2D)) {
        return 0;
    }
    if (!ps_emit_arith(out, GMA900_3D_A0_MOV, GMA900_3D_REG_TYPE_OC, 0u,
                       0xFu, 0, &r, NULL, NULL)) {
        return 0;
    }
    return 1;
}

int gen3_ps_build_ff_tex0_replace(gen3_ps_program *out)
{
    ps_reg t0;

    if (out == NULL) {
        return 0;
    }
    memset(out, 0, sizeof(*out));
    memset(&t0, 0, sizeof(t0));
    t0.type = GMA900_3D_REG_TYPE_T;
    t0.nr = 0u;
    t0.sw[0] = 0u;
    t0.sw[1] = 1u;
    t0.sw[2] = 2u;
    t0.sw[3] = 3u;
    out->texcoord_mask = 1u;
    out->sampler_mask = 1u;
    if (!ps_emit_dcl(out, GMA900_3D_REG_TYPE_T, 0u, GMA900_3D_D0_CHANNEL_ALL,
                     GMA900_3D_D0_SAMPLE_TYPE_2D)) {
        return 0;
    }
    if (!ps_emit_dcl(out, GMA900_3D_REG_TYPE_S, 0u, 0u,
                     GMA900_3D_D0_SAMPLE_TYPE_2D)) {
        return 0;
    }
    if (!ps_emit_texld(out, GMA900_3D_REG_TYPE_OC, 0u, 0u, &t0)) {
        return 0;
    }
    return 1;
}

int gen3_ps_build_ff_tex0_modulate(gen3_ps_program *out)
{
    gen3_ps_program p;
    ps_reg t0, tex, dif;
    uint32_t i;

    if (out == NULL) {
        return 0;
    }
    memset(&p, 0, sizeof(p));
    memset(&t0, 0, sizeof(t0));
    memset(&tex, 0, sizeof(tex));
    memset(&dif, 0, sizeof(dif));
    t0.type = GMA900_3D_REG_TYPE_T;
    t0.nr = 0u;
    tex.type = GMA900_3D_REG_TYPE_R;
    tex.nr = 0u;
    dif.type = GMA900_3D_REG_TYPE_T;
    dif.nr = PS_T_DIFFUSE;
    for (i = 0; i < 4u; i++) {
        t0.sw[i] = i;
        tex.sw[i] = i;
        dif.sw[i] = i;
    }
    p.texcoord_mask = 1u;
    p.sampler_mask = 1u;
    p.uses_diffuse = 1;
    if (!ps_emit_dcl(&p, GMA900_3D_REG_TYPE_T, 0u, GMA900_3D_D0_CHANNEL_ALL,
                     GMA900_3D_D0_SAMPLE_TYPE_2D) ||
        !ps_emit_dcl(&p, GMA900_3D_REG_TYPE_T, PS_T_DIFFUSE,
                     GMA900_3D_D0_CHANNEL_ALL, GMA900_3D_D0_SAMPLE_TYPE_2D) ||
        !ps_emit_dcl(&p, GMA900_3D_REG_TYPE_S, 0u, 0u,
                     GMA900_3D_D0_SAMPLE_TYPE_2D) ||
        !ps_emit_texld(&p, GMA900_3D_REG_TYPE_R, 0u, 0u, &t0) ||
        !ps_emit_arith(&p, 0x3u << 24, GMA900_3D_REG_TYPE_OC, 0u, 0xFu, 0,
                       &tex, &dif, NULL)) {
        return 0;
    }
    *out = p;
    return 1;
}
