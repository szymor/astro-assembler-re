/*
 * The big enemies (stage C, docs/plan.md), in plain C: what they do every
 * frame. The boss of level 1 is one, and level 4 has two. Their hits and
 * wrecks are in bosses.c, their set-up in waves.c.
 *
 * A big enemy is a snake of ten parts. Only its head moves, along paths of
 * (frames, turn) pairs or after the player; it keeps a trail of where the head
 * was, 6 bytes a step (x, y in half pixels, the angle), and each part is
 * drawn at its own place on the trail. More steps a frame = faster.
 * Records of 0x5a4 bytes after 0x52b2bc, 0x497908 of them live:
 *   +0  word  health, +2 a damage stage's worth
 *   +4  word  steps left on paths, +6 then after the player
 *   +8  dword x, +c y of the head (1/32768 pixels; y in 320x240 rows)
 *   +10 word  its angle (8 units to the degree), +12 turned by this a step
 *   +14 word  steps left of the path's point, +16 dword its place in it
 *   +1a word  the rays' count-down, +46 frames between them
 *   +1c word  frames before its guns begin to speed up
 *   +1e, +2a, +32, +3a words: the animations (offset, limit), with
 *   +22, +26, +2e, +36, +3e dwords: the parts' picture lists
 *   +42 dword ten words: the parts' offsets in the trail
 *   +48 ten flinches of 0xa bytes: (hits), frames before it, the list of
 *             picture states, how much of it is left
 *   +ac word  bits: 1 faster, 2 fires rays; +ae its age
 *   +b0 the trail
 *   +59c word the first gun's delay, +59e counting; +5a0, +5a2 the second's
 */
#include "core.h"
#include "effects.h"
#include "render.h"

#define G_BIG        0x497908u   /* words: how many are live, */
#define G_BIG_STAGE  0x49790au   /* where the section is, */
#define G_LAST_PATH  0x49790cu   /* the path last taken, */
#define G_RANGE      0x497910u   /* dword: divides the players' distance, */
#define G_RAY_KIND   0x497914u   /* words: the rays' kind, */
#define G_STEPS      0x497916u   /* the steps this frame, */
#define G_BLINK      0x497918u   /* 4 on the damage blink's frames, */
#define G_HEAD_DIST  0x49791cu   /* dword: the player's distance and */
#define G_HEAD_TURN  0x497920u   /* word: how far off the angle it is */
#define G_PATHS      0x497938u   /* dwords: eight paths, then the one it leaves the player by */
#define G_PART       0x46ff74u   /* dword: the flinch of the part being drawn */
#define G_LEFT       0x46ffa4u   /* word */
#define G_NEXT_SCRIPT 0x4b1f64u
#define G_LEVEL      0x4c1d98u

#define G_SHOT_SPEED 0x46ffc4u   /* dword */
#define G_SHOT_MIN   0x470ff4u   /* words: its limits */
#define G_SHOT_MAX   0x470ff6u
#define G_SHOT_STEP  0x46ff40u   /* words: the bullet spawner's inputs */
#define G_SHOT_PAIRS 0x46ff42u
#define G_SHOT_ANGLE 0x46ff44u
#define G_SHOT_EFFECT 0x46ff84u  /* dword */

#define RECORD  0x5a4u
#define BEFORE  0x52b2bcu
#define TRAIL   0xb0u
#define TRAIL_LEN 0x4ecu
#define CIRCLE  0xb40

static int32_t s16(uint32_t at) { return (int16_t)rd16(at); }
static void add16_at(uint32_t at, int n) { wr16(at, (uint16_t)(rd16(at) + n)); }
static int32_t high(int32_t v) { return (int32_t)(((int64_t)v * 0x6aaaaaab) >> 32); }   /* * 5/12 */

/* ---- the head ------------------------------------------------------------------------------- */

static uint32_t path_point(uint32_t e, uint32_t path)
{
    wr16(e + 0x14, rd16(path));
    wr16(e + 0x12, rd16(path + 2));
    return path + 4;
}

/* 0x427312 (helpers.h): one of eight paths (never the last one taken) that
 * does not begin off a side the player is near. */
