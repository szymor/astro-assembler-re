/*
 * The final boss (stage C, docs/plan.md), in plain C: what it does every
 * frame. Its hits and deaths are in bosses.c, its set-up in waves.c.
 *
 * Its parts come one after the other, each scrolled in with the level:
 *   the outer part, a hull that opens and closes; while open it makes one of
 *     four attacks;
 *   the turrets and the dome, which turn towards the nearer player and fire;
 *   the core, with six attacks that take turns.
 * Their state is final_state, the turrets are final_gun records (state.h).
 * Positions: x in half pixels of the level, y in 1/30 half pixels from some
 * way above the screen.
 *
 * Every attack is a volley: `left` frames in all, the first shot when `from`
 * of them are left, `count` shots, and between those a shot_wait.
 */
#include "core.h"
#include "effects.h"
#include "render.h"

#define G_FRAME      0x46ffa0u   /* dword: the frames' counter */
#define G_SEED       0x46ffa6u   /* word: the random seed */
#define G_ADVANCE    0x4b1f98u   /* word: the level's scroll this frame */
#define G_SHOT_SPEED 0x46ffc4u   /* dword */
#define G_SHOT_MIN   0x470ff4u   /* word */
#define G_SHOT_STEP  0x46ff40u   /* words: the bullet spawner's inputs */
#define G_SHOT_PAIRS 0x46ff42u
#define G_SHOT_ANGLE 0x46ff44u
#define G_SHOT_EFFECT 0x46ff84u  /* dword */
#define G_SILHOUETTE 0x4b3bb0u
#define G_SIN        0x1f4f74u   /* arena offset: sine, cosine word pairs (2.14) */
#define G_AIM_Y      0x46ff54u   /* words: where an attack fires from */
#define G_AIM_X      0x46ff56u
#define G_MUZZLE_X   0x46ff90u   /* dwords: a turret's middle, and its barrel's angle */
#define G_MUZZLE_Y   0x46ff94u
#define G_MUZZLE_AT  0x46ff98u

static int32_t s16(uint32_t at) { return (int16_t)rd16(at); }
static void add16_at(uint32_t at, int n) { wr16(at, (uint16_t)(rd16(at) + n)); }
static uint32_t wide(int32_t v, int32_t by) { return (uint32_t)((int64_t)v * by); }

/* ---- what the parts share ---------------------------------------------------------------- */

/* The health stage and its blink at `to` (a boss_stage; 0x431c25). */
static void health_stage(uint32_t health, uint32_t divisor, uint32_t to)
{
    static const uint8_t period[9] = {6, 7, 8, 9, 0xa, 0xc, 0xe, 0x10, 1}, on[9] = {2, 2, 2, 2, 1, 1, 1, 1, 0};
    if (!divisor) rt_divide_error();
    const uint16_t stage = (uint16_t)(health / divisor);
    const unsigned row = stage < 8 ? stage : 8;
    SET(boss_stage, to, stage, stage);
    SET(boss_stage, to, period, period[row]);
    SET(boss_stage, to, on, on[row]);
}

/* The sprite of a hit flash (`at`: its position dword, then its pattern), or
 * the one for the blink at `blink`, or 0. */
static uint32_t flash(uint32_t at, uint32_t blink)
{
    uint32_t state = rd32(at);
    if (state) {
        wr32(at, state - 4);
        state = rd32(state + rd32(at + 4));
    }
    if (!state && blink) {
        const uint16_t period = rd16(blink);
        if (!period) rt_divide_error();
        if (rd16(G_FRAME) % period < rd16(blink + 2)) state = 8;
    }
    return state;
}

static uint16_t screen_x(uint32_t x) { return (uint16_t)((int16_t)(rd16(x) - rd16(G_SCROLL_X)) >> 1); }

/* The outer part and the core smoke the more the more health they lost
 * (0x4306bd, 0x431b20). */
static void smoke(uint32_t part, uint32_t at, int32_t dx, int32_t dy, uint16_t spread)
{
    static const piece_kind k_cloud = {0x40, 0x36, 1, 1, 1, 2, 0x10};
    const uint32_t lost = 0x3e8 - (GET(final_part, part, health) << 8) / GET(final_part, part, stage_health);
    if (lost <= 0x3e8) SET(final_smoke, at, lost, lost);
    wr32(0x46ff5c, (uint32_t)(s16(AT(final_part, part, y)) - dy));
    wr32(0x46ff64, (uint32_t)(s16(AT(final_part, part, x)) + dx));

    const uint32_t level = GET(final_smoke, at, lost);
    if (!level) return;
    SET(final_smoke, at, wait, GET(final_smoke, at, wait) - 2);
    if ((int32_t)GET(final_smoke, at, wait) > 0) return;
    SET(final_smoke, at, wait, 0x28 - level / 0x1e);
    for (uint32_t n = level / 0x1f4 + 1; n; n--) {
        if (!free_slot200()) continue;
        const uint32_t kind = rd16(G_SEED) & 7u, frames = B2_GET(smoke_pictures[kind]);
        const uint32_t fy = (core_random() % 0xb4u - 0x5a) * 0x1e + rd32(0x46ff5c);
        const uint32_t x = core_random() % (uint32_t)spread - spread / 2u + rd32(0x46ff64);
        piece(frames, 0, (uint16_t)(x - 0x40), (uint16_t)(fy - 0x654), &k_cloud);
        if (!(rd16(G_SEED) & 1)) sound_panned(0x447c04, x, 0x3ac + 8 * kind);
    }
}

