/*
 * The players' shots drawn and the mega bomb (stage C, docs/plan.md), in
 * plain C: the frame's step 0x418593, and 0x423d46 (the armoured objects).
 *
 * 0x418593 draws each weapon's list (its routine, the list, its count):
 *
 *   0x4185bc  the second weapon's bombs  0x26 bytes from 0x51ddea (0x4b093c)
 *             the main gun's shots       0xc bytes from 0x51db34 (0x4b08e4), blended
 *   0x418673  ALPHA's shots              0x18 bytes from 0x51e058 (0x4b0a10)
 *   0x4186d4  the homing missiles        0x10 bytes from 0x51e4b0 (0x4b0bb0)
 *             ship 2's shots             0xc bytes from 0x51e3c4 (0x4b0aa0), blended
 *   0x4187a3  ship 3's shots             0xc bytes from 0x51e6f4 (0x4b0c60), blended
 *   0x4187fd  ship 5's beam              0xe bytes from 0x51ed82 (0x4b0c94)
 *   0x418861  the satellites             0x1a bytes from 0x51f0ca (0x4b0d80)
 *             ship 6's charge shots      0x24 bytes from 0x51ef10 (0x4b0ca8), blended
 *   0x418926  ship 7's waves             0xe bytes from 0x51f346 (0x4b0dc8)
 *
 * then runs the mega bombs (0x4191e1). A record is in use while its first
 * word (or dword) is not 0; the count says how many to find, and the
 * original counts it down in memory (0x46ffa4; ship 2's in 0x46ff3c, ship
 * 7's in a register). Positions are halved (or 16.16, or in 64ths) screen
 * coordinates; the pictures come from the game's tables, as offsets in the
 * arena.
 */
#include "core.h"
#include "deaths.h"
#include "helpers.h"
#include "render.h"

#define G_LEFT      0x46ffa4u   /* word: records still to find */
#define G_LEFT2     0x46ff3cu   /* word: ship 2's */
#define G_DRIFT_X   0x4b1f9au   /* word: the layer's drift, taken off some x */
#define G_DRIFT_Y   0x4b1f98u   /* word: added to the armoured objects' y */
#define G_KILLER    0x46ffe8u   /* dword: the player record the kills score for */

static uint16_t w(uint32_t e, uint32_t o) { return rd16(e + o); }
static uint16_t sar(uint16_t v, unsigned n) { return (uint16_t)((int16_t)v >> n); }
static uint32_t arena(void) { return rd32(G_ARENA_BASE); }

/* The next record in use after e: a non-zero first word (or dword); no
 * bound, as the original. */
static uint32_t next16(uint32_t e, uint32_t stride)
{
    do e += stride; while (!rd16(e));
    return e;
}
static uint32_t next32(uint32_t e, uint32_t stride)
{
    do e += stride; while (!rd32(e));
    return e;
}

/* The `count` records from `first`, counted down in memory at `left`. */
static void each(uint32_t count, uint32_t left, uint32_t first, uint32_t stride, bool wide, void (*draw)(uint32_t e))
{
    const uint16_t n = rd16(count);
    if (!n) return;
    wr16(left, n);
    uint32_t e = first;
    do {
        e = wide ? next32(e, stride) : next16(e, stride);
        draw(e);
        wr16(left, (uint16_t)(rd16(left) - 1));
    } while (rd16(left));
}

/* The second weapon's bombs: the picture list (+0x18) at the frame (+0x1e),
 * the size at +0xa, +0xc; y in 64ths. */
