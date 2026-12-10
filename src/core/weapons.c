/*
 * The players' weapons (stage C, docs/plan.md), in plain C. Player_Weapons
 * (0x4183ee, HAND_STATE in replaced.h) is the frame's weapon step: the shot
 * lists move (the plain ones are register-exact replacements of their own,
 * called as they are), the bombs that drop small shots (0x419589), the homing
 * missiles (0x419aa9) and the satellites (0x41ada2) here; then each taking
 * part player's weapon: its fire cooldown, its ship type's fire handler
 * (register-level for now) and the gauge of ship 8's beam (0x41b17b,
 * 0x41b205). It leaves the registers as it found them.
 *
 * New shots and trails go into the 200-slot list through Core_FindFreeSlot200
 * (0x41c033), which returns its slot in EBP.
 */
#include "core.h"
#include "render.h"

#define G_LOOP_LEFT     0x46ffa4u   /* word: records still to step */
#define G_SLOTS_USED    0x4accceu   /* word: the 200-slot list's live entries */
#define G_HANDLER       0x46ffb0u   /* dword: the handler being called */

/* A word as signed, and 16-bit arithmetic as the original's 16-bit registers do it. */
static int32_t s16(uint32_t va) { return (int16_t)rd16(va); }
static int32_t sx(uint32_t v) { return (int16_t)(uint16_t)v; }
static int32_t sar(int32_t v, unsigned n) { return v >> n; }
static uint16_t div30(uint32_t va) { return (uint16_t)(int16_t)(s16(va) / 30); }   /* CWD; IDIV BP (0x1e) */

/* DIV r/m8 of a byte: the remainder (the original traps on 0). */
static uint8_t rem8(uint8_t a, uint8_t d)
{
    if (!d) rt_divide_error();
    return (uint8_t)(a % d);
}

/* The next live record from `at` (stride `stride`): the original scans until
 * the test holds, without a bound. */
static uint32_t next_live(uint32_t at, uint32_t stride) { do at += stride; while (!rd16(at)); return at; }
static uint32_t next_one(uint32_t at, uint32_t stride) { do at += stride; while (rd16(at) != 1); return at; }

/* A slot of the 200-slot list (Core_FindFreeSlot200), or 0 if it is full. */
static uint32_t free_slot(uint32_t ret)
{
    core_call(f_41c033, ret);
    return flag(R_CF) ? 0 : EBP;
}

/* A small shot or trail in a new slot: its sprite record, position and the
 * fields every one starts with; `life` is byte +0x11. */
static void slot_shot(uint32_t s, uint32_t sprite, uint16_t x, uint16_t y, uint8_t life)
{
    wr32(s, sprite);
    wr16(s + 4, 0);
    wr16(s + 0xa, 0x10);
    wr16(s + 0x12, 0xd);
    wr16(s + 6, x);
    wr16(s + 8, y);
    wr8(s + 0xc, 0);
    wr8(s + 0xd, 1);
    wr8(s + 0xe, 1);
    wr8(s + 0xf, 1);
    wr8(s + 0x10, 0);
    wr8(s + 0x11, life);
    wr16(G_SLOTS_USED, (uint16_t)(rd16(G_SLOTS_USED) + 1));
}

/* ---- the bombs (0x419589) ------------------------------------------------------ */

#define G_BOMBS         0x51ddeau   /* records of 0x26 bytes from +0x26 */
#define G_BOMB_COUNT    0x4b093cu   /* word */
#define G_BOMB_ANIM     0x4b093eu   /* byte: frames per animation step */
#define G_BOMB_SPRITES  0x4afea4u   /* dwords: the small shots' sprite records, by the bomb's +0x10 */

/* Each bomb falls faster (its speed +6 grows by +8 and comes off its height
 * +4) until it is under its floor (+0xc, in 64ths); every +0x1c frames it
 * drops a small shot, and every G_BOMB_ANIM frames it animates (+0x1e by 4
 * up to +0x14, then from 0). */
static void bombs_step(void)
{
    const uint16_t n = rd16(G_BOMB_COUNT);
    if (!n) return;
    wr16(G_LOOP_LEFT, n);
    uint32_t b = G_BOMBS;
    do {
        b = next_live(b, 0x26);
        const uint16_t speed = (uint16_t)(rd16(b + 6) + rd16(b + 8));
        wr16(b + 6, speed);
        wr16(b + 4, (uint16_t)(rd16(b + 4) - speed));
        const int32_t floor = sx((uint32_t)(s16(b + 4) >> 6)) + s16(b + 0xc);   /* ADD; JLE */
        if (floor <= 0 || !(uint16_t)floor) {
            wr16(b, 0);
            wr16(G_BOMB_COUNT, (uint16_t)(rd16(G_BOMB_COUNT) - 1));
        } else {
            if (!rem8(rd8(G_GAME_TIME), rd8(b + 0x1c))) {
                const uint32_t s = free_slot(0x4195e0u);
                if (s) {
                    const uint16_t x = (uint16_t)(sx(rd16(b + 2) - 8u) >> 1);
                    const uint16_t y = (uint16_t)((sx((uint32_t)(rd16(b + 4) - rd16(b + 6))) >> 6) + rd16(b + 0xe));
                    slot_shot(s, rd32(rd32(b + 0x10) + G_BOMB_SPRITES), x, (uint16_t)(y * 0x3c), 0x10);
                }
            }
            if (!rem8(rd8(G_GAME_TIME), rd8(G_BOMB_ANIM))) {
                const uint32_t frame = rd32(b + 0x1e) + 4;
                wr32(b + 0x1e, frame > rd32(b + 0x14) ? 0 : frame);
            }
        }
        wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
    } while (rd16(G_LOOP_LEFT));
}

