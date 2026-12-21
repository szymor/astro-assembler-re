/*
 * What the bosses of levels 2 and 3 share (limbs.c): both are bodies with
 * jointed limbs: angles in 16.16 degrees, places in 16.16 pixels of the
 * 320x200 screen, and each part a texture turned around its middle
 * (texture.c). They move, shake, aim and time their attacks the same way.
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

/* The same from p, everything smaller the farther it is: near = 0x100 on the
 * plane of the game, 0 infinitely far. */
typedef struct { int16_t up, across; } radius;
#define NEAR 0x100
static inline int32_t nearness(uint32_t depth, uint32_t scale) { return (int32_t)(0x40200000u - depth * scale) >> 22; }
static inline place from_far(place p, uint32_t angle, radius r, int32_t near)
{
    const place w = way(angle, (uint32_t)r.up, (uint32_t)r.across);
    return (place){p.x + (uint32_t)((int32_t)(w.x * (uint32_t)near) >> 8), p.y - (uint32_t)((int32_t)(w.y * (uint32_t)near) >> 8)};
}

static inline place place_at(uint32_t at_x, uint32_t at_y) { return (place){rd32(at_x), rd32(at_y)}; }
static inline void put_place(uint32_t at_x, uint32_t at_y, place p)
{
    wr32(at_x, p.x);
    wr32(at_y, p.y);
}

static inline void put(uint32_t at, place p) { put_place(at, at + 4, p); }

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

/* ---- small steps ------------------------------------------------------------------------------ */

#define QUARTER 0x5a0000u                                           /* the limbs are drawn upright */

static inline int32_t s16(uint32_t at) { return (int16_t)rd16(at); }
static inline void add16_at(uint32_t at, int n) { wr16(at, (uint16_t)(rd16(at) + n)); }
static inline void add32_at(uint32_t at, uint32_t n) { wr32(at, rd32(at) + n); }
/* A count of frames; true when it has run out, and then it starts again. */
static inline bool due(uint32_t left, uint32_t from)
{
    const int32_t n = s16(left) - 1;
    wr16(left, (uint16_t)n);
    if (n > 0) return false;
    wr16(left, rd16(from));
    return true;
}
/* How far the landscape moves down this frame. */
static inline uint32_t landscape_step(void) { return (uint32_t)((int32_t)((uint32_t)rd16(0x4b1f98u) << 16) / 0x3c); }
/* The dword at `at` moves to the next one (the target) by the one after it. */
void step_to(uint32_t at);

/* ---- a body --------------------------------------------------------------------------------------- */

/* Clouds around `at` (x of the level), the thicker the more health is lost:
 * of 600, frames x 2 to the next ones, how far apart. */
#define SMOKE_LEVEL  0u
#define SMOKE_WAIT   4u
#define SMOKE_SPREAD 8u
void boss_smoke(uint32_t smoke, place at);
/* The same from its health (words: health, a stage's worth), `at` on the screen. */
void health_smoke(uint32_t health, uint32_t smoke, place at);
/* The damage stage of what has its health at `e`, and its blink (words:
 * period, frames on); from stage `whole` on (7 or 8) none. */
uint16_t health_stage(uint32_t e, uint32_t blink, unsigned whole);
/* The frames between its shots: `to` is `from`, the less from each of the
 * stages below 10, 6, 2 and 1; later it only shortens, down to `floor`. */
typedef struct { uint32_t from, to; uint16_t less[4], floor; } fire_delay;
void delays_at(const fire_delay *k, unsigned n, uint16_t stage);
void delays_shorten(const fire_delay *k, unsigned n);
/* How fast a phase passes at a stage. */
uint32_t phase_pace(uint16_t stage);
/* Its position (x and y at `pos`) along its path, around `origin`. */
void boss_path(uint32_t path, uint32_t scale, uint32_t speed, uint32_t origin, uint32_t pos);
/* The shakes that bosses.c adds: those that push it and those that twist it
 * (returns the angle). `before` is the list's first entry less one. */
