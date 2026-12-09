/*
 * The ships' fire handlers (stage C, docs/plan.md), in plain C. Each entry
 * of the handler table (0x4b0894: player 1's by ship type, then player 2's)
 * is HAND_STATE in replaced.h; Player_Weapons (weapons.c) calls them
 * through the table. Player 2's handlers are player 1's on its fields
 * (+PLAYER_STRIDE), its fire control and Player2_CanFire; both players'
 * shots are made by the same spawners, which mark each shot with its
 * player (0x46ff80: 0 or 4). The sounds stay register-level. The entries
 * leave the registers as they found them.
 *
 * Player1_CanFire / Player2_CanFire (0x41851f, 0x418559) return past their
 * caller when the ship may not fire; here they are a test.
 */
#include "core.h"

#define G_SHOT_OWNER    0x46ff80u   /* dword: the player the new shots are from (0 or 4) */
#define G_FIRE_CONTROL  0x55c990u   /* words, 0x18 apart: the players' fire controls (2-bit history) */
#define P1_COOLDOWN     0x470058u   /* word: frames until the main weapon may fire (P1_FIRE_COOLDOWN) */
#define P1_GUN          0x47005au   /* byte: the main weapon's power (P1_WEAPON) */
#define P1_GUN2         0x47005cu   /* dword: the second weapon's level (P1_WEAPON2, read as a dword) */
#define P1_GUN2_DELAY   0x470060u   /* bytes: its delay, frames to its next shot and a hold timer */
#define P1_GUN2_LEFT    0x470061u
#define P1_GUN2_HOLD    0x470062u
#define P1_SPREAD       0x470064u   /* dword: ship 2's next gun (0, 2, 4, 6) */
#define P1_LAUNCHER     0x470068u   /* word: frames until ship 2's missiles may fire */
#define P1_CHARGE_WAIT  0x47007cu   /* words: ship 6's wait after a charge and its charge */
#define P1_CHARGE       0x47007eu
#define P1_SAT_WAIT     0x470080u   /* word: frames until ship 6's satellites may launch */
#define P1_SAT_BACK     0x470082u   /* byte: one has gone back to the ship */
#define P1_WAVE_WAIT    0x470084u   /* word: ship 7's */
#define P1_BOMB_WAIT    0x470086u   /* word: RAIDEN's */
#define P1_SPHERE_WAIT  0x4700ccu   /* dword: the sphere's wait (the ship may not fire) */
#define P1_FLASHING     0x4700a8u

static uint16_t pw(unsigned p, uint32_t f) { return rd16(player_field(p, f)); }
static void pw_set(unsigned p, uint32_t f, uint16_t v) { wr16(player_field(p, f), v); }
static uint16_t fire(unsigned p) { return rd16(G_FIRE_CONTROL + 0x18 * p); }
static void owner(unsigned p) { wr32(G_SHOT_OWNER, 4 * p); }

/* The next free record from `at` (a zero word, or dword): no bound, as the original. */
static uint32_t free16(uint32_t at, uint32_t stride) { do at += stride; while (rd16(at)); return at; }
static uint32_t free32(uint32_t at, uint32_t stride) { do at += stride; while (rd32(at)); return at; }

/* Core_AddEntry8 (a sound cue), as the original calls it (ECX kept). */
static void cue(uint32_t id, uint32_t ret)
{
    const uint32_t ecx = ECX;
    WR_REG(R_EBX, 4, id);
    WR_REG(R_ECX, 4, 0);
    core_call(f_4137f4, ret);
    WR_REG(R_ECX, 4, ecx);
}

/* A sound helper that picks its sound from ECX. */
static void sound(rt_func fn, uint32_t ecx, uint32_t ret)
{
    WR_REG(R_ECX, 4, ecx);
    core_call(fn, ret);
}

/* Player1_CanFire / Player2_CanFire: the main weapon fires when its
 * cooldown is out and fire is held (the cooldown starts at `delay`); a
 * release while it runs cuts it to `release`. */
static bool can_fire(unsigned p, uint16_t delay, uint16_t release)
{
    if (!pw(p, P1_COOLDOWN)) {
        if (!(fire(p) & 1)) return false;
        pw_set(p, P1_COOLDOWN, delay);
        return true;
    }
    if (fire(p) == 2 && pw(p, P1_COOLDOWN) >= release) pw_set(p, P1_COOLDOWN, release);
    return false;
}

