/*
 * The texts during play (stage C, docs/plan.md), in plain C: "game over", the
 * lives left, the level script's titles. A text (0x4161ab) is a list of
 * places and letters; each letter waits for its delay from a second list,
 * flies in as a scaled shape (a blended span shape, shape.c), then stands as
 * a sprite for its time, with a flash where it lands when the style has one.
 *
 * A style is the dwords 0x46ff5c..0x46ff90 and the words 0x46ff40..0x46ff46,
 * set by the caller (frame.c, script.c).
 *
 * The records (the first one of each table is never used):
 *   flying: 100 of 0x30 bytes after 0x519d58, counted at 0x4b37a8:
 *     +0 word frames left, +2 the span shape's eight dwords (shape, scale,
 *     origin, size, place), +22 dword added to the scale and +26 the factor
 *     (20.12) it is multiplied by each frame, +2a the colour tables by
 *     frame (-1 ends the list: the last one stays), +2e word the delay.
 *   standing: 200 of 0x14 bytes after 0x51b034, counted at 0x4b3b7c:
 *     +0 word frames left, +2 the sprite, +6 x, +8 y, +a width, +c height,
 *     +e word the delay, +10 dword the cue when it appears (0: none).
 */
#include "core.h"
#include "hud.h"
#include "render.h"

#define STYLE_TIME       0x46ff40u   /* word: frames each letter stands, less its delay (0: it does not) */
#define STYLE_FLIGHT     0x46ff42u   /* word: frames it flies (0: it does not) */
#define STYLE_WIDTH      0x46ff44u   /* words: the sprites' size */
#define STYLE_HEIGHT     0x46ff46u
#define STYLE_GROW       0x46ff5cu   /* dwords: the scale's addition and factor, */
#define STYLE_FACTOR     0x46ff60u
#define STYLE_SCALE      0x46ff64u   /* the scale it starts at, */
#define STYLE_PLACE_X    0x46ff68u   /* where the screen's middle is (16.16), */
#define STYLE_PLACE_Y    0x46ff6cu
#define STYLE_TABLES     0x46ff70u   /* the colour tables by frame, */
#define STYLE_CUE        0x46ff74u   /* the cue when a letter appears, */
#define STYLE_SPRITES    0x46ff78u   /* the sprites and shapes by letter, */
#define STYLE_SHAPES     0x46ff7cu
#define STYLE_SPREAD     0x46ff80u   /* the shapes' units per pixel, */
#define STYLE_SIZE_X     0x46ff84u   /* their size, */
#define STYLE_SIZE_Y     0x46ff88u
#define STYLE_WIDTHS     0x46ff8cu   /* the letters' widths (words), */
#define STYLE_FLASH      0x46ff90u   /* and the flash (an offset in G_FLASHES; 0: none) */
#define G_FLASHES        0x4b0054u
#define G_DELAY          0x46ff3eu   /* word: the letter's delay */
#define G_STANDS         0x46ff3cu   /* word: how long it stands */
#define G_LEFT           0x46ffa4u   /* word: flying letters still to step */
#define G_TABLE          0x46ff6cu   /* dword: the span shape's colour table */
#define G_SHAPE          0x4b3b80u   /* the span shape's arguments */

#define G_FLYING         0x4b37a8u
#define FLYING           0x519d58u
#define G_STANDING       0x4b3b7cu
#define STANDING         0x51b034u

#define LETTERS 0x3a                 /* from '!' on */

/* The first free record of `stride` bytes after `base`, 0 with `full` in use. */
static uint32_t free_record(uint32_t count_at, uint16_t full, uint32_t base, uint32_t stride)
{
    if (rd16(count_at) == full) return 0;
    do base += stride; while (rd16(base));
    return base;
}

