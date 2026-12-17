/*
 * The boss of level 3 (stage C, docs/plan.md), in plain C: what it does every
 * frame, how it arrives, and its wreck. Its hits and death are in bosses.c,
 * its set-up in waves.c; what it shares with the boss of level 2 in limbs.c.
 *
 * A flying robot (0x4983a0): a head, whose place is its position, a trunk and
 * a tail that swing behind it as it turns, an exhaust flame, and four limbs of
 * two parts each (0x49862c, 0x78 bytes apart; LIMB_* in limbs.h): two short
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

#define TURNED       0x4983b8u   /* dwords: its angle without the turn to the player, */
#define TURN         0x4983bcu   /* that turn, */
#define TURN_TO      0x4983c0u   /* where it goes */
#define TURN_STEP    0x4983c4u   /* and how fast */
#define TO_PLAYER    0x4983d8u   /* dword: the angle to the player */
#define RANGE        0x4983e0u   /* dword: divides the players' distance */
#define KICK         0x4984c4u   /* word: frames left of a kick */
#define MUZZLE_Y     0x49856cu   /* dwords: in front of the head */
#define MUZZLE_X     0x498570u
#define FLAME_Y      0x4985ecu
#define FLAME_X      0x4985f0u
#define TRUNK_PATH   0x4985fcu   /* path and reach: they bend the trunk */
#define TRUNK_BEND   0x4985f4u
#define TRUNK_ANGLE  0x4985f8u
#define TRUNK_Y      0x498618u
#define TRUNK_X      0x49861cu
#define TAIL_ANGLE   0x498620u
#define TAIL_Y       0x498624u
#define TAIL_X       0x498628u
#define FAR_AWAY     0x49880au   /* word: it arrives, or it is a wreck */
#define WRECK_LEFT   0x49880cu   /* dword: the wreck's frames */
#define DEPTH        0x498810u   /* dword: how far */
#define SMOKE        0x498814u   /* dwords: its smoke (SMOKE_*) */
#define FLASH_LEFT   0x498854u   /* dword */
#define FLAME_FRAME  0x4988e8u   /* dword: 0, 4 .. 0x14 */

/* The attacks: a word that says it is on, then words: the frame it stops (not
 * the waves), the frame its shots start, the frames left. */
#define FANS    0x4984d0u
#define SALVOS  0x498502u
#define MINES   0x498536u
#define WAVES   0x498550u

#define LIMBS 4
static uint32_t limb(uint32_t i) { return 0x49862cu + 0x78u * i; }

/* ---- health ------------------------------------------------------------------------------------- */

/* 0x42ce28: by the health left, its smoke, speed and fire delays; after 0x20d0
 * frames it hurries on its own. */
static void health(void)
{
    health_smoke(BOSS3_HEALTH, SMOKE, place_at(BOSS3_POS_X, BOSS3_POS_Y));
    const uint16_t stage = health_stage(BOSS3_HEALTH, BOSS3_STAGE + 2, 7);
    wr16(BOSS3_STAGE, stage);

    static const fire_delay k_delays[6] = {
        {0x4984b4, 0x4984b8, {5, 5, 0xa, 0x14}, 0x19},
        {0x4984b6, 0x4984bc, {0xc8, 0xc8, 0xc8, 0xc8}, 0xfa},
        {0x4984ca, 0x4984cc, {0, 0x64, 0x96, 0x96}, 0x190},
        {0x4984fc, 0x4984fe, {0, 0xc8, 0xc8, 0xc8}, 0x190},
        {0x498530, 0x498532, {0, 0xc8, 0xc8, 0xc8}, 0x190},
        {0x49854a, 0x49854c, {0xfa, 0xfa, 0xfa, 0xfa}, 0x190},
    };
    const uint32_t time = rd32(BOSS3_TIME);
    if (time < 0x20d0) {
        if (!rd16(KICK) && !rd16(FANS) && !rd16(SALVOS) && !rd16(MINES) && rd32(BOSS3_SPEED_TARGET) == rd32(BOSS3_SPEED) && stage < 8) {
            wr32(BOSS3_SPEED_TARGET, stage >= 4 ? 0x50000 : stage >= 1 ? 0x60000 : 0x70000);
            wr32(BOSS3_SPEED_STEP, 0x200);
        }
        delays_at(k_delays, 6, stage);
        return;
    }
    if (time == 0x20d0) {
        wr32(BOSS3_SPEED_TARGET, 0x60000);
        wr32(BOSS3_SPEED_STEP, 0x80);
    }
    if (time & 7) return;
    delays_shorten(k_delays, 6);
    const uint32_t n = (time - 0x20d0) / 0x1a4;
    if (n > 2) return;
    wr32(0x4984e0u, rd32(0x4984e8u + 4 * n));                       /* the fans' size and delay, */
    wr16(0x4984e4u, rd16(0x4984f4u + 2 * n));
    wr32(0x498514u, rd32(0x49851cu + 4 * n));                       /* the salvos' speed and delay, */
    wr16(0x498518u, rd16(0x498528u + 2 * n));
    wr16(0x498558u, rd16(0x49855cu + 2 * n));                       /* the waves' size and delay */
    wr16(0x49855au, rd16(0x498562u + 2 * n));
}

