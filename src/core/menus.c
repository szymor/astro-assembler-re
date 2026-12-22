/*
 * The menus' frame loops: each runs frames until a key (or a count) ends
 * it. A frame reads the keys and the menu's control reader, updates the
 * palette, draws its part of the screen, waits for the frame
 * (0x40b7d4), presents it (0x446bfc between the shell's 0x40116d and
 * 0x4011d6), then looks at the keys. Before returning, 0x445a93 clears the
 * menu's effects and dirty rectangles.
 *
 * Register-exact, as the generated commands call them. Each call is
 * written as the original makes it, with the original's return address.
 */
#include "core.h"

#define G_BINDINGS   0x46f450u   /* bytes: the bound scan codes (+4, +5 fire, +6 left, +7 right, +8 up, +9 down, +0x19 quit) */
#define G_KEYS       0x55cab0u   /* bytes: the keys' 2-bit histories (1 = just pressed) */
#define G_SCHEME     0x46f444u   /* dword: player 1's control scheme (offset in its reader table) */
#define G_SCHEME2    0x46f448u   /* dword: player 2's */
#define P1_READERS   0x4700acu
#define P2_READERS   0x470204u
#define P1_NEXT      0x55c980u   /* words: player 1's controls (2-bit histories): a letter on, */
#define P1_PREV      0x55c984u   /* back (an option list's BL, BH) */
#define P1_UP        0x55c988u
#define P1_DOWN      0x55c98cu
#define P1_FIRE      0x55c990u
#define P2_NEXT      0x55c998u
#define P2_PREV      0x55c99cu
#define P2_FIRE      0x55c9a8u

/* INC r32: OF, SF, ZF, PF; CF is left alone. */
static uint32_t inc32(uint32_t a)
{
    const uint32_t r = a + 1;
    set_flag(R_OF, a == 0x7fffffffu);
    flags_szp32(r);
    return r;
}
/* OR, XOR, AND of 32 bits: CF = OF = 0, SF, ZF, PF. */
static uint32_t logic32(uint32_t r)
{
    flags_szp32(r);
    set_flag(R_CF, false);
    set_flag(R_OF, false);
    return r;
}

/* The shell callback `callback` through Core_CallShell. */
static void shell(uint32_t callback, uint32_t ret)
{
    wr32(0x46ffb0u, callback);
    core_call(f_408cb5, ret);
}

/* 0x40b7d4: the wait for the frame (the shell's 0x4011e0). */
static void frame_wait(void)
{
    shell(0x4011e0u, 0x40b7e3u);
    x86_ret();
}

/* The keys and the control reader of player 1's scheme, CALLs from `at`. */
static void keys_and_reader(uint32_t at)
{
    core_call(f_40b7e4, at + 5);
    const uint32_t esi = add32(rd32(G_SCHEME), P1_READERS);
    WR_REG(R_ESI, 4, esi);
    core_callind(rd32(esi), at + 19);
}
/* The frame's start, the CALLs from `at`: those, then the palette. */
static void frame_start(uint32_t at)
{
    keys_and_reader(at);
    core_call(palette_out, at + 24);
}
/* The frame's end, the CALLs from `at`: the wait, the shell's 0x40116d, the
 * dirty rectangles presented (0x446bfc); then (`ret` not 0) the shell's
 * 0x4011d6, returning to `ret`. */
static void frame_out(uint32_t at, uint32_t ret)
{
    core_call(frame_wait, at + 5);
    shell(0x40116du, at + 20);
    core_call(f_446bfc, at + 25);
    if (ret) shell(0x4011d6u, ret);
}

/* Whether the key bound at G_BINDINGS + `binding` was just pressed (ESI,
 * EDI and EAX as the original leaves them). */
static bool pressed(uint32_t binding)
{
    WR_REG(R_ESI, 4, G_BINDINGS);
    WR_REG(R_EDI, 4, G_KEYS);
    const uint32_t code = rd8(G_BINDINGS + binding);
    WR_REG(R_EAX, 4, code);
    (void)sub8(rd8(G_KEYS + code), 1);
    return flag(R_ZF);
}
/* CMP word [at], 1. */
static bool word_is1(uint32_t at)
{
    (void)sub16(rd16(at), 1);
    return flag(R_ZF);
}

/* 0x445a93, returning to `ret`, then EAX = `eax`. */
static void leave(uint32_t ret, uint32_t eax)
{
    core_call(f_445a93, ret);
    WR_REG(R_EAX, 4, eax);
}

