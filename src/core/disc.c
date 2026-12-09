/*
 * Filled discs and rings (stage C, docs/plan.md), in plain C: the explosion
 * and shield effects. The entries (HAND_STATE in replaced.h) read their
 * arguments from the registers and write none:
 *
 *   0x4428cb  a disc in two colours (an edge pixel at each end of a line)
 *   0x442b14  a disc blended with the screen through a colour table
 *   0x442c57  a ring (outer and inner radius) blended the same way, line
 *             segments drawn by 0x442e3d (internal here)
 *
 * A disc of radius r around (0x46ff78, EBP) is drawn as r line pairs, from the
 * top and bottom rows inwards, each line mirrored about the centre row. A
 * line's half width comes from an angle that steps from about 0x4000 (the
 * top) by 0x4000 / r per line: a table in the arena turns the angle into a
 * cosine (0..0xffff) and the scale at 0x46ff5c (the ring's inner circle: at
 * 0x46ff64) turns that into pixels, rounded, in 14-bit fixed point. Lines are
 * clipped to the screen; the original works with signed 32-bit comparisons,
 * mostly of true sums (JL, JLE, JGE), sometimes of the wrapped sign (JS),
 * kept apart below. Its working values live in memory (0x46ff3c-0x46ff7c,
 * 0x46ffa4), where they stay as the original leaves them, also when it
 * returns halfway (a line at row 200 or below ends the drawing).
 */
#include "core.h"
#include "render.h"

#define G_FRAME_BUFFER 0x55c7f4u     /* dword: address of the 320x200 frame */
#define G_CENTRE_X     0x46ff78u     /* dword: the centre's x */
#define G_SCALE        0x46ff5cu     /* dword: radius scale of the (outer) circle */
#define G_INNER_SCALE  0x46ff64u     /* dword: the ring's inner circle (the discs use it as a line pointer) */
#define G_COLOURS      0x46ff74u     /* dword: edge colour (byte 0), fill colour (byte 1), bytes 2-3 */
#define G_STEP         0x46ff60u     /* dword: the disc's angle step */
#define G_ANGLE        0x46ff7cu     /* dword: the disc's angle */
#define G_LINE         0x46ff64u     /* dword: the discs' top line, as a frame offset */
#define G_MIRROR_ROWS  0x46ff6cu     /* dword: rows from the top line to the bottom one */
#define G_MIRROR_BYTES 0x46ff68u     /* dword: the same in bytes */
#define G_LAST_WIDTH   0x46ff70u     /* dword: the two-colour disc's last line width */
#define G_LINES_LEFT   0x46ffa4u     /* word: line pairs still to draw (discs) */
#define G_SPAN_HI      0x4ab684u     /* dword: the ring's table index, upper bytes */
#define G_TABLES       0x46ffd8u     /* dwords: colour tables, picked by the caller's EDI */
#define SCREEN_W 320
#define SCREEN_H 200

/* Half the line width at `angle` (only its bits 6..13 count, rounded). */
static uint32_t half_width(uint32_t angle, uint32_t scale)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    const uint32_t step = rd8(((angle + 0x20) >> 6) + arena + 0x1f4e73u);
    const uint32_t cosine = rd16(arena + step * 4 + 0x1f4f76u);
    return (cosine * scale + 0x2000) >> 14;      /* MUL: the low 32 bits */
}

/* REP STOSB / STOSD of n bytes at dst: the pattern's low byte up to a
 * 4-aligned address, then whole pattern dwords, then the low byte again. */
static void fill_run(uint32_t dst, uint32_t pattern, uint32_t n)
{
    if (n >= 4) {
        const uint32_t head = (4 - dst) & 3;
        fill_bytes(dst, (uint8_t)pattern, head);
        dst += head;
        n -= head;
        fill_dwords(dst, pattern, n >> 2);
        dst += n & ~3u;
        n &= 3;
    }
    fill_bytes(dst, (uint8_t)pattern, n);
}

/* n pixels from dst through a colour table: the screen pixel is the low byte
 * of the index, `hi` its upper bytes. */
