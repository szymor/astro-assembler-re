/*
 * The bosses of levels 4 and 5 (stage C, docs/plan.md), in plain C: what
 * they do every frame. Their hits and deaths are in bosses.c, their set-up in
 * waves.c.
 *
 * Both are 3D models that follow recorded courses (arena records read one per
 * frame; 0x80000000 ends a course and the next one is picked at random). The
 * record also says whether the boss is in front of the players, where it can
 * be hit and fires, or behind them: then it is drawn early (the step) and
 * else late (the draw entry, after the other enemies). Their health stage
 * (health / a level's divisor) sets how they blink and how fast the guns
 * fire; after 0x20d0 frames the guns slowly go down to their shortest delays.
 *
 * Boss 4 (0x498904) is a chain of nine segments of 0x40 bytes from 0x4989e4:
 *   +0  dword its course position (the same course for all, each segment some
 *             records behind; negative = not on it yet)
 *   +4  dword screen x, +8 y (half pixels), +c the record's third angle
 *   +10 word  behind the players (not hittable)
 *   +12 dword faces, +16 vertices, +1a the model
 *   +28 word  frames before a hit flash, +2a dword its pattern, +2e position
 *   +32 face lists by flash state
 * Boss 5 (0x49e250): a body and four arms turned on their own.
 */
#include "core.h"
#include "render.h"
#include "boss45.h"

#define G_FRAME      0x46ffa0u   /* dword: the frames' counter */
#define G_COUNT      0x46ffa4u   /* word: the 3D helpers' count */
#define G_SEED       0x46ffa6u   /* word: the random seed */
#define G_SHOT_SPEED 0x46ffc4u   /* dword */
#define G_SHOT_MIN   0x470ff4u   /* words: its limits */
#define G_SHOT_MAX   0x470ff6u
#define G_SHOT_STEP  0x46ff40u   /* words: the bullet spawner's inputs */
#define G_SHOT_PAIRS 0x46ff42u
#define G_SHOT_ANGLE 0x46ff44u
#define G_SHOT_EFFECT 0x46ff84u  /* dword */
#define G_VERTS      0x4b5d94u   /* the rotated vertices */
#define G_SCREEN_XY  0x4b7504u
#define G_DEPTHS     0x4b7cd4u
#define END          0x80000000u

static int32_t s16(uint32_t at) { return (int16_t)rd16(at); }
static void add16_at(uint32_t at, int n) { wr16(at, (uint16_t)(rd16(at) + n)); }
static uint32_t div_by(uint32_t a, uint32_t b)
{
    if (!b) rt_divide_error();
    return a / b;
}

/* ---- what both share ------------------------------------------------------------------- */

/* The health stage and its blink at `to` (words: stage, period, frames on);
 * bosses 3, 4 and 5 have this table (0x42f888, 0x43029b). */
static uint16_t health_stage(uint32_t health, uint32_t divisor, uint32_t to)
{
    static const uint8_t period[8] = {8, 8, 8, 8, 8, 9, 0xa, 1}, on[8] = {5, 4, 3, 2, 1, 1, 1, 0};
    const uint16_t stage = (uint16_t)div_by(rd16(health), rd16(divisor));
    const unsigned row = stage < 7 ? stage : 7;
    wr16(to, stage);
    wr16(to + 2, period[row]);
    wr16(to + 4, on[row]);
    return stage;
}

static bool blinks(uint32_t period, uint32_t on) 
{
    const uint16_t p = rd16(period);
    if (!p) rt_divide_error();
    return rd16(G_FRAME) % p < rd16(on);
}

/* A fire delay: `to` becomes the level's value at `from` less what the stage
 * takes off (less[]: below stages 10, 6, 2 and 1). */
typedef struct { uint32_t from, to; uint8_t less[4], floor; } delay;
static void set_delays(const delay *d, unsigned n, uint16_t stage)
{
    static const uint8_t k_below[4] = {10, 6, 2, 1};
    for (; n--; d++) {
        uint16_t v = rd16(d->from);
        for (unsigned i = 0; i < 4 && stage < k_below[i]; i++) v = (uint16_t)(v - d->less[i]);
        wr16(d->to, v);
    }
}
static void shorten_delays(const delay *d, unsigned n)
{
    for (; n--; d++)
        if (s16(d->to) > d->floor) add16_at(d->to, -1);
}

/* A gun that fires at the nearer player from the screen point in the dwords
 * at `x` and x + 4: the distance sets the bullets' speed and how fast the
 * delay runs down (`left`, reloaded from the word before it). */
