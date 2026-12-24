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

/* A sound cue (Core_AddEntry8) as the original makes it: EBX = id (left set),
 * ECX = 0 (restored). */
static void cue(uint32_t id)
{
    cue_add(id, 0);
    DIFF_POISON(R_EBX, 4);
}

/* A small shot or trail in a new slot: its sprite record, position and the
 * fields every one starts with; `life` is byte +0x11. */
static void slot_shot(uint32_t s, uint32_t sprite, uint16_t x, uint16_t y, uint8_t life)
{
    SET(piece_record, s, frame, sprite);
    SET(piece_record, s, wait, 0);
    SET(piece_record, s, w, 0x10);
    SET(piece_record, s, h, 0xd);
    SET(piece_record, s, x, x);
    SET(piece_record, s, y, y);
    SET(piece_record, s, shown, 0);
    SET(piece_record, s, every, 1);
    SET(piece_record, s, blink_every, 1);
    SET(piece_record, s, blink_on, 1);
    SET(piece_record, s, layer, 0);
    SET(piece_record, s, blend, life);
    wr16(PIECES_COUNT1, (uint16_t)(rd16(PIECES_COUNT1) + 1));
}

/* ---- the bombs (0x419589) ------------------------------------------------------ */

#define G_BOMB_ANIM     0x4b093eu   /* byte: frames per animation step */
#define G_BOMB_SPRITES  0x4afea4u   /* dwords: the small shots' sprite records, by the bomb's +0x10 */

/* Each bomb climbs faster and faster until its picture is off the top of the
 * screen; every `drop_every` frames it drops a small shot, and every
 * G_BOMB_ANIM frames it animates (`frame` by 4 up to `frame_last`, then from
 * 0). */
static void bombs_step(void)
{
    const uint16_t n = rd16(BOMBS_COUNT);
    if (!n) return;
    wr16(G_LOOP_LEFT, n);
    uint32_t b = BOMBS;
    do {
        b = next_live(b, sizeof(bomb_record));
        const uint16_t speed = (uint16_t)(GET(bomb_record, b, speed) + GET(bomb_record, b, accel));
        SET(bomb_record, b, speed, speed);
        SET(bomb_record, b, y, (uint16_t)(GET(bomb_record, b, y) - speed));
        const int32_t bottom = sx((uint32_t)(s16(AT(bomb_record, b, y)) >> 6)) + s16(AT(bomb_record, b, h));   /* ADD; JLE */
        if (bottom <= 0 || !(uint16_t)bottom) {
            SET(bomb_record, b, live, 0);
            wr16(BOMBS_COUNT, (uint16_t)(rd16(BOMBS_COUNT) - 1));
        } else {
            if (!rem8(rd8(G_GAME_TIME), rd8(AT(bomb_record, b, drop_every)))) {
                const uint32_t s = free_slot200();
                if (s) {
                    const uint16_t x = (uint16_t)(sx(GET(bomb_record, b, x) - 8u) >> 1);
                    const int32_t top = sx((uint32_t)(GET(bomb_record, b, y) - GET(bomb_record, b, speed))) >> 6;
                    const uint16_t y = (uint16_t)(top + GET(bomb_record, b, drop_y));
                    slot_shot(s, rd32(GET(bomb_record, b, level) + G_BOMB_SPRITES), x, (uint16_t)(y * 0x3c), 0x10);
                }
            }
            if (!rem8(rd8(G_GAME_TIME), rd8(G_BOMB_ANIM))) {
                const uint32_t frame = GET(bomb_record, b, frame) + 4;
                SET(bomb_record, b, frame, frame > GET(bomb_record, b, frame_last) ? 0 : frame);
            }
        }
        wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
    } while (rd16(G_LOOP_LEFT));
}

