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

/* 0x445987: ECX of the control-scheme screen's lines from EBX on: line EBX
 * names the key whose code is the dword at EBP + 4 EBX (its name from the
 * table at 0x517608, copied to 8 bytes into the line's text record at
 * 0x515b78[EBX], -1 after it), its box restored (0x515ad8[EBX]) and the text
 * drawn. EBX and ECX are left after the last line, as the original's loop
 * leaves them. */
static void key_lines(void)
{
    do {
        x86_push(ECX);
        x86_push(EBX);
        x86_push(EBP);
        WR_REG(R_EAX, 4, rd32(EBP + EBX * 4));
        WR_REG(R_ESI, 4, rd32(EAX * 4 + 0x517608u));
        WR_REG(R_EDI, 4, rd32(EBX * 4 + 0x515b78u));
        x86_push(EDI);
        WR_REG(R_EDI, 4, add32(EDI, 8));
        uint8_t al;
        do {                                                    /* LODSB, STOSB */
            al = rd8(ESI);
            WR_REG(R_EAX, 1, al);
            WR_REG(R_ESI, 4, ESI + 1);
            wr8(EDI, al);
            WR_REG(R_EDI, 4, EDI + 1);
            (void)logic32(al);
            set_flag(R_SF, (al & 0x80) != 0);
        } while (al);
        wr32(EDI, 0xffffffffu);
        WR_REG(R_ESI, 4, rd32(EBX * 4 + 0x515ad8u));
        core_call(f_445ed0, 0x4459b8u);
        WR_REG(R_ESI, 4, x86_pop());
        core_call(f_446cd7, 0x4459beu);
        WR_REG(R_EBP, 4, x86_pop());
        WR_REG(R_EBX, 4, x86_pop());
        WR_REG(R_ECX, 4, x86_pop());
        WR_REG(R_EBX, 4, inc32(EBX));
        WR_REG(R_ECX, 4, dec32(ECX));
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
        core_call(key_lines, 0x445941u);
        frame_out(0x445941u, 0x445969u);
        core_call(f_446e32, 0x44596eu);
        WR_REG(R_EDI, 4, x86_pop());
        WR_REG(R_EBP, 4, x86_pop());
        (void)logic32(EAX);
    } while (flag(R_SF));
    x86_ret();
}

/* ---- the menu command (0x4443ae) ------------------------------------------ */

/* The slide-in's start (0x446608) of the picture ESI = `picture`, with EBX =
 * `ebx`, from EDX = `edx` (the glow's brightness, 16.16), its steps and
 * frames (0x50f2b0, 0x50f2b4, 0x50f2a8); `slide`'s `wide`: the attract
 * screens' (0x23, 0x19, 27 frames), else the menus' (0x20, 0x20, 21
 * frames). `call`: the CALL's address. */
static void slide_steps(uint32_t picture, uint32_t ebx, uint32_t edx, uint32_t step0, uint32_t step1,
                        uint32_t frames, uint32_t call)
{
    WR_REG(R_EAX, 4, 0);
    WR_REG(R_EBX, 4, ebx);
    WR_REG(R_EDX, 4, edx);
    WR_REG(R_ESI, 4, picture);
    wr32(0x46ff5cu, 0x96ab8b5du);
    wr32(0x50f2b0u, step0);
    wr32(0x50f2b4u, step1);
    wr32(0x50f2a8u, frames);
    core_call(f_446608, call + 5);
}
static void slide(uint32_t picture, uint32_t edx, bool wide, uint32_t call)
{
    slide_steps(picture, 0, edx, wide ? 0x23 : 0x20, wide ? 0x19 : 0x20, wide ? 0x1b : 0x15, call);
}
/* The text whose records the list `list` points to (0x4468c1) in the font
 * `font` (0x510998 or 0x5109b4), then revealed (0x445aca, the next CALL);
 * EAX: 1 for the quit key. */