/* One frame of the volley v (a shot_attack) with its shot_wait w; a new one
 * has `shots`. */
typedef enum { IDLE, STARTS, FIRES, FLASHING } volley_step;
static volley_step volley(uint32_t v, uint32_t w, uint16_t shots)
{
    if (!GET(shot_attack, v, on)) return IDLE;
    add16_at(AT(shot_attack, v, left), -1);
    const uint16_t left = GET(shot_attack, v, left);
    if (!left) {
        SET(shot_attack, v, on, 0);
        SET(shot_attack, v, count, 0);
        return IDLE;
    }
    if (left > GET(shot_attack, v, from)) return IDLE;
    if (left == GET(shot_attack, v, from)) {
        SET(shot_attack, v, count, shots);
        SET(shot_wait, w, left, GET(shot_wait, w, delay));
        return STARTS;
    }
    if (!GET(shot_attack, v, count)) return IDLE;
    add16_at(AT(shot_wait, w, left), -1);
    if (GET(shot_wait, w, left)) return GET(shot_wait, w, left) == GET(shot_wait, w, flash) ? FLASHING : IDLE;
    SET(shot_wait, w, left, GET(shot_wait, w, delay));
    return FIRES;
}
static void volley_start(uint32_t v, uint16_t frames, uint16_t from)
{
    SET(shot_attack, v, on, 1);
    SET(shot_attack, v, left, frames);
    SET(shot_attack, v, from, from);
}

/* A muzzle flash, and its sound cue. */
static void muzzle_flash(uint32_t slot, uint16_t x, uint16_t y)
{
    if (slot) {
        SET(flash_record, slot, frame, 0x4b0564);
        SET(flash_record, slot, age, 0);
        SET(flash_record, slot, x, x);
        SET(flash_record, slot, y, y);
        SET(flash_record, slot, at_x, 0);
        SET(flash_record, slot, at_y, 0);
        SET(flash_record, slot, dx, 0);
        SET(flash_record, slot, dy, 0);
        SET(flash_record, slot, w, 0x9f);
        SET(flash_record, slot, h, 0x85);
        SET(flash_record, slot, every, 1);
        SET(flash_record, slot, mask, 0);
        SET(flash_record, slot, layer, 2);
        SET(flash_record, slot, blend, 8);
        add16_at(FLASHES_COUNT, 1);
    }
    cue_add(0x4bc7a6, 0);
}

/* A point of a part as the shots' 17.15 position. */
static uint32_t shot_x(uint32_t x, int32_t dx) { return (uint32_t)(s16(x) + dx) << 13; }
static uint32_t shot_y(uint32_t y, int32_t dy) { return (uint32_t)((s16(y) - dy) / 15) << 12; }

/* n shots of a kind `step` apart (angles as byte offsets into the sine table;
 * 0: the one at `angle`) from the angle kept there, which then turns by `turn`. */
static void ring_shots(uint32_t angle, unsigned n, uint32_t step, uint16_t speed, uint16_t kind, uint32_t x, uint32_t y, uint32_t turn)
{
    const uint32_t from = rd16(angle);
    uint32_t a = from;
    while (n--) {
        if (step) a = wrap_index((uint16_t)a + step);
        wr16(G_SHOT_PAIRS, speed);
        wr16(G_SHOT_ANGLE, 0x801);
        start_object28(x, y, 0, kind, a);
    }
    wr16(angle, (uint16_t)wrap_index(from + turn));
}

/* Bullets are fired from a part's middle (G_AIM_*); false when the nearer
 * player is out of reach. `speed` is added to the level's lowest. */
static bool aimed(int speed)
{
    uint32_t dist;
    if (!player_distance(rd16(G_AIM_Y), rd16(G_AIM_X), &dist)) return false;
    wr32(G_SHOT_SPEED, (uint32_t)(rd16(G_SHOT_MIN) + speed));
    wr32(G_SHOT_EFFECT, 0x4b0600);
    return true;
}
static void aim_from(uint32_t part, uint16_t dx, uint16_t dy)
{
    wr16(G_AIM_Y, (uint16_t)(s16(AT(final_part, part, y)) / 0x1e - dy));
    wr16(G_AIM_X, (uint16_t)(GET(final_part, part, x) + dx));
}