uint32_t big_enemy_path(uint32_t e)
{
    uint32_t path;
    do {
        const uint16_t n = (uint16_t)(rd16(G_RANDOM_SEED) + rd16(G_GAME_TIME));
        wr16(e + 4, (uint16_t)(((n & 0xf) << 8) + 0x251c));
        wr16(e + 6, (uint16_t)(((n >> 3 & 0xf) << 7) + 0x7d0));
        uint16_t pick = rd16(G_RANDOM_SEED);
        for (;;) {
            if ((++pick & 7) == rd16(G_LAST_PATH)) continue;
            wr16(G_LAST_PATH, pick & 7);
            path = rd32(G_PATHS + 4u * (pick & 7)) + rd32(G_ARENA_BASE);
            wr32(e + 8, rd32(path));
            wr32(e + 0xc, rd32(path + 4));
            const int16_t x = (int16_t)(rd32(path) >> 15), y = (int16_t)(rd32(path + 4) >> 15);
            pick_nearer_player((uint16_t)y, (uint16_t)x);
            const int32_t px = s16(G_TARGET_X), py = s16(G_TARGET_Y);
            if ((y < 0 && py < 0x54) || (y >= 0x190 && py > 0x108)) continue;
            if ((x < 0 && px < 0x58) || (x >= 0x280 && px > 0x1e8)) continue;
            break;
        }
        wr16(e + 0x10, rd16(path + 8));
        path += 0xa;
    } while (rd16(path) == 0xffff);
    return path_point(e, path);
}

/* 0x4273e3: the path's next point, or the next path. */
static uint32_t next_point(uint32_t e, uint32_t path)
{
    return rd16(path) == 0xffff ? big_enemy_path(e) : path_point(e, path);
}

/* 0x427443: how far the head is turned from the direction to (x, y). */
static int16_t turn_to(uint32_t e, uint16_t x, uint16_t y)
{
    const int16_t dx = (int16_t)(((x + 0x20) << 5) - (rd32(e + 8) >> 10));
    const int16_t dy = (int16_t)((high((int32_t)rd32(e + 0xc)) >> 9) - ((y + 0x24) << 5));
    WR_REG(R_ECX, 4, (uint32_t)(int32_t)dx);
    WR_REG(R_EDX, 4, (uint32_t)(int32_t)dy);
    core_call(f_42aab2, 0x427475u);
    const int16_t turn = (int16_t)(((uint16_t)EBX << 2) - rd16(e + 0x10));
    if (turn > CIRCLE / 2) return (int16_t)(turn - CIRCLE);
    return (int16_t)(turn < -CIRCLE / 2 ? turn + CIRCLE : turn);
}

/* 0x427400: after the player, up to a degree a step. Returns what the
 * original leaves in ESI and keeps as the path's place, which nothing reads
 * before the next path replaces it. */
static uint32_t follow_player(uint32_t e)
{
    pick_nearer_player((uint16_t)(high((int32_t)rd32(e + 0xc)) >> 14), (uint16_t)(rd32(e + 8) >> 15));
    const uint32_t player = rd32(0x470000u);
    WR_REG(R_ESI, 4, player);
    const int16_t turn = turn_to(e, rd16(player), rd16(player + 2));
    wr16(e + 0x12, (uint16_t)(turn > 8 ? 8 : turn < -8 ? -8 : turn));
    return ESI;
}

/* A count of steps runs down to 0. */
static uint16_t run_down(uint32_t at, uint16_t steps)
{
    add16_at(at, -steps);
    if (s16(at) < 0) wr16(at, 0);
    return rd16(at);
}

static void move(uint32_t e)
{
    const uint16_t steps = rd16(G_STEPS);
    uint32_t path = rd32(e + 0x16);
    copy_forward(e + TRAIL, e + TRAIL + 6u * steps, TRAIL_LEN - 6u * steps);
    for (uint32_t t = e + TRAIL + TRAIL_LEN - 6u * steps; t < e + TRAIL + TRAIL_LEN; t += 6) {
        const uint32_t angle = rd16(e + 0x10), table = rd32(G_ARENA_BASE) + angle;
        wr16(t + 4, (uint16_t)angle);
        wr32(e + 0xc, rd32(e + 0xc) - (uint32_t)(2 * s16(table + 0x1f4f74u)));
        wr32(e + 8, rd32(e + 8) + (uint32_t)(2 * s16(table + 0x1f4f76u)));
        wr16(t, (uint16_t)((rd32(e + 8) + 0x8000) >> 16));
        wr16(t + 2, (uint16_t)((high((int32_t)rd32(e + 0xc)) + 0x4000) >> 15));

        bool on_path = rd16(e + 4) != 0;
        if (!on_path && !run_down(e + 6, steps)) {                  /* enough of the player */
            wr16(e + 4, 0x7530);
            path = next_point(e, rd32(G_PATHS + 0x20) + rd32(G_ARENA_BASE));
            on_path = true;
        }
        if (on_path) {
            run_down(e + 4, steps);
            add16_at(e + 0x14, -1);
            if (!rd16(e + 0x14)) path = next_point(e, path);
        } else {
            path = follow_player(e);
        }
        int32_t turned = s16(e + 0x12) + s16(e + 0x10);
        if (turned < 0) turned += CIRCLE;
        if (turned >= CIRCLE) turned -= CIRCLE;
        wr16(e + 0x10, (uint16_t)turned);
    }
    wr32(e + 0x16, path);
}