static uint32_t page(uint32_t list, uint32_t font, uint32_t call)
{
    WR_REG(R_ESI, 4, list);
    wr32(0x510994u, font);
    core_call(f_4468c1, call + 5);
    core_call(f_445aca, call + 10);
    return EAX;
}
static uint32_t reveal(uint32_t call)
{
    core_call(f_445aca, call + 5);
    return EAX;
}
/* The timed screen (0x445bf1) for `frames` frames; EAX: 0, or 1 / 2 for the
 * quit key / fire. */
static uint32_t timed(uint32_t frames, uint32_t call)
{
    wr32(0x517c48u, frames);
    core_call(f_445bf1, call + 5);
    return EAX;
}
/* The blinking prompt (0x445b4b) from `from` to `to`; EAX as timed's. */
static uint32_t prompt(uint32_t from, uint32_t to, uint32_t call)
{
    wr32(0x517c40u, from);
    wr32(0x517c44u, to);
    core_call(f_445b4b, call + 5);
    return EAX;
}
/* An option list's fields: the last option, the last shown, the picked one,
 * the texts and boxes, the colour cycle's colours and places. */
static void option_list(uint32_t last, uint32_t pick, uint32_t texts, uint32_t boxes)
{
    wr32(0x51562cu, last);
    wr32(0x51561cu, last);
    wr32(0x515630u, pick);
    wr32(0x515634u, 0);
    wr32(0x515638u, texts);
    wr32(0x51563cu, boxes);
    wr32(0x515640u, 0x515750u);
    wr32(0x515644u, 0x14);
    wr32(0x515648u, 0x14);
    wr32(0x51564cu, 0xc);
}
/* The option list run (0x445c73): EAX the pick (negative to leave), BL / BH
 * the controls when left or right ended it (EBX 0 otherwise). */
static uint32_t options(uint32_t call)
{
    core_call(f_445c73, call + 5);
    return EAX;
}
static bool left_right_pressed(void)      /* EBX not 0, but neither BL nor BH 1 */
{
    return EBX && RD_REG(0x0c, 1) != 1 && RD_REG(0x0d, 1) != 1;
}
/* A slider (0x44535c) at (0x140, `y`) showing the volume at `setting`. */
static void slider(uint32_t y, uint32_t setting, uint32_t call)
{
    WR_REG(R_EDX, 4, 0x140);
    WR_REG(R_EBX, 4, y);
    WR_REG(R_EAX, 4, rd32(setting));
    core_call(f_44535c, call + 5);
}

/* 0x445e84: the picked option flashes (a sound, the white colours, a count
 * of 0x20) and the list runs out its count. */
static void pick_flash(void)
{
    core_call(f_447d3b, 0x445e89u);
    wr32(0x515640u, 0x515768u);
    wr32(0x515644u, 0xc);
    wr32(0x515648u, 0xc);
    wr32(0x51564cu, 0xc);
    wr32(0x515634u, 0x20);
    core_call(f_445c73, 0x445ec0u);
    x86_ret();
}
/* 0x445e84 with EAX kept on the stack around it, as the callers do. */
static void pick_flash_keep(uint32_t call)
{
    x86_push(EAX);
    core_call(pick_flash, call + 5);
    WR_REG(R_EAX, 4, x86_pop());
}

/* 0x445a5f: the menu mode's start: the shell's 0x4011db eight times over
 * the pages from 0x556ac4 to the back buffer (0x408ef2), the key
 * histories cleared, the CD volume applied, the frame count cleared, then
 * (falling into it) 0x445a93. */
static void menu_start(void)
{
    WR_REG(R_EBX, 4, 8);
    WR_REG(R_ESI, 4, rd32(0x556ac4u));
    WR_REG(R_ECX, 4, rd32(0x55b610u));
    wr32(0x46ffb0u, 0x4011dbu);
    core_call(f_408ef2, 0x445a7fu);
    core_call(f_40b81c, 0x445a84u);
    core_call(f_409639, 0x445a89u);
    wr32(0x50f2a0u, 0);
    f_445a93();                                             /* falls into it */
}
/* 0x445a04: the back buffer cleared and slid in over the screen. */
static void menu_leave_picture(void)
{
    WR_REG(R_EDI, 4, rd32(0x55b610u));
    WR_REG(R_EAX, 4, 0);
    WR_REG(R_ECX, 4, rd32(0x55b5e0u) >> 2);
    while (ECX) {                                           /* REP STOSD */
        wr32(EDI, 0);
        WR_REG(R_EDI, 4, EDI + 4);
        WR_REG(R_ECX, 4, ECX - 1);
    }
    slide(rd32(0x55b610u), 0, true, 0x445a54u);
    reveal(0x445a59u);
    x86_ret();
}

