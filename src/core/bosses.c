/*
 * The big enemies' and the bosses' hits and deaths (stage C, docs/plan.md),
 * in plain C; see deaths.h. Each hit routine starts the hit flash, lets the
 * body smoke the more the lower its health is, plays the hit's sound, takes
 * the damage and, at the end, blows the boss up and sets the script that
 * goes on (0x4b1f64).
 *
 * Boss 2 (0x497ae0) has four arms with health of their own: a hit on the
 * body costs each arm half of it, a hit on an arm costs the body a third.
 * Boss 4 (0x498904) is a chain of nine segments sharing one health; a
 * segment's `times` multiplies what it takes. The last boss is the outer part
 * (its hull), the dome, the turrets and the core.
 */
#include "core.h"
#include "deaths.h"
#include "effects.h"

#define G_FRAME         0x46ffa0u   /* dword: the frames' counter */
#define G_SEED          0x46ffa6u   /* word: the random seed */
#define G_LEVEL         0x4c1d98u   /* dword: the level (1..6) */
#define G_NEXT_SCRIPT   0x4b1f64u   /* dword: the script to go on with */
#define G_SHAPE_X       0x46ff60u   /* dwords: the wreck's place */
#define G_SHAPE_Y       0x46ff64u

static uint16_t sar15(uint32_t at) { return (uint16_t)((int32_t)rd32(at) >> 15); }

/* Takes the 16-bit damage off the health at `at`; true when it is used up. */
static bool used_up(uint32_t at, uint16_t damage)
{
    const int left = (int16_t)rd16(at) - (int16_t)damage;
    wr16(at, (uint16_t)left);
    return left <= 0;
}
static bool used_up32(uint32_t at, uint32_t damage)
{
    const int64_t left = (int64_t)(int32_t)rd32(at) - (int32_t)damage;
    wr32(at, (uint32_t)left);
    return left <= 0;
}

/* The section's script variant (Core_GetLevelScript, 0x408cf1). */
void next_script(uint32_t section)
{
    const uint32_t level = rd32(0x4c1da4u + 4u * (rd32(G_LEVEL) - 1));
    wr32(G_NEXT_SCRIPT, rd32(level + 4u * (section * 3u + rd32(0x556abcu))));
}

/* ---- smoke ------------------------------------------------------------------------------------ */

static const smoke_step
    k_smoke_body[] = {{0xc, 0}, {4, 1}, {2, 2}, {1, 3}, {0, 8}},
    k_smoke_big[] = {{0x18, 0}, {8, 1}, {2, 2}, {1, 0xa}, {0, 0x32}},
    k_smoke_chain[] = {{0xc, 1}, {8, 2}, {4, 4}, {2, 8}, {1, 0xc}, {0, 0x10}},
    k_smoke_late[] = {{0xc, 0}, {8, 1}, {6, 2}, {4, 4}, {2, 6}, {1, 8}, {0, 0xc}};

void damage_smoke(uint32_t health, const smoke_step *step, uint16_t x, uint16_t y, uint8_t layer, uint8_t speed)
{
    while (health < step->from) step++;
    unsigned n = step->n;
    if (!n) return;
    if (--n == 0) {
        if (rd32(G_FRAME) & 1) return;
        n = 1;
    }
    const puff_kind smoke = {0x2c, (uint16_t)n, layer, speed, 0, 0};
    puff(x, y, &smoke);
}

static uint32_t ratio(uint32_t a, uint32_t b)
{
    if (!b) rt_divide_error();
    return a / b;
}

/* ---- the shake of bosses 2 and 3 ----------------------------------------------------------- */

/* A free entry of a list of 50 (0x429b26, 0x429bc4, 0x42d48f, 0x42d529): (the
 * angle,) the strength, the curve (an arena offset) and its bytes a frame. */