/* ---- the homing missiles (0x419aa9) --------------------------------------------- */

#define G_MISSILES      0x51e4b0u   /* records of 0x10 bytes from +0x10 */
#define G_MISSILE_COUNT 0x4b0bb0u   /* word */
#define G_TARGETS       0x5274a0u   /* the targets found this frame: x, y words (in 32nds) */
#define G_TARGET_COUNT  0x470ff2u   /* word */
#define G_TARGETS_LEFT  0x46ff3cu   /* word */
#define G_NEAREST       0x46ff5cu   /* dword: the nearest target's distance (x 0x10000), */
#define G_NEAREST_DX    0x46ffc8u   /* and its offsets across and up (Core_LookupSigned's) */
#define G_NEAREST_DY    0x46ffccu
#define G_SINES         0x1f4f74u   /* in the arena: sine and cosine pairs (2.14) by angle */
#define G_TRAIL_SPRITE  0x4b0004u

static uint32_t g_target;           /* where the next target goes */

/* A target, if it is near enough the screen: x in (-0x580, 0x5000), y in (-0x4c0, 0x3200). */
static void target(int32_t x, int32_t y)
{
    if (x <= -0x580 || x >= 0x5000 || y <= -0x4c0 || y >= 0x3200) return;
    wr16(g_target, (uint16_t)x);
    wr16(g_target + 2, (uint16_t)y);
    g_target += 4;
    wr16(G_TARGET_COUNT, (uint16_t)(rd16(G_TARGET_COUNT) + 1));
}

/* The centre of a record's box from a position (16-bit sums), in 32nds:
 * x + box x - 0x16, y + box y - 0x13. */
static void target_box(uint32_t x, uint32_t y) { target(sx(x - 0x16u) << 5, sx(y - 0x13u) << 5); }

/* What the missiles may aim at: every kind of enemy, boss and part on the
 * screen. */