/* ---- the outer part ---------------------------------------------------------------------- */

/* 0x4307c2: opens for 0x15e frames with the next attack (made once it is
 * quite open), shuts for a random time, shorter at lower health; scrolls on
 * and is gone below the screen. */
static void outer_move(void)
{
    FB_SET(outer.turn_left, FB_GET(outer.turn_left) - 1);
    if ((int32_t)FB_GET(outer.turn_left) <= 0) {
        FB_SET(outer.direction, 0u - FB_GET(outer.direction));
        if ((int32_t)FB_GET(outer.direction) >= 0) {
            FB_SET(outer.turn_left, 0x15e);
            uint32_t attack;
            do attack = core_random() & 3u; while (attack == FB_GET(outer.attack));
            FB_SET(outer.attack, attack);
            sound(0x447841, 0x3e8);
        } else {
            FB_SET(outer.turn_left, rd16(G_SEED) % ((uint16_t)(FB_GET(outer.stage.stage) * 0x19) + 1u) + 0x14);
            sound(0x44786b, 0x3e8);
        }
    }
    const int64_t open = (int64_t)(int32_t)FB_GET(outer.open) + (int32_t)FB_GET(outer.direction);
    if (open == 0x24) {
        switch (FB_GET(outer.attack)) {
        case 0: volley_start(FB_AT(outer.rings.volley), 0xc8, 0xa0); break;
        case 1: volley_start(FB_AT(outer.fans1.volley), 0x140, 0x118);
            FB_SET(outer.fans1.angles[0], 0xffa6); FB_SET(outer.fans1.angles[1], 0x10e);
            break;
        case 2: volley_start(FB_AT(outer.fans2.volley), 0x140, 0x118);
            FB_SET(outer.fans2.angles[0], 0); FB_SET(outer.fans2.angles[1], 0x168);
            break;
        case 3: volley_start(FB_AT(outer.fans3.volley), 0x140, 0x118);
            FB_SET(outer.fans3.angles[0], 0xff79); FB_SET(outer.fans3.angles[1], 0xff);
            break;
        }
    }
    FB_SET(outer.open, open < 0 ? 0 : open > 0x24 ? 0x24 : (uint32_t)open);
    add16_at(FB_AT(outer.part.y), rd16(G_ADVANCE));
    if (s16(FB_AT(outer.part.y)) >= 0x549c) {
        FB_SET(outer.part.health, 0);
        FB_SET(outer.part.age, 0);
    }
}

/* 0x430950: two rings of three shots turning against each other. */
static void outer_rings(void)
{
    switch (volley(FB_AT(outer.rings.volley), FB_AT(outer.rings.wait), 0xc)) {
    case STARTS:
        FB_SET(outer.rings.angles[0], 0);
        FB_SET(outer.rings.angles[1], 0x1e0);
        break;
    case FIRES: {
        const uint32_t x = shot_x(FB_AT(outer.part.x), 0xca), y = shot_y(FB_AT(outer.part.y), 0x12de);
        const uint16_t speed = (uint16_t)(rd16(G_SHOT_MIN) - 4);
        ring_shots(FB_AT(outer.rings.angles), 3, 0x3c0, speed, 8, x, y, 0x78);
        ring_shots(FB_AT(outer.rings.angles[1]), 3, 0x3c0, speed, 8, x, y, 0u - 0x78u);
        sound(0x4477f3, 0x3ac);
        add16_at(FB_AT(outer.rings.volley.count), -1);
        break;
    }
    case FLASHING:
        muzzle_flash(free_slot100(), (uint16_t)(FB_GET(outer.part.x) + 0x2b), (uint16_t)(FB_GET(outer.part.y) - 0x2274));
        break;
    default: break;
    }
}

/* 0x430bac, 0x430d03, 0x430e60: two fans of bullets, their angles
 * turning against each other; `at`: a turning_attack. */
typedef struct { uint32_t at; uint16_t shots; int turn, speed; uint16_t step; uint8_t n, type; } fans;
static void outer_fans(const fans *f)
{
    if (volley(AT(turning_attack, f->at, volley), AT(turning_attack, f->at, wait), f->shots) != FIRES) return;
    aim_from(FB_AT(outer), 0xc0, 0xab);
    bool both = true;
    for (uint32_t i = 0; i < 2 && both; i++) {
        both = aimed(f->speed);
        if (!both) break;
        const uint16_t angle = wrap_angle((uint16_t)(GET(turning_attack, f->at, angles[i]) + (i ? -f->turn : f->turn)));
        SET(turning_attack, f->at, angles[i], angle);
        spawn_fan(angle, f->step, f->n, f->type);
    }
    if (both) sound(0x44777b, 0);
    add16_at(AT(turning_attack, f->at, volley.count), -1);
}

