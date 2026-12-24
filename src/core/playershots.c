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

/* The second weapon's bombs: the picture list at the frame; y in 64ths. */
static void second_bomb(uint32_t e)
{
    const uint32_t data = rd32(GET(bomb_record, e, pictures) + GET(bomb_record, e, frame)) + arena();
    sprite_draw(data, sar(GET(bomb_record, e, x), 1), sar(GET(bomb_record, e, y), 6), GET(bomb_record, e, w), GET(bomb_record, e, h));
}
/* The main gun: the player's list (0x4b0904 by owner) at the frame. */
static void main_shot(uint32_t e)
{
    const uint32_t data = rd32(GET(shot_record, e, frame) + rd32(GET(shot_record, e, owner) + 0x4b0904u)) + arena();
    sprite_remap(8, data, sar(GET(shot_record, e, x), 1), (uint16_t)((GET(shot_record, e, y) >> 1) - 0x1c), 0x1e, 0x1c);
}
/* ALPHA's: 16.16 y and x; the picture plus the frame's (0x4b0a90). */
static void ship1_shot(uint32_t e)
{
    const uint16_t y = (uint16_t)((uint16_t)((int32_t)GET(ship1_record, e, y) >> 17) - 0x13);
    const uint16_t x = (uint16_t)((int32_t)GET(ship1_record, e, x) >> 17);
    const uint16_t picture = (uint16_t)(GET(ship1_record, e, picture) + rd16(GET(ship1_record, e, frame) + 0x4b0a90u));
    sprite_draw(picture + 0x1d47a5u + arena(), x, y, 0xb, 0x13);
}
/* A missile: its picture by its angle, turned a little, 20 to a picture. */
static void missile(uint32_t e)
{
    uint16_t a = (uint16_t)(GET(missile_record, e, angle) + 0xa);
    if ((int16_t)a >= 0x2d0) a = (uint16_t)(a - 0x2d0);
    const uint32_t data = rd32((uint32_t)(a / 20u) * 4 + 0x4b0bd0u) + arena();
    sprite_draw(data, sar(GET(missile_record, e, x), 6), sar(GET(missile_record, e, y), 6), 0x16, 0x13);
}
static void ship2_shot(uint32_t e)
{
    const uint32_t data = rd32(GET(shot_record, e, frame) + 0x4b0ab0u) + arena();
    sprite_remap(8, data, sar(GET(shot_record, e, x), 1), (uint16_t)((GET(shot_record, e, y) >> 1) - 0x2b), 0x29, 0x2b);
}
static void ship3_shot(uint32_t e)
{
    const uint32_t data = rd32(GET(shot_record, e, frame) + 0x4b0c80u) + arena();
    sprite_remap(0, data, sar(GET(shot_record, e, x), 1), (uint16_t)(sar(GET(shot_record, e, y), 1) - 0x26), 0x27, 0x26);
}
/* Ship 5's beam: the picture by `start` + `flicker` (0x4b0c9c). */
static void ship5_beam(uint32_t e)
{
    const uint32_t data = rd16((uint16_t)(GET(beam_record, e, start) + GET(beam_record, e, flicker)) + 0x4b0c9cu) + 0x1d9aa3u + arena();
    sprite_draw(data, sar(GET(beam_record, e, x), 1), (uint16_t)(sar(GET(beam_record, e, y), 1) - 0x18), 0x10, 0x18);
}
/* A satellite (not one just launched, 0xbb8): the frame picks a word
 * of 0x4b0da4 into the low half of the frame's dword, as the original. */
static void satellite(uint32_t e)
{
    if (GET(satellite_record, e, life) == 0xbb8) return;
    const uint32_t frame = GET(satellite_record, e, frame);
    const uint32_t data = ((frame & 0xffff0000u) | rd16(frame + 0x4b0da4u)) + 0x1dbed0u + arena();
    sprite_draw(data, (uint16_t)(sar(GET(satellite_record, e, x), 1) - 5), (uint16_t)(sar(GET(satellite_record, e, y), 1) - 4), 0x26, 0x1f);
}
/* Ship 6's charge shot. */
static void ship6_shot(uint32_t e)
{
    sprite_remap(0, GET(charge_record, e, picture) + 0x1da2a3u + arena(), sar(GET(charge_record, e, x), 1),
                 sar(GET(charge_record, e, y), 1), GET(charge_record, e, w), GET(charge_record, e, h));
}

