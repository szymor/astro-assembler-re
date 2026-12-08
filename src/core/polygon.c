/*
 * The polygon fillers (stage C, docs/plan.md), in plain C: a polygon of
 * screen points into the 320x200 frame buffer, flat (0x44392c) or blended
 * with the screen through a colour table (0x443d40). The two are the same
 * routine but for what a span puts on the screen. Entries (HAND_STATE in
 * replaced.h); they read the point count from ECX (and the table from EDI) and
 * write no registers.
 *
 * The points are dwords at 0x46ff5c (x in the low word, y in the high one),
 * reached through a list of their byte offsets: the list for n points is at
 * the dword 0x4b45c4 + 4 n (static tables: the offsets of the n points three
 * times over, so that a walk may run past either end). The filler finds the
 * top point (the leftmost of the top ones), decides which way round the
 * points go from the slopes of its two neighbours, and walks down both sides
 * from it, edge by edge, filling the span between them on every row, until a
 * side turns upwards. Positions on the sides are fixed point with 10 bits of
 * fraction. A polygon with a point beyond the right or bottom edge (or left
 * of, or above, the screen, which reads as beyond in unsigned 16 bits) is
 * clipped row by row; any other is drawn as it is.
 *
 * The working values stay in memory as the original leaves them (0x46ff40..,
 * 0x4b3c0c..), as do the table addresses the blended filler patches into its
 * own code.
 */
#include "core.h"
#include "render.h"

#define G_FRAME_BUFFER 0x55c7f4u   /* dwords: the frame and its end */
#define G_FRAME_END    0x55c7f8u
#define G_POINT_LISTS  0x4b45c4u   /* dwords: the offset lists, by point count */
#define G_POINTS       0x46ff5cu   /* dword: the points */
#define G_STEP         0x46ff60u   /* dword: 4 or -4, the walk's direction for side B */
#define G_COLOUR       0x46ff78u   /* dword: the colour (flat), the table row (blended) */
#define G_TOP_TIES     0x46ff46u   /* word: points as high as the top one when it was met, plus 1 */
#define G_OFF_SCREEN   0x46ff40u   /* word: points beyond an edge (high byte; low byte the last) */
#define G_CURSOR_A     0x46ff6cu   /* dwords: the two sides' places in the offset list */
#define G_CURSOR_B     0x46ff70u
#define G_SLOPE_A      0x4b3c0cu   /* dwords: x per row on the current edges (x 0x400) */
#define G_SLOPE_B      0x4b3c10u
#define G_ROWS_A       0x4b3c14u   /* dwords: the current edges' rows (counted down as words) */
#define G_ROWS_B       0x4b3c18u
#define G_TABLES       0x46ffd8u   /* dwords: colour tables, picked by the caller's EDI */
#define SCREEN_W 320
#define SCREEN_H 200

typedef struct { bool remap; uint32_t value; } poly_ink;   /* colour, or table address */

/* IDIV of the sign-extended a: dividing by 0 traps; the quotient keeps its low
 * 32 bits, as in the generated code. */
static uint32_t idiv(uint32_t a, uint32_t b)
{
    if (!b) rt_divide_error();
    return (uint32_t)((int64_t)(int32_t)a / (int32_t)b);
}
/* The point an offset list entry refers to, and its coordinates. */
static uint32_t point(uint32_t entry) { return rd32(entry) + rd32(G_POINTS); }
static int32_t px(uint32_t p) { return (int16_t)rd16(p); }
static int32_t py(uint32_t p) { return (int16_t)rd16(p + 2); }

/* One span of n > 0 pixels at dst. */
static void span(const poly_ink *k, uint32_t colour, uint32_t dst, uint32_t n)
{
    if (k->remap) {                  /* the table row is the colour's upper bytes, the column the screen */
        for (uint32_t i = 0; i < n; i++)
            wr8(dst + i, rd8((colour & 0xffffff00u | rd8(dst + i)) + k->value));
        return;
    }
    if (n >= 10) {                   /* REP STOSB / STOSD: the low byte up to a 4-aligned */
        const uint32_t head = (4 - dst) & 3;            /* address, whole dwords, the low byte again */
        fill_bytes(dst, (uint8_t)colour, head);
        dst += head;
        n -= head;
        fill_dwords(dst, colour, n >> 2);
        dst += n & ~3u;
        n &= 3;
    }
    fill_bytes(dst, (uint8_t)colour, n);
}