/* 0x416008: a letter whose top left is at (x, y). */
static void letter(uint32_t c, uint16_t x, uint16_t y)
{
    if (c < '!' || c - '!' >= LETTERS) return;
    c -= '!';
    const uint32_t sprite = rd32(rd32(STYLE_SPRITES) + 4 * c);
    const uint16_t flight = rd16(STYLE_FLIGHT);
    if (flight) {
        const uint32_t shape = rd32(rd32(STYLE_SHAPES) + 4 * c);
        if (!shape) return;
        const uint32_t e = free_record(G_FLYING, 0x64, FLYING, 0x30);
        if (!e) return;
        wr32(e + 0xa, (x - 0x9eu) * rd32(STYLE_SPREAD));
        wr32(e + 0xe, (y - 0x62u) * rd32(STYLE_SPREAD));
        wr32(e + 2, shape);
        wr32(e + 6, rd32(STYLE_SCALE));
        wr32(e + 0x12, rd32(STYLE_SIZE_X));
        wr32(e + 0x16, rd32(STYLE_SIZE_Y));
        wr32(e + 0x1a, rd32(STYLE_PLACE_X));
        wr32(e + 0x1e, rd32(STYLE_PLACE_Y));
        wr32(e + 0x22, rd32(STYLE_GROW));
        wr32(e + 0x26, rd32(STYLE_FACTOR));
        wr32(e + 0x2a, rd32(STYLE_TABLES));
        wr16(e + 0x2e, rd16(G_DELAY));
        wr16(e, flight);
        wr16(G_FLYING, (uint16_t)(rd16(G_FLYING) + 1));
    }
    const uint16_t stands = rd16(G_STANDS);
    if (!stands) return;
    uint32_t e = free_record(G_STANDING, 0xc8, STANDING, 0x14);
    if (!e) return;
    const uint16_t delay = (uint16_t)(flight + rd16(G_DELAY));
    wr16(e, stands);
    wr16(e + 0xe, delay);
    wr32(e + 2, sprite);
    wr16(e + 6, x);
    wr16(e + 8, y);
    wr16(e + 0xa, rd16(STYLE_WIDTH));
    wr16(e + 0xc, rd16(STYLE_HEIGHT));
    wr32(e + 0x10, rd32(STYLE_CUE));
    wr16(G_STANDING, (uint16_t)(rd16(G_STANDING) + 1));

    if (!rd32(STYLE_FLASH)) return;                   /* the flash where it lands */
    const uint32_t flash = rd32(rd32(STYLE_FLASH) + G_FLASHES);
    e = free_slot100();
    if (!e) return;
    SET(flash_record, e, frame, flash);
    SET(flash_record, e, age, (uint16_t)-(delay + 1));
    SET(flash_record, e, x, (uint16_t)(x - rd16(flash)));
    SET(flash_record, e, y, (uint16_t)((y - rd16(flash + 2)) * 0x3c));
    SET(flash_record, e, at_x, 0);
    SET(flash_record, e, at_y, 0);
    SET(flash_record, e, dx, 0);
    SET(flash_record, e, dy, 0);
    SET(flash_record, e, w, 0x2e);
    SET(flash_record, e, h, 0x21);
    SET(flash_record, e, every, 1);
    SET(flash_record, e, mask, 0);
    SET(flash_record, e, layer, 0);
    SET(flash_record, e, blend, 0x10);
    wr16(FLASHES_COUNT, (uint16_t)(rd16(FLASHES_COUNT) + 1));
}

void text_show(uint32_t text, uint32_t delays)
{
    for (;;) {                                        /* each line: its place, its letters */
        uint16_t x = rd16(text);
        const uint16_t y = rd16(text + 2);
        text += 4;
        for (;;) {
            const uint32_t c = rd8(text++);
            if (c == 'q') return;
            if (c == 'f') break;
            const uint16_t delay = rd16(delays), time = rd16(STYLE_TIME);
            delays += 2;
            wr16(G_DELAY, delay);
            wr16(G_STANDS, time ? (uint16_t)(time - delay) : 0);
            letter(c, x, y);
            x = (uint16_t)(x + rd16(rd32(STYLE_WIDTHS) + 2 * (c - '!')));
        }
    }
}

void text_flying(void)
{
    const uint16_t n = rd16(G_FLYING);
    if (!n) return;
    uint32_t e = FLYING;
    for (wr16(G_LEFT, n); rd16(G_LEFT); wr16(G_LEFT, (uint16_t)(rd16(G_LEFT) - 1))) {
        do e += 0x30; while (!rd16(e));
        if (rd16(e + 0x2e)) {
            wr16(e + 0x2e, (uint16_t)(rd16(e + 0x2e) - 1));
            continue;
        }
        copy_forward(G_SHAPE, e + 2, 0x20);
        wr32(G_TABLE, rd32(rd32(e + 0x2a)));
        span_shape();
        const uint32_t next = rd32(e + 0x2a) + 4;
        if (rd32(next) != 0xffffffffu) wr32(e + 0x2a, next);
        const uint32_t scale = (rd32(e + 6) + rd32(e + 0x22)) * rd32(e + 0x26);
        wr32(e + 6, (uint32_t)((int32_t)(scale + 0x800) >> 12));
        wr16(e, (uint16_t)(rd16(e) - 1));
        if (!rd16(e)) wr16(G_FLYING, (uint16_t)(rd16(G_FLYING) - 1));
    }
}

void text_letters(void)
{
    uint32_t e = STANDING;
    for (uint16_t n = rd16(G_STANDING); n; n--) {
        do e += 0x14; while (!rd16(e));
        const uint16_t delay = rd16(e + 0xe);
        if (delay) {
            wr16(e + 0xe, (uint16_t)(delay - 1));
            if (delay == 1 && rd32(e + 0x10)) cue_add(rd32(e + 0x10), 0);
            continue;
        }
        sprite_remap(0, rd32(e + 2) + rd32(G_ARENA_BASE), rd16(e + 6), rd16(e + 8), rd16(e + 0xa), rd16(e + 0xc));
        wr16(e, (uint16_t)(rd16(e) - 1));
        if (!rd16(e)) wr16(G_STANDING, (uint16_t)(rd16(G_STANDING) - 1));
    }
}
