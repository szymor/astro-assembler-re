/*
 * The capsules and what is in them (stage C, docs/plan.md), in plain C.
 *
 * A capsule (capsule_record, state.h; state 1 until it is shot, then 2 to 0x10
 * while it opens) moves down with the landscape. Open, it
 * lets out a ship part (the contents' high byte, 1 to 0x1b; one at a time,
 * ship_part_state) or becomes a pickup (the low byte; 0xff: chosen by what the player
 * needs). The contacts (contacts.c) find what a player touches.
 *
 * The original has two tables of 32 handlers (0x471014, a player each); they
 * differ only in whose fields they change.
 */
#include "core.h"
#include "deaths.h"
#include "effects.h"
#include "pickups.h"
#include "render.h"

#define G_SPEEDS_OUT  0x4711b4u  /* word: the speed pickups given because the ship is slow */
#define G_MIX         0x471194u  /* 16 bytes: the kinds to choose from */
#define G_ADVANCE     0x4b1f98u  /* word: this frame's scroll */
#define G_SPEED_LIST_ON 0x4b3ba2u /* word: a speed list is being followed */
#define G_SPEED_LIST  0x46ffc0u  /* dword: its position */
#define G_ALONE       0x470004u  /* dword: the pickups are chosen for player 2 */

/* A capsule's state and contents. */
#define CLOSED   1
#define OPEN     0x10
#define EMPTY    0x8000u


static bool for_player2(void) { return rd32(G_ALONE) != 0; }
static void add16_at(uint32_t at, int n) { wr16(at, (uint16_t)(rd16(at) + n)); }

/* ---- what they do ------------------------------------------------------------------------- */

/* 0x423b9e */
static void speed_gone(void)
{
    if (rd16(G_SPEEDS_OUT)) add16_at(G_SPEEDS_OUT, -1);
}

static void burst_of_speed(unsigned p)
{
    PL_SET(p, burst, 0x24);
    PL_SET(p, burst_rate, 4);
    PL_SET(p, burst_last, 6);
}

/* Faster by a step (0x423fc9). */
static void faster(unsigned p)
{
    const uint32_t speed = PL_AT(p, speed);
    if (rd16(speed) == 4) return;
    add16_at(speed, 1);
    add16_at(PL_AT(p, speed_shown), 1);
    burst_of_speed(p);
    speed_gone();
}

/* A step towards a stronger main weapon (0x424030): the step's 18-byte record
 * of its display; every third raises the weapon. */
static void weapon_step(unsigned p)
{
    const uint32_t weapon = PL_AT(p, weapon), at = PL_AT(p, weapon_step);
    if (rd8(weapon) == 3) return;
    const uint8_t step = rd8(at);
    copy_forward(p ? 0x519a4cu : 0x519a38u, 0x519a00u + 0x12u * step, 0x12);
    if (step == 2) wr8(weapon, (uint8_t)(rd8(weapon) + 1));
    wr8(at, step == 2 ? 0 : (uint8_t)(step + 1));
}

/* Energy, from 0 to its cap (0x4240e3). */
static void add_energy(unsigned p, int n)
{
    const uint8_t cap = PL_GET(p, energy_max);
    uint8_t energy = (uint8_t)(PL_GET(p, energy) + n);
    if (energy & 0x80) energy = 0;
    PL_SET(p, energy, energy > cap ? cap : energy);
}

/* A larger energy cap, at most 0x20 (0x424120), and its new cell's display. */
static void more_energy(unsigned p)
{
    const uint32_t at = PL_AT(p, energy_max);
    const uint8_t cap = rd8(at);
    if (cap == 0x20) return;
    wr8(at, (uint8_t)(cap + 1));
    const uint32_t cell = (p ? 0x519d28u : 0x519d08u) + (uint8_t)((cap + 1 - 0x19) << 2);
    wr16(cell, 0x48);
    wr16(cell + 2, 1);
}

void extra_life(unsigned p)
{
    const uint32_t lives = PL_AT(p, lives);
    const uint8_t n = rd8(lives);
    wr8(lives, (uint8_t)(n + 1));
    if (n < 5) {                                                    /* its ship in the status line */
        const uint32_t e = (p ? 0x519d68u : 0x519d48u) + 6u * n;
        wr16(e, 0x48);
        wr32(e + 2, 0x65);
    }
    sound(0x44770f, 0);
}