static void shake(uint32_t count, uint32_t before, bool angled, uint32_t curve, uint32_t angle, uint32_t strength, uint32_t step)
{
    if (rd16(count) == 0x32) return;
    uint32_t e = before;
    do e += angled ? sizeof(shake_record) : sizeof(twist_record); while (rd16(e));
    curve += rd32(G_ARENA_BASE);
    if (angled) {
        SET(shake_record, e, active, 1);
        SET(shake_record, e, angle, angle);
        SET(shake_record, e, strength, strength);
        SET(shake_record, e, curve, curve);
        SET(shake_record, e, step, step);
    } else {
        SET(twist_record, e, active, 1);
        SET(twist_record, e, strength, strength);
        SET(twist_record, e, curve, curve);
        SET(twist_record, e, step, step);
    }
    wr16(count, (uint16_t)(rd16(count) + 1));
}
static void boss2_shake(uint32_t angle, uint32_t strength, uint32_t frames) { shake(B2_AT(shakes), BOSS2_SHAKES, true, 0x5fcf93, angle, strength, frames); }
void boss2_kick(uint32_t angle, uint32_t strength) { shake(B2_AT(shakes), BOSS2_SHAKES, true, 0x5fd437, angle, strength, 4); }
static void boss2_arm_shake(uint32_t strength, uint32_t frames) { shake(B2_AT(twists), BOSS2_TWISTS, false, 0x5fcf93, 0, strength, frames); }
static void boss3_shake(uint32_t angle, uint32_t strength, uint32_t frames) { shake(B3_AT(shakes), BOSS3_SHAKES, true, 0x573937, angle, strength, frames); }
void boss3_kick(uint32_t angle, uint32_t strength) { shake(B3_AT(shakes), BOSS3_SHAKES, true, 0x573ddb, angle, strength, 4); }
void boss3_arm_shake(uint32_t strength, uint32_t frames) { shake(B3_AT(twists), BOSS3_TWISTS, false, 0x573937, 0, strength, frames); }

/* The stagger counter at `at` ran out: it starts again. */
static bool staggers(uint32_t at)
{
    if ((int16_t)rd16(at) > 0) return false;
    wr16(at, 0x64);
    return true;
}

/* The hit flash: the timer at `at`, its table in the dword at `table_at` (0: none). */
static void flash(uint32_t at, uint32_t table_at, uint32_t table)
{
    if (rd32(at)) return;
    if (table_at) wr32(table_at, table);
    wr32(at, 0xc);
}

/* The middle of an explosion in layer 1: x in the level, y in pixels. */
static uint16_t centre_on(uint16_t x, uint16_t y)
{
    const uint16_t fy = (uint16_t)(y * 0x1e);
    burst_at(x, y);
    burst_at_fine(x, fy);
    burst_layer(1);
    return fy;
}

static const piece_kind k_shock = {0x10d, 0x3e, 1, 1, 1, 1, 0x10};

/* ---- the big enemies --------------------------------------------------------------------------- */

/* The part whose place is the word at `at`: its point on the trail. */
static uint32_t part_point(uint32_t e, uint32_t at) { return AT(big_enemy_record, e, trail) + rd16(GET(big_enemy_record, e, places) + at); }

void big_enemy_part(uint32_t e, uint32_t at)
{
    const uint32_t p = part_point(e, at);
    wr16(G_BIG_X, (uint16_t)(2 * GET(trail_point, p, x)));
    wr16(G_BIG_Y, (uint16_t)(2 * GET(trail_point, p, y)));
}

/* 0x43b7c3: a blast at the wreck's place. */
static void wreck_blast(void)
{
    static const piece_kind k = {0xae, 0x92, 1, 1, 1, 0, 8};
    piece(0x4ae2a0, 0, (uint16_t)(rd32(G_SHAPE_X) - 0x57), (uint16_t)(rd32(G_SHAPE_Y) * 0x3c - 0x111c), &k);
}

/* A piece of the wreck (50 records of 0x28 bytes, Core_FindFreeSlot at
 * 0x41cf17): it flies off at `speed`, `turn` from the part's own angle. */