/* From the list entry at *cursor, the next edge that is not level, walking by
 * `step`; *cursor is left at its end and *rows gets its rows. Unless it goes
 * up and `may_end` is set, its rows and x per row are stored at rows_at and
 * slope_at. Returns its start (x 0x400). */
static uint32_t next_edge(uint32_t *cursor, int32_t step, uint32_t rows_at, uint32_t slope_at, bool may_end,
                          int32_t *rows)
{
    int32_t x, dy;
    uint32_t q;
    do {
        const uint32_t p = point(*cursor);
        x = px(p);
        *cursor += (uint32_t)step;
        q = point(*cursor);
        dy = py(q) - py(p);
    } while (!dy);
    *rows = dy;
    if (may_end && dy < 0) return 0;
    wr32(rows_at, (uint32_t)dy);
    wr32(slope_at, idiv((uint32_t)(px(q) - x) << 10, (uint32_t)dy));
    return (uint32_t)x << 10;
}
/* A side's next edge once its current one has run out (side A walks against
 * the step, side B with it); false if the side turns upwards: the polygon is
 * done. */
static bool advance(bool side_b, uint32_t *x)
{
    const uint32_t at = side_b ? G_CURSOR_B : G_CURSOR_A;
    const int32_t step = (int32_t)rd32(G_STEP);
    uint32_t cursor = rd32(at);
    int32_t rows;
    const uint32_t start = next_edge(&cursor, side_b ? step : -step, side_b ? G_ROWS_B : G_ROWS_A,
                                     side_b ? G_SLOPE_B : G_SLOPE_A, true, &rows);
    if (rows < 0) return false;
    wr32(at, cursor);
    *x = start + 0x200;
    return true;
}
/* DEC word [rows]: true when it reaches 0. */
static bool count_down(uint32_t rows_at)
{
    const uint16_t left = (uint16_t)(rd16(rows_at) - 1);
    wr16(rows_at, left);
    return !left;
}

