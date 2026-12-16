/*
 * The boss of level 2 (stage C, docs/plan.md), in plain C: what it does every
 * frame, and its wreck. Its hits and death are in bosses.c, its set-up in
 * waves.c.
 *
 * A round body (0x497ae0) with four arms of two limbs each (0x497d58, 0xb0
 * bytes apart). It follows a path, shakes when hit, turns to the player, and
 * goes through a list of phases (frames, mode): in mode 0 it spins up and
 * fires rings, in mode 4 it takes turns with volleys, kicks and waves, in
 * mode 8 it opens for hazards; between those its arms and its body shoot at
 * the player. Arms are lost one by one; a lost arm, and at the end the body
 * with what is left, fall away from the viewer and burn on the ground.
 *
 * An arm's record (game.h has the fields other files use):
 *   +0  word  health, +2 a damage stage's worth
 *   +4  dword the hit flash's list, +8 what is left of it
 *   +c  its places, (x, y) dwords: the shoulder, the upper limb's middle,
 *             the elbow (+1c), the lower limb's middle, the gun (+2c)
 *   +3a word  the damage blink's period, +3c frames on
 *   +3e dword the upper limb's angle from the shoulder's: this and what the
 *             path adds (+42), +46 their sum; +4a, +4e, +52 the lower limb's
 *   +56 dword its gun's animation frame, +5a its path and reach
 *   +76 word  it is falling: +78 dword how far (0x4000: the ground), +7c x,
 *             +80 y, +84 its angle, +88 turning by, +8c, +90 the lower limb's,
 *             +94 their sum, +98 places as at +14
 */
#include "core.h"
#include "deaths.h"
#include "effects.h"
#include "limbs.h"
#include "render.h"

#define G_FRAME      0x46ffa0u   /* dword: the frames' counter */
#define G_LEFT       0x46ffa4u   /* word */
#define G_SEED       0x46ffa6u   /* word: the random seed */
#define G_ADVANCE    0x4b1f98u   /* word: this frame's scroll */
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
#define G_SMOKE_X    0x46ff64u   /* dwords: the middle of its smoke */
#define G_SMOKE_Y    0x46ff5cu

#define TURNED       0x497b08u   /* dwords: its angle without the turn to the player, */
#define TURN         0x497b0cu   /* that turn, */
#define TURN_TO      0x497b10u   /* where it goes */
#define TURN_STEP    0x497b14u   /* and how fast */
#define PHASES       0x497b18u   /* dword: the next (frames, mode) */
#define PHASE_LEFT   0x497b1cu   /* dword */
#define PHASE_FAST   0x497b20u   /* word: frames left of the fast turn at its start */
#define PHASE        0x497b24u   /* dword: the mode, 0, 4 or 8 */
#define TO_PLAYER    0x497b34u   /* dword: the angle to the player */
#define RANGE        0x497b40u   /* dword: divides the players' distance */
#define SPIN         0x497c7cu   /* dword: the angle of its spin, without shakes */
#define KICK         0x497c8cu   /* word: frames left of a kick */
#define SMOKE_LEVEL  0x49802cu   /* dword: of 600 */
#define SMOKE_WAIT   0x498030u   /* dword */
#define SMOKE_SPREAD 0x498034u   /* dword */
#define STAGE        0x498150u   /* words: the health stage and its blink */
#define HUMS         0x497d54u   /* dword: its turning sound is on */
#define WRECK        0x498018u   /* word: it is falling */
#define WRECK_DEPTH  0x49801cu   /* dword: how far, 0x4000 the ground */
#define WRECK_SPIN   0x498020u
#define WRECK_ARM(i) (0x498058u + 0x2cu * (i))   /* its arms' places and angles */

/* The attacks: a word that says it is on and, but for the rings, words: the
 * frame its shots start, (the frame before them), the frames left. */
#define RINGS  0x497c64u
#define VOLLEY 0x497c98u
#define WAVES  0x497cdcu
#define MINES  0x497d04u

static int32_t s16(uint32_t at) { return (int16_t)rd16(at); }
static void add16_at(uint32_t at, int n) { wr16(at, (uint16_t)(rd16(at) + n)); }
static void add32_at(uint32_t at, uint32_t n) { wr32(at, rd32(at) + n); }
static uint32_t arm_at(uint32_t i) { return boss2_arm(i, 0); }
/* A count of frames; true when it has run out, and then it starts again. */
static bool due(uint32_t left, uint32_t from)
{
    const int32_t n = s16(left) - 1;
    wr16(left, (uint16_t)n);
    if (n > 0) return false;
    wr16(left, rd16(from));
    return true;
}

/* ---- health and smoke ------------------------------------------------------------------------- */

/* 0x42930f: clouds around G_SMOKE_*, the thicker the more health is lost. */
static void smoke(void)
{
    static const piece_kind k_cloud = {0x40, 0x36, 1, 1, 1, 1, 0x10};
    const uint32_t level = rd32(SMOKE_LEVEL);
    if (!level) return;
    add32_at(SMOKE_WAIT, (uint32_t)-2);
    if ((int32_t)rd32(SMOKE_WAIT) > 0) return;
    wr32(SMOKE_WAIT, 0x19 - level / 0x28);
    for (uint32_t n = level / 0x258 + 1; n; n--) {
        if (!free_slot200()) continue;
        const uint32_t kind = rd16(G_SEED) & 7u, frames = rd32(0x498038u + 4 * kind), spread = rd32(SMOKE_SPREAD);
        if (!(uint16_t)spread) rt_divide_error();
        uint32_t y = ((uint32_t)(core_random() % (uint16_t)spread) - spread / 2) << 14;
        uint32_t x = ((uint32_t)(core_random() % (uint16_t)spread) - spread / 2) << 14;
        y = (uint32_t)((int32_t)((y + rd32(G_SMOKE_Y) - 0x1b0000u) * 0x3c) >> 16);
        x = (uint32_t)((int32_t)(x + rd32(G_SMOKE_X) - 0x200000u) >> 15);
        piece(frames, 0, (uint16_t)x, (uint16_t)y, &k_cloud);
        if (!(rd16(G_SEED) & 1)) sound_panned(0x447c04, x + 0x40, 0x3ac + 8 * kind);
    }
}

/* The damage stage of what has its health at `e` (0x42975e: and its blink). */
static uint16_t health_stage(uint32_t e, uint32_t blink)
{
    static const uint8_t period[9] = {8, 8, 8, 8, 8, 8, 9, 0xa, 1}, on[9] = {6, 5, 4, 3, 2, 1, 1, 1, 0};
    if (!rd16(e + 2)) rt_divide_error();
    const uint16_t stage = (uint16_t)(rd16(e) / rd16(e + 2));
    const unsigned row = stage < 8 ? stage : 8;
    wr16(blink, period[row]);
    wr16(blink + 2, on[row]);
    return stage;
}

