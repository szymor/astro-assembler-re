/*
 * The affine texture mapper (stage C, docs/plan.md), in plain C: a rotated,
 * scaled, colour-keyed (0 = clear) texture into the 320x200 frame buffer.
 *
 * Entries: Render_TextureAffine (0x442ecc, HAND_STATE), which draws with the
 * transform its caller left at 0x4b3bb4..; Render_TextureCentred (0x442e98,
 * HAND_STATE), which first centres the texture and then runs into
 * 0x442ecc; and Math_AngleToTable (0x442f91, register-exact), the conversion
 * of a game angle into a table offset, which other routines call too. The set-up
 * 0x442fa8 is internal here.
 *
 * The original computes the steps into memory temporaries the discs use as
 * well (0x46ff5c..), and patches its inner loop's shift, texture and steps
 * into its own code (0x442f58..); both are written the same way, as the
 * game state includes them. A transform entirely off the screen draws
 * nothing (the set-up drops its caller's return address).
 */
#include "core.h"
#include "render.h"

#define G_FRAME_BUFFER 0x55c7f4u
#define G_TEX_X        0x4b3bb4u  /* dwords: the quad's top left on the screen, */
#define G_TEX_Y        0x4b3bb8u  /* clipped to the screen by the set-up */
#define G_TEX_SUB_X    0x4b3bbcu  /* dwords: a further offset on the screen (/ 0x4000) */
#define G_TEX_SUB_Y    0x4b3bc0u
#define G_TEX_REACH_U  0x4b3bc4u  /* dwords: the texture coordinates the quad's corner */
#define G_TEX_REACH_V  0x4b3bc8u  /* reaches from its centre (x 0x2d41 = 0x4000/sqrt 2) */
#define G_TEX_SHIFT_U  0x4b3bccu  /* dwords: added to the centre's u and v */
#define G_TEX_SHIFT_V  0x4b3bd0u
#define G_TEX_W        0x4b3bd4u  /* dwords: the quad's width and height on the screen */
#define G_TEX_H        0x4b3bd8u
#define G_TEX_HALF_U   0x4b3bdcu  /* dwords: the texture's half size (0x442e98) */
#define G_TEX_HALF_V   0x4b3be0u
#define G_TEX_PITCH    0x4b3be4u  /* dword: the texture's width, a power of two */
#define G_TEX_DATA     0x4b3be8u  /* dword: the texture */
#define G_TEX_ZOOM     0x4b3becu  /* dword: the zoom (0x4000 = 1) */
#define G_TEX_U        0x4b3bf0u  /* dwords: the first pixel's u (shifted) and v (16.16, */
#define G_TEX_V        0x4b3bf4u  /* halves swapped), */
#define G_TEX_ROW_V    0x4b3bf8u  /* and the steps from one row to the next */
#define G_TEX_ROW_U    0x4b3bfcu
#define G_ROW_V        0x46ff5cu  /* dwords: the steps (/ 0x4000) per row */
#define G_ROW_U        0x46ff64u
#define G_COL_V        0x46ff68u  /* and per column */
#define G_COL_U        0x46ff6cu
#define G_U_SHIFT      0x46ffa8u  /* byte: the shift that scales u */
#define P_TEXEL_SHIFT  0x442f58u  /* the inner loop's patched fields: the SHLD count, */
#define P_TEXTURE      0x442f5bu  /* the texture, */
#define P_COL_U        0x442f65u  /* the steps per pixel, */
#define P_COL_V        0x442f6cu
#define P_ROW_SKIP     0x442f7au  /* the frame from a row's end to the next one's start, */
#define P_ROW_U        0x442f80u  /* and the steps per row */
#define P_ROW_V        0x442f86u
#define SCREEN_W 320
#define SCREEN_H 200

/* IMUL r32: the low 32 bits of the signed product. */
static uint32_t imul(uint32_t a, uint32_t b) { return (uint32_t)((int64_t)(int32_t)a * (int32_t)b); }
static uint32_t sar(uint32_t a, unsigned n) { return (uint32_t)((int32_t)a >> n); }
/* (a * b + round) >> n, the products' low 32 bits, shifted arithmetically. */
static uint32_t mul_round(uint32_t a, uint32_t b, unsigned n) { return sar(imul(a, b) + (1u << (n - 1)), n); }
/* IDIV of the sign-extended a: dividing by 0 traps; the quotient keeps its low
 * 32 bits, as in the generated code. */
