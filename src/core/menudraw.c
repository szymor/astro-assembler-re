/*
 * The menus' drawing primitives (the 640x480 true-colour menu mode): the
 * back buffer at 0x55b610 (0x55b5d8 bytes a pixel, 0x55b5dc a row; its
 * colour channels at the offsets 0x55b5e4, 0x55b5e8, 0x55b5ec), the screen
 * at 0x55c7fc (0x55c800 a row), the background picture at 0x50f2a4, the
 * dirty rectangles from 0x517c5c (0x14 bytes each, 0x517c6c counts them),
 * the font's glyph records at 0x5107bc (8 bytes from the character 0x20: the
 * picture, -1 none, and the advance) and its pictures from 0x556ac4.
 *
 * The generated menu code calls them, so they are register-exact: each is a
 * translation that leaves the registers and the flags as the original does.
 */
#include "core.h"

#define BPP      0x55b5d8u   /* dword: bytes a pixel */
#define PITCH    0x55b5dcu   /* dword: bytes a row of the back buffer */
#define BACK     0x55b610u   /* dword: the back buffer */
#define SCREEN   0x55c7fcu   /* dword: the screen */
#define SCR_PITCH 0x55c800u  /* dword: bytes a row of the screen */
#define PICTURE  0x50f2a4u   /* dword: the background picture (as the back buffer) */
#define GLYPHS   0x5107bcu   /* the glyph records (picture, advance), from ' ' */
#define FONT     0x556ac4u   /* dword: the font's pictures */
#define DIRTY    0x517c5cu   /* the dirty rectangles (state, x0, x1, y0, y1), from +0x14 */
#define DIRTY_N  0x517c6cu   /* dword: how many */

/* MOVSD / MOVSB of n bytes (REP with the count from SHR 2, then AND 3). */
static void copy_bytes(uint32_t *edi, uint32_t *esi, uint32_t n)
{
    copy_forward(*edi, *esi, n);
    *edi += n;
    *esi += n;
}

/* A byte plus v, saturated (ADD, JNC, MOV 0xff). */
static void add_sat(uint32_t at, uint8_t v)
{
    const unsigned s = rd8(at) + v;
    wr8(at, s > 0xff ? 0xff : (uint8_t)s);
}

/* 0x446da9: a glyph EAX pixels wide and ECX rows high, 3 bytes a pixel at
 * ESI, added (saturated) to the back buffer's three channels at (EDX, EBX).
 * The width also goes to 0x46ff5c. */
static void glyph_add(regs32 *r)
{
    const uint32_t bpp = rd32(BPP);
    const uint32_t ebx = r->ebx * rd32(PITCH);
    uint32_t edi = bpp * r->edx + ebx + rd32(BACK);
    uint32_t ebp = edi, edx = edi;
    edi += rd32(0x55b5e4u);
    ebp += rd32(0x55b5e8u);
    edx += rd32(0x55b5ecu);
    const uint32_t skip = neg32(sub32(bpp * r->eax, rd32(PITCH)));
    wr32(0x46ff5cu, r->eax);
    uint32_t rows = r->ecx, esi = r->esi, eax = r->eax;
    do {
        uint32_t cols = rd32(0x46ff5cu);
        do {
            eax = rd32(esi);
            esi += 3;
            add_sat(edx, (uint8_t)eax);
            add_sat(ebp, (uint8_t)(eax >> 8));
            eax = __builtin_bswap32(eax);
            add_sat(edi, (uint8_t)(eax >> 8));
            edx += bpp;
            ebp += bpp;
            edi += bpp;
        } while (--cols);
        edx += skip;
        ebp += skip;
        edi = add32(edi, skip);
        rows = dec32(rows);
    } while (rows);
    r->eax = eax; r->ebx = skip; r->ecx = 0; r->edx = edx; r->ebp = ebp; r->esi = esi; r->edi = edi;
}

/* 0x446d4e: the background picture's block at (0x46ff5c, 0x46ff64), 0x46ff60
 * pixels wide and 0x46ff68 rows high, copied to the back buffer. */
static void block_copy(regs32 *r)
{
    const uint32_t bpp = rd32(BPP), pitch = rd32(PITCH);
    uint32_t esi = pitch * rd32(0x46ff64u) + bpp * rd32(0x46ff5cu);
    uint32_t edi = esi + rd32(BACK);
    esi += rd32(PICTURE);
    const uint32_t width = bpp * rd32(0x46ff60u);
    const uint32_t skip = pitch - width;
    uint32_t rows = rd32(0x46ff68u);
    do {
        copy_bytes(&edi, &esi, width);
        esi += skip;
        edi = add32(edi, skip);
        rows = dec32(rows);
    } while (rows);
    r->eax = skip; r->ebx = width; r->ecx = 0; r->esi = esi; r->edi = edi;
}

/* 0x446cd7: lines of text at ESI (x, y, the characters, 0; -1 ends them),
 * in the colour 0x46ff6c picks (an offset into the font's pictures, from
 * 0x510998); each glyph through 0x446da9, 42 by 35. */