/* 0x429420: by the health left, its smoke, speed and fire delays; after
 * 0x2904 frames it hurries on its own. */
static void health(void)
{
    if (!rd16(BOSS2_HEALTH_STEP)) rt_divide_error();
    const uint32_t lost = 0x258 - ((uint32_t)rd16(BOSS2_HEALTH) << 8) / rd16(BOSS2_HEALTH_STEP);
    if (lost <= 0x258) wr32(SMOKE_LEVEL, lost);
    wr32(G_SMOKE_Y, rd32(BOSS2_POS_Y));
    wr32(G_SMOKE_X, ((uint32_t)rd16(G_SCROLL_X) << 15) + rd32(BOSS2_POS_X));
    smoke();

    const uint16_t stage = health_stage(BOSS2_HEALTH, STAGE + 2);
    wr16(STAGE, stage);
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) health_stage(arm_at(i), arm_at(i) + 0x3a);

    static const struct { uint32_t from, to; uint16_t less[4], floor; } k_delays[6] = {
        {0x497c48, 0x497c50, {0x14, 0xf, 0xf, 0xf}, 0x19},
        {0x497c4a, 0x497c54, {0x96, 0x96, 0x64, 0x64}, 0x122},
        {0x497c4c, 0x497c58, {0x96, 0x96, 0x64, 0x64}, 0x122},
        {0x497c4e, 0x497c5c, {0x190, 0x190, 0x15e, 0x15e}, 0x113},
        {0x497c92, 0x497c94, {0, 0x113, 0xe1, 0x96}, 0x15e},
        {0x497cd6, 0x497cd8, {0x12c, 0x12c, 0xfa, 0xc8}, 0x15e},
    };
    const uint32_t time = rd32(BOSS2_TIME);
    if (time < 0x2904) {
        if (!rd16(KICK) && !rd16(VOLLEY) && rd32(BOSS2_SPEED_TARGET) == rd32(BOSS2_SPEED) && stage < 8) {
            wr32(BOSS2_SPEED_TARGET, stage >= 4 ? 0x40000 : stage >= 1 ? 0x50000 : 0x60000);
            wr32(BOSS2_SPEED_STEP, 0x200);
        }
        static const uint8_t k_below[4] = {10, 6, 2, 1};
        for (unsigned i = 0; i < 6; i++) {
            uint16_t v = rd16(k_delays[i].from);
            for (unsigned k = 0; k < 4 && stage < k_below[k]; k++) v = (uint16_t)(v - k_delays[i].less[k]);
            wr16(k_delays[i].to, v);
        }
        return;
    }
    if (time == 0x2904) {
        wr32(BOSS2_SPEED_TARGET, 0x60000);
        wr32(BOSS2_SPEED_STEP, 0x80);
    }
    if (time & 7) return;
    for (unsigned i = 0; i < 6; i++)
        if (s16(k_delays[i].to) > k_delays[i].floor) add16_at(k_delays[i].to, -1);
    const uint32_t n = (time - 0x2904) / 0x230;
    if (n > 2) return;
    wr32(0x497ca8u, rd32(0x497cb0u + 4 * n));                       /* the volleys' speed and delay, */
    wr16(0x497cacu, rd16(0x497cbcu + 2 * n));
    wr16(0x497ce4u, rd16(0x497ce8u + 2 * n));                       /* the waves' size and delay */
    wr16(0x497ce6u, rd16(0x497ceeu + 2 * n));
}

/* ---- moving ------------------------------------------------------------------------------------- */

/* 0x42980b: the next phase, the sooner the more health it lost, but never
 * during an attack. */
static void phase(void)
{
    const uint16_t stage = rd16(STAGE);
    add32_at(PHASE_LEFT, (uint32_t)-(stage >= 14 ? 4 : stage >= 8 ? 4 + 2 * (14 - stage) : 0x18 - stage));
    if ((int32_t)rd32(PHASE_LEFT) <= 0 && !rd16(KICK) && !rd16(WAVES) && !rd16(VOLLEY) && !rd16(RINGS) && !rd16(MINES)) {
        const uint32_t next = rd32(PHASES);
        wr32(PHASE_LEFT, rd32(next));
        wr32(PHASE, rd32(next + 4));
        if (!rd32(next + 4)) wr16(0x497c62u, 0x46);
        wr32(PHASES, next + 8);
        wr16(PHASE_FAST, 0xb4);
        wr32(TURN_STEP, 0x10000);
        add32_at(0x497d50u, 1);
        if (rd32(0x497d50u) > 1) {
            sound(0x4478bf, 0x3e8);
            wr32(HUMS, ~rd32(HUMS));
        }
    }
    if (!rd16(PHASE_FAST)) return;
    add16_at(PHASE_FAST, -1);
    if (!rd16(PHASE_FAST) && !rd16(WAVES)) wr32(TURN_STEP, 0x8000);
}

/* 0x4299b8: along its path, whose origin drifts by a list of (frames, dx, dy). */
static void follow_path(void)
{
    if (rd32(BOSS2_PATH + PATH_OFFSET)) {
        const uint32_t path = rd32(BOSS2_PATH + PATH_OFFSET) + rd32(G_ARENA_BASE);
        uint32_t pos = rd32(BOSS2_PATH + PATH_POS);
        wr32(BOSS2_POS_X, ((uint32_t)s16(path + pos) << 10) + rd32(BOSS2_ORIGIN_X));
        wr32(BOSS2_POS_Y, ((uint32_t)s16(path + pos + 2) << 10) + rd32(BOSS2_ORIGIN_Y));
        const uint32_t step = ((rd32(BOSS2_SPEED) + 0x8000u) >> 16) << 2;
        pos += step > 0x20 ? 0x20 : step;
        wr32(BOSS2_PATH + PATH_POS, rd16(path + pos) == 0x8000 ? 0 : pos);
    }
    add32_at(BOSS2_DRIFT_LEFT, (uint32_t)-1);
    if (!rd32(BOSS2_DRIFT_LEFT)) {
        const uint32_t next = rd32(BOSS2_DRIFT_LIST);
        wr32(BOSS2_DRIFT_LEFT, rd32(next));
        wr32(BOSS2_DRIFT_DX, rd32(next + 4));
        wr32(BOSS2_DRIFT_DY, rd32(next + 8));
        wr32(BOSS2_DRIFT_LIST, next + 12);
    }
    add32_at(BOSS2_ORIGIN_X, rd32(BOSS2_DRIFT_DX));
    add32_at(BOSS2_ORIGIN_Y, rd32(BOSS2_DRIFT_DY));
}

