/*
 * The boss of level 3 (stage C, docs/plan.md), in plain C: what it does every
 * frame, how it arrives, and its wreck. Its hits and death are in bosses.c,
 * its set-up in waves.c; what it shares with the boss of level 2 in limbs.c.
 *
 * A flying robot: a head, whose place is its position, a trunk and
 * a tail that swing behind it as it turns, an exhaust flame, and four limbs of
 * two parts each (boss3_state and limb_record in state.h): two short
 * ones at the head and two long ones at the trunk. It comes flying from far
 * away, then follows a path around a point, shakes when hit and turns to the
 * player, though never all the way round. In mode 0 of its phases it looks
 * straight ahead; in mode 4 it takes turns with fans of waves, aimed salvos,
 * hazards, kicks and single waves; between those its short limbs and its head
 * shoot at the player. Shot down, it lies far below and moves away with the
 * landscape.
 */
#include "core.h"
#include "deaths.h"
#include "limbs.h"
#include "render.h"

#define LIMBS BOSS3_LIMBS
static uint32_t limb(uint32_t i) { return B3_AT(limbs[i]); }

/* ---- health ------------------------------------------------------------------------------------- */

/* 0x42ce28: by the health left, its smoke, speed and fire delays; after 0x20d0
 * frames it hurries on its own. */
static void health(void)
{
    health_smoke(B3_AT(health), B3_AT(smoke), place_at(B3_AT(x), B3_AT(y)));
    const uint16_t stage = health_stage(B3_AT(health), B3_AT(stage.period), 7);
    B3_SET(stage.stage, stage);

    static const fire_delay k_delays[6] = {
        {B3_AT(limbs_level), B3_AT(limbs_wait.delay), {5, 5, 0xa, 0x14}, 0x19},
        {B3_AT(head_level), B3_AT(head_wait.delay), {0xc8, 0xc8, 0xc8, 0xc8}, 0xfa},
        {B3_AT(fans_wait.level), B3_AT(fans_wait.delay), {0, 0x64, 0x96, 0x96}, 0x190},
        {B3_AT(salvos_wait.level), B3_AT(salvos_wait.delay), {0, 0xc8, 0xc8, 0xc8}, 0x190},
        {B3_AT(mines_wait.level), B3_AT(mines_wait.delay), {0, 0xc8, 0xc8, 0xc8}, 0x190},
        {B3_AT(waves_wait.level), B3_AT(waves_wait.delay), {0xfa, 0xfa, 0xfa, 0xfa}, 0x190},
    };
    const uint32_t time = B3_GET(age);
    if (time < 0x20d0) {
        if (!B3_GET(kick) && !B3_GET(fans.on) && !B3_GET(salvos.on) && !B3_GET(mines.on)
            && B3_GET(speed.target) == B3_GET(speed.value) && stage < 8) {
            B3_SET(speed.target, stage >= 4 ? 0x50000 : stage >= 1 ? 0x60000 : 0x70000);
            B3_SET(speed.step, 0x200);
        }
        delays_at(k_delays, 6, stage);
        return;
    }
    if (time == 0x20d0) {
        B3_SET(speed.target, 0x60000);
        B3_SET(speed.step, 0x80);
    }
    if (time & 7) return;
    delays_shorten(k_delays, 6);
    const uint32_t n = (time - 0x20d0) / 0x1a4;
    if (n > 2) return;
    B3_SET(fans_shots.value, B3_GET(fans_shots.later_values[n]));    /* the fans' size and delay, */
    B3_SET(fans_shots.delay, B3_GET(fans_shots.later_delays[n]));
    B3_SET(salvos_shots.value, B3_GET(salvos_shots.later_values[n]));    /* the salvos' speed and delay, */
    B3_SET(salvos_shots.delay, B3_GET(salvos_shots.later_delays[n]));
    B3_SET(waves_shots.value, B3_GET(waves_shots.later_values[n]));    /* the waves' size and delay */
    B3_SET(waves_shots.delay, B3_GET(waves_shots.later_delays[n]));
}

