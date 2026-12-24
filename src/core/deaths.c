/*
 * The enemies' and the script objects' hits and deaths (stage C,
 * docs/plan.md), in plain C; deaths.h lists them, bosses.c has the bosses'.
 *
 * An enemy's hit routine starts its hit flash, takes the damage off its
 * health (the record's first word) and, when that is used up, lets it die:
 * its points, then the death handler its record names (what its explosion
 * looks and sounds like: k_deaths), then the record is free. Classes 6 to 8
 * show the points as a bonus where they died when the bonus table
 * (0x4b203e) has that value; a class 5 enemy can be the last of a group
 * worth one.
 *
 * In the original every effect whose table is full ends the explosion: the
 * rest of it is skipped, up to its sound. The && chains below are that.
 */
#include "core.h"
#include "deaths.h"
#include "effects.h"

#define G_HANDLER       0x46ffb8u   /* dword: the death handler being run */
#define G_SCORE_AT      0x46ffe8u   /* dword: whose score the points go to */
#define G_SEED          0x46ffa6u   /* word: the random seed */
#define G_BONUS_TABLE   0x4b203eu   /* 8 entries: word (picture), dword (points) */
#define G_GROUP_LEFT    0x494584u   /* word: class 5: how many of a group are left */
#define G_GROUP_BONUS   0x494586u   /* word: its bonus (byte offset in the table) */

static uint16_t sar(uint32_t v, unsigned n) { return (uint16_t)((int16_t)(uint16_t)v >> n); }

void add_score(uint32_t points)
{
    const uint32_t at = rd32(G_SCORE_AT);
    wr32(at, rd32(at) + points);
}

/* 0x423f3f: a bonus of `points` shown at
 * (x, y) for 120 frames; a negative score becomes 0. */
void show_bonus(uint16_t picture, uint32_t points, uint16_t x, uint16_t y)
{
    const uint32_t at = rd32(G_SCORE_AT), score = rd32(at) + points;
    wr32(at, score & 0x80000000u ? 0 : score);
    wr16(BONUSES_COUNT, (uint16_t)(rd16(BONUSES_COUNT) + 1));
    uint32_t e = BONUSES;
    do e += sizeof(bonus_record); while (GET(bonus_record, e, left));
    SET(bonus_record, e, left, 0x78);
    SET(bonus_record, e, picture, picture);
    SET(bonus_record, e, half, 0);
    SET(bonus_record, e, x, x);
    SET(bonus_record, e, y, y);
}

/* ---- the enemies' explosions ------------------------------------------------------------ */

static const piece_kind
    k_flash1 = {0x6d, 0x5d, 1, 1, 1, 1, 8}, k_flash2 = {0x6d, 0x5d, 1, 1, 1, 2, 8},      /* a flash, by layer */
    k_scraps = {0x32, 0x28, 4, 1, 1, 1, 0},                                              /* a small one's scraps */
    k_shock = {0x10d, 0x3e, 1, 1, 1, 1, 0x10},                                           /* a wide shock wave */
    k_wreck = {0x46, 0x3c, 3, 1, 1, 2, 0}, k_wreck_smoke = {0x46, 0x3c, 4, 4, 2, 2, 0},  /* an object's end */
    k_plate = {0x46, 0x42, 2, 1, 1, 2, 0},
    k_gem = {0x23, 0x1f, 3, 1, 1, 2, 0}, k_gem_smoke = {0x23, 0x1f, 4, 4, 2, 2, 0};

