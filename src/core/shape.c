/*
 * The scaled span shapes (stage C, docs/plan.md), in plain C: Render_SpanShape
 * (0x44413a, HAND_STATE), a shape made of horizontal spans, scaled and
 * blended with the screen through a colour table, for the effects that
 * 0x415f5b steps and draws. Its arguments are the eight dwords at 0x4b3b80
 * and the table at 0x46ff6c; it writes no registers.
 *
 * The shape (at the arena offset 0x4b3b80, + 8) has one entry per source row:
 * a span count and the address of its spans, two dwords each (right, left).
 * Positions are 16.16 fixed point: the source is scaled by 0x4b3b84 into the
 * screen, and each screen row takes the source row under it. A shape
 * entirely within the screen is drawn as it is; any other is cut at the
 * edges row by row, and a span reaching right of x 319 ends the row.
 *
 * The working values stay in memory as the original leaves them (0x46ff5c..),
 * as does the scale it patches into four instructions of its own code.
 */
#include "core.h"

#define G_FRAME_BUFFER 0x55c7f4u
#define G_SHAPE        0x4b3b80u   /* dword: the shape's offset in the arena */
#define G_SCALE        0x4b3b84u   /* dword: the scale (0x10000 = 1) */
#define G_ORIGIN_X     0x4b3b88u   /* dwords: the top left relative to the position, unscaled */
#define G_ORIGIN_Y     0x4b3b8cu
#define G_SIZE_X       0x4b3b90u   /* dwords: the size, unscaled */
#define G_SIZE_Y       0x4b3b94u
#define G_POS_X        0x4b3b98u   /* dwords: the position on the screen (16.16) */
#define G_POS_Y        0x4b3b9cu
#define G_ROW_STEP     0x46ff5cu   /* dword: source rows per screen row (16.16) */
#define G_LINE         0x46ff64u   /* dword: the current screen row's start */
#define G_ROWS_LEFT    0x46ff70u   /* dword: screen rows still to draw */
#define G_ENTRIES      0x46ff68u   /* dword: the shape's row entries */
#define G_TABLE        0x46ff6cu   /* dword: the colour table's row (its low byte replaced by the pixel) */
#define P_DISP_INSIDE  0x444289u   /* dwords: the blending instructions' displacements */
#define P_DISP_CLIPPED 0x444384u
#define SCREEN_W 320
#define SCREEN_H 200

static uint32_t imul(uint32_t a, uint32_t b) { return (uint32_t)((int64_t)(int32_t)a * (int32_t)b); }
static uint32_t sar(uint32_t a, unsigned n) { return (uint32_t)((int32_t)a >> n); }
/* ADD's signed overflow: SAR by 16 leaves OF as the ADD before it set it. */
static bool add_overflows(uint32_t a, uint32_t b) { return ((a ^ (a + b)) & (b ^ (a + b)) & 0x80000000u) != 0; }

/* One span of n > 0 pixels at dst, blended through the table: the byte at
 * the table's upper bytes and the pixel, plus the displacement 0x4096a0 sets
 * in the blending instruction (`disp_at`, one per path). */
static void span(uint32_t dst, uint32_t n, uint32_t disp_at)
{
    const uint32_t row = rd32(G_TABLE) & 0xffffff00u, disp = rd32(disp_at);
    for (uint32_t i = 0; i < n; i++) wr8(dst + i, rd8((row | rd8(dst + i)) + disp));
}

/* The source row under the screen row: its span count and spans. */
static uint32_t row_entry(uint32_t v, uint32_t *spans)
{
    const uint32_t entry = (sar(v, 13) & ~7u) + rd32(G_ENTRIES);
    const uint32_t count = rd32(entry);
    if (count) *spans = rd32(entry + 4);
    return count;
}