/* The attract screens: a picture slid in, its texts revealed, a prompt.
 * EAX: 1 for the quit key, 2 for fire, as the screens' loops return. */
static void attract_title(void)                             /* 0x4444ae */
{
    slide(rd32(0x55b5fcu), 0xc00000u, true, 0x4444ebu);
    if (reveal(0x4444f0u) != 1) prompt(0x30, 0x21c, 0x44450eu);
    x86_ret();
}
static void attract_story(void)                             /* 0x444514 */
{
    slide(rd32(0x55b600u), 0xc00000u, true, 0x444551u);
    if (page(0x517ed8u, 0x5109b4u, 0x444565u) != 1) page(0x517ee0u, 0x510998u, 0x444583u);
    x86_ret();
}
static void attract_one_page(uint32_t picture, uint32_t list, uint32_t call)
{
    slide(rd32(picture), 0xc00000u, true, call);
    page(list, 0x5109b4u, call + 0x14);
    x86_ret();
}
static void attract_third(void) { attract_one_page(0x55b60cu, 0x518190u, 0x4445cbu); }   /* 0x44458e */
static void attract_fourth(void) { attract_one_page(0x55b608u, 0x5181b4u, 0x444627u); }  /* 0x4445ea */

/* 0x444646: the credits, five pictures of pages; each page's two fonts
 * alternate. Any quit key or fire ends them (EAX 1 or 2). */
static void credits(void)
{
    static const struct { uint32_t slide, list[4], timed, frames; } k_pages[] = {
        { 0x444720u, { 0x518250u, 0x518258u, 0x518260u, 0x518268u }, 0x4447b7u, 0x5a },
        { 0x444801u, { 0x518274u, 0x51827cu }, 0x444854u, 0x5a },
        { 0x44489eu, { 0x518288u, 0x518290u }, 0x4448edu, 0x5a },
    };
    slide(rd32(0x55b604u), 0xc00000u, true, 0x444683u);
    if (page(0x518240u, 0x510998u, 0x444697u) == 1) goto out;
    if (page(0x518248u, 0x5109b4u, 0x4446b9u) == 1) goto out;
    if (timed(0x5a, 0x4446d6u)) goto out;
    for (size_t p = 0; p < sizeof k_pages / sizeof k_pages[0]; p++) {
        slide(rd32(0x55b604u), 0, false, k_pages[p].slide);
        for (unsigned i = 0; i < 4 && k_pages[p].list[i]; i++)
            if (page(k_pages[p].list[i], i & 1 ? 0x5109b4u : 0x510998u, k_pages[p].slide + 0x14 + 0x22 * i) == 1)
                goto out;
        if (timed(k_pages[p].frames, k_pages[p].timed)) goto out;
    }
    slide(rd32(0x55b604u), 0, false, 0x444933u);
    if (reveal(0x444938u) != 1) timed(0x1e, 0x44494cu);
out:
    x86_ret();
}

/* 0x444aab / 0x444b05: the player's score (0x470050 / 0x4701a8) takes its
 * place in the hall of fame (0x444a7c) if it qualifies: the name blank, the
 * level the player reached (0x4c1d9c / 0x4c1da0) in its fourth byte, the name
 * entry's fields set (the place for the line at 0x82 + 0x1e per place) and
 * the player's bit set in 0x5181d8. */