point enemy_centre(unsigned enemy_class, uint32_t e)
{
    const uint16_t x = GET(enemy2_record, e, x), y = GET(enemy2_record, e, y);  /* (2 to 5, 10: the same place) */
    switch (enemy_class) {
    case 2:  return (point){(uint16_t)(2 * x), (uint16_t)(2 * y)};                        /* (of the screen) */
    case 3:  return (point){x, y};
    case 4:  return (point){(uint16_t)(sar(x, 5) + GET(enemy4_record, e, kind.w)), (uint16_t)(2 * y + GET(enemy4_record, e, kind.h))};
    case 5:  return (point){(uint16_t)(x + GET(enemy5_record, e, kind.w)), (uint16_t)(y + GET(enemy5_record, e, kind.h))};
    case 6:  return (point){(uint16_t)(2 * GET(enemy6_record, e, x) + rd16(G_SCROLL_X) + GET(enemy6_record, e, turret_w)),
                            (uint16_t)(2 * GET(enemy6_record, e, y) + GET(enemy6_record, e, turret_h))};
    case 7:  return (point){(uint16_t)(2 * GET(enemy7_record, e, x) + GET(enemy7_record, e, w) + GET(enemy7_record, e, offset_x)),
                            (uint16_t)(2 * GET(enemy7_record, e, y) + GET(enemy7_record, e, h))};
    case 8:  return (point){(uint16_t)(rd16(AT(enemy8_record, e, x) + 2) + GET(enemy8_record, e, w)),
                            (uint16_t)(rd16(AT(enemy8_record, e, y) + 2) + GET(enemy8_record, e, h))};
    case 9:  return (point){(uint16_t)((uint32_t)((int32_t)GET(enemy9_record, e, x) >> 15) + GET(enemy9_record, e, kind.w)),
                            (uint16_t)((uint32_t)((int32_t)GET(enemy9_record, e, y) >> 15) + GET(enemy9_record, e, kind.h))};
    default: return (point){(uint16_t)(x + GET(enemy10_record, e, course_x) + GET(enemy10_record, e, w)),
                            (uint16_t)(y + GET(enemy10_record, e, course_y) + GET(enemy10_record, e, h))};
    }
}

/* Most enemies: a burst and smoke; the large ones a ring and debris too. */
typedef struct {
    uint32_t handler;
    uint8_t enemy_class;
    uint32_t cue;               /* 0: none */
    burst_kind burst;
    uint16_t ring, ring_wait;   /* particles (0: no ring, no debris) */
    uint16_t smoke_life, smoke;
    const debris_kind *debris;
    uint32_t sound;             /* 0: none */
    uint16_t volume;
} explosion_kind;

static const explosion_kind k_explosions[] = {
    {0x439069, 2,  0x4bc035, BURST_SMALL2,  0, 0, 0x2c, 0x1e, NULL, 0x44750c, 0x3e8},
    {0x43911a, 2,  0x4bc082, BURST_MEDIUM,  0, 0, 0x58, 0x28, NULL, 0x447588, 0x3b6},
    {0x439460, 3,  0x4bc035, BURST_SMALL,   0, 0, 0x2c, 0x14, NULL, 0x44750c, 0x3e8},
    {0x439529, 3,  0x4bc054, BURST_SMALL2,  0, 0, 0x2c, 0x19, NULL, 0x44750c, 0x3e8},
    {0x4395f2, 3,  0x4bc054, BURST_MEDIUM,  0, 0, 0x2c, 0x2d, NULL, 0x447588, 0x3b6},
    {0x4396bb, 3,  0x4bc082, BURST_MEDIUM2, 0, 0, 0x58, 0x2d, NULL, 0x447588, 0x3ca},
    {0x439bf8, 4,  0x4bc054, BURST_SMALL2,  0, 0, 0x2c, 0x19, NULL, 0x44750c, 0x3e8},
    {0x439cd0, 4,  0x4bc054, BURST_MEDIUM,  0, 0, 0x58, 0x2d, NULL, 0x447588, 0x3b6},
    {0x43a170, 5,  0x4bc054, BURST_SMALL2,  0, 0, 0x2c, 0x19, NULL, 0x44750c, 0x3e8},
    {0x43a2f8, 5,  0x4bc054, BURST_MEDIUM,  0, 0, 0x58, 0x2d, NULL, 0x447588, 0x3b6},
    {0x43a3c9, 5,  0x4bc054, BURST_MEDIUM2, 0, 0, 0x58, 0x2d, NULL, 0x447588, 0x3ca},
    {0x43bb05, 6,  0x4bc121, BURST_LARGE,   0x32, 2, 0x58, 0x32, &k_debris_medium, 0x447588, 0x3de},
    {0x43bcb1, 6,  0x4bc121, BURST_LARGE2,  0x3c, 4, 0x58, 0x3c, &k_debris_large, 0x447588, 0x3e8},
    {0x43c14d, 7,  0x4bc121, BURST_LARGE2,  0x3c, 4, 0x58, 0x3c, &k_debris_large, 0x447588, 0x3e8},
    {0x43c5dc, 8,  0x4bc121, BURST_LARGE,   0x32, 2, 0x58, 0x32, &k_debris_medium, 0x447588, 0x3de},
    {0x43fa90, 9,  0x4bc054, BURST_MEDIUM2, 0, 0, 0x58, 0x2d, NULL, 0x44750c, 0x3e8},
    {0x43fac1, 9,  0x4bc054, BURST_MEDIUM2, 0, 0, 0x58, 0x2d, NULL, 0x447588, 0x3ca},
    {0x43fe31, 10, 0x4bc0e7, BURST_MEDIUM2, 0, 0, 0x58, 0x2d, NULL, 0x447588, 0x3ca},
};

