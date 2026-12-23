/*
 * Core_RunLevel (0x40ae24): the level's frame loop, shared by all levels. Each
 * frame runs the per-frame steps (still the generated or hand-written core
 * functions, called as the original calls them), presents the frame through
 * the shell, then handles quitting and pausing, the extra lives, a player's
 * lost ship (the lives text, the respawn) and game over, and the level's end.
 * It returns with the result at 0x556ae8: 0 the level is done, 1 the game is
 * over, 2 quit.
 *
 * A translation that keeps the original's register writes: the steps are
 * register-level code, and some read what the loop or the step before left
 * in the registers (the upper halves the boundary audit lists; the text
 * routine 0x4161ab reads ESI and EDI). One call runs a whole level, so it is
 * HAND_UNCHECKED: the steps are checked per call, the loop by the replay
 * hashes.
 */
#include "core.h"
#include "hud.h"
#include "pickups.h"

#define G_FRAME_COUNT  0x46ffa0u   /* dword: frames since the level started */
#define G_PLAYER_SET   0x46ffe4u   /* dword: the players still in the game (bit 0, 1) */
#define G_KEYS         0x55cab0u   /* bytes: 1 = held, by scan code */
#define G_BINDINGS     0x46f450u   /* bytes: the bound scan codes (+0x18 pause, +0x19 quit) */
#define G_PAUSED       0x556ab8u   /* dword: 0 or ~0 */
#define G_RESULT       0x556ae8u   /* dword: Core_RunLevel's result */
#define G_GAME_OVER    0x470048u   /* word: the game-over countdown (both players out) */
#define G_LEVEL_END    0x47004au   /* word: counts up once the level is cleared */
#define G_EXTRA_LIVES  0x4b2008u   /* dwords: the 13 scores that give a life */

/* INC r/m32 (CF kept). */
static uint32_t inc32(uint32_t a)
{
    const uint32_t r = a + 1;
    set_flag(R_OF, a == 0x7fffffffu);
    flags_szp32(r);
    return r;
}

typedef struct { rt_func fn; uint32_t ret; } step;

/* The wrappers the frame calls, as CALLs of the steps they list (each with
 * its own return address) and the RET. */
static void calls(const step *s, size_t n)
{
    for (size_t i = 0; i < n; i++) core_call(s[i].fn, s[i].ret);
    x86_ret();
}
#define CALLS(name, ...)                                                    \
    static void name(void)                                                  \
    {                                                                       \
        static const step k[] = {__VA_ARGS__};                              \
        calls(k, sizeof k / sizeof k[0]);                                   \
    }

/* 0x4267b8: the wrecks of bosses 2 and 3. */
CALLS(wrecks, {f_42753e, 0x4267bd}, {f_42bf36, 0x4267c2})
/* 0x426785: the big enemies and bosses 2-5, then the shots against them. */
CALLS(big_ones, {f_4267ce, 0x42678a}, {f_4274f3, 0x42678f}, {f_42bee4, 0x426794}, {f_42f457, 0x426799},
      {f_42fd83, 0x42679e}, {f_4352c7, 0x4267a3}, {f_4355f7, 0x4267a8}, {f_4357e6, 0x4267ad},
      {f_4359e7, 0x4267b2}, {f_435a42, 0x4267b7})
/* 0x4244a8: the enemy classes, then the shots against them. */
CALLS(enemy_classes, {f_424512, 0x4244ad}, {f_424ff8, 0x4244b2}, {f_425219, 0x4244b7}, {f_42622b, 0x4244bc},
      {f_4264e0, 0x4244c1}, {f_425403, 0x4244c6}, {f_4259eb, 0x4244cb}, {f_425ec0, 0x4244d0},
      {f_4247d5, 0x4244d5}, {f_424b55, 0x4244da}, {f_436399, 0x4244df}, {f_4350f4, 0x4244e4},
      {f_435210, 0x4244e9}, {f_435268, 0x4244ee}, {f_435b7e, 0x4244f3}, {f_435bd6, 0x4244f8},
      {f_4354e9, 0x4244fd}, {f_43559c, 0x424502}, {f_435544, 0x424507}, {f_43514c, 0x42450c},
      {f_4351ae, 0x424511})
/* 0x42677a: enemy classes 2 and 3's second step. */
CALLS(classes23, {f_424828, 0x42677f}, {f_424bb7, 0x426784})

