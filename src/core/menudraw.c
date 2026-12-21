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