static void explode(const explosion_kind *k, uint32_t e)
{
    const point c = enemy_centre(k->enemy_class, e);
    const uint16_t fy = (uint16_t)(c.y * 0x1e);
    const uint8_t layer = k->enemy_class == 2 ? 0 : 1;
    const puff_kind smoke = {k->smoke_life, k->smoke, layer, 1, k->ring ? 1 : 0, 0xc0};
    cue_add(k->cue, 0);
    burst_at(c.x, c.y);
    if (layer) burst_at_fine(c.x, fy);
    burst_layer(layer);
    burst(k->burst);
    if (!layer) puff(GET(enemy2_record, e, x), (uint16_t)(GET(enemy2_record, e, y) * 0x3c), &smoke);
    else if (!k->ring) puff(c.x, fy, &smoke);
    else (void)(ring(RING_CLOSE, k->ring, c.x, fy, 1, k->ring_wait) && puff(c.x, fy, &smoke) && debris(c.x, fy, 1, k->debris));
    uint32_t pan = layer ? pan_of(c.x) : (uint32_t)(int32_t)(int16_t)c.x;
    if (k->handler == 0x43fa90) pan = pan_of((uint16_t)((int32_t)GET(enemy9_record, e, x) >> 15));     /* its position, not its middle */
    sound_panned(k->sound, pan, k->volume);
}

/* A small enemy: a flash and scraps (one of two pictures). */
static bool flash_and_scraps(uint32_t flash, uint16_t x, uint16_t fy, uint32_t scraps1, uint32_t scraps2)
{
    return piece(flash, 4, (uint16_t)(x - 0x6d), (uint16_t)(fy - 0xae6), &k_flash1)
        && piece(rd16(G_SEED) & 1 ? scraps2 : scraps1, 0, (uint16_t)(x - 0x32), (uint16_t)(fy - 0x4b0), &k_scraps);
}

static void enemy1_explodes(uint32_t e)                             /* 0x438c62 */
{
    static const puff_kind smoke = {0x58, 0x19, 1, 1, 0, 0xc0};
    cue_add(0x4bc054, 0);
    const uint16_t x = sar(GET(enemy1_record, e, x) + 0x360u, 5), fy = (uint16_t)(GET(enemy1_record, e, y) * 0x1e + 0x348);
    burst_at_fine(x, fy);
    (void)(flash_and_scraps(0x4ae23c, x, fy, 0x4b0258, 0x4b02a8) && puff(x, fy, &smoke));
    sound_panned(0x44750c, pan_of(x), 0x3e8);
}

static void enemy5_explodes(uint32_t e)                             /* 0x43a186 */
{
    static const puff_kind smoke = {0x2c, 0x14, 1, 1, 0, 0xc0};
    cue_add(0x4bc054, 0);
    const point c = enemy_centre(5, e);
    const uint16_t fy = (uint16_t)(c.y * 0x1e);
    (void)(flash_and_scraps(0x4ae240, c.x, fy, 0x4b01c0, 0x4b020c) && puff(c.x, fy, &smoke));
    sound_panned(0x44750c, pan_of(GET(enemy5_record, e, x)), 0x3e8);
}

