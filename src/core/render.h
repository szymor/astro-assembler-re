/*
 * The renderer's plain-C routines (stage C), for the other plain-C modules.
 * Positions and sizes are 16-bit, as the original passes them.
 */
#pragma once
#include <stdint.h>

/* Core_DrawSprite (0x442454): the RLE sprite at `data` (an address in emulated
 * memory), top left at (x, y), size w x h, clipped to the 320x200 frame. */
void sprite_draw(uint32_t data, uint16_t x, uint16_t y, uint16_t w, uint16_t h);
