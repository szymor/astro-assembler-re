/*
 * The players' shots against everything they can hit (stage C, docs/plan.md),
 * in plain C. The frame's enemy steps run one pass per kind of target
 * (0x434c32..0x435bd6, HAND_STATE in replaced.h): for each record its box,
 * then the shared scan (0x435cd4), which tests the box against the players'
 * shot lists, the blasts (two boxes each) and the two players' ships while
 * they sweep. The level script's boxed objects use the same scan (movers.c).
 *
 * The original keeps 11 handlers per kind of target, one per weapon
 * (0x437678..0x440066, 282 routines; pointer tables from 0x470898). They all
 * do the same: take the damage, call the target's hit routine, make a spark,
 * remove the shot, and tell the scan whether the shot list is empty and
 * whether the targets are gone. Here that is one routine on two tables
 * (k_weapons, k_targets).
 *
 * What a hit does to a target, and how it dies, is in deaths.c and bosses.c.
 *
 * An oddity of the original kept here: the scan calls its handler through
 * 0x46ffb0, which is also the shell callback's variable, and every sound sets
 * it (sound.c). After a hit that made a sound, the next shot of the same list
 * to hit the same target calls the sound routine instead of the handler.
 */
#include "core.h"
#include "deaths.h"

#define G_LIST_LEFT     0x46ff3cu   /* word: shots of the list still to test */
#define G_PART_X        0x46ff42u   /* words: the big enemy's part being tested, */
#define G_PART_Y        0x46ff44u   /*        its centre, */
#define G_PART_LEVEL    0x46ff4au   /*        a value by part, */
#define G_PART_AT       0x46ff74u   /* dword: and its record's offset */
#define G_LOOP_LEFT     0x46ffa4u   /* word: targets still to test */
#define G_HANDLER       0x46ffb0u   /* dword: the handler being called */
#define G_HANDLER2      0x46ffb4u   /* dword: the one of a blast's second box */
#define G_SCORE_AT      0x46ffe8u   /* dword: the score the hit counts for */
#define G_SCORES        0x46ffecu   /* dwords: the players' scores, by a shot's owner */
#define G_BOX_L         0x470888u   /* words: the target's box: left, right, top, bottom */
#define G_BOX_R         0x47088au
#define G_BOX_T         0x47088cu
#define G_BOX_B         0x47088eu

static void set16(unsigned r, uint32_t v) { WR_REG(r, 2, v & 0xffff); }
static void set32(unsigned r, uint32_t v) { WR_REG(r, 4, v); }
static int16_t s16(uint32_t at) { return (int16_t)rd16(at); }
static uint16_t sar(uint16_t v, unsigned n) { return (uint16_t)((int16_t)v >> n); }

/* A box in screen pixels, 16-bit as the original computes it. */
typedef struct { uint16_t l, t, r, b; } box;
static box sized(uint32_t l, uint32_t t, uint32_t w, uint32_t h)
{
    return (box){(uint16_t)l, (uint16_t)t, (uint16_t)(l + w), (uint16_t)(t + h)};
}

/* ---- the weapons ------------------------------------------------------------------------ */

enum { GUN, MISSILE, BOMB, SMALL, WAVE, STAR, HEAVY, BEAM, BLAST, BLAST_EDGE, SHIP, WEAPONS };

static const struct {
    uint32_t count, base, stride, score;    /* score: the shot's owner field */
} k_weapons[WEAPONS] = {
    [GUN]        = {GUN_SHOTS_COUNT, GUN_SHOTS, sizeof(shot_record), offsetof(shot_record, owner)},
    [MISSILE]    = {BOMBS_COUNT, BOMBS, sizeof(bomb_record), offsetof(bomb_record, owner)},
    [BOMB]       = {SHIP1_SHOTS_COUNT, SHIP1_SHOTS, sizeof(ship1_record), offsetof(ship1_record, owner)},
    [SMALL]      = {MISSILES_COUNT, MISSILES, sizeof(missile_record), offsetof(missile_record, owner)},
    [WAVE]       = {SHIP2_SHOTS_COUNT, SHIP2_SHOTS, sizeof(shot_record), offsetof(shot_record, owner)},
    [STAR]       = {SHIP3_SHOTS_COUNT, SHIP3_SHOTS, sizeof(shot_record), offsetof(shot_record, owner)},
    [HEAVY]      = {BEAMS_COUNT, BEAMS, sizeof(beam_record), offsetof(beam_record, owner)},
    [BEAM]       = {SATELLITES_COUNT, SATELLITES, sizeof(satellite_record), offsetof(satellite_record, owner)},
    [BLAST]      = {CHARGES_COUNT, CHARGES, sizeof(charge_record), offsetof(charge_record, owner)},
    [BLAST_EDGE] = {CHARGES_COUNT, CHARGES, sizeof(charge_record), offsetof(charge_record, owner)},
};

static box shot_box(int w, uint32_t s)
{
    switch (w) {
    case GUN:     return sized(GET(shot_record, s, x) + 0x1au, GET(shot_record, s, y) - 0x2eu, 8, 0xe);
    case MISSILE: return sized(GET(bomb_record, s, x) + 4u, sar(GET(bomb_record, s, y), 5) + 4u, 8, 0x12);
    case BOMB:    return sized(rd16(AT(ship1_record, s, x) + 2) + 6u, rd16(AT(ship1_record, s, y) + 2) - 0x1au, 0xa, 0xc);
    case SMALL:   return sized(sar(GET(missile_record, s, x), 5) + 0x14u, sar(GET(missile_record, s, y), 5) + 0x10u, 0xa, 8);
    case WAVE:    return sized(GET(shot_record, s, x) + 0x1eu, GET(shot_record, s, y) - 0x3cu, 0x16, 0x18);
    case STAR:    return sized(GET(shot_record, s, x) + 0x22u, GET(shot_record, s, y) - 0x34u, 0xa, 0x10);
    case HEAVY:   return sized(GET(beam_record, s, x) + 6u, GET(beam_record, s, y) - 0x20u, 0x14, 0x1c);
    case BEAM:    return sized(GET(satellite_record, s, x) + 0xcu, GET(satellite_record, s, y) + 0xau, 0x20, 0x1c);
    case BLAST:   return sized(GET(charge_record, s, x) + GET(charge_record, s, core_x), GET(charge_record, s, y) + GET(charge_record, s, core_y),
                               GET(charge_record, s, core_w), GET(charge_record, s, core_h));
    default:      return sized(GET(charge_record, s, x) + GET(charge_record, s, edge_x), GET(charge_record, s, y) + GET(charge_record, s, edge_y),
                               GET(charge_record, s, edge_w), GET(charge_record, s, edge_h));
    }
}