/* ---- moving ------------------------------------------------------------------------------------- */

/* 0x42d1a0: the next phase, never during an attack. */
static void phase(void)
{
    add32_at(BOSS3_PHASE_LEFT, 0u - phase_pace(rd16(BOSS3_STAGE)));
    if ((int32_t)rd32(BOSS3_PHASE_LEFT) <= 0 && !rd16(KICK) && !rd16(WAVES) && !rd16(FANS) && !rd16(SALVOS) && !rd16(MINES)) {
        const uint32_t next = rd32(BOSS3_PHASE_LIST);
        wr32(BOSS3_PHASE_LEFT, rd32(next));
        wr32(BOSS3_PHASE_MODE, rd32(next + 4));
        wr32(BOSS3_PHASE_LIST, next + 8);
        wr16(BOSS3_PHASE_TIMER, 0xb4);
        wr32(TURN_STEP, 0x20000);
    }
    if (!rd16(BOSS3_PHASE_TIMER)) return;
    add16_at(BOSS3_PHASE_TIMER, -1);
    if (!rd16(BOSS3_PHASE_TIMER) && !rd16(WAVES)) wr32(TURN_STEP, 0x18000);
}

/* 0x42e1d1: it does not turn to where 0x73 to 0xf5 degrees are. */
static void turn(void)
{
    const uint32_t angle = turned(rd32(TURN), rd32(TURN_TO), rd32(TURN_STEP));
    if (angle <= 0x730000 || angle >= 0xf50000) wr32(TURN, angle);
}

/* 0x42e61e: the limbs and then the trunk take the next of five paths. */
static void limbs_move(uint32_t paths, uint32_t step)
{
    for (uint32_t i = 0; i < LIMBS; i++) limb_move(limb(i) + LIMB_PATH, rd32(paths + 4 * i), step);
    limb_move(TRUNK_PATH, rd32(paths + 4 * LIMBS), step);
}
static void limbs_rest(void) { limbs_move(0x498574u, 0x200); }      /* 0x42e60f */

/* 0x42e241, 0x42e495 */
static void limbs_follow(void)
{
    limb_reach(TRUNK_PATH);
    for (uint32_t i = 0; i < LIMBS; i++) limb_reach(limb(i) + LIMB_PATH);
    limb_follow(TRUNK_PATH, TRUNK_BEND, 0);
    for (uint32_t i = 0; i < LIMBS; i++) limb_follow(limb(i) + LIMB_PATH, limb(i) + LIMB_UPPER_PATH, limb(i) + LIMB_LOWER_PATH);
}