static bool wreck_piece(uint32_t part, uint32_t x, uint32_t y, uint32_t picture, const uint16_t size[3],
                        uint16_t spin, uint32_t turn, uint32_t speed)
{
    if (rd16(TEXTURES_COUNT) == 0x32) return false;
    uint32_t s = TEXTURES;
    do s += sizeof(texture_record); while (GET(texture_record, s, used));
    const uint32_t arena = rd32(G_ARENA_BASE);
    const uint16_t angle = GET(trail_point, part, angle);
    SET(texture_record, s, used, 1);
    SET(texture_record, s, x, x);
    SET(texture_record, s, y, y);
    for (unsigned i = 0; i < 3; i++) wr16(AT(texture_record, s, half_w) + 2 * i, size[i]);
    SET(texture_record, s, angle, angle);
    SET(texture_record, s, turn, spin);
    SET(texture_record, s, wait, 1);
    SET(texture_record, s, scrolls, 0);
    SET(texture_record, s, texture, rd32(picture) + arena);
    SET(texture_record, s, factor, 0xff00);
    /* 0x41cf37: its speed along the angle (4 units to the half degree) */
    int32_t at = (int32_t)(angle + turn);
    if (at < 0) at += 0xb40;
    if (at >= 0xb40) at -= 0xb40;
    at = 0xca4 - at;
    if (at >= 0xb40) at -= 0xb40;
    const int32_t sine = (int32_t)((uint32_t)(int32_t)(int16_t)rd16(arena + 0x1f4f74u + (uint32_t)at) * speed);
    const int32_t cosine = (int32_t)((uint32_t)(int32_t)(int16_t)rd16(arena + 0x1f4f76u + (uint32_t)at) * speed);
    SET(texture_record, s, dx, (uint32_t)cosine);
    SET(texture_record, s, dy, 2u * (uint32_t)(((int64_t)sine * 0x6aaaaaab) >> 32));
    wr16(TEXTURES_COUNT, (uint16_t)(rd16(TEXTURES_COUNT) + 1));
    return true;
}

/* The wreck: two pieces from each of the ten parts, then a ring. */
static void big_enemy_wreck(uint32_t e)
{
    static const struct { uint8_t half_w, half_h; uint16_t size[3]; uint32_t pictures; } kinds[4] = {
        {0x15, 0x11, {0x2a, 0x23, 0x40}, 0x49795c}, {0xc, 0xa, {0x19, 0x15, 0x20}, 0x497974},
        {0x12, 0xf, {0x24, 0x1e, 0x40}, 0x49796c}, {0xf, 0xd, {0x1f, 0x1a, 0x40}, 0x497964},
    };
    static const struct { uint8_t kind; bool place, blast; uint8_t speed; int16_t spin[2], turn[2]; } parts[10] = {
        {0, true,  true,  0x0e, {-0x18, 0x20}, {-0x4ec, -0x384}}, {1, false, false, 0x0f, {-0x50, 0x50}, {-0x5a0, -0x2d0}},
        {1, true,  false, 0x10, {-0x38, 0x30}, {0x438, -0x168}},  {1, false, false, 0x11, {0x18, -8},    {0x438, -0x168}},
        {1, true,  true,  0x12, {0x30, 0x24},  {0x438, -0x168}},  {1, false, false, 0x13, {0x58, -0x50}, {0x438, -0x168}},
        {1, true,  false, 0x14, {-0x38, 0x40}, {0x438, -0x168}},  {2, true,  true,  0x15, {8, -8},       {-0x5a0, -0x2d0}},
        {3, true,  false, 0x15, {-0x28, 0x24}, {0x2d0, 0}},       {2, true,  false, 0x17, {-0x40, 0x38}, {0x438, -0x168}},
    };
    for (unsigned i = 0; i < 10; i++) {
        const uint32_t p = part_point(e, 2 * i);
        const uint32_t x = (uint32_t)(int32_t)(int16_t)GET(trail_point, p, x), y = (uint32_t)(int32_t)(int16_t)GET(trail_point, p, y);
        for (unsigned half = 0; half < 2; half++) {
            const unsigned k = parts[i].kind;
            if (!wreck_piece(p, (x - kinds[k].half_w) << 16, (y - kinds[k].half_h) << 16, kinds[k].pictures + 4 * half,
                             kinds[k].size, (uint16_t)parts[i].spin[half], (uint32_t)(int32_t)parts[i].turn[half], parts[i].speed))
                return;
            if (!half && parts[i].place) {
                wr32(G_SHAPE_X, x);
                wr32(G_SHAPE_Y, y);
            }
        }
        if (parts[i].blast) wreck_blast();
    }
    ring(RING_WIDE, 0x64, (uint16_t)rd32(G_SHAPE_X), (uint16_t)(rd32(G_SHAPE_Y) * 0x3c), 0, 0);
    wreck_blast();
}