static void text_draw(regs32 *r)
{
    for (;;) {
        r->eax = rd32(r->esi);
        r->esi += 4;
        cmp32(r->eax, 0xffffffffu);
        if (flag(R_ZF)) return;
        wr32(0x46ff68u, r->eax);
        r->eax = rd32(r->esi);
        r->esi += 4;
        wr32(0x46ff60u, r->eax);
        r->ebx = rd32(0x46ff6cu);
        r->eax = rd32(r->ebx + 0x510998u);
        wr32(0x46ff64u, r->eax);
        for (;;) {
            r->eax = rd8(r->esi);
            r->esi++;
            if (!r->eax) break;
            const uint32_t esi = r->esi;
            r->eax -= 0x20;
            r->ebp = r->eax * 8 + GLYPHS;
            r->esi = rd32(r->ebp);
            if (r->esi != 0xffffffffu) {
                r->esi += rd32(0x46ff64u) + rd32(FONT);
                r->edx = rd32(0x46ff68u);
                r->ebx = rd32(0x46ff60u);
                r->eax = 0x2a;
                r->ecx = 0x23;
                const uint32_t ebp = r->ebp;
                glyph_add(r);
                r->ebp = ebp;
            }
            r->esi = esi;
            r->eax = rd32(r->ebp + 4);
            wr32(0x46ff68u, rd32(0x46ff68u) + r->eax);
        }
    }
}

#define REG_ENTRY(addr, worker)                                                \
    HAND_FN(addr)                                                              \
    {                                                                          \
        regs32 r = regs_load();                                                \
        worker(&r);                                                            \
        regs_store(&r);                                                        \
        x86_ret();                                                             \
    }
REG_ENTRY(446da9, glyph_add)
REG_ENTRY(446d4e, block_copy)
REG_ENTRY(446cd7, text_draw)

/* ---- the slide-in ------------------------------------------------------------------
 * A new picture (0x50f2ac, as the back buffer) slides in line by line, each
 * of the 480 lines from the left or the right (0x50f2bc: 8 bytes a line, the
 * position and the direction), led by a glow (0x50f2b0 pixels wide, its
 * ramps at 0x5101bc and 0x5104bc, 3 bytes a pixel) added to the picture. It
 * runs while 0x50f2a8 counts down; then the picture is the background. */
#define SLIDE_LEFT  0x50f2a8u  /* dword: frames left */
#define SLIDE_PIC   0x50f2acu  /* dword: the picture */
#define GLOW_W      0x50f2b0u  /* dword: the glow's width, pixels */
#define SLIDE_STEP  0x50f2b4u  /* dword: pixels a frame */
#define GLOW_TOP    0x50f2b8u  /* dword: the glow's brightest value, 16.16 */
#define LINES       0x50f2bcu  /* the lines: position (bytes), 0 from the left / 1 from the right */
#define LINE_AT     0x46ff9cu  /* dword: the line drawn */

/* 0x44688f: a run of ECX bytes of the picture at the line's EAX copied to
 * the screen (the screen's offset 0x46ff64 more). */
static void run_copy(regs32 *r)
{
    r->esi = rd32(PITCH) * rd32(LINE_AT) + r->eax + rd32(SLIDE_PIC);
    r->eax += rd32(0x46ff64u);
    r->edi = rd32(SCREEN) + r->eax;
    const uint32_t n = r->ecx;
    copy_bytes(&r->edi, &r->esi, n);
    test32(n, 3);
    r->ebx = n;
    r->ecx = 0;
}

/* 0x446831: the same run with the glow at ESI added (saturated) to it. */
static void glow_run(regs32 *r)
{
    const uint32_t bpp = rd32(BPP);
    uint32_t ebp = rd32(PITCH) * rd32(LINE_AT) + r->eax + rd32(SLIDE_PIC);
    r->eax += rd32(0x46ff64u);
    r->edi = rd32(SCREEN) + r->eax;
    uint32_t eax = r->eax;
    do {
        eax = rd32(r->esi);
        r->esi += 3;
        unsigned s = (eax & 0xff) + rd8(ebp);
        eax = (eax & 0xffffff00u) | (s > 0xff ? 0xff : s);
        wr8(r->edi, (uint8_t)eax);
        s = ((eax >> 8) & 0xff) + rd8(ebp + 1);
        eax = (eax & 0xffff00ffu) | (s > 0xff ? 0xff : s) << 8;
        wr8(r->edi + 1, (uint8_t)(eax >> 8));
        eax = __builtin_bswap32(eax);
        s = ((eax >> 8) & 0xff) + rd8(ebp + 2);
        eax = (eax & 0xffff00ffu) | (s > 0xff ? 0xff : s) << 8;
        wr8(r->edi + 2, (uint8_t)(eax >> 8));
        ebp += bpp;
        r->edi += bpp;
        r->ecx = sub32(r->ecx, bpp);
    } while (r->ecx);
    r->eax = eax;
}

/* 0x446608: the slide-in's start: the picture ESI (also copied to the back
 * buffer, 0x55b5e0 bytes), the lines' starts from EAX (16.16, EBX more each
 * line) off the side 0x46ff5c's bits pick (set: from the right), and the
 * glow's ramps up to EDX over its width. */