static uint32_t facing(uint32_t angle) { return degrees(rd32(TURNED) + rd32(TURN) + angle); }
/* Behind the head, after n/16 of its turn. */
static uint32_t trailing(uint32_t n)
{
    const uint32_t a = rd32(TURN), t = (int32_t)a > 0xb40000 ? a - CIRCLE : a;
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
    const uint32_t trunk = degrees(rd32(TURNED) + trailing(9) + rd32(TRUNK_BEND)), tail = degrees(rd32(TURNED) + trailing(6));
    wr32(TRUNK_ANGLE, trunk);
    put_place(TRUNK_X, TRUNK_Y, from_far(head, trunk, (radius){0x1e, 0x24}, near));
    wr32(TAIL_ANGLE, tail);
    put_place(TAIL_X, TAIL_Y, from_far(head, tail, (radius){0x96, 0xb4}, near));
    for (uint32_t i = 0; i < LIMBS; i++) {
        const uint32_t at = k_limbs[i].shoulder + (k_limbs[i].on_trunk ? trunk + QUARTER : rd32(TURN));
        limb_places(limb(i), head, degrees(rd32(TURNED) + at), k_limbs[i].r, near);
    }
}

/* 0x42e6d3: that, and its muzzle, its flame and the six points for the hit
 * tests. */
static void places_near(void)
{
    const place head = place_at(BOSS3_POS_X, BOSS3_POS_Y);
    put_place(MUZZLE_X, MUZZLE_Y, from_far(head, facing(0x10e0000), (radius){0x3c, 0x48}, NEAR));
    put_place(FLAME_X, FLAME_Y, from_far(head, degrees(rd32(TURNED) + trailing(5)), (radius){0xfa, 0x12c}, NEAR));
    places(head, NEAR);
    for (uint32_t i = 0; i < 6; i++) {
        const uint32_t k = 0x498434u + 0xc * i, to = 0x49847cu + 4 * i;
        const place w = way(degrees(rd32(TURNED) + rd32(TRUNK_ANGLE) + rd32(k)), rd32(k + 4), rd32(k + 8));
        wr16(to, (uint16_t)((w.x + rd32(TRUNK_X)) >> 16));
        wr16(to + 2, (uint16_t)((rd32(TRUNK_Y) - w.y) >> 16));
    }
}

/* ---- which attack --------------------------------------------------------------------------------- */

static bool attacks(uint32_t but)                                   /* one is on, but for this one */
{
    static const uint32_t all[4] = {FANS, SALVOS, MINES, WAVES};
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
        {FANS, 0xffff, 0x4984ce, 0x9e, 0x50, 0xbe, 0x4984d8, 0x498588},
        {SALVOS, 0xd, 0x498500, 0xcc, 0x6f, 0xec, 0x49850c, 0x49859c},
        {MINES, 0xa, 0x498534, 0x116, 0xc2, 0x136, 0x498540, 0x4985b0},
    };
    wr32(TO_PLAYER, degrees(angle_to_player(BOSS3_POS_X, 0x42e1b4u) + 0x5a0000u));
    const uint32_t mode = rd32(BOSS3_PHASE_MODE);
    wr32(TURN_TO, mode ? rd32(TO_PLAYER) : 0);
    if (mode != 4) return;
    for (unsigned i = 0; i < 3; i++) {
        const uint32_t a = k[i].attack;
        if (k[i].below != 0xffff && rd16(BOSS3_STAGE) >= k[i].below) continue;
        if (rd16(BOSS3_PHASE_TIMER) || rd16(KICK) || attacks(a) || !due(k[i].left, k[i].left - 2)) continue;
        wr16(a, 1);
        wr16(a + 2, k[i].stop);
        wr16(a + 4, k[i].from);
        wr16(a + 6, k[i].frames);
        wr32(k[i].speed, rd32(BOSS3_SPEED_TARGET));
        limbs_move(k[i].paths, 0x800);
    }
    if (!attacks(0) && due(0x4984c2u, 0x4984c0u)) {
        wr16(KICK, 0x14a);                                          /* it throws itself at the player */
        boss3_kick(degrees(rd32(TURN_TO) - 0x5a0000u), (rd32(0x497b3cu) << 9) / 0x4e20);
    }
    if (!attacks(WAVES) && !rd16(KICK) && due(0x49854eu, 0x49854cu)) {
        wr16(WAVES, 1);
        wr16(WAVES + 4, 0x154);
        wr16(WAVES + 2, 0x12c);
        wr32(TURN_STEP, 0x30000);
    }
}

