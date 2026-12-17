/*
 * The status display (stage C, docs/plan.md), in plain C: the HUD step
 * (0x414fe7: scores, lives, the weapon step cells, energy, the ship windows
 * of shipwindow.c and the texts of text.c), the bonuses shown where they
 * were earned (0x415ed2), and the markers that turn in over closed capsules
 * a player is lined up with (0x415b76).
 *
 * The small blinking things are records of 6 bytes: a word of frames left
 * and the picture it alternates with.
 */
#include "core.h"
#include "hud.h"
#include "render.h"

#define G_PLAYERS_SET    0x46f440u   /* dword: players the game was started with */
#define G_PLAYER_SET     0x46ffe4u   /* dword: the players still in the game (bit 0, 1) */
#define G_FRAME          0x46ffa0u
#define G_FRAME_BUFFER   0x55c7f4u
#define P1_SHOWN_ENERGY  0x47004du   /* byte: the energy shown */
#define G_DIGITS         0x4b20fcu   /* dwords: the small letters' pictures from '!' on, */
#define G_DIGIT_WIDTHS   0x4b21e6u   /* words: and their widths; '0' is the 15th */
#define G_WORK_X         0x46ff3cu   /* word: the energy cell's x */
#define G_WORK_CELLS     0x46ff5cu   /* dword: the weapon cells' pictures */
#define G_COUNT          0x46ffa4u   /* word: things left to do */

#define P1_LIFE_BLINKS   0x519d48u   /* five records, 0x20 bytes a player (dword: the other picture) */
#define P1_ENERGY_BLINKS 0x519d0au   /* words, 4 bytes a cell above 0x18, 0x20 bytes a player */
#define P1_CELL_BLINKS   0x519a38u   /* three records, 0x14 bytes a player: frames, a byte: per blink, */
#define CELL_PICTURES    0x1d325bu   /* (arena) and the picture's offset (word) */

#define G_BONUSES        0x4b203cu   /* word: bonuses shown */
#define BONUSES          0x51f436u   /* records of 0xa: frames left, picture, its half (0 or 4), x, y */
#define G_BONUS_PICTURES 0x4b2074u

static uint16_t pw(unsigned p, uint32_t f) { return rd16(player_field(p, f)); }
static uint8_t pb(unsigned p, uint32_t f) { return rd8(player_field(p, f)); }

/* ---- the status display (0x414fe7) -------------------------------------------------- */

static uint16_t digit_width(uint32_t d) { return rd16(G_DIGIT_WIDTHS + 2 * (d + 0xf)); }

/* 0x415ac7: a number whose last digit ends at `right`. */
static void number(uint32_t n, uint16_t right)
{
    do {
        const uint32_t d = n % 10;
        n /= 10;
        right = (uint16_t)(right - digit_width(d));
        sprite_remap(0, rd32(G_DIGITS + 4 * (d + 0xf)) + rd32(G_ARENA_BASE), right, 2, 0xe, 0xc);
    } while (n);
}

static void scores(void)
{
    uint32_t n = rd32(P1_SCORE);
    uint16_t right = 3;
    do right = (uint16_t)(right + digit_width(n % 10)); while (n /= 10);
    number(rd32(P1_SCORE), right);
    if (rd32(G_PLAYERS_SET) == 2) number(rd32(player_field(1, P1_SCORE)), 0x13a);
}

/* A small ship per life, five at most; a new one blinks. */
static void lives(unsigned p)
{
    const unsigned n = pb(p, P1_LIVES) < 5 ? pb(p, P1_LIVES) : 5;
    for (unsigned i = 0; i < n; i++) {
        const uint32_t e = P1_LIFE_BLINKS + 0x20 * p + 6 * i;
        uint32_t picture = rd32(G_ARENA_BASE) + (p ? 0x5220a : 0x52140);
        const uint16_t left = rd16(e);
        if (left) {
            wr16(e, (uint16_t)(left - 1));
            if (left % 8 == 0) wr32(e + 2, rd32(e + 2) ^ 0x65);
            picture += rd32(e + 2);
        }
        sprite_draw(picture, (uint16_t)(p ? 0x135 - 9 * i : 4 + 9 * i), 0xe, 8, 9);
    }
}