static void find_targets(void)
{
    const uint32_t scroll = rd16(G_SCROLL_X);
    uint32_t r;
    g_target = G_TARGETS;
    wr16(G_TARGET_COUNT, 0);
    r = 0x527530;                                    /* class 1 */
    for (uint16_t n = rd16(0x4711e8); n; n--) {
        r = next_live(r, 0x38);
        target(sx(rd16(r + 6) + ((rd16(r + 0x1e) - 0x16u) << 5) - (scroll << 5)),
               sx((rd16(r + 4) + rd16(r + 0x20) - 0x13u) << 5));
    }
    r = 0x527816;                                    /* class 2 */
    for (uint16_t n = rd16(0x47125a); n; n--) {
        r = next_live(r, 0x9a);
        if (!rd16(r + 6)) target((s16(r + 2) - 0xb) << 6, (s16(r + 4) - 9) << 6);
    }
    r = 0x527d88;                                    /* class 3 */
    for (uint16_t n = rd16(0x479608); n; n--) {
        r = next_live(r, 0x98);
        if (!rd16(r + 6)) target(sx(rd16(r + 2) - 0x16u - scroll) << 5, (s16(r + 4) - 0x13) << 5);
    }
    r = 0x51f3b8;                                    /* capsules (state 1) */
    for (uint16_t n = rd16(0x471006); n; n--) {
        r = next_one(r, 8);
        if (rd16(r + 4) & 0x8000) continue;
        target((s16(r + 2) - (int32_t)(scroll - 2)) << 5, (int32_t)((rd16(r + 4) << 6) / 0x3c - 0x540));
    }
    r = 0x5289be;                                    /* class 4 */
    for (uint16_t n = rd16(0x494010); n; n--) {
        r = next_live(r, 0x42);
        target_box((uint32_t)(s16(r + 2) >> 5) - scroll + rd16(r + 0x24), (uint32_t)(2 * s16(r + 4)) + rd16(r + 0x26));
    }
    r = 0x528f14;                                    /* items (state 1) */
    for (uint16_t n = rd16(0x4711b6); n; n--) {
        r = next_one(r, 0x14);
        target((s16(r + 2) - (int32_t)(scroll - 2)) << 5, (int32_t)((rd16(r + 4) << 6) / 0x3c - 0x580));
    }
    r = 0x528fb2;                                    /* class 5 */
    for (uint16_t n = rd16(0x494560); n; n--) {
        r = next_live(r, 0x3e);
        if (rd16(r + 0x14)) continue;
        target(sx((rd16(r + 2) + rd16(r + 0x20) - 0x16u - scroll) << 5), sx((rd16(r + 4) + rd16(r + 0x22) - 0x13u) << 5));
    }
    r = 0x52b2bc;                                    /* ten parts of each big enemy */
    for (uint16_t n = rd16(0x497908); n; n--) {
        r = next_live(r, 0x5a4);
        uint32_t part = rd32(r + 0x42);
        for (int i = 0; i < 10; i++, part += 2) {
            const uint32_t at = rd16(part) + r;
            target((s16(at + 0xb0) - 8) << 6, (s16(at + 0xb2) - 7) << 6);
        }
    }
    r = 0x529542;                                    /* class 6 */
    for (uint16_t n = rd16(0x49512c); n; n--) {
        r = next_live(r, 0xbe);
        target_box(2u * rd16(r + 0xe) + rd16(r + 0x3c), 2u * rd16(r + 0x10) + rd16(r + 0x3e));
    }
    r = 0x529fa0;                                    /* class 7 */
    for (uint16_t n = rd16(0x495bb8); n; n--) {
        r = next_live(r, 0x74);
        target_box(2u * rd16(r + 0xa) + rd16(r + 0x3a) - scroll + rd16(r + 0x44), 2u * rd16(r + 0xc) + rd16(r + 0x46));
    }
    r = 0x529842;                                    /* class 8 */
    for (uint16_t n = rd16(0x495588); n; n--) {
        r = next_live(r, 0xb6);
        target_box(rd16(r + 0xe) - scroll + rd16(r + 0x60), rd16(r + 0x12) + rd16(r + 0x62));
    }
    r = 0x52a908;                                    /* the objects at 0x52a908 */
    for (uint16_t n = rd16(0x496334); n; n--) {
        r = next_live(r, 0x44);
        if (rd16(r + 6)) continue;
        target_box(div30(r + 0x10) - scroll + rd16(r + 0x20), div30(r + 0x12) + rd16(r + 0x22));
    }
    r = 0x52aba2;                                    /* the objects at 0x52aba2 (state 1) */
    for (uint16_t n = rd16(0x496650); n; n--) {
        r = next_live(r, 0x52);
        if (rd16(r) != 1 || rd16(r + 6)) continue;
        target_box(rd16(r + 0xa) - scroll + rd16(r + 0x2a), div30(r + 0xc) + rd16(r + 0x2c));
    }
    if (rd16(0x497ae0))
        target(sar((int32_t)rd32(0x497b00), 10) - 0x2c0, sar((int32_t)rd32(0x497b04), 10) - 0x260);
    r = 0x52a27e;                                    /* class 9 */
    for (uint16_t n = rd16(0x495db4); n; n--) {
        r = next_live(r, 0x4e);
        target_box((uint32_t)sar((int32_t)rd32(r + 4), 15) - scroll + rd16(r + 0x32),
                   (uint32_t)sar((int32_t)rd32(r + 8), 15) + rd16(r + 0x34));
    }
    r = 0x52aed4;                                    /* the objects at 0x52aed4 (state 1) */
    for (uint16_t n = rd16(0x4967fc); n; n--) {
        r = next_live(r, 0x54);
        if (rd16(r) != 1 || rd16(r + 6)) continue;
        target_box(rd16(r + 0xa) - scroll + rd16(r + 0x2a), div30(r + 0xc) + rd16(r + 0x2c));
    }
    r = 0x52a70e;                                    /* the objects at 0x52a70e */
    for (uint16_t n = rd16(0x496090); n; n--) {
        r = next_live(r, 0x52);
        target_box(rd16(r + 2) + rd16(r + 0xc) - scroll + rd16(r + 0x36), rd16(r + 4) + rd16(r + 0xe) + rd16(r + 0x38));
    }
    if (rd16(0x4983a0) && !rd16(0x49880a))           /* the bosses */
        target(sar((int32_t)rd32(0x4983b0), 10) - 0x2c0, sar((int32_t)rd32(0x4983b4), 10) - 0x260);
    if (rd16(0x498904) && !rd16(0x498bb4))
        target((int32_t)(rd32(0x498ba8) << 5) - 0x2c0, (int32_t)(rd32(0x498bac) << 5) - 0x260);
    if (rd16(0x49e250) && !rd16(0x49e26a))
        target((int32_t)(rd32(0x49e270) << 5) - 0x2c0, (int32_t)(rd32(0x49e274) << 5) - 0x260);
    if (rd32(0x4a95b4) && rd32(0x4a95c4) >= 0xf)
        target(sx(rd16(0x4a95c0) - scroll + 0xca) << 5, sx(div30(0x4a95c2) - 0xa1u) << 5);
    if (rd32(0x4a977c))
        target(sx(rd16(0x4a9780) - scroll + 0x5e) << 5, sx(div30(0x4a9782) - 0x47u) << 5);
    r = 0x52d114;                                    /* the final boss's parts */
    for (uint16_t n = rd16(0x4a964c); n; n--) {
        do r += 0x34; while (!rd32(r + 4));
        if (!rd32(r)) continue;
        target(sx(rd16(r + 8) - scroll + 0x2a) << 5, sx(div30(r + 0xa) - 0x24u) << 5);
    }
    if (rd32(0x4a9990))
        target(sx(rd16(0x4a999c) - scroll + 0x92) << 5, sx(div30(0x4a999e) - 0x6bu) << 5);
}