/* ---- moving ------------------------------------------------------------------------------------- */

/* 0x42d1a0: the next phase, never during an attack. */
static void phase(void)
{
    add32_at(B3_AT(phase_left), 0u - phase_pace(B3_GET(stage.stage)));
    if ((int32_t)B3_GET(phase_left) <= 0 && !B3_GET(kick) && !B3_GET(waves.on) && !B3_GET(fans.on) && !B3_GET(salvos.on)
        && !B3_GET(mines.on)) {
        const uint32_t next = B3_GET(next_phase);
        B3_SET(phase_left, GET(boss_phase, next, frames));
        B3_SET(mode, GET(boss_phase, next, mode));
        B3_SET(next_phase, next + sizeof(boss_phase));
        B3_SET(phase_start, 0xb4);
        B3_SET(turn_step, 0x20000);
    }
    if (!B3_GET(phase_start)) return;
    add16_at(B3_AT(phase_start), -1);
    if (!B3_GET(phase_start) && !B3_GET(waves.on)) B3_SET(turn_step, 0x18000);
}

/* 0x42e1d1: it does not turn to where 0x73 to 0xf5 degrees are. */
static void turn(void)
{
    const uint32_t angle = turned(B3_GET(turn), B3_GET(turn_to), B3_GET(turn_step));
    if (angle <= 0x730000 || angle >= 0xf50000) B3_SET(turn, angle);
}

/* 0x42e61e: the limbs and then the trunk take the next of five paths. */
static void limbs_move(uint32_t paths, uint32_t step)
{
    for (uint32_t i = 0; i < LIMBS; i++) limb_move(B3_AT(limbs[i].limb.motion), rd32(paths + 4 * i), step);
    limb_move(B3_AT(trunk), rd32(paths + 4 * LIMBS), step);
}
static void limbs_rest(void) { limbs_move(B3_AT(rest_paths), 0x200); }      /* 0x42e60f */

/* 0x42e241, 0x42e495 */
static void limbs_follow(void)
{
    limb_reach(B3_AT(trunk));
    for (uint32_t i = 0; i < LIMBS; i++) limb_reach(B3_AT(limbs[i].limb.motion));
    limb_follow(B3_AT(trunk), B3_AT(trunk_bend), 0);
    for (uint32_t i = 0; i < LIMBS; i++)
        limb_follow(B3_AT(limbs[i].limb.motion), B3_AT(limbs[i].limb.upper_bend), B3_AT(limbs[i].limb.lower_bend));
}

static uint32_t facing(uint32_t angle) { return degrees(B3_GET(turned) + B3_GET(turn) + angle); }
/* Behind the head, after n/16 of its turn. */
static uint32_t trailing(uint32_t n)
{
    const uint32_t a = B3_GET(turn), t = (int32_t)a > 0xb40000 ? a - CIRCLE : a;
    return (uint32_t)((int32_t)(t * n + 8) >> 4) + 0x10e0000u;
}