static void slide_start(regs32 *r)
{
    wr32(SLIDE_PIC, r->esi);
    r->edi = rd32(BACK);
    copy_bytes(&r->edi, &r->esi, rd32(0x55b5e0u) & ~3u);
    wr32(GLOW_TOP, r->edx);
    r->edi = LINES;
    const uint32_t bpp = rd32(BPP), sides = rd32(0x46ff5cu);
    for (r->ecx = 0; r->ecx != 0x1e0; r->ecx++) {
        r->edx = r->ecx & 0x1f;
        const uint32_t at = (uint32_t)((int32_t)r->eax >> 16) * bpp;
        if (sides >> r->edx & 1) {
            r->edx = at + rd32(PITCH);
            wr32(r->edi, r->edx);
            wr32(r->edi + 4, 0);
        } else {
            r->edx = at;
            wr32(r->edi, 0u - at);
            wr32(r->edi + 4, 1);
        }
        r->eax += r->ebx;
        r->edi += 8;
    }
    cmp32(r->ecx, 0x1e0);
    r->ecx = rd32(GLOW_W);
    r->esi = 0x5104bcu;
    r->ebp = 0x5101b9u + 3 * r->ecx;
    if (!r->ecx) rt_divide_error();
    r->eax = rd32(GLOW_TOP) / r->ecx;
    r->ebx = 0;
    do {
        r->edx = r->ebx >> 16;
        for (int i = 0; i < 3; i++) {
            wr8(r->esi + i, (uint8_t)r->edx);
            wr8(r->ebp + i, (uint8_t)r->edx);
        }
        r->ebx += r->eax;
        r->esi += 3;
        r->ebp = sub32(r->ebp, 3);
        r->ecx = dec32(r->ecx);
    } while (r->ecx);
}
REG_ENTRY(446608, slide_start)

/* 0x4466c3: a frame of the slide-in: each line moves on by 0x50f2b4 pixels,
 * its glow and the picture behind it are drawn on the screen, clipped to
 * the row; the last frame makes the picture the background. */
static void slide_step(regs32 *r)
{
    cmp32(rd32(SLIDE_LEFT), 0);
    if (flag(R_ZF)) return;
    wr32(SLIDE_LEFT, rd32(SLIDE_LEFT) - 1);
    if (!rd32(SLIDE_LEFT)) wr32(PICTURE, rd32(SLIDE_PIC));
    const uint32_t bpp = rd32(BPP);
    wr32(0x46ff5cu, bpp * rd32(SLIDE_STEP));
    wr32(0x46ff60u, bpp * rd32(GLOW_W));
    wr32(0x46ff64u, 0);
    r->ebp = LINES;
    wr32(LINE_AT, 0);
    do {
        r->eax = rd32(0x46ff5cu);
        const uint32_t glow = rd32(0x46ff60u), step = rd32(0x46ff5cu);
        if (!rd32(r->ebp + 4)) {                      /* from the right: the glow, then the picture after it */
            wr32(r->ebp, rd32(r->ebp) - r->eax);
            r->esi = 0x5101bcu;
            r->ecx = glow;
            r->eax = rd32(r->ebp);
            if ((int32_t)r->eax < (int32_t)rd32(PITCH)) {
                const int64_t end = (int64_t)(int32_t)r->eax + (int32_t)r->ecx;
                r->ebx = r->eax + r->ecx;
                if (end > 0) {
                    if ((int32_t)r->eax < 0) { r->esi -= r->eax; r->ecx += r->eax; r->eax = 0; }
                    const int64_t over = (int64_t)(int32_t)r->ebx - (int32_t)rd32(PITCH);
                    r->ebx -= rd32(PITCH);
                    if (over > 0) r->ecx -= r->ebx;
                    glow_run(r);
                }
            }
            r->ecx = step;
            r->eax = rd32(r->ebp) + glow;
            if ((int32_t)r->eax < (int32_t)rd32(PITCH)) {
                const int64_t end = (int64_t)(int32_t)r->eax + (int32_t)r->ecx;
                r->ebx = r->eax + r->ecx;
                if (end > 0) {
                    if ((int32_t)r->eax < 0) { r->ecx += r->eax; r->eax = 0; }
                    const int64_t over = (int64_t)(int32_t)r->ebx - (int32_t)rd32(PITCH);
                    r->ebx -= rd32(PITCH);
                    if (over > 0) r->ecx -= r->ebx;
                    run_copy(r);
                }
            }
        } else {                                      /* from the left: the glow behind its edge, the picture before it */
            wr32(r->ebp, rd32(r->ebp) + r->eax);
            r->esi = 0x5104bcu;
            r->ecx = glow;
            r->ebx = rd32(r->ebp);
            r->eax = r->ebx - r->ecx;
            if ((int32_t)r->eax < (int32_t)rd32(PITCH) && (int32_t)r->ebx > 0) {
                if ((int32_t)r->eax < 0) { r->esi -= r->eax; r->ecx += r->eax; r->eax = 0; }
                const int64_t over = (int64_t)(int32_t)r->ebx - (int32_t)rd32(PITCH);
                r->ebx -= rd32(PITCH);
                if (over > 0) r->ecx -= r->ebx;
                glow_run(r);
            }
            r->ecx = step;
            r->ebx = rd32(r->ebp) - glow;
            r->eax = r->ebx - r->ecx;
            if ((int32_t)r->eax < (int32_t)rd32(PITCH) && (int32_t)r->ebx > 0) {
                if ((int32_t)r->eax < 0) { r->ecx += r->eax; r->eax = 0; }
                const int64_t over = (int64_t)(int32_t)r->ebx - (int32_t)rd32(PITCH);
                r->ebx -= rd32(PITCH);
                if (over > 0) r->ecx -= r->ebx;
                run_copy(r);
            }
        }
        r->ebp += 8;
        r->eax = rd32(SCR_PITCH);
        wr32(0x46ff64u, rd32(0x46ff64u) + r->eax);
        wr32(LINE_AT, rd32(LINE_AT) + 1);
        cmp32(rd32(LINE_AT), 0x1e0);
    } while (!flag(R_ZF));
}
REG_ENTRY(4466c3, slide_step)

