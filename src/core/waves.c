/*
 * What the level script brings in (stage C, docs/plan.md), in plain C: the
 * second half of Script_Run (0x41f109 in the original, from 0x41f741; the
 * commands are in script.c). A script stop ends with a number of groups; each
 * group is a kind word and the kind's data (docs/formats.md, "Level
 * scripts"): enemies of one class, pickups, objects, or a boss. An enemy's
 * data goes into the first free record of its class's table, partly from the
 * script and partly from a template picked by an offset in the class's
 * template list. The records are described in enemies.c, movers.c and
 * contacts.c; the bosses in bosses.c.
 *
 * Most of the enemies that fly are left out while a speed list runs
 * (G_SPEED_LIST_ON: the level is being rushed to its end).
 */
#include "core.h"
#include "boss45.h"
#include "script.h"

#define G_GROUPS_LEFT   0x46ffa4u   /* word: the groups still to come (counted in memory) */
#define G_SPEED_LIST_ON 0x4b3ba2u   /* word */
#define G_SCROLL_Y      0x4b1f88u   /* word: the main scroll within the stop's 0x4b0 units */
#define G_SCROLL_STEP   0x4b1f98u   /* word: this frame's scroll */
#define G_DIFFICULTY    0x556abcu   /* dword: 0 .. 2 */
#define G_SHOT_MIN      0x470ff4u   /* word: the slowest bullets (grows with the level) */
#define OFF_SCREEN      0x320u      /* a screen position not known yet */

static uint16_t lo(uint32_t v) { return (uint16_t)v; }

static void copy(uint32_t to, uint32_t from, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) wr8(to + i, rd8(from + i));
}
static void zero(uint32_t at, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) wr8(at + i, 0);
}
static void count_up(uint32_t at, uint16_t n) { wr16(at, lo(rd16(at) + n)); }

/* Script positions are relative to the stop: y moves with the scroll since. */
static uint16_t scrolled(uint16_t y) { return lo(y + rd16(G_SCROLL_Y) - rd16(G_SCROLL_STEP)); }

/* The template a script word picks from a class's list. */
static uint32_t template_of(uint32_t list, uint32_t word_at) { return rd32(list + rd16(word_at)); }

/* 0x4423b2: a target without a position to be near: the only player, or with
 * two players one of them by the random seed. */
static void pick_any_player(void)
{
    const uint32_t mask = rd32(G_PLAYER_MASK);
    if (!(mask & 3)) return;
    const unsigned player = !(mask & 1) || ((mask & 2) && (rd16(G_RANDOM_SEED) & 1));
    wr16(G_TARGET_X, PL_GET(player, x));
    wr16(G_TARGET_Y, PL_GET(player, y));
    wr32(G_TARGET_PLAYER, player ? 4 : 0);
    wr32(G_TARGET_RECORD, PL_AT(player, trail));
}

/* Such a target's x on the playfield. */
static uint16_t any_player_x(void)
{
    pick_any_player();
    return lo(rd16(G_TARGET_X) + rd16(G_SCROLL_X) + 0x20);
}

/* ---- the kinds that are a list of records ---------------------------------------
 * `e` is the free record, `s` the script's data for it. */

/* Kind 2, class 1 (0x41f76b). */
static void fill_enemy1(uint32_t e, uint32_t s)
{
    copy(e, s, offsetof(enemy1_record, kind));
    copy(AT(enemy1_record, e, kind), template_of(0x4711f8u, s + 0x16), sizeof(sprite_kind));
}

/* Kind 0x18, class 3 (0x421222). */
static void fill_enemy3(uint32_t e, uint32_t s)
{
    SET(enemy3_record, e, health, rd16(s));
    SET(enemy3_record, e, x, OFF_SCREEN);
    SET(enemy3_record, e, y, OFF_SCREEN);
    copy(AT(enemy3_record, e, far), s + 2, 0x1c);
    SET(enemy3_record, e, flash, 0);
    wr32(AT(enemy3_record, e, fire_wait), rd32(s + 0x1e));
    for (uint32_t f = 0; f <= 6; f += 2) wr16(AT(enemy3_record, e, left) + f, OFF_SCREEN);      /* .. bottom */
    copy(AT(enemy3_record, e, kind), template_of(0x479624u, s + 0x22), sizeof(model_kind));
    copy(AT(enemy3_record, e, spin), s + 0x24, 0x2c);           /* and all that follows */
}

/* Kind 8, class 4 (0x41fb60). One with no y of its own is thrown
 * from above the screen towards the nearer player. */
static void fill_enemy4(uint32_t e, uint32_t s)
{
    copy(e, s, 8);
    SET(enemy4_record, e, flash, 0);
    SET(enemy4_record, e, enter, rd16(s + 8));
    SET(enemy4_record, e, frame, 2);
    wr32(AT(enemy4_record, e, frame_max), rd32(s + 0xa));
    SET(enemy4_record, e, bob, 0);
    copy(AT(enemy4_record, e, pad_14), s + 0xe, 8);             /* .. wait */
    copy(AT(enemy4_record, e, kind), template_of(0x494014u, s + 0x16), 0x26);        /* and the rest */
    if (rd32(AT(enemy4_record, e, y))) return;

    const uint16_t x = rd16(s + 2);
    pick_nearer_player(0, lo(((int16_t)x >> 5) + GET(enemy4_record, e, kind.w) - rd16(G_SCROLL_X)));
    int16_t y = (int16_t)-(int16_t)GET(enemy4_record, e, kind.h);
    int16_t speed = (int16_t)(((int16_t)rd16(G_TARGET_Y) >> 2) - 0x4b);
    if (speed < 0) {
        y = (int16_t)(y + speed);
        speed = 0;
    }
    if (y <= -0x3c) y = -0x3c;
    SET(enemy4_record, e, y, lo((uint16_t)y));
    SET(enemy4_record, e, enter, (uint16_t)speed);
    const int16_t frames = (int16_t)(speed + 0x51);
    const int16_t dx = (int16_t)(lo((uint32_t)lo(rd16(G_TARGET_X) + rd16(G_SCROLL_X) + 0x20u - GET(enemy4_record, e, kind.w)) << 5) - x);
    int16_t vx = (int16_t)(dx / frames);
    if (vx >= 0x40) vx = 0x40;
    else if (vx < -0x40) vx = -0x40;
    SET(enemy4_record, e, dx, (uint16_t)vx);
}

/* Kind 0xe, the armoured objects (0x41fdd8). */
static void fill_armoured(uint32_t e, uint32_t s)
{
    wr32(AT(armoured_record, e, flags), rd32(s));
    SET(armoured_record, e, y, scrolled(rd16(s + 4)));
    const uint32_t t = template_of(0x49707cu, s + 6);
    copy(AT(armoured_record, e, flash), t, 0x3a);                   /* .. full_health */
    copy(AT(armoured_record, e, dx), s + 8, 0xa);                   /* .. steps */
    SET(armoured_record, e, blend, rd16(t + 0x3a));
}