static uint32_t idiv(uint32_t a, uint32_t b)
{
    if (!b) rt_divide_error();
    return (uint32_t)((int64_t)(int32_t)a / (int32_t)b);
}
/* A 16.16 value with its halves swapped: SHL 2 and ROL 16 of a value / 0x4000. */
static uint32_t swapped(uint32_t v) { v <<= 2; return v << 16 | v >> 16; }
/* BSF of the texture's width; 0 for no bit set, as in the generated code. */
static uint32_t pitch_bits(void)
{
    const uint32_t w = rd32(G_TEX_PITCH);
    uint32_t i = 0;
    if (w) while (!((w >> i) & 1)) i++;
    return i;
}

/* Math_AngleToTable (0x442f91): angle a (0xb40 a full turn, 0xca4 at 0)
 * into the offset of its entry in the sine table. */
static uint32_t angle_to_table(uint32_t a)
{
    a = 0xca4 - a;
    return (int32_t)a >= 0xb40 ? a - 0xb40 : a;
}

/*
 * 0x442fa8: the steps per pixel and per row from the angle, the zoom and the
 * quad's size, and the texture coordinates of its (clipped) first pixel.
 * Returns false if the quad is off the screen; *col_u and *col_v get the steps
 * per pixel.
 */
static bool texture_setup(uint32_t angle, uint32_t *col_u, uint32_t *col_v)
{
    const uint32_t entry = angle + rd32(G_ARENA_BASE);
    const uint32_t c = (uint32_t)(int16_t)rd16(entry + 0x1f4f74u), s = (uint32_t)(int16_t)rd16(entry + 0x1f4f76u);

    /* The size across the screen, zoomed, and the same on the screen's
     * vertical, whose pixels are 5/6 as high (0x1aaa / 0x2000). */
    uint32_t across = idiv(rd32(G_TEX_REACH_U), rd32(G_TEX_W)) - 0x2d41;
    across = mul_round(across, rd32(G_TEX_ZOOM), 14) + 0x2d41;
    across = mul_round(across, rd32(G_TEX_W), 4);
    const uint32_t down = mul_round(across, 0x1aaa, 13);
    const uint32_t ca = mul_round(c, across, 10), sa = mul_round(s, across, 10);
    const uint32_t cd = mul_round(c, down, 10), sd = mul_round(s, down, 10);

    const uint32_t row_v = idiv(sd + cd, rd32(G_TEX_H)), row_u = idiv(ca - sa, rd32(G_TEX_H));
    const uint32_t col_v_ = idiv(cd - sd, rd32(G_TEX_W)), col_u_ = idiv(sa + ca, rd32(G_TEX_W));
    wr32(G_ROW_V, row_v);
    wr32(G_ROW_U, row_u);
    wr32(G_COL_V, col_v_);
    wr32(G_COL_U, col_u_);
    wr32(G_TEX_ROW_V, swapped(row_v));
    const uint8_t shift = (uint8_t)(18 - pitch_bits());   /* 16-bit arithmetic on CX; CL kept */
    wr8(G_U_SHIFT, shift);
    wr32(G_TEX_ROW_U, row_u << (shift & 31));
    *col_v = swapped(col_v_);
    *col_u = col_u_ << (shift & 31);

    /* The top left corner's texture coordinates (/ 0x4000), from the centre. */
    uint32_t v = rd32(G_TEX_REACH_V) - sd + rd32(G_TEX_SHIFT_V);
    uint32_t u = rd32(G_TEX_REACH_U) - ca + rd32(G_TEX_SHIFT_U);
    v -= sar(imul(rd32(G_TEX_SUB_Y), row_v), 14);
    u -= sar(imul(rd32(G_TEX_SUB_Y), row_u), 14);
    v += sar(imul(rd32(G_TEX_SUB_X), col_v_), 14);
    u -= sar(imul(rd32(G_TEX_SUB_X), col_u_), 14);

    /* Clipping, the true signed values compared: below and above the screen,
     * then right and left of it. */
    const int32_t y = (int32_t)rd32(G_TEX_Y);
    if ((int64_t)SCREEN_H - y <= 0) return false;
    if ((int64_t)SCREEN_H - y < (int32_t)rd32(G_TEX_H)) wr32(G_TEX_H, (uint32_t)(SCREEN_H - y));
    if (y < 0) {
        const int64_t h = (int64_t)y + (int32_t)rd32(G_TEX_H);
        if (h <= 0) return false;
        wr32(G_TEX_H, (uint32_t)h);
        wr32(G_TEX_Y, 0);
        v -= imul((uint32_t)y, row_v);
        u -= imul((uint32_t)y, row_u);
    }
    const int32_t x = (int32_t)rd32(G_TEX_X);
    if ((int64_t)SCREEN_W - x <= 0) return false;
    if ((int64_t)SCREEN_W - x < (int32_t)rd32(G_TEX_W)) wr32(G_TEX_W, (uint32_t)(SCREEN_W - x));
    if (x < 0) {
        const int64_t w = (int64_t)x + (int32_t)rd32(G_TEX_W);
        if (w <= 0) return false;
        wr32(G_TEX_W, (uint32_t)w);
        wr32(G_TEX_X, 0);
        v += imul((uint32_t)x, col_v_);
        u -= imul((uint32_t)x, col_u_);
    }
    wr32(G_TEX_V, swapped(v));
    wr32(G_TEX_U, u << (rd8(G_U_SHIFT) & 31));
    return true;
}