/* The per-frame steps, in the original's order (each CALL's return address). */
static const step k_steps[] = {
    {f_414884, 0x40ae48}, {f_4162a4, 0x40ae4d}, {f_41cf84, 0x40ae52}, {f_4227ee, 0x40ae57},
    {f_4234a8, 0x40ae5c}, {f_43060a, 0x40ae61}, {f_41c790, 0x40ae66}, {wrecks, 0x40ae6b},
    {f_41c4b9, 0x40ae70}, {f_41bf08, 0x40ae75}, {f_423d46, 0x40ae7a}, {f_41c9d9, 0x40ae7f},
    {f_41cbe0, 0x40ae84}, {f_415ed2, 0x40ae89}, {big_ones, 0x40ae8e}, {enemy_classes, 0x40ae93},
    {f_41c7cd, 0x40ae98}, {f_41c4f1, 0x40ae9d}, {f_41bf44, 0x40aea2}, {f_41ca13, 0x40aea7},
    {f_41cc20, 0x40aeac}, {f_41cddc, 0x40aeb1}, {f_4183ee, 0x40aeb6}, {f_418593, 0x40aebb},
    {f_41b37e, 0x40aec0}, {f_4174fd, 0x40aec5}, {f_41c672, 0x40aeca}, {f_413f32, 0x40aecf},
    {f_41897e, 0x40aed4}, {f_41c150, 0x40aed9}, {f_41c29c, 0x40aede}, {f_415b76, 0x40aee3},
    {classes23, 0x40aee8}, {f_4267c3, 0x40aeed}, {f_414fe7, 0x40aef2}, {f_413562, 0x40aef7},
    {f_446ec8, 0x40aefc},
};

/* The shell callback `callback` through Core_CallShell. */
static void shell(uint32_t callback, uint32_t ret)
{
    wr32(0x46ffb0u, callback);
    core_call(f_408cb5, ret);
}

/* The end of a frame, also run while paused: 0x413552, 0x40b7e4 and the
 * shell's frame presentation (0x4010ff). */
void palette_out(void)                              /* 0x413552 (the menus call it too) */
{
    shell(0x4011efu, 0x413561u);
    x86_ret();
}
static void frame_end(void)
{
    core_call(palette_out, 0x40af01u);
    core_call(f_40b7e4, 0x40af06u);
    shell(0x4010ffu, 0x40af15u);
}

/* Whether the key bound at G_BINDINGS + `binding` is held (ESI, EDI and EAX
 * as the original leaves them). */
static bool key_held(uint32_t binding)
{
    WR_REG(R_ESI, 4, G_BINDINGS);
    WR_REG(R_EDI, 4, G_KEYS);
    const uint32_t code = rd8(G_BINDINGS + binding);
    WR_REG(R_EAX, 4, code);
    cmp8(rd8(G_KEYS + code), 1);
    return flag(R_ZF);
}

/* A player's extra life: the score now (EBX) and the frame before (EDI)
 * crossing one of the 13 thresholds gives one.
 * Then the player's record at `record` + 4 moves down 4 bytes (0x19 dwords,
 * REP MOVSD). */
static void score_lives(unsigned player)
{
    const uint32_t score_at = PL_AT(player, score), record = PL_AT(player, trail);
    const uint32_t now = rd32(score_at), before = rd32(score_at + 4);
    WR_REG(R_EBX, 4, now);
    WR_REG(R_EDI, 4, before);
    uint32_t esi = G_EXTRA_LIVES;
    uint16_t cx = 0xd;
    for (;;) {
        const uint32_t eax = rd32(esi);
        esi += 4;
        WR_REG(R_EAX, 4, eax);
        WR_REG(R_ESI, 4, esi);
        WR_REG(R_ECX, 2, cx);
        cmp32(now, eax);
        if (!flag(R_CF)) {
            cmp32(before, eax);
            if (flag(R_CF)) {
                extra_life(player);
                break;
            }
        }
        cx = dec16(cx);
        WR_REG(R_ECX, 2, cx);
        if (flag(R_ZF)) break;
    }
    copy_forward(record, record + 4, 0x64);
    WR_REG(R_ESI, 4, record + 4 + 0x64);
    WR_REG(R_EDI, 4, record + 0x64);
    WR_REG(R_ECX, 4, 0);
}

/* The text routine 0x4161ab's parameters (0x46ff40..0x46ff90, words at
 * 0x46ff44/46): the four sets the loop uses. */
typedef struct { uint16_t w40; uint32_t d5c, d60, d64, d70, d74, d78, d7c, d80, d84, d88, d8c, d90; uint16_t w44, w46; } text_style;