static void hall_of_fame_place(unsigned player)
{
    const uint32_t f = player * 0x14;
    WR_REG(R_EAX, 4, rd32(player ? 0x4701a8u : 0x470050u));
    core_call(f_444a7c, player ? 0x444b0fu : 0x444ab5u);
    if (flag(R_CF)) {
        wr32(EBP, 0x20202020u);
        WR_REG(R_EBX, 1, rd8(player ? 0x4c1da0u : 0x4c1d9cu));
        wr8(EBP + 3, (uint8_t)EBX);
        wr32(EBP + 4, EAX);
        wr32(0x5181e4u + f, EBP);
        wr32(0x5181e0u + f, 0x518216u);
        wr32(0x5181ecu + f, 0xbe);
        WR_REG(R_EDX, 4, EDX * 0x1e + 0x82);
        wr32(0x5181f0u + f, EDX);
        wr32(0x5181e8u + f, 0);
        wr32(0x5181d8u, rd32(0x5181d8u) | (player ? 2 : 1));
    }
    x86_ret();
}
static void hall_of_fame_place1(void) { hall_of_fame_place(0); }
static void hall_of_fame_place2(void) { hall_of_fame_place(1); }

/* 0x445691: a player's control scheme (0x515930: 1 or 2; the scheme's
 * offset at 0x51592c): its name picked from the schemes the joysticks
 * allow (0x55cbdc of them), and the custom scheme's six keys redefined. */
static void control_scheme(void)
{
    core_call(f_4457db, 0x445696u);
    slide(rd32(0x55b604u), 0xa00000u, false, 0x4456d3u);
    WR_REG(R_EAX, 4, rd32(0x515930u) + 0x30);
    WR_REG(R_EDI, 4, 0x51597fu);
    wr8(0x51597fu, (uint8_t)EAX);
    if (page(0x515934u, 0x5109b4u, 0x4456f6u) == 1) goto out;
    if (page(0x51593cu, 0x510998u, 0x445718u) == 1) goto out;
    WR_REG(R_EBX, 4, 0);
    WR_REG(R_ECX, 4, 8);
    WR_REG(R_EDX, 4, rd32(0x51592cu));
    WR_REG(R_EBP, 4, rd32(EDX + 0x517550u));
    wr32(0x46ff6cu, 0xc);
    core_call(key_lines, 0x445750u);
    option_list(1, 0, 0x51593cu, 0x515968u);
    for (;;) {
        for (;;) {                                          /* 0x4457b4 */
            if ((int32_t)options(0x4457b4u) < 0) goto out;
            if (left_right_pressed()) continue;
            if (EAX == 1) {                                 /* 0x445975 */
                if (EBX) continue;
                core_call(pick_flash, 0x445982u);
                goto out;
            }
            WR_REG(R_ECX, 4, rd32(0x515648u));              /* 0x445806 */
            wr32(0x515644u, ECX);
            if (EBX) break;
            if (rd32(0x51592cu) != 0x14) continue;
            core_call(f_447d5f, 0x44589du);                 /* the custom keys */
            wr32(0x515634u, 5);
            core_call(f_445c73, 0x4458acu);
            WR_REG(R_EDI, 4, 0x46f470u);
            WR_REG(R_EBP, 4, 0x46f462u);
            wr32(0x46ff84u, 0);
            do {
                x86_push(EDI);
                x86_push(EBP);
                core_call(f_44590c, 0x4458c7u);
                wr32(EDI, EAX);
                wr8(EBP, (uint8_t)EAX);
                WR_REG(R_EBX, 4, rd32(0x46ff84u));
                WR_REG(R_ECX, 4, 1);
                WR_REG(R_EBP, 4, 0x46f470u);
                wr32(0x46ff6cu, 0xc);
                core_call(key_lines, 0x4458ebu);
                core_call(f_447d83, 0x4458f0u);
                WR_REG(R_EBP, 4, x86_pop());
                WR_REG(R_EDI, 4, x86_pop());
                WR_REG(R_EBP, 4, EBP + 1);
                WR_REG(R_EDI, 4, EDI + 4);
                wr32(0x46ff84u, rd32(0x46ff84u) + 1);
            } while (rd32(0x46ff84u) != 6);
        }
        core_call(f_447d5f, 0x44581bu);                     /* the next scheme the joysticks allow */
        uint32_t eax = rd32(0x51592cu);
        for (;;) {
            if (RD_REG(0x0d, 1) == 1) {
                eax -= 4;
                if ((int32_t)eax < 0) eax = 0x14;
            } else {
                eax += 4;
                if ((int32_t)eax >= 0x18) eax = 0;
            }
            const uint32_t sticks = rd32(0x55cbdcu);  /* schemes 0 and 4 are the joysticks' */
            if (sticks >= 2 || eax >= 8) break;
            if (sticks >= 1 && eax == 0) break;
        }
        WR_REG(R_EAX, 4, eax);
        wr32(0x51592cu, eax);
        core_call(f_4457db, 0x445861u);
        WR_REG(R_EBX, 4, 0);
        WR_REG(R_ECX, 4, 8);
        WR_REG(R_EDX, 4, rd32(0x51592cu));
        WR_REG(R_EBP, 4, rd32(EDX + 0x517550u));
        wr32(0x46ff6cu, 0xc);
        core_call(key_lines, 0x445886u);
    }
out:
    x86_ret();
}

