/*
 * The ships' fire handlers (stage C, docs/plan.md), in plain C. Each entry
 * of the handler table (0x4b0894: player 1's by ship type, then player 2's)
 * is HAND_STATE in replaced.h; Player_Weapons (weapons.c) calls them
 * through the table. Player 2's handlers are player 1's on its fields
 * (+PLAYER_STRIDE), its fire control and Player2_CanFire; both players'
 * shots are made by the same spawners, which mark each shot with its
 * player (0x46ff80: 0 or 4). The sounds are the shared helpers' (sound.c). The entries
 * leave the registers as they found them.
 *
 * Player1_CanFire / Player2_CanFire (0x41851f, 0x418559) return past their
 * caller when the ship may not fire; here they are a test.
 */
#include "core.h"

#define G_SHOT_OWNER    0x46ff80u   /* dword: the player the new shots are from (0 or 4) */
#define G_FIRE_CONTROL  0x55c990u   /* words, 0x18 apart: the players' fire controls (2-bit history) */

static uint16_t pw(unsigned p, uint32_t f) { return rd16(player_field(p, f)); }
static void pw_set(unsigned p, uint32_t f, uint16_t v) { wr16(player_field(p, f), v); }
static uint16_t fire(unsigned p) { return rd16(G_FIRE_CONTROL + 0x18 * p); }
static void owner(unsigned p) { wr32(G_SHOT_OWNER, 4 * p); }

/* The next free record from `at` (a zero word, or dword): no bound, as the original. */
static uint32_t free16(uint32_t at, uint32_t stride) { do at += stride; while (rd16(at)); return at; }
static uint32_t free32(uint32_t at, uint32_t stride) { do at += stride; while (rd32(at)); return at; }

/* A sound cue (Core_AddEntry8) as the original makes it: EBX = id (left set),
 * ECX = 0 (restored). */
static void cue(uint32_t id)
{
    cue_add(id, 0);
    DIFF_POISON(R_EBX, 4);
}

/* A sound helper with its volume (the original's ECX, left set). */
static void sound_at(uint32_t helper, uint32_t volume)
{
    sound(helper, volume);
    DIFF_POISON(R_ECX, 4);
}

/* Player1_CanFire / Player2_CanFire: the main weapon fires when its
 * cooldown is out and fire is held (the cooldown starts at `delay`); a
 * release while it runs cuts it to `release`. */
static bool can_fire(unsigned p, uint16_t delay, uint16_t release)
{
    if (!PL_GET(p, fire_cooldown)) {
        if (!(fire(p) & 1)) return false;
        PL_SET(p, fire_cooldown, delay);
        return true;
    }
    if (fire(p) == 2 && PL_GET(p, fire_cooldown) >= release) PL_SET(p, fire_cooldown, release);
    return false;
}

/* 0x4194c0: no fire while the sphere waits: a sound instead. */
static bool sphere_refuses(unsigned p)
{
    if (!PL_GET(p, sphere_wait)) return false;
    cue(0x4bbcb2u);
    sound_at(0x447379, 0x3b6);
    return true;
}

/* A counter word that must run out first: false while it does. */
static bool waited(unsigned p, uint32_t f)
{
    const uint16_t left = pw(p, f);
    if (!left) return true;
    pw_set(p, f, (uint16_t)(left - 1));
    return false;
}

/* ---- the main ship (types 0 and 4) ---------------------------------------------- */

/* 0x41951b: `n` shots (the gun's power) from (x, y), each at the next of its
 * offsets (from 0x4b08ea, 0x4b08ee or 0x4b08f6, adding up), into the list at
 * 0x51db34 (at most 0x3c). */