/* The square root of d2 x 2^32 by ten Newton steps from 0x10000 (the
 * original's DIV traps if a quotient overflows). */
static uint32_t root(uint32_t d2)
{
    uint32_t r = 0x10000;
    for (int i = 0; i < 10; i++) {
        const uint64_t q = ((uint64_t)d2 << 32) / r;
        if (q > 0xffffffffu) rt_divide_error();
        r = (uint32_t)(r + (uint32_t)q) >> 1;
    }
    return r;
}

/* Each missile ages and turns towards the nearest target (at most its turn
 * rate +9 a frame, angles in 0..0x2d0); off the playfield it is freed;
 * else it moves by its speed +0xa (accelerating to 0x300; +8 grows to
 * 0x2000) along its angle. Every other frame it leaves a trail (a freed
 * missile too, unless it was the last). On a target exactly at it the
 * missile neither turns nor is tested. */
static void missiles_step(void)
{
    const uint16_t n = rd16(G_MISSILE_COUNT);
    if (!n) return;
    wr16(G_LOOP_LEFT, n);
    find_targets();
    const uint32_t arena = rd32(G_ARENA_BASE);
    uint32_t m = G_MISSILES;
    do {
        m = next_live(m, 0x10);
        wr16(m, (uint16_t)(rd16(m) + 1));
        bool move = false;
        const uint16_t targets = rd16(G_TARGET_COUNT);
        if (targets) {
            wr16(G_TARGETS_LEFT, targets);
            wr32(G_NEAREST, 0xffffffffu);
            uint32_t t = G_TARGETS;
            do {
                const int32_t dx = (int8_t)((uint16_t)(rd16(t) - rd16(m + 2) + 0x80) >> 8);
                const int32_t dy = (int8_t)((uint16_t)(rd16(m + 4) - rd16(t + 2) + 0x80) >> 8);
                const uint32_t d2 = (uint32_t)(dx * dx + dy * dy);
                if (!d2) { move = true; break; }
                const uint32_t d = root(d2);
                if (d < rd32(G_NEAREST)) {
                    wr32(G_NEAREST, d);
                    wr32(G_NEAREST_DX, (uint32_t)dx);
                    wr32(G_NEAREST_DY, (uint32_t)dy);
                }
                t += 4;
                wr16(G_TARGETS_LEFT, (uint16_t)(rd16(G_TARGETS_LEFT) - 1));
            } while (rd16(G_TARGETS_LEFT));
            if (!move) {
                WR_REG(R_EBX, 4, rd32(G_NEAREST));
                core_call(f_41b740, 0x41a698u);       /* Core_LookupSigned: the angle to it */
                const int16_t angle = (int16_t)rd16(m + 6);
                int16_t turn = (int16_t)((uint16_t)EBX - (uint16_t)angle);
                if (turn > 0x168) turn = (int16_t)(turn - 0x2d0);
                else if (turn < -0x168) turn = (int16_t)(turn + 0x2d0);
                const int16_t rate = rd8(m + 9);
                if (turn > rate) turn = rate;
                else if (turn < -rate) turn = (int16_t)-rate;
                int16_t a = (int16_t)(turn + angle);
                if (a >= 0x2d0) a = (int16_t)(a - 0x2d0);
                else if (a < 0) a = (int16_t)(a + 0x2d0);
                wr16(m + 6, (uint16_t)a);
            }
        }
        if (!move) {
            const int16_t x = (int16_t)rd16(m + 2), y = (int16_t)rd16(m + 4);
            if (x <= -0x580 || x >= 0x5000 || y <= -0x4c0 || y >= 0x3200) {
                wr16(m, 0);
                const uint16_t left = (uint16_t)(rd16(G_MISSILE_COUNT) - 1);
                wr16(G_MISSILE_COUNT, left);
                if (!left) return;
            } else {
                move = true;
            }
        }
        if (move) {
            const uint32_t sc = rd16(m + 6) * 4u + arena;
            wr16(m + 4, (uint16_t)(rd16(m + 4) - (uint16_t)((uint32_t)(s16(m + 0xa) * s16(sc + G_SINES)) >> 16)));
            wr16(m + 2, (uint16_t)(rd16(m + 2) + (uint16_t)((uint32_t)(s16(m + 0xa) * s16(sc + G_SINES + 2)) >> 16)));
            if (rd16(m + 8) != 0x2000) {
                const uint16_t v = (uint16_t)(rd16(m + 8) + 0x40);
                wr16(m + 8, v > 0x2000 ? 0x2000 : v);
            }
            if (rd16(m + 0xa) != 0x300) {
                const uint16_t v = (uint16_t)(rd16(m + 0xa) + 0xc);
                wr16(m + 0xa, v > 0x300 ? 0x300 : v);
            }
        }
        if (!(rd32(G_GAME_TIME) & 1)) {
            const uint32_t s = free_slot(0x41a791u);
            if (s) {
                const uint32_t sc = rd16(m + 6) * 4u + arena;
                const uint32_t ox = (uint32_t)((s16(sc + G_SINES) * 0x500) >> 16);
                const uint32_t oy = (uint32_t)((s16(sc + G_SINES + 2) * -0x600) >> 16);
                const int16_t ty = (int16_t)(sx(ox + rd16(m + 4) - 0xff40u) >> 5);
                const uint16_t tx = (uint16_t)(sx(oy + rd16(m + 2) - 0xff40u) >> 6);
                slot_shot(s, G_TRAIL_SPRITE, tx, (uint16_t)(ty * 0x1e), 8);
            }
        }
        wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
    } while (rd16(G_LOOP_LEFT));
}

