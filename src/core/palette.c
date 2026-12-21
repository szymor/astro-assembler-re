/*
 * The palette's frame step (stage C, docs/plan.md), in plain C: 0x413562.
 *
 *   0x413577  a fade (Palette_StartFade, 0x4135ba, sets it up): 720 words
 *             at 0x4be94e (8.8 fixed point) each step by their own word
 *             0x5a0 bytes on, rounded into the palette at 0x4bf48e; at its
 *             last step the palette pointer (0x4be944) becomes the fade's
 *             target (0x4be948)
 *   0x413849  the colour animations (Core_NextFrames, tables.c)
 *   0x41381c  every so many frames (0x4ba910) a flash cue (0x4ba90c)
 *   0x413616  the flashes and the conversion: the cue table (25 entries of
 *             8 bytes at 0x519c40, 0x4ba908 of them: a script pointer and a
 *             delay) adds signed offsets to red, green and blue, clamped to
 *             -0x3f..0x3f; a script steps 3 bytes a frame and ends at 0x7f.
 *             With any cues the palette goes through 0x4bf78e with the
 *             offsets added and clamped to 0..0x3f; then it is converted
 *             for the screen's depth (0x55c374).
 *
 * The 16-bit conversion runs on masks and rotations the game patches into
 * its own code for the screen's pixel format; the recompiler cannot run
 * those (the port's shell sets an 8-bit screen), and here, as in the
 * generated code, reaching it stops the program.
 */
#include "core.h"
#include "helpers.h"

#define G_PALETTE       0x4be944u   /* dword: the palette (768 bytes, 6-bit) */
#define G_FADE_TARGET   0x4be948u   /* dword: the fade's target palette */
#define G_FADE_LEFT     0x4be94cu   /* word: the fade's steps left */
#define G_FADE_VALUES   0x4be94eu   /* 720 words (8.8), then their steps */
#define G_FADED         0x4bf48eu   /* the faded palette */
#define G_FLASHED       0x4bf78eu   /* the palette with the flashes added */
#define G_CUE_COUNT     0x4ba908u   /* word */
#define G_CUES          0x519c38u   /* 8-byte entries from +8: script, delay */
#define G_FRAME         0x46ffa0u
#define G_SCREEN_BPP    0x55c374u
#define G_KEEP_ENTRIES  0x55c39cu   /* the 8-bit screen's palette as PALETTEENTRYs */

static void fade(void)
{
    if (!rd16(G_FADE_LEFT)) return;
    for (uint32_t i = 0; i < 0x2d0; i++) {
        const uint32_t at = G_FADE_VALUES + 2 * i;
        const uint16_t v = (uint16_t)(rd16(at) + rd16(at + 0x5a0));
        wr16(at, v);
        wr8(G_FADED + i, (uint8_t)((uint16_t)(v + 0x80) >> 8));
    }
    wr16(G_FADE_LEFT, (uint16_t)(rd16(G_FADE_LEFT) - 1));
    if (!rd16(G_FADE_LEFT)) wr32(G_PALETTE, rd32(G_FADE_TARGET));
}

static void timed_cue(void)
{
    const uint32_t every = rd32(0x4ba910u);
    if (every && rd32(G_FRAME) % every == 0) cue_add(rd32(0x4ba90cu), 0);
}

/* An offset clamped to -0x3f..0x3f: the first test signed with JLE, the
 * others with JL, as the original (the same result). */
static int8_t clamp_offset(int8_t v)
{
    if (v > 0x3f) v = 0x3f;
    if (v < -0x3f) v = -0x3f;
    return v;
}

/* A colour byte plus an offset: below 0 (the true sum) 0; above 0x3f as a
 * signed byte 0x3f (a sum past 0x7f stays as it wrapped). */
static uint8_t flashed(uint8_t c, int8_t off)
{
    const int32_t sum = (int8_t)c + off;
    if (sum < 0) return 0;
    const int8_t v = (int8_t)(uint8_t)sum;
    return v > 0x3f ? 0x3f : (uint8_t)v;
}

/* The flashes: the palette to convert (the palette itself without cues). */
static uint32_t flashes(void)
{
    uint16_t n = rd16(G_CUE_COUNT);
    const uint32_t palette = rd32(G_PALETTE);
    if (!n) return palette;
    int8_t red = 0, green = 0, blue = 0;
    uint32_t e = G_CUES;
    do {
        do e += 8; while (!rd32(e));
        if (rd32(e + 4)) {
            wr32(e + 4, rd32(e + 4) - 1);
        } else {
            const uint32_t s = rd32(e);
            if (rd8(s) == 0x7f) {
                wr32(e, 0);
                wr16(G_CUE_COUNT, (uint16_t)(rd16(G_CUE_COUNT) - 1));
            } else {
                red = clamp_offset((int8_t)(uint8_t)(red + rd8(s)));
                green = clamp_offset((int8_t)(uint8_t)(green + rd8(s + 1)));
                blue = clamp_offset((int8_t)(uint8_t)(blue + rd8(s + 2)));
                wr32(e, s + 3);
            }
        }
    } while (--n);
    for (uint32_t i = 0; i < 0x100; i++) {
        wr8(G_FLASHED + 3 * i, flashed(rd8(palette + 3 * i), red));
        wr8(G_FLASHED + 3 * i + 1, flashed(rd8(palette + 3 * i + 1), green));
        wr8(G_FLASHED + 3 * i + 2, flashed(rd8(palette + 3 * i + 2), blue));
    }
    return G_FLASHED;
}

/* The conversion for the screen (each colour read as a dword, 3 bytes on). */
static void convert(uint32_t from)
{
    const uint32_t bpp = rd32(G_SCREEN_BPP);
    if (bpp >= 0x18) {                              /* bytes at the channels' offsets */
        const uint32_t r = rd32(0x55c390u), g = rd32(0x55c394u), b = rd32(0x55c398u);
        for (uint32_t i = 0, to = 0x4bfe98u; i < 0x100; i++, to += 4, from += 3) {
            const uint32_t c = rd32(from) << 2;
            wr8(r + to, (uint8_t)c);
            wr8(g + to, (uint8_t)(c >> 8));
            wr8(b + to, (uint8_t)(c >> 16));
        }
    } else if (bpp >= 0x10) {
        rt_fail("instruction at 0x41373f has a runtime-patched encoding (not supported)", __FILE__, __LINE__);
    } else if (!rd32(G_KEEP_ENTRIES)) {
        wr32(0x4bfa90u, from);                      /* uploaded by command 14 */
    } else {
        const uint32_t flags = rd32(0x55c7f0u);
        for (uint32_t i = 0; i < 0x100; i++, from += 3)
            wr32(0x55c3f0u + 4 * i, ((rd32(from) << 2) & 0xffffffu) | flags);
    }
}

/* Palette_Step (0x413562). */
HAND_FN(413562)
{
    const entry_regs saved = entry_regs_save();
    fade();
    next_frames();
    timed_cue();
    convert(flashes());
    entry_regs_restore(&saved);
    x86_ret();
}
