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
 * Boss 4 (boss4_state) is a chain of nine segments that follow the same
 * course, each some records behind the one before. Boss 5 (boss5_state) is a
 * body and four arms turned on their own.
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

#define SEGMENTS    9u

static const delay k_b4_delays[] = {
    {B4G_AT(head.level), B4G_AT(head.delay), {0x28, 0x28, 0x28, 0x28}, 0x96},
    {B4G_AT(tail.level), B4G_AT(tail.delay), {0x14, 0x14, 0x14, 0x14}, 0x50},
    {B4G_AT(any.level), B4G_AT(any.delay), {4, 4, 4, 4}, 0x28},
    {B4G_AT(star.level), B4G_AT(star.delay), {1, 1, 1, 1}, 5},
    {B4G_AT(rays.level), B4G_AT(rays.delay), {5, 5, 5, 5}, 0xa},
};
#define B4_DELAYS (sizeof k_b4_delays / sizeof k_b4_delays[0])

/* 0x42f70e */
static void b4_health(void)
{
    const uint16_t stage = health_stage(B4_AT(health), B4_AT(stage_health), B4_AT(stage));
    const uint32_t age = B4_GET(age);
    if (age < 0x20d0) {
        if (stage < 4) B4_SET(speed, 0x6e);
        set_delays(k_b4_delays, B4_DELAYS, stage);
        return;
    }
    if (age == 0x20d0) B4_SET(speed, 0x6e);
    if (!(age & 7)) shorten_delays(k_b4_delays, B4_DELAYS);
}

void boss4_start_course(void)
{
    uint32_t course;
    do course = rd32(B4_AT(courses) + (core_random() & 0x3cu)); while (course == B4_GET(course));
    B4_SET(course, course);
    uint32_t at = 0;
    for (uint32_t i = 0; i < SEGMENTS; i++) {        /* the head first, the others behind it */
        B4_SET(segments[B4_HEAD - i].place, at);
        at -= B4_GET(gaps[i]);
    }
}

/* 0x42f693: every segment one step on, unless its course ends there; the
 * course ends for all with the tail. */