/* ---- the text layout and its reveal ------------------------------------------------
 * The lines at 0x5109d8 (0x1e8 bytes each: the characters, a delay, then 16
 * bytes a character: its state, x, y and glyph record), 0x5109d4 of them;
 * 0x5109d0 counts the frames the reveal has left. A character's state
 * counts down by 4 from 0x1c (0x1c: not yet; 0: shown), one character
 * reaching 0x18 at a time. */
#define TEXT_LINES 0x5109d8u
#define TEXT_N     0x5109d4u
#define TEXT_LEFT  0x5109d0u

/* 0x4468c1: the lines of text whose records the list at ESI points to
 * (x, y, the characters, 0; the list ends with 0) laid out, each line's
 * delay the characters before it, and the frames that takes, 5 more. */
static void text_layout(regs32 *r)
{
    r->edi = TEXT_LINES;
    wr32(TEXT_N, 0);
    wr32(TEXT_LEFT, 0);
    for (;;) {
        r->eax = rd32(r->esi);
        r->esi += 4;
        if (!r->eax) break;
        const uint32_t list = r->esi, line = r->edi;
        r->esi = r->eax;
        r->eax = rd32(TEXT_LEFT);
        r->edi += 4;
        wr32(r->edi, r->eax);
        r->edi += 4;
        wr32(0x46ff5cu, 0);
        r->ebx = rd32(r->esi);
        r->ecx = rd32(r->esi + 4);
        r->esi += 8;
        for (;;) {
            r->eax = rd8(r->esi++);
            if (!r->eax) break;
            r->eax = (r->eax - 0x20) * 8 + GLYPHS;
            wr32(r->edi, 0x1c);
            wr32(r->edi + 4, r->ebx);
            wr32(r->edi + 8, r->ecx);
            wr32(r->edi + 12, r->eax);
            r->edi += 16;
            r->ebx += rd32(r->eax + 4);
            wr32(0x46ff5cu, rd32(0x46ff5cu) + 1);
        }
        r->edi = line;
        r->esi = list;
        r->eax = rd32(0x46ff5cu);
        wr32(TEXT_LEFT, rd32(TEXT_LEFT) + r->eax);
        wr32(r->edi, r->eax);
        r->edi += 0x1e8;
        wr32(TEXT_N, rd32(TEXT_N) + 1);
    }
    wr32(r->edi, 0);
    wr32(TEXT_LEFT, add32(rd32(TEXT_LEFT), 5));
}
REG_ENTRY(4468c1, text_layout)

/* Core_AddEntry5 (0x446bc6, lists.c): the rectangle 0x517ec8.. as dirty. */
static void dirty_add(regs32 *r, uint32_t ret)
{
    regs_store(r);
    core_call(f_446bc6, ret);
    *r = regs_load();
}

/* 0x44695d: a frame of the reveal (none while the slide-in runs): in each
 * line past its delay, the background restored under its characters on the
 * way (from the first with a state 8..0x18 to the one at 0x18), their states
 * stepped, the characters on the way added to the back buffer and marked
 * dirty (the rectangle from the leftmost to the rightmost one's x). */
