/*
 * The level script's objects (stage C, docs/plan.md), in plain C: the frame's
 * step 0x4227ee, which first runs the players' shots against the four tables
 * (collide.c) and then moves, aims and draws them (the script fills them in,
 * waves.c; kinds 0xc, 0x13, 0x14, 0x17):
 *
 *   carriers   0x422817  0x14 bytes from 0x528f14 (0x4711b6 whole, 0x4711b8 falling)
 *   objects 1  0x422aa5  0x44 bytes from 0x52a908 (0x496334)
 *   objects 2  0x422cb8  0x52 bytes from 0x52aba2 (0x496650)
 *   objects 3  0x422fd0  0x54 bytes from 0x52aed4 (0x4967fc), which turn to their aim
 *
 * A record is in use while its first word is not 0 (2: shot down, playing its
 * end). Positions: x in half pixels of the playfield, y in 1/30 pixels (the
 * carriers: 1/60), drifting down with the level's speed; a record ends when
 * it is too far down (or, for the carriers, off to a side or above). None of
 * them fires while a speed list is followed, nor nearer to the player than 3
 * pixels (16.16 0x300000); the distance runs down a delay and sets the
 * bullets' speed (at least 0x470ff4, at most a limit). The hazards are
 * 0x41bc3e's (hazard_spawn, stage.c).
 */
#include "core.h"
#include "render.h"

#define G_LEFT          0x46ffa4u   /* word: records still to find */
#define G_DRIFT         0x4b1f98u   /* word: how far the level moves down this frame */
#define G_FRAME         0x46ffa0u
#define G_SPEED_LIST_ON 0x4b3ba2u   /* word: a speed list is being followed */
#define G_SHOT_MIN      0x470ff4u   /* word: the bullets' slowest speed */
#define G_SHOT_MAX      0x470ff6u   /* word: and fastest */
#define G_SHOT_SPEED    0x46ffc4u   /* dword */
#define G_SHOT_STEP     0x46ff40u   /* the bullet spawner's and the hazards' values (stage.c) */
#define G_SHOT_SPREAD   0x46ff42u
#define G_SHOT_ANGLE    0x46ff44u
#define G_SHOT_EFFECT   0x46ff84u
#define G_AIM_X         0x46ffc8u   /* dword: the aim Core_PlayerDistance leaves */
#define G_GUN_Y         0x46ff4cu   /* words: where objects 2 and 3 fire from */
#define G_GUN_X         0x46ff4eu
#define G_CENTRE_Y      0x46ff50u   /* words: objects 3's centre */
#define G_CENTRE_X      0x46ff52u
#define MUZZLE          0x4b0600u   /* the muzzle effect's pictures */

#define CARRIERS        0x4711b6u   /* words: carriers whole, and falling */
#define FALLING         0x4711b8u
#define CARRIER_BLINK   0x4711bau   /* byte: frames per step of the light */
#define CARRIER_FALL    0x4711bbu   /* byte: frames per step of the fall's pictures */
#define CARRIER_DELAY   0x4711bcu   /* word: the gun's delay */
#define CARRIER_SPRITES 0x4711c0u   /* dword: their sprites in the arena */
#define CARRIER_FRAMES  0x4711c4u   /* words: offsets of the body's pictures (+0, +2 blinking, then the fall) */
#define CARRIER_LIGHTS  0x4711dau   /* words: offsets of the light's pictures */

static int16_t sw(uint32_t at) { return (int16_t)rd16(at); }
static void add_at(uint32_t at, uint16_t v) { wr16(at, (uint16_t)(rd16(at) + v)); }

/* DIV r/m8 and DIV r/m16 with DX = 0, as the original: a zero divisor traps. */
static uint8_t rem8(uint8_t a, uint8_t d)
{
    if (!d) rt_divide_error();
    return (uint8_t)(a % d);
}
static uint16_t rem16(uint16_t a, uint16_t d)
{
    if (!d) rt_divide_error();
    return (uint16_t)(a % d);
}

/* The aim at the nearer player from (x, y): false when the point is out of
 * sight or the player too near; else the bullets' speed (at most `top`) to
 * G_SHOT_SPEED, the distance (EBX) in *dist and, clamped to [lo, hi], the
 * step it takes off the delay in *step. */