void big_enemy_hit(uint32_t e, const blow *b)
{
    if (!GET(big_enemy_record, e, health)) return;
    /* the part flinches; every sixth hit on it they all do, from it outwards */
    const uint32_t p = e + rd32(G_BIG_PART);
    SET(part_flinch, p, hits, (uint16_t)(GET(part_flinch, p, hits) - 1));
    if (!GET(part_flinch, p, hits)) {
        SET(part_flinch, p, hits, 6);
        const int32_t i = (int32_t)(rd32(G_BIG_PART) - BIG_FLINCH(0)) / (int32_t)sizeof(part_flinch);
        const uint32_t delays = 0x497abau + (uint32_t)(2 * (9 - i));
        for (uint32_t k = 0; k < 10; k++) {
            const uint32_t r = AT(big_enemy_record, e, flinches[k]);
            SET(part_flinch, r, wait, rd16(delays + 2 * k));
            SET(part_flinch, r, states, 0x497aa8);
            SET(part_flinch, r, left, 6);
        }
    } else {
        SET(part_flinch, p, wait, 0);
        SET(part_flinch, p, states, 0x497ab0);
        SET(part_flinch, p, left, 8);
    }
    damage_smoke((uint16_t)ratio(GET(big_enemy_record, e, health) * 8u, GET(big_enemy_record, e, stage_health)), GET(big_enemy_record, e, flags) & 1 ? k_smoke_big : k_smoke_body,
                 (uint16_t)((int16_t)rd16(G_BIG_X) >> 1), (uint16_t)(rd16(G_BIG_Y) * 0x1e), 0, 1);
    if (rd32(G_FRAME) & 1) sound(rd32(G_FRAME) & 2 ? 0x447967 : 0x4479a4, 0x3b6);
    if (!used_up(e, (uint16_t)(b->damage * rd16(G_BIG_LEVEL)))) return;
    add_score(0x2710);
    cue_add(0x4bc70e, 0);
    sound(0x447608, (uint32_t)(int32_t)(int16_t)rd16(G_BIG_X));
    big_enemy_wreck(e);
    SET(big_enemy_record, e, health, 0);
    wr16(BIG_ENEMIES_COUNT, (uint16_t)(rd16(BIG_ENEMIES_COUNT) - 1));
}

/* ---- boss 2 ---------------------------------------------------------------------------------------- */

/* Core_WrapPosition (0x42be97): an angle in 16.16 degrees, into 0..360. */
static uint32_t wrap_degrees(uint32_t a)
{
    while ((int32_t)a < 0) a += 0x1680000u;
    while ((int32_t)a >= 0x1680000) a -= 0x1680000u;
    return a;
}

static void boss2_explodes(void)
{
    const uint16_t x = sar15(B2_AT(x)), fy = (uint16_t)((int32_t)(B2_GET(y) * 0x3cu) >> 16);
    burst_at_fine(x, fy);
    const uint32_t s = free_slot100();
    if (!s) return;
    SET(flash_record, s, frame, 0x4ae354);
    SET(flash_record, s, age, 0xfff8);
    SET(flash_record, s, x, (uint16_t)(x - 0xdb));
    SET(flash_record, s, y, (uint16_t)(fy - 0x1572));
    SET(flash_record, s, at_x, 0);
    SET(flash_record, s, at_y, 0);
    SET(flash_record, s, dx, 0);
    SET(flash_record, s, dy, 0);
    SET(flash_record, s, w, 0xdb);
    SET(flash_record, s, h, 0xb7);
    SET(flash_record, s, every, 1);
    SET(flash_record, s, mask, 0);
    SET(flash_record, s, layer, 1);
    SET(flash_record, s, blend, 8);
    wr16(FLASHES_COUNT, (uint16_t)(rd16(FLASHES_COUNT) + 1));
    if (debris(x, fy, 1, &k_debris_boss) && ring(RING_WIDE, 0x64, x, fy, 1, 0) && ring(RING_WIDE, 0x46, x, fy, 1, 6))
        cue_add(0x4bc203, 0);
}