/* The cells of a weapon's steps, blinking for a while after a pickup. */
static void weapon_cells(unsigned p)
{
    const uint32_t pictures = rd32(G_ARENA_BASE) + CELL_PICTURES;
    const uint32_t to = rd32(G_FRAME_BUFFER) + (p ? 0x2073 : 0x1f44);
    wr32(G_WORK_CELLS, pictures);
    for (unsigned i = 0; i < 3; i++) {
        const uint32_t e = P1_CELL_BLINKS + 0x14 * p + 6 * i;
        if (!rd16(e)) return;
        const uint16_t left = (uint16_t)(rd16(e) - 1);
        wr16(e, left);
        const uint8_t period = rd8(e + 2);
        if (!period || left / period > 0xff) rt_divide_error();
        if (left % period == 0) wr16(e + 4, rd16(e + 4) ^ 0xc0);
        mask_rows(p ? to - 0xa * i : to + 0xa * i, pictures + rd16(e + 4), 8, 3, 4, 0x140, 0x18);
    }
}

/* The energy's cells, eight of each colour, up to the most there can be; the
 * empty ones above 24 are drawn by their own records. */
static void energy(unsigned p, uint32_t pictures, uint16_t x, uint16_t step, uint16_t w)
{
    uint32_t e = P1_ENERGY_BLINKS + 0x20 * p, i = 0;
    wr16(G_WORK_X, x);
    do {
        uint32_t kind = i >> 3 < 2 ? i >> 3 : 2;
        if ((uint8_t)i >= pb(p, P1_SHOWN_ENERGY)) {
            kind = 3;
            if ((uint8_t)i >= 0x18) {
                kind = (uint16_t)(kind + rd16(e));
                e += 4;
            }
        }
        const uint32_t data = rd32(pictures + 4 * kind) + rd32(G_ARENA_BASE);
        if (kind < 3) sprite_draw(data, rd16(G_WORK_X), 3, w, 5);
        else sprite_remap(0, data, rd16(G_WORK_X), 3, w, 5);
        wr16(G_WORK_X, (uint16_t)(rd16(G_WORK_X) + step));
        i++;
    } while ((uint8_t)i != pb(p, P1_ENERGY_MAX));
}