static bool aim(uint16_t y, uint16_t x, uint16_t top, uint16_t lo, uint16_t hi, uint32_t *dist, uint16_t *step)
{
    if (!player_distance(y, x, dist) || *dist < 0x300000u) return false;
    const uint16_t d = (uint16_t)(*dist >> 20);
    uint16_t v = d < rd16(G_SHOT_MIN) ? rd16(G_SHOT_MIN) : d;
    if (v > top) v = top;
    wr32(G_SHOT_SPEED, v);
    *step = d < lo ? lo : d > hi ? hi : d;
    return true;
}

/* The delay at `at` less `step`: true when it has run out (SUB; JG). */
static bool runs_out(uint32_t at, uint16_t step)
{
    const int16_t old = sw(at);
    wr16(at, (uint16_t)(old - step));
    return old <= (int16_t)step;
}

/* The bullets of `type` along the aim: the spread (pairs `pairs`, `step`
 * apart) and the muzzle effect. */
static void bullets(uint32_t dist, uint16_t type, uint16_t step, uint16_t pairs)
{
    wr16(G_SHOT_STEP, step);
    wr16(G_SHOT_SPREAD, pairs);
    wr16(G_SHOT_ANGLE, 0);
    wr32(G_SHOT_EFFECT, MUZZLE);
    spawn_bullets(dist, type);
}

/* A fan of `n` bullets from `angle`, `step` apart (0x41b6e8), without the
 * muzzle effect. */
static void fan(uint16_t angle, uint16_t step, uint16_t n, uint16_t type)
{
    wr32(G_SHOT_EFFECT, 0);
    spawn_fan(angle, step, n, type);
}

/* The hazards' values at 0x46ff3c.. . */
static void hazard_values(uint16_t v46, uint16_t v44, uint16_t v3c, uint16_t v42, uint16_t v3e, uint16_t v40,
                          uint16_t v48, uint32_t effect)
{
    wr16(0x46ff46u, v46);
    wr16(0x46ff44u, v44);
    wr16(0x46ff3cu, v3c);
    wr16(0x46ff42u, v42);
    wr16(0x46ff3eu, v3e);
    wr16(0x46ff40u, v40);
    wr16(0x46ff48u, v48);
    wr32(G_SHOT_EFFECT, effect);
}

/* The sprite of an object with its height h: y from its bottom, (y + 60 h)
 * / 60 - h, as the original rounds it; x halved after the scroll. */
static void draw(uint32_t data, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    const int16_t bottom = (int16_t)(uint16_t)(y + (uint16_t)(h * 0x3c));
    sprite_draw(data, (uint16_t)((int16_t)(uint16_t)(x - rd16(G_SCROLL_X)) >> 1), (uint16_t)(bottom / 0x3c - h), w, h);
}

/* Each record of a table in use, `count` (a sum for the carriers) of them. */
static void each(uint16_t count, uint32_t first, uint32_t stride, void (*step)(uint32_t e))
{
    if (!count) return;
    wr16(G_LEFT, count);
    uint32_t e = first;
    do {
        do e += stride; while (!rd16(e));
        step(e);
        wr16(G_LEFT, (uint16_t)(rd16(G_LEFT) - 1));
    } while (rd16(G_LEFT));
}

/* ---- the carriers (0x422817) ----------------------------------------------------------------
 *   +0 word 1, or 2 falling (shot down), +2 x, +4 y
 *   +6 word x step, +8 y step: from the list at +c (dword: an x and y step and
 *      their frames, 6 bytes each), for the frames in +a (0: for good);
 *      falling, +6 counts the frames and +8 is the body's picture
 *   +10 word the light's picture, +12 the gun's delay */

static void carrier_end(uint32_t e)
{
    const uint16_t was = rd16(e);
    wr16(e, 0);
    add_at(was == 1 ? CARRIERS : FALLING, 0xffff);
}

/* The light blinks (and the body with it): the picture's offset. */
static uint16_t carrier_blink(uint32_t e)
{
    const uint8_t t = rd8(G_FRAME);
    if (!rem8(t, rd8(CARRIER_BLINK))) {
        if (rd16(e + 0x10) == 0xc) wr16(e + 0x10, 0xfffe);
        add_at(e + 0x10, 2);
    }
    return (uint16_t)((t / rd8(CARRIER_BLINK)) & 2);
}