static void text_reveal(regs32 *r)
{
    cmp32(rd32(SLIDE_LEFT), 0);
    if (!flag(R_ZF)) return;
    cmp32(rd32(TEXT_LEFT), 0);
    if (flag(R_ZF)) return;
    wr32(TEXT_LEFT, rd32(TEXT_LEFT) - 1);
    r->ecx = rd32(TEXT_N);
    test32(r->ecx, r->ecx);
    if (!r->ecx) return;
    r->esi = TEXT_LINES;
    do {
        cmp32(rd32(r->esi), 0);
        if (flag(R_ZF)) goto next;
        if (rd32(r->esi + 4)) {
            wr32(r->esi + 4, rd32(r->esi + 4) - 1);
            goto next;
        }
        {
            const uint32_t n = r->ecx, line = r->esi;
            r->ecx = rd32(line);
            r->esi = line - 8;
            wr32(0x517ec8u, 0x280);
            wr32(0x517eccu, 0xffffffffu);
            wr32(0x517ed0u, 0x1e0);
            wr32(0x517ed4u, 0xffffffffu);
            for (;;) {                                /* the background under the characters on the way */
                if ((int32_t)--r->ecx < 0) goto states;
                r->esi += 0x10;
                r->eax = rd32(r->esi);
                if (r->eax < 8 || r->eax > 0x18) continue;
                break;
            }
            r->ebx = rd32(r->esi + 4);
            if (r->eax == 8) r->ebx += 9;
            wr32(0x46ff5cu, r->ebx);
            if (r->eax != 0x18) {
                for (;;) {
                    if ((int32_t)--r->ecx < 0) break;
                    r->esi += 0x10;
                    r->eax = rd32(r->esi);
                    if (r->eax == 0x18) break;
                }
            }
            r->ebx = rd32(r->esi + 4) + 0x2a - rd32(0x46ff5cu);
            wr32(0x46ff60u, r->ebx);
            r->eax = rd32(r->esi + 8);
            wr32(0x46ff64u, r->eax);
            wr32(0x46ff68u, 0x23);
            r->eax = rd32(0x46ff5cu);
            wr32(0x517ec8u, r->eax);
            r->eax += rd32(0x46ff60u);
            wr32(0x517eccu, r->eax);
            r->eax = rd32(0x46ff64u);
            wr32(0x517ed0u, r->eax);
            r->eax += rd32(0x46ff68u);
            wr32(0x517ed4u, r->eax);
            block_copy(r);
        states:
            r->esi = line;
            r->ecx = rd32(r->esi);
            r->esi -= 8;
            for (;;) {                                /* the states stepped, up to the one reaching 0x18 */
                if ((int32_t)--r->ecx < 0) break;
                r->esi += 0x10;
                if (!rd32(r->esi)) continue;
                wr32(r->esi, rd32(r->esi) - 4);
                if (rd32(r->esi) == 0x18) break;
            }
            r->esi = line;
            r->ecx = rd32(r->esi);
            r->esi += 8;
            do {                                      /* the characters on the way drawn */
                const uint32_t left = r->ecx;
                r->eax = rd32(r->esi);
                if (r->eax && r->eax != 0x1c) {
                    r->ebp = rd32(r->esi + 0xc);
                    r->ecx = rd32(r->ebp);
                    if (!(r->ecx & 0x80000000u)) {
                        r->eax += rd32(0x510994u);
                        r->ecx += rd32(r->eax) + rd32(FONT);
                        const uint32_t at = r->esi;
                        r->edx = rd32(at + 4);
                        r->ebx = rd32(at + 8);
                        if ((int32_t)r->edx < (int32_t)rd32(0x517ec8u)) wr32(0x517ec8u, r->edx);
                        if ((int32_t)r->edx > (int32_t)rd32(0x517eccu)) wr32(0x517eccu, r->edx);
                        wr32(0x517ed0u, r->ebx);
                        wr32(0x517ed4u, r->ebx + 0x23);
                        r->esi = r->ecx;
                        r->eax = 0x2a;
                        r->ecx = 0x23;
                        glyph_add(r);
                        r->esi = at;
                    }
                }
                r->esi += 0x10;
                r->ecx = left - 1;
            } while (r->ecx);
            if (rd32(0x517ed0u) != 0x1e0) dirty_add(r, 0x446b0du);
            r->esi = line;
            r->ecx = n;
        }
    next:
        r->esi = add32(r->esi, 0x1e8);
        r->ecx = dec32(r->ecx);
    } while (r->ecx);
}
REG_ENTRY(44695d, text_reveal)

/* 0x446b1d: the prompt (the text at 0x517c4c in colour 0xc) blinking every
 * 64 frames while 0x517c40 runs and no slide-in does: drawn, or its place
 * restored from the background; marked dirty either way. */
static void prompt_blink(regs32 *r)
{
    cmp32(rd32(0x517c40u), 0);
    if (flag(R_ZF)) return;
    cmp32(rd32(SLIDE_LEFT), 0);
    if (!flag(R_ZF)) return;
    wr32(0x517c40u, rd32(0x517c40u) + 1);
    test32(rd32(0x517c40u), 0x3f);
    if (!flag(R_ZF)) return;
    if (rd32(0x517c40u) & 0x40) {
        r->esi = 0x517c4cu;
        wr32(0x46ff6cu, 0xc);
        text_draw(r);
    } else {
        wr32(0x46ff5cu, 0x8b);
        wr32(0x46ff60u, 0x17c);
        wr32(0x46ff64u, 0x190);
        wr32(0x46ff68u, 0x23);
        block_copy(r);
    }
    wr32(0x517ec8u, 0x8b);
    wr32(0x517eccu, 0x207);
    wr32(0x517ed0u, 0x190);
    wr32(0x517ed4u, 0x1b3);
    dirty_add(r, 0x446bc5u);
}
REG_ENTRY(446b1d, prompt_blink)

/* 0x446bfc: a frame counted (0x50f2a0), the whole back buffer to the screen
 * if 0x446c99 is asked to, then each dirty rectangle (freed) copied to the
 * screen, and none left. */
HAND_FN(446bfc)
{
    wr32(0x50f2a0u, rd32(0x50f2a0u) + 1);
    core_call(f_446c99, 0x446c07u);
    regs32 r = regs_load();
    r.ecx = rd32(DIRTY_N);
    test32(r.ecx, r.ecx);
    if (r.ecx) {
        r.ebp = DIRTY;
        do {
            do r.ebp += 0x14; while (!rd32(r.ebp));
            const uint32_t e = r.ebp, n = r.ecx;
            wr32(e, 0);
            const uint32_t bpp = rd32(BPP), pitch = rd32(PITCH), spitch = rd32(SCR_PITCH);
            const uint32_t x0 = bpp * rd32(e + 4), width = bpp * rd32(e + 8) - x0;
            uint32_t rows = rd32(e + 0x10) - rd32(e + 0xc);
            uint32_t esi = pitch * rd32(e + 0xc) + x0 + rd32(BACK);
            uint32_t edi = spitch * rd32(e + 0xc) + x0 + rd32(SCREEN);
            const uint32_t skip = pitch - width, sskip = spitch - width;
            do {
                copy_bytes(&edi, &esi, width);
                esi += skip;
                edi = add32(edi, sskip);
                rows = dec32(rows);
            } while (rows);
            r.eax = skip; r.ebx = width; r.edx = 0; r.esi = esi; r.edi = edi;
            r.ebp = e;
            r.ecx = dec32(n);
        } while (r.ecx);
        wr32(DIRTY_N, 0);
    }
    regs_store(&r);
    x86_ret();
}