/* Kind 0x11, class 6 (0x41ff3f). */
static void fill_enemy6(uint32_t e, uint32_t s)
{
    wr32(AT(enemy6_record, e, health), rd32(s));
    const uint32_t path = template_of(0x495148u, s + 4) + rd32(G_ARENA_BASE);
    SET(enemy6_record, e, path, path);
    copy(AT(enemy6_record, e, path_wait), path, 0xa);          /* .. y */
    SET(enemy6_record, e, flash, 0);
    SET(enemy6_record, e, angle, 0);
    copy(AT(enemy6_record, e, burst), s + 6, 0xa);             /* .. burst_delay */
    SET(enemy6_record, e, burst_left, 0);
    copy(AT(enemy6_record, e, gap_wait), s + 0x10, 8);         /* .. sweep_delay */
    SET(enemy6_record, e, sweep, template_of(0x495170u, s + 0x18));
    SET(enemy6_record, e, sweep_left, 0);
    copy(AT(enemy6_record, e, recoil), template_of(0x4953e8u, s + 0x1a), 0x78);       /* .. guns */
    wr32(AT(enemy6_record, e, shot_speed), rd32(s + 0x1c));
    SET(enemy6_record, e, recoil_time, 0);
    copy(AT(enemy6_record, e, path_every), s + 0x20, 0x10);    /* .. path_y */
    count_up(AT(enemy6_record, e, x), rd16(s + 0x2c));
    count_up(AT(enemy6_record, e, y), rd16(s + 0x2e));
}

/* Kind 0x12, class 7 (0x42004d). */
static void fill_enemy7(uint32_t e, uint32_t s)
{
    wr32(AT(enemy7_record, e, health), rd32(s));
    const uint32_t path = template_of(0x495bd0u, s + 4) + rd32(G_ARENA_BASE);
    SET(enemy7_record, e, path, path);
    copy(AT(enemy7_record, e, frame), path, 6);                /* .. y */
    SET(enemy7_record, e, flash, 0);
    copy(AT(enemy7_record, e, guns), s + 6, offsetof(two_guns, left));
    wr32(AT(enemy7_record, e, guns.left), 0);
    wr32(AT(enemy7_record, e, guns.gap_wait), rd32(s + 0x18));
    const uint16_t x = rd16(s + 0x1c);
    SET(enemy7_record, e, offset_x, x == 0x8000 ? any_player_x() : x);          /* 0x8000: over a player */
    copy(AT(enemy7_record, e, frames), template_of(0x495be8u, s + 0x1e), 0x38);       /* .. guns_kind */
    SET(enemy7_record, e, offset_x, lo(GET(enemy7_record, e, offset_x) - GET(enemy7_record, e, w)));
}

/* Kind 0x19, class 8 (0x421303). */
static void fill_enemy8(uint32_t e, uint32_t s)
{
    copy(e, s, 8);
    const uint32_t path = rd32(rd32(s + 8) + 0x4955a0u) + rd32(G_ARENA_BASE);
    SET(enemy8_record, e, path, path);
    copy(AT(enemy8_record, e, x), path, 8);                    /* and y */
    zero(AT(enemy8_record, e, flash), 8);
    uint32_t x = rd32(s + 0xc);
    if (x == 0x80000000u) x = (uint32_t)any_player_x() << 16;   /* over a player */
    SET(enemy8_record, e, drift, x);
    copy(AT(enemy8_record, e, frame), s + 0x10, 0x1e);         /* .. guns.salvo_delay */
    wr32(AT(enemy8_record, e, guns.left), 0);
    wr32(AT(enemy8_record, e, guns.gap_wait), rd32(s + 0x2e));
    SET(enemy8_record, e, bomb_spread, rd16(s + 0x32));
    copy(AT(enemy8_record, e, frames), template_of(0x4955a8u, s + 0x34), 0x5a);       /* .. cue */
    wr32(AT(enemy8_record, e, frame_every), rd32(s + 0x36));
    SET(enemy8_record, e, drift, GET(enemy8_record, e, drift) - ((uint32_t)GET(enemy8_record, e, w) << 15));
}

/* Kind 0x16, class 9 (0x4210cb). */
static void fill_enemy9(uint32_t e, uint32_t s)
{
    SET(enemy9_record, e, health, rd16(s));
    SET(enemy9_record, e, state, 0);
    copy(AT(enemy9_record, e, x), s + 2, 8);                   /* and y */
    copy(AT(enemy9_record, e, frame), s + 0xa, 0xa);           /* .. dy */
    SET(enemy9_record, e, flash, 0);
    copy(AT(enemy9_record, e, fire_wait), s + 0x14, 8);        /* .. near_y */
    SET(enemy9_record, e, dives, rd16(s + 0x1c));
    copy(AT(enemy9_record, e, kind), template_of(0x495e00u, s + 0x1e), sizeof(sprite_kind));
    SET(enemy9_record, e, path_speed, rd16(s + 0x20));
}

/* Kind 0x1a, class 10 (0x421402). */
static void fill_class10(uint32_t e, uint32_t s)
{
    copy(e, s, 6);
    const uint32_t path = rd32(s + 6) + rd32(G_ARENA_BASE);
    SET(enemy10_record, e, path, path);
    copy(AT(enemy10_record, e, no_fire), path, 8);             /* .. frame */
    SET(enemy10_record, e, flash, 0);
    copy(AT(enemy10_record, e, wait), s + 0xa, 0x18);          /* .. speed_max */
    copy(AT(enemy10_record, e, frames), template_of(0x496098u, s + 0x22), 0x22);      /* .. gun_y */
    SET(enemy10_record, e, speed_min, rd16(s + 0x24));
}

/* Kind 0x13, objects 1 (0x420129). */
static void fill_object1(uint32_t e, uint32_t s)
{
    SET(object1_record, e, state, 1);
    const uint32_t frames = template_of(0x496338u, s);
    SET(object1_record, e, moves, frames + 0xa);
    copy(AT(object1_record, e, no_fire), frames, 0xa);         /* .. dy */
    SET(object1_record, e, x, rd16(s + 2));
    SET(object1_record, e, y, scrolled(rd16(s + 4)));
    wr32(AT(object1_record, e, fire_left), rd32(s + 6));
    copy(AT(object1_record, e, kind), template_of(0x496608u, s + 0xa), sizeof(object1_kind));
    SET(object1_record, e, clock, 0);
}

