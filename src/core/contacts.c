/*
 * The players' contacts (stage C, docs/plan.md), in plain C. Player1_Contacts
 * (0x4328ef) and Player2_Contacts (0x432974), HAND_STATE in replaced.h, are
 * called by Player_Move: the player's box from its position, then the
 * pickups it touches (0x434b80), the floating ship part (0x4346d4), and,
 * unless it is invulnerable or assembling, its contact with every kind of
 * enemy, boss part and hazard (0x4329f9). The three are shared by both
 * players, which 0x46ff80 tells apart (0 or 4).
 *
 * What a contact does to the enemy is in deaths.c and bosses.c: the small
 * ones die, the big ones and the bosses take a hit. The boxes of the small
 * ones' records, the segment test (Core_Cross4) and the pixel test stay
 * register-level; the boxes are handed on in the registers they leave (CX,
 * DX, AX, BX) and the record being tested in EDI. A hit that costs the player
 * its ship ends with CF set and the original unwinds the whole scan (the ESP
 * saved at 0x46ff7c); a box halved for a boss is then left halved.
 *
 * The entries leave the registers as they found them.
 */
#include "core.h"
#include "hud.h"
#include "deaths.h"
#include "effects.h"
#include "pickups.h"

#define G_SHOT_OWNER    0x46ff80u   /* dword: the player (0 or 4) */
#define G_SCORE_AT      0x46ffe8u   /* dword: that player's score */
#define G_SCAN_ESP      0x46ff7cu   /* dword: the ESP the contact scan unwinds to */
#define G_LOOP_LEFT     0x46ffa4u
#define G_BOX_L         0x470888u   /* words: the player's box: left, right, top, bottom */
#define G_BOX_R         0x47088au
#define G_BOX_T         0x47088cu
#define G_BOX_B         0x47088eu
#define G_BOX_OFFSETS   0x470890u   /* words: the box from the ship's position: x, y, width, height */
#define G_HANDLER       0x46ffb0u

static void set8(unsigned r, uint32_t v) { WR_REG(r, 1, v & 0xff); }
static void set16(unsigned r, uint32_t v) { WR_REG(r, 2, v & 0xffff); }
static void set32(unsigned r, uint32_t v) { WR_REG(r, 4, v); }
static int16_t r16(unsigned r) { return (int16_t)RD_REG(r, 2); }
static uint32_t sxw(uint32_t va) { return (uint32_t)(int32_t)(int16_t)rd16(va); }

/* ---- the player's hit (0x433bd3) ----------------------------------------------------------- */

/* A sound cue as the original makes it: EBX = id (left set), ECX = b
 * (restored). */
static void cue_ecx(uint32_t id, uint32_t b)
{
    cue_add(id, b);
    DIFF_POISON(R_EBX, 4);
}

/* 0x433d4d: the main ship explodes at (x, y), in layer 0: a burst, a ring,
 * smoke, debris and (three frames in four) a shock wave, each while there is
 * room in its list. */
static void explode(uint16_t x, uint16_t y)
{
    static const puff_kind smoke = {0x58, 0x32, 0, 1, 1, 0xc0};
    static const piece_kind shock = {0x10d, 0x3e, 1, 1, 1, 0, 0x10};
    x = (uint16_t)(x + 0x20);
    y = (uint16_t)(y + 0x24);
    const uint16_t ex = (uint16_t)((int16_t)x >> 1), ey = (uint16_t)(y * 0x1e);
    burst_at(x, y);
    burst_at_fine(ex, ey);
    burst_layer(0);
    burst(BURST_SHIP);
    if (ring(RING_WIDE, 0x64, ex, ey, 0, 0) && puff(ex, ey, &smoke) && debris(ex, ey, 0, &k_debris_medium)
        && rd32(G_GAME_TIME) & 3)
        piece(0x4b0400, 0, (uint16_t)(ex - 0x86), (uint16_t)(ey - 0x744), &shock);
    cue_ecx(0x4bbe60, 8);
    sound(0x4475c1, rd16(0x4accdc));
    DIFF_POISON(R_EAX, 4);                         /* the pan, left in EAX */
}

/* 0x433bd3: the player is hit by DL (CX for the spark). A special ship
 * loses DL energy (twice for ship 4), flashes and throws a spark: CF clear.
 * The main ship loses a speed step, a weapon power and a second weapon level
 * (each unless kept by the script), its second weapon slows, it explodes and
 * is invulnerable for 0x8c frames, its fire and swapped controls let go:
 * CF set, which ends the contact scan. */
