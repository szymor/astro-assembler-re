/*
 * Sprites (stage C, docs/plan.md): RLE sprites into the 320x200 8-bit frame
 * buffer, in plain C. The entries (HAND_STATE in replaced.h) are
 * Core_DrawSprite (0x442454, whose clipping path 0x4424f0 is internal here),
 * Core_DrawSilhouette (0x4425dc) and Core_DrawSpriteRemap (0x442758); they
 * read their arguments from the registers and write none.
 *
 * Sprite data (see docs/formats.md) is a sequence of 16-bit words:
 *
 *   skip, count, <count pixel bytes>   advance `skip` pixels, draw `count`
 *   0xffff                             end
 *   any other word with bit 15 set     next line (the data uses 0xfffe)
 *
 * There is no transparency inside a run. The three entries differ only in
 * what a run puts on the screen: its pixels, a fill pattern in the sprite's
 * shape, or its pixels blended with the screen through a colour table.
 */
#include "core.h"
#include "render.h"

#define G_FRAME_BUFFER    0x55c7f4u  /* dword: address of the 320x200 frame */
#define G_CLIP_X          0x4b3ba4u  /* clipping path: sprite x (word), current line y (word), */
#define G_CLIP_Y          0x4b3ba6u  /* and the current line's start (dword) */
#define G_CLIP_LINE       0x4b3ba8u
#define G_SILHOUETTE_FILL 0x4b3bb0u  /* dword: the silhouette's fill pattern */
#define G_REMAP_TABLES    0x46ffd4u  /* dwords: colour tables, picked by the caller's EDI */
#define SCREEN_W 320
#define SCREEN_H 200

typedef enum { INK_COPY, INK_FILL, INK_REMAP } ink_kind;
typedef struct { ink_kind kind; uint32_t value; } ink;   /* fill pattern or table address */

/* One run of n pixels at dst; its pixel data (if used) at src. */
static void put_run(const ink *k, uint32_t dst, uint32_t src, uint32_t n)
{
    switch (k->kind) {
    case INK_COPY:
        copy_forward(dst, src, n);
        break;
    case INK_FILL:                   /* REP STOSB / STOSD: the pattern's low byte up to a */
        if (n >= 4) {                /* 4-aligned address, whole dwords, the low byte again */
            const uint32_t head = (4 - dst) & 3;
            fill_bytes(dst, (uint8_t)k->value, head);
            dst += head;
            n -= head;
            fill_dwords(dst, k->value, n >> 2);
            dst += n & ~3u;
            n &= 3;
        }
        fill_bytes(dst, (uint8_t)k->value, n);
        break;
    case INK_REMAP:                  /* the table row is the screen pixel, the column the sprite's */
        for (uint32_t i = 0; i < n; i++)
            wr8(dst + i, rd8(k->value + ((uint32_t)rd8(dst + i) << 8 | rd8(src + i))));
        break;
    }
}

/* A sprite entirely on the screen: run by run from the top-left corner. */
static void blit_inside(const ink *k, uint32_t data, uint16_t x, uint16_t y)
{
    uint32_t line = rd32(G_FRAME_BUFFER) + (uint16_t)(y * SCREEN_W + x), dst = line;
    for (;;) {
        const uint16_t skip = rd16(data);
        data += 2;
        if (!(skip & 0x8000)) {
            const uint16_t n = rd16(data);
            data += 2;
            dst += skip;
            put_run(k, dst, data, n);
            dst += n;
            data += n;
            continue;
        }
        if (skip == 0xffff) return;
        line += SCREEN_W;
        dst = line;
    }
}

/*
 * A sprite partly off the screen (x and y signed): lines above the screen are
 * skipped, drawing stops below it, and every run is cut at the left and right
 * edges. The original works in 16 bits with signed comparisons, which test
 * the true (unwrapped) sum or difference; a run starting left of the screen is
 * not also cut at the right edge. The silhouette passes over its pixel data
 * before anything else; the others skip the cut-off part of a run. The
 * position and the current line are kept in memory (0x4b3ba4..).
 */