/* Kinds 0x14 and 0x17, objects 2 and 3 (0x4201d2, 0x421173): the same but
 * for the templates (n bytes, up to shot_max), and three words more in the
 * latter. */
static void fill_object23(uint32_t e, uint32_t s, uint32_t templates, uint32_t n)
{
    SET(gun_object, e, state, 1);
    const uint32_t frames = template_of(0x496654u, s);
    SET(gun_object, e, pairs, frames + 4);
    wr32(AT(gun_object, e, no_fire), rd32(frames));
    SET(gun_object, e, x, rd16(s + 2));
    SET(gun_object, e, y, scrolled(rd16(s + 4)));
    wr32(AT(gun_object, e, picture), 0);                       /* and clock */
    copy(AT(gun_object, e, fire_left), s + 6, 0xc);                 /* .. mode */
    copy(AT(gun_object, e, pictures), template_of(templates, s + 0x12), n);
    wr16(AT(gun_object, e, pictures) + n, rd16(s + 0x14));
}
static void fill_object2(uint32_t e, uint32_t s)
{
    fill_object23(e, s, 0x4966a4u, offsetof(object2_record, shot_max) - offsetof(gun_object, pictures));
    SET(gun_object, e, y, lo(GET(gun_object, e, y) - GET(gun_object, e, h) * 0x3cu));
}
static void fill_object3(uint32_t e, uint32_t s)
{
    fill_object23(e, s, 0x496800u, offsetof(object3_record, shot_max) - offsetof(gun_object, pictures));
    wr32(AT(object3_record, e, to), 0x36);                     /* and way: 0 */
    SET(object3_record, e, direction, 0x36);
    SET(gun_object, e, y, lo(GET(gun_object, e, y) - GET(gun_object, e, h) * 0x3cu));
}

/* Kind 0x23, the last level's turrets (0x422767). */
static void fill_turret(uint32_t e, uint32_t s)
{
    SET(final_gun, e, health, 0xbb8);
    SET(final_gun, e, age, 1);
    SET(final_gun, e, x, rd16(s));
    SET(final_gun, e, y, scrolled(rd16(s + 2)));
    zero(AT(final_gun, e, direction), 0x14);
    wr32(AT(final_gun, e, volley_wait), rd32(s + 4));     /* (its two words) */
    zero(AT(final_gun, e, volley), 8);
    wr32(AT(final_gun, e, speed), rd32(s + 8));           /* (and the delay) */
    SET(final_gun, e, wait.left, 0);
    SET(final_gun, e, wait.flash, rd16(s + 0xc));
}

/* The spread from a mover's end points (0x414091): steps and, from their
 * rounding, the end it will really reach. */
static void aim_mover(uint32_t m, uint32_t from, uint32_t to, uint32_t step, uint32_t end, int32_t frames)
{
    const int32_t v = (int32_t)(to - rd32(m + from)) / frames;
    wr32(m + step, (uint32_t)v);
    wr32(m + end, (uint32_t)v * (uint32_t)frames + rd32(m + from));
}

/* Kind 0x1b, the moving objects of movers.c (0x4214c3, 0x414026): from a
 * random place above the screen to a random place at its bottom, in 0x46 to
 * 0xc5 frames, the first frame and the way it turns at random. */
static void fill_mover(uint32_t m, uint32_t s)
{
    const uint32_t t = template_of(0x4aa280u, s);
    SET(mover_record, m, age, 1);
    copy(AT(mover_record, m, last), t, 0x14);
    copy(AT(mover_record, m, w), t + 0x14, 8);
    SET(mover_record, m, every, rd16(s + 2));
    SET(mover_record, m, boxed, rd16(t + 0x1c));

    const uint32_t room = 0x190 - GET(mover_record, m, w);
    SET(mover_record, m, x, core_random() * room);
    SET(mover_record, m, y, 0u - (GET(mover_record, m, h) << 16));
    const uint32_t r = core_random(), frames = GET(mover_record, m, last);
    if (!frames) rt_divide_error();
    const uint32_t frame = (r % frames) & ~3u;
    SET(mover_record, m, frame, frame);
    SET(mover_record, m, frame_step, (frame & 8) - 4);
    const int32_t time = (rd16(G_RANDOM_SEED) & 0x7f) + 0x46;
    aim_mover(m, 4, core_random() * room, 0xc, 0x3c, time);
    aim_mover(m, 8, 0xc80000, 0x10, 0x40, time);
}

/* Kind 0x1f, objects 4 (0x42236c). */
static void fill_object4(uint32_t e, uint32_t s)
{
    SET(object4_record, e, used, 1);
    SET(object4_record, e, x, rd16(s));
    SET(object4_record, e, y, scrolled(rd16(s + 2)));
    SET(object4_record, e, wait, rd32(s + 4));
    SET(object4_record, e, at, 0);
    copy(AT(object4_record, e, start), s + 8, 0x12);
}

/* size: of the script's data; limit: a full table leaves the rest out (0:
 * the original does not check); in_use: the field that tells (a word, or a
 * dword at wide_at). */
typedef struct {
    uint8_t kind, size, limit;
    bool rush_skips;                 /* left out while a speed list runs */
    bool wide;                       /* the in-use test is a dword, at +use */
    uint8_t use;
    uint16_t stride;
    uint32_t count, before;          /* the count word; the record before the first */
    void (*fill)(uint32_t e, uint32_t s);
} record_kind;

static const record_kind k_records[] = {
    {0x02, 0x18, 0, true, false, 0, sizeof(enemy1_record), ENEMIES1_COUNT, ENEMIES1, fill_enemy1},
    {0x08, 0x18, 0, true, false, 0, sizeof(enemy4_record), ENEMIES4_COUNT, ENEMIES4, fill_enemy4},
    {0x0e, 0x12, 0, false, false, 0, 0x4c, ARMOURED_COUNT, ARMOURED, fill_armoured},
    {0x11, 0x30, 0, true, false, 0, sizeof(enemy6_record), ENEMIES6_COUNT, ENEMIES6, fill_enemy6},
    {0x12, 0x20, 0, true, false, 0, sizeof(enemy7_record), ENEMIES7_COUNT, ENEMIES7, fill_enemy7},
    {0x13, 0x0c, 0, true, false, 0, 0x44, OBJECTS1_COUNT, OBJECTS1, fill_object1},
    {0x14, 0x16, 0, false, false, 0, 0x52, OBJECTS2_COUNT, OBJECTS2, fill_object2},
    {0x16, 0x22, 0, true, false, 0, sizeof(enemy9_record), ENEMIES9_COUNT, ENEMIES9, fill_enemy9},
    {0x17, 0x16, 0, false, false, 0, 0x54, OBJECTS3_COUNT, OBJECTS3, fill_object3},
    {0x18, 0x50, 0, true, false, 0, sizeof(enemy3_record), ENEMIES3_COUNT, ENEMIES3, fill_enemy3},
    {0x19, 0x3a, 0, true, false, 0, sizeof(enemy8_record), ENEMIES8_COUNT, ENEMIES8, fill_enemy8},
    {0x1a, 0x26, 0, true, false, 0, sizeof(enemy10_record), ENEMIES10_COUNT, ENEMIES10, fill_class10},
    {0x1b, 0x04, 100, true, true, 0, 0x46, MOVERS_COUNT, MOVERS, fill_mover},
    {0x1f, 0x1a, 4, false, false, 0, 0x20, OBJECTS4_COUNT, OBJECTS4, fill_object4},
    {0x23, 0x0e, 0, false, true, 4, sizeof(final_gun), FB_AT(turrets), FINAL_TURRETS, fill_turret},
};