/* 0x445aca: the text revealed and the picture slid in, until both are done
 * (EAX = 0) or the quit key (EAX = 1). */
HAND_FN(445aca)
{
    for (;;) {
        frame_start(0x445acau);
        core_call(f_44695d, 0x445ae7u);
        frame_out(0x445ae7u, 0);
        core_call(f_4466c3, 0x445b05u);
        shell(0x4011d6u, 0x445b14u);
        if (pressed(0x19)) {
            leave(0x445b45u, 1);
            break;
        }
        const uint32_t eax = logic32(rd32(0x50f2a8u) | rd32(0x5109d0u));
        WR_REG(R_EAX, 4, eax);
        if (!eax) {
            leave(0x445b3du, 0);
            (void)logic32(0);
            break;
        }
    }
    x86_ret();
}

/* The exits the prompt and the timed screen share (0x445bdb, 0x445be6):
 * the quit key (EAX = 1) or fire (EAX = 2); false if neither. */
static bool quit_or_fire(void)
{
    if (pressed(0x19)) {
        leave(0x445be0u, 1);
        return true;
    }
    if (pressed(4) || pressed(5) || word_is1(P1_FIRE)) {
        leave(0x445bebu, 2);
        return true;
    }
    return false;
}

/* 0x445b4b: the blinking prompt, until the quit key (EAX = 1), fire
 * (EAX = 2) or its count 0x517c40 reaches 0x517c44 (EAX = 0). */
HAND_FN(445b4b)
{
    for (;;) {
        frame_start(0x445b4bu);
        core_call(f_446b1d, 0x445b68u);
        frame_out(0x445b68u, 0x445b90u);
        if (quit_or_fire()) break;
        const uint32_t eax = rd32(0x517c44u);
        WR_REG(R_EAX, 4, eax);
        (void)sub32(rd32(0x517c40u), eax);
        if (!flag(R_CF)) {
            leave(0x445bd8u, 0);
            (void)logic32(0);
            break;
        }
    }
    x86_ret();
}

/* 0x445bf1: the screen shown for 0x517c48 frames (EAX = 0), or until the
 * quit key (EAX = 1) or fire (EAX = 2). */
HAND_FN(445bf1)
{
    for (;;) {
        frame_start(0x445bf1u);
        frame_out(0x445c09u, 0x445c31u);
        if (quit_or_fire()) break;
        wr32(0x517c48u, dec32(rd32(0x517c48u)));
        if (flag(R_ZF)) {
            leave(0x445c70u, 0);
            (void)logic32(0);
            break;
        }
    }
    x86_ret();
}

/* 0x445c73: an option list. Up and down move the pick (wrapping round when
 * the whole list is shown, else stopping at its ends), scrolling the list
 * a line when the pick leaves it, with a sound (0x447d83); fire picks
 * (EAX = the option, EBX = 0), left or right too (EBX: their history in BH
 * or BL), the quit key gives EAX = -1. While 0x515634 counts down only the
 * picked option's colours cycle, and its end gives EAX = -2. */