/* 0x430fbd: the hull's halves and insides, moved apart by how open it is. */
static void outer_draw(void)
{
    wr16(0x46ff54, (uint16_t)(s16(FB_AT(outer.part.y)) / 0x3c - 0xa1));
    wr16(0x46ff56, screen_x(FB_AT(outer.part.x)));
    const uint32_t open = FB_GET(outer.open);
    wr16(0x46ff58, (uint16_t)(open > 0x1e ? 0x1e : open));
    wr16(0x46ff5a, (uint16_t)(open > 0x24 ? 0x24 : open));
    const uint32_t state = flash(FB_AT(outer.flash), FB_AT(outer.stage.period));
    static const struct { uint32_t data; uint8_t w, h, x, y; int8_t by_x, by_y; bool blended; } k_parts[] = {
        {0x522e49, 0x61, 0x4f, 0x35, 0x2b, 0, 0, false},   /* (by the flash) */
        {0x528d66, 0x28, 0x28, 0x34, 0x51, -1, 0, true},
        {0x528f37, 0x2a, 0x40, 0x5a, 0x2b, 0, -1, true},
        {0x527510, 0x65, 0x2c, 0x32, 0x25, 0, -1, false},
        {0x528486, 0x60, 0x2b, 0x34, 0x51, 0, 1, false},
        {0x526f05, 0x2a, 0x4c, 0x2f, 0x2a, -1, 0, false},
        {0x527eff, 0x29, 0x49, 0x71, 0x2b, 1, 0, false},
        {0x50ed55, 0xca, 0xa1, 0, 0, 0, 0, false},         /* (the same) */
    };
    const unsigned n = sizeof k_parts / sizeof k_parts[0];
    for (unsigned i = 0; i < n; i++) {
        uint32_t data = k_parts[i].data + rd32(G_ARENA_BASE);
        if (i == 0) data += rd32(state + FB_AT(outer.inner_pictures));
        if (i == n - 1) data += rd32(state + FB_AT(outer.hull_pictures));
        const uint16_t x = (uint16_t)(rd16(0x46ff56) + k_parts[i].x + k_parts[i].by_x * rd16(0x46ff5a));
        const uint16_t y = (uint16_t)(rd16(0x46ff54) + k_parts[i].y + k_parts[i].by_y * rd16(0x46ff58));
        if (k_parts[i].blended) sprite_remap(0, data, x, y, k_parts[i].w, k_parts[i].h);
        else sprite_draw(data, x, y, k_parts[i].w, k_parts[i].h);
    }
}

static void outer_step(void)
{
    static const fans k_fans1 = {FB_AT(outer.fans1), 0x18, -0x1e, 0, 0xb4, 2, 0x1c},
                      k_fans3 = {FB_AT(outer.fans3), 0xc, -0x14, -2, 0x50, 4, 0x10},
                      k_fans2 = {FB_AT(outer.fans2), 0x18, 0x1e, -2, 0xb4, 4, 0xc};
    if (!FB_GET(outer.part.health)) return;
    FB_SET(outer.part.age, FB_GET(outer.part.age) + 1);
    health_stage(FB_GET(outer.part.health), FB_GET(outer.part.stage_health), FB_AT(outer.stage));
    smoke(FB_AT(outer), FB_AT(outer.smoke), 0xca, 0x12de, 0xf0);
    outer_move();
    outer_rings();
    outer_fans(&k_fans1);
    outer_fans(&k_fans3);
    outer_fans(&k_fans2);
    outer_draw();
}

/* ---- the turrets and the dome ------------------------------------------------------------ */

/* A kind of gun (final_gun). The turrets' health is in it, the dome's before. */
typedef struct {
    int turns;                  /* directions in a circle */
    uint8_t unit, half;         /* of 0x2d0 units, and half of that */
    uint8_t x, y;               /* its middle */
    uint16_t frames, from;      /* its volley */
    uint8_t shots;
    uint8_t w, h;
    uint32_t pictures, sprites; /* by direction; the last is the wreck */
} gun_kind;
static const gun_kind k_turret = {0x48, 0xa, 5, 0x2a, 0x24, 0xa0, 0x78, 5, 0x2a, 0x24, FB_AT(turret_pictures), 0x529175},
                      k_dome = {0x78, 6, 3, 0x5e, 0x47, 0x73, 0x4b, 4, 0x5e, 0x47, FB_AT(dome.pictures), 0x5403f9};

