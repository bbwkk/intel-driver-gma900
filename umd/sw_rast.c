/*
 * umd/sw_rast.c - portable software 2D rasterizer + SM 2.0 (vs_2_0 /
 * ps_2_0) shader interpreter for the GMA 900 UMD.
 *
 * No Windows API dependencies: this file is compiled both into
 * gma900umd.dll and into the Linux unit tests (tests/test_sw_rast.c) with
 * ASan/UBSan.
 */
#include "sw_rast.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static void sw_to_screen(const sw_rast_context *c, float x, float y, float w,
                         float *sx, float *sy);

/* D3D9 shader opcode numbers (D3DSHADER_INSTRUCTION_OPCODE_TYPE) */
enum {
    OP_NOP = 0, OP_MOV = 1, OP_ADD = 2, OP_SUB = 3, OP_MAD = 4, OP_MUL = 5,
    OP_RCP = 6, OP_RSQ = 7, OP_DP3 = 8, OP_DP4 = 9, OP_MIN = 10, OP_MAX = 11,
    OP_SLT = 12, OP_SGE = 13, OP_EXP = 14, OP_LOG = 15, OP_LIT = 16,
    OP_DST = 17, OP_LRP = 18, OP_FRC = 19, OP_POW = 32, OP_CRS = 33,
    OP_SGN = 34, OP_ABS = 35, OP_NRM = 36, OP_DEFB = 47, OP_DEFI = 48,
    OP_DCL = 31, OP_TEXCOORD = 64, OP_TEXKILL = 65, OP_TEX = 66,
    OP_CND = 80, OP_DEF = 81, OP_CMP = 88, OP_DP2ADD = 90, OP_END = 0xFFFF,
    OP_COMMENT = 0xFFFE
};

#define RT_TEMP 0
#define RT_INPUT 1
#define RT_CONST 2
#define RT_ADDR 3
#define RT_RASTOUT 4
#define RT_ATTROUT 5
#define RT_TEXCRDOUT 6
#define RT_CONSTINT 7
#define RT_COLOROUT 8
#define RT_SAMPLER 10

typedef struct sw_shader_state {
    float r[16][4];         /* temp (PS r0..r15, VS r0..r11) */
    float v[16][4];         /* input registers */
    float t[8][4];          /* PS texture coordinate inputs */
    float addr[4];          /* VS address register a0 */
    float opos[4], ofog[4];
    float od[2][4];
    float ot[8][4];         /* VS texture coordinate outputs */
    float ocol[4];          /* PS oC0 */
    int discard;
} sw_shader_state;

typedef struct sw_vertex_out {
    float pos[4];
    float d0[4], d1[4];
    float t[8][4];
} sw_vertex_out;

/* ------------------------------------------------------------------ */
/* token helpers                                                       */
/* ------------------------------------------------------------------ */
static int sw_op(uint32_t t) { return (int)(t & 0xFFFFu); }
static int sw_first(const uint32_t *code, int len)
{
    /* D3D9 bytecode starts with a version token: 0xFFFE0200 (vs_2_0) or
     * 0xFFFF0200 (ps_2_0).  Never interpret it as an instruction. */
    if (code != NULL && len > 0) {
        uint32_t v = code[0];
        if ((v & 0xFFFF0000u) == 0xFFFE0000u || (v & 0xFFFF0000u) == 0xFFFF0000u) {
            return 1;
        }
    }
    return 0;
}

static int sm2_inst_total_dwords(uint32_t tok)
{
    /* SM 2.0/3.0: the length field is the number of PARAMETERS after the
     * opcode token, so the instruction occupies 1 + param_count DWORDs.
     * The comment token stores the number of DWORDs after it. */
    int op = (int)(tok & 0xFFFFu);
    if (op == 0xFFFE) {
        return 1 + (int)((tok >> 16) & 0x7FFFu);
    }
    if (op == 0xFFFF) {
        return 1;
    }
    return 1 + (int)((tok >> 24) & 0xFu);
}

static int sw_len(uint32_t t)
{
    int n = sm2_inst_total_dwords(t);
    return n > 0 ? n : 1;
}

static int sw_param_count(uint32_t t)
{
    if ((t & 0xFFFFu) == 0xFFFFu || (t & 0xFFFFu) == 0xFFFEu) {
        return 0;
    }
    return (int)((t >> 24) & 0xFu);
}
static int sw_regtype(uint32_t p)
{
    /* D3DSP_REGTYPE_MASK (bits 28..30) + D3DSP_REGTYPE_MASK2 (bits 11..12,
     * shifted by 8): register types >= 8 (COLOROUT 8, SAMPLER 10) use both */
    return (int)(((p >> 28) & 7u) | ((p & 0x1800u) >> 8));
}
static int sw_regnum(uint32_t p) { return (int)(p & 0x7FFu); }
static int sw_dstmask(uint32_t p) { return (int)((p >> 16) & 0xFu); }
static int sw_dstmod(uint32_t p) { return (int)((p >> 20) & 0xFu); }
static int sw_srcmod(uint32_t p) { return (int)((p >> 24) & 0xFu); }
static int sw_swiz(uint32_t p) { return (int)((p >> 16) & 0xFFu); }

int sw_rast_collect_opcodes(const uint32_t *code, int len,
                            unsigned char *seen)
{
    int pc = 0, count = 0;
    if (seen != NULL) {
        memset(seen, 0, 128);
    }
    if (code == NULL || len <= 0) {
        return 0;
    }
    pc = sw_first(code, len);
    while (pc < len) {
        uint32_t tok = code[pc];
        int op = sw_op(tok);
        int n = sw_len(tok);
        if (op == OP_END) {
            count++;
            break;
        }
        if (seen != NULL && op >= 0 && op < 128) {
            seen[op] = 1;
        }
        count++;
        pc += n;
    }
    return count;
}

int sw_rast_format_opcodes(const uint32_t *code, int len, char *buf, int cap)
{
    int pc = 0, n = 0;
    if (buf == NULL || cap <= 0) {
        return 0;
    }
    buf[0] = 0;
    if (code == NULL || len <= 0) {
        return 0;
    }
    pc = sw_first(code, len);
    while (code != NULL && pc < len && n + 8 < cap) {
        uint32_t tok = code[pc];
        int op = sw_op(tok);
        int l = sw_len(tok);
        int w = 0;
        char tmp[12];
        int v = op, d = 0;
        char rev[12];
        if (v == 0) { rev[d++] = '0'; }
        while (v > 0) { rev[d++] = (char)('0' + v % 10); v /= 10; }
        while (d > 0) { tmp[w++] = rev[--d]; }
        if (op == OP_END) {
            memcpy(buf + n, tmp, (size_t)w);
            n += w;
            break;
        }
        tmp[w++] = ',';
        memcpy(buf + n, tmp, (size_t)w);
        n += w;
        pc += l;
    }
    buf[n] = 0;
    return n;
}

/* ------------------------------------------------------------------ */
/* vertex element fetch                                                */
/* ------------------------------------------------------------------ */
static float sw_half_to_float(uint16_t h)
{
    uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
    uint32_t exp = (uint32_t)(h >> 10) & 0x1Fu;
    uint32_t mant = (uint32_t)(h & 0x3FFu);
    uint32_t bits;
    float f;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            exp = 127 - 15 + 1;
            while ((mant & 0x400u) == 0) {
                mant <<= 1;
                exp--;
            }
            mant &= 0x3FFu;
            bits = sign | (exp << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
    }
    memcpy(&f, &bits, sizeof(f));
    return f;
}

