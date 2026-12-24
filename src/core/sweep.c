/*
 * Two ways to hit everything at once (stage C, docs/plan.md), in plain C:
 *
 *   0x436399  the blasts that burst (the 14-byte records from 0x51f354, count
 *             0x4b0dc8, whose first word counts down): at 10 the explosion
 *             starts, at 1 everything within 30 steps of 8 pixels is hit, the
 *             harder the nearer
 *   0x4241f2  "destroy everything" (KillAll): the enemies die, the bosses and
 *             the rest of the hazards too; the objects have their own,
 *             0x424252
 *
 * The entries (HAND_STATE in replaced.h) leave the registers as they found them.
 */
#include "core.h"
#include "deaths.h"
#include "effects.h"

#define G_SCORE_AT      0x46ffe8u   /* dword: whose score the points go to */
#define G_CENTRE_Y      0x46ff3cu   /* words: the blast's middle, 1/32 pixels */
#define G_CENTRE_X      0x46ff40u
#define G_NEAREST       0x46ff4au   /* word: a boss's nearest arm: the hit's strength, */
#define G_NEAREST_ANGLE 0x46ff48u   /* word: its angle, */
#define G_NEAREST_ARM   0x46ff78u   /* dword: and its record */

/* ---- a blast ------------------------------------------------------------------------------- */

/* How hard the blast hits the point (x, y in 1/32 pixels of the screen): 30 at
 * its middle, 0 out of reach (0x43763e). */
typedef struct { uint16_t strength, angle; uint32_t high; } reach;
static reach blast_reach(uint16_t x, uint16_t y)
{
    const int16_t dx = (int16_t)(x - rd16(G_CENTRE_X)), dy = (int16_t)(rd16(G_CENTRE_Y) - y);
    WR_REG(R_ECX, 4, (uint32_t)(int32_t)dx);
    WR_REG(R_EDX, 4, (uint32_t)((int32_t)((uint32_t)(int32_t)dy * 0x13333u) >> 16));
    core_call(f_42aab2, 0x437663u);
    const uint32_t steps = B2_GET(distance) >> 8;    /* the distance */
    const uint16_t left = (uint16_t)(0x1e - steps);
    return (reach){left & 0x8000 ? 0 : left, (uint16_t)EBX, steps & 0xffff0000u};
}

/* A hit as hard as the reach allows; nothing out of reach. */
static void blast_hits(hit_func hit, uint32_t e, uint16_t x, uint16_t y, uint16_t factor)
{
    const reach r = blast_reach((uint16_t)(x << 5), (uint16_t)(y << 5));
    if (!r.strength) return;
    const uint16_t damage = (uint16_t)(r.strength * factor);
    const blow b = {.damage = r.high | damage, .armour = damage};
    hit(e, &b);
}

/* The n-th live record after e. */
static uint32_t next_live(uint32_t e, uint32_t stride)
{
    do e += stride; while (!rd16(e));
    return e;
}

static const struct {
    uint32_t count, before, stride;
    uint8_t absent;             /* a word that, set, leaves the record out (0: none) */
    hit_func hit;
    uint8_t factor;
} k_enemies[11] = {
    [1]  = {ENEMIES1_COUNT, ENEMIES1, sizeof(enemy1_record), 0,    enemy1_hit,  3},
    [2]  = {ENEMIES2_COUNT, ENEMIES2, sizeof(enemy2_record), offsetof(enemy2_record, state),    enemy2_hit,  4},
    [3]  = {ENEMIES3_COUNT, ENEMIES3, sizeof(enemy3_record), offsetof(enemy3_record, far),    enemy3_hit,  0x1e},
    [4]  = {ENEMIES4_COUNT, ENEMIES4, sizeof(enemy4_record), 0,    enemy4_hit,  3},
    [5]  = {ENEMIES5_COUNT, ENEMIES5, sizeof(enemy5_record), offsetof(enemy5_record, wait), enemy5_hit,  3},
    [6]  = {ENEMIES6_COUNT, ENEMIES6, sizeof(enemy6_record), 0,    enemy6_hit,  0x1e},
    [7]  = {ENEMIES7_COUNT, ENEMIES7, sizeof(enemy7_record), 0,    enemy7_hit,  0x1e},
    [8]  = {ENEMIES8_COUNT, ENEMIES8, sizeof(enemy8_record), 0,    enemy8_hit,  0x1e},
    [9]  = {ENEMIES9_COUNT, ENEMIES9, sizeof(enemy9_record), 0,    enemy9_hit,  3},
    [10] = {ENEMIES10_COUNT, ENEMIES10, sizeof(enemy10_record), 0,    class10_hit, 0x1c},
};

