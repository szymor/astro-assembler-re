/*
 * The players' contacts (stage C, docs/plan.md), in plain C. Player1_Contacts
 * (0x4328ef) and Player2_Contacts (0x432974), HAND_STATE in replaced.h, are
 * called by Player_Move: the player's box from its position, then the
 * pickups it touches (0x434b80), the floating ship part (0x4346d4), and,
 * unless it is invulnerable or assembling, its contact with every kind of
 * enemy, boss part and hazard (0x4329f9). The three are shared by both
 * players, which 0x46ff80 tells apart (0 or 4).
 *
 * The enemies' hit routines, the boxes of their records, the segment test
 * (Core_Cross4), the pixel test and the player's own hit (0x433bd3) stay
 * register-level, and several read registers the original only leaves
 * behind (EBP's upper half after a slot search, ECX and EDX after a segment
 * test, the scan pointer EDI after a hit): so the register writes the
 * original makes are made here too. A hit that costs the player its ship
 * returns with CF set and the original unwinds the whole scan (the ESP
 * saved at 0x46ff7c); a box halved for a boss is then left halved.
 *
 * The entries leave the registers as they found them.
 */
#include "core.h"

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
#define P1_FLASHING     0x4700a8u   /* word: frames of invulnerability (the ship flashes) */
#define P1_ASSEMBLY     0x4700f6u

static void set8(unsigned r, uint32_t v) { WR_REG(r, 1, v & 0xff); }
static void set16(unsigned r, uint32_t v) { WR_REG(r, 2, v & 0xffff); }
static void set32(unsigned r, uint32_t v) { WR_REG(r, 4, v); }
static int16_t r16(unsigned r) { return (int16_t)RD_REG(r, 2); }
static uint32_t sxw(uint32_t va) { return (uint32_t)(int32_t)(int16_t)rd16(va); }

/* ---- the player's hit (0x433bd3) ----------------------------------------------------------- */

static void cue_ecx(uint32_t id, uint32_t ecx_value, uint32_t ret)
{
    const uint32_t ecx = ECX;
    set32(R_EBX, id);
    set32(R_ECX, ecx_value);
    core_call(f_4137f4, ret);
    set32(R_ECX, ecx);
}

/* 0x433d4d: the main ship explodes at (x, y): the explosion's frames
 * (0x4accd4.., Core_Spawn 0x41c05a from 0x4ad6dc), a flash, sparks, a
 * shock ring and (three frames in four) smoke, each in its list while
 * there is room; a sound placed by its x. */