static int wrap_turn(int a, int turns)
{
    if (a >= turns) return (int16_t)(a - turns);
    return a < 0 ? (int16_t)(a + turns) : a;
}

/* One step towards the direction it turns to; there, the nearer player gives
 * the next one. True with a new one. */
static bool gun_turn(uint32_t e, const gun_kind *k, uint32_t ret, uint16_t *direction)
{
    if (GET(final_gun, e, direction) != GET(final_gun, e, to)) {
        const int next = (int16_t)(GET(final_gun, e, direction) + GET(final_gun, e, way));
        SET(final_gun, e, direction, (uint16_t)wrap_turn(next, k->turns));
        return false;
    }
    const uint16_t x = (uint16_t)(GET(final_gun, e, x) + k->x - rd16(G_SCROLL_X));
    const uint16_t y = (uint16_t)(s16(AT(final_gun, e, y)) / 0x1e - k->y);
    pick_nearer_player(y, x);
    const int16_t dx = (int16_t)(rd16(G_TARGET_X) + 0x20 - x), dy = (int16_t)(y - (rd16(G_TARGET_Y) + 0x24));
    WR_REG(R_ECX, 4, (uint32_t)(int32_t)dx << 5);
    WR_REG(R_EDX, 4, (uint32_t)((int32_t)wide(dy, 0x13333) >> 11));
    core_call(f_42aab2, ret);
    *direction = (uint16_t)((uint16_t)wrap_turn((int16_t)((uint16_t)EBX + k->half), 0x2d0) / k->unit);
    return true;
}

/* The shorter way round from where it points. */
static int gun_way(uint32_t e, uint16_t to, int turns)
{
    int d = (int16_t)(to - GET(final_gun, e, direction));
    if (d > turns / 2) d = (int16_t)(d - turns);
    else if (d < -turns / 2) d = (int16_t)(d + turns);
    return d < 0 ? -1 : 1;
}

static volley_step gun_volley(uint32_t e, const gun_kind *k)
{
    add16_at(AT(final_gun, e, volley_wait.left), -1);
    if (s16(AT(final_gun, e, volley_wait.left)) <= 0) {
        SET(final_gun, e, volley_wait.left, GET(final_gun, e, volley_wait.delay));
        volley_start(AT(final_gun, e, volley), k->frames, k->from);
    }
    return volley(AT(final_gun, e, volley), AT(final_gun, e, wait), k->shots);
}

/* The end of its barrel at the sine table offset `a`, along an ellipse. */
static void muzzle(uint32_t a, int32_t rx, int32_t ry, uint32_t *x, uint32_t *y)
{
    const uint32_t sine = a + rd32(G_ARENA_BASE) + G_SIN;
    *y = (uint32_t)(s16(sine) * ry) + rd32(G_MUZZLE_Y);
    *x = (uint32_t)(s16(sine + 2) * rx) + rd32(G_MUZZLE_X);
}
/* Math_AngleToTable (0x442f91). */
static uint32_t to_table(uint32_t a)
{
    a = 0xca4 - a;
    return (int32_t)a >= 0xb40 ? a - 0xb40 : a;
}

static void gun_draw(uint32_t e, const gun_kind *k, uint32_t state, bool alive)
{
    const uint32_t picture = alive ? GET(final_gun, e, direction) : (uint32_t)k->turns;
    const uint32_t data = rd32(4 * picture + k->pictures) + k->sprites + rd32(G_ARENA_BASE);
    const uint16_t y = (uint16_t)(s16(AT(final_gun, e, y)) / 0x3c - k->h), x = screen_x(AT(final_gun, e, x));
    if (!state) {
        sprite_draw(data, x, y, k->w, k->h);
        return;
    }
    wr32(G_SILHOUETTE, 0xdcdcdcdc);
    sprite_silhouette(data, x, y, k->w, k->h);
}

/* 0x43126c: scrolled on, and gone below the screen; else it turns. */
static void turret_move(uint32_t e)
{
    add16_at(AT(final_gun, e, y), rd16(G_ADVANCE));
    if (s16(AT(final_gun, e, y)) >= 0x3750) {
        SET(final_gun, e, health, 0);
        SET(final_gun, e, age, 0);
        add16_at(FB_AT(turrets), -1);
        return;
    }
    uint16_t to;
    if (!GET(final_gun, e, health) || !gun_turn(e, &k_turret, 0x431313u, &to)) return;
    SET(final_gun, e, to, to);
    SET(final_gun, e, way, (uint16_t)gun_way(e, to, k_turret.turns));
}