/* 0x429a5f: the path speed to its target. */
static void change_speed(void)
{
    const int32_t target = (int32_t)rd32(BOSS2_SPEED_TARGET), step = (int32_t)rd32(BOSS2_SPEED_STEP);
    if ((int32_t)rd32(BOSS2_SPEED) == target) return;
    const int32_t speed = (int32_t)(rd32(BOSS2_SPEED) + (uint32_t)step);
    wr32(BOSS2_SPEED, (uint32_t)((step < 0 ? speed < target : speed > target) ? target : speed));
}

/* Whether a shake ends (its curve reads 0x80000000); its entry is free then. */
static bool shake_over(uint32_t e, uint32_t curve, uint32_t count)
{
    if (rd32(curve) != 0x80000000u) return false;
    wr16(e, 0);
    add16_at(count, -1);
    return true;
}

/* 0x429a9c: the shakes that push it (bosses.c adds them): an angle, a
 * strength and a curve. */
static void shakes(void)
{
    if (rd16(KICK)) add16_at(KICK, -1);
    uint32_t e = 0x52c396;
    for (uint16_t n = rd16(0x497c8eu); n; n--) {
        do e += 0x12; while (!rd16(e));
        wr16(G_LEFT, n);
        const uint32_t curve = rd32(e + 0xa);
        if (!shake_over(e, curve, 0x497c8eu)) {
            const uint32_t across = rd32(e + 6);
            const place w = way(rd32(e + 2), (uint32_t)((int32_t)(across * 0xd555u) >> 16), across);
            const int32_t v = (int32_t)rd32(curve);
            add32_at(BOSS2_POS_Y, 0u - (uint32_t)(((int64_t)(int32_t)w.y * v) >> 24));
            add32_at(BOSS2_POS_X, (uint32_t)(((int64_t)(int32_t)w.x * v) >> 24));
            add32_at(e + 0xa, rd32(e + 0xe));
        }
        wr16(G_LEFT, (uint16_t)(n - 1));
    }
}

/* 0x429b5f: the shakes that twist it. */
static void twists(void)
{
    uint32_t angle = rd32(SPIN), e = 0x52c71e;
    for (uint16_t n = rd16(0x497c90u); n; n--) {
        do e += 0xe; while (!rd16(e));
        const uint32_t curve = rd32(e + 6);
        if (!shake_over(e, curve, 0x497c90u)) {
            angle = degrees(angle + (uint32_t)(((int64_t)(int32_t)rd32(e + 2) * (int32_t)rd32(curve)) >> 10));
            add32_at(e + 6, rd32(e + 0xa));
        }
        wr16(G_LEFT, (uint16_t)(n - 1));
    }
    wr32(TURNED, angle);
}

/* 0x42ab8a: turns to TURN_TO the shorter way. */
static void turn(void)
{
    int32_t d = (int32_t)(rd32(TURN_TO) - rd32(TURN));
    if (!d && rd32(HUMS)) {
        sound_stop(0x4c);
        wr32(HUMS, ~rd32(HUMS));
    }
    if (d > 0xb40000) d -= (int32_t)CIRCLE;
    else if (d < -0xb40000) d += (int32_t)CIRCLE;
    const int32_t most = (int32_t)rd32(TURN_STEP);
    if (d >= most) d = most;
    if (d <= -most) d = -most;
    wr32(TURN, degrees(rd32(TURN) + (uint32_t)d));
}

/* ---- the arms --------------------------------------------------------------------------------------- */

/* 0x42b030: they draw in, take the next of four paths and reach out again. */
static void arms_move(uint32_t paths, uint32_t step)
{
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) {
        const uint32_t reach = boss2_arm(i, ARM_REACH);
        wr16(reach + REACH_RETRACT, 1);
        wr16(reach + REACH_EXTEND, 0);
        wr32(reach + REACH_NEXT_PATH, rd32(paths + 4 * i));
        wr32(reach + REACH_STEP, step);
        wr32(reach + REACH_LIMIT, 0x10000);
    }
}
static void arms_rest(void) { arms_move(0x497d20u, 0x200); }        /* 0x42b021 */

/* 0x42ad07 */
static void arms_reach(void)
{
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) {
        const uint32_t r = boss2_arm(i, ARM_REACH), path = boss2_arm(i, ARM_PATH), step = rd32(r + REACH_STEP);
        if (rd16(r + REACH_RETRACT)) {
            const int64_t left = (int64_t)(int32_t)rd32(r + REACH_VALUE) - (int32_t)step;
            wr32(r + REACH_VALUE, (uint32_t)left);
            if (left <= 0) {
                wr32(r + REACH_VALUE, 0);
                wr16(r + REACH_RETRACT, 0);
                wr16(r + REACH_EXTEND, 1);
                wr32(path + PATH_OFFSET, rd32(r + REACH_NEXT_PATH));
                wr32(path + PATH_POS, 0);
            }
        }
        if (rd16(r + REACH_EXTEND)) {
            add32_at(r + REACH_VALUE, step);
            if ((int32_t)rd32(r + REACH_VALUE) >= (int32_t)rd32(r + REACH_LIMIT)) {
                wr32(r + REACH_VALUE, rd32(r + REACH_LIMIT));
                wr16(r + REACH_EXTEND, 0);
            }
        }
    }
}

/* 0x42aee4: the angles their paths add, times their reach. */
static void arms_follow(void)
{
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) {
        const uint32_t path = boss2_arm(i, ARM_PATH);
        if (!rd32(path + PATH_OFFSET)) continue;
        const uint32_t points = rd32(path + PATH_OFFSET) + rd32(G_ARENA_BASE), pos = rd32(path + PATH_POS);
        const int64_t reach = (int32_t)rd32(path + PATH_SCALE);
        wr32(arm_at(i) + 0x42, (uint32_t)((reach * (int32_t)rd32(points + pos)) >> 16));
        wr32(arm_at(i) + 0x4e, (uint32_t)((reach * (int32_t)rd32(points + pos + 4)) >> 16));
        wr32(path + PATH_POS, rd32(points + pos + 8) == 0x80000000u ? 0 : pos + 8);
    }
}

/* How the arms are made: where the shoulder is on the body (the first two do
 * not turn with it), and how far the limbs' middles and ends are. */