HAND_FN(445c73)
{
    for (;;) {
        core_call(f_445ec1, 0x445c78u);
        (void)sub32(rd32(0x515634u), 0);
        if (!flag(R_ZF)) {
            wr32(0x515634u, dec32(rd32(0x515634u)));
            if (flag(R_ZF)) {
                leave(0x445e6fu, 0xfffffffeu);
                WR_REG(R_EBX, 4, logic32(0));
                break;
            }
        } else {
            keys_and_reader(0x445c85u);
            uint32_t ebx = rd32(0x51562cu), edx = logic32(0);
            (void)sub32(ebx, rd32(0x51561cu));
            if (!flag(R_ZF)) { edx = ebx; ebx = 0; }   /* (the list scrolls: stop at the ends) */
            uint32_t ecx = rd32(0x515630u);
            WR_REG(R_EBX, 4, ebx);
            WR_REG(R_EDX, 4, edx);
            if (pressed(8) || word_is1(P1_UP)) {
                ecx = dec32(ecx);
                if (flag(R_SF)) ecx = ebx;
            }
            if (pressed(9) || word_is1(P1_DOWN)) {
                ecx = inc32(ecx);
                (void)sub32(ecx, rd32(0x51562cu));
                if (!flag(R_CF) && !flag(R_ZF)) ecx = edx;
            }
            const uint32_t old = rd32(0x515630u);
            wr32(0x515630u, ecx);
            ecx = old;
            WR_REG(R_ECX, 4, ecx);
            (void)sub32(ecx, rd32(0x515630u));
            if (!flag(R_ZF)) {
                /* The old pick redrawn in colour 8, the colours' cycle restarted. */
                WR_REG(R_ESI, 4, rd32(rd32(0x515638u) + 4 * ecx));
                wr32(0x46ff6cu, 8);
                core_call(f_446cd7, 0x445d1cu);
                WR_REG(R_EAX, 4, rd32(0x515648u));
                wr32(0x515644u, EAX);
                WR_REG(R_EAX, 4, rd32(0x51561cu));
                (void)sub32(EAX, rd32(0x51562cu));
                if (!flag(R_ZF)) {
                    WR_REG(R_EAX, 4, rd32(0x515630u));
                    (void)sub32(EAX, rd32(0x515618u));
                    if (flag(R_CF)) {
                        /* Above the first shown: the list scrolls down a line. */
                        core_call(f_446011, 0x445d45u);
                        wr32(0x515618u, dec32(rd32(0x515618u)));
                        if (flag(R_SF)) wr32(0x515618u, 0);
                        WR_REG(R_EBX, 4, rd32(0x515620u));
                        core_call(f_445fea, 0x445d62u);
                        core_call(f_44604c, 0x445d67u);
                    } else {
                        WR_REG(R_EAX, 4, add32(rd32(0x515618u), rd32(0x51561cu)));
                        (void)sub32(EAX, rd32(0x515630u));
                        if (flag(R_CF)) {
                            /* Below the last shown: up a line. */
                            core_call(f_446011, 0x445d81u);
                            WR_REG(R_EAX, 4, add32(rd32(0x515618u), rd32(0x51561cu)));
                            (void)sub32(EAX, rd32(0x51562cu));
                            if (!flag(R_ZF)) wr32(0x515618u, inc32(rd32(0x515618u)));
                            WR_REG(R_EBX, 4, neg32(rd32(0x515620u)));
                            core_call(f_445fea, 0x445da7u);
                            core_call(f_44604c, 0x445dacu);
                        }
                    }
                }
                core_call(f_447d83, 0x445db1u);
                continue;
            }
        }
        /* 0x445dc2: the picked option's colours, the frame out. */
        core_call(f_445f1d, 0x445dc7u);
        core_call(palette_out, 0x445dccu);
        frame_out(0x445dccu, 0x445df4u);
        (void)sub32(rd32(0x515634u), 0);
        if (!flag(R_ZF)) continue;
        if (pressed(4) || pressed(5) || word_is1(P1_FIRE)) {
            WR_REG(R_EBX, 4, logic32(0));
            leave(0x445e7eu, rd32(0x515630u));
            break;
        }
        WR_REG(R_EAX, 4, rd8(G_BINDINGS + 6));
        uint32_t ebx = (uint32_t)rd8(G_KEYS + EAX) << 8;
        (void)logic32(0);
        test8((uint8_t)(ebx >> 8));
        if (!ebx) {
            ebx = (uint32_t)rd8(P1_PREV) << 8;
            test8((uint8_t)(ebx >> 8));
        }
        if (!ebx) {
            WR_REG(R_EAX, 4, rd8(G_BINDINGS + 7));
            ebx = rd8(G_KEYS + EAX);
            test8((uint8_t)ebx);
            if (!ebx) {
                ebx = rd8(P1_NEXT);
                test8((uint8_t)ebx);
            }
        }
        if (ebx) {
            WR_REG(R_EBX, 4, ebx);
            leave(0x445e7eu, rd32(0x515630u));
            break;
        }
        WR_REG(R_EBX, 4, 0);
        if (pressed(0x19)) {
            leave(0x445e62u, 0xffffffffu);
            WR_REG(R_EBX, 4, logic32(0));
            break;
        }
    }
    x86_ret();
}

/* A player's letter of the name (0x444b5f): its place in the alphabet moved
 * on or back and wrapped, then on fire the letter is added to the
 * name and the cursor moves on (three letters end the entry), else the
 * cursor blinks. `p` holds the player's fields. */