/* A shot's box against the target's (touching edges count). */
static bool overlaps(box s)
{
    return (int16_t)s.l <= s16(G_BOX_R) && (int16_t)s.r >= s16(G_BOX_L) &&
           (int16_t)s.t <= s16(G_BOX_B) && (int16_t)s.b >= s16(G_BOX_T);
}

/* ---- the targets ------------------------------------------------------------------------ */

/* What else a hit does to a boss: it wears its stagger counter down, and the
 * hit routine gets the values of the shake for when it runs out. */
typedef enum { SHAKE_NONE, SHAKE_HEAD, SHAKE_ARM } shake;

#define ALWAYS 0xffu

typedef struct {
    uint32_t handlers;          /* the original's pointer table: which weapons can hit it */
    uint32_t count;             /* how many are left (0: the record's own health) */
    bool count32;
    hit_func hit;               /* its hit routine (deaths.h) */
    uint32_t tables;            /* damage by shot strength: MISSILE 5 words, BEAM 2, BLAST 4, BLAST_EDGE 4 */
    uint8_t damage[WEAPONS];    /* the other weapons' */
    uint8_t layer;              /* of its sparks (below) */
    uint8_t alive;              /* sparks only while this word of the record is set (MISSILE always) */
    uint16_t no_spark;          /* weapons (bits) that make none */
    uint8_t blast_layer, blast_wear;    /* what a hit takes from a blast (0: nothing) */
    bool boss;                  /* a blast wears down before its hit, not after */
    bool no_score;              /* a hit leaves the score it counts for alone */
    shake shake;
    uint32_t shake_at;          /* the stagger counter (SHAKE_ARM: in the record) */
    uint32_t shake_tables;      /* a blast's shake by strength: how hard and how long, 4 words each */
} target;

#define NO_SPARKS 0x7f

static const target
    k_pickup   = {.handlers = 0x47091c, .count = CAPSULES_CLOSED, .hit = pickup_hit, .no_spark = NO_SPARKS},
    k_carrier  = {.handlers = 0x470948, .count = CARRIERS_COUNT, .hit = carrier_hit, .no_spark = NO_SPARKS, .blast_layer = 2, .blast_wear = 8},
    k_object1  = {.handlers = 0x470974, .count = OBJECTS1_COUNT, .hit = object1_hit, .no_spark = NO_SPARKS, .blast_layer = 2, .blast_wear = 10},
    k_object2  = {.handlers = 0x4709a0, .count = OBJECTS2_COUNT, .hit = object2_hit, .no_spark = NO_SPARKS, .blast_layer = 2, .blast_wear = 8},
    k_object3  = {.handlers = 0x4709cc, .count = OBJECTS3_COUNT, .hit = object3_hit, .no_spark = NO_SPARKS, .blast_layer = 2, .blast_wear = 8},
    k_armoured = {.handlers = 0x470ad4, .count = ARMOURED_COUNT, .hit = armoured_hit, .tables = 0x470e56, .damage = {2, 0, 7, 3, 6, 4, 8, 0, 0, 0, 10},
                  .alive = offsetof(armoured_record, health), .blast_wear = 10},
    k_enemy1   = {.handlers = 0x4709f8, .count = ENEMIES1_COUNT, .hit = enemy1_hit, .tables = 0x470dc0, .damage = {4, 0, 10, 3, 6, 5, 8, 0, 0, 0, 3},
                  .layer = 1, .blast_layer = 1, .blast_wear = 6},
    k_enemy2   = {.handlers = 0x470a24, .count = ENEMIES2_COUNT, .hit = enemy2_hit, .tables = 0x470dde, .damage = {5, 0, 10, 4, 8, 7, 10, 0, 0, 0, 5},
                  .blast_wear = 6},
    k_enemy3   = {.handlers = 0x470a50, .count = ENEMIES3_COUNT, .hit = enemy3_hit, .tables = 0x470dfc, .damage = {5, 0, 15, 4, 10, 8, 20, 0, 0, 0, 3},
                  .blast_wear = 6},
    k_enemy4   = {.handlers = 0x470a7c, .count = ENEMIES4_COUNT, .hit = enemy4_hit, .tables = 0x470e1a, .damage = {4, 0, 10, 4, 6, 6, 12, 0, 0, 0, 3},
                  .layer = 1, .no_spark = 1 << BOMB | 1 << HEAVY, .blast_layer = 1, .blast_wear = 6},
    k_enemy5   = {.handlers = 0x470aa8, .count = ENEMIES5_COUNT, .hit = enemy5_hit, .tables = 0x470e38, .damage = {4, 0, 12, 4, 8, 5, 12, 0, 0, 0, 3},
                  .layer = 1, .blast_layer = 1, .blast_wear = 8},
    k_enemy6   = {.handlers = 0x470b2c, .count = ENEMIES6_COUNT, .hit = enemy6_hit, .tables = 0x470e68, .damage = {8, 0, 36, 10, 20, 12, 42, 0, 0, 0, 10},
                  .blast_wear = 8},
    k_enemy7   = {.handlers = 0x470b58, .count = ENEMIES7_COUNT, .hit = enemy7_hit, .tables = 0x470e86, .damage = {8, 0, 32, 15, 24, 12, 40, 0, 0, 0, 15},
                  .blast_wear = 8},
    k_enemy8   = {.handlers = 0x470b84, .count = ENEMIES8_COUNT, .hit = enemy8_hit, .tables = 0x470ea4, .damage = {8, 0, 36, 12, 22, 13, 42, 0, 0, 0, 15},
                  .blast_wear = 8},
    k_enemy9   = {.handlers = 0x470d3c, .count = ENEMIES9_COUNT, .hit = enemy9_hit, .tables = 0x470ec2, .damage = {4, 0, 12, 4, 8, 5, 20, 0, 0, 0, 3},
                  .blast_wear = 10},
    k_class10  = {.handlers = 0x470d68, .count = ENEMIES10_COUNT, .hit = class10_hit, .tables = 0x470ee0, .damage = {8, 0, 36, 12, 20, 13, 42, 0, 0, 0, 15},
                  .blast_wear = 8},
    k_big      = {.handlers = 0x470b00, .count = BIG_ENEMIES_COUNT, .hit = big_enemy_hit, .tables = 0x470efe, .damage = {8, 0, 35, 12, 30, 10, 42, 0, 0, 0, 7},
                  .blast_wear = 5},
    k_boss2    = {.handlers = 0x470bb0, .count = B2_AT(health), .hit = boss2_hit, .tables = 0x470f1c, .damage = {8, 0, 30, 14, 25, 7, 35, 0, 0, 0, 4},
                  .alive = ALWAYS, .blast_wear = 10, .boss = true, .shake = SHAKE_HEAD, .shake_at = B2_AT(stagger), .shake_tables = 0x470f4a},
    k_boss2arm = {.handlers = 0x470bdc, .count = 0, .hit = boss2_arm_hit, .tables = 0x470f1c, .damage = {8, 0, 30, 14, 25, 7, 35, 0, 0, 0, 4},
                  .alive = ALWAYS, .blast_wear = 10, .boss = true, .shake = SHAKE_ARM, .shake_at = offsetof(limb_record, stagger), .shake_tables = 0x470f3a},
    k_boss3    = {.handlers = 0x470c08, .count = B3_AT(health), .hit = boss3_hit, .tables = 0x470f5a, .damage = {6, 0, 30, 14, 25, 7, 35, 0, 0, 0, 3},
                  .alive = ALWAYS, .blast_wear = 10, .boss = true, .shake = SHAKE_HEAD, .shake_at = B3_AT(stagger), .shake_tables = 0x470f88},
    k_boss4    = {.handlers = 0x470c34, .count = B4_AT(health), .hit = boss4_hit, .tables = 0x470f98, .damage = {8, 0, 30, 14, 25, 7, 35, 0, 0, 0, 4},
                  .alive = ALWAYS, .blast_wear = 10, .boss = true},
    k_boss5    = {.handlers = 0x470c60, .count = B5_AT(health), .hit = boss5_hit, .tables = 0x470fb6, .damage = {8, 0, 30, 14, 25, 7, 35, 0, 0, 0, 10},
                  .alive = ALWAYS, .blast_wear = 10, .boss = true},
    k_final1   = {.handlers = 0x470c8c, .count = FB_AT(outer), .count32 = true, .hit = final_outer_hit, .tables = 0x470fd4,
                  .damage = {8, 0, 30, 14, 25, 7, 35, 0, 0, 0, 10}, .layer = 2, .alive = ALWAYS, .blast_wear = 10, .boss = true},
    k_dome     = {.handlers = 0x470cb8, .count = FB_AT(dome.health), .count32 = true, .hit = final_dome_hit, .layer = 2, .alive = ALWAYS,
                  .blast_wear = 10, .boss = true, .no_score = true},
    k_turret   = {.handlers = 0x470ce4, .count = FB_AT(turrets), .hit = final_turret_hit, .tables = 0x470fd4,
                  .damage = {8, 0, 30, 14, 25, 7, 35, 0, 0, 0, 10}, .layer = 2, .alive = ALWAYS, .blast_wear = 10, .boss = true},
    k_core     = {.handlers = 0x470d10, .count = FB_AT(core), .count32 = true, .hit = final_core_hit, .tables = 0x470fd4,
                  .damage = {8, 0, 30, 14, 25, 7, 35, 0, 0, 0, 10}, .layer = 2, .alive = ALWAYS, .blast_wear = 10, .boss = true},
    k_mover    = {.handlers = 0x470d94, .count = MOVERS_COUNT, .alive = ALWAYS, .blast_wear = 10},
    /* those that only stop beams and sweeping ships: their end is brought on (absorbed, below) */
    k_shot     = {.handlers = 0x470898, .count = BULLETS_COUNT},
    k_hazard   = {.handlers = 0x4708c4, .count = HAZARDS_COUNT},
    k_shape    = {.handlers = 0x4708f0, .count = SHAPES_COUNT};

