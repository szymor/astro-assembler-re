/*
 * The big enemies (stage C, docs/plan.md), in plain C: what they do every
 * frame. The boss of level 1 is one, and level 4 has two. Their hits and
 * wrecks are in bosses.c, their set-up in waves.c.
 *
 * A big enemy is a snake of ten parts. Only its head moves, along paths of
 * (frames, turn) pairs or after the player; it keeps a trail of where the head
 * was, 6 bytes a step (x, y in half pixels, the angle), and each part is
 * drawn at its own place on the trail. More steps a frame = faster.
 * Its record is big_enemy_record (state.h).
 */
#include "core.h"
#include "effects.h"
#include "render.h"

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

#define CIRCLE  0xb40

static int32_t s16(uint32_t at) { return (int16_t)rd16(at); }
static void add16_at(uint32_t at, int n) { wr16(at, (uint16_t)(rd16(at) + n)); }
static int32_t high(int32_t v) { return (int32_t)(((int64_t)v * 0x6aaaaaab) >> 32); }   /* * 5/12 */

/* ---- the head ------------------------------------------------------------------------------- */

static uint32_t path_point(uint32_t e, uint32_t path)
{
    SET(big_enemy_record, e, point_left, rd16(path));
    SET(big_enemy_record, e, turn, rd16(path + 2));
    return path + 4;
}

/* 0x427312 (helpers.h): one of eight paths (never the last one taken) that
 * does not begin off a side the player is near. */