static void b4_move(void)
{
    const uint32_t course = B4_GET(course) + rd32(G_ARENA_BASE);
    for (uint32_t i = 0; i < SEGMENTS; i++) {
        const uint32_t e = B4_AT(segments[i]), next = GET(boss4_segment, e, place) + B4_GET(speed);
        if (rd32(next + course) != END) {
            SET(boss4_segment, e, place, next);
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
        const uint32_t e = B4_AT(segments[i]);
        B4_SET(order[i], e);
        B4_SET(depths[i], rd32(GET(boss4_segment, e, place) + B4_GET(course) + rd32(G_ARENA_BASE) + 8));
    }
    sort_descending(B4_AT(depths), B4_AT(order), 0, 4 * (SEGMENTS - 1));
}

/* 0x42f4d7: the segment where its record puts it, and drawn. */
static void b4_segment(uint32_t e)
{
    SET(boss4_segment, e, behind, 1);
    if ((int32_t)GET(boss4_segment, e, place) < 0) return;
    const uint32_t at = GET(boss4_segment, e, place) + B4_GET(course) + rd32(G_ARENA_BASE);
    if (rd32(at) == END) return;
    for (uint32_t i = 0; i < 3; i++) B4_SET(point[i], rd32(at + 4 * i));
    wr32(B4_AT(angles[0]), rd16(at + 12));
    wr32(B4_AT(angles[2]), rd32(at + 14));
    wr32(B4_AT(angles[1]), rd16(at + 18));
    SET(boss4_segment, e, angle, rd16(at + 18));
    SET(boss4_segment, e, behind, rd8(at + 20));
    if (e == B4_AT(segments[B4_HEAD])) B4G_SET(mode, rd8(at + 21));
    step_angles(B4_AT(angles));

    const uint32_t n = GET(boss4_segment, e, vertex_count);
    wr16(G_COUNT, (uint16_t)n);
    rotate_vertices(GET(boss4_segment, e, vertices), G_VERTS, B4_AT(angles));
    project_model(n, B4_AT(point), AT(boss4_segment, e, x));

    uint32_t state = 0;
    if (GET(boss4_segment, e, flash_wait)) {
        add16_at(AT(boss4_segment, e, flash_wait), -1);
    } else if (GET(boss4_segment, e, flash)) {
        state = rd32(GET(boss4_segment, e, flash) + GET(boss4_segment, e, flash_states));
        SET(boss4_segment, e, flash, GET(boss4_segment, e, flash) - 4);
    }
    if (!state && blinks(B4_AT(stage.period), B4_AT(stage.on))) state = 4;
    draw_model(rd32(AT(boss4_segment, e, faces) + state), GET(boss4_segment, e, face_count));
}

static void b4_segments(bool behind)
{
    for (uint32_t i = 0; i < SEGMENTS; i++) {
        const uint32_t e = B4_GET(order[i]);
        if ((GET(boss4_segment, e, behind) != 0) == behind) b4_segment(e);
    }
}

/* 0x42f903: mode 0: the head's and the tail's guns, and now and then two of
 * the shapes at 0x51fb94 along the head's direction. */
static void b4_fire_both(void)
{
    static const gun k_head = {B4G_AT(head.left), 0xa, 0x28, 5, 0x830, 0x4bc9a1, 0x44793d, 0x3e8},
                     k_tail = {B4G_AT(tail.left), 0xa, 0x28, 4, 0xa00, 0x4bc76f, 0x44793d, 0x3b6};
    if (B4G_GET(mode)) return;
    if (!B4_GET(segments[B4_HEAD].behind)) gun_fire(&k_head, B4_AT(segments[B4_HEAD].x), B4_AT(range));
    if (!B4_GET(segments[B4_TAIL].behind)) gun_fire(&k_tail, B4_AT(segments[B4_TAIL].x), B4_AT(range));
    if (B4_GET(segments[B4_HEAD].behind) || !due(B4G_AT(rays.left)) || (rd16(G_SEED) & 3)) return;
    static const struct { uint32_t shape, ret; } k_two[2] = {{0x4b1584, 0x42fb4c}, {0x4b15dc, 0x42fb5d}};
    wr16(G_SHOT_PAIRS, 9);
    const uint32_t x = (uint32_t)(int32_t)(int16_t)(B4_GET(segments[B4_HEAD].x) + rd16(G_SCROLL_X)) - 0xa, y = B4_GET(segments[B4_HEAD].y) - 8;
    for (int i = 0; i < 2; i++) {
        WR_REG(R_ECX, 4, x);
        WR_REG(R_EAX, 4, y);
        WR_REG(R_EBX, 4, 0x870 - B4_GET(segments[B4_HEAD].angle));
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
    static const gun k_any = {B4G_AT(any.left), 6, 0x28, 1, 0x9c4, 0x4bc985, 0x44793d, 0x3c0};
    if (B4G_GET(mode) != 2) return;
    const uint32_t e = B4_AT(segments[rd16(G_SEED) % SEGMENTS]);
    if (!GET(boss4_segment, e, behind)) gun_fire(&k_any, AT(boss4_segment, e, x), B4_AT(range));
}

/* 0x42fc7f: mode 1: a star of bullets from the head, turning. */
static void b4_fire_star(void)
{
    if (B4G_GET(mode) != 1 || B4_GET(segments[B4_HEAD].behind) || !due(B4G_AT(star.left))) return;
    uint32_t dist;
    if (!player_distance((uint16_t)(B4_GET(segments[B4_HEAD].y) - 0xb),
                         (uint16_t)(B4_GET(segments[B4_HEAD].x) - 0xd + rd16(G_SCROLL_X)), &dist)) return;
    wr32(G_SHOT_SPEED, rd16(G_SHOT_MIN) + 2u);
    const uint16_t angle = wrap_angle((uint16_t)(B4G_GET(star_angle) - 0x1e));
    B4G_SET(star_angle, angle);
    wr32(G_SHOT_EFFECT, 0);
    spawn_fan(angle, 0x5a, 8, 0x2c);
    cue_add(0x4bc820, 0);
    sound(0x44793d, 0x3e8);
}

/* Boss4_Step (0x42f457), and the segments in front of the players. */
HAND_FN(42f457)
{
    const entry_regs saved = entry_regs_save();
    if (B4_GET(health)) {
        B4_SET(age, B4_GET(age) + 1);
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
    if (!B4_GET(health)) return;
    b4_segments(true);
    b4_fire_both();
    b4_fire_any();
    b4_fire_star();
}

/* ---- boss 5 ------------------------------------------------------------------------------- */

static const delay k_b5_delays[] = {
    {B5_AT(aimed.level), B5_AT(aimed.delay), {0x2d, 0x28, 0x23, 0x1e}, 0xb4},
    {B5_AT(shapes.level), B5_AT(shapes.delay), {7, 6, 5, 4}, 0x28},
    {B5_AT(cross.level), B5_AT(cross.delay), {0, 1, 0, 0}, 5},
};
#define B5_DELAYS (sizeof k_b5_delays / sizeof k_b5_delays[0])

/* 0x4301b0 */
static void b5_health(void)
{
    const uint16_t stage = health_stage(B5_AT(health), B5_AT(stage_health), B5_AT(stage));
    if (B5_GET(age) < 0x20d0) set_delays(k_b5_delays, B5_DELAYS, stage);
    else if (!(B5_GET(age) & 7)) shorten_delays(k_b5_delays, B5_DELAYS);
}

/* The record: x, y, z dwords, three angle words, the four arms' turns, and
 * the bytes behind and mode. An arm that starts or stops turning, and the
 * boss going behind, have their sounds. */
void boss5_follow_course(void)
{
    uint32_t at;
    while (at = B5_GET(course) + B5_GET(place) + rd32(G_ARENA_BASE), rd32(at) == END) {
        uint32_t course;
        do course = rd32(B5_AT(courses) + (core_random() & 0x3cu)); while (course == B5_GET(course));
        B5_SET(course, course);
        B5_SET(place, 0);
    }
    for (uint32_t i = 0; i < 3; i++) B5_SET(point[i], rd32(at + 4 * i));
    wr32(B5_AT(angles[0]), rd16(at + 12));
    wr32(B5_AT(angles[2]), rd16(at + 14));
    wr32(B5_AT(angles[1]), rd16(at + 16));

    const bool was_behind = B5_GET(behind) != 0;
    bool turned[4];
    for (uint32_t i = 0; i < 4; i++) turned[i] = B5_GET(arms[i].spin[0].step) != 0;
    B5_SET(arms[0].spin[0].step, (uint16_t)(int8_t)rd8(at + 18));
    B5_SET(arms[1].spin[2].step, (uint16_t)-(int8_t)rd8(at + 19));
    B5_SET(arms[2].spin[0].step, (uint16_t)-(int8_t)rd8(at + 20));
    B5_SET(arms[3].spin[2].step, (uint16_t)(int8_t)rd8(at + 21));
    B5_SET(behind, rd8(at + 22));
    B5_SET(mode, rd8(at + 23));
    B5_SET(place, B5_GET(place) + 0x18);

    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t arm = (i + 3) % 4;
        const bool turns = B5_GET(arms[arm].spin[0].step) != 0;
        if (!B5_GET(hums) && turns && !turned[arm]) {
            sound(0x4478bf, 0x3e8);
            B5_SET(hums, ~B5_GET(hums));
        }
        if (turns || !turned[arm]) continue;
        if (B5_GET(hums)) {
            sound_stop(0x4c);
            B5_SET(hums, ~B5_GET(hums));
        }
        sound(0x4478e9, 0x3e8);
    }
    if (B5_GET(behind) && !was_behind) sound(0x447b88, 0);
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
        rotate_vertices_scaled(k_arms[i].from, k_arms[i].to, B5_AT(arms[i]));
    }
    for (uint32_t i = 0; i < 4; i++) add_vectors(k_arms[i].to, 0x2b, k_arms[i].x, 0u - 0x69u, k_arms[i].z);
    wr16(G_COUNT, 0x1d8);
    rotate_vertices(0x49e338, G_VERTS, B5_AT(angles));
    project_model(0x1d8, B5_AT(point), B5_AT(x));
    for (uint32_t i = 0; i < 5; i++) step_angles(B5_AT(angles) + 12 * i);

    uint32_t state = 0;
    const uint32_t flash = B5_GET(flash);
    if (flash) {
        B5_SET(flash, flash - 4);
        if (rd32(G_FRAME) & 2) state = rd32(flash + B5_AT(flash_states));
    }
    if (blinks(B5_AT(stage.period), B5_AT(stage.on))) state = 4;
    draw_model(rd32(state + B5_AT(faces)), 0x1da);
}

/* 0x430403: mode 1: four shots crosswise, turning, with a flash around the
 * boss. */
static void b5_fire_cross(void)
{
    if (!due(B5_AT(cross.left))) return;
    const uint16_t from = B5_GET(cross_angle);
    uint32_t angle = from;
    for (int i = 0; i < 4; i++) {
        angle = wrap_index((uint16_t)angle + 0x2d0u);
        wr16(G_SHOT_ANGLE, 0x800);
        wr16(G_SHOT_PAIRS, (uint16_t)(rd16(G_SHOT_MIN) - 2));
        start_object28(B5_GET(x) << 13, B5_GET(y) << 13, 0, 8, angle);
    }
    B5_SET(cross_angle, (uint16_t)wrap_index(from + 0x1b8u));
    const uint32_t s = free_slot100();
    if (s) {
        SET(flash_record, s, frame, 0x4b05cc);
        SET(flash_record, s, age, 0);
        SET(flash_record, s, x, 2);
        SET(flash_record, s, y, 2);
        SET(flash_record, s, at_x, B5_AT(x));    /* it follows the boss */
        SET(flash_record, s, at_y, B5_AT(y));
        SET(flash_record, s, dx, 0xffb1);
        SET(flash_record, s, dy, 0xffbe);
        SET(flash_record, s, w, 0x9f);
        SET(flash_record, s, h, 0x85);
        SET(flash_record, s, every, 1);
        SET(flash_record, s, mask, 0);
        SET(flash_record, s, layer, 0);
        SET(flash_record, s, blend, 8);
        add16_at(FLASHES_COUNT, 1);
    }
    cue_add(0x4bc9c3, 0);
    sound(0x447c99, 0x3e8);
}

/* 0x430529: mode 2: four hazards (0x41bc3e) to the four corners. */
static void b5_fire_hazards(void)
{
    if (!due(B5_AT(shapes.left))) return;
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
        hazard_spawn((uint16_t)(B5_GET(x) - 0xa), (uint16_t)(B5_GET(y) - 8), (uint16_t)(0x168 + 0x2d0 * i), 8);
    }
    cue_add(0x4bc9e8, 0);
    sound(0x447cc3, 0x3e8);
}

/* Boss5_Step (0x42fd83). */
HAND_FN(42fd83)
{
    const entry_regs saved = entry_regs_save();
    if (B5_GET(health)) {
        B5_SET(age, B5_GET(age) + 1);
        b5_health();
        boss5_follow_course();
        if (!B5_GET(behind)) b5_model();
    }
    entry_regs_restore(&saved);
    x86_ret();
}

static void b5_draw(void)
{
    static const gun k_gun = {B5_AT(aimed.left), 0xf, 0x20, 3, 0x578, 0x4bc9a1, 0x447c6f, 0x3e8};
    if (!B5_GET(health)) return;
    if (B5_GET(behind)) {
        b5_model();
        return;
    }
    switch (B5_GET(mode)) {
    case 0: gun_fire(&k_gun, B5_AT(x), B5_AT(range)); break;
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