/* Ship 7's waves, while above 10; counted in a register. */
static void ship7_waves(void)
{
    uint16_t n = rd16(SHIP7_WAVES_COUNT);
    if (!n) return;
    uint32_t e = SHIP7_WAVES;
    do {
        e = next16(e, sizeof(wave_record));
        if ((int16_t)GET(wave_record, e, life) > 0xa) {
            const uint32_t data = rd32(GET(wave_record, e, frame) + 0x4b0dccu) + arena();
            sprite_draw(data, sar((uint16_t)(GET(wave_record, e, x) - rd16(G_DRIFT_X)), 1), sar(GET(wave_record, e, y), 1), 0xc, 0x10);
        }
    } while (--n);
}

/* A puff of the mega bomb's blast: a 0x5e-byte record (0x41c49a) at the bomb. */
static void puff(uint32_t s, uint16_t dir, uint16_t speed, uint32_t pictures, uint16_t x, uint16_t y)
{
    SET(flying_model, s, life, 0x32);
    SET(flying_model, s, age, dir);
    SET(flying_model, s, x, x);
    SET(flying_model, s, y, y);
    SET(flying_model, s, at_x, 0);
    SET(flying_model, s, at_y, 0);
    SET(flying_model, s, dx, 0);
    SET(flying_model, s, dy, 0);
    SET(flying_model, s, layer, 0);
    SET(flying_model, s, vertices, 0x10);
    SET(flying_model, s, faces, 4);
    SET(flying_model, s, last, 0xc4);
    SET(flying_model, s, points, pictures);
    SET(flying_model, s, models, 0x4abd2cu);
    SET(flying_model, s, pos[0], 0);
    SET(flying_model, s, pos[1], 0);
    SET(flying_model, s, pos[2], 0);
    SET(flying_model, s, speed[0], 0);
    SET(flying_model, s, speed[1], 7);
    SET(flying_model, s, speed[2], 0);
    SET(flying_model, s, spin[0].angle, 0);
    SET(flying_model, s, spin[0].step, 0);
    SET(flying_model, s, spin[1].angle, 0);
    SET(flying_model, s, spin[1].step, speed);
    SET(flying_model, s, spin[2].angle, 0);
    SET(flying_model, s, spin[2].step, 0);
    SET(flying_model, s, copies, 0xa);
    SET(flying_model, s, trail_steps[0], 0);
    SET(flying_model, s, trail_steps[1], 0x120);
    SET(flying_model, s, trail_steps[2], 0);
    SET(flying_model, s, model, 0);
    SET(flying_model, s, model_step, 4);
    SET(flying_model, s, distance, 0x2800000u);
    wr16(MODELS_COUNT, (uint16_t)(rd16(MODELS_COUNT) + 1));
}

/* The mega bombs (0x4191e1), 0xc bytes from 0x51f39c (0x4b0e98): the first
 * dword is the bomb's frame, from 1. From frame 8 on, everything is killed
 * every frame, for its owner. By frame, the table at 0x4b0e9c says
 * whether two puffs go up at the bomb, or that the bomb is over
 * (-1); the one at 0x4b0f70 picks a sound cue (0x4b103c). */
static void mega_bombs(void)
{
    const uint16_t n = rd16(MEGABOMBS_COUNT);
    if (!n) return;
    wr16(G_LEFT, n);
    uint32_t e = MEGABOMBS;
    do {
        e = next32(e, sizeof(megabomb_record));
        const uint32_t frame = GET(megabomb_record, e, frame);
        if (frame >= 8) {
            wr32(G_KILLER, rd32(GET(megabomb_record, e, owner) + 0x46ffecu));
            core_call(f_4241f2, 0x419220u);
            kill_objects();
        }
        const uint32_t puffs = rd32(frame * 4 + 0x4b0e9cu);
        if (puffs == 0xffffffffu) {
            SET(megabomb_record, e, frame, 0);
            wr16(MEGABOMBS_COUNT, (uint16_t)(rd16(MEGABOMBS_COUNT) - 1));
        } else {
            if (puffs) {
                const uint16_t x = GET(megabomb_record, e, x), y = GET(megabomb_record, e, y);
                uint32_t s = free_slot50();
                if (s) {
                    puff(s, 0, 0x20, 0x4abbacu, x, y);
                    s = free_slot50();
                    if (s) puff(s, 0xfffd, 0xffe0, 0x4abc6cu, x, y);
                }
            }
            const uint32_t cue = rd32(frame * 4 + 0x4b0f70u);
            if (cue) cue_add(rd32(cue + 0x4b103cu), 0);
            SET(megabomb_record, e, frame, GET(megabomb_record, e, frame) + 1);
        }
        wr16(G_LEFT, (uint16_t)(rd16(G_LEFT) - 1));
    } while (rd16(G_LEFT));
}