static void remap_run(uint32_t dst, uint32_t table, uint32_t hi, uint32_t n)
{
    do {
        wr8(dst, rd8((hi | rd8(dst)) + table));
        dst++;
    } while (--n);
}

/* Steps the discs' working values to the next line pair. */
static void next_disc_line(void)
{
    wr32(G_ANGLE, rd32(G_ANGLE) - rd32(G_STEP));
    wr32(G_LINE, rd32(G_LINE) + SCREEN_W);
    wr32(G_MIRROR_BYTES, rd32(G_MIRROR_BYTES) - 2 * SCREEN_W);
    wr32(G_MIRROR_ROWS, rd32(G_MIRROR_ROWS) - 2);
}

/* The discs' set-up: radius r, centre row y. Returns the first line's row,
 * or false when there is nothing to draw (r = 0 divides by zero, as the
 * original). */
static bool start_disc(uint32_t r, uint32_t y, uint32_t *row)
{
    if (!r) rt_divide_error();
    const uint32_t step = (uint32_t)((int32_t)0x4000 / (int32_t)r);          /* IDIV EBX */
    wr32(G_STEP, step);
    wr32(G_ANGLE, 0x4000 - (step >> 1));
    *row = y - r;
    wr32(G_LINE, *row * SCREEN_W + rd32(G_CENTRE_X));
    const uint32_t mirror = 2 * r - 1;
    if (!mirror) return false;
    wr32(G_MIRROR_ROWS, mirror);
    wr32(G_MIRROR_BYTES, mirror * SCREEN_W);
    return true;
}

/* 0x4428cb: a disc of radius EBX around (0x46ff78, EBP). A line is the fill
 * colour (byte 1 of 0x46ff74) with an edge pixel (byte 0) at each end that is
 * not clipped; a line as wide as the previous one is filled only, edges and
 * all. The fill runs as REP STOSD of the dword 0x46ff74 with its low byte
 * replaced by the fill colour, so bytes 2 and 3 of 0x46ff74 show at aligned
 * addresses. */
static void disc(uint32_t r, uint32_t y)
{
    uint32_t row;
    if (!start_disc(r, y, &row)) return;
    wr32(G_LAST_WIDTH, 0);
    wr16(G_LINES_LEFT, (uint16_t)r);
    do {
        const uint32_t half = half_width(rd32(G_ANGLE), rd32(G_SCALE));
        uint32_t line = rd32(G_LINE) - half, width = 2 * half;
        bool cut_left = false, cut_right = false;
        uint32_t x = rd32(G_CENTRE_X) - half;
        if ((int32_t)x < 0) {                                 /* JNS: the wrapped sign */
            line -= x;
            width += x;
            cut_left = true;
        }
        x += 2 * half;
        if ((int64_t)(int32_t)x - SCREEN_W > 0) {             /* past the right edge */
            width -= x - SCREEN_W;
            cut_right = true;
        }
        if ((int32_t)width > 0) {
            const bool same = width == rd32(G_LAST_WIDTH);
            wr32(G_LAST_WIDTH, width);
            const uint32_t colours = rd32(G_COLOURS);
            const uint8_t edge = (uint8_t)colours, fill = (uint8_t)(colours >> 8);
            const uint32_t pattern = (colours & 0xffff0000u) | (uint32_t)fill << 8 | fill;
            const uint32_t inner = same ? width : width - 2 + cut_left + cut_right;
            uint32_t at_row = row;
            for (int half_pair = 0; half_pair < 2; half_pair++) {
                if (half_pair) {                              /* the mirrored line below */
                    at_row += rd32(G_MIRROR_ROWS);
                    if ((int32_t)at_row < 0 || (int32_t)at_row >= SCREEN_H) break;
                } else if ((int32_t)at_row >= 0 && (int32_t)at_row >= SCREEN_H) {
                    return;                                   /* the top line is below the screen */
                } else if ((int32_t)at_row < 0) {
                    continue;
                }
                uint32_t dst = line + rd32(G_FRAME_BUFFER) + (half_pair ? rd32(G_MIRROR_BYTES) : 0);
                if (!same && !cut_left) wr8(dst++, edge);
                fill_run(dst, pattern, inner);
                dst += inner;
                if (!same && !cut_right) wr8(dst, edge);
            }
        }
        next_disc_line();
        row++;
        wr16(G_LINES_LEFT, (uint16_t)(rd16(G_LINES_LEFT) - 1));
    } while (rd16(G_LINES_LEFT));
}

