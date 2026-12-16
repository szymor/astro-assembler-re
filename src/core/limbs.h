/*
 * The bosses of levels 2 and 3 are bodies with jointed arms: angles in 16.16
 * degrees, places in 16.16 pixels of the 320x200 screen, and each part a
 * texture turned around its middle (texture.c).
 */
#pragma once
#include "core.h"
#include "render.h"

#define CIRCLE 0x1680000u

/* Core_WrapPosition (0x42be97): into 0..360 degrees. */
static inline uint32_t degrees(uint32_t a)
{
    while ((int32_t)a < 0) a += CIRCLE;
    while ((int32_t)a >= (int32_t)CIRCLE) a -= CIRCLE;
    return a;
}
/* Core_FineToIndex (0x42beb7): its half degree, as an offset into the sine
 * table. */
static inline uint32_t angle_index(uint32_t a)
{
    const uint32_t at = ((a + 0x4000u) >> 15) << 2;
    return at >= 0xb40 ? at - 0xb40 : at;
}

/* 0x42be32: the way from a joint at an angle: `up` and `across` are the radius
 * in the screen's rows and columns; up is negative y. */
typedef struct { uint32_t x, y; } place;
static inline place way(uint32_t angle, uint32_t up, uint32_t across)
{
    const uint32_t at = angle_index(angle) + rd32(G_ARENA_BASE);
    return (place){(uint32_t)(int32_t)(int16_t)rd16(at + 0x1f4f76u) * across,
                   (uint32_t)(int32_t)(int16_t)rd16(at + 0x1f4f74u) * up};
}

static inline place place_at(uint32_t at_x, uint32_t at_y) { return (place){rd32(at_x), rd32(at_y)}; }
static inline void put_place(uint32_t at_x, uint32_t at_y, place p)
{
    wr32(at_x, p.x);
    wr32(at_y, p.y);
}

/* A part's picture: how far its top left is from its middle, its size on the
 * screen, the texture's width and its half size (in 1/0x4000 x 0x2d41). */
typedef struct { uint32_t left, top; uint16_t w, h, pitch; uint32_t reach_u, reach_v; } part_shape;
/* 0x42be54 and 0x442ecc: `data` (an arena offset) around p, turned by
 * `angle`, its distance `zoom` (0: near). */
static inline void draw_part(const part_shape *k, uint32_t data, place p, uint32_t angle, uint32_t zoom)
{
    const uint32_t x = p.x - k->left, y = p.y - k->top;
    const uint32_t col = (uint32_t)((int32_t)(x + 0x8000u) >> 16), row = (uint32_t)((int32_t)(y + 0x8000u) >> 16);
    wr32(0x4b3be8u, data + rd32(G_ARENA_BASE));
    wr32(0x4b3bb4u, col);
    wr32(0x4b3bb8u, row);
    wr32(0x4b3bbcu, (uint32_t)((int32_t)(x - (col << 16) + 2) >> 2));
    wr32(0x4b3bc0u, (uint32_t)((int32_t)(y - (row << 16) + 2) >> 2));
    wr32(0x4b3bd4u, k->w);
    wr32(0x4b3bd8u, k->h);
    wr32(0x4b3bc4u, k->reach_u);
    wr32(0x4b3bc8u, k->reach_v);
    wr32(0x4b3bccu, 0x4000);
    wr32(0x4b3bd0u, 0x4000);
    wr32(0x4b3be4u, k->pitch);
    wr32(0x4b3becu, zoom);
    texture_affine(angle_index(angle));
}
