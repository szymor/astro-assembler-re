/*
 * The capsules and what is in them (stage C, docs/plan.md), in plain C.
 *
 * A capsule (0x51f3b8, 8 bytes: state, x, y, contents; state 1 until it is
 * shot, then 2 to 0x10 while it opens) moves down with the landscape. Open, it
 * lets out a ship part (the contents' high byte, 1 to 0x1b; one at a time, at
 * 0x4b0620) or becomes a pickup (the low byte; 0xff: chosen by what the player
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

#define G_CLOSED      0x471006u  /* words: how many capsules are closed, */
#define G_OPENED      0x471008u  /* how many are not, */
#define G_PICKUPS     0x47100au  /* and the pickups not taken yet */
#define G_SPEEDS_OUT  0x4711b4u  /* word: the speed pickups given because the ship is slow */
#define G_MIX         0x471194u  /* 16 bytes: the kinds to choose from */
#define G_ADVANCE     0x4b1f98u  /* word: this frame's scroll */
#define G_SPEED_LIST_ON 0x4b3ba2u /* word: a speed list is being followed */
#define G_SPEED_LIST  0x46ffc0u  /* dword: its position */
#define G_ALONE       0x470004u  /* dword: the pickups are chosen for player 2 */

/* A capsule's fields. */
#define STATE    0u
#define AT_X     2u              /* pixels of the level */
#define AT_Y     4u              /* 1/30 pixels */
#define CONTENTS 6u
#define CLOSED   1
#define OPEN     0x10
#define EMPTY    0x8000u

/* The ship part that floats on the screen. */
#define PART         0x4b0620u   /* byte: which (1-27), 0 none */
#define PART_X       0x4b0628u   /* words */
#define PART_Y       0x4b062au
#define PART_SPARK_Y 0x4b062cu
#define PART_SPARK_X 0x4b062eu
#define PART_H       0x4b0630u
#define PART_PICTURE 0x4b0632u   /* dword */
#define PART_HOLD    0x4b0636u   /* word: frames it sparkles and follows the fast landscape */
#define PART_38      0x4b0638u   /* dword */

/* Player 1's fields; player_field() gives player 2's. */
#define P1_PARTS        0x47008cu   /* bits: the parts it has */
#define P1_SWAPPED      0x4700c4u   /* word: controls swapped while +2 counts down */
#define P1_BURST        0x470198u   /* words: the flame burst of a faster ship */
#define P1_SPEED_SHOWN  0x4701a0u   /* word */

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
    wr16(player_field(p, P1_BURST), 0x24);
    wr16(player_field(p, P1_BURST) + 2, 4);
    wr16(player_field(p, P1_BURST) + 4, 6);
}

/* Faster by a step (0x423fc9). */
static void faster(unsigned p)
{
    const uint32_t speed = player_field(p, P1_SPEED);
    if (rd16(speed) == 4) return;
    add16_at(speed, 1);
    add16_at(player_field(p, P1_SPEED_SHOWN), 1);
    burst_of_speed(p);
    speed_gone();
}

/* A step towards a stronger main weapon (0x424030): the step's 18-byte record
 * of its display; every third raises the weapon. */
static void weapon_step(unsigned p)
{
    const uint32_t weapon = player_field(p, P1_WEAPON), at = player_field(p, P1_WEAPON_STEP);
    if (rd8(weapon) == 3) return;
    const uint8_t step = rd8(at);
    copy_forward(p ? 0x519a4cu : 0x519a38u, 0x519a00u + 0x12u * step, 0x12);
    if (step == 2) wr8(weapon, (uint8_t)(rd8(weapon) + 1));
    wr8(at, step == 2 ? 0 : (uint8_t)(step + 1));
}

/* Energy, from 0 to its cap (0x4240e3). */
static void add_energy(unsigned p, int n)
{
    const uint8_t cap = rd8(player_field(p, P1_ENERGY_MAX));
    uint8_t energy = (uint8_t)(rd8(player_field(p, P1_ENERGY)) + n);
    if (energy & 0x80) energy = 0;
    wr8(player_field(p, P1_ENERGY), energy > cap ? cap : energy);
}