static void text(uint32_t esi, uint32_t edi, const text_style *t)
{
    wr16(0x46ff40u, t->w40);
    wr16(0x46ff42u, 0x1c);
    wr32(0x46ff5cu, t->d5c);
    wr32(0x46ff60u, t->d60);
    wr32(0x46ff64u, t->d64);
    wr32(0x46ff68u, 0xa00000u);
    wr32(0x46ff6cu, 0x640000u);
    wr32(0x46ff70u, t->d70);
    wr32(0x46ff74u, t->d74);
    wr32(0x46ff78u, t->d78);
    wr32(0x46ff7cu, t->d7c);
    wr32(0x46ff80u, t->d80);
    wr32(0x46ff84u, t->d84);
    wr32(0x46ff88u, t->d88);
    wr32(0x46ff8cu, t->d8c);
    wr32(0x46ff90u, t->d90);
    wr16(0x46ff44u, t->w44);
    wr16(0x46ff46u, t->w46);
    text_show(esi, edi);
    for (unsigned r = R_EAX; r <= R_EDI; r += 4)          /* (nothing reads what the original left) */
        if (r != R_ESP) DIFF_POISON(r, 4);
}

#define SMALL(w40, d90) {w40, 0, 0xe71, 0x10000, 0x4b397c, 0, 0x4b20fc, 0x4b37ac, 0x11999a, 0xb0, 0x7b, 0x4b21e6, d90, 0xe, 0xc}
static const text_style k_out[2] = {SMALL(0xd2, 4), SMALL(0xd2, 8)};      /* a player's game over */
static const text_style k_lives[2] = {SMALL(0x64, 4), SMALL(0x64, 8)};    /* the lives left */
static const text_style k_game_over[2] = {
    {0x118, 0, 0xeb7, 0x10000, 0x4b397c, 0x4bb3f2, 0x4b225c, 0x4b3894, 0xa7333, 0xd1, 0x7d, 0x4b2346, 0xc, 0x18, 0x10},
    {0, 0x845, 0x1000, 0x187f, 0x4b3a70, 0, 0x4b225c, 0x4b3894, 0xa7333, 0xd1, 0x7d, 0x4b2346, 0, 0x18, 0x10},
};

/* Per player: its fields and the addresses that differ between the copies. */
typedef struct {
    uint32_t out, lost, lives, ship, part1, part2, parts, done, kept;   /* fields */
    uint32_t other_bit;                                                  /* the other player's bit in G_PLAYER_SET */
    uint32_t out_text, one_pt, one_list, two_pt, two_list;               /* the texts and their digit lists */
    uint32_t respawn_ret;
    rt_func respawn;
} player_copy;

static const player_copy k_players[2] = {
    {PL_AT(0, out), PL_AT(0, disabled), PL_AT(0, lives), PL_AT(0, energy), PL_AT(0, turned), PL_AT(0, window), PL_AT(0, parts), PL_AT(0, parts_done), 0x4c1d9c, 2,
     0x4b3208, 0x4b2968, 0x4b29c4, 0x4b2d68, 0x4b2dc4, 0x40b2ce, f_409e91},
    {PL_AT(1, out), PL_AT(1, disabled), PL_AT(1, lives), PL_AT(1, energy), PL_AT(1, turned), PL_AT(1, window), PL_AT(1, parts), PL_AT(1, parts_done), 0x4c1da0, 1,
     0x4b3223, 0x4b2996, 0x4b29c4, 0x4b2d95, 0x4b2dc4, 0x40b5a0, f_409f04},
};

/* The two digits of n (0..255) as characters, AH and then AH of the second
 * DIV BL (BL = 10, BH = '0'), into the text at `at` (tens at at - 1). */
static void digits(uint32_t at, uint16_t ax)
{
    uint8_t al = (uint8_t)(ax / 10), ah = (uint8_t)(ax % 10 + 0x30);
    wr8(at, ah);
    ah = (uint8_t)(al % 10 + 0x30);
    al = (uint8_t)(al / 10);
    wr8(at - 1, ah);
    WR_REG(R_EAX, 2, (uint16_t)(ah << 8 | al));
}

/* A player's game-over text, the lost ship's countdown with the lives text,
 * the last life (the player leaves the game) or the respawn. */