bool hit_player(void)
{
    const unsigned p = rd32(G_SHOT_OWNER) ? 1 : 0;
    const uint8_t type = PL_GET(p, ship_type);
    if (type) {
        uint8_t dl = (uint8_t)RD_REG(R_EDX, 1);
        if (type == 4) {
            dl = (uint8_t)(dl + dl);
            set8(R_EDX, dl);
        }
        PL_SET(p, flashing, 0x10);
        const uint8_t energy = (uint8_t)(PL_GET(p, energy) - dl);
        PL_SET(p, energy, (energy & 0x80) ? 0 : energy);
        const uint32_t s = free_slot30();
        if (s) {
            SET(puff_record, s, n, (uint16_t)r16(R_ECX));
            const uint16_t sx = (uint16_t)(((int16_t)PL_GET(p, x) >> 1) + 0xe);
            const uint16_t sy = (uint16_t)(PL_GET(p, y) * 0x1e + 0x4b0);
            set16(R_EAX, sy);
            SET(puff_record, s, x, sx);
            SET(puff_record, s, y, sy);
            SET(puff_record, s, left, 0x2c);
            set32(R_EAX, 0x207724 + rd32(G_ARENA_BASE));
            SET(puff_record, s, places, 0x207724 + rd32(G_ARENA_BASE));
            SET(puff_record, s, layer, 0);
            SET(puff_record, s, wait, 0);
            SET(puff_record, s, speed, 2);
            SET(puff_record, s, age_mask, 0);
            wr16(PUFFS_COUNT1, (uint16_t)(rd16(PUFFS_COUNT1) + 1));
            fill_random_flags(s, 0x8080);
            DIFF_POISON(R_EDX, 2);                       /* DX = 0x8080 in the original */
        }
        cue_ecx(0x4bbe29, 0);
        sound(0x4474b3, 0x3b6);
        DIFF_POISON(R_ECX, 4);                     /* the volume, left in ECX */
        set_flag(R_CF, false);
        return false;
    }
    if (!PL_GET(p, protect_speed) && rd16(PL_AT(p, speed)) > 2) {
        wr16(PL_AT(p, speed), (uint16_t)(rd16(PL_AT(p, speed)) - 1));
        PL_SET(p, speed_shown, (uint16_t)(PL_GET(p, speed_shown) - 1));
    }
    if (!PL_GET(p, protect_weapon) && PL_GET(p, weapon) > 1) PL_SET(p, weapon, (uint8_t)(PL_GET(p, weapon) - 1));
    PL_SET(p, weapon_step, 0);
    if (!PL_GET(p, protect_weapon2) && rd32(PL_AT(p, weapon2))) wr32(PL_AT(p, weapon2), rd32(PL_AT(p, weapon2)) - 1);
    if (PL_GET(p, weapon2_delay) != 0x4b) PL_SET(p, weapon2_delay, (uint8_t)(PL_GET(p, weapon2_delay) + 0x19));
    PL_SET(p, protect_speed, 0);
    PL_SET(p, protect_weapon, 0);
    PL_SET(p, protect_weapon2, 0);
    explode(PL_GET(p, x), PL_GET(p, y));
    PL_SET(p, disabled, 0x8c);
    wr16(0x55c990u + 0x18 * p, 0);
    PL_SET(p, swapped, 0);
    PL_SET(p, swap_left, 0);
    set_flag(R_CF, true);
    return true;
}

/* CX..DX, AX..BX (left, right, top, bottom) against the player's box. */
static bool overlaps(void)
{
    return !(r16(R_ECX) > (int16_t)rd16(G_BOX_R) || r16(R_EDX) < (int16_t)rd16(G_BOX_L)
             || r16(R_EAX) > (int16_t)rd16(G_BOX_B) || r16(R_EBX) < (int16_t)rd16(G_BOX_T));
}

static void set_box(uint16_t l, uint16_t r, uint16_t t, uint16_t b)
{
    set16(R_ECX, l);
    set16(R_EDX, r);
    set16(R_EAX, t);
    set16(R_EBX, b);
}

/* The player's hit (0x433bd3) by DL and CX; true when it unwinds the scan. */
static bool player_hit(uint8_t dl, uint16_t cx)
{
    set8(R_EDX, dl);
    set16(R_ECX, cx);
    return hit_player();
}

/* The next live record from the register EDI (AX: its first word). */
static void scan(uint32_t stride)
{
    uint32_t edi = EDI;
    do {
        edi += stride;
        set16(R_EAX, rd16(edi));
    } while (!rd16(edi));
    set32(R_EDI, edi);
}

/* A list's count into AX (AX is 0 between the lists) and the loop counter. */
static uint16_t list_start(uint32_t count_at, uint32_t base)
{
    const uint16_t n = rd16(count_at);
    set16(R_EAX, n);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        set32(R_EDI, base);
    }
    return n;
}
static bool list_next(void)
{
    wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
    if (rd16(G_LOOP_LEFT)) return true;
    set16(R_EAX, 0);
    return false;
}

/* ---- the enemies' lists ------------------------------------------------------------ */

typedef struct {
    uint32_t count, base, stride, skip;       /* skip: a word that, set, leaves the record out */
    rt_func box;
    unsigned enemy_class;
    uint32_t box_at;                          /* its CALL */
    uint8_t dl;
    uint16_t cx;
} enemy_list;

static bool enemies(const enemy_list *k)
{
    if (!list_start(k->count, k->base)) return false;
    do {
        scan(k->stride);
        if (k->skip && rd16(EDI + k->skip)) continue;
        core_call(k->box, k->box_at + 5);
        if (!overlaps()) continue;
        enemy_die(k->enemy_class, EDI);
        if (player_hit(k->dl, k->cx)) return true;
    } while (list_next());
    return false;
}