/* None of them left. */
static bool gone(const target *t, uint32_t e)
{
    if (!t->count) return !rd16(e);
    return t->count32 ? !rd32(t->count) : !rd16(t->count);
}

/* ---- sparks ----------------------------------------------------------------------------- */

static void effect_count(int layer)
{
    const uint32_t at = layer == 2 ? PIECES_COUNT2 : PIECES_COUNT1;
    wr16(at, (uint16_t)(rd16(at) + 1));
}

/* The spark a shot leaves where it hit (0x441e24..0x4422c1; three routines per
 * weapon), an effect in layer 0 (whose x is halved and does not scroll), 1 or 2. */
static void spark(int w, uint32_t s, int layer)
{
    uint32_t frames = 0;                /* four frame lists, one picked at random; or */
    uint32_t frame = 0;                 /* the only one */
    uint32_t sound_at = 0x447476, volume = 0x3ac;
    uint16_t x, y, width = 0x40, height = 0x36;
    uint8_t last = 0x10;
    uint16_t dx = 0;                    /* subtracted after the halving (the double in the others) */
    unsigned shift = 0;                 /* x in 1/32 pixels */
    switch (w) {
    case GUN:
        x = (uint16_t)(GET(shot_record, s, x) - 0x22); y = (uint16_t)(GET(shot_record, s, y) - 0x6e);
        sound_at = 0x447439; volume = 0x3a2;
        break;
    case MISSILE: {
        const uint32_t type = rd32(rd32(GET(bomb_record, s, owner) + 0x4b0940u));
        x = GET(bomb_record, s, x); y = (uint16_t)(sar(GET(bomb_record, s, y), 5) + GET(bomb_record, s, h) - 0x40); dx = 0x1c;
        sound_at = 0x44740f; volume = type * 6 + 0x3ac;
        frames = rd32(type * 4 + 0x4ae508u);
        break;
    }
    case BOMB:
        x = (uint16_t)(rd16(AT(ship1_record, s, x) + 2) - 0x34); y = (uint16_t)(rd16(AT(ship1_record, s, y) + 2) - 0x3e);
        frame = 0x4ae464; height = 0x2a; volume = 0x3a2;
        break;
    case SMALL:
        x = GET(missile_record, s, x); y = (uint16_t)(sar(GET(missile_record, s, y), 5) - 0x23); dx = 0x16; shift = 5;
        sound_at = 0x44740f; volume = 0x3bb; frames = 0x4ae53c;
        break;
    case WAVE:
        x = (uint16_t)(GET(shot_record, s, x) - 0x17); y = (uint16_t)(GET(shot_record, s, y) - 0x76);
        frames = 0x4ae5c4;
        break;
    case STAR:
        x = (uint16_t)(GET(shot_record, s, x) - 0xd); y = (uint16_t)(GET(shot_record, s, y) - 0x5f);
        frame = 0x4ae43c; width = 0x35; height = 0x2d; last = 8;
        break;
    default: /* HEAVY */
        x = (uint16_t)(GET(beam_record, s, x) - 0x30); y = (uint16_t)(GET(beam_record, s, y) - 0x5a);
        frames = 0x4ae5d4; volume = 0x384;
        break;
    }
    if (layer == 0) x = (uint16_t)(sar(x, shift + 1) - dx);
    else x = (uint16_t)(sar(x, shift) + rd16(G_SCROLL_X) - 2 * dx);

    const uint32_t slot = free_slot200();
    if (slot) {
        SET(piece_record, slot, wait, 0);
        SET(piece_record, slot, x, x);
        SET(piece_record, slot, y, (uint16_t)(y * 0x1e));
        if (w == GUN) frames = rd32(GET(shot_record, s, owner) + 0x4ae59cu);       /* by its owner */
        if (!frame) frame = rd32(frames + (core_random() & 0xcu));
        SET(piece_record, slot, frame, frame);
        SET(piece_record, slot, w, width);
        SET(piece_record, slot, h, height);
        SET(piece_record, slot, shown, 0);
        SET(piece_record, slot, every, 1);
        SET(piece_record, slot, blink_every, 1);
        SET(piece_record, slot, blink_on, 1);
        SET(piece_record, slot, layer, (uint8_t)layer);
        SET(piece_record, slot, blend, last);
        effect_count(layer);
    }
    sound(sound_at, volume);
}