typedef struct {
    uint32_t left;
    uint8_t most;               /* the delay's fastest step */
    uint8_t type, pairs;
    uint16_t spread;            /* between the pairs */
    uint32_t cue, sound;
    uint16_t volume;
} gun;
static void gun_fire(const gun *g, uint32_t x, uint32_t divisor)
{
    uint32_t dist;
    if (!player_distance((uint16_t)(rd32(x + 4) - 8), (uint16_t)(rd32(x) - 0xa + rd16(G_SCROLL_X)), &dist) || dist < 0x380000u) return;
    const uint32_t q = div_by(dist, rd32(divisor));
    uint16_t speed = (uint16_t)q, step = speed;
    if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
    if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
    wr32(G_SHOT_SPEED, (q & 0xffff0000u) | speed);
    if (step < 1) step = 1;
    if (step > g->most) step = g->most;
    const int32_t left = s16(g->left);
    add16_at(g->left, -step);
    if (left > step) return;
    wr16(g->left, rd16(g->left - 2));
    wr16(G_SHOT_STEP, g->spread);
    wr16(G_SHOT_PAIRS, g->pairs);
    wr16(G_SHOT_ANGLE, 0);
    wr32(G_SHOT_EFFECT, 0);
    spawn_bullets(dist, g->type);
    cue_add(g->cue, 0);
    sound(g->sound, g->volume);
}

/* The word at `at` counts down; at 0 it starts again from the one before. */
static bool due(uint32_t at)
{
    add16_at(at, -1);
    if (s16(at) > 0) return false;
    wr16(at, rd16(at - 2));
    return true;
}

/* n vertices at G_VERTS and the model's origin moved to `at` (x, y, z) and
 * projected; the origin's screen place goes to the dwords at `screen`. */
static void project_model(uint32_t n, uint32_t at, uint32_t screen)
{
    for (uint32_t i = 0; i < 3; i++) wr32(G_VERTS + 12 * n + 4 * i, 0);
    add_vectors(G_VERTS, n + 1, rd32(at), rd32(at + 8), rd32(at + 4));
    normalise_vectors(G_VERTS, n + 1, G_SCREEN_XY, G_DEPTHS);
    wr32(screen, (uint32_t)((s16(G_SCREEN_XY + 4 * n) >> 1) + 0x140));
    wr32(screen + 4, (uint32_t)((s16(G_SCREEN_XY + 4 * n + 2) >> 1) + 0xc8));
}

static void draw_model(uint32_t faces, uint16_t n)
{
    wr32(0x4b461cu, G_VERTS);
    wr16(G_COUNT, n);
    wr16(0x4b4618u, 0xa0);
    wr16(0x4b461au, 0x64);
    draw_faces(faces);
}

/* ---- boss 4 ------------------------------------------------------------------------------- */

#define B4_HEALTH   0x498904u   /* word; 0 = not there */
#define B4_DIVISOR  0x498906u
#define B4_AGE      0x498908u   /* dword */
#define B4_RANGE    0x49890cu   /* dword: divides the players' distance */
#define B4_COURSE   0x498910u   /* dword: arena offset */
#define B4_SPEED    0x498914u   /* dword: bytes of the course per frame */
#define B4_STAGE    0x498918u
#define B4_POINT    0x498920u   /* dwords: the record's x, y, z */
#define B4_ANGLES   0x49892cu
#define B4_KEYS     0x49899cu   /* nine depths, and the segments they are of */
#define B4_ORDER    0x4989c0u
#define B4_TAIL     0x4989e4u   /* the segments; the head is the last */
#define B4_HEAD     0x498be4u
#define B4_MODE     0x49e1d0u   /* word: the head's record says what fires */
#define SEGMENTS    9u

static const delay k_b4_delays[] = {
    {0x49e1d2, 0x49e1d4, {0x28, 0x28, 0x28, 0x28}, 0x96}, {0x49e1d8, 0x49e1da, {0x14, 0x14, 0x14, 0x14}, 0x50},
    {0x49e1ec, 0x49e1ee, {4, 4, 4, 4}, 0x28},             {0x49e1e4, 0x49e1e6, {1, 1, 1, 1}, 5},
    {0x49e1de, 0x49e1e0, {5, 5, 5, 5}, 0xa},
};
#define B4_DELAYS (sizeof k_b4_delays / sizeof k_b4_delays[0])

