/*
 * The boss of level 2 (stage C, docs/plan.md), in plain C: what it does every
 * frame, and its wreck. Its hits and death are in bosses.c, its set-up in
 * waves.c.
 *
 * A round body with four arms of two limbs each. It follows a path, shakes when hit, turns to the player, and
 * goes through a list of phases (frames, mode): in mode 0 it spins up and
 * fires rings, in mode 4 it takes turns with volleys, kicks and waves, in
 * mode 8 it opens for hazards; between those its arms and its body shoot at
 * the player. Arms are lost one by one; a lost arm, and at the end the body
 * with what is left, fall away from the viewer and burn on the ground.
 *
 * Its state is boss2_state, an arm's boss2_arm (state.h).
 */
#include "core.h"
#include "deaths.h"
#include "effects.h"
#include "limbs.h"
#include "render.h"

static uint32_t arm_at(uint32_t i) { return B2_AT(arms[i]); }

/* ---- health and smoke ------------------------------------------------------------------------- */

/* 0x429420: by the health left, its smoke, speed and fire delays; after
 * 0x2904 frames it hurries on its own. */
static void health(void)
{
    health_smoke(B2_AT(health), B2_AT(smoke), place_at(B2_AT(x), B2_AT(y)));
    const uint16_t stage = health_stage(B2_AT(health), B2_AT(stage.period), 8);
    B2_SET(stage.stage, stage);
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) health_stage(arm_at(i), AT(limb_record, arm_at(i), blink_period), 8);

    static const fire_delay k_delays[6] = {
        {B2_AT(arms_level), B2_AT(arms_wait.delay), {0x14, 0xf, 0xf, 0xf}, 0x19},
        {B2_AT(arm3_level), B2_AT(arm3_wait.delay), {0x96, 0x96, 0x64, 0x64}, 0x122},
        {B2_AT(arm4_level), B2_AT(arm4_wait.delay), {0x96, 0x96, 0x64, 0x64}, 0x122},
        {B2_AT(body_level), B2_AT(body_wait.delay), {0x190, 0x190, 0x15e, 0x15e}, 0x113},
        {B2_AT(volley_wait.level), B2_AT(volley_wait.delay), {0, 0x113, 0xe1, 0x96}, 0x15e},
        {B2_AT(waves_wait.level), B2_AT(waves_wait.delay), {0x12c, 0x12c, 0xfa, 0xc8}, 0x15e},
    };
    const uint32_t time = B2_GET(age);
    if (time < 0x2904) {
        if (!B2_GET(kick) && !B2_GET(volley.on) && B2_GET(speed.target) == B2_GET(speed.value) && stage < 8) {
            B2_SET(speed.target, stage >= 4 ? 0x40000 : stage >= 1 ? 0x50000 : 0x60000);
            B2_SET(speed.step, 0x200);
        }
        delays_at(k_delays, 6, stage);
        return;
    }
    if (time == 0x2904) {
        B2_SET(speed.target, 0x60000);
        B2_SET(speed.step, 0x80);
    }
    if (time & 7) return;
    delays_shorten(k_delays, 6);
    const uint32_t n = (time - 0x2904) / 0x230;
    if (n > 2) return;
    B2_SET(volley_shots.value, B2_GET(volley_shots.later_values[n]));    /* the volleys' speed and delay, */
    B2_SET(volley_shots.delay, B2_GET(volley_shots.later_delays[n]));
    B2_SET(waves_shots.value, B2_GET(waves_shots.later_values[n]));    /* the waves' size and delay */
    B2_SET(waves_shots.delay, B2_GET(waves_shots.later_delays[n]));
}

/* ---- moving ------------------------------------------------------------------------------------- */

/* 0x42980b: the next phase, the sooner the more health it lost, but never
 * during an attack. */
static void phase(void)
{
    add32_at(B2_AT(phase_left), 0u - phase_pace(B2_GET(stage.stage)));
    if ((int32_t)B2_GET(phase_left) <= 0 && !B2_GET(kick) && !B2_GET(waves.on) && !B2_GET(volley.on) && !B2_GET(rings_on)
        && !B2_GET(mines.on)) {
        const uint32_t next = B2_GET(next_phase);
        B2_SET(phase_left, GET(boss_phase, next, frames));
        B2_SET(mode, GET(boss_phase, next, mode));
        if (!GET(boss_phase, next, mode)) B2_SET(rings_wait.left, 0x46);
        B2_SET(next_phase, next + sizeof(boss_phase));
        B2_SET(phase_start, 0xb4);
        B2_SET(turn_step, 0x10000);
        add32_at(B2_AT(phases_begun), 1);
        if (B2_GET(phases_begun) > 1) {
            sound(0x4478bf, 0x3e8);
            B2_SET(hums, ~B2_GET(hums));
        }
    }
    if (!B2_GET(phase_start)) return;
    add16_at(B2_AT(phase_start), -1);
    if (!B2_GET(phase_start) && !B2_GET(waves.on)) B2_SET(turn_step, 0x8000);
}