/* 0x431369: two shots side by side. */
static void turret_fire(uint32_t e)
{
    const volley_step step = gun_volley(e, &k_turret);
    if (step == FLASHING) cue_add(0x4bc7a6, 0);
    if (step != FIRES) return;
    wr32(G_MUZZLE_X, shot_x(AT(final_gun, e, x), 0x28));
    wr32(G_MUZZLE_Y, shot_y(AT(final_gun, e, y), 0x492));
    const uint32_t angle = wrap_index(GET(final_gun, e, direction) * 0x28u + 0x2d0);
    wr32(G_MUZZLE_AT, wrap_index(to_table(angle) + 0x28));
    for (int i = 0; i < 2; i++) {
        uint32_t x, y;
        wr16(G_SHOT_PAIRS, GET(final_gun, e, speed));
        wr32(G_MUZZLE_AT, wrap_index(rd32(G_MUZZLE_AT) + 0xdc));
        muzzle(rd32(G_MUZZLE_AT), 0x12, 0xf, &x, &y);
        wr16(G_SHOT_ANGLE, 0x801);
        start_object28(x, y, 0, 4, angle);
    }
    sound(0x4477c9, 0x3b6);
    add16_at(AT(final_gun, e, volley.count), -1);
}

static void turrets_step(void)
{
    uint32_t e = FINAL_TURRETS;
    for (uint16_t n = FB_GET(turrets); n; n--) {
        do e += sizeof(final_gun); while (!GET(final_gun, e, age));
        SET(final_gun, e, age, GET(final_gun, e, age) + 1);
        health_stage(GET(final_gun, e, health), 0xbb, AT(final_gun, e, stage));
        turret_move(e);
        if (GET(final_gun, e, health)) turret_fire(e);
        const bool alive = GET(final_gun, e, health) != 0;
        gun_draw(e, &k_turret, flash(AT(final_gun, e, flash), alive ? AT(final_gun, e, stage.period) : 0), alive);
    }
}

/* 0x4315f1: as a turret, but it does not point into the hull (directions 5
 * to 0x37): it stops at the nearer end, and goes from one end to the other
 * the long way round. */
static void dome_move(void)
{
    const uint32_t e = FB_AT(dome.gun);
    add16_at(AT(final_gun, e, y), rd16(G_ADVANCE));
    if (s16(AT(final_gun, e, y)) >= 0x3f84) {
        FB_SET(dome.health, 0);
        FB_SET(dome.gun.age, 0);
        return;
    }
    uint16_t to;
    if (!FB_GET(dome.health) || !gun_turn(e, &k_dome, 0x4316aeu, &to)) return;
    if (to >= 5 && to <= 0x37) to = to > 0x1e ? 0x37 : 5;
    const uint16_t from = GET(final_gun, e, to);
    SET(final_gun, e, to, to);
    int way = gun_way(e, to, k_dome.turns);
    if ((from == 0x37 && (to <= 5 || to > 0x73)) || (from == 5 && to >= 0x37 && to < 0x41)) way = -way;
    SET(final_gun, e, way, (uint16_t)way);
}

/* 0x43175c: five shots, spread along its edge. */
static void dome_fire(void)
{
    const uint32_t e = FB_AT(dome.gun);
    const volley_step step = gun_volley(e, &k_dome);
    if (step != FIRES && step != FLASHING) return;
    const uint32_t slot = step == FLASHING ? free_slot100() : 0;
    const uint32_t angle = wrap_index(GET(final_gun, e, direction) * 0x18u + 0x2d0);
    uint32_t x, y;
    if (step == FIRES || slot) {
        wr32(G_MUZZLE_X, shot_x(AT(final_gun, e, x), 0x5c));
        wr32(G_MUZZLE_Y, shot_y(AT(final_gun, e, y), 0x924));
    }
    if (step == FLASHING) {
        muzzle(wrap_index(to_table(angle) + 0x168), 0x25, 0x1f, &x, &y);
        muzzle_flash(slot, (uint16_t)(((int32_t)x >> 13) - 0x9f), (uint16_t)(((int32_t)(y * 0x1e) >> 13) - 0xf96));
        return;
    }
    wr32(G_MUZZLE_AT, to_table(angle));
    for (int i = 0; i < 5; i++) {
        wr16(G_SHOT_PAIRS, GET(final_gun, e, speed));
        wr32(G_MUZZLE_AT, wrap_index(rd32(G_MUZZLE_AT) + 0x78));
        muzzle(rd32(G_MUZZLE_AT), 0x25, 0x1f, &x, &y);
        wr16(G_SHOT_ANGLE, 0x801);
        start_object28(x, y, 0, 0, angle);
    }
    sound(0x4477f3, 0x3ac);
    add16_at(AT(final_gun, e, volley.count), -1);
}