/* A larger energy cap, at most 0x20 (0x424120), and its new cell's display. */
static void more_energy(unsigned p)
{
    const uint32_t at = player_field(p, P1_ENERGY_MAX);
    const uint8_t cap = rd8(at);
    if (cap == 0x20) return;
    wr8(at, (uint8_t)(cap + 1));
    const uint32_t cell = (p ? 0x519d28u : 0x519d08u) + (uint8_t)((cap + 1 - 0x19) << 2);
    wr16(cell, 0x48);
    wr16(cell + 2, 1);
}

void extra_life(unsigned p)
{
    const uint32_t lives = player_field(p, P1_LIVES);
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
    wr16(player_field(p, P1_SPEED), 4);
    wr16(player_field(p, P1_SPEED_SHOWN), 4);
    burst_of_speed(p);
    wr8(player_field(p, P1_WEAPON), 3);
    wr8(player_field(p, P1_WEAPON_STEP), 0);
    wr32(player_field(p, P1_WEAPON2), 4);
    wr8(player_field(p, P1_WEAPON2_DELAY), 0x19);
}

void pickup_take(unsigned p, uint32_t kind, uint16_t x, uint16_t y)
{
    static const struct { uint16_t picture; int32_t points; } k_bonus[5] = {
        {0, 500}, {0x10, 1000}, {0x18, 2000}, {0x20, 5000}, {0x40, -20000},
    };
    static const uint32_t k_protect[3] = {P1_PROTECT_SPEED, P1_PROTECT_WEAPON, P1_PROTECT_WEAPON2};
    const uint32_t weapon = player_field(p, P1_WEAPON), weapon2 = player_field(p, P1_WEAPON2), delay = player_field(p, P1_WEAPON2_DELAY);
    const uint32_t energy = player_field(p, P1_ENERGY), swapped = player_field(p, P1_SWAPPED);
    switch (kind) {
    case 0: case 1: case 2: case 3: case 4:
        show_bonus(k_bonus[kind].picture, (uint32_t)k_bonus[kind].points, (uint16_t)(((int16_t)x >> 1) - 8), (uint16_t)(((int16_t)y >> 1) + 2));
        break;
    case 5: wr32(rd32(0x46ffe8u), 0); break;                        /* the score is lost */
    case 6: faster(p); break;
    case 7:
        wr16(player_field(p, P1_SPEED), 2);
        wr16(player_field(p, P1_SPEED_SHOWN), 2);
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
    case 0x13: wr8(energy, rd8(player_field(p, P1_ENERGY_MAX))); break;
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
    const uint8_t weapon = rd8(player_field(p, P1_WEAPON)), delay = rd8(player_field(p, P1_WEAPON2_DELAY));
    const uint16_t speed = rd16(player_field(p, P1_SPEED));
    const uint32_t weapon2 = rd32(player_field(p, P1_WEAPON2));
    const bool keeps_speed = rd16(player_field(p, P1_PROTECT_SPEED)), keeps_weapon = rd16(player_field(p, P1_PROTECT_WEAPON)),
               keeps_weapon2 = rd16(player_field(p, P1_PROTECT_WEAPON2));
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
    wr8(PART, n);
    const uint32_t bit = 1u << (n - 1);
    if (rd32(P1_PARTS) & rd32(player_field(1, P1_PARTS)) & bit) {
        wr8(PART, 0);
        return;
    }
    const uint32_t k = 0x4b0678u + 0x10u * (n - 1);                 /* y, height, spark y, x, picture, ? */
    wr16(PART_X, (uint16_t)(rd16(e + AT_X) + 0xa));
    wr16(PART_Y, (uint16_t)(rd16(e + AT_Y) - rd16(k)));
    wr16(PART_H, rd16(k + 2));
    wr16(PART_SPARK_Y, rd16(k + 4));
    wr16(PART_SPARK_X, rd16(k + 6));
    wr32(PART_PICTURE, rd32(G_ARENA_BASE) + 0x33dcdu + rd32(k + 8));
    wr32(PART_38, rd32(k + 0xc));
    wr16(PART_HOLD, 0x4f);
}

/* A capsule is open now. */
static void opened(uint32_t e)
{
    const uint16_t contents = rd16(e + CONTENTS);
    const uint8_t part = (uint8_t)(contents >> 8);
    if (contents == EMPTY) return;
    if (part && part <= 0x1b) {
        if (!rd16(G_SPEED_LIST_ON)) release_part(e, part);
        wr16(e + CONTENTS, EMPTY);
        return;
    }
    add16_at(G_PICKUPS, 1);
    wr8(e + CONTENTS + 1, 0);
    const unsigned p = for_player2();
    if ((uint8_t)contents == 0xff) wr8(e + CONTENTS, choose(p));
    /* Some give a slow ship a speed pickup instead, one at a time. */
    if (part == 0xff && rd16(player_field(p, P1_SPEED)) <= 2 && !rd16(G_SPEEDS_OUT)) {
        wr16(e + CONTENTS, 6);
        add16_at(G_SPEEDS_OUT, 1);
    }
}

/* 0x4234be: the capsules, what was in them, and the floating part. */
static void move(void)
{
    uint32_t e = 0x51f3b8;
    for (uint16_t n = (uint16_t)(rd16(G_CLOSED) + rd16(G_OPENED)); n; n--) {
        do e += 8; while (!rd16(e));
        pick_nearer_player((uint16_t)((int16_t)rd16(e + AT_Y) / 30 - 0x19), (uint16_t)(rd16(e + AT_X) + 0x1c - rd16(G_SCROLL_X)));
        const uint16_t state = rd16(e);
        if (state != CLOSED && state != OPEN) {
            wr16(e, (uint16_t)(state + 1));
            if (state + 1 == OPEN) opened(e);
        }
        add16_at(e + AT_Y, rd16(G_ADVANCE));
        if ((int16_t)rd16(e + AT_Y) < 0x34bc) continue;
        if (rd16(e) == CLOSED) {                                    /* it is off the screen */
            add16_at(G_CLOSED, -1);
        } else {
            add16_at(G_OPENED, -1);
            if (rd16(e) == OPEN && rd16(e + CONTENTS) != EMPTY) {
                add16_at(G_PICKUPS, -1);
                if (rd16(e + CONTENTS) == 6) speed_gone();
            }
        }
        wr16(e, 0);
    }
    if (!rd8(PART)) return;
    uint16_t dy = rd16(G_ADVANCE);
    if (rd16(PART_HOLD)) {
        add16_at(PART_HOLD, -1);
        dy = rd16(0x4b1f96u);
    }
    add16_at(PART_Y, dy);
    if ((int16_t)rd16(PART_Y) >= 0x2ee0) wr8(PART, 0);
}

/* 0x423bb0 */
static void draw(void)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    uint32_t e = 0x51f3b8;
    for (uint16_t n = (uint16_t)(rd16(G_CLOSED) + rd16(G_OPENED)); n; n--) {
        do e += 8; while (!rd16(e));
        const uint16_t x = (uint16_t)((int16_t)(rd16(e + AT_X) - rd16(G_SCROLL_X)) >> 1), y = (uint16_t)((int16_t)rd16(e + AT_Y) / 60 - 0x19);
        sprite_draw((rd16(e) == CLOSED ? 0x1f5f64u : 0x1f61c4u) + arena, x, y, 0x1c, 0x19);
        if (rd16(e) == OPEN && !(rd16(e + CONTENTS) & 0x8000))
            sprite_draw(rd32(0x471114u + 4u * rd16(e + CONTENTS)) + arena, (uint16_t)(x + 4), (uint16_t)(y + 4), 0x14, 0x10);
    }
    const uint32_t part = rd8(PART);
    if (!part) return;
    const uint16_t y = (uint16_t)((uint16_t)(0x5dc + rd16(PART_Y)) / 0x3c - 0x19), x = (uint16_t)((int16_t)(rd16(PART_X) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t hold = rd16(PART_HOLD), h = rd16(PART_H);
    if (hold)
        sprite_remap(8, arena + 0x1d45c9u + 0x70u * (hold >> 2 & 1), (uint16_t)(x + rd16(PART_SPARK_X)),
                     (uint16_t)(y - rd16(PART_SPARK_Y) + h), 8, 0xa);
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