typedef struct { uint8_t up, across; } radius;
typedef struct { uint32_t shoulder; bool turns; radius r[5]; } arm_shape;
static const arm_shape k_arms[BOSS2_ARMS] = {
    {0x9b0000, false, {{0x55, 0x66}, {0x32, 0x3c}, {0x78, 0x90}, {0x3c, 0x48}, {0x64, 0x78}}},
    {0x190000, false, {{0x55, 0x66}, {0x32, 0x3c}, {0x78, 0x90}, {0x3c, 0x48}, {0x64, 0x78}}},
    {0x14a0000, true, {{0x64, 0x78}, {0x37, 0x42}, {0x82, 0x9c}, {0x46, 0x54}, {0x64, 0x78}}},
    {0xd20000, true, {{0x64, 0x78}, {0x37, 0x42}, {0x82, 0x9c}, {0x46, 0x54}, {0x64, 0x78}}},
};
static uint32_t shoulder_angle(const arm_shape *k) { return degrees(rd32(TURNED) + k->shoulder + (k->turns ? rd32(TURN) : 0)); }
static uint32_t facing(uint32_t angle) { return degrees(degrees(rd32(TURNED)) + rd32(TURN) + angle); }

static place from(place p, uint32_t angle, radius r)
{
    const place w = way(angle, r.up, r.across);
    return (place){p.x + w.x, p.y - w.y};
}
static void put(uint32_t at, place p) { put_place(at, at + 4, p); }

/* 0x42b0c1: where everything is: the body's six points for the hit tests, its
 * guns, and the arms. */
static void places(void)
{
    const place body = place_at(BOSS2_POS_X, BOSS2_POS_Y);
    for (uint32_t i = 0; i < 6; i++) {
        const uint32_t k = 0x497bd4u + 0xc * i, to = 0x497c1cu + 4 * i;
        const place w = way(facing(rd32(k)), rd32(k + 4), rd32(k + 8));
        wr16(to, (uint16_t)((w.x + body.x) >> 16));
        wr16(to + 2, (uint16_t)((body.y - w.y) >> 16));
    }
    put_place(0x497cfcu, 0x497cf8u, from(body, facing(0x10e0000), (radius){0x46, 0x54}));
    put_place(0x497d14u, 0x497d10u, from(body, facing(0x3c0000), (radius){0x5f, 0x72}));
    put_place(0x497d1cu, 0x497d18u, from(body, facing(0x780000), (radius){0x5f, 0x72}));
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) {
        const uint32_t e = arm_at(i);
        const radius *r = k_arms[i].r;
        uint32_t angle = shoulder_angle(&k_arms[i]);
        const place shoulder = from(body, angle, r[0]);
        put(e + 0xc, shoulder);
        angle = degrees(angle + rd32(e + 0x3e) + rd32(e + 0x42));
        wr32(e + 0x46, angle);
        const place elbow = from(shoulder, angle, r[2]);
        put(e + 0x14, from(shoulder, angle, r[1]));
        put(e + 0x1c, elbow);
        angle = degrees(angle + rd32(e + 0x4a) + rd32(e + 0x4e));
        wr32(e + 0x52, angle);
        put(e + 0x24, from(elbow, angle, r[3]));
        put(e + 0x2c, from(elbow, angle, r[4]));
    }
}

/* ---- which attack --------------------------------------------------------------------------------- */

/* 0x42aa58: the angle to the nearer player. */
static void aim(void)
{
    pick_nearer_player((uint16_t)((int32_t)rd32(BOSS2_POS_Y) >> 15), (uint16_t)((int32_t)rd32(BOSS2_POS_X) >> 15));
    const uint32_t dx = ((uint32_t)(s16(G_TARGET_X) + 0x20) << 5) - (uint32_t)((int32_t)(rd32(BOSS2_POS_X) + 0x200) >> 10);
    const uint32_t dy = (uint32_t)((int32_t)(rd32(BOSS2_POS_Y) + 0x200) >> 10) - ((uint32_t)(s16(G_TARGET_Y) + 0x24) << 5);
    WR_REG(R_ECX, 4, dx);
    WR_REG(R_EDX, 4, (uint32_t)((int32_t)(dy * 0x13333u) >> 16));
    core_call(f_42aab2, 0x42aa94u);
    wr32(TO_PLAYER, degrees(((uint32_t)(uint16_t)EBX << 15) + rd32(0x497b28u + rd32(PHASE))));
}

static void open_body(uint32_t frames)                              /* 0x42acee: its animation */
{
    wr16(BOSS2_FRAME_TICK, 1);
    wr32(BOSS2_FRAME_LIST, 0xc);
    wr32(BOSS2_FRAME_LIST_BASE, frames);
}

/* 0x42a799 */
static void choose(void)
{
    aim();
    const uint16_t stage = rd16(STAGE);
    const uint32_t mode = rd32(PHASE);
    wr32(TURN_TO, mode ? rd32(TO_PLAYER) : 0);
    if (!mode) {                                                    /* it spins up, and the rings */
        if (stage >= 8 || rd16(KICK) || rd16(WAVES) || rd16(VOLLEY) || !due(0x497c62u, 0x497c60u)) return;
        wr16(RINGS, 1);
        wr16(RINGS + 2, 0x40);
        wr16(RINGS + 4, 0x80);
        wr16(RINGS + 6, 0xf0);
        wr16(RINGS + 8, 0x168);
        wr32(0x497c70u, 0);
        wr32(0x497c74u, 0x1000);
        wr32(0x497c78u, 0x100000);
        arms_move(0x497d30u, 0x300);
    } else if (mode == 4) {
        if (stage < 13 && !rd16(MINES) && !rd16(PHASE_FAST) && !rd16(RINGS) && !rd16(KICK) && !rd16(WAVES) && due(0x497c96u, 0x497c94u)) {
            wr16(VOLLEY, 1);
            wr16(VOLLEY + 6, 0xbe);
            wr16(VOLLEY + 2, 0x9e);
            wr16(VOLLEY + 4, 0x50);
            wr32(0x497ca0u, rd32(BOSS2_SPEED_TARGET));
            arms_move(0x497d40u, 0x800);
        }
        if (!rd16(MINES) && !rd16(VOLLEY) && !rd16(RINGS) && !rd16(WAVES) && due(0x497c8au, 0x497c88u)) {
            wr16(KICK, 0x14a);                                      /* it throws itself at the player */
            boss2_kick(degrees(rd32(TURN_TO) - 0x5a0000u), (rd32(0x497b3cu) << 10) / 0x2648);
        }
        if (!rd16(MINES) && !rd16(VOLLEY) && !rd16(RINGS) && !rd16(KICK) && due(0x497cdau, 0x497cd8u)) {
            wr16(WAVES, 1);
            wr16(WAVES + 4, 0xc8);
            wr16(WAVES + 2, 0xa0);
            wr32(TURN_STEP, 0x20000);
        }
    } else if (mode == 8 && due(0x497d02u, 0x497d00u)) {
        wr16(MINES, 1);
        wr16(MINES + 2, 0xc8);
        wr16(MINES + 4, 0xfa);
        open_body(0x498118u);
        sound(0x447a7c, 0x3e8);
    }
}