/* The volume sliders' step: BL less BH (the controls' low bits) times 0x200
 * added to the setting, kept within 0..0xffff; false if they cancel. */
static bool volume_step(uint32_t setting)
{
    WR_REG(R_EBX, 4, EBX & 0x101);
    const int8_t d = (int8_t)(RD_REG(0x0c, 1) - RD_REG(0x0d, 1));
    WR_REG(R_EBX, 1, (uint8_t)d);
    if (!d) return false;
    int32_t v = (int32_t)d * 0x200 + (int32_t)rd32(setting);
    if (v < 0) v = 0;
    if (v > 0xffff) v = 0xffff;
    WR_REG(R_EBX, 4, (uint32_t)v);
    wr32(setting, (uint32_t)v);
    return true;
}

/*
 * Core_Cmd09_Menu (0x4443ae): the menu mode. After a game whose score
 * qualifies, the hall of fame takes the names; then the attract screens
 * repeat (the title, the story, the prompt, ...) until the quit key leaves
 * the game (0x556ae8 = 1) or fire brings the main menu: start (0x556ae8 =
 * 0), or the options: display mode, volumes, difficulty, controls (each
 * player's scheme, the number of players). Plain C over the register-level
 * screens, each call made as the original makes it.
 */
HAND_FN(4443ae)
{
    const entry_regs regs = entry_regs_save();
    uint32_t r, result;
    core_call(menu_start, 0x4443b3u);
    if (rd32(0x556aecu)) {                                  /* 0x444952: after a game */
        wr32(0x5181d8u, 0);
        if (rd32(0x46f440u) == 1) core_call(hall_of_fame_place1, 0x444988u);
        else if (rd32(0x470050u) < rd32(0x4701a8u)) {
            core_call(hall_of_fame_place2, 0x444983u);
            core_call(hall_of_fame_place1, 0x444988u);
        } else {
            core_call(hall_of_fame_place1, 0x444977u);
            core_call(hall_of_fame_place2, 0x44497cu);
        }
        core_call(f_446e5a, 0x44498du);
        if (rd32(0x5181d8u)) {
            wr16(0x556b2cu, 2);
            shell(0x401145u, 0x4449b2u);
            core_call(attract_story, 0x4449b7u);
            if (EAX != 1 && EAX != 2) {
                wr32(0x5181dcu, 0);
                core_call(f_444b5f, 0x4449d0u);
                core_call(f_446e5a, 0x4449d5u);
                prompt(0x30, 0x1e0, 0x4449e9u);
            }
            wr16(0x556b2cu, 3);
            shell(0x401145u, 0x444a06u);
            if (EAX == 1) goto quit;
            if (EAX == 2) goto main_menu;
            goto attract;
        }
        wr16(0x556b2cu, 3);
        shell(0x401145u, 0x444a35u);
        core_call(attract_story, 0x444a3au);
        if (EAX == 1) goto quit;
        if (EAX == 2) goto main_menu;
        r = prompt(0x30, 0x30c, 0x444a60u);
        if (r == 1) goto quit;
        if (r == 2) goto main_menu;
        goto attract;
    }
    core_call(f_446e5a, 0x4443c5u);
    wr16(0x556b2cu, 3);
    shell(0x401145u, 0x4443ddu);
attract:                                                    /* 0x4443dd */
    for (;;) {
        static const struct { rt_func fn; uint32_t ret; } k_screens[] = {
            { attract_title, 0x4443e2u }, { attract_story, 0x4443f9u },
        };
        for (size_t i = 0; i < 2; i++) {
            core_call(k_screens[i].fn, k_screens[i].ret);
            if (EAX == 1) goto quit;
            if (EAX == 2) goto main_menu;
        }
        r = prompt(0x30, 0x30c, 0x44441fu);
        if (r == 1) goto quit;
        if (r == 2) goto main_menu;
        core_call(attract_third, 0x44443bu);
        if (EAX == 1) goto quit;
        if (EAX == 2) goto main_menu;
        if (timed(0x1e0, 0x444457u)) goto main_menu;
        core_call(attract_fourth, 0x444469u);
        if (EAX == 1) goto quit;
        if (EAX == 2) goto main_menu;
        if (timed(0x168, 0x444485u)) goto main_menu;
        core_call(credits, 0x444497u);
        if (EAX == 1) goto quit;
        if (EAX == 2) goto main_menu;
    }

main_menu:                                                  /* 0x444e54 */
    slide(rd32(0x55b604u), 0xa00000u, false, 0x444e91u);
    if (page(0x5156f4u, 0x510998u, 0x444ea5u) == 1) goto quit;
    option_list(1, 0, 0x5156f4u, 0x515700u);
    do {
        if (options(0x444f1cu) == 0xffffffffu) goto quit;
    } while (EBX);
    pick_flash_keep(0x444f2fu);
    if (EAX == 0) goto start;
option_menu:                                                /* 0x444f3e */
    slide(rd32(0x55b604u), 0xa00000u, false, 0x444f7bu);
    if (page(0x515778u, 0x510998u, 0x444f8fu) == 1) goto main_menu;
    option_list(4, 0, 0x515778u, 0x515790u);
    do options(0x445006u); while (EBX);
    if ((int32_t)EAX < 0) goto main_menu;
    pick_flash_keep(0x445018u);
    switch (EAX) {
    case 0: goto controls;
    case 1: goto display;
    case 2: goto volumes;
    case 3: goto difficulty;
    case 4: goto main_menu;
    default: rt_fail("menu: option outside the jump table", __FILE__, __LINE__);
    }

display:                                                    /* 0x445039 */
    slide(rd32(0x55b604u), 0xa00000u, false, 0x445076u);
    {
        const uint32_t last = rd32(0x556b4cu) - 1;
        WR_REG(R_EAX, 4, last);
        WR_REG(R_EBX, 4, last > 9 ? 9 : last);
        WR_REG(R_ECX, 4, rd32(0x46ec04u));
        option_list(last, ECX, 0x55b620u, 0x55b6f0u);
        wr32(0x51561cu, EBX);
        wr32(0x515620u, 0x1e);
        core_call(f_445f57, 0x4450f9u);
    }
    if (page(0x515650u, 0x510998u, 0x445108u) != 1) {
        do options(0x445117u); while (EBX);
        if ((int32_t)EAX >= 0) {
            if (EAX != rd32(0x46ec04u)) {
                wr32(0x46ec04u, EAX);
                wr32(0x55c370u, 0);
            }
            core_call(pick_flash, 0x445140u);
        }
    }
    core_call(f_445fd7, 0x445145u);
    goto option_menu;

volumes:                                                    /* 0x44514a */
    slide(rd32(0x55b604u), 0xa00000u, false, 0x445187u);
    if (page(0x515c48u, 0x510998u, 0x44519bu) == 1) goto option_menu;
    slider(0xc3, 0x46ec08u, 0x4451bdu);
    slider(0xeb, 0x46ec0cu, 0x4451d1u);
    option_list(2, 0, 0x515c48u, 0x515c58u);
    for (;;) {                                              /* 0x44523a */
        if ((int32_t)options(0x44523au) < 0) goto option_menu;
        if (EAX == 0) {                                     /* music */
            if (!rd32(0x55c814u) || !rd32(0x55c818u)) continue;
            if (RD_REG(0x0c, 1) == 2 || RD_REG(0x0d, 1) == 2) shell(0x4010c8u, 0x445285u);
            if (!volume_step(0x46ec08u)) continue;
            slider(0xc3, 0x46ec08u, 0x4452c7u);
        } else if (EAX == 1) {                              /* CD */
            if (!rd32(0x55c81cu) || !rd32(0x55c820u)) continue;
            if (!volume_step(0x46ec0cu)) continue;
            shell(0x401235u, 0x445331u);
            slider(0xeb, 0x46ec0cu, 0x445340u);
        } else if (EAX == 2) {                              /* back */
            if (EBX) continue;
            core_call(pick_flash, 0x445357u);
            goto option_menu;
        } else rt_fail("menu: volume option outside the jump table", __FILE__, __LINE__);
    }

difficulty:                                                 /* 0x4453f6 */
    slide(rd32(0x55b604u), 0xa00000u, false, 0x445433u);
    if (page(0x5174c8u, 0x510998u, 0x445447u) == 1) goto option_menu;
    WR_REG(R_ECX, 4, rd32(0x556abcu));
    option_list(2, ECX, 0x5174c8u, 0x5174d8u);
    if ((int32_t)options(0x4454c0u) < 0) goto option_menu;
    wr32(0x556abcu, EAX);
    core_call(pick_flash, 0x4454d7u);
    goto option_menu;

controls:                                                   /* 0x4454e1 */
    core_call(f_4455e0, 0x4454e6u);
    slide(rd32(0x55b604u), 0xa00000u, false, 0x445523u);
    if (page(0x515858u, 0x510998u, 0x445537u) == 1) goto option_menu;
    option_list(3, 0, 0x515858u, 0x51586cu);
    for (;;) {                                              /* 0x4455ae */
        if ((int32_t)options(0x4455aeu) < 0) goto option_menu;
        if (left_right_pressed()) continue;
        switch (EAX) {
        case 0:                                             /* 0x4455fc: one or two players */
            wr32(0x515644u, rd32(0x515648u));
            WR_REG(R_EAX, 4, rd32(0x515648u));
            core_call(f_447d5f, 0x44560bu);
            wr32(0x46f440u, rd32(0x46f440u) ^ 3);
            core_call(f_4455e0, 0x445617u);
            continue;
        case 1:                                             /* 0x445619, 0x44564a: a player's scheme */
        case 2: {
            if (EBX) continue;
            const uint32_t scheme = EAX == 1 ? G_SCHEME : G_SCHEME2, player = EAX;
            core_call(pick_flash, player == 1 ? 0x445622u : 0x445657u);
            WR_REG(R_EAX, 4, rd32(scheme));
            wr32(0x51592cu, EAX);
            wr32(0x515930u, player);
            core_call(control_scheme, player == 1 ? 0x44563bu : 0x445670u);
            WR_REG(R_EAX, 4, rd32(0x51592cu));
            wr32(scheme, EAX);
            goto controls;
        }
        case 3:                                             /* 0x44567f: back */
            if (EBX) continue;
            core_call(pick_flash, 0x44568cu);
            goto option_menu;
        default: rt_fail("menu: control option outside the jump table", __FILE__, __LINE__);
        }
    }

start:                                                      /* 0x4459c6 */
    core_call(menu_leave_picture, 0x4459cbu);
    shell(0x401104u, 0x4459dau);
    result = 0;
    goto leave_menu;
quit:                                                       /* 0x4459e5 */
    core_call(menu_leave_picture, 0x4459eau);
    shell(0x401104u, 0x4459f9u);
    result = 1;
leave_menu:
    wr32(0x556ae8u, result);
    entry_regs_restore(&regs);
    x86_ret();
}