static void dome_step(void)
{
    const uint32_t e = FB_AT(dome.gun);
    if (!GET(final_gun, e, age)) return;
    SET(final_gun, e, age, GET(final_gun, e, age) + 1);
    health_stage(FB_GET(dome.health), FB_GET(dome.gun.health), AT(final_gun, e, stage));
    dome_move();
    if (FB_GET(dome.health)) dome_fire();
    gun_draw(e, &k_dome, flash(AT(final_gun, e, flash), 0), FB_GET(dome.health) != 0);
}

/* ---- the core ----------------------------------------------------------------------------- */

/* 0x431cbb: the attacks take turns: each counts down while no other is on;
 * three of them only below some health stage. */
static void core_attacks(void)
{
    static const struct { uint32_t v; uint16_t below, frames, from; } k_attacks[6] = {
        {FB_AT(core.ring.volley), 8, 0xc8, 0xa0},
        {FB_AT(core.spiral.volley), 10, 0x140, 0x118},
        {FB_AT(core.star), 0, 0x140, 0x118},
        {FB_AT(core.burst), 12, 0x140, 0x118},
        {FB_AT(core.spray), 0, 0x140, 0x118},
        {FB_AT(core.cross), 0, 0x140, 0x118},
    };
    for (unsigned i = 0; i < 6; i++) {
        const uint32_t v = k_attacks[i].v, w = v - (uint32_t)sizeof(gun_wait);
        if (k_attacks[i].below && FB_GET(core.stage.stage) >= k_attacks[i].below) continue;
        bool other = false;
        for (unsigned j = 0; j < 6; j++) other |= j != i && GET(shot_attack, k_attacks[j].v, on);
        if (other) continue;
        add16_at(AT(gun_wait, w, left), -1);
        if (s16(AT(gun_wait, w, left)) > 0) continue;
        SET(gun_wait, w, left, GET(gun_wait, w, delay));
        volley_start(v, k_attacks[i].frames, k_attacks[i].from);
        if (v == FB_AT(core.burst)) FB_SET(core.burst_speed, (uint16_t)(FB_GET(core.burst_most) - 2));
    }
}

/* 0x431f54, 0x4321b0, 0x432366, 0x43249e: rings of shots, one or two of them, turning. */
typedef struct {
    uint32_t v, wait;
    uint8_t shots, rings;
    uint32_t angles;
    uint16_t first[2];
    uint8_t n;
    uint16_t step;
    int turn;
    uint8_t slower[2], kind;
} core_ring;
static void core_rings(const core_ring *c)
{
    const bool is_burst = c->v == FB_AT(core.burst);
    switch (volley(c->v, c->wait, c->shots)) {
    case STARTS:
        for (uint32_t i = 0; i < c->rings; i++) wr16(c->angles + 2 * i, c->first[i]);
        break;
    case FIRES:
        for (uint32_t i = 0; i < c->rings; i++) {
            const uint16_t speed = is_burst ? FB_GET(core.burst_speed) : (uint16_t)(rd16(G_SHOT_MIN) - c->slower[i]);
            ring_shots(c->angles + 2 * i, c->n, c->step, speed, c->kind, shot_x(FB_AT(core.part.x), 0x92),
                       shot_y(FB_AT(core.part.y), 0xc8a), (uint32_t)(i ? -c->turn : c->turn));
        }
        if (is_burst && FB_GET(core.burst_speed) < FB_GET(core.burst_most)) add16_at(FB_AT(core.burst_speed), 1);
        sound(0x4477f3, 0x3ac);
        add16_at(AT(shot_attack, c->v, count), -1);
        break;
    case FLASHING:
        muzzle_flash(free_slot100(), (uint16_t)(FB_GET(core.part.x) - 0xd), (uint16_t)(FB_GET(core.part.y) - 0x1c20));
        break;
    default: break;
    }
}

/* 0x4325e8: 31 bullets around the aim. */
static void core_spray(void)
{
    if (volley(FB_AT(core.spray), FB_AT(core.spray_shots), 4) != FIRES) return;
    uint32_t dist;
    if (player_distance((uint16_t)(s16(FB_AT(core.part.y)) / 0x1e - 0x75), (uint16_t)(FB_GET(core.part.x) + 0x88), &dist)) {
        wr32(G_SHOT_SPEED, rd16(G_SHOT_MIN) - 3u);
        wr16(G_SHOT_STEP, 0x2e7);
        wr16(G_SHOT_PAIRS, 0xf);
        wr16(G_SHOT_ANGLE, 0);
        wr32(G_SHOT_EFFECT, 0x4b0600);
        spawn_bullets(dist, 0x14);
        sound(0x44777b, 0);
    }
    add16_at(FB_AT(core.spray.count), -1);
}