/* ---- the attacks ------------------------------------------------------------------------------------ */

/* One it stops for; `shots` from its start on, counted at `count`. True on the
 * frames it shoots. */
static bool halts(uint32_t a, uint32_t speed, uint32_t count, uint16_t shots, uint32_t left, uint32_t every)
{
    const attack_step step = attack(a, a + 6, a + 4);
    if (step == ENDS) {
        wr16(count, 0);
        wr32(BOSS3_SPEED_TARGET, rd32(speed));
        wr32(BOSS3_SPEED_STEP, 0x600);
        limbs_rest();
        return false;
    }
    if (rd16(a) && rd16(a + 6) == rd16(a + 2)) {
        wr32(BOSS3_SPEED_TARGET, 0);
        wr32(BOSS3_SPEED_STEP, 0u - (rd32(speed) >> 6));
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
    start_object28((uint32_t)((int32_t)rd32(MUZZLE_X) >> 2), (uint32_t)((int32_t)rd32(MUZZLE_Y) >> 2), 0, w18, angle_index(facing(angle)));
}

/* 0x42d55f: five times five waves ahead. */
static void fans(void)
{
    if (!halts(FANS, 0x4984d8, 0x4984dc, 5, 0x4984fa, 0x4984e4)) return;
    for (uint32_t i = 0; i < 5; i++) wave(0xffc80000u + 0x1c0000u * i, rd16(0x4984e0u), 0xc, 0x1000);
    cue_add(0x4bc85e, 0);
    sound(0x447ced, 0x3e8);
    add16_at(0x4984dcu, -1);
}

/* 0x42d692: the long limbs at the player, both or none. */
static bool salvo(uint32_t hand, uint16_t angle)
{
    uint32_t dist;
    if (!sees(hand, hand + 4, 0x24000, 0x1c000, &dist)) return false;
    wr32(G_SHOT_SPEED, rd32(0x498514u));
    wr16(G_SHOT_STEP, 0xbc0);
    wr16(G_SHOT_PAIRS, 1);
    wr16(G_SHOT_ANGLE, angle);
    wr32(G_SHOT_EFFECT, 0);
    spawn_bullets(dist, 0x2c);
    return true;
}
static void salvos(void)
{
    if (!halts(SALVOS, 0x49850c, 0x498510, 5, 0x49852e, 0x498518)) return;
    if (salvo(limb(2) + LIMB_HAND, 0) && salvo(limb(3) + LIMB_HAND, 0x2f)) {
        cue_add(0x4bc89b, 0);
        sound(0x447c99, 0x3e8);
    }
    add16_at(0x498510u, -1);
}

/* 0x42d82d: hazards from the long limbs in turn. */
static void mines(void)
{
    static const hazard_kind k_hazard = {0x2c, 0xc, 0x140, 0xffff, 0x100, 0xc};
    if (!halts(MINES, 0x498540, 0x498544, 6, 0x498548, 0x498546)) return;
    cue_add(0x4bc8d2, 0);
    sound(0x447cc3, 0x3e8);
    const bool second = rd16(0x498544u) & 1;
    const uint32_t e = limb(second ? 3 : 2), hand = e + LIMB_HAND;
    hazard(&k_hazard, angle_index(degrees(rd32(TURNED) + rd32(e + LIMB_UPPER_ANGLE))), hand, hand + 4, second ? 0x42da77u : 0x42d98bu);
    const gun_flash k = {0x4b0564, hand + 2, hand + 6, -0x4f, -0x42, 0x9f, 0x85, 1};
    flash(&k);
    add16_at(0x498544u, -1);
}

/* 0x42dae0: eight waves ahead, each after a flash. */
static void waves(void)
{
    static const gun_flash k_flash = {0x4b0564, MUZZLE_X + 2, MUZZLE_Y + 2, -0x4f, -0x42, 0x9f, 0x85, 1};
    const uint32_t count = WAVES + 6, left = 0x498568, every = 0x49855a;
    switch (attack(WAVES, WAVES + 4, WAVES + 2)) {
    case ENDS:
        wr16(count, 0);
        wr32(TURN_STEP, 0x18000);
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
        wave(0, rd16(0x498558u), 0x10, 0x800);
        add16_at(count, -1);
    } else if (rd16(left) == rd16(0x49856au)) {
        flash(&k_flash);
        cue_add(0x4bc7a6, 0);
        sound(0x44779f, 0x3e8);
    }
}

/* 0x42dc3a: between the attacks, the short limbs together and the head. */
static void guns(void)
{
    static const gun k_limb = {RANGE, 0x280000, 0, 0x28, 2, 0x500, 0}, k_head = {RANGE, 0x280000, 2, 0x1c, 7, 0x600, 0x4984be};
    if (attacks(0)) return;
    if (due(0x4984bau, 0x4984b8u))
        for (uint32_t i = 0; i < 2; i++)
            if (gun_fires(&k_limb, limb(i) + LIMB_HAND, limb(i) + LIMB_HAND + 4, 0x24000, 0x1c000)) sound(0x447c6f, 0x370);
    if (gun_fires(&k_head, BOSS3_POS_X, BOSS3_POS_Y, 0x2c000, 0x24000)) {
        cue_add(0x4bc76f, 0);
        sound(0x447c6f, 0x3e8);
    }
}

/* ---- drawing ------------------------------------------------------------------------------------------ */

/* Its parts in the order they are drawn: where they are and their angle; their
 * pictures by state (plain, blinking, hit: a table and what it is relative to)
 * and from far away, twice as large; their shapes (reach: from far away). */
typedef enum { TAIL, LONG_UPPER, TRUNK, SHORT, HEAD } part_kind;
static const struct { uint32_t x, y, angle; part_kind kind; uint32_t pictures, base, distant; } k_parts[11] = {
    {TAIL_X, TAIL_Y, TAIL_ANGLE, TAIL, 0x498888, 0x52d90d, 0x550477},
    {0x4987a8, 0x4987ac, 0x4987da, LONG_UPPER, 0x498894, 0x51e30d, 0x53e0f7},
    {0x498730, 0x498734, 0x498762, LONG_UPPER, 0x498894, 0x51e30d, 0x53e0f7},
    {TRUNK_X, TRUNK_Y, TRUNK_ANGLE, TRUNK, 0x49887c, 0x524d0d, 0x545177},
    {0x4987b8, 0x4987bc, 0x4987e6, SHORT, 0x4988a0, 0x520a0d, 0x540c77},
    {0x498740, 0x498744, 0x49876e, SHORT, 0x4988ac, 0x522b8d, 0x542ef7},
    {0x498640, 0x498644, 0x498672, SHORT, 0x4988b8, 0x517f4d, 0x537977},
    {0x4986b8, 0x4986bc, 0x4986ea, SHORT, 0x4988d0, 0x51c18d, 0x539bf7},
    {0x498650, 0x498654, 0x49867e, SHORT, 0x4988c4, 0x51a0cd, 0x53be77},
    {0x4986c8, 0x4986cc, 0x4986f6, SHORT, 0x4988dc, 0x51a0cd, 0x53be77},
    {0, 0, 0, HEAD, 0x498870, 0x51618d, 0x535a77},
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
    const uint32_t state = picture_state(0x498850u, FLASH_LEFT, BOSS3_STAGE + 2);
    uint32_t frame = rd32(FLAME_FRAME) + 4;
    if (frame == 0x18) frame = 0;
    wr32(FLAME_FRAME, frame);
    sprite_remap(8, rd32(0x4988ecu + frame) + rd32(G_ARENA_BASE), (uint16_t)((rd32(FLAME_X) - 0x170000u) >> 16),
                 (uint16_t)((rd32(FLAME_Y) - 0x108000u) >> 16), 0x2e, 0x21);
    for (unsigned i = 0; i < 11; i++) {
        const bool head = k_parts[i].kind == HEAD;
        draw_part(&k_shapes[k_parts[i].kind], rd32(k_parts[i].pictures + state) + k_parts[i].base,
                  head ? place_at(BOSS3_POS_X, BOSS3_POS_Y) : place_at(k_parts[i].x, k_parts[i].y),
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
    const uint32_t depth = rd32(DEPTH), scroll = (uint32_t)rd16(G_SCROLL_X) << 15;
    limbs_follow();
    places(place_at(BOSS3_ORIGIN_X, BOSS3_ORIGIN_Y), nearness(depth, 0x8000));
    wr32(0x46ff84u, scroll);
    for (unsigned i = 0; i < 11; i++) {
        const bool head = k_parts[i].kind == HEAD;
        place p = head ? place_at(BOSS3_ORIGIN_X, BOSS3_ORIGIN_Y) : place_at(k_parts[i].x, k_parts[i].y);
        p.x -= scroll;
        draw_part(&k_shapes[k_parts[i].kind], k_parts[i].distant, p, head ? facing(0) : degrees(rd32(k_parts[i].angle) + QUARTER), depth);
    }
}

/* 0x42bf92: it arrives. */
static void arrive(void)
{
    if (!rd16(FAR_AWAY) || rd32(WRECK_LEFT)) return;
    if (!rd32(DEPTH)) {                                             /* it is here */
        add32_at(BOSS3_ORIGIN_X, 0u - ((uint32_t)rd16(G_SCROLL_X) << 15));
        wr16(FAR_AWAY, 0);
        limbs_move(0x498574u, 0x3e8);
        return;
    }
    const int32_t depth = (int32_t)rd32(DEPTH) - 0x8c;
    wr32(DEPTH, depth < 0 ? 0 : (uint32_t)depth);
    if (depth == 0x3a88) limbs_move(0x4985d8u, 0x4b0);
    draw_far();
}

/* Boss3_Step (0x42bee4) */
HAND_FN(42bee4)
{
    const entry_regs saved = entry_regs_save();
    if (rd16(BOSS3_HEALTH)) arrive();
    if (rd16(BOSS3_HEALTH) && !rd16(FAR_AWAY)) {
        add32_at(BOSS3_TIME, 1);
        health();
        phase();
        boss_path(BOSS3_PATH, rd32(BOSS3_PATH_SCALE), BOSS3_SPEED, BOSS3_ORIGIN_X, BOSS3_POS_X);
        step_to(BOSS3_SPEED);
        step_to(BOSS3_PATH_SCALE);
        if (rd16(KICK)) add16_at(KICK, -1);
        shakes(0x4984c6, 0x52c9d6, BOSS3_POS_X);
        wr32(TURNED, twists(0x4984c8, 0x52cd5e, 0));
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
        if (rd32(FLASH_LEFT)) add32_at(FLASH_LEFT, 0u - 4);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* Boss3_Wreck (0x42bf36): far below, until its frames are over: the screen
 * shakes. */
HAND_FN(42bf36)
{
    const entry_regs saved = entry_regs_save();
    if (rd16(FAR_AWAY) && rd32(WRECK_LEFT)) {
        add32_at(WRECK_LEFT, 0u - 1);
        if (rd32(WRECK_LEFT)) {
            add32_at(BOSS3_ORIGIN_Y, landscape_step());
            draw_far();
        } else {
            static const uint16_t k_shake[4] = {0x3c, 2, 2, 1};
            for (uint32_t i = 0; i < 4; i++) wr16(0x4b1f8cu + 2 * i, k_shake[i]);
        }
    }
    entry_regs_restore(&saved);
    x86_ret();
}