/* A hit takes `wear` from a blast (0x441ce3, 0x441d4e, 0x441db9, by layer); one
 * used up bursts. True when that was the last. */
static bool wear_blast(uint32_t s, uint16_t wear, int layer)
{
    const int left = (int16_t)GET(charge_record, s, power) - (int16_t)wear;
    SET(charge_record, s, power, (uint16_t)left);
    if (left > 0) return false;
    const uint32_t strength = GET(charge_record, s, strength);                       /* (times 2) */
    const uint32_t slot = free_slot200();
    if (slot) {
        copy_forward(slot, strength * 0xa + 0x4b0d30u, 0x14);
        wr16(AT(piece_record, slot, layer), (uint16_t)(0x800 + layer));
        const uint16_t x = (uint16_t)(GET(charge_record, s, x) + GET(piece_record, slot, x));
        SET(piece_record, slot, x, layer == 0 ? sar(x, 1) : (uint16_t)(x + rd16(G_SCROLL_X)));
        SET(piece_record, slot, y, (uint16_t)(GET(piece_record, slot, y) + GET(charge_record, s, y) * 0x1e));
        effect_count(layer);
    }
    sound_panned(0x447559, (uint32_t)(int32_t)s16(AT(charge_record, s, x)), strength * 0xc + 0x3a0);
    SET(charge_record, s, power, 0);
    wr16(CHARGES_COUNT, (uint16_t)(rd16(CHARGES_COUNT) - 1));
    return !rd16(CHARGES_COUNT);
}

/* ---- a hit ------------------------------------------------------------------------------ */

static uint16_t damage(const target *t, int w, uint32_t s)
{
    if (!t->tables) return 0;
    switch (w) {
    case MISSILE:
        return rd16(rd32(rd32(GET(bomb_record, s, owner) + 0x4b0940u)) * 2 + t->tables);
    case BEAM: {                                                    /* its first frame, near the top: less */
        const bool starting = GET(satellite_record, s, phase) <= 0x28 && GET(satellite_record, s, turn) == GET(satellite_record, s, life);
        return rd16(t->tables + 0xa + (starting ? 0 : 2));
    }
    case BLAST:
        return rd16(GET(charge_record, s, strength) + t->tables + (t == &k_armoured ? 0xau : 0xeu));
    case BLAST_EDGE:
        return rd16(GET(charge_record, s, strength) + t->tables + (t == &k_armoured ? 0xau : 0x16u));
    default:
        return t->damage[w];
    }
}

/* What a hit takes off the armour (its plate's health). */
static uint16_t armour_damage(int w, uint32_t s)
{
    static const uint8_t fixed[WEAPONS] = {4, 0, 8, 4, 7, 4, 8, 0, 0, 0, 4};
    if (w == MISSILE) return rd16(rd32(rd32(GET(bomb_record, s, owner) + 0x4b0940u)) * 2 + 0x496ebau);
    if (w == BLAST || w == BLAST_EDGE) return rd16(GET(charge_record, s, strength) + 0x496ec4u);
    return fixed[w];
}

/* The stagger counter's loss and the shake. */
static void shake_boss(const target *t, int w, uint32_t s, uint32_t e, blow *hit)
{
    uint16_t loss;
    switch (w) {
    case STAR:  loss = 0x14; hit->strength = 0x1e; hit->frames = t->shake == SHAKE_ARM ? 0x20 : 0x18; break;
    case HEAVY: loss = t->shake == SHAKE_ARM ? 0x23 : 0x32; hit->strength = 0x28; hit->frames = 0x10; break;
    case SHIP:  loss = 8; hit->strength = 0x28; hit->frames = 0x30; break;
    case BLAST:
        if (GET(charge_record, s, power)) return;                                        /* only as it bursts */
        loss = 0x64;
        hit->strength = rd16(GET(charge_record, s, strength) + t->shake_tables);
        hit->frames = rd16(GET(charge_record, s, strength) + t->shake_tables + 8);
        break;
    default: return;
    }
    if (t->shake == SHAKE_ARM) hit->strength *= GET(limb_record, e, side);    /* which way it points */
    else hit->angle = 0x5a0000;
    const uint32_t at = t->shake == SHAKE_ARM ? e + t->shake_at : t->shake_at;
    wr16(at, (uint16_t)(rd16(at) - loss));
}

/* The registers the original calls its handlers with. */
static void handler_regs(uint32_t s, uint32_t e, box b, uint32_t through)
{
    set32(R_ESI, s);
    set32(R_EDI, e);
    set32(R_EBP, through);
    set16(R_EAX, b.t);
    set16(R_EBX, b.b);
    set16(R_ECX, b.l);
    set16(R_EDX, b.r);
}