/* 0x42f70e */
static void b4_health(void)
{
    const uint16_t stage = health_stage(B4_HEALTH, B4_DIVISOR, B4_STAGE);
    const uint32_t age = rd32(B4_AGE);
    if (age < 0x20d0) {
        if (stage < 4) wr32(B4_SPEED, 0x6e);
        set_delays(k_b4_delays, B4_DELAYS, stage);
        return;
    }
    if (age == 0x20d0) wr32(B4_SPEED, 0x6e);
    if (!(age & 7)) shorten_delays(k_b4_delays, B4_DELAYS);
}

void boss4_start_course(void)
{
    uint32_t course;
    do course = rd32(0x498938u + (core_random() & 0x3cu)); while (course == rd32(B4_COURSE));
    wr32(B4_COURSE, course);
    uint32_t at = 0;
    for (uint32_t i = 0; i < SEGMENTS; i++) {        /* the head first, the others behind it */
        wr32(B4_HEAD - 0x40 * i, at);
        at -= rd32(0x498978u + 4 * i);
    }
}

/* 0x42f693: every segment one step on, unless its course ends there; the
 * course ends for all with the tail. */
static void b4_move(void)
{
    const uint32_t course = rd32(B4_COURSE) + rd32(G_ARENA_BASE);
    for (uint32_t i = 0; i < SEGMENTS; i++) {
        const uint32_t e = B4_TAIL + 0x40 * i, next = rd32(e) + rd32(B4_SPEED);
        if (rd32(next + course) != END) {
            wr32(e, next);
        } else if (i == 0) {
            boss4_start_course();
            return;
        }
    }
}

/* 0x42f64e: the segments by depth, the farthest first. */
static void b4_sort(void)
{
    for (uint32_t i = 0; i < SEGMENTS; i++) {
        const uint32_t e = B4_TAIL + 0x40 * i;
        wr32(B4_ORDER + 4 * i, e);
        wr32(B4_KEYS + 4 * i, rd32(rd32(e) + rd32(B4_COURSE) + rd32(G_ARENA_BASE) + 8));
    }
    sort_descending(B4_KEYS, B4_ORDER, 0, 4 * (SEGMENTS - 1));
}

/* 0x42f4d7: the segment where its record puts it, and drawn. */
static void b4_segment(uint32_t e)
{
    wr16(e + 0x10, 1);
    if ((int32_t)rd32(e) < 0) return;
    const uint32_t at = rd32(e) + rd32(B4_COURSE) + rd32(G_ARENA_BASE);
    if (rd32(at) == END) return;
    for (uint32_t i = 0; i < 3; i++) wr32(B4_POINT + 4 * i, rd32(at + 4 * i));
    wr32(B4_ANGLES, rd16(at + 12));
    wr32(B4_ANGLES + 8, rd32(at + 14));
    wr32(B4_ANGLES + 4, rd16(at + 18));
    wr32(e + 0xc, rd16(at + 18));
    wr16(e + 0x10, rd8(at + 20));
    if (e == B4_HEAD) wr16(B4_MODE, rd8(at + 21));
    step_angles(B4_ANGLES);

    const uint32_t n = rd32(e + 0x16);
    wr16(G_COUNT, (uint16_t)n);
    rotate_vertices(rd32(e + 0x1a), G_VERTS, B4_ANGLES);
    project_model(n, B4_POINT, e + 4);

    uint32_t state = 0;
    if (rd16(e + 0x28)) {
        add16_at(e + 0x28, -1);
    } else if (rd32(e + 0x2e)) {
        state = rd32(rd32(e + 0x2e) + rd32(e + 0x2a));
        wr32(e + 0x2e, rd32(e + 0x2e) - 4);
    }
    if (!state && blinks(B4_STAGE + 2, B4_STAGE + 4)) state = 4;
    draw_model(rd32(e + 0x32 + state), rd16(e + 0x12));
}

static void b4_segments(bool behind)
{
    for (uint32_t i = 0; i < SEGMENTS; i++) {
        const uint32_t e = rd32(B4_ORDER + 4 * i);
        if ((rd16(e + 0x10) != 0) == behind) b4_segment(e);
    }
}

/* 0x42f903: mode 0: the head's and the tail's guns, and now and then two of
 * the shapes at 0x51fb94 along the head's direction. */