static void enemy3_explodes(uint32_t e)                             /* 0x439784: the largest of class 3 */
{
    cue_add(0x4bc16a, 8);
    const uint16_t x = GET(enemy3_record, e, x), y = GET(enemy3_record, e, y), fy = (uint16_t)(y * 0x1e);
    burst_at(x, y);
    burst_at_fine(x, fy);
    burst_layer(1);
    burst(BURST_HUGE);
    (void)(piece(0x4b0400, 0, (uint16_t)(x - 0x10d), (uint16_t)(fy - 0x744), &k_shock)
           && ring(RING_WIDE, 0x64, x, fy, 1, 0xa) && ring(RING_WIDE, 0x46, x, fy, 1, 0x10)
           && debris(x, fy, 2, &k_debris_wide));
    sound_sequence(pan_of(x), 0x3e8, 0x518960);
}

/* ---- the objects' ------------------------------------------------------------------------ */

/* A flash, the object's own wreck pieces and their smoke, from its corner. */
typedef struct {
    uint32_t handler;
    uint8_t flash_dx;
    uint16_t flash_dy;
    uint32_t wreck;
    uint8_t dx;
    uint16_t dy;
    uint8_t smoke_dx, smoke_wait;
    bool wreck_first;
    uint16_t drift;             /* its clock from then on */
} object_end;

static const object_end k_object_ends[] = {
    {0x437ece, 0x51, 0x816, 0x4b0444, 0x2a, 0x438, 0x2a, 0xa, false, 0xfff8},
    {0x437ffb, 0x51, 0x816, 0x4b0450, 0x2a, 0x438, 0x2a, 0xa, false, 0xfff8},
    {0x438128, 0x51, 0x816, 0x4b0444, 0x2a, 0x438, 0x2a, 7,   false, 0xfff9},
    {0x438255, 0x53, 0x816, 0x4b01a8, 0x2e, 0x474, 0x2e, 7,   false, 0xfff9},
    {0x4384e5, 0x4f, 0x816, 0x4b045c, 0x28, 0x438, 0x2a, 0xa, false, 0xfff8},
    {0x438616, 0x4f, 0x816, 0x4b017c, 0x2a, 0x474, 0x2a, 0xa, true,  0xfff7},
    {0x438753, 0x4a, 0x79e, 0x4b04b8, 0x22, 0x384, 0x22, 0xa, true,  0xfff7},
    {0x438890, 0x4e, 0x7f8, 0x4b04b8, 0x2a, 0x438, 0x2a, 0xa, true,  0xfff7},
};

static void object_ends(const object_end *k, uint32_t e)
{
    const uint16_t x = GET(gun_object, e, x), fy = GET(gun_object, e, y);
    const uint16_t flash_x = (uint16_t)(x - k->flash_dx), flash_y = (uint16_t)(fy - k->flash_dy);
    const uint16_t wreck_x = (uint16_t)(x - k->dx), wreck_y = (uint16_t)(fy - k->dy);
    cue_add(0x4bbf4d, 0);
    const bool room = k->wreck_first
        ? piece(k->wreck, 0, wreck_x, wreck_y, &k_wreck) && piece(0x4ae240, 4, flash_x, flash_y, &k_flash2)
        : piece(0x4ae240, 4, flash_x, flash_y, &k_flash2) && piece(k->wreck, 0, wreck_x, wreck_y, &k_wreck);
    if (room) piece(0x4b0188, k->smoke_wait, (uint16_t)(x - k->smoke_dx), wreck_y, &k_wreck_smoke);
    SET(gun_object, e, clock, k->drift);
    sound_panned(0x447559, pan_of(GET(gun_object, e, x)), 0x3c0);
}

static void object1_ends(uint32_t e)                                /* 0x437c67 */
{
    cue_add(0x4bbf93, 0);
    /* (the original adds the height to x and the width to y) */
    const uint16_t x = (uint16_t)((int16_t)GET(object1_record, e, x) / 30 + GET(object1_record, e, kind.h));
    const uint16_t fy = (uint16_t)(GET(object1_record, e, kind.w) * 0x1e + GET(object1_record, e, y));
    burst_at_fine(x, fy);
    (void)(piece(0x4ae23c, 4, (uint16_t)(x - 0x6d), (uint16_t)(fy - 0xae6), &k_flash2)
           && piece(0x4b0468, 0, (uint16_t)(x - 0x46), (uint16_t)(fy - 0x708), &k_wreck));
    sound_panned(0x447559, pan_of(x), 0x3e8);
}