/* 0x4299b8: along its path, whose origin drifts by a list of (frames, dx, dy). */
static void follow_path(void)
{
    boss_path(B2_AT(on), 1024, B2_AT(speed.value), B2_AT(origin_x), B2_AT(x));
    add32_at(B2_AT(drift_left), (uint32_t)-1);
    if (!B2_GET(drift_left)) {
        const uint32_t next = B2_GET(next_drift);
        B2_SET(drift_left, GET(boss_drift, next, frames));
        B2_SET(drift_dx, GET(boss_drift, next, dx));
        B2_SET(drift_dy, GET(boss_drift, next, dy));
        B2_SET(next_drift, next + sizeof(boss_drift));
    }
    add32_at(B2_AT(origin_x), B2_GET(drift_dx));
    add32_at(B2_AT(origin_y), B2_GET(drift_dy));
}

/* 0x42ab8a: turns to `turn_to` the shorter way. */
static void turn(void)
{
    if (B2_GET(turn_to) == B2_GET(turn) && B2_GET(hums)) {
        sound_stop(0x4c);
        B2_SET(hums, ~B2_GET(hums));
    }
    B2_SET(turn, turned(B2_GET(turn), B2_GET(turn_to), B2_GET(turn_step)));
}

/* ---- the arms --------------------------------------------------------------------------------------- */

/* 0x42b030: each takes the next of four paths. */
static void arms_move(uint32_t paths, uint32_t step)
{
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) limb_move(B2_AT(arms[i].limb.motion), rd32(paths + 4 * i), step);
}
static void arms_rest(void) { arms_move(B2_AT(rest_paths), 0x200); }        /* 0x42b021 */

/* 0x42ad07, 0x42aee4 */
static void arms_follow(void)
{
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) limb_reach(B2_AT(arms[i].limb.motion));
    for (uint32_t i = 0; i < BOSS2_ARMS; i++)
        limb_follow(B2_AT(arms[i].limb.motion), B2_AT(arms[i].limb.upper_bend), B2_AT(arms[i].limb.lower_bend));
}

/* How the arms are made: where the shoulder is on the body (the first two do
 * not turn with it), and how far the limbs' middles and ends are. */
typedef struct { uint32_t shoulder; bool turns; radius r[5]; } arm_shape;
static const arm_shape k_arms[BOSS2_ARMS] = {
    {0x9b0000, false, {{0x55, 0x66}, {0x32, 0x3c}, {0x78, 0x90}, {0x3c, 0x48}, {0x64, 0x78}}},
    {0x190000, false, {{0x55, 0x66}, {0x32, 0x3c}, {0x78, 0x90}, {0x3c, 0x48}, {0x64, 0x78}}},
    {0x14a0000, true, {{0x64, 0x78}, {0x37, 0x42}, {0x82, 0x9c}, {0x46, 0x54}, {0x64, 0x78}}},
    {0xd20000, true, {{0x64, 0x78}, {0x37, 0x42}, {0x82, 0x9c}, {0x46, 0x54}, {0x64, 0x78}}},
};
static uint32_t shoulder_angle(const arm_shape *k) { return degrees(B2_GET(turned) + k->shoulder + (k->turns ? B2_GET(turn) : 0)); }
static uint32_t facing(uint32_t angle) { return degrees(degrees(B2_GET(turned)) + B2_GET(turn) + angle); }

/* 0x42b0c1: where everything is: the body's six points for the hit tests, its
 * guns, and the arms. */
static void places(void)
{
    const place body = place_at(B2_AT(x), B2_AT(y));
    for (uint32_t i = 0; i < 6; i++) {
        const place w = way(facing(B2_GET(outline_shape[i].angle)), B2_GET(outline_shape[i].up), B2_GET(outline_shape[i].across));
        B2_SET(outline[i].x, (uint16_t)((w.x + body.x) >> 16));
        B2_SET(outline[i].y, (uint16_t)((body.y - w.y) >> 16));
    }
    put_place(B2_AT(wave_x), B2_AT(wave_y), from_far(body, facing(0x10e0000), (radius){0x46, 0x54}, NEAR));
    put_place(B2_AT(mine1_x), B2_AT(mine1_y), from_far(body, facing(0x3c0000), (radius){0x5f, 0x72}, NEAR));
    put_place(B2_AT(mine2_x), B2_AT(mine2_y), from_far(body, facing(0x780000), (radius){0x5f, 0x72}, NEAR));
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) {
        limb_places(arm_at(i), body, shoulder_angle(&k_arms[i]), k_arms[i].r, NEAR);
    }
}