/* Patches the colour table's address into two instructions of the
 * original's own code, as it does first thing; returns it. */
static uint32_t patch_table(uint32_t select, uint32_t at1, uint32_t at2)
{
    const uint32_t table = rd32(select + G_TABLES);
    wr32(at1, table);
    wr32(at2, table);
    return table;
}

/* 0x442b14: the disc of 0x4428cb, every pixel blended with the screen through
 * the colour table (the dword at 0x46ffd8 + EDI; the upper bytes of the
 * index from 0x46ff74). */
static void blended_disc(uint32_t select, uint32_t r, uint32_t y)
{
    const uint32_t table = patch_table(select, 0x442bedu, 0x442c18u);
    uint32_t row;
    if (!start_disc(r, y, &row)) return;
    wr16(G_LINES_LEFT, (uint16_t)r);
    do {
        const uint32_t half = half_width(rd32(G_ANGLE), rd32(G_SCALE));
        uint32_t line = rd32(G_LINE) - half, width = 2 * half;
        uint32_t x = rd32(G_CENTRE_X) - half;
        if ((int32_t)x < 0) {
            line -= x;
            width += x;
        }
        x += 2 * half;
        if ((int64_t)(int32_t)x - SCREEN_W > 0) width -= x - SCREEN_W;
        if ((int32_t)width > 0) {
            const uint32_t hi = rd32(G_COLOURS) & 0xffffff00u;
            if ((int32_t)row >= 0) {
                if ((int32_t)row >= SCREEN_H) return;
                remap_run(line + rd32(G_FRAME_BUFFER), table, hi, width);
            }
            const uint32_t below = row + rd32(G_MIRROR_ROWS);
            if ((int32_t)below >= 0 && (int32_t)below < SCREEN_H)
                remap_run(line + rd32(G_MIRROR_BYTES) + rd32(G_FRAME_BUFFER), table, hi, width);
        }
        next_disc_line();
        row++;
        wr16(G_LINES_LEFT, (uint16_t)(rd16(G_LINES_LEFT) - 1));
    } while (rd16(G_LINES_LEFT));
}

/* 0x442e3d: a line segment of `len` pixels from x (its frame address `dst`)
 * on row y, clipped left and right, blended through the table patched into
 * 0x442e68; and the mirrored segment 0x46ff6c rows below (if on the screen)
 * through the one patched into 0x442e8d. The top segment's row is not
 * checked against the bottom of the screen (the ring does that). */
static void ring_span(uint32_t len, uint32_t x, uint32_t dst, uint32_t y)
{
    uint32_t n = len;
    if ((int32_t)x < 0) {
        dst -= x;
        n += x;
    }
    const uint32_t end = x + len;
    if ((int64_t)(int32_t)end - SCREEN_W > 0) n -= end - SCREEN_W;
    if ((int32_t)n <= 0) return;
    const uint32_t hi = rd32(G_SPAN_HI) & 0xffffff00u;
    if ((int32_t)y >= 0) remap_run(dst, rd32(0x442e68u), hi, n);
    const int64_t below = (int64_t)(int32_t)y + (int32_t)rd32(G_MIRROR_ROWS);  /* JL: the true sum */
    if (below < 0 || (int32_t)(y + rd32(G_MIRROR_ROWS)) >= SCREEN_H) return;
    remap_run(dst + rd32(G_MIRROR_BYTES), rd32(0x442e8du), hi, n);
}

#define G_RING_STEP        0x46ff3eu /* words: the outer circle's angle step and angle, */
#define G_RING_ANGLE       0x46ff3cu
#define G_RING_INNER_STEP  0x46ff40u /* the inner circle's */
#define G_RING_INNER_ANGLE 0x46ff46u
#define G_RING_OUTER_LINES 0x46ff4cu /* words: line pairs outside the inner circle, */
#define G_RING_INNER_LINES 0x46ff48u /* and across it */