static uint32_t next_free(const record_kind *k, uint32_t e)
{
    do e += k->stride; while (k->wide ? rd32(e + k->use) != 0 : rd16(e + k->use) != 0);
    return e;
}

static uint32_t spawn_records(const record_kind *k, uint32_t s)
{
    uint16_t n = rd16(s);
    s += 2;
    if (k->rush_skips && rd16(G_SPEED_LIST_ON)) return s + lo((uint32_t)k->size * n);
    uint32_t e = k->before;
    if (!k->limit) count_up(k->count, n);
    do {                                                       /* (0 of them would be 65536) */
        if (!k->limit) {
            e = next_free(k, e);
            k->fill(e, s);
        } else if (rd16(k->count) != k->limit) {
            k->fill(next_free(k, k->before), s);
            count_up(k->count, 1);
        }
        s += k->size;
    } while (--n);
    return s;
}

/* ---- the kinds of their own ------------------------------------------------------ */

/* A capsule whose content is "a ship part": bits 0-8 of the word are the
 * ships it may belong to (0x41f853). The first of them of which neither player
 * has everything (in both part sets), and of it the highest part missing in
 * the first set: the ship times 3, plus the part, plus 1 in the high byte;
 * 0x8000 if there is none. A ship without any part in the first set is passed
 * over, but its first part stands if nothing better follows. */
static uint16_t ship_part(uint16_t ships)
{
    const uint32_t have = PL_GET(0, parts) | PL_GET(1, parts), have2 = PL_GET(0, parts_done) | PL_GET(1, parts_done);
    uint16_t content = 0x8000;
    for (unsigned ship = 0; ship < 9; ship++) {
        if (!(ships >> ship & 1)) continue;
        const uint32_t parts = have >> (ship * 3) & 7, parts2 = have2 >> (ship * 3) & 7;
        if (parts == 7 || parts2 == 7) continue;
        content = lo((ship * 3 + 1) << 8);
        if (!parts) continue;
        unsigned part = 2;
        while (parts >> part & 1) part--;
        return lo(content + (part << 8));
    }
    return content;
}

/* Kind 4, pickups (0x41f7e0): x, y and a list of contents, one of which the
 * random seed picks. */
static uint32_t spawn_pickups(uint32_t s)
{
    uint16_t n = rd16(s);
    s += 2;
    count_up(CAPSULES_CLOSED, n);
    uint32_t e = CAPSULES;
    do {
        do e += 8; while (GET(capsule_record, e, state));
        SET(capsule_record, e, state, 1);
        SET(capsule_record, e, x, rd16(s));
        SET(capsule_record, e, y, scrolled(rd16(s + 2)));
        const uint16_t choices = rd16(s + 4);
        if (!(uint8_t)choices) rt_divide_error();
        uint16_t content = rd16(s + 6 + (uint32_t)(rd8(G_RANDOM_SEED) % (uint8_t)choices) * 2);
        s += lo((choices + 3u) * 2);
        if ((content & 0xfe00) == 0xfc00) content = ship_part(content);
        SET(capsule_record, e, contents, content);
    } while (--n);
    return s;
}

/* Kind 5, class 2 (0x41f8e5): a formation of 3D models flying from one of four
 * sets of places (by the random seed) to the script's and off to one of four
 * other sets, each a little later and turned a little further than the last. */
static uint32_t spawn_enemy2(uint32_t s)
{
    if (rd16(G_SPEED_LIST_ON)) return s + 0x28;
    uint16_t n = rd16(s + 2);
    count_up(ENEMIES2_COUNT, n);
    uint32_t place = rd32(s + 6);
    const uint16_t seed = rd16(G_RANDOM_SEED);
    uint32_t from = 0x47125cu + (seed & 3) * 0x60u, away = 0x4713dcu + (seed >> 2 & 3) * 0x60u;
    uint16_t turn1 = 0, turn2 = 0, wait = 0, stay = rd16(s + 4);
    uint32_t e = ENEMIES2;
    do {
        do e += sizeof(enemy2_record); while (GET(enemy2_record, e, health));
        SET(enemy2_record, e, health, rd16(s));
        SET(enemy2_record, e, x, OFF_SCREEN);
        SET(enemy2_record, e, y, OFF_SCREEN);
        SET(enemy2_record, e, state, 1);
        SET(enemy2_record, e, stay, stay);
        copy(AT(enemy2_record, e, pos), from, 0xc);
        copy(AT(enemy2_record, e, dest), place, 0xc);
        wr32(0x46ff6cu, rd32(s + 0x18));
        plan_move(AT(enemy2_record, e, dest), AT(enemy2_record, e, pos), AT(enemy2_record, e, arrive));
        wr32(0x46ff6cu, rd32(s + 0x1c));
        uint32_t kept[3];
        for (uint32_t i = 0; i < 3; i++) kept[i] = rd32(AT(enemy2_record, e, dest) + 4 * i);
        plan_move(away, AT(enemy2_record, e, dest), AT(enemy2_record, e, leave));
        for (uint32_t i = 0; i < 3; i++) wr32(AT(enemy2_record, e, dest) + 4 * i, kept[i]);
        SET(enemy2_record, e, spin[0].angle, turn1);
        SET(enemy2_record, e, spin[0].step, rd16(s + 0xa));
        SET(enemy2_record, e, spin[1].angle, turn2);
        SET(enemy2_record, e, spin[1].step, rd16(s + 0xc));
        SET(enemy2_record, e, spin[2].angle, 0);
        SET(enemy2_record, e, spin[2].step, rd16(s + 0xe));
        turn1 = lo(turn1 + 0xb4u);
        turn2 = lo(turn2 + 0x5au);
        SET(enemy2_record, e, fire_wait, rd16(s + 0x26));
        copy(AT(enemy2_record, e, fire_delay), s + 0x10, 6);
        for (uint32_t f = 0; f <= 6; f += 2) wr16(AT(enemy2_record, e, left) + f, OFF_SCREEN);
        SET(enemy2_record, e, flash, 0);
        copy(AT(enemy2_record, e, kind), template_of(0x471a48u, s + 0x16), sizeof(model_kind));
        SET(enemy2_record, e, wait, wait);
        wr32(AT(enemy2_record, e, shot_step), rd32(s + 0x22));
        from += 0xc;
        away += 0xc;
        place += 0xc;
        wait = lo(wait + rd16(s + 0x20));
        stay = lo(stay - 2u * rd16(s + 0x20));
    } while (--n);
    /* The shared scratch block, where the original keeps these. */
    wr16(0x46ff3cu, turn1);
    wr16(0x46ff3eu, turn2);
    wr16(0x46ff40u, 0);
    wr16(0x46ff42u, wait);
    wr16(0x46ff44u, stay);
    wr32(0x46ff70u, from);
    wr32(0x46ff74u, away);
    wr32(0x46ff78u, place);
    return s + 0x28;
}