/* ---- the attacks ------------------------------------------------------------------------------------ */

/* The nearer player from (x, y) less (left, top), as Core_PlayerDistance. */
static bool sees(uint32_t at_x, uint32_t at_y, uint32_t left, uint32_t top, uint32_t *dist)
{
    return player_distance((uint16_t)((int32_t)(rd32(at_y) - top) >> 15),
                           (uint16_t)(((int32_t)(rd32(at_x) - left) >> 15) + rd16(G_SCROLL_X)), dist);
}

/* 0x429bfa: the spin, faster and slower again, with fans of six all round. */
static void rings(void)
{
    if (!rd16(RINGS)) return;
    if (rd16(RINGS + 2)) {
        add16_at(RINGS + 2, -1);
        if (!rd16(RINGS + 2)) sound(0x447be0, 0);
        return;
    }
    int32_t speed;
    if (rd16(RINGS + 8)) {
        add16_at(RINGS + 8, -1);
        speed = (int32_t)(rd32(0x497c70u) + rd32(0x497c74u));
        if (speed > (int32_t)rd32(0x497c78u)) speed = (int32_t)rd32(0x497c78u);
    } else {
        if (rd16(RINGS + 4)) {
            add16_at(RINGS + 4, -1);
            if (!rd16(RINGS + 4)) arms_rest();
        }
        speed = (int32_t)(rd32(0x497c70u) - rd32(0x497c74u));
        if (speed <= 0) {
            speed = 0;
            wr16(RINGS, 0);
            wr16(0x497c80u, 0);
        }
    }
    wr32(0x497c70u, (uint32_t)speed);
    wr32(SPIN, degrees(rd32(SPIN) + (uint32_t)speed));

    const uint16_t left = rd16(RINGS + 8), starts = rd16(RINGS + 6);
    if (left > starts) return;
    if (left == starts) {
        wr16(0x497c80u, 0x28);
        wr16(0x497c84u, rd16(0x497c82u));
        wr16(0x497c86u, 0);
        return;
    }
    uint32_t dist;
    if (!rd16(0x497c80u) || !due(0x497c84u, 0x497c82u) || !sees(BOSS2_POS_X, BOSS2_POS_Y, 0x68000, 0x58000, &dist)) return;
    wr32(G_SHOT_SPEED, rd16(G_SHOT_MAX));
    const uint16_t angle = wrap_angle((uint16_t)(rd16(0x497c86u) - 0x18));
    wr16(0x497c86u, angle);
    wr32(G_SHOT_EFFECT, 0);
    spawn_fan(angle, 0x78, 6, 0x20);
    cue_add(0x4bc820, 0);
    add16_at(0x497c80u, -1);
}

/* An attack's frame: it ends, its shots start, they go on, or nothing. */
typedef enum { WAITS, STARTS, GOES_ON, ENDS } attack_step;
static attack_step attack(uint32_t a, uint32_t left, uint32_t from_frame)
{
    if (!rd16(a)) return WAITS;
    add16_at(left, -1);
    const uint16_t n = rd16(left);
    if (!n) {
        wr16(a, 0);
        return ENDS;
    }
    return n > rd16(from_frame) ? WAITS : n == rd16(from_frame) ? STARTS : GOES_ON;
}

/* 0x429d94: it stops, and five salvos go where the player was. */
static void volleys(void)
{
    uint32_t dist;
    const attack_step step = attack(VOLLEY, VOLLEY + 6, VOLLEY + 4);
    if (rd16(VOLLEY) && rd16(VOLLEY + 6) == rd16(VOLLEY + 2)) {
        wr32(BOSS2_SPEED_TARGET, 0);
        wr32(BOSS2_SPEED_STEP, 0u - (rd32(0x497ca0u) >> 6));
        return;
    }
    switch (step) {
    case ENDS:
        wr16(0x497ca4u, 0);
        wr32(BOSS2_SPEED_TARGET, rd32(0x497ca0u));
        wr32(BOSS2_SPEED_STEP, 0x600);
        arms_rest();
        return;
    case WAITS:
        return;
    case STARTS:
        wr16(0x497ca4u, 5);
        wr16(0x497cc2u, 0);
        if (!sees(BOSS2_POS_X, BOSS2_POS_Y, 0x2c000, 0x24000, &dist)) {
            wr32(0x497cccu, 0);
            return;
        }
        wr32(0x497cc4u, rd32(G_AIM_X));
        wr32(0x497cc8u, rd32(G_AIM_Y));
        wr32(0x497cd0u, rd32(G_SHOT_FROM));
        wr32(0x497cccu, dist);
        wr16(G_SHOT_ANGLE, 0xff74);
        wr16(0x497cd4u, wrap_angle((uint16_t)(lookup_signed(dist) + 0xff74u)));
        return;
    case GOES_ON:
        break;
    }
    if (!rd16(0x497ca4u) || !due(0x497cc2u, 0x497cacu)) return;
    if (rd32(0x497cccu)) {
        wr32(G_SHOT_SPEED, rd32(0x497ca8u));
        wr32(G_SHOT_FROM, rd32(0x497cd0u));
        wr32(G_SHOT_EFFECT, 0);
        if (rd16(0x497ca4u) & 1) {
            wr32(G_AIM_X, rd32(0x497cc4u));
            wr32(G_AIM_Y, rd32(0x497cc8u));
            wr16(G_SHOT_STEP, 0x500);
            wr16(G_SHOT_PAIRS, 4);
            wr16(G_SHOT_ANGLE, 0);
            spawn_bullets(rd32(0x497cccu), 0);
        } else {
            spawn_fan(rd16(0x497cd4u), 0x28, 8, 0);
        }
        cue_add(0x4bc83f, 0);
        sound(0x447c6f, 0x3e8);
    }
    add16_at(0x497ca4u, -1);
}