static void explode(uint16_t x, uint16_t y)
{
    x = (uint16_t)(x + 0x20);
    y = (uint16_t)(y + 0x24);
    set16(R_EBX, x);
    set16(R_EAX, y);
    wr16(0x4accdc, x);
    wr16(0x4accde, y);
    const uint16_t ex = (uint16_t)((int16_t)x >> 1), ey = (uint16_t)(y * 0x1e);
    set16(R_EBX, ex);
    set16(R_EAX, ey);
    wr16(0x4accd4, ex);
    wr16(0x4accd6, ey);
    static const uint32_t frames[14] = {0x4ae7bc, 0x4ae84c, 0x4ae8d0, 0x4ae950, 0x4ae9c4, 0x4aea50, 0x4aeadc,
                                        0x4aeb54, 0x4aebd0, 0x4aec90, 0x4aed18, 0x4aedbc, 0x4afd64, 0x4afd50};
    for (uint32_t i = 0; i < 14; i++) {
        const uint32_t at = 0x4accec + 0xc * i;
        wr32(at, frames[i]);
        wr16(at + 4, i < 12 ? 0x40 : 0x78);
        wr16(at + 6, i < 12 ? 0x36 : 0x64);
        wr32(at + 8, 0);
    }
    wr32(0x4acce0, 0x42);
    wr32(0x4acce4, 0x37);
    wr8(0x4acce8, 1);
    wr8(0x4acce9, 1);
    wr8(0x4accea, 1);
    wr8(0x4acceb, 0);
    set32(R_ESI, 0x4ad6dc);
    core_call(f_41c05a, 0x433fc4u);
    const uint32_t arena = rd32(G_ARENA_BASE);
    do {
        core_call(f_41cdb2, 0x433fc9u);                  /* the flash */
        if (flag(R_CF)) break;
        uint32_t s = EBP;
        wr16(s, 0x58);
        set16(R_EBX, rd16(0x4accd4));
        set16(R_EAX, rd16(0x4accd6));
        wr16(s + 2, rd16(0x4accd4));
        wr16(s + 4, rd16(0x4accd6));
        set32(R_EAX, 0x229d24 + arena);
        wr32(s + 6, 0x229d24 + arena);
        wr16(s + 0xa, 0x64);
        wr16(s + 0xc, 0);
        wr16(s + 0xe, 0);
        wr16(0x4acb64, (uint16_t)(rd16(0x4acb64) + 1));
        core_call(f_41cd6f, 0x434016u);
        core_call(f_41cb30, 0x43401bu);                  /* sparks */
        if (flag(R_CF)) break;
        s = EBP;
        wr16(s, 0x58);
        wr16(s + 0xa, 0x32);
        set16(R_EBX, rd16(0x4accd4));
        set16(R_EAX, rd16(0x4accd6));
        wr16(s + 2, rd16(0x4accd4));
        wr16(s + 4, rd16(0x4accd6));
        set32(R_EAX, 0x207724 + arena);
        wr32(s + 6, 0x207724 + arena);
        wr8(s + 0xc, 0);
        wr8(s + 0xd, 0);
        wr8(s + 0xe, 1);
        wr8(s + 0xf, 1);
        wr16(0x4acab0, (uint16_t)(rd16(0x4acab0) + 1));
        set16(R_EDX, 0xc0);
        core_call(f_41cae3, 0x434070u);
        core_call(f_41c9b2, 0x434075u);                  /* the shock ring */
        if (flag(R_CF)) break;
        s = EBP;
        wr16(s, 0x1e);
        wr16(s + 0x2a, 0);
        set16(R_EBX, rd16(0x4accd4));
        set16(R_EAX, rd16(0x4accd6));
        wr16(s + 2, rd16(0x4accd4));
        wr16(s + 4, rd16(0x4accd6));
        wr32(s + 6, 0x4000);
        wr32(s + 0xa, 0x4000);
        wr32(s + 0xe, 0x3ac);
        wr32(s + 0x12, 0x7800);
        wr32(s + 0x16, 0x2ee);
        wr32(s + 0x1a, 0x355);
        wr16(s + 0x1e, 0);
        wr16(s + 0x20, 2);
        wr16(s + 0x22, 8);
        wr32(s + 0x24, 0x4ab8e8);
        wr16(s + 0x28, 0);
        wr16(0x4ab678, (uint16_t)(rd16(0x4ab678) + 1));
        if (!(rd32(G_GAME_TIME) & 3)) break;
        core_call(f_41c033, 0x4340fdu);                  /* smoke */
        if (flag(R_CF)) break;
        s = EBP;
        wr32(s, 0x4b0400);
        wr16(s + 4, 0);
        const uint16_t bx = (uint16_t)(rd16(0x4accd4) - 0x86), ax = (uint16_t)(rd16(0x4accd6) - 0x744);
        set16(R_EBX, bx);
        set16(R_EAX, ax);
        wr16(s + 6, bx);
        wr16(s + 8, ax);
        wr16(s + 0xa, 0x10d);
        wr16(s + 0x12, 0x3e);
        wr8(s + 0xc, 0);
        wr8(s + 0xd, 1);
        wr8(s + 0xe, 1);
        wr8(s + 0xf, 1);
        wr8(s + 0x10, 0);
        wr8(s + 0x11, 0x10);
        wr16(0x4accce, (uint16_t)(rd16(0x4accce) + 1));
    } while (0);
    cue_ecx(0x4bbe60, 8, 0x434165u);
    set32(R_EAX, rd16(0x4accdc));
    core_call(f_4475c1, 0x434172u);
}

/* 0x433bd3: the player is hit by DL (CX for the spark). A special ship
 * loses DL energy (twice for ship 4), flashes and throws a spark: CF clear.
 * The main ship loses a speed step, a weapon power and a second weapon level
 * (each unless kept by the script), its second weapon slows, it explodes and
 * is invulnerable for 0x8c frames, its fire and swapped controls let go:
 * CF set, which ends the contact scan. */