/* 0x4194c0: no fire while the sphere waits: a sound instead. */
static bool sphere_refuses(unsigned p)
{
    if (!rd32(player_field(p, P1_SPHERE_WAIT))) return false;
    cue(0x4bbcb2u, 0x4194d0u);
    sound(f_447379, 0x3b6, 0x4194dbu);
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
    sound(f_4471ce, (n - 1) * 0x19 + 0x339, 0x41952cu);
    uint32_t e = 0x51db34u;
    uint32_t off = n == 1 ? 0x4b08eau : n == 2 ? 0x4b08eeu : 0x4b08f6u;
    do {
        if (rd16(0x4b08e4u) == 0x3c) return;
        e = free16(e, 0xc);
        x = (uint16_t)(x + rd16(off));
        y = (uint16_t)(y + rd16(off + 2));
        wr16(e, y);
        wr16(e + 2, x);
        wr32(e + 4, 0x14);
        wr32(e + 8, rd32(G_SHOT_OWNER));
        off += 4;
        wr16(0x4b08e4u, (uint16_t)(rd16(0x4b08e4u) + 1));
    } while (--n);
}

/* 0x419481 / 0x4194dc: the main gun. */
static void main_gun(unsigned p)
{
    if (!can_fire(p, rd16(0x4b08e6u), rd16(0x4b08e8u))) return;
    if (sphere_refuses(p)) return;
    owner(p);
    spawn_main(pw(p, P1_X), pw(p, P1_Y), rd8(player_field(p, P1_GUN)));
}

/* 0x41978d: the second weapon's bombs (level 1: one, else two), from the
 * list of their records at 0x4b0948 by level, into the list at 0x51ddea (at
 * most 0x10). */
static void spawn_second(uint16_t x, uint16_t y, uint32_t level)
{
    sound(f_4471f8, level * 0x14 + 0x352, 0x41979bu);
    uint32_t n;
    if (level <= 1) { x = (uint16_t)(x + 0x18); y = (uint16_t)(y + 8); n = 1; }
    else { x = (uint16_t)(x + 0x10); y = (uint16_t)(y + 0x12); n = 2; }
    y = (uint16_t)(y << 5);
    uint32_t frame = 0, e = 0x51ddeau;
    do {
        if (rd16(0x4b093cu) == 0x10) return;
        e = free16(e, 0x26);
        wr16(e, 1);
        wr16(e + 2, x);
        wr16(e + 4, y);
        x = (uint16_t)(x + 0x10);
        const uint32_t from = rd32(level * 4 + 0x4b0948u);
        for (uint32_t i = 0; i < 0x18; i += 4) wr32(e + 6 + i, rd32(from + i));
        wr32(e + 0x1e, frame);
        wr32(e + 0x22, rd32(G_SHOT_OWNER));
        frame += 8;
        wr16(0x4b093cu, (uint16_t)(rd16(0x4b093cu) + 1));
    } while (--n);
}

/* 0x419687 / 0x41970a: the second weapon fires when its delay is out and
 * fire is held, or, while it runs, when fire is pressed again after its
 * hold timer (0x11 frames) ran out; pressed sooner, the hold starts again. */
static void second_gun(unsigned p)
{
    const uint32_t left = player_field(p, P1_GUN2_LEFT), hold = player_field(p, P1_GUN2_HOLD);
    if (rd8(left)) {
        wr8(left, (uint8_t)(rd8(left) - 1));
        const uint8_t held = rd8(hold);
        if (held) wr8(hold, (uint8_t)(held - 1));
        if (fire(p) != 1) return;
        if (held) { wr8(hold, 0x11); return; }
    } else if (!(fire(p) & 1)) {
        return;
    }
    if (rd32(player_field(p, P1_SPHERE_WAIT))) return;
    wr8(left, rd8(player_field(p, P1_GUN2_DELAY)));
    wr8(hold, 0x11);
    owner(p);
    spawn_second(pw(p, P1_X), pw(p, P1_Y), rd32(player_field(p, P1_GUN2)));
}

/* ---- the special ships ------------------------------------------------------------ */

/* 0x4198fb: ALPHA's six shots (16.16 positions, each at the next of the
 * offsets at 0x4b0a18, adding up, with its speeds) into the list at
 * 0x51e058 (at most 0x24); a sound. */