/* 0x43cb50: the body's health. At its end it and the arms left drift off
 * (`falls` on). */
static void boss2_damage(uint16_t damage)
{
    if (!B2_GET(health) || !used_up(B2_AT(health), damage)) return;
    add_score(0xc350);
    B2_SET(falls, 1);
    B2_SET(depth, 0);
    B2_SET(fall_spin, ((rd16(G_SEED) & 0xfu) - 8u) << 13);
    B2_SET(x, B2_GET(x) + ((uint32_t)rd16(G_SCROLL_X) << 15));
    for (unsigned i = 0; i < 4; i++) B2_SET(arms_left[i], B2_GET(arms[i].limb.health));
    B2_SET(smoke.spread, 0x12c);
    B2_SET(smoke.level, 0x2bc);
    B2_SET(smoke.wait, 0);
    sound_stop(0x4c);
    sound_stop(0x47);
    boss2_explodes();
    for (unsigned i = 0; i < 4; i++) {
        B2_SET(wreck_arms[i].angle, B2_GET(arms[i].limb.upper_angle));
        B2_SET(wreck_arms[i].lower, wrap_degrees(B2_GET(arms[i].limb.lower_fixed) + B2_GET(arms[i].limb.lower_bend)));
    }
    B2_SET(health, 0);
    for (unsigned i = 0; i < 4; i++) B2_SET(arms[i].limb.health, 0);
    sound_sequence((uint32_t)((int32_t)B2_GET(x) >> 15), 0x3e8, 0x518944);
}

/* 0x43d1c5: an arm's; at its end it drifts off (`falls` on). */
static void boss2_arm_damage(uint32_t e, uint16_t damage)
{
    if (!GET(boss2_arm, e, limb.health) || !used_up(e, damage)) return;
    const uint32_t side = GET(boss2_arm, e, limb.side);              /* which way it points: 1, -1 */
    add_score(0x2710);
    wr32(AT(boss2_arm, e, falls), 1);                               /* (a dword: it runs into the depth) */
    SET(boss2_arm, e, depth, 0);
    SET(boss2_arm, e, x, GET(boss2_arm, e, limb.shoulder.x) + ((uint32_t)rd16(G_SCROLL_X) << 15));
    SET(boss2_arm, e, y, GET(boss2_arm, e, limb.shoulder.y));
    SET(boss2_arm, e, angle, GET(boss2_arm, e, limb.upper_angle));
    SET(boss2_arm, e, spin, ((rd16(G_SEED) & 7u) * side) << 14);
    SET(boss2_arm, e, lower, wrap_degrees(GET(boss2_arm, e, limb.lower_fixed) + GET(boss2_arm, e, limb.lower_bend)));
    SET(boss2_arm, e, lower_spin, 0);
    boss2_arm_shake(side * 0x258u, 8);
    if (!B2_GET(volley.on)) boss2_shake(side * 0x2d0000u + 0x5a0000u, 0x3e8, 4);
    SET(boss2_arm, e, limb.health, 0);
    sound(0x447a52, 0x3e8);
}

void boss2_hit(uint32_t e, const blow *b)
{
    (void)e;
    const uint16_t damage = (uint16_t)b->damage;
    if (staggers(B2_AT(stagger))) boss2_shake(b->angle, b->strength, b->frames);
    flash(B2_AT(flash), B2_AT(flash_states), B2_AT(hit_states));
    boss2_damage(damage);
    for (unsigned i = 0; i < 4; i++) boss2_arm_damage(B2_AT(arms[i]), damage >> 1);
    damage_smoke((uint16_t)ratio(B2_GET(health), B2_GET(stage_health)), k_smoke_body, rd16(B2_AT(x) + 2),
                 (uint16_t)((int32_t)(B2_GET(y) * 0x1eu) >> 15), 0, 1);
    sound(0x447a0b, 0x3e8);
}