/* Where its parts are, for its head at `head` (both 0x42e6d3 and 0x42c01c). */
static void places(place head, int32_t near)
{
    static const struct { bool on_trunk; uint32_t shoulder; radius r[5]; } k_limbs[LIMBS] = {
        {false, 0xbe0000, {{0x32, 0x3c}, {0x32, 0x3c}, {0x82, 0x9c}, {5, 6}, {-0x32, -0x3c}}},
        {false, 0xfff60000, {{0x32, 0x3c}, {0x32, 0x3c}, {0x82, 0x9c}, {5, 6}, {-0x32, -0x3c}}},
        {true, 0x1540000, {{0x73, 0x8a}, {0x37, 0x42}, {0x7d, 0x96}, {0x2d, 0x36}, {0x50, 0x60}}},
        {true, 0xc80000, {{0x73, 0x8a}, {0x37, 0x42}, {0x7d, 0x96}, {0x2d, 0x36}, {0x50, 0x60}}},
    };
    const uint32_t trunk = degrees(B3_GET(turned) + trailing(9) + B3_GET(trunk_bend)), tail = degrees(B3_GET(turned) + trailing(6));
    B3_SET(trunk_angle, trunk);
    put_place(B3_AT(trunk_x), B3_AT(trunk_y), from_far(head, trunk, (radius){0x1e, 0x24}, near));
    B3_SET(tail_angle, tail);
    put_place(B3_AT(tail_x), B3_AT(tail_y), from_far(head, tail, (radius){0x96, 0xb4}, near));
    for (uint32_t i = 0; i < LIMBS; i++) {
        const uint32_t at = k_limbs[i].shoulder + (k_limbs[i].on_trunk ? trunk + QUARTER : B3_GET(turn));
        limb_places(limb(i), head, degrees(B3_GET(turned) + at), k_limbs[i].r, near);
    }
}

/* 0x42e6d3: that, and its muzzle, its flame and the six points for the hit
 * tests. */
static void places_near(void)
{
    const place head = place_at(B3_AT(x), B3_AT(y));
    put_place(B3_AT(muzzle_x), B3_AT(muzzle_y), from_far(head, facing(0x10e0000), (radius){0x3c, 0x48}, NEAR));
    put_place(B3_AT(flame_x), B3_AT(flame_y), from_far(head, degrees(B3_GET(turned) + trailing(5)), (radius){0xfa, 0x12c}, NEAR));
    places(head, NEAR);
    for (uint32_t i = 0; i < 6; i++) {
        const place w = way(degrees(B3_GET(turned) + B3_GET(trunk_angle) + B3_GET(outline_shape[i].angle)), B3_GET(outline_shape[i].up),
                            B3_GET(outline_shape[i].across));
        B3_SET(outline[i].x, (uint16_t)((w.x + B3_GET(trunk_x)) >> 16));
        B3_SET(outline[i].y, (uint16_t)((B3_GET(trunk_y) - w.y) >> 16));
    }
}

/* ---- which attack --------------------------------------------------------------------------------- */

static bool attacks(uint32_t but)                                   /* one is on, but for this one */
{
    static const uint32_t all[4] = {B3_AT(fans.on), B3_AT(salvos.on), B3_AT(mines.on), B3_AT(waves.on)};
    for (unsigned i = 0; i < 4; i++)
        if (all[i] != but && rd16(all[i])) return true;
    return false;
}

/* 0x42de8f */
static void choose(void)
{
    /* Those it stops for: the stage below which it does them, their delay, their
     * frames (the stop, the shots' start, all), where they keep the speed. */
    static const struct { uint32_t attack; uint16_t below; uint32_t left; uint16_t stop, from, frames; uint32_t speed, paths; } k[3] = {
        {B3_AT(fans.on), 0xffff, B3_AT(fans_wait.left), 0x9e, 0x50, 0xbe, B3_AT(fans_speed), B3_AT(fan_paths)},
        {B3_AT(salvos.on), 0xd, B3_AT(salvos_wait.left), 0xcc, 0x6f, 0xec, B3_AT(salvos_speed), B3_AT(salvo_paths)},
        {B3_AT(mines.on), 0xa, B3_AT(mines_wait.left), 0x116, 0xc2, 0x136, B3_AT(mines_speed), B3_AT(mine_paths)},
    };
    B3_SET(to_player, degrees(angle_to_player(B3_AT(x), 0x42e1b4u) + 0x5a0000u));
    const uint32_t mode = B3_GET(mode);
    B3_SET(turn_to, mode ? B3_GET(to_player) : 0);
    if (mode != 4) return;
    for (unsigned i = 0; i < 3; i++) {
        const uint32_t a = k[i].attack;
        if (k[i].below != 0xffff && B3_GET(stage.stage) >= k[i].below) continue;
        if (B3_GET(phase_start) || B3_GET(kick) || attacks(a) || !due(k[i].left, k[i].left - 2)) continue;
        SET(halt_attack, a, on, 1);
        SET(halt_attack, a, stop, k[i].stop);
        SET(halt_attack, a, from, k[i].from);
        SET(halt_attack, a, left, k[i].frames);
        wr32(k[i].speed, B3_GET(speed.target));
        limbs_move(k[i].paths, 0x800);
    }
    if (!attacks(0) && due(B3_AT(kick_wait.left), B3_AT(kick_wait.delay))) {
        B3_SET(kick, 0x14a);    /* it throws itself at the player */
        boss3_kick(degrees(B3_GET(turn_to) - 0x5a0000u), (B2_GET(distance) << 9) / 0x4e20);
    }
    if (!attacks(B3_AT(waves.on)) && !B3_GET(kick) && due(B3_AT(waves_wait.left), B3_AT(waves_wait.delay))) {
        B3_SET(waves.on, 1);
        B3_SET(waves.left, 0x154);
        B3_SET(waves.from, 0x12c);
        B3_SET(turn_step, 0x30000);
    }
}