void shakes(uint32_t count, uint32_t before, uint32_t pos);
uint32_t twists(uint32_t count, uint32_t before, uint32_t angle);
/* An angle that turns to another the shorter way, by `most` at once. */
uint32_t turned(uint32_t angle, uint32_t to, uint32_t most);
/* The angle to the nearer player (`ret`: for the stack). */
uint32_t angle_to_player(uint32_t pos, uint32_t ret);
/* Which picture: 0, or what the hit flash's list says (4, 8), or 4 for the
 * damage blink. */
uint32_t picture_state(uint32_t flash_list, uint32_t flash_left, uint32_t period);

/* ---- a limb ------------------------------------------------------------------------------------------ */

/* Its record (0x497d58 and 0x49862c on): places, then the angles of its upper
 * and lower part: the fixed one, what the path adds, the sum. */
#define LIMB_SHOULDER    0x0cu
#define LIMB_UPPER       0x14u   /* the middle of the upper part */
#define LIMB_ELBOW       0x1cu
#define LIMB_LOWER       0x24u
#define LIMB_HAND        0x2cu
#define LIMB_UPPER_FIXED 0x3eu
#define LIMB_UPPER_PATH  0x42u
#define LIMB_UPPER_ANGLE 0x46u
#define LIMB_LOWER_FIXED 0x4au
#define LIMB_LOWER_PATH  0x4eu
#define LIMB_LOWER_ANGLE 0x52u
#define LIMB_PATH        0x5au   /* path record (PATH_*), then the reach record */
/* A path record: it draws in, takes the path `next` and reaches out again. */
void limb_move(uint32_t path, uint32_t next, uint32_t step);
void limb_reach(uint32_t path);
/* The angles its path adds, times its reach (lower = 0: only one). */
void limb_follow(uint32_t path, uint32_t upper, uint32_t lower);
/* Its places and angles; r: the shoulder from the body, the middle of the
 * upper part, the elbow, the middle of the lower part, the hand. */
void limb_places(uint32_t e, place body, uint32_t angle, const radius r[5], int32_t near);

/* ---- attacks -------------------------------------------------------------------------------------------- */

#define G_FRAME      0x46ffa0u   /* dword: the frames' counter */
#define G_SHOT_SPEED 0x46ffc4u   /* dword */
#define G_SHOT_MIN   0x470ff4u   /* words: its limits */
#define G_SHOT_MAX   0x470ff6u
#define G_SHOT_FROM  0x46ff64u   /* dword */
#define G_AIM_X      0x46ffc8u   /* dwords */
#define G_AIM_Y      0x46ffccu
#define G_SHOT_STEP  0x46ff40u   /* words: the bullet spawner's inputs */
#define G_SHOT_PAIRS 0x46ff42u
#define G_SHOT_ANGLE 0x46ff44u
#define G_SHOT_EFFECT 0x46ff84u  /* dword */

/* An attack's frame (`a`: it is on; `left`: its frames): it ends, its shots
 * start, they go on, or nothing. */
typedef enum { WAITS, STARTS, GOES_ON, ENDS } attack_step;
attack_step attack(uint32_t a, uint32_t left, uint32_t from_frame);
/* The nearer player from (x, y) less (left, top), as Core_PlayerDistance. */
bool sees(uint32_t at_x, uint32_t at_y, uint32_t left, uint32_t top, uint32_t *dist);
/* Bullets at the nearer player: from how far, `faster` than the level's, and
 * the delay the distance runs down (0: none); range divides the distance. */
typedef struct { uint32_t range, near; uint8_t faster, type, pairs; uint16_t step; uint32_t left; } gun;
bool gun_fires(const gun *g, uint32_t at_x, uint32_t at_y, uint32_t left, uint32_t top);
/* A flash of its guns: 100 records of 0x20 bytes, which follow the words at
 * x and y. False when there is no free one. */
typedef struct { uint32_t pictures, x, y; int8_t left, top; uint8_t w, h, layer; } gun_flash;
bool flash(const gun_flash *k);
/* 0x41bc3e (hazard_spawn): a hazard from the place at (x, y). */
typedef struct { uint16_t v46, v3c, v42, v40, v3e, dx; } hazard_kind;
void hazard(const hazard_kind *k, uint32_t angle, uint32_t at_x, uint32_t at_y);