static void spawn_ship1(int32_t x, int32_t y)
{
    core_call(f_447222, 0x419900u);
    uint32_t px = (uint32_t)(x + 8) << 16, py = (uint32_t)(y + 0x22) << 16;
    uint32_t from = 0x4b0a18u, e = 0x51e058u;
    for (int n = 6; n; n--) {
        if (rd16(0x4b0a10u) == 0x24) break;
        e = free32(e, 0x18);
        px += rd32(from);
        py += rd32(from + 4);
        wr32(e, py);
        wr32(e + 4, px);
        wr32(e + 8, rd32(from + 0xc));
        wr32(e + 0xc, rd32(from + 8));
        wr32(e + 0x10, rd32(from + 0x10));
        wr32(e + 0x14, rd32(G_SHOT_OWNER));
        from += 0x14;
        wr16(0x4b0a10u, (uint16_t)(rd16(0x4b0a10u) + 1));
    }
    cue(0x4bc4c5u, 0x41996fu);
}

/* 0x419881 / 0x4198be: ship 1. */
static void ship1_gun(unsigned p)
{
    if (!can_fire(p, rd16(0x4b0a12u), rd16(0x4b0a14u))) return;
    if (sphere_refuses(p)) return;
    owner(p);
    spawn_ship1((int16_t)pw(p, P1_X), (int16_t)pw(p, P1_Y));
}

/* 0x419a51: ship 2's shot from the gun `gun` (its offset across at
 * 0x4b0aa6), into the list at 0x51e3c4 (at most 0x14); a sound. */
static void spawn_ship2(uint16_t x, uint16_t y, uint32_t gun)
{
    core_call(f_447250, 0x419a56u);
    if (rd16(0x4b0aa0u) != 0x14) {
        x = (uint16_t)(x + rd16(gun + 0x4b0aa6u));
        y = (uint16_t)(y + 0x3c);
        const uint32_t e = free16(0x51e3c4u, 0xc);
        wr16(e, y);
        wr16(e + 2, x);
        wr32(e + 4, 0);
        wr32(e + 8, rd32(G_SHOT_OWNER));
        wr16(0x4b0aa0u, (uint16_t)(rd16(0x4b0aa0u) + 1));
    }
    cue(0x4bc4deu, 0x419aa7u);
}

/* 0x4199ad / 0x4199ff: ship 2's guns, in turn. */
static void ship2_gun(unsigned p)
{
    if (!can_fire(p, rd16(0x4b0aa2u), rd16(0x4b0aa4u))) return;
    if (sphere_refuses(p)) return;
    uint32_t gun = rd32(player_field(p, P1_SPREAD)) + 2;
    if (gun == 8) gun = 0;
    wr32(player_field(p, P1_SPREAD), gun);
    owner(p);
    spawn_ship2(pw(p, P1_X), pw(p, P1_Y), gun);
}

/* 0x41a8cf: six homing missiles (angles from 0x4b0bb2) into their list (at
 * most 0x24). */
static void spawn_missiles(uint16_t x, uint16_t y)
{
    core_call(f_447274, 0x41a8d4u);
    const uint16_t mx = (uint16_t)((x + 8) << 5), my = (uint16_t)((y + 0xe) << 5);
    uint32_t angle = 0x4b0bb2u, e = 0x51e4b0u;
    for (int n = 6; n; n--) {
        if (rd16(0x4b0bb0u) == 0x24) break;
        e = free16(e, 0x10);
        wr16(e, 1);
        wr16(e + 2, mx);
        wr16(e + 4, my);
        wr16(e + 6, rd16(angle));
        wr16(e + 8, 0x200);
        wr16(e + 0xa, 0x100);
        wr32(e + 0xc, rd32(G_SHOT_OWNER));
        angle += 2;
        wr16(0x4b0bb0u, (uint16_t)(rd16(0x4b0bb0u) + 1));
    }
}

/* 0x41a82f / 0x41a87f: ship 2's missiles, every 0x7d frames while fire is held. */
static void ship2_missiles(unsigned p)
{
    if (!waited(p, P1_LAUNCHER)) return;
    if (!(fire(p) & 1)) return;
    if (rd32(player_field(p, P1_SPHERE_WAIT))) return;
    pw_set(p, P1_LAUNCHER, 0x7d);
    owner(p);
    spawn_missiles(pw(p, P1_X), pw(p, P1_Y));
}

/* 0x41aa00: ship 3's seven shots, each at the next offset (0x4b0c66),
 * into the list at 0x51e6f4 (at most 0x8c); a sound. */
