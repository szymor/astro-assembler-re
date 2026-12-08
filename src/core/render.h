/*
 * The renderer's plain-C routines (stage C), for the other plain-C modules.
 * Positions and sizes are 16-bit, as the original passes them.
 */
#pragma once
#include <stdint.h>

/* Core_DrawSprite (0x442454): the RLE sprite at `data` (an address in emulated
 * memory), top left at (x, y), size w x h, clipped to the 320x200 frame. */
void sprite_draw(uint32_t data, uint16_t x, uint16_t y, uint16_t w, uint16_t h);

/* The polygon fillers (0x44392c, 0x443d40): `count` points at the dword
 * 0x46ff5c through the offset list for that count, filled with the colour at
 * 0x46ff78 or blended through the colour table at the dword 0x46ffd8 + select. */
void polygon_fill(uint32_t count);
void polygon_blend(uint32_t select, uint32_t count);