/* ---- the homing missiles (0x419aa9) --------------------------------------------- */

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
    r = ENEMIES1;                                    /* class 1 */
    for (uint16_t n = rd16(ENEMIES1_COUNT); n; n--) {
        r = next_live(r, sizeof(enemy1_record));
        target(sx(GET(enemy1_record, r, x) + ((GET(enemy1_record, r, kind.w) - 0x16u) << 5) - (scroll << 5)),
               sx((GET(enemy1_record, r, y) + GET(enemy1_record, r, kind.h) - 0x13u) << 5));
    }
    r = ENEMIES2;                                    /* class 2 */
    for (uint16_t n = rd16(ENEMIES2_COUNT); n; n--) {
        r = next_live(r, sizeof(enemy2_record));
        if (!GET(enemy2_record, r, state)) target((s16(AT(enemy2_record, r, x)) - 0xb) << 6, (s16(AT(enemy2_record, r, y)) - 9) << 6);
    }
    r = ENEMIES3;                                    /* class 3 */
    for (uint16_t n = rd16(ENEMIES3_COUNT); n; n--) {
        r = next_live(r, sizeof(enemy3_record));
        if (!GET(enemy3_record, r, far)) target(sx(GET(enemy3_record, r, x) - 0x16u - scroll) << 5, (s16(AT(enemy3_record, r, y)) - 0x13) << 5);
    }
    r = CAPSULES;                                    /* capsules (state 1) */
    for (uint16_t n = rd16(CAPSULES_CLOSED); n; n--) {
        r = next_one(r, sizeof(capsule_record));
        if (GET(capsule_record, r, y) & 0x8000) continue;
        target((s16(AT(capsule_record, r, x)) - (int32_t)(scroll - 2)) << 5, (int32_t)((GET(capsule_record, r, y) << 6) / 0x3c - 0x540));
    }
    r = ENEMIES4;                                    /* class 4 */
    for (uint16_t n = rd16(ENEMIES4_COUNT); n; n--) {
        r = next_live(r, sizeof(enemy4_record));
        target_box((uint32_t)(s16(AT(enemy4_record, r, x)) >> 5) - scroll + GET(enemy4_record, r, kind.w),
                   (uint32_t)(2 * s16(AT(enemy4_record, r, y))) + GET(enemy4_record, r, kind.h));
    }
    r = CARRIERS;                                    /* carriers (state 1) */
    for (uint16_t n = rd16(CARRIERS_COUNT); n; n--) {
        r = next_one(r, sizeof(carrier_record));
        target((s16(AT(carrier_record, r, x)) - (int32_t)(scroll - 2)) << 5, (int32_t)((GET(carrier_record, r, y) << 6) / 0x3c - 0x580));
    }
    r = ENEMIES5;                                    /* class 5 */
    for (uint16_t n = rd16(ENEMIES5_COUNT); n; n--) {
        r = next_live(r, sizeof(enemy5_record));
        if (GET(enemy5_record, r, wait)) continue;
        target(sx((GET(enemy5_record, r, x) + GET(enemy5_record, r, kind.w) - 0x16u - scroll) << 5),
               sx((GET(enemy5_record, r, y) + GET(enemy5_record, r, kind.h) - 0x13u) << 5));
    }
    r = BIG_ENEMIES;                                    /* ten parts of each big enemy */
    for (uint16_t n = rd16(BIG_ENEMIES_COUNT); n; n--) {
        r = next_live(r, 0x5a4);
        uint32_t part = GET(big_enemy_record, r, places);
        for (int i = 0; i < 10; i++, part += 2) {
            const uint32_t at = AT(big_enemy_record, r, trail) + rd16(part);
            target((s16(AT(trail_point, at, x)) - 8) << 6, (s16(AT(trail_point, at, y)) - 7) << 6);
        }
    }
    r = ENEMIES6;                                    /* class 6 */
    for (uint16_t n = rd16(ENEMIES6_COUNT); n; n--) {
        r = next_live(r, sizeof(enemy6_record));
        target_box(2u * GET(enemy6_record, r, x) + GET(enemy6_record, r, turret_w),
                   2u * GET(enemy6_record, r, y) + GET(enemy6_record, r, turret_h));
    }
    r = ENEMIES7;                                    /* class 7 */
    for (uint16_t n = rd16(ENEMIES7_COUNT); n; n--) {
        r = next_live(r, sizeof(enemy7_record));
        target_box(2u * GET(enemy7_record, r, x) + GET(enemy7_record, r, offset_x) - scroll + GET(enemy7_record, r, w),
                   2u * GET(enemy7_record, r, y) + GET(enemy7_record, r, h));
    }
    r = ENEMIES8;                                    /* class 8 */
    for (uint16_t n = rd16(ENEMIES8_COUNT); n; n--) {
        r = next_live(r, sizeof(enemy8_record));
        target_box(rd16(AT(enemy8_record, r, x) + 2) - scroll + GET(enemy8_record, r, w),
                   rd16(AT(enemy8_record, r, y) + 2) + GET(enemy8_record, r, h));
    }
    r = OBJECTS1;                                    /* objects 1 */
    for (uint16_t n = rd16(OBJECTS1_COUNT); n; n--) {
        r = next_live(r, sizeof(object1_record));
        if (GET(object1_record, r, no_fire)) continue;
        target_box(div30(AT(object1_record, r, x)) - scroll + GET(object1_record, r, kind.w),
                   div30(AT(object1_record, r, y)) + GET(object1_record, r, kind.h));
    }
    r = OBJECTS2;                                    /* objects 2 (state 1) */
    for (uint16_t n = rd16(OBJECTS2_COUNT); n; n--) {
        r = next_live(r, sizeof(object2_record));
        if (GET(gun_object, r, state) != 1 || GET(gun_object, r, no_fire)) continue;
        target_box(GET(gun_object, r, x) - scroll + GET(gun_object, r, w), div30(AT(gun_object, r, y)) + GET(gun_object, r, h));
    }
    if (B2_GET(health))
        target(sar((int32_t)B2_GET(x), 10) - 0x2c0, sar((int32_t)B2_GET(y), 10) - 0x260);
    r = ENEMIES9;                                    /* class 9 */
    for (uint16_t n = rd16(ENEMIES9_COUNT); n; n--) {
        r = next_live(r, sizeof(enemy9_record));
        target_box((uint32_t)sar((int32_t)GET(enemy9_record, r, x), 15) - scroll + GET(enemy9_record, r, kind.w),
                   (uint32_t)sar((int32_t)GET(enemy9_record, r, y), 15) + GET(enemy9_record, r, kind.h));
    }
    r = OBJECTS3;                                    /* objects 3 (state 1) */
    for (uint16_t n = rd16(OBJECTS3_COUNT); n; n--) {
        r = next_live(r, sizeof(object3_record));
        if (GET(gun_object, r, state) != 1 || GET(gun_object, r, no_fire)) continue;
        target_box(GET(gun_object, r, x) - scroll + GET(gun_object, r, w), div30(AT(gun_object, r, y)) + GET(gun_object, r, h));
    }
    r = ENEMIES10;                                   /* class 10 */
    for (uint16_t n = rd16(ENEMIES10_COUNT); n; n--) {
        r = next_live(r, sizeof(enemy10_record));
        target_box(GET(enemy10_record, r, x) + GET(enemy10_record, r, course_x) - scroll + GET(enemy10_record, r, w),
                   GET(enemy10_record, r, y) + GET(enemy10_record, r, course_y) + GET(enemy10_record, r, h));
    }
    if (B3_GET(health) && !B3_GET(limbs[3].far_away))           /* the bosses */
        target(sar((int32_t)B3_GET(x), 10) - 0x2c0, sar((int32_t)B3_GET(y), 10) - 0x260);
    if (B4_GET(health) && !B4_GET(segments[7].behind))
        target((int32_t)(B4_GET(segments[7].x) << 5) - 0x2c0, (int32_t)(B4_GET(segments[7].y) << 5) - 0x260);
    if (B5_GET(health) && !B5_GET(behind))
        target((int32_t)(B5_GET(x) << 5) - 0x2c0, (int32_t)(B5_GET(y) << 5) - 0x260);
    if (FB_GET(outer.part.health) && FB_GET(outer.open) >= 0xf)
        target(sx(FB_GET(outer.part.x) - scroll + 0xca) << 5, sx(div30(FB_AT(outer.part.y)) - 0xa1u) << 5);
    if (FB_GET(dome.gun.age))
        target(sx(FB_GET(dome.gun.x) - scroll + 0x5e) << 5, sx(div30(FB_AT(dome.gun.y)) - 0x47u) << 5);
    r = FINAL_TURRETS;                               /* the final boss's parts */
    for (uint16_t n = FB_GET(turrets); n; n--) {
        do r += sizeof(final_gun); while (!GET(final_gun, r, age));
        if (!GET(final_gun, r, health)) continue;
        target(sx(GET(final_gun, r, x) - scroll + 0x2a) << 5, sx(div30(AT(final_gun, r, y)) - 0x24u) << 5);
    }
    if (FB_GET(core.part.health))
        target(sx(FB_GET(core.part.x) - scroll + 0x92) << 5, sx(div30(FB_AT(core.part.y)) - 0x6bu) << 5);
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
 * rate (`turn`) a frame, angles in 0..0x2d0); off the playfield it is freed;
 * else it moves by its speed (accelerating to 0x300; `turn` grows to
 * 0x2000) along its angle. Every other frame it leaves a trail (a freed
 * missile too, unless it was the last). On a target exactly at it the
 * missile neither turns nor is tested. */