static void carrier_step(uint32_t e)
{
    add_at(e + 4, rd16(G_DRIFT));
    if (sw(e + 4) >= 0x3570) {
        carrier_end(e);
        return;
    }
    uint16_t picture;
    if (rd16(e) == 2) {
        add_at(e + 6, 1);
        if (sw(e + 6) >= 0) {
            if (!rem8(rd8(e + 6), rd8(CARRIER_FALL)) && rd16(e + 8) != 0x14) add_at(e + 8, 2);
            picture = rd16(e + 8);
        } else {
            picture = carrier_blink(e);
        }
    } else {
        if (rd16(e + 0xa)) {
            add_at(e + 0xa, 0xffff);
            if (!rd16(e + 0xa)) {
                const uint32_t s = rd32(e + 0xc);
                wr32(e + 6, rd32(s));
                wr16(e + 0xa, rd16(s + 4));
                wr32(e + 0xc, s + 6);
            }
        }
        add_at(e + 2, rd16(e + 6));
        if (sw(e + 2) < -0x40 || sw(e + 2) > 0x320) {
            carrier_end(e);
            return;
        }
        add_at(e + 4, rd16(e + 8));
        if (sw(e + 4) < 0 || sw(e + 4) > 0x3570) {
            carrier_end(e);
            return;
        }
        uint32_t dist;
        uint16_t step;
        if (!rd16(G_SPEED_LIST_ON)
            && aim((uint16_t)(rd16(e + 4) / 0x1e - 0x22), (uint16_t)(rd16(e + 2) + 0x16), rd16(G_SHOT_MAX), 2, 5, &dist, &step)
            && runs_out(e + 0x12, step)) {
            wr16(e + 0x12, rd16(CARRIER_DELAY));
            wr16(G_SHOT_SPREAD, 0);
            wr16(G_SHOT_ANGLE, 0);
            wr32(G_SHOT_EFFECT, MUZZLE);
            spawn_bullets(dist, 0);
            sound(0x447733u, 0);
        }
        picture = carrier_blink(e);
    }
    const uint32_t sprites = rd32(CARRIER_SPRITES) + rd32(G_ARENA_BASE);
    const uint16_t x = (uint16_t)((int16_t)(uint16_t)(rd16(e + 2) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t y = (uint16_t)(sw(e + 4) / 0x3c - 0x1c);
    sprite_draw(rd16(CARRIER_FRAMES + picture) + sprites, x, y, 0x1e, 0x1c);
    if (rd16(e) != 2) sprite_draw(rd16(CARRIER_LIGHTS + rd16(e + 0x10)) + sprites, (uint16_t)(x + 0xa), (uint16_t)(y + 0xc), 8, 2);
}

/* ---- objects 1 (0x422aa5) --------------------------------------------------------------------
 *   +2 dword the list of moves (10 bytes each, copied to +6; a first word of
 *      -1 ends the object), +6 word 0: it may fire, +8 the picture's offset,
 *   +a the move's frames, +c x step, +e y step, +10 x, +12 y (1/30 pixels)
 *   +14 the gun's delay, +16 its start, +18 the pictures, +1c their sprites,
 *   +20 width, +22 height, +34 / +36 the gun's place, +38 the bullets' type,
 *   +3a the picture that fires, +3c the last one, +3e the first, +40 frames
 *   per picture, +42 their count */

static void object1_end(uint32_t e)
{
    wr16(e, 0);
    add_at(0x496334u, 0xffff);
}

static void object1_step(uint32_t e)
{
    if (sw(e + 0x12) >= 0x2ee0) {
        object1_end(e);
        return;
    }
    add_at(e + 0xa, 0xffff);
    if (!rd16(e + 0xa)) {
        const uint32_t s = rd32(e + 2);
        if (rd16(s) == 0xffff) {
            object1_end(e);
            return;
        }
        wr32(e + 6, rd32(s));
        wr32(e + 0xa, rd32(s + 4));
        wr16(e + 0xe, rd16(s + 8));
        wr32(e + 2, s + 10);
    }
    add_at(e + 0x10, rd16(e + 0xc));
    add_at(e + 0x12, (uint16_t)(rd16(e + 0xe) + rd16(G_DRIFT)));
    uint32_t dist;
    uint16_t step;
    if (!rd16(G_SPEED_LIST_ON) && !rd16(e + 6)
        && aim((uint16_t)(sw(e + 0x12) / 0x1e + rd16(e + 0x36)), (uint16_t)(sw(e + 0x10) / 0x1e + rd16(e + 0x34)),
               rd16(G_SHOT_MAX), 2, 0xa, &dist, &step)) {
        if (runs_out(e + 0x14, step)) {
            wr16(e + 0x14, rd16(e + 0x16));
            wr16(e + 8, rd16(e + 0x3e));
            wr16(e + 0x42, 0);
        }
        if (rd16(e + 8) > rd16(e + 0x3c)) {
            add_at(e + 0x42, 1);
            if (!rem16(rd16(e + 0x42), rd16(e + 0x40))) {
                if (rd16(e + 8) == rd16(e + 0x3a)) {
                    bullets(dist, rd16(e + 0x38), 0, 0);
                    sound(0x44777bu, 0);
                }
                add_at(e + 8, (uint16_t)-4);
            }
        }
    }
    draw(rd32(rd16(e + 8) + rd32(e + 0x18)) + rd32(e + 0x1c) + rd32(G_ARENA_BASE),
         (uint16_t)(sw(e + 0x10) / 0x1e), rd16(e + 0x12), rd16(e + 0x20), rd16(e + 0x22));
}

/* ---- objects 2 (0x422cb8) and 3 (0x422fd0) -----------------------------------------------------
 *   +2 dword the list of (+6, +8) pairs, +6 word 0: it may fire, +8 frames
 *   left of the pair, +a x, +c y (1/30 pixels), +e the picture's offset, +10
 *   frames since the gun started (shot down: since then), +12 the gun's
 *   delay, +14 its start, +16 the fan's angle, +18 the spread or step, +1a
 *   the pairs or count, +1c byte how it fires (0 bullets, 1 a fan, 2 a
 *   hazard, 3 a ring of hazards; bit 15: the delay runs one a frame), +1e
 *   the pictures, +22 the end's, +26 their sprites, +2a width, +2c height,
 *   +3e / +40 the gun's place, +42 the bullets' type
 * objects 2: +44 the first picture, +46 the one that fires, +48 the
 *   picture the gun starts at, +4c frames per picture, +4e frames per
 *   picture of the end, +50 the bullets' or hazards' fastest speed
 * objects 3: +46 frames per picture of the end, +48 the gun's distance from
 *   the centre, +4a the centre's y below the position, +4c the fastest
 *   speed, +4e the direction it turns to (0..0x47, 5 degrees each), +50 its
 *   step, +52 the direction it faces */

static void object_end(uint32_t e, uint32_t count)
{
    wr16(e, 0);
    add_at(count, 0xffff);
}

/* The next pair of the list when its frames run out. */
static void next_pair(uint32_t e)
{
    add_at(e + 8, 0xffff);
    if (!rd16(e + 8)) {
        const uint32_t s = rd32(e + 2);
        wr32(e + 6, rd32(s));
        wr32(e + 2, s + 4);
    }
}

static void object_draw(uint32_t e, uint32_t picture)
{
    draw(rd32(picture) + rd32(e + 0x26) + rd32(G_ARENA_BASE), rd16(e + 0xa), rd16(e + 0xc), rd16(e + 0x2a), rd16(e + 0x2c));
}

static void object2_fire(uint32_t e, uint32_t dist)
{
    switch (rd8(e + 0x1c)) {
    case 0:
        bullets(dist, rd16(e + 0x42), rd16(e + 0x18), rd16(e + 0x1a));
        sound(0x447733u, 0);
        break;
    case 1:
        fan(rd16(e + 0x16), rd16(e + 0x18), rd16(e + 0x1a), rd16(e + 0x42));
        sound(0x447733u, 0);
        break;
    case 2: {
        wr16(G_SHOT_ANGLE, 0);
        wr32(G_AIM_X, 0u - rd32(G_AIM_X));
        const uint16_t angle = (uint16_t)(wrap_angle((uint16_t)(lookup_signed(dist) + rd16(G_SHOT_ANGLE))) << 2);
        hazard_values(0x28, 4, 0x1e, rd16(e + 0x50), rd16(e + 0x50), 0, 0x2bc, 0);
        hazard_spawn((uint16_t)(rd16(G_GUN_X) - rd16(G_SCROLL_X)), rd16(G_GUN_Y), angle, rd16(e + 0x42));
        sound(0x447757u, 0);
        break;
    }
    }
}

static void object2_step(uint32_t e)
{
    add_at(e + 0xc, rd16(G_DRIFT));
    if (sw(e + 0xc) >= 0x2ee0) {
        object_end(e, 0x496650u);
        return;
    }
    next_pair(e);
    if (rd16(e) == 2) {
        add_at(e + 0x10, 1);
        if (sw(e + 0x10) < 0) return;
        if (!rem16(rd16(e + 0x10), rd16(e + 0x4e)) && rd16(e + 0xe)) add_at(e + 0xe, (uint16_t)-4);
        object_draw(e, rd32(e + 0x22) + rd16(e + 0xe));
        return;
    }
    uint32_t dist;
    uint16_t step;
    if (!rd16(G_SPEED_LIST_ON) && !rd16(e + 6)) {
        const uint16_t y = (uint16_t)(sw(e + 0xc) / 0x1e + rd16(e + 0x40)), x = (uint16_t)(rd16(e + 0xa) + rd16(e + 0x3e));
        wr16(G_GUN_Y, y);
        wr16(G_GUN_X, x);
        if (aim(y, x, rd16(e + 0x50), 4, 8, &dist, &step)) {
            if (rd16(e + 0x1c) & 0x8000) step = 1;
            if (runs_out(e + 0x12, step)) {
                wr16(e + 0x12, rd16(e + 0x14));
                wr16(e + 0xe, rd16(e + 0x48));
                wr16(e + 0x10, 0);
            }
            add_at(e + 0x10, 1);
            if (!rem16(rd16(e + 0x10), rd16(e + 0x4c))) {
                if (rd16(e + 0xe) == rd16(e + 0x46)) object2_fire(e, dist);
                add_at(e + 0xe, (uint16_t)-4);
                if (sw(e + 0xe) < 0) wr16(e + 0xe, rd16(e + 0x44));
            }
        }
    }
    object_draw(e, rd32(e + 0x1e) + rd16(e + 0xe));
}

/* Objects 3: the centre moved by `radius` (+48) along the direction `index`
 * of the sine/cosine pairs (Core_VectorOffset, 0x4233c9). */
static void around(uint32_t e, uint16_t index, uint16_t *y, uint16_t *x)
{
    const uint32_t at = ((uint32_t)index << 2) + rd32(G_ARENA_BASE), radius = rd16(e + 0x48);
    const int32_t dy = (int32_t)((uint32_t)(int32_t)sw(at + 0x1f4f74) * radius * 0xd5u) >> 22;
    const int32_t dx = (int32_t)((uint32_t)(int32_t)sw(at + 0x1f4f76) * radius) >> 14;
    *x = (uint16_t)(rd16(G_CENTRE_X) + (uint16_t)dx);
    *y = (uint16_t)(rd16(G_CENTRE_Y) - (uint16_t)dy);
}

/* Objects 3 turn a step at a time (+50) to the direction (+4e); there, they
 * look for the nearer player again: a new direction and the way to turn
 * (doubled, and both made even, when it crosses from below 0x24). */
static void object3_turn(uint32_t e)
{
    if (rd16(e + 0x52) != rd16(e + 0x4e)) {
        int16_t a = (int16_t)(uint16_t)(rd16(e + 0x52) + rd16(e + 0x50));
        if (a >= 0x48) a = (int16_t)(a - 0x48);
        else if (a < 0) a = (int16_t)(a + 0x48);
        wr16(e + 0x52, (uint16_t)a);
        return;
    }
    const uint16_t x = (uint16_t)(rd16(e + 0xa) + rd16(e + 0x48) - rd16(G_SCROLL_X));
    const uint16_t y = (uint16_t)((int16_t)(uint16_t)(rd16(e + 0xc) + rd16(e + 0x4a)) / 0x1e);
    pick_nearer_player(y, x);
    const uint32_t vx = (uint32_t)(int32_t)(int16_t)(uint16_t)(rd16(G_TARGET_X) + 0x20 - x) << 5;
    const uint32_t vy = (uint32_t)((int32_t)((uint32_t)(int32_t)(int16_t)(uint16_t)(y - (uint16_t)(rd16(G_TARGET_Y) + 0x24)) * 0x13333u) >> 11);
    int16_t a = (int16_t)(uint16_t)(vector_angle(vx, vy) + 5);
    if (a >= 0x2d0) a = (int16_t)(a - 0x2d0);
    else if (a < 0) a = (int16_t)(a + 0x2d0);
    const uint16_t to = (uint16_t)((uint16_t)a / 10);
    const bool was_low = sw(e + 0x4e) < 0x24, now_low = (int16_t)to < 0x24;
    wr16(e + 0x4e, to);
    int16_t d = (int16_t)(uint16_t)(to - rd16(e + 0x52));
    if (d > 0x24) d = (int16_t)(d - 0x48);
    else if (d < -0x24) d = (int16_t)(d + 0x48);
    int16_t way = d < 0 ? -1 : 1;
    if (was_low && !now_low) {
        way = (int16_t)(-way * 2);
        wr16(e + 0x52, rd16(e + 0x52) & 0xfffe);
        wr16(e + 0x4e, rd16(e + 0x4e) & 0xfffe);
    }
    wr16(e + 0x50, (uint16_t)way);
}

static void object3_fire(uint32_t e)
{
    const uint16_t facing = rd16(e + 0x52);
    wr16(G_CENTRE_Y, (uint16_t)(sw(e + 0xc) / 0x1e + rd16(e + 0x40)));
    wr16(G_CENTRE_X, (uint16_t)(rd16(e + 0xa) + rd16(e + 0x3e)));
    uint16_t y, x;
    around(e, (uint16_t)(facing * 0xa), &y, &x);
    wr16(G_GUN_Y, y);
    wr16(G_GUN_X, x);
    uint32_t dist;
    uint16_t step;
    if (!aim(y, x, rd16(e + 0x4c), 3, 6, &dist, &step)) return;
    if (rd16(e + 0x1c) & 0x8000) step = 1;
    if (!runs_out(e + 0x12, step)) return;
    wr16(e + 0x12, rd16(e + 0x14));
    switch (rd8(e + 0x1c)) {
    case 0:
        bullets(dist, rd16(e + 0x42), rd16(e + 0x18), rd16(e + 0x1a));
        sound(0x44777bu, 0);
        break;
    case 1:
        fan(rd16(e + 0x16), rd16(e + 0x18), rd16(e + 0x1a), rd16(e + 0x42));
        sound(0x44777bu, 0);
        break;
    case 2:
        wr16(G_SHOT_ANGLE, 0);
        hazard_values(0x28, 4, 0x1e, rd16(e + 0x4c), rd16(e + 0x4c), 0, 0x2bc, 0);
        hazard_spawn((uint16_t)(rd16(G_GUN_X) - rd16(G_SCROLL_X)), rd16(G_GUN_Y), (uint16_t)(facing * 0x28), rd16(e + 0x42));
        sound(0x447757u, 0);
        break;
    case 3: {
        uint16_t angle = (uint16_t)(facing * 0xa + rd16(e + 0x16)), n = rd16(e + 0x1a);
        do {
            angle = wrap_angle(angle);
            hazard_values(0, 0, 1, rd16(e + 0x4c), 0x140, 4, 0x2710, MUZZLE);
            around(e, angle, &y, &x);
            hazard_spawn((uint16_t)(x - rd16(G_SCROLL_X)), y, (uint16_t)(facing * 0x28), rd16(e + 0x42));
            angle = (uint16_t)(angle + rd16(e + 0x18));
        } while (--n);
        sound(0x447757u, 0);
        break;
    }
    }
}

static void object3_step(uint32_t e)
{
    add_at(e + 0xc, rd16(G_DRIFT));
    if (sw(e + 0xc) >= 0x2ee0) {
        object_end(e, 0x4967fcu);
        return;
    }
    if (rd16(e) == 2) {
        add_at(e + 0x10, 1);
        if (sw(e + 0x10) < 0) return;
        const uint32_t picture = rd16(e + 0xe) + rd32(e + 0x22);
        if (!rem16(rd16(e + 0x10), rd16(e + 0x46)) && rd16(e + 0xe)) add_at(e + 0xe, (uint16_t)-4);
        object_draw(e, picture);
        return;
    }
    next_pair(e);
    object3_turn(e);
    if (!rd16(G_SPEED_LIST_ON) && !rd16(e + 6) && rd16(e + 0x52) == rd16(e + 0x4e)) object3_fire(e);
    object_draw(e, ((uint32_t)rd16(e + 0x52) << 2) + rd32(e + 0x1e));
}

/* ScriptObjects_Step (0x4227ee). */
HAND_FN(4227ee)
{
    const entry_regs saved = entry_regs_save();
    core_call(f_434e68, 0x4227f3u);
    core_call(f_434ee0, 0x4227f8u);
    core_call(f_434f67, 0x4227fdu);
    core_call(f_434fec, 0x422802u);
    each((uint16_t)(rd16(CARRIERS) + rd16(FALLING)), 0x528f14u, 0x14, carrier_step);
    each(rd16(0x496334u), 0x52a908u, 0x44, object1_step);
    each(rd16(0x496650u), 0x52aba2u, 0x52, object2_step);
    each(rd16(0x4967fcu), 0x52aed4u, 0x54, object3_step);
    entry_regs_restore(&saved);
    x86_ret();
}