/* ---- the satellites (0x41ada2) ---------------------------------------------------- */

#define G_SATELLITES    0x51f0cau   /* records of 0x1a bytes from +0x1a */
#define G_SAT_COUNT     0x4b0d80u   /* word */
#define G_SAT_PLAYER    0x4b0d84u   /* dwords by the record's player offset (+0x16, 0 or 4): */
#define G_SAT_CONTROLS  0x4b0d8cu   /* its ship type, its fire control, its placing handler */
#define G_SAT_PLACE     0x4b0d94u   /* (puts the record at its ship) and its flag */
#define G_SAT_FLAG      0x4b0d9cu
#define G_SAT_RADII     0x1dfe2bu   /* in the arena: the circle's radius by phase (+2) */

/* Each satellite circles its centre (+0x10, +0x12) at the radius of its
 * phase, its angle (+4) turning by 0x10 and its frame (+8) by 2; its phase
 * grows by 2 to 0xc8, when it is freed, as it is off the screen. Ship 6's
 * own, while fire is held and they have lived 0x64 frames, count +0x14
 * down; at phase 0x28 or less, the one whose turn it is (its life - 1 =
 * +0x14) goes back to the ship, and at 0x28 stays there and sets its flag. */
static void satellites_step(void)
{
    const uint16_t n = rd16(G_SAT_COUNT);
    if (!n) return;
    wr16(G_LOOP_LEFT, n);
    const uint32_t arena = rd32(G_ARENA_BASE);
    uint32_t e = G_SATELLITES;
    do {
        e = next_live(e, 0x1a);
        uint16_t phase = rd16(e + 2);
        const int32_t radius = (int16_t)rd16(phase + arena + G_SAT_RADII);
        const uint32_t sc = rd32(e + 4) + G_SINES + arena;
        uint16_t y = (uint16_t)(rd16(e + 0x12) - (uint16_t)((uint32_t)(s16(sc) * radius) >> 16));
        uint16_t x = (uint16_t)((uint16_t)((uint32_t)(s16(sc + 2) * radius) >> 16) + rd16(e + 0x10));
        uint8_t flag = 0;
        const uint16_t life = (uint16_t)(rd16(e) - 1);
        const uint32_t who = rd32(e + 0x16);
        bool placed = false, test = true;
        if (rd8(rd32(who + G_SAT_PLAYER)) == 6 && life > 0x64 && (rd16(rd32(who + G_SAT_CONTROLS)) & 1)) {
            wr16(e + 0x14, (uint16_t)(rd16(e + 0x14) - 1));
            if ((int16_t)phase <= 0x28 && life == rd16(e + 0x14)) {
                WR_REG(R_EDI, 4, e);
                core_callind(rd32(who + G_SAT_PLACE), 0x41ae41u);
                placed = true;
                test = false;
            }
        }
        bool freed = false;
        if (test && ((int16_t)x <= -0x4c || (int16_t)x >= 0x280 || (int16_t)y <= -0x3e || (int16_t)y >= 0x190)) {
            freed = true;
        } else {
            if (placed && phase == 0x28) flag = 1;
            else phase = (uint16_t)(phase + 2);
            wr8(rd32(rd32(e + 0x16) + G_SAT_FLAG), flag);
            wr16(e, life);
            wr16(e + 0xc, x);
            wr16(e + 0xe, y);
            if (phase == 0xc8) freed = true;
        }
        if (freed) {
            wr16(e, 0);
            const uint16_t left = (uint16_t)(rd16(G_SAT_COUNT) - 1);
            wr16(G_SAT_COUNT, left);
            if (!left) return;
        } else {
            wr16(e + 2, phase);
            uint32_t angle = rd32(e + 4) - 0x10;
            if ((int32_t)angle < 0) angle += 0xb40;
            wr32(e + 4, angle);
            const uint32_t frame = rd32(e + 8) + 2;
            wr32(e + 8, frame == 0x24 ? 0 : frame);
        }
        wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
    } while (rd16(G_LOOP_LEFT));
}

/* ---- each player's weapon (0x418443, 0x4184b1) ------------------------------------ */