static void spawn_main(uint16_t x, uint16_t y, uint32_t n)
{
    sound_at(0x4471ce, (n - 1) * 0x19 + 0x339);
    uint32_t e = GUN_SHOTS;
    uint32_t off = n == 1 ? 0x4b08eau : n == 2 ? 0x4b08eeu : 0x4b08f6u;
    do {
        if (rd16(GUN_SHOTS_COUNT) == GUN_SHOTS_MAX) return;
        e = free16(e, sizeof(shot_record));
        x = (uint16_t)(x + rd16(off));
        y = (uint16_t)(y + rd16(off + 2));
        SET(shot_record, e, y, y);
        SET(shot_record, e, x, x);
        SET(shot_record, e, frame, 0x14);
        SET(shot_record, e, owner, rd32(G_SHOT_OWNER));
        off += 4;
        wr16(GUN_SHOTS_COUNT, (uint16_t)(rd16(GUN_SHOTS_COUNT) + 1));
    } while (--n);
}

/* 0x419481 / 0x4194dc: the main gun. */
static void main_gun(unsigned p)
{
    if (!can_fire(p, rd16(0x4b08e6u), rd16(0x4b08e8u))) return;
    if (sphere_refuses(p)) return;
    owner(p);
    spawn_main(PL_GET(p, x), PL_GET(p, y), PL_GET(p, weapon));
}

/* 0x41978d: the second weapon's bombs (level 1: one, else two), from the
 * list of their records at 0x4b0948 by level, into the list at 0x51ddea (at
 * most 0x10). */
static void spawn_second(uint16_t x, uint16_t y, uint32_t level)
{
    sound_at(0x4471f8, level * 0x14 + 0x352);
    uint32_t n;
    if (level <= 1) { x = (uint16_t)(x + 0x18); y = (uint16_t)(y + 8); n = 1; }
    else { x = (uint16_t)(x + 0x10); y = (uint16_t)(y + 0x12); n = 2; }
    y = (uint16_t)(y << 5);
    uint32_t frame = 0, e = BOMBS;
    do {
        if (rd16(BOMBS_COUNT) == BOMBS_MAX) return;
        e = free16(e, sizeof(bomb_record));
        SET(bomb_record, e, live, 1);
        SET(bomb_record, e, x, x);
        SET(bomb_record, e, y, y);
        x = (uint16_t)(x + 0x10);
        const uint32_t from = rd32(level * 4 + 0x4b0948u);
        for (uint32_t i = 0; i < 0x18; i += 4) wr32(e + 6 + i, rd32(from + i));
        SET(bomb_record, e, frame, frame);
        SET(bomb_record, e, owner, rd32(G_SHOT_OWNER));
        frame += 8;
        wr16(BOMBS_COUNT, (uint16_t)(rd16(BOMBS_COUNT) + 1));
    } while (--n);
}

/* 0x419687 / 0x41970a: the second weapon fires when its delay is out and
 * fire is held, or, while it runs, when fire is pressed again after its
 * hold timer (0x11 frames) ran out; pressed sooner, the hold starts again. */
static void second_gun(unsigned p)
{
    const uint32_t left = PL_AT(p, weapon2_cooldown), hold = PL_AT(p, weapon2_hold);
    if (rd8(left)) {
        wr8(left, (uint8_t)(rd8(left) - 1));
        const uint8_t held = rd8(hold);
        if (held) wr8(hold, (uint8_t)(held - 1));
        if (fire(p) != 1) return;
        if (held) { wr8(hold, 0x11); return; }
    } else if (!(fire(p) & 1)) {
        return;
    }
    if (PL_GET(p, sphere_wait)) return;
    wr8(left, PL_GET(p, weapon2_delay));
    wr8(hold, 0x11);
    owner(p);
    spawn_second(PL_GET(p, x), PL_GET(p, y), rd32(PL_AT(p, weapon2)));
}

/* ---- the special ships ------------------------------------------------------------ */

/* 0x4198fb: ALPHA's six shots (16.16 positions, each at the next of the
 * offsets at 0x4b0a18, adding up, with its speeds) into the list at
 * 0x51e058 (at most 0x24); a sound. */