static void blit_clipped(const ink *k, uint32_t data, uint16_t x, uint16_t y)
{
    const bool pixels = k->kind != INK_FILL;
    wr16(G_CLIP_X, x);
    wr16(G_CLIP_Y, y);
    uint32_t dst = rd32(G_FRAME_BUFFER) + (uint32_t)((int32_t)(int16_t)y * SCREEN_W + (int16_t)x);
    wr32(G_CLIP_LINE, dst);
    uint16_t px = x;                                 /* x of the next pixel */
    for (;;) {
        const uint16_t skip = rd16(data);
        data += 2;
        if (skip & 0x8000) {
            if (skip == 0xffff) return;
            const uint16_t line_y = (uint16_t)(rd16(G_CLIP_Y) + 1);  /* the next line */
            wr16(G_CLIP_Y, line_y);
            if ((int16_t)line_y >= SCREEN_H) return;
            px = rd16(G_CLIP_X);
            wr32(G_CLIP_LINE, rd32(G_CLIP_LINE) + SCREEN_W);
            dst = rd32(G_CLIP_LINE);
            continue;
        }
        uint16_t n = rd16(data), after = 0;          /* after: pixel data to pass over after the run */
        data += 2;
        if (!pixels) data += n;
        if ((int16_t)rd16(G_CLIP_Y) < 0) {           /* a line above the screen */
            if (pixels) data += n;
            continue;
        }
        dst += skip;
        const int32_t start = (int32_t)skip + (int16_t)px;
        uint16_t pos = (uint16_t)(skip + px);
        if (start < 0) {                             /* starts left of the screen */
            if (pixels) data += n;
            dst += n;
            const int32_t end = (int16_t)pos + (int32_t)n;
            pos = (uint16_t)(pos + n);
            px = pos;
            if (end <= 0) continue;                  /* entirely left of it */
            if (pixels) data -= pos;                 /* draw the visible end */
            dst -= pos;
            n = pos;
        } else {
            pos = (uint16_t)(pos + n);               /* x after the run */
            px = pos;
            if ((int16_t)pos >= SCREEN_W) {          /* reaches past the right edge */
                if (pixels) data += n;
                pos = (uint16_t)(pos - n);
                const int32_t beyond = (int16_t)pos - SCREEN_W;
                pos = (uint16_t)(pos - SCREEN_W);
                if (beyond >= 0) continue;           /* entirely right of it */
                if (pixels) data -= n;               /* draw the visible start */
                pos = (uint16_t)(pos + n);
                n = (uint16_t)(n - pos);
                if (pixels) after = pos;
            }
        }
        put_run(k, dst, data, n);
        dst += n;
        if (pixels) data += n + after;
    }
}

/* The visibility tests, in 16-bit unsigned arithmetic: nothing is drawn if the
 * sprite lies entirely beyond the right or bottom edge (a large negative
 * position counts as beyond); otherwise it is drawn whole or clipped. */
static void blit(const ink *k, uint32_t data, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    if ((uint16_t)(x + w) >= (uint16_t)(SCREEN_W + w)) return;
    if ((uint16_t)(y + h) >= (uint16_t)(SCREEN_H + h)) return;
    if (x > (uint16_t)(SCREEN_W - w) || y > (uint16_t)(SCREEN_H - h)) blit_clipped(k, data, x, y);
    else blit_inside(k, data, x, y);
}

void sprite_draw(uint32_t data, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    const ink k = {INK_COPY, 0};
    blit(&k, data, x, y, w, h);
}

/* Core_DrawSprite (0x442454): sprite data at ESI, top left at (DX, BX), size
 * BP x CX. */
HAND_FN(442454)
{
    sprite_draw(ESI, (uint16_t)EDX, (uint16_t)EBX, (uint16_t)EBP, (uint16_t)ECX);
    x86_ret();
}

void sprite_silhouette(uint32_t data, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    const ink k = {INK_FILL, rd32(G_SILHOUETTE_FILL)};
    blit(&k, data, x, y, w, h);
}

/* Core_DrawSilhouette (0x4425dc): as Core_DrawSprite, the sprite's shape
 * filled with the pattern at 0x4b3bb0. */
HAND_FN(4425dc)
{
    sprite_silhouette(ESI, (uint16_t)EDX, (uint16_t)EBX, (uint16_t)EBP, (uint16_t)ECX);
    x86_ret();
}

/* Core_DrawSpriteRemap (0x442758): as Core_DrawSprite, every pixel blended
 * with the screen through the colour table at the dword 0x46ffd4 + EDI. The
 * original patches the table's address into two instructions of its own code
 * (0x4427ce and 0x442882), first thing; those bytes are stored too. */
void sprite_remap(uint32_t select, uint32_t data, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    const uint32_t table = rd32(select + G_REMAP_TABLES);
    wr32(0x4427ceu, table);
    wr32(0x442882u, table);
    const ink k = {INK_REMAP, table};
    blit(&k, data, x, y, w, h);
}

HAND_FN(442758)
{
    sprite_remap(EDI, ESI, (uint16_t)EDX, (uint16_t)EBX, (uint16_t)EBP, (uint16_t)ECX);
    x86_ret();
}