/* Kind 0xc (0x41fc90): an object that brings in its own list (the rest of the
 * group's data, +c) as it goes. */
static uint32_t spawn_carrier(uint32_t s)
{
    count_up(CARRIERS_COUNT, 1);
    uint32_t e = CARRIERS;
    do e += sizeof(carrier_record); while (GET(carrier_record, e, state));
    SET(carrier_record, e, state, 1);
    SET(carrier_record, e, x, rd16(s));
    SET(carrier_record, e, y, scrolled(rd16(s + 2)));
    copy(AT(carrier_record, e, dx), s + 6, 6);
    SET(carrier_record, e, steps, s + 0xc);
    SET(carrier_record, e, light, 0);
    SET(carrier_record, e, fire_left, rd16(0x4711bcu));
    return s + rd16(s + 4);
}

/* Kind 0xd, class 5 (0x41fd11): files of ships, each ship's shots and delay
 * a step behind the one before. */
static uint32_t spawn_enemy5(uint32_t s)
{
    if (rd16(s)) {
        wr16(0x494584u, rd16(s));
        wr16(0x494586u, rd16(s + 2));
    }
    uint16_t files = rd16(s + 4);
    const uint16_t type = rd16(s + 6);
    s += 8;
    if (rd16(G_SPEED_LIST_ON)) return s + lo(0x1cu * files);
    uint32_t e = ENEMIES5;
    do {
        uint16_t n = rd16(s), behind = 0;
        count_up(ENEMIES5_COUNT, n);
        do {
            do e += sizeof(enemy5_record); while (GET(enemy5_record, e, health));
            copy(e, s + 2, offsetof(enemy5_record, wait));
            SET(enemy5_record, e, wait, lo(behind + rd16(s + 0x1a)));
            SET(enemy5_record, e, type, type);
            copy(AT(enemy5_record, e, kind), template_of(0x494588u, s + 0x18), 0x24);     /* and frame_wrap */
            SET(enemy5_record, e, flash, 0);
            count_up(AT(enemy5_record, e, fire_wait), behind);
            behind = lo(behind + rd16(s + 0x16));
        } while (--n);
        s += 0x1c;
    } while (--files);
    return s;
}

/* Kind 0x10, a big enemy (0x41fe56): its ten parts' health from the script,
 * its trail off the screen, its first path. */
static uint32_t spawn_big_enemy(uint32_t s)
{
    count_up(BIG_ENEMIES_COUNT, 1);
    uint32_t e = BIG_ENEMIES;
    do e += sizeof(big_enemy_record); while (GET(big_enemy_record, e, health));
    wr32(AT(big_enemy_record, e, health), rd32(s));
    copy(AT(big_enemy_record, e, tail_frame), s + 4, 0x28);
    for (uint32_t i = 0; i < 10; i++) {
        SET(big_enemy_record, e, flinches[i].hits, 6);
        SET(big_enemy_record, e, flinches[i].left, 0);
    }
    for (uint32_t i = 0; i < 210 * sizeof(trail_point) / 4; i++) wr32(AT(big_enemy_record, e, trail) + 4 * i, 0x2000200);
    SET(big_enemy_record, e, flags, rd16(s + 0x2c));
    s += 0x2e;
    SET(big_enemy_record, e, age, 0);
    SET(big_enemy_record, e, neck_delay, rd16(s));
    SET(big_enemy_record, e, neck_wait, rd16(s));
    SET(big_enemy_record, e, tail_delay, rd16(s + 2));
    SET(big_enemy_record, e, tail_wait, rd16(s + 2));
    SET(big_enemy_record, e, ray_every, rd16(s + 4));
    SET(big_enemy_record, e, rays_left, 0);
    SET(big_enemy_record, e, faster_from, rd16(s + 6));
    wr16(0x49790au, rd16(0x49790au) | rd16(s + 8));
    SET(big_enemy_record, e, path, big_enemy_path(e));
    return s + 0xa;
}

/* ---- the bosses --------------------------------------------------------------------
 * Everything a boss keeps is set when it appears: stretches of zeros, then
 * the values that are not 0. Its health goes by the difficulty (a sixteenth
 * of it is one damage stage). */
typedef struct { uint32_t at; uint16_t len; } span;
typedef struct { uint32_t at, v; } value;

#define SET_UP(zeros, words, dwords)                                                              \
    do {                                                                                          \
        for (unsigned i_ = 0; i_ < sizeof(zeros) / sizeof *(zeros); i_++) zero((zeros)[i_].at, (zeros)[i_].len); \
        for (unsigned i_ = 0; i_ < sizeof(words) / sizeof *(words); i_++) wr16((words)[i_].at, (uint16_t)(words)[i_].v); \
        for (unsigned i_ = 0; i_ < sizeof(dwords) / sizeof *(dwords); i_++) wr32((dwords)[i_].at, (dwords)[i_].v); \
    } while (0)

static bool boss_health(const uint16_t health[3], uint16_t *v)
{
    const uint32_t d = rd32(G_DIFFICULTY);
    if (d < 3) *v = health[d];
    return d < 3;
}
static void health16(uint32_t at, const uint16_t health[3])    /* and the stage after it */
{
    uint16_t v;
    if (!boss_health(health, &v)) return;
    wr16(at, v);
    wr16(at + 2, v >> 4);
}
static void health32(uint32_t at, const uint16_t health[3])
{
    uint16_t v;
    if (!boss_health(health, &v)) return;
    wr32(at, v);
    wr32(at + 4, v >> 4);
}

/* A gun that gets faster with the boss's damage: bullet speed and delay now,
 * then both for the three later stages (speeds one up, delays `less` down). */