static bool hit_player(void)
{
    const unsigned p = rd32(G_SHOT_OWNER) ? 1 : 0;
    const uint32_t f = PLAYER_STRIDE * p;
    const uint8_t type = rd8(0x4700f2u + f);
    if (type) {
        uint8_t dl = (uint8_t)RD_REG(R_EDX, 1);
        if (type == 4) {
            dl = (uint8_t)(dl + dl);
            set8(R_EDX, dl);
        }
        wr16(0x4700a8u + f, 0x10);
        const uint8_t energy = (uint8_t)(rd8(0x47004eu + f) - dl);
        wr8(0x47004eu + f, (energy & 0x80) ? 0 : energy);
        core_call(f_41cb30, p ? 0x4341a8u : 0x433c15u);
        if (!flag(R_CF)) {
            const uint32_t s = EBP;
            wr16(s + 0xa, (uint16_t)r16(R_ECX));
            const uint16_t sx = (uint16_t)(((int16_t)rd16(0x470164u + f) >> 1) + 0xe);
            const uint16_t sy = (uint16_t)(rd16(0x470166u + f) * 0x1e + 0x4b0);
            set16(R_EAX, sy);
            wr16(s + 2, sx);
            wr16(s + 4, sy);
            wr16(s, 0x2c);
            set32(R_EAX, 0x207724 + rd32(G_ARENA_BASE));
            wr32(s + 6, 0x207724 + rd32(G_ARENA_BASE));
            wr8(s + 0xc, 0);
            wr8(s + 0xd, 0);
            wr8(s + 0xe, 2);
            wr8(s + 0xf, 0);
            wr16(0x4acab0, (uint16_t)(rd16(0x4acab0) + 1));
            set16(R_EDX, 0x8080);
            core_call(f_41cae3, p ? 0x434205u : 0x433c72u);
        }
        cue_ecx(0x4bbe29, 0, p ? 0x434215u : 0x433c82u);
        set32(R_ECX, 0x3b6);
        core_call(f_4474b3, p ? 0x434220u : 0x433c8du);
        set_flag(R_CF, false);
        return false;
    }
    if (!rd16(0x47009eu + f) && rd16(0x47019eu + f) > 2) {
        wr16(0x47019eu + f, (uint16_t)(rd16(0x47019eu + f) - 1));
        wr16(0x4701a0u + f, (uint16_t)(rd16(0x4701a0u + f) - 1));
    }
    if (!rd16(0x4700a0u + f) && rd8(0x47005au + f) > 1) wr8(0x47005au + f, (uint8_t)(rd8(0x47005au + f) - 1));
    wr8(0x47005bu + f, 0);
    if (!rd16(0x4700a2u + f) && rd32(0x47005cu + f)) wr32(0x47005cu + f, rd32(0x47005cu + f) - 1);
    if (rd8(0x470060u + f) != 0x4b) wr8(0x470060u + f, (uint8_t)(rd8(0x470060u + f) + 0x19));
    wr16(0x47009eu + f, 0);
    wr16(0x4700a0u + f, 0);
    wr16(0x4700a2u + f, 0);
    explode(rd16(0x470164u + f), rd16(0x470166u + f));
    wr16(0x4700a4u + f, 0x8c);
    wr16(0x55c990u + 0x18 * p, 0);
    wr16(0x4700c4u + f, 0);
    wr16(0x4700c6u + f, 0);
    set_flag(R_CF, true);
    return true;
}

/* CX..DX, AX..BX (left, right, top, bottom) against the player's box. */
static bool overlaps(void)
{
    return !(r16(R_ECX) > (int16_t)rd16(G_BOX_R) || r16(R_EDX) < (int16_t)rd16(G_BOX_L)
             || r16(R_EAX) > (int16_t)rd16(G_BOX_B) || r16(R_EBX) < (int16_t)rd16(G_BOX_T));
}

/* The player's hit (0x433bd3) by DL and CX; true when it unwinds the scan. */
static bool player_hit(uint8_t dl, uint16_t cx, uint32_t at)
{
    (void)at;                                      /* its CALL: 0x433bd3 is plain C here */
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
    rt_func box, hit;
    uint32_t box_at, hit_at, hit_bd3;         /* the CALLs' addresses */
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
        core_call(k->hit, k->hit_at + 5);
        if (player_hit(k->dl, k->cx, k->hit_bd3)) return true;
    } while (list_next());
    return false;
}

static const enemy_list k_class1 = {0x4711e8, 0x527530, 0x38, 0, f_4342e0, f_438c3b, 0x432a1e, 0x432a47, 0x432a52, 6, 0xc};
static const enemy_list k_class2 = {0x47125a, 0x527816, 0x9a, 6, f_43430a, f_43903c, 0x432a92, 0x432abb, 0x432ac6, 8, 0x10};
static const enemy_list k_class3 = {0x479608, 0x527d88, 0x98, 6, f_434338, f_439439, 0x432b06, 0x432b2f, 0x432b3a, 6, 0xc};
static const enemy_list k_class4 = {0x494010, 0x5289be, 0x42, 0, f_43435e, f_439bd1, 0x432b70, 0x432b99, 0x432ba4, 6, 0xc};
static const enemy_list k_class5 = {0x494560, 0x528fb2, 0x3e, 0x14, f_43438b, f_43a01e, 0x432be1, 0x432c0a, 0x432c15, 6, 0xc};
static const enemy_list k_class6 = {0x49512c, 0x529542, 0xbe, 0, f_4343d4, f_43ba92, 0x432eea, 0x432f13, 0x432f1e, 0xc, 0x18};
static const enemy_list k_class7 = {0x495bb8, 0x529fa0, 0x74, 0, f_4343f9, f_43c0cf, 0x432f54, 0x432f7d, 0x432f88, 0xc, 0x18};
static const enemy_list k_class8 = {0x495588, 0x529842, 0xb6, 0, f_434429, f_43c568, 0x432fc1, 0x432fea, 0x432ff5, 0xc, 0x18};
static const enemy_list k_class9 = {0x495db4, 0x52a27e, 0x4e, 0, f_43457c, f_43fa69, 0x433551, 0x43357a, 0x433585, 6, 0xc};
static const enemy_list k_objects = {0x496090, 0x52a70e, 0x52, 0, f_4345a6, f_43fe0a, 0x4335bb, 0x4335e4, 0x4335ef, 6, 0xc};