static const enemy_list k_class1 = {ENEMIES1_COUNT, ENEMIES1, sizeof(enemy1_record), 0, f_4342e0, 1, 0x432a1e, 6, 0xc};
static const enemy_list k_class2 = {ENEMIES2_COUNT, ENEMIES2, sizeof(enemy2_record), offsetof(enemy2_record, state), f_43430a, 2, 0x432a92, 8, 0x10};
static const enemy_list k_class3 = {ENEMIES3_COUNT, ENEMIES3, sizeof(enemy3_record), offsetof(enemy3_record, far), f_434338, 3, 0x432b06, 6, 0xc};
static const enemy_list k_class4 = {ENEMIES4_COUNT, ENEMIES4, sizeof(enemy4_record), 0, f_43435e, 4, 0x432b70, 6, 0xc};
static const enemy_list k_class5 = {ENEMIES5_COUNT, ENEMIES5, sizeof(enemy5_record), offsetof(enemy5_record, wait), f_43438b, 5, 0x432be1, 6, 0xc};
static const enemy_list k_class6 = {ENEMIES6_COUNT, ENEMIES6, sizeof(enemy6_record), 0, f_4343d4, 6, 0x432eea, 0xc, 0x18};
static const enemy_list k_class7 = {ENEMIES7_COUNT, ENEMIES7, sizeof(enemy7_record), 0, f_4343f9, 7, 0x432f54, 0xc, 0x18};
static const enemy_list k_class8 = {ENEMIES8_COUNT, ENEMIES8, sizeof(enemy8_record), 0, f_434429, 8, 0x432fc1, 0xc, 0x18};
static const enemy_list k_class9 = {ENEMIES9_COUNT, ENEMIES9, sizeof(enemy9_record), 0, f_43457c, 9, 0x433551, 6, 0xc};
static const enemy_list k_objects = {ENEMIES10_COUNT, ENEMIES10, sizeof(enemy10_record), 0, f_4345a6, 10, 0x4335bb, 6, 0xc};

/* One part of a big enemy (0x46ff74 and 0x46ff4a: for its hit routine), by
 * its offset in the part list: dx, dy around its centre. */
static bool big_part(uint32_t at, uint16_t dx, uint16_t dy, uint8_t dl, uint16_t cx)
{
    static const blow b = {.damage = 0x190};
    big_enemy_part(EDI, at);
    const uint16_t x = rd16(G_BIG_X), y = rd16(G_BIG_Y);
    set_box((uint16_t)(x - dx), (uint16_t)(x + dx), (uint16_t)(y - dy), (uint16_t)(y + dy));
    if (!overlaps()) return false;
    big_enemy_hit(EDI, &b);
    return player_hit(dl, cx);
}

/* The big enemies (0x52b2bc): four parts and six more. */
static bool big_enemies(void)
{
    static const struct { uint32_t at, record; uint16_t level, dx, dy; uint8_t dl; uint16_t cx; } parts[4] = {
        {0x12, BIG_FLINCH(8), 4, 0xc, 0xa, 6, 0xc}, {0x10, BIG_FLINCH(9), 5, 6, 5, 8, 0x10},
        {0xe, BIG_FLINCH(7), 3, 0xa, 8, 6, 0xc}, {0, BIG_FLINCH(0), 3, 5, 4, 6, 0xc},
    };
    if (!list_start(BIG_ENEMIES_COUNT, BIG_ENEMIES)) return false;
    do {
        scan(0x5a4);
        for (int i = 0; i < 4; i++) {
            wr32(G_BIG_PART, parts[i].record);
            wr16(G_BIG_LEVEL, parts[i].level);
            if (big_part(parts[i].at, parts[i].dx, parts[i].dy, parts[i].dl, parts[i].cx)) return true;
        }
        wr32(G_BIG_PART, BIG_FLINCH(6));
        wr16(G_BIG_LEVEL, 2);
        for (uint32_t at = 0xc; at; at -= 2) {
            if (big_part(at, 4, 4, 4, 8)) return true;
            wr32(G_BIG_PART, rd32(G_BIG_PART) - (uint32_t)sizeof(part_flinch));
        }
    } while (list_next());
    return false;
}

/* ---- the bosses ------------------------------------------------------------------- */

static uint16_t g_box[4];

/* The box halved for a boss's outline (PUSH, SAR), and put back. */
static void box_halve(void)
{
    for (int i = 0; i < 4; i++) {
        g_box[i] = rd16(G_BOX_L + 2 * i);
        wr16(G_BOX_L + 2 * i, (uint16_t)((int16_t)g_box[i] >> 1));
    }
}
static void box_restore(void)
{
    for (int i = 0; i < 4; i++) wr16(G_BOX_L + 2 * i, g_box[i]);
}

/* Core_Cross4 on the outline's points (EAX, EBX, EBP, EDI from the words at
 * ESI + a, b, c, d): true unless it reports no crossing (ZF). */
static bool cross(int a, int b, int c, int d, uint32_t at)
{
    const uint32_t esi = ESI;
    set32(R_EAX, sxw(esi + a));
    set32(R_EBX, sxw(esi + b));
    set32(R_EBP, sxw(esi + c));
    set32(R_EDI, sxw(esi + d));
    core_call(f_433acd, at + 5);
    return !flag(R_ZF);
}

/* A boss's six-point outline at `points` (the tests 0x17 bytes apart from
 * `at`, the last one 0x16): inside, its hit routine and the player's. */