static void gun_stages(uint32_t at, uint32_t speed, uint16_t delay, uint16_t less)
{
    SET(gun_ramp, at, value, speed);
    SET(gun_ramp, at, delay, delay);
    for (uint32_t i = 0; i < 3; i++) {
        SET(gun_ramp, at, later_values[i], speed + i);
        SET(gun_ramp, at, later_delays[i], lo(delay - i * less));
    }
}
static void gun_stages16(uint32_t at, uint16_t speed, uint16_t delay, uint16_t less)
{
    SET(gun_ramp16, at, value, speed);
    SET(gun_ramp16, at, delay, delay);
    for (uint32_t i = 0; i < 3; i++) {
        SET(gun_ramp16, at, later_values[i], lo(speed + i));
        SET(gun_ramp16, at, later_delays[i], lo(delay - i * less));
    }
}

/* Kind 0x15, the level-2 boss (0x420279). */
static uint32_t spawn_boss2(uint32_t s)
{
    static const uint16_t k_health[3] = {0x1e00, 0x2400, 0x2800};
    static const span k_zero[] = {
        {B2_AT(age), 4}, {B2_AT(drift_dx), 8}, {B2_AT(x), 0x14}, {B2_AT(phase_start), 2}, {B2_AT(mode), 4},
        {B2_AT(to_player), 4}, {B2_AT(distance), 4}, {B2_AT(speed.value), 4}, {B2_AT(rings_on), 0xa}, {B2_AT(spin_speed), 0x12},
        {B2_AT(ring_left), 4}, {B2_AT(kick), 6}, {B2_AT(volley.on), 0xe}, {B2_AT(volley_left), 0x14}, {B2_AT(waves.on), 8},
        {B2_AT(wave_left), 2}, {B2_AT(wave_y), 8}, {B2_AT(mines.on), 8}, {B2_AT(mine_left), 0x12}, {B2_AT(phases_begun), 8},
        {B2_AT(falls), 2}, {B2_AT(depth), 0x18}, {B2_AT(wreck_arms[0].shoulder.x), 0xb6}, {B2_AT(frames_left), 8},
        {B2_AT(flash_states), 8}, {B2_AT(stage.stage), 6},
    };
    static const value k_words[] = {
        {B2_AT(stagger), 0x64}, {B2_AT(arms_level), 0x6e}, {B2_AT(arm3_level), 0x3b6}, {B2_AT(arm4_level), 0x3b6},
        {B2_AT(body_level), 0x7d0}, {B2_AT(arms_wait.delay), 0x6e}, {B2_AT(arms_wait.left), 0x6e},
        {B2_AT(arm3_wait.delay), 0x3b6}, {B2_AT(arm3_wait.left), 0x3b6}, {B2_AT(arm4_wait.delay), 0x3b6},
        {B2_AT(arm4_wait.left), 0x1f4}, {B2_AT(body_wait.delay), 0x7d0}, {B2_AT(body_wait.left), 0x7d0},
        {B2_AT(rings_wait.delay), 0x3e8}, {B2_AT(rings_wait.left), 1}, {B2_AT(ring_delay), 0xa},
        {B2_AT(kick_wait.delay), 0x44c}, {B2_AT(volley_wait.level), 0x3e8}, {B2_AT(volley_wait.delay), 0x3e8},
        {B2_AT(volley_wait.left), 1}, {B2_AT(waves_wait.level), 0x578}, {B2_AT(waves_wait.delay), 0x578},
        {B2_AT(waves_wait.left), 0x578}, {B2_AT(wave_flash), 5}, {B2_AT(mines_wait.delay), 0x1f4},
        {B2_AT(mines_wait.left), 0x64}, {B2_AT(mine_delay), 0x23},
    };
    static const value k_dwords[] = {
        {B2_AT(drift_left), 1}, {B2_AT(turn_step), 0x8000}, {B2_AT(phase_left), 1}, {B2_AT(range), 0xe7ef0},
        {B2_AT(speed.target), 0x30000}, {B2_AT(speed.step), 0x1000}, {B2_AT(smoke.spread), 0x12c},
    };
    /* Per arm: health, the side it turns to, its lower part's angle, first frame, path. */
    static const struct { uint16_t health; uint32_t side, lower, frame, path; } k_arm[BOSS2_ARMS] = {
        {0x1680, 0xffffffff, 0x3c0000, 0, 0x5fd99b}, {0x1680, 1, 0xffc40000, 0x60, 0x5fe4df},
        {0x17c0, 1, 0xffd30000, 0x30, 0x5ff023}, {0x17c0, 0xffffffff, 0x2d0000, 0x9c, 0x5ffb67},
    };
    B2_SET(kick_wait.left, rd16(s));
    B2_SET(next_drift, rd32(s + 2));
    B2_SET(next_phase, rd32(s + 6));
    copy(B2_AT(on), s + 0xa, 8);
    copy(B2_AT(origin_x), s + 0x12, 8);
    health16(B2_AT(health), k_health);
    SET_UP(k_zero, k_words, k_dwords);
    for (unsigned i = 0; i < BOSS2_ARMS; i++) {
        const uint32_t e = B2_AT(arms[i]);
        zero(e + 4, sizeof(boss2_arm) - 4);
        SET(limb_record, e, health, k_arm[i].health);
        SET(limb_record, e, stage_health, (uint16_t)(k_arm[i].health == 0x1680 ? 0x16a : 0x183));
        SET(limb_record, e, side, k_arm[i].side);
        SET(limb_record, e, stagger, 0x64);
        SET(limb_record, e, lower_fixed, k_arm[i].lower);
        SET(limb_record, e, gun_frame, k_arm[i].frame);
        SET(limb_record, e, motion.draws_in, 1);
        SET(limb_record, e, motion.next_path, k_arm[i].path);
        SET(limb_record, e, motion.step, 0x800);
        SET(limb_record, e, motion.limit, 0x10000);
    }
    const uint16_t level = rd16(G_SHOT_MIN);
    gun_stages(B2_AT(volley_shots), level + 3u, lo(0x19u - 2u * level), 2);
    gun_stages16(B2_AT(waves_shots), lo(level + 1u), lo(0x32u - 4u * level), 4);
    return s + 0x1a;
}