#define P1_FIRE_TIMER   0x470058u   /* word: the fire cooldown (P1_FIRE_COOLDOWN) */
#define P1_SHIP         0x4700f2u   /* byte: the ship type */
#define P1_SPHERE_WAIT  0x4700ccu   /* dword: the sphere's wait */
#define G_FIRE_HANDLERS 0x4b0894u   /* dwords: player 1's fire handlers by ship type, then player 2's */
#define G_GAUGES        0x4b0e04u   /* per player, 0xc apart: ship 8's beam gauge, its size and its */
#define G_BEAMS_FIRED   0x4b0e1cu   /* dword: beams fired at full charge */
#define G_FIRE_CONTROL  0x55c990u   /* words, 0x18 apart: the players' fire controls */

/* Ship 8's beam gauge: counts up while it runs; fire let go before 0x15
 * cancels it (back to its start: 0, 0x400, 0x8c); held, it starts on the
 * player's frame of four (not while the sphere waits: a sound instead);
 * past 0xc0 it falls back by 0x18; reaching 0x15 counts a beam. */
static void beam_gauge(unsigned p)
{
    const uint32_t g = G_GAUGES + 0xc * p;
    if (rd32(g)) wr32(g, rd32(g) + 1);
    if (!(rd16(G_FIRE_CONTROL + 0x18 * p) & 1)) {
        if (rd32(g) && rd32(g) <= 0x15) {            /* 0x418ad6 / 0x418c4c */
            wr32(g, 0);
            wr32(g + 4, 0x400);
            wr32(g + 8, 0x8c);
        }
        return;
    }
    if (rd8(player_field(p, P1_SHIP)) != 8) return;
    if (!rd32(g)) {
        if (rd32(player_field(p, P1_SPHERE_WAIT))) { /* 0x4194c0 */
            const uint32_t ecx = ECX;
            WR_REG(R_EBX, 4, 0x4bbcb2u);
            WR_REG(R_ECX, 4, 0);
            core_call(f_4137f4, 0x4194d0u);
            WR_REG(R_ECX, 4, ecx);
            WR_REG(R_ECX, 4, 0x3b6);
            core_call(f_447379, 0x4194dbu);
            return;
        }
        if ((rd32(G_GAME_TIME) & 3) != (p ? 2u : 0u)) return;
        wr32(g, 1);
    }
    if (rd32(g) == 0x15) wr32(G_BEAMS_FIRED, rd32(G_BEAMS_FIRED) + 1);
    if (rd32(g) > 0xc0) wr32(g, rd32(g) - 0x18);
}

/* The fire cooldown runs down, the ship type's fire handler, the beam gauge. */
static void weapon(unsigned p)
{
    const uint16_t timer = rd16(player_field(p, P1_FIRE_TIMER));
    if (timer) wr16(player_field(p, P1_FIRE_TIMER), (uint16_t)(timer - 1));
    const uint32_t handler = rd32(rd8(player_field(p, P1_SHIP)) * 4u + G_FIRE_HANDLERS + 0x28 * p);
    WR_REG(R_EDX, 4, handler);
    WR_REG(R_ESI, 4, G_HANDLER);
    wr32(G_HANDLER, handler);
    core_callind(handler, p ? 0x4184d9u : 0x41846bu);
    beam_gauge(p);
}

/* Player_Weapons (0x4183ee). */
HAND_FN(4183ee)
{
    const entry_regs saved = entry_regs_save();
    core_call(f_419446, 0x4183f3u);
    bombs_step();
    core_call(f_419819, 0x4183fdu);
    core_call(f_419971, 0x418402u);
    missiles_step();
    core_call(f_41a93d, 0x41840cu);
    core_call(f_41aa6d, 0x418411u);
    core_call(f_41abba, 0x418416u);
    satellites_step();
    core_call(f_41b026, 0x418420u);
    if (rd32(G_PLAYER_MASK) & 1) weapon(0);
    if (rd32(G_PLAYER_MASK) & 2) weapon(1);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- the beams drawn (Player_DrawBeams, 0x41897e) --------------------------------- */

#define G_BEAMS_PLAYED  0x4b0e20u   /* dword: G_BEAMS_FIRED when the music last followed it */
#define G_BEAM_COLOURS  0x4b0e24u   /* dwords: the charging disc's colours by gauge / 2 */
#define G_BEAM_FIRING   0x4b0e50u   /* dwords: the frames drawn as it starts (gauge 0x16..0x1b), */
#define G_BEAM_LOOP     0x4b0e68u   /* while it fires (by gauge / 4, six in turn) */
#define G_BEAM_FADE     0x4b0e80u   /* and as it ends (gauge 0xc1..0xcc) */
#define G_DISC_SCALE    0x46ff5cu
#define G_DISC_COLOURS  0x46ff74u
#define G_DISC_X        0x46ff78u

/* A beam frame (0x418cb7..0x41919a, by the tables above): from the ship's
 * position (EDX, EBX: x and y halved), a head sprite at an offset, then a
 * column of `count` pieces going up from its top, a cap above them, and a
 * sound cue. Sprites are arena offsets. */
typedef struct {
    int8_t dx, dy;
    uint8_t w, h;
    uint32_t head;
    int8_t cdx;
    uint8_t cw, ch, count;
    uint32_t column;
    uint8_t cap_h;
    uint32_t cap, cue_ret;
} beam_frame;

static void beam_frame_draw(const beam_frame *f)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    const uint32_t x = EDX + (uint32_t)(int32_t)f->dx;
    uint32_t y = EBX + (uint32_t)(int32_t)f->dy;
    sprite_draw(f->head + arena, (uint16_t)x, (uint16_t)y, f->w, f->h);
    if (f->count) {
        const uint32_t cx = x + (uint32_t)(int32_t)f->cdx;
        for (unsigned i = 0; i < f->count; i++) {                 /* 0x418ca0 */
            y -= f->ch;
            sprite_draw(f->column + arena, (uint16_t)cx, (uint16_t)y, f->cw, f->ch);
        }
        if (f->cap_h) {
            y -= f->cap_h;
            sprite_draw(f->cap + arena, (uint16_t)cx, (uint16_t)y, f->cw, f->cap_h);
        }
    }
    if (f->cue_ret) {
        const uint32_t ecx = ECX;
        WR_REG(R_EBX, 4, 0x4bc67du);
        WR_REG(R_ECX, 4, 0);
        core_call(f_4137f4, f->cue_ret);
        WR_REG(R_ECX, 4, ecx);
    }
}