uint32_t big_enemy_path(uint32_t e)
{
    uint32_t path;
    do {
        const uint16_t n = (uint16_t)(rd16(G_RANDOM_SEED) + rd16(G_GAME_TIME));
        SET(big_enemy_record, e, path_steps, (uint16_t)(((n & 0xf) << 8) + 0x251c));
        SET(big_enemy_record, e, follow_steps, (uint16_t)(((n >> 3 & 0xf) << 7) + 0x7d0));
        uint16_t pick = rd16(G_RANDOM_SEED);
        for (;;) {
            if ((++pick & 7) == rd16(G_LAST_PATH)) continue;
            wr16(G_LAST_PATH, pick & 7);
            path = rd32(G_PATHS + 4u * (pick & 7)) + rd32(G_ARENA_BASE);
            SET(big_enemy_record, e, x, rd32(path));
            SET(big_enemy_record, e, y, rd32(path + 4));
            const int16_t x = (int16_t)(rd32(path) >> 15), y = (int16_t)(rd32(path + 4) >> 15);
            pick_nearer_player((uint16_t)y, (uint16_t)x);
            const int32_t px = s16(G_TARGET_X), py = s16(G_TARGET_Y);
            if ((y < 0 && py < 0x54) || (y >= 0x190 && py > 0x108)) continue;
            if ((x < 0 && px < 0x58) || (x >= 0x280 && px > 0x1e8)) continue;
            break;
        }
        SET(big_enemy_record, e, angle, rd16(path + 8));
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
    const int16_t dx = (int16_t)(((x + 0x20) << 5) - (GET(big_enemy_record, e, x) >> 10));
    const int16_t dy = (int16_t)((high((int32_t)GET(big_enemy_record, e, y)) >> 9) - ((y + 0x24) << 5));
    WR_REG(R_ECX, 4, (uint32_t)(int32_t)dx);
    WR_REG(R_EDX, 4, (uint32_t)(int32_t)dy);
    core_call(f_42aab2, 0x427475u);
    const int16_t turn = (int16_t)(((uint16_t)EBX << 2) - GET(big_enemy_record, e, angle));
    if (turn > CIRCLE / 2) return (int16_t)(turn - CIRCLE);
    return (int16_t)(turn < -CIRCLE / 2 ? turn + CIRCLE : turn);
}

/* 0x427400: after the player, up to a degree a step. Returns what the
 * original leaves in ESI and keeps as the path's place, which nothing reads
 * before the next path replaces it. */
static uint32_t follow_player(uint32_t e)
{
    pick_nearer_player((uint16_t)(high((int32_t)GET(big_enemy_record, e, y)) >> 14), (uint16_t)(GET(big_enemy_record, e, x) >> 15));
    const uint32_t player = rd32(0x470000u);
    WR_REG(R_ESI, 4, player);
    const int16_t turn = turn_to(e, rd16(player), rd16(player + 2));
    SET(big_enemy_record, e, turn, (uint16_t)(turn > 8 ? 8 : turn < -8 ? -8 : turn));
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
    uint32_t path = GET(big_enemy_record, e, path);
    const uint32_t trail = AT(big_enemy_record, e, trail), end = AT(big_enemy_record, e, trail[210]);
    const uint32_t gone = (uint32_t)sizeof(trail_point) * steps;
    copy_forward(trail, trail + gone, end - trail - gone);
    for (uint32_t t = end - gone; t < end; t += sizeof(trail_point)) {
        const uint32_t angle = GET(big_enemy_record, e, angle), table = rd32(G_ARENA_BASE) + angle;
        SET(trail_point, t, angle, (uint16_t)angle);
        SET(big_enemy_record, e, y, GET(big_enemy_record, e, y) - (uint32_t)(2 * s16(table + 0x1f4f74u)));
        SET(big_enemy_record, e, x, GET(big_enemy_record, e, x) + (uint32_t)(2 * s16(table + 0x1f4f76u)));
        SET(trail_point, t, x, (uint16_t)((GET(big_enemy_record, e, x) + 0x8000) >> 16));
        SET(trail_point, t, y, (uint16_t)((high((int32_t)GET(big_enemy_record, e, y)) + 0x4000) >> 15));

        bool on_path = GET(big_enemy_record, e, path_steps) != 0;
        if (!on_path && !run_down(AT(big_enemy_record, e, follow_steps), steps)) {     /* enough of the player */
            SET(big_enemy_record, e, path_steps, 0x7530);
            path = next_point(e, rd32(G_PATHS + 0x20) + rd32(G_ARENA_BASE));
            on_path = true;
        }
        if (on_path) {
            run_down(AT(big_enemy_record, e, path_steps), steps);
            add16_at(AT(big_enemy_record, e, point_left), -1);
            if (!GET(big_enemy_record, e, point_left)) path = next_point(e, path);
        } else {
            path = follow_player(e);
        }
        int32_t turned = s16(AT(big_enemy_record, e, turn)) + s16(AT(big_enemy_record, e, angle));
        if (turned < 0) turned += CIRCLE;
        if (turned >= CIRCLE) turned -= CIRCLE;
        SET(big_enemy_record, e, angle, (uint16_t)turned);
    }
    SET(big_enemy_record, e, path, path);
}

/* ---- damage ------------------------------------------------------------------------------------ */

/* The steps a frame and the blink, by how much of its health is left. */
static void damage_stage(uint32_t e)
{
    const uint16_t per = GET(big_enemy_record, e, stage_health);
    if (!per) rt_divide_error();
    const uint16_t stage = (uint16_t)(GET(big_enemy_record, e, health) / per);
    const bool fast = GET(big_enemy_record, e, flags) & 1;
    const uint16_t light = fast ? 6 : 5, middle = fast ? 4 : 3, heavy = fast ? 2 : 1;
    const uint16_t mask = stage >= light ? 0 : stage >= middle ? 0xf : stage >= heavy ? 6 : 4;
    wr16(G_BLINK, mask && !(GET(big_enemy_record, e, age) & mask) ? 4 : 0);
    wr16(G_STEPS, (uint16_t)(3 + fast + (stage < (fast ? heavy : middle))));
}

static uint32_t trail_at(uint32_t e, uint32_t part) { return AT(big_enemy_record, e, trail) + rd16(GET(big_enemy_record, e, places) + 2 * part); }

static void smoke(uint32_t e)
{
    if (GET(big_enemy_record, e, age) & 0x1f) return;
    const uint16_t quarters = (uint16_t)(GET(big_enemy_record, e, health) * 4u / GET(big_enemy_record, e, stage_health));
    if (quarters >= 4) return;
    const puff_kind k = {0x2c, (uint16_t)(4 - quarters), 0, 2, 0, 0};
    const uint32_t p = trail_at(e, 8);
    puff(GET(trail_point, p, x), (uint16_t)(GET(trail_point, p, y) * 0x3c), &k);
}

/* ---- the parts ------------------------------------------------------------------------------------ */

typedef struct { uint8_t half_w, half_h, w, h, pitch; uint8_t pictures, frame; } part_kind;
static void draw_part(uint32_t e, uint32_t part, uint32_t flinch, const part_kind *k)
{
    const uint32_t p = trail_at(e, part), r = e + flinch, list = rd32(e + k->pictures);
    wr32(0x4b3bb4u, (uint32_t)(s16(p) - k->half_w));
    wr32(0x4b3bb8u, (uint32_t)(s16(AT(trail_point, p, y)) - k->half_h));
    uint32_t state = rd16(G_BLINK);
    if (GET(part_flinch, r, left)) {
        if (GET(part_flinch, r, wait)) add16_at(AT(part_flinch, r, wait), -1);
        else {
            state = rd16(GET(part_flinch, r, states) + GET(part_flinch, r, left));
            add16_at(AT(part_flinch, r, left), -2);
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
    texture_centred(GET(trail_point, p, angle));
}

static void draw(uint32_t e)
{
    static const part_kind k_tail = {0x18, 0x14, 0x31, 0x29, 0x40, offsetof(big_enemy_record, tail_pictures), offsetof(big_enemy_record, tail_frame)},
                           k_joint = {0x10, 0xd, 0x20, 0x1b, 0x40, offsetof(big_enemy_record, joint_pictures), 0},
                           k_body = {0x1b, 0x16, 0x36, 0x2d, 0x40, offsetof(big_enemy_record, body_pictures), offsetof(big_enemy_record, body_frame)},
                           k_neck = {0x12, 0xf, 0x25, 0x1f, 0x40, offsetof(big_enemy_record, neck_pictures), offsetof(big_enemy_record, neck_frame)},
                           k_head = {0x1c, 0x17, 0x38, 0x2f, 0x80, offsetof(big_enemy_record, head_pictures), offsetof(big_enemy_record, head_frame)};
    if (GET(big_enemy_record, e, age) % (uint16_t)(9 - rd16(G_STEPS)) == 0) {
        static const uint8_t k_frames[4] = {
            offsetof(big_enemy_record, tail_frame), offsetof(big_enemy_record, body_frame),
            offsetof(big_enemy_record, neck_frame), offsetof(big_enemy_record, head_frame)};
        for (unsigned i = 0; i < 4; i++) {
            const uint16_t next = (uint16_t)(rd16(e + k_frames[i]) + 4);
            wr16(e + k_frames[i], next < rd16(e + k_frames[i] + 2) ? next : 0);
        }
    }
    draw_part(e, 0, BIG_FLINCH(0), &k_tail);
    for (uint32_t i = 0; i < 6; i++) draw_part(e, 1 + i, BIG_FLINCH(1 + i), &k_joint);
    wr32(G_PART, BIG_FLINCH(7));
    draw_part(e, 7, BIG_FLINCH(7), &k_body);
    draw_part(e, 8, BIG_FLINCH(9), &k_neck);
    draw_part(e, 9, BIG_FLINCH(8), &k_head);
}

/* ---- the guns ------------------------------------------------------------------------------------- */

/* The two rays ahead from the neck, wider the further the player is. */
static void fire_rays(uint32_t e, uint32_t dist)
{
    const uint32_t far = (dist >> 20) + 1, width = far < 6 ? 6 : far > 8 ? 8 : far;
    wr16(G_SHOT_PAIRS, (uint16_t)width);
    const uint32_t p = trail_at(e, 8), shapes = 0x4b135cu + 8 * (width - 6);
    const uint32_t x = (uint32_t)(int32_t)(int16_t)(2 * GET(trail_point, p, x) - 5 + rd16(G_SCROLL_X)),
                   y = (uint32_t)(int32_t)(int16_t)(2 * GET(trail_point, p, y) - 4);
    for (uint32_t i = 0; i < 2; i++) {
        WR_REG(R_EAX, 4, y);
        WR_REG(R_ECX, 4, x);
        WR_REG(R_EBX, 2, GET(trail_point, p, angle));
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
    const bool seen = player_distance((uint16_t)(2 * GET(trail_point, p, y)),
                                      (uint16_t)(2 * GET(trail_point, p, x) + rd16(G_SCROLL_X)), &dist);
    wr32(G_HEAD_DIST, dist);
    if (!seen || dist < 0x280000) return false;
    int16_t off = turn_to(e, rd16(G_TARGET_X), rd16(G_TARGET_Y));
    if (off < 0) off = (int16_t)-off;
    wr16(G_HEAD_TURN, (uint16_t)off);
    if (dist >= 0x360000 && off <= 0x230) {
        const uint16_t left = GET(big_enemy_record, e, rays_left), every = GET(big_enemy_record, e, ray_every);
        add16_at(AT(big_enemy_record, e, rays_left), -1);
        if (s16(AT(big_enemy_record, e, rays_left)) >= 0) {
            if (!every) rt_divide_error();
            if (left % every == 0) fire_rays(e, dist);
            return false;
        }
        if (s16(AT(big_enemy_record, e, rays_left)) <= -0x64) SET(big_enemy_record, e, rays_left, (uint16_t)(every * 6));
    }
    return off >= 0x230;
}

/* Bullets at the nearer player from a part: the distance sets their speed and
 * how fast the delay runs down. */
typedef struct { uint8_t part, most, type; uint16_t delay; uint32_t near; } gun;
static bool gun_fires(uint32_t e, const gun *g, uint32_t *dist)
{
    const uint32_t p = trail_at(e, g->part);
    if (!player_distance((uint16_t)(2 * GET(trail_point, p, y) - 4),
                         (uint16_t)(2 * GET(trail_point, p, x) - 5 + rd16(G_SCROLL_X)), dist)) return false;
    if (*dist < g->near || (g->part && !GET(big_enemy_record, e, path_steps))) return false;      /* (the neck's: only on paths) */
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
    static const gun k_neck = {8, 0xc, 0x14, offsetof(big_enemy_record, neck_delay), 0x2f0000},
                     k_tail = {0, 0xa, 0x10, offsetof(big_enemy_record, tail_delay), 0x4a0000};
    uint32_t dist;
    if ((!(GET(big_enemy_record, e, flags) & 2) || rays(e)) && gun_fires(e, &k_neck, &dist)) {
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
    if (s16(AT(big_enemy_record, e, age)) >= s16(AT(big_enemy_record, e, faster_from))
        && !((GET(big_enemy_record, e, age) - GET(big_enemy_record, e, faster_from)) & 7)) {
        if (GET(big_enemy_record, e, neck_delay) > 0x32) add16_at(AT(big_enemy_record, e, neck_delay), -1);
        if (GET(big_enemy_record, e, tail_delay) > 0x64) add16_at(AT(big_enemy_record, e, tail_delay), -1);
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
    const uint16_t stage = rd16(G_BIG_STAGE), live = rd16(BIG_ENEMIES_COUNT);
    if (!stage) return;
    if (stage == 1) {
        if (live == 2)
            for (uint32_t i = 1; i <= 2; i++) {
                const uint32_t e = BIG_ENEMIES + i * (uint32_t)sizeof(big_enemy_record);
                SET(big_enemy_record, e, neck_delay, 0x190);
                SET(big_enemy_record, e, tail_delay, 0x3e8);
            }
        else if (!live) wr32(G_NEXT_SCRIPT, section_script(1));
        else return;
        add16_at(G_BIG_STAGE, 1);
        return;
    }
    if (stage == 2 && live == 1) {
        uint32_t e = BIG_ENEMIES;
        do e += sizeof(big_enemy_record); while (!GET(big_enemy_record, e, health));
        SET(big_enemy_record, e, flags, 3);
        if (GET(big_enemy_record, e, neck_delay) > 0xc8) SET(big_enemy_record, e, neck_delay, 0xc8);
        if (GET(big_enemy_record, e, tail_delay) > 0x15e) SET(big_enemy_record, e, tail_delay, 0x15e);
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
    uint32_t e = BIG_ENEMIES;
    if (rd16(BIG_ENEMIES_COUNT)) {
        wr16(G_LEFT, rd16(BIG_ENEMIES_COUNT));
        do {
            do e += sizeof(big_enemy_record); while (!GET(big_enemy_record, e, health));
            damage_stage(e);
            smoke(e);
            add16_at(AT(big_enemy_record, e, age), 1);
            move(e);
            draw(e);
            guns(e);
            add16_at(G_LEFT, -1);
        } while (rd16(G_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}