/* ---- which attack --------------------------------------------------------------------------------- */

/* 0x42aa58: the angle to the nearer player. */
static void aim(void)
{
    B2_SET(to_player, degrees(angle_to_player(B2_AT(x), 0x42aa94u) + rd32(B2_AT(aim_offsets) + B2_GET(mode))));
}

static void open_body(uint32_t frames)                              /* 0x42acee: its animation */
{
    B2_SET(frame_tick, 1);
    B2_SET(frames_left, 0xc);
    B2_SET(frames, frames);
}

/* 0x42a799 */
static void choose(void)
{
    aim();
    const uint16_t stage = B2_GET(stage.stage);
    const uint32_t mode = B2_GET(mode);
    B2_SET(turn_to, mode ? B2_GET(to_player) : 0);
    if (!mode) {                                                    /* it spins up, and the rings */
        if (stage >= 8 || B2_GET(kick) || B2_GET(waves.on) || B2_GET(volley.on) || !due(B2_AT(rings_wait.left), B2_AT(rings_wait.delay))) return;
        B2_SET(rings_on, 1);
        B2_SET(rings_silent, 0x40);
        B2_SET(rings_rest, 0x80);
        B2_SET(rings_from, 0xf0);
        B2_SET(rings_spin, 0x168);
        B2_SET(spin_speed, 0);
        B2_SET(spin_step, 0x1000);
        B2_SET(spin_most, 0x100000);
        arms_move(B2_AT(ring_paths), 0x300);
    } else if (mode == 4) {
        if (stage < 13 && !B2_GET(mines.on) && !B2_GET(phase_start) && !B2_GET(rings_on) && !B2_GET(kick) && !B2_GET(waves.on)
            && due(B2_AT(volley_wait.left), B2_AT(volley_wait.delay))) {
            B2_SET(volley.on, 1);
            B2_SET(volley.left, 0xbe);
            B2_SET(volley.stop, 0x9e);
            B2_SET(volley.from, 0x50);
            B2_SET(volley_speed, B2_GET(speed.target));
            arms_move(B2_AT(volley_paths), 0x800);
        }
        if (!B2_GET(mines.on) && !B2_GET(volley.on) && !B2_GET(rings_on) && !B2_GET(waves.on)
            && due(B2_AT(kick_wait.left), B2_AT(kick_wait.delay))) {
            B2_SET(kick, 0x14a);    /* it throws itself at the player */
            boss2_kick(degrees(B2_GET(turn_to) - 0x5a0000u), (B2_GET(distance) << 10) / 0x2648);
        }
        if (!B2_GET(mines.on) && !B2_GET(volley.on) && !B2_GET(rings_on) && !B2_GET(kick)
            && due(B2_AT(waves_wait.left), B2_AT(waves_wait.delay))) {
            B2_SET(waves.on, 1);
            B2_SET(waves.left, 0xc8);
            B2_SET(waves.from, 0xa0);
            B2_SET(turn_step, 0x20000);
        }
    } else if (mode == 8 && due(B2_AT(mines_wait.left), B2_AT(mines_wait.delay))) {
        B2_SET(mines.on, 1);
        B2_SET(mines.from, 0xc8);
        B2_SET(mines.left, 0xfa);
        open_body(B2_AT(open_frames));
        sound(0x447a7c, 0x3e8);
    }
}

/* ---- the attacks ------------------------------------------------------------------------------------ */