static void spawn_ship1(int32_t x, int32_t y)
{
    sound(0x447222, 0);
    uint32_t px = (uint32_t)(x + 8) << 16, py = (uint32_t)(y + 0x22) << 16;
    uint32_t from = 0x4b0a18u, e = SHIP1_SHOTS;
    for (int n = 6; n; n--) {
        if (rd16(SHIP1_SHOTS_COUNT) == SHIP1_SHOTS_MAX) break;
        e = free32(e, sizeof(ship1_record));
        px += rd32(from);
        py += rd32(from + 4);
        SET(ship1_record, e, y, py);
        SET(ship1_record, e, x, px);
        SET(ship1_record, e, dy, rd32(from + 0xc));
        SET(ship1_record, e, dx, rd32(from + 8));
        wr32(AT(ship1_record, e, picture), rd32(from + 0x10));
        SET(ship1_record, e, owner, rd32(G_SHOT_OWNER));
        from += 0x14;
        wr16(SHIP1_SHOTS_COUNT, (uint16_t)(rd16(SHIP1_SHOTS_COUNT) + 1));
    }
    cue(0x4bc4c5u);
}

/* 0x419881 / 0x4198be: ship 1. */
static void ship1_gun(unsigned p)
{
    if (!can_fire(p, rd16(0x4b0a12u), rd16(0x4b0a14u))) return;
    if (sphere_refuses(p)) return;
    owner(p);
    spawn_ship1((int16_t)PL_GET(p, x), (int16_t)PL_GET(p, y));
}

/* 0x419a51: ship 2's shot from the gun `gun` (its offset across at
 * 0x4b0aa6), into the list at 0x51e3c4 (at most 0x14); a sound. */
static void spawn_ship2(uint16_t x, uint16_t y, uint32_t gun)
{
    sound(0x447250, 0);
    if (rd16(SHIP2_SHOTS_COUNT) != SHIP2_SHOTS_MAX) {
        x = (uint16_t)(x + rd16(gun + 0x4b0aa6u));
        y = (uint16_t)(y + 0x3c);
        const uint32_t e = free16(SHIP2_SHOTS, sizeof(shot_record));
        SET(shot_record, e, y, y);
        SET(shot_record, e, x, x);
        SET(shot_record, e, frame, 0);
        SET(shot_record, e, owner, rd32(G_SHOT_OWNER));
        wr16(SHIP2_SHOTS_COUNT, (uint16_t)(rd16(SHIP2_SHOTS_COUNT) + 1));
    }
    cue(0x4bc4deu);
}

/* 0x4199ad / 0x4199ff: ship 2's guns, in turn. */
static void ship2_gun(unsigned p)
{
    if (!can_fire(p, rd16(0x4b0aa2u), rd16(0x4b0aa4u))) return;
    if (sphere_refuses(p)) return;
    uint32_t gun = PL_GET(p, spread) + 2;
    if (gun == 8) gun = 0;
    PL_SET(p, spread, gun);
    owner(p);
    spawn_ship2(PL_GET(p, x), PL_GET(p, y), gun);
}

/* 0x41a8cf: six homing missiles (angles from 0x4b0bb2) into their list (at
 * most 0x24). */
static void spawn_missiles(uint16_t x, uint16_t y)
{
    sound(0x447274, 0);
    const uint16_t mx = (uint16_t)((x + 8) << 5), my = (uint16_t)((y + 0xe) << 5);
    uint32_t angle = 0x4b0bb2u, e = MISSILES;
    for (int n = 6; n; n--) {
        if (rd16(MISSILES_COUNT) == MISSILES_MAX) break;
        e = free16(e, sizeof(missile_record));
        SET(missile_record, e, age, 1);
        SET(missile_record, e, x, mx);
        SET(missile_record, e, y, my);
        SET(missile_record, e, angle, rd16(angle));
        SET(missile_record, e, turn, 0x200);
        SET(missile_record, e, speed, 0x100);
        SET(missile_record, e, owner, rd32(G_SHOT_OWNER));
        angle += 2;
        wr16(MISSILES_COUNT, (uint16_t)(rd16(MISSILES_COUNT) + 1));
    }
}