void boss2_arm_hit(uint32_t e, const blow *b)
{
    const uint16_t damage = (uint16_t)b->damage;
    if (staggers(AT(limb_record, e, stagger))) boss2_arm_shake(b->strength, b->frames);
    flash(AT(limb_record, e, flash), AT(limb_record, e, flash_states), B2_AT(hit_states));
    boss2_arm_damage(e, damage);
    boss2_damage(damage / 3);
    damage_smoke((uint16_t)ratio(GET(limb_record, e, health) * 2u, GET(limb_record, e, stage_health)), k_smoke_body,
                 rd16(AT(limb_record, e, upper_mid.x) + 2), (uint16_t)((int32_t)(GET(limb_record, e, upper_mid.y) * 0x1eu) >> 15), 0, 1);
}

/* ---- boss 3 ---------------------------------------------------------------------------------------- */

static void boss3_damage(uint16_t damage)                           /* 0x43d638 */
{
    if (!B3_GET(health) || !used_up(B3_AT(health), damage)) return;
    add_score(0x186a0);
    cue_add(0x4bc26a, 0xa);
    const uint16_t x = (uint16_t)(sar15(B3_AT(x)) + rd16(G_SCROLL_X)), y = sar15(B3_AT(y)), fy = (uint16_t)(y * 0x1e);
    burst_at(x, y);
    burst_at_fine(x, fy);
    if (debris(x, fy, 1, &k_debris_wide)) {
        burst_layer(1);
        burst(BURST_BOSS3);
        (void)(ring(RING_CLOSE, 0x50, x, fy, 1, 8) && ring(RING_CLOSE, 0x3c, x, fy, 1, 0xe));
    }
    B3_SET(health, 0);
    next_script(1);
    sound_sequence((uint32_t)((int32_t)B3_GET(x) >> 15), 0x3e8, 0x518a10);
}

void boss3_hit(uint32_t e, const blow *b)
{
    (void)e;
    if (staggers(B3_AT(stagger))) boss3_shake(b->angle, b->strength, b->frames);
    flash(B3_AT(flash), B3_AT(flash_states), B3_AT(hit_states));
    boss3_damage((uint16_t)b->damage);
    damage_smoke((uint16_t)ratio(B3_GET(health), B3_GET(stage_health)), k_smoke_body, rd16(B3_AT(trunk_x) + 2),
                 (uint16_t)((int32_t)(B3_GET(trunk_y) * 0x1eu) >> 15), 0, 1);
    sound(0x447aa6, 0x3e8);
}

/* ---- boss 4 ---------------------------------------------------------------------------------------- */

static void boss4_explodes(void)
{
    static const struct { uint32_t at; burst_kind burst; } k[6] = {
        {B4_AT(segments[B4_TAIL].x), BURST_HEAD}, {B4_AT(segments[2].x), BURST_SEGMENT}, {B4_AT(segments[4].x), BURST_SEGMENT},
        {B4_AT(segments[6].x), BURST_SEGMENT}, {B4_AT(segments[B4_HEAD].x), BURST_SEGMENT}, {B4_AT(segments[7].x), BURST_TAIL},
    };
    uint16_t x = 0, fy = 0;
    for (unsigned i = 0; i < 6; i++) {
        x = (uint16_t)(rd32(k[i].at) + rd16(G_SCROLL_X));
        fy = centre_on(x, rd16(k[i].at + 4));
        burst(k[i].burst);
    }
    (void)(ring(RING_WIDE, 0x64, x, fy, 1, 0xa) && ring(RING_WIDE, 0x64, x, fy, 1, 0x12)
           && ring(RING_WIDE, 0x50, x, fy, 1, 0x1a) && debris(x, fy, 1, &k_debris_wide));
}