/* 0x446e32: the first key whose history (0x55cab0) is 1 (just pressed), -1
 * for none; a key found last of the 256 reads as none too, as REPNE SCASB
 * leaves ECX 0 there. */
HAND_FN(446e32)
{
    uint32_t edi = G_KEY_HISTORY, ecx = 0x100;
    do {
        const uint8_t b = rd8(edi++);
        ecx--;
        if (b == 1) break;
    } while (ecx);
    cmp32(ecx, 0);
    uint32_t eax = 0xffffffffu;
    if ((int32_t)ecx > 0) eax = sub32(edi, G_KEY_HISTORY + 1);
    WR_REG(R_EAX, 4, eax);
    x86_ret();
}

/* 0x446e5a: the hall of fame's eight lines (0x42 bytes each from 0x517f94)
 * from its table at 0x46f498 (three letters, the level, the score): the
 * letters, the level's digit 14 places on, the score's digits right to left
 * from 19 places further (spaces first to make 7, as the original does) and,
 * before them, the score's place: 0x1f9 less the digits' advances. */
HAND_FN(446e5a)
{
    uint32_t esi = 0x46f498u, edi = 0x517f94u, eax = EAX, edx = EDX, ebp = EBP, ecx = 8;
    do {
        const uint32_t line = edi;
        copy_forward(edi, esi, 3);
        edi += 3;
        esi += 3;
        edi += 0xe;
        eax = (eax & 0xffffff00u) | (uint8_t)(rd8(esi++) + 0x30);
        wr8(edi++, (uint8_t)eax);
        edi += 0x13;
        eax = rd32(esi);
        esi += 4;
        const uint32_t score = eax;
        uint32_t digits = 0;
        do {
            edx = eax % 10;
            eax /= 10;
            digits++;
        } while (eax);
        int32_t spaces = 7 - (int32_t)digits;
        while (spaces > 0) {
            wr8(edi--, 0x20);
            spaces--;
        }
        eax = score;
        ebp = 0;
        for (uint32_t n = digits; n; n--) {
            edx = eax % 10 + 0x30;
            eax /= 10;
            wr8(edi, (uint8_t)edx);
            edx -= 0x20;
            ebp += rd32(edx * 8 + 0x5107c0u);
            edi--;
        }
        ebp = 0x1f9 - ebp;
        wr32(edi - 7, ebp);
        edi = add32(line, 0x42);
        ecx = dec32(ecx);
    } while (ecx);
    WR_REG(R_EAX, 4, eax); WR_REG(R_EBX, 4, 10); WR_REG(R_ECX, 4, 0); WR_REG(R_EDX, 4, edx);
    WR_REG(R_EBP, 4, ebp); WR_REG(R_ESI, 4, esi); WR_REG(R_EDI, 4, edi);
    x86_ret();
}

/* ---- the option lists ---------------------------------------------------------------
 * A list of options: 0x515638 points to its lines of text (as 0x446cd7
 * draws them), 0x51563c to their boxes (x, width, y, height), 0x51562c is
 * the last option, 0x515630 the one picked, 0x51561c the last of those
 * shown, 0x515618 the first shown, 0x515620 the lines' height; 0x515624 and
 * 0x515628 the boxes' left and width when shown together. */
#define OPT_TEXTS  0x515638u
#define OPT_BOXES  0x51563cu
#define OPT_LAST   0x51562cu
#define OPT_PICKED 0x515630u
#define OPT_SHOWN  0x51561cu
#define OPT_FIRST  0x515618u
#define OPT_HEIGHT 0x515620u
#define OPT_LEFT   0x515624u
#define OPT_WIDTH  0x515628u

/* 0x445edc: the box whose y and height ESI points to (its x and width at
 * 0x46ff5c, 0x46ff60) marked dirty and its background restored. */
static void box_restore_yh(regs32 *r)
{
    r->eax = rd32(r->esi); r->esi += 4; wr32(0x46ff64u, r->eax);
    r->eax = rd32(r->esi); r->esi += 4; wr32(0x46ff68u, r->eax);
    r->eax = rd32(0x46ff5cu);
    wr32(0x517ec8u, r->eax);
    r->eax += rd32(0x46ff60u);
    wr32(0x517eccu, r->eax);
    r->eax = rd32(0x46ff64u);
    wr32(0x517ed0u, r->eax);
    r->eax += rd32(0x46ff68u);
    wr32(0x517ed4u, r->eax);
    dirty_add(r, 0x445f17u);
    block_copy(r);
}
/* 0x445ed0: the same, the box's x and width from ESI too. */
static void box_restore(regs32 *r)
{
    r->eax = rd32(r->esi); r->esi += 4; wr32(0x46ff5cu, r->eax);
    r->eax = rd32(r->esi); r->esi += 4; wr32(0x46ff60u, r->eax);
    box_restore_yh(r);
}
/* 0x445ec1: the picked option's box. */
static void picked_box_restore(regs32 *r)
{
    r->edx = rd32(OPT_PICKED);
    r->esi = rd32(rd32(OPT_BOXES) + 4 * r->edx);
    box_restore(r);
}
REG_ENTRY(445ed0, box_restore)
REG_ENTRY(445ec1, picked_box_restore)