/* Everything on the screen is destroyed, and the landscape's speed follows a
 * list for a while (0x424186, 0x4241bf); not while one is followed. */
static void destroy_all(uint32_t speeds)
{
    if (rd16(G_SPEED_LIST_ON) == 1) return;
    wr16(G_SPEED_LIST_ON, 1);
    wr32(G_SPEED_LIST, speeds);
    cue_add(0x4bc2dd, 0);
    sound(0x4476eb, 0);
    core_call(f_4241f2, 0x4241beu);
}

/* All of the main ship's upgrades (0x42426c). */
static void all_upgrades(unsigned p)
{
    wr16(PL_AT(p, speed), 4);
    PL_SET(p, speed_shown, 4);
    burst_of_speed(p);
    PL_SET(p, weapon, 3);
    PL_SET(p, weapon_step, 0);
    wr32(PL_AT(p, weapon2), 4);
    PL_SET(p, weapon2_delay, 0x19);
}

void pickup_take(unsigned p, uint32_t kind, uint16_t x, uint16_t y)
{
    static const struct { uint16_t picture; int32_t points; } k_bonus[5] = {
        {0, 500}, {0x10, 1000}, {0x18, 2000}, {0x20, 5000}, {0x40, -20000},
    };
    static const uint32_t k_protect[3] = {PL_AT(0, protect_speed), PL_AT(0, protect_weapon), PL_AT(0, protect_weapon2)};
    const uint32_t weapon = PL_AT(p, weapon), weapon2 = PL_AT(p, weapon2), delay = PL_AT(p, weapon2_delay);
    const uint32_t energy = PL_AT(p, energy), swapped = PL_AT(p, swapped);
    switch (kind) {
    case 0: case 1: case 2: case 3: case 4:
        show_bonus(k_bonus[kind].picture, (uint32_t)k_bonus[kind].points, (uint16_t)(((int16_t)x >> 1) - 8), (uint16_t)(((int16_t)y >> 1) + 2));
        break;
    case 5: wr32(rd32(0x46ffe8u), 0); break;                        /* the score is lost */
    case 6: faster(p); break;
    case 7:
        wr16(PL_AT(p, speed), 2);
        PL_SET(p, speed_shown, 2);
        break;
    case 8:
        if (rd16(swapped)) break;
        wr16(swapped, 0xffff);
        wr16(swapped + 2, 0x1f4);
        break;
    case 9: weapon_step(p); break;
    case 0xa: if (rd8(weapon) != 1) wr8(weapon, (uint8_t)(rd8(weapon) - 1)); break;
    case 0xb: wr8(weapon, 1); break;
    case 0xc: if (rd8(delay) != 0x19) wr8(delay, (uint8_t)(rd8(delay) - 0x19)); break;
    case 0xd: if (rd32(weapon2) != 4) wr32(weapon2, rd32(weapon2) + 1); break;
    case 0xe: wr32(weapon2, 0); break;
    case 0xf: extra_life(p); break;
    case 0x10: case 0x11: case 0x12: add_energy(p, (int)kind - 0xf); break;
    case 0x13: wr8(energy, PL_GET(p, energy_max)); break;
    case 0x14: add_energy(p, -3); break;
    case 0x15: wr8(energy, 0); break;
    case 0x16: more_energy(p); break;
    case 0x17: case 0x18: case 0x19: wr16(player_field(p, k_protect[kind - 0x17]), 1); break;
    case 0x1a: case 0x1b: case 0x1c: wr16(player_field(p, k_protect[kind - 0x1a]), 0); break;
    case 0x1d: destroy_all(0x1f5ab4); break;
    case 0x1e: destroy_all(0x1f5c94); break;
    case 0x1f: all_upgrades(p); break;
    }
}

/* ---- what comes out --------------------------------------------------------------------------- */

/* The choice for 0xff: 16 places, filled with the kinds the player has use
 * for, the most useful first; then one of them at random. */