/* Kind 0x1c, the level-3 boss (0x421539). */
static uint32_t spawn_boss3(uint32_t s)
{
    static const uint16_t k_health[3] = {0x2260, 0x2940, 0x2dd5};
    static const span k_zero[] = {
        {B3_AT(age), 4}, {B3_AT(x), 0x14}, {B3_AT(phase_start), 2}, {B3_AT(mode), 8}, {B3_AT(speed.value), 4},
        {B3_AT(scale.value), 4}, {B3_AT(kick), 6}, {B3_AT(fans.on), 0xe}, {B3_AT(fans_left), 2}, {B3_AT(salvos.on), 8},
        {B3_AT(salvos_speed), 6}, {B3_AT(salvos_left), 2}, {B3_AT(mines.on), 8}, {B3_AT(mines_speed), 6},
        {B3_AT(mines_left), 2}, {B3_AT(waves.on), 8}, {B3_AT(wave_left), 2}, {B3_AT(muzzle_y), 8}, {B3_AT(flame_y), 0x10},
        {B3_AT(trunk.on.at), 4}, {B3_AT(trunk.draws_in), 0x24}, {B3_AT(smoke.level), 8}, {B3_AT(unused_480), 6},
        {B3_AT(unused_480[2]), 8}, {B3_AT(flash_states), 8}, {B3_AT(stage.stage), 6}, {B3_AT(flame_frame), 4},
    };
    static const value k_words[] = {
        {B3_AT(stagger), 0x64}, {B3_AT(limbs_level), 0x5a}, {B3_AT(head_level), 0x4b0}, {B3_AT(limbs_wait.delay), 0x64},
        {B3_AT(limbs_wait.left), 0x64}, {B3_AT(head_wait.delay), 0x4b0}, {B3_AT(head_wait.left), 0x4b0},
        {B3_AT(kick_wait.delay), 0x44c}, {B3_AT(fans_wait.level), 0x320}, {B3_AT(fans_wait.delay), 0x320},
        {B3_AT(fans_wait.left), 0x190}, {B3_AT(salvos_wait.level), 0x4b0}, {B3_AT(salvos_wait.delay), 0x4b0},
        {B3_AT(salvos_wait.left), 1}, {B3_AT(mines_wait.level), 0x3e8}, {B3_AT(mines_wait.delay), 0x3e8},
        {B3_AT(mines_wait.left), 1}, {B3_AT(mines_delay), 0x20}, {B3_AT(waves_wait.level), 0x578},
        {B3_AT(waves_wait.delay), 0x578}, {B3_AT(waves_wait.left), 0x578}, {B3_AT(wave_flash), 5}, {B3_AT(B3_FAR_AWAY), 1},
    };
    static const value k_dwords[] = {
        {B3_AT(turn_step), 0x18000}, {B3_AT(phase_left), 1}, {B3_AT(range), 0xe7ef0}, {B3_AT(speed.target), 0x40000},
        {B3_AT(speed.step), 0x200}, {B3_AT(scale.target), 0x400}, {B3_AT(scale.step), 4}, {B3_AT(trunk.on.path), 0x56c6db},
        {B3_AT(trunk.reach), 0x10000}, {B3_AT(depth), 0x4000}, {B3_AT(smoke.spread), 0x12c},
    };
    /* Its four limbs: the side, its parts' angles, the path. */
    static const struct { uint32_t side, upper, lower, path; } k_limb[BOSS3_LIMBS] = {
        {0xffffffff, 0xffc40000, 0xffdd0000, 0x56c6ab}, {1, 0x3c0000, 0x230000, 0x56c6b7},
        {1, 0xfff60000, 0xffd30000, 0x56c6c3}, {0xffffffff, 0xa0000, 0x2d0000, 0x56c6cf},
    };
    B3_SET(kick_wait.left, rd16(s));
    B3_SET(wreck_left, rd32(s + 2));
    B3_SET(next_phase, rd32(s + 6));
    copy(B3_AT(on), s + 0xa, 8);
    copy(B3_AT(origin_x), s + 0x12, 8);
    health16(B3_AT(health), k_health);
    SET_UP(k_zero, k_words, k_dwords);
    for (unsigned i = 0; i < BOSS3_LIMBS; i++) {
        const uint32_t e = B3_AT(limbs[i]);
        zero(e, sizeof(limb_record));
        SET(limb_record, e, side, k_limb[i].side);
        SET(limb_record, e, stagger, 0x64);
        SET(limb_record, e, upper_fixed, k_limb[i].upper);
        SET(limb_record, e, lower_fixed, k_limb[i].lower);
        SET(limb_record, e, motion.on.path, k_limb[i].path);
        SET(limb_record, e, motion.reach, 0x10000);
    }
    const uint16_t level = rd16(G_SHOT_MIN);
    gun_stages(B3_AT(fans_shots), level - 2u, lo(0x1du - 2u * level), 2);
    gun_stages(B3_AT(salvos_shots), level + 1u, lo(0x22u - 2u * level), 2);
    gun_stages16(B3_AT(waves_shots), lo(level - 1u), lo(0x3au - 4u * level), 4);
    return s + 0x1a;
}

/* Kind 0x1d, the level-4 boss (0x421f84): nine segments, and its first path
 * (0x42f6c3). */
static uint32_t spawn_boss4(uint32_t s)
{
    static const uint16_t k_health[3] = {0x6590, 0x715f, 0x7ba4};
    static const value k_words[] = {
        {B4G_AT(mode), 0}, {B4G_AT(head.level), 0x1f4}, {B4G_AT(head.delay), 0x1f4}, {B4G_AT(head.left), 0x1f4}, {B4G_AT(tail.level), 0x15e},
        {B4G_AT(tail.delay), 0x15e}, {B4G_AT(tail.left), 0x15e}, {B4G_AT(rays.level), 0x23}, {B4G_AT(rays.delay), 0x23}, {B4G_AT(rays.left), 1},
        {B4G_AT(star.level), 0xa}, {B4G_AT(star.delay), 0xa}, {B4G_AT(star.left), 1}, {B4G_AT(any.level), 0x78}, {B4G_AT(any.delay), 0x78}, {B4G_AT(any.left), 0x78},
    };
    health16(B4_AT(health), k_health);
    B4_SET(age, 0);
    B4_SET(speed, 0x58);
    for (uint32_t i = 0; i < 9; i++) {
        B4_SET(segments[i].behind, 1);
        B4_SET(segments[i].hits, 4);
        B4_SET(segments[i].flash, 0);
    }
    for (unsigned i = 0; i < sizeof k_words / sizeof *k_words; i++) wr16(k_words[i].at, (uint16_t)k_words[i].v);
    boss4_start_course();
    return s;
}