static void blast_enemies(unsigned c)
{
    uint32_t e = k_enemies[c].before;
    for (uint16_t n = rd16(k_enemies[c].count); n; n--) {
        e = next_live(e, k_enemies[c].stride);
        if (k_enemies[c].absent && rd16(e + k_enemies[c].absent)) continue;
        const uint16_t scroll = rd16(G_SCROLL_X);
        if (c == 1) {                                               /* (its x is in 1/32 pixels) */
            const reach r = blast_reach((uint16_t)(GET(enemy1_record, e, x) - ((scroll - GET(enemy1_record, e, kind.w)) << 5)),
                                        (uint16_t)((GET(enemy1_record, e, y) + GET(enemy1_record, e, kind.h)) << 5));
            const blow b = {.damage = (uint16_t)(r.strength * 3)};
            if (r.strength) enemy1_hit(e, &b);
            continue;
        }
        const point p = enemy_centre(c, e);
        blast_hits(k_enemies[c].hit, e, (uint16_t)(p.x - (c == 2 ? 0 : scroll)), p.y, k_enemies[c].factor);
    }
}

/* The capsules and the carriers (state and place alike in both) that are
 * there (state 1) and below the top of the level. */
typedef void (*object_func)(uint32_t e);
static void each_fallen(uint32_t count, uint32_t before, uint32_t stride, object_func f)
{
    uint32_t e = before;
    for (uint16_t n = rd16(count); n; n--) {
        do e += stride; while (GET(capsule_record, e, state) != 1);
        if (!(GET(capsule_record, e, y) & 0x8000)) f(e);
    }
}
static void each_pickup(object_func f) { each_fallen(CAPSULES_CLOSED, CAPSULES, sizeof(capsule_record), f); }
static void each_carrier(object_func f) { each_fallen(CARRIERS_COUNT, CARRIERS, sizeof(carrier_record), f); }

/* The objects 1 to 3 that can be hit: live (2 and 3: in state 1), and free to
 * fire (state and no_fire are alike in all). */
static void each_standing(uint32_t count, uint32_t before, uint32_t stride, bool state1, object_func f)
{
    uint32_t e = before;
    for (uint16_t n = rd16(count); n; n--) {
        e = next_live(e, stride);
        if ((!state1 || GET(gun_object, e, state) == 1) && !GET(gun_object, e, no_fire)) f(e);
    }
}
static void each_object1(object_func f) { each_standing(OBJECTS1_COUNT, OBJECTS1, sizeof(object1_record), false, f); }
static void each_object2(object_func f) { each_standing(OBJECTS2_COUNT, OBJECTS2, sizeof(object2_record), true, f); }
static void each_object3(object_func f) { each_standing(OBJECTS3_COUNT, OBJECTS3, sizeof(object3_record), true, f); }

static uint16_t pixels(uint16_t fy) { return (uint16_t)((int16_t)fy / 30); }
static uint16_t on_screen(uint16_t x) { return (uint16_t)(x - rd16(G_SCROLL_X)); }

static void blast_pickup(uint32_t e)
{
    const uint16_t y = (uint16_t)(((uint32_t)GET(capsule_record, e, y) << 6) / 0x3c - 0x2c0);      /* (1/32 pixels) */
    if (blast_reach((uint16_t)(on_screen((uint16_t)(GET(capsule_record, e, x) + 0x16)) << 5), y).strength) pickup_hit(e, NULL);
}
static void blast_carrier(uint32_t e)
{
    const uint16_t y = (uint16_t)(((uint32_t)GET(carrier_record, e, y) << 6) / 0x3c - 0x380);
    if (blast_reach((uint16_t)(on_screen((uint16_t)(GET(carrier_record, e, x) + 0x1e)) << 5), y).strength) carrier_hit(e, NULL);
}
static void blast_object1(uint32_t e)
{
    blast_hits(object1_hit, e, on_screen((uint16_t)(pixels(GET(object1_record, e, x)) + GET(object1_record, e, kind.w))),
               (uint16_t)(pixels(GET(object1_record, e, y)) + GET(object1_record, e, kind.h)), 1);
}
static void blast_gun_object(uint32_t e, hit_func hit)
{
    blast_hits(hit, e, on_screen((uint16_t)(GET(gun_object, e, x) + GET(gun_object, e, w))),
               (uint16_t)(pixels(GET(gun_object, e, y)) + GET(gun_object, e, h)), 1);
}
static void blast_object2(uint32_t e) { blast_gun_object(e, object2_hit); }
static void blast_object3(uint32_t e) { blast_gun_object(e, object3_hit); }