static void second_bomb(uint32_t e)
{
    const uint32_t data = rd32(rd32(e + 0x18) + rd32(e + 0x1e)) + arena();
    sprite_draw(data, sar(w(e, 2), 1), sar(w(e, 4), 6), w(e, 0xa), w(e, 0xc));
}
/* The main gun: the player's list (0x4b0904 by +8) at +4; y first. */
static void main_shot(uint32_t e)
{
    const uint32_t data = rd32(rd32(e + 4) + rd32(rd32(e + 8) + 0x4b0904u)) + arena();
    sprite_remap(8, data, sar(w(e, 2), 1), (uint16_t)((w(e, 0) >> 1) - 0x1c), 0x1e, 0x1c);
}
/* ALPHA's: 16.16 y and x; the picture +0x10 plus the frame's (0x4b0a90 by +0x12). */
static void ship1_shot(uint32_t e)
{
    const uint16_t y = (uint16_t)((uint16_t)((int32_t)rd32(e) >> 17) - 0x13);
    const uint16_t x = (uint16_t)((int32_t)rd32(e + 4) >> 17);
    const uint16_t picture = (uint16_t)(w(e, 0x10) + rd16(w(e, 0x12) + 0x4b0a90u));
    sprite_draw(picture + 0x1d47a5u + arena(), x, y, 0xb, 0x13);
}
/* A missile: its picture by its angle (+6), turned a little, 20 to a picture. */
static void missile(uint32_t e)
{
    uint16_t a = (uint16_t)(w(e, 6) + 0xa);
    if ((int16_t)a >= 0x2d0) a = (uint16_t)(a - 0x2d0);
    const uint32_t data = rd32((uint32_t)(a / 20u) * 4 + 0x4b0bd0u) + arena();
    sprite_draw(data, sar(w(e, 2), 6), sar(w(e, 4), 6), 0x16, 0x13);
}
static void ship2_shot(uint32_t e)
{
    const uint32_t data = rd32(rd32(e + 4) + 0x4b0ab0u) + arena();
    sprite_remap(8, data, sar(w(e, 2), 1), (uint16_t)((w(e, 0) >> 1) - 0x2b), 0x29, 0x2b);
}
static void ship3_shot(uint32_t e)
{
    const uint32_t data = rd32(rd32(e + 4) + 0x4b0c80u) + arena();
    sprite_remap(0, data, sar(w(e, 2), 1), (uint16_t)(sar(w(e, 0), 1) - 0x26), 0x27, 0x26);
}
/* Ship 5's beam: the picture by +4 + +6 (0x4b0c9c). */
static void ship5_beam(uint32_t e)
{
    const uint32_t data = rd16((uint16_t)(w(e, 4) + w(e, 6)) + 0x4b0c9cu) + 0x1d9aa3u + arena();
    sprite_draw(data, sar(w(e, 2), 1), (uint16_t)(sar(w(e, 0), 1) - 0x18), 0x10, 0x18);
}
/* A satellite (not one just launched, 0xbb8): the frame (+8) picks a word
 * of 0x4b0da4 into the low half of the frame's dword, as the original. */
static void satellite(uint32_t e)
{
    if (w(e, 0) == 0xbb8) return;
    const uint32_t frame = rd32(e + 8);
    const uint32_t data = ((frame & 0xffff0000u) | rd16(frame + 0x4b0da4u)) + 0x1dbed0u + arena();
    sprite_draw(data, (uint16_t)(sar(w(e, 0xc), 1) - 5), (uint16_t)(sar(w(e, 0xe), 1) - 4), 0x26, 0x1f);
}
/* Ship 6's charge shot: the picture +6, its size in the bytes +0xa, +0xb. */
static void ship6_shot(uint32_t e)
{
    sprite_remap(0, rd32(e + 6) + 0x1da2a3u + arena(), sar(w(e, 2), 1), sar(w(e, 4), 1), rd8(e + 0xa), rd8(e + 0xb));
}

/* Ship 7's waves, while above 10; counted in a register. */
static void ship7_waves(void)
{
    uint16_t n = rd16(0x4b0dc8u);
    if (!n) return;
    uint32_t e = 0x51f346u;
    do {
        e = next16(e, 0xe);
        if ((int16_t)w(e, 0) > 0xa) {
            const uint32_t data = rd32(rd32(e + 6) + 0x4b0dccu) + arena();
            sprite_draw(data, sar((uint16_t)(w(e, 2) - rd16(G_DRIFT_X)), 1), sar(w(e, 4), 1), 0xc, 0x10);
        }
    } while (--n);
}