static bool outline6(uint32_t points, uint32_t at, hit_func hit)
{
    set32(R_ESI, points);
    static const int8_t pts[6][4] = {{0, 2, 4, 6}, {4, 6, 8, 0xa}, {8, 0xa, 0xc, 0xe},
                                      {0xc, 0xe, 0x10, 0x12}, {0x10, 0x12, 0x14, 0x16}, {0x14, 0x16, 0, 2}};
    static const uint8_t step[6] = {0, 0x1b, 0x32, 0x49, 0x60, 0x76};
    for (int i = 0; i < 6; i++)
        if (!cross(pts[i][0], pts[i][1], pts[i][2], pts[i][3], at + step[i])) return false;
    static const blow b = {.damage = 0x5dc};
    hit(0, &b);
    return player_hit(0xc, 0x18);
}

/* A boss arm of five segments (their boxes from 0x43444f..0x4344db), each
 * tested as 0x4344fe / 0x43453d do: inside, the hit routine and the
 * player's. */
static bool arm(uint32_t edi, uint32_t at, hit_func hit)
{
    static const rt_func boxes[5] = {f_43444f, f_434472, f_434495, f_4344b8, f_4344db};
    set32(R_EDI, edi);
    for (int i = 0; i < 5; i++) {
        core_call(boxes[i], at + 10 * i + 5);
        if (r16(R_EAX) > (int16_t)rd16(G_BOX_R) || r16(R_EBX) > (int16_t)rd16(G_BOX_B)
            || r16(R_ECX) < (int16_t)rd16(G_BOX_L) || r16(R_EDX) < (int16_t)rd16(G_BOX_T))
            continue;
        static const blow b = {.damage = 0x4b0};
        hit(edi, &b);
        if (player_hit(6, 0xc)) return true;
    }
    return false;
}