static void hit_target(const target *t, int w, uint32_t s, uint32_t e)
{
    if (!t->hit) return;
    blow hit = {.damage = damage(t, w, s)};
    if (t->shake) shake_boss(t, w, s, e, &hit);
    if (t == &k_armoured) hit.armour = armour_damage(w, s);
    if (w != SHIP && !t->no_score)                                  /* (a ship's: the scan sets it) */
        wr32(G_SCORE_AT, rd32(rd32(s + k_weapons[w].score) + G_SCORES));
    t->hit(e, &hit);
}

/* A beam or a ship through an enemy's shot, a hazard or a shape: it goes to
 * the end of its life (0x44000c, 0x440028, 0x440044). */
static void absorbed(const target *t, uint32_t e)
{
    if (t == &k_shape) {
        const uint32_t type = rd32(GET(shape_record, e, kind) + SHAPE_KINDS);
        SET(shape_record, e, picture, GET(shape_spec, type, loop) + GET(shape_spec, type, loop_step));
        SET(shape_record, e, home, 1);
    } else {
        const uint32_t type = t == &k_shot ? rd32(GET(bullet_record, e, kind) + BULLET_KINDS)
                                           : rd32(GET(hazard_record, e, kind) + HAZARD_KINDS);
        SET(bullet_record, e, picture, GET(bullet_spec, type, loop));       /* (a hazard's are at the same place) */
    }
}

/* Weapon w's shot s hits e: true when the targets are all gone (the pass
 * ends); *list_done when w's list is empty. */
static bool shot_hits(const target *t, int w, uint32_t s, uint32_t e, bool *list_done)
{
    *list_done = false;
    if (t == &k_shot || t == &k_hazard || t == &k_shape) {
        absorbed(t, e);
        return gone(t, e);
    }
    const bool wears = t->blast_wear && (w == BLAST || (w == BLAST_EDGE && t == &k_armoured));
    if (wears && t->boss) {
        *list_done = wear_blast(s, t->blast_wear, t->blast_layer);
        hit_target(t, w, s, e);
        return gone(t, e);
    }
    hit_target(t, w, s, e);
    if (wears) *list_done = wear_blast(s, t->blast_wear, t->blast_layer);
    if (w <= HEAVY) {
        if (!(t->no_spark & 1u << w) && (w == MISSILE || t->alive == ALWAYS || rd16(e + t->alive))) spark(w, s, t->layer);
        if (w == BOMB) wr32(s, 0);
        else wr16(s, 0);
        const uint32_t count = k_weapons[w].count;
        wr16(count, (uint16_t)(rd16(count) - 1));
        *list_done = !rd16(count);
    }
    return gone(t, e);
}

/* The scan's call of the handler, through the variable at `through`: w's
 * shot_hits, or what a sound has put there since (see the top). */
static bool call_handler(const target *t, int w, uint32_t through, uint32_t s, uint32_t e, box b, bool *list_done)
{
    const uint32_t handler = rd32(through);
    if (handler == rd32(t->handlers + 4 * (uint32_t)w)) return shot_hits(t, w, s, e, list_done);
    handler_regs(s, e, b, through);
    cmp16(b.b, rd16(G_BOX_T));                                      /* the flags it is called with */
    core_callind(handler, 0x435d87u);
    *list_done = (EAX & 0xff) != 0;
    return flag(R_ZF);
}

/* ---- the scan --------------------------------------------------------------------------- */

/* One shot list against the box at G_BOX_L..: true when the targets are gone. */
static bool scan_list(const target *t, int w, uint32_t e)
{
    const uint16_t n = rd16(k_weapons[w].count);
    const uint32_t handler = rd32(t->handlers + 4 * (uint32_t)w);
    if (!n || !handler) return false;
    wr32(G_HANDLER, handler);
    if (w == BLAST) wr32(G_HANDLER2, rd32(t->handlers + 4 * BLAST_EDGE));
    wr16(G_LIST_LEFT, n);
    uint32_t s = k_weapons[w].base;
    do {
        do s += k_weapons[w].stride; while (w == BOMB ? !rd32(s) : !rd16(s));
        box b = shot_box(w, s);
        bool hit = overlaps(b), done = false, over = false;
        if (hit) {
            over = call_handler(t, w, G_HANDLER, s, e, b, &done);
        } else if (w == BLAST) {
            b = shot_box(BLAST_EDGE, s);
            if (overlaps(b)) over = call_handler(t, BLAST_EDGE, G_HANDLER2, s, e, b, &done);
        }
        if (over) return true;
        if (done) return false;
        wr16(G_LIST_LEFT, (uint16_t)(rd16(G_LIST_LEFT) - 1));
    } while (rd16(G_LIST_LEFT));
    return false;
}

/* Player p's ship, while its beam (the gauge at 0x4b0e04 / 0x4b0e10) is in
 * mid-charge: everything above the ship. */
static bool scan_ship(const target *t, unsigned p, uint32_t e)
{
    const uint32_t gauge = rd32(0x4b0e04u + 0xc * p), handler = rd32(t->handlers + 4 * SHIP);
    if (gauge < 0x1b || gauge > 0xc0 || !handler) return false;
    wr32(G_HANDLER, handler);
    const box b = sized(PL_GET(p, x) + 8u, 0, 0x30, PL_GET(p, y) + 0x18u);
    if (!overlaps(b)) return false;
    wr32(G_SCORE_AT, PL_AT(p, score));
    bool done;
    return call_handler(t, SHIP, G_HANDLER, t->handlers, e, b, &done);
}

/* 0x435cd4: everything the players have in the air against target e with box
 * b; true when the targets are all gone. */
static bool scan(const target *t, uint32_t e, box b)
{
    wr16(G_BOX_L, b.l);
    wr16(G_BOX_R, b.r);
    wr16(G_BOX_T, b.t);
    wr16(G_BOX_B, b.b);
    if ((int16_t)b.l >= 0x280 || (int16_t)b.r < 0 || (int16_t)b.t >= 0x190 || (int16_t)b.b < 0) return false;
    for (int w = GUN; w <= BLAST; w++)
        if (scan_list(t, w, e)) return true;
    return scan_ship(t, 0, e) || scan_ship(t, 1, e);
}

bool shots_against_mover(uint32_t m, uint16_t l, uint16_t t, uint16_t r, uint16_t b)
{
    return scan(&k_mover, m, (box){l, t, r, b});
}

/* ---- the passes ------------------------------------------------------------------------- */