/* A puff of the mega bomb's blast: a 0x5e-byte record (0x41c49a) at the bomb. */
static void puff(uint32_t s, uint16_t dir, uint16_t speed, uint32_t pictures, uint16_t x, uint16_t y)
{
    wr32(s, 0x32);
    wr16(s + 4, dir);
    wr16(s + 6, x);
    wr16(s + 8, y);
    wr32(s + 0xa, 0);
    wr32(s + 0xe, 0);
    wr16(s + 0x12, 0);
    wr16(s + 0x14, 0);
    wr16(s + 0x16, 0);
    wr16(s + 0x18, 0x10);
    wr16(s + 0x1a, 4);
    wr16(s + 0x1c, 0xc4);
    wr32(s + 0x1e, pictures);
    wr32(s + 0x22, 0x4abd2cu);
    wr32(s + 0x26, 0);
    wr32(s + 0x2a, 0);
    wr32(s + 0x2e, 0);
    wr32(s + 0x32, 0);
    wr32(s + 0x36, 7);
    wr32(s + 0x3a, 0);
    wr16(s + 0x3e, 0);
    wr16(s + 0x40, 0);
    wr16(s + 0x42, 0);
    wr16(s + 0x44, speed);
    wr16(s + 0x46, 0);
    wr16(s + 0x48, 0);
    wr16(s + 0x4a, 0xa);
    wr16(s + 0x4c, 0);
    wr16(s + 0x4e, 0x120);
    wr16(s + 0x50, 0);
    wr32(s + 0x52, 0);
    wr32(s + 0x56, 4);
    wr32(s + 0x5a, 0x2800000u);
    wr16(0x4abba8u, (uint16_t)(rd16(0x4abba8u) + 1));
}

/* The mega bombs (0x4191e1), 0xc bytes from 0x51f39c (0x4b0e98): the first
 * dword is the bomb's frame, from 1. From frame 8 on, everything is killed
 * every frame, for the player at +8. By frame, the table at 0x4b0e9c says
 * whether two puffs go up at the bomb (+4, +6), or that the bomb is over
 * (-1); the one at 0x4b0f70 picks a sound cue (0x4b103c). */
static void mega_bombs(void)
{
    const uint16_t n = rd16(0x4b0e98u);
    if (!n) return;
    wr16(G_LEFT, n);
    uint32_t e = 0x51f39cu;
    do {
        e = next32(e, 0xc);
        const uint32_t frame = rd32(e);
        if (frame >= 8) {
            wr32(G_KILLER, rd32(rd32(e + 8) + 0x46ffecu));
            core_call(f_4241f2, 0x419220u);
            kill_objects();
        }
        const uint32_t puffs = rd32(frame * 4 + 0x4b0e9cu);
        if (puffs == 0xffffffffu) {
            wr32(e, 0);
            wr16(0x4b0e98u, (uint16_t)(rd16(0x4b0e98u) - 1));
        } else {
            if (puffs) {
                const uint16_t x = w(e, 4), y = w(e, 6);
                uint32_t s = free_slot50();
                if (s) {
                    puff(s, 0, 0x20, 0x4abbacu, x, y);
                    s = free_slot50();
                    if (s) puff(s, 0xfffd, 0xffe0, 0x4abc6cu, x, y);
                }
            }
            const uint32_t cue = rd32(frame * 4 + 0x4b0f70u);
            if (cue) cue_add(rd32(cue + 0x4b103cu), 0);
            wr32(e, rd32(e) + 1);
        }
        wr16(G_LEFT, (uint16_t)(rd16(G_LEFT) - 1));
    } while (rd16(G_LEFT));
}