#define BEAM_FRAME(addr, ...)                                               \
    HAND_FN(addr)                                                           \
    {                                                                       \
        static const beam_frame k = {__VA_ARGS__};                          \
        const entry_regs saved = entry_regs_save();                         \
        beam_frame_draw(&k);                                                \
        entry_regs_restore(&saved);                                         \
        x86_ret();                                                          \
    }

/*         addr    dx     dy     w     h     head      cdx  cw    ch    n     column    cap_h cap       cue */
BEAM_FRAME(418cb7, -0x1f, -0x4a, 0x5f, 0x70, 0x1e096a, 0, 0,    0,    0,    0,        0,    0,        0)
BEAM_FRAME(418cd8, -0x1a, -0x58, 0x55, 0x7d, 0x1e2ab8, 0, 0,    0,    0,    0,        0,    0,        0)
BEAM_FRAME(418cf9, -0x17, -0x28, 0x4f, 0x4d, 0x1e56be, 8, 0x3f, 0x09, 3,    0x1e5451, 0x22, 0x1e4cf5, 0)
BEAM_FRAME(418d57, -0x15, -0x25, 0x4b, 0x4a, 0x1e75c0, 7, 0x3d, 0x09, 5,    0x1e7365, 0x24, 0x1e6bc7, 0)
BEAM_FRAME(418db5, -0x13, -0x1e, 0x47, 0x43, 0x1e91ab, 6, 0x3b, 0x09, 9,    0x1e8f62, 0x21, 0x1e88cf, 0)
BEAM_FRAME(418e13, -0x12, -0x1f, 0x45, 0x44, 0x1ea41f, 6, 0x39, 0x09, 0x16, 0x1ea1e8, 0,    0,        0)
BEAM_FRAME(418e5a, -0x11, -0x19, 0x43, 0x3e, 0x1ec486, 6, 0x37, 0x17, 8,    0x1eb415, 0,    0,        0x418eb0)
BEAM_FRAME(418eb2, -0x10, -0x19, 0x41, 0x3e, 0x1ed296, 5, 0x37, 0x17, 8,    0x1eb990, 0,    0,        0)
BEAM_FRAME(418ef9, -0x11, -0x19, 0x43, 0x3e, 0x1ee04c, 6, 0x37, 0x17, 8,    0x1ebf0b, 0,    0,        0x418f4f)
BEAM_FRAME(418f51, -0x10, -0x19, 0x41, 0x3e, 0x1eee5c, 5, 0x37, 0x17, 8,    0x1eb415, 0,    0,        0)
BEAM_FRAME(418f98, -0x11, -0x19, 0x43, 0x3e, 0x1efc12, 6, 0x37, 0x17, 8,    0x1eb990, 0,    0,        0x418fee)
BEAM_FRAME(418ff0, -0x10, -0x19, 0x41, 0x3e, 0x1f0a22, 5, 0x37, 0x17, 8,    0x1ebf0b, 0,    0,        0)
BEAM_FRAME(419037, -0x0d, -0x17, 0x3b, 0x3b, 0x1f19c7, 5, 0x31, 0x09, 0x16, 0x1f17d8, 0,    0,        0)
BEAM_FRAME(41907e, -0x0a, -0x13, 0x34, 0x36, 0x1f2767, 5, 0x2a, 0x09, 0x16, 0x1f25b7, 0,    0,        0)
BEAM_FRAME(4190c5, -0x07, -0x11, 0x2e, 0x34, 0x1f329d, 5, 0x24, 0x09, 0x16, 0x1f3123, 0,    0,        0)
BEAM_FRAME(41910c, -0x03, -0x10, 0x26, 0x32, 0x1f3c3b, 5, 0x1c, 0x09, 0x16, 0x1f3b09, 0,    0,        0)
BEAM_FRAME(419153, 0x01,  -0x0b, 0x1e, 0x2d, 0x1f442d, 4, 0x16, 0x09, 0x16, 0x1f4331, 0,    0,        0)
BEAM_FRAME(41919a, 0x02,  -0x09, 0x1c, 0x2b, 0x1f4a2d, 6, 0x10, 0x09, 0x16, 0x1f4967, 0,    0,        0)