typedef struct {
    uint32_t place, out, x, y, count, bit, fire, next, prev;
    uint32_t reader_ret, wrap_ret, redraw_ret, blink_ret;
} name_entry;
static const name_entry k_name[2] = {
    {0x5181e0u, 0x5181e4u, 0x5181ecu, 0x5181f0u, 0x5181e8u, 1, P1_FIRE, P1_NEXT, P1_PREV,
     0x444b8du, 0x444baeu, 0x444bdbu, 0x444c36u},
    {0x5181f4u, 0x5181f8u, 0x518200u, 0x518204u, 0x5181fcu, 2, P2_FIRE, P2_NEXT, P2_PREV,
     0x444c54u, 0x444c75u, 0x444ca2u, 0x444cfdu},
};
/* The cursor's text at 0x518208: x, y, the letter (STOSD, STOSD, MOVSB). */
static void cursor_text(const name_entry *n)
{
    wr32(0x518208u, rd32(n->x));
    WR_REG(R_EAX, 4, rd32(n->y));
    wr32(0x51820cu, EAX);
    const uint32_t esi = rd32(n->place);
    wr8(0x518210u, rd8(esi));
    WR_REG(R_ESI, 4, esi + 1);
    WR_REG(R_EDI, 4, 0x518211u);
}
static void name_letter(const name_entry *n, uint32_t scheme, uint32_t readers)
{
    const uint32_t entry = add32(rd32(scheme), readers);
    WR_REG(R_ESI, 4, entry);
    core_callind(rd32(entry), n->reader_ret);
    uint32_t esi = rd32(n->place);
    if (word_is1(n->next)) esi = inc32(esi);
    if (word_is1(n->prev)) esi = dec32(esi);
    WR_REG(R_ESI, 4, esi);
    core_call(f_444e39, n->wrap_ret);
    wr32(n->place, ESI);
    if (!word_is1(n->fire)) {
        cursor_text(n);
        core_call(f_444d33, n->blink_ret);
        return;
    }
    cursor_text(n);
    core_call(f_444dc5, n->redraw_ret);
    uint32_t edi = rd32(n->out);
    const uint32_t esi2 = rd32(n->place);
    uint32_t eax = rd8(esi2);
    wr8(edi, (uint8_t)eax);
    edi++;
    wr32(n->out, edi);
    WR_REG(R_EDI, 4, edi);
    WR_REG(R_ESI, 4, esi2);
    eax = sub32(eax, 0x20);
    eax = rd32(eax * 8 + 0x5107c0u);
    WR_REG(R_EAX, 4, eax);
    wr32(n->x, add32(rd32(n->x), eax));
    wr32(n->count, inc32(rd32(n->count)));
    (void)sub32(rd32(n->count), 3);
    if (!flag(R_ZF)) {
        cursor_text(n);
        core_call(f_444d33, n->blink_ret);
        return;
    }
    wr32(0x5181d8u, logic32(rd32(0x5181d8u) ^ n->bit));
}

/* 0x444b5f: the hall of fame's names, three letters each, of the players
 * whose bits 0x5181d8 holds (cleared as each name ends); 0x5181dc counts
 * the frames for the cursor's blinking. */
HAND_FN(444b5f)
{
    do {
        core_call(f_40b7e4, 0x444b64u);
        core_call(palette_out, 0x444b69u);
        wr32(0x5181dcu, inc32(rd32(0x5181dcu)));
        test32(rd32(0x5181d8u), 1);
        if (!flag(R_ZF)) name_letter(&k_name[0], G_SCHEME, P1_READERS);
        test32(rd32(0x5181d8u), 2);
        if (!flag(R_ZF)) name_letter(&k_name[1], G_SCHEME2, P2_READERS);
        frame_out(0x444cfdu, 0x444d25u);
        (void)sub32(rd32(0x5181d8u), 0);
    } while (!flag(R_ZF));
    x86_ret();
}

/* 0x44590c: a line of options (0x445987: player 1's, EBX = 0x46ff84, in the
 * colour of the frame's step in a cycle of four), until 0x446e32 finds a
 * key (EAX, not negative). */
HAND_FN(44590c)
{
    do {
        x86_push(EBP);
        x86_push(EDI);
        core_call(f_40b7e4, 0x445913u);
        core_call(palette_out, 0x445918u);
        WR_REG(R_EBX, 4, rd32(0x46ff84u));
        WR_REG(R_ECX, 4, 1);
        WR_REG(R_EBP, 4, 0x46f470u);
        const uint32_t eax = logic32(rd32(0x50f2a0u) & 3);
        WR_REG(R_EAX, 4, rd32(eax * 4 + 0x515750u));
        wr32(0x46ff6cu, EAX);
        core_call(f_445987, 0x445941u);
        frame_out(0x445941u, 0x445969u);
        core_call(f_446e32, 0x44596eu);
        WR_REG(R_EDI, 4, x86_pop());
        WR_REG(R_EBP, 4, x86_pop());
        (void)logic32(EAX);
    } while (flag(R_SF));
    x86_ret();
}
