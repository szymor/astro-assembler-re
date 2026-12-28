/*
 * Drawing for 16-bit screens (ASTRO_RGB565): the 320x240 pictures straight into
 * the frontend's RGB565 screen (plat_screen_565), without the 32-bit picture in
 * between. Channels are cut to 5, 6 and 5 bits, not rounded, as the original's
 * 16-bit modes do. False if the frontend has no such screen now.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

static inline uint16_t rgb565(uint32_t xrgb)
{
    return (uint16_t)((xrgb >> 8 & 0xf800) | (xrgb >> 5 & 0x07e0) | (xrgb >> 3 & 0x001f));
}
void rgb565_row(uint16_t *dst, const uint32_t *xrgb, int n);

/* The 640x480 menu picture, halved. */
bool rgb565_menu(const uint32_t *px, int w, int h);

/* A gameplay frame (320x200 palette indices; palette: r, g, b, flags) stretched
 * to h = 240 lines, or between black bars. */
bool rgb565_game(const uint8_t *frame, const uint8_t *palette, int h, bool bars);