/* Kind 0x1e, the level-5 boss (0x422198), and its first move (0x42fdb8). */
static uint32_t spawn_boss5(uint32_t s)
{
    static const uint16_t k_health[3] = {0x3e80, 0x476d, 0x4f8b};
    static const span k_zero[] = {
        {B5_AT(age), 4}, {B5_AT(place), 4}, {B5_AT(flash), 4}, {B5_AT(hums), 4}, {B5_AT(arms[0].spin[0].step), 0x12}, {B5_AT(arms[1].spin[2].step), 2},
        {B5_AT(arms[2].spin[0].step), 0x12}, {B5_AT(arms[3].spin[2].step), 2}, {B5_AT(cross_angle), 2},
    };
    static const value k_words[] = {
        {B5_AT(arms[0].spin[0].angle), 0x708}, {B5_AT(arms[1].spin[2].angle), 0x438}, {B5_AT(arms[2].spin[0].angle), 0x438}, {B5_AT(arms[3].spin[2].angle), 0x708}, {B5_AT(cross.level), 8},
        {B5_AT(cross.delay), 8}, {B5_AT(cross.left), 1}, {B5_AT(aimed.level), 0x1f4}, {B5_AT(aimed.delay), 0x1f4}, {B5_AT(aimed.left), 0x1f4},
        {B5_AT(shapes.level), 0x5a}, {B5_AT(shapes.delay), 0x5a}, {B5_AT(shapes.left), 0x5a},
    };
    static const value k_dwords[] = {{B5_AT(course), 0x57ec42}};
    health16(B5_AT(health), k_health);
    SET_UP(k_zero, k_words, k_dwords);
    boss5_follow_course();
    return s;
}

/* Kinds 0x20, 0x21 and 0x22, the final boss's parts: the outer one
 * (0x4223ed), the core (0x422519) and the dome (0x42268d). */
static uint32_t spawn_final_outer(uint32_t s)
{
    static const uint16_t k_health[3] = {0x1f40, 0x23b6, 0x27c5};
    static const span k_zero[] = {
        {FB_AT(outer.open), 4}, {FB_AT(outer.attack), 4}, {FB_AT(outer.smoke), 0xc}, {FB_AT(outer.rings.volley), 2},
        {FB_AT(outer.rings.volley.count), 2}, {FB_AT(outer.fans1.volley), 2}, {FB_AT(outer.fans1.volley.count), 2},
        {FB_AT(outer.fans3.volley), 2}, {FB_AT(outer.fans3.volley.count), 2}, {FB_AT(outer.fans2.volley), 2},
        {FB_AT(outer.fans2.volley.count), 2},
    };
    static const value k_words[] = {{FB_AT(outer.part.x), 0xc6}};
    static const value k_dwords[] = {{FB_AT(outer.part.age), 1}, {FB_AT(outer.turn_left), 0x2bc}, {FB_AT(outer.direction), 0xffffffff}};
    health32(FB_AT(outer), k_health);
    SET_UP(k_zero, k_words, k_dwords);
    FB_SET(outer.part.y, scrolled(0xfd30));
    return s;
}
static uint32_t spawn_final_core(uint32_t s)
{
    static const uint16_t k_health[3] = {0x36b0, 0x3e80, 0x459a};
    static const span k_zero[] = {
        {FB_AT(core.smoke), 0xc}, {FB_AT(core.ring.volley), 2}, {FB_AT(core.ring.volley.count), 2},
        {FB_AT(core.spiral.volley), 2}, {FB_AT(core.spiral.volley.count), 2}, {FB_AT(core.star), 2},
        {FB_AT(core.star.count), 2}, {FB_AT(core.burst), 2}, {FB_AT(core.burst.count), 2}, {FB_AT(core.spray), 2},
        {FB_AT(core.spray.count), 2}, {FB_AT(core.cross), 2}, {FB_AT(core.cross.count), 2},
    };
    static const value k_words[] = {
        {FB_AT(core.part.x), 0xf6}, {FB_AT(core.ring_wait.left), 1}, {FB_AT(core.spiral_wait.left), 1},
        {FB_AT(core.star_wait.left), 0x2bc}, {FB_AT(core.burst_wait.left), 1}, {FB_AT(core.spray_wait.left), 0x96},
        {FB_AT(core.cross_wait.left), 0x190},
    };
    static const value k_dwords[] = {{FB_AT(core.part.age), 1}};
    health32(FB_AT(core), k_health);
    SET_UP(k_zero, k_words, k_dwords);
    FB_SET(core.part.y, scrolled(0xfd6c));
    FB_SET(core.burst_speed, lo(rd16(G_SHOT_MIN) - 2u));
    FB_SET(core.burst_most, lo(rd16(G_SHOT_MIN) - 2u));
    return s;
}
static uint32_t spawn_final_dome(uint32_t s)
{
    static const uint16_t k_health[3] = {0x7d00, 0x8edb, 0x9f17};
    static const span k_zero[] = {{FB_AT(dome.gun.direction), 6}, {FB_AT(dome.gun.flash), 4}, {FB_AT(dome.gun.volley), 2}, {FB_AT(dome.gun.volley.count), 2}};
    static const value k_words[] = {{FB_AT(dome.gun.x), 0x130}, {FB_AT(dome.gun.volley_wait.left), 0xc8}};
    static const value k_dwords[] = {{FB_AT(dome.gun.age), 1}};
    health32(FB_AT(dome.health), k_health);
    SET_UP(k_zero, k_words, k_dwords);
    FB_SET(dome.gun.y, scrolled(0xfc7c));
    return s;
}

/* ---- the groups ------------------------------------------------------------------ */

static const struct { uint16_t kind; uint32_t (*spawn)(uint32_t s); } k_groups[] = {
    {0x04, spawn_pickups}, {0x05, spawn_enemy2}, {0x0c, spawn_carrier}, {0x0d, spawn_enemy5},
    {0x10, spawn_big_enemy}, {0x15, spawn_boss2}, {0x1c, spawn_boss3}, {0x1d, spawn_boss4},
    {0x1e, spawn_boss5}, {0x20, spawn_final_outer}, {0x21, spawn_final_core}, {0x22, spawn_final_dome},
};

/* One group; false for a kind the game does not have (the original gives up
 * there and then). */
static bool spawn_group(uint32_t *at)
{
    const uint16_t kind = rd16(*at);
    *at += 2;
    for (unsigned i = 0; i < sizeof k_records / sizeof *k_records; i++)
        if (k_records[i].kind == kind) {
            *at = spawn_records(&k_records[i], *at);
            return true;
        }
    for (unsigned i = 0; i < sizeof k_groups / sizeof *k_groups; i++)
        if (k_groups[i].kind == kind) {
            *at = k_groups[i].spawn(*at);
            return true;
        }
    return false;
}

uint32_t spawn_groups(uint32_t at)
{
    const uint16_t n = rd16(at);
    at += 2;
    if (!n) return at;
    wr16(G_GROUPS_LEFT, n);
    while (spawn_group(&at)) {
        wr16(G_GROUPS_LEFT, lo(rd16(G_GROUPS_LEFT) - 1u));
        if (!rd16(G_GROUPS_LEFT)) break;
    }
    return at;
}