/* A flash of its guns: 100 records of 0x20 bytes, which follow (x, y). */
typedef struct { uint32_t pictures, x, y; int8_t left, top; uint8_t w, h, layer; } gun_flash;
static bool flash(const gun_flash *k)
{
    const uint32_t s = free_slot100();
    if (!s) return false;
    wr32(s, k->pictures);
    wr16(s + 4, 0);
    wr16(s + 6, 1);
    wr16(s + 8, 1);
    wr32(s + 0xa, k->x);
    wr32(s + 0xe, k->y);
    wr16(s + 0x12, (uint16_t)k->left);
    wr16(s + 0x14, (uint16_t)k->top);
    wr16(s + 0x16, k->w);
    wr16(s + 0x18, k->h);
    wr16(s + 0x1a, k->layer);
    wr16(s + 0x1c, 0);
    wr8(s + 0x1e, 0);
    wr8(s + 0x1f, 8);
    add16_at(0x4b04c8u, 1);
    return true;
}

/* 0x429f7c: open, a pair of hazards (0x41bc3e) at a time from its sides. */
static void mines(void)
{
    static const struct { uint32_t angle, x, y, ret; } k_sides[2] = {
        {0x3c0000, 0x497d14, 0x497d10, 0x42a0a0}, {0x780000, 0x497d1c, 0x497d18, 0x42a127},
    };
    static const gun_flash k_flash[2] = {
        {0x4b0510, 0x497d16, 0x497d12, -0x63, -0x53, 0xc7, 0xa6, 2}, {0x4b0510, 0x497d1e, 0x497d1a, -0x63, -0x53, 0xc7, 0xa6, 2},
    };
    switch (attack(MINES, MINES + 4, MINES + 2)) {
    case ENDS:
        wr16(MINES + 6, 0);
        open_body(0x498128u);                                       /* (it shuts) */
        return;
    case WAITS:
        return;
    case STARTS:
        wr16(MINES + 6, 5);
        wr16(MINES + 0xa, rd16(MINES + 8));
        return;
    case GOES_ON:
        break;
    }
    if (!rd16(MINES + 6)) return;
    add16_at(MINES + 0xa, -1);
    if (rd16(MINES + 0xa)) return;
    sound(0x447913, 0x3e8);
    wr16(MINES + 0xa, rd16(MINES + 8));
    const uint16_t speed = (uint16_t)((rd16(G_SHOT_MIN) + 1) << 5);
    for (int i = 0; i < 2; i++) {
        wr16(0x46ff46u, 0x18);
        wr16(0x46ff44u, 4);
        wr16(0x46ff3cu, 0xc);
        wr16(0x46ff42u, speed);
        wr16(0x46ff40u, 1);
        wr16(0x46ff3eu, (uint16_t)(speed + 0x60));
        wr16(0x46ff48u, 0x2710);
        wr32(G_SHOT_EFFECT, 0);
        WR_REG(R_EBX, 2, angle_index(facing(k_sides[i].angle)));
        WR_REG(R_ECX, 4, (uint32_t)((int32_t)(rd32(k_sides[i].x) + 0x4000) >> 15));
        WR_REG(R_EAX, 4, (uint32_t)((int32_t)(rd32(k_sides[i].y) + 0x4000) >> 15));
        WR_REG(R_EDX, 2, 4);
        core_call(f_41bc3e, k_sides[i].ret);
    }
    cue_add(0x4bc7e9, 0);
    if (flash(&k_flash[0])) flash(&k_flash[1]);
}

/* 0x42a1ff: four waves ahead, each after a flash. */
static void waves(void)
{
    static const gun_flash k_flash = {0x4b0564, 0x497cfe, 0x497cfa, -0x4f, -0x42, 0x9f, 0x85, 1};
    const uint32_t left = 0x497cf4, every = 0x497ce6;
    switch (attack(WAVES, WAVES + 4, WAVES + 2)) {
    case ENDS:
        wr16(WAVES + 6, 0);
        wr32(TURN_STEP, 0x8000);
        return;
    case WAITS:
        return;
    case STARTS:
        wr16(WAVES + 6, 4);
        wr16(left, rd16(every));
        return;
    case GOES_ON:
        break;
    }
    if (!rd16(WAVES + 6)) return;
    add16_at(left, -1);
    if (!rd16(left)) {
        wr16(left, rd16(every));
        wr16(0x46ff42u, rd16(0x497ce4u));
        wr16(0x46ff44u, 0x800);
        start_object28((uint32_t)((int32_t)rd32(0x497cfcu) >> 2), (uint32_t)((int32_t)rd32(0x497cf8u) >> 2), 0, 0, angle_index(facing(0)));
        sound(0x4477f3, 0x3ac);
        add16_at(WAVES + 6, -1);
    } else if (rd16(left) == rd16(0x497cf6u)) {
        flash(&k_flash);
        cue_add(0x4bc7a6, 0);
    }
}

/* Bullets at the nearer player: from how far, `faster` than the level's, and
 * the delay the distance runs down (0: none). */
typedef struct { uint32_t near; uint8_t faster, type, pairs; uint16_t step; uint32_t left; } gun;
static bool gun_fires(const gun *g, uint32_t at_x, uint32_t at_y, uint32_t left, uint32_t top)
{
    uint32_t dist;
    if (!sees(at_x, at_y, left, top, &dist) || dist < g->near) return false;
    if (!rd32(RANGE)) rt_divide_error();
    const uint32_t q = dist / rd32(RANGE);
    const uint16_t least = (uint16_t)(rd16(G_SHOT_MIN) + g->faster), most = (uint16_t)(rd16(G_SHOT_MAX) + g->faster);
    uint16_t speed = (uint16_t)q, step = speed;
    if (speed < least) speed = least;
    if (speed > most) speed = most;
    wr32(G_SHOT_SPEED, (q & 0xffff0000u) | speed);
    if (g->left) {
        if (step < 1) step = 1;
        if (step > 0xc) step = 0xc;
        const int32_t was = s16(g->left);
        add16_at(g->left, -step);
        if (was > step) return false;
        wr16(g->left, rd16(g->left - 2));
    }
    wr16(G_SHOT_STEP, g->step);
    wr16(G_SHOT_PAIRS, g->pairs);
    wr16(G_SHOT_ANGLE, 0);
    wr32(G_SHOT_EFFECT, 0);
    spawn_bullets(dist, g->type);
    return true;
}

/* 0x42a359: between the attacks: the first two arms together, the others and
 * the body each in their own time. */