/* ---- the attacks ------------------------------------------------------------------------------------ */

/* One it stops for; `shots` from its start on, counted at `count`. True on the
 * frames it shoots. */
static bool halts(uint32_t a, uint32_t speed, uint32_t count, uint16_t shots, uint32_t left, uint32_t every)
{
    const attack_step step = attack(a, AT(halt_attack, a, left), AT(halt_attack, a, from));
    if (step == ENDS) {
        wr16(count, 0);
        B3_SET(speed.target, rd32(speed));
        B3_SET(speed.step, 0x600);
        limbs_rest();
        return false;
    }
    if (GET(halt_attack, a, on) && GET(halt_attack, a, left) == GET(halt_attack, a, stop)) {
        B3_SET(speed.target, 0);
        B3_SET(speed.step, 0u - (rd32(speed) >> 6));
        return false;
    }
    if (step == STARTS) {
        wr16(count, shots);
        wr16(left, 0);
    }
    return step == GOES_ON && rd16(count) && due(left, every);
}

static void wave(uint32_t angle, uint16_t size, uint16_t w18, uint16_t speed)
{
    wr16(0x46ff42u, size);
    wr16(0x46ff44u, speed);
    start_object28((uint32_t)((int32_t)B3_GET(muzzle_x) >> 2), (uint32_t)((int32_t)B3_GET(muzzle_y) >> 2), 0, w18, angle_index(facing(angle)));
}

/* 0x42d55f: five times five waves ahead. */
static void fans(void)
{
    if (!halts(B3_AT(fans.on), B3_AT(fans_speed), B3_AT(fans_count), 5, B3_AT(fans_left), B3_AT(fans_shots.delay))) return;
    for (uint32_t i = 0; i < 5; i++) wave(0xffc80000u + 0x1c0000u * i, rd16(B3_AT(fans_shots.value)), 0xc, 0x1000);
    cue_add(0x4bc85e, 0);
    sound(0x447ced, 0x3e8);
    add16_at(B3_AT(fans_count), -1);
}

/* 0x42d692: the long limbs at the player, both or none. */
static bool salvo(uint32_t hand, uint16_t angle)
{
    uint32_t dist;
    if (!sees(hand, hand + 4, 0x24000, 0x1c000, &dist)) return false;
    wr32(G_SHOT_SPEED, B3_GET(salvos_shots.value));
    wr16(G_SHOT_STEP, 0xbc0);
    wr16(G_SHOT_PAIRS, 1);
    wr16(G_SHOT_ANGLE, angle);
    wr32(G_SHOT_EFFECT, 0);
    spawn_bullets(dist, 0x2c);
    return true;
}
static void salvos(void)
{
    if (!halts(B3_AT(salvos.on), B3_AT(salvos_speed), B3_AT(salvos_count), 5, B3_AT(salvos_left), B3_AT(salvos_shots.delay))) return;
    if (salvo(B3_AT(limbs[2].limb.hand), 0) && salvo(B3_AT(limbs[3].limb.hand), 0x2f)) {
        cue_add(0x4bc89b, 0);
        sound(0x447c99, 0x3e8);
    }
    add16_at(B3_AT(salvos_count), -1);
}