/* 0x429bfa: the spin, faster and slower again, with fans of six all round. */
static void rings(void)
{
    if (!B2_GET(rings_on)) return;
    if (B2_GET(rings_silent)) {
        add16_at(B2_AT(rings_silent), -1);
        if (!B2_GET(rings_silent)) sound(0x447be0, 0);
        return;
    }
    int32_t speed;
    if (B2_GET(rings_spin)) {
        add16_at(B2_AT(rings_spin), -1);
        speed = (int32_t)(B2_GET(spin_speed) + B2_GET(spin_step));
        if (speed > (int32_t)B2_GET(spin_most)) speed = (int32_t)B2_GET(spin_most);
    } else {
        if (B2_GET(rings_rest)) {
            add16_at(B2_AT(rings_rest), -1);
            if (!B2_GET(rings_rest)) arms_rest();
        }
        speed = (int32_t)(B2_GET(spin_speed) - B2_GET(spin_step));
        if (speed <= 0) {
            speed = 0;
            B2_SET(rings_on, 0);
            B2_SET(ring_count, 0);
        }
    }
    B2_SET(spin_speed, (uint32_t)speed);
    B2_SET(spin, degrees(B2_GET(spin) + (uint32_t)speed));

    const uint16_t left = B2_GET(rings_spin), starts = B2_GET(rings_from);
    if (left > starts) return;
    if (left == starts) {
        B2_SET(ring_count, 0x28);
        B2_SET(ring_left, B2_GET(ring_delay));
        B2_SET(ring_angle, 0);
        return;
    }
    uint32_t dist;
    if (!B2_GET(ring_count) || !due(B2_AT(ring_left), B2_AT(ring_delay)) || !sees(B2_AT(x), B2_AT(y), 0x68000, 0x58000, &dist)) return;
    wr32(G_SHOT_SPEED, rd16(G_SHOT_MAX));
    const uint16_t angle = wrap_angle((uint16_t)(B2_GET(ring_angle) - 0x18));
    B2_SET(ring_angle, angle);
    wr32(G_SHOT_EFFECT, 0);
    spawn_fan(angle, 0x78, 6, 0x20);
    cue_add(0x4bc820, 0);
    add16_at(B2_AT(ring_count), -1);
}

/* 0x429d94: it stops, and five salvos go where the player was. */
static void volleys(void)
{
    uint32_t dist;
    const attack_step step = attack(B2_AT(volley.on), B2_AT(volley.left), B2_AT(volley.from));
    if (B2_GET(volley.on) && B2_GET(volley.left) == B2_GET(volley.stop)) {
        B2_SET(speed.target, 0);
        B2_SET(speed.step, 0u - (B2_GET(volley_speed) >> 6));
        return;
    }
    switch (step) {
    case ENDS:
        B2_SET(volley_count, 0);
        B2_SET(speed.target, B2_GET(volley_speed));
        B2_SET(speed.step, 0x600);
        arms_rest();
        return;
    case WAITS:
        return;
    case STARTS:
        B2_SET(volley_count, 5);
        B2_SET(volley_left, 0);
        if (!sees(B2_AT(x), B2_AT(y), 0x2c000, 0x24000, &dist)) {
            B2_SET(volley_dist, 0);
            return;
        }
        B2_SET(volley_x, rd32(G_AIM_X));
        B2_SET(volley_y, rd32(G_AIM_Y));
        B2_SET(volley_from, rd32(G_SHOT_FROM));
        B2_SET(volley_dist, dist);
        wr16(G_SHOT_ANGLE, 0xff74);
        B2_SET(volley_angle, wrap_angle((uint16_t)(lookup_signed(dist) + 0xff74u)));
        return;
    case GOES_ON:
        break;
    }
    if (!B2_GET(volley_count) || !due(B2_AT(volley_left), B2_AT(volley_shots.delay))) return;
    if (B2_GET(volley_dist)) {
        wr32(G_SHOT_SPEED, B2_GET(volley_shots.value));
        wr32(G_SHOT_FROM, B2_GET(volley_from));
        wr32(G_SHOT_EFFECT, 0);
        if (B2_GET(volley_count) & 1) {
            wr32(G_AIM_X, B2_GET(volley_x));
            wr32(G_AIM_Y, B2_GET(volley_y));
            wr16(G_SHOT_STEP, 0x500);
            wr16(G_SHOT_PAIRS, 4);
            wr16(G_SHOT_ANGLE, 0);
            spawn_bullets(B2_GET(volley_dist), 0);
        } else {
            spawn_fan(B2_GET(volley_angle), 0x28, 8, 0);
        }
        cue_add(0x4bc83f, 0);
        sound(0x447c6f, 0x3e8);
    }
    add16_at(B2_AT(volley_count), -1);
}