/* Hud_Draw (0x414fe7). */
HAND_FN(414fe7)
{
    const entry_regs saved = entry_regs_save();
    const bool two = rd32(G_PLAYERS_SET) == 2;
    scores();
    lives(0);
    if (two) lives(1);
    weapon_cells(0);
    weapon_cells(1);
    if (two) {
        energy(0, 0x4b1ff4, (uint16_t)(0x9b - 3 * pb(0, P1_ENERGY_MAX)), 3, 7);
        energy(1, 0x4b1ff4, 0xa1, 3, 7);
    } else {
        energy(0, 0x4b1fe0, 0x55, 6, 0xa);
    }
    for (unsigned p = 0; p < 2; p++)
        if (rd32(G_PLAYER_SET) & (1u << p)) ship_window_draw(p);
    text_letters();
    text_flying();
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- the bonuses shown (0x415ed2) ---------------------------------------------------- */

/* Bonus_Draw (0x415ed2): the bonuses count down, alternating between two
 * pictures every six frames. */
HAND_FN(415ed2)
{
    const entry_regs saved = entry_regs_save();
    uint32_t e = BONUSES;
    for (uint16_t n = rd16(G_BONUSES); n; n--) {
        do e += 0xa; while (!rd16(e));
        const uint16_t left = (uint16_t)(rd16(e) - 1);
        wr16(e, left);
        if (!left) {
            wr16(G_BONUSES, (uint16_t)(rd16(G_BONUSES) - 1));
            if (!rd16(G_BONUSES)) break;
        }
        if (left % 6 == 0) wr16(e + 4, rd16(e + 4) ^ 4);
    }
    e = BONUSES;
    for (uint16_t n = rd16(G_BONUSES); n; n--) {
        do e += 0xa; while (!rd16(e));
        const uint16_t picture = (uint16_t)(rd16(e + 2) + rd16(e + 4));
        sprite_draw(rd32(G_BONUS_PICTURES + picture) + rd32(G_ARENA_BASE), rd16(e + 6), rd16(e + 8), 0x1c, 8);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- the capsules' markers (0x415b76) ------------------------------------------------ */

/*
 * The records, ten of 0x30 bytes from 0x519a60 (0x4ba740 in use):
 *   +0 word in use, +2 x, +4 y (screen pixels), +6 dword its age, +a dword how
 *   far the model is, +e dword the word it watches (the capsule's state), +12
 *   the value that must have, +14, +18 dwords: where its x and y are, +1c,
 *   +1e words: what they are divided by, +20, +22 added to them, +24 the
 *   angles.
 */
#define G_MARKERS        0x4ba740u
#define MARKERS          0x519a30u
#define MARKERS_MAX      10
#define G_MARKER_TURNS   0x4ba744u   /* dwords: offsets in the angle sets at 0x4ba784, 16 to pick from */
#define G_MARKER_SETS    0x4ba784u
#define G_MARKER_MODEL   0x4ba7a8u   /* 16 vertices, then 4 faces (colour at +10 of each 0x14) */
#define G_MARKER_FACES   0x4ba868u
#define G_CAPSULES       0x471006u   /* word: capsules */
#define CAPSULES         0x51f3b8u   /* records of 8: state (1: closed), x, y x 0x3c, ... */
#define G_VERTICES       0x4b5d94u
#define G_PROJECTED      0x4b7504u
#define G_LENGTHS        0x4b7cd4u
#define G_FACE_VERTS     0x4b461cu
#define G_FACE_CENTRE    0x4b4618u

/* 0x415d1d: a player under the point (x, y). */
static bool lined_up(uint16_t x, uint16_t y)
{
    for (unsigned p = 0; p < 2; p++) {
        if (!(rd32(G_PLAYER_SET) & (1u << p))) continue;
        const int16_t px = (int16_t)(pw(p, P1_X) + 0x20), py = (int16_t)(pw(p, P1_Y) + 0x24);
        if ((int16_t)y <= py && px >= (int16_t)(x - 0x16) && px <= (int16_t)(x + 0x16)) return true;
    }
    return false;
}

/* 0x415db2: a marker for each closed capsule on the screen a player is lined
 * up with, unless it has one. */
static void new_markers(void)
{
    if (rd16(G_MARKERS) == MARKERS_MAX || !rd16(G_CAPSULES)) return;
    uint32_t c = CAPSULES;
    for (wr16(G_COUNT, rd16(G_CAPSULES)); rd16(G_COUNT); wr16(G_COUNT, (uint16_t)(rd16(G_COUNT) - 1))) {
        do c += 8; while (rd16(c) != 1);
        const int16_t y = (int16_t)rd16(c + 4);
        if (y < 0) continue;
        if (!lined_up((uint16_t)(rd16(c + 2) - rd16(G_SCROLL_X) + 0x1c), (uint16_t)(y / 0x1e - 0x19))) continue;
        if (rd16(G_MARKERS) == MARKERS_MAX) continue;
        uint32_t e = MARKERS;
        bool has = false;
        for (uint16_t n = rd16(G_MARKERS); n && !has; n--) {
            do e += 0x30; while (!rd16(e));
            has = rd32(e + 0xe) == c;
        }
        if (has) continue;
        for (e = MARKERS + 0x30; rd16(e);) e += 0x30;
        wr16(e, 1);
        wr32(e + 6, 0);
        wr32(e + 0xa, 0x1900000);
        wr32(e + 0xe, c);
        wr16(e + 0x12, 1);
        wr32(e + 0x14, c + 2);
        wr32(e + 0x18, c + 4);
        wr16(e + 0x1c, 1);
        wr16(e + 0x1e, 0x3c);
        wr16(e + 0x20, 0xd);
        wr16(e + 0x22, (uint16_t)-0xc);
        copy_forward(e + 0x24, G_MARKER_SETS + rd32(G_MARKER_TURNS + (core_random() & 0x3cu)), 0xc);
        wr16(G_MARKERS, (uint16_t)(rd16(G_MARKERS) + 1));
    }
}

/* 0x415d7f: where the marker's object is on the screen. */
static void marker_place(uint32_t e)
{
    const int16_t dx = (int16_t)rd16(e + 0x1c), dy = (int16_t)rd16(e + 0x1e);
    if (!dx || !dy) rt_divide_error();
    const int16_t x = (int16_t)((int16_t)rd16(rd32(e + 0x14)) / dx - rd16(G_SCROLL_X));
    wr16(e + 2, (uint16_t)((x >> 1) + rd16(e + 0x20)));
    wr16(e + 4, (uint16_t)((int16_t)rd16(rd32(e + 0x18)) / dy + rd16(e + 0x22)));
}

/* The frame turning in from afar, brighter as it comes. */
static void marker_turning(uint32_t e)
{
    step_angles(e + 0x24);
    wr16(G_COUNT, 0x10);
    rotate_vertices(G_MARKER_MODEL, G_VERTICES, e + 0x24);
    const uint32_t away = rd32(e + 0xa);
    wr32(e + 0xa, away + 0x3e6666);
    add_vectors(G_VERTICES, 0x10, 0, away, 0);
    normalise_vectors(G_VERTICES, 0x10, G_PROJECTED, G_LENGTHS);
    const uint32_t colour = ((rd32(e + 6) - 6) * 0x280 + 0x8800) & 0xff00;
    for (unsigned i = 0; i < 4; i++) wr32(G_MARKER_FACES + 0x10 + 0x14 * i, colour);
    wr16(G_FACE_CENTRE, rd16(e + 2));
    wr16(G_FACE_CENTRE + 2, rd16(e + 4));
    wr32(G_FACE_VERTS, G_VERTICES);
    wr16(G_COUNT, 4);
    draw_faces(G_MARKER_FACES);
}

/* 0x415b81: the markers wait 6 frames, turn in for 20, then blink; they go
 * when the capsule changes or no player is lined up any more (not while
 * turning in). */
static void step_markers(void)
{
    uint32_t e = MARKERS;
    for (uint16_t n = rd16(G_MARKERS); n; n--) {
        do e += 0x30; while (!rd16(e));
        const uint32_t age = rd32(e + 6) + 1;
        wr32(e + 6, age);
        marker_place(e);
        if (age >= 6 && age < 0x1a) {
            marker_turning(e);
            continue;
        }
        if (rd16(rd32(e + 0xe)) != rd16(e + 0x12) ||
            !lined_up((uint16_t)(rd16(e + 2) * 2), (uint16_t)(rd16(e + 4) * 2))) {
            wr16(e, 0);
            wr16(G_MARKERS, (uint16_t)(rd16(G_MARKERS) - 1));
            continue;
        }
        if (age < 6) continue;
        if (age == 0x1e) sound(0x4476c7, 0);
        const uint32_t frame = rd32(G_FRAME);
        if (frame % 12 >= 6)
            sprite_draw((frame & 4 ? 0x39469 : 0x393af) + rd32(G_ARENA_BASE), (uint16_t)(rd16(e + 2) - 0xf),
                        (uint16_t)(rd16(e + 4) - 0xd), 0x1d, 0x17);
    }
}

/* Capsule_Markers (0x415b76). */
HAND_FN(415b76)
{
    const entry_regs saved = entry_regs_save();
    new_markers();
    step_markers();
    entry_regs_restore(&saved);
    x86_ret();
}