static void blast_armoured(void)
{
    uint32_t e = ARMOURED;
    for (uint16_t n = rd16(ARMOURED_COUNT); n; n--) {
        e = next_live(e, sizeof(armoured_record));
        if (GET(armoured_record, e, flags) & 2)
            blast_hits(armoured_hit, e, on_screen((uint16_t)(((int16_t)GET(armoured_record, e, x) >> 5) + GET(armoured_record, e, w))),
                       (uint16_t)(pixels(GET(armoured_record, e, y)) - GET(armoured_record, e, h)), 6);
    }
}

static void blast_big_enemies(void)
{
    static const struct { uint8_t at, record, level; } parts[10] = {
        {0x12, BIG_FLINCH(8), 4}, {0x10, BIG_FLINCH(9), 5}, {0xe, BIG_FLINCH(7), 3}, {0, BIG_FLINCH(0), 3},
        {0xc, BIG_FLINCH(6), 2}, {0xa, BIG_FLINCH(5), 2}, {8, BIG_FLINCH(4), 2}, {6, BIG_FLINCH(3), 2}, {4, BIG_FLINCH(2), 2}, {2, BIG_FLINCH(1), 2},
    };
    uint32_t e = BIG_ENEMIES;
    for (uint16_t n = rd16(BIG_ENEMIES_COUNT); n; n--) {
        e = next_live(e, 0x5a4);
        for (unsigned i = 0; i < 10; i++) {
            wr32(G_BIG_PART, parts[i].record);
            wr16(G_BIG_LEVEL, parts[i].level);
            big_enemy_part(e, parts[i].at);
            blast_hits(big_enemy_hit, e, rd16(G_BIG_X), rd16(G_BIG_Y), 0x1c);
        }
        wr32(G_BIG_PART, BIG_FLINCH(0));
    }
}

/* Bosses 2 and 3: the nearest of the four arms (0x4375d6, 0x43760d)... */
static void nearest_arm(uint32_t e)
{
    const reach r = blast_reach((uint16_t)((int32_t)GET(limb_record, e, elbow.x) >> 10), (uint16_t)((int32_t)GET(limb_record, e, elbow.y) >> 10));
    if (!r.strength || (int16_t)rd16(G_NEAREST) >= (int16_t)r.strength) return;
    wr16(G_NEAREST, r.strength);
    wr16(G_NEAREST_ANGLE, r.angle);
    wr32(G_NEAREST_ARM, e);
}
/* ...and the strength of its shake, by the side the blast is on. */
static uint32_t arm_shake(uint32_t e)
{
    const int side = 1 - 2 * (rd16(G_NEAREST_ANGLE) / 0x168);
    return (uint32_t)(int32_t)(int16_t)(rd16(G_NEAREST) * 0x19) * ((uint32_t)side * GET(limb_record, e, side));
}

static void blast_boss2(void)
{
    if (!B2_GET(health)) return;
    const reach r = blast_reach((uint16_t)((int32_t)B2_GET(x) >> 10), (uint16_t)((int32_t)B2_GET(y) >> 10));
    if (r.strength) {
        const blow b = {.damage = r.strength * 0x4bu, .angle = (uint32_t)r.angle << 15, .strength = r.strength * 0x19u, .frames = 4};
        B2_SET(stagger, (uint16_t)(B2_GET(stagger) - 0x64));
        boss2_hit(0, &b);
    }
    wr16(G_NEAREST, 0xffff);
    for (uint32_t e = B2_AT(arms); e <= B2_AT(arms[3]); e += sizeof(boss2_arm))
        if (GET(limb_record, e, health)) nearest_arm(e);
    if ((int16_t)rd16(G_NEAREST) <= 0) return;
    const uint32_t e = rd32(G_NEAREST_ARM);
    const blow b = {.damage = rd16(G_NEAREST) * 0x23u, .strength = arm_shake(e), .frames = 8};
    SET(limb_record, e, stagger, (uint16_t)(GET(limb_record, e, stagger) - 0x64));
    boss2_arm_hit(e, &b);
}