static void span_shape(void)
{
    const uint32_t scale = rd32(G_SCALE);
    uint32_t x = (uint32_t)(((int64_t)(int32_t)rd32(G_ORIGIN_X) * (int32_t)scale) >> 16);   /* SHRD 16 */
    uint32_t y = (uint32_t)(((int64_t)(int32_t)rd32(G_ORIGIN_Y) * (int32_t)scale) >> 16);
    const uint32_t w = imul(rd32(G_SIZE_X), scale);
    uint32_t h = imul(rd32(G_SIZE_Y), scale);
    wr32(0x44425eu, scale);
    wr32(0x444265u, scale);
    wr32(0x44433eu, scale);
    wr32(0x444345u, scale);
    x += rd32(G_POS_X);
    y += rd32(G_POS_Y);

    /* Entirely beyond the right or bottom edge, or left of or above the
     * screen (the true signed values compared): nothing. */
    if ((int32_t)x >= SCREEN_W << 16 || (int32_t)y >= SCREEN_H << 16) return;
    if ((int64_t)(int32_t)x + (int32_t)w < 0 || (int64_t)(int32_t)y + (int32_t)h < 0) return;
    const bool inside = (int32_t)x >= 0 && (int32_t)y >= 0 && (int32_t)(x + w) < SCREEN_W << 16 &&
                        (int32_t)(y + h) < SCREEN_H << 16;

    /* IDIV of (height:0) by the scaled height: the source step per row. */
    if (!h) rt_divide_error();
    wr32(G_ROW_STEP, (uint32_t)(((int64_t)(int32_t)rd32(G_SIZE_Y) * 0x100000000ll) / (int32_t)h));
    const bool of = add_overflows(h, 0x8000);
    h = sar(h + 0x8000, 16);                          /* rows, rounded; JLE with ADD's OF */
    if (!h || ((int32_t)h < 0) != of) return;

    uint32_t v = (uint32_t)-(int32_t)(y & 0xffff);    /* the source row: the fraction above the first */
    int32_t top = (int32_t)y >> 16;
    if (inside) {
        wr32(G_ROWS_LEFT, h);
        x += 0x8000;
        wr32(G_LINE, imul((uint32_t)top, SCREEN_W) + rd32(G_FRAME_BUFFER));
        v += 0x8000;
        wr32(G_ENTRIES, rd32(G_SHAPE) + rd32(G_ARENA_BASE) + 8);
        do {
            uint32_t spans, count = row_entry(v, &spans);
            while (count) {
                const uint32_t r = sar(imul(rd32(spans), scale) + x, 16);
                const uint32_t l = sar(imul(rd32(spans + 4), scale) + x, 16);
                spans += 8;
                const int32_t n = (int32_t)(r - l);
                if (n > 0) span(l + rd32(G_LINE), (uint32_t)n, P_DISP_INSIDE);
                count--;
            }
            v += rd32(G_ROW_STEP);
            wr32(G_LINE, rd32(G_LINE) + SCREEN_W);
            wr32(G_ROWS_LEFT, rd32(G_ROWS_LEFT) - 1);
        } while (rd32(G_ROWS_LEFT));
        return;
    }

    if (top < 0) {                                    /* rows above the screen: skipped */
        h += (uint32_t)top;
        v -= imul((uint32_t)top, rd32(G_ROW_STEP));
        top = 0;
    }
    if ((int32_t)((uint32_t)top + h) > SCREEN_H) h = (uint32_t)(SCREEN_H - top);   /* and below it */
    wr32(G_ROWS_LEFT, h);
    wr32(G_LINE, imul((uint32_t)top, SCREEN_W) + rd32(G_FRAME_BUFFER));
    v += 0x8000;
    x += 0x8000;
    wr32(G_ENTRIES, rd32(G_SHAPE) + rd32(G_ARENA_BASE) + 8);
    do {
        uint32_t spans, count = row_entry(v, &spans);
        while (count) {
            const uint32_t r16 = imul(rd32(spans), scale) + x, l16 = imul(rd32(spans + 4), scale) + x;
            const bool of8 = add_overflows(spans, 8);    /* OF of ADD ESI, 8, kept by the SARs */
            spans += 8;
            int32_t r = (int32_t)sar(r16, 16);
            if ((r < 0) != of8) { count--; continue; }  /* JL: right of the span left of the screen */
            int32_t l = (int32_t)sar(l16, 16);
            if ((l < 0) != of8) l = 0;                    /* JGE */
            if (r > SCREEN_W - 1) r = SCREEN_W - 1;
            if (l > SCREEN_W - 1) break;                  /* the rest of the row is off the screen */
            const int32_t n = (int32_t)((uint32_t)r - (uint32_t)l);
            if (n > 0) span((uint32_t)l + rd32(G_LINE), (uint32_t)n, P_DISP_CLIPPED);
            count--;
        }
        v += rd32(G_ROW_STEP);
        wr32(G_LINE, rd32(G_LINE) + SCREEN_W);
        wr32(G_ROWS_LEFT, rd32(G_ROWS_LEFT) - 1);
    } while (rd32(G_ROWS_LEFT));
}

/* Render_SpanShape (0x44413a). */
HAND_FN(44413a)
{
    span_shape();
    x86_ret();
}