static void missiles_step(void)
{
    const uint16_t n = rd16(MISSILES_COUNT);
    if (!n) return;
    wr16(G_LOOP_LEFT, n);
    find_targets();
    const uint32_t arena = rd32(G_ARENA_BASE);
    uint32_t m = MISSILES;
    do {
        m = next_live(m, sizeof(missile_record));
        SET(missile_record, m, age, (uint16_t)(GET(missile_record, m, age) + 1));
        bool move = false;
        const uint16_t targets = rd16(G_TARGET_COUNT);
        if (targets) {
            wr16(G_TARGETS_LEFT, targets);
            wr32(G_NEAREST, 0xffffffffu);
            uint32_t t = G_TARGETS;
            do {
                const int32_t dx = (int8_t)((uint16_t)(rd16(t) - GET(missile_record, m, x) + 0x80) >> 8);
                const int32_t dy = (int8_t)((uint16_t)(GET(missile_record, m, y) - rd16(t + 2) + 0x80) >> 8);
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
                const uint16_t to = lookup_signed(rd32(G_NEAREST));   /* the angle to it */
                const int16_t angle = (int16_t)GET(missile_record, m, angle);
                int16_t turn = (int16_t)(to - (uint16_t)angle);
                if (turn > 0x168) turn = (int16_t)(turn - 0x2d0);
                else if (turn < -0x168) turn = (int16_t)(turn + 0x2d0);
                const int16_t rate = rd8(AT(missile_record, m, turn) + 1);
                if (turn > rate) turn = rate;
                else if (turn < -rate) turn = (int16_t)-rate;
                int16_t a = (int16_t)(turn + angle);
                if (a >= 0x2d0) a = (int16_t)(a - 0x2d0);
                else if (a < 0) a = (int16_t)(a + 0x2d0);
                SET(missile_record, m, angle, (uint16_t)a);
            }
        }
        if (!move) {
            const int16_t x = (int16_t)GET(missile_record, m, x), y = (int16_t)GET(missile_record, m, y);
            if (x <= -0x580 || x >= 0x5000 || y <= -0x4c0 || y >= 0x3200) {
                SET(missile_record, m, age, 0);
                const uint16_t left = (uint16_t)(rd16(MISSILES_COUNT) - 1);
                wr16(MISSILES_COUNT, left);
                if (!left) return;
            } else {
                move = true;
            }
        }
        if (move) {
            const uint32_t sc = GET(missile_record, m, angle) * 4u + arena;
            const uint32_t speed = AT(missile_record, m, speed);
            const uint16_t up = (uint16_t)((uint32_t)(s16(speed) * s16(sc + G_SINES)) >> 16);
            SET(missile_record, m, y, (uint16_t)(GET(missile_record, m, y) - up));
            const uint16_t across = (uint16_t)((uint32_t)(s16(speed) * s16(sc + G_SINES + 2)) >> 16);
            SET(missile_record, m, x, (uint16_t)(GET(missile_record, m, x) + across));
            if (GET(missile_record, m, turn) != 0x2000) {
                const uint16_t v = (uint16_t)(GET(missile_record, m, turn) + 0x40);
                SET(missile_record, m, turn, v > 0x2000 ? 0x2000 : v);
            }
            if (GET(missile_record, m, speed) != 0x300) {
                const uint16_t v = (uint16_t)(GET(missile_record, m, speed) + 0xc);
                SET(missile_record, m, speed, v > 0x300 ? 0x300 : v);
            }
        }
        if (!(rd32(G_GAME_TIME) & 1)) {
            const uint32_t s = free_slot200();
            if (s) {
                const uint32_t sc = GET(missile_record, m, angle) * 4u + arena;
                const uint32_t ox = (uint32_t)((s16(sc + G_SINES) * 0x500) >> 16);
                const uint32_t oy = (uint32_t)((s16(sc + G_SINES + 2) * -0x600) >> 16);
                const int16_t ty = (int16_t)(sx(ox + GET(missile_record, m, y) - 0xff40u) >> 5);
                const uint16_t tx = (uint16_t)(sx(oy + GET(missile_record, m, x) - 0xff40u) >> 6);
                slot_shot(s, G_TRAIL_SPRITE, tx, (uint16_t)(ty * 0x1e), 8);
            }
        }
        wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
    } while (rd16(G_LOOP_LEFT));
}