static void polygon(const poly_ink *k, uint32_t count_reg)
{
    const uint32_t list = rd32(G_POINT_LISTS + count_reg * 4);
    const uint16_t count = (uint16_t)count_reg;

    /* The top point; 16-bit comparisons, signed for the order, unsigned for
     * the screen edges. */
    uint16_t top_y = 0x7fff, top_x = 0x7fff;
    uint8_t last_out = 0, any_out = 0;
    wr16(G_TOP_TIES, 1);
    uint32_t cursor = list;
    uint16_t n = count;
    do {
        const uint32_t p = rd32(cursor) + rd32(G_POINTS);
        cursor += 4;
        const uint16_t x = rd16(p), y = rd16(p + 2);
        last_out = x > SCREEN_W;
        any_out |= last_out;
        last_out = y > SCREEN_H;
        any_out |= last_out;
        bool take = false;
        if ((int16_t)top_y >= (int16_t)y) {
            if (top_y != y) {
                take = true;
            } else {
                wr16(G_TOP_TIES, (uint16_t)(rd16(G_TOP_TIES) + 1));
                take = (int16_t)top_x > (int16_t)x;
            }
        }
        if (take) {
            wr32(G_CURSOR_A, cursor);
            top_y = y;
            top_x = x;
        }
    } while (--n);
    if (count == rd16(G_TOP_TIES)) return;            /* all on one row */
    wr32(G_CURSOR_A, rd32(G_CURSOR_A) - 4);
    wr16(G_OFF_SCREEN, (uint16_t)(any_out << 8 | last_out));

    const uint32_t top = rd32(G_CURSOR_A), tp_at = point(top);
    const int32_t y = py(tp_at);
    if (y >= SCREEN_H) return;
    uint32_t row = (uint32_t)y * SCREEN_W + rd32(G_FRAME_BUFFER);

    /* The direction: by the neighbours' x if either is level with the top
     * point or they lie on opposite sides of it, else by their slopes. */
    {
        const uint32_t tp = rd32(tp_at), prev = rd32(point(top - 4)), next = rd32(point(top + 4));
        int32_t a = (int16_t)next, b = (int16_t)prev;
        const uint16_t dx_prev = (uint16_t)(prev - tp), dx_next = (uint16_t)(next - tp);
        if (dx_prev && dx_next && !((dx_prev ^ dx_next) & 0x8000)) {
            const uint32_t slope_prev = idiv((prev & 0xffff0000u) - (tp & 0xffff0000u), (uint32_t)(int16_t)dx_prev);
            const uint32_t slope_next = idiv((next & 0xffff0000u) - (tp & 0xffff0000u), (uint32_t)(int16_t)dx_next);
            a = (int32_t)slope_prev;
            b = (int32_t)slope_next;
        }
        wr32(G_STEP, b <= a ? 4u : (uint32_t)-4);
    }

    /* The first edge of each side. */
    const int32_t step = (int32_t)rd32(G_STEP);
    uint32_t cur_a = top, cur_b = top;
    int32_t rows;
    uint32_t xa = next_edge(&cur_a, -step, G_ROWS_A, G_SLOPE_A, false, &rows);
    uint32_t xb = next_edge(&cur_b, step, G_ROWS_B, G_SLOPE_B, false, &rows) + 0x200;
    xa += 0x200;
    wr32(G_CURSOR_A, cur_a);
    wr32(G_CURSOR_B, cur_b);
    const uint32_t colour = rd32(G_COLOUR);

    if (!rd16(G_OFF_SCREEN)) {
        for (;;) {
            const int32_t l = (int32_t)xa >> 10, n_px = ((int32_t)xb >> 10) - l;
            if (n_px > 0) span(k, colour, row + (uint32_t)l, (uint32_t)n_px);
            xa += rd32(G_SLOPE_A);
            xb += rd32(G_SLOPE_B);
            row += SCREEN_W;
            if (count_down(G_ROWS_B) && !advance(true, &xb)) return;
            if (count_down(G_ROWS_A) && !advance(false, &xa)) return;
        }
    }
    for (;;) {                                        /* clipped: rows above the screen skipped, */
        if (row >= rd32(G_FRAME_BUFFER)) {            /* spans cut at x 0 and 320 */
            const int32_t r = (int32_t)xb < 0x50200 ? (int32_t)xb : 0x50200;
            const int32_t l = (int32_t)xa > 0x200 ? (int32_t)xa : 0x200;
            const int32_t n_px = (r >> 10) - (l >> 10);
            if (n_px > 0) span(k, colour, row + (uint32_t)(l >> 10), (uint32_t)n_px);
        }
        xa += rd32(G_SLOPE_A);
        xb += rd32(G_SLOPE_B);
        if (count_down(G_ROWS_A) && !advance(false, &xa)) return;
        if (count_down(G_ROWS_B) && !advance(true, &xb)) return;
        row += SCREEN_W;
        if (row >= rd32(G_FRAME_END)) return;
    }
}

void polygon_fill(uint32_t count)
{
    const poly_ink k = {false, 0};
    polygon(&k, count);
}

void polygon_blend(uint32_t select, uint32_t count)
{
    const uint32_t table = rd32(select + G_TABLES);
    wr32(0x443f22u, table);
    wr32(0x444042u, table);
    const poly_ink k = {true, table};
    polygon(&k, count);
}

/* 0x44392c: the polygon of CX points, filled with the colour at 0x46ff78. */
HAND_FN(44392c)
{
    polygon_fill(ECX);
    x86_ret();
}

/* 0x443d40: the polygon of CX points, every pixel blended through the colour
 * table at the dword 0x46ffd8 + EDI, row (0x46ff78 >> 8). The original
 * patches the table's address into two instructions of its own code
 * (0x443f22 and 0x444042), first thing. */
HAND_FN(443d40)
{
    polygon_blend(EDI, ECX);
    x86_ret();
}