/* 0x445f1d: the picked option's text in the next colour of the cycle (the
 * colours at 0x515640, the place in them at 0x515644 counting down by 4,
 * from 0x51564c again). */
static void picked_text_cycle(regs32 *r)
{
    r->ebp = rd32(0x515640u);
    r->ebx = rd32(0x515644u);
    r->eax = rd32(r->ebx + r->ebp);
    wr32(0x46ff6cu, r->eax);
    r->ebx = sub32(r->ebx, 4);
    if (flag(R_SF)) r->ebx = rd32(0x51564cu);
    wr32(0x515644u, r->ebx);
    r->edx = rd32(OPT_PICKED);
    r->esi = rd32(rd32(OPT_TEXTS) + 4 * r->edx);
    text_draw(r);
}
REG_ENTRY(445f1d, picked_text_cycle)

/* 0x445fea: every option's text and box moved down by EBX. */
static void options_move(regs32 *r)
{
    r->esi = rd32(OPT_TEXTS);
    r->edi = rd32(OPT_BOXES);
    r->ecx = rd32(OPT_LAST) + 1;
    do {
        r->ebp = rd32(r->esi);
        r->esi += 4;
        wr32(r->ebp + 4, rd32(r->ebp + 4) + r->ebx);
        r->ebp = rd32(r->edi);
        r->edi += 4;
        wr32(r->ebp + 8, add32(rd32(r->ebp + 8), r->ebx));
        r->ecx = dec32(r->ecx);
    } while (r->ecx);
}
REG_ENTRY(445fea, options_move)

/* 0x445fd7: the options moved back to where they were before scrolling. */
static void options_unscroll(regs32 *r)
{
    r->ebx = rd32(OPT_FIRST) * rd32(OPT_HEIGHT);
    options_move(r);
}
REG_ENTRY(445fd7, options_unscroll)

/* 0x445f57: the list scrolled so that the picked option is the last shown
 * (or not at all), the texts shown listed at 0x515650 (0 after them), and
 * the boxes' left and width when shown together (unsigned compares). */
static void options_scroll(regs32 *r)
{
    r->ebx = sub32(rd32(OPT_PICKED), rd32(OPT_SHOWN));
    if (flag(R_SF)) r->ebx = 0;
    wr32(OPT_FIRST, r->ebx);
    r->ebx = 0u - r->ebx * rd32(OPT_HEIGHT);
    options_move(r);
    r->esi = (rd32(OPT_FIRST) << 2) + rd32(OPT_TEXTS);
    r->edi = 0x515650u;
    copy_bytes(&r->edi, &r->esi, 4 * (rd32(OPT_SHOWN) + 1));
    r->ecx = 0;
    r->eax = 0;
    wr32(r->edi, 0);
    r->edi += 4;
    r->esi = rd32(OPT_BOXES);
    r->edx = 0;
    r->ebx = 0x280;
    r->ecx = rd32(OPT_LAST) + 1;
    do {
        r->edi = rd32(r->esi + 4 * r->edx);
        r->ebp = rd32(r->edi);
        if (r->ebx > r->ebp) r->ebx = r->ebp;
        r->ebp += rd32(r->edi + 4);
        if (r->eax < r->ebp) r->eax = r->ebp;
        r->edx++;
        r->ecx--;
    } while (r->ecx);
    r->eax = sub32(r->eax, r->ebx);
    wr32(OPT_LEFT, r->ebx);
    wr32(OPT_WIDTH, r->eax);
}
REG_ENTRY(445f57, options_scroll)

/* 0x446011: the shown options' boxes restored, at the boxes' common left and
 * width. */
static void shown_boxes_restore(regs32 *r)
{
    r->edx = rd32(OPT_FIRST);
    r->ecx = rd32(OPT_SHOWN) + 1;
    do {
        const uint32_t n = r->ecx, k = r->edx;
        r->esi = rd32(rd32(OPT_BOXES) + 4 * r->edx);
        r->eax = rd32(OPT_LEFT);
        wr32(0x46ff5cu, r->eax);
        r->eax = rd32(OPT_WIDTH);
        wr32(0x46ff60u, r->eax);
        r->esi += 8;
        box_restore_yh(r);
        r->edx = k + 1;
        r->ecx = dec32(n);
    } while (r->ecx);
}
REG_ENTRY(446011, shown_boxes_restore)

/* 0x44604c: the shown options' texts drawn in colour 8. */
static void shown_texts_draw(regs32 *r)
{
    r->edx = rd32(OPT_FIRST);
    r->ecx = rd32(OPT_SHOWN) + 1;
    wr32(0x46ff6cu, 8);
    do {
        const uint32_t n = r->ecx, k = r->edx;
        r->esi = rd32(rd32(OPT_TEXTS) + 4 * r->edx);
        text_draw(r);
        r->edx = k + 1;
        r->ecx = dec32(n);
    } while (r->ecx);
}
REG_ENTRY(44604c, shown_texts_draw)