/* A list of targets. */
typedef enum { FREE, SKIPPED, TESTED } state;       /* no record, one left out, one to test */
typedef struct {
    const target *t;
    uint32_t count, base, stride;
    state (*state)(uint32_t e);
    box (*box)(uint32_t e);
} list;

static void pass(const list *k)
{
    const uint16_t n = rd16(k->count);
    if (!n) return;
    wr16(G_LOOP_LEFT, n);
    uint32_t e = k->base;
    do {
        state st;
        do st = k->state(e += k->stride); while (st == FREE);
        if (st == TESTED && scan(k->t, e, k->box(e))) return;
        wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
    } while (rd16(G_LOOP_LEFT));
}

/* y in 1/30 pixels */
static uint32_t y30(uint32_t at) { return (uint32_t)(s16(at) / 30); }
/* a 17.15 coordinate, rounded or not */
static uint32_t fix(uint32_t at) { return (uint32_t)((int32_t)rd32(at) >> 15); }
static uint32_t fix_rounded(uint32_t at) { return (uint32_t)((int32_t)(rd32(at) + 0x4000) >> 15); }
static uint32_t scroll(void) { return rd16(G_SCROLL_X); }
#define F(off) rd16(e + (off))

static state any(uint32_t e) { return rd16(e) ? TESTED : FREE; }
static state only_1(uint32_t e) { return rd16(e) == 1 ? TESTED : FREE; }
static state unless_6(uint32_t e) { return !rd16(e) ? FREE : F(6) ? SKIPPED : TESTED; }
static state unless_14(uint32_t e) { return !rd16(e) ? FREE : F(0x14) ? SKIPPED : TESTED; }
static state whole(uint32_t e) { return !rd16(e) ? FREE : rd16(e) != 1 || GET(gun_object, e, no_fire) ? SKIPPED : TESTED; }
static state bit_1(uint32_t e) { return !rd16(e) ? FREE : rd16(e) & 2 ? TESTED : SKIPPED; }

/* Enemy shots, hazards and shapes, by their type records, until their end. */
static uint32_t shot_type(uint32_t e) { return rd32(GET(bullet_record, e, kind) + BULLET_KINDS); }
static uint32_t hazard_type(uint32_t e) { return rd32(GET(hazard_record, e, kind) + HAZARD_KINDS); }
static uint32_t shape_type(uint32_t e) { return rd32(GET(shape_record, e, kind) + SHAPE_KINDS); }
static state shot_state(uint32_t e)
{
    return !GET(bullet_record, e, picture) ? FREE :
           GET(bullet_record, e, picture) < GET(bullet_spec, shot_type(e), loop) ? TESTED : SKIPPED;
}
static state hazard_state(uint32_t e)
{
    return !GET(hazard_record, e, picture) ? FREE :
           GET(hazard_record, e, picture) < GET(hazard_spec, hazard_type(e), loop) ? TESTED : SKIPPED;
}
static state shape_state(uint32_t e)
{
    return !GET(shape_record, e, home) ? FREE :
           GET(shape_record, e, picture) <= GET(shape_spec, shape_type(e), loop) ? TESTED : SKIPPED;
}
static box shot_target_box(uint32_t e)
{
    const uint32_t ty = shot_type(e);
    return sized(sar(GET(bullet_record, e, x), 4) - scroll() + GET(bullet_spec, ty, box_x),
                 sar(GET(bullet_record, e, y), 4) + (uint32_t)GET(bullet_spec, ty, box_y),
                 GET(bullet_spec, ty, box_w), GET(bullet_spec, ty, box_h));
}
static box hazard_box(uint32_t e)
{
    const uint32_t ty = hazard_type(e);
    return sized(fix_rounded(AT(hazard_record, e, x)) - scroll() - GET(hazard_spec, ty, box_x),
                 fix_rounded(AT(hazard_record, e, y)) - GET(hazard_spec, ty, box_y),
                 GET(hazard_spec, ty, box_w), GET(hazard_spec, ty, box_h));
}
static box shape_box(uint32_t e)
{
    const uint32_t ty = shape_type(e);
    return sized(fix_rounded(AT(shape_record, e, x)) - GET(shape_spec, ty, box_x),
                 fix_rounded(AT(shape_record, e, y)) - GET(shape_spec, ty, box_y),
                 GET(shape_spec, ty, box_w), GET(shape_spec, ty, box_h));
}

static box pickup_box(uint32_t e) { return sized(GET(capsule_record, e, x) - scroll() + 2, y30(AT(capsule_record, e, y)) - 0x20, 0x28, 0xe); }
static box carrier_box(uint32_t e) { return sized(GET(carrier_record, e, x) + 8 - scroll(), y30(AT(carrier_record, e, y)) - 0x2c, 0x28, 0x24); }
static box object1_box(uint32_t e)
{
    return sized(y30(AT(object1_record, e, x)) - scroll() + GET(object1_record, e, kind.box_x),
                 y30(AT(object1_record, e, y)) + GET(object1_record, e, kind.box_y),
                 GET(object1_record, e, kind.box_w), GET(object1_record, e, kind.box_h));
}
static box gun_object_box(uint32_t e)
{
    return sized(GET(gun_object, e, x) - scroll() + GET(gun_object, e, box_x),
                 y30(AT(gun_object, e, y)) + GET(gun_object, e, box_y),
                 GET(gun_object, e, box_w), GET(gun_object, e, box_h));
}
static box armoured_box(uint32_t e)
{
    return sized(sar(GET(armoured_record, e, x), 5) + GET(armoured_record, e, box_x) - scroll(),
                 y30(AT(armoured_record, e, y)) + GET(armoured_record, e, box_y),
                 GET(armoured_record, e, box_w), GET(armoured_record, e, box_h));
}