/* 0x429f7c: open, a pair of hazards (0x41bc3e) at a time from its sides. */
static void mines(void)
{
    static const struct { uint32_t angle, x, y; } k_sides[2] = {
        {0x3c0000, B2_AT(mine1_x), B2_AT(mine1_y)}, {0x780000, B2_AT(mine2_x), B2_AT(mine2_y)},
    };
    static const gun_flash k_flash[2] = {
        {0x4b0510, B2_AT(mine1_x) + 2, B2_AT(mine1_y) + 2, -0x63, -0x53, 0xc7, 0xa6, 2},
        {0x4b0510, B2_AT(mine2_x) + 2, B2_AT(mine2_y) + 2, -0x63, -0x53, 0xc7, 0xa6, 2},
    };
    switch (attack(B2_AT(mines.on), B2_AT(mines.left), B2_AT(mines.from))) {
    case ENDS:
        B2_SET(mines.count, 0);
        open_body(B2_AT(shut_frames));    /* (it shuts) */
        return;
    case WAITS:
        return;
    case STARTS:
        B2_SET(mines.count, 5);
        B2_SET(mine_left, B2_GET(mine_delay));
        return;
    case GOES_ON:
        break;
    }
    if (!B2_GET(mines.count)) return;
    add16_at(B2_AT(mine_left), -1);
    if (B2_GET(mine_left)) return;
    sound(0x447913, 0x3e8);
    B2_SET(mine_left, B2_GET(mine_delay));
    const uint16_t speed = (uint16_t)((rd16(G_SHOT_MIN) + 1) << 5);
    const hazard_kind k = {0x18, 0xc, speed, 1, (uint16_t)(speed + 0x60), 4};
    for (int i = 0; i < 2; i++) {
        hazard(&k, angle_index(facing(k_sides[i].angle)), k_sides[i].x, k_sides[i].y);
    }
    cue_add(0x4bc7e9, 0);
    if (flash(&k_flash[0])) flash(&k_flash[1]);
}

/* 0x42a1ff: four waves ahead, each after a flash. */
static void waves(void)
{
    static const gun_flash k_flash = {0x4b0564, B2_AT(wave_x) + 2, B2_AT(wave_y) + 2, -0x4f, -0x42, 0x9f, 0x85, 1};
    const uint32_t left = B2_AT(wave_left), every = B2_AT(waves_shots.delay);
    switch (attack(B2_AT(waves.on), B2_AT(waves.left), B2_AT(waves.from))) {
    case ENDS:
        B2_SET(waves.count, 0);
        B2_SET(turn_step, 0x8000);
        return;
    case WAITS:
        return;
    case STARTS:
        B2_SET(waves.count, 4);
        wr16(left, rd16(every));
        return;
    case GOES_ON:
        break;
    }
    if (!B2_GET(waves.count)) return;
    add16_at(left, -1);
    if (!rd16(left)) {
        wr16(left, rd16(every));
        wr16(0x46ff42u, B2_GET(waves_shots.value));
        wr16(0x46ff44u, 0x800);
        start_object28((uint32_t)((int32_t)B2_GET(wave_x) >> 2), (uint32_t)((int32_t)B2_GET(wave_y) >> 2), 0, 0, angle_index(facing(0)));
        sound(0x4477f3, 0x3ac);
        add16_at(B2_AT(waves.count), -1);
    } else if (rd16(left) == B2_GET(wave_flash)) {
        flash(&k_flash);
        cue_add(0x4bc7a6, 0);
    }
}

/* 0x42a359: between the attacks: the first two arms together, the others and
 * the body each in their own time. */
static void guns(void)
{
    static const gun k_arm = {B2_AT(range), 0x400000, 1, 0x18, 1, 0x8c0, 0},
                     k_arm2 = {B2_AT(range), 0x440000, 1, 0x18, 1, 0x8c0, B2_AT(arm3_wait.left)},
                     k_arm3 = {B2_AT(range), 0x440000, 1, 0x18, 1, 0x8c0, B2_AT(arm4_wait.left)},
                     k_body = {B2_AT(range), 0x280000, 2, 0x1c, 6, 0x6ec, B2_AT(body_wait.left)};
    static const gun *const k_guns[BOSS2_ARMS] = {&k_arm, &k_arm, &k_arm2, &k_arm3};
    if (B2_GET(rings_on) | B2_GET(volley.on) | B2_GET(mines.on) | B2_GET(waves.on)) return;
    for (uint32_t i = due(B2_AT(arms_wait.left), B2_AT(arms_wait.delay)) ? 0 : 2; i < BOSS2_ARMS; i++) {
        const uint32_t e = arm_at(i);
        if (GET(limb_record, e, health)
            && gun_fires(k_guns[i], AT(limb_record, e, hand.x), AT(limb_record, e, hand.y), 0x24000, 0x1c000) && i)
            sound(0x44777b, 0);
    }
    if (gun_fires(&k_body, B2_AT(x), B2_AT(y), 0x2c000, 0x24000)) {
        cue_add(0x4bc76f, 0);
        sound(0x447c6f, 0x3c0);
    }
}