/* 0x4455e0: 0x515858 from the code's table at 0x4455f4 by the setting at
 * 0x46f440 (1 or 2). */
HAND_FN(4455e0)
{
    const uint32_t eax = dec32(rd32(0x46f440u));
    const uint32_t v = code_rd32(eax * 4 + 0x4455f4u);
    wr32(0x515858u, v);
    WR_REG(R_EAX, 4, v);
    WR_REG(R_EDI, 4, 0x51585cu);
    x86_ret();
}

/* 0x4457db: 0x51593c from the code's table at 0x4457ee by the offset at
 * 0x51592c (no flags change). */
HAND_FN(4457db)
{
    const uint32_t edx = rd32(0x51592cu), v = code_rd32(edx + 0x4457eeu);
    wr32(0x51593cu, v);
    WR_REG(R_EAX, 4, v);
    WR_REG(R_EDX, 4, edx);
    WR_REG(R_EDI, 4, 0x515940u);
    x86_ret();
}

/* 0x444e39: a place in the name being typed (ESI) wrapped from one end to
 * the other (0x518215 to 0x51823d, 0x51823e to 0x518216). */
HAND_FN(444e39)
{
    uint32_t esi = ESI;
    cmp32(esi, 0x518215u);
    if (flag(R_ZF)) esi = 0x51823du;
    cmp32(esi, 0x51823eu);
    if (flag(R_ZF)) esi = 0x518216u;
    WR_REG(R_ESI, 4, esi);
    x86_ret();
}

/* The cursor's place (the text at 0x518208: x, y) marked dirty. */
static void cursor_dirty(regs32 *r, uint32_t ret)
{
    r->esi = 0x518208u;
    r->eax = rd32(r->esi);
    r->ebx = rd32(r->esi + 4);
    r->eax += 9;
    wr32(0x517ec8u, r->eax);
    r->eax += 0x1a;
    wr32(0x517eccu, r->eax);
    wr32(0x517ed0u, r->ebx);
    r->ebx += 0x23;
    wr32(0x517ed4u, r->ebx);
    dirty_add(r, ret);
}
/* The cursor's background restored. */
static void cursor_restore(regs32 *r)
{
    r->esi = 0x518208u;
    r->eax = rd32(r->esi);
    r->ebx = rd32(r->esi + 4);
    r->eax += 9;
    wr32(0x46ff5cu, r->eax);
    wr32(0x46ff60u, 0x1a);
    wr32(0x46ff64u, r->ebx);
    wr32(0x46ff68u, 0x23);
    block_copy(r);
}

/* 0x444d33: the cursor blinking every 8 frames (0x5181dc): drawn in colour
 * 0xc, or its background restored; marked dirty. */
static void cursor_blink(regs32 *r)
{
    test32(rd32(0x5181dcu), 7);
    if (!flag(R_ZF)) return;
    if (rd32(0x5181dcu) & 8) {
        r->esi = 0x518208u;
        wr32(0x46ff6cu, 0xc);
        text_draw(r);
    } else {
        cursor_restore(r);
    }
    cursor_dirty(r, 0x444dc4u);
}
REG_ENTRY(444d33, cursor_blink)

/* 0x444dc5: the cursor redrawn in colour 8 over its background. */
static void cursor_redraw(regs32 *r)
{
    cursor_restore(r);
    r->esi = 0x518208u;
    wr32(0x46ff6cu, 8);
    text_draw(r);
    cursor_dirty(r, 0x444e38u);
}
REG_ENTRY(444dc5, cursor_redraw)

/* 0x44535c: a slider at (EDX, EBX), 128 by 8: its background restored and
 * marked dirty, then the part EAX gives ((EAX * 128 + 0x8000) >> 16 pixels)
 * from the full bar's picture (0x5168c8), the rest from the empty one's
 * (0x515cc8), each through 0x446da9. */
static void slider_draw(regs32 *r)
{
    const regs32 saved = *r;
    wr32(0x46ff5cu, r->edx);
    wr32(0x46ff60u, 0x80);
    wr32(0x46ff64u, r->ebx);
    wr32(0x46ff68u, 8);
    block_copy(r);
    r->eax = rd32(0x46ff5cu);
    wr32(0x517ec8u, r->eax);
    r->eax += rd32(0x46ff60u);
    wr32(0x517eccu, r->eax);
    r->eax = rd32(0x46ff64u);
    wr32(0x517ed0u, r->eax);
    r->eax += rd32(0x46ff68u);
    wr32(0x517ed4u, r->eax);
    dirty_add(r, 0x4453b1u);
    *r = saved;
    r->eax = (r->eax * 0x80 + 0x8000) >> 16;
    if (r->eax) {
        const uint32_t edx = r->edx, ebx = r->ebx, eax = r->eax;
        r->ecx = 8;
        r->esi = 0x5168c8u;
        glyph_add(r);
        r->eax = eax; r->ebx = ebx; r->edx = edx;
        r->edx += r->eax;
    }
    r->eax = 0u - (r->eax - 0x80);
    test32(r->eax, r->eax);
    if (r->eax) {
        r->ecx = 8;
        r->esi = 0x515cc8u;
        glyph_add(r);
    }
}
REG_ENTRY(44535c, slider_draw)