/* PlayerShots_Step (0x418593). */
HAND_FN(418593)
{
    const entry_regs saved = entry_regs_save();
    each(BOMBS_COUNT, G_LEFT, BOMBS, sizeof(bomb_record), false, second_bomb);
    each(GUN_SHOTS_COUNT, G_LEFT, GUN_SHOTS, sizeof(shot_record), false, main_shot);
    each(SHIP1_SHOTS_COUNT, G_LEFT, SHIP1_SHOTS, sizeof(ship1_record), true, ship1_shot);
    each(MISSILES_COUNT, G_LEFT, MISSILES, sizeof(missile_record), false, missile);
    each(SHIP2_SHOTS_COUNT, G_LEFT2, SHIP2_SHOTS, sizeof(shot_record), false, ship2_shot);
    each(SHIP3_SHOTS_COUNT, G_LEFT, SHIP3_SHOTS, sizeof(shot_record), false, ship3_shot);
    each(BEAMS_COUNT, G_LEFT, BEAMS, sizeof(beam_record), false, ship5_beam);
    each(SATELLITES_COUNT, G_LEFT, SATELLITES, sizeof(satellite_record), false, satellite);
    each(CHARGES_COUNT, G_LEFT, CHARGES, sizeof(charge_record), false, ship6_shot);
    ship7_waves();
    mega_bombs();
    entry_regs_restore(&saved);
    x86_ret();
}

/* The armoured objects (0x423d51), after the shots' pass on them: they scroll
 * down with the layer; with flag 4 they follow a list of steps. Past the
 * bottom they end. The picture: `flash` into the word list flash_pictures
 * (when the sum is not 0), that into the word list `pictures`, plus the
 * sprites; drawn as it is, or blended. */
static void armoured(uint32_t e)
{
    SET(armoured_record, e, y, (uint16_t)(GET(armoured_record, e, y) + rd16(G_DRIFT_Y)));
    if (GET(armoured_record, e, flags) & 4) {
        if (!GET(armoured_record, e, frames)) {
            const uint32_t at = GET(armoured_record, e, steps);
            wr32(AT(armoured_record, e, dx), rd32(at));
            SET(armoured_record, e, frames, rd16(at + 4));
            SET(armoured_record, e, steps, at + 6);
        }
        SET(armoured_record, e, x, (uint16_t)(GET(armoured_record, e, x) + GET(armoured_record, e, dx)));
        SET(armoured_record, e, y, (uint16_t)(GET(armoured_record, e, y) + GET(armoured_record, e, dy)));
        SET(armoured_record, e, frames, (uint16_t)(GET(armoured_record, e, frames) - 1));
    }
    const uint16_t bottom = (uint16_t)((uint16_t)(0xc8 + GET(armoured_record, e, h)) * 0x3c);
    if ((int16_t)GET(armoured_record, e, y) >= (int16_t)bottom) {
        SET(armoured_record, e, flags, 0);
        wr16(ARMOURED_COUNT, (uint16_t)(rd16(ARMOURED_COUNT) - 1));
        return;
    }
    uint32_t data = GET(armoured_record, e, flash) + GET(armoured_record, e, flash_pictures);
    if (data) data = rd16(rd16(data) + GET(armoured_record, e, pictures));
    data += GET(armoured_record, e, sprites) + arena();
    const uint16_t y = (uint16_t)((int16_t)GET(armoured_record, e, y) / 0x3c - GET(armoured_record, e, h));
    const uint16_t x = sar((uint16_t)(sar(GET(armoured_record, e, x), 5) - rd16(G_DRIFT_X)), 1);
    const uint16_t select = GET(armoured_record, e, blend);
    if (select < 8) sprite_draw(data, x, y, GET(armoured_record, e, w), GET(armoured_record, e, h));
    else sprite_remap(select - 8u, data, x, y, GET(armoured_record, e, w), GET(armoured_record, e, h));
    if (GET(armoured_record, e, flash)) SET(armoured_record, e, flash, (uint16_t)(GET(armoured_record, e, flash) - 2));
}

/* Armoured_Step (0x423d46). */
HAND_FN(423d46)
{
    const entry_regs saved = entry_regs_save();
    core_call(f_435071, 0x423d4bu);
    each(ARMOURED_COUNT, G_LEFT, ARMOURED, sizeof(armoured_record), false, armoured);
    entry_regs_restore(&saved);
    x86_ret();
}