/* 0x42d82d: hazards from the long limbs in turn. */
static void mines(void)
{
    static const hazard_kind k_hazard = {0x2c, 0xc, 0x140, 0xffff, 0x100, 0xc};
    if (!halts(B3_AT(mines.on), B3_AT(mines_speed), B3_AT(mines_count), 6, B3_AT(mines_left), B3_AT(mines_delay))) return;
    cue_add(0x4bc8d2, 0);
    sound(0x447cc3, 0x3e8);
    const bool second = B3_GET(mines_count) & 1;
    const uint32_t e = limb(second ? 3 : 2), hand = AT(limb_record, e, hand);
    hazard(&k_hazard, angle_index(degrees(B3_GET(turned) + GET(limb_record, e, upper_angle))), hand, hand + 4);
    const gun_flash k = {0x4b0564, hand + 2, hand + 6, -0x4f, -0x42, 0x9f, 0x85, 1};
    flash(&k);
    add16_at(B3_AT(mines_count), -1);
}

/* 0x42dae0: eight waves ahead, each after a flash. */
static void waves(void)
{
    static const gun_flash k_flash = {0x4b0564, B3_AT(muzzle_x) + 2, B3_AT(muzzle_y) + 2, -0x4f, -0x42, 0x9f, 0x85, 1};
    const uint32_t count = B3_AT(waves.count), left = B3_AT(wave_left), every = B3_AT(waves_shots.delay);
    switch (attack(B3_AT(waves.on), B3_AT(waves.left), B3_AT(waves.from))) {
    case ENDS:
        wr16(count, 0);
        B3_SET(turn_step, 0x18000);
        return;
    case WAITS:
        return;
    case STARTS:
        wr16(count, 8);
        wr16(left, rd16(every));
        return;
    case GOES_ON:
        break;
    }
    if (!rd16(count)) return;
    add16_at(left, -1);
    if (!rd16(left)) {
        wr16(left, rd16(every));
        wave(0, B3_GET(waves_shots.value), 0x10, 0x800);
        add16_at(count, -1);
    } else if (rd16(left) == B3_GET(wave_flash)) {
        flash(&k_flash);
        cue_add(0x4bc7a6, 0);
        sound(0x44779f, 0x3e8);
    }
}

/* 0x42dc3a: between the attacks, the short limbs together and the head. */
static void guns(void)
{
    static const gun k_limb = {B3_AT(range), 0x280000, 0, 0x28, 2, 0x500, 0},
                     k_head = {B3_AT(range), 0x280000, 2, 0x1c, 7, 0x600, B3_AT(head_wait.left)};
    if (attacks(0)) return;
    if (due(B3_AT(limbs_wait.left), B3_AT(limbs_wait.delay)))
        for (uint32_t i = 0; i < 2; i++)
            if (gun_fires(&k_limb, B3_AT(limbs[i].limb.hand.x), B3_AT(limbs[i].limb.hand.y), 0x24000, 0x1c000)) sound(0x447c6f, 0x370);
    if (gun_fires(&k_head, B3_AT(x), B3_AT(y), 0x2c000, 0x24000)) {
        cue_add(0x4bc76f, 0);
        sound(0x447c6f, 0x3e8);
    }
}

/* ---- drawing ------------------------------------------------------------------------------------------ */

/* Its parts in the order they are drawn: where they are and their angle; their
 * pictures by state (plain, blinking, hit: a table and what it is relative to)
 * and from far away, twice as large; their shapes (reach: from far away). */