typedef struct { uint32_t at; unsigned left; } mix;
static void offer(mix *m, uint8_t kind, unsigned n)                 /* 0x423b8f */
{
    for (; n && m->left; n--, m->left--) wr8(m->at++, kind);
}
static uint8_t choose(unsigned p)
{
    const uint8_t weapon = PL_GET(p, weapon), delay = PL_GET(p, weapon2_delay);
    const uint16_t speed = rd16(PL_AT(p, speed));
    const uint32_t weapon2 = rd32(PL_AT(p, weapon2));
    const bool keeps_speed = PL_GET(p, protect_speed), keeps_weapon = PL_GET(p, protect_weapon),
               keeps_weapon2 = PL_GET(p, protect_weapon2);
    mix m = {G_MIX, 0x10};
    if (rd32(0x4c1d98u) >= 4) {                                     /* (the level) */
        if (weapon == 1 || speed <= 2) offer(&m, 0x1f, 0x10);
        else if (speed != 4) offer(&m, weapon >= 3 ? 6 : 0x1f, 0x10);
    }
    if (speed <= 2) offer(&m, 6, 0x10);
    if (weapon == 1) offer(&m, 9, 0xf);
    if (weapon2 < 3) offer(&m, 0xd, (4 - weapon2) * (4 - weapon2) - 2);
    if (delay >= 0x4b) offer(&m, 0xc, 8);
    if (weapon == 2 && !keeps_weapon) offer(&m, 0x18, 4);
    if (weapon2 == 3 && !keeps_weapon2) offer(&m, 0x19, 4);
    if (speed == 3 && !keeps_speed) offer(&m, 0x17, 4);
    if (weapon == 2) offer(&m, 9, 4);
    if (speed == 3) offer(&m, 6, 4);
    if (weapon2 == 3) offer(&m, 0xd, 4);
    if (delay >= 0x32) offer(&m, 0xc, 8);
    if (weapon == 3 && !keeps_weapon) offer(&m, 0x18, 5);
    if (weapon2 == 4 && !keeps_weapon2) offer(&m, 0x19, 5);
    if (speed == 4 && !keeps_speed) offer(&m, 0x17, 5);
    offer(&m, 0x10, 4);
    offer(&m, 0, 4);
    offer(&m, 0x11, 4);
    offer(&m, 1, 4);
    return rd8(G_MIX + (rd16(0x46ffa6u) & 0xf));                    /* (the random seed as it is) */
}

/* Ship part n (from 1) comes out at the capsule's place, unless both players
 * have it. */
static void release_part(uint32_t e, uint8_t n)
{
    SP_SET(which, n);
    const uint32_t bit = 1u << (n - 1);
    if (PL_GET(0, parts) & PL_GET(1, parts) & bit) {
        SP_SET(which, 0);
        return;
    }
    const uint32_t k = SHIP_PART_KINDS + (uint32_t)sizeof(ship_part_kind) * (n - 1);
    SP_SET(x, (uint16_t)(GET(capsule_record, e, x) + 0xa));
    SP_SET(y, (uint16_t)(GET(capsule_record, e, y) - GET(ship_part_kind, k, up)));
    SP_SET(h, GET(ship_part_kind, k, h));
    SP_SET(spark_y, GET(ship_part_kind, k, spark_y));
    SP_SET(spark_x, GET(ship_part_kind, k, spark_x));
    SP_SET(picture, rd32(G_ARENA_BASE) + 0x33dcdu + GET(ship_part_kind, k, picture));
    SP_SET(place, GET(ship_part_kind, k, place));
    SP_SET(hold, 0x4f);
}

/* A capsule is open now. */
static void opened(uint32_t e)
{
    const uint16_t contents = GET(capsule_record, e, contents);
    const uint8_t part = (uint8_t)(contents >> 8);
    if (contents == EMPTY) return;
    if (part && part <= 0x1b) {
        if (!rd16(G_SPEED_LIST_ON)) release_part(e, part);
        SET(capsule_record, e, contents, EMPTY);
        return;
    }
    add16_at(PICKUPS_COUNT, 1);
    wr8(AT(capsule_record, e, contents) + 1, 0);
    const unsigned p = for_player2();
    if ((uint8_t)contents == 0xff) wr8(AT(capsule_record, e, contents), choose(p));
    /* Some give a slow ship a speed pickup instead, one at a time. */
    if (part == 0xff && rd16(PL_AT(p, speed)) <= 2 && !rd16(G_SPEEDS_OUT)) {
        SET(capsule_record, e, contents, 6);
        add16_at(G_SPEEDS_OUT, 1);
    }
}