/* The enemy classes: as the register-level hitbox routines the contacts use (hitbox.c). */
static box enemy1_box(uint32_t e)
{
    return sized(sar(GET(enemy1_record, e, x), 5) - scroll() + GET(enemy1_record, e, kind.box_x),
                 (uint32_t)GET(enemy1_record, e, y) + GET(enemy1_record, e, kind.box_y),
                 GET(enemy1_record, e, kind.box_w), GET(enemy1_record, e, kind.box_h));
}
static box enemy2_box(uint32_t e)
{
    return sized(2u * GET(enemy2_record, e, x) - GET(enemy2_record, e, kind.box_x),
                 2u * GET(enemy2_record, e, y) - GET(enemy2_record, e, kind.box_y),
                 GET(enemy2_record, e, kind.box_w), GET(enemy2_record, e, kind.box_h));
}
static box enemy3_box(uint32_t e)
{
    return sized(GET(enemy3_record, e, x) - scroll() - GET(enemy3_record, e, kind.box_x),
                 (uint32_t)GET(enemy3_record, e, y) - GET(enemy3_record, e, kind.box_y),
                 GET(enemy3_record, e, kind.box_w), GET(enemy3_record, e, kind.box_h));
}
static box enemy4_box(uint32_t e)
{
    return sized(sar(GET(enemy4_record, e, x), 5) - scroll() + GET(enemy4_record, e, kind.box_x),
                 2u * GET(enemy4_record, e, y) + GET(enemy4_record, e, kind.box_y),
                 GET(enemy4_record, e, kind.box_w), GET(enemy4_record, e, kind.box_h));
}
static box enemy5_box(uint32_t e)
{
    return sized(GET(enemy5_record, e, x) + GET(enemy5_record, e, kind.box_x) - scroll(),
                 (uint32_t)GET(enemy5_record, e, y) + GET(enemy5_record, e, kind.box_y),
                 GET(enemy5_record, e, kind.box_w), GET(enemy5_record, e, kind.box_h));
}
static box enemy6_box(uint32_t e)
{
    return sized(2u * GET(enemy6_record, e, x) + GET(enemy6_record, e, box_x),
                 2u * GET(enemy6_record, e, y) + GET(enemy6_record, e, box_y), GET(enemy6_record, e, box_w),
                 GET(enemy6_record, e, box_h));
}
static box enemy7_box(uint32_t e)
{
    return sized(2u * GET(enemy7_record, e, x) - scroll() + GET(enemy7_record, e, offset_x) + GET(enemy7_record, e, box_x),
                 2u * GET(enemy7_record, e, y) + GET(enemy7_record, e, box_y),
                 GET(enemy7_record, e, box_w), GET(enemy7_record, e, box_h));
}
static box enemy8_box(uint32_t e)
{
    return sized(rd16(AT(enemy8_record, e, x) + 2) - scroll() + GET(enemy8_record, e, box_x),
                 (uint32_t)rd16(AT(enemy8_record, e, y) + 2) + GET(enemy8_record, e, box_y),
                 GET(enemy8_record, e, box_w), GET(enemy8_record, e, box_h));
}
static box enemy9_box(uint32_t e)
{
    return sized(fix(AT(enemy9_record, e, x)) - scroll() + GET(enemy9_record, e, kind.box_x),
                 fix(AT(enemy9_record, e, y)) + GET(enemy9_record, e, kind.box_y),
                 GET(enemy9_record, e, kind.box_w), GET(enemy9_record, e, kind.box_h));
}
static box class10_box(uint32_t e)
{
    return sized((uint32_t)GET(enemy10_record, e, x) + GET(enemy10_record, e, course_x) - scroll() + GET(enemy10_record, e, box_x),
                 (uint32_t)GET(enemy10_record, e, y) + GET(enemy10_record, e, course_y) + GET(enemy10_record, e, box_y),
                 GET(enemy10_record, e, box_w), GET(enemy10_record, e, box_h));
}

/* A box around a centre. */
static box around(uint32_t x, uint32_t y, uint32_t half_w, uint32_t half_h)
{
    return (box){(uint16_t)(x - half_w), (uint16_t)(y - half_h), (uint16_t)(x + half_w), (uint16_t)(y + half_h)};
}

/* 0x4352c7: the big enemies, part by part: four of their own, then the six
 * at EAX 0xc down to 2. The part tested stays in G_PART_* for the hit. */
static bool big_part(uint32_t e, uint32_t part, uint32_t half_w, uint32_t half_h)
{
    const uint32_t at = AT(big_enemy_record, e, trail) + rd16(part + GET(big_enemy_record, e, places));
    const uint16_t x = (uint16_t)(2 * GET(trail_point, at, x)), y = (uint16_t)(2 * GET(trail_point, at, y));
    wr16(G_PART_X, x);
    wr16(G_PART_Y, y);
    return scan(&k_big, e, around(x, y, half_w, half_h));
}
static void pass_big(void)
{
    static const struct { uint8_t part, at, level, half_w, half_h; } own[] = {
        {0x12, BIG_FLINCH(8), 4, 0xf, 0xd}, {0x10, BIG_FLINCH(9), 5, 0x12, 0x10}, {0xe, BIG_FLINCH(7), 3, 0x11, 0xf}, {0, BIG_FLINCH(0), 3, 0xf, 0xd},
    };
    const uint16_t n = rd16(BIG_ENEMIES_COUNT);
    if (!n) return;
    wr16(G_LOOP_LEFT, n);
    uint32_t e = BIG_ENEMIES;
    do {
        do e += sizeof(big_enemy_record); while (!GET(big_enemy_record, e, health));
        for (unsigned i = 0; i < sizeof own / sizeof own[0]; i++) {
            wr32(G_PART_AT, own[i].at);
            wr16(G_PART_LEVEL, own[i].level);
            if (big_part(e, own[i].part, own[i].half_w, own[i].half_h)) return;
        }
        wr32(G_PART_AT, BIG_FLINCH(6));
        wr16(G_PART_LEVEL, 2);
        for (uint32_t part = 0xc; part; part -= 2) {
            if (big_part(e, part, 0xf, 0xd)) return;
            wr32(G_PART_AT, rd32(G_PART_AT) - (uint32_t)sizeof(part_flinch));
        }
        wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
    } while (rd16(G_LOOP_LEFT));
}

/* 0x43567d, 0x43587a: a boss's arm, its five joints from the body out. */
static void pass_arm(const target *t, uint32_t alive_at, uint32_t e)
{
    if (!rd16(alive_at)) return;
    for (uint32_t j = 0; j < 5; j++) {
        const uint32_t x = fix(AT(limb_record, e, shoulder.x) + 8 * j), y = fix(AT(limb_record, e, shoulder.y) + 8 * j);
        if (scan(t, e, j < 4 ? around(x, y, 0x12, 0xf) : around(x, y, 0xc, 0xa))) return;
    }
}

/* 0x4355f7: the level 2 boss. Its body's hit does not look at the record
 * (EDI), which the original leaves as it was. */
static void pass_boss2(void)
{
    if (!B2_GET(health)) return;
    if (scan(&k_boss2, 0, around(fix(B2_AT(x)), fix(B2_AT(y)), 0x3c, 0x32))) return;
    for (uint32_t i = 0; i < 4; i++) pass_arm(&k_boss2arm, B2_AT(arms[i]), B2_AT(arms[i]));
}