static void b4_fire_both(void)
{
    static const gun k_head = {0x49e1d6, 0xa, 0x28, 5, 0x830, 0x4bc9a1, 0x44793d, 0x3e8},
                     k_tail = {0x49e1dc, 0xa, 0x28, 4, 0xa00, 0x4bc76f, 0x44793d, 0x3b6};
    if (rd16(B4_MODE)) return;
    if (!rd16(B4_HEAD + 0x10)) gun_fire(&k_head, B4_HEAD + 4, B4_RANGE);
    if (!rd16(B4_TAIL + 0x10)) gun_fire(&k_tail, B4_TAIL + 4, B4_RANGE);
    if (rd16(B4_HEAD + 0x10) || !due(0x49e1e2) || (rd16(G_SEED) & 3)) return;
    static const struct { uint32_t shape, ret; } k_two[2] = {{0x4b1584, 0x42fb4c}, {0x4b15dc, 0x42fb5d}};
    wr16(G_SHOT_PAIRS, 9);
    const uint32_t x = (uint32_t)(int32_t)(int16_t)(rd32(B4_HEAD + 4) + rd16(G_SCROLL_X)) - 0xa, y = rd32(B4_HEAD + 8) - 8;
    for (int i = 0; i < 2; i++) {
        WR_REG(R_ECX, 4, x);
        WR_REG(R_EAX, 4, y);
        WR_REG(R_EBX, 4, 0x870 - rd32(B4_HEAD + 0xc));
        WR_REG(R_EDX, 2, 4);
        WR_REG(R_EDI, 4, k_two[i].shape);
        core_call(f_41b944, k_two[i].ret);
    }
    cue_add(0x4bc76f, 0);
    sound(0x447913, 0x3e8);
}

/* 0x42fb79: mode 2: any segment's gun. */
static void b4_fire_any(void)
{
    static const gun k_any = {0x49e1f0, 6, 0x28, 1, 0x9c4, 0x4bc985, 0x44793d, 0x3c0};
    if (rd16(B4_MODE) != 2) return;
    const uint32_t e = B4_TAIL + 0x40 * (rd16(G_SEED) % SEGMENTS);
    if (!rd16(e + 0x10)) gun_fire(&k_any, e + 4, B4_RANGE);
}

/* 0x42fc7f: mode 1: a star of bullets from the head, turning. */
static void b4_fire_star(void)
{
    if (rd16(B4_MODE) != 1 || rd16(B4_HEAD + 0x10) || !due(0x49e1e8)) return;
    uint32_t dist;
    if (!player_distance((uint16_t)(rd32(B4_HEAD + 8) - 0xb), (uint16_t)(rd32(B4_HEAD + 4) - 0xd + rd16(G_SCROLL_X)), &dist)) return;
    wr32(G_SHOT_SPEED, rd16(G_SHOT_MIN) + 2u);
    const uint16_t angle = wrap_angle((uint16_t)(rd16(0x49e1ea) - 0x1e));
    wr16(0x49e1ea, angle);
    wr32(G_SHOT_EFFECT, 0);
    spawn_fan(angle, 0x5a, 8, 0x2c);
    cue_add(0x4bc820, 0);
    sound(0x44793d, 0x3e8);
}