static void armoured_explodes(uint32_t e)                           /* 0x43a7a0 */
{
    const uint16_t x = sar(GET(armoured_record, e, x), 5);
    piece(0x4b02f8, 0, (uint16_t)(x - 2), (uint16_t)(GET(armoured_record, e, y) - 0xf78), &k_plate);
    explosion((uint16_t)(x + GET(armoured_record, e, w)), (uint16_t)(GET(armoured_record, e, y) - GET(armoured_record, e, h) * 0x1e));
}

/* A death handler, from the record at e. */
static void run_handler(uint32_t handler, uint32_t e)
{
    wr32(G_HANDLER, handler);
    for (unsigned i = 0; i < sizeof k_explosions / sizeof k_explosions[0]; i++)
        if (k_explosions[i].handler == handler) { explode(&k_explosions[i], e); return; }
    for (unsigned i = 0; i < sizeof k_object_ends / sizeof k_object_ends[0]; i++)
        if (k_object_ends[i].handler == handler) { object_ends(&k_object_ends[i], e); return; }
    switch (handler) {
    case 0x438c62: enemy1_explodes(e); return;
    case 0x439784: enemy3_explodes(e); return;
    case 0x43a186: enemy5_explodes(e); return;
    case 0x43a7a0: armoured_explodes(e); return;
    case 0x43a819: return;                                          /* nothing more */
    case 0x437c67: object1_ends(e); return;
    default:                                                        /* none of the game's: register-level */
        WR_REG(R_EDI, 4, e);
        core_callind(handler, 0x438c54u);
    }
}

/* ---- the enemies --------------------------------------------------------------------------- */

static const struct {
    uint32_t count;             /* word: live ones */
    uint8_t flash;              /* its hit flash: started, at flash_from, when this is 0 */
    bool flash32;
    uint8_t flash_from;
    uint8_t points, handler;    /* dwords */
} k_class[11] = {
    [1]  = {ENEMIES1_COUNT, offsetof(enemy1_record, flash), false, 0xc,
            offsetof(enemy1_record, kind.points), offsetof(enemy1_record, kind.death)},
    [2]  = {ENEMIES2_COUNT, offsetof(enemy2_record, flash), true, 0xc,
            offsetof(enemy2_record, kind.points), offsetof(enemy2_record, kind.death)},
    [3]  = {ENEMIES3_COUNT, offsetof(enemy3_record, flash), true, 0xc,
            offsetof(enemy3_record, kind.points), offsetof(enemy3_record, kind.death)},
    [4]  = {ENEMIES4_COUNT, offsetof(enemy4_record, flash), false, 0xc,
            offsetof(enemy4_record, kind.points), offsetof(enemy4_record, kind.death)},
    [5]  = {ENEMIES5_COUNT, offsetof(enemy5_record, flash), false, 0xc,
            offsetof(enemy5_record, kind.points), offsetof(enemy5_record, kind.death)},
    [6]  = {ENEMIES6_COUNT, offsetof(enemy6_record, flash), false, 0xe,
            offsetof(enemy6_record, points), offsetof(enemy6_record, death)},
    [7]  = {ENEMIES7_COUNT, offsetof(enemy7_record, flash), false, 6,
            offsetof(enemy7_record, points), offsetof(enemy7_record, death)},
    [8]  = {ENEMIES8_COUNT, offsetof(enemy8_record, flash), true, 6,
            offsetof(enemy8_record, points), offsetof(enemy8_record, death)},
    [9]  = {ENEMIES9_COUNT, offsetof(enemy9_record, flash), true, 0xc,
            offsetof(enemy9_record, kind.points), offsetof(enemy9_record, kind.death)},
    [10] = {ENEMIES10_COUNT, offsetof(enemy10_record, fire_wait), true, 6, /* (not `flash`: with fire_delay, as the original) */
            offsetof(enemy10_record, points), offsetof(enemy10_record, death)},
};