static void spawn_ship3(uint16_t x, uint16_t y)
{
    core_call(f_4472a2, 0x41aa05u);
    x = (uint16_t)(x - 0x36);
    y = (uint16_t)(y + 0x42);
    uint32_t off = 0x4b0c66u, e = 0x51e6f4u;
    for (int n = 7; n; n--) {
        if (rd16(0x4b0c60u) == 0x8c) break;
        e = free16(e, 0xc);
        wr16(e, y);
        wr16(e + 2, x);
        wr32(e + 4, 0x10);
        x = (uint16_t)(x + rd16(off));
        y = (uint16_t)(y + rd16(off + 2));
        wr32(e + 8, rd32(G_SHOT_OWNER));
        off += 4;
        wr16(0x4b0c60u, (uint16_t)(rd16(0x4b0c60u) + 1));
    }
    cue(0x4bc4ebu, 0x41aa6bu);
}

/* 0x41a988 / 0x41a9c4: ship 3. */
static void ship3_gun(unsigned p)
{
    if (!can_fire(p, rd16(0x4b0c62u), rd16(0x4b0c64u))) return;
    if (sphere_refuses(p)) return;
    owner(p);
    spawn_ship3(pw(p, P1_X), pw(p, P1_Y));
}

/* 0x41ab4e: ship 5's beam segment into the list at 0x51ed82 (at most
 * 0x1e); a sound every fourth frame. */
static void spawn_ship5(uint16_t x, uint16_t y)
{
    core_call(f_4472f0, 0x41ab53u);
    if (rd16(0x4b0c94u) != 0x1e) {
        wr16(0x4b0c94u, (uint16_t)(rd16(0x4b0c94u) + 1));
        const uint32_t e = free16(0x51ed82u, 0xe);
        wr16(e, (uint16_t)(y + 0x26));
        wr16(e + 2, (uint16_t)(x + 0x10));
        wr16(e + 4, 8);
        wr16(e + 6, 0);
        wr16(e + 8, 1);
        wr32(e + 0xa, rd32(G_SHOT_OWNER));
    }
    if (!(rd32(G_GAME_TIME) & 3)) cue(0x4bc4f8u, 0x41abb8u);
}

/* 0x41aad6 / 0x41ab12: ship 5. */
static void ship5_gun(unsigned p)
{
    if (!can_fire(p, rd16(0x4b0c96u), rd16(0x4b0c98u))) return;
    if (sphere_refuses(p)) return;
    owner(p);
    spawn_ship5(pw(p, P1_X), pw(p, P1_Y));
}

/* 0x41ad69: ship 6's charge shot of strength `level` (its record of 0x20
 * bytes from 0x4b0cb0, moved to the ship) into the list at 0x51ef10. */
static void spawn_ship6(uint16_t x, uint16_t y, uint32_t level)
{
    sound(f_4472c6, level * 0x32 + 0x352, 0x41ad6eu);
    wr16(0x4b0ca8u, (uint16_t)(rd16(0x4b0ca8u) + 1));
    const uint32_t e = free16(0x51ef10u, 0x24);
    for (uint32_t i = 0; i < 0x20; i += 4) wr32(e + i, rd32(0x4b0cb0u + level * 0x20 + i));
    wr16(e + 2, (uint16_t)(rd16(e + 2) + x));
    wr16(e + 4, (uint16_t)(rd16(e + 4) + y));
    wr32(e + 0x20, rd32(G_SHOT_OWNER));
}

/* 0x41abf7 / 0x41acb0: ship 6 charges while fire is held and shoots on its
 * release (strength: the charge / 0x4b0caa, at most 3), with a sound by
 * strength; the disc starts again; at most 0xc shots. */
static void ship6_charge(unsigned p)
{
    if (!waited(p, P1_CHARGE_WAIT)) return;
    if (rd16(0x4b0ca8u) == 0xc) return;
    if (fire(p) & 1) pw_set(p, P1_CHARGE, (uint16_t)(pw(p, P1_CHARGE) + 1));
    if (fire(p) != 2 || !pw(p, P1_CHARGE)) return;
    if (sphere_refuses(p)) return;
    pw_set(p, P1_CHARGE_WAIT, 0xa);
    wr16(0x4b0cacu + 2 * p, 0x400);
    const uint16_t charge = pw(p, P1_CHARGE);
    pw_set(p, P1_CHARGE, 0);
    const uint16_t rate = rd16(0x4b0caau);
    if (!rate) rt_divide_error();
    uint32_t level = charge / rate;
    if (level >= 3) level = 3;
    cue(rd32(level * 4 + 0x4bc53bu), 0x41ac86u);
    owner(p);
    spawn_ship6(pw(p, P1_X), pw(p, P1_Y), level);
}