/* ---- the menu mode's set-up (0x44607a) and the ending (0x446195) ---------- */

/* The menu mode's set-up: three logos slid in and shown in turn, the quit
 * key ending it (fire only skips a logo's wait). */
HAND_FN(44607a)
{
    static const struct { uint32_t picture, ebx, edx, step1, frames, call, wait, wait_call; } k_logos[] = {
        {0x55b5f0u, 0, 0xc00000u, 0x19, 0x1b, 0x4460bcu, 0xb4, 0x4460d9u},
        {0x55b5f8u, 0x20000u, 0, 0x0f, 0x6b, 0x44611bu, 0xdc, 0x446134u},
        {0x55b5f4u, 0, 0, 0x14, 0x22, 0x446176u, 0x32, 0x44618fu},
    };
    const entry_regs regs = entry_regs_save();
    core_call(f_445a93, 0x44607fu);
    for (size_t i = 0; i < sizeof k_logos / sizeof k_logos[0]; i++) {
        slide_steps(rd32(k_logos[i].picture), k_logos[i].ebx, k_logos[i].edx, 0x23, k_logos[i].step1,
                    k_logos[i].frames, k_logos[i].call);
        if (reveal(k_logos[i].call + 5) == 1) break;
        timed(k_logos[i].wait, k_logos[i].wait_call);
    }
    entry_regs_restore(&regs);
    x86_ret();
}

