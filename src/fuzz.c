/*
 * Fuzz check of hand-written core functions (ASTRO_FUZZ, see
 * docs/recompiler.md, "Coverage").
 *
 * Some paths of the hand-written functions are never reached by the
 * recordings: lists that are always empty, full tables, null pointers, clamps.
 * Here each listed function is called many times on random but consistent
 * inputs: its tables and registers are filled in with edge values (counts that
 * match the live entries, a free slot where the code scans for one, non-zero
 * divisors), the way the game could leave them. In the differential build
 * every call goes through the checking wrapper, so each one is compared with
 * the generated version; in the coverage build the gcov counts show which
 * paths the fuzzing reached.
 *
 *   ASTRO_FUZZ=all | <name>[,<name>...]   functions (names as in replaced.h)
 *   ASTRO_FUZZ_ITER=<n>                   calls per function (default 2000)
 *   ASTRO_FUZZ_SEED=<n>                   random seed (default 1)
 *
 * Runs after the shell's start-up (the core initialised, no level loaded)
 * and exits.
 */
#include "astro.h"
#include "core.h"
#include "fuzz.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCRATCH   0x03800000u      /* free emulated memory: synthetic records */
#define SCRATCH2  0x03400000u      /* and a second area (copy destinations)    */

/* ---- random values ---------------------------------------------------------- */
static uint64_t rng = 1;
static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (uint32_t)(rng >> 16);
}
static uint32_t below(uint32_t n) { return n ? rnd() % n : 0; }
static bool chance(unsigned pct) { return below(100) < pct; }

/* Values near the boundaries the code tests, else small or arbitrary ones. */
static uint16_t edge16(void)
{
    static const uint16_t k[] = {0, 1, 2, 3, 4, 7, 8, 9, 10, 11, 12, 0x10, 0x1f, 0x20, 0x21, 0x7f, 0x80, 0x84,
                                 0xff, 0x100, 0xb3f, 0xb40, 0x7ffe, 0x7fff, 0x8000, 0x8001, 0xff74, 0xff7b,
                                 0xff7c, 0xff7d, 0xfff6, 0xfffc, 0xfffe, 0xffff};
    switch (below(3)) {
    case 0: return k[below(sizeof k / sizeof k[0])];
    case 1: return (uint16_t)(below(0x200) - 0x100);
    default: return (uint16_t)rnd();
    }
}
static uint32_t edge32(void)
{
    static const uint32_t k[] = {0, 1, 2, 3, 4, 0x20, 0x8000, 0xffff, 0x10000, 0x1b5ffff, 0x1b60000, 0x1b60001,
                                 0x7fffffff, 0x80000000u, 0xfffffffcu, 0xfffffffeu, 0xffffffffu};
    switch (below(3)) {
    case 0: return k[below(sizeof k / sizeof k[0])];
    case 1: return (uint32_t)(int32_t)(int16_t)edge16() << (below(2) ? 16 : 0);
    default: return rnd();
    }
}
static void rand_bytes(uint32_t va, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) wr8(va + i, (uint8_t)rnd());
}
static void rand_words(uint32_t va, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) wr16(va + 2 * i, edge16());
}

/* Random general registers (ESP aside) and arithmetic flags; DF stays clear,
 * as the core keeps it. */
static void rand_regs(void)
{
    static const unsigned reg[] = {R_EAX, R_ECX, R_EDX, R_EBX, R_EBP, R_ESI, R_EDI};
    for (unsigned i = 0; i < sizeof reg / sizeof reg[0]; i++) WR_REG(reg[i], 4, chance(30) ? edge32() : rnd());
    static const unsigned fl[] = {R_CF, 0x202, R_ZF, R_SF, R_OF};
    for (unsigned i = 0; i < sizeof fl / sizeof fl[0]; i++) set_flag(fl[i], chance(50));
    set_flag(0x20a, false);
}

/*
 * A list of `n` slots of `stride` bytes from `first` (the address of slot 0),
 * a slot in use when its first word (`width` 2) or dword (4) is non-zero:
 * each slot is randomised (`fill`, else random words) and then marked used
 * with probability `pct_live` (a non-zero edge value) or free. With
 * `need_free` at least one slot stays free. Returns the number in use.
 */
static unsigned slots(uint32_t first, uint32_t stride, unsigned n, int width, unsigned pct_live, bool need_free,
                      void (*fill)(uint32_t e))
{
    unsigned live = 0;
    for (unsigned i = 0; i < n; i++) {
        const uint32_t e = first + i * stride;
        if (fill) fill(e); else rand_words(e, stride / 2);
        bool use = chance(pct_live);
        if (need_free && i == n - 1 && live == n - 1) use = false;
        if (width == 4) wr32(e, use ? (edge32() | (chance(50) ? 1u : 0x10000u)) : 0);
        else {
            uint16_t v = edge16();
            if (!v) v = 1;
            wr16(e, use ? v : 0);
        }
        live += use;
    }
    if (need_free && live == n) {                    /* n == 1 and it was used */
        if (width == 4) wr32(first, 0); else wr16(first, 0);
        live--;
    }
    return live;
}

/* ---- per-function inputs ---------------------------------------------------- */

/* The per-frame list steps: the counter = the live entries (sometimes fewer). */
static void list_step(uint32_t counter, uint32_t first, uint32_t stride, int width)
{
    const unsigned live = slots(first, stride, 1 + below(16), width, 60, false, NULL);
    unsigned count = live;
    if (count && chance(15)) count = 1 + below(count);
    wr16(counter, (uint16_t)count);
    wr32(G_GAME_TIME, rnd());
}
static void in_clear_finished_a(void) { list_step(0x4b0c60, 0x51e700, 0xc, 2); }
static void in_clear_finished_b(void) { list_step(0x4b0dc8, 0x51f354, 0xe, 2); }
static void in_step_entries_a(void) { list_step(0x4b08e4, 0x51db40, 0xc, 2); }
static void in_step_entries_b(void) { list_step(0x4b0aa0, 0x51e3d0, 0xc, 2); }
static void in_step_entries_c(void) { list_step(0x4b0ca8, 0x51ef34, 0x24, 2); }
static void in_step_entries_24(void)
{
    list_step(0x4b0a10, 0x51e070, 0x18, 4);
    for (uint32_t e = 0x51e070; e < 0x51e070 + 16 * 0x18; e += 0x18)    /* position + speed = 0 */
        if (chance(15)) wr32(e + 8, 0u - rd32(e));
    wr8(0x4b0a16, (uint8_t)(1 + below(chance(50) ? 4 : 255)));           /* a divisor */
}
static void in_step_entries_14(void)
{
    list_step(0x4b0c94, 0x51ed90, 0xe, 2);
    wr8(0x4b0c9a, (uint8_t)(1 + below(chance(50) ? 4 : 255)));
    wr8(0x4b0c9b, (uint8_t)(1 + below(chance(50) ? 4 : 255)));
}
/* 41bd40: the word at +0x16 picks a pointer from the table at 0x4b16b8 to a
 * record with a limit (+0x18) and a step (+0x1c). */
static void deadline_entry(uint32_t e)
{
    rand_words(e, 0x1e / 2);
    wr16(e + 0x16, (uint16_t)(4 * below(8)));
}
static void in_step_deadlines(void)
{
    for (uint32_t k = 0; k < 8; k++) {
        const uint32_t rec = SCRATCH + 0x40 * k;
        wr32(0x4b16b8 + 4 * k, rec);
        wr32(rec + 0x18, edge32());
        wr32(rec + 0x1c, edge32());
    }
    const unsigned live = slots(0x51fd8c, 0x1e, 1 + below(16), 2, 60, false, deadline_entry);
    wr16(0x4b16b6, (uint16_t)live);
}
static void in_copy_screen(void)
{
    static const uint32_t widths[] = {320, 640, 1280, 2560};
    const uint32_t width = chance(70) ? widths[below(4)] : 1 + below(2600);
    wr32(0x55c804, chance(80) ? edge32() | 1 : 0);
    wr32(0x55b610, SCRATCH);
    wr32(0x55c7fc, SCRATCH2);
    wr32(0x55b5dc, width);
    wr32(0x55c800, width + (chance(50) ? 0 : 4 * below(64)));
    rand_bytes(SCRATCH, 64);                          /* the rest is whatever is there */
}
/* The menus' drawing (menudraw.c): the 640x480 back buffer (3 or 4 bytes a
 * pixel, the channels in any order, rows sometimes padded) in scratch
 * memory, the screen in the second area, the background picture and the
 * font's pictures (four glyphs in two colours, 42 by 35, 3 bytes a pixel)
 * after it; the glyph records some without a picture. */
#define MENU_PICTURE (SCRATCH2 + 0x200000u)
#define MENU_FONT    0x03200000u   /* (above the shell's primary surface, 0x03000000.., */
#define MENU_TEXT    0x03300000u   /*  which the menus' frame loops present to) */
#define MENU_PICTURES 0x03960000u  /* the menu command's five, 0x150000 apart (above the back buffer) */
#define MENU_GLYPHS  0x3bu         /* ' '..'Z': the records end at 0x510994 */
static void menu_surface(void)
{
    const uint32_t bpp = 3 + below(2), pitch = 640 * bpp + (chance(30) ? 4 * bpp * below(16) : 0);   /* (rows of whole pixels) */
    wr32(0x55b5d8, bpp);
    wr32(0x55b5dc, pitch);
    wr32(0x55b610, SCRATCH);
    wr32(0x55c7fc, SCRATCH2);
    wr32(0x55c800, pitch + (chance(50) ? 0 : 4 * below(16)));
    wr32(0x50f2a4, MENU_PICTURE);
    static const uint8_t perms[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    const uint8_t *p = perms[below(6)];
    for (int i = 0; i < 3; i++) wr32(0x55b5e4 + 4 * i, p[i] + (bpp == 4 && chance(30)));
}
static void menu_font(void)
{
    wr32(0x556ac4, MENU_FONT);
    for (uint32_t i = 0; i < 8 * 0x1200; i++) wr8(MENU_FONT + i, chance(40) ? 0 : (uint8_t)rnd());
    for (uint32_t c = 0; c < MENU_GLYPHS; c++) {
        wr32(0x5107bc + 8 * c, chance(15) ? 0xffffffffu : 0x1200 * below(4));
        wr32(0x5107c0 + 8 * c, below(50));
    }
    for (uint32_t k = 0; k < 8; k++) wr32(0x510998 + 4 * k, 0x4800 * below(2));
}
static void in_add_glyph(void)
{
    menu_surface();
    menu_font();
    WR_REG(R_EAX, 4, 1 + below(64));
    WR_REG(R_ECX, 4, 1 + below(40));
    WR_REG(R_EDX, 4, below(600));
    WR_REG(R_EBX, 4, below(440));
    WR_REG(R_ESI, 4, MENU_FONT + below(0x100));
}
static void in_copy_block(void)
{
    menu_surface();
    for (uint32_t i = 0; i < 0x1000; i++) wr32(MENU_PICTURE + 4 * below(0x4b000), rnd());
    const uint32_t x = below(640), y = below(480);
    wr32(0x46ff5c, x); wr32(0x46ff64, y);
    wr32(0x46ff60, chance(10) ? 0 : 1 + below(640 - x));
    wr32(0x46ff68, 1 + below(480 - y));
}
static void in_draw_text(void)
{
    menu_surface();
    menu_font();
    uint32_t at = MENU_TEXT;
    for (uint32_t n = below(4); n; n--) {
        wr32(at, below(300)); wr32(at + 4, below(440)); at += 8;
        for (uint32_t k = below(8); k; k--) wr8(at++, (uint8_t)(0x20 + below(MENU_GLYPHS)));
        wr8(at++, 0);
    }
    wr32(at, 0xffffffffu);
    wr32(0x46ff6c, 4 * below(8));
    WR_REG(R_ESI, 4, MENU_TEXT);
}
static void in_present(void)
{
    menu_surface();
    wr32(0x55c804, chance(20));
    const uint32_t n = chance(20) ? 0 : 1 + below(5);
    for (uint32_t i = 1; i <= 8; i++) wr32(0x517c5c + 0x14 * i, 0);
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t e = 0x517c5c + 0x14 * (1 + i), x0 = below(640), y0 = below(480);
        wr32(e, 1 + below(3));
        wr32(e + 4, x0); wr32(e + 8, x0 + (chance(10) ? 0 : below(640 - x0 + 1)));
        wr32(e + 0xc, y0); wr32(e + 0x10, y0 + 1 + below(480 - y0));
    }
    wr32(0x517c6c, n);
    for (uint32_t i = 0; i < 0x400; i++) wr32(SCRATCH + 4 * below(0x4b000), rnd());
}
static void in_first_key(void)
{
    const unsigned kind = below(4);                 /* none; one; several; only the last */
    for (uint32_t i = 0; i < 256; i++) wr8(G_KEY_HISTORY + i, (uint8_t)(kind == 2 ? below(4) : 2 * below(2)));
    if (kind == 1) wr8(G_KEY_HISTORY + (chance(50) ? 252 + below(4) : below(256)), 1);
    if (kind == 3) wr8(G_KEY_HISTORY + 255, 1);
}
static void in_hof_lines(void)
{
    for (uint32_t i = 0; i < 8; i++) {
        const uint32_t e = 0x46f498 + 8 * i;
        for (int k = 0; k < 3; k++) wr8(e + k, (uint8_t)(0x41 + below(26)));
        wr8(e + 3, (uint8_t)below(10));
        wr32(e + 4, chance(20) ? edge32() : chance(50) ? below(100000) : below(10000000));
    }
    for (uint32_t c = 0; c < MENU_GLYPHS; c++) wr32(0x5107c0 + 8 * c, below(50));
}
/* The slide-in (menudraw.c): a picture the size of the back buffer or a
 * part of it, lines starting anywhere across and off the row, from either
 * side; glows up to 64 pixels wide. */
static void in_slide_start(void)
{
    menu_surface();
    WR_REG(R_ESI, 4, MENU_PICTURE);
    wr32(0x55b5e0, chance(20) ? rd32(0x55b5dc) * 480 : 4 * below(0x4000));
    const uint32_t size = rd32(0x55b5e0);                         /* the picture differs from the buffer */
    for (uint32_t i = 0; i < 0x100; i++) wr32(MENU_PICTURE + 4 * below(size / 4 + 1), rnd());
    for (uint32_t i = 0; i < 16; i++) wr8(MENU_PICTURE + size - 16 + i, (uint8_t)rnd());
    WR_REG(R_EAX, 4, (uint32_t)((int32_t)below(900) - 130) << 16 | (rnd() & 0xffff));
    WR_REG(R_EBX, 4, (uint32_t)((int32_t)below(0x40000) - 0x20000));
    WR_REG(R_EDX, 4, chance(20) ? edge32() : below(0x1000000));
    wr32(0x46ff5c, rnd());
    wr32(0x50f2b0, 1 + below(64));
}
static void in_slide_step(void)
{
    menu_surface();
    const uint32_t bpp = rd32(0x55b5d8);
    wr32(0x50f2a8, chance(10) ? 0 : 1 + below(3));
    wr32(0x50f2ac, MENU_PICTURE);
    wr32(0x50f2a4, rnd());                                        /* (the last frame makes it the picture) */
    wr32(0x50f2b4, 1 + below(40));
    wr32(0x50f2b0, 1 + below(64));
    for (uint32_t i = 0; i < 0x600; i++) wr8(0x5101bc + i, (uint8_t)rnd());
    for (uint32_t i = 0; i < 480; i++) {
        wr32(0x50f2bc + 8 * i, bpp * (uint32_t)((int32_t)below(900) - 130));
        wr32(0x50f2bc + 8 * i + 4, below(2));
    }
    for (uint32_t i = 0; i < 0x400; i++) wr32(MENU_PICTURE + 4 * below(0x4b000), rnd());
}
/* The text layout and its reveal: up to five lines of up to 20 characters;
 * lines part-way through (each character's state 0..0x1c by 4, not rising
 * along the line, some lines waiting), the colours' offsets for each state. */
static void in_text_layout(void)
{
    menu_font();
    uint32_t list = MENU_TEXT, at = MENU_TEXT + 0x100;
    for (uint32_t n = below(6); n; n--) {
        wr32(list, at); list += 4;
        wr32(at, below(400)); wr32(at + 4, below(440)); at += 8;
        for (uint32_t k = below(21); k; k--) wr8(at++, (uint8_t)(0x21 + below(MENU_GLYPHS - 1)));
        wr8(at++, 0);
    }
    wr32(list, 0);
    WR_REG(R_ESI, 4, MENU_TEXT);
}
static void in_text_reveal(void)
{
    menu_surface();
    menu_font();
    for (uint32_t i = 0; i < 0x400; i++) wr32(MENU_PICTURE + 4 * below(0x4b000), rnd());
    wr32(0x510994, MENU_TEXT + 0xf000);
    for (uint32_t k = 0; k < 8; k++) wr32(MENU_TEXT + 0xf000 + 4 * k, 0x4800 * below(2));
    wr32(0x50f2a8, chance(10));
    wr32(0x5109d0, chance(10) ? 0 : 1 + below(50));
    const uint32_t lines = chance(5) ? 0 : 1 + below(5);
    wr32(0x5109d4, lines);
    for (uint32_t l = 0; l < lines; l++) {
        const uint32_t e = 0x5109d8 + 0x1e8 * l, n = chance(10) ? 0 : 1 + below(20);
        wr32(e, n);
        wr32(e + 4, chance(70) ? 0 : 1 + below(3));
        uint32_t x = below(200), state = 4 * below(8);
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t c = e + 8 + 16 * i, g = below(MENU_GLYPHS);
            wr32(c, state);
            wr32(c + 4, x); wr32(c + 8, below(440)); wr32(c + 12, 0x5107bc + 8 * g);
            x += rd32(0x5107c0 + 8 * g);
            if (chance(50) && state < 0x1c) state += 4;
        }
    }
    for (uint32_t i = 1; i <= 16; i++) wr32(0x517c5c + 0x14 * i, 0);
    wr32(0x517c6c, 0);
}
static void in_prompt_blink(void)
{
    menu_surface();
    menu_font();
    wr32(0x517c40, chance(10) ? 0 : chance(60) ? 0x3f + 0x40 * below(8) : rnd());
    wr32(0x50f2a8, chance(10));
    uint32_t at = 0x517c4c;
    wr32(at, below(400)); wr32(at + 4, below(440)); at += 8;
    for (uint32_t k = below(9); k; k--) wr8(at++, (uint8_t)(0x20 + below(MENU_GLYPHS)));
    wr8(at++, 0);
    wr32(at, 0xffffffffu);
    for (uint32_t i = 1; i <= 16; i++) wr32(0x517c5c + 0x14 * i, 0);
    wr32(0x517c6c, 0);
}
/* The option lists (menudraw.c): one to eight options, each a line of text
 * (x, y, the characters, 0, -1) and a box (x, width, y, height) within the
 * screen; the picked one, the first and the last shown as the menus keep
 * them; the colour cycle; room in the dirty rectangles. */
#define OPT_AT (MENU_TEXT + 0x4000u)
static void dirty_room(void)
{
    for (uint32_t i = 1; i <= 30; i++) wr32(0x517c5c + 0x14 * i, 0);
    wr32(0x517c6c, 0);
}
static void option_world(void)
{
    menu_surface();
    menu_font();
    dirty_room();
    for (uint32_t i = 0; i < 0x400; i++) wr32(MENU_PICTURE + 4 * below(0x4b000), rnd());
    const uint32_t n = 1 + below(8), texts = OPT_AT + 0x2000, boxes = OPT_AT + 0x2100;
    uint32_t left = 0x280, right = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t t = OPT_AT + 0x40 * i, b = OPT_AT + 0x1000 + 16 * i;
        wr32(t, below(400)); wr32(t + 4, 40 + 40 * i + below(4));
        uint32_t at = t + 8;
        for (uint32_t k = below(9); k; k--) wr8(at++, (uint8_t)(0x20 + below(MENU_GLYPHS)));
        wr8(at++, 0);
        wr32(at, 0xffffffffu);
        const uint32_t x = below(500), w = 1 + below(640 - x - 1), y = 40 + 40 * i, h = 1 + below(40);
        wr32(b, x); wr32(b + 4, w); wr32(b + 8, y); wr32(b + 12, h);
        if (x < left) left = x;
        if (x + w > right) right = x + w;
        wr32(texts + 4 * i, t);
        wr32(boxes + 4 * i, b);
    }
    wr32(0x515638, texts);
    wr32(0x51563c, boxes);
    wr32(0x51562c, n - 1);
    const uint32_t shown = below(n);
    wr32(0x51561c, shown);
    wr32(0x515630, below(n));
    wr32(0x515618, below(n - shown));
    wr32(0x515620, chance(50) ? 40 : below(50));
    if (chance(50)) { left = below(300); right = left + 1 + below(640 - left - 1); }   /* (the scroll sets them) */
    wr32(0x515624, left);
    wr32(0x515628, right - left);
    wr32(0x515640, OPT_AT + 0x3000);
    for (uint32_t k = 0; k < 8; k++) wr32(OPT_AT + 0x3000 + 4 * k, 4 * below(8));
    wr32(0x515644, 4 * below(8));
    wr32(0x51564c, 4 * below(8));
}
static void in_box_restore(void)
{
    option_world();
    WR_REG(R_ESI, 4, rd32(rd32(0x51563c) + 4 * below(rd32(0x51562c) + 1)));
}
static void in_options_move(void)
{
    option_world();
    WR_REG(R_EBX, 4, (uint32_t)((int32_t)below(400) - 200));
}
static void in_pick_by_players(void) { wr32(0x46f440, 1 + below(2)); }
static void in_pick_by_offset(void) { wr32(0x51592c, 4 * below(6)); }
static void in_name_wrap(void)
{
    static const uint32_t at[] = {0x518214, 0x518215, 0x518216, 0x51823d, 0x51823e, 0x51823f};
    WR_REG(R_ESI, 4, chance(80) ? at[below(6)] : 0x518216 + below(0x28));
}
static void cursor_world(void)
{
    menu_surface();
    menu_font();
    dirty_room();
    for (uint32_t i = 0; i < 0x400; i++) wr32(MENU_PICTURE + 4 * below(0x4b000), rnd());
    wr32(0x518208, below(600)); wr32(0x51820c, below(440));
    wr8(0x518210, (uint8_t)(0x20 + below(MENU_GLYPHS))); wr8(0x518211, 0);
    wr32(0x518212, 0xffffffffu);
    wr32(0x5181dc, chance(50) ? 8 * below(4) : rnd());
}
static void in_slider(void)
{
    menu_surface();
    dirty_room();
    for (uint32_t i = 0; i < 0x400; i++) wr32(MENU_PICTURE + 4 * below(0x4b000), rnd());
    for (uint32_t i = 0; i < 0xc00; i++) { wr8(0x5168c8 + i, (uint8_t)rnd()); wr8(0x515cc8 + i, (uint8_t)rnd()); }
    static const uint32_t v[] = {0, 1, 0xff, 0x100, 0x7fff, 0x8000, 0xfeff, 0xff00, 0xffff};
    WR_REG(R_EAX, 4, chance(40) ? v[below(9)] : below(0x10000));
    WR_REG(R_EDX, 4, below(500));
    WR_REG(R_EBX, 4, below(470));
}
/* The menus' frame loops (menus.c): keys that change from frame to frame.
 * Each frame one of the bound keys (the four layouts, pause and quit:
 * 0x46f450..0x46f469; some more often: fire and quit, or as the input
 * sets) or another key goes down
 * with the chance the input sets, some held over; after 60 frames all of them go down and up every
 * other frame, so every loop ends. */
static uint8_t loop_keys[256];
static unsigned loop_frame, loop_pct;
static const uint8_t *loop_pref;                                 /* the bindings pressed more often */
static unsigned loop_npref;
static unsigned loop_until;                                      /* the frames before the keys that end it */
static unsigned loop_idle;                                       /* the first frames with no key */
static unsigned loop_pref_pct;                                   /* how often the key is one of loop_pref */
static int loop_goal[4];                                         /* the menu's picks to make (-1: none), see in_menu */
static bool loop_names;                                          /* names may be entered (0x556aec at the start) */
static bool loop_quit;                                           /* those: quit alone (all while names are entered) */
static void loop_keys_next(void)
{
    loop_frame++;
    if (loop_frame > loop_until) {
        memset(loop_keys, 0, sizeof loop_keys);
        if (loop_frame & 1) {
            if (loop_quit && rd32(0x46ff84) < 6) loop_keys[0x60] = 0x80;   /* (custom keys being set: an unbound key, not quit) */
            else if (loop_quit && !(rd32(0x5181d8) && loop_names)) loop_keys[rd8(0x46f450 + 0x19)] = 0x80;
            else for (uint32_t i = 0; i < 0x1a; i++) loop_keys[rd8(0x46f450 + i)] = 0x80;
        }
        return;
    }
    if (loop_frame > loop_idle && loop_goal[0] >= 0) {
        static const uint32_t lists[3] = {0x5156f4, 0x515778, 0x515858};   /* main, options, controls */
        for (int l = 0; l < 3; l++) {
            if (rd32(0x515638) != lists[l]) continue;
            memset(loop_keys, 0, sizeof loop_keys);
            const uint32_t pick = rd32(0x515630), want = (uint32_t)loop_goal[l];
            if (loop_frame & 1) loop_keys[rd8(0x46f450 + (pick < want ? 9 : pick > want ? 8 : 4))] = 0x80;
            return;
        }
        if (rd32(0x515638) == 0x51593c && chance(50)) {          /* a scheme: on to the custom keys (0x14), or back */
            memset(loop_keys, 0, sizeof loop_keys);
            const uint32_t pick = rd32(0x515630), want = (uint32_t)loop_goal[3];
            if (loop_frame & 1)
                loop_keys[rd8(0x46f450 + (pick != want ? 8 + want : want || rd32(0x51592c) == 0x14 ? 4 : 6 + below(2)))] = 0x80;
            return;
        }
    }
    if (!chance(30) || loop_frame <= loop_idle) memset(loop_keys, 0, sizeof loop_keys);
    if (loop_frame > loop_idle && chance(loop_pct))
        loop_keys[chance(loop_pref_pct) ? rd8(0x46f450 + loop_pref[below(loop_npref)])
                  : chance(90) ? rd8(0x46f450 + below(loop_quit ? 0x19 : 0x1a)) : below(256)] = 0x80;
}
static void loop_world(unsigned pct)
{
    menu_surface();
    menu_font();
    dirty_room();
    wr32(0x55c804, chance(20));
    for (uint32_t i = 0; i < 0x400; i++) wr32(MENU_PICTURE + 4 * below(0x4b000), rnd());
    for (uint32_t i = 0; i < 0x1a; i++) wr8(0x46f450 + i, (uint8_t)(chance(80) ? 1 + below(0x58) : rnd()));
    for (uint32_t i = 0; i < 0x100; i++) wr8(G_KEY_HISTORY + i, (uint8_t)(chance(90) ? 0 : below(4)));
    for (uint32_t p = 0; p < 2; p++) wr32(0x46f444 + 4 * p, 8 + 4 * below(4));
    for (uint32_t i = 0; i < 0x30; i += 2) wr16(0x55c980 + i, (uint16_t)below(4));
    memset(loop_keys, 0, sizeof loop_keys);
    loop_frame = 0;
    loop_until = 60;
    loop_idle = 0;
    loop_pref_pct = 30;
    loop_goal[0] = -1;
    loop_quit = false;
    loop_pct = pct;
    static const uint8_t ends[] = {4, 5, 0x19};                  /* (fire and quit) */
    loop_pref = ends;
    loop_npref = 3;
    input_fuzz_keys = loop_keys;
    input_fuzz_next = loop_keys_next;
}
/* The text revealed, sometimes with a picture sliding in. */
static void in_reveal_loop(void)
{
    in_text_reveal();
    loop_world(chance(50) ? 2 : 10);
    wr32(0x5109d0, 1 + below(30));
    wr32(0x50f2a8, chance(70) ? 0 : 1 + below(3));
    if (rd32(0x50f2a8)) {
        const uint32_t bpp = rd32(0x55b5d8);
        wr32(0x50f2ac, MENU_PICTURE);
        wr32(0x50f2b4, 1 + below(40));
        wr32(0x50f2b0, 1 + below(64));
        for (uint32_t i = 0; i < 0x600; i++) wr8(0x5101bc + i, (uint8_t)rnd());
        for (uint32_t i = 0; i < 480; i++) {
            wr32(0x50f2bc + 8 * i, bpp * (uint32_t)((int32_t)below(900) - 130));
            wr32(0x50f2bc + 8 * i + 4, below(2));
        }
    }
}
static void in_prompt_loop(void)
{
    in_prompt_blink();
    loop_world(chance(50) ? 2 : 10);
    wr32(0x517c40, below(0x40));
    wr32(0x517c44, rd32(0x517c40) + (chance(10) ? 0 : 1 + below(40)));
}
static void in_timed_loop(void)
{
    loop_world(chance(50) ? 2 : 10);
    wr32(0x517c48, 1 + below(40));
}
static void in_option_loop(void)
{
    option_world();
    loop_world(chance(30) ? 5 : 20);
    wr32(0x515634, chance(70) ? 0 : 1 + below(20));
    static const uint8_t moves[] = {8, 9, 8, 9, 8, 9, 4, 5, 0x19};   /* (up and down, then fire and quit) */
    loop_pref = moves;
    loop_npref = 9;
    wr32(0x515648, 4 * below(8));
    /* (a list scrolled as the menus leave it: the pick shown, often at
     * the window's edges, a step from scrolling) */
    const uint32_t first = rd32(0x515618), shown = rd32(0x51561c);
    if (chance(80)) wr32(0x515630, first + (chance(60) ? shown * below(2) : below(shown + 1)));
    if (chance(30)) {                                             /* a short list, part shown, the pick at its foot */
        const uint32_t n = 3 + below(3), s = 1 + below(n - 2), f = below(n - s);
        wr32(0x51562c, n - 1); wr32(0x51561c, s); wr32(0x515618, f); wr32(0x515630, f + s);
    }
    wr32(0x5188ec, 0); wr32(0x5188f0, 0);
}
static void in_name_loop(void)
{
    cursor_world();
    loop_world(chance(30) ? 5 : 25);
    for (uint32_t i = 0x518216; i < 0x51823e; i++) wr8(i, (uint8_t)(0x20 + below(MENU_GLYPHS)));
    wr32(0x5181d8, 1 + below(3));
    for (uint32_t p = 0; p < 2; p++) {
        const uint32_t f = 0x14 * p;
        wr32(0x5181e0 + f, 0x518216 + below(0x28));
        wr32(0x5181e4 + f, MENU_TEXT + 0x8000 + 0x100 * p + below(8));
        wr32(0x5181e8 + f, below(3));
        wr32(0x5181ec + f, below(500)); wr32(0x5181f0 + f, below(440));
    }
    wr8(0x518211, 0); wr32(0x518212, 0xffffffffu);
}
static void in_key_loop(void)
{
    loop_world(chance(50) ? 5 : 20);
    for (uint32_t i = 0; i < 0x100; i++) wr8(G_KEY_HISTORY + i, (uint8_t)(2 * below(2)));
    const uint32_t ebx = below(4);
    wr32(0x46ff84, ebx);
    wr32(0x46f470 + 4 * ebx, below(4));
    for (uint32_t k = 0; k < 4; k++) {
        const uint32_t s = MENU_TEXT + 0x9000 + 0x20 * k;
        wr32(0x517608 + 4 * k, s);
        uint32_t at = s;
        for (uint32_t n = below(12); n; n--) wr8(at++, (uint8_t)(0x20 + below(MENU_GLYPHS)));
        wr8(at, 0);
    }
    const uint32_t rec = MENU_TEXT + 0x9100, box = MENU_TEXT + 0x9200, x = below(500), y = below(440);
    wr32(0x515b78 + 4 * ebx, rec);
    wr32(rec, below(500)); wr32(rec + 4, below(440));
    wr32(0x515ad8 + 4 * ebx, box);
    wr32(box, x); wr32(box + 4, 1 + below(640 - x - 1)); wr32(box + 8, y); wr32(box + 12, 1 + below(480 - y - 1));
    wr32(0x50f2a0, rnd());
    for (uint32_t k = 0; k < 4; k++) wr32(0x515750 + 4 * k, 4 * below(8));
}
/* The menu command (menus.c): the whole menu mode from the state after
 * the start-up (the data and bss put back as it left them: other inputs
 * leave states the game cannot), its screens from the data image, with the
 * settings, the scores, the joysticks, the display modes, five pictures and
 * what an earlier menu leaves random, the bindings distinct. The keys: as
 * the loops' for up to 500 frames (up, down, left, right and fire more
 * often); sometimes after up to 6 000 frames of none, for the attract
 * screens and the credits; often with the main menu's, the options', the controls' and a
 * scheme's picks made straight away (the controls and the schemes, the
 * deepest, more often), to reach the screens behind them. Then the quit key
 * every other frame until the command ends, since the option lists see fire
 * before quit and fire would go on picking: every key instead while names
 * are entered (fire comes through each player's scheme), and an unbound key
 * while custom keys are set (quit among them would read as fire). */
#define DATA_LO 0x46e000u                                        /* the data and bss the core keeps its state in */
#define DATA_HI 0x560000u
static uint8_t data_at_start[DATA_HI - DATA_LO];                 /* as the start-up left them (fuzz_run) */
#ifdef RT_DIFF
/* The frames the menu presents, compared (rt_diff_shell_probe): at every
 * 8th shell callback that is the lock before a present (0x40116d), a hash of
 * the back buffer and the screen, since the menu's exit clears and slides
 * over both before the state is compared. */
static uint64_t menu_frames(uint32_t target, size_t index)
{
    if (target != 0x40116du || index % 8) return 0;
    uint64_t h = 0xcbf29ce484222325ull;
    const uint32_t at[2] = {rd32(0x55b610), rd32(0x55c7fc)}, size[2] = {rd32(0x55b5e0), rd32(0x55c800) * 480};
    for (int k = 0; k < 2; k++)
        for (uint32_t i = 0; i + 8 <= size[k] && at[k] + i + 8 <= RT_MEM_SIZE; i += 8) {
            uint64_t w;
            memcpy(&w, &mem[at[k] + i], 8);
            h = (h ^ w) * 0x100000001b3ull;
        }
    return h;
}
#endif
static void in_menu(void)
{
#ifdef RT_DIFF
    rt_diff_shell_probe = menu_frames;
#endif
    memcpy(&mem[DATA_LO], data_at_start, sizeof data_at_start);   /* (the other inputs leave states the game cannot) */
    loop_world(chance(30) ? 10 : 30);
    loop_until = 20 + below(500);
    if (chance(15)) {                                             /* the attract screens left to run */
        loop_idle = 600 + below(5400);
        loop_until = loop_idle + below(300);
    }
    loop_quit = true;
    static const uint8_t moves[] = {8, 9, 8, 9, 8, 9, 6, 7, 4, 5};   /* (quit only among the others: it ends the attract screens) */
    loop_pref = moves;
    loop_npref = 10;
    loop_pref_pct = 60;
    if (!loop_idle && chance(70)) {                               /* straight to one of the option screens */
        loop_goal[0] = 1;
        loop_goal[1] = chance(50) ? 0 : (int)(1 + below(3));     /* (the controls, the deepest, more often) */
        loop_goal[2] = chance(70) ? (int)(1 + below(2)) : chance(50) ? 0 : 3;
        loop_until = 300 + below(700);
        loop_goal[3] = (int)below(2);                             /* (a scheme's: the custom keys or back) */
    }
    uint8_t used[256] = {0};
    for (uint32_t i = 0; i < 0x1a; i++) {
        uint8_t c;
        do c = (uint8_t)(1 + below(0x58)); while (used[c]);
        used[c] = 1;
        wr8(0x46f450 + i, c);
    }
    const uint32_t size = rd32(0x55b5dc) * 480;
    wr32(0x55b5e0, size);
    for (uint32_t i = 0; i < 5; i++) {                            /* five pictures, each its own */
        const uint32_t pic = MENU_PICTURES + 0x150000 * i;
        wr32(0x55b5fc + 4 * i, pic);
        for (uint32_t k = 0; k < 0x800; k++) wr32(pic + 4 * below(size / 4), rnd());
    }
    for (uint32_t k = 0; k < 8; k++) {                            /* the fonts' colours: pages 0..4 */
        wr32(0x510998 + 4 * k, 0x1200 * below(5));
        wr32(0x5109b4 + 4 * k, 0x1200 * below(5));
    }
    /* the display modes: up to 12, ten shown at a time */
    const uint32_t n = chance(20) ? 1 : chance(30) ? 10 + below(3) : 1 + below(12);   /* (around the ten shown) */
    wr32(0x556b4c, n);
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t t = MENU_TEXT + 0xa000 + 0x40 * i, b = MENU_TEXT + 0xb000 + 16 * i;
        wr32(t, 100 + below(300)); wr32(t + 4, 0x50 + 0x1e * i);
        uint32_t at = t + 8;
        for (uint32_t k = 1 + below(8); k; k--) wr8(at++, (uint8_t)(0x21 + below(MENU_GLYPHS - 1)));
        wr8(at++, 0);
        wr32(at, 0xffffffffu);
        const uint32_t x = 50 + below(300);
        wr32(b, x); wr32(b + 4, 1 + below(250)); wr32(b + 8, 0x50 + 0x1e * i); wr32(b + 12, 0x1e);
        wr32(0x55b620 + 4 * i, t);
        wr32(0x55b6f0 + 4 * i, b);
    }
    wr32(0x46ec04, below(n));
    static const uint32_t vol[] = {0, 0x1ff, 0x200, 0x7fff, 0xfdff, 0xfe00, 0xfe01, 0xff00, 0xffff};
    wr32(0x46ec08, chance(50) ? vol[below(9)] : below(0x10000));
    wr32(0x46ec0c, chance(50) ? vol[below(9)] : below(0x10000));
    for (uint32_t i = 0; i < 4; i++) wr32(0x55c814 + 4 * i, chance(80));
    wr32(0x556abc, below(3));
    wr32(0x46f440, 1 + below(2));
    wr32(0x556aec, chance(40));
    loop_names = rd32(0x556aec);
    wr32(0x5181d8, chance(20) ? 1 + below(3) : 0);                /* (left by a name entry quit before) */
    for (uint32_t p = 0; p < 2; p++) wr32(0x5181e8 + 0x14 * p, below(4));
    wr32(0x50f2a0, rnd());                                        /* the frame count, as a game leaves it */
    wr32(0x55c370, chance(50) ? rnd() : 0);
    for (uint32_t p = 0; p < 2; p++)                              /* (a joystick enters no name here) */
        wr32(0x46f444 + 4 * p, chance(80) || rd32(0x556aec) ? 8 + 4 * below(4) : 4 * below(2));
    wr32(0x55cbdc, below(3));
    for (uint32_t i = 0; i < 0x30; i += 2) wr16(0x55c980 + i, 0);   /* (no joystick refreshes them) */
    wr32(0x46ff84, 6);                                            /* (no custom key being set) */
    for (uint32_t i = 0; i < 0xc00; i++) { wr8(0x5168c8 + i, (uint8_t)rnd()); wr8(0x515cc8 + i, (uint8_t)rnd()); }   /* the sliders' bars */
    for (uint32_t k = 0; k < 6; k++) {                            /* the custom keys: quit not among them */
        uint8_t c;
        do c = (uint8_t)(1 + below(0x58)); while (c == rd8(0x46f450 + 0x19));
        wr32(0x46f470 + 4 * k, c);
        wr8(0x46f462 + k, c);
    }
    /* after a game: the scores against the hall of fame's (best first) */
    uint32_t score = 2000000 + below(1000000);
    for (uint32_t i = 0; i < 8; i++) {
        score -= below(300000);
        wr32(0x46f498 + 8 * i + 4, score);
    }
    for (uint32_t p = 0; p < 2; p++) {
        wr32(p ? 0x4701a8 : 0x470050, chance(20) ? rd32(0x46f498 + 8 * below(8) + 4) : below(2500000));
        wr32(p ? 0x4c1da0 : 0x4c1d9c, 1 + below(9));             /* (the level the player reached) */
    }
    wr32(0x5188ec, 0); wr32(0x5188f0, 0);
}
/* The levels' set-up (0x409067 ..): from the state after the start-up,
 * with the players, the fields the later levels halve and the CD volume
 * random, and what the set-ups store to made to differ. */
static bool data_put_back;                                       /* the start-up's data and bss after the row (fuzz_run) */
static void in_level_setup(void)
{
    memcpy(&mem[DATA_LO], data_at_start, sizeof data_at_start);
    data_put_back = true;                                         /* (the inputs after these expect the start-up's state) */
    /* what the set-ups store to, made to differ: else a store left out
     * whose value the start-up state already holds would go unseen */
    static const uint32_t written[][2] = {
        {0x46fff8, 0x470300}, {0x470ff0, 0x471230}, {0x479600, 0x479610}, {0x494000, 0x498910},
        {0x49e250, 0x49e290}, {0x4b1f68, 0x4b1fe0}, {0x4b3b70, 0x4b3ba4},
        {0x4ba740, 0x4ba744}, {0x4ba908, 0x4ba914}, {0x4bcb10, 0x4bcb14}, {0x4be944, 0x4be950},
        {0x4bfe98, 0x4c0298}, {0x518910, 0x518920}, {0x519a38, 0x52d1b4}, {0x55c980, 0x55c9b0},
    };
    if (chance(70))
        for (size_t r = 0; r < sizeof written / sizeof written[0]; r++)
            for (uint32_t at = written[r][0]; at < written[r][1]; at += 2)
                if (chance(30)) wr16(at, (uint16_t)rnd());
    /* (0x4a9500..0x4b1f60 holds handlers too: only what the set-ups store to) */
    static const uint32_t stored[][2] = {
        {0x4a95b4, 4}, {0x4a95bc, 4}, {0x4a9774, 4}, {0x4a977c, 4}, {0x4a9990, 4}, {0x4a9998, 4},   /* (the final boss's) */
        {0x4a9528, 2}, {0x4a964c, 2}, {0x4a9ad0, 2}, {0x4a9ad2, 2}, {0x4a9ad4, 4}, {0x4a9ad8,
        4}, {0x4a9aee, 4}, {0x4a9afc, 4}, {0x4a9b0a, 4}, {0x4a9b18, 4}, {0x4a9b26, 4},
        {0x4a9b34, 4}, {0x4a9b42, 4}, {0x4a9b50, 4}, {0x4a9b5e, 4}, {0x4aa27c, 2}, {0x4ab450,
        2}, {0x4ab674, 2}, {0x4ab676, 2}, {0x4ab678, 2}, {0x4ab67a, 2}, {0x4abba8, 2},
        {0x4acab0, 2}, {0x4acab2, 2}, {0x4acb64, 2}, {0x4acb66, 2}, {0x4acccc, 2}, {0x4accce,
        2}, {0x4accd0, 2}, {0x4b04c8, 2}, {0x4b0620, 1}, {0x4b063c, 2}, {0x4b063e, 2},
        {0x4b08e4, 2}, {0x4b093c, 2}, {0x4b0a10, 2}, {0x4b0aa0, 2}, {0x4b0bb0, 2}, {0x4b0c60,
        2}, {0x4b0c94, 2}, {0x4b0ca8, 2}, {0x4b0cac, 2}, {0x4b0cae, 2}, {0x4b0d80, 2},
        {0x4b0dc8, 2}, {0x4b0e04, 4}, {0x4b0e08, 4}, {0x4b0e0c, 4}, {0x4b0e10, 4}, {0x4b0e14,
        4}, {0x4b0e18, 4}, {0x4b0e1c, 4}, {0x4b0e20, 4}, {0x4b1048, 2}, {0x4b135a, 2},
        {0x4b16b6, 2}, {0x4b1b28, 2}
    };
    if (chance(70))
        for (size_t i = 0; i < sizeof stored / sizeof stored[0]; i++)
            if (chance(30)) for (uint32_t k = 0; k < stored[i][1]; k++) wr8(stored[i][0] + k, (uint8_t)rnd());
    wr32(0x46f440, 1 + below(2));
    wr16(0x47009a, (uint16_t)edge16());
    wr16(0x4701f2, (uint16_t)edge16());
    wr32(0x46ec0c, below(0x10000));
}
/* The start-up's relocation (0x408ceb) run again: its two tables of the
 * game data's pointers first moved back (the game data is not in the
 * snapshot), so that it leaves them as they were for the other inputs. */
static void in_init(void)
{
    in_level_setup();
    static const struct { uint32_t add, at, n; } tables[] = {{0x2b6701, 0x2c3565, 0x130b}, {0x2ccdb9, 0x2d9d95, 0x1359}};
    const uint32_t base = rd32(0x556ac8);
    for (size_t t = 0; t < 2; t++)
        for (uint32_t i = 0; i < tables[t].n; i++) {
            const uint32_t at = base + tables[t].at + 8 * i;
            wr32(at, rd32(at) - (base + tables[t].add));
        }
}
/* The menu mode's set-up (0x44607a) and the ending (0x446195): the menu's
 * state, the logos and the ending's pictures among its five, no key for up to
 * `idle` frames (to let the waits run out; sometimes under 40, for the
 * first picture), then random keys (fire and quit
 * more often: fire skips a wait, either ends a text, quit a picture) for up
 * to 300 frames, then quit. */
static void in_menu_show(unsigned idle)
{
    in_menu();
    static const uint32_t at[5] = {0x55b5f0, 0x55b5f4, 0x55b5f8, 0x55b614, 0x55b618};
    for (uint32_t i = 0; i < 5; i++) wr32(at[i], MENU_PICTURES + 0x150000 * i);
    memset(loop_goal, 0xff, sizeof loop_goal);
    loop_idle = chance(15) ? below(40) : below(idle);             /* (sometimes keys on the first picture) */
    loop_until = loop_idle + below(300);
    static const uint8_t ends[] = {4, 5, 0x19};
    loop_pref = ends;
    loop_npref = 3;
    loop_pref_pct = 50;
}
static void in_menu_setup(void) { in_menu_show(800); }
static void in_ending(void) { in_menu_show(4500); }           /* (the whole ending: about 3 500 frames) */
static void in_set_record_fields(void) { wr32(0x4a95d0, below(5)); }
static void in_bind_keys(void) { rand_bytes(G_KEY_LAYOUTS, 24); }
/* 444a7c: a high-score table of 8 (name, score) pairs, scores descending. */
static void in_insert_rank(void)
{
    uint32_t s = edge32() | 0x100000u;
    for (uint32_t i = 0; i < 8; i++) {
        wr32(G_HALL_OF_FAME + 8 * i, rnd());
        wr32(G_HALL_OF_FAME + 8 * i + 4, s);
        s -= below(2) ? 0 : below(s / 4 + 1);
    }
    const uint32_t pick = rd32(G_HALL_OF_FAME + 8 * below(8) + 4);
    WR_REG(R_EAX, 4, chance(50) ? pick + below(3) - 1 : edge32());
}
/* The free-slot searches: the used count (one word or the sum of two) is
 * independent of the slots; when it is not the capacity a free slot exists. */
static void free_slot(uint32_t count1, uint32_t count2, uint16_t cap, uint32_t first, uint32_t stride, int width)
{
    const bool full = chance(30);
    slots(first, stride, 1 + below(full ? 8 : 12), width, 70, !full, NULL);
    uint16_t used = full ? cap : (uint16_t)below(cap);
    if (count2) {
        const uint16_t a = (uint16_t)below(used + 1u);
        wr16(count1, a);
        wr16(count2, (uint16_t)(used - a));
    } else {
        wr16(count1, used);
    }
}
/* Core_AddEntry8: the 25-entry cue table, full in a third of the calls;
 * otherwise some entry is free (the scan has no bound). */
/* Core_PrefaultMemory: a stretch of the data (sometimes empty, sometimes
 * not a whole number of dwords), 1..8 rounds, one of the sound sets' primes
 * (the shell's warm-up callbacks). */
static void in_prefault(void)
{
    static const uint32_t primes[] = {0x4011db, 0x401041, 0x401046, 0x401050, 0x401055, 0x40105a, 0x40105f};
    const uint32_t from = 0x46e000 + below(0xf0000);
    WR_REG(R_ESI, 4, from);
    WR_REG(R_ECX, 4, chance(10) ? from : from + (chance(20) ? below(16) : 4 * below(0x4000) + below(4)));
    WR_REG(R_EBX, 4, 1 + below(8));
    wr32(0x46ffb0, primes[below(7)]);
}
static void in_cue(void)
{
    const bool full = chance(30);
    for (uint32_t i = 0; i < 25; i++) wr32(0x519c40 + 8 * i, chance(60) ? 1 + below(0xffff) : 0);
    if (!full) wr32(0x519c40 + 8 * below(25), 0);
    wr16(0x4ba908, full ? 25 : (uint16_t)below(25));
    WR_REG(R_EBX, 4, edge32());
    WR_REG(R_ECX, 4, edge32());
}
/* Core_PickNearerPlayer: every player mask, positions and the point at the
 * edges of the 16-bit range (the squared distances wrap). */
static void in_pick_nearer(void)
{
    wr32(G_PLAYER_MASK, below(4));
    wr16(P1_X, edge16());
    wr16(P1_Y, edge16());
    wr16(P1_X + PLAYER_STRIDE, edge16());
    wr16(P1_Y + PLAYER_STRIDE, edge16());
    WR_REG(R_EAX, 4, edge32());
    WR_REG(R_EBX, 4, edge32());
}
static void in_slot200(void) { free_slot(0x4accce, 0x4accd0, 200, 0x520afc, 0x14, 4); }
static void in_slot30(void) { free_slot(0x4acab0, 0x4acab2, 30, 0x524340, 0xd8, 2); }
static void in_slot100(void) { free_slot(0x4b04c8, 0, 100, 0x521a9c, 0x20, 4); }
static void in_slot50(void) { free_slot(0x4abba8, 0, 50, 0x52271c, 0x5e, 4); }
static void in_slot25(void) { free_slot(0x4ab678, 0x4ab67a, 25, 0x523ef4, 0x2c, 2); }
static void in_slot10(void) { free_slot(0x4acb64, 0x4acb66, 10, 0x525c90, 0x1a0, 2); }
static void in_slot50b(void) { free_slot(0x4acccc, 0, 0x32, 0x526cd0, 0x28, 2); }
static void in_phase_entry(void)
{
    slots(0x51fbac, 0x18, 1 + below(12), 2, 60, true, NULL);
    WR_REG(R_EDI, 4, SCRATCH);
    rand_words(SCRATCH, 4);
    wr16(0x46ff42, edge16());
}
/* The random fills: EBP is an object with a count (1..200) at +0xa. */
static void in_random_fill(void)
{
    WR_REG(R_EBP, 4, SCRATCH);
    rand_words(SCRATCH, 8);
    wr16(SCRATCH + 0xa, (uint16_t)(chance(30) ? 0xc8 : 1 + below(0xc8)));
}
static void in_palette_fade(void)
{
    wr32(0x4be944, chance(50) ? 0x4bf48eu : SCRATCH);
    rand_bytes(SCRATCH, 0x2d0);
    rand_bytes(0x4bf48e, 0x2d0);
    WR_REG(R_EDI, 4, SCRATCH + 0x400);
    rand_bytes(SCRATCH + 0x400, 0x2d0);
    WR_REG(R_ECX, 2, (uint16_t)(2 + below(254)));               /* IDIV by -CX: not 0 or 1 */
}
/* The texture mapper (texture.c): an angle anywhere in the table, a quad
 * around and across the screen edges, zoom and offsets near their usual
 * values, textures up to 64 wide. The texel offset keeps the upper half of
 * the one before, so a row outside 0..0x10000 >> width bits would carry into
 * it and read far off: v starts in the middle of that range, so a texel is
 * read within 64 KB of the texture. */
static uint32_t tex_bits;
static void texture_common(void)
{
    tex_bits = below(7);
    const uint32_t pitch = chance(5) ? 0 : 1u << tex_bits;
    if (!pitch) tex_bits = 0;
    WR_REG(R_ESI, 4, chance(90) ? 0x164 + 4 * below(0x2d0) : 0x164 + below(0xb40));
    wr32(0x4b3bb4, below(480) - 150);
    wr32(0x4b3bb8, below(340) - 120);
    wr32(0x4b3bd4, 1 + below(chance(20) ? 330 : 64));
    wr32(0x4b3bd8, 1 + below(chance(20) ? 210 : 64));
    wr32(0x4b3be4, pitch);
    wr32(0x4b3be8, SCRATCH2);
    wr32(0x4b3bec, chance(20) ? 0x4000 : 0x1000 + below(0x8000));
    for (uint32_t i = 0; i < 0x10000; i++) wr8(SCRATCH2 + i, chance(25) ? 0 : (uint8_t)rnd());
}
static void in_texture(void)
{
    texture_common();
    const uint32_t span = 0x4000u << tex_bits;
    wr32(0x4b3bc4, below(2 * span + 1) - span);
    wr32(0x4b3bc8, below(2 * span + 1) - span);
    wr32(0x4b3bcc, chance(30) ? 0 : rnd());
    wr32(0x4b3bd0, (0x8000u >> tex_bits) * 0x4000 + below(span));
    wr32(0x4b3bbc, chance(50) ? 0 : below(0x10000) - 0x8000);
    wr32(0x4b3bc0, chance(50) ? 0 : below(0x10000) - 0x8000);
}
/* The players on the screen and the view within the playfield, as the
 * enemies' aim expects (Core_PlayerDistance's square root only handles the
 * distances the game produces; other targets leave these random). */
static void enemy_world(void)
{
    wr32(G_PLAYER_MASK, 1 + below(3));
    wr16(P1_X, (uint16_t)below(0x120));
    wr16(P1_Y, (uint16_t)below(0x150));
    wr16(0x4702bcu, (uint16_t)below(0x120));         /* player 2's x and y */
    wr16(0x4702beu, (uint16_t)below(0x150));
    wr16(G_SCROLL_X, (uint16_t)below(0x50));
}

/* Class 1 (enemies.c): one live record in any of its three states, moving
 * around and off the playfield, with speeds and accelerations past its
 * clamps, a gun, and a one-pixel sprite in scratch memory (every frame). */
static void in_enemy1(void)
{
    enemy_world();
    const uint32_t e = 0x527568, arena = rd32(G_ARENA_BASE);
    for (uint32_t i = 0; i < 0x38; i += 2) wr16(e + i, edge16());
    wr16(e, 1);
    wr16(0x4711e8, 1);
    wr8(e + 2, (uint8_t)(4 * below(3)));
    wr16(e + 4, (uint16_t)(below(440) - 20));
    wr16(e + 6, (uint16_t)(below(0x6800) - 0x200));
    wr16(e + 8, (uint16_t)(below(9) - 4));
    static const int16_t speeds[] = {-0x61, -0x60, -0x5f, -0x41, -0x40, -0x3f, 0, 0x3f, 0x40, 0x41, 0x5f, 0x60, 0x61};
    wr16(e + 0xa, (uint16_t)(chance(50) ? speeds[below(13)] : (int16_t)(below(0x100) - 0x80)));
    wr16(e + 0xc, (uint16_t)(2 * below(20)));
    wr16(e + 0xe, (uint16_t)(1 + below(40)));
    wr16(e + 0x10, (uint16_t)below(40));
    wr16(e + 0x14, (uint16_t)(chance(50) ? below(5) - 2 : below(0x41) - 0x20));   /* small: lands on the clamps */
    wr32(e + 0x16, SCRATCH);                         /* five frames, each its own colour */
    wr32(e + 0x1a, SCRATCH2 - arena);
    for (uint32_t i = 0; i < 5; i++) {
        wr16(SCRATCH + 2 * i, (uint16_t)(8 * i));
        wr16(SCRATCH2 + 8 * i, 0); wr16(SCRATCH2 + 8 * i + 2, 1); wr8(SCRATCH2 + 8 * i + 4, (uint8_t)(1 + i));
        wr16(SCRATCH2 + 8 * i + 5, 0xffff);
    }
    wr16(e + 0x1e, (uint16_t)(1 + below(40)));
    wr16(e + 0x20, (uint16_t)(1 + below(40)));
    wr16(e + 0x36, (uint16_t)(4 * below(4)));
    wr16(G_TARGET_X, (uint16_t)below(400));
    wr16(G_TARGET_Y, (uint16_t)below(400));
    if (chance(20)) {                                /* player 1, the target, level with it (the */
        wr32(G_PLAYER_MASK, 1);                      /* side test's 0; the move picks the target) */
        const uint16_t x = (uint16_t)(rd16(P1_X) + rd16(G_SCROLL_X) + 0x20 - rd16(e + 0x1e));
        wr16(e + 6, (uint16_t)((x << 5) - rd16(e + 0xa)));
    }
    if (chance(10)) wr16(e + 6, (uint16_t)(-(int16_t)(rd16(e + 0x1e) << 6) - rd16(e + 0xa)));   /* at the left edge */
}
/* A one-pixel sprite per frame in scratch memory: a frame table of dwords
 * (4 bytes apart) at `table`, the sprites from SCRATCH2 (arena offset
 * returned). */
static uint32_t enemy_sprites(uint32_t table, uint32_t frames)
{
    for (uint32_t i = 0; i < frames; i++) {
        wr32(table + 4 * i, 8 * i);
        wr16(SCRATCH2 + 8 * i, 0); wr16(SCRATCH2 + 8 * i + 2, 1); wr8(SCRATCH2 + 8 * i + 4, (uint8_t)(1 + i));
        wr16(SCRATCH2 + 8 * i + 5, 0xffff);
    }
    return SCRATCH2 - rd32(G_ARENA_BASE);
}

/* Class 8: one bomber on a short path in scratch memory, drifting or not,
 * its animation near the launch frame with the target sometimes exactly
 * 50 across; the effect and the launch never fire (they spawn objects). */
static void in_enemy8(void)
{
    enemy_world();
    const uint32_t e = 0x5298f8, path = SCRATCH + 0x400;
    for (uint32_t i = 0; i < 0xb6; i += 2) wr16(e + i, edge16());
    wr16(e, (uint16_t)(1 + below(400)));
    wr16(e + 2, (uint16_t)(1 + below(100)));
    wr16(0x495588, 1);
    wr32(e + 4, chance(50) ? 0 : 1);
    for (uint32_t i = 0; i < 4; i++) {
        wr32(path + 8 * i, (below(400) << 16) | (rnd() & 0xffff));
        wr32(path + 8 * i + 4, (below(200) << 16) | (rnd() & 0xffff));
    }
    wr32(path + 32, chance(10) ? 0x80000000u : 0);
    wr32(e + 8, chance(10) ? path + 32 : path);
    wr32(e + 0x14, chance(30) ? 2 * below(20) : 0);
    wr32(e + 0x18, (uint32_t)(int32_t)(below(0x24000) - 0x12000));
    wr32(e + 0x1c, (uint32_t)(int32_t)(below(0x200000) - 0x100000));
    wr32(e + 0x24, 4);
    wr32(e + 0x80, 16);
    wr32(e + 0x88, 32);
    wr32(e + 0x84, 4 * below(4));
    wr32(e + 0x20, chance(50) ? rd32(e + 0x84) : 4 * below(8));
    wr32(e + 0x28, chance(10) ? 1 : 0);
    wr16(e + 0xb2, (uint16_t)(1 + below(3)));
    wr16(e + 0xb4, (uint16_t)(1 + below(3)));
    wr32(e + 0x9a, 0xfffffff0u);
    wr32(e + 0x9e, 0xfffffff0u);
    wr32(e + 0x58, SCRATCH);
    wr32(e + 0x5c, enemy_sprites(SCRATCH, 8));
    wr16(e + 0x60, (uint16_t)(1 + below(40)));
    wr16(e + 0x62, (uint16_t)(1 + below(40)));
    wr16(e + 0x30, (uint16_t)below(4));              /* the guns within the game's ranges: a few */
    wr16(e + 0x32, (uint16_t)below(3));              /* bullets at a time (the spawner has no */
    wr16(e + 0x38, (uint16_t)(1 + below(5)));        /* bound beyond its pool) */
    wr16(e + 0x3e, (uint16_t)below(5));
    wr16(e + 0x74, (uint16_t)below(4));
    wr16(e + 0x78, (uint16_t)below(4));
    wr16(e + 0x76, (uint16_t)(4 * below(4)));
    wr16(e + 0x7a, (uint16_t)(4 * below(4)));
    wr16(G_TARGET_X, (uint16_t)below(400));
    wr16(G_TARGET_Y, (uint16_t)below(400));
    if (chance(40)) {                                /* the target below it, 49 to 51 across */
        const uint32_t at = rd32(e + 8);
        const uint16_t x = (uint16_t)((rd32(at) + rd32(e + 0x1c)) >> 16), y = (uint16_t)(rd32(at + 4) >> 16);
        const int16_t across = (int16_t)((chance(50) ? 1 : -1) * (int16_t)(49 + below(3)));
        wr16(G_TARGET_X, (uint16_t)(x + rd16(e + 0x60) - rd16(G_SCROLL_X) - 0x20 + across));
        wr16(G_TARGET_Y, (uint16_t)(y + rd16(e + 0x62) + below(20)));
    }
}

/* Class 9: one fighter waiting, diving or flying off, the target placed
 * near it on either side and either axis; its dive paths in scratch memory. */
static void in_enemy9(void)
{
    enemy_world();
    const uint32_t e = 0x52a2cc, arena = rd32(G_ARENA_BASE), paths = SCRATCH + 0x800;
    for (uint32_t i = 0; i < 0x4e; i += 2) wr16(e + i, edge16());
    wr16(e, 1);
    wr16(0x495db4, 1);
    wr16(e + 2, (uint16_t)below(3));
    wr32(e + 4, (uint32_t)(int32_t)((int32_t)below(500) - 50) << 15);
    wr32(e + 8, (uint32_t)(int32_t)((int32_t)below(300) - 50) << 15);
    for (uint32_t k = 0; k < 6; k++) {                /* six paths of three steps, then the end */
        const uint32_t p = paths + 0x40 * k;
        for (uint32_t i = 0; i < 3; i++) {
            wr16(p + 10 * i, (uint16_t)(4 * below(4)));
            wr32(p + 10 * i + 2, (uint32_t)(int32_t)(below(0x40000) - 0x20000));
            wr32(p + 10 * i + 6, (uint32_t)(int32_t)(below(0x40000) - 0x20000));
        }
        wr16(p + 30, 0xffff);
        wr32(SCRATCH + 0x700 + 4 * k, p - arena);
    }
    wr32(e + 0x26, SCRATCH + 0x700 - 0x495db8);
    wr32(e + 0xc, paths + 0x40 * below(6));
    wr16(e + 0x4c, (uint16_t)below(2));
    wr16(e + 0x22, (uint16_t)below(200));
    wr16(e + 0x24, chance(50) ? 0 : (uint16_t)below(200));
    wr32(e + 0x1a, chance(30) ? 2 * below(20) : 0);
    wr32(e + 0x2a, SCRATCH);
    wr32(e + 0x2e, enemy_sprites(SCRATCH, 4));
    wr16(e + 0x10, (uint16_t)(4 * below(4)));
    wr16(e + 0x32, (uint16_t)(1 + below(40)));
    wr16(e + 0x34, (uint16_t)(1 + below(40)));
    wr16(e + 0x4a, (uint16_t)(4 * below(4)));
    const int32_t x = (int32_t)rd32(e + 4) >> 15, y = (int32_t)rd32(e + 8) >> 15;
    wr16(G_TARGET_X, (uint16_t)(x + (int32_t)below(400) - 200));
    wr16(G_TARGET_Y, (uint16_t)(y + (int32_t)below(400) - 200));
}
/* The movement step (player.c): one or both players, each reading random
 * key states through one of the four keyboard schemes, at and past the
 * playfield's edges, under the autopilot (all three modes, near its point),
 * with swapped controls, the ship window, the view push on or off. */
static void targets_world(void);
static void part_shown(void);
static void dirty_free(uint32_t first, uint32_t stride, uint32_t n);
static void in_player_move(void)
{
    static const int16_t xs[] = {-0x12, -0x10, -0xf, 0, 0x100, 0x24f, 0x250, 0x252};
    static const int16_t ys[] = {-0xe, -0xc, -0xb, 0, 0xa0, 0x15f, 0x160, 0x162};
    targets_world();
    part_shown();
    dirty_free(0x521a9c, 0x20, 100);
    dirty_free(0x52271c, 0x5e, 50);
    wr16(0x46ffa6, (uint16_t)rnd());
    wr32(G_PLAYER_MASK, 1 + below(3));
    for (uint32_t i = 0; i < 256; i++) wr8(G_KEY_HISTORY + i, (uint8_t)below(4));
    for (unsigned p = 0; p < 2; p++) {
        wr32(0x46f444 + 4 * p, 8 + 4 * below(4));
        wr16(player_field(p, P1_X), (uint16_t)(chance(50) ? xs[below(8)] : (int16_t)below(0x260) - 0x10));
        wr16(player_field(p, P1_Y), (uint16_t)(chance(50) ? ys[below(8)] : (int16_t)below(0x170) - 0xc));
        wr16(player_field(p, P1_INVULNERABLE), chance(70) ? 0 : (uint16_t)(1 + below(5)));
        wr16(player_field(p, 0x4700e8), chance(60) ? 0 : (uint16_t)below(3));
        wr16(player_field(p, 0x4700ea), (uint16_t)(rd16(player_field(p, P1_X)) + below(9) - 4));
        wr16(player_field(p, 0x4700ec), (uint16_t)(rd16(player_field(p, P1_Y)) + below(9) - 4));
        wr16(player_field(p, 0x4700ee), (uint16_t)(1 + below(4)));
        wr16(player_field(p, 0x4700f0), (uint16_t)(1 + below(4)));
        wr16(player_field(p, 0x4700c4), chance(80) ? 0 : chance(50) ? 0xffff : edge16());
        wr16(player_field(p, 0x4700c6), (uint16_t)(1 + below(3)));
        wr8(player_field(p, 0x470089), (uint8_t)(chance(60) ? 1 : 2 * below(2)));
        wr16(player_field(p, 0x470094), (uint16_t)(0x50 * below(10)));
        wr16(player_field(p, 0x470096), chance(70) ? rd16(player_field(p, 0x470094)) : (uint16_t)(0x50 * below(10)));
        wr16(player_field(p, 0x470168), (uint16_t)(1 + below(4)));
        wr16(player_field(p, 0x47016a), (uint16_t)(1 + below(4)));
        wr8(player_field(p, 0x47016c), (uint8_t)below(5));
        wr8(player_field(p, 0x470188), (uint8_t)below(5));
        wr8(player_field(p, 0x470189), (uint8_t)below(5));
        wr8(player_field(p, 0x47018a), (uint8_t)below(2));
        wr16(player_field(p, 0x47009a), (uint16_t)(2 * below(20)));
        wr16(player_field(p, 0x47009c), (uint16_t)below(42));
        wr16(player_field(p, 0x4700a8), 1);           /* its contact checks wait a frame */
        /* the ship window: parts (often complete), energy at the limits */
        wr8(player_field(p, 0x470088), (uint8_t)(chance(50) ? 0 : 1 + below(0x3c)));
        wr32(player_field(p, 0x47008c), chance(60) ? rnd() | rnd() | rnd() : rnd());
        wr8(player_field(p, P1_SHIP_TYPE), (uint8_t)(chance(50) ? 0 : 1 + below(9)));
        wr8(player_field(p, P1_ENERGY), (uint8_t)(chance(60) ? 8 * (1 + below(3)) - below(2) : below(0x21)));
        wr16(0x4b063c + 2 * p, (uint16_t)below(0x91));
    }
    wr16(0x4b3ba0, (uint16_t)(chance(50) ? 4 : 0));
    wr16(G_SCROLL_X, (uint16_t)(below(0xa4) - 2));
    wr16(0x4b1f9c, (uint16_t)(below(5) - 2));
    wr16(0x47004a, chance(70) ? 0 : (uint16_t)below(0x130));
}
/* The ship state (player.c): the sliding values near and at their targets,
 * each player's ship type (RAIDEN too), speed, shown energy one step from
 * its energy (so that a special ship comes apart), the energy drain about
 * to tick, the gauge in and out of the range it is cut back from. */
static void in_ship_state(void)
{
    static const uint32_t slides[3] = {0x4b1f8c, 0x4b1fba, 0x4b1fd6};
    wr32(G_PLAYER_MASK, 1 + below(3));
    for (int i = 0; i < 3; i++) {
        wr16(slides[i] + 8, (uint16_t)below(100));
        wr16(slides[i], (uint16_t)(rd16(slides[i] + 8) + below(5) - 2));
        wr16(slides[i] + 2, (uint16_t)below(3));
        wr16(slides[i] + 4, (uint16_t)(1 + below(4)));
        wr16(slides[i] + 6, (uint16_t)(1 + below(3)));
    }
    for (unsigned p = 0; p < 2; p++) {
        static const uint8_t types[] = {0, 1, 4, 9, 9, 5};
        wr8(player_field(p, P1_SHIP_TYPE), types[below(6)]);
        wr16(player_field(p, P1_SPEED), (uint16_t)(2 + below(3)));
        wr16(player_field(p, 0x470168), (uint16_t)(2 + below(3)));
        wr8(player_field(p, P1_ENERGY), (uint8_t)below(4));
        wr8(player_field(p, 0x47004d), (uint8_t)(rd8(player_field(p, P1_ENERGY)) + below(3) - 1));
        wr16(player_field(p, 0x47017a), (uint16_t)below(3));
        wr16(player_field(p, 0x470178), (uint16_t)(1 + below(9)));
        wr32(0x4b0e04 + 0xc * p, chance(50) ? 0x15 + below(0xab) : below(0x100));
        wr16(player_field(p, P1_X), (uint16_t)(below(0x260) - 0x10));
        wr16(player_field(p, P1_Y), (uint16_t)(below(0x170) - 0xc));
    }
}
/* The arena's sine and cosine pairs (2.14) by angle (0..0xb40 in bytes),
 * which the level data brings. */
static void sine_table(void)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    for (uint32_t k = 0; k < 0xb40 / 4; k++) {
        const double r = k * 3.14159265358979323846 / 360.0;
        wr16(arena + 0x1f4f74 + 4 * k, (uint16_t)(int16_t)lround(sin(r) * 0x4000));
        wr16(arena + 0x1f4f76 + 4 * k, (uint16_t)(int16_t)lround(cos(r) * 0x4000));
    }
}
/* The ships drawn (player.c): each player's ship by tilt (plain, blinking
 * gauge, flashing), its exhaust flames or a flame burst near its last
 * step, ships 4, 6 and 9's hooks, the pieces of a ship that came apart along a
 * short path, an assembly about to close, the sphere waiting, growing or
 * done and ship 4's shield; one-pixel sprites and a small 12-vertex model
 * in scratch memory stand for the level's. */
static void in_draw_ships(void)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    const uint32_t base = enemy_sprites(SCRATCH + 0x100, 32);
    const uint32_t sprites = SCRATCH, flames = SCRATCH + 0x200, path = SCRATCH + 0x3000;
    for (uint32_t i = 0; i < 16; i++) wr32(sprites + 4 * i, base + 8 * i);
    for (uint32_t i = 0; i < 32; i++) {                      /* the flames: a pixel i across (the */
        const uint32_t at = SCRATCH2 + 0x1000 + 8 * i;       /* remap table may hide its colour) */
        wr16(at, (uint16_t)i); wr16(at + 2, 1); wr8(at + 4, (uint8_t)(1 + i)); wr16(at + 5, 0xffff);
    }
    for (uint32_t i = 0; i < 64; i++) wr32(flames + 4 * i, base + 0x1000 + 8 * (i % 32));
    for (uint32_t i = 0; i < 9; i++) wr32(0x470860 + 4 * i, base + 0x1000 + 8 * (i + 3));
    for (uint32_t i = 0; i < 27; i++) wr32(0x4b0828 + 4 * i, base + 8 * (i % 32));
    for (uint32_t t = 0; t < 9; t++) {
        wr16(0x4b067a + 0x30 * t, (uint16_t)(1 + below(0x20)));
        wr16(0x4b067a + 0x30 * t + 0x20, (uint16_t)(1 + below(0x20)));
    }
    for (uint32_t i = 0; i < 5; i++)
        for (uint32_t j = 0; j < 3; j++) wr16(path + 6 * i + 2 * j, (uint16_t)(1 + below(0x30)));
    wr16(path + 30, 0);
    sine_table();
    const uint32_t model = SCRATCH + 0x4000;                 /* the sphere's models: 12 vertices */
    for (uint32_t i = 0; i < 0x23; i++) wr32(0x47e998 + 4 * i, model - arena);
    for (uint32_t i = 0; i < 36; i++)                         /* the normals' squares stay in 32 bits */
        wr32(model + 4 * i, (0x20 + below(0x60)) * (chance(50) ? 1u : 0xffffffffu));
    static const uint32_t faces[4] = {0x47eb04, 0x47ea24, 0x47eb54, 0x47ea74};
    for (unsigned f = 0; f < 4; f++)                         /* flat faces (the shading needs the */
        for (unsigned i = 0; i < 4; i++) {                   /* level's models), one- or two-sided */
            wr32(faces[f] + 0x14 * i, below(2));
            wr32(faces[f] + 0x14 * i + 0x10, 1 + below(0xff));
        }
    wr32(0x470008, 0);
    wr32(0x47000c, 0);
    wr32(0x470010, 0x3400000);
    wr32(G_PLAYER_MASK, 1 + below(3));
    wr32(G_GAME_TIME, chance(30) ? 0x2d * below(20) : chance(30) ? 8 * below(80) : below(0x1000));
    wr8(0x470046, (uint8_t)(1 + below(4)));
    wr16(0x4b0caa, (uint16_t)(1 + below(4)));
    for (unsigned p = 0; p < 2; p++) {
        static const uint32_t hooks[] = {0, 0, 0x41804e, 0x418278, 0x4183ca};
        wr16(player_field(p, P1_INVULNERABLE), chance(70) ? 0 : (uint16_t)(1 + below(5)));
        wr8(player_field(p, P1_SHIP_TYPE), (uint8_t)below(10));
        wr8(player_field(p, 0x47004d), (uint8_t)(chance(50) ? 1 : below(4)));
        wr16(player_field(p, P1_X), (uint16_t)(below(0x260) - 0x10));
        wr16(player_field(p, P1_Y), (uint16_t)(below(0x170) - 0xc));
        wr32(player_field(p, 0x4700cc), chance(70) ? 0 : below(3));
        wr32(player_field(p, 0x4700d0), 4 * below(0x23));
        wr32(player_field(p, 0x4700d4), 4);
        wr32(player_field(p, 0x4700d8), chance(50) ? 0x88 : rd32(player_field(p, 0x4700d0)));
        wr32(player_field(p, 0x47006c), 4 * (1 + below(0x22)));
        for (unsigned a = 0; a < 2; a++)
            for (unsigned i = 0; i < 3; i++) {
                const uint32_t at = player_field(p, a ? 0x4700dc : 0x470070) + 4 * i;
                wr16(at, (uint16_t)below(0xb40));
                wr16(at + 2, (uint16_t)(below(0x41) - 0x20));
            }
        wr32(player_field(p, 0x470184), hooks[below(5)]);
        wr8(player_field(p, 0x47016d), (uint8_t)(1 + below(4)));
        wr16(player_field(p, 0x47016e), chance(30) ? 0 : (uint16_t)(4 + below(5)));
        wr8(player_field(p, 0x470188), (uint8_t)below(5));
        wr8(player_field(p, 0x470189), (uint8_t)below(5));
        wr32(player_field(p, 0x470170), sprites);
        wr16(player_field(p, 0x4700a8), (uint16_t)below(17));
        wr32(0x4b0e04 + 0xc * p, below(0x20));
        wr16(player_field(p, 0x470198), chance(60) ? 0 : (uint16_t)(1 + below(40)));
        wr8(player_field(p, 0x47019a), (uint8_t)(1 + below(8)));
        wr16(player_field(p, 0x47019c), (uint16_t)below(4));
        wr32(player_field(p, 0x47017c), chance(30) ? 0 : flames);
        wr16(player_field(p, 0x470180), (uint16_t)below(0x20));
        wr16(player_field(p, 0x470182), (uint16_t)(4 * below(5)));
        wr32(player_field(p, 0x470190), below(3));
        wr32(player_field(p, 0x4700f8), chance(40) ? 0 : path + 6 * below(6) - 0x1d468e - arena);
        wr8(player_field(p, 0x4700f4), (uint8_t)(1 + below(9)));
        wr16(player_field(p, 0x4700fc), (uint16_t)below(0x140));
        wr16(player_field(p, 0x4700fe), (uint16_t)below(0xc8));
        wr16(player_field(p, 0x4700f6), chance(40) ? 0 : (uint16_t)(0x12 * (1 + below(4))));
        wr8(player_field(p, 0x4700f3), (uint8_t)(1 + below(9)));
        wr16(player_field(p, 0x47007e), (uint16_t)below(20));
        wr16(0x4b0cac + 2 * p, (uint16_t)(chance(50) ? 0x13c0 + below(0x40) : 0x400 + below(0x1000)));
    }
}
/* The weapon step (weapons.c): a few live records (among free ones) in
 * each list: bombs about to land or drop a shot, missiles at and past the
 * playfield's edges with targets of every kind (a few small records of each
 * list, the single bosses on or off), satellites at the phases and
 * angles the code tests, ship 6's going back; each player's gauge at its
 * thresholds, fire held or not, the sphere waiting or not; ship 8 mostly
 * (its fire handler does nothing). The 200-slot list full or not. */
static void live(uint32_t base, uint32_t stride, uint32_t count_at, unsigned most, unsigned pct, uint16_t mark,
                 uint32_t words)
{
    unsigned n = 0;
    for (uint32_t i = 1; i <= most + 1; i++) {
        const uint32_t r = base + stride * i;
        for (uint32_t k = 0; k < words; k += 2) wr16(r + k, (uint16_t)below(0xc0));
        const bool on = i <= most && chance(pct);
        wr16(r, on ? (mark ? mark : (uint16_t)(1 + below(0x80))) : (chance(50) || !mark ? 0 : (uint16_t)(mark + 1)));
        n += on;
    }
    wr16(count_at, (uint16_t)n);
}
/* A list whose scan stops at any live record but which takes only state 1. */
static void live_states(uint32_t base, uint32_t stride, uint32_t count_at)
{
    unsigned n = 0;
    for (uint32_t i = 1; i <= 3; i++) {
        const uint32_t r = base + stride * i;
        for (uint32_t k = 0; k < stride; k += 2) wr16(r + k, (uint16_t)below(0xc0));
        const uint16_t state = i == 3 ? 0 : (uint16_t)below(3);
        wr16(r, state);
        n += state != 0;
    }
    wr16(count_at, (uint16_t)n);
}
static void in_weapons(void)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    sine_table();
    in_slot200();
    wr32(G_GAME_TIME, below(0x1000));
    wr32(G_PLAYER_MASK, 1 + below(3));
    wr16(G_SCROLL_X, (uint16_t)below(0xa0));
    /* bombs */
    wr8(0x4b093e, (uint8_t)(1 + below(4)));
    live(0x51ddea, 0x26, 0x4b093c, 3, 50, 0, 0x26);
    for (uint32_t i = 1; i <= 4; i++) {
        const uint32_t b = 0x51ddea + 0x26 * i;
        wr16(b + 4, (uint16_t)(below(0x400) - 0x200));
        wr16(b + 0xc, (uint16_t)(below(0x10) - 4));
        wr32(b + 0x10, 4 * below(4));
        wr32(b + 0x14, 4 * below(4));
        wr32(b + 0x1e, 4 * below(5));
        wr8(b + 0x1c, (uint8_t)(1 + below(4)));
    }
    /* missiles and their targets */
    live(0x51e4b0, 0x10, 0x4b0bb0, 3, 50, 0, 0x10);
    for (uint32_t i = 1; i <= 4; i++) {
        static const int16_t xs[] = {-0x581, -0x580, -0x57f, 0x100, 0x2000, 0x4fff, 0x5000};
        static const int16_t ys[] = {-0x4c1, -0x4c0, -0x4bf, 0x100, 0x1000, 0x31ff, 0x3200};
        const uint32_t m = 0x51e4b0 + 0x10 * i;
        wr16(m + 2, (uint16_t)(chance(40) ? xs[below(7)] : (int16_t)below(0x5000)));
        wr16(m + 4, (uint16_t)(chance(40) ? ys[below(7)] : (int16_t)below(0x3200)));
        static const uint16_t angles[] = {0, 1, 2, 0x2ce, 0x2cf};
        wr16(m + 6, chance(40) ? angles[below(5)] : (uint16_t)below(0x2d0));
        wr16(m + 8, (uint16_t)(chance(50) ? 0x2000 : 0x1f80 + below(0x100)));
        wr8(m + 9, (uint8_t)(chance(40) ? below(3) : below(0x30)));
        wr16(m + 0xa, (uint16_t)(chance(50) ? 0x300 : 0x2f0 + below(0x20)));
    }
    static const struct { uint32_t base, stride, count; uint16_t mark; } lists[] = {
        {0x527530, 0x38, 0x4711e8, 0}, {0x527816, 0x9a, 0x47125a, 0}, {0x527d88, 0x98, 0x479608, 0},
        {0x51f3b8, 8, 0x471006, 1}, {0x5289be, 0x42, 0x494010, 0}, {0x528f14, 0x14, 0x4711b6, 1},
        {0x528fb2, 0x3e, 0x494560, 0}, {0x529542, 0xbe, 0x49512c, 0}, {0x529fa0, 0x74, 0x495bb8, 0},
        {0x529842, 0xb6, 0x495588, 0}, {0x52a908, 0x44, 0x496334, 0}, {0x52aba2, 0x52, 0x496650, 2},
        {0x52a27e, 0x4e, 0x495db4, 0}, {0x52aed4, 0x54, 0x4967fc, 2}, {0x52a70e, 0x52, 0x496090, 0},
    };
    for (unsigned i = 0; i < sizeof lists / sizeof lists[0]; i++) {
        if (lists[i].mark == 2) live_states(lists[i].base, lists[i].stride, lists[i].count);
        else live(lists[i].base, lists[i].stride, lists[i].count, 1, 30, lists[i].mark, lists[i].stride);
        const uint32_t r = lists[i].base + lists[i].stride;
        static const uint8_t skips[] = {6, 6, 0x14};
        for (unsigned k = 0; k < 3; k++)
            if (chance(70)) wr16(r + skips[k], 0);
        if (lists[i].base == 0x51f3b8 && chance(30)) wr16(r + 4, (uint16_t)(0x8000 + below(0x100)));
        if (lists[i].base == 0x52a27e) {
            wr32(r + 4, below(0x100) << 15);
            wr32(r + 8, below(0x100) << 15);
        }
    }
    live(0x52b2bc, 0x5a4, 0x497908, 1, 15, 0, 0x5a4);       /* big enemies: ten parts each */
    wr32(0x52b2bc + 0x5a4 + 0x42, SCRATCH);
    wr16(0x52b2bc + 0x5a4 + 2, (uint16_t)(0x40 + below(0x40)));       /* its full health */
    for (uint32_t i = 0; i < 10; i++) wr16(SCRATCH + 2 * i, (uint16_t)(2 * below(0x40)));
    for (uint32_t i = 1; i <= 2; i++) {                      /* the final boss's parts (dword marks) */
        const uint32_t r = 0x52d114 + 0x34 * i;
        for (uint32_t k = 0; k < 0x34; k += 2) wr16(r + k, (uint16_t)below(0x400));
        wr32(r + 4, i == 1 && chance(30));
        wr32(r, chance(70));
    }
    wr16(0x4a964c, (uint16_t)rd32(0x52d114 + 0x34 + 4));
    wr16(0x497ae0, (uint16_t)chance(30));
    static const int32_t xe[] = {-0x581, -0x580, -0x57f, 0x4fff, 0x5000}, ye[] = {-0x4c1, -0x4c0, -0x4bf, 0x31ff, 0x3200};
    wr32(0x497b00, chance(50) ? (uint32_t)((xe[below(5)] + 0x2c0) * 1024) : below(0x1800000));
    wr32(0x497b04, chance(50) ? (uint32_t)((ye[below(5)] + 0x260) * 1024) : below(0x1000000));
    wr16(0x4983a0, (uint16_t)chance(30)); wr16(0x49880a, (uint16_t)chance(30));
    wr32(0x4983b0, below(0x1800000)); wr32(0x4983b4, below(0x1000000));
    wr16(0x498904, (uint16_t)chance(30)); wr16(0x498bb4, (uint16_t)chance(30));
    wr32(0x498ba8, below(0x300)); wr32(0x498bac, below(0x200));
    wr16(0x49e250, (uint16_t)chance(30)); wr16(0x49e26a, (uint16_t)chance(30));
    wr32(0x49e270, below(0x300)); wr32(0x49e274, below(0x200));
    const uint32_t m1 = 0x51e4b0 + 0x10;                     /* two bosses at the first missile, or */
    if (chance(30)) {                                        /* either side of it, as far each way */
        const uint32_t mx = 0x20 * below(0x200), my = 0x20 * below(0x180);
        const int32_t off = chance(50) ? 0 : 0x200;
        wr16(m1 + 2, (uint16_t)mx);
        wr16(m1 + 4, (uint16_t)my);
        wr16(0x498904, 1); wr16(0x498bb4, 0); wr16(0x49e250, 1); wr16(0x49e26a, 0);
        wr32(0x498ba8, (uint32_t)((int32_t)mx + off + 0x2c0) >> 5); wr32(0x498bac, (my + 0x260) >> 5);
        wr32(0x49e270, (uint32_t)((int32_t)mx - off + 0x2c0) >> 5); wr32(0x49e274, (my + 0x260) >> 5);
    }
    wr32(0x4a95b4, chance(30)); wr32(0x4a95c4, 0xd + below(4));
    wr16(0x4a95c0, (uint16_t)below(0x200)); wr16(0x4a95c2, (uint16_t)below(0x3000));
    wr32(0x4a977c, chance(30));
    wr16(0x4a9780, (uint16_t)below(0x200)); wr16(0x4a9782, (uint16_t)below(0x3000));
    wr32(0x4a9990, chance(30));
    wr16(0x4a999c, (uint16_t)below(0x200)); wr16(0x4a999e, (uint16_t)below(0x3000));
    /* satellites */
    for (uint32_t i = 0; i < 0x100; i += 2) wr16(arena + 0x1dfe2b + i, (uint16_t)below(0x40));
    live(0x51f0ca, 0x1a, 0x4b0d80, 3, 50, 0, 0x1a);
    for (uint32_t i = 1; i <= 4; i++) {
        static const uint16_t phases[] = {0, 0x26, 0x28, 0x2a, 0xc4, 0xc6};
        const uint32_t e = 0x51f0ca + 0x1a * i;
        if (rd16(e) && chance(50)) wr16(e, (uint16_t)(0x60 + below(0x10)));
        wr16(e + 2, chance(50) ? phases[below(6)] : (uint16_t)(2 * below(0x64)));
        wr32(e + 4, chance(30) ? 4 * below(5) : 4 * below(0x2d0));
        wr32(e + 8, 2 * below(0x12));
        wr16(e + 0x10, (uint16_t)(below(0x300) - 0x80));
        wr16(e + 0x12, (uint16_t)(below(0x200) - 0x40));
        wr16(e + 0x14, chance(50) ? rd16(e) : (uint16_t)below(0x80));
        wr32(e + 0x16, 4 * below(2));
    }
    /* each player's weapon */
    for (unsigned p = 0; p < 2; p++) {
        static const uint32_t gauges[] = {0, 0, 1, 0x14, 0x15, 0x16, 0xbf, 0xc0, 0xc1, 0x40};
        wr16(player_field(p, 0x470058), (uint16_t)below(3));
        wr8(player_field(p, P1_SHIP_TYPE), (uint8_t)(chance(50) ? 8 : chance(50) ? 6 : below(10)));
        wr16(0x55c990 + 0x18 * p, (uint16_t)below(4));
        wr32(0x4b0e04 + 0xc * p, gauges[below(10)]);
        wr32(player_field(p, 0x4700cc), chance(70) ? 0 : 1);
        wr16(player_field(p, P1_X), (uint16_t)below(0x240));
        wr16(player_field(p, P1_Y), (uint16_t)below(0x150));
    }
}
/* The fire handlers (fire.c): each list the shots go into near or at its
 * cap (its live records among the first few, a free one always among them),
 * both players' cooldowns and waits at 0 to 2, fire in each of its four
 * states, the gun levels, ship 6's charge over its rate, the sphere waiting
 * or not. */
static void in_fire(void)
{
    static const struct { uint32_t base, stride, count; uint16_t cap; bool dword; } lists[] = {
        {0x51db34, 0xc, 0x4b08e4, 0x3c, false}, {0x51ddea, 0x26, 0x4b093c, 0x10, false},
        {0x51e058, 0x18, 0x4b0a10, 0x24, true}, {0x51e3c4, 0xc, 0x4b0aa0, 0x14, false},
        {0x51e4b0, 0x10, 0x4b0bb0, 0x24, false}, {0x51e6f4, 0xc, 0x4b0c60, 0x8c, false},
        {0x51ed82, 0xe, 0x4b0c94, 0x1e, false}, {0x51ef10, 0x24, 0x4b0ca8, 0xc, false},
        {0x51f0ca, 0x1a, 0x4b0d80, 0x18, false}, {0x51f346, 0xe, 0x4b0dc8, 6, false},
        {0x51f39c, 0xc, 0x4b0e98, 2, true},
    };
    for (unsigned i = 0; i < sizeof lists / sizeof lists[0]; i++) {
        const uint16_t cap = lists[i].cap;
        const uint16_t n = chance(30) ? (uint16_t)(cap - below(cap < 3 ? cap + 1u : 3u)) : (uint16_t)below(cap < 4 ? cap : 4u);
        const uint32_t slots = n + 2u < cap ? n + 2u : cap;
        for (uint32_t k = 1; k <= slots; k++) {
            const uint32_t r = lists[i].base + lists[i].stride * k;
            for (uint32_t j = 0; j < lists[i].stride; j++) wr8(r + j, 0);
        }
        for (uint32_t placed = 0; placed < n && placed < slots;) {
            const uint32_t r = lists[i].base + lists[i].stride * (1 + below(slots));
            if (lists[i].dword ? rd32(r) : rd16(r)) continue;
            if (lists[i].dword) wr32(r, 1 + below(0x100)); else wr16(r, (uint16_t)(1 + below(0x100)));
            placed++;
        }
        wr16(lists[i].count, n);
    }
    wr32(G_GAME_TIME, below(0x1000));
    wr16(G_SCROLL_X, (uint16_t)below(0xa0));
    wr16(0x4b0caa, (uint16_t)(1 + below(8)));
    const bool cues_full = chance(10);                       /* the sound cues: room, or full */
    for (uint32_t i = 0; i < 25 * 8; i += 4) wr32(0x519c40 + i, cues_full ? 1 : 0);
    wr16(0x4ba908, (uint16_t)(cues_full ? 25 : 0));
    wr16(0x4b0cac, (uint16_t)below(0x1400));                 /* ship 6's discs */
    wr16(0x4b0cae, (uint16_t)below(0x1400));
    for (unsigned p = 0; p < 2; p++) {
        static const uint32_t releases[] = {0x4b08e8, 0x4b0a14, 0x4b0aa4, 0x4b0c64, 0x4b0c98};
        wr16(player_field(p, P1_X), (uint16_t)below(0x240));
        wr16(player_field(p, P1_Y), (uint16_t)below(0x150));
        wr16(0x55c990 + 0x18 * p, (uint16_t)below(4));
        wr16(player_field(p, 0x470058), (uint16_t)(chance(40) ? 0 : chance(40) ? rd16(releases[below(5)]) + below(2) : below(0x40)));
        wr8(player_field(p, 0x47005a), (uint8_t)(1 + below(3)));
        wr32(player_field(p, 0x47005c), below(5));
        wr8(player_field(p, 0x470060), (uint8_t)below(0x40));
        wr8(player_field(p, 0x470061), (uint8_t)below(3));
        wr8(player_field(p, 0x470062), (uint8_t)below(3));
        wr32(player_field(p, 0x470064), 2 * below(4));
        static const uint32_t waits[] = {0x470068, 0x47007c, 0x470080, 0x470084, 0x470086};
        for (unsigned k = 0; k < 5; k++) wr16(player_field(p, waits[k]), (uint16_t)below(3));
        wr16(player_field(p, 0x47007e), (uint16_t)(chance(30) ? 0 : below(0x20)));
        wr8(player_field(p, 0x470082), (uint8_t)below(2));
        wr32(player_field(p, 0x4700cc), chance(70) ? 0 : 1);
        wr8(player_field(p, P1_ENERGY), (uint8_t)below(0x20));
    }
}
/* The beams drawn (weapons.c): each player's gauge in every stretch and at
 * its edges (charging, the frames starting, firing, fading, over), the drain
 * about to tick with and without energy; each frame's sprites in the arena
 * are one pixel (its place by the sprite) then empty lines. */
static void in_beams(void)
{
    static const struct { uint32_t at; uint16_t h; } sprites[] = {
        {0x1e096a, 0x70}, {0x1e2ab8, 0x7d}, {0x1e56be, 0x4d}, {0x1e5451, 9}, {0x1e4cf5, 0x22},
        {0x1e75c0, 0x4a}, {0x1e7365, 9}, {0x1e6bc7, 0x24}, {0x1e91ab, 0x43}, {0x1e8f62, 9}, {0x1e88cf, 0x21},
        {0x1ea41f, 0x44}, {0x1ea1e8, 9}, {0x1ec486, 0x3e}, {0x1eb415, 0x17}, {0x1ed296, 0x3e}, {0x1eb990, 0x17},
        {0x1ee04c, 0x3e}, {0x1ebf0b, 0x17}, {0x1eee5c, 0x3e}, {0x1efc12, 0x3e}, {0x1f0a22, 0x3e},
        {0x1f19c7, 0x3b}, {0x1f17d8, 9}, {0x1f2767, 0x36}, {0x1f25b7, 9}, {0x1f329d, 0x34}, {0x1f3123, 9},
        {0x1f3c3b, 0x32}, {0x1f3b09, 9}, {0x1f442d, 0x2d}, {0x1f4331, 9}, {0x1f4a2d, 0x2b}, {0x1f4967, 9},
    };
    const uint32_t arena = rd32(G_ARENA_BASE);
    for (unsigned i = 0; i < sizeof sprites / sizeof sprites[0]; i++) {
        uint32_t at = arena + sprites[i].at;
        wr16(at, (uint16_t)(i % 0x10)); wr16(at + 2, 1); wr8(at + 4, (uint8_t)(1 + i));
        at += 5;
        for (uint16_t k = 0; k < sprites[i].h; k++, at += 2) wr16(at, 0xffff);
    }
    const bool cues_full = chance(10);
    for (uint32_t i = 0; i < 25 * 8; i += 4) wr32(0x519c40 + i, cues_full ? 1 : 0);
    wr16(0x4ba908, (uint16_t)(cues_full ? 25 : 0));
    static const uint32_t gauges[] = {0, 1, 2, 0x13, 0x14, 0x15, 0x16, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20,
                                      0xbf, 0xc0, 0xc1, 0xc2, 0xcb, 0xcc, 0xcd};
    for (unsigned p = 0; p < 2; p++) {
        const uint32_t g = 0x4b0e04 + 0xc * p;
        wr32(g, chance(40) ? gauges[below(20)] : chance(50) ? (chance(50) ? 0x16 + below(6) : 0xc1 + below(12)) : below(0xd0));
        wr32(g + 4, 0x400 + 0x200 * below(0x14));
        wr32(g + 8, below(3));
        wr8(player_field(p, P1_ENERGY), (uint8_t)below(3));
        wr16(player_field(p, P1_X), (uint16_t)below(0x240));
        wr16(player_field(p, P1_Y), (uint16_t)below(0x150));
    }
    wr32(0x4b0e1c, below(3));
    wr32(0x4b0e20, chance(50) ? rd32(0x4b0e1c) : below(3));
}
/* The contacts (contacts.c): the player's box ordinary or covering the
 * whole playfield, mostly on a special ship (a main ship's hit ends the
 * scan);
 * one record or none of every kind (enemies, big enemies, the bosses and
 * their arms, hazards, shapes and pixel-tested objects, their type records
 * in scratch memory), pickups and the floating part on and off the box;
 * the slot lists the hits and explosions use, full or not. */
static void one_record(uint32_t count_at, uint32_t base, uint32_t stride, unsigned pct)
{
    const uint32_t r = base + stride;
    for (uint32_t k = 0; k < stride; k += 2) wr16(r + k, (uint16_t)below(0x200));
    const bool on = chance(pct);
    wr16(r, on ? (uint16_t)(1 + below(0x40)) : 0);
    wr16(count_at, on);
}
static void in_contacts(void)
{
    const unsigned mode = below(4);               /* enemies; hazards, shapes and pixel objects; pickups; bosses */
    static uint32_t arena0;                       /* a hit can leave it overwritten */
    if (!arena0) arena0 = rd32(G_ARENA_BASE);
    wr32(G_ARENA_BASE, arena0);
    const uint32_t arena = arena0;
    sine_table();                                            /* the explosion's directions */
    static const struct { uint32_t first, stride, cap; } pools[] = {   /* nothing frees them here */
        {0x525c90, 0x1a0, 10}, {0x523ef4, 0x2c, 25}, {0x524340, 0xd8, 30}, {0x52271c, 0x5e, 50}, {0x520afc, 0x14, 200},
    };
    for (unsigned i = 0; i < 5; i++)
        for (uint32_t k = 0; k < pools[i].cap * pools[i].stride; k += 2) wr16(pools[i].first + k, 0);
    in_slot10(); in_slot25(); in_slot30(); in_slot50(); in_slot200();
    const bool cues_full = chance(10);
    for (uint32_t i = 0; i < 25 * 8; i += 4) wr32(0x519c40 + i, cues_full ? 1 : 0);
    wr16(0x4ba908, (uint16_t)(cues_full ? 25 : 0));
    wr32(G_GAME_TIME, below(0x1000));
    wr16(G_SCROLL_X, (uint16_t)below(0xa0));
    const bool huge = chance(mode == 2 ? 70 : 25);
    wr16(0x470890, huge ? (uint16_t)0xe000 : (uint16_t)below(0x20));
    wr16(0x470892, huge ? (uint16_t)0xe000 : (uint16_t)below(0x20));
    wr16(0x470894, (uint16_t)(huge ? 0x4000 : 0x10 + below(0x30)));
    wr16(0x470896, (uint16_t)(huge ? 0x4000 : 0x10 + below(0x30)));
    for (unsigned p = 0; p < 2; p++) {
        wr16(player_field(p, P1_X), (uint16_t)below(0x200));
        wr16(player_field(p, P1_Y), (uint16_t)below(0x150));
        wr8(player_field(p, P1_SHIP_TYPE), (uint8_t)(mode == 1 || chance(70) ? 1 + below(9) : 0));   /* a main */
        wr8(player_field(p, P1_ENERGY), (uint8_t)(chance(20) ? below(0x10) : 0x40 + below(0x40)));
        wr16(player_field(p, 0x4700a8), chance(80) ? 0 : (uint16_t)below(3));
        wr16(player_field(p, 0x4700f6), chance(90) ? 0 : 0x12);
        wr16(player_field(p, 0x47019e), (uint16_t)(2 + below(3)));
        wr8(player_field(p, 0x47005a), (uint8_t)(1 + below(3)));
        wr32(player_field(p, 0x47005c), below(4));
        wr8(player_field(p, 0x470060), (uint8_t)(chance(30) ? 0x4b : 0x19 + below(0x30)));
        for (uint32_t k = 0x47009e; k <= 0x4700a2; k += 2) wr16(player_field(p, k), (uint16_t)below(2));
        wr32(player_field(p, 0x47018c), below(4));
        wr8(player_field(p, 0x470088), (uint8_t)below(2));
        wr16(player_field(p, 0x470094), (uint16_t)(0x50 * below(10)));
        wr32(player_field(p, 0x47008c), rnd() & 0x7ffffff);
        wr32(player_field(p, 0x4700cc), below(2));
        wr16(0x55c990 + 0x18 * p, (uint16_t)below(4));      /* fire, let go when the ship is lost */
    }
    /* pickups and the floating part */
    for (uint32_t i = 1; i <= 3; i++) {
        const uint32_t r = 0x51f3b8 + 8 * i;
        wr16(r, mode == 2 && i < 3 && chance(50) ? 0x10 : 0);
        wr16(r + 2, (uint16_t)below(0x200));
        wr16(r + 4, (uint16_t)below(0x2000));
        wr16(r + 6, chance(20) ? 0x8000 : (uint16_t)below(0x20));
    }
    for (unsigned p = 0; p < 2 && mode == 2; p++) {          /* what their limits depend on */
        wr8(player_field(p, P1_ENERGY_MAX), (uint8_t)(0x19 + below(8)));
        wr8(player_field(p, P1_ENERGY), (uint8_t)(chance(50) ? below(4) : 0x16 + below(0xb)));
        wr8(player_field(p, P1_WEAPON_STEP), (uint8_t)below(3));
        wr8(player_field(p, P1_WEAPON2_DELAY), (uint8_t)(0x19 * (1 + below(3))));
        wr8(player_field(p, P1_LIVES), (uint8_t)below(8));
        wr32(player_field(p, P1_WEAPON2), below(5));
        wr32(player_field(p, P1_SCORE), chance(50) ? below(0x9c40) : below(0x1000000));
        wr16(player_field(p, 0x4700c4), (uint16_t)(chance(50) ? 0 : 0xffff));
    }
    if (mode == 2) {
        wr16(0x4711b4, (uint16_t)below(3));
        wr16(0x4b3ba2, (uint16_t)(chance(70) ? 0 : 1));
        rand_bytes(0x519a00, 0x36);
        rand_bytes(0x519d08, 0x80);
    }
    wr16(0x47100a, (uint16_t)((rd16(0x51f3c0) == 0x10 && rd16(0x51f3c6) != 0x8000)
                              + (rd16(0x51f3c8) == 0x10 && rd16(0x51f3ce) != 0x8000)));
    wr8(0x4b0620, (uint8_t)(mode == 2 && chance(40) ? 1 + below(27) : 0));
    wr16(0x4b0628, (uint16_t)below(0x200));
    wr16(0x4b062a, (uint16_t)below(0x2000));
    wr16(0x4b0630, (uint16_t)below(0x40));
    /* the enemies */
    static const struct { uint32_t count, base, stride, handler; } lists[] = {   /* handler: the */
        {0x4711e8, 0x527530, 0x38, 0x2e}, {0x47125a, 0x527816, 0x9a, 0x8a},           /* field its hit */
        {0x479608, 0x527d88, 0x98, 0x62}, {0x494010, 0x5289be, 0x42, 0x34},           /* routine calls */
        {0x494560, 0x528fb2, 0x3e, 0x30}, {0x49512c, 0x529542, 0xbe, 0x6e},           /* (here RAIDEN's */
        {0x495bb8, 0x529fa0, 0x74, 0x64}, {0x495588, 0x529842, 0xb6, 0x70},           /* sound hook)   */
        {0x495db4, 0x52a27e, 0x4e, 0x42}, {0x496090, 0x52a70e, 0x52, 0x46},
    };
    for (unsigned i = 0; i < sizeof lists / sizeof lists[0]; i++) {
        one_record(lists[i].count, lists[i].base, lists[i].stride, mode == 0 ? 30 : 0);
        const uint32_t r = lists[i].base + lists[i].stride;
        if (chance(60)) wr16(r + 6, 0);
        if (chance(60)) wr16(r + 0x14, 0);
        wr32(r + lists[i].handler, 0x4183ca);
    }
    one_record(0x497908, 0x52b2bc, 0x5a4, mode == 0 ? 15 : 0);
    wr32(0x52b2bc + 0x5a4 + 0x42, SCRATCH);
    wr16(0x52b2bc + 0x5a4 + 2, (uint16_t)(0x40 + below(0x40)));       /* its full health */
    for (uint32_t i = 0; i < 0x20; i++) wr16(SCRATCH + 2 * i, (uint16_t)(2 * below(0x40)));
    /* the bosses */
    for (uint32_t i = 0; i < 0x18; i += 2) {
        wr16(0x497c1c + i, (uint16_t)below(0x200));
        wr16(0x49847c + i, (uint16_t)below(0x200));
    }
    wr16(0x497ae0, (uint16_t)(mode == 3 && chance(40)));
    wr16(0x4983a0, (uint16_t)(mode == 3 && chance(40)));
    wr16(0x49880a, (uint16_t)chance(30));
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t a1 = 0x497d58 + 0xb0 * i, a2 = 0x49862c + 0x78 * i;
        for (uint32_t k = 2; k < 0x78; k += 2) { wr16(a1 + k, (uint16_t)below(0x200)); wr16(a2 + k, (uint16_t)below(0x200)); }
        wr16(a1, (uint16_t)(mode == 3 && chance(40)));
        wr16(a1 + 0x38, (uint16_t)(1 + below(0x64))); wr16(a2 + 0x38, (uint16_t)(1 + below(0x64)));   /* (a contact */
        wr32(a1 + 0xc, below(0x200) << 15); wr32(a1 + 0x10, below(0x200) << 15);
    }
    wr16(0x497b38, 1 + (uint16_t)below(0x64)); wr16(0x4983dc, 1 + (uint16_t)below(0x64));   /* never finds these run out) */
    for (uint32_t i = 0; i < 0x33; i++) {                       /* the lists their shakes go to */
        wr16(0x52c396 + 0x12 * i, 0); wr16(0x52c9d6 + 0x12 * i, 0);
        wr16(0x52c71e + 0xe * i, 0); wr16(0x52cd5e + 0xe * i, 0);
    }
    wr16(0x497c8e, 0); wr16(0x497c90, 0); wr16(0x4984c6, 0); wr16(0x4984c8, 0);
    wr16(0x498904, (uint16_t)(mode == 3 && chance(40)));
    for (uint32_t i = 0; i < 9; i++) {
        const uint32_t r = 0x4989e4 + 0x40 * i;
        wr16(r + 0x10, (uint16_t)chance(50));
        wr32(r + 4, below(0x200)); wr32(r + 8, below(0x200));
        wr32(r + 0x1e, below(0x40)); wr32(r + 0x22, below(0x40));
        wr16(r + 0x26, (uint16_t)(2 + below(10)));                    /* at 0 the hit needs the level */
    }
    wr16(0x49e250, (uint16_t)(mode == 3 && chance(40)));
    wr16(0x49e26a, (uint16_t)chance(30));
    wr32(0x49e270, below(0x200)); wr32(0x49e274, below(0x200));
    wr32(0x4a9774, (mode == 3 && chance(40)));
    wr32(0x4c1d98, 1 + below(6));                                       /* the level (a boss's death */
    wr32(0x556abc, below(3));                                           /* picks its next script) */
    static const uint32_t healths[] = {0x497ae0, 0x4983a0, 0x498904, 0x49e250, 0x497d58, 0x497e08, 0x497eb8,
                                       0x497f68, 0x49862c, 0x4986a4, 0x49871c, 0x498794};
    for (unsigned i = 0; i < sizeof healths / sizeof healths[0]; i++) {   /* health, then full health */
        const bool high = healths[i] != 0x49e250 && healths[i] != 0x498904 && chance(50);   /* those two */
        wr16(healths[i] + 2, (uint16_t)(1 + below(high ? 0x2000 : 0x40)));   /* need the level when they live on */
        if (rd16(healths[i]) || (i >= 8 && mode == 3)) wr16(healths[i], (uint16_t)(1 + below(rd16(healths[i] + 2))));
    }
    wr16(0x4a9780, (uint16_t)below(0x200)); wr16(0x4a9782, (uint16_t)below(0x3000));
    /* hazards, shapes and pixel-tested objects, their types in scratch memory */
    const uint32_t types = SCRATCH + 0x1000;
    for (uint32_t k = 0; k < 0x400; k += 2) wr16(types + k, (uint16_t)below(0x40));
    wr32(0x4b1634, types); wr32(0x4b16b8, types + 0x100); wr32(0x4b1b7c, types + 0x200); wr32(0x4b1050, types + 0x300);
    wr16(types + 1, (uint16_t)(0x20 + below(0x20)));
    wr8(types + 0xd, (uint8_t)(1 + below(0x30)));                       /* the hazard's strength */
    wr32(types + 0x100 + 0x18, below(0x10)); wr16(types + 0x100 + 0x26, (uint16_t)below(3));
    wr32(types + 0x200 + 8, types + 0x380);
    wr16(types + 0x300 + 1, (uint16_t)(0x20 + below(0x20)));
    wr32(types + 0x300 + 0xd, 0x10000);
    one_record(0x4b135a, 0x51fb94, 0x18, mode == 1 ? 30 : 0);
    wr16(0x51fb94 + 0x18 + 0x16, 0);
    if (rd16(0x51fb94 + 0x18) && chance(30)) wr16(0x51fb94 + 0x18, (uint16_t)(rd16(types + 1) - below(2)));   /* at its end */
    wr32(0x51fb94 + 0x18 + 2, below(0x200) << 15); wr32(0x51fb94 + 0x18 + 6, below(0x200) << 15);
    one_record(0x4b16b6, 0x51fd6e, 0x1e, mode == 1 ? 30 : 0);
    wr16(0x51fd6e + 0x1e + 0x16, 0);
    wr32(0x51fd6e + 0x1e + 0x1a, below(0x10));
    wr32(0x51fd6e + 0x1e + 2, below(0x200) << 15); wr32(0x51fd6e + 0x1e + 6, below(0x200) << 15);
    for (uint32_t k = 0; k < 0x1c * 2; k += 4) wr32(0x520220 + 0x1c + k, below(0x60));   /* strengths stay */
    wr32(0x520220 + 0x1c, mode == 1 && chance(30) ? 1 + below(0x10) : 0);
    wr16(0x4b1b28, rd32(0x520220 + 0x1c) != 0);
    wr16(0x520220 + 0x1c + 0x12, (uint16_t)(0x12 + below(4)));
    wr16(0x520220 + 0x1c + 0x18, 0);
    one_record(0x4b1048, 0x51f498, 0xc, mode == 1 ? 30 : 0);
    wr16(0x51f498 + 0xc + 0xa, 0);
    if (rd16(0x51f498 + 0xc) && chance(30)) wr16(0x51f498 + 0xc, (uint16_t)(rd16(types + 0x301) - below(2)));
    {                                                        /* near the ship, masks with bits */
        const uint32_t o = 0x51f498 + 0xc, t = types + 0x300;
        const uint16_t px = rd16(P1_X), py = rd16(P1_Y);
        wr16(o + 2, (uint16_t)((uint16_t)(py - rd16(t + 0x18) + (chance(50) ? 0x3c + below(0xc) : below(0x48))) << 4));
        wr16(o + 4, (uint16_t)((uint16_t)(px + rd16(G_SCROLL_X) - rd16(t + 0x16) + below(0x40)) << 4));
        const bool sparse = chance(50);          /* (sparse: rows of a bit against a dense ship, so the */
        for (uint32_t k = 0; k < 0x400; k += 4)  /* shift, the side and the rows decide) */
            wr32(arena + 0x10000 + k, chance(50) ? 0 : sparse ? 1u << below(32) : rnd());
        for (unsigned ty = 0; ty < 10; ty++)
            if (rd32(ty * 4 + 0x470014) < 0x300000)
                for (uint32_t k = 0; k < 0x240; k += 4)
                    wr32(arena + rd32(ty * 4 + 0x470014) + k,
                         sparse ? (chance(70) ? 0xffffffffu : rnd() | rnd() | rnd()) : chance(50) ? 0 : rnd());
    }
    /* sometimes a box edge exactly on a record's (both players at one place: one box) */
    if (chance(40)) {
        const uint16_t px = rd16(P1_X), py = rd16(P1_Y);
        int16_t l = (int16_t)(px - 0x100), r = (int16_t)(px + 0x100), t = (int16_t)(py - 0x100), b = (int16_t)(py + 0x100);
        int16_t edge[4] = {0};                               /* left, right, top, bottom of the record */
        bool have = true;
        if (mode == 1 && rd16(0x4b135a)) {                   /* the hazard */
            const uint32_t e = 0x51fb94 + 0x18, ty = types;
            edge[2] = (int16_t)(((int32_t)(rd32(e + 6) + 0x4000) >> 15) - rd16(ty + 0x1a));
            edge[3] = (int16_t)(edge[2] + rd16(ty + 0x1e));
            edge[0] = (int16_t)(((int32_t)(rd32(e + 2) + 0x4000) >> 15) - rd16(G_SCROLL_X) - rd16(ty + 0x18));
            edge[1] = (int16_t)(edge[0] + rd16(ty + 0x1c));
        } else if (mode == 0 && rd16(0x497908)) {            /* the big enemy's first part */
            const uint32_t e = 0x52b2bc + 0x5a4, off = rd16(SCRATCH + 0x12);
            const int16_t cx = (int16_t)(2 * rd16(off + e + 0xb0)), ay = (int16_t)(2 * rd16(off + e + 0xb2));
            edge[0] = (int16_t)(cx - 0xc); edge[1] = (int16_t)(cx + 0xc); edge[2] = (int16_t)(ay - 0xa); edge[3] = (int16_t)(ay + 0xa);
        } else if (mode == 2 && rd16(0x47100a)) {             /* the first pickup */
            const uint32_t e = 0x51f3b8 + 8;
            edge[2] = (int16_t)((int16_t)rd16(e + 4) / 30 - 0x22); edge[3] = (int16_t)(edge[2] + 0x14);
            edge[0] = (int16_t)(0xc + rd16(e + 2) - rd16(G_SCROLL_X)); edge[1] = (int16_t)(edge[0] + 0x1a);
        } else if (mode == 3 && rd16(0x497d58)) {             /* the first arm's first segment */
            const int16_t ax = (int16_t)((int32_t)rd32(0x497d58 + 0xc) >> 15), ay = (int16_t)((int32_t)rd32(0x497d58 + 0x10) >> 15);
            edge[0] = (int16_t)(ax - 0xe); edge[1] = (int16_t)(ax + 0xe); edge[2] = (int16_t)(ay - 0xc); edge[3] = (int16_t)(ay + 0xc);
        } else if (mode == 3 && rd16(0x49e250) && !rd16(0x49e26a)) {   /* the level 5 boss */
            const int16_t cx = (int16_t)rd32(0x49e270), cy = (int16_t)rd32(0x49e274);
            edge[0] = (int16_t)(cx - 0x60); edge[1] = (int16_t)(cx + 0x60); edge[2] = (int16_t)(cy - 0x50); edge[3] = (int16_t)(cy + 0x50);
        } else if (mode == 3 && rd32(0x4a9774)) {            /* the last boss's dome */
            edge[0] = (int16_t)(rd16(0x4a9780) - rd16(G_SCROLL_X) + 0x31); edge[1] = (int16_t)(edge[0] + 0x5a);
            edge[2] = (int16_t)((int16_t)rd16(0x4a9782) / 30 - 0x6a); edge[3] = (int16_t)(edge[2] + 0x46);
        } else if (mode == 2 && rd8(0x4b0620)) {             /* the part */
            edge[2] = (int16_t)((uint16_t)(0x5dc + rd16(0x4b062a)) / 0x1e - 0x20);
            edge[3] = (int16_t)(edge[2] + 2 * rd16(0x4b0630) - 0x16);
            edge[0] = (int16_t)(0xe + rd16(0x4b0628) - rd16(G_SCROLL_X)); edge[1] = (int16_t)(edge[0] + 4);
        } else {
            have = false;
        }
        if (have) {
            const int16_t nudge = (int16_t)(below(3) - 1);  /* on it, or a unit either side */
            for (int i = 0; i < 4; i++) edge[i] = (int16_t)(edge[i] + nudge);
            switch (below(4)) {
            case 0: l = edge[1]; r = (int16_t)(l + 0x100); t = (int16_t)(edge[2] - 0x80); b = (int16_t)(edge[3] + 0x80); break;
            case 1: r = edge[0]; l = (int16_t)(r - 0x100); t = (int16_t)(edge[2] - 0x80); b = (int16_t)(edge[3] + 0x80); break;
            case 2: t = edge[3]; b = (int16_t)(t + 0x100); l = (int16_t)(edge[0] - 0x80); r = (int16_t)(edge[1] + 0x80); break;
            default: b = edge[2]; t = (int16_t)(b - 0x100); l = (int16_t)(edge[0] - 0x80); r = (int16_t)(edge[1] + 0x80); break;
            }
            wr16(0x470890, (uint16_t)(l - px)); wr16(0x470894, (uint16_t)(r - l));
            wr16(0x470892, (uint16_t)(t - py)); wr16(0x470896, (uint16_t)(b - t));
            wr16(player_field(1, P1_X), px); wr16(player_field(1, P1_Y), py);
        }
    }
    (void)arena;
    WR_REG(R_EBP, 4, 0x520000 + below(0x10000));             /* the slot searches keep EBP's upper half */
}

/* The players' shots (collide.c): some shots in every list, blasts and the
 * sweeping ships, in one corner of the screen so that many touch a target,
 * also by an edge or a corner. */
static void shots_world(void)
{
    static const struct { uint32_t count, base, stride, owner; } lists[] = {
        {0x4b08e4, 0x51db34, 0x0c, 0x08}, {0x4b093c, 0x51ddea, 0x26, 0x22}, {0x4b0a10, 0x51e058, 0x18, 0x14},
        {0x4b0bb0, 0x51e4b0, 0x10, 0x0c}, {0x4b0aa0, 0x51e3c4, 0x0c, 0x08}, {0x4b0c60, 0x51e6f4, 0x0c, 0x08},
        {0x4b0c94, 0x51ed82, 0x0e, 0x0a}, {0x4b0d80, 0x51f0ca, 0x1a, 0x16}, {0x4b0ca8, 0x51ef10, 0x24, 0x20},
    };
    wr16(G_SCROLL_X, (uint16_t)below(0x20));
    const unsigned only = below(16);                            /* one kind alone, or a mixture */
    for (unsigned i = 0; i < 9; i++) {
        uint16_t live = 0;
        for (uint32_t k = 1; k <= 5; k++) {
            const uint32_t r = lists[i].base + k * lists[i].stride;
            for (uint32_t o = 0; o < lists[i].stride; o += 2) wr16(r + o, 0);
            if (!chance(only == i ? 70 : only < 9 ? 0 : 25)) continue;
            live++;
            const uint16_t x = (uint16_t)below(0x60), y = (uint16_t)(0x20 + below(0x60));
            wr16(r, (uint16_t)(1 + below(0x10)));                   /* (a count or a strength) */
            wr16(r + 2, x);
            wr16(r + 4, y);
            switch (i) {
            case 0: case 4: case 5: case 6: wr16(r, y); break;       /* y first */
            case 1: wr16(r + 4, (uint16_t)(y << 5)); wr16(r + 0xc, (uint16_t)below(0x20)); break;
            case 2: wr16(r, (uint16_t)rnd()); wr16(r + 2, y); wr16(r + 6, x); break;
            case 3: wr16(r + 2, (uint16_t)(x << 5)); wr16(r + 4, (uint16_t)(y << 5)); break;
            case 7:
                wr16(r + 2, (uint16_t)(0x26 + below(5)));
                wr16(r + 0x14, (uint16_t)(rd16(r) + chance(50)));
                wr16(r + 0xc, x); wr16(r + 0xe, y);
                break;
            case 8:
                for (uint32_t o = 0xc; o < 0x1c; o += 2) wr16(r + o, (uint16_t)below(0x30));
                wr32(r + 0x1c, 2 * below(4));
                break;
            default: break;
            }
            wr32(r + lists[i].owner, 4 * below(2));
        }
        wr16(lists[i].count, live);
    }
    for (unsigned p = 0; p < 2; p++) {
        wr32(0x4b0e04 + 0xc * p, chance(25) ? (chance(50) ? 0x1a + below(3) : 0xbf + below(3)) : 0);
        wr32(player_field(p, 0x47005c), below(5));              /* the missiles' strength */
        wr16(player_field(p, P1_X), (uint16_t)below(0x60));
        wr16(player_field(p, P1_Y), (uint16_t)below(0x60));
    }
    for (uint32_t a = 0x5199e0; a <= 0x5199e8; a += 4) wr32(a, chance(70) ? 0 : 1 + below(4));   /* sounds held off */
}

/* One kind of target, up to three records: every field small, then what the
 * kind's position, health and hit need. */
typedef struct {
    uint32_t count, base, stride;
    uint8_t x, y, shift_x, shift_y;     /* its position and the fixed point */
    bool wide;                          /* dwords */
    uint8_t times30;                    /* y in 1/30 pixels */
    uint8_t skip, handler, handler2;    /* a field that leaves it out; the fields its hit calls */
    uint8_t deaths;                     /* its death handlers: a row of k_deaths */
} kind;
/* The death handlers the game's records have, by enemy class; then objects 2
 * to 4 and the armoured ones. */
static const uint32_t k_deaths[15][8] = {
    [1] = {0x438c62}, [2] = {0x439069, 0x43911a}, [3] = {0x439460, 0x439529, 0x4395f2, 0x4396bb, 0x439784},
    [4] = {0x439bf8, 0x439cd0}, [5] = {0x43a170, 0x43a186, 0x43a2f8, 0x43a3c9}, [6] = {0x43bb05, 0x43bcb1},
    [7] = {0x43c14d}, [8] = {0x43c5dc}, [9] = {0x43fa90, 0x43fac1}, [10] = {0x43fe31}, [11] = {0x437c67},
    [12] = {0x437ece, 0x437ffb, 0x438128, 0x438255}, [13] = {0x4384e5, 0x438616, 0x438753, 0x438890},
    [14] = {0x43a7a0, 0x43a819},
};
static uint32_t death_handler(unsigned row)
{
    unsigned n = 0;
    while (n < 8 && k_deaths[row][n]) n++;
    return n && chance(85) ? k_deaths[row][below(n)] : 0x4183ca;       /* (RAIDEN's sound hook) */
}
/* A table of effects with its count right (a call can make any number of
 * explosions): some slots used, all, or all but a few. */
static void effects(uint32_t count1, uint32_t count2, uint32_t cap, uint32_t first, uint32_t stride)
{
    const uint32_t used = chance(10) ? cap : chance(20) ? cap - below(4) : below(cap / 2), at = below(cap);
    for (uint32_t i = 0; i < cap; i++) wr32(first + stride * ((at + i) % cap), i < used);
    const uint32_t a = count2 ? below(used + 1) : used;
    wr16(count1, (uint16_t)a);
    if (count2) wr16(count2, (uint16_t)(used - a));
}
/* The world of every shot: the contacts' and the shots; room for bonuses. */
static void targets_world(void)
{
    in_contacts();
    shots_world();
    for (uint32_t i = 0; i < 10; i++) wr16(0x51f440 + 0xa * i, 0);
    effects(0x4accce, 0x4accd0, 200, 0x520afc, 0x14);
    effects(0x4acab0, 0x4acab2, 30, 0x524340, 0xd8);
    effects(0x4b04c8, 0, 100, 0x521a9c, 0x20);
    effects(0x4abba8, 0, 50, 0x52271c, 0x5e);
    effects(0x4ab678, 0x4ab67a, 25, 0x523ef4, 0x2c);
    effects(0x4acb64, 0x4acb66, 10, 0x525c90, 0x1a0);
    effects(0x4acccc, 0, 50, 0x526cd0, 0x28);
    static const uint32_t counts[] = {0x471006, 0x4711b6, 0x496334, 0x496650, 0x4967fc, 0x496eb8, 0x4a964c};
    for (unsigned i = 0; i < sizeof counts / sizeof counts[0]; i++) wr16(counts[i], 0);   /* (the last call's) */
    wr16(0x4b203c, 0);
    wr16(0x46ffa6, (uint16_t)rnd());                            /* the random seed */
    wr32(0x46ffa0, rnd());                                      /* the frame: which hits sound and smoke */
    for (uint32_t i = 0; i < 9; i++) wr16(0x4989e4 + 0x40 * i + 0x3e, (uint16_t)(1 + below(4)));   /* (KillAll divides by it) */
    wr32(0x51891c, chance(10) ? 10 : below(8));                 /* the sounds in sequence */
    for (uint32_t i = 0; i < 10; i++) wr32(0x52d028 + 0x10 * i, i < rd32(0x51891c));
}
static void targets_at(const kind *k, uint16_t value, unsigned pct_value)
{
    uint16_t live = 0;
    for (uint32_t i = 1; i <= 4; i++) {
        const uint32_t r = k->base + i * k->stride;
        for (uint32_t o = 0; o < k->stride; o += 2) wr16(r + o, (uint16_t)below(0x40));
        wr16(r, 0);
        if (!chance(50)) continue;
        live++;
        wr16(r, value && chance(pct_value) ? value : (uint16_t)(1 + below(0x40)));
        const uint32_t far = below(40);                           /* now and then off the screen */
        const uint32_t x = (below(0x60) + (far == 0 ? 0x2c0 : far == 1 ? (uint32_t)-0xc0 : 0)) << k->shift_x;
        const uint32_t y = ((below(0x60) + (far == 2 ? 0x1c0 : far == 3 ? (uint32_t)-0xc0 : 0)) << k->shift_y) * (k->times30 ? 30 : 1);
        if (k->wide) { wr32(r + k->x, x); wr32(r + k->y, y); }
        else { wr16(r + k->x, (uint16_t)x); wr16(r + k->y, (uint16_t)y); }
        if (k->skip && chance(70)) wr16(r + k->skip, 0);
        if (k->handler) {
            wr32(r + k->handler, death_handler(k->deaths));
            if (chance(50)) wr32(r + k->handler - 4, rd32(0x4b2040 + 6 * below(8)));   /* points worth a bonus */
        }
        if (k->handler2) wr32(r + k->handler2, death_handler(k->deaths));
    }
    wr16(k->count, live);
}
static void shots_at(const kind *k, uint16_t value, unsigned pct_value)
{
    targets_world();
    targets_at(k, value, pct_value);
}
#define SHOTS_AT(name, value, pct, ...)                                     \
    static void at_##name(void)                                             \
    {                                                                       \
        static const kind k = {__VA_ARGS__};                                \
        targets_at(&k, value, pct);                                         \
    }                                                                       \
    static void in_shots_##name(void) { targets_world(); at_##name(); }
SHOTS_AT(enemy1, 0, 0, 0x4711e8, 0x527530, 0x38, 6, 4, 5, 0, false, 0, 0, 0x2e, 0, 1)
SHOTS_AT(enemy2, 0, 0, 0x47125a, 0x527816, 0x9a, 2, 4, 0, 0, false, 0, 6, 0x8a, 0, 2)
SHOTS_AT(enemy3, 0, 0, 0x479608, 0x527d88, 0x98, 2, 4, 0, 0, false, 0, 6, 0x62, 0, 3)
SHOTS_AT(enemy4, 0, 0, 0x494010, 0x5289be, 0x42, 2, 4, 5, 0, false, 0, 0, 0x34, 0, 4)
SHOTS_AT(enemy6, 0, 0, 0x49512c, 0x529542, 0xbe, 0xe, 0x10, 0, 0, false, 0, 0, 0x6e, 0, 6)
SHOTS_AT(enemy7, 0, 0, 0x495bb8, 0x529fa0, 0x74, 0xa, 0xc, 0, 0, false, 0, 0, 0x64, 0, 7)
SHOTS_AT(enemy8, 0, 0, 0x495588, 0x529842, 0xb6, 0xe, 0x12, 0, 0, false, 0, 0, 0x70, 0, 8)
SHOTS_AT(enemy9, 0, 0, 0x495db4, 0x52a27e, 0x4e, 4, 8, 15, 15, true, 0, 0, 0x42, 0, 9)
SHOTS_AT(class10, 0, 0, 0x496090, 0x52a70e, 0x52, 2, 4, 0, 0, false, 0, 0, 0x46, 0, 10)
SHOTS_AT(object2, 0, 0, 0x496334, 0x52a908, 0x44, 0x10, 0x12, 5, 0, false, 1, 6, 0x30, 0, 11)
SHOTS_AT(object3, 1, 80, 0x496650, 0x52aba2, 0x52, 0xa, 0xc, 0, 0, false, 1, 6, 0x3a, 0, 12)
SHOTS_AT(object4, 1, 80, 0x4967fc, 0x52aed4, 0x54, 0xa, 0xc, 0, 0, false, 1, 6, 0x3a, 0, 13)
static void at_enemy5(void)
{
    static const kind k = {0x494560, 0x528fb2, 0x3e, 2, 4, 0, 0, false, 0, 0x14, 0x30, 0, 5};
    targets_at(&k, 0, 0);
    wr16(0x494584, (uint16_t)below(3));                         /* the last of a wave leaves an item */
    wr16(0x494586, (uint16_t)(6 * below(8)));
}
static void in_shots_enemy5(void) { targets_world(); at_enemy5(); }
static void at_armoured(void)
{
    static const kind k = {0x496eb8, 0x52b224, 0x4c, 2, 4, 5, 0, false, 1, 0, 0x28, 0x2c, 14};
    targets_at(&k, 0, 0);
    for (uint32_t i = 1; i <= 4; i++) {
        const uint32_t r = k.base + i * k.stride;
        if (!rd16(r)) continue;
        wr16(r, (uint16_t)(chance(80) ? 2 | (rnd() & 0xd) : 1));
        if (chance(80)) wr16(r + 0x1a, (uint16_t)(1 + below(0x20)));
        wr16(r + 0x32, (uint16_t)(1 + below(8)));                 /* divisors */
        wr16(r + 0x34, (uint16_t)(8 + below(8)));                 /* (few enough puffs for their record) */
        wr16(r + 0x3e, (uint16_t)(rd16(r + 0x1a) + below(0x40)));   /* the health when a plate last broke */
    }
}
static void in_shots_armoured(void) { targets_world(); at_armoured(); }
/* Pickups and the first kind of object: exactly state 1 is live; only those count. */
static void ones(uint32_t count, uint32_t base, uint32_t stride)
{
    uint16_t live = 0;
    for (uint32_t i = 1; i <= 4; i++) {
        const uint32_t r = base + i * stride;
        const bool on = chance(50);
        live += on;
        wr16(r, on ? 1 : chance(50) ? 2 : 0);
        wr16(r + 2, (uint16_t)below(0x60));
        wr16(r + 4, (uint16_t)(30 * below(0x90) + below(30)));
    }
    wr16(count, live);
}
static void at_pickup(void) { ones(0x471006, 0x51f3b8, 8); }
static void at_object1(void) { ones(0x4711b6, 0x528f14, 0x14); }
static void in_shots_pickup(void) { targets_world(); at_pickup(); }
static void in_shots_object1(void) { targets_world(); at_object1(); }
/* Enemy shots, hazards and shapes near or past the end their types give. */
static void in_shots_shot(void)
{
    static const kind k = {0x4b1048, 0x51f498, 0xc, 4, 2, 4, 4, false, 0, 0, 0, 0, 0};
    shots_at(&k, 0, 0);
    for (uint32_t i = 1; i <= 4; i++) wr16(k.base + i * k.stride + 0xa, 0);
}
static void in_shots_hazard(void)
{
    static const kind k = {0x4b135a, 0x51fb94, 0x18, 2, 6, 15, 15, true, 0, 0, 0, 0, 0};
    shots_at(&k, 0, 0);
    for (uint32_t i = 1; i <= 4; i++) {
        wr16(k.base + i * k.stride + 0x16, 0);
        wr32(k.base + i * k.stride + 2, rd32(k.base + i * k.stride + 2) + below(0x8000));
    }
}
static void in_shots_shape(void)
{
    static const kind k = {0x4b16b6, 0x51fd6e, 0x1e, 2, 6, 15, 15, true, 0, 0, 0, 0, 0};
    shots_at(&k, 0, 0);
    for (uint32_t i = 1; i <= 4; i++) {
        wr16(k.base + i * k.stride + 0x16, 0);
        wr32(k.base + i * k.stride + 0x1a, below(0x10));
        wr32(k.base + i * k.stride + 6, rd32(k.base + i * k.stride + 6) + below(0x8000));
    }
}
/* The big enemies and the bosses: healthy, or about to blow up. */
static uint16_t big_health(void) { return (uint16_t)(chance(60) ? 0x2000 : 1 + below(chance(50) ? 8 : 0x400)); }
static void at_big(void)
{
    static const kind k = {0x497908, 0x52b2bc, 0x5a4, 2, 4, 0, 0, false, 0, 0, 0, 0, 0};
    targets_at(&k, big_health(), 80);
    for (uint32_t i = 1; i <= 4; i++) {
        wr32(k.base + i * k.stride + 0x42, SCRATCH);
        wr16(k.base + i * k.stride + 2, (uint16_t)(chance(50) ? 0x2000 : 0x400));
    }
    for (uint32_t i = 3; i <= 4; i++) wr16(k.base + i * k.stride, 0);       /* the table holds two */
    wr16(k.count, (uint16_t)((rd16(k.base + k.stride) != 0) + (rd16(k.base + 2 * k.stride) != 0)));
}
static void in_shots_big(void) { targets_world(); at_big(); }
static void at_boss(void)
{
    static const uint32_t healths[] = {0x497ae0, 0x497d58, 0x497e08, 0x497eb8, 0x497f68, 0x4983a0};
    for (unsigned i = 0; i < 6; i++) {
        wr16(healths[i] + 2, (uint16_t)(chance(50) ? 0x400 : 0x2000));
        wr16(healths[i], chance(80) ? big_health() : 0);
    }
    for (uint32_t a = 0; a < 2; a++) {                          /* bodies and joints */
        for (uint32_t i = 0; i < 4; i++) {
            const uint32_t arm = a ? 0x49862c + 0x78 * i : 0x497d58 + 0xb0 * i;
            for (uint32_t o = 0xc; o < 0x34; o += 4) wr32(arm + o, (below(0x60) << 15) + below(0x8000));
            wr32(arm + 0x34, chance(50) ? 1 : (uint32_t)-1);
            wr16(arm + 0x38, (uint16_t)(1 + below(0x70)));
        }
        wr32(a ? 0x49861c : 0x497b00, (below(0x60) << 15));
        wr32(a ? 0x498618 : 0x497b04, (below(0x60) << 15));
    }
    wr16(0x498904, chance(80) ? chance(50) ? 0x7000 : big_health() : 0);                    /* the level 4 boss's segments */
    wr16(0x498906, (uint16_t)(chance(50) ? 0x400 : 0x2000));
    for (uint32_t i = 0; i < 9; i++) {
        const uint32_t r = 0x4989e4 + 0x40 * i;
        wr16(r + 0x10, (uint16_t)chance(30));
        wr32(r + 4, below(0x60)); wr32(r + 8, below(0x60));
        wr32(r + 0x1e, below(0x20)); wr32(r + 0x22, below(0x20));
        wr16(r + 0x26, (uint16_t)(1 + below(4)));
        wr16(r + 0x3e, (uint16_t)(1 + below(4)));
    }
    wr16(0x49e250, chance(80) ? big_health() : 0);                    /* the level 5 boss */
    wr16(0x49e252, (uint16_t)(chance(50) ? 0x400 : 0x2000));
    wr16(0x49e26a, (uint16_t)chance(20));
    wr32(0x49e270, below(0x80)); wr32(0x49e274, below(0x80));
    wr32(0x49e278, below(2));
    wr32(0x49e28c, below(2));                                   /* its engine's sound */
    wr16(0x497b38, (uint16_t)(1 + below(0x70)));                /* (a hit resets them at 0) */
    wr16(0x4983dc, (uint16_t)(1 + below(0x70)));
    wr16(0x49880a, (uint16_t)chance(20));
    wr16(0x497c98, (uint16_t)chance(30));
}
static void in_shots_boss(void) { targets_world(); at_boss(); }
static void at_final(void)
{
    static const uint32_t forms[] = {0x4a95b4, 0x4a9774, 0x4a9990};
    for (unsigned i = 0; i < 3; i++) {
        wr32(forms[i], chance(60) ? big_health() : 0);
        wr32(forms[i] + 4, 0x400);
    }
    wr32(0x4a95c4, 0xe + below(3));
    static const struct { uint32_t x; int dx, dy; } at[] = {{0x4a95c0, 0x9d, 0xc9}, {0x4a9780, 0x31, 0x6a}, {0x4a999c, 0x52, 0x96}};
    for (unsigned i = 0; i < 3; i++) {
        wr16(at[i].x, (uint16_t)((int)below(0x80) - at[i].dx));
        wr16(at[i].x + 2, (uint16_t)(30 * ((int)below(0x80) + at[i].dy) + (int)below(30)));
    }
    uint16_t live = 0;
    for (uint32_t i = 1; i <= 4; i++) {
        const uint32_t r = 0x52d114 + 0x34 * i;
        for (uint32_t o = 0; o < 0x34; o += 2) wr16(r + o, (uint16_t)below(0x40));
        const bool on = chance(50);
        live += on;
        wr32(r + 4, on);
        wr32(r, on && chance(80) ? big_health() : 0);
        wr16(r + 0xa, (uint16_t)(30 * below(0x90) + below(30)));
    }
    wr16(0x4a964c, live);
    wr16(0x4b1f94, (uint16_t)chance(10));
}
static void in_shots_final(void) { targets_world(); at_final(); }

/* Everything there is to hit at once, for the blasts that burst and for
 * KillAll: each kind there or not. */
static void everything(void)
{
    static void (*const kinds[])(void) = {
        at_enemy1, at_enemy2, at_enemy3, at_enemy4, at_enemy5, at_enemy6, at_enemy7, at_enemy8, at_enemy9, at_class10,
        at_object2, at_object3, at_object4, at_armoured, at_pickup, at_object1, at_big, at_boss, at_final,
    };
    targets_world();
    const unsigned pct = chance(30) ? 60 : 15;
    for (unsigned i = 0; i < sizeof kinds / sizeof kinds[0]; i++) if (chance(pct)) kinds[i]();
}
static void in_blasts(void)
{
    everything();
    uint16_t live = 0;
    for (uint32_t i = 1; i <= 4; i++) {
        const uint32_t r = 0x51f346 + 0xe * i;
        wr16(r, 0);
        if (!chance(i == 1 ? 90 : 25)) continue;
        live++;
        wr16(r, (uint16_t)(chance(60) ? 1 : chance(50) ? 0xa : 1 + below(0x20)));
        wr16(r + 2, (uint16_t)below(chance(70) ? 0x80 : 0x200));
        wr16(r + 4, (uint16_t)below(chance(70) ? 0x80 : 0x150));
        wr32(r + 0xa, 4 * below(2));
    }
    wr16(0x4b0dc8, live);
}
static void in_kill_all(void) { everything(); }

/* The level script's moving objects (Movers_Step) in the contacts' world:
 * one to three, outlined (a few points around it, sometimes a single edge)
 * or boxed, near the players and the enemies, some at their target (they
 * go), their animation stepping either way past its ends; sometimes with the
 * players' shots for the boxed ones' scan. */
static void in_movers(void)
{
    in_contacts();
    const uint32_t arena = rd32(G_ARENA_BASE);
    wr32(G_PLAYER_MASK, 1 + below(3));
    for (unsigned p = 0; p < 2; p++) wr16(player_field(p, P1_INVULNERABLE), chance(80) ? 0 : 1);
    const uint32_t frames = SCRATCH + 0x1700, outlines = SCRATCH + 0x1800, points = SCRATCH + 0x1900;
    const uint32_t sprites = enemy_sprites(frames, 4);
    for (uint32_t i = 0; i < 4; i++) wr32(outlines + 4 * i, 0);
    const uint16_t n = (uint16_t)(chance(10) ? 1 : 3 + below(4));
    wr16(points, n);
    for (uint32_t i = 0; i < n; i++) {
        const double a = 6.283185307179586 * i / n;
        const int r = 4 + (int)below(0x20);
        wr16(points + 2 + 4 * i, (uint16_t)(int16_t)(r * cos(a)));
        wr16(points + 4 + 4 * i, (uint16_t)(int16_t)(r * sin(a)));
    }
    for (uint32_t k = 0; k < 6 * 0x46; k += 2) wr16(0x51bfa2 + k, 0);
    uint16_t live = 0;
    for (uint32_t s = 1; s <= 5; s++) {
        if (!chance(s == 1 ? 90 : 25)) continue;
        const uint32_t m = 0x51bfa2 + 0x46 * s;
        live++;
        wr32(m, chance(10) ? 0x10000 : 1 + below(0x40));          /* (its low word 0: the scan skips it) */
        const uint32_t sx = below(0x110), sy = below(0xb0);
        wr32(m + 4, ((2 * sx + rd16(G_SCROLL_X)) << 15) + (chance(50) ? below(0x8000) : 0));
        wr32(m + 8, (sy << 16) + (chance(50) ? below(0x10000) : 0));
        wr32(m + 0xc, chance(30) ? 0 : (uint32_t)((int32_t)below(0x40000) - 0x20000));
        wr32(m + 0x10, chance(30) ? 0 : (uint32_t)((int32_t)below(0x40000) - 0x20000));
        const bool there = chance(20);
        wr32(m + 0x3c, there ? rd32(m + 4) : rnd());
        wr32(m + 0x40, there ? rd32(m + 8) : rnd());
        wr32(m + 0x14, 4 * below(4));
        wr32(m + 0x18, 12);
        wr32(m + 0x30, chance(50) ? 4 : (uint32_t)-4);
        wr32(m + 0x2c, 1 + below(3));
        wr32(m + 0x1c, sprites);
        wr32(m + 0x20, frames);
        wr32(m + 0x34, 1);
        wr32(m + 0x38, 1);
        if (chance(50)) {                                              /* boxed */
            wr16(m + 0x44, (uint16_t)(1 + below(2)));
            wr16(m + 0x24, (uint16_t)(below(0x20) - 0x10));
            wr16(m + 0x26, (uint16_t)(below(0x20) - 0x10));
            wr16(m + 0x28, (uint16_t)below(0x40));
            wr16(m + 0x2a, (uint16_t)below(0x40));
        } else {
            wr16(m + 0x44, 0);
            wr32(m + 0x24, outlines);
            wr32(m + 0x28, points - arena);
        }
    }
    wr16(0x4aa27c, live);
    const uint16_t scroll = rd16(G_SCROLL_X);
    if (chance(50)) shots_world();                                  /* for the boxed ones' scan */
    wr16(G_SCROLL_X, scroll);
}
static void in_angle(void) { WR_REG(R_ESI, 4, edge32()); }
/* The sounds: a list of 1-3 ids, any flags, pan and volume at the clamps
 * edges (Sound_PlayFromList); the helpers take EAX / ECX and the hold-off. */
static uint32_t sound_edge(uint32_t top)
{
    static const int32_t k[] = {-1, 0, 1};
    return chance(50) ? edge32() : (uint32_t)((int32_t)top + k[below(3)]);
}
static void in_sound_list(void)
{
    const uint32_t n = 1 + below(3);
    wr32(0x5188ec, n);
    for (uint32_t i = 0; i < n; i++) wr32(0x5188f0 + 4 * i, below(0x40));
    wr32(0x556af0, below(8));
    wr32(0x556af4, sound_edge(0x280));
    wr32(0x556af8, sound_edge(0x3e8));
    wr16(0x46ffa6, (uint16_t)rnd());
}
static void in_sound_helper(void)
{
    in_sound_list();                                /* (what the helper stores made to differ) */
    wr16(0x46ffa6, (uint16_t)rnd());
    wr32(0x5199e0, chance(50) ? 0 : 1 + below(6));
    WR_REG(R_EAX, 4, sound_edge(0x280));
    WR_REG(R_ECX, 4, sound_edge(0x3e8));
}
static void in_sound_edx(void)
{
    in_sound_helper();
    WR_REG(R_EDX, 4, below(0x50));
}
/* 0x44781d: some of the ten sequences in use (the count says how many). */
static void in_sound_sequence(void)
{
    const uint32_t n = below(11);
    uint32_t used = 0;
    for (uint32_t i = 0; i < 10; i++) wr32(0x52d028 + 0x10 * i, 0);
    while (used < n) {
        const uint32_t i = below(10);
        if (!rd32(0x52d028 + 0x10 * i)) { wr32(0x52d028 + 0x10 * i, 1); used++; }
    }
    wr32(0x51891c, n);
}
/* Registers only (rand_regs): the joystick polls, the bare RETs. */
static void in_regs(void) {}
/* 0x41aec5 / 0x41aee4: a satellite record, the ships' positions. */
static void in_satellite_place(void)
{
    WR_REG(R_EDI, 4, 0x51f0ca + 0x1a * below(0x18));
    for (uint32_t a = 0x470164; a < 0x470168; a += 2) wr16(a, (uint16_t)rnd());
    for (uint32_t a = 0x4702bc; a < 0x4702c0; a += 2) wr16(a, (uint16_t)rnd());
}
static void in_sound_stop(void) { wr32(0x556aec, below(0x40)); }
/* Keys_Read: key states of every kind held down through the shell's
 * keyboard read (bit 7, or any bits), histories of any byte (bit 7 carries
 * into the next key). */
static void in_keys(void)
{
    static uint8_t keys[256];
    const unsigned pct = chance(20) ? 90 : 20;
    for (int i = 0; i < 256; i++) keys[i] = chance(pct) ? (uint8_t)(chance(70) ? 0x80 : rnd()) : 0;
    input_fuzz_keys = keys;
    for (uint32_t i = 0; i < 0x100; i++) wr8(0x55cab0 + i, (uint8_t)(chance(20) ? rnd() : below(4)));
}
/* The frame's sound step: the hold-offs; up to ten sounds in sequence on
 * the game's lists and table (pan and volume at their edges), some on a
 * table in scratch memory with helpers of every kind (with hold-offs, and
 * one still generated, called by its address), at their delays, pauses and
 * ends, in odd and even frames; the music's volume at, near or a step from
 * its target, either way. */
static void in_sound_step(void)
{
    static const uint32_t lists[] = {0x5189c8, 0x518944, 0x518a10, 0x518a78, 0x518960};
    static const uint32_t helpers[] = {0x447608, 0x4475c1, 0x447588, 0x447439, 0x4472f0, 0x447a0b, 0x4474dd, 0x447895};
    wr16(0x46ffa6, (uint16_t)rnd());
    for (uint32_t at = 0x5199e0; at <= 0x5199fc; at += 4) wr32(at, chance(60) ? 0 : 1 + below(3));
    for (uint32_t i = 0; i < 3; i++) {
        wr32(0x518920 + 0xc * i, sound_edge(0x3e8));
        wr32(0x518924 + 0xc * i, sound_edge(0x280));
    }
    const uint32_t table = SCRATCH + 0x60000, steps = SCRATCH + 0x60100;
    for (uint32_t i = 0; i < 8; i++) {
        wr32(table + 0xc * i, sound_edge(0x3e8));
        wr32(table + 0xc * i + 4, sound_edge(0x280));
        wr32(table + 0xc * i + 8, helpers[i]);
    }
    for (uint32_t i = 0; i < 0x40; i++) wr32(steps + 4 * i, chance(10) ? 0xffffffffu : chance(40) ? 0 : 1 + below(8));
    const unsigned pct = chance(20) ? 100 : chance(60) ? 40 : 0;
    uint32_t live = 0;
    for (uint32_t i = 1; i <= 10; i++) {
        const uint32_t e = 0x52d018 + 0x10 * i;
        if (!chance(pct)) { wr32(e, 0); wr32(e + 4, rnd()); continue; }
        live++;
        if (chance(70)) {
            const uint32_t list = lists[below(5)];
            unsigned len = 0;
            while ((int32_t)rd32(list + 4 * len) >= 0 && len < 0x40) len++;
            wr32(e, 1 + below(len + 1));
            wr32(e + 4, 0x518920);
            wr32(e + 8, list);
        } else {
            wr32(e, 1 + below(0x40));
            wr32(e + 4, table);
            wr32(e + 8, steps);
        }
        wr32(e + 0xc, chance(60) ? 0 : below(3));
    }
    wr32(0x51891c, live);
    wr32(0x46ffa0, rnd());
    const uint32_t now = rnd() & 0xfffff;
    static const int32_t gaps[] = {0, 1, -1, 0x100, -0x100};
    const int32_t step = chance(50) ? (int32_t)below(0x200) - 0x100 : gaps[below(5)];
    int32_t d;
    switch (below(4)) {
    case 0: d = 0; break;
    case 1: d = step; break;
    case 2: d = -step; break;
    default: d = (int32_t)below(0x2000) - 0x1000;
    }
    wr32(0x518910, now);
    wr32(0x518914, now + (uint32_t)d);
    wr32(0x518918, (uint32_t)step);
    wr32(0x46ec0c, rnd() & 0xfffff);
}
/* Core_StepTimerPairs: eight (counter, flag) pairs, counters often small and
 * below 0x800 (DIV BL by 8: a larger counter's quotient overflows AL, which
 * traps in the original). */
static void in_timer_pairs(void)
{
    for (int i = 0; i < 8; i++) {
        wr16(SCRATCH + 4 * i, chance(30) ? 0 : (uint16_t)(chance(50) ? below(20) : below(0x800)));
        wr16(SCRATCH + 4 * i + 2, (uint16_t)rnd());
    }
    WR_REG(R_ESI, 4, SCRATCH);
    WR_REG(R_EAX, 4, edge32());
}
/* Core_LookupSigned: an offset no larger than the divisor / 2^16, so the
 * quotient indexes the angle table (as for every target in range). */
static void in_lookup_signed(void)
{
    const uint32_t mag = 0x10000u + below(0x7fff0000u);
    const int32_t d = chance(50) ? (int32_t)mag : -(int32_t)mag;
    const int32_t lim = (int32_t)(mag >> 16);
    wr32(0x46ffc8, edge32());
    wr32(0x46ffcc, (uint32_t)((int32_t)below(2u * (uint32_t)lim + 1) - lim));
    WR_REG(R_EBX, 4, (uint32_t)d);
}
/* Core_PlayerDistance: the players, the scroll and the point on screen, as in
 * the game (far outside, the square root's divisions overflow, which traps the
 * original); the point sometimes at or past the visible area's edges. */
static void in_player_distance(void)
{
    static const uint16_t ys[] = {0xffeb, 0xffec, 0x15e, 0x15f}, xs[] = {0x320, 0x321, 0xffff};
    wr32(G_PLAYER_MASK, below(4));
    for (unsigned p = 0; p < 2; p++) {
        wr16(P1_X + PLAYER_STRIDE * p, (uint16_t)below(0x260));
        wr16(P1_Y + PLAYER_STRIDE * p, (uint16_t)below(0x140));
    }
    wr16(G_SCROLL_X, (uint16_t)below(0x20));
    WR_REG(R_EAX, 4, (rnd() & 0xffff0000u) | (chance(20) ? ys[below(4)] : (uint16_t)(below(0x172) - 0x14)));
    WR_REG(R_EBX, 4, (rnd() & 0xffff0000u) | (chance(20) ? xs[below(3)] : (uint16_t)below(0x321)));
}
/* The bullet spawner: the aim as in in_lookup_signed, a bullet type of the
 * table at 0x4b1050, the effect, offset and spread pairs; room for every
 * bullet (12-byte records after 0x51f498) and for the effect. */
static void in_spawn_bullets(void)
{
    const uint32_t mag = 0x10000u + below(0x7fff0000u);
    const int32_t lim = (int32_t)(mag >> 16);
    wr32(0x46ffc8, edge32());
    wr32(0x46ffcc, (uint32_t)((int32_t)below(2u * (uint32_t)lim + 1) - lim));
    WR_REG(R_EBX, 4, chance(50) ? mag : (uint32_t)-(int32_t)mag);
    WR_REG(R_EDI, 4, 4 * below(12));
    const uint16_t pairs = (uint16_t)(chance(50) ? 0 : 1 + below(4));
    wr16(0x46ff42, pairs);
    wr16(0x46ff40, (uint16_t)(chance(20) ? edge16() : 32 * below(0x2d0)));
    wr16(0x46ff44, (uint16_t)(chance(20) ? edge16() : below(0x2d0)));
    wr32(0x46ff84, chance(50) ? 0 : 1 + below(0xffff));
    wr32(0x46ff64, rnd());
    wr32(0x46ffc4, chance(20) ? edge32() : below(16));
    wr32(0x4b104c, chance(20) ? edge32() : below(0x400));
    for (uint32_t i = 1; i <= 2u * pairs + 4; i++) wr16(0x51f498 + 12 * i, chance(30) ? 2 : 0);
    wr16(0x51f498 + 12 * (2u * pairs + 5), 0);
    free_slot(0x4b04c8, 0, 100, 0x521a9c, 0x20, 4);
}
static void in_copy_rows(void)
{
    const uint16_t rows = (uint16_t)(1 + below(8));
    rand_bytes(SCRATCH, 0x40u * rows);
    WR_REG(R_ESI, 4, SCRATCH);
    WR_REG(R_EDI, 4, SCRATCH2);
    WR_REG(R_ECX, 4, (edge32() & 0xffff0000u) | rows);
}
/* Core_StartObject28: some free entry after 0x520220; EDI an offset into the
 * sine/cosine pairs. */
static void in_start_object28(void)
{
    slots(0x52023c, 0x1c, 1 + below(20), 2, 60, true, NULL);
    wr16(0x4b1b28, edge16());
    WR_REG(R_EDI, 4, 4 * below(0x2d0));
    WR_REG(R_EAX, 4, edge32());
    WR_REG(R_EBX, 4, edge32());
    WR_REG(R_ECX, 4, edge32());
    WR_REG(R_EDX, 4, edge32());
}

/* The 3D helpers. Angles are byte offsets into the sine/cosine pairs, below
 * 0xb40 and multiples of 4 (as Core_StepAngles keeps them). */
static void angles_at(uint32_t at)
{
    for (int i = 0; i < 3; i++) wr32(at + 4 * i, 4 * below(0x2d0));
}
static void in_rotate(void)
{
    const uint16_t n = (uint16_t)(1 + below(40));
    wr16(0x46ffa4, n);
    for (uint32_t i = 0; i < 3u * n; i++) wr32(SCRATCH + 4 * i, chance(20) ? edge32() : (uint32_t)(int32_t)(int16_t)rnd());
    angles_at(SCRATCH + 0x1000);
    WR_REG(R_ESI, 4, SCRATCH);
    WR_REG(R_EDI, 4, chance(20) ? SCRATCH : SCRATCH2);       /* in place, too */
    WR_REG(R_EBP, 4, SCRATCH + 0x1000);
}
static void in_add_vectors(void)
{
    const uint32_t n = 1 + below(40);
    rand_bytes(SCRATCH, 12 * n);
    WR_REG(R_ESI, 4, SCRATCH);
    WR_REG(R_ECX, 4, n);
    WR_REG(R_EAX, 4, edge32());
    WR_REG(R_EBX, 4, edge32());
    WR_REG(R_EDX, 4, edge32());
}
/* Lengths of at least 2^19 per component, so the divisor (the squared length
 * >> 6) is never 0, as in every real model. */
static void in_normalise(void)
{
    const uint32_t n = 1 + below(20);
    for (uint32_t i = 0; i < 3 * n; i++) {
        const uint32_t v = 0x80000u + below(0x4000000u);
        wr32(SCRATCH + 4 * i, chance(50) ? v : (uint32_t)-(int32_t)v);
    }
    WR_REG(R_ESI, 4, SCRATCH);
    WR_REG(R_EBX, 4, n);
    WR_REG(R_EDI, 4, SCRATCH2);
    WR_REG(R_EBP, 4, SCRATCH2 + 0x1000);
}
static void in_step_angles(void)
{
    for (int i = 0; i < 3; i++) {
        wr16(SCRATCH + 4 * i, (uint16_t)(4 * below(0x2d0)));
        wr16(SCRATCH + 4 * i + 2, (uint16_t)(chance(20) ? edge16() : 4 * below(0x2d0) - 0xb40 / 2));
    }
    WR_REG(R_ESI, 4, SCRATCH);
}
/* Keys with repeats (few distinct values half the time), a sub-range. */
static void in_sort(void)
{
    const uint32_t n = 2 + below(60), distinct = chance(50) ? 1 + below(4) : 0;
    for (uint32_t i = 0; i < n; i++) {
        wr32(SCRATCH + 4 * i, distinct ? below(distinct) : (chance(20) ? edge32() : rnd()));
        wr32(SCRATCH2 + 4 * i, i);
    }
    const uint32_t lo = below(n - 1), hi = lo + 1 + below(n - 1 - lo);
    WR_REG(R_EBP, 4, SCRATCH);
    WR_REG(R_EAX, 4, SCRATCH2);
    WR_REG(R_EBX, 4, 4 * lo);
    WR_REG(R_ECX, 4, 4 * hi);
}

/* ---- the run ---------------------------------------------------------------- */
/* ---- the level script (script.c, waves.c) ------------------------------------ */

/* What the last user left in a table's free records (their first word is 0). */
static void dirty_free(uint32_t first, uint32_t stride, uint32_t n)
{
    for (uint32_t e = first; e < first + stride * n; e += stride)
        if (!rd16(e)) rand_bytes(e + 4, stride - 4);
}
/* Two lines with letters of every kind, blanks and some without a picture. */
static uint32_t text_lines(void)
{
    const uint32_t text = SCRATCH2 + 0x30000;
    uint32_t at = text;
    for (unsigned line = 0; line < 2; line++) {
        wr16(at, (uint16_t)below(320)); wr16(at + 2, (uint16_t)below(200));
        at += 4;
        for (uint32_t n = below(8); n; n--) wr8(at++, (uint8_t)(chance(20) ? 0x20 + 0x3b * below(2) : 0x21 + below(0x3a)));
        wr8(at++, line ? 'q' : 'f');
    }
    return text;
}
static uint32_t emit;                                /* where the script under construction goes on */
static void put16(uint32_t v) { wr16(emit, (uint16_t)v); emit += 2; }
static void put32(uint32_t v) { wr32(emit, v); emit += 4; }

/* The kinds of group that are a list of records: their tables, the size of
 * the script's data, and where it picks a template (an offset, dwords apart,
 * below `n` of them). */
static const struct {
    uint8_t kind, size, use, cap;        /* cap: how many the table holds */
    uint16_t stride;
    uint32_t count, before;
    struct { uint8_t at, n; } pick[3];
} k_spawned[] = {
    {0x02, 0x18, 0, 15, 0x38, 0x4711e8, 0x527530, {{0x16, 2}}},
    {0x08, 0x18, 0, 20, 0x42, 0x494010, 0x5289be, {{0x16, 5}}},
    {0x0e, 0x12, 0, 20, 0x4c, 0x496eb8, 0x52b224, {{0x06, 12}}},
    {0x11, 0x30, 0, 4, 0xbe, 0x49512c, 0x529542, {{0x04, 4}, {0x18, 2}, {0x1a, 2}}},
    {0x12, 0x20, 0, 6, 0x74, 0x495bb8, 0x529fa0, {{0x04, 6}, {0x1e, 2}}},
    {0x13, 0x0c, 0, 10, 0x44, 0x496334, 0x52a908, {{0x00, 10}, {0x0a, 1}}},
    {0x14, 0x16, 0, 10, 0x52, 0x496650, 0x52aba2, {{0x00, 4}, {0x12, 4}}},
    {0x16, 0x22, 0, 15, 0x4e, 0x495db4, 0x52a27e, {{0x1e, 2}}},
    {0x17, 0x16, 0, 10, 0x54, 0x4967fc, 0x52aed4, {{0x00, 4}, {0x12, 5}}},
    {0x18, 0x50, 0, 20, 0x98, 0x479608, 0x527d88, {{0x22, 13}}},
    {0x19, 0x3a, 0, 10, 0xb6, 0x495588, 0x529842, {{0x08, 2}, {0x34, 2}}},
    {0x1a, 0x26, 0, 6, 0x52, 0x496090, 0x52a70e, {{0x22, 1}}},
    {0x1b, 0x04, 0, 100, 0x46, 0x4aa27c, 0x51bfa2, {{0x00, 10}}},
    {0x1f, 0x1a, 0, 4, 0x20, 0x4a9528, 0x52d0a8, {{0}}},
    {0x23, 0x0e, 4, 4, 0x34, 0x4a964c, 0x52d114, {{0}}},
    /* those with a layout of their own (below); their tables */
    {0x04, 0, 0, 16, 0x08, 0x471006, 0x51f3b8, {{0}}},
    {0x05, 0, 0, 9, 0x9a, 0x47125a, 0x527816, {{0}}},
    {0x0c, 0, 0, 10, 0x14, 0x4711b6, 0x528f14, {{0}}},
    {0x0d, 0, 0, 25, 0x3e, 0x494560, 0x528fb2, {{0}}},
    {0x10, 0, 0, 2, 0x5a4, 0x497908, 0x52b2bc, {{0}}},
};

/* A few records of every table, in use or not, at least one at the start of
 * the table free; the tables that can be full are so now and then. */
static void spawn_tables(void)
{
    for (unsigned i = 0; i < sizeof k_spawned / sizeof k_spawned[0]; i++) {
        uint16_t live = 0;
        const unsigned cap = k_spawned[i].cap, most = cap < 5 ? cap - (cap > 2 ? 2 : 1) : cap > 9 ? 4 : cap - 5;
        for (uint32_t r = 1; r <= cap; r++) {
            const uint32_t e = k_spawned[i].before + r * k_spawned[i].stride;
            rand_bytes(e, k_spawned[i].stride);
            const bool use = r <= most && chance(40);
            wr32(e, use);
            if (k_spawned[i].use) wr32(e + k_spawned[i].use, use);
            live += use;
        }
        if (k_spawned[i].kind == 0x1b && chance(20)) live = (uint16_t)(98 + below(3));
        if (k_spawned[i].kind == 0x1f && chance(20)) live = 4;
        wr16(k_spawned[i].count, live);
    }
}

static void put_group(uint32_t *had)                  /* (each kind once: the tables are small) */
{
    static const uint8_t k_bosses[] = {0x15, 0x1c, 0x1d, 0x1e, 0x20, 0x21, 0x22};
    const uint32_t arena = rd32(G_ARENA_BASE);
    const unsigned i = below(sizeof k_spawned / sizeof k_spawned[0] + 3);
    if (i >= sizeof k_spawned / sizeof k_spawned[0]) {
        const uint8_t kind = k_bosses[below(sizeof k_bosses)];
        put16(kind);
        /* What the last one left, all over what the set-ups write (the target
         * runs last: there are constants in between). */
        static const struct { uint32_t from, to; } k_left[] = {
            {0x497ae0, 0x498154}, {0x4983a0, 0x4988ec}, {0x498904, 0x498918}, {0x4989f4, 0x498c16},
            {0x49e1d0, 0x49e1f2}, {0x49e250, 0x49e2ec}, {0x4a95b4, 0x4a9642}, {0x4a9774, 0x4a97a4}, {0x4a9990, 0x4a9a68},
        };
        for (unsigned b = 0; b < sizeof k_left / sizeof k_left[0]; b++) rand_bytes(k_left[b].from, k_left[b].to - k_left[b].from);
        if (kind == 0x15 || kind == 0x1c) {
            rand_words(emit, 13);
            emit += 26;
        }
        return;
    }
    if (*had >> i & 1) {
        put16(0x22);
        return;
    }
    *had |= 1u << i;
    put16(k_spawned[i].kind);
    const uint16_t n = (uint16_t)(1 + below(2));
    if (k_spawned[i].size) {
        put16(n);
        for (unsigned k = 0; k < n; k++) {
            const uint32_t s = emit;
            for (uint32_t o = 0; o < k_spawned[i].size; o += 2) wr16(s + o, (uint16_t)(chance(50) ? edge16() : 1 + below(0x200)));
            for (unsigned t = 0; t < 3; t++)
                if (k_spawned[i].pick[t].n) wr16(s + k_spawned[i].pick[t].at, (uint16_t)(4 * below(k_spawned[i].pick[t].n)));
            switch (k_spawned[i].kind) {
            case 0x08: if (chance(60)) wr32(s + 4, 0); break;             /* thrown at the player */
            case 0x12: if (chance(40)) wr16(s + 0x1c, 0x8000); break;     /* over a player */
            case 0x19: wr16(s + 0xa, 0); if (chance(40)) wr32(s + 0xc, 0x80000000u); break;
            case 0x1a: wr32(s + 6, SCRATCH2 - arena + 8 * below(0x100)); break;
            default: break;
            }
            emit += k_spawned[i].size;
        }
        return;
    }
    switch (k_spawned[i].kind) {
    case 0x04:
        put16(n);
        for (unsigned k = 0; k < n; k++) {
            const uint16_t choices = (uint16_t)(1 + below(5));
            put16(rnd()); put16(rnd()); put16(choices);
            for (unsigned c = 0; c < choices; c++) put16(chance(60) ? 0xfc00 | below(0x200) : below(0x3000));
        }
        break;
    case 0x05: {
        const uint32_t s = emit;
        rand_words(s, 0x14);
        wr16(s + 2, (uint16_t)(1 + below(5)));
        wr32(s + 6, 0x47155c + 0x60 * below(8));
        wr16(s + 0x16, (uint16_t)(4 * below(4)));
        wr32(s + 0x18, 0x2000 + below(0x10000));
        wr32(s + 0x1c, 0x2000 + below(0x10000));
        emit += 0x28;
        break;
    }
    case 0x0c: {
        const uint32_t s = emit;
        rand_words(s, 0x10);
        wr16(s + 4, (uint16_t)(0xc + 2 * below(8)));
        emit += rd16(s + 4);
        break;
    }
    case 0x0d:
        put16(chance(50) ? 0 : rnd()); put16(rnd()); put16(n); put16(rnd());
        for (unsigned k = 0; k < n; k++) {
            rand_words(emit, 0xe);
            wr16(emit, (uint16_t)(1 + below(2)));
            wr16(emit + 0x18, (uint16_t)(4 * below(8)));
            emit += 0x1c;
        }
        break;
    default:                                         /* 0x10 */
        rand_words(emit, 0x1c);
        emit += 0x38;
        break;
    }
}

/* What a layer newly turned on needs (and F7). */
static void put_layer(void)
{
    const uint32_t arena = rd32(G_ARENA_BASE);       /* (a later F5 may scroll it) */
    put32(chance(30) ? 0 : SCRATCH2 - arena); put32(chance(30) ? 0 : SCRATCH2 + 0x10000 - arena + below(0x100));
    put32(chance(30) ? 0xffffffffu : 400 * below(8)); put32(SCRATCH2 + 0x20000 - arena + below(0x100));
    put32(chance(70) ? 0 : 0x41f0e1);
    put16(edge16() | 1);                             /* (F5 divides by the main speed) */
}

static void put_command(void)
{
    static const uint32_t k_sounds[] = {0x4479e1, 0x447d17, 0x447b5e, 0x447b34, 0x447104, 0x447bb6};
    const uint32_t arena = rd32(G_ARENA_BASE);
    switch (below(19)) {
    case 0: put16(0xfa00); break;
    case 1: put16(0xef00); break;
    case 2: case 3:                                  /* over one harmless command, or not */
        put16(0xf800 | (1 + below(4)));
        put32(emit + 8);
        put16(0xff00 | below(3)); put16(edge16() | 1);
        break;
    case 4: case 5: {                                /* a strip or two unseen */
        const unsigned layer = below(3);
        put16(0xf500 | layer);
        put16(1 + below(3)); put16(0x300 + below(0x300));
        put32(chance(30) ? 0 : SCRATCH2 - arena);
        put32(chance(30) ? 0 : SCRATCH2 + 0x10000 - arena);
        put32(chance(30) ? (chance(50) ? 0 : 0xffffffffu) : 400 * below(8));
        put32(SCRATCH2 + 0x20000 - arena);
        break;
    }
    case 6: put16(0xff00 | below(3)); put16(edge16() | 1); break;
    case 7: case 8: put16(0xfe00 | below(3)); put16(edge16()); put16(edge16()); put16(edge16()); break;
    case 9: put16(0xfd00 | below(0x100)); put16(edge16()); break;
    case 10:                                         /* the first level's first text */
        put16(0xfc00);
        for (uint32_t i = 0; i < 0x48; i += 2) put16(rd16(0x4c1eb2 + i));
        if (chance(50)) wr16(emit - 0x48 + 0x22, 0);
        if (chance(50)) wr16(emit - 0x48 + 0x20, 0);
        if (chance(50)) wr32(emit - 0x48 + 0x44, 4 * below(4));                          /* its flash, */
        wr32(emit - 0x48 + 4, SCRATCH2 + 0x30100);
        for (uint32_t i = 0; i < 64; i++) wr16(SCRATCH2 + 0x30100 + 2 * i, (uint16_t)below(40));
        if (chance(60)) {                                                                /* letters that stay */
            wr16(emit - 0x48 + 0x20, (uint16_t)(0x100 + below(0x100)));
            wr32(emit - 0x48 + 0x24, chance(50) ? 0 : rnd());
            wr32(emit - 0x48 + 0x28, chance(50) ? 0x4b20fc : 0x4b225c);
            wr16(emit - 0x48 + 0x3c, (uint16_t)(1 + below(0x20)));
            wr16(emit - 0x48 + 0x3e, (uint16_t)(1 + below(0x20)));
        }
        dirty_free(0x51b048, 0x14, 200);
        dirty_free(0x519d88, 0x30, 100);
        dirty_free(0x521a9c, 0x20, 100);
        if (chance(50)) wr32(emit - 0x48, text_lines());                                 /* other lines */
        if (chance(30)) wr16(0x4b37a8, (uint16_t)(0x64 - below(3)));                     /* and no room */
        if (chance(30)) wr16(0x4b3b7c, (uint16_t)(0xc8 - below(3)));
        break;
    case 11:
        put16(0xfb00);
        put32(chance(50) ? 0 : 0x4bf48e); put32(chance(50) ? 0 : rnd());
        put32(rnd()); put32(rnd()); put32(rnd()); put32(chance(50) ? 0 : rnd());
        break;
    case 12: put16(0xf900); put16(1 + below(100)); put32(SCRATCH); break;
    case 13: case 14: put16(0xf700 | below(3)); put_layer(); break;
    case 15: put16(0xf600); put32(rnd()); put16(0xf601); put32(rnd()); put32(rnd()); break;
    case 16: put16(0xf400); put16(edge16()); put16(edge16()); break;
    case 17:
        put16(0xf100);
        put32(sound_edge(0x280)); put32(sound_edge(0x3e8)); put32(below(0x40)); put32(0);
        put32(k_sounds[below(sizeof k_sounds / sizeof k_sounds[0])]);
        break;
    default:
        if (chance(30)) { put16(chance(50) ? 0xf200 : 0xf300); if (rd16(emit - 2) == 0xf300) put16(2 + below(15)); }
        else { put16(0xf000); put32(below(101)); put32(1 + below(200)); }
        break;
    }
}

/* Script_Run: some commands, then a stop with up to three groups. */
static void in_script(void)
{
    targets_world();
    spawn_tables();
    const uint32_t arena = rd32(G_ARENA_BASE);
    wr32(G_PLAYER_MASK, below(4));
    wr32(0x556abc, below(3));
    wr16(0x4b3ba0, (uint16_t)below(0x20));
    wr16(0x4b3ba2, 0);
    wr16(0x4b1f68, (uint16_t)chance(3));
    wr16(0x470048, (uint16_t)chance(50));
    wr16(0x47004a, 0);
    wr16(0x4be94c, (uint16_t)chance(30));
    wr32(0x4be944, SCRATCH + 0x400);
    rand_bytes(SCRATCH, 0x800);
    wr16(0x4a9ad0, (uint16_t)(1 + below(4)));                    /* decorations */
    wr32(0x4a9ad8, SCRATCH + 0x1000 - arena);
    rand_bytes(SCRATCH + 0x1000, 0x50);
    wr16(0x470ff4, (uint16_t)(chance(80) ? 2 + below(8) : edge16()));
    for (unsigned p = 0; p < 2; p++) {                           /* ship parts */
        uint32_t have = rnd(), have2 = rnd();
        if (chance(50)) { have &= rnd(); have2 &= rnd(); }
        wr32(0x47008c + p * PLAYER_STRIDE, chance(20) ? 0 : have);
        wr32(0x470090 + p * PLAYER_STRIDE, chance(20) ? 0 : have2);
    }
    for (uint32_t l = 0; l < 3; l++) {                           /* layers fit to scroll */
        static const struct { uint32_t pos, map, tiles, list, speed, count, strip, strips; } k[3] = {
            {0x4b1f84, 0x4b1f80, 0x4b1f74, 0x4b1f78, 0x4b1f94, 0x4b1f88, 0x1f40, 11},
            {0x4b1fb4, 0x4b1fb0, 0x4b1fa4, 0x4b1fa8, 0x4b1fc2, 0x4b1fb8, 0x1900, 11},
            {0x4b1fd0, 0x4b1fcc, 0x4b1fc8, 0, 0x4b1fde, 0x4b1fd4, 0x1900, 11},
        };
        wr32(k[l].pos, k[l].strip * below(k[l].strips));
        wr32(k[l].map, SCRATCH2);
        wr32(k[l].tiles, SCRATCH2 + 0x10000 - arena);
        if (k[l].list) { wr32(k[l].list, SCRATCH2 + 0x20000 - arena); wr32(k[l].list + 4, 400 * below(8)); }
        wr16(k[l].speed, (uint16_t)(1 + below(0x40)));
        wr16(k[l].count, (uint16_t)below(0x4b0));
    }
    for (uint32_t i = 0; i < 0x200; i += 2) wr16(SCRATCH2 + i, (uint16_t)below(8));
    for (uint32_t r = 0; r < 12; r++) { wr16(SCRATCH2 + 40 * r, 0); wr16(SCRATCH2 + 32 * r, 0); }

    for (uint32_t i = 0; i < 8; i++) {                           /* the big enemies' paths: every other */
        const uint32_t path = SCRATCH + 0x1800 + 0x10 * i;       /* one starts where no player is near */
        wr32(0x497938 + 4 * i, path - arena);
        const int32_t x = (int32_t)below(0x280), y = (int32_t)below(0x190);
        wr32(path, (uint32_t)(i & 1 ? (int32_t)below(0x400) - 0xc0 : x) << 15);
        wr32(path + 4, (uint32_t)(i & 1 ? (int32_t)below(0x300) - 0xc0 : y) << 15);
        wr16(path + 8, edge16());
        wr16(path + 10, (uint16_t)below(0x200));
        wr16(path + 12, (uint16_t)below(0x200));
    }

    const uint32_t start = SCRATCH + 0x8000;
    emit = start;
    for (unsigned n = below(4); n; n--) put_command();
    const uint16_t on = (uint16_t)(chance(50) ? rd16(0x4b3ba0) : below(0x20)), fresh = (uint16_t)(on & ~rd16(0x4b3ba0));
    put16(on);
    for (uint16_t bit = 0x10; bit; bit = bit == 0x10 ? 2 : bit == 2 ? 4 : 0) if (fresh & bit) put_layer();
    if (fresh & 8) { put16(edge16()); put16(edge16()); }
    const unsigned groups = below(4);
    const bool stray = chance(3);                               /* a kind there is none of ends it */
    put16(groups + stray);
    uint32_t had = 0;
    for (unsigned i = 0; i < groups; i++) put_group(&had);
    if (stray) put16(0x77);
    put16(edge16());
    wr32(0x4b1f64, start);
    if (chance(15)) {                                            /* the level is being rushed: groups left out */
        wr16(0x4b3ba2, 1);
        wr32(0x46ffc0, SCRATCH + 0x2000 - arena);
        for (uint32_t i = 0; i < 16; i++) wr16(SCRATCH + 0x2000 + 2 * i, 4);
    }
}

/* Class 10 (enemies.c): one ship on its course, its gun either kind, near
 * the end of the course now and then. */
static void in_class10(void)
{
    in_spawn_bullets();
    enemy_world();
    const uint32_t e = 0x52a760, course = SCRATCH + 0x800;
    for (uint32_t i = 0; i < 0x52; i += 2) wr16(e + i, edge16());
    wr16(e, 1);
    wr16(0x496090, 1);
    wr16(e + 2, (uint16_t)below(300));
    wr16(e + 4, (uint16_t)below(200));
    for (uint32_t i = 0; i < 4; i++) {
        wr16(course + 8 * i, (uint16_t)(chance(70) ? 0 : 1));
        wr16(course + 8 * i + 2, (uint16_t)(below(300) - 50));
        wr16(course + 8 * i + 4, (uint16_t)(below(200) - 50));
        wr16(course + 8 * i + 6, (uint16_t)(4 * below(4)));
    }
    wr16(course + 32, 0xffff);
    wr32(e + 6, course + 8 * (chance(10) ? 4 : below(4)));
    wr32(e + 0x12, chance(30) ? 2 * below(20) : 0);
    wr32(e + 0x16, chance(10) ? 1 + below(3) : 0);
    wr16(e + 0x1a, (uint16_t)(chance(45) ? 0 : chance(80) ? 1 : 2));
    wr16(e + 0x1c, (uint16_t)below(8));
    wr16(e + 0x1e, (uint16_t)(1 + below(60)));
    wr16(e + 0x20, (uint16_t)below(0x200));
    wr16(e + 0x22, (uint16_t)below(4));
    wr16(e + 0x24, (uint16_t)below(4));
    wr16(e + 0x2c, (uint16_t)(2 + below(16)));
    wr16(e + 0x50, (uint16_t)below(8));
    wr32(e + 0x2e, SCRATCH);
    wr32(e + 0x32, enemy_sprites(SCRATCH, 4));
    wr16(e + 0x36, (uint16_t)(1 + below(40)));
    wr16(e + 0x38, (uint16_t)(1 + below(40)));
    wr16(e + 0x4a, (uint16_t)(4 * below(4)));
    wr16(e + 0x4c, (uint16_t)below(40));
    wr16(e + 0x4e, (uint16_t)below(40));
    uint16_t live = 0;                                           /* the hazards it starts */
    for (uint32_t i = 1; i <= 16; i++) {
        const bool use = i < 8 && chance(30);
        wr16(0x51fd6e + 0x1e * i, use);
        live += use;
    }
    wr16(0x4b16b6, live);
    for (uint32_t i = 1; i <= 20; i++) wr16(0x51f498 + 12 * i, i < 8 && chance(30) ? 2 : 0);
}
/* The bosses of levels 4, 5 and 6 (boss45.c, finalboss.c). Room for all they
 * can fire, the aim's tables, and the players somewhere near. */
static void boss_world(void)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    targets_world();
    enemy_world();
    rand_bytes(arena + 0x1f4e73, 0x101);
    sine_table();
    for (uint32_t i = 1; i <= 100; i++) wr16(0x51f498 + 12 * i, i < 20 && chance(30) ? 2 : 0);
    static const struct { uint32_t count, base, stride; } lists[] = {
        {0x4b135a, 0x51fb94, 0x18}, {0x4b16b6, 0x51fd6e, 0x1e}, {0x4b1b28, 0x520220, 0x1c},
    };
    for (unsigned l = 0; l < 3; l++) {
        uint16_t live = 0;
        for (uint32_t i = 1; i <= (l == 2 ? 70u : 14u); i++) {
            const bool use = i < 8 && chance(30);
            wr16(lists[l].base + lists[l].stride * i, use);
            live += use;
        }
        wr16(lists[l].count, live);
    }
    wr16(0x470ff4, (uint16_t)(2 + below(8)));                   /* the shots' speeds */
    wr16(0x470ff6, (uint16_t)(rd16(0x470ff4) + below(8)));
    wr32(0x4b104c, below(0x400));
    wr32(0x46ffa0, rnd());
}
/* A count-down: the word before it is what it starts again from. */
static void countdown(uint32_t at) { wr16(at - 2, (uint16_t)(1 + below(60))); wr16(at, (uint16_t)below(chance(60) ? 3 : 20)); }
/* A course of 48 records of `size` bytes in scratch memory, the last six its
 * end (a step is up to five); its offset. */
#define COURSES 4
static uint32_t course(uint32_t k, uint32_t size)
{
    const uint32_t at = SCRATCH + 0x2000 + 0x1000 * k;
    for (uint32_t i = 0; i < 48; i++) {
        const uint32_t r = at + size * i;
        wr32(r, i >= 42 || (i && chance(5)) ? 0x80000000u : below(0x2000000) - 0x1000000);
        wr32(r + 4, below(0x2000000) - 0x1000000);              /* (x, up, and away) */
        wr32(r + 8, 0x3000000 + below(0x3000000));
        for (uint32_t o = 12; o < 18; o += 2) wr16(r + o, (uint16_t)(8 * below(0x168)));
        if (size == 0x16) {                                     /* boss 4: angle 3, behind, mode */
            wr16(r + 18, (uint16_t)(8 * below(0x168)));
            wr8(r + 20, (uint8_t)chance(40));
            wr8(r + 21, (uint8_t)below(4));
        } else {                                                /* boss 5: the arms, behind, mode */
            for (uint32_t o = 18; o < 22; o++) wr8(r + o, (uint8_t)(chance(50) ? 0 : below(0x20) - 0x10));
            wr8(r + 22, (uint8_t)chance(30));
            wr8(r + 23, (uint8_t)below(4));
        }
    }
    return at - rd32(G_ARENA_BASE);
}
/* Health for a stage 0 .. 13. */
static void staged_health(uint32_t at, bool wide)
{
    const uint32_t divisor = 1 + below(0x600), health = chance(5) ? 1 : divisor * below(14) + 1 + below(divisor);
    if (wide) { wr32(at + 4, divisor); wr32(at, health); }
    else { wr16(at + 2, (uint16_t)divisor); wr16(at, (uint16_t)health); }
}
static uint32_t boss_age(void) { return chance(40) ? below(0x2000) : chance(50) ? 0x20ce + below(3) : 0x20d0 + 8 * below(4) - below(2); }
static void at_boss4(void)
{
    staged_health(0x498904, false);
    wr32(0x498908, boss_age());
    wr32(0x49890c, 1u << (16 + below(6)));
    uint32_t courses[COURSES];
    for (uint32_t i = 0; i < COURSES; i++) courses[i] = course(i, 0x16);
    for (uint32_t i = 0; i < 16; i++) wr32(0x498938 + 4 * i, courses[i % COURSES]);
    wr32(0x498910, courses[below(COURSES)]);
    wr32(0x498914, 0x16 * below(6));
    wr16(0x49891a, (uint16_t)(1 + below(8))); wr16(0x49891c, (uint16_t)below(5));
    for (uint32_t i = 0; i < 9; i++) {
        const uint32_t e = 0x4989e4 + 0x40 * i;
        wr32(0x498978 + 4 * i, 0x16 * below(4));
        wr32(e, 0x16 * below(43));
        wr32(e + 4, below(0x280)); wr32(e + 8, below(0x180)); wr32(e + 0xc, 8 * below(0x168));
        wr16(e + 0x10, (uint16_t)chance(40));
        wr16(e + 0x28, (uint16_t)(chance(70) ? 0 : 1 + below(3)));
        wr32(e + 0x2a, SCRATCH + 0x1000);
        wr32(e + 0x2e, chance(50) ? 0 : 4 * below(8));
        wr32(0x4989c0 + 4 * i, e);                              /* (the draw's order, from the step) */
    }
    for (uint32_t i = 0; i < 8; i++) wr32(SCRATCH + 0x1000 + 4 * i, 4 * below(3));
    wr16(0x49e1d0, (uint16_t)below(4));
    static const uint32_t words[] = {0x49e1d2, 0x49e1d8, 0x49e1de, 0x49e1e4, 0x49e1ec};
    for (unsigned i = 0; i < 5; i++) wr16(words[i], (uint16_t)below(0x140));
    static const uint32_t counts[] = {0x49e1d6, 0x49e1dc, 0x49e1e2, 0x49e1e8, 0x49e1f0};
    for (unsigned i = 0; i < 5; i++) countdown(counts[i]);
    wr16(0x49e1ea, (uint16_t)below(0x2d0));
}
static void at_boss5(void)
{
    staged_health(0x49e250, false);
    wr32(0x49e254, boss_age());
    wr32(0x49e258, 1u << (16 + below(6)));
    uint32_t courses[COURSES];
    for (uint32_t i = 0; i < COURSES; i++) courses[i] = course(i, 0x18);
    for (uint32_t i = 0; i < 16; i++) wr32(0x49e2ec + 4 * i, courses[i % COURSES]);
    wr32(0x49e25c, courses[below(COURSES)]);
    wr32(0x49e260, 0x18 * below(48));
    wr16(0x49e26a, (uint16_t)chance(40));
    wr16(0x49e26c, (uint16_t)below(4));
    wr16(0x49e266, (uint16_t)(1 + below(8))); wr16(0x49e268, (uint16_t)below(5));
    wr32(0x49e270, below(0x280)); wr32(0x49e274, below(0x180));
    wr32(0x49e278, chance(50) ? 0 : 4 * below(4));
    wr32(0x49e28c, chance(50) ? 0 : 0xffffffffu);
    for (uint32_t a = 0x49e29c; a < 0x49e2d8; a += 4) {
        wr16(a, (uint16_t)(8 * below(0x168)));
        wr16(a + 2, (uint16_t)(chance(50) ? 0 : below(0x20) - 0x10));
    }
    wr32(0x49e290, below(0x2000000) - 0x1000000); wr32(0x49e294, below(0x2000000) - 0x1000000);
    wr32(0x49e298, 0x3000000 + below(0x3000000));
    static const uint32_t words[] = {0x49e2d8, 0x49e2e0, 0x49e2e6};
    for (unsigned i = 0; i < 3; i++) wr16(words[i], (uint16_t)below(0x140));
    static const uint32_t counts[] = {0x49e2dc, 0x49e2e4, 0x49e2ea};
    for (unsigned i = 0; i < 3; i++) countdown(counts[i]);
    wr16(0x49e2de, (uint16_t)(4 * below(0x2d0)));
}
static void in_boss4(void) { boss_world(); at_boss4(); }
static void in_boss5(void) { boss_world(); at_boss5(); }
static void in_boss45(void)
{
    boss_world();
    wr16(0x498904, 0); wr16(0x49e250, 0);
    if (chance(50)) at_boss4(); else at_boss5();
}

/* Class 6 (enemies.c): one turret ship on a short path in scratch memory,
 * sweeping or aiming at the nearer player (its angle near the arc it may not
 * point into), firing volleys of one to three guns as hazards or polygon
 * objects, with room for them or none; its sprites and texture in scratch
 * memory. */
static void in_enemy6(void)
{
    boss_world();
    const uint32_t e = 0x529600, arena = rd32(G_ARENA_BASE), path = SCRATCH + 0x400, sweep = SCRATCH + 0x600;
    for (uint32_t i = 0; i < 0xbe; i += 2) wr16(e + i, edge16());
    wr16(0x49512c, 1);
    wr16(G_GAME_TIME, (uint16_t)rnd());
    wr16(e, (uint16_t)(1 + below(400)));
    wr16(e + 2, (uint16_t)(1 + below(100)));
    const uint32_t n = 1 + below(4);                                /* the path: frames, hull, body, x, y */
    for (uint32_t i = 0; i < n; i++) {
        wr16(path + 10 * i, (uint16_t)below(4));
        wr16(path + 10 * i + 2, (uint16_t)(8 * below(2)));
        wr16(path + 10 * i + 4, (uint16_t)(8 * below(2)));
        wr16(path + 10 * i + 6, (uint16_t)(below(300) - 20));
        wr16(path + 10 * i + 8, (uint16_t)(below(200) - 20));
    }
    wr16(path + 10 * n, 0xffff);
    wr32(e + 4, path + 10 * below(n + 1));
    wr16(e + 8, (uint16_t)(chance(50) ? 0 : 1 + below(5)));
    wr16(e + 0xae, (uint16_t)below(4));
    wr16(e + 0xa, (uint16_t)(8 * below(2)));
    wr16(e + 0xc, (uint16_t)(8 * below(2)));
    wr16(e + 0xe, (uint16_t)(below(300) - 20));
    wr16(e + 0x10, (uint16_t)(below(200) - 20));
    wr16(e + 0xba, (uint16_t)(below(9) - 4));
    wr16(e + 0xbc, (uint16_t)(below(9) - 4));
    wr16(e + 0x12, (uint16_t)(chance(50) ? 0 : 2 * below(4)));
    for (uint32_t i = 0; i < 8; i++) wr16(0x495138 + 2 * i, (uint16_t)(4 * below(2)));
    static const int16_t near[] = {0x40c, 0x410, 0x414, 0x72c, 0x730, 0x734, 0, 0xb3c};
    wr16(e + 0x14, (uint16_t)(chance(40) ? near[below(8)] + 4 * (int)below(17) - 0x20 : 4 * below(0x2d0)));
    if ((int16_t)rd16(e + 0x14) < 0) wr16(e + 0x14, (uint16_t)(rd16(e + 0x14) + 0xb40));
    wr16(e + 0x16, (uint16_t)below(4));
    wr16(e + 0x18, (uint16_t)below(3)); wr16(e + 0x1a, (uint16_t)(1 + below(5)));
    wr16(e + 0x1c, (uint16_t)below(3)); wr16(e + 0x1e, (uint16_t)(1 + below(10)));
    wr16(e + 0x20, (uint16_t)below(3));
    wr16(e + 0x22, (uint16_t)below(3)); wr16(e + 0x24, (uint16_t)(1 + below(4)));
    wr16(e + 0x26, (uint16_t)below(3)); wr16(e + 0x28, (uint16_t)(1 + below(20)));
    for (uint32_t i = 0; i < 0x40; i += 4) {                        /* the sweep: steps, volleys */
        wr16(sweep + i, (uint16_t)(chance(20) ? 0xb40 - 4 * below(3) : 4 * (int)below(9) - 16));
        wr16(sweep + i + 2, chance(40));
    }
    wr32(e + 0x2a, sweep);
    wr16(e + 0xaa, (uint16_t)(4 * below(8)));
    wr16(e + 0x2e, (uint16_t)(chance(50) ? 0 : 4 * below(8)));
    wr16(e + 0x32, (uint16_t)(12 * below(3)));
    wr16(e + 0x30, (uint16_t)(12 * below(3)));
    wr16(e + 0xac, (uint16_t)below(3));
    wr32(e + 0x52, SCRATCH + 0x500);                                /* body, hull: one-pixel sprites */
    wr32(e + 0x56, enemy_sprites(SCRATCH + 0x500, 4));
    wr32(e + 0x42, SCRATCH + 0x540);
    wr32(e + 0x46, enemy_sprites(SCRATCH + 0x540, 4));
    for (uint32_t o = 0x5a; o <= 0x60; o += 2) wr16(e + o, (uint16_t)(1 + below(40)));
    for (uint32_t o = 0x4a; o <= 0x50; o += 2) wr16(e + o, (uint16_t)(1 + below(40)));
    const uint32_t tex = 0x02c00000;          /* the turret: a texture, 16 MB readable either side (FX_TEXTURE) */
    for (uint32_t i = 0; i < 0x40 * 0x40; i++) wr8(tex + i, chance(30) ? 0 : (uint8_t)rnd());
    wr32(e + 0x34, SCRATCH + 0x580);
    for (uint32_t i = 0; i < 16; i++) wr32(SCRATCH + 0x580 + 4 * i, 0x40 * below(8));
    wr32(e + 0x38, tex - arena);
    static const uint16_t sizes[5][3] = {{0x2a, 0x23, 0x40}, {0x19, 0x15, 0x20}, {0x24, 0x1e, 0x40}, {0x1f, 0x1a, 0x40},
                                         {0x20, 0x20, 0x40}};      /* (the game's textures') */
    const uint16_t *size = sizes[below(5)];
    for (uint32_t i = 0; i < 3; i++) wr16(e + 0x3c + 2 * i, size[i]);
    wr16(e + 0x72, chance(50));
    wr16(e + 0x74, (uint16_t)below(4));
    wr16(e + 0x76, (uint16_t)(1 + below(3)));
    for (uint32_t g = e + 0x78; g < e + 0xa8; g += 0x10) {            /* the guns, their muzzles */
        wr16(g, (uint16_t)(4 * (int)below(41) - 80));
        wr32(g + 2, below(0x100));
        wr32(g + 6, below(0x100));
        wr32(g + 0xa, 4 * below(4));
    }
    for (uint32_t k = 0; k < 4; k++) {
        const uint32_t m = SCRATCH + 0x700 + 0x10 * k;
        wr32(0x4953c8 + 4 * k, m);
        wr32(m, rnd());
        for (uint32_t o = 4; o <= 0xa; o += 2) wr16(m + o, (uint16_t)below(20));
    }
    const bool full = chance(10);                                   /* the effects' room */
    uint16_t used = 0;
    for (uint32_t i = 0; i < 100; i++) {
        const bool use = full || chance(30);
        wr32(0x521a9c + 0x20 * i, use);
        used += use;
    }
    wr16(0x4b04c8, used);
    dirty_free(0x521a9c, 0x20, 100);
    wr32(0x46ff84, chance(50) ? 0 : rnd());                         /* (a volley clears it) */
    if (chance(15)) {                                               /* aimed, the turn on its wrap */
        wr16(e + 0x2e, 0);
        wr16(e + 0x26, (uint16_t)(1 + below(5)));
        wr16(e + 8, (uint16_t)(1 + below(5)));
        pick_nearer_player((uint16_t)(2 * rd16(e + 0x10)), (uint16_t)(2 * rd16(e + 0xe)));
        const uint16_t cx = (uint16_t)(((uint16_t)(rd16(G_TARGET_X) + 0x20) << 5) - ((uint16_t)(2 * rd16(e + 0xe) + rd16(e + 0x3c)) << 5));
        const uint16_t dy = (uint16_t)(((uint16_t)(2 * rd16(e + 0x10) + rd16(e + 0x3e)) << 5) - ((uint16_t)(rd16(G_TARGET_Y) + 0x24) << 5));
        const uint16_t va = vector_angle((uint32_t)(int32_t)(int16_t)cx, (uint32_t)((int32_t)((uint32_t)(int32_t)(int16_t)dy * 0x13333u) >> 16));
        wr16(e + 0x14, (uint16_t)wrap_index((uint32_t)(4 * (int32_t)va + 0x2d0 - 0x5a0 + 4 * (int32_t)below(3) - 4)));
    }
}

/* The big enemies (bigenemy.c): none, one or two, on short paths in scratch
 * memory or after a player. */
static uint32_t big_path(uint32_t at)                           /* one to five points, the end */
{
    const uint32_t n = 1 + below(5);
    for (uint32_t i = 0; i < n; i++) {
        wr16(at + 4 * i, (uint16_t)(1 + below(chance(50) ? 3 : 20)));
        wr16(at + 4 * i + 2, (uint16_t)(4 * (int)below(9) - 16));
    }
    wr16(at + 4 * n, 0xffff);
    return at + 4 * below(n + 1);
}
static void in_big_enemies(void)
{
    boss_world();
    static const uint16_t edge_x[2] = {0x57, 0x1e8}, edge_y[2] = {0x54, 0x108};   /* where a path is too near */
    for (uint32_t p = 0; p < 2; p++) {
        if (chance(40)) wr16(p ? 0x4702bc : P1_X, (uint16_t)(edge_x[below(2)] + below(2)));
        if (chance(40)) wr16(p ? 0x4702be : P1_Y, (uint16_t)(edge_y[below(2)] + below(2)));
    }
    const uint32_t arena = rd32(G_ARENA_BASE), paths = SCRATCH + 0x1800, lists = SCRATCH + 0x1000;
    for (uint32_t i = 0; i < 0x4000; i++) wr8(SCRATCH2 + i, chance(25) ? 0 : (uint8_t)rnd());
    for (uint32_t i = 0; i < 9; i++) {                          /* every other starts where no player is near */
        const uint32_t path = paths + 0x40 * i;
        wr32(0x497938 + 4 * i, path - arena);
        if (i == 8) { big_path(path); break; }
        wr32(path, (i & 1 ? below(0x400) - 0xc0 : below(0x280)) << 15);
        wr32(path + 4, (chance(20) ? 0x18f + below(3) : i & 1 ? below(0x300) - 0xc0 : below(0x190)) << 15);
        wr16(path + 8, (uint16_t)(4 * below(0x2d0)));
        big_path(path + 10);
    }
    for (uint32_t i = 0; i < 0x40; i++) wr32(lists + 4 * i, 0x10 * below(0x40) + (i < 0x20 ? SCRATCH2 - arena : 0));
    wr16(0x49790c, (uint16_t)below(8));
    wr32(0x497910, 1u << (16 + below(6)));
    wr16(0x497914, (uint16_t)(4 * below(4)));
    wr16(0x49790a, (uint16_t)below(5));
    wr32(0x4c1d98, 1 + below(6));
    wr32(0x556abc, below(3));
    wr32(0x4b1f64, rd32(rd32(0x4c1da4 + 4 * (rd32(0x4c1d98) - 1)) + 4 * (3 * (1 + below(2)) + rd32(0x556abc))));

    uint16_t live = 0;
    for (uint32_t i = 1; i <= 3; i++) {
        const uint32_t e = 0x52b2bc + 0x5a4 * i;
        wr16(e, 0);
        wr16(e + 0x59c, (uint16_t)(chance(20) ? 0x31 + below(3) : below(0x200)));
        wr16(e + 0x59e, (uint16_t)below(chance(60) ? 14 : 0x200));
        wr16(e + 0x5a0, (uint16_t)(chance(20) ? 0x63 + below(3) : below(0x400)));
        wr16(e + 0x5a2, (uint16_t)below(chance(60) ? 12 : 0x200));
        if (i == 3 || !chance(60)) continue;                    /* (the table holds two) */
        live++;
        wr16(e + 2, (uint16_t)(1 + below(0x400)));
        wr16(e, (uint16_t)(chance(5) ? 1 : rd16(e + 2) * below(9) + 1 + below(rd16(e + 2))));
        wr16(e + 4, (uint16_t)(chance(50) ? 0 : below(chance(50) ? 8 : 0x200)));
        wr16(e + 6, (uint16_t)below(chance(50) ? 8 : 0x200));
        wr32(e + 8, (below(0x300) - 0x40) << 15 | below(0x8000));
        wr32(e + 0xc, (below(0x200) - 0x40) << 15 | below(0x8000));
        wr16(e + 0x10, (uint16_t)(4 * below(0x2d0)));
        wr16(e + 0x12, (uint16_t)(4 * (int)below(9) - 16));
        wr16(e + 0x14, (uint16_t)(1 + below(8)));
        wr32(e + 0x16, big_path(SCRATCH + 0x1b00 + 0x40 * i));
        wr16(e + 0x1a, (uint16_t)(chance(40) ? below(3) : chance(30) ? -(int)(0x62 + below(4)) : below(0x40)));
        wr16(e + 0x46, (uint16_t)(1 + below(8)));
        static const uint8_t frames[4] = {0x1e, 0x2a, 0x32, 0x3a}, pictures[5] = {0x22, 0x26, 0x2e, 0x36, 0x3e};
        for (uint32_t k = 0; k < 4; k++) {
            wr16(e + frames[k], (uint16_t)(4 * below(8)));
            wr16(e + frames[k] + 2, 0x20);
        }
        for (uint32_t k = 0; k < 5; k++) wr32(e + pictures[k], lists + 0x74);     /* (three states, then the frames) */
        for (uint32_t k = 0; k < 10; k++) {
            const uint32_t r = e + 0x48 + 0xa * k;
            const bool all = chance(50);
            wr16(r, (uint16_t)(1 + below(6)));
            wr16(r + 2, (uint16_t)below(3));
            wr32(r + 4, all ? 0x497aa8 : 0x497ab0);
            wr16(r + 8, (uint16_t)(2 * below(all ? 4 : 5)));
        }
        wr32(e + 0x42, SCRATCH + 0x1f00 + 0x20 * i);
        for (uint32_t k = 0; k < 10; k++) wr16(SCRATCH + 0x1f00 + 0x20 * i + 2 * k, (uint16_t)(6 * below(0xd2)));
        for (uint32_t t = e + 0xb0; t < e + 0x59c; t += 6) {
            wr16(t, (uint16_t)(chance(95) ? below(0x160) - 0x10 : 0x200));
            wr16(t + 2, (uint16_t)(chance(95) ? below(0xd8) - 0x10 : 0x200));
            wr16(t + 4, (uint16_t)(4 * below(0x2d0)));
        }
        wr16(e + 0xac, (uint16_t)below(4));
        wr16(e + 0xae, (uint16_t)(chance(40) ? 0x20 * below(0x40) : below(0x800)));
        wr16(e + 0x1c, (uint16_t)(chance(50) ? rd16(e + 0xae) - 8 * below(4) + 1 : below(0x800)));
    }
    wr16(0x497908, live);
}

/* A volley near one of its steps. */
static void volley_at(uint32_t v, uint32_t at)
{
    const uint16_t from = (uint16_t)(2 + below(20));
    wr16(v, (uint16_t)chance(60));
    wr16(v + 2, from);
    wr16(v + 4, (uint16_t)(chance(60) ? 1 + below(from) : from + below(4)));
    wr16(v + 6, (uint16_t)below(5));
    wr16(v + at, (uint16_t)(1 + below(5)));
    wr16(v + at + 2, (uint16_t)(1 + below(3)));
    wr16(v + at + 4, (uint16_t)(1 + below(3)));
}
static void pixel_at(uint32_t offset, uint8_t colour)
{
    const uint32_t at = rd32(G_ARENA_BASE) + offset;
    wr16(at, 0); wr16(at + 2, 1); wr8(at + 4, colour); wr16(at + 5, 0xffff);
}
/* A turret's record, or the dome's 4 bytes further. */
static void turning_gun(uint32_t e, uint32_t turns)
{
    const uint16_t at = (uint16_t)(chance(40) && turns == 0x78 ? (chance(50) ? 5 : 0x37) : below(turns));
    wr16(e + 8, (uint16_t)below(0x280));
    wr16(e + 0xa, (uint16_t)(30 * (0x20 + below(0x140))));
    wr16(e + 0xc, at);
    wr16(e + 0xe, chance(70) ? at : (uint16_t)below(turns));
    wr16(e + 0x10, (uint16_t)(chance(50) ? 1 : -1));
    wr32(e + 0x18, chance(50) ? 0 : 4 * below(8));
    wr32(e + 0x1c, SCRATCH + 0x1000);
    countdown(e + 0x22);
    volley_at(e + 0x24, 0xa);
    wr16(e + 0x2c, (uint16_t)below(12));
}
static void in_final_boss(void)
{
    boss_world();
    for (uint32_t i = 0; i < 8; i++) wr32(SCRATCH + 0x1000 + 4 * i, 8 * below(2));
    wr16(0x4b1f98, (uint16_t)below(0x40));
    static const uint32_t pictures[] = {0x522e49, 0x50ed55, 0x58abbc}, tables[] = {0x4a95f8, 0x4a95ec, 0x4a99e4};
    for (uint32_t i = 0; i < 3; i++)
        for (uint32_t s = 0; s < 2; s++) pixel_at(pictures[i] + rd32(tables[i] + 8 * s), (uint8_t)(1 + 2 * i + s));
    static const uint32_t parts[] = {0x528d66, 0x528f37, 0x527510, 0x528486, 0x526f05, 0x527eff};
    for (uint32_t i = 0; i < 6; i++) pixel_at(parts[i], (uint8_t)(10 + i));
    for (uint32_t i = 0; i <= 0x48; i++) pixel_at(0x529175 + rd32(0x4a9650 + 4 * i), (uint8_t)(20 + i));
    for (uint32_t i = 0; i <= 0x78; i++) pixel_at(0x5403f9 + rd32(0x4a97ac + 4 * i), (uint8_t)(100 + i));

    for (uint32_t i = 0; i < 2; i++) {                          /* the outer part and the core */
        const uint32_t e = i ? 0x4a9990 : 0x4a95b4, lost = i ? 0x4a99a8 : 0x4a95dc, flash = i ? 0x4a99b0 : 0x4a95e4;
        staged_health(e, true);
        if (chance(40)) wr32(e, 0);
        wr16(e + 0xc, (uint16_t)(below(0x180) - 0x80));
        wr16(e + 0xe, (uint16_t)(chance(10) ? (i ? 0x47f4 : 0x549c) - below(0x40) : 30 * (0xa0 + below(0x100)) + below(30)));
        wr32(lost, below(0x3e9));
        wr32(lost + 4, below(6));
        wr32(flash, chance(50) ? 0 : 4 * below(8));
        wr32(flash + 4, SCRATCH + 0x1000);
    }
    const bool opens = chance(50);
    wr32(0x4a95c4, opens ? 0x20 + below(5) : below(0x25));
    wr32(0x4a95c8, 1 + below(4));
    wr32(0x4a95cc, chance(70) ? 1 : 0xffffffffu);
    wr32(0x4a95d0, below(4));
    static const struct { uint32_t v, at; } volleys[] = {
        {0x4a9604, 8}, {0x4a9616, 8}, {0x4a9628, 8}, {0x4a963a, 8}, {0x4a99f4, 8}, {0x4a9a0a, 8}, {0x4a9a20, 8},
        {0x4a9a34, 0xc}, {0x4a9a4c, 8}, {0x4a9a60, 8},
    };
    const unsigned quiet = below(8);
    for (unsigned i = 0; i < 10; i++) {
        volley_at(volleys[i].v, volleys[i].at);
        if (i >= 4) {
            if (quiet < 6 && i - 4 != quiet) wr16(volleys[i].v, 0);   /* one at a time, as they take turns */
            if (quiet == 6) wr16(volleys[i].v, 0);
            countdown(volleys[i].v - 2);
        }
    }
    static const uint32_t fan[] = {0x4a9624, 0x4a9626, 0x4a9636, 0x4a9638, 0x4a9648, 0x4a964a};
    for (unsigned i = 0; i < 6; i++) wr16(fan[i], (uint16_t)below(0x2d0));
    static const uint32_t ring[] = {0x4a9612, 0x4a9614, 0x4a9a02, 0x4a9a04, 0x4a9a18, 0x4a9a1a, 0x4a9a2e, 0x4a9a46};
    for (unsigned i = 0; i < 8; i++) wr16(ring[i], (uint16_t)(4 * below(0x2d0)));
    wr16(0x4a9a3e, (uint16_t)(4 + below(8)));
    wr16(0x4a9a3c, (uint16_t)(rd16(0x4a9a3e) - below(3)));

    uint16_t live = 0;
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t e = 0x52d148 + 0x34 * i;
        turning_gun(e, 0x48);
        const bool on = chance(60);
        live += on;
        wr32(e + 4, on);
        wr32(e, chance(80) ? below(0xbb * 10) : 0);
        if (chance(10)) wr16(e + 0xa, (uint16_t)(0x3750 - below(0x40)));
    }
    wr16(0x4a964c, live);
    turning_gun(0x4a9778, 0x78);
    staged_health(0x4a9774, true);
    if (chance(20)) wr32(0x4a9774, 0);
    wr32(0x4a977c, chance(70));
    if (chance(10)) wr16(0x4a9782, (uint16_t)(0x3f84 - below(0x40)));

    live = 0;                                                   /* the script's objects 4 */
    const uint32_t sprites = enemy_sprites(SCRATCH, 8);
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t e = 0x52d0c8 + 0x20 * i, list = SCRATCH + 0x100;
        const bool on = chance(50);
        live += on;
        wr16(e, on);
        wr16(e + 2, (uint16_t)below(0x280));
        wr16(e + 4, (uint16_t)(chance(10) ? 0x2ee0 - below(0x40) : below(0x2e00)));
        wr32(e + 6, chance(70) ? 0 : 1 + below(3));
        wr32(e + 0xa, 4 * below(6));
        wr32(e + 0xe, 4 * below(3));
        wr32(e + 0x12, list);
        wr32(e + 0x16, sprites);
        wr16(e + 0x1a, (uint16_t)(1 + below(40))); wr16(e + 0x1c, (uint16_t)(1 + below(40)));
        wr16(e + 0x1e, (uint16_t)(chance(50) ? 0 : 8 + 4 * below(2)));
        for (uint32_t k = 0; k < 6; k++) wr32(list + 4 * k, k > 2 && (k == 5 || chance(30)) ? 0xffffffffu : 8 * below(8));
    }
    wr16(0x4a9528, live);
}

/* The boss of level 2 (boss2.c): its arms, its pictures (noise; the elbows
 * are sprites) and, near one of their steps, at most one or all its attacks. */
static void limb_pictures(void)
{
    static bool drawn;
    const uint32_t arena = rd32(G_ARENA_BASE);
    if (!drawn) rand_bytes(arena + 0x5516d5, 0x627f4b - 0x5516d5);
    drawn = true;
    for (uint32_t i = 0; i < 6; i++) pixel_at(0x5bf5d5 + rd32(0x4981d8 + 4 * i), (uint8_t)(1 + i));
}
static uint32_t angle32(void) { return chance(80) ? below(0x1680000) : below(8) * 0x5a0000 / 2; }
static void boss2_place(void)
{
    wr32(0x497b00, below(chance(80) ? 0x1400000 : 0x2000000) - (chance(20) ? 0x400000 : 0));
    wr32(0x497b04, below(chance(80) ? 0xc80000 : 0x1400000) - (chance(20) ? 0x400000 : 0));
    wr32(0x497b08, angle32());
    wr32(0x497b0c, angle32());
    wr32(0x49802c, chance(20) ? 0 : chance(30) ? 0xc6 + below(5) : below(0x259));
    wr32(0x498030, below(6));
    wr32(0x498034, chance(30) ? 0xc6 + below(5) : 1 + below(0x200));
}
static void attack_at(uint32_t a, uint32_t left, uint32_t from)
{
    wr16(a, 1);
    wr16(from, (uint16_t)(2 + below(0x80)));
    wr16(left, (uint16_t)(chance(15) ? 1 : chance(50) ? 2 + below(rd16(from) - 1) : rd16(from) + below(4)));
}
static void boss2_health(uint32_t at)
{
    const uint32_t step = 1 + below(0x600);
    wr16(at + 2, (uint16_t)step);
    wr16(at, (uint16_t)(step * below(17) + 1 + below(step)));
}
static void in_boss2(void)
{
    boss_world();
    limb_pictures();
    boss2_place();
    const uint32_t arena = rd32(G_ARENA_BASE), points = SCRATCH + 0x1800, lists = SCRATCH + 0x1000;
    if (chance(5)) wr16(0x497ae0, 0); else boss2_health(0x497ae0);
    if (chance(5)) { wr16(0x497ae0, 1); wr16(0x497ae2, (uint16_t)(0xff + below(3))); }
    wr32(0x497ae4, chance(50) ? below(0x2903) : chance(50) ? 0x2902 + below(4) : 0x2907 + 8 * below(4 * 0x230 / 8) - below(2));
    wr32(0x497b40, 1u << (16 + below(8)));
    static const uint32_t delays[] = {0x497c48, 0x497c4a, 0x497c4c, 0x497c4e, 0x497c92, 0x497cd6};
    for (unsigned i = 0; i < 6; i++) wr16(delays[i], (uint16_t)(below(0x400)));
    static const uint32_t counts[] = {0x497c52, 0x497c56, 0x497c5a, 0x497c5e, 0x497c62, 0x497c84, 0x497c8a, 0x497c96, 0x497cda, 0x497d02};
    for (unsigned i = 0; i < 10; i++) countdown(counts[i]);
    static const uint16_t floors[6] = {0x19, 0x122, 0x122, 0x113, 0x15e, 0x15e};
    static const uint32_t now[6] = {0x497c50, 0x497c54, 0x497c58, 0x497c5c, 0x497c94, 0x497cd8};
    for (unsigned i = 0; i < 6; i++) wr16(now[i], (uint16_t)(floors[i] - 2 + below(5)));

    wr32(0x497c34, chance(10) ? 0 : points - arena);            /* the path, its drift and speed */
    wr32(0x497c38, 4 * below(20));
    for (uint32_t i = 0; i < 64; i++) {
        wr16(points + 4 * i, (uint16_t)(chance(15) ? 0x8000 : below(0x4000)));
        wr16(points + 4 * i + 2, (uint16_t)below(0x3000));
    }
    wr32(0x497c3c, chance(90) ? below(0x80000) : below(0x200000));
    wr32(0x497c40, chance(50) ? rd32(0x497c3c) : below(0x80000));
    wr32(0x497c44, chance(50) ? below(0x1000) : 0u - below(0x1000));
    wr32(0x497aec, 1 + below(3));
    wr32(0x497ae8, lists);
    for (uint32_t i = 0; i < 3; i++) wr32(lists + 4 * i, 1 + below(0x100));
    for (uint32_t a = 0x497af0; a < 0x497b00; a += 4) wr32(a, below(0x20000) - 0x10000);
    wr32(0x497b10, angle32());
    wr32(0x497b14, chance(50) ? 0x8000 : below(0x200000));
    if (chance(20)) wr32(0x497b10, rd32(0x497b0c));
    wr32(0x497b18, lists + 0x20);
    for (uint32_t i = 0; i < 2; i++) wr32(lists + 0x20 + 4 * i, i ? 4 * below(3) : 1 + below(0x400));
    wr32(0x497b1c, below(0x28));
    wr16(0x497b20, (uint16_t)(chance(60) ? 0 : below(3)));
    wr32(0x497b24, 4 * below(3));
    wr32(0x497d50, below(3));
    wr32(0x497d54, chance(50) ? 0 : 0xffffffffu);
    wr32(0x497c7c, angle32());

    wr16(0x497c8c, (uint16_t)(chance(70) ? 0 : below(4)));      /* shakes; their curves */
    for (uint32_t i = 0; i < 0x20; i++) wr32(SCRATCH + 0x1c00 + 4 * i, chance(30) ? 0x80000000u : below(0x2000) - 0x1000);
    for (unsigned l = 0; l < 2; l++) {
        const uint32_t base = l ? 0x52c71e : 0x52c396, stride = l ? 0xe : 0x12, used = chance(4) ? 0x31 : below(4);
        uint16_t live = 0;
        for (uint32_t i = 1; i <= 0x32; i++) {
            const uint32_t e = base + stride * i, o = l ? 2 : 6;
            const bool on = live < used && (used > 3 || chance(50));
            wr16(e, on);
            live += on;
            if (!l) wr32(e + 2, angle32());
            wr32(e + o, below(0x1000) - 0x800);
            wr32(e + o + 4, SCRATCH + 0x1c00 + 4 * below(0x10));
            wr32(e + o + 8, 4 * below(8));
        }
        wr16(l ? 0x497c90 : 0x497c8e, live);
    }

    const unsigned which = below(8);                            /* an attack, none, or all of them */
    static const uint32_t attacks[4][3] = {
        {0x497c64, 0x497c6c, 0x497c6a}, {0x497c98, 0x497c9e, 0x497c9c}, {0x497cdc, 0x497ce0, 0x497cde}, {0x497d04, 0x497d08, 0x497d06},
    };
    for (unsigned i = 0; i < 4; i++) {
        wr16(attacks[i][0], 0);
        if (which == i || which == 7) attack_at(attacks[i][0], attacks[i][1], attacks[i][2]);
    }
    wr16(0x497c66, (uint16_t)(chance(75) ? 0 : 1 + below(2)));  /* the rings */
    wr16(0x497c68, (uint16_t)below(3));
    if (chance(30)) wr16(0x497c6c, 0);
    wr32(0x497c70, below(0x100000)); wr32(0x497c74, chance(80) ? 0x1000 : below(0x100000)); wr32(0x497c78, 0x100000);
    if (chance(20)) wr32(0x497c70, rd32(0x497c74));
    wr16(0x497c80, (uint16_t)below(4)); wr16(0x497c86, (uint16_t)(8 * below(0x168)));
    wr16(0x497c9a, (uint16_t)(rd16(0x497c9e) - below(3)));      /* the volleys */
    wr32(0x497ca0, below(0x80000));
    wr16(0x497ca4, (uint16_t)below(6));
    wr32(0x497ca8, below(0x20)); wr16(0x497cac, (uint16_t)(1 + below(20)));
    for (uint32_t i = 0; i < 3; i++) {
        wr32(0x497cb0 + 4 * i, below(0x20)); wr16(0x497cbc + 2 * i, (uint16_t)(1 + below(20)));
        wr16(0x497ce8 + 2 * i, (uint16_t)below(0x10)); wr16(0x497cee + 2 * i, (uint16_t)(2 + below(20)));
    }
    wr16(0x497cc2, (uint16_t)below(3));
    wr32(0x497cc4, below(0x400)); wr32(0x497cc8, below(0x400));
    wr32(0x497ccc, chance(20) ? 0 : 1 + below(0x800000)); wr32(0x497cd0, below(0x2000000));
    wr16(0x497cd4, (uint16_t)(8 * below(0x168)));
    wr16(0x497ce2, (uint16_t)below(5));                         /* the waves */
    wr16(0x497ce4, (uint16_t)below(0x10)); wr16(0x497ce6, (uint16_t)(2 + below(20)));
    wr16(0x497cf4, (uint16_t)(1 + below(5))); wr16(0x497cf6, (uint16_t)(1 + below(3)));
    wr16(0x497d0a, (uint16_t)below(6));                         /* the mines */
    wr16(0x497d0c, (uint16_t)(1 + below(20))); wr16(0x497d0e, (uint16_t)(1 + below(2)));
    if (chance(10)) effects(0x4b04c8, 0, 100, 0x521a9c, 0x20);
    wr32(0x46ff84, chance(50) ? 0 : 0x4b0510);

    wr32(0x498108, 12 * below(4));                              /* its pictures */
    wr16(0x49810c, (uint16_t)(chance(40) ? 0 : 1 + below(16)));
    wr32(0x498110, 4 * below(4)); wr32(0x498114, chance(50) ? 0x498118 : 0x498128);
    for (uint32_t i = 0; i < 8; i++) wr32(SCRATCH + 0x1d00 + 4 * i, 4 * below(3));
    wr32(0x498138, SCRATCH + 0x1d00);
    wr32(0x49813c, chance(50) ? 0 : 4 * below(8));
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t e = 0x497d58 + 0xb0 * i;
        boss2_health(e);
        if (chance(30)) wr16(e, 0);
        wr32(e + 4, SCRATCH + 0x1d00);
        wr32(e + 8, chance(50) ? 0 : 4 * below(8));
        wr32(e + 0x3e, angle32()); wr32(e + 0x42, below(0x400000) - 0x200000);
        wr32(e + 0x4a, angle32()); wr32(e + 0x4e, below(0x400000) - 0x200000);
        wr32(e + 0x56, 12 * below(18));
        const uint32_t curve = SCRATCH + 0x200 * i;
        for (uint32_t k = 0; k < 24; k++) wr32(curve + 4 * k, k % 2 == 0 && chance(20) ? 0x80000000u : below(0x800000) - 0x400000);
        wr32(e + 0x5a, chance(20) ? 0 : curve - arena);
        wr32(e + 0x5e, 8 * below(10));
        const bool in = chance(40);
        wr32(e + 0x62, below(0x10001));
        wr16(e + 0x66, in); wr16(e + 0x68, !in && chance(70));
        wr32(e + 0x6a, chance(20) ? 0 : curve - arena);
        wr32(e + 0x6e, chance(70) ? 0x200 : below(0x10000));
        if (chance(10)) wr32(e + 0x62, rd32(e + 0x6e));
        wr32(e + 0x72, 0x10000);
        if (chance(10)) wr32(e + 0x62, 0x10000 - rd32(e + 0x6e) + below(2));
    }
}
/* A path record: its path, where it is on it, and how far it reaches. */
static void limb_path(uint32_t path, uint32_t curve)
{
    const uint32_t arena = rd32(G_ARENA_BASE), r = path + REACH_FROM_PATH;
    for (uint32_t k = 0; k < 24; k++) wr32(curve + 4 * k, k % 2 == 0 && chance(20) ? 0x80000000u : below(0x800000) - 0x400000);
    wr32(path, chance(20) ? 0 : curve - arena);
    wr32(path + PATH_POS, 8 * below(10));
    const bool in = chance(40);
    wr32(r + REACH_VALUE, below(0x10001));
    wr16(r + REACH_RETRACT, in); wr16(r + REACH_EXTEND, !in && chance(70));
    wr32(r + REACH_NEXT_PATH, chance(20) ? 0 : curve - arena);
    wr32(r + REACH_STEP, chance(70) ? 0x200 : below(0x10000));
    if (chance(10)) wr32(r + REACH_VALUE, rd32(r + REACH_STEP));
    wr32(r + REACH_LIMIT, 0x10000);
    if (chance(10)) wr32(r + REACH_VALUE, 0x10000 - rd32(r + REACH_STEP) + below(2));
}
/* A shake list: five dwords an entry with an angle, or four. */
static void shake_list(uint32_t count, uint32_t before, bool angled)
{
    const uint32_t stride = angled ? 0x12 : 0xe, o = angled ? 6 : 2, used = chance(4) ? 0x31 : below(4);
    uint16_t live = 0;
    for (uint32_t i = 1; i <= 0x32; i++) {
        const uint32_t e = before + stride * i;
        const bool on = live < used && (used > 3 || chance(50));
        wr16(e, on);
        live += on;
        if (angled) wr32(e + 2, angle32());
        wr32(e + o, below(0x1000) - 0x800);
        wr32(e + o + 4, SCRATCH + 0x1c00 + 4 * below(0x10));
        wr32(e + o + 8, 4 * below(8));
    }
    wr16(count, live);
}
/* The capsules, the pickups and the floating part (pickups.c). */
static void in_capsules(void)
{
    boss_world();
    pixel_at(0x1f5f64, 1); pixel_at(0x1f61c4, 2); pixel_at(0x1d45c9, 3); pixel_at(0x1d45c9 + 0x70, 4);
    for (uint32_t i = 0; i < 32; i++) pixel_at(rd32(0x471114 + 4 * i), (uint8_t)(0x10 + i));
    for (uint32_t i = 0; i < 27; i++) pixel_at(rd32(0x4b0828 + 4 * i), (uint8_t)(0x40 + i));
    for (uint32_t i = 0; i < 4; i++) wr32(0x46ffd4 + 4 * i, rd32(G_ARENA_BASE) + 0x1cf000 + 0x1000 * i);
    uint16_t closed = 0, open = 0, pickups = 0;
    for (uint32_t i = 1; i <= 16; i++) {
        const uint32_t e = 0x51f3b8 + 8 * i;
        const uint16_t state = (uint16_t)(i > 6 || chance(40) ? 0 : chance(30) ? 1 : chance(30) ? 0x10 : chance(70) ? 0xf : 2 + below(0xd));
        wr16(e, state);
        wr16(e + 2, (uint16_t)(below(0x2c0) - 0x20));
        wr16(e + 4, (uint16_t)(chance(20) ? 0x34bc - below(0x80) : below(0x3800) - 0x400));
        const uint32_t kind = chance(50) ? 0xff : chance(20) ? 6 : below(0x20);
        wr16(e + 6, (uint16_t)(chance(10) ? 0x8000 : state == 0x10 ? (chance(40) ? 6 : below(0x20))
                               : chance(40) ? kind : (chance(50) ? 0xff00 : (1 + below(0x1d)) << 8) | kind));
        closed += state == 1; open += state > 1; pickups += state == 0x10 && rd16(e + 6) != 0x8000;
    }
    wr16(0x471006, closed); wr16(0x471008, open); wr16(0x47100a, pickups);
    wr16(0x4711b4, (uint16_t)(chance(60) ? 0 : below(3)));
    wr16(0x4b1f98, (uint16_t)below(0x80)); wr16(0x4b1f96, (uint16_t)below(0x100));
    wr16(0x4b3ba2, (uint16_t)chance(20));
    wr32(0x4c1d98, below(8)); wr32(0x470004, chance(50));
    wr16(0x46ffa6, (uint16_t)rnd());
    rand_bytes(0x4711a4, 0x10);
    for (unsigned p = 0; p < 2; p++) {
        wr16(player_field(p, P1_SPEED), (uint16_t)(2 + below(3)));
        wr8(player_field(p, P1_WEAPON), (uint8_t)(1 + below(3)));
        wr32(player_field(p, P1_WEAPON2), below(5));
        wr8(player_field(p, P1_WEAPON2_DELAY), (uint8_t)(chance(40) ? 0x31 + below(2) : chance(50) ? 0x4a + below(2) : 0x19));
        for (uint32_t k = P1_PROTECT_SPEED; k <= P1_PROTECT_WEAPON2; k += 2) wr16(player_field(p, k), (uint16_t)chance(40));
        wr32(player_field(p, 0x47008c), rnd());
    }
    wr8(0x4b0620, (uint8_t)(chance(40) ? 0 : 1 + below(27)));
    wr16(0x4b0628, (uint16_t)below(0x2c0));
    wr16(0x4b062a, (uint16_t)(chance(20) ? 0x2ee0 - below(0x100) : below(0x3000) - (chance(20) ? 0x800 : 0)));
    wr16(0x4b062c, (uint16_t)below(0x20)); wr16(0x4b062e, (uint16_t)below(0x10)); wr16(0x4b0630, (uint16_t)(1 + below(0x30)));
    wr16(0x4b0636, (uint16_t)(chance(40) ? 0 : 1 + below(0x4f)));
}
/* ---- the status display, the texts, the ship windows (hud.c, text.c, shipwindow.c) ------- */

/* The part collected last: its picture (mask pairs) in scratch memory, its
 * place; noise for the ship lists and the ships' pictures. */
static void part_shown(void)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    static bool noise;
    if (!noise) rand_bytes(arena + 0xfa00, 0x34000 - 0xfa00);
    noise = true;
    wr32(0x4b0624, below(27));
    wr16(0x4b0630, (uint16_t)(1 + below(0x10)));
    wr32(0x4b0632, SCRATCH + 0x3800);
    wr32(0x4b0638, 0x140 * below(0x10) + 4 * below(6));
    rand_bytes(SCRATCH + 0x3800, 0x200);
}
/* Shape k of the letters' shapes: rows of spans, as in_span_shape's. */
#define LETTER_SHAPES (SCRATCH + 0x4000)
static uint32_t letter_shape(uint32_t k, uint32_t rows)
{
    const uint32_t shape = LETTER_SHAPES + 0x1000 * k;
    for (uint32_t i = 0; i < rows + 4; i++) {
        const uint32_t n = chance(15) ? 0 : 1 + below(3), spans = shape + 0x400 + 0x20 * i;
        wr32(shape + 8 * i, n);
        wr32(shape + 4 + 8 * i, spans);
        for (uint32_t j = 0; j < n; j++) {
            const int32_t l = (int32_t)below(60) - 10;
            wr32(spans + 8 * j, (uint32_t)(l + (int32_t)below(50) - 5));
            wr32(spans + 8 * j + 4, (uint32_t)l);
        }
    }
    return shape - rd32(G_ARENA_BASE);
}
/* A place up or down for the letter at e: not so far above the screen that no
 * row is left after the ones above it: the row count would wrap (as in the
 * original) and run for ever. */
static uint32_t letter_y(uint32_t e, uint32_t rows)
{
    const int32_t scale = (int32_t)rd32(e + 6), h = (int32_t)rows * scale;
    const int32_t off = (int32_t)(((int64_t)(int32_t)rd32(e + 0xe) * scale) >> 16);
    int32_t y;
    do y = (int32_t)((below(300) - 60) << 16 | (rnd() & 0xffff));
    while (((y + off) >> 16) < 0 && ((y + off) >> 16) + ((h + 0x8000) >> 16) <= 0);
    return (uint32_t)y;
}
/* Letters flying and standing, in tables with gaps; delays and times about to
 * run out. */
static void letters(void)
{
    uint16_t flying = 0, standing = 0;
    rand_bytes(SCRATCH2, 0x10100);
    wr32(0x444289, SCRATCH2 - 0x8000); wr32(0x444384, SCRATCH2 - 0x8000);
    for (uint32_t i = 1; i <= 100; i++) {
        const uint32_t e = 0x519d58 + 0x30 * i;
        const bool live = i < 10 && chance(40);
        wr16(e, (uint16_t)(live ? 1 + below(chance(50) ? 3 : 0x1c) : 0));
        if (!live) continue;
        flying++;
        const uint32_t rows = 4 + below(30), scale = 0x8000 + below(0x28000);
        wr32(e + 2, letter_shape(i, rows));
        wr32(e + 6, scale);
        wr32(e + 0xa, below(20) - 10);
        wr32(e + 0xe, below(20) - 10);
        wr32(e + 0x12, 1 + below(50));
        wr32(e + 0x16, rows);
        wr32(e + 0x1a, (below(400) - 40) << 16 | (rnd() & 0xffff));
        if (chance(30)) wr32(e + 6, (scale & ~0xfffu) | 0x7ff);      /* just short of rounding up */
        wr32(e + 0x1e, letter_y(e, rows));
        wr32(e + 0x22, below(0x2000) - 0x1000);
        wr32(e + 0x26, 0xc00 + below(0x800));
        if ((rd32(e + 6) & 0xfff) == 0x7ff) { wr32(e + 0x22, 0); wr32(e + 0x26, 0x1001); }
        wr32(e + 0x2a, 0x4b397c + 4 * (chance(40) ? 27 : below(28)));
        wr16(e + 0x2e, (uint16_t)(chance(60) ? 0 : 1 + below(3)));
    }
    for (uint32_t i = 1; i <= 200; i++) {
        const uint32_t e = 0x51b034 + 0x14 * i;
        const bool live = i < 16 && chance(50);
        wr16(e, (uint16_t)(live ? 1 + below(chance(50) ? 3 : 0xd2) : 0));
        if (!live) continue;
        standing++;
        pixel_at(0x4c43a + 8 * i, (uint8_t)(0x80 + i));
        wr32(e + 2, 0x4c43a + 8 * i);
        wr16(e + 6, (uint16_t)(below(340) - 10));
        wr16(e + 8, (uint16_t)(below(210) - 5));
        wr16(e + 0xa, (uint16_t)(1 + below(0x18)));
        wr16(e + 0xc, (uint16_t)(1 + below(0x10)));
        wr16(e + 0xe, (uint16_t)(chance(50) ? 0 : 1 + below(3)));
        wr32(e + 0x10, chance(30) ? 0 : 0x4bb3f2 + below(16));
    }
    wr16(0x4b37a8, flying);
    wr16(0x4b3b7c, standing);
}
/* The window's state: turning in, about to stand or standing, the list at
 * rest or scrolling, at a ship complete and affordable or not quite, or the
 * part's countdown at its turning points. */
static void ship_windows(void)
{
    static const uint16_t times[] = {0, 1, 2, 0x4a, 0x4b, 0x4c, 0x4d, 0x58, 0x59, 0x60, 0x61, 0x8f, 0x90};
    part_shown();
    for (unsigned p = 0; p < 2; p++) {
        wr8(player_field(p, 0x470088), (uint8_t)(chance(50) ? 0x3c : chance(50) ? 0x3a + below(2) : 1 + below(0x3b)));
        wr8(player_field(p, 0x470089), (uint8_t)(chance(15) ? 0 : 1 + below(2)));
        wr16(player_field(p, 0x470094), (uint16_t)(0x50 * below(10)));
        wr16(player_field(p, 0x470096), chance(70) ? rd16(player_field(p, 0x470094)) : (uint16_t)(0x50 * below(10)));
        wr16(player_field(p, 0x470098), (uint16_t)(chance(50) ? 0x10 : -0x10));
        wr32(player_field(p, 0x47008c), chance(60) ? rnd() | rnd() | rnd() : rnd());
        wr16(0x4b063c + 2 * p, chance(70) ? times[below(13)] : (uint16_t)below(0x90));
        for (unsigned i = 0; i < 3; i++) {
            wr16(0x4ba1e8 + 0xc * p + 4 * i, (uint16_t)(4 * below(0x2d0)));
            wr16(0x4ba1ea + 0xc * p + 4 * i, (uint16_t)(4 * below(0x11) - 0x20));
        }
    }
}
/* Hud_Draw: one or two players, scores of any length, lives and cells
 * blinking or not, energy to 32 cells, the windows and the texts. A one-pixel
 * sprite stands for each picture. */
static void in_hud(void)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    static bool noise;
    boss_world();
    if (!noise) { rand_bytes(arena + 0x51618d, 0x4000); rand_bytes(arena + 0x1d325b, 0x200); }
    noise = true;
    for (uint32_t i = 0; i < 64000; i += 4) wr32(rd32(0x55c7f4) + i, rnd());
    for (uint32_t i = 0; i < 4; i++) wr32(0x46ffd4 + 4 * i, arena + 0x51618d + 0x1000 * i);
    for (uint32_t i = 0; i < 10; i++) pixel_at(rd32(0x4b20fc + 4 * (i + 0xf)), (uint8_t)(1 + i));
    for (uint32_t i = 0; i < 10; i++) pixel_at(rd32(0x4b1fe0 + 4 * i), (uint8_t)(0x20 + i));
    for (uint32_t i = 0; i < 4; i++) pixel_at((i & 2 ? 0x5220a : 0x52140) + (i & 1 ? 0x65 : 0), (uint8_t)(0x30 + i));
    wr32(0x46f440, 1 + below(2));
    wr32(0x46ffe4, below(4));
    wr32(G_GAME_TIME, rnd() & 0xffff);
    letters();
    ship_windows();
    for (unsigned p = 0; p < 2; p++) {
        uint32_t limit = 10;
        for (uint32_t i = below(8); i; i--) limit *= 10;
        wr32(player_field(p, P1_SCORE), chance(10) ? 0 : below(limit));
        wr8(player_field(p, P1_LIVES), (uint8_t)(chance(50) ? below(8) : 4 + below(3)));
        wr8(player_field(p, P1_ENERGY_MAX), (uint8_t)(0x18 + below(9)));
        wr8(player_field(p, 0x47004d), (uint8_t)(chance(40) ? below(0x19) : below(0x21)));
        for (uint32_t i = 0; i < 8; i++) wr16(0x519d0a + 0x20 * p + 4 * i, (uint16_t)below(2));
        for (uint32_t i = 0; i < 5; i++) {
            wr16(0x519d48 + 0x20 * p + 6 * i, (uint16_t)(chance(40) ? 0 : 1 + below(0x48)));
            wr32(0x519d4a + 0x20 * p + 6 * i, chance(50) ? 0x65 : 0);
        }
        for (uint32_t i = 0; i < 3; i++) {
            const uint32_t e = 0x519a38 + 0x14 * p + 6 * i;
            wr16(e, (uint16_t)(chance(20) ? 0 : 1 + below(0x48)));
            wr8(e + 2, (uint8_t)(1 + below(8)));
            wr16(e + 4, (uint16_t)(0xc0 * below(2)));
        }
        wr16(0x519a38 + 0x14 * p + 18, 1);            /* (not a fourth) */
        wr8(0x519a38 + 0x14 * p + 20, 1);
    }
}
/* Bonus_Draw: up to 12 bonuses, some about to go, the last one sometimes. */
static void in_bonuses(void)
{
    uint16_t n = 0;
    for (uint32_t i = 0; i < 18; i++) pixel_at(rd32(0x4b2074 + 4 * i), (uint8_t)(1 + i));
    const unsigned pct = chance(40) ? 8 : 50;
    for (uint32_t i = 1; i <= 12; i++) {
        const uint32_t e = 0x51f436 + 0xa * i;
        const bool live = chance(pct);
        wr16(e, (uint16_t)(live ? 1 + below(chance(40) ? 2 : 0x78) : 0));
        wr16(e + 2, (uint16_t)(8 * below(9)));
        wr16(e + 4, (uint16_t)(4 * below(2)));
        wr16(e + 6, (uint16_t)(below(340) - 10));
        wr16(e + 8, (uint16_t)(below(210) - 5));
        n = (uint16_t)(n + live);
    }
    wr16(0x4b203c, n);
}
/* Capsule_Markers: capsules around the players, markers of every age on some
 * of them, the table sometimes nearly full. */
static void in_markers(void)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    boss_world();
    for (uint32_t i = 0; i < 4; i++) wr32(0x46ffd4 + 4 * i, SCRATCH2);
    rand_bytes(SCRATCH2, 0x10100);
    pixel_at(0x393af, 1); pixel_at(0x39469, 2);
    wr32(0x46ffe4, below(4));
    wr32(G_GAME_TIME, rnd() & 0xffff);
    wr16(G_SCROLL_X, (uint16_t)below(0xa0));
    uint16_t closed = 0, markers = 0;
    for (uint32_t i = 1; i <= 16; i++) {
        const uint32_t e = 0x51f3b8 + 8 * i, p = below(2);
        wr16(e, (uint16_t)(chance(60) ? 1 : chance(50) ? 0 : 0x10));
        wr16(e + 2, (uint16_t)(rd16(player_field(p, P1_X)) + rd16(G_SCROLL_X) + 4 + below(0x40) - 0x20));
        const uint32_t y = chance(60) ? rd16(player_field(p, P1_Y)) + 0x3du - below(chance(50) ? 4 : 0x80) : below(0x1a0);
        wr16(e + 4, (uint16_t)(chance(10) ? 0x8000 + below(0x8000) : (y & 0x7ff) > 0x440 ? 0 : (y & 0x7ff) * 0x1e + below(0x1e)));
        closed += rd16(e) == 1;
    }
    wr16(0x471006, closed);
    const unsigned pct = chance(20) ? 100 : 40;
    for (uint32_t i = 1; i <= 10; i++) {
        static const uint8_t ages[] = {0, 3, 4, 5, 6, 0x10, 0x18, 0x19, 0x1a, 0x1c, 0x1d, 0x1e, 0x40};
        const uint32_t e = 0x519a30 + 0x30 * i, c = 0x51f3b8 + 8 * i;
        const bool live = chance(pct);
        wr16(e, live);
        markers = (uint16_t)(markers + live);
        wr16(e + 2, (uint16_t)rnd()); wr16(e + 4, (uint16_t)rnd());
        wr32(e + 6, ages[below(13)]);
        wr32(e + 0xa, 0x1900000 + 0x3e6666 * below(20));
        wr32(e + 0xe, c);
        wr16(e + 0x12, 1);
        wr32(e + 0x14, c + 2); wr32(e + 0x18, c + 4);
        wr16(e + 0x1c, 1); wr16(e + 0x1e, 0x3c);
        wr16(e + 0x20, 0xd); wr16(e + 0x22, 0xfff4);
        for (unsigned a = 0; a < 3; a++) {
            wr16(e + 0x24 + 4 * a, (uint16_t)(4 * below(0x2d0)));
            wr16(e + 0x26 + 4 * a, (uint16_t)(4 * below(0x11) - 0x20));
        }
    }
    wr16(0x4ba740, markers);
    dirty_free(0x519a60, 0x30, 10);
    wr16(0x519a00, 0); wr16(0x519a30, 0);             /* (nothing is there) */
    wr32(0x4b461c, 0); wr32(0x4b7544, rnd()); wr32(0x4b7d14, rnd());
    (void)arena;
}
/* ---- the effects drawn (effectsdraw.c) ---------------------------------------------- */

/* One-pixel sprite k (arena offset) in scratch memory, colour 1 + k. */
#define FX_SPRITES (SCRATCH + 0x8000)
static uint32_t fx_sprite(uint32_t k)
{
    const uint32_t at = FX_SPRITES + 8 * k;
    wr16(at, 0); wr16(at + 2, 1); wr8(at + 4, (uint8_t)(1 + k)); wr16(at + 5, 0xffff);
    return at - rd32(G_ARENA_BASE);
}
/* The colour tables (noise), the layers' drift, the view, the frame. */
static void fx_world(void)
{
    static bool noise;
    if (!noise) rand_bytes(SCRATCH2, 0x14000);
    noise = true;
    for (uint32_t i = 0; i < 5; i++) wr32(0x46ffd4 + 4 * i, SCRATCH2 + 0x1000 * i);
    for (uint32_t i = 0; i < 64000; i += 4) wr32(rd32(0x55c7f4) + i, rnd());
    wr16(0x4b1f96, (uint16_t)below(4)); wr16(0x4b1f98, (uint16_t)below(8));
    wr16(G_SCROLL_X, (uint16_t)below(0xa4));
    wr32(G_GAME_TIME, rnd());
}
/* A layer (0-2), a colour table (below 8: none; else 8 + a table's offset). */
static uint8_t fx_layer(void) { return (uint8_t)below(3); }
static uint8_t fx_select(void) { return (uint8_t)(chance(50) ? below(8) : 8 + 4 * below(3)); }
/* y in 1/30 pixels: on the screen, near the ends of the range, or beyond. */
static uint16_t fx_y(uint32_t range)
{
    const int32_t far = (int32_t)range - 0x2ee0;
    switch (below(5)) {
    case 0: return (uint16_t)(-0x2ee0 + (int32_t)below(3) - 1);
    case 1: return (uint16_t)(far + (int32_t)below(3) - 2);
    case 2: return (uint16_t)(below(0x10000));
    default: return (uint16_t)(below(0x1900));
    }
}
static uint16_t fx_x(void) { return (uint16_t)(chance(10) ? rnd() : below(0x2c0) - 0x20); }
/* A frame list of pictures, ending (-1) after 1 to 6, in scratch memory. */
static uint32_t fx_frames(uint32_t k)
{
    const uint32_t list = SCRATCH + 0x9000 + 0x40 * k, n = 1 + below(6);
    for (uint32_t i = 0; i < n; i++) wr32(list + 4 * i, fx_sprite(below(32)));
    const uint32_t end = chance(80) ? 0xffffffffu : 0x80000000u + below(8);
    for (uint32_t i = n; i < 16; i++) wr32(list + 4 * i, end);   /* also one step past it */
    return list + 4 * below(n + 1);
}
/* n records of `stride` from `first`; live ones filled by `fill`, which
 * returns whether the record counts for the second count. */
static void fx_table(uint32_t first, uint32_t stride, uint32_t n, unsigned pct, bool dword, bool (*fill)(uint32_t e),
                     uint32_t count1, uint32_t count2)
{
    uint16_t c1 = 0, c2 = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t e = first + stride * i;
        rand_bytes(e, stride);
        if (!chance(pct)) {
            if (dword) wr32(e, 0); else wr16(e, 0);
            continue;
        }
        if (fill(e)) c2++; else c1++;
    }
    if (count1) wr16(count1, c1);
    if (count2) wr16(count2, c2);
    else wr16(count1, (uint16_t)(c1 + c2));
}
static unsigned fx_pct(void) { return chance(20) ? 100 : chance(30) ? 5 : 40; }

static bool fill_piece(uint32_t e)
{
    wr32(e, fx_frames(below(16)));
    wr16(e + 4, (uint16_t)(chance(70) ? 0 : 1 + below(3)));
    wr16(e + 6, fx_x());
    wr16(e + 8, fx_y(0x5dc1));
    wr16(e + 0xa, (uint16_t)(1 + below(0x20)));
    wr16(e + 0x12, (uint16_t)(1 + below(0x20)));
    wr8(e + 0xd, (uint8_t)(1 + below(4)));
    wr8(e + 0xe, (uint8_t)(1 + below(6)));
    wr8(e + 0xf, (uint8_t)below(7));
    wr8(e + 0x10, fx_layer());
    wr8(e + 0x11, fx_select());
    return rd8(e + 0x10) == 2;
}
static void in_pieces(void)
{
    fx_world();
    fx_table(0x520afc, 0x14, 200, fx_pct(), true, fill_piece, 0x4accce, 0x4accd0);
}
/* The place: alone, or on an object's words (divided, offset). */
static void fx_place(uint32_t e, uint32_t k)
{
    if (chance(50)) {
        wr32(e + 0xa, 0);
        wr16(e + 6, fx_x());
        wr16(e + 8, fx_y(0x5dc1));
        return;
    }
    const uint32_t at = SCRATCH + 0xa000 + 8 * k;
    wr32(e + 0xa, at); wr32(e + 0xe, at + 2);
    static const uint16_t div[] = {1, 2, 0x10, 0x3c, 0xffff};
    wr16(e + 6, div[below(5)]); wr16(e + 8, div[below(5)]);
    wr16(at, (uint16_t)(chance(20) ? rnd() | 1 : below(0x600)));      /* not 0x8000: / -1 traps */
    wr16(at + 2, (uint16_t)(chance(20) ? rnd() | 1 : below(0x400)));
    wr16(e + 0x12, (uint16_t)(below(0x40) - 0x20));
    wr16(e + 0x14, (uint16_t)(below(0x40) - 0x20));
}
static uint16_t fx_age(uint8_t per)
{
    static const uint16_t ages[] = {0xfffd, 0xfffe, 0xffff, 0, 1, 0x7fff, 0x8000};
    return chance(30) ? ages[below(7)] : (uint16_t)below(per * 0xffu);
}
static bool fill_flash(uint32_t e)
{
    static uint32_t k;
    wr32(e, fx_frames(below(16)));
    wr8(e + 0x1a, (uint8_t)(chance(20) ? 0x80 + below(0x80) : 1 + below(4)));
    wr16(e + 4, fx_age(rd8(e + 0x1a)));
    if (rd16(e + 4) == 0x7fff || rd16(e + 4) == 0x8000) wr8(e + 0x1a, 0xff);
    fx_place(e, k++ % 64);
    wr16(e + 0x16, (uint16_t)(1 + below(0x20)));
    wr16(e + 0x18, (uint16_t)(1 + below(0x20)));
    wr16(e + 0x1c, (uint16_t)(chance(60) ? 0 : below(4)));
    wr8(e + 0x1e, fx_layer());
    wr8(e + 0x1f, fx_select());
    return false;
}
static void in_flashes(void)
{
    fx_world();
    fx_table(0x521a9c, 0x20, 100, fx_pct(), true, fill_flash, 0x4b04c8, 0);
}
/* A small model: 8 vertices, four models of four faces (four vertices each). */
static void fx_models(void)
{
    const uint32_t v = SCRATCH + 0xb000, list = SCRATCH + 0xb100, models = SCRATCH + 0xb200;
    for (uint32_t i = 0; i < 24; i++) wr32(v + 4 * i, (0x20 + below(0x60)) * (chance(50) ? 1u : 0xffffffffu));
    wr32(list - 4, 4);
    for (uint32_t i = 0; i < 4; i++) wr32(list + 4 * i, 4 * below(8));
    for (uint32_t m = 0; m < 4; m++) {
        const uint32_t faces = models + 0x100 + 0x80 * m;
        wr32(models + 4 * m, faces);
        for (uint32_t f = 0; f < 4; f++) {
            wr32(faces + 0x14 * f + 4, list);
            wr32(faces + 0x14 * f + 0x10, below(0x10) << 8);
        }
    }
}
static bool fill_model(uint32_t e)
{
    static uint32_t k;
    wr32(e, 1 + below(0x40));                             /* 0 would be a free record */
    wr16(e + 4, (uint16_t)(chance(20) ? 0xfffe + below(2) : below(0x40)));
    if (chance(20)) wr32(e, rd16(e + 4) + 1);
    fx_place(e, k++ % 64);
    wr16(e + 0x16, fx_layer());
    wr16(e + 0x18, (uint16_t)(1 + below(8)));
    wr16(e + 0x1a, (uint16_t)(1 + below(4)));
    wr16(e + 0x1c, (uint16_t)(4 * below(4)));               /* the last model */
    wr32(e + 0x1e, SCRATCH + 0xb000);
    wr32(e + 0x22, SCRATCH + 0xb200);
    for (uint32_t i = 0; i < 3; i++) {
        wr32(e + 0x26 + 4 * i, below(0x100) - 0x80);
        wr32(e + 0x32 + 4 * i, below(0x20) - 0x10);
        wr16(e + 0x3e + 4 * i, (uint16_t)(4 * below(0x2d0)));
        wr16(e + 0x40 + 4 * i, (uint16_t)(4 * below(0x11) - 0x20));
        wr16(e + 0x4c + 2 * i, (uint16_t)(4 * below(0x11) - 0x20));
    }
    wr16(e + 0x4a, (uint16_t)(1 + below(3)));
    wr32(e + 0x52, chance(20) ? 0xfffffff0u + below(0x10) : below(0x14));
    wr32(e + 0x56, below(5) - 2);
    wr32(e + 0x5a, 0x3000000 + below(0x1000000));
    return false;
}
static void in_models(void)
{
    fx_world();
    sine_table();
    fx_models();
    wr32(0x46ffd8, SCRATCH2);
    fx_table(0x52271c, 0x5e, 50, chance(30) ? 10 : 30, true, fill_model, 0x4abba8, 0);
}
/* A disc's size and radius per size: radius 1 to 60 now and as it grows. */
static void fx_disc_size(uint32_t e, uint32_t size_at, uint32_t per_at)
{
    const uint32_t size = 0x100 + below(0x2000), r = 1 + below(chance(20) ? 100 : 30);
    wr16(e + size_at, (uint16_t)size);
    wr16(e + per_at, (uint16_t)((r << 16) / size + 1));
}
static uint32_t fx_colours(void)
{
    const uint32_t at = SCRATCH + 0xc000 + 0x40 * below(16);
    for (uint32_t i = 0; i < 16; i++) wr32(at + 4 * i, below(0x10) << 8 | (rnd() & 0xff));
    return at;
}
static bool fill_disc(uint32_t e)
{
    wr16(e, (uint16_t)(chance(20) ? 1 : 1 + below(0x40)));
    wr16(e + 2, fx_x());
    wr16(e + 4, fx_y(0x8ca0));
    fx_disc_size(e, 6, 0xa);
    wr16(e + 8, (uint16_t)below(0x40));
    wr16(e + 0xc, (uint16_t)(chance(60) ? 0 : below(4)));
    wr8(e + 0xe, (uint8_t)(1 + below(4)));
    wr8(e + 0xf, (uint8_t)(1 + below(4)));
    wr32(e + 0x10, fx_colours());
    wr8(e + 0x14, fx_layer());
    wr8(e + 0x15, fx_select());
    return rd8(e + 0x14) == 2;
}
static void in_discs(void)
{
    fx_world();
    fx_table(0x523978, 0x16, 12, fx_pct(), false, fill_disc, 0x4ab674, 0x4ab676);
}
static bool fill_glow(uint32_t e)
{
    static uint32_t k;
    const uint32_t at = SCRATCH + 0xa000 + 8 * (k++ % 64);
    wr16(e, (uint16_t)(chance(20) ? 1 : 1 + below(0x40)));
    wr32(e + 2, at); wr32(e + 6, at + 2);
    wr16(at, (uint16_t)below(0x600)); wr16(at + 2, (uint16_t)below(0x400));
    static const uint16_t div[] = {1, 2, 0x10, 0x3c, 0xffff};
    wr16(e + 0xa, div[below(5)]); wr16(e + 0xc, div[below(5)]);
    wr16(e + 0xe, (uint16_t)(below(0x40) - 0x20)); wr16(e + 0x10, (uint16_t)(below(0x100) - 0x30));
    fx_disc_size(e, 0x12, 0x16);
    wr16(e + 0x14, (uint16_t)below(0x40));
    wr16(e + 0x18, (uint16_t)(chance(60) ? 0 : below(4)));
    wr8(e + 0x1a, (uint8_t)(1 + below(4)));
    wr8(e + 0x1b, (uint8_t)(1 + below(4)));
    wr32(e + 0x1c, fx_colours());
    wr8(e + 0x20, fx_layer());
    wr8(e + 0x21, fx_select());
    return false;
}
static void in_glows(void)
{
    fx_world();
    fx_table(0x523ba0, 0x22, 12, fx_pct(), false, fill_glow, 0x4ab450, 0);
}
static bool fill_debris(uint32_t e)
{
    wr16(e, (uint16_t)(chance(20) ? 1 : 1 + below(0x1e)));
    wr16(e + 2, fx_x());
    wr16(e + 4, fx_y(0x8ca0));
    wr32(e + 6, 0x1000 + below(0xc000));
    wr32(e + 0xa, below(0x10000));
    wr32(e + 0xe, 0x300 + below(0x140));
    wr32(e + 0x12, below(0x20000));
    wr32(e + 0x16, below(0x2000));
    wr32(e + 0x1a, 0x200 + below(0x200));
    wr16(e + 0x1e, (uint16_t)(chance(60) ? 0 : below(4)));
    wr16(e + 0x20, (uint16_t)(1 + below(3)));
    wr16(e + 0x22, (uint16_t)(1 + below(8)));
    wr32(e + 0x24, fx_colours());
    wr16(e + 0x28, fx_layer());
    wr16(e + 0x2a, (uint16_t)(chance(70) ? 0 : 1 + below(3)));
    if (chance(25)) {
        /* Sizes that stay put (x 0x400 then / 0x400, within 32 bits) and
         * radii just short of rounding up: size x factor = 0x7fffc..0x7ffff
         * in its low 20 bits, for the outer and (a step of 2^20 apart) the
         * inner size; the factor odd, so the size is solved for. */
        const uint32_t factor = 0x11 + 2 * below(0x19), want = 0x7fffc + below(4);
        uint32_t inverse = factor;
        for (int i = 0; i < 5; i++) inverse *= 2 - factor * inverse;
        wr32(e + 0xa, 0); wr32(e + 0xe, 0x400); wr32(e + 0x16, 0); wr32(e + 0x1a, factor);
        wr32(e + 6, 0x100000 + ((want * inverse) & 0xfffff));
        wr32(e + 0x12, 0x100000u * rd16(e + 0x22));
    }
    return rd16(e + 0x28) == 2;
}
static void in_debris(void)
{
    fx_world();
    fx_table(0x523ef4, 0x2c, 25, fx_pct(), false, fill_debris, 0x4ab678, 0x4ab67a);
}
/* Particles' places: word pairs around the centre, FRAME_STEP a frame. */
static uint32_t fx_places(void)
{
    const uint32_t at = SCRATCH + 0x20000;
    static bool done;
    if (!done) for (uint32_t i = 0; i < 0x8000; i += 2) wr16(at + i, (uint16_t)(below(0x60) - 0x30));
    done = true;
    return at + 4 * below(0x100);
}
static bool fill_puff(uint32_t e)
{
    wr16(e, (uint16_t)(chance(20) ? 1 : 1 + below(0x40)));
    wr16(e + 2, fx_x());
    wr16(e + 4, fx_y(0x8ca0));
    wr32(e + 6, fx_places());
    wr16(e + 0xa, (uint16_t)(1 + below(0x30)));
    wr8(e + 0xc, fx_layer());
    wr8(e + 0xd, (uint8_t)(chance(70) ? 0 : 1 + below(3)));
    wr8(e + 0xe, (uint8_t)below(3));
    wr8(e + 0xf, (uint8_t)below(4));
    for (uint32_t i = 0; i < 0x30; i++) wr8(e + 0x10 + i, (uint8_t)(chance(20) ? 0x2c | (rnd() & 0xc0) : rnd()));
    return rd8(e + 0xc) == 2;
}
static void in_puffs(void)
{
    fx_world();
    for (uint32_t k = 0; k < 64; k++) {                  /* a picture per kind and shade */
        wr32(0x4acab4 + 4 * k, FX_SPRITES + 0x400 + 8 * k - rd32(G_ARENA_BASE));
        for (uint32_t s = 0; s < 4; s++) {
            const uint32_t at = FX_SPRITES + 0x400 + 8 * k + 0x35c * s;
            wr16(at, 0); wr16(at + 2, 1); wr8(at + 4, (uint8_t)(k + 0x40 * s)); wr16(at + 5, 0xffff);
        }
    }
    fx_table(0x524340, 0xd8, 30, fx_pct(), false, fill_puff, 0x4acab0, 0x4acab2);
}
static bool fill_ring(uint32_t e)
{
    wr16(e, (uint16_t)(chance(20) ? 1 : 1 + below(0x58)));
    wr16(e + 2, fx_x());
    wr16(e + 4, fx_y(0x8ca0));
    wr32(e + 6, fx_places());
    wr16(e + 0xa, (uint16_t)(1 + below(0x40)));
    wr16(e + 0xc, fx_layer());
    wr16(e + 0xe, (uint16_t)(chance(70) ? 0 : 1 + below(3)));
    for (uint32_t i = 0; i < 0x40; i++) {
        wr8(e + 0x10 + 2 * i, (uint8_t)(chance(20) ? 0x58 : below(0x58)));
        wr8(e + 0x11 + 2 * i, (uint8_t)(4 * below(3)));
    }
    return rd16(e + 0xc) == 2;
}
static void in_rings(void)
{
    fx_world();
    for (uint32_t t = 0; t < 3; t++) {
        const uint32_t table = SCRATCH + 0xd000 + 0x200 * t;
        wr32(0x4acb68 + 4 * t, table);
        for (uint32_t c = 0; c < 0x58; c++) wr32(table + 4 * c, fx_sprite((t * 7 + c) % 32) - 0x1cd883);
    }
    fx_table(0x525c90, 0x1a0, 10, fx_pct(), false, fill_ring, 0x4acb64, 0x4acb66);
}
/* The texture, with 16 MB of readable memory either side: a texel offset
 * outside the texture's rows carries into its upper half (as in the game,
 * where the texture is in the arena). */
#define FX_TEXTURE 0x02c00000u
static bool fill_texture(uint32_t e)
{
    wr16(e, 1);
    wr32(e + 2, (below(0x2c0) - 0x40) << 15 | (rnd() & 0x7fff));
    wr32(e + 6, (below(0x140) - 0x40) << 16 | (rnd() & 0xffff));
    wr32(e + 0xa, below(0x40000) - 0x20000);
    wr32(e + 0xe, below(0x40000) - 0x20000);
    static const uint16_t sizes[4][3] = {{0x2a, 0x23, 0x40}, {0x19, 0x15, 0x20}, {0x24, 0x1e, 0x40}, {0x1f, 0x1a, 0x40}};
    const uint16_t *size = sizes[below(4)];                 /* the wreck pieces' */
    for (uint32_t i = 0; i < 3; i++) wr16(e + 0x12 + 2 * i, size[i]);
    wr16(e + 0x18, (uint16_t)(0x164 + 4 * below(0x2d0)));
    wr16(e + 0x1a, (uint16_t)(4 * below(0x21) - 0x40));
    wr16(e + 0x1c, (uint16_t)(chance(70) ? 0 : 1 + below(3)));
    wr16(e + 0x1e, (uint16_t)below(2));
    wr32(e + 0x20, FX_TEXTURE);
    wr32(e + 0x24, chance(70) ? 0xff00 : 0xe000 + below(0x4000));
    return false;
}
static void in_textures(void)
{
    fx_world();
    sine_table();
    static bool texture;
    if (!texture) for (uint32_t i = 0; i < 0x10000; i++) wr8(FX_TEXTURE + i, chance(25) ? 0 : (uint8_t)rnd());
    texture = true;
    fx_table(0x526cd0, 0x28, 50, chance(30) ? 5 : 20, false, fill_texture, 0x4acccc, 0);
}
/* ---- the script's objects (scriptobjs.c) ---------------------------------------------- */

/* Up to four records of each table (the shots' records, with their death
 * handlers), on the screen and near its edges; their lists, pictures and
 * guns in scratch memory from SO_LISTS; free bullets and shapes for all they
 * can fire (objects 3's ring: four hazards at most). */
#define SO_LISTS (SCRATCH + 0x30000)
static uint32_t so_pictures(uint32_t k, uint32_t n)
{
    const uint32_t list = SO_LISTS + 0x1000 * k;
    for (uint32_t i = 0; i < n; i++) wr32(list + 4 * i, fx_sprite(below(32)));
    return list;
}
static uint16_t so_count(void) { static const uint16_t k[] = {0, 1, 2, 0x7ffe, 0x7fff, 0xfffe, 0xffff}; return chance(20) ? k[below(7)] : (uint16_t)below(40); }
static uint16_t so_step(void) { return (uint16_t)(chance(10) ? edge16() : below(9) - 4); }
static uint16_t so_x(void) { return (uint16_t)(chance(10) ? edge16() : below(0x2c0) - 0x20); }
static uint16_t so_y30(void) { return (uint16_t)(chance(10) ? 0x2edc + below(8) : chance(10) ? edge16() : below(0x1900)); }
static void so_carriers(void)
{
    at_object1();
    const uint32_t arena = rd32(G_ARENA_BASE);
    uint16_t falling = 0;
    wr8(0x4711ba, (uint8_t)(1 + below(8)));
    wr8(0x4711bb, (uint8_t)(1 + below(8)));
    wr16(0x4711bc, (uint16_t)below(40));
    wr32(0x4711c0, FX_SPRITES - arena);
    for (uint32_t i = 0; i < 11; i++) wr16(0x4711c4 + 2 * i, (uint16_t)(8 * below(32)));
    for (uint32_t i = 0; i < 8; i++) wr16(0x4711da + 2 * i, (uint16_t)(8 * below(32)));
    for (uint32_t i = 1; i <= 4; i++) {
        const uint32_t e = 0x528f14 + 0x14 * i, list = SO_LISTS + 0x20000 + 0x40 * i;
        falling += rd16(e) == 2;
        wr16(e + 2, (uint16_t)(chance(10) ? (chance(50) ? -0x44 + below(8) : 0x31c + below(8)) : below(0x300)));
        wr16(e + 4, (uint16_t)(chance(10) ? 0x3560 + below(0x20) : chance(5) ? below(0x10) - 8 : below(0x3000)));
        wr16(e + 6, rd16(e) == 2 ? so_count() : so_step());
        wr16(e + 8, rd16(e) == 2 ? (uint16_t)(2 * below(11)) : so_step());
        wr16(e + 0xa, (uint16_t)(chance(30) ? 0 : 1 + below(3)));
        for (uint32_t m = 0; m < 6; m++) {
            wr16(list + 6 * m, so_step());
            wr16(list + 6 * m + 2, so_step());
            wr16(list + 6 * m + 4, (uint16_t)(chance(20) ? 0 : 1 + below(4)));
        }
        wr32(e + 0xc, list);
        wr16(e + 0x10, (uint16_t)(2 * below(7)));
        wr16(e + 0x12, (uint16_t)(below(12) - 2));
    }
    wr16(0x4711b8, falling);
}
/* The gun's and the pictures' fields objects 1-3 share (+12.. and +1e..). */
static void so_gun(uint32_t e, uint32_t k, uint32_t pictures, bool ring)
{
    wr16(e + 0x12, (uint16_t)(below(12) - 2));
    wr16(e + 0x14, (uint16_t)(1 + below(20)));
    wr16(e + 0x16, (uint16_t)below(0x2d0));
    wr16(e + 0x18, (uint16_t)(chance(50) ? below(0x40) : 32 * below(0x2d0)));
    const uint8_t mode = (uint8_t)(ring && chance(40) ? 3 : below(ring ? 5 : 4));
    wr16(e + 0x1a, (uint16_t)(mode == 0 ? below(4) : 1 + below(4)));
    wr16(e + 0x1c, (uint16_t)(mode | (chance(20) ? 0x8000 : 0)));
    wr32(e + 0x1e, so_pictures(k, pictures));
    wr32(e + 0x22, so_pictures(k + 1, 8));
    wr32(e + 0x26, 0);
    wr16(e + 0x2a, (uint16_t)(1 + below(0x40)));
    wr16(e + 0x2c, (uint16_t)(1 + below(0x40)));
    wr16(e + 0x3e, (uint16_t)below(0x40));
    wr16(e + 0x40, (uint16_t)below(0x40));
    wr16(e + 0x42, (uint16_t)(4 * below(12)));
}
static void so_pairs(uint32_t e, uint32_t list)
{
    for (uint32_t m = 0; m < 8; m++) {
        wr16(list + 4 * m, (uint16_t)chance(30));
        wr16(list + 4 * m + 2, (uint16_t)(1 + below(4)));
    }
    wr32(e + 2, list);
    wr16(e + 6, (uint16_t)chance(30));
    wr16(e + 8, (uint16_t)(1 + below(3)));
    wr16(e + 0xa, so_x());
    wr16(e + 0xc, so_y30());
    wr16(e + 0x10, so_count());
}
static void so_objects1(void)
{
    at_object2();
    for (uint32_t i = 1; i <= 4; i++) {
        const uint32_t e = 0x52a908 + 0x44 * i, list = SO_LISTS + 0x20400 + 0x80 * i;
        const uint32_t n = below(6);
        for (uint32_t m = 0; m < n; m++) {
            wr16(list + 10 * m, (uint16_t)chance(30));
            wr16(list + 10 * m + 2, (uint16_t)(4 * below(8)));
            wr16(list + 10 * m + 4, (uint16_t)(1 + below(4)));
            wr16(list + 10 * m + 6, so_step());
            wr16(list + 10 * m + 8, so_step());
        }
        wr16(list + 10 * n, 0xffff);
        wr32(e + 2, list);
        wr16(e + 6, (uint16_t)chance(30));
        wr16(e + 8, (uint16_t)(4 * below(8)));
        wr16(e + 0xa, (uint16_t)(chance(30) ? 1 : 2 + below(3)));
        wr16(e + 0xc, (uint16_t)(chance(10) ? edge16() : 30 * (below(9) - 4)));
        wr16(e + 0xe, so_step());
        wr16(e + 0x10, (uint16_t)(chance(10) ? edge16() : 30 * (below(0x2c0) - 0x20)));
        wr16(e + 0x12, so_y30());
        wr16(e + 0x14, (uint16_t)(below(15) - 2));
        if (chance(15)) {                                        /* far from the players: the longest steps */
            wr16(e + 0x10, (uint16_t)(30 * (0x260 + below(0x40))));
            wr16(e + 0x12, (uint16_t)(30 * below(0x20)));
            wr16(e + 0x34, 0);
            wr16(e + 0x36, 0);
        }
        wr16(e + 0x16, (uint16_t)(1 + below(20)));
        wr32(e + 0x18, so_pictures(2 + i, 8));
        wr32(e + 0x1c, 0);
        wr16(e + 0x20, (uint16_t)(1 + below(0x40)));
        wr16(e + 0x22, (uint16_t)(1 + below(0x40)));
        wr16(e + 0x34, (uint16_t)below(0x40));
        wr16(e + 0x36, (uint16_t)below(0x40));
        wr16(e + 0x38, (uint16_t)(4 * below(12)));
        wr16(e + 0x3e, (uint16_t)(4 * below(8)));
        wr16(e + 0x3c, (uint16_t)(4 * below(rd16(e + 0x3e) / 4 + 1u)));
        wr16(e + 0x3a, (uint16_t)(4 * below(8)));
        wr16(e + 0x40, (uint16_t)(1 + below(4)));
        wr16(e + 0x42, so_count());
    }
}
static void so_objects2(void)
{
    at_object3();
    for (uint32_t i = 1; i <= 4; i++) {
        const uint32_t e = 0x52aba2 + 0x52 * i;
        so_pairs(e, SO_LISTS + 0x20800 + 0x40 * i);
        so_gun(e, 8 + 2 * i, 8, false);
        wr16(e + 0x44, (uint16_t)(4 * below(8)));
        wr16(e + 0xe, (uint16_t)(4 * below(8)));
        wr16(e + 0x46, (uint16_t)(4 * below(8)));
        wr16(e + 0x48, (uint16_t)(4 * below(8)));
        wr16(e + 0x4c, (uint16_t)(1 + below(4)));
        wr16(e + 0x4e, (uint16_t)(1 + below(4)));
        wr16(e + 0x50, (uint16_t)(chance(20) ? edge16() : below(16)));
        wr16(e + 0x4a, (uint16_t)(4 * below(8)));                 /* a hit's first picture of the end */
        if (chance(20)) wr16(e + 0x40, (uint16_t)(0x15d + below(3) - (int16_t)rd16(e + 0xc) / 0x1e));   /* the hazards' lowest */
    }
}
static void so_objects3(void)
{
    at_object4();
    for (uint32_t i = 1; i <= 4; i++) {
        const uint32_t e = 0x52aed4 + 0x54 * i;
        so_pairs(e, SO_LISTS + 0x20c00 + 0x40 * i);
        so_gun(e, 0x10 + 2 * i, 0x48, true);
        wr16(e + 0xe, (uint16_t)(4 * below(8)));
        wr16(e + 0x44, (uint16_t)(4 * below(8)));                 /* a hit's first picture of the end */
        wr16(e + 0x46, (uint16_t)(1 + below(4)));
        wr16(e + 0x48, (uint16_t)below(0x40));
        wr16(e + 0x4a, (uint16_t)(below(0x800) - 0x400));
        wr16(e + 0x4c, (uint16_t)(chance(20) ? edge16() : below(16)));
        wr16(e + 0x4e, (uint16_t)below(0x48));
        static const int16_t ways[] = {-2, -1, 1, 2};
        wr16(e + 0x50, (uint16_t)ways[below(4)]);
        switch (below(3)) {                                      /* facing it, a step away, anywhere */
        case 0: wr16(e + 0x52, rd16(e + 0x4e)); break;
        case 1: wr16(e + 0x52, (uint16_t)((rd16(e + 0x4e) + 0x48 - (int16_t)rd16(e + 0x50)) % 0x48)); break;
        default: wr16(e + 0x52, (uint16_t)below(0x48));
        }
        if (chance(20)) wr16(e + 0x40, (uint16_t)(0x140 + below(0x20) - (int16_t)rd16(e + 0xc) / 0x1e));
    }
}
static void in_script_objects(void)
{
    boss_world();
    for (uint32_t i = 0; i < 32; i++) fx_sprite(i);
    wr16(0x4b3ba2, (uint16_t)chance(10));
    wr16(0x4b1f98, (uint16_t)below(8));
    uint16_t live = 0;
    for (uint32_t i = 1; i <= 40; i++) {
        const bool use = i < 8 && chance(30);
        wr16(0x51fd6e + 0x1e * i, use);
        live += use;
    }
    wr16(0x4b16b6, live);
    so_carriers();
    so_objects1();
    so_objects2();
    so_objects3();
}
/* ---- the palette's step (palette.c) ---------------------------------------------------- */

/* A palette in scratch memory (6-bit colours, sometimes any byte); the
 * fade's values and steps; the 16 colour animations; the flash scripts
 * (signed offsets, some large, ending at 0x7f) in the cue table, sometimes
 * full; the screen's depth (8 bits, 24 or 32 with the channels anywhere; the
 * 16-bit one stops both sides). */
#define PAL_AT (SCRATCH + 0x50000)
static void in_palette(void)
{
    const bool wide = chance(20);
    for (uint32_t i = 0; i < 0x400; i++) wr8(PAL_AT + i, (uint8_t)(wide && chance(30) ? rnd() : below(0x40)));
    for (uint32_t i = 0; i < 0x400; i++) wr8(PAL_AT + 0x400 + i, (uint8_t)below(0x40));
    for (uint32_t i = 0; i < 0x300; i++) wr8(0x4bf48e + i, (uint8_t)below(0x40));
    wr32(0x4be944, chance(30) ? 0x4bf48e : PAL_AT);
    wr32(0x4be948, PAL_AT + 0x400);
    static const uint16_t lefts[] = {0, 0, 1, 2};
    wr16(0x4be94c, chance(70) ? lefts[below(4)] : (uint16_t)(1 + below(0x40)));
    for (uint32_t i = 0; i < 0x2d0; i++) {
        wr16(0x4be94e + 2 * i, (uint16_t)(chance(10) ? rnd() : below(0x4000)));
        wr16(0x4be94e + 0x5a0 + 2 * i, (uint16_t)(chance(10) ? rnd() : below(0x100) - 0x80));
    }
    /* the animations: frames from a buffer in the middle of 64 KB (the offset is signed) */
    const uint32_t anims = PAL_AT + 0x1000, frames = PAL_AT + 0x10000;
    for (uint32_t i = 0; i < 0x20000; i += 4) wr32(frames - 0x8000 + i, rnd());
    unsigned room = chance(20) ? 0x60 : 0x30;
    for (uint32_t k = 0; k < 16; k++) {
        const uint32_t r = anims + 8 * k;
        const uint16_t size = (uint16_t)(room ? below(room < 9 ? room + 1 : 9) : 0);
        room -= size;
        wr32(r, frames + below(0x40));
        const uint8_t count = (uint8_t)(chance(10) ? below(256) : 1 + below(8));
        wr16(r + 4, (uint16_t)(count | (uint8_t)(chance(10) ? rnd() : below(count + 1u)) << 8));
        wr16(r + 6, size);
    }
    wr32(0x4bcb10, anims);
    /* the flash scripts and the cue table */
    const uint32_t scripts = PAL_AT + 0x2000;
    for (uint32_t k = 0; k < 26; k++) {
        const uint32_t s = scripts + 0x40 * k;
        const unsigned len = below(12);
        const bool big = chance(20);
        for (unsigned i = 0; i < 3 * len; i++) wr8(s + i, (uint8_t)(big ? (chance(50) ? 0x40 + below(0x3f) : 0xc1 - below(0x40)) : below(17) - 8));
        for (unsigned i = 3 * len; i < 0x40; i++) wr8(s + i, 0x7f);
    }
    const unsigned pct = chance(20) ? 100 : chance(50) ? 30 : 0;
    uint16_t live = 0;
    for (uint32_t i = 0; i < 25; i++) {
        const bool on = chance(pct);
        wr32(0x519c40 + 8 * i, on ? scripts + 0x40 * below(25) + 3 * below(3) : 0);
        wr32(0x519c44 + 8 * i, on ? (chance(60) ? 0 : below(3)) : rnd());
        live += on;
    }
    wr16(0x4ba908, live);
    wr32(0x4ba910, chance(50) ? 0 : 1 + below(4));
    wr32(0x4ba90c, scripts + 0x40 * 25);
    wr32(0x46ffa0, rnd());
    /* the screen */
    const unsigned mode = below(4);
    wr32(0x55c374, mode == 0 ? 24 : mode == 1 ? 32 : 8);
    wr32(0x55c39c, mode != 2);
    static const uint8_t channels[][3] = {{0, 1, 2}, {2, 1, 0}, {1, 2, 3}, {3, 2, 1}, {0, 0, 0}};
    const unsigned c = below(5);
    wr32(0x55c390, channels[c][0]); wr32(0x55c394, channels[c][1]); wr32(0x55c398, channels[c][2]);
    wr32(0x55c7f0, chance(50) ? 0 : rnd() & 0xff000000);
}

/* ---- the players' shots drawn, the mega bombs and the armoured objects (playershots.c) - */

/* A halved coordinate (the screen's `span` pixels, x2): on the screen, or up
 * to 0x40 pixels past either edge. */
static uint16_t ps_half(uint32_t span) { return (uint16_t)(2 * (below(span + 0x80) - 0x40) + below(2)); }
/* The same in 64ths. */
static uint16_t ps_64ths(uint32_t span) { return (uint16_t)(((below(span + 0x40) - 0x20) << 6) | below(64)); }
/* Up to twelve records of a list (the rest up to its limit free: the lists
 * lie next to each other), in use by its first word or dword; `fill`
 * writes a live one. */
static void ps_list(uint32_t count, uint32_t base, uint32_t stride, uint32_t limit, void (*fill)(uint32_t e))
{
    const unsigned pct = chance(25) ? 0 : chance(20) ? 90 : 35;
    uint16_t live = 0;
    for (uint32_t i = 1; i <= limit; i++) {
        const uint32_t e = base + stride * i;
        rand_bytes(e, stride);
        wr16(e, 0);
        if (stride == 0xc || stride == 0x18) wr32(e, 0);
        if (i > 12 || !chance(pct)) continue;
        fill(e);
        live++;
    }
    wr16(count, live);
}
static uint16_t ps_y(void) { return (uint16_t)(1 + below(0x1e0)); }    /* y first: not 0 */
static void ps_second(uint32_t e)
{
    copy_forward(e + 6, rd32(0x4b0948 + 4 * below(5)), 0x18);
    wr16(e, 1);
    wr16(e + 2, ps_half(0x140));
    wr16(e + 4, ps_64ths(0xc8));
    wr32(e + 0x1e, 4 * below(rd32(e + 0x14) / 4 + 1));
    wr32(e + 0x22, 4 * below(2));
}
static void ps_main(uint32_t e)
{
    wr16(e, ps_y());
    wr16(e + 2, ps_half(0x140));
    wr32(e + 4, 4 * below(6));
    wr32(e + 8, 4 * below(2));
}
static void ps_ship1(uint32_t e)
{
    wr32(e, (1 + below(0x1d0)) << 16 | below(0x10000));
    wr32(e + 4, (below(0x2c0) - 0x40) << 16 | below(0x10000));
    wr16(e + 0x10, rd16(0x4b0a18 + 0x14 * below(6) + 0x10));
    wr16(e + 0x12, (uint16_t)(2 * below(8)));
    wr32(e + 0x14, 4 * below(2));
}
static void ps_missile(uint32_t e)
{
    static const uint16_t edges[] = {0, 0x2c5, 0x2c6, 0x2cf};
    wr16(e, 1);
    wr16(e + 2, ps_64ths(0x140));
    wr16(e + 4, ps_64ths(0xc8));
    wr16(e + 6, chance(30) ? edges[below(4)] : (uint16_t)below(0x2d0));
}
static void ps_ship2(uint32_t e) { wr16(e, ps_y()); wr16(e + 2, ps_half(0x140)); wr32(e + 4, 4 * below(40)); wr32(e + 8, 4 * below(2)); }
static void ps_ship3(uint32_t e) { wr16(e, ps_y()); wr16(e + 2, ps_half(0x140)); wr32(e + 4, 4 * below(5)); wr32(e + 8, 4 * below(2)); }
static void ps_ship5(uint32_t e)
{
    wr16(e, ps_y());
    wr16(e + 2, ps_half(0x140));
    wr16(e + 4, (uint16_t)(4 * below(3)));
    wr16(e + 6, (uint16_t)(2 * below(2)));
}
static void ps_satellite(uint32_t e)
{
    wr16(e, (uint16_t)(chance(20) ? 0xbb8 : 1 + below(0x200)));
    wr16(e + 0xc, ps_half(0x140));
    wr16(e + 0xe, ps_half(0xc8));
    wr32(e + 8, 2 * below(0x12));
}
static void ps_ship6(uint32_t e)
{
    copy_forward(e, 0x4b0cb0 + 0x20 * below(4), 0x20);
    wr16(e + 2, ps_half(0x140));
    wr16(e + 4, ps_half(0xc8));
}
static void ps_ship7(uint32_t e)
{
    static const uint16_t edges[] = {1, 0xa, 0xb, 0x82};
    wr16(e, chance(30) ? edges[below(4)] : (uint16_t)(1 + below(0x82)));
    wr16(e + 2, ps_half(0x140));
    wr16(e + 4, ps_half(0xc8));
    wr32(e + 6, 4 * below(14));
}
static void ps_mega(uint32_t e)
{
    static const uint32_t frames[] = {1, 7, 8, 0x33, 0x34};
    wr32(e, chance(40) ? frames[below(5)] : chance(70) ? 1 + below(7) : 1 + below(0x34));
    wr16(e + 4, ps_half(0x140));
    wr16(e + 6, (uint16_t)below(0x600));
    wr32(e + 8, 4 * below(2));
}
static void in_player_shots(void)
{
    const bool kills = chance(25);
    if (kills) everything();
    else targets_world();
    fx_world();
    wr16(0x4b1f9a, (uint16_t)below(0x40));
    ps_list(0x4b093c, 0x51ddea, 0x26, 0x10, ps_second);
    ps_list(0x4b08e4, 0x51db34, 0xc, 0x3c, ps_main);
    ps_list(0x4b0a10, 0x51e058, 0x18, 0x24, ps_ship1);
    ps_list(0x4b0bb0, 0x51e4b0, 0x10, 0x24, ps_missile);
    ps_list(0x4b0aa0, 0x51e3c4, 0xc, 0x14, ps_ship2);
    ps_list(0x4b0c60, 0x51e6f4, 0xc, 0x8c, ps_ship3);
    ps_list(0x4b0c94, 0x51ed82, 0xe, 0x1e, ps_ship5);
    ps_list(0x4b0d80, 0x51f0ca, 0x1a, 0x18, ps_satellite);
    ps_list(0x4b0ca8, 0x51ef10, 0x24, 0xc, ps_ship6);
    ps_list(0x4b0dc8, 0x51f346, 0xe, 6, ps_ship7);
    /* the mega bombs (two at most), the puffs' table full or nearly, the cues */
    uint16_t live = 0;
    for (uint32_t i = 1; i <= 4; i++) {
        const uint32_t e = 0x51f39c + 0xc * i;
        rand_bytes(e, 0xc);
        wr32(e, 0);
        if (i > 2 || !chance(kills ? 70 : 40)) continue;
        ps_mega(e);
        if (!kills && rd32(e) >= 8) wr32(e, 1 + below(7));
        live++;
    }
    wr16(0x4b0e98, live);
    const unsigned full = chance(30) ? 97 : 30;
    for (uint32_t i = 0; i < 50; i++) {
        const uint32_t e = 0x522728 + 0x5e * i;
        rand_bytes(e, 0x5e);
        wr32(e, chance(full) ? 0x32 : 0);
    }
    wr16(0x4abba8, (uint16_t)below(50));
    for (uint32_t i = 0; i < 25; i++) wr32(0x519c40 + 8 * i, chance(chance(30) ? 97 : 30) ? 0x4bb790 : 0);
}
/* The armoured objects alone (their shots' pass in the shots' world), drawn
 * through scratch lists into the one-pixel sprites, some following a list of
 * steps, some at the bottom. */
static void ps_armoured(uint32_t e)
{
    static const uint16_t sizes[][2] = {{0x44, 0x41}, {0x3c, 0x3c}, {0x3b, 0x34}, {8, 8}};
    const uint32_t lists = SCRATCH + 0x41000 + 0x100 * (uint32_t)((e - 0x52b224) / 0x4c);
    for (uint32_t i = 0; i < 8; i++) wr16(lists + 2 * i, (uint16_t)(2 * below(8)));
    for (uint32_t i = 0; i < 8; i++) wr16(lists + 0x20 + 2 * i, (uint16_t)(8 * below(32)));
    for (uint32_t i = 0; i < 8; i++) {
        wr16(lists + 0x40 + 6 * i, (uint16_t)(below(0x41) - 0x20));
        wr16(lists + 0x42 + 6 * i, (uint16_t)(below(0x81) - 0x40));
        wr16(lists + 0x44 + 6 * i, (uint16_t)(1 + below(4)));
    }
    const unsigned k = below(4);
    wr16(e, (uint16_t)(chance(50) ? rd16(e) | 4 : rd16(e) & ~4u));
    if (!rd16(e)) wr16(e, 1);
    wr16(e + 0x16, sizes[k][0]);
    wr16(e + 0x18, sizes[k][1]);
    wr16(e + 2, (uint16_t)(((below(0x180) - 0x20) << 6) | below(64)));
    const int32_t bottom = (0xc8 + sizes[k][1]) * 0x3c;
    wr16(e + 4, (uint16_t)(chance(20) ? bottom - (int32_t)below(0x80) : (int32_t)below((uint32_t)bottom + 0x40 * 0x3c) - 0x40 * 0x3c));
    wr16(e + 6, (uint16_t)(2 * below(8)));
    wr16(e + 8, (uint16_t)(2 * below(8)));                          /* a hit's flash: +6 from it */
    wr32(e + 0xa, chance(30) ? 0 : lists);
    if (!rd32(e + 0xa)) { wr16(e + 6, 0); wr16(e + 8, 0); }      /* (no list: no flash) */
    wr32(e + 0xe, lists + 0x20);
    wr32(e + 0x12, fx_sprite(0));
    wr16(e + 0x44, (uint16_t)(chance(50) ? 0 : 1 + below(3)));
    wr32(e + 0x40, rnd() & 0x003f003f);
    wr32(e + 0x46, lists + 0x40 + 6 * below(4));
    static const uint16_t selects[] = {0, 4, 8, 0xc, 0x10};
    wr16(e + 0x4a, selects[below(5)]);
}
static void in_armoured_step(void)
{
    targets_world();
    at_armoured();
    fx_world();
    wr16(0x4b1f9a, (uint16_t)below(0x40));
    for (uint32_t k = 0; k < 32; k++) fx_sprite(k);
    for (uint32_t i = 1; i <= 4; i++) {
        const uint32_t e = 0x52b224 + 0x4c * i;
        if (rd16(e)) ps_armoured(e);
    }
}

/* ---- the enemies' bullets and hazards (enemyshots.c) ----------------------------------- */

/* The game's types (the data image) copied to scratch memory with their
 * pictures in scratch memory: sprites (fx_sprite) and, for the hazards, a
 * noise texture of the game's pitch; the polygons' types are the game's own
 * (they need no level data). Up to twelve records of each table, some at
 * the end of their pictures, near the screen's edges or past them. */
#define ES_TYPES   (SCRATCH + 0x40000)
#define ES_TEXTURE (SCRATCH2 + 0x40000)
static void es_types(void)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    static bool texture;
    if (!texture) for (uint32_t i = 0; i < 0x10000; i++) wr8(ES_TEXTURE + i, chance(25) ? 0 : (uint8_t)rnd());
    texture = true;
    const uint32_t sprites = ES_TYPES + 0x8000;                         /* picture lists */
    for (uint32_t i = 0; i < 0x400; i++) wr16(sprites + 2 * i, (uint16_t)(8 * below(32)));
    for (uint32_t i = 0; i < 0x200; i++) wr32(sprites + 0x800 + 4 * i, fx_sprite(below(32)));
    for (uint32_t i = 0; i < 0x40; i++) wr16(sprites + 0x1000 + 2 * i, (uint16_t)(0x400 * below(0x3f)));
    for (uint32_t k = 0; k < 12; k++) {                                  /* bullets */
        const uint32_t r = ES_TYPES + 0x40 * k;
        copy_forward(r, 0x4b1080 + 0x1e * k, 0x1e);
        wr32(r + 5, sprites);
        wr32(r + 9, FX_SPRITES - arena);
        wr32(0x4b1050 + 4 * k, r);
    }
    static const uint32_t hazards[] = {0x4b163c, 0x4b167a};
    for (uint32_t k = 0; k < 2; k++) {
        const uint32_t r = ES_TYPES + 0x400 + 0x40 * k;
        copy_forward(r, hazards[k], 0x20);
        wr32(r + 5, sprites + 0x1000);
        wr32(r + 9, ES_TEXTURE - arena);
        wr32(0x4b1634 + 4 * k, r);
    }
    for (uint32_t k = 0; k < 5; k++) {                                   /* shapes */
        const uint32_t r = ES_TYPES + 0x600 + 0x40 * k;
        copy_forward(r, 0x4b16cc + 0x28 * k, 0x28);
        wr32(r, sprites + 0x800);
        wr32(r + 4, 0);
        wr32(0x4b16b8 + 4 * k, r);
    }
    static const uint32_t polygons[] = {0x4b1b90, 0x4b1c8c, 0x4b1d40, 0x4b1df4, 0x4b1eac};
    for (uint32_t k = 0; k < 5; k++) wr32(0x4b1b7c + 4 * k, polygons[k]);
    for (uint32_t s = 0; s < 12; s += 4) wr32(0x46ffd8 + s, SCRATCH2 + 0x1000 * s);   /* colour tables */
    static bool tables;
    if (!tables) rand_bytes(SCRATCH2, 0xc100);
    tables = true;
}
/* Live records among the first 12 of a table (the rest free), their count. */
static uint16_t es_records(uint32_t first, uint32_t stride, uint32_t count, void (*fill)(uint32_t e))
{
    const unsigned pct = chance(20) ? 90 : 35;
    uint16_t live = 0;
    for (uint32_t i = 1; i <= 40; i++) {
        const uint32_t e = first + stride * i;
        rand_bytes(e, stride);
        wr16(e, 0);
        if (i > 12 || !chance(pct)) continue;
        fill(e);
        live++;
    }
    wr16(count, live);
    return live;
}
/* A picture before the end of the type's list (loop point +1, end +3). */
static uint16_t es_picture(uint32_t type)
{
    const uint16_t loop = rd16(type + 1), end = rd16(type + 3);
    switch (below(4)) {
    case 0: return (uint16_t)(end - 2);
    case 1: return (uint16_t)(loop - 2);
    default: return (uint16_t)(2 + 2 * below(end / 2u - 1));
    }
}
static void es_bullet(uint32_t e)
{
    wr16(e + 0xa, (uint16_t)(4 * below(12)));
    wr16(e, es_picture(rd32(rd16(e + 0xa) + 0x4b1050)));
    wr16(e + 2, (uint16_t)(32 * (chance(10) ? below(0x20) - 0x18 + (chance(50) ? 0xd0 : 0) : below(0xd0)) + below(32)));
    wr16(e + 4, (uint16_t)(16 * (chance(10) ? (chance(50) ? below(0x20) - 0x20 : 0x270 + below(0x40)) : below(0x2a0)) + below(16)));
    wr16(e + 6, (uint16_t)(below(0x200) - 0x100));
    wr16(e + 8, (uint16_t)(below(0x200) - 0x100));
}
static void es_hazard(uint32_t e)
{
    wr16(e + 0x16, (uint16_t)(4 * below(2)));
    wr16(e, es_picture(rd32(rd16(e + 0x16) + 0x4b1634)));
    wr32(e + 2, (chance(10) ? below(0x40) - 0x20 + (chance(50) ? 0x2a0 : 0) : below(0x2c0)) << 15 | below(0x8000));
    wr32(e + 6, (chance(10) ? below(0x40) - 0x20 + (chance(50) ? 0xc8 : 0) : below(0xd0)) << 16 | below(0x10000));
    wr16(e + 0xa, (uint16_t)(4 * below(0x2d0)));
    wr16(e + 0xc, (uint16_t)(4 * (below(9) - 4)));
    wr16(e + 0x14, (uint16_t)below(8));
    wr16(e + 0xe, (uint16_t)(below(12) - 2));
    const uint32_t list = ES_TYPES + 0xa000 + 0x40 * (uint32_t)((e - 0x51fb94) / 0x18);
    for (uint32_t i = 0; i < 8; i++) {
        wr16(list + 4 * i, (uint16_t)(below(40) - 4));
        wr16(list + 4 * i + 2, (uint16_t)(below(9) - 4));
    }
    wr32(e + 0x10, list);
}
static void es_shape(uint32_t e)
{
    wr16(e + 0x16, (uint16_t)(4 * below(5)));
    const uint32_t type = rd32(rd16(e + 0x16) + 0x4b16b8);
    wr16(e, (uint16_t)(chance(40) ? 1 : 2 + below(chance(50) ? 3 : 0x40)));
    wr32(e + 2, (chance(10) ? below(0x40) - 0x20 + (chance(50) ? 0x130 : 0) : below(0x140)) << 16 | below(0x10000));
    wr32(e + 6, (chance(10) ? below(0x40) - 0x20 + (chance(50) ? 0xc0 : 0) : below(0xc8)) << 16 | below(0x10000));
    wr16(e + 0xa, (uint16_t)(4 * below(0x2d0)));
    wr16(e + 0xc, (uint16_t)(chance(30) ? 0 : chance(30) ? 0x400 + 4 * below(0x200) : 4 * below(0x10)));
    wr16(e + 0xe, (uint16_t)(4 * below(3)));
    wr16(e + 0x10, (uint16_t)below(0x200));
    wr16(e + 0x12, (uint16_t)below(0x20));
    wr16(e + 0x14, (uint16_t)below(0x200));
    wr16(e + 0x18, (uint16_t)(1 + below(0x1e)));
    const uint32_t last = rd32(type + 0x18), end = rd32(type + 0x22);
    switch (below(4)) {
    case 0: wr32(e + 0x1a, last); break;
    case 1: wr32(e + 0x1a, end - 4 * below(2)); break;
    default: wr32(e + 0x1a, 4 * below(end / 4));
    }
}
static void es_polygon(uint32_t e)
{
    wr16(e, 1);
    const uint32_t angle = 4 * below(0x2d0), arena = rd32(G_ARENA_BASE);
    wr32(e + 2, (uint32_t)(below(0x2c0) << 13 | below(0x2000)));
    wr32(e + 6, (uint32_t)((below(0x200) - 0x80) << 14 | below(0x4000)));
    wr32(e + 0xe, (uint32_t)(int32_t)(int16_t)rd16(arena + 0x1f4f74 + angle));
    wr32(e + 0xa, (uint32_t)(int32_t)(int16_t)rd16(arena + 0x1f4f76 + angle));
    wr16(e + 0x12, (uint16_t)(chance(10) ? 0x178 + below(8) : below(0x180) - 0x40));
    wr16(e + 0x14, (uint16_t)below(8));
    static const uint16_t masks[] = {0, 0, 1, 3};
    wr16(e + 0x16, masks[below(4)]);
    wr16(e + 0x18, (uint16_t)(4 * below(5)));
    wr8(e + 0x1a, (uint8_t)chance(50));
    wr8(e + 0x1b, (uint8_t)(chance(50) ? below(8) : 8 + 4 * below(3)));
}
static void in_enemy_shots(void)
{
    boss_world();
    fx_world();
    wr32(G_PLAYER_MASK, 1 + below(3));                          /* (fx_world's colour tables run over it) */
    for (unsigned p = 0; p < 2; p++) {                                   /* where the shapes aim */
        wr16(player_field(p, 0x470128), (uint16_t)(below(0x2a0) - 0x10));
        wr16(player_field(p, 0x47012a), (uint16_t)(below(0x1a0) - 0x10));
    }
    es_types();
    es_records(0x51f498, 0xc, 0x4b1048, es_bullet);
    es_records(0x51fb94, 0x18, 0x4b135a, es_hazard);
    es_records(0x51fd6e, 0x1e, 0x4b16b6, es_shape);
    es_records(0x520220, 0x1c, 0x4b1b28, es_polygon);
}
/* The boss of level 3 (boss3.c). */
static void boss3_parts(void)
{
    static bool drawn;
    const uint32_t arena = rd32(G_ARENA_BASE);
    if (!drawn) rand_bytes(arena + 0x51618d, 0x558477 - 0x51618d);  /* its pictures: noise */
    drawn = true;
    for (uint32_t i = 0; i < 6; i++) pixel_at(rd32(0x4988ec + 4 * i), (uint8_t)(1 + i));
    for (uint32_t i = 0; i < 4; i++) wr32(0x46ffd4 + 4 * i, arena + 0x51618d + 0x1000 * i);
    for (uint32_t o = 0x498870; o < 0x4988e8; o += 4) wr32(o, below(0x1000));
    for (uint32_t o = 0; o < 16; o += 4) wr32(0x4983a8 + o, below(chance(80) ? 0x1400000 : 0x2000000) - (chance(20) ? 0x400000 : 0));
    wr32(0x4983b8, angle32());
    wr32(0x4983bc, chance(20) ? angle32() : chance(50) ? below(0x740000) : 0xf40000 + below(0x740000));
    wr32(0x4985f4, below(0x400000) - 0x200000);
    limb_path(0x4985fc, SCRATCH + 0x800);
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t e = 0x49862c + 0x78 * i;
        wr32(e + 0x3e, angle32()); wr32(e + 0x42, below(0x400000) - 0x200000);
        wr32(e + 0x4a, angle32()); wr32(e + 0x4e, below(0x400000) - 0x200000);
        limb_path(e + 0x5a, SCRATCH + 0x200 * i);
    }
    wr16(0x4b1f98, (uint16_t)(chance(95) ? below(0x80) : 0xffff - below(0x40)));
}
static void in_boss3(void)
{
    boss_world();
    boss3_parts();
    const uint32_t arena = rd32(G_ARENA_BASE), points = SCRATCH + 0x1800, lists = SCRATCH + 0x1000;
    boss2_health(0x4983a0);
    if (chance(5)) wr16(0x4983a0, 0);
    if (chance(5)) { wr16(0x4983a0, 1); wr16(0x4983a2, (uint16_t)(0xff + below(3))); }
    wr16(0x49880a, (uint16_t)chance(15));                       /* arriving: near, or at its steps */
    wr32(0x49880c, chance(90) ? 0 : 1 + below(3));
    wr32(0x498810, chance(20) ? 0 : chance(40) ? below(0x120) : chance(40) ? 0x3b14 : below(0x4001));
    wr32(0x4983a4, chance(50) ? below(0x20cf) : chance(50) ? 0x20ce + below(4) : 0x20cf + 4 * below(4 * 0x1a4 / 4) + below(2));
    wr32(0x4983e0, 1u << (16 + below(8)));
    static const uint32_t delays[] = {0x4984b4, 0x4984b6, 0x4984ca, 0x4984fc, 0x498530, 0x49854a};
    for (unsigned i = 0; i < 6; i++) wr16(delays[i], (uint16_t)below(0x600));
    static const uint32_t counts[] = {0x4984ba, 0x4984c2, 0x4984ce, 0x498500, 0x498534, 0x49854e, 0x498548};
    for (unsigned i = 0; i < 7; i++) countdown(counts[i]);
    wr16(0x4984bc, (uint16_t)(1 + below(60))); wr16(0x4984be, (uint16_t)below(chance(60) ? 3 : 20));
    static const uint16_t floors[6] = {0x19, 0xfa, 0x190, 0x190, 0x190, 0x190};
    static const uint32_t now[6] = {0x4984b8, 0x4984bc, 0x4984cc, 0x4984fe, 0x498532, 0x49854c};
    for (unsigned i = 0; i < 6; i++) wr16(now[i], (uint16_t)(floors[i] - 2 + below(5)));

    wr32(0x498494, chance(10) ? 0 : points - arena);            /* the path, its scale and speed */
    wr32(0x498498, 4 * below(20));
    for (uint32_t i = 0; i < 64; i++) {
        wr16(points + 4 * i, (uint16_t)(chance(15) ? 0x8000 : below(0x2000) - 0x1000));
        wr16(points + 4 * i + 2, (uint16_t)(below(0x2000) - 0x1000));
    }
    for (uint32_t i = 0; i < 2; i++) {
        const uint32_t v = i ? 0x4984a8 : 0x49849c, most = i ? 0x800 : chance(90) ? 0x80000 : 0x200000;
        wr32(v, below(most));
        wr32(v + 4, chance(50) ? rd32(v) : below(most));
        wr32(v + 8, chance(50) ? below(most / 8) : 0u - below(most / 8));
    }
    wr32(0x4983c0, chance(20) ? rd32(0x4983bc) : angle32());
    wr32(0x4983c4, chance(50) ? 0x18000 : below(0x200000));
    wr32(0x4983c8, lists + 0x20);
    for (uint32_t i = 0; i < 2; i++) wr32(lists + 0x20 + 4 * i, i ? 4 * below(3) : 1 + below(0x400));
    wr32(0x4983cc, below(0x28));
    wr16(0x4983d0, (uint16_t)(chance(60) ? 0 : below(3)));
    wr32(0x4983d4, chance(70) ? 4 : 4 * below(3));
    wr16(0x4984c4, (uint16_t)(chance(70) ? 0 : below(4)));
    for (uint32_t i = 0; i < 0x20; i++) wr32(SCRATCH + 0x1c00 + 4 * i, chance(30) ? 0x80000000u : below(0x2000) - 0x1000);
    shake_list(0x4984c6, 0x52c9d6, true);
    shake_list(0x4984c8, 0x52cd5e, false);

    const unsigned which = below(8);                            /* an attack, none, or all of them */
    static const uint32_t attacks[4][3] = {
        {0x4984d0, 0x4984d6, 0x4984d4}, {0x498502, 0x498508, 0x498506}, {0x498536, 0x49853c, 0x49853a}, {0x498550, 0x498554, 0x498552},
    };
    for (unsigned i = 0; i < 4; i++) {
        wr16(attacks[i][0], 0);
        if (which == i || which == 7) attack_at(attacks[i][0], attacks[i][1], attacks[i][2]);
        if (i < 3) wr16(attacks[i][0] + 2, (uint16_t)(chance(20) ? rd16(attacks[i][1]) - 1 : rd16(attacks[i][1]) + 1));
    }
    static const uint32_t shots[4] = {0x4984dc, 0x498510, 0x498544, 0x498556};
    for (unsigned i = 0; i < 4; i++) wr16(shots[i], (uint16_t)below(9));
    static const uint32_t speeds[3] = {0x4984d8, 0x49850c, 0x498540};
    for (unsigned i = 0; i < 3; i++) wr32(speeds[i], below(0x80000));
    wr32(0x4984e0, below(0x10)); wr16(0x4984e4, (uint16_t)(1 + below(20)));
    wr32(0x498514, below(0x20)); wr16(0x498518, (uint16_t)(1 + below(20)));
    wr16(0x498558, (uint16_t)below(0x10)); wr16(0x49855a, (uint16_t)(2 + below(20)));
    for (uint32_t i = 0; i < 3; i++) {
        wr32(0x4984e8 + 4 * i, below(0x10)); wr16(0x4984f4 + 2 * i, (uint16_t)(1 + below(20)));
        wr32(0x49851c + 4 * i, below(0x20)); wr16(0x498528 + 2 * i, (uint16_t)(1 + below(20)));
        wr16(0x49855c + 2 * i, (uint16_t)below(0x10)); wr16(0x498562 + 2 * i, (uint16_t)(2 + below(20)));
    }
    wr16(0x4984fa, (uint16_t)below(3)); wr16(0x49852e, (uint16_t)below(3)); wr16(0x498548, (uint16_t)below(3));
    wr16(0x498568, (uint16_t)(1 + below(5))); wr16(0x49856a, (uint16_t)(1 + below(3)));
    if (chance(10)) effects(0x4b04c8, 0, 100, 0x521a9c, 0x20);
    wr32(0x46ff84, chance(50) ? 0 : 0x4b0510);

    wr32(0x498814, chance(20) ? 0 : below(0x259)); wr32(0x498818, below(6)); wr32(0x49881c, 1 + below(0x200));
    for (uint32_t i = 0; i < 8; i++) wr32(SCRATCH + 0x1d00 + 4 * i, 4 * below(3));
    wr32(0x498850, SCRATCH + 0x1d00);
    wr32(0x498854, chance(50) ? 0 : 4 * below(8));
    wr32(0x4988e8, 4 * below(6));
}
static void in_boss3_wreck(void)
{
    boss_world();
    boss3_parts();
    wr16(0x49880a, (uint16_t)chance(90));
    wr32(0x49880c, chance(10) ? 0 : 1 + below(4));
    wr32(0x498810, chance(50) ? 0x4000 : below(0x4001));
}
static void in_boss2_wreck(void)
{
    boss_world();
    limb_pictures();
    boss2_place();
    wr32(0x4c1d98, 2);
    wr32(0x556abc, below(3));
    wr16(0x4b1f98, (uint16_t)(chance(95) ? below(0x80) : 0xffff - below(0x40)));
    const unsigned which = below(3);                            /* arms, the body, or all */
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t e = 0x497d58 + 0xb0 * i, w = 0x498058 + 0x2c * i;
        wr16(e + 0x76, which != 1 && chance(50));
        wr32(e + 0x78, chance(30) ? 0x4000 : chance(40) ? 0x3fff - below(0x180) : below(0x4000));
        wr32(e + 0x7c, below(0x1800000)); wr32(e + 0x80, chance(15) ? 0x1040000 - below(0x10000) : below(0x1040000));
        wr32(e + 0x84, angle32()); wr32(e + 0x88, below(0x200000) - 0x100000);
        wr32(e + 0x8c, angle32()); wr32(e + 0x90, below(0x200000) - 0x100000);
        wr32(w + 8, angle32()); wr32(w + 0xc, angle32());
        wr16(0x498024 + 2 * i, (uint16_t)chance(60));
    }
    wr16(0x498018, which != 0);
    wr32(0x49801c, chance(30) ? 0x4000 : chance(50) ? 0x3fff - below(0x100) : below(0x4000));
    wr32(0x498020, below(0x200000) - 0x100000);
    if (chance(15)) wr32(0x497b04, 0x1180000 - below(0x10000));
}

typedef struct {
    const char *name;
    void (*fn)(void);
    void (*setup)(void);
    unsigned weight;              /* percent of ASTRO_FUZZ_ITER (big copies: fewer) */
} target;

static const target k_targets[] = {
    {"Core_ClearFinishedA", f_41a93d, in_clear_finished_a, 100},
    {"Core_ClearFinishedB", f_41b026, in_clear_finished_b, 100},
    {"Core_StepEntries24", f_419819, in_step_entries_24, 100},
    {"Core_StepEntries14", f_41aa6d, in_step_entries_14, 100},
    {"Core_StepEntriesB", f_419971, in_step_entries_b, 100},
    {"Core_StepEntriesC", f_41abba, in_step_entries_c, 100},
    {"Core_StepDeadlines", f_41bd40, in_step_deadlines, 100},
    {"Core_CopyScreen", f_446c99, in_copy_screen, 5},
    {"Menu_AddGlyph", f_446da9, in_add_glyph, 20},
    {"Menu_CopyBlock", f_446d4e, in_copy_block, 10},
    {"Menu_DrawText", f_446cd7, in_draw_text, 20},
    {"Menu_Present", f_446bfc, in_present, 10},
    {"Menu_FirstKey", f_446e32, in_first_key, 20},
    {"Menu_HallOfFameLines", f_446e5a, in_hof_lines, 20},
    {"Menu_SlideStart", f_446608, in_slide_start, 10},
    {"Menu_SlideStep", f_4466c3, in_slide_step, 20},
    {"Menu_TextLayout", f_4468c1, in_text_layout, 20},
    {"Menu_TextReveal", f_44695d, in_text_reveal, 30},
    {"Menu_PromptBlink", f_446b1d, in_prompt_blink, 20},
    {"Menu_BoxRestore", f_445ed0, in_box_restore, 10},
    {"Menu_PickedBoxRestore", f_445ec1, option_world, 10},
    {"Menu_PickedTextCycle", f_445f1d, option_world, 10},
    {"Menu_OptionsMove", f_445fea, in_options_move, 10},
    {"Menu_OptionsUnscroll", f_445fd7, option_world, 10},
    {"Menu_OptionsScroll", f_445f57, option_world, 10},
    {"Menu_ShownBoxesRestore", f_446011, option_world, 10},
    {"Menu_ShownTextsDraw", f_44604c, option_world, 10},
    {"Menu_PickByPlayers", f_4455e0, in_pick_by_players, 5},
    {"Menu_PickByOffset", f_4457db, in_pick_by_offset, 5},
    {"Menu_NameWrap", f_444e39, in_name_wrap, 5},
    {"Menu_CursorBlink", f_444d33, cursor_world, 10},
    {"Menu_CursorRedraw", f_444dc5, cursor_world, 10},
    {"Menu_SliderDraw", f_44535c, in_slider, 10},
    {"Menu_RevealLoop", f_445aca, in_reveal_loop, 5},
    {"Menu_PromptLoop", f_445b4b, in_prompt_loop, 5},
    {"Menu_TimedLoop", f_445bf1, in_timed_loop, 5},
    {"Menu_OptionLoop", f_445c73, in_option_loop, 30},
    {"Menu_NameLoop", f_444b5f, in_name_loop, 5},
    {"Menu_KeyLoop", f_44590c, in_key_loop, 5},
    {"Core_Cmd09_Menu", f_4443ae, in_menu, 1},
    {"Core_Cmd22_MenuSetUp", f_44607a, in_menu_setup, 1},
    {"Core_Cmd15_Ending", f_446195, in_ending, 1},
    {"Core_Cmd07_Init", f_408ceb, in_init, 1},
    {"Core_Level1Setup", f_409067, in_level_setup, 1},
    {"Core_Level2Setup", f_409f77, in_level_setup, 1},
    {"Core_Level3Setup", f_40a306, in_level_setup, 1},
    {"Core_Level4Setup", f_40a5db, in_level_setup, 1},
    {"Core_Level5Setup", f_40a919, in_level_setup, 1},
    {"Core_Level6Setup", f_40ab7c, in_level_setup, 1},
    {"Core_SetRecordFields", f_430874, in_set_record_fields, 10},
    {"Input_KeyboardP1_Layout2", f_416ba8, in_bind_keys, 10},
    {"Input_KeyboardP1_Layout3", f_416baf, in_bind_keys, 10},
    {"Input_KeyboardP1_Layout4", f_416bb6, in_bind_keys, 10},
    {"Input_KeyboardP2_Layout1", f_416bff, in_bind_keys, 10},
    {"Input_KeyboardP2_Layout3", f_416c0d, in_bind_keys, 10},
    {"Input_KeyboardP2_Layout4", f_416c14, in_bind_keys, 10},
    {"Core_InsertRank", f_444a7c, in_insert_rank, 100},
    {"Core_AddEntry8", f_4137f4, in_cue, 50},
    {"Core_PrefaultMemory", f_408ef2, in_prefault, 2},
    {"Core_PlayerDistance", f_41b494, in_player_distance, 50},
    {"Enemy_SpawnBullets", f_41b563, in_spawn_bullets, 50},
    {"Sound_PlayFromList", f_44705b, in_sound_list, 50},
    {"Sound_StopPicked", f_4470f4, in_sound_stop, 10},
    {"Sound_Step", f_446ec8, in_sound_step, 200},
    {"Keys_Read", f_40b7e4, in_keys, 50},
    {"Sound_Play03", f_4471ce, in_sound_helper, 10},
    {"Sound_Play2CAt", f_4471f8, in_sound_helper, 10},
    {"Sound_Play04", f_447222, in_sound_helper, 10},
    {"Sound_Play08", f_4472c6, in_sound_helper, 10},
    {"Sound_Play07HoldOff", f_4472f0, in_sound_helper, 10},
    {"Sound_Play0B", f_447379, in_sound_helper, 10},
    {"Sound_Play09", f_4473a3, in_sound_helper, 10},
    {"Sound_Play1F", f_4474b3, in_sound_helper, 10},
    {"Sound_Play28To2A", f_4475c1, in_sound_helper, 10},
    {"Sound_Play0E", f_447670, in_sound_helper, 10},
    {"Sound_Play12", f_44779f, in_sound_helper, 10},
    {"Sound_Play49", f_447841, in_sound_helper, 10},
    {"Sound_Play4A", f_44786b, in_sound_helper, 10},
    {"Sound_Play4B", f_447895, in_sound_helper, 10},
    {"Sound_Play3B", f_4479e1, in_sound_helper, 10},
    {"Sound_Play40", f_447b34, in_sound_helper, 10},
    {"Sound_Play41", f_447b5e, in_sound_helper, 10},
    {"Sound_Play46", f_447bb6, in_sound_helper, 10},
    {"Sound_Play48", f_447d17, in_sound_helper, 10},
    {"Sound_Play01", f_447d3b, in_sound_helper, 10},
    {"Sound_Play02", f_447d5f, in_sound_helper, 10},
    {"Sound_Play00", f_447d83, in_sound_helper, 10},
    {"Sound_PlayEdx", f_447104, in_sound_edx, 10},
    {"Sound_StartSequence", f_44781d, in_sound_sequence, 20},
    {"Core_PollJoy01", f_416c81, in_regs, 2},
    {"Core_PollJoy10", f_416ca5, in_regs, 2},
    {"Core_PollJoy11", f_416cc9, in_regs, 2},
    {"Ship8_Fire1", f_4184aa, in_regs, 2},
    {"Ship8_Fire2", f_418518, in_regs, 2},
    {"Core_Ret440000", f_440000, in_regs, 2},
    {"Satellites_PlaceP1", f_41aec5, in_satellite_place, 10},
    {"Satellites_PlaceP2", f_41aee4, in_satellite_place, 10},
    {"Core_StepEntriesA", f_419446, in_step_entries_a, 50},
    {"Core_StepTimerPairs", f_414a91, in_timer_pairs, 50},
    {"Core_LookupSigned", f_41b740, in_lookup_signed, 50},
    {"Core_CopyRows", f_409818, in_copy_rows, 20},
    {"Core_StartObject28", f_41bea9, in_start_object28, 20},
    {"Math_RotateVertices", f_4431db, in_rotate, 20},
    {"Math_RotateVerticesScaled", f_44334b, in_rotate, 20},
    {"Core_AddVectors", f_4435ec, in_add_vectors, 20},
    {"Core_NormaliseVectors", f_443554, in_normalise, 20},
    {"Core_StepAngles", f_44359c, in_step_angles, 20},
    {"Core_SortDescending", f_4438bc, in_sort, 20},
    {"Core_PickNearerPlayer", f_4422d6, in_pick_nearer, 50},
    {"Core_FindFreeSlot200", f_41c033, in_slot200, 50},
    {"Core_FindFreeSlot30", f_41cb30, in_slot30, 50},
    {"Core_FindFreeSlot100", f_41c27d, in_slot100, 50},
    {"Core_FindFreeSlot50", f_41c49a, in_slot50, 50},
    {"Core_FindFreeSlot25", f_41c9b2, in_slot25, 50},
    {"Core_FindFreeSlot10", f_41cdb2, in_slot10, 50},
    {"Core_FindFreeSlot50b", f_41cf17, in_slot50b, 50},
    {"Core_AddPhaseEntry", f_41b944, in_phase_entry, 50},
    {"Core_FillRandomPairs", f_41cd6f, in_random_fill, 50},
    {"Core_FillRandomFlags", f_41cae3, in_random_fill, 50},
    {"Palette_StartFade", f_4135ba, in_palette_fade, 20},
    {"Render_TextureAffine", f_442ecc, in_texture, 25},
    {"Math_AngleToTable", f_442f91, in_angle, 50},
    {"Enemy1_Step", f_424512, in_enemy1, 25},
    {"Enemy6_Step", f_425403, in_enemy6, 50},
    {"Enemy8_Step", f_4259eb, in_enemy8, 25},
    {"Enemy9_Step", f_42622b, in_enemy9, 25},
    {"Class10_Step", f_4264e0, in_class10, 50},
    {"Boss4_Step", f_42f457, in_boss4, 50},
    {"Boss5_Step", f_42fd83, in_boss5, 25},
    {"Boss45_Draw", f_4267c3, in_boss45, 100},
    {"BigEnemies_Step", f_4267ce, in_big_enemies, 100},
    {"Boss2_Step", f_4274f3, in_boss2, 150},
    {"Boss2_Wreck", f_42753e, in_boss2_wreck, 50},
    {"Boss3_Step", f_42bee4, in_boss3, 150},
    {"Boss3_Wreck", f_42bf36, in_boss3_wreck, 50},
    {"Capsules_Step", f_4234a8, in_capsules, 200},
    {"Hud_Draw", f_414fe7, in_hud, 100},
    {"Bonus_Draw", f_415ed2, in_bonuses, 100},
    {"Capsule_Markers", f_415b76, in_markers, 100},
    {"Pieces_Draw2", f_41bf08, in_pieces, 50},
    {"Pieces_Draw01", f_41bf44, in_pieces, 50},
    {"Flashes_Draw", f_41c150, in_flashes, 50},
    {"Models_Draw", f_41c29c, in_models, 50},
    {"Discs_Draw2", f_41c4b9, in_discs, 50},
    {"Discs_Draw01", f_41c4f1, in_discs, 50},
    {"Glows_Draw", f_41c672, in_glows, 50},
    {"Debris_Draw2", f_41c790, in_debris, 50},
    {"Debris_Draw01", f_41c7cd, in_debris, 50},
    {"Puffs_Draw2", f_41c9d9, in_puffs, 50},
    {"Puffs_Draw01", f_41ca13, in_puffs, 50},
    {"Rings_Draw2", f_41cbe0, in_rings, 50},
    {"Rings_Draw01", f_41cc20, in_rings, 50},
    {"Textures_Draw", f_41cddc, in_textures, 50},
    {"ScriptObjects_Step", f_4227ee, in_script_objects, 200},
    {"EnemyShots_Step", f_41b37e, in_enemy_shots, 200},
    {"PlayerShots_Step", f_418593, in_player_shots, 200},
    {"Armoured_Step", f_423d46, in_armoured_step, 200},
    {"Palette_Step", f_413562, in_palette, 200},
    {"FinalBoss_Step", f_43060a, in_final_boss, 100},
    {"Player_Move", f_4162a4, in_player_move, 50},
    {"Player_ShipState", f_414884, in_ship_state, 50},
    {"Player_DrawShips", f_4174fd, in_draw_ships, 25},
    {"Player_Weapons", f_4183ee, in_weapons, 25},
    {"Player_DrawBeams", f_41897e, in_beams, 25},
    {"Player1_Contacts", f_4328ef, in_contacts, 100},
    {"Player2_Contacts", f_432974, in_contacts, 100},
    {"Movers_Step", f_413f32, in_movers, 25},
    {"Shots_VsEnemyShots", f_434c32, in_shots_shot, 50},
    {"Shots_VsHazards", f_434cc7, in_shots_hazard, 50},
    {"Shots_VsShapes", f_434d5c, in_shots_shape, 50},
    {"Shots_VsPickups", f_434df0, in_shots_pickup, 50},
    {"Shots_VsObjects1", f_434e68, in_shots_object1, 50},
    {"Shots_VsObjects2", f_434ee0, in_shots_object2, 50},
    {"Shots_VsObjects3", f_434f67, in_shots_object3, 50},
    {"Shots_VsObjects4", f_434fec, in_shots_object4, 50},
    {"Shots_VsArmoured", f_435071, in_shots_armoured, 50},
    {"Shots_VsEnemy1", f_4350f4, in_shots_enemy1, 50},
    {"Shots_VsEnemy2", f_43514c, in_shots_enemy2, 50},
    {"Shots_VsEnemy3", f_4351ae, in_shots_enemy3, 50},
    {"Shots_VsEnemy4", f_435210, in_shots_enemy4, 50},
    {"Shots_VsEnemy5", f_435268, in_shots_enemy5, 50},
    {"Shots_VsEnemy6", f_4354e9, in_shots_enemy6, 50},
    {"Shots_VsEnemy7", f_435544, in_shots_enemy7, 50},
    {"Shots_VsEnemy8", f_43559c, in_shots_enemy8, 50},
    {"Shots_VsEnemy9", f_435b7e, in_shots_enemy9, 50},
    {"Shots_VsClass10", f_435bd6, in_shots_class10, 50},
    {"Shots_VsBigEnemies", f_4352c7, in_shots_big, 50},
    {"Shots_VsBoss2", f_4355f7, in_shots_boss, 50},
    {"Shots_VsBoss3", f_4357e6, in_shots_boss, 50},
    {"Shots_VsBoss4", f_4359e7, in_shots_boss, 50},
    {"Shots_VsBoss5", f_435a42, in_shots_boss, 50},
    {"Shots_VsFinalBoss", f_435a81, in_shots_final, 50},
    {"Blasts_Burst", f_436399, in_blasts, 200},
    {"KillAll", f_4241f2, in_kill_all, 50},
    {"Ship0_Fire1", f_418471, in_fire, 10},
    {"Ship0_Fire2", f_4184df, in_fire, 10},
    {"Ship1_Fire1", f_41847c, in_fire, 10},
    {"Ship1_Fire2", f_4184ea, in_fire, 10},
    {"Ship2_Fire1", f_418482, in_fire, 10},
    {"Ship2_Fire2", f_4184f0, in_fire, 10},
    {"Ship3_Fire1", f_41848d, in_fire, 10},
    {"Ship3_Fire2", f_4184fb, in_fire, 10},
    {"Ship5_Fire1", f_418493, in_fire, 10},
    {"Ship5_Fire2", f_418501, in_fire, 10},
    {"Ship6_Fire1", f_418499, in_fire, 10},
    {"Ship6_Fire2", f_418507, in_fire, 10},
    {"Ship7_Fire1", f_4184a4, in_fire, 10},
    {"Ship7_Fire2", f_418512, in_fire, 10},
    {"Ship9_Fire1", f_4184ab, in_fire, 10},
    {"Ship9_Fire2", f_418519, in_fire, 10},
    {"Script_Run", f_41f109, in_script, 200},
};

static bool listed(const char *list, const char *name)
{
    if (strcmp(list, "all") == 0) return true;
    const size_t n = strlen(name);
    for (const char *p = list; (p = strstr(p, name)) != NULL; p += n)
        if ((p == list || p[-1] == ',') && (p[n] == ',' || p[n] == 0)) return true;
    return false;
}

/* One call as from the core: a return address on the emulated stack. */
static void call(const target *t)
{
    const uint32_t ret = 0xF022F022u, esp0 = VA_STACK_TOP - 0x1000;
    WR_REG(R_ESP, 4, esp0 - 4);
    wr32(esp0 - 4, ret);
    cpu.ret_addr = 0;
    t->fn();
    if (cpu.ret_addr != ret || ESP != esp0) {
        fprintf(stderr, "fuzz: %s returned badly (ret %08x, esp %08x)\n", t->name, cpu.ret_addr, ESP);
        exit(1);
    }
}

int fuzz_run(const char *list)
{
    const char *s = getenv("ASTRO_FUZZ_SEED"), *it = getenv("ASTRO_FUZZ_ITER");
    rng = 0x9e3779b97f4a7c15ull ^ (s ? strtoull(s, NULL, 0) : 1);
    if (!rng) rng = 1;
    const unsigned long iter = it ? strtoul(it, NULL, 0) : 2000;
    unsigned done = 0;
    memcpy(data_at_start, &mem[DATA_LO], sizeof data_at_start);
    for (size_t i = 0; i < sizeof k_targets / sizeof k_targets[0]; i++) {
        const target *t = &k_targets[i];
        if (!listed(list, t->name)) continue;
        const unsigned long n = iter * t->weight / 100 ? iter * t->weight / 100 : 1;
        for (unsigned long k = 0; k < n; k++) {
            rand_regs();
            input_fuzz_keys = NULL;                 /* (Keys_Read sets its own) */
#ifdef RT_DIFF
            rt_diff_shell_probe = NULL;             /* (the menu command's sets its own) */
#endif
            input_fuzz_next = NULL;
            t->setup();
            call(t);
        }
        if (data_put_back) memcpy(&mem[DATA_LO], data_at_start, sizeof data_at_start);
        data_put_back = false;
        printf("fuzz: %s: %lu calls\n", t->name, n);
        done++;
    }
    if (!done) {
        fprintf(stderr, "fuzz: no function matches \"%s\"\n", list);
        return 1;
    }
    printf("fuzz: %u functions done\n", done);
    return 0;
}