/* ---- damage ------------------------------------------------------------------------------------ */

/* The steps a frame and the blink, by how much of its health is left. */
static void damage_stage(uint32_t e)
{
    const uint16_t per = rd16(e + 2);
    if (!per) rt_divide_error();
    const uint16_t stage = (uint16_t)(rd16(e) / per);
    const bool fast = rd16(e + 0xac) & 1;
    const uint16_t light = fast ? 6 : 5, middle = fast ? 4 : 3, heavy = fast ? 2 : 1;
    const uint16_t mask = stage >= light ? 0 : stage >= middle ? 0xf : stage >= heavy ? 6 : 4;
    wr16(G_BLINK, mask && !(rd16(e + 0xae) & mask) ? 4 : 0);
    wr16(G_STEPS, (uint16_t)(3 + fast + (stage < (fast ? heavy : middle))));
}

static uint32_t trail_at(uint32_t e, uint32_t part) { return e + TRAIL + rd16(rd32(e + 0x42) + 2 * part); }

static void smoke(uint32_t e)
{
    if (rd16(e + 0xae) & 0x1f) return;
    const uint16_t quarters = (uint16_t)(rd16(e) * 4u / rd16(e + 2));
    if (quarters >= 4) return;
    const puff_kind k = {0x2c, (uint16_t)(4 - quarters), 0, 2, 0, 0};
    const uint32_t p = trail_at(e, 8);
    puff(rd16(p), (uint16_t)(rd16(p + 2) * 0x3c), &k);
}

/* ---- the parts ------------------------------------------------------------------------------------ */

typedef struct { uint8_t half_w, half_h, w, h, pitch; uint8_t pictures, frame; } part_kind;
static void draw_part(uint32_t e, uint32_t part, uint32_t flinch, const part_kind *k)
{
    const uint32_t p = trail_at(e, part), r = e + flinch, list = rd32(e + k->pictures);
    wr32(0x4b3bb4u, (uint32_t)(s16(p) - k->half_w));
    wr32(0x4b3bb8u, (uint32_t)(s16(p + 2) - k->half_h));
    uint32_t state = rd16(G_BLINK);
    if (rd16(r + 8)) {
        if (rd16(r + 2)) add16_at(r + 2, -1);
        else {
            state = rd16(rd32(r + 4) + rd16(r + 8));
            add16_at(r + 8, -2);
        }
    }
    uint32_t picture = rd32(list + state) + rd32(G_ARENA_BASE);
    if (k->frame) picture += rd32(list + rd16(e + k->frame) + 0xc);
    wr32(0x4b3be8u, picture);
    wr32(0x4b3bd4u, k->w);
    wr32(0x4b3bdcu, k->w);
    wr32(0x4b3bd8u, k->h);
    wr32(0x4b3be0u, k->h);
    wr32(0x4b3be4u, k->pitch);
    wr32(0x4b3becu, 0);
    texture_centred(rd16(p + 4));
}