/* ---- the satellites (0x41ada2) ---------------------------------------------------- */

#define G_SAT_PLAYER    0x4b0d84u   /* dwords by the record's player offset (+0x16, 0 or 4): */
#define G_SAT_CONTROLS  0x4b0d8cu   /* its ship type, its fire control, its placing handler */
#define G_SAT_PLACE     0x4b0d94u   /* (puts the record at its ship) and its flag */
#define G_SAT_FLAG      0x4b0d9cu
#define G_SAT_RADII     0x1dfe2bu   /* in the arena: the circle's radius by phase (+2) */

/* Each satellite circles its centre at the radius of its
 * phase, its angle turning by 0x10 and its frame by 2; its phase
 * grows by 2 to 0xc8, when it is freed, as it is off the screen. Ship 6's
 * own, while fire is held and they have over 0x64 frames left, count `turn`
 * down; at phase 0x28 or less, the one whose turn it is (its life - 1 =
 * `turn`) goes back to the ship, and at 0x28 stays there and sets its flag. */
static void satellites_step(void)
{
    const uint16_t n = rd16(SATELLITES_COUNT);
    if (!n) return;
    wr16(G_LOOP_LEFT, n);
    const uint32_t arena = rd32(G_ARENA_BASE);
    uint32_t e = SATELLITES;
    do {
        e = next_live(e, sizeof(satellite_record));
        uint16_t phase = GET(satellite_record, e, phase);
        const int32_t radius = (int16_t)rd16(phase + arena + G_SAT_RADII);
        const uint32_t sc = GET(satellite_record, e, angle) + G_SINES + arena;
        uint16_t y = (uint16_t)(GET(satellite_record, e, centre_y) - (uint16_t)((uint32_t)(s16(sc) * radius) >> 16));
        uint16_t x = (uint16_t)((uint16_t)((uint32_t)(s16(sc + 2) * radius) >> 16) + GET(satellite_record, e, centre_x));
        uint8_t flag = 0;
        const uint16_t life = (uint16_t)(GET(satellite_record, e, life) - 1);
        const uint32_t who = GET(satellite_record, e, owner);
        bool placed = false, test = true;
        if (rd8(rd32(who + G_SAT_PLAYER)) == 6 && life > 0x64 && (rd16(rd32(who + G_SAT_CONTROLS)) & 1)) {
            SET(satellite_record, e, turn, (uint16_t)(GET(satellite_record, e, turn) - 1));
            if ((int16_t)phase <= 0x28 && life == GET(satellite_record, e, turn)) {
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
            wr8(rd32(GET(satellite_record, e, owner) + G_SAT_FLAG), flag);
            SET(satellite_record, e, life, life);
            SET(satellite_record, e, x, x);
            SET(satellite_record, e, y, y);
            if (phase == 0xc8) freed = true;
        }
        if (freed) {
            SET(satellite_record, e, life, 0);
            const uint16_t left = (uint16_t)(rd16(SATELLITES_COUNT) - 1);
            wr16(SATELLITES_COUNT, left);
            if (!left) return;
        } else {
            SET(satellite_record, e, phase, phase);
            uint32_t angle = GET(satellite_record, e, angle) - 0x10;
            if ((int32_t)angle < 0) angle += 0xb40;
            SET(satellite_record, e, angle, angle);
            const uint32_t frame = GET(satellite_record, e, frame) + 2;
            SET(satellite_record, e, frame, frame == 0x24 ? 0 : frame);
        }
        wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
    } while (rd16(G_LOOP_LEFT));
}

/* The placing handlers (G_SAT_PLACE, by player): 0x41aec5 for player 1's
 * ship (its position at player 1's `x`), 0x41aee4 for player 2's (player 2's `x`); the
 * satellite at EDI goes to the ship's position + (4, 0xc). */
static void satellite_place(uint32_t ship)
{
    WR_REG(R_EBX, 2, add16(rd16(ship), 4));
    SET(satellite_record, EDI, centre_x, (uint16_t)EBX);
    WR_REG(R_EBX, 2, add16(rd16(ship + 2), 0xc));
    SET(satellite_record, EDI, centre_y, (uint16_t)EBX);
    x86_ret();
}
HAND_FN(41aec5) { satellite_place(PL_AT(0, x)); }
HAND_FN(41aee4) { satellite_place(PL_AT(1, x)); }

/* ---- each player's weapon (0x418443, 0x4184b1) ------------------------------------ */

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
    if (PL_GET(p, ship_type) != 8) return;
    if (!rd32(g)) {
        if (PL_GET(p, sphere_wait)) { /* 0x4194c0 */
            cue(0x4bbcb2u);
            sound(0x447379, 0x3b6);
            DIFF_POISON(R_ECX, 4);                 /* the volume, left in ECX */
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
    const uint16_t timer = PL_GET(p, fire_cooldown);
    if (timer) PL_SET(p, fire_cooldown, (uint16_t)(timer - 1));
    const uint32_t handler = rd32(PL_GET(p, ship_type) * 4u + G_FIRE_HANDLERS + 0x28 * p);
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
    step_entries_a();
    bombs_step();
    step_entries24();
    step_entries_b();
    missiles_step();
    clear_finished_a();
    step_entries14();
    step_entries_c();
    satellites_step();
    clear_finished_b();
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
 * sound cue if `cue_ret` (the original cue's return address) is set. Sprites
 * are arena offsets. */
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
        cue(0x4bc67du);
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
    WR_REG(R_EDX, 4, (uint32_t)((int32_t)(int16_t)PL_GET(p, x) >> 1));
    WR_REG(R_EBX, 4, (uint32_t)((int32_t)(int16_t)PL_GET(p, y) >> 1));
    core_callind(frame, ret);
}

/* 0x418b08 / 0x418c7e: a firing beam uses an energy point every 0x8c frames. */
static void beam_drain(unsigned p)
{
    const uint32_t d = G_GAUGES + 0xc * p + 8;
    wr32(d, rd32(d) - 1);
    if ((int32_t)rd32(d) > 0) return;
    wr32(d, 0x8c);
    const uint32_t energy = PL_AT(p, energy);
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
            cue(0x4bc646u);
        }
        wr32(g + 4, rd32(g + 4) + 0x200);
        if (gauge & 1) return;
        wr32(G_DISC_COLOURS, rd32(G_BEAM_COLOURS + (gauge >> 1) * 4));
        const int32_t size = (int32_t)rd32(g + 4);
        const uint32_t r = (uint32_t)((int32_t)((uint32_t)size * 0xd5 + 0x8000) >> 16);
        wr32(G_DISC_SCALE, (uint32_t)((int32_t)((uint32_t)size + 0x80) >> 8));
        wr32(G_DISC_X, (uint32_t)(((int32_t)(int16_t)PL_GET(p, x) >> 1) + 0x10));
        render_disc(r, (uint32_t)(((int32_t)(int16_t)PL_GET(p, y) >> 1) + 2));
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
            sound(0x4473a3, 0);
        } else {
            sound_stop(9);
        }
    }
    entry_regs_restore(&saved);
    x86_ret();
}