/* ---- drawing ------------------------------------------------------------------------------------------ */

/* 0x42b601: the arms, then the body. */
static void draw(void)
{
    static const part_shape k_short = {0x168000, 0x130000, 0x2d, 0x26, 0x40, 0x84000, 0x6e000},
                            k_long = {0x188000, 0x148000, 0x31, 0x29, 0x40, 0x8a97d, 0x73f73},
                            k_body = {0x3c0000, 0x320000, 0x78, 0x64, 0x100, 0x150000, 0x120000};
    /* The pictures' offsets: lower limb, elbow, upper limb, its stump. */
    static const struct { uint32_t lower, elbow, upper, stump; const part_shape *shape; } k_pictures[BOSS2_ARMS] = {
        {B2_AT(lower_pictures), B2_AT(elbow_pictures), B2_AT(upper_pictures), B2_AT(stump_pictures), &k_short},
        {B2_AT(lower_pictures[54]), B2_AT(elbow_pictures[3]), B2_AT(upper_pictures[3]), B2_AT(stump_pictures[2]), &k_short},
        {B2_AT(lower_pictures[54]), B2_AT(elbow_pictures[3]), B2_AT(upper_pictures[6]), B2_AT(stump_pictures[4]), &k_long},
        {B2_AT(lower_pictures), B2_AT(elbow_pictures), B2_AT(upper_pictures[9]), B2_AT(stump_pictures[6]), &k_long},
    };
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) {
        const uint32_t e = arm_at(i), state = picture_state(AT(limb_record, e, flash_states), AT(limb_record, e, flash),
                                                           AT(limb_record, e, blink_period));
        uint32_t upper = rd32(k_pictures[i].stump + state) + 0x5b83d5u;
        if (GET(limb_record, e, health)) {
            draw_part(&k_long, rd32(k_pictures[i].lower + state + GET(limb_record, e, gun_frame)) + 0x5c007fu,
                      place_at(AT(limb_record, e, lower_mid.x), AT(limb_record, e, lower_mid.y)),
                      degrees(GET(limb_record, e, lower_angle) + QUARTER), 0);
            const uint32_t elbow = rd32(k_pictures[i].elbow + state) + 0x5bf5d5u + rd32(G_ARENA_BASE);
            sprite_draw(elbow, (uint16_t)((GET(limb_record, e, elbow.x) - 0xb0000u) >> 16),
                        (uint16_t)((GET(limb_record, e, elbow.y) - 0x90000u) >> 16), 0x17, 0x13);
            upper = rd32(k_pictures[i].upper + state) + 0x5ad8d5u;
        }
        draw_part(k_pictures[i].shape, upper, place_at(AT(limb_record, e, upper_mid.x), AT(limb_record, e, upper_mid.y)),
                  degrees(GET(limb_record, e, upper_angle) + QUARTER), 0);
    }
    const uint32_t state = picture_state(B2_AT(flash_states), B2_AT(flash), B2_AT(stage.period));
    draw_part(&k_body, rd32(B2_AT(body_pictures) + state + B2_GET(frame)) + 0x5516d5u, place_at(B2_AT(x), B2_AT(y)), facing(0), 0);
}

/* 0x42abf9, 0x42ac52: the guns' and the body's animations, the hit flashes. */
static void animate(void)
{
    if (!(rd32(G_GAME_TIME) & 3))
        for (uint32_t i = 0; i < BOSS2_ARMS; i++) {
            const uint32_t frame = B2_AT(arms[i].limb.gun_frame);
            add32_at(frame, 0u - 0xc);
            if ((int32_t)rd32(frame) < 0) wr32(frame, 0xcc);
        }
    const uint16_t tick = B2_GET(frame_tick);
    if (tick) {
        B2_SET(frame_tick, (uint16_t)(tick + 1));
        if (!(tick & 3)) {
            B2_SET(frame, rd32(B2_GET(frames_left) + B2_GET(frames)));
            add32_at(B2_AT(frames_left), 0u - 4);
            if ((int32_t)B2_GET(frames_left) < 0) B2_SET(frame_tick, 0);
        }
    }
    if (B2_GET(flash)) add32_at(B2_AT(flash), 0u - 4);
    for (uint32_t i = 0; i < BOSS2_ARMS; i++)
        if (B2_GET(arms[i].limb.flash)) add32_at(B2_AT(arms[i].limb.flash), 0u - 4);
}