static void sw_read_element(const sw_rast_context *c,
                            const sw_rast_element *el, int vtx,
                            float out[4])
{
    const sw_rast_stream *s;
    const uint8_t *p;
    float inv;
    uint32_t d;
    int i;
    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;
    if (c == NULL || el == NULL || el->stream < 0 ||
        el->stream >= SW_RAST_MAX_STREAM) {
        return;
    }
    s = &c->streams[el->stream];
    if (s->base == NULL) {
        return;
    }
    p = s->base + (size_t)vtx * (size_t)s->stride + (size_t)el->offset;
    switch (el->type) {
    case 0: /* FLOAT1 */
        memcpy(&out[0], p, 4);
        out[1] = out[2] = 0.0f;
        out[3] = 1.0f;
        break;
    case 1: /* FLOAT2 */
        memcpy(&out[0], p, 4);
        memcpy(&out[1], p + 4, 4);
        out[2] = 0.0f;
        out[3] = 1.0f;
        break;
    case 2: /* FLOAT3 */
        memcpy(&out[0], p, 4);
        memcpy(&out[1], p + 4, 4);
        memcpy(&out[2], p + 8, 4);
        out[3] = 1.0f;
        break;
    case 3: /* FLOAT4 */
        memcpy(out, p, 16);
        break;
    case 4: /* D3DCOLOR */
        memcpy(&d, p, 4);
        inv = 1.0f / 255.0f;
        out[0] = (float)((d >> 16) & 0xFF) * inv;
        out[1] = (float)((d >> 8) & 0xFF) * inv;
        out[2] = (float)(d & 0xFF) * inv;
        out[3] = (float)((d >> 24) & 0xFF) * inv;
        break;
    case 5: /* UBYTE4 */
        out[0] = (float)p[0];
        out[1] = (float)p[1];
        out[2] = (float)p[2];
        out[3] = (float)p[3];
        break;
    case 6: /* SHORT2 */
        out[0] = (float)(int16_t)(p[0] | (p[1] << 8));
        out[1] = (float)(int16_t)(p[2] | (p[3] << 8));
        out[2] = 0.0f;
        out[3] = 1.0f;
        break;
    case 7: /* SHORT4 */
        for (i = 0; i < 4; i++) {
            out[i] = (float)(int16_t)(p[i * 2] | (p[i * 2 + 1] << 8));
        }
        break;
    case 8: /* UBYTE4N */
        inv = 1.0f / 255.0f;
        for (i = 0; i < 4; i++) {
            out[i] = (float)p[i] * inv;
        }
        break;
    case 9: /* SHORT2N */
        inv = 1.0f / 32767.0f;
        out[0] = (float)(int16_t)(p[0] | (p[1] << 8)) * inv;
        out[1] = (float)(int16_t)(p[2] | (p[3] << 8)) * inv;
        out[2] = 0.0f;
        out[3] = 1.0f;
        break;
    case 10: /* SHORT4N */
        inv = 1.0f / 32767.0f;
        for (i = 0; i < 4; i++) {
            out[i] = (float)(int16_t)(p[i * 2] | (p[i * 2 + 1] << 8)) * inv;
        }
        break;
    case 11: /* USHORT2N */
        inv = 1.0f / 65535.0f;
        out[0] = (float)(uint16_t)(p[0] | (p[1] << 8)) * inv;
        out[1] = (float)(uint16_t)(p[2] | (p[3] << 8)) * inv;
        out[2] = 0.0f;
        out[3] = 1.0f;
        break;
    case 12: /* USHORT4N */
        inv = 1.0f / 65535.0f;
        for (i = 0; i < 4; i++) {
            out[i] = (float)(uint16_t)(p[i * 2] | (p[i * 2 + 1] << 8)) * inv;
        }
        break;
    case 15: /* FLOAT16_2 */
        out[0] = sw_half_to_float((uint16_t)(p[0] | (p[1] << 8)));
        out[1] = sw_half_to_float((uint16_t)(p[2] | (p[3] << 8)));
        out[2] = 0.0f;
        out[3] = 1.0f;
        break;
    case 16: /* FLOAT16_4 */
        for (i = 0; i < 4; i++) {
            out[i] = sw_half_to_float((uint16_t)(p[i * 2] | (p[i * 2 + 1] << 8)));
        }
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* shader register access                                              */
/* ------------------------------------------------------------------ */
static const float sw_zero4[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

static float *sw_reg_ptr(sw_shader_state *s, int is_ps, int type, int num)
{
    if (is_ps) {
        switch (type) {
        case RT_TEMP:
            return (num >= 0 && num < 16) ? s->r[num] : NULL;
        case RT_INPUT:
            return (num >= 0 && num < 2) ? s->v[num] : NULL;
        case 3: /* texture register file t0..t7 */
            return (num >= 0 && num < 8) ? s->t[num] : NULL;
        case RT_COLOROUT:
            return (num == 0) ? s->ocol : NULL;
        default:
            return NULL;
        }
    }
    switch (type) {
    case RT_TEMP:
        return (num >= 0 && num < 16) ? s->r[num] : NULL;
    case RT_INPUT:
        return (num >= 0 && num < 16) ? s->v[num] : NULL;
    case RT_ADDR:
        return s->addr;
    case RT_RASTOUT:
        if (num == 0) return s->opos;
        if (num == 1) return s->ofog;
        return NULL;
    case RT_ATTROUT:
        return (num >= 0 && num < 2) ? s->od[num] : NULL;
    case RT_TEXCRDOUT:
        return (num >= 0 && num < 8) ? s->ot[num] : NULL;
    default:
        return NULL;
    }
}

/* Reads a source operand: register lookup (CONST handled by caller via
 * consts), swizzle and source modifier. */
static void sw_get_src(const sw_rast_context *c, sw_shader_state *s,
                       int is_ps, uint32_t token, float out[4])
{
    int type = sw_regtype(token);
    int num = sw_regnum(token);
    int sw = sw_swiz(token);
    int mod = sw_srcmod(token);
    const float *src = NULL;
    int i;
    if (type == RT_CONST) {
        if (is_ps) {
            src = (num >= 0 && num < SW_RAST_MAX_PS_CONST) ? c->ps_const[num]
                                                            : sw_zero4;
        } else {
            src = (num >= 0 && num < SW_RAST_MAX_VS_CONST) ? c->vs_const[num]
                                                            : sw_zero4;
        }
    } else if (type == RT_CONSTINT) {
        src = sw_zero4;
    } else {
        src = sw_reg_ptr(s, is_ps, type, num);
        if (src == NULL) {
            src = sw_zero4;
        }
    }
    for (i = 0; i < 4; i++) {
        int comp = (sw >> (i * 2)) & 3;
        out[i] = src[comp];
    }
    switch (mod) {
    case 1: /* NEG */
        for (i = 0; i < 4; i++) out[i] = -out[i];
        break;
    case 11: /* ABS */
        for (i = 0; i < 4; i++) out[i] = fabsf(out[i]);
        break;
    case 12: /* ABSNEG */
        for (i = 0; i < 4; i++) out[i] = -fabsf(out[i]);
        break;
    default:
        break;
    }
}

static void sw_wb_dst(sw_shader_state *s, int is_ps, uint32_t token,
                      const float val[4])
{
    int type = sw_regtype(token);
    int num = sw_regnum(token);
    int mask = sw_dstmask(token);
    int dm = sw_dstmod(token) & 0xFu;
    int sat = ((dm & 1) != 0); /* D3DSPDM_SATURATE = 1 << 20 */
    float *dst = sw_reg_ptr(s, is_ps, type, num);
    int i;
    if (dst == NULL) {
        return;
    }
    for (i = 0; i < 4; i++) {
        float v = val[i];
        if (sat) {
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
        }
        if (mask & (1 << i)) {
            dst[i] = v;
        }
    }
}

static void sw_alu_op(int op, const float a[4], const float b[4],
                      const float d[4], float out[4])
{
    int i;
    float t;
    for (i = 0; i < 4; i++) out[i] = 0.0f;
    switch (op) {
    case OP_MOV:
        for (i = 0; i < 4; i++) out[i] = a[i];
        break;
    case OP_ADD:
        for (i = 0; i < 4; i++) out[i] = a[i] + b[i];
        break;
    case OP_SUB:
        for (i = 0; i < 4; i++) out[i] = a[i] - b[i];
        break;
    case OP_MUL:
        for (i = 0; i < 4; i++) out[i] = a[i] * b[i];
        break;
    case OP_MAD:
        for (i = 0; i < 4; i++) out[i] = a[i] * b[i] + d[i];
        break;
    case OP_MIN:
        for (i = 0; i < 4; i++) out[i] = a[i] < b[i] ? a[i] : b[i];
        break;
    case OP_MAX:
        for (i = 0; i < 4; i++) out[i] = a[i] > b[i] ? a[i] : b[i];
        break;
    case OP_SLT:
        for (i = 0; i < 4; i++) out[i] = a[i] < b[i] ? 1.0f : 0.0f;
        break;
    case OP_SGE:
        for (i = 0; i < 4; i++) out[i] = a[i] >= b[i] ? 1.0f : 0.0f;
        break;
    case OP_ABS:
        for (i = 0; i < 4; i++) out[i] = fabsf(a[i]);
        break;
    case OP_FRC:
        for (i = 0; i < 4; i++) {
            out[i] = a[i] - floorf(a[i]);
        }
        break;
    case OP_LRP:
        for (i = 0; i < 4; i++) out[i] = a[i] * b[i] + (1.0f - a[i]) * d[i];
        break;
    case OP_CMP:
        for (i = 0; i < 4; i++) out[i] = (a[i] >= 0.0f) ? b[i] : d[i];
        break;
    case OP_CND:
        for (i = 0; i < 4; i++) out[i] = (a[i] > 0.5f) ? b[i] : d[i];
        break;
    case OP_DP2ADD:
        t = a[0] * b[0] + a[1] * b[1] + d[0];
        out[0] = out[1] = out[2] = out[3] = t;
        break;
    case OP_DP3:
        t = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        out[0] = out[1] = out[2] = out[3] = t;
        break;
    case OP_DP4:
        t = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
        out[0] = out[1] = out[2] = out[3] = t;
        break;
    case OP_RCP:
        t = (a[3] != 0.0f) ? 1.0f / a[3] : 1.0f;
        out[0] = out[1] = out[2] = out[3] = t;
        break;
    case OP_RSQ:
        t = a[3];
        t = (t > 0.0f) ? 1.0f / sqrtf(t) : 1.0f;
        out[0] = out[1] = out[2] = out[3] = t;
        break;
    case OP_EXP:
        t = (a[3] > 0.0f) ? 1.0f / (1.0f + a[3]) : 1.0f;
        out[0] = out[1] = out[2] = out[3] = t;
        break;
    case OP_LOG:
        t = (fabsf(a[3]) > 1e-30f) ? log2f(fabsf(a[3])) : 0.0f;
        out[0] = out[1] = out[2] = out[3] = t;
        break;
    case OP_POW:
        t = powf(fabsf(a[0]), b[1]);
        out[0] = out[1] = out[2] = out[3] = t;
        break;
    case OP_NRM: {
        float len = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        t = (len > 1e-30f) ? 1.0f / len : 0.0f;
        out[0] = a[0] * t;
        out[1] = a[1] * t;
        out[2] = a[2] * t;
        out[3] = a[3];
        break;
    }
    case OP_LIT:
        out[0] = 1.0f; out[1] = 1.0f;
        out[2] = 1.0f; out[3] = 1.0f;
        break;
    default:
        break;
    }
}

/* Texture sampling --------------------------------------------------- */
typedef struct sw_color {
    float r, g, b, a;
} sw_color;

static float sw_addr(int mode, float coord, int size)
{
    float f;
    int i;
    if (size <= 0) {
        return 0.0f;
    }
    if (mode == 2 /* CLAMP */) {
        if (coord < 0.0f) coord = 0.0f;
        if (coord > 1.0f) coord = 1.0f;
        f = coord * (float)size;
        i = (int)floorf(f);
        if (i < 0) i = 0;
        if (i >= size) i = size - 1;
        return (float)i + 0.5f;
    }
    if (mode == 1 /* MIRROR */) {
        f = coord * (float)size;
        i = (int)floorf(f);
        if ((i & 1) != 0) {
            i = (size * 2 - 1) - i;
        }
        i = ((i % size) + size) % size;
        return (float)i + 0.5f;
    }
    /* WRAP */
    f = coord * (float)size;
    i = (int)floorf(f);
    if ((i & (size - 1)) == (i % size) && (size & (size - 1)) == 0) {
        i = i & (size - 1);
    } else {
        i = ((i % size) + size) % size;
    }
    return (float)i + 0.5f;
}

static sw_color sw_texel(const sw_rast_tex *t, int x, int y)
{
    sw_color c = { 0.0f, 0.0f, 0.0f, 1.0f };
    const uint8_t *p;
    if (t == NULL || t->data == NULL || t->width <= 0 || t->height <= 0) {
        return c;
    }
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= t->width) x = t->width - 1;
    if (y >= t->height) y = t->height - 1;
    p = t->data + (size_t)y * (size_t)t->pitch;
    switch (t->format) {
    case 28: /* A8 */
        c.r = c.g = c.b = (float)p[x] * (1.0f / 255.0f);
        c.a = c.r;
        break;
    case 50: /* L8 */
        c.r = c.g = c.b = (float)p[x] * (1.0f / 255.0f);
        c.a = 1.0f;
        break;
    case 51: /* A8L8 */
        c.r = c.g = c.b = (float)p[x * 2] / 255.0f;
        c.a = (float)p[x * 2 + 1] * (1.0f / 255.0f);
        break;
    case 22: /* X8R8G8B8 */
    case 21: /* A8R8G8B8 */
    default: {
        const uint8_t *q = p + (size_t)x * 4;
        c.r = (float)q[2] * (1.0f / 255.0f);
        c.g = (float)q[1] * (1.0f / 255.0f);
        c.b = (float)q[0] * (1.0f / 255.0f);
        c.a = (t->format == 22) ? 1.0f : ((float)q[3] * (1.0f / 255.0f));
        break;
    }
    }
    return c;
}

static sw_color sw_sample(const sw_rast_tex *t, float u, float v)
{
    sw_color c = { 0.0f, 0.0f, 0.0f, 1.0f };
    float fx, fy;
    int x0, y0;
    int filt;
    if (t == NULL || t->data == NULL || t->width <= 0 || t->height <= 0) {
        return c;
    }
    filt = t->mag_filter;
    fx = sw_addr(t->addr_u, u, t->width);
    fy = sw_addr(t->addr_v, v, t->height);
    if (filt == 0) {
        x0 = (int)floorf(fx);
        y0 = (int)floorf(fy);
        return sw_texel(t, x0, y0);
    }
    /* bilinear */
    {
        float tx = fx - 0.5f, ty = fy - 0.5f;
        int ix = (int)floorf(tx), iy = (int)floorf(ty);
        float ax = tx - (float)ix, ay = ty - (float)iy;
        sw_color c00 = sw_texel(t, ix, iy);
        sw_color c10 = sw_texel(t, ix + 1, iy);
        sw_color c01 = sw_texel(t, ix, iy + 1);
        sw_color c11 = sw_texel(t, ix + 1, iy + 1);
        c.r = (c00.r * (1 - ax) + c10.r * ax) * (1 - ay) +
              (c01.r * (1 - ax) + c11.r * ax) * ay;
        c.g = (c00.g * (1 - ax) + c10.g * ax) * (1 - ay) +
              (c01.g * (1 - ax) + c11.g * ax) * ay;
        c.b = (c00.b * (1 - ax) + c10.b * ax) * (1 - ay) +
              (c01.b * (1 - ax) + c11.b * ax) * ay;
        c.a = (c00.a * (1 - ax) + c10.a * ax) * (1 - ay) +
              (c01.a * (1 - ax) + c11.a * ax) * ay;
    }
    return c;
}

/* ------------------------------------------------------------------ */
/* shader execution                                                    */
/* ------------------------------------------------------------------ */
static int sw_exec_shader(sw_rast_context *c, sw_shader_state *s,
                          int is_ps)
{
    const uint32_t *code = is_ps ? c->ps_code : c->vs_code;
    int len = is_ps ? c->ps_len : c->vs_len;
    int pc = 0;

    if (code == NULL || len <= 0) {
        return -1;
    }
    pc = sw_first(code, len);
    while (pc < len) {
        uint32_t tok = code[pc];
        int op = sw_op(tok);
        int n = sw_len(tok);
        int np = sw_param_count(tok);
        int i;
        if (op == OP_END) {
            break;
        }
        if (op == OP_COMMENT) {
            pc += n;
            continue;
        }
        if (pc + n > len) {
            break;
        }
        (void)i;
        switch (op) {
        case OP_NOP:
            break;
        case OP_DCL:
            /* VS dcl inputs are fetched by sw_shade_vertex() before the
             * shader runs; PS dcl only declares t#/s# registers. */
            break;
        case OP_DEF:
            if (np >= 5) {
                uint32_t d = code[pc + 1];
                int reg = sw_regnum(d);
                float *dst = NULL;
                if (is_ps) {
                    if (reg >= 0 && reg < SW_RAST_MAX_PS_CONST) {
                        dst = c->ps_const[reg];
                    }
                } else {
                    if (reg >= 0 && reg < SW_RAST_MAX_VS_CONST) {
                        dst = c->vs_const[reg];
                    }
                }
                if (dst != NULL) {
                    for (i = 0; i < 4; i++) {
                        memcpy(&dst[i], &code[pc + 2 + i], 4);
                    }
                }
            }
            break;
        case OP_DEFI:
            if (np >= 5) {
                uint32_t d = code[pc + 1];
                int reg = sw_regnum(d);
                if (reg >= 0 && reg < 16) {
                    int *dst = is_ps ? c->ps_const_i[reg] : c->vs_const_i[reg];
                    for (i = 0; i < 4; i++) {
                        dst[i] = (int)code[pc + 2 + i];
                    }
                }
            }
            break;
        case OP_DEFB:
            if (np >= 2) {
                uint32_t d = code[pc + 1];
                int reg = sw_regnum(d);
                if (is_ps && reg >= 0 && reg < 16) {
                    c->ps_const_b[reg] = (int)(code[pc + 2] != 0);
                }
            }
            break;
        case OP_TEXKILL:
            if (is_ps) {
                s->discard = 1;
                return 0;
            }
            break;
        case OP_TEX:
            if (is_ps && np >= 3) {
                uint32_t dt = code[pc + 1];
                uint32_t st = code[pc + 2];
                uint32_t smp = code[pc + 3];
                int smp_idx = sw_regnum(smp);
                float coord[4], col[4];
                sw_color colr = { 0.0f, 0.0f, 0.0f, 1.0f };
                int mod = sw_srcmod(st);
                sw_get_src(c, s, 1, st, coord);
                /* texldp / texldb flags live in the opcode token bits 16..17 */
                if (tok & 0x00010000u) { /* D3DSI_TEXLD_PROJECT */
                    if (coord[3] != 0.0f) {
                        coord[0] /= coord[3];
                        coord[1] /= coord[3];
                    }
                }
                (void)mod;
                (void)0x00020000u; /* D3DSI_TEXLD_BIAS: no mip chain here */
                if (smp_idx >= 0 && smp_idx < SW_RAST_MAX_TEX) {
                    colr = sw_sample(&c->tex[smp_idx], coord[0], coord[1]);
                }
                col[0] = colr.r;
                col[1] = colr.g;
                col[2] = colr.b;
                col[3] = colr.a;
                sw_wb_dst(s, 1, dt, col);
            }
            break;
        case OP_MOV: case OP_ADD: case OP_SUB: case OP_MUL: case OP_MAD:
        case OP_MIN: case OP_MAX: case OP_SLT: case OP_SGE: case OP_ABS:
        case OP_FRC: case OP_LRP: case OP_CMP: case OP_CND: case OP_DP3:
        case OP_DP4: case OP_RCP: case OP_RSQ: case OP_EXP: case OP_LOG:
        case OP_POW: case OP_NRM: case OP_LIT: case OP_DP2ADD:
            if (np >= 2) {
                float a[4], b[4], d[4], out[4];
                uint32_t dt = code[pc + 1];
                sw_get_src(c, s, is_ps, np >= 2 ? code[pc + 2] : 0, a);
                sw_get_src(c, s, is_ps, np >= 3 ? code[pc + 3] : 0, b);
                sw_get_src(c, s, is_ps, np >= 4 ? code[pc + 4] : 0, d);
                sw_alu_op(op, a, b, d, out);
                sw_wb_dst(s, is_ps, dt, out);
            }
            break;
        default:
            /* unsupported opcode: leave the destination untouched */
            break;
        }
        pc += n;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* pixel blending                                                      */
/* ------------------------------------------------------------------ */
static float sw_blend_factor(int factor, int is_alpha, float sc, float sa,
                             float dc, float da, uint32_t bf, int chan)
{
    float bfv;
    switch (chan) {
    case 0: bfv = (float)((bf >> 16) & 0xFF) / 255.0f; break;
    case 1: bfv = (float)((bf >> 8) & 0xFF) / 255.0f; break;
    case 2: bfv = (float)(bf & 0xFF) / 255.0f; break;
    default: bfv = (float)((bf >> 24) & 0xFF) / 255.0f; break;
    }
    (void)is_alpha;
    switch (factor) {
    case 1: return 0.0f;              /* ZERO */
    case 2: return 1.0f;              /* ONE */
    case 3: return is_alpha ? sa : sc; /* SRCCOLOR */
    case 4: return is_alpha ? (1.0f - sa) : (1.0f - sc); /* INVSRCCOLOR */
    case 5: return sa;                /* SRCALPHA */
    case 6: return 1.0f - sa;         /* INVSRCALPHA */
    case 7: return da;                /* DESTALPHA */
    case 8: return 1.0f - da;         /* INVDESTALPHA */
    case 9: return is_alpha ? da : dc; /* DESTCOLOR */
    case 10: return is_alpha ? (1.0f - da) : (1.0f - dc); /* INVDESTCOLOR */
    case 11: return sa;               /* SRCALPHASAT */
    case 14: return bfv;              /* BLENDFACTOR */
    case 15: return 1.0f - bfv;       /* INVBLENDFACTOR */
    default: return 1.0f;
    }
}

static float sw_blerp(int blend_op, float s, float d)
{
    float r;
    switch (blend_op) {
    case 2: r = s - d; break;     /* SUBTRACT */
    case 3: r = d - s; break;     /* REVSUBTRACT */
    case 4: r = s < d ? s : d; break; /* MIN */
    case 5: r = s > d ? s : d; break; /* MAX */
    default: r = s + d; break;    /* ADD */
    }
    if (r < 0.0f) r = 0.0f;
    if (r > 1.0f) r = 1.0f;
    return r;
}

static void sw_blend_pixel(const sw_rast_context *c, float sr, float sg,
                           float sb, float sa, float dr, float dg, float db,
                           float da, float *or_, float *og, float *ob,
                           float *oa)
{
    int f_src, f_dst, f_srca, f_dsta, op_c, op_a;
    float r, g, b, a;
    if (!c->blend_enable) {
        *or_ = sr; *og = sg; *ob = sb; *oa = sa;
        return;
    }
    f_src = c->src_blend;
    f_dst = c->dest_blend;
    op_c = c->blend_op;
    if (c->separate_alpha) {
        f_srca = c->src_blend_alpha;
        f_dsta = c->dest_blend_alpha;
        op_a = c->blend_op_alpha;
    } else {
        f_srca = f_src;
        f_dsta = f_dst;
        op_a = op_c;
    }
    r = sw_blerp(op_c, sr * sw_blend_factor(f_src, 0, sr, sa, dr, da, c->blend_factor, 0),
                 dr * sw_blend_factor(f_dst, 0, sr, sa, dr, da, c->blend_factor, 0));
    g = sw_blerp(op_c, sg * sw_blend_factor(f_src, 0, sg, sa, dg, da, c->blend_factor, 1),
                 dg * sw_blend_factor(f_dst, 0, sg, sa, dg, da, c->blend_factor, 1));
    b = sw_blerp(op_c, sb * sw_blend_factor(f_src, 0, sb, sa, db, da, c->blend_factor, 2),
                 db * sw_blend_factor(f_dst, 0, sb, sa, db, da, c->blend_factor, 2));
    a = sw_blerp(op_a, sa * sw_blend_factor(f_srca, 1, sa, sa, da, da, c->blend_factor, 3),
                 da * sw_blend_factor(f_dsta, 1, sa, sa, da, da, c->blend_factor, 3));
    *or_ = r; *og = g; *ob = b; *oa = a;
}

/* ------------------------------------------------------------------ */
/* fast-path pixel shader classification                               */
/* ------------------------------------------------------------------ */
int sw_rast_ps_classify(const uint32_t *code, int len)
{
    /* decode the non-declaration instruction stream into a small array of
     * (opcode, dest register type/num) and match simple patterns */
    int pc = 0, cnt = 0;
    int ops[8], dst_type[8];
    int src_type[8];
    if (code == NULL || len <= 0) {
        return SW_PS_GENERIC;
    }
    pc = sw_first(code, len);
    while (pc < len && cnt < 8) {
        uint32_t tok = code[pc];
        int op = sw_op(tok);
        int n = sw_len(tok);
        int np = sw_param_count(tok);
        if (op == OP_END) break;
        if (op == OP_DCL || op == OP_DEF || op == OP_DEFI || op == OP_DEFB ||
            op == OP_COMMENT) {
            pc += n;
            continue;
        }
        ops[cnt] = op;
        dst_type[cnt] = (np >= 1) ? sw_regtype(code[pc + 1]) : 0;
        src_type[cnt] = (np >= 2) ? sw_regtype(code[pc + 2]) : 0;
        cnt++;
        pc += n;
    }
    if (cnt == 1 && ops[0] == OP_MOV && dst_type[0] == RT_COLOROUT &&
        src_type[0] == RT_CONST) {
        return SW_PS_SOLID;
    }
    if (cnt == 2 && ops[0] == OP_TEX && ops[1] == OP_MOV &&
        dst_type[1] == RT_COLOROUT) {
        return SW_PS_TEX;
    }
    if (cnt == 3 && ops[0] == OP_TEX && ops[1] == OP_MOV &&
        ops[2] == OP_MOV && dst_type[2] == RT_COLOROUT) {
        /* DWM wallpaper shader: def, dcl, dcl, texld, mov, mov */
        return SW_PS_TEX;
    }
    if (cnt == 3 && ops[0] == OP_TEX && ops[1] == OP_MUL &&
        src_type[1] == RT_CONST && ops[2] == OP_MOV &&
        dst_type[2] == RT_COLOROUT) {
        return SW_PS_TEX_MUL_CONST;
    }
    return SW_PS_GENERIC;
}

/* ------------------------------------------------------------------ */
/* triangle rasterization                                              */
/* ------------------------------------------------------------------ */
typedef struct sw_tri_vertex {
    float x, y, inv_w;
    float attr[16][4]; /* d0, d1, t0..t7 ... packed */
    int n_attr;
} sw_tri_vertex;

static void sw_vertex_out_to_tri(const sw_vertex_out *v, sw_tri_vertex *t)
{
    t->x = v->pos[0];
    t->y = v->pos[1];
    t->inv_w = (v->pos[3] != 0.0f) ? v->pos[3] : 1.0f;
    memcpy(t->attr[0], v->d0, sizeof(t->attr[0]));
    memcpy(t->attr[1], v->d1, sizeof(t->attr[1]));
    memcpy(t->attr[2], v->t[0], sizeof(t->attr[0]));
    memcpy(t->attr[3], v->t[1], sizeof(t->attr[0]));
    memcpy(t->attr[4], v->t[2], sizeof(t->attr[0]));
    memcpy(t->attr[5], v->t[3], sizeof(t->attr[0]));
    memcpy(t->attr[6], v->t[4], sizeof(t->attr[0]));
    memcpy(t->attr[7], v->t[5], sizeof(t->attr[0]));
    memcpy(t->attr[8], v->t[6], sizeof(t->attr[0]));
    memcpy(t->attr[9], v->t[7], sizeof(t->attr[0]));
    t->n_attr = 10;
}

static void sw_blur_vcol(const sw_rast_tex *tx, int col,
                         const int32_t vs[8], const int w[8][3],
                         int *rr, int *gg, int *bb)
{
    int tw = tx->width, th = tx->height;
    int k, ar = 0, ag = 0, ab = 0;
    if (col < 0) col = 0;
    if (col >= tw) col = tw - 1;
    for (k = 0; k < 8; k++) {
        int sy = vs[k] >> 16;
        uint32_t p;
        if (sy < 0) sy = 0;
        else if (sy >= th) sy = th - 1;
        p = *(const uint32_t *)(tx->data + (size_t)sy * (size_t)tx->pitch +
                                (size_t)col * 4u);
        if (tx->format == 22) {
            p |= 0xFF000000u;
        }
        ar += (int)((p >> 16) & 0xFFu) * w[k][0];
        ag += (int)((p >> 8) & 0xFFu) * w[k][1];
        ab += (int)(p & 0xFFu) * w[k][2];
    }
    *rr = ar >> 8;
    *gg = ag >> 8;
    *bb = ab >> 8;
}

typedef struct sw_blur_info {
    int active;          /* 0 none, 1 8-tap blur, 2 8-tap blur + glass tint */
    int w[8][3];         /* per-tap per-channel weights (scaled by 256) */
    int k9r, k9g, k9b;
    int k8r, k8g, k8b;
    int k10r, k10g, k10b;
} sw_blur_info;

static int sw_fast_addr_i(int mode, int i, int size);
static uint32_t sw_fast_blend(uint32_t s, uint32_t d, const sw_rast_context *c);
static void sw_ps_detect_blur(const sw_rast_context *c, sw_blur_info *bi);

typedef struct sw_fast_ps {
    int kind;      /* 0 generic, 1 solid const, 2 solid v0, 3 tex copy,
                      4 tex * const, 5 tex * vertex colour,
                      6 solid from t0 (68B), 7 tex * tN constant colour */
    int sampler;
    int texcoord_idx;  /* tN register read by texld */
    int const_idx;
    int mul_t;         /* kind 7: the tN register multiplied in */
    int alpha_override; /* -1 none, else 0..255 (96B mov r0.w, c0.x) */
    float const_rgba[4];
    float mul_rgba[4];
} sw_fast_ps;

static void sw_ps_fast_analyze(const sw_rast_context *c, sw_fast_ps *fp);
static int sw_light_tri(sw_rast_context *c, const sw_fast_ps *fp,
                        const sw_tri_vertex *a, const sw_tri_vertex *b,
                        const sw_tri_vertex *d, float ax, float ay, float bx,
                        float by, float cx, float cy, float area, int minx,
                        int miny, int maxx, int maxy);

static void sw_raster_triangle(sw_rast_context *c, const sw_vertex_out *va,
                               const sw_vertex_out *vb, const sw_vertex_out *vc,
                               int ps_class, const sw_blur_info *bi)
{
    sw_tri_vertex a, b, d;
    float ax, ay, bx, by, cx, cy;
    float area;
    int minx, miny, maxx, maxy;
    int x, y;
    sw_shader_state *ps;

    (void)ps_class;
    sw_vertex_out_to_tri(va, &a);
    sw_vertex_out_to_tri(vb, &b);
    sw_vertex_out_to_tri(vc, &d);
    /* clip -> screen: sx = vx + (x/w*0.5+0.5)*vw - 0.5 */
    /* preview.103: the D3D9 half-pixel offset is already applied by the
     * shader (d3d10level9); pixel centers are integers */
    sw_to_screen(c, a.x, a.y, a.inv_w, &a.x, &a.y);
    sw_to_screen(c, b.x, b.y, b.inv_w, &b.x, &b.y);
    sw_to_screen(c, d.x, d.y, d.inv_w, &d.x, &d.y);
    ax = a.x; ay = a.y;
    bx = b.x; by = b.y;
    cx = d.x; cy = d.y;
    area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    if (fabsf(area) < 1e-6f) {
        return;
    }
    minx = (int)floorf(ax < bx ? (ax < cx ? ax : cx) : (bx < cx ? bx : cx));
    maxx = (int)ceilf(ax > bx ? (ax > cx ? ax : cx) : (bx > cx ? bx : cx));
    miny = (int)floorf(ay < by ? (ay < cy ? ay : cy) : (by < cy ? by : cy));
    maxy = (int)ceilf(ay > by ? (ay > cy ? ay : cy) : (by > cy ? by : cy));
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx > c->rt_width - 1) maxx = c->rt_width - 1;
    if (maxy > c->rt_height - 1) maxy = c->rt_height - 1;
    if (c->scissor_enable) {
        if (minx < c->sc_left) minx = c->sc_left;
        if (miny < c->sc_top) miny = c->sc_top;
        if (maxx > c->sc_right - 1) maxx = c->sc_right - 1;
        if (maxy > c->sc_bottom - 1) maxy = c->sc_bottom - 1;
    }
    if (minx > maxx || miny > maxy) {
        return;
    }
    ps = (sw_shader_state *)calloc(1, sizeof(*ps));
    if (ps == NULL) {
        return;
    }
    c->stat_triangles++;
    if (minx <= maxx && miny <= maxy) {
        if (c->bbox_x0 > minx) c->bbox_x0 = minx;
        if (c->bbox_y0 > miny) c->bbox_y0 = miny;
        if (c->bbox_x1 < maxx + 1) c->bbox_x1 = maxx + 1;
        if (c->bbox_y1 < maxy + 1) c->bbox_y1 = maxy + 1;
    }
    /* preview.107: fixed-point integer 8-tap blur loop (no float / no
     * per-pixel barycentric interpolation of the 8 texture pairs) */
    if (bi != NULL && bi->active) {
        const sw_rast_tex *tx = &c->tex[0];
        if (tx->data != NULL && tx->width > 0 && tx->height > 0 &&
            (tx->format == 22 || tx->format == 21) &&
            tx->addr_u == 2 && tx->addr_v == 2) {
            static const int bt[8][2] = {
                { 1, 2 }, { 1, 0 }, { 2, 0 }, { 2, 2 },
                { 3, 0 }, { 3, 2 }, { 4, 0 }, { 4, 2 }
            };
            float inv = 1.0f / area;
            float w0dx = (by - cy) * inv, w0dy = (cx - bx) * inv;
            float w1dx = (cy - ay) * inv, w1dy = (ax - cx) * inv;
            int32_t ufp[8], vfp[8], dudx[8], dvdx[8], dudy[8], dvdy[8];
            int tw = tx->width, th = tx->height;
            int k, x, y;
            float fx0 = (float)minx, fy0 = (float)miny;
            float w0m = ((bx - fx0) * (cy - fy0) - (by - fy0) * (cx - fx0)) * inv;
            float w1m = ((cx - fx0) * (ay - fy0) - (cy - fy0) * (ax - fx0)) * inv;
            float w2m = 1.0f - w0m - w1m;
            for (k = 0; k < 8; k++) {
                int ti = 2 + bt[k][0], c0 = bt[k][1];
                float ua = a.attr[ti][c0], va = a.attr[ti][c0 + 1];
                float ub = b.attr[ti][c0], vb = b.attr[ti][c0 + 1];
                float uc = d.attr[ti][c0], vc = d.attr[ti][c0 + 1];
                float um = w0m * ua + w1m * ub + w2m * uc;
                float vm = w0m * va + w1m * vb + w2m * vc;
                float gudx = w0dx * ua + w1dx * ub - (w0dx + w1dx) * uc;
                float gvdx = w0dx * va + w1dx * vb - (w0dx + w1dx) * vc;
                float gudy = w0dy * ua + w1dy * ub - (w0dy + w1dy) * uc;
                float gvdy = w0dy * va + w1dy * vb - (w0dy + w1dy) * vc;
                ufp[k] = (int32_t)(um * (float)tw * 65536.0f);
                vfp[k] = (int32_t)(vm * (float)th * 65536.0f);
                dudx[k] = (int32_t)(gudx * (float)tw * 65536.0f);
                dvdx[k] = (int32_t)(gvdx * (float)th * 65536.0f);
                dudy[k] = (int32_t)(gudy * (float)tw * 65536.0f);
                dvdy[k] = (int32_t)(gvdy * (float)th * 65536.0f);
            }
            if (bi->active == 2) {
                /* preview.112: glass pass has vertical-only taps (all u equal):
                 * cache two vertical 8-tap columns and interpolate linearly
                 * between them along x (removes the 4-px point-sampling grid) */
                int colmode = 1;
                for (k = 1; k < 8; k++) {
                    if (abs((int)(ufp[k] - ufp[0])) > 32768 ||
                        abs((int)(dudx[k] - dudx[0])) > 64) {
                        colmode = 0;
                    }
                }
                if (colmode) {
                    int cached = -0x40000000;
                    int cr0 = 0, cg0 = 0, cb0 = 0, cr1 = 0, cg1 = 0, cb1 = 0;
                    float w0 = w0m, w1 = w1m;
                    int32_t urow = ufp[0];
                    for (y = miny; y <= maxy; y++) {
                        float w0r = w0, w1r = w1;
                        int32_t vs[8];
                        int32_t ux = urow;
                        for (k = 0; k < 8; k++) vs[k] = vfp[k];
                        for (x = minx; x <= maxx; x++, w0r += w0dx,
                             w1r += w1dx, ux += dudx[0]) {
                            int txn, fx, r, g, bl;
                            uint32_t s;
                            int32_t uu = ux - 32768;
                            if (!(w0r >= 0.0f && w1r >= 0.0f &&
                                  w0r + w1r <= 1.0f)) {
                                continue;
                            }
                            txn = uu >> 16;
                            fx = (uu >> 8) & 0xFF;
                            if (txn != cached) {
                                if (txn == cached + 1) {
                                    cr0 = cr1; cg0 = cg1; cb0 = cb1;
                                    sw_blur_vcol(tx, txn + 1, vs, bi->w,
                                                 &cr1, &cg1, &cb1);
                                } else {
                                    sw_blur_vcol(tx, txn, vs, bi->w,
                                                 &cr0, &cg0, &cb0);
                                    sw_blur_vcol(tx, txn + 1, vs, bi->w,
                                                 &cr1, &cg1, &cb1);
                                }
                                cached = txn;
                            }
                            r = cr0 + (((cr1 - cr0) * fx) >> 8);
                            g = cg0 + (((cg1 - cg0) * fx) >> 8);
                            bl = cb0 + (((cb1 - cb0) * fx) >> 8);
                            {
                                int luma = (54 * r + 183 * g + 19 * bl) >> 8;
                                if (luma < 0) luma = 0;
                                if (luma > 255) luma = 255;
                                r = ((r * bi->k9r + luma * bi->k8r) >> 8) + bi->k10r;
                                g = ((g * bi->k9g + luma * bi->k8g) >> 8) + bi->k10g;
                                bl = ((bl * bi->k9b + luma * bi->k8b) >> 8) + bi->k10b;
                            }
                            if (r < 0) r = 0;
                            if (r > 255) r = 255;
                            if (g < 0) g = 0;
                            if (g > 255) g = 255;
                            if (bl < 0) bl = 0;
                            if (bl > 255) bl = 255;
                            s = 0xFF000000u | ((uint32_t)r << 16) |
                                ((uint32_t)g << 8) | (uint32_t)bl;
                            {
                                uint32_t *dst = (uint32_t *)(c->rt +
                                    (size_t)y * (size_t)c->rt_pitch) + x;
                                if (c->blend_enable) {
                                    *dst = sw_fast_blend(s, *dst, c);
                                } else {
                                    *dst = s;
                                }
                            }
                            c->stat_pixels++;
                            c->stat_fast++;
                        }
                        for (k = 0; k < 8; k++) vfp[k] += dvdy[k];
                        urow += dudy[0];
                        w0 += w0dy;
                        w1 += w1dy;
                    }
                    free(ps);
                    return;
                }
            }
            {
                float w0 = w0m, w1 = w1m;
                for (y = miny; y <= maxy; y++) {
                    float w0r = w0, w1r = w1;
                    int32_t u[8], v[8];
                    for (k = 0; k < 8; k++) {
                        u[k] = ufp[k];
                        v[k] = vfp[k];
                    }
                    for (x = minx; x <= maxx; x++, w0r += w0dx, w1r += w1dx) {
                        int ar = 0, ag = 0, ab = 0, r, g, bl;
                        uint32_t s;
                        if (w0r >= 0.0f && w1r >= 0.0f && w0r + w1r <= 1.0f) {
                            for (k = 0; k < 8; k++) {
                                int sx = u[k] >> 16;
                                int sy = v[k] >> 16;
                                uint32_t p;
                                if (sx < 0) sx = 0;
                                else if (sx >= tw) sx = tw - 1;
                                if (sy < 0) sy = 0;
                                else if (sy >= th) sy = th - 1;
                                p = *(const uint32_t *)(tx->data +
                                    (size_t)sy * (size_t)tx->pitch +
                                    (size_t)sx * 4u);
                                if (tx->format == 22) {
                                    p |= 0xFF000000u;
                                }
                                ar += (int)((p >> 16) & 0xFFu) * bi->w[k][0];
                                ag += (int)((p >> 8) & 0xFFu) * bi->w[k][1];
                                ab += (int)(p & 0xFFu) * bi->w[k][2];
                            }
                            r = ar >> 8;
                            g = ag >> 8;
                            bl = ab >> 8;
                            if (bi->active == 2) {
                                int luma = (54 * r + 183 * g + 19 * bl) >> 8;
                                if (luma < 0) luma = 0;
                                if (luma > 255) luma = 255;
                                r = ((r * bi->k9r + luma * bi->k8r) >> 8) + bi->k10r;
                                g = ((g * bi->k9g + luma * bi->k8g) >> 8) + bi->k10g;
                                bl = ((bl * bi->k9b + luma * bi->k8b) >> 8) + bi->k10b;
                            }
                            if (r < 0) r = 0;
                            if (r > 255) r = 255;
                            if (g < 0) g = 0;
                            if (g > 255) g = 255;
                            if (bl < 0) bl = 0;
                            if (bl > 255) bl = 255;
                            s = 0xFF000000u | ((uint32_t)r << 16) |
                                ((uint32_t)g << 8) | (uint32_t)bl;
                            {
                                uint32_t *dst = (uint32_t *)(c->rt +
                                    (size_t)y * (size_t)c->rt_pitch) + x;
                                if (c->blend_enable) {
                                    *dst = sw_fast_blend(s, *dst, c);
                                } else {
                                    *dst = s;
                                }
                            }
                            c->stat_pixels++;
                            c->stat_fast++;
                        }
                        for (k = 0; k < 8; k++) {
                            u[k] += dudx[k];
                            v[k] += dvdx[k];
                        }
                    }
                    for (k = 0; k < 8; k++) {
                        ufp[k] += dudy[k];
                        vfp[k] += dvdy[k];
                    }
                    w0 += w0dy;
                    w1 += w1dy;
                }
            }
            free(ps);
            return;
        }
    }
    /* preview.107: light fixed-point path for the other fast PS kinds
     * (copy / tex*const / tex*t2 / solid) on triangles that did not form an
     * axis-aligned quad */
    if (bi == NULL || !bi->active) {
        sw_fast_ps fp;
        sw_ps_fast_analyze(c, &fp);
        if (fp.kind != 0 &&
            sw_light_tri(c, &fp, &a, &b, &d, ax, ay, bx, by, cx, cy, area,
                         minx, miny, maxx, maxy)) {
            free(ps);
            return;
        }
    }
    for (y = miny; y <= maxy; y++) {
        for (x = minx; x <= maxx; x++) {
            float px = (float)x, py = (float)y;
            float w0 = ((bx - px) * (cy - py) - (by - py) * (cx - px)) / area;
            float w1 = ((cx - px) * (ay - py) - (cy - py) * (ax - px)) / area;
            float w2 = 1.0f - w0 - w1;
            float col[4];
            int ch;
            uint32_t *dst;
            float dr, dg, db, da, orr, og, ob, oa;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) {
                continue;
            }
            memset(ps, 0, sizeof(*ps));
            /* v0 = d0, v1 = d1 */
            for (ch = 0; ch < 4; ch++) {
                ps->v[0][ch] = w0 * a.attr[0][ch] + w1 * b.attr[0][ch] + w2 * d.attr[0][ch];
                ps->v[1][ch] = w0 * a.attr[1][ch] + w1 * b.attr[1][ch] + w2 * d.attr[1][ch];
            }
            for (ch = 0; ch < 8; ch++) {
                int k;
                for (k = 0; k < 4; k++) {
                    ps->t[ch][k] = w0 * a.attr[2 + ch][k] + w1 * b.attr[2 + ch][k] +
                                   w2 * d.attr[2 + ch][k];
                }
            }
            if (bi != NULL && bi->active) {
                /* preview.106: integer 8-tap Aero Glass blur (496B / 604B) */
                static const int btap[8][2] = {
                    { 1, 2 }, { 1, 0 }, { 2, 0 }, { 2, 2 },
                    { 3, 0 }, { 3, 2 }, { 4, 0 }, { 4, 2 }
                };
                const sw_rast_tex *tx = &c->tex[0];
                int ar = 0, ag = 0, ab = 0, k;
                int r, g, b;
                uint32_t s;
                if (tx->data == NULL || tx->width <= 0 || tx->height <= 0) {
                    break;
                }
                for (k = 0; k < 8; k++) {
                    float u = ps->t[btap[k][0]][btap[k][1]];
                    float v = ps->t[btap[k][0]][btap[k][1] + 1];
                    int sx = (int)(u * (float)tx->width);
                    int sy = (int)(v * (float)tx->height);
                    uint32_t p;
                    sx = sw_fast_addr_i(tx->addr_u, sx, tx->width);
                    sy = sw_fast_addr_i(tx->addr_v, sy, tx->height);
                    p = *(const uint32_t *)(tx->data +
                                            (size_t)sy * (size_t)tx->pitch +
                                            (size_t)sx * 4u);
                    if (tx->format == 22) {
                        p |= 0xFF000000u;
                    }
                    ar += (int)((p >> 16) & 0xFFu) * bi->w[k][0];
                    ag += (int)((p >> 8) & 0xFFu) * bi->w[k][1];
                    ab += (int)(p & 0xFFu) * bi->w[k][2];
                }
                r = ar >> 8;
                g = ag >> 8;
                b = ab >> 8;
                if (bi->active == 2) {
                    int luma = (54 * r + 183 * g + 19 * b) >> 8;
                    if (luma < 0) luma = 0;
                    if (luma > 255) luma = 255;
                    r = ((r * bi->k9r + luma * bi->k8r) >> 8) + bi->k10r;
                    g = ((g * bi->k9g + luma * bi->k8g) >> 8) + bi->k10g;
                    b = ((b * bi->k9b + luma * bi->k8b) >> 8) + bi->k10b;
                }
                if (r < 0) r = 0;
                if (r > 255) r = 255;
                if (g < 0) g = 0;
                if (g > 255) g = 255;
                if (b < 0) b = 0;
                if (b > 255) b = 255;
                s = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) |
                    (uint32_t)b;
                {
                    uint32_t *dst2 = (uint32_t *)(c->rt +
                        (size_t)y * (size_t)c->rt_pitch) + x;
                    if (c->blend_enable) {
                        *dst2 = sw_fast_blend(s, *dst2, c);
                    } else {
                        *dst2 = s;
                    }
                }
                c->stat_pixels++;
                c->stat_fast++;
                continue;
            }
            if (sw_exec_shader(c, ps, 1) != 0) {
                free(ps);
                return;
            }
            if (ps->discard) {
                continue;
            }
            col[0] = ps->ocol[0];
            col[1] = ps->ocol[1];
            col[2] = ps->ocol[2];
            col[3] = ps->ocol[3];
            dst = (uint32_t *)(c->rt + (size_t)y * (size_t)c->rt_pitch) + x;
            {
                uint32_t dcol = *dst;
                dr = (float)((dcol >> 16) & 0xFF) / 255.0f;
                dg = (float)((dcol >> 8) & 0xFF) / 255.0f;
                db = (float)(dcol & 0xFF) / 255.0f;
                da = (float)((dcol >> 24) & 0xFF) / 255.0f;
            }
            sw_blend_pixel(c, col[0], col[1], col[2], col[3], dr, dg, db, da,
                           &orr, &og, &ob, &oa);
            {
                uint32_t r8 = (uint32_t)(orr * 255.0f + 0.5f);
                uint32_t g8 = (uint32_t)(og * 255.0f + 0.5f);
                uint32_t b8 = (uint32_t)(ob * 255.0f + 0.5f);
                uint32_t a8 = (uint32_t)(oa * 255.0f + 0.5f);
                uint32_t outv;
                if (r8 > 255) r8 = 255;
                if (g8 > 255) g8 = 255;
                if (b8 > 255) b8 = 255;
                if (a8 > 255) a8 = 255;
                outv = (a8 << 24) | (r8 << 16) | (g8 << 8) | b8;
                if (c->color_write_enable & 1) outv = (outv & 0xFF00FFFFu) | (r8 << 16);
                if (c->color_write_enable & 2) outv = (outv & 0xFFFF00FFu) | (g8 << 8);
                if (c->color_write_enable & 4) outv = (outv & 0xFFFFFF00u) | b8;
                if (c->color_write_enable & 8) outv = (outv & 0x00FFFFFFu) | (a8 << 24);
                *dst = outv;
            }
            c->stat_pixels++;
        }
    }
    free(ps);
}

/* ------------------------------------------------------------------ */
/* vertex shading + draw                                               */
/* ------------------------------------------------------------------ */
static void sw_fetch_vs_inputs(const sw_rast_context *c, int vtx,
                               sw_shader_state *st)
{
    const uint32_t *code = c->vs_code;
    int len = c->vs_len, pc = 0;
    if (code != NULL && len > 0 &&
        ((code[0] & 0xFFFF0000u) == 0xFFFE0000u ||
         (code[0] & 0xFFFF0000u) == 0xFFFF0000u)) {
        pc = 1;
    }
    while (code != NULL && pc < len) {
        uint32_t tok = code[pc];
        int op = sw_op(tok);
        int n = sw_len(tok);
        if (op == OP_END) break;
        if (op == OP_DCL && sw_param_count(tok) >= 2) {
            /* code[pc+1] = usage token, code[pc+2] = destination token */
            uint32_t usage_tok = code[pc + 1];
            uint32_t dst_tok = code[pc + 2];
            int reg = sw_regnum(dst_tok);
            int regtype = sw_regtype(dst_tok);
            int usage = (int)(usage_tok & 0x1Fu);
            int usageindex = (int)((usage_tok >> 16) & 0xFu);
            int k;
            if (regtype == 1 /* D3DSPR_INPUT */ && reg >= 0 && reg < 16) {
                for (k = 0; k < c->element_count; k++) {
                    const sw_rast_element *el = &c->elements[k];
                    if (el->usage == usage && el->usage_index == usageindex) {
                        sw_read_element(c, el, vtx, st->v[reg]);
                        break;
                    }
                }
            }
        }
        pc += n;
    }
}

static void sw_shade_vertex(sw_rast_context *c, int vtx,
                            sw_vertex_out *out)
{
    sw_shader_state st;
    int i;
    memset(&st, 0, sizeof(st));
    sw_fetch_vs_inputs(c, vtx, &st);
    if (c->vs_code != NULL && sw_exec_shader(c, &st, 0) != 0) {
        memset(out, 0, sizeof(*out));
        return;
    }
    memcpy(out->pos, st.opos, sizeof(out->pos));
    memcpy(out->d0, st.od[0], sizeof(out->d0));
    memcpy(out->d1, st.od[1], sizeof(out->d1));
    for (i = 0; i < 8; i++) {
        memcpy(out->t[i], st.ot[i], sizeof(out->t[0]));
    }
    /* preview.124: no VS (FVF / pretransformed vertices) - read the vertex
     * declaration attributes by usage (POSITIONT/POSITION, COLOR, TEXCOORD) */
    if (c->vs_code == NULL) {
        float posv[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        float colv[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        float specv[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        float texv[8][4];
        int k;

        for (k = 0; k < 8; k++) {
            texv[k][0] = texv[k][1] = texv[k][2] = 0.0f;
            texv[k][3] = 1.0f;
        }
        for (i = 0; i < c->element_count; i++) {
            const sw_rast_element *el = &c->elements[i];
            float a[4];

            if (el->usage == 9 || el->usage == 0) {
                sw_read_element(c, el, vtx, a);
                memcpy(posv, a, sizeof(posv));
            } else if (el->usage == 10 && el->usage_index == 0) {
                sw_read_element(c, el, vtx, a);
                memcpy(colv, a, sizeof(colv));
            } else if (el->usage == 10 && el->usage_index == 1) {
                sw_read_element(c, el, vtx, a);
                memcpy(specv, a, sizeof(specv));
            } else if (el->usage == 5 && el->usage_index >= 0 &&
                       el->usage_index < 8) {
                sw_read_element(c, el, vtx, a);
                memcpy(texv[el->usage_index], a, sizeof(a));
            }
        }
        memcpy(out->pos, posv, sizeof(out->pos));
        memcpy(out->d0, colv, sizeof(out->d0));
        memcpy(out->d1, specv, sizeof(out->d1));
        for (k = 0; k < 8; k++) {
            memcpy(out->t[k], texv[k], sizeof(out->t[0]));
        }
    }
}

int sw_rast_no_fast_override = 0;

/* preview.124: FVF/pretransformed vertices (D3DDECLUSAGE_POSITIONT = 9)
 * arrive in screen coordinates (no VS): they must bypass the NDC->viewport
 * transform. */
int sw_rast_decl_is_positiont(const sw_rast_context *c)
{
    int i;
    if (c == NULL || c->vs_code != NULL) {
        return 0;
    }
    for (i = 0; i < c->element_count; i++) {
        if (c->elements[i].usage == 9) {
            return 1;
        }
    }
    return 0;
}

static void sw_to_screen(const sw_rast_context *c, float x, float y, float w,
                         float *sx, float *sy)
{
    if (sw_rast_decl_is_positiont(c)) {
        *sx = x + 0.5f;
        *sy = y + 0.5f;
        return;
    }
    {
        float iw = (w != 0.0f) ? w : 1.0f;
        *sx = (float)c->vp_x + (x / iw * 0.5f + 0.5f) * (float)c->vp_w;
        *sy = (float)c->vp_y + (0.5f - y / iw * 0.5f) * (float)c->vp_h;
    }
}

int sw_rast_vertex_eval(const sw_rast_context *c, int vtx, float pos[4],
                        float d0[4], float d1[4], float t[8][4])
{
    sw_vertex_out vo;
    if (c == NULL) {
        return -1;
    }
    memset(&vo, 0, sizeof(vo));
    sw_shade_vertex((sw_rast_context *)c, vtx, &vo);
    memcpy(pos, vo.pos, sizeof(vo.pos));
    memcpy(d0, vo.d0, sizeof(vo.d0));
    memcpy(d1, vo.d1, sizeof(vo.d1));
    memcpy(t, vo.t, sizeof(vo.t));
    return 0;
}

int sw_rast_debug_vertex(const sw_rast_context *c, int vtx, float pos[4],
                         float t0[4], float vin[4][4])
{
    sw_vertex_out vo;
    sw_shader_state st;
    if (c == NULL) {
        return -1;
    }
    memset(&vo, 0, sizeof(vo));
    sw_shade_vertex((sw_rast_context *)c, vtx, &vo);
    memcpy(pos, vo.pos, sizeof(vo.pos));
    memcpy(t0, vo.t[0], sizeof(vo.t[0]));
    if (vin != NULL) {
        int k;
        memset(&st, 0, sizeof(st));
        sw_fetch_vs_inputs(c, vtx, &st);
        for (k = 0; k < 4; k++) {
            memcpy(vin[k], st.v[k], sizeof(vin[k]));
        }
    }
    return 0;
}


/* ------------------------------------------------------------------ */
/* preview.103: fast integer scanline paths for axis-aligned quads     */
/* ------------------------------------------------------------------ */


static void sw_const_swiz(const sw_rast_context *c, int k, uint32_t tok,
                          float out[4])
{
    int sw = (int)((tok >> 16) & 0xFFu);
    int ch;
    for (ch = 0; ch < 4; ch++) {
        out[ch] = c->ps_const[k][(sw >> (ch * 2)) & 3];
    }
}

static void sw_ps_fast_analyze(const sw_rast_context *c, sw_fast_ps *fp)
{
    const uint32_t *code = c->ps_code;
    int len = c->ps_len;
    int pc = 0, cnt = 0;
    int op[8];
    uint32_t p[8][4];
    int i;
    memset(fp, 0, sizeof(*fp));
    fp->alpha_override = -1;
    if (code == NULL || len <= 0) {
        return;
    }
    pc = sw_first(code, len);
    while (pc < len && cnt < 8) {
        uint32_t tok = code[pc];
        int o = sw_op(tok);
        int np = sw_param_count(tok);
        int n = sw_len(tok);
        if (o == OP_END) break;
        if (o == OP_DCL || o == OP_DEF || o == OP_DEFI || o == OP_DEFB ||
            o == OP_COMMENT) {
            pc += n;
            continue;
        }
        op[cnt] = o;
        for (i = 0; i < 4; i++) {
            p[cnt][i] = (np > i) ? code[pc + 1 + i] : 0;
        }
        cnt++;
        pc += n;
    }
    if (cnt == 4 && op[0] == OP_MOV && op[1] == OP_MOV && op[2] == OP_MOV &&
        op[3] == OP_MOV) {
        /* DWM 68-byte PS: mov r0.xw, t0.zxyw; mov r0.y, t0.y; mov r0.z, t0.x;
         * mov oC0, r0  ->  solid colour from t0 with R/B swap */
        fp->kind = 6;
        return;
    }
    if (cnt == 1 && op[0] == OP_MOV && sw_regtype(p[0][0]) == RT_COLOROUT) {
        if (sw_regtype(p[0][1]) == RT_CONST) {
            int k = sw_regnum(p[0][1]);
            if (k >= 0 && k < SW_RAST_MAX_PS_CONST) {
                fp->kind = 1;
                fp->const_idx = k;
                memcpy(fp->const_rgba, c->ps_const[k], sizeof(fp->const_rgba));
            }
        } else if (sw_regtype(p[0][1]) == RT_INPUT) {
            fp->kind = 2;
        }
        return;
    }
    if (cnt >= 2 && op[0] == OP_TEX) {
        int sampler = sw_regnum(p[0][2]);
        int tex_temp = sw_regnum(p[0][0]);
        int tci = 0;
        if (sw_regtype(p[0][1]) == 3 /* D3DSPR_TEXTURE */ &&
            sw_regnum(p[0][1]) < 8) {
            tci = sw_regnum(p[0][1]);
        }
        fp->texcoord_idx = tci;
        if (cnt == 2 && op[1] == OP_MOV &&
            sw_regtype(p[1][0]) == RT_COLOROUT &&
            sw_regnum(p[1][1]) == tex_temp) {
            fp->kind = 3;
            fp->sampler = sampler;
            return;
        }
        if (cnt == 3 && op[1] == OP_MOV && op[2] == OP_MOV &&
            sw_regtype(p[2][0]) == RT_COLOROUT &&
            sw_regnum(p[1][1]) == tex_temp &&
            sw_regnum(p[2][1]) == sw_regnum(p[1][0])) {
            /* DWM 96-byte shader: texld rA, tN, sM; mov rA.w, cK; mov oC0, rA */
            fp->kind = 3;
            fp->sampler = sampler;
            if (sw_dstmask(p[1][0]) == 8 &&
                sw_regtype(p[1][1]) == RT_CONST) {
                int k = sw_regnum(p[1][1]);
                if (k >= 0 && k < SW_RAST_MAX_PS_CONST) {
                    int swz = sw_swiz(p[1][1]) & 3;
                    float a = c->ps_const[k][swz];
                    int ai = (int)(a * 255.0f + 0.5f);
                    if (ai < 0) ai = 0;
                    if (ai > 255) ai = 255;
                    fp->alpha_override = ai;
                }
            }
            return;
        }
        if (cnt == 4 && op[1] == OP_MOV && op[2] == OP_MUL &&
            op[3] == OP_MOV &&
            sw_regtype(p[3][0]) == RT_COLOROUT &&
            sw_regnum(p[2][0]) == sw_regnum(p[3][1]) &&
            sw_regnum(p[1][0]) == tex_temp) {
            /* DWM 112-byte shader: texld rA, t1, s0; mov rA.w, cK; 
             * mul rA, rA, cM.<swiz>; mov oC0, rA */
            int other = (sw_regnum(p[2][1]) == sw_regnum(p[1][0])) ? p[2][2]
                                                                    : p[2][1];
            if (sw_dstmask(p[1][0]) == 8 &&
                sw_regtype(p[1][1]) == RT_CONST &&
                sw_regtype(other) == RT_CONST) {
                int k = sw_regnum(p[1][1]);
                int km = sw_regnum(other);
                if (k >= 0 && k < SW_RAST_MAX_PS_CONST &&
                    km >= 0 && km < SW_RAST_MAX_PS_CONST) {
                    int swz = sw_swiz(p[1][1]) & 3;
                    int ai = (int)(c->ps_const[k][swz] * 255.0f + 0.5f);
                    if (ai < 0) ai = 0;
                    if (ai > 255) ai = 255;
                    fp->kind = 4;
                    fp->sampler = sampler;
                    fp->const_idx = km;
                    fp->alpha_override = ai;
                    sw_const_swiz(c, km, other, fp->const_rgba);
                    return;
                }
            }
        }
        if (cnt == 3 && op[1] == OP_MUL && op[2] == OP_MOV &&
            sw_regtype(p[2][0]) == RT_COLOROUT &&
            sw_regnum(p[1][0]) == sw_regnum(p[2][1])) {
            int other = (sw_regnum(p[1][1]) == tex_temp) ? p[1][2] : p[1][1];
            if (sw_regtype(other) == RT_CONST) {
                int k = sw_regnum(other);
                if (k >= 0 && k < SW_RAST_MAX_PS_CONST) {
                    fp->kind = 4;
                    fp->sampler = sampler;
                    fp->const_idx = k;
                    /* honour the source swizzle (e.g. c0.wwww = 0xFF) */
                    sw_const_swiz(c, k, other, fp->const_rgba);
                }
                return;
            }
            if (sw_regtype(other) == RT_INPUT) {
                fp->kind = 5;
                fp->sampler = sampler;
                return;
            }
            if (sw_regtype(other) == 3 /* texture register, usually t2 */) {
                /* 88B DWM shader: texld r0, t1, s0; mul r0, r0, t2; mov oC0, r0 */
                fp->kind = 7;
                fp->sampler = sampler;
                fp->mul_t = sw_regnum(other) & 7;
                return;
            }
        }
    }
}

static int sw_fast_addr_i(int mode, int i, int size)
{
    if (size <= 0) {
        return 0;
    }
    if (mode == 2 /* clamp */) {
        if (i < 0) i = 0;
        if (i >= size) i = size - 1;
        return i;
    }
    if (mode == 1 /* mirror */) {
        int period = size * 2;
        i = ((i % period) + period) % period;
        if (i >= size) i = period - 1 - i;
        return i;
    }
    /* wrap */
    i = ((i % size) + size) % size;
    return i;
}

/* nearest texel as 0xAARRGGBB */
static uint32_t sw_fast_texel(const sw_rast_tex *t, float u, float v)
{
    int tx, ty;
    const uint8_t *p;
    if (t == NULL || t->data == NULL || t->width <= 0 || t->height <= 0) {
        return 0;
    }
    tx = (int)(u * (float)t->width);
    ty = (int)(v * (float)t->height);
    tx = sw_fast_addr_i(t->addr_u, tx, t->width);
    ty = sw_fast_addr_i(t->addr_v, ty, t->height);
    p = t->data + (size_t)ty * (size_t)t->pitch;
    switch (t->format) {
    case 28: { /* A8 */
        uint32_t a = p[tx];
        return (a << 24) | (a << 16) | (a << 8) | a;
    }
    case 50: { /* L8 */
        uint32_t l = p[tx];
        return 0xFF000000u | (l << 16) | (l << 8) | l;
    }
    case 51: { /* A8L8 */
        uint32_t l = p[tx * 2];
        uint32_t a = p[tx * 2 + 1];
        return (a << 24) | (l << 16) | (l << 8) | l;
    }
    case 21:
    case 22:
    default: {
        uint32_t d = *(const uint32_t *)(p + (size_t)tx * 4);
        if (t->format == 22) {
            d |= 0xFF000000u;
        }
        return d;
    }
    }
}

static uint32_t sw_fast_blend(uint32_t s, uint32_t d, const sw_rast_context *c)
{
    uint32_t sr, sg, sb, sa, dr, dg, db, da, r, g, b, a;
    if (!c->blend_enable) {
        return s;
    }
    sr = (s >> 16) & 0xFF; sg = (s >> 8) & 0xFF; sb = s & 0xFF; sa = s >> 24;
    dr = (d >> 16) & 0xFF; dg = (d >> 8) & 0xFF; db = d & 0xFF; da = d >> 24;
    if (c->src_blend == 2 && c->dest_blend == 6) {
        /* premultiplied alpha: src + dst*(1-sa) */
        uint32_t ia = 255 - sa;
        sr = sr + (dr * ia + 127) / 255;
        sg = sg + (dg * ia + 127) / 255;
        sb = sb + (db * ia + 127) / 255;
        sa = sa + (da * ia + 127) / 255;
    } else if (c->src_blend == 5 && c->dest_blend == 6) {
        uint32_t ia = 255 - sa;
        sr = (sr * sa + dr * ia + 127) / 255;
        sg = (sg * sa + dg * ia + 127) / 255;
        sb = (sb * sa + db * ia + 127) / 255;
        sa = (sa * sa + da * ia + 127) / 255;
    } else {
        /* unsupported blend mode: leave source unchanged */
        return s;
    }
    if (sr > 255) sr = 255;
    if (sg > 255) sg = 255;
    if (sb > 255) sb = 255;
    if (sa > 255) sa = 255;
    r = sr; g = sg; b = sb; a = sa;
    return (a << 24) | (r << 16) | (g << 8) | b;
}

static int sw_light_tri(sw_rast_context *c, const sw_fast_ps *fp,
                        const sw_tri_vertex *a, const sw_tri_vertex *b,
                        const sw_tri_vertex *d, float ax, float ay, float bx,
                        float by, float cx, float cy, float area, int minx,
                        int miny, int maxx, int maxy)
{
    const sw_rast_tex *tx = &c->tex[fp->sampler & 7];
    int kind = fp->kind;
    int is_solid = (kind == 1 || kind == 2 || kind == 6);
    int is_tex = (kind == 3 || kind == 4 || kind == 5 || kind == 7);
    int is_mul = (kind == 4 || kind == 5 || kind == 7);
    int tex32;
    float inv = 1.0f / area;
    float w0dx = (by - cy) * inv, w0dy = (cx - bx) * inv;
    float w1dx = (cy - ay) * inv, w1dy = (ax - cx) * inv;
    float fx0 = (float)minx, fy0 = (float)miny;
    float w0m = ((bx - fx0) * (cy - fy0) - (by - fy0) * (cx - fx0)) * inv;
    float w1m = ((cx - fx0) * (ay - fy0) - (cy - fy0) * (ax - fx0)) * inv;
    float w2m = 1.0f - w0m - w1m;
    int tw = 0, th = 0;
    int32_t ufp = 0, vfp = 0, dudx = 0, dvdx = 0, dudy = 0, dvdy = 0;
    int32_t cfp[4], cdx[4], cdy[4];
    int k, x, y;
    int aov = fp->alpha_override;
    uint32_t solid = 0;

    if (!is_solid && !is_tex) {
        return 0;
    }
    if (is_tex) {
        if (tx->data == NULL || tx->width <= 0 || tx->height <= 0 ||
            !(tx->format == 21 || tx->format == 22) ||
            tx->addr_u != 2 || tx->addr_v != 2) {
            return 0;
        }
        tw = tx->width;
        th = tx->height;
    }
    (void)tex32;
    if (is_solid) {
        float col[4];
        int ch;
        if (kind == 1) {
            memcpy(col, fp->const_rgba, sizeof(col));
        } else if (kind == 6) {
            col[0] = a->attr[2][2];
            col[1] = a->attr[2][1];
            col[2] = a->attr[2][0];
            col[3] = a->attr[2][3];
        } else {
            memcpy(col, a->attr[0], sizeof(col));
        }
        for (ch = 0; ch < 4; ch++) {
            int v = (int)(col[ch] * 255.0f + 0.5f);
            if (v < 0) v = 0;
            if (v > 255) v = 255;
            cfp[ch] = v;
        }
        solid = ((uint32_t)cfp[3] << 24) | ((uint32_t)cfp[0] << 16) |
                ((uint32_t)cfp[1] << 8) | (uint32_t)cfp[2];
        for (y = miny; y <= maxy; y++) {
            float w0 = w0m + w0dy * (float)(y - miny);
            float w1 = w1m + w1dy * (float)(y - miny);
            for (x = minx; x <= maxx; x++, w0 += w0dx, w1 += w1dx) {
                uint32_t s;
                uint32_t *dst;
                if (!(w0 >= 0.0f && w1 >= 0.0f && w0 + w1 <= 1.0f)) {
                    continue;
                }
                dst = (uint32_t *)(c->rt + (size_t)y * (size_t)c->rt_pitch) + x;
                s = solid;
                if (c->blend_enable) {
                    *dst = sw_fast_blend(s, *dst, c);
                } else {
                    *dst = s;
                }
                c->stat_pixels++;
                c->stat_fast++;
            }
        }
        return 1;
    }

    /* textured: uv from t[texcoord_idx].xy */
    {
        int ti = 2 + (fp->texcoord_idx & 7);
        float ua = a->attr[ti][0], va = a->attr[ti][1];
        float ub = b->attr[ti][0], vb = b->attr[ti][1];
        float uc = d->attr[ti][0], vc = d->attr[ti][1];
        float um = w0m * ua + w1m * ub + w2m * uc;
        float vm = w0m * va + w1m * vb + w2m * vc;
        float gudx = w0dx * ua + w1dx * ub - (w0dx + w1dx) * uc;
        float gvdx = w0dx * va + w1dx * vb - (w0dx + w1dx) * vc;
        float gudy = w0dy * ua + w1dy * ub - (w0dy + w1dy) * uc;
        float gvdy = w0dy * va + w1dy * vb - (w0dy + w1dy) * vc;
        ufp = (int32_t)(um * (float)tw * 65536.0f);
        vfp = (int32_t)(vm * (float)th * 65536.0f);
        dudx = (int32_t)(gudx * (float)tw * 65536.0f);
        dvdx = (int32_t)(gvdx * (float)th * 65536.0f);
        dudy = (int32_t)(gudy * (float)tw * 65536.0f);
        dvdy = (int32_t)(gvdy * (float)th * 65536.0f);
    }
    /* multiply colour (0..256 fixed, 16.16) */
    for (k = 0; k < 4; k++) {
        cfp[k] = 0; cdx[k] = 0; cdy[k] = 0;
    }
    if (is_mul) {
        float ca[4], cb[4], cc[4];
        int ch;
        if (kind == 4) {
            memcpy(ca, fp->const_rgba, sizeof(ca));
            memcpy(cb, ca, sizeof(cb));
            memcpy(cc, ca, sizeof(cc));
        } else if (kind == 5) {
            memcpy(ca, a->attr[0], sizeof(ca));
            memcpy(cb, b->attr[0], sizeof(cb));
            memcpy(cc, d->attr[0], sizeof(cc));
        } else {
            int ti = 2 + (fp->mul_t & 7);
            memcpy(ca, a->attr[ti], sizeof(ca));
            memcpy(cb, b->attr[ti], sizeof(cb));
            memcpy(cc, d->attr[ti], sizeof(cc));
        }
        for (ch = 0; ch < 4; ch++) {
            float cm = w0m * ca[ch] + w1m * cb[ch] + w2m * cc[ch];
            float gx = w0dx * ca[ch] + w1dx * cb[ch] - (w0dx + w1dx) * cc[ch];
            float gy = w0dy * ca[ch] + w1dy * cb[ch] - (w0dy + w1dy) * cc[ch];
            cfp[ch] = (int32_t)(cm * 65536.0f);
            cdx[ch] = (int32_t)(gx * 65536.0f);
            cdy[ch] = (int32_t)(gy * 65536.0f);
        }
    }
    {
        float w0 = w0m, w1 = w1m;
        for (y = miny; y <= maxy; y++) {
            float w0r = w0, w1r = w1;
            int32_t u = ufp, v = vfp;
            int32_t cc[4];
            for (k = 0; k < 4; k++) {
                cc[k] = cfp[k];
            }
            for (x = minx; x <= maxx; x++, w0r += w0dx, w1r += w1dx,
                 u += dudx, v += dvdx) {
                int sx, sy;
                uint32_t s, p;
                uint32_t *dst;
                if (!(w0r >= 0.0f && w1r >= 0.0f && w0r + w1r <= 1.0f)) {
                    for (k = 0; k < 4; k++) cc[k] += cdx[k];
                    continue;
                }
                sx = u >> 16;
                sy = v >> 16;
                if (sx < 0) sx = 0;
                else if (sx >= tw) sx = tw - 1;
                if (sy < 0) sy = 0;
                else if (sy >= th) sy = th - 1;
                p = *(const uint32_t *)(tx->data + (size_t)sy * (size_t)tx->pitch +
                                        (size_t)sx * 4u);
                s = p;
                if (tx->format == 22) {
                    s |= 0xFF000000u;
                }
                if (aov >= 0) {
                    s = (s & 0x00FFFFFFu) | ((uint32_t)aov << 24);
                }
                if (is_mul) {
                    uint32_t kr, kg, kb, ka;
                    kr = (uint32_t)(cc[0] >> 8);
                    kg = (uint32_t)(cc[1] >> 8);
                    kb = (uint32_t)(cc[2] >> 8);
                    ka = (uint32_t)(cc[3] >> 8);
                    if (kr > 256) kr = 256;
                    if (kg > 256) kg = 256;
                    if (kb > 256) kb = 256;
                    if (ka > 256) ka = 256;
                    {
                        uint32_t sr = (s >> 16) & 0xFF, sg = (s >> 8) & 0xFF;
                        uint32_t sb = s & 0xFF, sa = s >> 24;
                        sr = (sr * kr + 128) >> 8;
                        sg = (sg * kg + 128) >> 8;
                        sb = (sb * kb + 128) >> 8;
                        sa = (sa * ka + 128) >> 8;
                        s = (sa << 24) | (sr << 16) | (sg << 8) | sb;
                    }
                }
                dst = (uint32_t *)(c->rt + (size_t)y * (size_t)c->rt_pitch) + x;
                if (c->blend_enable) {
                    *dst = sw_fast_blend(s, *dst, c);
                } else {
                    *dst = s;
                }
                c->stat_pixels++;
                c->stat_fast++;
                for (k = 0; k < 4; k++) cc[k] += cdx[k];
            }
            ufp += dudy;
            vfp += dvdy;
            for (k = 0; k < 4; k++) cfp[k] += cdy[k];
            w0 += w0dy;
            w1 += w1dy;
        }
    }
    return 1;
}

static void sw_ps_detect_blur(const sw_rast_context *c, sw_blur_info *bi)
{
    const uint32_t *code = c->ps_code;
    int len = c->ps_len;
    int pc = 0, cnt = 0;
    int op[48];
    int i;
    static const int wreg[8] = { 1, 0, 2, 3, 4, 5, 6, 7 };
    memset(bi, 0, sizeof(*bi));
    if (code == NULL || len <= 0) {
        return;
    }
    pc = sw_first(code, len);
    while (pc < len && cnt < 48) {
        uint32_t tok = code[pc];
        int o = sw_op(tok);
        int n = sw_len(tok);
        if (o == OP_END) break;
        if (o == OP_DCL || o == OP_DEF || o == OP_DEFI || o == OP_DEFB ||
            o == OP_COMMENT) {
            pc += n;
            continue;
        }
        op[cnt++] = o;
        pc += n;
    }
    if (cnt < 26) {
        return;
    }
    for (i = 0; i < 8; i++) {
        if (op[i] != OP_MOV) return;
        if (op[8 + i] != OP_TEX) return;
    }
    if (op[16] != OP_MUL) return;
    for (i = 0; i < 7; i++) {
        if (op[17 + i] != OP_MAD) return;
    }
    if (cnt == 26 && op[24] == OP_MOV && op[25] == OP_MOV) {
        bi->active = 1;
    } else if (cnt == 32 && op[24] == OP_MUL && op[25] == OP_MAD &&
               op[26] == OP_MAD && op[27] == OP_MUL && op[28] == OP_MAD &&
               op[29] == 2 && op[30] == OP_MOV && op[31] == OP_MOV) {
        bi->active = 2;
    } else {
        return;
    }
    for (i = 0; i < 8; i++) {
        int reg = wreg[i];
        int ch;
        for (ch = 0; ch < 3; ch++) {
            bi->w[i][ch] = (int)(c->ps_const[reg][ch] * 256.0f + 0.5f);
        }
    }
    if (bi->active == 2) {
        /* mul r0.xyz, r0, c9.x  - c9.x broadcast to all three channels */
        bi->k9r = (int)(c->ps_const[9][0] * 256.0f + 0.5f);
        bi->k9g = bi->k9r;
        bi->k9b = bi->k9r;
        bi->k8r = (int)(c->ps_const[8][0] * 256.0f + 0.5f);
        bi->k8g = (int)(c->ps_const[8][1] * 256.0f + 0.5f);
        bi->k8b = (int)(c->ps_const[8][2] * 256.0f + 0.5f);
        bi->k10r = (int)(c->ps_const[10][0] * 255.0f + 0.5f);
        bi->k10g = (int)(c->ps_const[10][1] * 255.0f + 0.5f);
        bi->k10b = (int)(c->ps_const[10][2] * 255.0f + 0.5f);
    }
}

static void sw_fast_quad(sw_rast_context *c, const sw_fast_ps *fp,
                         float xmin, float xmax, float ymin, float ymax,
                         float u0, float v0, float dudx, float dudy,
                         float dvdx, float dvdy,
                         const float vcol[4])
{
    /* half-open pixel ranges: a pixel centre x is covered when
     * xmin <= x < xmax (adjacent quads must not double-shade edges) */
    int x0 = (int)ceilf(xmin), x1 = (int)ceilf(xmax) - 1;
    int y0 = (int)ceilf(ymin), y1 = (int)ceilf(ymax) - 1;
    int x, y;
    const sw_rast_tex *tex = &c->tex[fp->sampler & 7];
    int kind = fp->kind;
    int is_solid = (kind == 1 || kind == 2 || kind == 6);
    int is_mul = (kind == 4 || kind == 5 || kind == 7);
    uint32_t cr = 0, cg = 0, cb = 0, ca = 255;
    int blendmode;
    int tex32;

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->rt_width - 1) x1 = c->rt_width - 1;
    if (y1 > c->rt_height - 1) y1 = c->rt_height - 1;
    if (c->scissor_enable) {
        if (x0 < c->sc_left) x0 = c->sc_left;
        if (y0 < c->sc_top) y0 = c->sc_top;
        if (x1 > c->sc_right - 1) x1 = c->sc_right - 1;
        if (y1 > c->sc_bottom - 1) y1 = c->sc_bottom - 1;
    }
    if (x0 > x1 || y0 > y1) {
        return;
    }
    if (c->bbox_x0 > x0) c->bbox_x0 = x0;
    if (c->bbox_y0 > y0) c->bbox_y0 = y0;
    if (c->bbox_x1 < x1 + 1) c->bbox_x1 = x1 + 1;
    if (c->bbox_y1 < y1 + 1) c->bbox_y1 = y1 + 1;
    /* ---- colours are computed once per quad, never per pixel ---- */
    if (kind == 1 || kind == 4) {
        cr = (uint32_t)(fp->const_rgba[0] * 255.0f + 0.5f);
        cg = (uint32_t)(fp->const_rgba[1] * 255.0f + 0.5f);
        cb = (uint32_t)(fp->const_rgba[2] * 255.0f + 0.5f);
        ca = (uint32_t)(fp->const_rgba[3] * 255.0f + 0.5f);
    } else if (kind == 2 || kind == 5 || kind == 6) {
        cr = (uint32_t)(vcol[0] * 255.0f + 0.5f);
        cg = (uint32_t)(vcol[1] * 255.0f + 0.5f);
        cb = (uint32_t)(vcol[2] * 255.0f + 0.5f);
        ca = (uint32_t)(vcol[3] * 255.0f + 0.5f);
    } else if (kind == 7) {
        cr = (uint32_t)(fp->mul_rgba[0] * 255.0f + 0.5f);
        cg = (uint32_t)(fp->mul_rgba[1] * 255.0f + 0.5f);
        cb = (uint32_t)(fp->mul_rgba[2] * 255.0f + 0.5f);
        ca = (uint32_t)(fp->mul_rgba[3] * 255.0f + 0.5f);
    }
    if (cr > 255) cr = 255;
    if (cg > 255) cg = 255;
    if (cb > 255) cb = 255;
    if (ca > 255) ca = 255;

    blendmode = 0;
    if (c->blend_enable) {
        if (c->blend_op != 1 /* ADD */) {
            blendmode = -1;
        } else if (c->src_blend == 2 && c->dest_blend == 6) {
            blendmode = 1; /* premultiplied: ONE / INVSRCALPHA */
        } else if (c->src_blend == 5 && c->dest_blend == 6) {
            blendmode = 2; /* SRCALPHA / INVSRCALPHA */
        } else {
            blendmode = -1;
        }
    }

    /* ---- solid fill ---- */
    if (is_solid) {
        uint32_t s = (ca << 24) | (cr << 16) | (cg << 8) | cb;
        for (y = y0; y <= y1; y++) {
            uint32_t *dst = (uint32_t *)(c->rt + (size_t)y * (size_t)c->rt_pitch);
            for (x = x0; x <= x1; x++) {
                if (blendmode == 0) {
                    dst[x] = s;
                } else if (blendmode == 1) {
                    if (ca == 255) {
                        dst[x] = s;
                    } else if (ca != 0) {
                        uint32_t d = dst[x];
                        uint32_t ia = 255 - ca;
                        uint32_t r = cr + ((d >> 16 & 0xFF) * ia + 127) / 255;
                        uint32_t g = cg + ((d >> 8 & 0xFF) * ia + 127) / 255;
                        uint32_t b = cb + ((d & 0xFF) * ia + 127) / 255;
                        uint32_t a = ca + ((d >> 24) * ia + 127) / 255;
                        if (r > 255) r = 255;
                        if (g > 255) g = 255;
                        if (b > 255) b = 255;
                        if (a > 255) a = 255;
                        dst[x] = (a << 24) | (r << 16) | (g << 8) | b;
                    }
                } else {
                    dst[x] = sw_fast_blend(s, dst[x], c);
                }
                if (c->color_write_enable != 0xF) {
                    uint32_t m = 0;
                    if (c->color_write_enable & 1) m |= 0x00FF0000u;
                    if (c->color_write_enable & 2) m |= 0x0000FF00u;
                    if (c->color_write_enable & 4) m |= 0x000000FFu;
                    if (c->color_write_enable & 8) m |= 0xFF000000u;
                    dst[x] = (dst[x] & ~m) | (s & m);
                }
                c->stat_pixels++;
            }
        }
        return;
    }

    /* ---- textured ---- */
    tex32 = (tex->format == 21 || tex->format == 22);
    if (tex32 && c->color_write_enable == 0xF && blendmode >= 0 &&
        fabsf(fabsf(dudx) * (float)tex->width - 1.0f) < 1e-3f &&
        fabsf(fabsf(dvdy) * (float)tex->height - 1.0f) < 1e-3f &&
        fabsf(dudy) < 1e-6f && fabsf(dvdx) < 1e-6f) {
        /* 1:1 fast integer scanline path (no float in the inner loop) */
        int stepx = (dudx > 0.0f) ? 1 : -1;
        int aov = fp->alpha_override;
        int xcount = x1 - x0 + 1;
        for (y = y0; y <= y1; y++) {
            float v = v0 + dvdy * ((float)y - ymin);
            int ty = (int)(v * (float)tex->height);
            const uint32_t *srow;
            uint32_t *drow;
            int tx;
            uint32_t *d;
            if (ty < 0 || ty >= tex->height) {
                continue;
            }
            ty = sw_fast_addr_i(tex->addr_v, (int)(v * (float)tex->height),
                                tex->height);
            srow = (const uint32_t *)(tex->data + (size_t)ty * (size_t)tex->pitch);
            drow = (uint32_t *)(c->rt + (size_t)y * (size_t)c->rt_pitch);
            tx = (int)((u0 + dudx * ((float)x0 - xmin)) * (float)tex->width);
            d = drow + x0;
            if (tex->format == 22) {
                for (x = 0; x < xcount; x++, tx += stepx) {
                    uint32_t s;
                    int t2 = tx;
                    if (t2 < 0 || t2 >= tex->width) {
                        t2 = sw_fast_addr_i(tex->addr_u, tx, tex->width);
                    }
                    s = srow[t2] | 0xFF000000u;
                    if (aov >= 0) {
                        s = (s & 0x00FFFFFFu) | ((uint32_t)aov << 24);
                    }
                    if (is_mul) {
                        uint32_t sr = (s >> 16) & 0xFF, sg = (s >> 8) & 0xFF;
                        uint32_t sb = s & 0xFF, sa = s >> 24;
                        sr = (sr * cr + 128) >> 8;
                        sg = (sg * cg + 128) >> 8;
                        sb = (sb * cb + 128) >> 8;
                        sa = (sa * ca + 128) >> 8;
                        s = (sa << 24) | (sr << 16) | (sg << 8) | sb;
                    }
                    if (blendmode == 0) {
                        d[x] = s;
                    } else if (blendmode == 1) {
                        uint32_t sa = s >> 24;
                        if (sa == 255) {
                            d[x] = s;
                        } else if (sa != 0) {
                            uint32_t dv = d[x];
                            uint32_t ia = 255 - sa;
                            uint32_t r = ((s >> 16) & 0xFF) +
                                ((dv >> 16 & 0xFF) * ia + 127) / 255;
                            uint32_t g = ((s >> 8) & 0xFF) +
                                ((dv >> 8 & 0xFF) * ia + 127) / 255;
                            uint32_t b = (s & 0xFF) +
                                ((dv & 0xFF) * ia + 127) / 255;
                            uint32_t a = sa + ((dv >> 24) * ia + 127) / 255;
                            if (r > 255) r = 255;
                            if (g > 255) g = 255;
                            if (b > 255) b = 255;
                            if (a > 255) a = 255;
                            d[x] = (a << 24) | (r << 16) | (g << 8) | b;
                        }
                    } else {
                        d[x] = sw_fast_blend(s, d[x], c);
                    }
                    c->stat_pixels++;
                }
            } else {
                for (x = 0; x < xcount; x++, tx += stepx) {
                    uint32_t s;
                    int t2 = tx;
                    if (t2 < 0 || t2 >= tex->width) {
                        t2 = sw_fast_addr_i(tex->addr_u, tx, tex->width);
                    }
                    s = srow[t2];
                    if (aov >= 0) {
                        s = (s & 0x00FFFFFFu) | ((uint32_t)aov << 24);
                    }
                    if (is_mul) {
                        uint32_t sr = (s >> 16) & 0xFF, sg = (s >> 8) & 0xFF;
                        uint32_t sb = s & 0xFF, sa = s >> 24;
                        sr = (sr * cr + 128) >> 8;
                        sg = (sg * cg + 128) >> 8;
                        sb = (sb * cb + 128) >> 8;
                        sa = (sa * ca + 128) >> 8;
                        s = (sa << 24) | (sr << 16) | (sg << 8) | sb;
                    }
                    if (blendmode == 0) {
                        d[x] = s;
                    } else if (blendmode == 1) {
                        uint32_t sa = s >> 24;
                        if (sa == 255) {
                            d[x] = s;
                        } else if (sa != 0) {
                            uint32_t dv = d[x];
                            uint32_t ia = 255 - sa;
                            uint32_t r = ((s >> 16) & 0xFF) +
                                ((dv >> 16 & 0xFF) * ia + 127) / 255;
                            uint32_t g = ((s >> 8) & 0xFF) +
                                ((dv >> 8 & 0xFF) * ia + 127) / 255;
                            uint32_t b = (s & 0xFF) +
                                ((dv & 0xFF) * ia + 127) / 255;
                            uint32_t a = sa + ((dv >> 24) * ia + 127) / 255;
                            if (r > 255) r = 255;
                            if (g > 255) g = 255;
                            if (b > 255) b = 255;
                            if (a > 255) a = 255;
                            d[x] = (a << 24) | (r << 16) | (g << 8) | b;
                        }
                    } else {
                        d[x] = sw_fast_blend(s, d[x], c);
                    }
                    c->stat_pixels++;
                }
            }
        }
        return;
    }

    /* preview.111: 16.16 fixed-point scaled 32bpp clamp path (9-slice
     * buttons/corners): no float, no fldcw/fistp, no function calls */
    if (tex32 && c->color_write_enable == 0xF && tex->addr_u == 2 &&
        tex->addr_v == 2) {
        int tw = tex->width, th = tex->height;
        int32_t urow = (int32_t)((u0 + dudx * ((float)x0 - xmin)) *
                                 (float)tw * 65536.0f);
        int32_t vrow = (int32_t)((v0 + dvdy * ((float)y0 - ymin)) *
                                 (float)th * 65536.0f);
        int32_t dufp = (int32_t)(dudx * (float)tw * 65536.0f);
        int32_t dvfp = (int32_t)(dvdy * (float)th * 65536.0f);
        int aov = fp->alpha_override;
        for (y = y0; y <= y1; y++, vrow += dvfp) {
            int32_t ufp = urow;
            int sy = vrow >> 16;
            const uint32_t *srow;
            uint32_t *dst;
            if (sy < 0) sy = 0;
            else if (sy >= th) sy = th - 1;
            srow = (const uint32_t *)(tex->data +
                                      (size_t)sy * (size_t)tex->pitch);
            dst = (uint32_t *)(c->rt + (size_t)y * (size_t)c->rt_pitch);
            for (x = x0; x <= x1; x++, ufp += dufp) {
                int sx = ufp >> 16;
                uint32_t s;
                if (sx < 0) sx = 0;
                else if (sx >= tw) sx = tw - 1;
                s = srow[sx];
                if (tex->format == 22) s |= 0xFF000000u;
                if (aov >= 0) s = (s & 0x00FFFFFFu) | ((uint32_t)aov << 24);
                if (is_mul) {
                    uint32_t sr = (s >> 16) & 0xFF, sg = (s >> 8) & 0xFF;
                    uint32_t sb = s & 0xFF, sa = s >> 24;
                    sr = (sr * cr + 128) >> 8;
                    sg = (sg * cg + 128) >> 8;
                    sb = (sb * cb + 128) >> 8;
                    sa = (sa * ca + 128) >> 8;
                    s = (sa << 24) | (sr << 16) | (sg << 8) | sb;
                }
                if (blendmode == 0) {
                    dst[x] = s;
                } else if (blendmode == 1) {
                    uint32_t sa = s >> 24;
                    if (sa == 255) {
                        dst[x] = s;
                    } else if (sa != 0) {
                        uint32_t dv = dst[x];
                        uint32_t ia = 255 - sa;
                        uint32_t r = ((s >> 16) & 0xFF) +
                            ((dv >> 16 & 0xFF) * ia + 127) / 255;
                        uint32_t g = ((s >> 8) & 0xFF) +
                            ((dv >> 8 & 0xFF) * ia + 127) / 255;
                        uint32_t b = (s & 0xFF) +
                            ((dv & 0xFF) * ia + 127) / 255;
                        uint32_t a = sa + ((dv >> 24) * ia + 127) / 255;
                        if (r > 255) r = 255;
                        if (g > 255) g = 255;
                        if (b > 255) b = 255;
                        if (a > 255) a = 255;
                        dst[x] = (a << 24) | (r << 16) | (g << 8) | b;
                    }
                } else {
                    dst[x] = sw_fast_blend(s, dst[x], c);
                }
                c->stat_pixels++;
            }
        }
        return;
    }

    /* ---- scaled / other-format per-pixel path ----
     * preview.110: for an axis aligned quad dvdx == 0, so v (and the source
     * row) is constant along the row - never step v inside the x loop!
     * (stepping v by dvdy per pixel skewed every 9-slice element by 45 deg) */
    for (y = y0; y <= y1; y++) {
        uint32_t *dst = (uint32_t *)(c->rt + (size_t)y * (size_t)c->rt_pitch);
        float v = v0 + dvdy * ((float)y - ymin) + dvdx * ((float)x0 - xmin);
        float u = u0 + dudx * ((float)x0 - xmin) + dudy * ((float)y - ymin);
        for (x = x0; x <= x1; x++, u += dudx) {
            uint32_t s = sw_fast_texel(tex, u, v);
            if (fp->alpha_override >= 0) {
                s = (s & 0x00FFFFFFu) | ((uint32_t)fp->alpha_override << 24);
            }
            if (is_mul) {
                uint32_t sr = (s >> 16) & 0xFF, sg = (s >> 8) & 0xFF;
                uint32_t sb = s & 0xFF, sa = s >> 24;
                sr = (sr * cr + 127) / 255;
                sg = (sg * cg + 127) / 255;
                sb = (sb * cb + 127) / 255;
                sa = (sa * ca + 127) / 255;
                s = (sa << 24) | (sr << 16) | (sg << 8) | sb;
            }
            s = sw_fast_blend(s, dst[x], c);
            if (c->color_write_enable == 0xF) {
                dst[x] = s;
            } else {
                uint32_t m = 0;
                if (c->color_write_enable & 1) m |= 0x00FF0000u;
                if (c->color_write_enable & 2) m |= 0x0000FF00u;
                if (c->color_write_enable & 4) m |= 0x000000FFu;
                if (c->color_write_enable & 8) m |= 0xFF000000u;
                dst[x] = (dst[x] & ~m) | (s & m);
            }
            c->stat_pixels++;
        }
    }
}

static int sw_try_fast_quad(sw_rast_context *c, const sw_fast_ps *fp,
                            const sw_vertex_out *v0, const sw_vertex_out *v1,
                            const sw_vertex_out *v2, const sw_vertex_out *v3,
                            const sw_vertex_out *const q6[6])
{
    const sw_vertex_out *vs[4];
    float sx[4], sy[4];
    float xmin, xmax, ymin, ymax;
    float u[4], vv[4];
    float dudx, dvdy; /* du/dx, dv/dy (affine 2D quad) */
    int i;
    if (fp->kind == 0 || fp->kind == 3 || fp->kind == 4 || fp->kind == 5) {
        /* needs a texture for kinds >= 3 */
    }
    if ((fp->kind >= 3) && (c->tex[fp->sampler & 7].data == NULL ||
                          c->tex[fp->sampler & 7].width <= 0 ||
                          c->tex[fp->sampler & 7].height <= 0)) {
        return 0;
    }
    /* preview.103b: nearest sampling is fine for 1:1 textured quads; the
     * DWM textures are sampled 1:1 so bilinear settings can use the fast
     * integer path too */
    vs[0] = v0; vs[1] = v1; vs[2] = v2; vs[3] = v3;
    for (i = 0; i < 4; i++) {
        if (vs[i]->pos[3] != 1.0f && vs[i]->pos[3] != 0.0f) {
            return 0; /* perspective: use the generic path */
        }
        sw_to_screen(c, vs[i]->pos[0], vs[i]->pos[1], vs[i]->pos[3],
                     &sx[i], &sy[i]);
        u[i] = vs[i]->t[fp->texcoord_idx & 7][0];
        vv[i] = vs[i]->t[fp->texcoord_idx & 7][1];
    }
    xmin = xmax = sx[0];
    ymin = ymax = sy[0];
    for (i = 1; i < 4; i++) {
        if (sx[i] < xmin) xmin = sx[i];
        if (sx[i] > xmax) xmax = sx[i];
        if (sy[i] < ymin) ymin = sy[i];
        if (sy[i] > ymax) ymax = sy[i];
    }
    /* axis-aligned: every vertex must be at one of the two x / two y edges */
    for (i = 0; i < 4; i++) {
        float ex = (fabsf(sx[i] - xmin) < 0.01f) ? xmin :
                   ((fabsf(sx[i] - xmax) < 0.01f) ? xmax : 1e30f);
        float ey = (fabsf(sy[i] - ymin) < 0.01f) ? ymin :
                   ((fabsf(sy[i] - ymax) < 0.01f) ? ymax : 1e30f);
        if (ex > 1e29f || ey > 1e29f) {
            return 0;
        }
    }
    if (xmax - xmin < 0.01f || ymax - ymin < 0.01f) {
        return 0;
    }
    /* affine mapping from the corner vertices */
    {
        float ux, vy2;
        int idx_tl = -1, idx_tr = -1, idx_bl = -1, idx_br = -1;
        int k;
        /* preview.109: identify all four corners explicitly */
        for (i = 0; i < 4; i++) {
            int atx0 = fabsf(sx[i] - xmin) < 0.01f;
            int atx1 = fabsf(sx[i] - xmax) < 0.01f;
            int aty0 = fabsf(sy[i] - ymin) < 0.01f;
            int aty1 = fabsf(sy[i] - ymax) < 0.01f;
            if (atx0 && aty0) idx_tl = i;
            if (atx1 && aty0) idx_tr = i;
            if (atx0 && aty1) idx_bl = i;
            if (atx1 && aty1) idx_br = i;
        }
        if (idx_tl < 0 || idx_tr < 0 || idx_bl < 0 || idx_br < 0) {
            return 0;
        }
        if (idx_tl == idx_tr || idx_tl == idx_bl || idx_tl == idx_br ||
            idx_tr == idx_bl || idx_tr == idx_br || idx_bl == idx_br) {
            return 0;
        }
        /* the two triangles must cover exactly the rectangle */
        if (q6 != NULL) {
            float s6x[6], s6y[6];
            float cross0, cross1, rect2;
            for (k = 0; k < 6; k++) {
                sw_to_screen(c, q6[k]->pos[0], q6[k]->pos[1], q6[k]->pos[3],
                             &s6x[k], &s6y[k]);
            }
            cross0 = (s6x[1] - s6x[0]) * (s6y[2] - s6y[0]) -
                     (s6y[1] - s6y[0]) * (s6x[2] - s6x[0]);
            cross1 = (s6x[4] - s6x[3]) * (s6y[5] - s6y[3]) -
                     (s6y[4] - s6y[3]) * (s6x[5] - s6x[3]);
            rect2 = 2.0f * (xmax - xmin) * (ymax - ymin);
            if (fabsf(fabsf(cross0) + fabsf(cross1) - rect2) >
                0.01f * rect2) {
                return 0;
            }
        }
        /* texture coordinates must be axis aligned and consistent at all
         * four corners (no rotation, no shear, no diagonal UV seam) */
        if (fp->kind >= 3) {
            if (fabsf(u[idx_bl] - u[idx_tl]) >= 1e-4f) return 0;
            if (fabsf(vv[idx_tr] - vv[idx_tl]) >= 1e-4f) return 0;
            if (fabsf(u[idx_br] - u[idx_tr]) >= 1e-4f) return 0;
            if (fabsf(vv[idx_br] - vv[idx_bl]) >= 1e-4f) return 0;
        }
        ux = (u[idx_tr] - u[idx_tl]) / (sx[idx_tr] - sx[idx_tl]);
        vy2 = (vv[idx_bl] - vv[idx_tl]) / (sy[idx_bl] - sy[idx_tl]);
        if (fabsf(ux) < 1e-9f || fabsf(vy2) < 1e-9f) {
            return 0;
        }
        dudx = ux;
        dvdy = vy2;
        {
            float vc[4];
            sw_fast_ps fp2 = *fp;
            if (fp->kind == 7) {
                float m0 = vs[0]->t[fp->mul_t & 7][0];
                int k2;
                for (k2 = 1; k2 < 4; k2++) {
                    if (fabsf(vs[k2]->t[fp->mul_t & 7][0] - m0) > 1e-4f ||
                        fabsf(vs[k2]->t[fp->mul_t & 7][1] - vs[0]->t[fp->mul_t & 7][1]) > 1e-4f ||
                        fabsf(vs[k2]->t[fp->mul_t & 7][2] - vs[0]->t[fp->mul_t & 7][2]) > 1e-4f ||
                        fabsf(vs[k2]->t[fp->mul_t & 7][3] - vs[0]->t[fp->mul_t & 7][3]) > 1e-4f) {
                        return 0; /* per-vertex colour: generic path */
                    }
                }
                memcpy(fp2.mul_rgba, vs[0]->t[fp->mul_t & 7],
                       sizeof(fp2.mul_rgba));
            }
            /* vertex colours must be constant across the quad */
            if (fp->kind == 2 || fp->kind == 5 || fp->kind == 6) {
                for (k = 1; k < 4; k++) {
                    if (fp->kind == 6) {
                        if (fabsf(vs[k]->t[0][0] - vs[0]->t[0][0]) > 1e-4f ||
                            fabsf(vs[k]->t[0][1] - vs[0]->t[0][1]) > 1e-4f ||
                            fabsf(vs[k]->t[0][2] - vs[0]->t[0][2]) > 1e-4f ||
                            fabsf(vs[k]->t[0][3] - vs[0]->t[0][3]) > 1e-4f) {
                            return 0;
                        }
                    } else if (fabsf(vs[k]->d0[0] - vs[0]->d0[0]) > 1e-4f ||
                               fabsf(vs[k]->d0[1] - vs[0]->d0[1]) > 1e-4f ||
                               fabsf(vs[k]->d0[2] - vs[0]->d0[2]) > 1e-4f ||
                               fabsf(vs[k]->d0[3] - vs[0]->d0[3]) > 1e-4f) {
                        return 0;
                    }
                }
            }
            if (fp->kind == 6) {
                /* t0 carries the colour in BGR order -> swap R/B */
                vc[0] = vs[idx_tl]->t[0][2];
                vc[1] = vs[idx_tl]->t[0][1];
                vc[2] = vs[idx_tl]->t[0][0];
                vc[3] = vs[idx_tl]->t[0][3];
            } else {
                memcpy(vc, vs[idx_tl]->d0, sizeof(vc));
            }
            sw_fast_quad(c, &fp2, xmin, xmax, ymin, ymax, u[idx_tl],
                         vv[idx_tl], dudx, 0.0f, 0.0f, dvdy, vc);
        }
    }
    return 1;
}

int sw_rast_draw(sw_rast_context *c, int primitive_type, int primitive_count,
                 const uint32_t *indices, int base_vertex)
{
    int nverts;
    int i;
    sw_vertex_out *vo;
    int ps_class;
    int verts_per_tri = 3;
    int vmax;

    if (c == NULL || c->rt == NULL || c->rt_width <= 0 || c->rt_height <= 0 ||
        primitive_count <= 0) {
        return 0;
    }
    c->bbox_x0 = c->rt_width; c->bbox_y0 = c->rt_height;
    c->bbox_x1 = 0; c->bbox_y1 = 0;
    ps_class = sw_rast_ps_classify(c->ps_code, c->ps_len);
    nverts = primitive_count + 2;
    if (primitive_type == 4) { /* triangle list */
        nverts = primitive_count * 3;
    }
    if (indices != NULL) {
        vmax = 0;
        for (i = 0; i < nverts; i++) {
            int v = (int)indices[i];
            if (v > vmax) vmax = v;
        }
        vmax++;
    } else {
        vmax = nverts;
    }
    if (vmax <= 0) {
        return 0;
    }
    vo = (sw_vertex_out *)calloc((size_t)vmax, sizeof(*vo));
    if (vo == NULL) {
        return -1;
    }
    if (indices != NULL) {
        /* shade each referenced vertex index (relative to base_vertex) */
        for (i = 0; i < nverts; i++) {
            int v = base_vertex + (int)indices[i];
            sw_shade_vertex(c, v, &vo[(int)indices[i]]);
        }
    } else {
        for (i = 0; i < nverts; i++) {
            sw_shade_vertex(c, base_vertex + i, &vo[i]);
        }
    }
    c->stat_draws++;
    (void)verts_per_tri;
    {
        sw_fast_ps fp;
        sw_blur_info bi;
        sw_ps_fast_analyze(c, &fp);
        sw_ps_detect_blur(c, &bi);
        if (bi.active) {
            fp.kind = 0; /* the 8-tap blur shaders use the blur fast path */
        }
        if (sw_rast_no_fast_override) {
            fp.kind = 0;
            bi.active = 0;
        }
        for (i = 0; i < primitive_count; i++) {
            int i0, i1, i2;
            if (primitive_type == 4) {
                i0 = i * 3; i1 = i * 3 + 1; i2 = i * 3 + 2;
            } else if (primitive_type == 5) { /* strip */
                if ((i & 1) == 0) { i0 = i; i1 = i + 1; i2 = i + 2; }
                else { i0 = i + 1; i1 = i; i2 = i + 2; }
            } else if (primitive_type == 6) { /* fan */
                i0 = 0; i1 = i + 1; i2 = i + 2;
            } else {
                break;
            }
            /* preview.104: fast integer quad path for pairs of triangles
             * (TRIANGLELIST) / strips of quads; falls back per triangle */
            if (fp.kind != 0 && (i & 1) == 0 && i + 1 < primitive_count &&
                (primitive_type == 4 || primitive_type == 5)) {
                int j0, j1, j2;
                const sw_vertex_out *q6[6];
                const sw_vertex_out *uq[4];
                int n6 = 0, nq = 0, k, m;
                q6[n6++] = indices ? &vo[(int)indices[i0]] : &vo[i0];
                q6[n6++] = indices ? &vo[(int)indices[i1]] : &vo[i1];
                q6[n6++] = indices ? &vo[(int)indices[i2]] : &vo[i2];
                if (primitive_type == 4) {
                    j0 = (i + 1) * 3;
                    j1 = (i + 1) * 3 + 1;
                    j2 = (i + 1) * 3 + 2;
                } else {
                    int t = i + 1;
                    if ((t & 1) == 0) { j0 = t; j1 = t + 1; j2 = t + 2; }
                    else { j0 = t + 1; j1 = t; j2 = t + 2; }
                }
                q6[n6++] = indices ? &vo[(int)indices[j0]] : &vo[j0];
                q6[n6++] = indices ? &vo[(int)indices[j1]] : &vo[j1];
                q6[n6++] = indices ? &vo[(int)indices[j2]] : &vo[j2];
                        for (k = 0; k < 6; k++) {
                    for (m = 0; m < nq; m++) {
                        if (uq[m] == q6[k]) break;
                    }
                    if (m == nq) {
                        if (nq == 4) {
                            nq = 5; /* 5th unique vertex: not a quad */
                            break;
                        }
                        uq[nq++] = q6[k];
                    }
                }
                if (nq == 4) {
                    /* the two triangles must share exactly the diagonal:
                     * 2 vertices appear twice, 2 appear once */
                    int counts[4] = { 0, 0, 0, 0 };
                    int n2 = 0, n1 = 0;
                    for (k = 0; k < 6; k++) {
                        for (m = 0; m < 4; m++) {
                            if (uq[m] == q6[k]) {
                                counts[m]++;
                                break;
                            }
                        }
                    }
                    for (m = 0; m < 4; m++) {
                        if (counts[m] == 2) n2++;
                        else if (counts[m] == 1) n1++;
                    }
                    if (n2 != 2 || n1 != 2) {
                        nq = 5;
                    }
                }
                if (nq == 4 && sw_try_fast_quad(c, &fp, uq[0], uq[1], uq[2],
                                                uq[3], q6)) {
                    c->stat_triangles += 2;
                    c->stat_fast++;
                    i++;
                    continue;
                }
            }
            if (indices != NULL) {
                sw_raster_triangle(c, &vo[(int)indices[i0]], &vo[(int)indices[i1]],
                                   &vo[(int)indices[i2]], ps_class, &bi);
            } else {
                sw_raster_triangle(c, &vo[i0], &vo[i1], &vo[i2], ps_class, &bi);
            }
        }
    }
    free(vo);
    return 0;
}