/*
 * The drawing loop. u (EDX) is scaled so that its top bits are the texel's
 * column, v (ECX) is 16.16 with its halves swapped, so that its low word is
 * the texel's row and its fraction carries into it. The texel's offset is the
 * row shifted up by the texture's width, the column shifted in (SHLD); the
 * offset register keeps its upper half from the pixel before. Rows and
 * columns are counted down to zero.
 */
static void texture_draw(uint32_t col_u, uint32_t col_v)
{
    const uint32_t texel_shift = pitch_bits() & 31, texture = rd32(G_TEX_DATA);
    const uint32_t row_skip = SCREEN_W - rd32(G_TEX_W);
    const uint32_t row_u = rd32(G_TEX_ROW_U), row_v = rd32(G_TEX_ROW_V);
    wr8(P_TEXEL_SHIFT, (uint8_t)texel_shift);
    wr32(P_TEXTURE, texture);
    wr32(P_COL_U, col_u);
    wr32(P_COL_V, col_v);
    wr32(P_ROW_SKIP, row_skip);
    wr32(P_ROW_U, row_u);
    wr32(P_ROW_V, row_v);

    uint32_t dst = imul(rd32(G_TEX_Y), SCREEN_W) + rd32(G_TEX_X) + rd32(G_FRAME_BUFFER);
    uint32_t u = rd32(G_TEX_U), v = rd32(G_TEX_V), offset = 0, rows = rd32(G_TEX_H);
    do {
        uint32_t pu = u, pv = v, cols = rd32(G_TEX_W);
        do {
            offset = (offset & 0xffff0000u) | (pv & 0xffff);
            if (texel_shift) offset = offset << texel_shift | pu >> (32 - texel_shift);
            const uint8_t texel = rd8(offset + texture);
            if (texel) wr8(dst, texel);
            pu += col_u;
            dst++;
            const uint32_t borrow = pv < col_v;   /* SUB, then SBB 0 */
            pv = pv - col_v - borrow;
        } while (--cols);
        dst += row_skip;
        u += row_u;
        const uint32_t carry = v + row_v < v;     /* ADD, then ADC 0 */
        v = v + row_v + carry;
    } while (--rows);
}

static void texture_affine(uint32_t angle)
{
    uint32_t col_u, col_v;
    if (texture_setup(angle_to_table(angle), &col_u, &col_v)) texture_draw(col_u, col_v);
}

/* Render_TextureAffine (0x442ecc): the angle in ESI. */
HAND_FN(442ecc)
{
    texture_affine(ESI);
    x86_ret();
}

/* Render_TextureCentred (0x442e98): the texture's centre at the quad's
 * centre, no offsets; then as 0x442ecc. */
void texture_centred(uint32_t angle)
{
    wr32(G_TEX_REACH_U, imul(rd32(G_TEX_HALF_U), 0x2d41));
    wr32(G_TEX_REACH_V, imul(rd32(G_TEX_HALF_V), 0x2d41));
    wr32(G_TEX_SHIFT_U, 0);
    wr32(G_TEX_SHIFT_V, 0);
    wr32(G_TEX_SUB_Y, 0);
    wr32(G_TEX_SUB_X, 0);
    texture_affine(angle);
}

HAND_FN(442e98)
{
    texture_centred(ESI);
    x86_ret();
}

/* Math_AngleToTable (0x442f91), register-exact: ESI in and out; the flags
 * of the last CMP or SUB. */
HAND_FN(442f91)
{
    uint32_t a = neg32(sub32(ESI, 0xca4));
    (void)sub32(a, 0xb40);
    if (cond_ge()) a = sub32(a, 0xb40);
    WR_REG(R_ESI, 4, a);
    x86_ret();
}