static void guns(void)
{
    static const gun k_arm = {0x400000, 1, 0x18, 1, 0x8c0, 0}, k_arm2 = {0x440000, 1, 0x18, 1, 0x8c0, 0x497c56},
                     k_arm3 = {0x440000, 1, 0x18, 1, 0x8c0, 0x497c5a}, k_body = {0x280000, 2, 0x1c, 6, 0x6ec, 0x497c5e};
    static const gun *const k_guns[BOSS2_ARMS] = {&k_arm, &k_arm, &k_arm2, &k_arm3};
    if (rd16(RINGS) | rd16(VOLLEY) | rd16(MINES) | rd16(WAVES)) return;
    for (uint32_t i = due(0x497c52u, 0x497c50u) ? 0 : 2; i < BOSS2_ARMS; i++) {
        const uint32_t e = arm_at(i);
        if (rd16(e) && gun_fires(k_guns[i], e + 0x2c, e + 0x30, 0x24000, 0x1c000) && i) sound(0x44777b, 0);
    }
    if (gun_fires(&k_body, BOSS2_POS_X, BOSS2_POS_Y, 0x2c000, 0x24000)) {
        cue_add(0x4bc76f, 0);
        sound(0x447c6f, 0x3c0);
    }
}

/* ---- drawing ------------------------------------------------------------------------------------------ */

#define QUARTER 0x5a0000u                                           /* the limbs are drawn upright */

/* Which picture: 0, or what the hit flash's list says (4, 8), or 4 for the
 * damage blink. */
static uint32_t picture_state(uint32_t flash_list, uint32_t flash_left, uint32_t period)
{
    const uint32_t left = rd32(flash_left), state = left ? rd32(left + rd32(flash_list)) : 0;
    if (state) return state;
    if (!rd16(period)) rt_divide_error();
    return rd16(G_FRAME) % rd16(period) < rd16(period + 2) ? 4 : 0;
}

/* 0x42b601: the arms, then the body. */
static void draw(void)
{
    static const part_shape k_short = {0x168000, 0x130000, 0x2d, 0x26, 0x40, 0x84000, 0x6e000},
                            k_long = {0x188000, 0x148000, 0x31, 0x29, 0x40, 0x8a97d, 0x73f73},
                            k_body = {0x3c0000, 0x320000, 0x78, 0x64, 0x100, 0x150000, 0x120000};
    /* The pictures' offsets: lower limb, elbow, upper limb, its stump. */
    static const struct { uint32_t lower, elbow, upper, stump; const part_shape *shape; } k_pictures[BOSS2_ARMS] = {
        {0x4981f0, 0x4981d8, 0x498188, 0x4981b8, &k_short}, {0x4982c8, 0x4981e4, 0x498194, 0x4981c0, &k_short},
        {0x4982c8, 0x4981e4, 0x4981a0, 0x4981c8, &k_long}, {0x4981f0, 0x4981d8, 0x4981ac, 0x4981d0, &k_long},
    };
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) {
        const uint32_t e = arm_at(i), state = picture_state(e + 4, e + 8, e + 0x3a);
        uint32_t upper = rd32(k_pictures[i].stump + state) + 0x5b83d5u;
        if (rd16(e)) {
            draw_part(&k_long, rd32(k_pictures[i].lower + state + rd32(e + ARM_FRAME)) + 0x5c007fu, place_at(e + 0x24, e + 0x28),
                      degrees(rd32(e + 0x52) + QUARTER), 0);
            const uint32_t elbow = rd32(k_pictures[i].elbow + state) + 0x5bf5d5u + rd32(G_ARENA_BASE);
            sprite_draw(elbow, (uint16_t)((rd32(e + 0x1c) - 0xb0000u) >> 16), (uint16_t)((rd32(e + 0x20) - 0x90000u) >> 16), 0x17, 0x13);
            upper = rd32(k_pictures[i].upper + state) + 0x5ad8d5u;
        }
        draw_part(k_pictures[i].shape, upper, place_at(e + 0x14, e + 0x18), degrees(rd32(e + 0x46) + QUARTER), 0);
    }
    const uint32_t state = picture_state(0x498138u, BOSS2_FLASH_TIMER, STAGE + 2);
    draw_part(&k_body, rd32(0x498158u + state + rd32(BOSS2_FRAME)) + 0x5516d5u, place_at(BOSS2_POS_X, BOSS2_POS_Y), facing(0), 0);
}

/* 0x42abf9, 0x42ac52: the guns' and the body's animations, the hit flashes. */
static void animate(void)
{
    if (!(rd32(G_GAME_TIME) & 3))
        for (uint32_t i = 0; i < BOSS2_ARMS; i++) {
            const uint32_t frame = boss2_arm(i, ARM_FRAME);
            add32_at(frame, 0u - 0xc);
            if ((int32_t)rd32(frame) < 0) wr32(frame, 0xcc);
        }
    const uint16_t tick = rd16(BOSS2_FRAME_TICK);
    if (tick) {
        wr16(BOSS2_FRAME_TICK, (uint16_t)(tick + 1));
        if (!(tick & 3)) {
            wr32(BOSS2_FRAME, rd32(rd32(BOSS2_FRAME_LIST) + rd32(BOSS2_FRAME_LIST_BASE)));
            add32_at(BOSS2_FRAME_LIST, 0u - 4);
            if ((int32_t)rd32(BOSS2_FRAME_LIST) < 0) wr16(BOSS2_FRAME_TICK, 0);
        }
    }
    if (rd32(BOSS2_FLASH_TIMER)) add32_at(BOSS2_FLASH_TIMER, 0u - 4);
    for (uint32_t i = 0; i < BOSS2_ARMS; i++)
        if (rd32(boss2_arm(i, ARM_FLASH_TIMER))) add32_at(boss2_arm(i, ARM_FLASH_TIMER), 0u - 4);
}

