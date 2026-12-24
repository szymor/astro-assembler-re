/*
 * The level script's objects (stage C, docs/plan.md), in plain C: the frame's
 * step 0x4227ee, which first runs the players' shots against the four tables
 * (collide.c) and then moves, aims and draws them (the script fills them in,
 * waves.c; kinds 0xc, 0x13, 0x14, 0x17):
 *
 *   carriers   0x422817  carrier_record (state.h)
 *   objects 1  0x422aa5  object1_record
 *   objects 2  0x422cb8  object2_record
 *   objects 3  0x422fd0  object3_record, which turn to their aim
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

/* ---- the carriers (0x422817) ---------------------------------------------------------------- */

static void carrier_end(uint32_t e)
{
    const uint16_t was = GET(carrier_record, e, state);
    SET(carrier_record, e, state, 0);
    add_at(was == 1 ? CARRIERS_COUNT : CARRIERS_FALLING, 0xffff);
}

/* The light blinks (and the body with it): the picture's offset. */
static uint16_t carrier_blink(uint32_t e)
{
    const uint8_t t = rd8(G_FRAME);
    if (!rem8(t, rd8(CARRIER_BLINK))) {
        if (GET(carrier_record, e, light) == 0xc) SET(carrier_record, e, light, 0xfffe);
        add_at(AT(carrier_record, e, light), 2);
    }
    return (uint16_t)((t / rd8(CARRIER_BLINK)) & 2);
}