/* 0x4234be: the capsules, what was in them, and the floating part. */
static void move(void)
{
    uint32_t e = CAPSULES;
    for (uint16_t n = (uint16_t)(rd16(CAPSULES_CLOSED) + rd16(CAPSULES_OPENED)); n; n--) {
        do e += sizeof(capsule_record); while (!GET(capsule_record, e, state));
        pick_nearer_player((uint16_t)((int16_t)GET(capsule_record, e, y) / 30 - 0x19),
                           (uint16_t)(GET(capsule_record, e, x) + 0x1c - rd16(G_SCROLL_X)));
        const uint16_t state = GET(capsule_record, e, state);
        if (state != CLOSED && state != OPEN) {
            SET(capsule_record, e, state, (uint16_t)(state + 1));
            if (state + 1 == OPEN) opened(e);
        }
        add16_at(AT(capsule_record, e, y), rd16(G_ADVANCE));
        if ((int16_t)GET(capsule_record, e, y) < 0x34bc) continue;
        if (GET(capsule_record, e, state) == CLOSED) {    /* it is off the screen */
            add16_at(CAPSULES_CLOSED, -1);
        } else {
            add16_at(CAPSULES_OPENED, -1);
            if (GET(capsule_record, e, state) == OPEN && GET(capsule_record, e, contents) != EMPTY) {
                add16_at(PICKUPS_COUNT, -1);
                if (GET(capsule_record, e, contents) == 6) speed_gone();
            }
        }
        SET(capsule_record, e, state, 0);
    }
    if (!SP_GET(which)) return;
    uint16_t dy = rd16(G_ADVANCE);
    if (SP_GET(hold)) {
        add16_at(SP_AT(hold), -1);
        dy = rd16(0x4b1f96u);
    }
    add16_at(SP_AT(y), dy);
    if ((int16_t)SP_GET(y) >= 0x2ee0) SP_SET(which, 0);
}

/* 0x423bb0 */
static void draw(void)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    uint32_t e = CAPSULES;
    for (uint16_t n = (uint16_t)(rd16(CAPSULES_CLOSED) + rd16(CAPSULES_OPENED)); n; n--) {
        do e += sizeof(capsule_record); while (!GET(capsule_record, e, state));
        const uint16_t x = (uint16_t)((int16_t)(GET(capsule_record, e, x) - rd16(G_SCROLL_X)) >> 1);
        const uint16_t y = (uint16_t)((int16_t)GET(capsule_record, e, y) / 60 - 0x19);
        sprite_draw((GET(capsule_record, e, state) == CLOSED ? 0x1f5f64u : 0x1f61c4u) + arena, x, y, 0x1c, 0x19);
        if (GET(capsule_record, e, state) == OPEN && !(GET(capsule_record, e, contents) & 0x8000))
            sprite_draw(rd32(0x471114u + 4u * GET(capsule_record, e, contents)) + arena, (uint16_t)(x + 4), (uint16_t)(y + 4), 0x14, 0x10);
    }
    const uint32_t part = SP_GET(which);
    if (!part) return;
    const uint16_t y = (uint16_t)((uint16_t)(0x5dc + SP_GET(y)) / 0x3c - 0x19), x = (uint16_t)((int16_t)(SP_GET(x) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t hold = SP_GET(hold), h = SP_GET(h);
    if (hold)
        sprite_remap(8, arena + 0x1d45c9u + 0x70u * (hold >> 2 & 1), (uint16_t)(x + SP_GET(spark_x)),
                     (uint16_t)(y - SP_GET(spark_y) + h), 8, 0xa);
    sprite_draw(rd32(0x4b0828u + 4 * (part - 1)) + arena, x, y, 0x10, h);
}

/* Capsules_Step (0x4234a8): the shots that hit them (collide.c), then they
 * move and are drawn. */
HAND_FN(4234a8)
{
    const entry_regs saved = entry_regs_save();
    core_call(f_434df0, 0x4234adu);
    move();
    draw();
    entry_regs_restore(&saved);
    x86_ret();
}