/* Boss2_Step (0x4274f3) */
HAND_FN(4274f3)
{
    const entry_regs saved = entry_regs_save();
    if (rd16(BOSS2_HEALTH)) {
        add32_at(BOSS2_TIME, 1);
        health();
        phase();
        follow_path();
        change_speed();
        shakes();
        twists();
        choose();
        turn();
        arms_reach();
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

/* Its depth makes everything smaller around it. */
static int32_t nearness(uint32_t depth) { return (int32_t)(0x40200000u - depth * 0x5555u) >> 22; }
static place from_far(place p, uint32_t angle, radius r, int32_t near)
{
    const place w = way(angle, r.up, r.across);
    return (place){p.x + (uint32_t)((int32_t)(w.x * (uint32_t)near) >> 8), p.y - (uint32_t)((int32_t)(w.y * (uint32_t)near) >> 8)};
}

/* The limbs of a falling arm from the shoulder: their places at `to`, the
 * lower one's angle at `sum`. */
static void arm_places(const arm_shape *k, place shoulder, uint32_t angle, uint32_t lower, uint32_t sum, uint32_t to, int32_t near)
{
    const place elbow = from_far(shoulder, angle, k->r[2], near);
    put(to, from_far(shoulder, angle, k->r[1], near));
    put(to + 8, elbow);
    const uint32_t a = degrees(angle + rd32(lower));
    wr32(sum, a);
    put(to + 0x10, from_far(elbow, a, k->r[3], near));
}

/* A falling arm's pictures: what is left of one lost before is its stump. */
static void draw_arm(uint32_t i, uint32_t to, uint32_t angle, uint32_t lower, uint32_t depth, bool whole, uint32_t upper)
{
    static const part_shape k_short = {0x168000, 0x130000, 0x2d, 0x26, 0x80, 0xc2000, 0xa1aab},
                            k_long = {0x188000, 0x148000, 0x31, 0x29, 0x80, 0xd0000, 0xad556},
                            k_elbow = {0xc0000, 0xa0000, 0x19, 0x15, 0x40, 0x68000, 0x56aab};
    const bool left = i == 0 || i == 3;
    if (whole) {
        draw_part(&k_long, left ? 0x60f8cb : 0x61184b, place_at(to + 0x10, to + 0x14), degrees(lower + QUARTER), depth);
        draw_part(&k_elbow, left ? 0x61f44b : 0x61fc4b, place_at(to + 8, to + 0xc), 0, depth);
    }
    draw_part(i < 2 ? &k_short : &k_long, upper, place_at(to, to + 4), degrees(angle + QUARTER), depth);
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
    add32_at(y, (uint32_t)((int32_t)((uint32_t)rd16(G_ADVANCE) << 16) / 0x3c));
    return (int32_t)rd32(y) >= end;
}

/* An arm that was shot off. */
static void arm_wreck(uint32_t i)
{
    static const uint32_t k_upper[BOSS2_ARMS] = {0x61adcb, 0x61cb4b, 0x60d94b, 0x60b9cb};
    const uint32_t e = arm_at(i), depth = e + 0x78;
    if (!rd16(e + 0x76)) return;
    const uint32_t scroll = (uint32_t)rd16(G_SCROLL_X) << 15;
    if (rd32(depth) != GROUND) {
        if (falls(depth, 0xc0))
            explosion((uint16_t)((int32_t)(rd32(e + 0xa0) + scroll) >> 15), (uint16_t)((rd32(e + 0xa4) * 0x3c) >> 16));
        wr32(e + 0x84, degrees(rd32(e + 0x84) + rd32(e + 0x88)));
        wr32(e + 0x8c, degrees(rd32(e + 0x8c) + rd32(e + 0x90)));
    } else if (scrolls_off(e + 0x80, 0x1040000)) {
        wr16(e + 0x76, 0);
    }
    const place shoulder = {rd32(e + 0x7c) - scroll, rd32(e + 0x80)};
    arm_places(&k_arms[i], shoulder, rd32(e + 0x84), e + 0x8c, e + 0x94, e + 0x98, nearness(rd32(depth)));
    draw_arm(i, e + 0x98, rd32(e + 0x84), rd32(e + 0x94), rd32(depth), true, k_upper[i]);
}

static void crash(void)
{
    const uint16_t x = (uint16_t)((int32_t)rd32(BOSS2_POS_X) >> 15), y = (uint16_t)((int32_t)rd32(BOSS2_POS_Y) >> 15);
    const uint16_t fy = (uint16_t)(y * 0x1e);
    static const piece_kind k_shock = {0x10d, 0x3e, 1, 1, 1, 2, 0x10};
    burst_at(x, y);
    burst_at_fine(x, fy);
    if (!debris(x, fy, 2, &k_debris_wide) || !piece(0x4b0400, 0, (uint16_t)(x - 0x10d), (uint16_t)(fy - 0x744), &k_shock)) return;
    burst_layer(2);
    burst(BURST_BOSS2);
    if (!ring(RING_CLOSE, 0x50, x, fy, 2, 8) || !ring(RING_CLOSE, 0x3c, x, fy, 2, 0xe)) return;
    cue_add(0x4bc26a, 0xa);
    sound_sequence((uint32_t)((int32_t)rd32(BOSS2_POS_X) >> 15), 0x3e8, 0x5189c8);
}

/* The body with the arms it had left, and the stumps of the others. */
static void body_wreck(void)
{
    static const struct { uint32_t whole, stump; } k_upper[BOSS2_ARMS] = {
        {0x6137cb, 0x6172cb}, {0x61554b, 0x61904b}, {0x605b4b, 0x609a4b}, {0x603bcb, 0x607acb},
    };
    static const part_shape k_body = {0x3c0000, 0x320000, 0x78, 0x64, 0x100, 0x200000, 0x1aaaab};
    if (!rd16(WRECK)) return;
    if (rd32(WRECK_DEPTH) != GROUND) {
        if (falls(WRECK_DEPTH, 0x80)) crash();
        const uint32_t spin = rd32(WRECK_SPIN);
        wr32(TURNED, degrees(rd32(TURNED) + spin));
        for (uint32_t i = 0; i < BOSS2_ARMS; i++) wr32(WRECK_ARM(i) + 8, degrees(rd32(WRECK_ARM(i) + 8) + spin));
    } else if (scrolls_off(BOSS2_POS_Y, 0x1180000)) {
        wr16(WRECK, 0);
        next_script(1);
    }
    if (rd32(SMOKE_LEVEL)) {
        if (rd32(SMOKE_LEVEL) > 0xc8) add32_at(SMOKE_LEVEL, (uint32_t)-1);
        if (rd32(SMOKE_SPREAD) > 0xc8) add32_at(SMOKE_SPREAD, (uint32_t)-1);
        wr32(G_SMOKE_Y, rd32(BOSS2_POS_Y));
        wr32(G_SMOKE_X, rd32(BOSS2_POS_X));
        smoke();
    }

    const uint32_t depth = rd32(WRECK_DEPTH);
    const int32_t near = nearness(depth);
    const place body = {rd32(BOSS2_POS_X) - ((uint32_t)rd16(G_SCROLL_X) << 15), rd32(BOSS2_POS_Y)};
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) {
        const uint32_t w = WRECK_ARM(i);
        const place shoulder = from_far(body, shoulder_angle(&k_arms[i]), k_arms[i].r[0], near);
        put(w, shoulder);
        arm_places(&k_arms[i], shoulder, rd32(w + 8), w + 0xc, w + 0x10, w + 0x14, near);
    }
    for (uint32_t i = 0; i < BOSS2_ARMS; i++) {
        const uint32_t w = WRECK_ARM(i);
        const bool whole = rd16(0x498024u + 2 * i) != 0;
        draw_arm(i, w + 0x14, rd32(w + 8), rd32(w + 0x10), depth, whole, whole ? k_upper[i].whole : k_upper[i].stump);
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