/* One part of a big enemy (its box from 0x4343b1 by EAX, grown by dx, dy;
 * 0x46ff74 and 0x46ff4a for its hit routine 0x43aa70). */
static bool big_part(uint32_t eax, uint16_t dx, uint16_t dy, uint8_t dl, uint16_t cx, uint32_t at)
{
    set32(R_EAX, eax);
    core_call(f_4343b1, at + 5);
    wr16(0x46ff42u, (uint16_t)r16(R_ECX));
    wr16(0x46ff44u, (uint16_t)r16(R_EAX));
    set16(R_EAX, (uint32_t)(r16(R_EAX) - dy));
    set16(R_ECX, (uint32_t)(r16(R_ECX) - dx));
    set16(R_EBX, (uint32_t)(r16(R_EBX) + dy));
    set16(R_EDX, (uint32_t)(r16(R_EDX) + dx));
    if (!overlaps()) return false;
    set16(R_EAX, 0x190);
    core_call(f_43aa70, at + 0x4a + 5);
    return player_hit(dl, cx, at + 0x55);
}

/* The big enemies (0x52b2bc): four parts and six more. */
static bool big_enemies(void)
{
    static const struct { uint32_t eax, f74; uint16_t f4a, dx, dy; uint8_t dl; uint16_t cx; uint32_t at; } parts[4] = {
        {0x12, 0x98, 4, 0xc, 0xa, 6, 0xc, 0x432c6a}, {0x10, 0xa2, 5, 6, 5, 8, 0x10, 0x432ce2},
        {0xe, 0x8e, 3, 0xa, 8, 6, 0xc, 0x432d5a}, {0, 0x48, 3, 5, 4, 6, 0xc, 0x432dd2},
    };
    if (!list_start(0x497908, 0x52b2bc)) return false;
    do {
        scan(0x5a4);
        for (int i = 0; i < 4; i++) {
            wr32(0x46ff74u, parts[i].f74);
            wr16(0x46ff4au, parts[i].f4a);
            if (big_part(parts[i].eax, parts[i].dx, parts[i].dy, parts[i].dl, parts[i].cx, parts[i].at)) return true;
        }
        wr32(0x46ff74u, 0x84);
        wr16(0x46ff4au, 2);
        uint32_t eax = 0xc;
        do {
            if (big_part(eax, 4, 4, 4, 8, 0x432e4b)) return true;
            wr32(0x46ff74u, rd32(0x46ff74u) - 0xa);
            eax -= 2;
            set32(R_EAX, eax);
        } while (eax);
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
 * `at`, the last one 0x16): inside, its hit routine (AX `ax`) and the
 * player's. */
static bool outline6(uint32_t points, uint32_t at, rt_func hit, uint16_t ax)
{
    set32(R_ESI, points);
    static const int8_t pts[6][4] = {{0, 2, 4, 6}, {4, 6, 8, 0xa}, {8, 0xa, 0xc, 0xe},
                                      {0xc, 0xe, 0x10, 0x12}, {0x10, 0x12, 0x14, 0x16}, {0x14, 0x16, 0, 2}};
    static const uint8_t step[6] = {0, 0x1b, 0x32, 0x49, 0x60, 0x76};
    for (int i = 0; i < 6; i++)
        if (!cross(pts[i][0], pts[i][1], pts[i][2], pts[i][3], at + step[i])) return false;
    set16(R_EAX, ax);
    core_call(hit, at + 0x81 + 5);
    return player_hit(0xc, 0x18, at + 0x8c);
}

/* A boss arm of five segments (their boxes from 0x43444f..0x4344db), each
 * tested as 0x4344fe / 0x43453d do: inside, the arm's hit routine (AX
 * 0x4b0) and the player's. */
static bool arm(uint32_t edi, uint32_t at, rt_func hit, uint32_t hit_ret, uint32_t bd3_ret)
{
    static const rt_func boxes[5] = {f_43444f, f_434472, f_434495, f_4344b8, f_4344db};
    set32(R_EDI, edi);
    for (int i = 0; i < 5; i++) {
        core_call(boxes[i], at + 10 * i + 5);
        if (r16(R_EAX) > (int16_t)rd16(G_BOX_R) || r16(R_EBX) > (int16_t)rd16(G_BOX_B)
            || r16(R_ECX) < (int16_t)rd16(G_BOX_L) || r16(R_EDX) < (int16_t)rd16(G_BOX_T))
            continue;
        set16(R_EAX, 0x4b0);
        core_call(hit, hit_ret);
        set8(R_EDX, 6);
        set16(R_ECX, 0xc);
        if (hit_player()) return true;
    }
    return false;
}

static bool bosses(void)
{
    /* the boss at 0x497ae0 and its four arms */
    set16(R_EAX, rd16(0x497ae0));
    if (rd16(0x497ae0)) {
        box_halve();
        if (outline6(0x497c1c, 0x433065, f_43ca17, 0x5dc)) return true;
        box_restore();
        set16(R_EAX, 0);
    }
    for (int i = 0; i < 4; i++) {
        const uint32_t edi = 0x497d58u + 0xb0 * i;
        set16(R_EAX, rd16(edi));
        if (!rd16(edi)) continue;
        if (arm(edi, 0x433129u + 0x43 * i, f_43d0dd, 0x43452bu, 0x434536u)) return true;
        set16(R_EAX, 0);
    }
    /* the boss at 0x4983a0, unless 0x49880a, and its four arms */
    set16(R_EAX, rd16(0x4983a0));
    if (rd16(0x4983a0)) {
        if (!rd16(0x49880a)) {
            box_halve();
            if (outline6(0x49847c, 0x43328e, f_43d536, 0x5dc)) return true;
            box_restore();
            for (int i = 0; i < 4; i++)
                if (arm(0x49862cu + 0x78 * i, 0x433346u + 0x37 * i, f_43d536, 0x43456au, 0x434575u)) return true;
        }
        set16(R_EAX, 0);
    }
    /* the nine parts at 0x4989e4 */
    set16(R_EAX, rd16(0x498904));
    if (rd16(0x498904)) {
        wr16(G_LOOP_LEFT, 9);
        set32(R_EDI, 0x4989e4);
        do {
            if (!rd16(EDI + 0x10)) {
                core_call(f_4345d4, 0x433443u);
                if (overlaps()) {
                    set16(R_EAX, 0x190);
                    core_call(f_43da54, 0x433470u);
                    if (player_hit(0xc, 0x18, 0x433476)) return true;
                }
            }
            set32(R_EDI, EDI + 0x40);
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
        set16(R_EAX, 0);
    }
    /* the boss at 0x49e250, unless 0x49e26a */
    set16(R_EAX, rd16(0x49e250));
    if (rd16(0x49e250)) {
        if (!rd16(0x49e26a)) {
            core_call(f_4345eb, 0x4334abu);
            if (overlaps()) {
                set16(R_EAX, 0x5dc);
                core_call(f_43e0fd, 0x4334d8u);
                if (player_hit(0xc, 0x18, 0x4334de)) return true;
            }
        }
        set16(R_EAX, 0);
    }
    /* the boss at 0x4a9774: the player's hit only */
    if (rd32(0x4a9774)) {
        core_call(f_434671, 0x4334fau);
        if (overlaps() && player_hit(0xc, 0x18, 0x433524)) return true;
        set16(R_EAX, 0);
    }
    return false;
}

/* ---- the hazards ------------------------------------------------------------------ */

/* The hazards at 0x51fb94: each strikes while it lasts (its first word
 * under its type's +1), once (the word goes to the end). */
static bool hazards1(void)
{
    if (!list_start(0x4b135a, 0x51fb94)) return false;
    do {
        scan(0x18);
        const uint32_t e = EDI;
        const uint32_t t = rd32(rd16(e + 0x16) + 0x4b1634u);
        set32(R_ESI, t);
        set16(R_EAX, rd16(t + 1));
        if (rd16(e) >= rd16(t + 1)) continue;
        set32(R_EAX, (uint32_t)((int32_t)(rd32(e + 6) + 0x4000) >> 15));
        set32(R_ECX, (uint32_t)((int32_t)(rd32(e + 2) + 0x4000) >> 15));
        set16(R_EAX, (uint32_t)(r16(R_EAX) - rd16(t + 0x1a)));
        set16(R_ECX, (uint32_t)(r16(R_ECX) - rd16(G_SCROLL_X) - rd16(t + 0x18)));
        set16(R_EBX, (uint32_t)(r16(R_EAX) + rd16(t + 0x1e)));
        set16(R_EDX, (uint32_t)(r16(R_ECX) + rd16(t + 0x1c)));
        if (!overlaps()) continue;
        set16(R_EAX, rd16(t + 1));
        wr16(e, rd16(t + 1));
        set16(R_EDX, rd8(t + 0xd));
        set16(R_ECX, 2u * rd8(t + 0xd));
        if (hit_player()) return true;
    } while (list_next());
    return false;
}

/* The hazards at 0x51fd6e: once their timer +0x1a passes their type's
 * start, they strike (and wait their period again): a hit, or (type +0x26
 * = 1) the sphere around the ship (it starts growing unless it waits). */
static bool hazards2(void)
{
    if (!list_start(0x4b16b6, 0x51fd6e)) return false;
    do {
        scan(0x1e);
        const uint32_t e = EDI;
        const uint32_t t = rd32(rd16(e + 0x16) + 0x4b16b8u);
        set32(R_ESI, t);
        set32(R_EAX, rd32(t + 0x18));
        if (rd32(e + 0x1a) > rd32(t + 0x18)) continue;
        set32(R_EAX, (uint32_t)((int32_t)(rd32(e + 6) + 0x4000) >> 15));
        set32(R_ECX, (uint32_t)((int32_t)(rd32(e + 2) + 0x4000) >> 15));
        set16(R_EAX, (uint32_t)(r16(R_EAX) - rd16(t + 0x12)));
        set16(R_ECX, (uint32_t)(r16(R_ECX) - rd16(t + 0x10)));
        set16(R_EBX, (uint32_t)(r16(R_EAX) + rd16(t + 0x16)));
        set16(R_EDX, (uint32_t)(r16(R_ECX) + rd16(t + 0x14)));
        if (!overlaps()) continue;
        set32(R_EAX, rd32(t + 0x18) + rd32(t + 0x1c));
        wr32(e + 0x1a, rd32(t + 0x18) + rd32(t + 0x1c));
        wr16(e, 1);
        if (!rd16(t + 0x26)) {
            set16(R_EDX, rd16(t + 0xa));
            set16(R_ECX, 2u * rd16(t + 0xa));
            if (hit_player()) return true;
        } else if (rd16(t + 0x26) == 1) {
            set32(R_ECX, 0x3b6);
            core_call(f_4474b3, 0x43379fu);
            const uint32_t ecx = ECX;
            set32(R_EBX, 0x4bbc18u);
            set32(R_ECX, 0);
            core_call(f_4137f4, 0x4337afu);
            set32(R_ECX, ecx);
            const unsigned p = rd32(G_SHOT_OWNER) ? 1 : 0;
            if (!rd32(player_field(p, 0x4700ccu))) {
                wr32(player_field(p, 0x4700d0u), 0x88);
                wr32(player_field(p, 0x4700d8u), 4);
                wr32(player_field(p, 0x4700d4u), 0xfffffffcu);
            }
            wr32(player_field(p, 0x4700ccu), 0x15e);
        }
    } while (list_next());
    return false;
}

/* The shapes at 0x520220 (four projected points, Core_ProjectPoints): with
 * the box halved, a ship inside one that is solid (+0x12 at least 0x14). */
static bool shapes(void)
{
    const uint16_t n = rd16(0x4b1b28);
    set16(R_EAX, n);
    if (!n) return false;
    box_halve();
    wr16(G_LOOP_LEFT, n);
    uint32_t ebp = 0x520220;
    set32(R_EBP, ebp);
    do {
        do ebp += 0x1c; while (!rd32(ebp));
        set32(R_EBP, ebp);
        if ((int16_t)rd16(ebp + 0x12) >= 0x14) {
            const uint32_t t = rd32(rd16(ebp + 0x18) + 0x4b1b7cu);
            set32(R_ESI, t);
            set32(R_EDI, rd32(t + 8));
            set32(R_ECX, 4);
            core_call(f_41be2a, 0x4338a8u);
            const uint32_t esi = ESI;
            set32(R_ESI, 0x4b1b2a);
            if (cross(0, 2, 4, 6, 0x4338be) && cross(4, 6, 8, 0xa, 0x4338d5) && cross(8, 0xa, 0xc, 0xe, 0x4338ec)
                && cross(0xc, 0xe, 0, 2, 0x433902)) {
                set32(R_ESI, esi);
                set16(R_EDX, rd16(esi + 2));
                set16(R_ECX, 2u * rd16(esi + 2));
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

/* Last, against the ship's own pixels (its mask by type and tilt at
 * 0x46ff5c, the box now the whole sprite): the objects at 0x51f498 that
 * strike while they last, by their mask (0x433b65). */
static bool pixel_objects(unsigned p)
{
    const uint16_t x = rd16(player_field(p, P1_X)), y = rd16(player_field(p, P1_Y));
    set16(R_EAX, x);
    wr16(G_BOX_L, x);
    set16(R_EAX, (uint16_t)(x + 0x40));
    wr16(G_BOX_R, (uint16_t)(x + 0x40));
    set16(R_EAX, y);
    wr16(G_BOX_T, y);
    set16(R_EAX, (uint16_t)(y + 0x48));
    wr16(G_BOX_B, (uint16_t)(y + 0x48));
    const uint32_t type = rd8(player_field(p, P1_SHIP_TYPE));
    set32(R_EDI, type);
    const uint32_t mask = rd32(player_field(p, 0x47018cu)) * 0x90 + rd32(type * 4 + 0x470014u) + rd32(G_ARENA_BASE);
    set32(R_EAX, mask);
    wr32(0x46ff5cu, mask);
    if (!list_start(0x4b1048, 0x51f498)) return false;
    do {
        scan(0xc);
        const uint32_t e = EDI;
        uint32_t t = rd32(rd16(e + 0xa) + 0x4b1050u);
        set32(R_ESI, t);
        set16(R_EAX, rd16(t + 1));
        if (rd16(e) >= rd16(t + 1)) continue;
        set16(R_EAX, (uint32_t)(((int16_t)rd16(e + 2) >> 4) + rd16(t + 0x18)));
        set16(R_ECX, (uint32_t)(((int16_t)rd16(e + 4) >> 4) - rd16(G_SCROLL_X) + rd16(t + 0x16)));
        set16(R_EBX, (uint32_t)(r16(R_EAX) + rd16(t + 0x1c)));
        set16(R_EDX, (uint32_t)(r16(R_ECX) + rd16(t + 0x1a)));
        if (!overlaps()) continue;
        set32(R_EBP, rd32(t + 0xd) + rd32(G_ARENA_BASE));
        const uint16_t strength = rd8(t + 0x11);
        set16(R_EDX, 2u * rd16(t + 0x1c));
        set16(R_EBX, 0x7c);
        core_call(f_433b65, 0x433a91u);
        const bool touched = r16(R_EDX) != 0;
        set16(R_EDX, strength);
        if (!touched) continue;
        t = rd32(rd16(e + 0xa) + 0x4b1050u);
        set32(R_ESI, t);
        set16(R_EAX, rd16(t + 1));
        wr16(e, rd16(t + 1));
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
 * taken): a sound, their handler for the player (0x47100c + 0x46ff80, by
 * the pickup's kind), and they are taken. BP counts them. */
static void pickups(void)
{
    uint16_t bp = rd16(0x47100a);
    set16(R_EBP, bp);
    if (!bp) return;
    uint32_t e = 0x51f3b8;
    set32(R_EDI, e);
    do {
        do e += 8; while (rd16(e) != 0x10 || rd16(e + 6) == 0x8000);
        set32(R_EDI, e);
        const int16_t top = (int16_t)((int16_t)rd16(e + 4) / 30 - 0x22);
        set16(R_EDX, (uint32_t)((int16_t)rd16(e + 4) % 30));
        set16(R_EAX, (uint32_t)top);
        set16(R_EBX, (uint32_t)(top + 0x14));
        set16(R_ECX, (uint32_t)(0xc + rd16(e + 2) - rd16(G_SCROLL_X)));
        set16(R_EDX, (uint32_t)(r16(R_ECX) + 0x1a));
        if (overlaps()) {
            core_call(f_4476a3, 0x434bfau);
            const uint32_t kind = rd16(e + 6);
            const uint32_t handler = rd32(rd32(rd32(G_SHOT_OWNER) + 0x47100cu) + kind * 4);
            set32(R_EDX, handler);
            set32(R_ESI, G_HANDLER);
            wr32(G_HANDLER, handler);
            core_callind(handler, 0x434c19u);
            set32(R_EDI, e);
            set16(R_EBP, bp);
            wr16(e + 6, 0x8000);
            wr16(0x47100a, (uint16_t)(rd16(0x47100a) - 1));
        }
        set16(R_EBP, --bp);
    } while (bp);
}

/* One piece of the collected part flying off, into a slot from
 * Core_FindFreeSlot50 (in EBP); false if there was none. */
static bool part_piece(uint32_t at, uint16_t dir, uint16_t x, uint16_t y, uint32_t frames, uint16_t spin)
{
    core_call(f_41c49a, at + 5);
    if (flag(R_CF)) return false;
    const uint32_t s = EBP;
    static const uint8_t zero32[] = {0xa, 0xe, 0x26, 0x2a, 0x2e, 0x32, 0x3a, 0x52};
    static const uint8_t zero16[] = {0x12, 0x14, 0x16, 0x3e, 0x40, 0x42, 0x46, 0x48, 0x4c, 0x50};
    wr32(s, 0x18);
    wr16(s + 4, dir);
    wr16(s + 6, x);
    wr16(s + 8, y);
    for (unsigned i = 0; i < sizeof zero32; i++) wr32(s + zero32[i], 0);
    for (unsigned i = 0; i < sizeof zero16; i++) wr16(s + zero16[i], 0);
    wr16(s + 0x18, 0x10);
    wr16(s + 0x1a, 4);
    wr16(s + 0x1c, 0x5c);
    wr32(s + 0x1e, frames);
    wr32(s + 0x22, 0x4abdf4u);
    wr32(s + 0x36, 8);
    wr16(s + 0x44, spin);
    wr16(s + 0x4a, 6);
    wr16(s + 0x4e, 0x1e0);
    wr32(s + 0x56, 4);
    wr32(s + 0x5a, 0x4200000u);
    wr16(0x4abba8, (uint16_t)(rd16(0x4abba8) + 1));
    return true;
}

/* Part_Collect (0x4346d4): the floating ship part (0x4b0620: part + 1),
 * touched: two sparks fly off, a sound by ship, and the part is the
 * player's: the ship window opens on its ship's row (moving towards it),
 * its bit is set, a set of three completes its ship, and the window's
 * pictures of the ships whose sets are partly collected are redrawn. */
static void part_collect(unsigned p)
{
    if (!rd8(0x4b0620)) return;
    set16(R_EAX, (uint16_t)(0x5dc + rd16(0x4b062a)));
    const uint16_t q = (uint16_t)((uint16_t)(0x5dc + rd16(0x4b062a)) / 0x1e);
    set16(R_EDX, (uint16_t)((uint16_t)(0x5dc + rd16(0x4b062a)) % 0x1e));
    set16(R_EAX, (uint16_t)(q - 0x20));
    set16(R_EBX, (uint16_t)(q - 0x20 + 2 * rd16(0x4b0630) - 0x16));
    set16(R_ECX, (uint16_t)(0xe + rd16(0x4b0628) - rd16(G_SCROLL_X)));
    set16(R_EDX, (uint16_t)(r16(R_ECX) + 4));
    if (!overlaps()) return;
    const uint16_t px = (uint16_t)((int16_t)(uint16_t)(r16(R_ECX) + r16(R_EDX)) >> 2);
    const uint16_t py = (uint16_t)((uint16_t)(r16(R_EAX) + r16(R_EBX)) * 0xf);
    if (part_piece(0x43475c, 0, px, py, 0x4abbac, 0x24)) {
        set16(R_ECX, px);
        set16(R_EAX, py);
        part_piece(0x43484c, 0xfffe, px, py, 0x4abc6c, 0xffdc);
    }
    /* 0x43492e: the sound of the part's ship */
    const uint32_t part = rd8(0x4b0620) - 1u;
    set32(R_EAX, part / 9);
    set16(R_EDX, part % 9);
    const uint32_t ecx = ECX;
    set32(R_EBX, rd32((part / 9) * 4 + 0x4bbab3u));
    set32(R_ECX, 0);
    core_call(f_4137f4, 0x434951u);
    set32(R_ECX, ecx);
    /* 0x434961 / 0x434a73: the player's window */
    const uint32_t f = PLAYER_STRIDE * p;
    wr8(0x470089u + f, 2);
    if (!rd8(0x470088u + f)) core_call(p ? f_416d6b : f_416d3b, p ? 0x434a88u : 0x434976u);
    wr32(0x4b0624, part);
    const uint16_t row = (uint16_t)((part / 3 + 1) * 0x50);
    uint16_t dir = 0xfff0;
    wr16(0x470094u + f, (uint16_t)(rd16(0x470094u + f) & 0xfff0));
    if (!rd8(0x470089u + f)) {
        wr16(0x470094u + f, 0x320);
    } else {
        wr8(0x470089u + f, 2);
        if (row >= rd16(0x470094u + f)) dir = 0x10;
    }
    wr16(0x470098u + f, dir);
    wr16(0x470096u + f, row);
    wr8(0x4b0620, 0);
    /* its bit; a set of three completes the ship */
    const uint32_t parts = 0x47008cu + f, done = 0x470090u + f;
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
            set32(R_ECX, 0x24);
            set32(R_ESI, esi);
            set32(R_EDI, edi);
            core_call(f_409818, p ? 0x434b57u : 0x434a4au);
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
    wr32(G_SCORE_AT, player_field(p, P1_SCORE));
    const uint16_t x = rd16(player_field(p, P1_X)), y = rd16(player_field(p, P1_Y));
    const uint16_t l = (uint16_t)(x + rd16(G_BOX_OFFSETS)), t = (uint16_t)(y + rd16(G_BOX_OFFSETS + 2));
    wr16(G_BOX_L, l);
    wr16(G_BOX_R, (uint16_t)(l + rd16(G_BOX_OFFSETS + 4)));
    wr16(G_BOX_T, t);
    wr16(G_BOX_B, (uint16_t)(t + rd16(G_BOX_OFFSETS + 6)));
    set16(R_EAX, (uint16_t)(t + rd16(G_BOX_OFFSETS + 6)));
    pickups();
    part_collect(p);
    const uint16_t flashing = rd16(player_field(p, P1_FLASHING));
    set16(R_EAX, flashing);
    if (flashing) {
        wr16(player_field(p, P1_FLASHING), (uint16_t)(flashing - 1));
    } else {
        set16(R_EAX, rd16(player_field(p, P1_ASSEMBLY)));
        if (!rd16(player_field(p, P1_ASSEMBLY))) contacts(p, esp - 4);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

HAND_FN(4328ef) { player_contacts(0); }
HAND_FN(432974) { player_contacts(1); }