static void blast_boss3(void)
{
    if (!B3_GET(health) || B3_GET(B3_FAR_AWAY)) return;
    const reach r = blast_reach((uint16_t)((int32_t)B3_GET(trunk_x) >> 10), (uint16_t)((int32_t)B3_GET(trunk_y) >> 10));
    if (!r.strength) return;
    const blow b = {.damage = r.strength * 0x50u, .angle = (uint32_t)r.angle << 15, .strength = r.strength * 0x14u, .frames = 4};
    B3_SET(stagger, (uint16_t)(B3_GET(stagger) - 0x64));
    boss3_hit(0, &b);
    wr16(G_NEAREST, 0xffff);
    for (uint32_t e = B3_AT(limbs); e <= B3_AT(limbs[3]); e += sizeof(boss3_limb)) nearest_arm(e);
    if ((int16_t)rd16(G_NEAREST) <= 0) return;
    const uint32_t e = rd32(G_NEAREST_ARM);                         /* (only shaken) */
    SET(limb_record, e, stagger, 0x64);
    boss3_arm_shake(arm_shake(e), 8);
}

static void blast_boss4(void)
{
    if (!B4_GET(health)) return;
    for (uint32_t e = B4_AT(segments); e < B4_AT(segments[9]); e += 0x40)
        if (!GET(boss4_segment, e, behind)) blast_hits(boss4_hit, e, (uint16_t)GET(boss4_segment, e, x), (uint16_t)GET(boss4_segment, e, y), (uint16_t)(GET(boss4_segment, e, times) * 6));
}

/* One of the last boss's parts, from its position (x in pixels, y in 1/30). */
static void blast_final(hit_func hit, uint32_t e, uint32_t at, uint16_t dx, uint16_t dy)
{
    blast_hits(hit, e, on_screen((uint16_t)(rd16(at) + dx)), (uint16_t)(pixels(rd16(at + 2)) - dy), 0x64);
}

/* The turrets still standing. */
static void each_turret(object_func f)
{
    uint32_t e = FINAL_TURRETS;
    for (uint16_t n = FB_GET(turrets); n; n--) {
        do e += sizeof(final_gun); while (!GET(final_gun, e, age));
        if (GET(final_gun, e, health)) f(e);
    }
}
static void blast_turret(uint32_t e) { blast_final(final_turret_hit, e, AT(final_gun, e, x), 0x2a, 0x24); }

/* 0x4363d2: the blast at s hits. */
static void blast_everything(uint32_t s)
{
    wr32(G_SCORE_AT, rd32(GET(wave_record, s, owner) + 0x46ffecu));
    wr16(G_CENTRE_Y, (uint16_t)((GET(wave_record, s, y) + 0x10) << 5));
    wr16(G_CENTRE_X, (uint16_t)((on_screen(GET(wave_record, s, x)) + 0xc) << 5));
    blast_enemies(1);
    blast_enemies(2);
    blast_enemies(3);
    each_pickup(blast_pickup);
    blast_enemies(4);
    each_carrier(blast_carrier);
    blast_enemies(5);
    blast_armoured();
    blast_big_enemies();
    blast_enemies(6);
    blast_enemies(7);
    blast_enemies(8);
    each_object1(blast_object1);
    each_object2(blast_object2);
    blast_boss2();
    blast_boss3();
    blast_boss4();
    if (B5_GET(health) && !B5_GET(behind)) blast_hits(boss5_hit, 0, (uint16_t)B5_GET(x), (uint16_t)B5_GET(y), 0x64);
    if (FB_GET(outer.part.health) && FB_GET(outer.open) >= 0xf) blast_final(final_outer_hit, 0, FB_AT(outer.part.x), 0x92, 0x6b);
    each_turret(blast_turret);
    if (FB_GET(core.part.health)) blast_final(final_core_hit, 0, FB_AT(core.part.x), 0x92, 0x6b);
    blast_enemies(9);
    blast_enemies(10);
    each_object3(blast_object3);
}