/* 0x41a82f / 0x41a87f: ship 2's missiles, every 0x7d frames while fire is held. */
static void ship2_missiles(unsigned p)
{
    if (!waited(p, PL_AT(0, launcher))) return;
    if (!(fire(p) & 1)) return;
    if (PL_GET(p, sphere_wait)) return;
    PL_SET(p, launcher, 0x7d);
    owner(p);
    spawn_missiles(PL_GET(p, x), PL_GET(p, y));
}

/* 0x41aa00: ship 3's seven shots, each at the next offset (0x4b0c66),
 * into the list at 0x51e6f4 (at most 0x8c); a sound. */
static void spawn_ship3(uint16_t x, uint16_t y)
{
    sound(0x4472a2, 0);
    x = (uint16_t)(x - 0x36);
    y = (uint16_t)(y + 0x42);
    uint32_t off = 0x4b0c66u, e = SHIP3_SHOTS;
    for (int n = 7; n; n--) {
        if (rd16(SHIP3_SHOTS_COUNT) == SHIP3_SHOTS_MAX) break;
        e = free16(e, sizeof(shot_record));
        SET(shot_record, e, y, y);
        SET(shot_record, e, x, x);
        SET(shot_record, e, frame, 0x10);
        x = (uint16_t)(x + rd16(off));
        y = (uint16_t)(y + rd16(off + 2));
        SET(shot_record, e, owner, rd32(G_SHOT_OWNER));
        off += 4;
        wr16(SHIP3_SHOTS_COUNT, (uint16_t)(rd16(SHIP3_SHOTS_COUNT) + 1));
    }
    cue(0x4bc4ebu);
}

/* 0x41a988 / 0x41a9c4: ship 3. */
static void ship3_gun(unsigned p)
{
    if (!can_fire(p, rd16(0x4b0c62u), rd16(0x4b0c64u))) return;
    if (sphere_refuses(p)) return;
    owner(p);
    spawn_ship3(PL_GET(p, x), PL_GET(p, y));
}

/* 0x41ab4e: ship 5's beam segment into the list at 0x51ed82 (at most
 * 0x1e); a sound every fourth frame. */
static void spawn_ship5(uint16_t x, uint16_t y)
{
    sound(0x4472f0, 0);
    if (rd16(BEAMS_COUNT) != BEAMS_MAX) {
        wr16(BEAMS_COUNT, (uint16_t)(rd16(BEAMS_COUNT) + 1));
        const uint32_t e = free16(BEAMS, sizeof(beam_record));
        SET(beam_record, e, y, (uint16_t)(y + 0x26));
        SET(beam_record, e, x, (uint16_t)(x + 0x10));
        SET(beam_record, e, start, 8);
        SET(beam_record, e, flicker, 0);
        SET(beam_record, e, age, 1);
        SET(beam_record, e, owner, rd32(G_SHOT_OWNER));
    }
    if (!(rd32(G_GAME_TIME) & 3)) cue(0x4bc4f8u);
}

/* 0x41aad6 / 0x41ab12: ship 5. */
static void ship5_gun(unsigned p)
{
    if (!can_fire(p, rd16(0x4b0c96u), rd16(0x4b0c98u))) return;
    if (sphere_refuses(p)) return;
    owner(p);
    spawn_ship5(PL_GET(p, x), PL_GET(p, y));
}

/* 0x41ad69: ship 6's charge shot of strength `level` (its record of 0x20
 * bytes from 0x4b0cb0, moved to the ship) into the list at 0x51ef10. */