/* A bonus in the middle of the enemy (on the screen, its x and y halved). */
static void bonus_at(unsigned enemy_class, uint32_t e, uint16_t picture, uint32_t points)
{
    const point c = enemy_centre(enemy_class, e);
    show_bonus(picture, points, sar((uint32_t)c.x - rd16(G_SCROLL_X) - 0x1c, 1), sar(c.y - 8u, 1));
}

void enemy_die(unsigned c, uint32_t e)
{
    const uint32_t points = rd32(e + k_class[c].points);
    if (c == 5 && rd16(G_GROUP_LEFT)) {
        wr16(G_GROUP_LEFT, (uint16_t)(rd16(G_GROUP_LEFT) - 1));
        if (!rd16(G_GROUP_LEFT)) {
            const uint32_t bonus = G_BONUS_TABLE + rd16(G_GROUP_BONUS);
            bonus_at(c, e, rd16(bonus), rd32(bonus + 2));
        }
    }
    unsigned i = 8;
    if (c >= 6 && c <= 8)
        for (i = 0; i < 8 && rd32(G_BONUS_TABLE + 6 * i + 2) != points; i++) {}
    if (i < 8) bonus_at(c, e, rd16(G_BONUS_TABLE + 6 * i), points);
    else add_score(points);
    run_handler(rd32(e + k_class[c].handler), e);
    wr16(e, 0);
    wr16(k_class[c].count, (uint16_t)(rd16(k_class[c].count) - 1));
}

static void enemy_hit(unsigned c, uint32_t e, const blow *b)
{
    if (!rd16(e)) return;
    const uint32_t flash = e + k_class[c].flash;
    if (k_class[c].flash32) {
        if (!rd32(flash)) wr32(c == 10 ? AT(enemy10_record, e, flash) : flash, k_class[c].flash_from);
    } else if (!rd16(flash)) {
        wr16(flash, k_class[c].flash_from);
    }
    const int left = (int16_t)rd16(e) - (int16_t)b->damage;
    wr16(e, (uint16_t)left);
    if (left <= 0) enemy_die(c, e);
}
void enemy1_hit(uint32_t e, const blow *b) { enemy_hit(1, e, b); }
void enemy2_hit(uint32_t e, const blow *b) { enemy_hit(2, e, b); }
void enemy3_hit(uint32_t e, const blow *b) { enemy_hit(3, e, b); }
void enemy4_hit(uint32_t e, const blow *b) { enemy_hit(4, e, b); }
void enemy5_hit(uint32_t e, const blow *b) { enemy_hit(5, e, b); }
void enemy6_hit(uint32_t e, const blow *b) { enemy_hit(6, e, b); }
void enemy7_hit(uint32_t e, const blow *b) { enemy_hit(7, e, b); }
void enemy8_hit(uint32_t e, const blow *b) { enemy_hit(8, e, b); }
void enemy9_hit(uint32_t e, const blow *b) { enemy_hit(9, e, b); }
void class10_hit(uint32_t e, const blow *b) { enemy_hit(10, e, b); }

/* ---- the objects --------------------------------------------------------------------------- */

/* Armoured (flag 8): a plate that breaks off in smoke, the lower the health
 * the sooner, over its health. */
void armoured_hit(uint32_t e, const blow *b)
{
    if (!GET(armoured_record, e, health)) return;
    if (!GET(armoured_record, e, flash)) SET(armoured_record, e, flash, GET(armoured_record, e, flash_from));
    SET(armoured_record, e, health, (uint16_t)(GET(armoured_record, e, health) - b->damage));
    if (rd32(AT(armoured_record, e, flags)) & 8) {
        const int plate = (int16_t)GET(armoured_record, e, plate) - (int16_t)b->armour;
        SET(armoured_record, e, plate, (uint16_t)plate);
        if (plate <= 0) {
            const uint16_t health = GET(armoured_record, e, health);
            const uint16_t per_plate = GET(armoured_record, e, per_plate), per_puff = GET(armoured_record, e, per_puff);
            if (!per_plate || !per_puff) rt_divide_error();
            SET(armoured_record, e, plate, (uint16_t)(health / per_plate + GET(armoured_record, e, plate_least)));
            const uint16_t lost = (uint16_t)(GET(armoured_record, e, full_health) - health);
            const puff_kind smoke = {0x2c, (uint16_t)(lost / per_puff + 1), 2, 1, 0, GET(armoured_record, e, smoke_flags)};
            puff((uint16_t)(sar(GET(armoured_record, e, x), 5) + GET(armoured_record, e, smoke_x)),
                 (uint16_t)(GET(armoured_record, e, y) + GET(armoured_record, e, smoke_y)), &smoke);
        }
    }
    if ((int16_t)GET(armoured_record, e, health) > 0) return;
    add_score(GET(armoured_record, e, points));
    run_handler(GET(armoured_record, e, handlers[0]), e);
    run_handler(GET(armoured_record, e, handlers[1]), e);
    SET(armoured_record, e, flags, 0);
    wr16(ARMOURED_COUNT, (uint16_t)(rd16(ARMOURED_COUNT) - 1));
}