/* The ending: both players' level set to 6, the music (0x401145 with
 * 0x556b2c = 0x10), a picture, then six screens of the same picture with one
 * or two texts (the second in the other font), each shown for a while; the
 * quit key on a picture, or any key on a text, skips to the last picture,
 * which leaves as the menu does. */
HAND_FN(446195)
{
    /* The CALLs' addresses: the slide-in, the texts' (list[0] in the font
     * 0x5109b4, list[1] in 0x510998; 0 for none), the wait. */
    static const struct { uint32_t slide, list[2], text_call[2], wait, wait_call; } k_screens[] = {
        {0x44625eu, {0x518478u, 0x518480u}, {0x446280u, 0x4462a1u}, 0x168, 0x4462bdu},
        {0x4462ffu, {0, 0x518494u}, {0, 0x446321u}, 0x1a4, 0x44633du},
        {0x44637fu, {0x5184a0u, 0x5184a8u}, {0x4463a1u, 0x4463c2u}, 0x12c, 0x4463deu},
        {0x446420u, {0x5184b4u, 0x5184bcu}, {0x446442u, 0x446463u}, 0x12c, 0x44647fu},
        {0x4464c1u, {0x5184ccu, 0x5184d4u}, {0x4464e3u, 0x446504u}, 0x1a4, 0x446520u},
        {0x446562u, {0, 0x518500u}, {0, 0x446580u}, 0x168, 0x446598u},
    };
    const entry_regs regs = entry_regs_save();
    wr32(0x4c1d9cu, 6);
    wr32(0x4c1da0u, 6);
    core_call(f_445a93, 0x4461aeu);
    wr16(0x556b2cu, 0x10);
    shell(0x401145u, 0x4461c6u);
    slide(rd32(0x55b614u), 0xc00000u, true, 0x446203u);
    if (reveal(0x446208u) != 1) timed(0x12c, 0x44621cu);
    for (size_t i = 0; i < sizeof k_screens / sizeof k_screens[0]; i++) {
        slide(rd32(0x55b618u), 0xc00000u, true, k_screens[i].slide);
        if (reveal(k_screens[i].slide + 5) == 1) goto last;
        for (unsigned t = 0; t < 2; t++)
            if (k_screens[i].list[t] && page(k_screens[i].list[t], t ? 0x510998u : 0x5109b4u, k_screens[i].text_call[t]))
                goto last;
        timed(k_screens[i].wait, k_screens[i].wait_call);
    }
last:
    slide(rd32(0x55b618u), 0xc00000u, true, 0x4465dau);
    reveal(0x4465dfu);
    timed(0x14, 0x4465eeu);
    core_call(menu_leave_picture, 0x4465f8u);
    shell(0x401104u, 0x446607u);
    entry_regs_restore(&regs);
    x86_ret();
}