static void player_step(unsigned p)
{
    const player_copy *c = &k_players[p];
    cmp16(rd16(c->out), 0);
    if (!flag(R_ZF)) {
        cmp16(rd16(c->out), 0x190);
        if (flag(R_ZF)) {
            cmp16(rd16(G_GAME_OVER), 0);
            if (flag(R_ZF)) text(c->out_text, 0x4b323e, &k_out[p]);
        }
        wr16(c->out, dec16(rd16(c->out)));
    }
    cmp16(rd16(c->lost), 0);
    if (flag(R_ZF)) return;
    cmp16(rd16(c->lost), 0x5a);
    if (flag(R_ZF)) {
        const uint8_t lives = (uint8_t)(rd8(c->lives) - 1);
        flags_szp8(lives);
        wr8(c->lives, lives);
        if (lives & 0x80) {                                         /* the last ship */
            wr8(c->lives, 0);
            wr16(c->lost, 0);
            wr8(c->ship, 0);
            wr8(c->part1, 0);
            wr8(c->part2, 0);
            wr32(c->parts, 0);
            wr32(c->done, 0);
            const uint32_t eax = rd32(0x4c1d98u);
            WR_REG(R_EAX, 4, eax);
            wr32(c->kept, eax);
            const uint32_t set = rd32(G_PLAYER_SET) & c->other_bit;
            wr32(G_PLAYER_SET, set);
            test32(set, 0xffffffffu);
            wr16(set ? c->out : G_GAME_OVER, 0x1ae);
            return;
        }
        const uint16_t ax = (uint16_t)(rd8(c->lives) + 1);
        test32(rd32(G_PLAYER_SET), c->other_bit);
        const bool two = !flag(R_ZF);
        uint32_t esi = two ? c->one_pt : 0x4b23ba, edi = two ? c->one_list : 0x4b23dc;
        if (ax == 1) {
            esi = two ? c->two_pt : 0x4b26a0;
            edi = two ? c->two_list : 0x4b26c0;
        }
        const uint32_t ebx = rd16(0x46ffa6u) & 0xf;
        edi = rd32(edi + ebx * 4);
        WR_REG(R_EBX, 4, (ebx & 0xffff0000u) | 0x300a);
        digits(esi + (two ? 0x12 : 5), ax);
        text(esi, edi, &k_lives[p]);
    }
    wr16(c->lost, dec16(rd16(c->lost)));
    if (flag(R_ZF)) {
        WR_REG(R_EBX, 2, 0x190);
        core_call(c->respawn, c->respawn_ret);
    }
}

/* 0x40b5a0..: game over, then the level's end; returns false to stop. */
static bool level_step(void)
{
    cmp16(rd16(G_GAME_OVER), 0);
    if (!flag(R_ZF)) {
        cmp16(rd16(G_GAME_OVER), 0x190);
        if (flag(R_ZF)) {
            text(0x4b31d6, 0x4b31e4, &k_game_over[0]);
            text(0x4b31d6, 0x4b31f6, &k_game_over[1]);
        }
        cmp16(rd16(G_GAME_OVER), 0xc8);
        if (flag(R_ZF)) {
            x86_push(ECX);
            WR_REG(R_EBX, 4, 0x4bb19cu);
            WR_REG(R_ECX, 4, 0);
            core_call(f_4137f4, 0x40b756u);
            WR_REG(R_ECX, 4, x86_pop());
        }
        wr16(G_GAME_OVER, dec16(rd16(G_GAME_OVER)));
        if (flag(R_ZF)) {
            wr32(G_RESULT, 1);
            return false;
        }
    }
    cmp16(rd16(G_LEVEL_END), 0);
    if (flag(R_ZF)) return true;
    wr16(G_LEVEL_END, inc16(rd16(G_LEVEL_END)));
    cmp16(rd16(G_LEVEL_END), 0x1f4);
    if (flag(R_ZF)) {
        cmp32(rd32(G_PLAYER_SET), 0);
        wr32(G_RESULT, flag(R_ZF) ? 1 : 0);
        return false;
    }
    cmp16(rd16(G_LEVEL_END), 0x15e);
    if (flag(R_ZF)) {
        music_fade(0, 0xc8);
        WR_REG(R_EBX, 4, 0x4baa92u);
        WR_REG(R_ECX, 4, 0);
        core_call(f_4137f4, 0x40b7a5u);
    }
    return true;
}

HAND_FN(40ae24)
{
    core_call(f_40b81c, 0x40ae29u);
    for (;;) {
        wr32(G_FRAME_COUNT, inc32(rd32(G_FRAME_COUNT)));
        uint32_t eax = PL_GET(0, score);
        PL_SET(0, score_before, eax);
        eax = PL_GET(1, score);
        PL_SET(1, score_before, eax);
        WR_REG(R_EAX, 4, eax);
        for (size_t i = 0; i < sizeof k_steps / sizeof k_steps[0]; i++) core_call(k_steps[i].fn, k_steps[i].ret);
        for (;;) {                                                  /* 0x40aefc: also while paused */
            frame_end();
            if (key_held(0x19)) {                                   /* quit */
                wr32(G_PAUSED, 0);
                wr32(G_RESULT, 2);
                x86_ret();
                return;
            }
            if (key_held(0x18)) {                                   /* pause, or resume */
                wr32(0x556b00u, 0);
                cmp32(rd32(G_PAUSED), 0);
                if (!flag(R_ZF)) shell(0x401230u, 0x40af64u);
                else shell(0x401203u, 0x40af75u);
                wr32(G_PAUSED, ~rd32(G_PAUSED));
            }
            cmp32(rd32(G_PAUSED), 0);
            if (flag(R_ZF)) break;
        }
        score_lives(0);
        score_lives(1);
        player_step(0);
        player_step(1);
        if (!level_step()) {
            x86_ret();
            return;
        }
    }
}