void pickup_hit(uint32_t e, const blow *b)
{
    (void)b;
    if (GET(capsule_record, e, state) == 2) return;
    add_score(0x32);
    cue_add(0x4bbf25, 0);
    const uint16_t x = (uint16_t)(GET(capsule_record, e, x) - 0xa), fy = (uint16_t)(GET(capsule_record, e, y) - 0x6cc);
    (void)(piece(0x4b0154, 0, x, fy, &k_gem) && piece(0x4b0160, 6, x, fy, &k_gem_smoke));
    SET(capsule_record, e, state, 2);
    wr16(CAPSULES_OPENED, (uint16_t)(rd16(CAPSULES_OPENED) + 1));
    wr16(CAPSULES_CLOSED, (uint16_t)(rd16(CAPSULES_CLOSED) - 1));
    sound_panned(0x4474dd, pan_of((uint16_t)(GET(capsule_record, e, x) + 0xa)), 0x3c0);
}

void carrier_hit(uint32_t e, const blow *b)
{
    (void)b;
    if (GET(carrier_record, e, state) == 2) return;
    add_score(0xc8);
    cue_add(0x4bbf4d, 0);
    const uint16_t x = GET(carrier_record, e, x), fy = GET(carrier_record, e, y);
    (void)(piece(0x4ae240, 4, (uint16_t)(x - 0x51), (uint16_t)(fy - 0xe6a), &k_flash2)
           && piece(0x4b01b4, 0, (uint16_t)(x - 0x2a), (uint16_t)(fy - 0xa8c), &k_wreck)
           && piece(0x4b0188, 0xa, (uint16_t)(x - 0x2a), (uint16_t)(fy - 0xa8c), &k_wreck_smoke));
    SET(carrier_record, e, state, 2);
    SET(carrier_record, e, dx, 0xfff7);
    SET(carrier_record, e, dy, 4);
    wr16(CARRIERS_FALLING, (uint16_t)(rd16(CARRIERS_FALLING) + 1));
    wr16(CARRIERS_COUNT, (uint16_t)(rd16(CARRIERS_COUNT) - 1));
    sound_panned(0x447559, pan_of(GET(carrier_record, e, x)), 0x3b6);
}

void object1_hit(uint32_t e, const blow *b)
{
    (void)b;
    if (!GET(object1_record, e, state)) return;
    add_score(GET(object1_record, e, kind.points));
    run_handler(GET(object1_record, e, kind.handler), e);
    SET(object1_record, e, state, 0);
    wr16(OBJECTS1_COUNT, (uint16_t)(rd16(OBJECTS1_COUNT) - 1));
}

/* The other two stay, as a falling wreck. */
static void object_falls(uint32_t e, uint32_t frames_at)
{
    if (GET(gun_object, e, state) != 1) return;
    add_score(GET(gun_object, e, points));
    run_handler(GET(gun_object, e, handler), e);
    SET(gun_object, e, picture, rd16(e + frames_at));
    SET(gun_object, e, state, 2);
}
void object2_hit(uint32_t e, const blow *b) { (void)b; object_falls(e, offsetof(object2_record, end_picture)); }
void object3_hit(uint32_t e, const blow *b) { (void)b; object_falls(e, offsetof(object3_record, end_picture)); }