void boss4_hit(uint32_t e, const blow *b)
{
    if (!B4_GET(health)) return;
    /* the segment flinches; every fourth hit on it they all do, from it outwards */
    SET(boss4_segment, e, hits, (uint16_t)(GET(boss4_segment, e, hits) - 1));
    if (!GET(boss4_segment, e, hits)) {
        SET(boss4_segment, e, hits, 4);
        const uint32_t i = (e - B4_AT(segments)) / (uint32_t)sizeof(boss4_segment);
        const uint32_t delays = 0x49e22cu + 2u * (8u - i);
        for (uint32_t k = 0; k < 9; k++) {
            const uint32_t s = B4_AT(segments[k]);
            SET(boss4_segment, s, flash_wait, rd16(delays + 2 * k));
            SET(boss4_segment, s, flash_states, 0x49e1f4);
            SET(boss4_segment, s, flash, 0x14);
        }
    } else {
        SET(boss4_segment, e, flash_wait, 0);
        SET(boss4_segment, e, flash_states, 0x49e20c);
        SET(boss4_segment, e, flash, 0x1c);
    }
    damage_smoke((uint16_t)ratio(B4_GET(health), B4_GET(stage_health)), k_smoke_chain,
                 (uint16_t)((int16_t)rd16(AT(boss4_segment, e, x)) >> 1), (uint16_t)(GET(boss4_segment, e, y) * 0x1e), 0, 1);
    sound(0x447af7, 0x3e8);
    if (!used_up(B4_AT(health), (uint16_t)(b->damage * GET(boss4_segment, e, times)))) return;
    add_score(0x249f0);
    sound_sequence(0x140, 0x3e8, 0x518a10);
    cue_add(0x4bc915, 0);
    boss4_explodes();
    B4_SET(health, 0);
    B4_SET(stage_health, 0);
    next_script(1);
}

/* ---- boss 5 ---------------------------------------------------------------------------------------- */

void boss5_hit(uint32_t e, const blow *b)
{
    (void)e;
    if (!B5_GET(health)) return;
    flash(B5_AT(flash), 0, 0);
    damage_smoke((uint16_t)ratio(B5_GET(health), B5_GET(stage_health)), k_smoke_late,
                 (uint16_t)((int32_t)B5_GET(x) >> 1), (uint16_t)(B5_GET(y) * 0x1e), 0, 2);
    if (!used_up(B5_AT(health), (uint16_t)b->damage)) return;
    add_score(0x30d40);
    B5_SET(health, 0);
    B5_SET(stage_health, 0);
    if (B5_GET(hums)) {                                           /* its engine's sound */
        B5_SET(hums, 0);
        sound_stop(0x4c);
    }
    next_script(1);
    cue_add(0x4bc16a, 8);
    const uint16_t x = (uint16_t)(B5_GET(x) + rd16(G_SCROLL_X)), fy = centre_on(x, rd16(B5_AT(y)));
    burst(BURST_BOSS5);
    (void)(piece(0x4b0400, 0, (uint16_t)(x - 0x10d), (uint16_t)(fy - 0x744), &k_shock)
           && ring(RING_WIDE, 0x64, x, fy, 1, 0xa) && ring(RING_WIDE, 0x64, x, fy, 1, 0x12)
           && ring(RING_WIDE, 0x50, x, fy, 1, 0x1a) && debris(x, fy, 1, &k_debris_wide));
    sound_sequence(0x140, 0x3e8, 0x518a10);
}

/* ---- the last boss --------------------------------------------------------------------------------- */

/* 0x43e847: one of its parts goes, in layer 2 at (x, y in 1/30). */
static void final_explodes(uint16_t x, uint16_t fy, burst_kind kind)
{
    static const uint8_t waits[6] = {0, 3, 0xf, 0x19, 0x28, 0x3c};
    burst_at_fine(x, fy);
    burst_at(x, (uint16_t)((int16_t)fy / 30));
    burst_layer(2);
    burst(kind);
    unsigned i = 0;
    while (i < 6 && ring(RING_CLOSE, 0x64, x, fy, 2, waits[i])) i++;
    if (i == 6) debris(x, fy, 2, &k_debris_final);
    cue_add(0x4bada9, 0);
    sound_sequence(0x140, 0x3e8, 0x518a78);
}