/* 16-bit DIV with DX = 0: 0x4000 / d. */
static uint16_t div_4000(uint16_t d)
{
    if (!d) rt_divide_error();
    return (uint16_t)(0x4000 / d);
}

/* 0x442c57: a ring, outer radius EBX (BX for the angle step), inner radius
 * CX, around (0x46ff78, EBP), blended through the colour table at the dword
 * 0x46ffd8 + EDI. The rows outside the inner circle are whole line pairs;
 * the rows across it are two segments each, left and right of the inner
 * circle. The angles are 16-bit here. */
static void ring(uint32_t select, uint32_t r, uint16_t inner, uint32_t y)
{
    patch_table(select, 0x442e68u, 0x442e8du);
    uint16_t step = div_4000((uint16_t)r);
    wr16(G_RING_STEP, step);
    wr16(G_RING_ANGLE, (uint16_t)(0x4000 - (step >> 1)));
    step = div_4000(inner);
    wr16(G_RING_INNER_STEP, step);
    wr16(G_RING_INNER_ANGLE, (uint16_t)(0x4000 - (step >> 1)));
    uint32_t row = y - r;
    uint32_t line = row * SCREEN_W + rd32(G_CENTRE_X) + rd32(G_FRAME_BUFFER);
    const uint32_t mirror = 2 * r;
    if ((int64_t)(int32_t)mirror - 1 <= 0) return;                     /* DEC; JLE */
    wr32(G_MIRROR_ROWS, mirror - 1);
    wr32(G_MIRROR_BYTES, (mirror - 1) * SCREEN_W);
    wr16(G_RING_OUTER_LINES, (uint16_t)((uint16_t)r - inner));
    wr16(G_RING_INNER_LINES, inner);
    do {
        if ((int32_t)row >= SCREEN_H) return;
        const uint32_t half = half_width(rd16(G_RING_ANGLE), rd32(G_SCALE));
        ring_span(2 * half, rd32(G_CENTRE_X) - half, line - half, row);
        wr16(G_RING_ANGLE, (uint16_t)(rd16(G_RING_ANGLE) - rd16(G_RING_STEP)));
        line += SCREEN_W;
        wr32(G_MIRROR_BYTES, rd32(G_MIRROR_BYTES) - 2 * SCREEN_W);
        wr32(G_MIRROR_ROWS, rd32(G_MIRROR_ROWS) - 2);
        row++;
        wr16(G_RING_OUTER_LINES, (uint16_t)(rd16(G_RING_OUTER_LINES) - 1));
    } while (rd16(G_RING_OUTER_LINES));
    do {
        if ((int32_t)row >= SCREEN_H) return;
        const uint32_t half = half_width(rd16(G_RING_ANGLE), rd32(G_SCALE));
        const uint32_t hole = half_width(rd16(G_RING_INNER_ANGLE), rd32(G_INNER_SCALE));
        const uint32_t len = half - hole;
        ring_span(len, rd32(G_CENTRE_X) - half, line - half, row);
        ring_span(len, rd32(G_CENTRE_X) + hole, line + hole, row);
        wr16(G_RING_ANGLE, (uint16_t)(rd16(G_RING_ANGLE) - rd16(G_RING_STEP)));
        wr16(G_RING_INNER_ANGLE, (uint16_t)(rd16(G_RING_INNER_ANGLE) - rd16(G_RING_INNER_STEP)));
        line += SCREEN_W;
        wr32(G_MIRROR_BYTES, rd32(G_MIRROR_BYTES) - 2 * SCREEN_W);
        wr32(G_MIRROR_ROWS, rd32(G_MIRROR_ROWS) - 2);
        row++;
        wr16(G_RING_INNER_LINES, (uint16_t)(rd16(G_RING_INNER_LINES) - 1));
    } while (rd16(G_RING_INNER_LINES));
}

void render_disc(uint32_t r, uint32_t y) { disc(r, y); }
HAND_FN(4428cb) { disc(EBX, EBP); x86_ret(); }
HAND_FN(442b14) { blended_disc(EDI, EBX, EBP); x86_ret(); }
HAND_FN(442c57) { ring(EDI, EBX, (uint16_t)ECX, EBP); x86_ret(); }