typedef enum { TAIL, LONG_UPPER, TRUNK, SHORT, HEAD } part_kind;
#define LIMB_PART(i, part) B3_AT(limbs[i].limb.part##_mid.x), B3_AT(limbs[i].limb.part##_mid.y), B3_AT(limbs[i].limb.part##_angle)
static const struct { uint32_t x, y, angle; part_kind kind; uint32_t pictures, base, distant; } k_parts[11] = {
    {B3_AT(tail_x), B3_AT(tail_y), B3_AT(tail_angle), TAIL, B3_AT(tail_pictures), 0x52d90d, 0x550477},
    {LIMB_PART(3, upper), LONG_UPPER, B3_AT(long_upper_pictures), 0x51e30d, 0x53e0f7},
    {LIMB_PART(2, upper), LONG_UPPER, B3_AT(long_upper_pictures), 0x51e30d, 0x53e0f7},
    {B3_AT(trunk_x), B3_AT(trunk_y), B3_AT(trunk_angle), TRUNK, B3_AT(trunk_pictures), 0x524d0d, 0x545177},
    {LIMB_PART(3, lower), SHORT, B3_AT(lower4_pictures), 0x520a0d, 0x540c77},
    {LIMB_PART(2, lower), SHORT, B3_AT(lower3_pictures), 0x522b8d, 0x542ef7},
    {LIMB_PART(0, upper), SHORT, B3_AT(upper1_pictures), 0x517f4d, 0x537977},
    {LIMB_PART(1, upper), SHORT, B3_AT(upper2_pictures), 0x51c18d, 0x539bf7},
    {LIMB_PART(0, lower), SHORT, B3_AT(lower1_pictures), 0x51a0cd, 0x53be77},
    {LIMB_PART(1, lower), SHORT, B3_AT(lower2_pictures), 0x51a0cd, 0x53be77},
    {0, 0, 0, HEAD, B3_AT(head_pictures), 0x51618d, 0x535a77},
};

/* 0x42ecb8 */
static void draw(void)
{
    static const part_shape k_shapes[] = {
        [TAIL] = {0x248000, 0x1e8000, 0x49, 0x3d, 0x80, 0xce79a, 0xac88b},
        [LONG_UPPER] = {0x198000, 0x158000, 0x33, 0x2b, 0x40, 0x903ff, 0x799f5},
        [TRUNK] = {0x338000, 0x2b0000, 0x67, 0x56, 0x80, 0x12353f, 0xf33ea},
        [SHORT] = {0x158000, 0x120000, 0x2b, 0x24, 0x40, 0x799f5, 0x65d2d},
        [HEAD] = {0x138000, 0x108000, 0x27, 0x21, 0x40, 0x6e4f0, 0x5d569},
    };
    const uint32_t state = picture_state(B3_AT(flash_states), B3_AT(flash), B3_AT(stage.period));
    uint32_t frame = B3_GET(flame_frame) + 4;
    if (frame == 0x18) frame = 0;
    B3_SET(flame_frame, frame);
    sprite_remap(8, rd32(B3_AT(flame_pictures) + frame) + rd32(G_ARENA_BASE), (uint16_t)((B3_GET(flame_x) - 0x170000u) >> 16),
                 (uint16_t)((B3_GET(flame_y) - 0x108000u) >> 16), 0x2e, 0x21);
    for (unsigned i = 0; i < 11; i++) {
        const bool head = k_parts[i].kind == HEAD;
        draw_part(&k_shapes[k_parts[i].kind], rd32(k_parts[i].pictures + state) + k_parts[i].base,
                  head ? place_at(B3_AT(x), B3_AT(y)) : place_at(k_parts[i].x, k_parts[i].y),
                  head ? facing(0) : degrees(rd32(k_parts[i].angle) + QUARTER), 0);
    }
}