/* The next section's script, and the screen's shake (0x4b1f8c..). */
static void final_goes_on(uint32_t section)
{
    next_script(section);
    wr16(0x4b1f8c, 0x14);
    wr16(0x4b1f8e, 4);
    wr16(0x4b1f90, 4);
    wr16(0x4b1f92, 1);
}

/* The outer part and the core: the part (a final_part), its hit flash and
 * where its middle is. */
typedef struct {
    uint32_t part, flash, flash_states;
    uint16_t dx, dy;
    uint32_t points, section;
} part_kind;

static void final_part_hit(const part_kind *f, const blow *b)
{
    if (rd16(0x4b1f94) || !GET(final_part, f->part, health)) return;
    flash(f->flash, f->flash_states, FB_AT(core.hit_states));
    const uint16_t x = (uint16_t)(GET(final_part, f->part, x) + f->dx), fy = (uint16_t)(GET(final_part, f->part, y) - f->dy);
    damage_smoke(ratio(GET(final_part, f->part, health), GET(final_part, f->part, stage_health)), k_smoke_late, x, fy, 2, 1);
    if (!used_up32(AT(final_part, f->part, health), b->damage)) return;
    add_score(f->points);
    SET(final_part, f->part, health, 0);
    SET(final_part, f->part, age, 0);
    final_goes_on(f->section);
    final_explodes(x, fy, BURST_FINAL);
}

void final_outer_hit(uint32_t e, const blow *b)
{
    static const part_kind k = {FB_AT(outer), FB_AT(outer.flash), FB_AT(outer.flash_states), 0xca, 0x12de, 0x186a0, 1};
    (void)e;
    final_part_hit(&k, b);
}

void final_core_hit(uint32_t e, const blow *b)
{
    static const part_kind k = {FB_AT(core), FB_AT(core.flash), FB_AT(core.flash_states), 0x92, 0xc8a, 0x7a120, 3};
    (void)e;
    final_part_hit(&k, b);
}

void final_dome_hit(uint32_t e, const blow *b)
{
    (void)e;
    if (rd16(0x4b1f94) || !FB_GET(dome.health)) return;
    flash(FB_AT(dome.gun.flash), FB_AT(dome.gun.flash_states), FB_AT(core.hit_states));
    if (!used_up32(FB_AT(dome.health), b->damage)) return;
    add_score(0x186a0);
    FB_SET(dome.health, 0);
    final_goes_on(2);
    final_explodes((uint16_t)(FB_GET(dome.gun.x) + 0x5e), (uint16_t)(FB_GET(dome.gun.y) - 0x852), BURST_FINAL_DOME);
}

void final_turret_die(uint32_t e)
{
    static const puff_kind smoke = {0x58, 0x3c, 2, 1, 1, 0xc0};
    add_score(0x4e20);
    SET(final_gun, e, health, 0);
    cue_add(0x4bc121, 0);
    const uint16_t x = (uint16_t)(GET(final_gun, e, x) + 0x28), fy = (uint16_t)(GET(final_gun, e, y) - 0x438);
    burst_at_fine(x, fy);
    burst_at(x, (uint16_t)((int16_t)fy / 30));
    burst_layer(2);
    burst(BURST_LARGE);
    (void)(ring(RING_CLOSE, 0x50, x, fy, 2, 2) && puff(x, fy, &smoke) && debris(x, fy, 2, &k_debris_medium));
    sound_panned(0x447588, pan_of(x), 0x3de);
}

void final_turret_hit(uint32_t e, const blow *b)
{
    if (!GET(final_gun, e, health)) return;
    flash(AT(final_gun, e, flash), AT(final_gun, e, flash_states), FB_AT(core.hit_states));
    if (used_up32(e, b->damage)) final_turret_die(e);
}