/* 0x4357e6: the level 3 boss; its arms take the body's health. */
static void pass_boss3(void)
{
    if (!B3_GET(health) || B3_GET(B3_FAR_AWAY)) return;
    if (scan(&k_boss3, 0, around(fix(B3_AT(trunk_x)), fix(B3_AT(trunk_y)), 0x41, 0x28))) return;
    for (uint32_t i = 0; i < 4; i++) pass_arm(&k_boss3, B3_AT(health), B3_AT(limbs[i]));
}

/* 0x4359e7: the level 4 boss's nine segments. */
static void pass_boss4(void)
{
    if (!B4_GET(health)) return;
    wr16(G_LOOP_LEFT, 9);
    uint32_t e = B4_AT(segments);
    do {
        if (!GET(boss4_segment, e, behind) && scan(&k_boss4, e, around(GET(boss4_segment, e, x), GET(boss4_segment, e, y), GET(boss4_segment, e, half_w), GET(boss4_segment, e, half_h)))) return;
        e += sizeof(boss4_segment);
        wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
    } while (rd16(G_LOOP_LEFT));
}

/* 0x435a42: the level 5 boss. */
static void pass_boss5(void)
{
    if (B5_GET(health) && !B5_GET(behind)) scan(&k_boss5, 0, around(B5_GET(x), B5_GET(y), 0x60, 0x50));
}

/* 0x435a81: the final boss: its first form, the dome, the turrets, the core. */
static state turret_state(uint32_t e) { return !GET(final_gun, e, age) ? FREE : GET(final_gun, e, health) ? TESTED : SKIPPED; }
static box turret_box(uint32_t e) { return sized(GET(final_gun, e, x) - scroll() + 0x10, y30(AT(final_gun, e, y)) - 0x38, 0x34, 0x28); }
static void pass_final(void)
{
    static const list turrets = {&k_turret, FB_AT(turrets), FINAL_TURRETS, sizeof(final_gun), turret_state, turret_box};
    if (FB_GET(outer.part.health) && FB_GET(outer.open) >= 0xf)
        scan(&k_final1, 0, sized(FB_GET(outer.part.x) - scroll() + 0x9d, y30(FB_AT(outer.part.y)) - 0xc9, 0x5a, 0x50));
    if (FB_GET(dome.health))
        scan(&k_dome, 0, sized(FB_GET(dome.gun.x) - scroll() + 0x31, y30(FB_AT(dome.gun.y)) - 0x6a, 0x5a, 0x46));
    pass(&turrets);
    if (FB_GET(core.part.health))
        scan(&k_core, 0, sized(FB_GET(core.part.x) - scroll() + 0x52, y30(FB_AT(core.part.y)) - 0x96, 0x88, 0x54));
}

/* ---- the entries ------------------------------------------------------------------------ */

#define PASS(addr, body)                                                    \
    HAND_FN(addr)                                                           \
    {                                                                       \
        const entry_regs saved = entry_regs_save();                         \
        body;                                                               \
        entry_regs_restore(&saved);                                         \
        x86_ret();                                                          \
    }
#define LIST(addr, t, count, base, stride, state, box)                      \
    static const list k_##addr = {t, count, base, stride, state, box};      \
    PASS(addr, pass(&k_##addr))

LIST(434c32, &k_shot,     BULLETS_COUNT, BULLETS, sizeof(bullet_record), shot_state, shot_target_box)
LIST(434cc7, &k_hazard,   HAZARDS_COUNT, HAZARDS, sizeof(hazard_record), hazard_state, hazard_box)
LIST(434d5c, &k_shape,    SHAPES_COUNT, SHAPES, sizeof(shape_record), shape_state, shape_box)
LIST(434df0, &k_pickup,   CAPSULES_CLOSED, CAPSULES, sizeof(capsule_record), only_1, pickup_box)
LIST(434e68, &k_carrier,  CARRIERS_COUNT, CARRIERS, sizeof(carrier_record), only_1, carrier_box)
LIST(434ee0, &k_object1,  OBJECTS1_COUNT, OBJECTS1, sizeof(object1_record), unless_6, object1_box)
LIST(434f67, &k_object2,  OBJECTS2_COUNT, OBJECTS2, sizeof(object2_record), whole, gun_object_box)
LIST(434fec, &k_object3,  OBJECTS3_COUNT, OBJECTS3, sizeof(object3_record), whole, gun_object_box)
LIST(435071, &k_armoured, ARMOURED_COUNT, ARMOURED, sizeof(armoured_record), bit_1, armoured_box)
LIST(4350f4, &k_enemy1,   ENEMIES1_COUNT, ENEMIES1, sizeof(enemy1_record), any, enemy1_box)
LIST(43514c, &k_enemy2,   ENEMIES2_COUNT, ENEMIES2, sizeof(enemy2_record), unless_6, enemy2_box)
LIST(4351ae, &k_enemy3,   ENEMIES3_COUNT, ENEMIES3, sizeof(enemy3_record), unless_6, enemy3_box)
LIST(435210, &k_enemy4,   ENEMIES4_COUNT, ENEMIES4, sizeof(enemy4_record), any, enemy4_box)
LIST(435268, &k_enemy5,   ENEMIES5_COUNT, ENEMIES5, sizeof(enemy5_record), unless_14, enemy5_box)
LIST(4354e9, &k_enemy6,   ENEMIES6_COUNT, ENEMIES6, sizeof(enemy6_record), any, enemy6_box)
LIST(435544, &k_enemy7,   ENEMIES7_COUNT, ENEMIES7, sizeof(enemy7_record), any, enemy7_box)
LIST(43559c, &k_enemy8,   ENEMIES8_COUNT, ENEMIES8, sizeof(enemy8_record), any, enemy8_box)
LIST(435b7e, &k_enemy9,   ENEMIES9_COUNT, ENEMIES9, sizeof(enemy9_record), any, enemy9_box)
LIST(435bd6, &k_class10,  ENEMIES10_COUNT, ENEMIES10, sizeof(enemy10_record), any, class10_box)
PASS(4352c7, pass_big())
PASS(4355f7, pass_boss2())
PASS(4357e6, pass_boss3())
PASS(4359e7, pass_boss4())
PASS(435a42, pass_boss5())
PASS(435a81, pass_final())