/* A beam frame from its table, at player p's ship (0x418af5 / 0x418c6b). */
static void beam_call(unsigned p, uint32_t entry, uint32_t ret)
{
    const uint32_t frame = rd32(entry);
    wr32(G_HANDLER, frame);
    WR_REG(R_ESI, 4, G_HANDLER);
    WR_REG(R_EAX, 4, frame);
    WR_REG(R_EDX, 4, (uint32_t)((int32_t)(int16_t)rd16(player_field(p, P1_X)) >> 1));
    WR_REG(R_EBX, 4, (uint32_t)((int32_t)(int16_t)rd16(player_field(p, P1_Y)) >> 1));
    core_callind(frame, ret);
}

/* 0x418b08 / 0x418c7e: a firing beam uses an energy point every 0x8c frames. */
static void beam_drain(unsigned p)
{
    const uint32_t d = G_GAUGES + 0xc * p + 8;
    wr32(d, rd32(d) - 1);
    if ((int32_t)rd32(d) > 0) return;
    wr32(d, 0x8c);
    const uint32_t energy = player_field(p, P1_ENERGY);
    if (rd8(energy)) wr8(energy, (uint8_t)(rd8(energy) - 1));
}

/* 0x4189b4 / 0x418b2a: player p's beam by its gauge: charging (to 0x14, a
 * sound at 0x14), a disc growing on the ship (every other frame); then the
 * beam's frames starting, firing (every other pair of frames) and fading;
 * past 0xcc it is over: a beam less, the gauge back to its start. */
static void beam_draw(unsigned p)
{
    const uint32_t g = G_GAUGES + 0xc * p, gauge = rd32(g);
    const uint32_t base = p ? 0x418b2au : 0x4189b4u;          /* the copies are 0x176 apart */
    if (!gauge) return;
    if (gauge <= 0x14) {
        if (gauge == 0x14) {
            const uint32_t ecx = ECX;
            WR_REG(R_EBX, 4, 0x4bc646u);
            WR_REG(R_ECX, 4, 0);
            core_call(f_4137f4, base + 0x21);
            WR_REG(R_ECX, 4, ecx);
        }
        wr32(g + 4, rd32(g + 4) + 0x200);
        if (gauge & 1) return;
        wr32(G_DISC_COLOURS, rd32(G_BEAM_COLOURS + (gauge >> 1) * 4));
        const int32_t size = (int32_t)rd32(g + 4);
        const uint32_t r = (uint32_t)((int32_t)((uint32_t)size * 0xd5 + 0x8000) >> 16);
        wr32(G_DISC_SCALE, (uint32_t)((int32_t)((uint32_t)size + 0x80) >> 8));
        wr32(G_DISC_X, (uint32_t)(((int32_t)(int16_t)rd16(player_field(p, P1_X)) >> 1) + 0x10));
        render_disc(r, (uint32_t)(((int32_t)(int16_t)rd16(player_field(p, P1_Y)) >> 1) + 2));
        return;
    }
    if (gauge == 0x15) return;
    if (gauge <= 0x1b) {
        beam_call(p, (gauge - 0x16) * 4 + G_BEAM_FIRING, base + 0xad);
        beam_drain(p);
        return;
    }
    if (gauge <= 0xc0) {
        const uint32_t e = gauge - 0x1c;
        if (!(e & 2)) beam_call(p, ((e >> 2) % 6) * 4 + G_BEAM_LOOP, base + 0xe8);
        beam_drain(p);
        return;
    }
    if (gauge <= 0xcc) {
        const uint32_t e = gauge - 0xc1;
        if (e & 1) beam_call(p, (e >> 1) * 4 + G_BEAM_FADE, base + 0x11b);
        return;
    }
    wr32(G_BEAMS_FIRED, rd32(G_BEAMS_FIRED) - 1);
    wr32(g, 0);
    wr32(g + 4, 0x400);
    wr32(g + 8, 0x8c);
}

/* Player_DrawBeams (0x41897e): both players' beams (player 2's first); the
 * music follows the beams firing at full charge (0x4473a3 while any, back
 * to track 9 when none). */
HAND_FN(41897e)
{
    const entry_regs saved = entry_regs_save();
    beam_draw(1);
    beam_draw(0);
    const uint32_t fired = rd32(G_BEAMS_FIRED);
    if (fired != rd32(G_BEAMS_PLAYED)) {
        wr32(G_BEAMS_PLAYED, fired);
        if ((int32_t)(fired - 1) >= 0) {
            core_call(f_4473a3, 0x4189a2u);
        } else {
            wr32(0x556aecu, 9);
            core_call(f_4470f4, 0x4189b3u);
        }
    }
    entry_regs_restore(&saved);
    x86_ret();
}