/* 0x41afc7: four satellites around (x, y), a quarter turn apart, into
 * their list (at most 0x18). */
static void spawn_satellites(uint16_t x, uint16_t y)
{
    core_call(f_447327, 0x41afccu);
    uint32_t angle = 0, e = 0x51f0cau;
    for (int n = 4; n; n--) {
        if (rd16(0x4b0d80u) == 0x18) break;
        e = free16(e, 0x1a);
        wr16(e, 0xbb8);
        wr16(e + 0x14, 0xbb8);
        wr16(e + 2, 0);
        wr32(e + 4, angle);
        wr32(e + 8, 0);
        wr16(e + 0x10, x);
        wr16(e + 0x12, y);
        wr32(e + 0x16, rd32(G_SHOT_OWNER));
        angle += 0x2d0;
        wr16(0x4b0d80u, (uint16_t)(rd16(0x4b0d80u) + 1));
    }
}

/* 0x41af03 / 0x41af65: ship 6's satellites, every 0x50 frames while fire
 * is held, unless one has gone back to the ship. */
static void ship6_satellites(unsigned p)
{
    if (!waited(p, P1_SAT_WAIT)) return;
    if (!(fire(p) & 1)) return;
    if (rd32(player_field(p, P1_SPHERE_WAIT))) return;
    if (rd8(player_field(p, P1_SAT_BACK)) == 1) return;
    pw_set(p, P1_SAT_WAIT, 0x50);
    owner(p);
    spawn_satellites((uint16_t)(pw(p, P1_X) + 4), (uint16_t)(pw(p, P1_Y) + 0xc));
}

/* 0x41b123: ship 7's wave into the list at 0x51f346 (at most 6), its x on
 * the playfield; a sound placed by its x on the screen. */
static void spawn_ship7(uint16_t x, uint16_t y)
{
    if (rd16(0x4b0dc8u) == 6) return;
    const uint32_t e = free16(0x51f346u, 0xe);
    x = (uint16_t)(x + 0x14);
    wr16(e, 0x82);
    wr16(e + 2, (uint16_t)(x + rd16(G_SCROLL_X)));
    wr16(e + 4, (uint16_t)(y + 0x1e));
    wr32(e + 6, 0);
    wr32(e + 0xa, rd32(G_SHOT_OWNER));
    wr16(0x4b0dc8u, (uint16_t)(rd16(0x4b0dc8u) + 1));
    WR_REG(R_EAX, 4, (uint32_t)(int32_t)(int16_t)x);
    core_call(f_447670, 0x41b17au);
}

/* 0x41b083 / 0x41b0d3: ship 7, every 0x64 frames while fire is held. */
static void ship7_gun(unsigned p)
{
    if (!waited(p, P1_WAVE_WAIT)) return;
    if (!(fire(p) & 1)) return;
    if (sphere_refuses(p)) return;
    pw_set(p, P1_WAVE_WAIT, 0x64);
    owner(p);
    spawn_ship7(pw(p, P1_X), pw(p, P1_Y));
}

/* Bomb_Spawn (0x41b337): a mega bomb (at most 2) into the list at 0x51f39c. */
static void spawn_bomb(uint16_t x, uint16_t y)
{
    if (rd16(0x4b0e98u) == 2) return;
    core_call(f_4473c7, 0x41b346u);
    const uint32_t e = free32(0x51f39cu, 0xc);
    wr32(e, 1);
    wr16(e + 4, (uint16_t)((int16_t)(uint16_t)(x + 0x20) >> 1));
    wr16(e + 6, (uint16_t)(y + 0x438));
    wr32(e + 8, rd32(G_SHOT_OWNER));
    wr16(0x4b0e98u, (uint16_t)(rd16(0x4b0e98u) + 1));
}

/* Raiden_Fire (0x41b28f) / 0x41b2e3: a mega bomb every 0x8c frames while
 * fire is held; it empties the energy and the ship flashes. */
static void raiden_bomb(unsigned p)
{
    if (!waited(p, P1_BOMB_WAIT)) return;
    if (!(fire(p) & 1)) return;
    pw_set(p, P1_BOMB_WAIT, 0x8c);
    wr8(player_field(p, P1_ENERGY), 0);
    pw_set(p, P1_FLASHING, 0x10);
    owner(p);
    spawn_bomb(pw(p, P1_X), (uint16_t)(pw(p, P1_Y) * 0x1e));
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