/* 0x4326c6: two fans of five in two of eight directions. */
static void core_cross(void)
{
    if (volley(FB_AT(core.cross), FB_AT(core.cross_shots), 0x10) != FIRES) return;
    const uint32_t pair = 2u * (FB_GET(core.cross.count) & 3);
    wr16(0x46ff58, FB_GET(core.cross_angles[pair]));
    wr16(0x46ff5a, FB_GET(core.cross_angles[pair + 1]));
    aim_from(FB_AT(core), 0x88, 0x75);
    bool both = true;
    for (uint32_t i = 0; i < 2 && both; i++) {
        both = aimed(1);
        if (both) spawn_fan(rd16(0x46ff58 + 2 * i), 0x1f, 5, 0x20);
    }
    if (both) sound(0x44777b, 0);
    add16_at(FB_AT(core.cross.count), -1);
}

static void core_step(void)
{
    static const core_ring k_rings[4] = {
        {FB_AT(core.ring.volley), FB_AT(core.ring.wait), 0xc, 2, FB_AT(core.ring.angles), {0, 0x1e0}, 3, 0x3c0, 0xb4, {3, 4}, 0},
        {FB_AT(core.spiral.volley), FB_AT(core.spiral.wait), 0x18, 2, FB_AT(core.spiral.angles), {0x2f8, 0x848}, 1, 0, -0xa0, {4, 4}, 0x10},
        {FB_AT(core.star), FB_AT(core.star_shots), 0x18, 1, FB_AT(core.star_angle), {0}, 5, 0x240, -0xa0, {4}, 0x10},
        {FB_AT(core.burst), FB_AT(core.burst_shots), 8, 1, FB_AT(core.burst_angle), {0}, 10, 0x120, 0x64, {0}, 0x10},
    };
    if (!FB_GET(core.part.health)) return;
    FB_SET(core.part.age, FB_GET(core.part.age) + 1);
    health_stage(FB_GET(core.part.health), FB_GET(core.part.stage_health), FB_AT(core.stage));
    smoke(FB_AT(core), FB_AT(core.smoke), 0x92, 0xc8a, 0xd8);
    add16_at(FB_AT(core.part.y), rd16(G_ADVANCE));    /* 0x431c9e */
    if (s16(FB_AT(core.part.y)) >= 0x47f4) {
        FB_SET(core.part.health, 0);
        FB_SET(core.part.age, 0);
    }
    core_attacks();
    for (unsigned i = 0; i < 4; i++) core_rings(&k_rings[i]);
    core_spray();
    core_cross();
    const uint32_t state = flash(FB_AT(core.flash), FB_AT(core.stage.period));   /* 0x432826 */
    sprite_draw(rd32(state + FB_AT(core.pictures)) + 0x58abbc + rd32(G_ARENA_BASE), screen_x(FB_AT(core.part.x)),
                (uint16_t)(s16(FB_AT(core.part.y)) / 0x3c - 0x6b), 0x92, 0x6b);
}

/* ---- the step ------------------------------------------------------------------------------- */

/* 0x423e4e: the script's objects 4, animated sprites that scroll with the level. */
static void objects4_step(void)
{
    uint32_t e = OBJECTS4;
    for (uint16_t n = rd16(OBJECTS4_COUNT); n; n--) {
        do e += sizeof(object4_record); while (!GET(object4_record, e, used));
        add16_at(AT(object4_record, e, y), rd16(G_ADVANCE));
        if (s16(AT(object4_record, e, y)) > 0x2ee0) {
            SET(object4_record, e, used, 0);
            add16_at(OBJECTS4_COUNT, -1);
            continue;
        }
        if (GET(object4_record, e, wait)) {
            SET(object4_record, e, wait, GET(object4_record, e, wait) - 1);
            continue;
        }
        uint32_t at = GET(object4_record, e, at);
        while (rd32(at + GET(object4_record, e, list)) == 0xffffffffu) at = GET(object4_record, e, start);
        SET(object4_record, e, at, at + 4);
        const uint32_t data = rd32(at + GET(object4_record, e, list)) + GET(object4_record, e, sprites) + rd32(G_ARENA_BASE);
        const uint32_t blend = GET(object4_record, e, blend);
        const uint16_t x = screen_x(AT(object4_record, e, x)), y = (uint16_t)(s16(AT(object4_record, e, y)) / 0x3c);
        if (blend < 8) sprite_draw(data, x, y, GET(object4_record, e, w), GET(object4_record, e, h));
        else sprite_remap(blend - 8, data, x, y, GET(object4_record, e, w), GET(object4_record, e, h));
    }
}

/* FinalBoss_Step (0x43060a): the frame's step; and the shots against it. */
HAND_FN(43060a)
{
    const entry_regs saved = entry_regs_save();
    objects4_step();
    outer_step();
    turrets_step();
    dome_step();
    core_step();
    core_call(f_435a81, 0x430623u);
    entry_regs_restore(&saved);
    x86_ret();
}