/* PlayerShots_Step (0x418593). */
HAND_FN(418593)
{
    const entry_regs saved = entry_regs_save();
    each(0x4b093cu, G_LEFT, 0x51ddeau, 0x26, false, second_bomb);
    each(0x4b08e4u, G_LEFT, 0x51db34u, 0xc, false, main_shot);
    each(0x4b0a10u, G_LEFT, 0x51e058u, 0x18, true, ship1_shot);
    each(0x4b0bb0u, G_LEFT, 0x51e4b0u, 0x10, false, missile);
    each(0x4b0aa0u, G_LEFT2, 0x51e3c4u, 0xc, false, ship2_shot);
    each(0x4b0c60u, G_LEFT, 0x51e6f4u, 0xc, false, ship3_shot);
    each(0x4b0c94u, G_LEFT, 0x51ed82u, 0xe, false, ship5_beam);
    each(0x4b0d80u, G_LEFT, 0x51f0cau, 0x1a, false, satellite);
    each(0x4b0ca8u, G_LEFT, 0x51ef10u, 0x24, false, ship6_shot);
    ship7_waves();
    mega_bombs();
    entry_regs_restore(&saved);
    x86_ret();
}

/* The armoured objects (0x423d51), 0x4c bytes from 0x52b224 (0x496eb8),
 * after the shots' pass on them: they scroll down with the layer (y in
 * 1/60 pixels); with bit 2 of the first word they follow a list of steps
 * (+0x46: a dword of x and y steps and a word of frames). Past the bottom
 * they end. The picture: +6 into the word list +0xa (when the sum is not
 * 0), that into the word list +0xe, plus +0x12; drawn as it is, or blended
 * through a colour table by +0x4a (8 and above); +6 counts down by 2. */
static void armoured(uint32_t e)
{
    wr16(e + 4, (uint16_t)(w(e, 4) + rd16(G_DRIFT_Y)));
    if (w(e, 0) & 4) {
        if (!w(e, 0x44)) {
            const uint32_t at = rd32(e + 0x46);
            wr32(e + 0x40, rd32(at));
            wr16(e + 0x44, rd16(at + 4));
            wr32(e + 0x46, at + 6);
        }
        wr16(e + 2, (uint16_t)(w(e, 2) + w(e, 0x40)));
        wr16(e + 4, (uint16_t)(w(e, 4) + w(e, 0x42)));
        wr16(e + 0x44, (uint16_t)(w(e, 0x44) - 1));
    }
    const uint16_t bottom = (uint16_t)((uint16_t)(0xc8 + w(e, 0x18)) * 0x3c);
    if ((int16_t)w(e, 4) >= (int16_t)bottom) {
        wr16(e, 0);
        wr16(0x496eb8u, (uint16_t)(rd16(0x496eb8u) - 1));
        return;
    }
    uint32_t data = w(e, 6) + rd32(e + 0xa);
    if (data) data = rd16(rd16(data) + rd32(e + 0xe));
    data += rd32(e + 0x12) + arena();
    const uint16_t y = (uint16_t)((int16_t)w(e, 4) / 0x3c - w(e, 0x18));
    const uint16_t x = sar((uint16_t)(sar(w(e, 2), 5) - rd16(G_DRIFT_X)), 1);
    const uint16_t select = w(e, 0x4a);
    if (select < 8) sprite_draw(data, x, y, w(e, 0x16), w(e, 0x18));
    else sprite_remap(select - 8u, data, x, y, w(e, 0x16), w(e, 0x18));
    if (w(e, 6)) wr16(e + 6, (uint16_t)(w(e, 6) - 2));
}

/* Armoured_Step (0x423d46). */
HAND_FN(423d46)
{
    const entry_regs saved = entry_regs_save();
    core_call(f_435071, 0x423d4bu);
    each(0x496eb8u, G_LEFT, 0x52b224u, 0x4c, false, armoured);
    entry_regs_restore(&saved);
    x86_ret();
}