static void spawn_ship6(uint16_t x, uint16_t y, uint32_t level)
{
    sound_at(0x4472c6, level * 0x32 + 0x352);
    wr16(CHARGES_COUNT, (uint16_t)(rd16(CHARGES_COUNT) + 1));
    const uint32_t e = free16(CHARGES, sizeof(charge_record));
    for (uint32_t i = 0; i < 0x20; i += 4) wr32(e + i, rd32(0x4b0cb0u + level * 0x20 + i));
    SET(charge_record, e, x, (uint16_t)(GET(charge_record, e, x) + x));
    SET(charge_record, e, y, (uint16_t)(GET(charge_record, e, y) + y));
    SET(charge_record, e, owner, rd32(G_SHOT_OWNER));
}

/* 0x41abf7 / 0x41acb0: ship 6 charges while fire is held and shoots on its
 * release (strength: the charge / 0x4b0caa, at most 3), with a sound by
 * strength; the disc starts again; at most 0xc shots. */
static void ship6_charge(unsigned p)
{
    if (!waited(p, PL_AT(0, charge_wait))) return;
    if (rd16(CHARGES_COUNT) == CHARGES_MAX) return;
    if (fire(p) & 1) PL_SET(p, charge, (uint16_t)(PL_GET(p, charge) + 1));
    if (fire(p) != 2 || !PL_GET(p, charge)) return;
    if (sphere_refuses(p)) return;
    PL_SET(p, charge_wait, 0xa);
    wr16(0x4b0cacu + 2 * p, 0x400);
    const uint16_t charge = PL_GET(p, charge);
    PL_SET(p, charge, 0);
    const uint16_t rate = rd16(0x4b0caau);
    if (!rate) rt_divide_error();
    uint32_t level = charge / rate;
    if (level >= 3) level = 3;
    cue(rd32(level * 4 + 0x4bc53bu));
    owner(p);
    spawn_ship6(PL_GET(p, x), PL_GET(p, y), level);
}

/* 0x41afc7: four satellites around (x, y), a quarter turn apart, into
 * their list (at most 0x18). */
static void spawn_satellites(uint16_t x, uint16_t y)
{
    sound(0x447327, 0);
    uint32_t angle = 0, e = SATELLITES;
    for (int n = 4; n; n--) {
        if (rd16(SATELLITES_COUNT) == SATELLITES_MAX) break;
        e = free16(e, sizeof(satellite_record));
        SET(satellite_record, e, life, 0xbb8);
        SET(satellite_record, e, turn, 0xbb8);
        SET(satellite_record, e, phase, 0);
        SET(satellite_record, e, angle, angle);
        SET(satellite_record, e, frame, 0);
        SET(satellite_record, e, centre_x, x);
        SET(satellite_record, e, centre_y, y);
        SET(satellite_record, e, owner, rd32(G_SHOT_OWNER));
        angle += 0x2d0;
        wr16(SATELLITES_COUNT, (uint16_t)(rd16(SATELLITES_COUNT) + 1));
    }
}

/* 0x41af03 / 0x41af65: ship 6's satellites, every 0x50 frames while fire
 * is held, unless one has gone back to the ship. */
static void ship6_satellites(unsigned p)
{
    if (!waited(p, PL_AT(0, sat_wait))) return;
    if (!(fire(p) & 1)) return;
    if (PL_GET(p, sphere_wait)) return;
    if (PL_GET(p, sat_back) == 1) return;
    PL_SET(p, sat_wait, 0x50);
    owner(p);
    spawn_satellites((uint16_t)(PL_GET(p, x) + 4), (uint16_t)(PL_GET(p, y) + 0xc));
}

/* 0x41b123: ship 7's wave into the list at 0x51f346 (at most 6), its x on
 * the playfield; a sound placed by its x on the screen. */