static void draw(uint32_t e)
{
    static const part_kind k_tail = {0x18, 0x14, 0x31, 0x29, 0x40, 0x22, 0x1e}, k_joint = {0x10, 0xd, 0x20, 0x1b, 0x40, 0x26, 0},
                           k_body = {0x1b, 0x16, 0x36, 0x2d, 0x40, 0x2e, 0x2a}, k_neck = {0x12, 0xf, 0x25, 0x1f, 0x40, 0x36, 0x32},
                           k_head = {0x1c, 0x17, 0x38, 0x2f, 0x80, 0x3e, 0x3a};
    if (rd16(e + 0xae) % (uint16_t)(9 - rd16(G_STEPS)) == 0) {
        static const uint8_t k_frames[4] = {0x1e, 0x2a, 0x32, 0x3a};
        for (unsigned i = 0; i < 4; i++) {
            const uint16_t next = (uint16_t)(rd16(e + k_frames[i]) + 4);
            wr16(e + k_frames[i], next < rd16(e + k_frames[i] + 2) ? next : 0);
        }
    }
    draw_part(e, 0, 0x48, &k_tail);
    for (uint32_t i = 0; i < 6; i++) draw_part(e, 1 + i, 0x52 + 0xa * i, &k_joint);
    wr32(G_PART, 0x8e);
    draw_part(e, 7, 0x8e, &k_body);
    draw_part(e, 8, 0xa2, &k_neck);
    draw_part(e, 9, 0x98, &k_head);
}

/* ---- the guns ------------------------------------------------------------------------------------- */

/* The two rays ahead from the neck, wider the further the player is. */
static void fire_rays(uint32_t e, uint32_t dist)
{
    const uint32_t far = (dist >> 20) + 1, width = far < 6 ? 6 : far > 8 ? 8 : far;
    wr16(G_SHOT_PAIRS, (uint16_t)width);
    const uint32_t p = trail_at(e, 8), shapes = 0x4b135cu + 8 * (width - 6);
    const uint32_t x = (uint32_t)(int32_t)(int16_t)(2 * rd16(p) - 5 + rd16(G_SCROLL_X)),
                   y = (uint32_t)(int32_t)(int16_t)(2 * rd16(p + 2) - 4);
    for (uint32_t i = 0; i < 2; i++) {
        WR_REG(R_EAX, 4, y);
        WR_REG(R_ECX, 4, x);
        WR_REG(R_EBX, 2, rd16(p + 4));
        WR_REG(R_EDX, 2, rd16(G_RAY_KIND));
        WR_REG(R_EDI, 4, rd32(shapes + 4 * i));
        core_call(f_41b944, i ? 0x4270bbu : 0x4270a7u);
    }
    cue_add(0x4bc6d7, 0);
    sound(0x447913, 0x3e8);
}

/* The rays, when it has them: volleys of five while the player is ahead and
 * not near. True when the neck's bullets may be fired instead. */
static bool rays(uint32_t e)
{
    const uint32_t p = trail_at(e, 8);
    uint32_t dist;
    const bool seen = player_distance((uint16_t)(2 * rd16(p + 2)), (uint16_t)(2 * rd16(p) + rd16(G_SCROLL_X)), &dist);
    wr32(G_HEAD_DIST, dist);
    if (!seen || dist < 0x280000) return false;
    int16_t off = turn_to(e, rd16(G_TARGET_X), rd16(G_TARGET_Y));
    if (off < 0) off = (int16_t)-off;
    wr16(G_HEAD_TURN, (uint16_t)off);
    if (dist >= 0x360000 && off <= 0x230) {
        const uint16_t left = rd16(e + 0x1a), every = rd16(e + 0x46);
        add16_at(e + 0x1a, -1);
        if (s16(e + 0x1a) >= 0) {
            if (!every) rt_divide_error();
            if (left % every == 0) fire_rays(e, dist);
            return false;
        }
        if (s16(e + 0x1a) <= -0x64) wr16(e + 0x1a, (uint16_t)(every * 6));
    }
    return off >= 0x230;
}

/* Bullets at the nearer player from a part: the distance sets their speed and
 * how fast the delay runs down. */
