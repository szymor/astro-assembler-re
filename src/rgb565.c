/* Drawing for 16-bit screens; see rgb565.h. */
#include "rgb565.h"

#include <string.h>

#include "astro.h"
#include "scale.h"

void rgb565_row(uint16_t *dst, const uint32_t *xrgb, int n)
{
    for (int i = 0; i < n; i++) dst[i] = rgb565(xrgb[i]);
}

bool rgb565_menu(const uint32_t *px, int w, int h)
{
    static uint32_t half[320 * 240];
    int pitch;
    if (w != 320 || h != 240) return false;
    uint16_t *dst = plat_screen_565(w, h, &pitch);
    if (!dst) return false;
    scale_area(px, SCREEN_W, SCREEN_H, half, w, h);
    for (int y = 0; y < h; y++) rgb565_row(dst + y * pitch, half + y * w, w);
    return true;
}

/*
 * 200 -> 240 lines: of every six lines the first and last are lines of the
 * frame, the others mixtures of two in fifths. The products of palette and
 * weight are tables, so a mixed pixel is one addition. In them blue, red and
 * green have five fraction bits below the bits the screen shows:
 * blue at bit 0 (5 + 5), red at 10 (5 + 5), green at 20 (6 + 5).
 */
static uint32_t g_part[4][256];              /* palette entry * (k + 1) / 5 */
static uint16_t g_pal[256];

static void set_palette(const uint8_t *palette)
{
    static uint8_t last[1024];
    static bool valid;
    if (valid && !memcmp(last, palette, sizeof last)) return;
    memcpy(last, palette, sizeof last);
    valid = true;
    for (int i = 0; i < 256; i++) {
        const uint32_t r = palette[4 * i], g = palette[4 * i + 1], b = palette[4 * i + 2];
        g_pal[i] = rgb565(r << 16 | g << 8 | b);
        for (uint32_t k = 1; k <= 4; k++)    /* 8 bits * 4 = 5 + 5 bits, * 8 = 6 + 5 bits */
            g_part[k - 1][i] = (g * k * 8 / 5) << 20 | (r * k * 4 / 5) << 10 | b * k * 4 / 5;
    }
}

static void mix_row(uint16_t *restrict out, const uint8_t *a, const uint8_t *b, int k)   /* k/5 of a */
{
    const uint32_t *ta = g_part[k - 1], *tb = g_part[4 - k];
    /* half an 8-bit step, for the rounding of the 32-bit way, and what the
     * two divisions above cut off on average */
    const uint32_t bias = 4u << 20 | 2u << 10 | 2u;
    for (int x = 0; x < GAME_W; x++) {
        const uint32_t v = ta[a[x]] + tb[b[x]] + bias;
        out[x] = (uint16_t)((v >> 4 & 0xf800) | (v >> 20 & 0x07e0) | (v >> 5 & 0x001f));
    }
}

static void copy_row(uint16_t *restrict out, const uint8_t *a)
{
    for (int x = 0; x < GAME_W; x++) out[x] = g_pal[a[x]];
}

bool rgb565_game(const uint8_t *frame, const uint8_t *palette, int h, bool bars)
{
    int pitch;
    if (h != 240) return false;
    uint16_t *dst = plat_screen_565(GAME_W, h, &pitch);
    if (!dst) return false;
    set_palette(palette);
    if (bars) {
        for (int y = 0; y < h; y++) {
            const int line = y - (h - GAME_H) / 2;
            if (line < 0 || line >= GAME_H) memset(dst + y * pitch, 0, GAME_W * 2);
            else copy_row(dst + y * pitch, frame + line * GAME_W);
        }
        return true;
    }
    for (int y = 0; y < h; y++) {
        /* output line y covers the lines from y * 5/6 to (y + 1) * 5/6 */
        const int first = y * 5 / 6, k = y % 6;      /* k/5 of the first line */
        const uint8_t *src = frame + first * GAME_W;
        if (k == 0 || k == 5) copy_row(dst + y * pitch, src);
        else mix_row(dst + y * pitch, src, src + GAME_W, k);
    }
    return true;
}