/* Boss4_Step (0x42f457), and the segments in front of the players. */
HAND_FN(42f457)
{
    const entry_regs saved = entry_regs_save();
    if (rd16(B4_HEALTH)) {
        wr32(B4_AGE, rd32(B4_AGE) + 1);
        b4_health();
        b4_move();
        b4_sort();
        b4_segments(false);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

static void b4_draw(void)
{
    if (!rd16(B4_HEALTH)) return;
    b4_segments(true);
    b4_fire_both();
    b4_fire_any();
    b4_fire_star();
}

/* ---- boss 5 ------------------------------------------------------------------------------- */

#define B5_HEALTH   0x49e250u   /* word; 0 = not there */
#define B5_DIVISOR  0x49e252u
#define B5_AGE      0x49e254u   /* dword */
#define B5_RANGE    0x49e258u
#define B5_COURSE   0x49e25cu   /* dword: arena offset, and the position in it */
#define B5_AT       0x49e260u
#define B5_STAGE    0x49e264u
#define B5_BEHIND   0x49e26au   /* word: behind the players */
#define B5_MODE     0x49e26cu   /* word: which gun fires */
#define B5_X        0x49e270u   /* dwords: where it is on the screen */
#define B5_Y        0x49e274u
#define B5_FLASH    0x49e278u
#define B5_HUMS     0x49e28cu   /* dword: the arms' sound runs */
#define B5_POINT    0x49e290u
#define B5_ANGLES   0x49e29cu   /* then the four arms' angles (with their steps) */
#define B5_ARM(i)   (0x49e2a8u + 12 * (i))

static const delay k_b5_delays[] = {
    {0x49e2e0, 0x49e2e2, {0x2d, 0x28, 0x23, 0x1e}, 0xb4}, {0x49e2e6, 0x49e2e8, {7, 6, 5, 4}, 0x28}, {0x49e2d8, 0x49e2da, {0, 1, 0, 0}, 5},
};
#define B5_DELAYS (sizeof k_b5_delays / sizeof k_b5_delays[0])

/* 0x4301b0 */
static void b5_health(void)
{
    const uint16_t stage = health_stage(B5_HEALTH, B5_DIVISOR, B5_STAGE);
    if (rd32(B5_AGE) < 0x20d0) set_delays(k_b5_delays, B5_DELAYS, stage);
    else if (!(rd32(B5_AGE) & 7)) shorten_delays(k_b5_delays, B5_DELAYS);
}

/* The record: x, y, z dwords, three angle words, the four arms' turns, and
 * the bytes behind and mode. An arm that starts or stops turning, and the
 * boss going behind, have their sounds. */
void boss5_follow_course(void)
{
    uint32_t at;
    while (at = rd32(B5_COURSE) + rd32(B5_AT) + rd32(G_ARENA_BASE), rd32(at) == END) {
        uint32_t course;
        do course = rd32(0x49e2ecu + (core_random() & 0x3cu)); while (course == rd32(B5_COURSE));
        wr32(B5_COURSE, course);
        wr32(B5_AT, 0);
    }
    for (uint32_t i = 0; i < 3; i++) wr32(B5_POINT + 4 * i, rd32(at + 4 * i));
    wr32(B5_ANGLES, rd16(at + 12));
    wr32(B5_ANGLES + 8, rd16(at + 14));
    wr32(B5_ANGLES + 4, rd16(at + 16));

    const bool was_behind = rd16(B5_BEHIND) != 0;
    bool turned[4];
    for (uint32_t i = 0; i < 4; i++) turned[i] = rd16(B5_ARM(i) + 2) != 0;
    wr16(B5_ARM(0) + 2, (uint16_t)(int8_t)rd8(at + 18));
    wr16(B5_ARM(1) + 10, (uint16_t)-(int8_t)rd8(at + 19));
    wr16(B5_ARM(2) + 2, (uint16_t)-(int8_t)rd8(at + 20));
    wr16(B5_ARM(3) + 10, (uint16_t)(int8_t)rd8(at + 21));
    wr16(B5_BEHIND, rd8(at + 22));
    wr16(B5_MODE, rd8(at + 23));
    wr32(B5_AT, rd32(B5_AT) + 0x18);

    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t arm = (i + 3) % 4;
        const bool turns = rd16(B5_ARM(arm) + 2) != 0;
        if (!rd32(B5_HUMS) && turns && !turned[arm]) {
            sound(0x4478bf, 0x3e8);
            wr32(B5_HUMS, ~rd32(B5_HUMS));
        }
        if (turns || !turned[arm]) continue;
        if (rd32(B5_HUMS)) {
            sound_stop(0x4c);
            wr32(B5_HUMS, ~rd32(B5_HUMS));
        }
        sound(0x4478e9, 0x3e8);
    }
    if (rd16(B5_BEHIND) && !was_behind) sound(0x447b88, 0);
}

/* 0x42ff96: the arms turned and set at the body's four sides, then all of it
 * turned and drawn. */
static void b5_model(void)
{
    static const struct { uint32_t from, to, x, z; } k_arms[4] = {
        {0x49f958, 0x49f148, 0, 0x170}, {0x49fb5c, 0x49f34c, 0x170, 0},
        {0x49fd60, 0x49f550, 0, 0u - 0x170u}, {0x49ff64, 0x49f754, 0u - 0x170u, 0},
    };
    for (uint32_t i = 0; i < 4; i++) {
        wr16(G_COUNT, 0x2b);
        rotate_vertices_scaled(k_arms[i].from, k_arms[i].to, B5_ARM(i));
    }
    for (uint32_t i = 0; i < 4; i++) add_vectors(k_arms[i].to, 0x2b, k_arms[i].x, 0u - 0x69u, k_arms[i].z);
    wr16(G_COUNT, 0x1d8);
    rotate_vertices(0x49e338, G_VERTS, B5_ANGLES);
    project_model(0x1d8, B5_POINT, B5_X);
    for (uint32_t i = 0; i < 5; i++) step_angles(B5_ANGLES + 12 * i);

    uint32_t state = 0;
    const uint32_t flash = rd32(B5_FLASH);
    if (flash) {
        wr32(B5_FLASH, flash - 4);
        if (rd32(G_FRAME) & 2) state = rd32(flash + 0x49e27c);
    }
    if (blinks(B5_STAGE + 2, B5_STAGE + 4)) state = 4;
    draw_model(rd32(state + 0x49e32c), 0x1da);
}

/* 0x430403: mode 1: four shots crosswise, turning, with a flash around the
 * boss. */
static void b5_fire_cross(void)
{
    if (!due(0x49e2dc)) return;
    const uint16_t from = rd16(0x49e2de);
    uint32_t angle = from;
    for (int i = 0; i < 4; i++) {
        angle = wrap_index((uint16_t)angle + 0x2d0u);
        wr16(G_SHOT_ANGLE, 0x800);
        wr16(G_SHOT_PAIRS, (uint16_t)(rd16(G_SHOT_MIN) - 2));
        start_object28(rd32(B5_X) << 13, rd32(B5_Y) << 13, 0, 8, angle);
    }
    wr16(0x49e2de, (uint16_t)wrap_index(from + 0x1b8u));
    const uint32_t s = free_slot100();
    if (s) {
        wr32(s, 0x4b05cc);
        wr16(s + 4, 0);
        wr16(s + 6, 2);
        wr16(s + 8, 2);
        wr32(s + 0xa, B5_X);                         /* it follows the boss */
        wr32(s + 0xe, B5_Y);
        wr16(s + 0x12, 0xffb1);
        wr16(s + 0x14, 0xffbe);
        wr16(s + 0x16, 0x9f);
        wr16(s + 0x18, 0x85);
        wr16(s + 0x1a, 1);
        wr16(s + 0x1c, 0);
        wr8(s + 0x1e, 0);
        wr8(s + 0x1f, 8);
        add16_at(0x4b04c8, 1);
    }
    cue_add(0x4bc9c3, 0);
    sound(0x447c99, 0x3e8);
}

/* 0x430529: mode 2: four hazards (0x41bc3e) to the four corners. */
static void b5_fire_hazards(void)
{
    if (!due(0x49e2ea)) return;
    for (uint32_t i = 0; i < 4; i++) {
        const uint16_t speed = (uint16_t)((rd16(G_SHOT_MIN) - 2) << 5);
        wr16(0x46ff46, 0x18);
        wr16(0x46ff44, 4);
        wr16(0x46ff3c, 0x1e);
        wr16(0x46ff42, speed);
        wr16(0x46ff3e, speed);
        wr16(0x46ff40, 0);
        wr16(0x46ff48, 0x1a4);
        wr32(G_SHOT_EFFECT, 0);
        WR_REG(R_ECX, 4, rd32(B5_X) - 0xa);
        WR_REG(R_EAX, 4, rd32(B5_Y) - 8);
        WR_REG(R_EBX, 2, (uint16_t)(0x168 + 0x2d0 * i));
        WR_REG(R_EDX, 2, 8);
        core_call(f_41bc3e, 0x4305c7u);
    }
    cue_add(0x4bc9e8, 0);
    sound(0x447cc3, 0x3e8);
}

/* Boss5_Step (0x42fd83). */
HAND_FN(42fd83)
{
    const entry_regs saved = entry_regs_save();
    if (rd16(B5_HEALTH)) {
        wr32(B5_AGE, rd32(B5_AGE) + 1);
        b5_health();
        boss5_follow_course();
        if (!rd16(B5_BEHIND)) b5_model();
    }
    entry_regs_restore(&saved);
    x86_ret();
}

static void b5_draw(void)
{
    static const gun k_gun = {0x49e2e4, 0xf, 0x20, 3, 0x578, 0x4bc9a1, 0x447c6f, 0x3e8};
    if (!rd16(B5_HEALTH)) return;
    if (rd16(B5_BEHIND)) {
        b5_model();
        return;
    }
    switch (rd16(B5_MODE)) {
    case 0: gun_fire(&k_gun, B5_X, B5_RANGE); break;
    case 1: b5_fire_cross(); break;
    case 2: b5_fire_hazards(); break;
    }
}

/* Boss45_Draw (0x4267c3): what is behind the players, and their guns. */
HAND_FN(4267c3)
{
    const entry_regs saved = entry_regs_save();
    b4_draw();
    b5_draw();
    entry_regs_restore(&saved);
    x86_ret();
}