static void spawn_ship7(uint16_t x, uint16_t y)
{
    if (rd16(SHIP7_WAVES_COUNT) == 6) return;
    const uint32_t e = free16(SHIP7_WAVES, sizeof(wave_record));
    x = (uint16_t)(x + 0x14);
    SET(wave_record, e, life, 0x82);
    SET(wave_record, e, x, (uint16_t)(x + rd16(G_SCROLL_X)));
    SET(wave_record, e, y, (uint16_t)(y + 0x1e));
    SET(wave_record, e, frame, 0);
    SET(wave_record, e, owner, rd32(G_SHOT_OWNER));
    wr16(SHIP7_WAVES_COUNT, (uint16_t)(rd16(SHIP7_WAVES_COUNT) + 1));
    sound(0x447670, (uint32_t)(int32_t)(int16_t)x);
    DIFF_POISON(R_EAX, 4);                         /* the pan, left in EAX */
}

/* 0x41b083 / 0x41b0d3: ship 7, every 0x64 frames while fire is held. */
static void ship7_gun(unsigned p)
{
    if (!waited(p, PL_AT(0, wave_wait))) return;
    if (!(fire(p) & 1)) return;
    if (sphere_refuses(p)) return;
    PL_SET(p, wave_wait, 0x64);
    owner(p);
    spawn_ship7(PL_GET(p, x), PL_GET(p, y));
}

/* Bomb_Spawn (0x41b337): a mega bomb (at most 2) into the list at 0x51f39c. */
static void spawn_bomb(uint16_t x, uint16_t y)
{
    if (rd16(MEGABOMBS_COUNT) == 2) return;
    sound(0x4473c7, 0);
    const uint32_t e = free32(MEGABOMBS, sizeof(megabomb_record));
    SET(megabomb_record, e, frame, 1);
    SET(megabomb_record, e, x, (uint16_t)((int16_t)(uint16_t)(x + 0x20) >> 1));
    SET(megabomb_record, e, y, (uint16_t)(y + 0x438));
    SET(megabomb_record, e, owner, rd32(G_SHOT_OWNER));
    wr16(MEGABOMBS_COUNT, (uint16_t)(rd16(MEGABOMBS_COUNT) + 1));
}

/* Raiden_Fire (0x41b28f) / 0x41b2e3: a mega bomb every 0x8c frames while
 * fire is held; it empties the energy and the ship flashes. */
static void raiden_bomb(unsigned p)
{
    if (!waited(p, PL_AT(0, bomb_wait))) return;
    if (!(fire(p) & 1)) return;
    PL_SET(p, bomb_wait, 0x8c);
    PL_SET(p, energy, 0);
    PL_SET(p, flashing, 0x10);
    owner(p);
    spawn_bomb(PL_GET(p, x), (uint16_t)(PL_GET(p, y) * 0x1e));
}

/* ---- the table's entries ------------------------------------------------------------ */

#define FIRE_ENTRY(addr, body)                                              \
    HAND_FN(addr)                                                           \
    {                                                                       \
        const entry_regs saved = entry_regs_save();                         \
        body;                                                               \
        entry_regs_restore(&saved);                                         \
        x86_ret();                                                          \
    }

FIRE_ENTRY(418471, main_gun(0); second_gun(0))             /* types 0 and 4 */
FIRE_ENTRY(4184df, main_gun(1); second_gun(1))
FIRE_ENTRY(41847c, ship1_gun(0))
FIRE_ENTRY(4184ea, ship1_gun(1))
FIRE_ENTRY(418482, ship2_gun(0); ship2_missiles(0))
FIRE_ENTRY(4184f0, ship2_gun(1); ship2_missiles(1))
FIRE_ENTRY(41848d, ship3_gun(0))
FIRE_ENTRY(4184fb, ship3_gun(1))
FIRE_ENTRY(418493, ship5_gun(0))
FIRE_ENTRY(418501, ship5_gun(1))
FIRE_ENTRY(418499, ship6_charge(0); ship6_satellites(0))
FIRE_ENTRY(418507, ship6_charge(1); ship6_satellites(1))
FIRE_ENTRY(4184a4, ship7_gun(0))
FIRE_ENTRY(418512, ship7_gun(1))
FIRE_ENTRY(4184ab, raiden_bomb(0))
FIRE_ENTRY(418519, raiden_bomb(1))