/* 0x42c012: far away, at its origin (x of the level). */
static void draw_far(void)
{
    static const part_shape k_shapes[] = {
        [TAIL] = {0x248000, 0x1e8000, 0x49, 0x3d, 0x100, 0x19cf34, 0x159116},
        [LONG_UPPER] = {0x198000, 0x158000, 0x33, 0x2b, 0x80, 0x1207fe, 0xf33ea},
        [TRUNK] = {0x338000, 0x2b0000, 0x67, 0x56, 0x100, 0x246a7e, 0x1e67d4},
        [SHORT] = {0x158000, 0x120000, 0x2b, 0x24, 0x80, 0xf33ea, 0xcba5a},
        [HEAD] = {0x138000, 0x108000, 0x27, 0x21, 0x80, 0xdc9e0, 0xbaad2},
    };
    const uint32_t depth = B3_GET(depth), scroll = (uint32_t)rd16(G_SCROLL_X) << 15;
    limbs_follow();
    places(place_at(B3_AT(origin_x), B3_AT(origin_y)), nearness(depth, 0x8000));
    wr32(0x46ff84u, scroll);
    for (unsigned i = 0; i < 11; i++) {
        const bool head = k_parts[i].kind == HEAD;
        place p = head ? place_at(B3_AT(origin_x), B3_AT(origin_y)) : place_at(k_parts[i].x, k_parts[i].y);
        p.x -= scroll;
        draw_part(&k_shapes[k_parts[i].kind], k_parts[i].distant, p, head ? facing(0) : degrees(rd32(k_parts[i].angle) + QUARTER), depth);
    }
}

/* 0x42bf92: it arrives. */
static void arrive(void)
{
    if (!B3_GET(B3_FAR_AWAY) || B3_GET(wreck_left)) return;
    if (!B3_GET(depth)) {                                             /* it is here */
        add32_at(B3_AT(origin_x), 0u - ((uint32_t)rd16(G_SCROLL_X) << 15));
        B3_SET(B3_FAR_AWAY, 0);
        limbs_move(B3_AT(rest_paths), 0x3e8);
        return;
    }
    const int32_t depth = (int32_t)B3_GET(depth) - 0x8c;
    B3_SET(depth, depth < 0 ? 0 : (uint32_t)depth);
    if (depth == 0x3a88) limbs_move(B3_AT(arrival_paths), 0x4b0);
    draw_far();
}

/* Boss3_Step (0x42bee4) */
HAND_FN(42bee4)
{
    const entry_regs saved = entry_regs_save();
    if (B3_GET(health)) arrive();
    if (B3_GET(health) && !B3_GET(B3_FAR_AWAY)) {
        add32_at(B3_AT(age), 1);
        health();
        phase();
        boss_path(B3_AT(on), B3_GET(scale.value), B3_AT(speed.value), B3_AT(origin_x), B3_AT(x));
        step_to(B3_AT(speed));
        step_to(B3_AT(scale));
        if (B3_GET(kick)) add16_at(B3_AT(kick), -1);
        shakes(B3_AT(shakes), BOSS3_SHAKES, B3_AT(x));
        B3_SET(turned, twists(B3_AT(twists), BOSS3_TWISTS, 0));
        choose();
        turn();
        limbs_follow();
        places_near();
        fans();
        salvos();
        mines();
        waves();
        guns();
        draw();
        if (B3_GET(flash)) add32_at(B3_AT(flash), 0u - 4);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* Boss3_Wreck (0x42bf36): far below, until its frames are over: the screen
 * shakes. */
HAND_FN(42bf36)
{
    const entry_regs saved = entry_regs_save();
    if (B3_GET(B3_FAR_AWAY) && B3_GET(wreck_left)) {
        add32_at(B3_AT(wreck_left), 0u - 1);
        if (B3_GET(wreck_left)) {
            add32_at(B3_AT(origin_y), landscape_step());
            draw_far();
        } else {
            static const uint16_t k_shake[4] = {0x3c, 2, 2, 1};
            for (uint32_t i = 0; i < 4; i++) wr16(0x4b1f8cu + 2 * i, k_shake[i]);
        }
    }
    entry_regs_restore(&saved);
    x86_ret();
}