/* 0x436e87: its explosion. */
static void blast_explodes(uint32_t s)
{
    static const piece_kind shock = {0x10d, 0x3e, 1, 1, 1, 1, 0x10};
    const uint16_t x = (uint16_t)(GET(wave_record, s, x) + 0xc), y = (uint16_t)(GET(wave_record, s, y) + 0x10), fy = (uint16_t)(y * 0x1e);
    burst_at(x, y);
    burst_at_fine(x, fy);
    if (piece(0x4b0400, 0xc, (uint16_t)(x - 0x10d), (uint16_t)(fy - 0x744), &shock) && debris(x, fy, 1, &k_debris_wide)) {
        cue_add(0x4bbea0, 0);
        burst_layer(1);
        burst(BURST_BOMB);
    }
    sound(0x447608, pan_of(x));
}

HAND_FN(436399)
{
    const entry_regs saved = entry_regs_save();
    uint32_t s = SHIP7_WAVES;
    for (uint16_t n = rd16(SHIP7_WAVES_COUNT); n; n--) {
        s = next_live(s, sizeof(wave_record));
        if (GET(wave_record, s, life) == 0xa) blast_explodes(s);
        if (GET(wave_record, s, life) == 1) blast_everything(s);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- destroy everything ------------------------------------------------------------------------ */

static void kill_pickup(uint32_t e) { pickup_hit(e, NULL); }
static void kill_carrier(uint32_t e) { carrier_hit(e, NULL); }
static void kill_object1(uint32_t e) { object1_hit(e, NULL); }
static void kill_object2(uint32_t e) { object2_hit(e, NULL); }
static void kill_object3(uint32_t e) { object3_hit(e, NULL); }

static void kill_class(unsigned c)
{
    uint32_t e = k_enemies[c].before;
    for (uint16_t n = rd16(k_enemies[c].count); n; n--) {
        e = next_live(e, k_enemies[c].stride);
        enemy_die(c, e);
    }
}

/* The bosses and the big enemies: one hit that takes all they have. */
static void kill_big_enemies(void)
{
    uint32_t e = BIG_ENEMIES;
    for (uint16_t n = rd16(BIG_ENEMIES_COUNT); n; n--) {
        e = next_live(e, 0x5a4);
        const blow b = {.damage = rd16(e)};
        wr32(G_BIG_PART, BIG_FLINCH(8));
        wr16(G_BIG_LEVEL, 1);
        big_enemy_part(e, 0x12);
        big_enemy_hit(e, &b);
    }
}

static void kill_boss4(void)
{
    const uint16_t health = B4_GET(health);
    if (!health) return;
    wr16(G_CENTRE_Y, health);
    for (unsigned i = 0; i < 9; i++) {
        if (B4_GET(segments[i].behind)) continue;
        const uint16_t times = B4_GET(segments[B4_TAIL].times);
        if (!times) rt_divide_error();
        const blow b = {.damage = health / times + 1u};
        boss4_hit(B4_AT(segments), &b);
        return;
    }
}

static void kill16(uint32_t health, hit_func hit)
{
    const blow b = {.damage = rd16(health)};
    if (b.damage) hit(0, &b);
}
static void kill32(uint32_t health, hit_func hit)
{
    const blow b = {.damage = rd32(health)};
    if (b.damage) hit(0, &b);
}

/* KillAll: the hazards go to their end, then every enemy and boss. */
HAND_FN(4241f2)
{
    static const uint8_t first[] = {1, 4, 5, 6, 7, 8, 9, 10, 2, 3};
    const entry_regs saved = entry_regs_save();
    core_call(f_41b710, 0x4241f7u);
    core_call(f_41b9b6, 0x4241fcu);
    core_call(f_41bd40, 0x424201u);
    for (unsigned i = 0; i < sizeof first; i++) kill_class(first[i]);
    kill_big_enemies();
    kill16(B2_AT(health), boss2_hit);
    kill16(B3_AT(health), boss3_hit);
    kill_boss4();
    if (!B5_GET(behind)) kill16(B5_AT(health), boss5_hit);
    kill32(FB_AT(outer), final_outer_hit);
    kill32(FB_AT(dome.health), final_dome_hit);
    each_turret(final_turret_die);
    kill32(FB_AT(core), final_core_hit);
    entry_regs_restore(&saved);
    x86_ret();
}

/* KillObjects (0x424252): the pickups and the objects on the screen. Its
 * one caller is plain C (the mega bomb, playershots.c); its entry is gone. */
void kill_objects(void)
{
    each_pickup(kill_pickup);
    each_carrier(kill_carrier);
    each_object1(kill_object1);
    each_object2(kill_object2);
    each_object3(kill_object3);
}