static bool bosses(void)
{
    /* the boss of level 2 and its four arms */
    set16(R_EAX, B2_GET(health));
    if (B2_GET(health)) {
        box_halve();
        if (outline6(B2_AT(outline), 0x433065, boss2_hit)) return true;
        box_restore();
        set16(R_EAX, 0);
    }
    for (int i = 0; i < 4; i++) {
        const uint32_t edi = B2_AT(arms[i]);
        set16(R_EAX, rd16(edi));
        if (!rd16(edi)) continue;
        if (arm(edi, 0x433129u + 0x43 * i, boss2_arm_hit)) return true;
        set16(R_EAX, 0);
    }
    /* the boss of level 3, unless it is far away, and its four limbs */
    set16(R_EAX, B3_GET(health));
    if (B3_GET(health)) {
        if (!B3_GET(B3_FAR_AWAY)) {
            box_halve();
            if (outline6(B3_AT(outline), 0x43328e, boss3_hit)) return true;
            box_restore();
            for (int i = 0; i < 4; i++)
                if (arm(B3_AT(limbs[i]), 0x433346u + 0x37 * i, boss3_hit)) return true;
        }
        set16(R_EAX, 0);
    }
    /* the nine parts at 0x4989e4 */
    set16(R_EAX, B4_GET(health));
    if (B4_GET(health)) {
        wr16(G_LOOP_LEFT, 9);
        set32(R_EDI, B4_AT(segments));
        do {
            const uint32_t e = EDI;
            if (!GET(boss4_segment, e, behind)) {
                static const blow b = {.damage = 0x190};
                const uint32_t x = GET(boss4_segment, e, x), y = GET(boss4_segment, e, y), dx = GET(boss4_segment, e, half_w), dy = GET(boss4_segment, e, half_h);
                set_box((uint16_t)(x - dx), (uint16_t)(x + dx), (uint16_t)(y - dy), (uint16_t)(y + dy));
                if (overlaps()) {
                    boss4_hit(e, &b);
                    if (player_hit(0xc, 0x18)) return true;
                }
            }
            set32(R_EDI, EDI + 0x40);
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
        set16(R_EAX, 0);
    }
    /* the boss at 0x49e250, unless 0x49e26a */
    set16(R_EAX, B5_GET(health));
    if (B5_GET(health)) {
        if (!B5_GET(behind)) {
            static const blow b = {.damage = 0x5dc};
            const uint32_t x = B5_GET(x), y = B5_GET(y);
            set_box((uint16_t)(x - 0x60), (uint16_t)(x + 0x60), (uint16_t)(y - 0x50), (uint16_t)(y + 0x50));
            if (overlaps()) {
                boss5_hit(0, &b);
                if (player_hit(0xc, 0x18)) return true;
            }
        }
        set16(R_EAX, 0);
    }
    /* the last boss's dome: the player's hit only */
    if (FB_GET(dome.health)) {
        const uint16_t l = (uint16_t)(FB_GET(dome.gun.x) - rd16(G_SCROLL_X) + 0x31), t = (uint16_t)((int16_t)FB_GET(dome.gun.y) / 30 - 0x6a);
        set_box(l, (uint16_t)(l + 0x5a), t, (uint16_t)(t + 0x46));
        if (overlaps() && player_hit(0xc, 0x18)) return true;
        set16(R_EAX, 0);
    }
    return false;
}

/* ---- the hazards ------------------------------------------------------------------ */

/* The hazards at 0x51fb94: each strikes while it lasts (its first word
 * under its type's +1), once (the word goes to the end). */
static bool hazards1(void)
{
    if (!list_start(HAZARDS_COUNT, HAZARDS)) return false;
    do {
        scan(0x18);
        const uint32_t e = EDI;
        const uint32_t t = rd32(GET(hazard_record, e, kind) + HAZARD_KINDS);
        set32(R_ESI, t);
        set16(R_EAX, GET(hazard_spec, t, loop));
        if (GET(hazard_record, e, picture) >= GET(hazard_spec, t, loop)) continue;
        set32(R_EAX, (uint32_t)((int32_t)(GET(hazard_record, e, y) + 0x4000) >> 15));
        set32(R_ECX, (uint32_t)((int32_t)(GET(hazard_record, e, x) + 0x4000) >> 15));
        set16(R_EAX, (uint32_t)(r16(R_EAX) - GET(hazard_spec, t, box_y)));
        set16(R_ECX, (uint32_t)(r16(R_ECX) - rd16(G_SCROLL_X) - GET(hazard_spec, t, box_x)));
        set16(R_EBX, (uint32_t)(r16(R_EAX) + GET(hazard_spec, t, box_h)));
        set16(R_EDX, (uint32_t)(r16(R_ECX) + GET(hazard_spec, t, box_w)));
        if (!overlaps()) continue;
        set16(R_EAX, GET(hazard_spec, t, loop));
        SET(hazard_record, e, picture, GET(hazard_spec, t, loop));
        set16(R_EDX, GET(hazard_spec, t, damage));
        set16(R_ECX, 2u * GET(hazard_spec, t, damage));
        if (hit_player()) return true;
    } while (list_next());
    return false;
}

/* The hazards at 0x51fd6e: once their timer +0x1a passes their type's
 * start, they strike (and wait their period again): a hit, or (type +0x26
 * = 1) the sphere around the ship (it starts growing unless it waits). */
static bool hazards2(void)
{
    if (!list_start(SHAPES_COUNT, SHAPES)) return false;
    do {
        scan(0x1e);
        const uint32_t e = EDI;
        const uint32_t t = rd32(GET(shape_record, e, kind) + SHAPE_KINDS);
        set32(R_ESI, t);
        set32(R_EAX, GET(shape_spec, t, loop));
        if (GET(shape_record, e, picture) > GET(shape_spec, t, loop)) continue;
        set32(R_EAX, (uint32_t)((int32_t)(GET(shape_record, e, y) + 0x4000) >> 15));
        set32(R_ECX, (uint32_t)((int32_t)(GET(shape_record, e, x) + 0x4000) >> 15));
        set16(R_EAX, (uint32_t)(r16(R_EAX) - GET(shape_spec, t, box_y)));
        set16(R_ECX, (uint32_t)(r16(R_ECX) - GET(shape_spec, t, box_x)));
        set16(R_EBX, (uint32_t)(r16(R_EAX) + GET(shape_spec, t, box_h)));
        set16(R_EDX, (uint32_t)(r16(R_ECX) + GET(shape_spec, t, box_w)));
        if (!overlaps()) continue;
        set32(R_EAX, GET(shape_spec, t, loop) + GET(shape_spec, t, loop_step));
        SET(shape_record, e, picture, GET(shape_spec, t, loop) + GET(shape_spec, t, loop_step));
        SET(shape_record, e, home, 1);
        if (!GET(shape_spec, t, effect)) {
            set16(R_EDX, GET(shape_spec, t, damage));
            set16(R_ECX, 2u * GET(shape_spec, t, damage));
            if (hit_player()) return true;
        } else if (GET(shape_spec, t, effect) == 1) {
            sound(0x4474b3, 0x3b6);
            DIFF_POISON(R_ECX, 4);
            cue_ecx(0x4bbc18u, 0);
            const unsigned p = rd32(G_SHOT_OWNER) ? 1 : 0;
            if (!PL_GET(p, sphere_wait)) {
                PL_SET(p, sphere_size, 0x88);
                PL_SET(p, sphere_end, 4);
                PL_SET(p, sphere_step, 0xfffffffcu);
            }
            PL_SET(p, sphere_wait, 0x15e);
        }
    } while (list_next());
    return false;
}

/* The shapes at 0x520220 (four projected points, Core_ProjectPoints): with
 * the box halved, a ship inside one that is solid (+0x12 at least 0x14). */
static bool shapes(void)
{
    const uint16_t n = rd16(POLYGONS_COUNT);
    set16(R_EAX, n);
    if (!n) return false;
    box_halve();
    wr16(G_LOOP_LEFT, n);
    uint32_t ebp = POLYGONS;
    set32(R_EBP, ebp);
    do {
        do ebp += sizeof(polygon_record); while (!rd32(AT(polygon_record, ebp, live)));
        set32(R_EBP, ebp);
        if ((int16_t)GET(polygon_record, ebp, fall) >= 0x14) {
            const uint32_t esi = rd32(GET(polygon_record, ebp, kind) + POLYGON_KINDS);
            project_points(GET(polygon_spec, esi, outline), 4, ebp);
            set32(R_ESI, 0x4b1b2a);
            if (cross(0, 2, 4, 6, 0x4338be) && cross(4, 6, 8, 0xa, 0x4338d5) && cross(8, 0xa, 0xc, 0xe, 0x4338ec)
                && cross(0xc, 0xe, 0, 2, 0x433902)) {
                set32(R_ESI, esi);
                set16(R_EDX, GET(polygon_spec, esi, damage));
                set16(R_ECX, 2u * GET(polygon_spec, esi, damage));
                if (hit_player()) return true;
            }
            set32(R_ESI, esi);
            set32(R_EBP, ebp);
        }
        wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
    } while (rd16(G_LOOP_LEFT));
    box_restore();
    return false;
}

/* 0x433b65: whether the object's mask (EBP, rows of a dword, `rows` doubled)
 * at (x, y) touches the ship's (0x46ff5c, 0x7c bytes a row of the ship's
 * box): the rows they share (a quarter of the difference, as the original
 * counts them: 0 rows is 65536), the object's shifted by half the columns
 * between them (the count taken mod 32, as SHL / SHR do). Returns the
 * rows left when they touch, so a touch on the first of 0 rows reads as
 * none; the registers as the original leaves them. */
static uint16_t pixel_test(uint16_t y, uint16_t x, uint16_t rows, uint32_t ebp)
{
    uint32_t esi = rd32(0x46ff5cu), eax = EAX, ebx = (EBX & 0xffff0000u) | 0x7c;
    uint16_t dx = rows, cx = x, ax = (uint16_t)(y - rd16(G_BOX_T));
    bool done = false;
    if (ax) {
        ax = (uint16_t)(2 * (ax & 0xfffe));
        eax = (uint32_t)(int32_t)(int16_t)ax;
        if (ax & 0x8000) {
            ebp -= eax;
            dx = (uint16_t)(dx + ax);
            done = !dx;
        } else {
            esi += eax;
            ax = (uint16_t)(ax - 0x7c);
            eax = (eax & 0xffff0000u) | ax;
            if (!(ax & 0x8000)) {
                dx = (uint16_t)(dx - ax);
                done = !dx;
            }
        }
    }
    if (!done) {
        dx >>= 2;
        ebx = 4;
        cx = (uint16_t)((int16_t)(uint16_t)(cx - rd16(G_BOX_L)) >> 1);
        const bool left = cx & 0x8000;
        if (left) cx = (uint16_t)-cx;
        const unsigned n = cx & 31;
        for (;;) {
            const uint32_t m = rd32(esi), a = left ? rd32(ebp) << n : rd32(ebp) >> n;
            eax = (a | m) ^ m;
            if (eax) break;
            ebp += 4;
            esi += 4;
            if (!--dx) break;
        }
    }
    set32(R_EAX, eax);
    set32(R_EBX, ebx);
    set16(R_ECX, cx);
    set16(R_EDX, dx);
    set32(R_ESI, esi);
    set32(R_EBP, ebp);
    return dx;
}

/* Last, against the ship's own pixels (its mask by type and tilt at
 * 0x46ff5c, the box now the whole sprite): the objects at 0x51f498 that
 * strike while they last, by their mask (0x433b65). */
static bool pixel_objects(unsigned p)
{
    const uint16_t x = PL_GET(p, x), y = PL_GET(p, y);
    set16(R_EAX, x);
    wr16(G_BOX_L, x);
    set16(R_EAX, (uint16_t)(x + 0x40));
    wr16(G_BOX_R, (uint16_t)(x + 0x40));
    set16(R_EAX, y);
    wr16(G_BOX_T, y);
    set16(R_EAX, (uint16_t)(y + 0x48));
    wr16(G_BOX_B, (uint16_t)(y + 0x48));
    const uint32_t type = PL_GET(p, ship_type);
    set32(R_EDI, type);
    const uint32_t mask = PL_GET(p, frame) * 0x90 + rd32(type * 4 + 0x470014u) + rd32(G_ARENA_BASE);
    set32(R_EAX, mask);
    wr32(0x46ff5cu, mask);
    if (!list_start(BULLETS_COUNT, BULLETS)) return false;
    do {
        scan(0xc);
        const uint32_t e = EDI;
        uint32_t t = rd32(GET(bullet_record, e, kind) + BULLET_KINDS);
        set32(R_ESI, t);
        set16(R_EAX, GET(bullet_spec, t, loop));
        if (GET(bullet_record, e, picture) >= GET(bullet_spec, t, loop)) continue;
        set16(R_EAX, (uint32_t)(((int16_t)GET(bullet_record, e, y) >> 4) + GET(bullet_spec, t, box_y)));
        set16(R_ECX, (uint32_t)(((int16_t)GET(bullet_record, e, x) >> 4) - rd16(G_SCROLL_X) + GET(bullet_spec, t, box_x)));
        set16(R_EBX, (uint32_t)(r16(R_EAX) + GET(bullet_spec, t, box_h)));
        set16(R_EDX, (uint32_t)(r16(R_ECX) + GET(bullet_spec, t, box_w)));
        if (!overlaps()) continue;
        const uint16_t strength = GET(bullet_spec, t, damage);
        const bool touched = pixel_test((uint16_t)r16(R_EAX), (uint16_t)r16(R_ECX), (uint16_t)(2u * GET(bullet_spec, t, box_h)),
                                        GET(bullet_spec, t, mask) + rd32(G_ARENA_BASE)) != 0;
        set16(R_EDX, strength);
        if (!touched) continue;
        t = rd32(GET(bullet_record, e, kind) + BULLET_KINDS);
        set32(R_ESI, t);
        set16(R_EAX, GET(bullet_spec, t, loop));
        SET(bullet_record, e, picture, GET(bullet_spec, t, loop));
        set16(R_ECX, 2u * strength);
        if (hit_player()) return true;
    } while (list_next());
    return false;
}

/* Player_CheckContact_q (0x4329f9) for player p. */
static void contacts(unsigned p, uint32_t esp)
{
    wr32(G_SCAN_ESP, esp);
    static const enemy_list *const first[] = {&k_class1, &k_class2, &k_class3, &k_class4, &k_class5};
    for (unsigned i = 0; i < 5; i++)
        if (enemies(first[i])) return;
    if (big_enemies()) return;
    static const enemy_list *const second[] = {&k_class6, &k_class7, &k_class8};
    for (unsigned i = 0; i < 3; i++)
        if (enemies(second[i])) return;
    if (bosses()) return;
    if (enemies(&k_class9) || enemies(&k_objects)) return;
    if (hazards1() || hazards2() || shapes()) return;
    pixel_objects(p);
}

/* ---- the pickups and the ship part ------------------------------------------------------ */

/* 0x434b80: the pickups the player's box touches (state 0x10, not yet
 * taken): a sound, what their kind does (pickups.c), and they are taken. BP
 * counts them. */
static void pickups(void)
{
    uint16_t bp = rd16(PICKUPS_COUNT);
    set16(R_EBP, bp);
    if (!bp) return;
    uint32_t e = CAPSULES;
    set32(R_EDI, e);
    do {
        do e += sizeof(capsule_record); while (GET(capsule_record, e, state) != 0x10 || GET(capsule_record, e, contents) == 0x8000);
        set32(R_EDI, e);
        const int16_t top = (int16_t)((int16_t)GET(capsule_record, e, y) / 30 - 0x22);
        set16(R_EDX, (uint32_t)((int16_t)GET(capsule_record, e, y) % 30));
        set16(R_EAX, (uint32_t)top);
        set16(R_EBX, (uint32_t)(top + 0x14));
        set16(R_ECX, (uint32_t)(0xc + GET(capsule_record, e, x) - rd16(G_SCROLL_X)));
        set16(R_EDX, (uint32_t)(r16(R_ECX) + 0x1a));
        if (overlaps()) {
            sound(0x4476a3, 0);
            const uint32_t kind = GET(capsule_record, e, contents);
            wr32(G_HANDLER, rd32(rd32(rd32(G_SHOT_OWNER) + 0x47100cu) + kind * 4));   /* (the original calls it) */
            pickup_take(rd32(G_SHOT_OWNER) ? 1 : 0, kind, (uint16_t)r16(R_ECX), (uint16_t)top);
            set32(R_EDI, e);
            set16(R_EBP, bp);
            SET(capsule_record, e, contents, 0x8000);
            wr16(PICKUPS_COUNT, (uint16_t)(rd16(PICKUPS_COUNT) - 1));
        }
        set16(R_EBP, --bp);
    } while (bp);
}

/* One piece of the collected part flying off, into a slot from
 * Core_FindFreeSlot50; false if there was none. */
static bool part_piece(uint16_t dir, uint16_t x, uint16_t y, uint32_t frames, uint16_t spin)
{
    const uint32_t s = free_slot50();
    if (!s) return false;
    SET(flying_model, s, life, 0x18);
    SET(flying_model, s, age, dir);
    SET(flying_model, s, x, x);
    SET(flying_model, s, y, y);
    SET(flying_model, s, at_x, 0);
    SET(flying_model, s, at_y, 0);
    SET(flying_model, s, pos[0], 0);
    SET(flying_model, s, pos[1], 0);
    SET(flying_model, s, pos[2], 0);
    SET(flying_model, s, speed[0], 0);
    SET(flying_model, s, speed[2], 0);
    SET(flying_model, s, model, 0);
    SET(flying_model, s, dx, 0);
    SET(flying_model, s, dy, 0);
    SET(flying_model, s, layer, 0);
    SET(flying_model, s, spin[0].angle, 0);
    SET(flying_model, s, spin[0].step, 0);
    SET(flying_model, s, spin[1].angle, 0);
    SET(flying_model, s, spin[2].angle, 0);
    SET(flying_model, s, spin[2].step, 0);
    SET(flying_model, s, trail_steps[0], 0);
    SET(flying_model, s, trail_steps[2], 0);
    SET(flying_model, s, vertices, 0x10);
    SET(flying_model, s, faces, 4);
    SET(flying_model, s, last, 0x5c);
    SET(flying_model, s, points, frames);
    SET(flying_model, s, models, 0x4abdf4u);
    SET(flying_model, s, speed[1], 8);
    SET(flying_model, s, spin[1].step, spin);
    SET(flying_model, s, copies, 6);
    SET(flying_model, s, trail_steps[1], 0x1e0);
    SET(flying_model, s, model_step, 4);
    SET(flying_model, s, distance, 0x4200000u);
    wr16(MODELS_COUNT, (uint16_t)(rd16(MODELS_COUNT) + 1));
    return true;
}

/* Part_Collect (0x4346d4): the floating ship part (ship_part_state),
 * touched: two sparks fly off, a sound by ship, and the part is the
 * player's: the ship window opens on its ship's row (moving towards it),
 * its bit is set, a set of three completes its ship, and the window's
 * pictures of the ships whose sets are partly collected are redrawn. */
static void part_collect(unsigned p)
{
    if (!SP_GET(which)) return;
    set16(R_EAX, (uint16_t)(0x5dc + SP_GET(y)));
    const uint16_t q = (uint16_t)((uint16_t)(0x5dc + SP_GET(y)) / 0x1e);
    set16(R_EDX, (uint16_t)((uint16_t)(0x5dc + SP_GET(y)) % 0x1e));
    set16(R_EAX, (uint16_t)(q - 0x20));
    set16(R_EBX, (uint16_t)(q - 0x20 + 2 * SP_GET(h) - 0x16));
    set16(R_ECX, (uint16_t)(0xe + SP_GET(x) - rd16(G_SCROLL_X)));
    set16(R_EDX, (uint16_t)(r16(R_ECX) + 4));
    if (!overlaps()) return;
    const uint16_t px = (uint16_t)((int16_t)(uint16_t)(r16(R_ECX) + r16(R_EDX)) >> 2);
    const uint16_t py = (uint16_t)((uint16_t)(r16(R_EAX) + r16(R_EBX)) * 0xf);
    if (part_piece(0, px, py, 0x4abbac, 0x24)) {
        set16(R_ECX, px);
        set16(R_EAX, py);
        part_piece(0xfffe, px, py, 0x4abc6c, 0xffdc);
    }
    /* 0x43492e: the sound of the part's ship */
    const uint32_t part = SP_GET(which) - 1u;
    set32(R_EAX, part / 9);
    set16(R_EDX, part % 9);
    cue_ecx(rd32((part / 9) * 4 + 0x4bbab3u), 0);
    /* 0x434961 / 0x434a73: the player's window */
    PL_SET(p, window, 2);
    if (!PL_GET(p, turned)) ship_window_open(p);
    SP_SET(collected, part);
    const uint16_t row = (uint16_t)((part / 3 + 1) * 0x50);
    uint16_t dir = 0xfff0;
    PL_SET(p, window_sel, (uint16_t)(PL_GET(p, window_sel) & 0xfff0));
    if (!PL_GET(p, window)) {
        PL_SET(p, window_sel, 0x320);
    } else {
        PL_SET(p, window, 2);
        if (row >= PL_GET(p, window_sel)) dir = 0x10;
    }
    PL_SET(p, window_slot, dir);
    PL_SET(p, window_cur, row);
    SP_SET(which, 0);
    /* its bit; a set of three completes the ship */
    const uint32_t parts = PL_AT(p, parts), done = PL_AT(p, parts_done);
    wr8(parts + (part >> 3), (uint8_t)(rd8(parts + (part >> 3)) | (1u << (part & 7))));
    const unsigned sh = (part / 3) * 3 & 0xff;
    const uint32_t set = 7u << (sh & 31) | (sh & 31 ? 7u >> (32 - (sh & 31)) : 0);
    const uint32_t others = 0xfffffff8u << (sh & 31) | (sh & 31 ? 0xfffffff8u >> (32 - (sh & 31)) : 0);
    if ((rd32(parts) & set) == set) wr32(done, rd32(done) | set);
    uint32_t left = rd32(parts) & others;
    /* the window's pictures: a ship with one or two parts of three is redrawn */
    const uint32_t arena = rd32(G_ARENA_BASE);
    uint32_t esi = arena + 0x2ec0d, edi = arena + (p ? 0x17cf8u : 0xfa58u);
    set32(R_EBP, 4);
    set32(R_EBX, (others & 0xffff0000u) | 9);
    uint32_t have = 0;
    for (int i = 0; i < 9; i++) {
        have = left & 7;
        if (have && have != 7) {
            copy_rows(esi, edi, 0x24);
            wr32(parts, rd32(parts) & 0xfffffff8u);
        }
        const uint32_t v = rd32(parts);
        wr32(parts, v >> 3 | v << 29);
        left >>= 3;
        esi += 0x900;
        edi += 0x50;
    }
    const uint32_t v = rd32(parts);
    wr32(parts, v << 0x1b | v >> 5);
    set32(R_ECX, left);
    set32(R_ESI, esi);
    set32(R_EDI, edi);
    set32(R_EAX, have);
    set32(R_EBX, others & 0xffff0000u);
    set32(R_EDX, set);
}

/* ---- the entries ----------------------------------------------------------------------- */

static void player_contacts(unsigned p)
{
    const entry_regs saved = entry_regs_save();
    const uint32_t esp = ESP;
    wr32(G_SHOT_OWNER, 4 * p);
    wr32(G_SCORE_AT, PL_AT(p, score));
    const uint16_t x = PL_GET(p, x), y = PL_GET(p, y);
    const uint16_t l = (uint16_t)(x + rd16(G_BOX_OFFSETS)), t = (uint16_t)(y + rd16(G_BOX_OFFSETS + 2));
    wr16(G_BOX_L, l);
    wr16(G_BOX_R, (uint16_t)(l + rd16(G_BOX_OFFSETS + 4)));
    wr16(G_BOX_T, t);
    wr16(G_BOX_B, (uint16_t)(t + rd16(G_BOX_OFFSETS + 6)));
    set16(R_EAX, (uint16_t)(t + rd16(G_BOX_OFFSETS + 6)));
    pickups();
    part_collect(p);
    const uint16_t flashing = PL_GET(p, flashing);
    set16(R_EAX, flashing);
    if (flashing) {
        PL_SET(p, flashing, (uint16_t)(flashing - 1));
    } else {
        set16(R_EAX, PL_GET(p, assembly));
        if (!PL_GET(p, assembly)) contacts(p, esp - 4);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

HAND_FN(4328ef) { player_contacts(0); }
HAND_FN(432974) { player_contacts(1); }