typedef struct { uint8_t part, most, type; uint16_t delay; uint32_t near; } gun;
static bool gun_fires(uint32_t e, const gun *g, uint32_t *dist)
{
    const uint32_t p = trail_at(e, g->part);
    if (!player_distance((uint16_t)(2 * rd16(p + 2) - 4), (uint16_t)(2 * rd16(p) - 5 + rd16(G_SCROLL_X)), dist)) return false;
    if (*dist < g->near || (g->part && !rd16(e + 4))) return false;      /* (the neck's: only on paths) */
    if (!rd32(G_RANGE)) rt_divide_error();
    const uint32_t q = *dist / rd32(G_RANGE);
    uint16_t speed = (uint16_t)q, step = speed;
    if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
    if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
    wr32(G_SHOT_SPEED, (q & 0xffff0000u) | speed);
    if (step < 1) step = 1;
    if (step > g->most) step = g->most;
    const int32_t left = s16(e + g->delay + 2);
    add16_at(e + g->delay + 2, -step);
    if (left > step) return false;
    wr16(e + g->delay + 2, rd16(e + g->delay));
    return true;
}
static void guns(uint32_t e)
{
    static const gun k_neck = {8, 0xc, 0x14, 0x59c, 0x2f0000}, k_tail = {0, 0xa, 0x10, 0x5a0, 0x4a0000};
    uint32_t dist;
    if ((!(rd16(e + 0xac) & 2) || rays(e)) && gun_fires(e, &k_neck, &dist)) {
        wr16(G_SHOT_STEP, 0x8c0);
        wr16(G_SHOT_PAIRS, 1);
        wr16(G_SHOT_ANGLE, 0);
        wr32(G_SHOT_EFFECT, 0);
        spawn_bullets(dist, k_neck.type);
        sound(0x44793d, 0x352);
    }
    wr16(G_SHOT_STEP, 0xa00);
    wr16(G_SHOT_PAIRS, 4);
    if (gun_fires(e, &k_tail, &dist)) {
        wr16(G_SHOT_ANGLE, 0);
        wr32(G_SHOT_EFFECT, 0);
        spawn_bullets(dist, k_tail.type);
        cue_add(0x4bc6a0, 0);
        sound(0x447913, 0x3ac);
    }
    if (s16(e + 0xae) >= s16(e + 0x1c) && !((rd16(e + 0xae) - rd16(e + 0x1c)) & 7)) {
        if (rd16(e + 0x59c) > 0x32) add16_at(e + 0x59c, -1);
        if (rd16(e + 0x5a0) > 0x64) add16_at(e + 0x5a0, -1);
    }
}

/* ---- the section -------------------------------------------------------------------------------- */

/* Core_GetLevelScript (0x408cf1) */
static uint32_t section_script(uint32_t section)
{
    const uint32_t level = rd32(0x4c1da4u + 4u * (rd32(G_LEVEL) - 1));
    return rd32(level + 4u * (section * 3u + rd32(0x556abcu)));
}

/* What follows them: the section's second script after the first group (two
 * together fire seldom; the one left over gets angry), the third after the
 * next. */
static void section(void)
{
    const uint16_t stage = rd16(G_BIG_STAGE), live = rd16(G_BIG);
    if (!stage) return;
    if (stage == 1) {
        if (live == 2)
            for (uint32_t e = BEFORE + RECORD; e <= BEFORE + 2 * RECORD; e += RECORD) {
                wr16(e + 0x59c, 0x190);
                wr16(e + 0x5a0, 0x3e8);
            }
        else if (!live) wr32(G_NEXT_SCRIPT, section_script(1));
        else return;
        add16_at(G_BIG_STAGE, 1);
        return;
    }
    if (stage == 2 && live == 1) {
        uint32_t e = BEFORE;
        do e += RECORD; while (!rd16(e));
        wr16(e + 0xac, 3);
        if (rd16(e + 0x59c) > 0xc8) wr16(e + 0x59c, 0xc8);
        if (rd16(e + 0x5a0) > 0x15e) wr16(e + 0x5a0, 0x15e);
        add16_at(G_BIG_STAGE, 1);
        return;
    }
    if (live || (stage == 2 && rd32(G_NEXT_SCRIPT) == section_script(1))) return;
    wr32(G_NEXT_SCRIPT, section_script(2));
    wr16(G_BIG_STAGE, 0);
}

/* BigEnemies_Step (0x4267ce) */
HAND_FN(4267ce)
{
    const entry_regs saved = entry_regs_save();
#ifdef RT_DIFF
    /* The distance's upper half is a left-over register when the neck is off
     * the screen; nothing reads it then. */
    static bool told;
    if (!told) rt_diff_add_scratch(G_HEAD_DIST + 2, G_HEAD_DIST + 4);
    told = true;
#endif
    section();
    uint32_t e = BEFORE;
    if (rd16(G_BIG)) {
        wr16(G_LEFT, rd16(G_BIG));
        do {
            do e += RECORD; while (!rd16(e));
            damage_stage(e);
            smoke(e);
            add16_at(e + 0xae, 1);
            move(e);
            draw(e);
            guns(e);
            add16_at(G_LEFT, -1);
        } while (rd16(G_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}