static void carrier_step(uint32_t e)
{
    add_at(AT(carrier_record, e, y), rd16(G_DRIFT));
    if (sw(AT(carrier_record, e, y)) >= 0x3570) {
        carrier_end(e);
        return;
    }
    uint16_t picture;
    if (GET(carrier_record, e, state) == 2) {
        add_at(AT(carrier_record, e, dx), 1);
        if (sw(AT(carrier_record, e, dx)) >= 0) {
            if (!rem8(rd8(AT(carrier_record, e, dx)), rd8(CARRIER_FALL)) && GET(carrier_record, e, dy) != 0x14) add_at(AT(carrier_record, e, dy), 2);
            picture = GET(carrier_record, e, dy);
        } else {
            picture = carrier_blink(e);
        }
    } else {
        if (GET(carrier_record, e, frames)) {
            add_at(AT(carrier_record, e, frames), 0xffff);
            if (!GET(carrier_record, e, frames)) {
                const uint32_t s = GET(carrier_record, e, steps);
                wr32(AT(carrier_record, e, dx), rd32(s));
                SET(carrier_record, e, frames, rd16(s + 4));
                SET(carrier_record, e, steps, s + 6);
            }
        }
        add_at(AT(carrier_record, e, x), GET(carrier_record, e, dx));
        if (sw(AT(carrier_record, e, x)) < -0x40 || sw(AT(carrier_record, e, x)) > 0x320) {
            carrier_end(e);
            return;
        }
        add_at(AT(carrier_record, e, y), GET(carrier_record, e, dy));
        if (sw(AT(carrier_record, e, y)) < 0 || sw(AT(carrier_record, e, y)) > 0x3570) {
            carrier_end(e);
            return;
        }
        uint32_t dist;
        uint16_t step;
        if (!rd16(G_SPEED_LIST_ON)
            && aim((uint16_t)(GET(carrier_record, e, y) / 0x1e - 0x22), (uint16_t)(GET(carrier_record, e, x) + 0x16),
                   rd16(G_SHOT_MAX), 2, 5, &dist, &step)
            && runs_out(AT(carrier_record, e, fire_left), step)) {
            SET(carrier_record, e, fire_left, rd16(CARRIER_DELAY));
            wr16(G_SHOT_SPREAD, 0);
            wr16(G_SHOT_ANGLE, 0);
            wr32(G_SHOT_EFFECT, MUZZLE);
            spawn_bullets(dist, 0);
            sound(0x447733u, 0);
        }
        picture = carrier_blink(e);
    }
    const uint32_t sprites = rd32(CARRIER_SPRITES) + rd32(G_ARENA_BASE);
    const uint16_t x = (uint16_t)((int16_t)(uint16_t)(GET(carrier_record, e, x) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t y = (uint16_t)(sw(AT(carrier_record, e, y)) / 0x3c - 0x1c);
    sprite_draw(rd16(CARRIER_FRAMES + picture) + sprites, x, y, 0x1e, 0x1c);
    if (GET(carrier_record, e, state) != 2)
        sprite_draw(rd16(CARRIER_LIGHTS + GET(carrier_record, e, light)) + sprites, (uint16_t)(x + 0xa), (uint16_t)(y + 0xc), 8, 2);
}

/* ---- objects 1 (0x422aa5) -------------------------------------------------------------------- */

static void object1_end(uint32_t e)
{
    SET(object1_record, e, state, 0);
    add_at(OBJECTS1_COUNT, 0xffff);
}

static void object1_step(uint32_t e)
{
    if (sw(AT(object1_record, e, y)) >= 0x2ee0) {
        object1_end(e);
        return;
    }
    add_at(AT(object1_record, e, frames), 0xffff);
    if (!GET(object1_record, e, frames)) {
        const uint32_t s = GET(object1_record, e, moves);
        if (rd16(s) == 0xffff) {
            object1_end(e);
            return;
        }
        wr32(AT(object1_record, e, no_fire), rd32(s));
        wr32(AT(object1_record, e, frames), rd32(s + 4));
        SET(object1_record, e, dy, rd16(s + 8));
        SET(object1_record, e, moves, s + 10);
    }
    add_at(AT(object1_record, e, x), GET(object1_record, e, dx));
    add_at(AT(object1_record, e, y), (uint16_t)(GET(object1_record, e, dy) + rd16(G_DRIFT)));
    uint32_t dist;
    uint16_t step;
    if (!rd16(G_SPEED_LIST_ON) && !GET(object1_record, e, no_fire)
        && aim((uint16_t)(sw(AT(object1_record, e, y)) / 0x1e + GET(object1_record, e, kind.gun_y)),
               (uint16_t)(sw(AT(object1_record, e, x)) / 0x1e + GET(object1_record, e, kind.gun_x)), rd16(G_SHOT_MAX), 2, 0xa, &dist, &step)) {
        if (runs_out(AT(object1_record, e, fire_left), step)) {
            SET(object1_record, e, fire_left, GET(object1_record, e, fire_delay));
            SET(object1_record, e, picture, GET(object1_record, e, kind.first));
            SET(object1_record, e, clock, 0);
        }
        if (GET(object1_record, e, picture) > GET(object1_record, e, kind.last)) {
            add_at(AT(object1_record, e, clock), 1);
            if (!rem16(GET(object1_record, e, clock), GET(object1_record, e, kind.every))) {
                if (GET(object1_record, e, picture) == GET(object1_record, e, kind.fires)) {
                    bullets(dist, GET(object1_record, e, kind.shot_type), 0, 0);
                    sound(0x44777bu, 0);
                }
                add_at(AT(object1_record, e, picture), (uint16_t)-4);
            }
        }
    }
    draw(rd32(GET(object1_record, e, picture) + GET(object1_record, e, kind.pictures)) + GET(object1_record, e, kind.sprites) + rd32(G_ARENA_BASE),
         (uint16_t)(sw(AT(object1_record, e, x)) / 0x1e), GET(object1_record, e, y), GET(object1_record, e, kind.w), GET(object1_record, e, kind.h));
}

/* ---- objects 2 (0x422cb8) and 3 (0x422fd0) ----------------------------------------------------- */

static void object_end(uint32_t e, uint32_t count)
{
    SET(gun_object, e, state, 0);
    add_at(count, 0xffff);
}

/* The next pair of the list when its frames run out. */
static void next_pair(uint32_t e)
{
    add_at(AT(gun_object, e, frames), 0xffff);
    if (!GET(gun_object, e, frames)) {
        const uint32_t s = GET(gun_object, e, pairs);
        wr32(AT(gun_object, e, no_fire), rd32(s));
        SET(gun_object, e, pairs, s + 4);
    }
}

static void object_draw(uint32_t e, uint32_t picture)
{
    draw(rd32(picture) + GET(gun_object, e, sprites) + rd32(G_ARENA_BASE), GET(gun_object, e, x), GET(gun_object, e, y),
         GET(gun_object, e, w), GET(gun_object, e, h));
}

static void object2_fire(uint32_t e, uint32_t dist)
{
    switch (rd8(AT(gun_object, e, mode))) {
    case 0:
        bullets(dist, GET(gun_object, e, shot_type), GET(gun_object, e, step), GET(gun_object, e, shots));
        sound(0x447733u, 0);
        break;
    case 1:
        fan(GET(gun_object, e, angle), GET(gun_object, e, step), GET(gun_object, e, shots), GET(gun_object, e, shot_type));
        sound(0x447733u, 0);
        break;
    case 2: {
        wr16(G_SHOT_ANGLE, 0);
        wr32(G_AIM_X, 0u - rd32(G_AIM_X));
        const uint16_t angle = (uint16_t)(wrap_angle((uint16_t)(lookup_signed(dist) + rd16(G_SHOT_ANGLE))) << 2);
        hazard_values(0x28, 4, 0x1e, GET(object2_record, e, shot_max), GET(object2_record, e, shot_max), 0, 0x2bc, 0);
        hazard_spawn((uint16_t)(rd16(G_GUN_X) - rd16(G_SCROLL_X)), rd16(G_GUN_Y), angle, GET(gun_object, e, shot_type));
        sound(0x447757u, 0);
        break;
    }
    }
}

static void object2_step(uint32_t e)
{
    add_at(AT(gun_object, e, y), rd16(G_DRIFT));
    if (sw(AT(gun_object, e, y)) >= 0x2ee0) {
        object_end(e, OBJECTS2_COUNT);
        return;
    }
    next_pair(e);
    if (GET(gun_object, e, state) == 2) {
        add_at(AT(gun_object, e, clock), 1);
        if (sw(AT(gun_object, e, clock)) < 0) return;
        if (!rem16(GET(gun_object, e, clock), GET(object2_record, e, end_every)) && GET(gun_object, e, picture))
            add_at(AT(gun_object, e, picture), (uint16_t)-4);
        object_draw(e, GET(gun_object, e, end_pictures) + GET(gun_object, e, picture));
        return;
    }
    uint32_t dist;
    uint16_t step;
    if (!rd16(G_SPEED_LIST_ON) && !GET(gun_object, e, no_fire)) {
        const uint16_t y = (uint16_t)(sw(AT(gun_object, e, y)) / 0x1e + GET(gun_object, e, gun_y));
        const uint16_t x = (uint16_t)(GET(gun_object, e, x) + GET(gun_object, e, gun_x));
        wr16(G_GUN_Y, y);
        wr16(G_GUN_X, x);
        if (aim(y, x, GET(object2_record, e, shot_max), 4, 8, &dist, &step)) {
            if (GET(gun_object, e, mode) & 0x8000) step = 1;
            if (runs_out(AT(gun_object, e, fire_left), step)) {
                SET(gun_object, e, fire_left, GET(gun_object, e, fire_delay));
                SET(gun_object, e, picture, GET(object2_record, e, starts));
                SET(gun_object, e, clock, 0);
            }
            add_at(AT(gun_object, e, clock), 1);
            if (!rem16(GET(gun_object, e, clock), GET(object2_record, e, every))) {
                if (GET(gun_object, e, picture) == GET(object2_record, e, fires)) object2_fire(e, dist);
                add_at(AT(gun_object, e, picture), (uint16_t)-4);
                if (sw(AT(gun_object, e, picture)) < 0) SET(gun_object, e, picture, GET(object2_record, e, rest));
            }
        }
    }
    object_draw(e, GET(gun_object, e, pictures) + GET(gun_object, e, picture));
}

/* Objects 3: the centre moved by its radius along the direction `index`
 * of the sine/cosine pairs (Core_VectorOffset, 0x4233c9). */
static void around(uint32_t e, uint16_t index, uint16_t *y, uint16_t *x)
{
    const uint32_t at = ((uint32_t)index << 2) + rd32(G_ARENA_BASE), radius = GET(object3_record, e, radius);
    const int32_t dy = (int32_t)((uint32_t)(int32_t)sw(at + 0x1f4f74) * radius * 0xd5u) >> 22;
    const int32_t dx = (int32_t)((uint32_t)(int32_t)sw(at + 0x1f4f76) * radius) >> 14;
    *x = (uint16_t)(rd16(G_CENTRE_X) + (uint16_t)dx);
    *y = (uint16_t)(rd16(G_CENTRE_Y) - (uint16_t)dy);
}

/* Objects 3 turn a step (`way`) at a time to the direction `to`; there, they
 * look for the nearer player again: a new direction and the way to turn
 * (doubled, and both made even, when it crosses from below 0x24). */
static void object3_turn(uint32_t e)
{
    if (GET(object3_record, e, direction) != GET(object3_record, e, to)) {
        int16_t a = (int16_t)(uint16_t)(GET(object3_record, e, direction) + GET(object3_record, e, way));
        if (a >= 0x48) a = (int16_t)(a - 0x48);
        else if (a < 0) a = (int16_t)(a + 0x48);
        SET(object3_record, e, direction, (uint16_t)a);
        return;
    }
    const uint16_t x = (uint16_t)(GET(gun_object, e, x) + GET(object3_record, e, radius) - rd16(G_SCROLL_X));
    const uint16_t y = (uint16_t)((int16_t)(uint16_t)(GET(gun_object, e, y) + GET(object3_record, e, centre_y)) / 0x1e);
    pick_nearer_player(y, x);
    const uint32_t vx = (uint32_t)(int32_t)(int16_t)(uint16_t)(rd16(G_TARGET_X) + 0x20 - x) << 5;
    const uint32_t vy = (uint32_t)((int32_t)((uint32_t)(int32_t)(int16_t)(uint16_t)(y - (uint16_t)(rd16(G_TARGET_Y) + 0x24)) * 0x13333u) >> 11);
    int16_t a = (int16_t)(uint16_t)(vector_angle(vx, vy) + 5);
    if (a >= 0x2d0) a = (int16_t)(a - 0x2d0);
    else if (a < 0) a = (int16_t)(a + 0x2d0);
    const uint16_t to = (uint16_t)((uint16_t)a / 10);
    const bool was_low = sw(AT(object3_record, e, to)) < 0x24, now_low = (int16_t)to < 0x24;
    SET(object3_record, e, to, to);
    int16_t d = (int16_t)(uint16_t)(to - GET(object3_record, e, direction));
    if (d > 0x24) d = (int16_t)(d - 0x48);
    else if (d < -0x24) d = (int16_t)(d + 0x48);
    int16_t way = d < 0 ? -1 : 1;
    if (was_low && !now_low) {
        way = (int16_t)(-way * 2);
        SET(object3_record, e, direction, GET(object3_record, e, direction) & 0xfffe);
        SET(object3_record, e, to, GET(object3_record, e, to) & 0xfffe);
    }
    SET(object3_record, e, way, (uint16_t)way);
}

static void object3_fire(uint32_t e)
{
    const uint16_t facing = GET(object3_record, e, direction);
    wr16(G_CENTRE_Y, (uint16_t)(sw(AT(gun_object, e, y)) / 0x1e + GET(gun_object, e, gun_y)));
    wr16(G_CENTRE_X, (uint16_t)(GET(gun_object, e, x) + GET(gun_object, e, gun_x)));
    uint16_t y, x;
    around(e, (uint16_t)(facing * 0xa), &y, &x);
    wr16(G_GUN_Y, y);
    wr16(G_GUN_X, x);
    uint32_t dist;
    uint16_t step;
    if (!aim(y, x, GET(object3_record, e, shot_max), 3, 6, &dist, &step)) return;
    if (GET(gun_object, e, mode) & 0x8000) step = 1;
    if (!runs_out(AT(gun_object, e, fire_left), step)) return;
    SET(gun_object, e, fire_left, GET(gun_object, e, fire_delay));
    switch (rd8(AT(gun_object, e, mode))) {
    case 0:
        bullets(dist, GET(gun_object, e, shot_type), GET(gun_object, e, step), GET(gun_object, e, shots));
        sound(0x44777bu, 0);
        break;
    case 1:
        fan(GET(gun_object, e, angle), GET(gun_object, e, step), GET(gun_object, e, shots), GET(gun_object, e, shot_type));
        sound(0x44777bu, 0);
        break;
    case 2:
        wr16(G_SHOT_ANGLE, 0);
        hazard_values(0x28, 4, 0x1e, GET(object3_record, e, shot_max), GET(object3_record, e, shot_max), 0, 0x2bc, 0);
        hazard_spawn((uint16_t)(rd16(G_GUN_X) - rd16(G_SCROLL_X)), rd16(G_GUN_Y), (uint16_t)(facing * 0x28), GET(gun_object, e, shot_type));
        sound(0x447757u, 0);
        break;
    case 3: {
        uint16_t angle = (uint16_t)(facing * 0xa + GET(gun_object, e, angle)), n = GET(gun_object, e, shots);
        do {
            angle = wrap_angle(angle);
            hazard_values(0, 0, 1, GET(object3_record, e, shot_max), 0x140, 4, 0x2710, MUZZLE);
            around(e, angle, &y, &x);
            hazard_spawn((uint16_t)(x - rd16(G_SCROLL_X)), y, (uint16_t)(facing * 0x28), GET(gun_object, e, shot_type));
            angle = (uint16_t)(angle + GET(gun_object, e, step));
        } while (--n);
        sound(0x447757u, 0);
        break;
    }
    }
}

static void object3_step(uint32_t e)
{
    add_at(AT(gun_object, e, y), rd16(G_DRIFT));
    if (sw(AT(gun_object, e, y)) >= 0x2ee0) {
        object_end(e, OBJECTS3_COUNT);
        return;
    }
    if (GET(gun_object, e, state) == 2) {
        add_at(AT(gun_object, e, clock), 1);
        if (sw(AT(gun_object, e, clock)) < 0) return;
        const uint32_t picture = GET(gun_object, e, picture) + GET(gun_object, e, end_pictures);
        if (!rem16(GET(gun_object, e, clock), GET(object3_record, e, end_every)) && GET(gun_object, e, picture))
            add_at(AT(gun_object, e, picture), (uint16_t)-4);
        object_draw(e, picture);
        return;
    }
    next_pair(e);
    object3_turn(e);
    if (!rd16(G_SPEED_LIST_ON) && !GET(gun_object, e, no_fire) && GET(object3_record, e, direction) == GET(object3_record, e, to)) object3_fire(e);
    object_draw(e, ((uint32_t)GET(object3_record, e, direction) << 2) + GET(gun_object, e, pictures));
}

/* ScriptObjects_Step (0x4227ee). */
HAND_FN(4227ee)
{
    const entry_regs saved = entry_regs_save();
    core_call(f_434e68, 0x4227f3u);
    core_call(f_434ee0, 0x4227f8u);
    core_call(f_434f67, 0x4227fdu);
    core_call(f_434fec, 0x422802u);
    each((uint16_t)(rd16(CARRIERS_COUNT) + rd16(CARRIERS_FALLING)), CARRIERS, sizeof(carrier_record), carrier_step);
    each(rd16(OBJECTS1_COUNT), OBJECTS1, sizeof(object1_record), object1_step);
    each(rd16(OBJECTS2_COUNT), OBJECTS2, sizeof(object2_record), object2_step);
    each(rd16(OBJECTS3_COUNT), OBJECTS3, sizeof(object3_record), object3_step);
    entry_regs_restore(&saved);
    x86_ret();
}