/* Boss2_Step (0x4274f3) */
HAND_FN(4274f3)
{
    const entry_regs saved = entry_regs_save();
    if (B2_GET(health)) {
        add32_at(B2_AT(age), 1);
        health();
        phase();
        follow_path();
        step_to(B2_AT(speed));
        if (B2_GET(kick)) add16_at(B2_AT(kick), -1);
        shakes(B2_AT(shakes), BOSS2_SHAKES, B2_AT(x));
        B2_SET(turned, twists(B2_AT(twists), BOSS2_TWISTS, B2_GET(spin)));
        choose();
        turn();
        arms_follow();
        places();
        rings();
        volleys();
        mines();
        waves();
        guns();
        draw();
        animate();
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- the wreck ------------------------------------------------------------------------------------------- */

#define GROUND 0x4000u

/* The limbs of a falling arm from the shoulder: their places at `to`, the
 * lower one's angle at `sum`. (`to`: a falling_limb) */
static void arm_places(const arm_shape *k, place shoulder, uint32_t angle, uint32_t lower, uint32_t sum, uint32_t to, int32_t near)
{
    const place elbow = from_far(shoulder, angle, k->r[2], near);
    put(AT(falling_limb, to, upper_mid), from_far(shoulder, angle, k->r[1], near));
    put(AT(falling_limb, to, elbow), elbow);
    const uint32_t a = degrees(angle + rd32(lower));
    wr32(sum, a);
    put(AT(falling_limb, to, lower_mid), from_far(elbow, a, k->r[3], near));
}

/* A falling arm's pictures: what is left of one lost before is its stump. */
static void draw_arm(uint32_t i, uint32_t to, uint32_t angle, uint32_t lower, uint32_t depth, bool whole, uint32_t upper)
{
    static const part_shape k_short = {0x168000, 0x130000, 0x2d, 0x26, 0x80, 0xc2000, 0xa1aab},
                            k_long = {0x188000, 0x148000, 0x31, 0x29, 0x80, 0xd0000, 0xad556},
                            k_elbow = {0xc0000, 0xa0000, 0x19, 0x15, 0x40, 0x68000, 0x56aab};
    const bool left = i == 0 || i == 3;
    if (whole) {
        draw_part(&k_long, left ? 0x60f8cb : 0x61184b, place_at(AT(falling_limb, to, lower_mid.x), AT(falling_limb, to, lower_mid.y)),
                  degrees(lower + QUARTER), depth);
        draw_part(&k_elbow, left ? 0x61f44b : 0x61fc4b, place_at(AT(falling_limb, to, elbow.x), AT(falling_limb, to, elbow.y)),
                  0, depth);
    }
    draw_part(i < 2 ? &k_short : &k_long, upper, place_at(AT(falling_limb, to, upper_mid.x), AT(falling_limb, to, upper_mid.y)),
              degrees(angle + QUARTER), depth);
}

/* Down by `step`; true on the frame it reaches the ground. */
static bool falls(uint32_t depth, uint32_t step)
{
    add32_at(depth, step);
    if (rd32(depth) < GROUND) return false;
    wr32(depth, GROUND);
    return true;
}
/* On the ground it moves with the landscape; true when it is off the screen. */
static bool scrolls_off(uint32_t y, int32_t end)
{
    add32_at(y, landscape_step());
    return (int32_t)rd32(y) >= end;
}

/* An arm that was shot off. */
static void arm_wreck(uint32_t i)
{
    static const uint32_t k_upper[BOSS2_ARMS] = {0x61adcb, 0x61cb4b, 0x60d94b, 0x60b9cb};
    const uint32_t e = arm_at(i), depth = AT(boss2_arm, e, depth);
    if (!GET(boss2_arm, e, falls)) return;
    const uint32_t scroll = (uint32_t)rd16(G_SCROLL_X) << 15;
    if (rd32(depth) != GROUND) {
        if (falls(depth, 0xc0))
            explosion((uint16_t)((int32_t)(GET(boss2_arm, e, places.elbow.x) + scroll) >> 15),
                      (uint16_t)((GET(boss2_arm, e, places.elbow.y) * 0x3c) >> 16));
        SET(boss2_arm, e, angle, degrees(GET(boss2_arm, e, angle) + GET(boss2_arm, e, spin)));
        SET(boss2_arm, e, lower, degrees(GET(boss2_arm, e, lower) + GET(boss2_arm, e, lower_spin)));
    } else if (scrolls_off(AT(boss2_arm, e, y), 0x1040000)) {
        SET(boss2_arm, e, falls, 0);
    }
    const place shoulder = {GET(boss2_arm, e, x) - scroll, GET(boss2_arm, e, y)};
    arm_places(&k_arms[i], shoulder, GET(boss2_arm, e, angle), AT(boss2_arm, e, lower), AT(boss2_arm, e, lower_angle),
               AT(boss2_arm, e, places), nearness(rd32(depth), 0x5555));
    draw_arm(i, AT(boss2_arm, e, places), GET(boss2_arm, e, angle), GET(boss2_arm, e, lower_angle), rd32(depth), true,
             k_upper[i]);
}

static void crash(void)
{
    const uint16_t x = (uint16_t)((int32_t)B2_GET(x) >> 15), y = (uint16_t)((int32_t)B2_GET(y) >> 15);
    const uint16_t fy = (uint16_t)(y * 0x1e);
    static const piece_kind k_shock = {0x10d, 0x3e, 1, 1, 1, 2, 0x10};
    burst_at(x, y);
    burst_at_fine(x, fy);
    if (!debris(x, fy, 2, &k_debris_wide) || !piece(0x4b0400, 0, (uint16_t)(x - 0x10d), (uint16_t)(fy - 0x744), &k_shock)) return;
    burst_layer(2);
    burst(BURST_BOSS2);
    if (!ring(RING_CLOSE, 0x50, x, fy, 2, 8) || !ring(RING_CLOSE, 0x3c, x, fy, 2, 0xe)) return;
    cue_add(0x4bc26a, 0xa);
    sound_sequence((uint32_t)((int32_t)B2_GET(x) >> 15), 0x3e8, 0x5189c8);
}

/* The body with the arms it had left, and the stumps of the others. */
static void body_wreck(void)
{
    static const struct { uint32_t whole, stump; } k_upper[BOSS2_ARMS] = {
        {0x6137cb, 0x6172cb}, {0x61554b, 0x61904b}, {0x605b4b, 0x609a4b}, {0x603bcb, 0x607acb},
    };
    static const part_shape k_body = {0x3c0000, 0x320000, 0x78, 0x64, 0x100, 0x200000, 0x1aaaab};
    if (!B2_GET(falls)) return;
    if (B2_GET(depth) != GROUND) {
        if (falls(B2_AT(depth), 0x80)) crash();
        const uint32_t spin = B2_GET(fall_spin);
        B2_SET(turned, degrees(B2_GET(turned) + spin));
        for (uint32_t i = 0; i < BOSS2_ARMS; i++) B2_SET(wreck_arms[i].angle, degrees(B2_GET(wreck_arms[i].angle) + spin));
    } else if (scrolls_off(B2_AT(y), 0x1180000)) {
        B2_SET(falls, 0);
        next_script(1);
    }
    if (B2_GET(smoke.level)) {
        if (B2_GET(smoke.level) > 0xc8) add32_at(B2_AT(smoke.level), (uint32_t)-1);
        if (B2_GET(smoke.spread) > 0xc8) add32_at(B2_AT(smoke.spread), (uint32_t)-1);
        boss_smoke(B2_AT(smoke), place_at(B2_AT(x), B2_AT(y)));
    }

    const uint32_t depth = B2_GET(depth);
    const int32_t near = nearness(depth, 0x5555);
    const place body = {B2_GET(x) - ((uint32_t)rd16(G_SCROLL_X) << 15), B2_GET(y)};
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) {
        const place shoulder = from_far(body, shoulder_angle(&k_arms[i]), k_arms[i].r[0], near);
        put(B2_AT(wreck_arms[i].shoulder), shoulder);
        arm_places(&k_arms[i], shoulder, B2_GET(wreck_arms[i].angle), B2_AT(wreck_arms[i].lower), B2_AT(wreck_arms[i].lower_angle),
                   B2_AT(wreck_arms[i].places), near);
    }
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) {
        const bool whole = B2_GET(arms_left[i]) != 0;
        draw_arm(i, B2_AT(wreck_arms[i].places), B2_GET(wreck_arms[i].angle), B2_GET(wreck_arms[i].lower_angle), depth, whole,
                 whole ? k_upper[i].whole : k_upper[i].stump);
    }
    draw_part(&k_body, 0x62074b, body, facing(0), depth);
}

/* Boss2_Wreck (0x42753e): before everything else is drawn. */
HAND_FN(42753e)
{
    const entry_regs saved = entry_regs_save();
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) arm_wreck(i);
    body_wreck();
    entry_regs_restore(&saved);
    x86_ret();
}
