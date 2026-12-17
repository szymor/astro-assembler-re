/*
 * The players' ship windows (stage C, docs/plan.md), in plain C: the panel at
 * the side that turns in when a player presses the second fire button or
 * collects a ship part. It is the front of a turning box (0x20 vertices, two
 * sets of 12 faces), with the list of the ships scrolled to the one it
 * stands at; complete ones can be assembled (0x416d9b). The HUD step
 * (hud.c) draws it.
 *
 * The list's pictures are in the arena, 0x50 bytes of mask pairs per ship in
 * rows of 0x370; a collected part is put into them (part_into_list).
 */
#include "core.h"
#include "effects.h"
#include "hud.h"
#include "render.h"

/* Player 1's fields; player 2's are PLAYER_STRIDE further. */
#define P1_TURNED       0x470088u   /* byte: frames it has turned in (TURNED_IN: it stands) */
#define P1_WINDOW       0x470089u   /* byte: 0 closed, 1 open, 2 showing a collected part */
#define P1_PARTS        0x47008cu   /* dword: the parts collected, three bits a ship */
#define P1_AT           0x470094u   /* word: where the list stands, 0x50 a ship (0: the main ship), */
#define P1_TO           0x470096u   /* word: where it scrolls to, */
#define P1_SCROLL       0x470098u   /* word: by this a frame */
#define P1_BUSY         0x4700a4u   /* word: the player is being brought back */
#define P1_ASSEMBLING   0x4700f3u   /* byte: the one being assembled, */
#define P1_ASSEMBLY     0x4700f6u   /* word: and how far apart it still is */
#define P1_SHOWN_ENERGY 0x47004du
#define TURNED_IN       0x3c
#define LIST_START      0x320

#define G_FRAME         0x46ffa0u   /* dword: frames since the level started */
#define G_RANDOM_WORD   0x46ffa6u
#define G_FRAME_BUFFER  0x55c7f4u
#define G_TURNS         0x4ba13cu   /* dwords: offsets in G_TURN_SETS, 16 to pick from */
#define G_TURN_SETS     0x4ba17cu   /* three angles with their steps each */
#define P1_ANGLES       0x4ba1e8u   /* the box's angles, 0xc bytes a player */
#define G_BOX           0x4ba200u   /* its vertices and faces */
#define G_BOX_FRONT     0x4ba380u
#define G_BOX_BACK      0x4ba470u
#define G_SIDES         0x4ba138u   /* word: the faces to draw over the list (bit 0 front, 1 back) */
#define G_VERTICES      0x4b5d94u
#define G_PROJECTED     0x4b7504u
#define G_LENGTHS       0x4b7cd4u
#define G_FACE_VERTS    0x4b461cu
#define G_FACE_CENTRE   0x4b4618u
#define G_COUNT         0x46ffa4u   /* word: vertices to rotate, then faces to draw */

#define P1_PART_TIME    0x4b063cu   /* word, one per player: the part's countdown */
#define G_PART          0x4b0624u   /* dword: the part collected last, */
#define G_PART_ROWS     0x4b0630u   /* word: its picture's rows */
#define G_PART_PICTURE  0x4b0632u   /* dword: and the picture */
#define G_PART_OFFSET   0x4b0638u   /* dword: its place in the window */
#define G_PART_PLACES   0x4b0640u   /* words: its place in the list, by part */
#define SHIP_PICTURES   0x2ec0du    /* in the arena: the ships with no part, 0x900 bytes each */

/* What differs between the players besides the fields. */
static const struct { uint32_t list, screen, reset_step; uint16_t centre_x; } k_side[2] = {
    {0xfa00, 0xc30e, 0xffec0000u, 0x22},
    {0x17ca0, 0xc40a, 0x140000, 0x11e},
};

static uint16_t pw(unsigned p, uint32_t f) { return rd16(player_field(p, f)); }
static void pw_set(unsigned p, uint32_t f, uint16_t v) { wr16(player_field(p, f), v); }
static uint8_t pb(unsigned p, uint32_t f) { return rd8(player_field(p, f)); }
static void pb_set(unsigned p, uint32_t f, uint8_t v) { wr8(player_field(p, f), v); }

void ship_window_open(unsigned p)
{
    pb_set(p, P1_TURNED, 1);
    const uint32_t set = rd32(G_TURNS + 4 * (rd16(G_RANDOM_WORD) & 0xfu));
    copy_forward(P1_ANGLES + 0xc * p, G_TURN_SETS + set, 0xc);
    sound(0x44712a, 0);
}

/* Core_MaskBlit (0x415a58): the collected part into player p's list. */
static void part_into_list(unsigned p)
{
    const uint32_t place = rd16(G_PART_PLACES + 2 * rd32(G_PART));
    mask_rows(place + k_side[p].list + 4 + rd32(G_ARENA_BASE), rd32(G_PART_PICTURE), rd16(G_PART_ROWS), 4, 8, 0x370,
              0x20);
}

/* ---- choosing a ship ------------------------------------------------------------------- */

/* One of the two bursts that follow the ship while it is assembled. */
static bool assembly_burst(unsigned p, uint16_t dir, uint32_t frames, uint16_t spin)
{
    const uint32_t s = free_slot50();
    if (!s) return false;
    static const uint8_t zero32[] = {0x26, 0x2e, 0x32, 0x3a};
    static const uint8_t zero16[] = {0x16, 0x3e, 0x40, 0x42, 0x46, 0x48, 0x4c, 0x50};
    wr32(s, 0x20);
    wr16(s + 4, dir);
    wr16(s + 6, 2);
    wr16(s + 8, 2);
    wr32(s + 0xa, player_field(p, P1_X));
    wr32(s + 0xe, player_field(p, P1_Y));
    for (unsigned i = 0; i < sizeof zero32; i++) wr32(s + zero32[i], 0);
    for (unsigned i = 0; i < sizeof zero16; i++) wr16(s + zero16[i], 0);
    wr16(s + 0x12, 0x10);
    wr16(s + 0x14, 0x12);
    wr16(s + 0x18, 0x10);
    wr16(s + 0x1a, 4);
    wr16(s + 0x1c, 0x7c);
    wr32(s + 0x1e, frames);
    wr32(s + 0x22, 0x4abe54);
    wr32(s + 0x2a, 0x140);
    wr32(s + 0x36, (uint32_t)-10);
    wr16(s + 0x44, spin);
    wr16(s + 0x4a, 6);
    wr16(s + 0x4e, 0x1e0);
    wr32(s + 0x52, 0x7c);
    wr32(s + 0x56, (uint32_t)-4);
    wr32(s + 0x5a, 0x2c00000);
    wr16(0x4abba8, (uint16_t)(rd16(0x4abba8) + 1));
    return true;
}

/* The flash when the pieces meet. */
static void assembly_flash(unsigned p)
{
    const uint32_t s = free_slot100();
    if (!s) return;
    wr32(s, 0x4b04c8);
    wr16(s + 4, (uint16_t)-0x24);
    wr16(s + 6, 2);
    wr16(s + 8, 2);
    wr32(s + 0xa, player_field(p, P1_X));
    wr32(s + 0xe, player_field(p, P1_Y));
    wr16(s + 0x12, (uint16_t)-0x53);
    wr16(s + 0x14, (uint16_t)-0x41);
    wr16(s + 0x16, 0xc7);
    wr16(s + 0x18, 0xa6);
    wr16(s + 0x1a, 1);
    wr16(s + 0x1c, 0);
    wr8(s + 0x1e, 0);
    wr8(s + 0x1f, 8);
    wr16(0x4b04c8, (uint16_t)(rd16(0x4b04c8) + 1));
}

/* The window closes; the ship it stands at is assembled if its three parts
 * are there and the energy lasts (8 for ships 1-3, 16, 24). */
static void choose(unsigned p)
{
    if (pw(p, P1_BUSY)) return;
    pb_set(p, P1_TURNED, 0);
    pb_set(p, P1_WINDOW, 0);
    const unsigned ship = pw(p, P1_TO) / 0x50 & 0xff;
    if (!ship) {                                      /* the main ship */
        if (pb(p, P1_SHIP_TYPE)) ship_disassemble(p);
        return;
    }
    if (ship == pb(p, P1_SHIP_TYPE)) return;
    const uint32_t parts = player_field(p, P1_PARTS), set = 7u << (3 * (ship - 1) & 31);
    if ((rd32(parts) & set) != set) return;
    if ((uint8_t)(((ship - 1) / 3 + 1) << 3) > pb(p, P1_ENERGY)) return;
    pb_set(p, P1_ASSEMBLING, (uint8_t)ship);
    pw_set(p, P1_ASSEMBLY, 0x21c);
    wr32(parts, rd32(parts) & ~set);
    const uint32_t arena = rd32(G_ARENA_BASE);
    copy_rows(arena + SHIP_PICTURES + 0x900 * (ship - 1), arena + k_side[p].list + 8 + 0x50 * ship, 0x24);
    if (assembly_burst(p, (uint16_t)-2, 0x4abbac, (uint16_t)-0x28)) assembly_burst(p, 0, 0x4abc6c, 0x28);
    assembly_flash(p);
    cue_add(0x4bb997, 0);
    sound(0x4471aa, 0);
    if (pb(p, P1_SHIP_TYPE)) ship_disassemble(p);
}

void ship_window_select(unsigned p)
{
    if (pb(p, P1_WINDOW) == 1) {
        choose(p);
        return;
    }
    if (pb(p, P1_WINDOW) == 2) {                      /* a part was being shown */
        wr16(P1_PART_TIME + 2 * p, 0);
        part_into_list(p);
    }
    pb_set(p, P1_WINDOW, 1);
    if (!pb(p, P1_TURNED)) ship_window_open(p);
    /* to the main ship when flying a special one, else the first complete one */
    uint16_t to = 0;
    if (!pb(p, P1_SHIP_TYPE)) {
        uint32_t parts = rd32(player_field(p, P1_PARTS));
        for (uint16_t i = 1; i <= 9 && !to; i++, parts >>= 3)
            if ((parts & 7) == 7) to = i;
    }
    pw_set(p, P1_AT, LIST_START);
    pw_set(p, P1_TO, (uint16_t)(to * 0x50));
    pw_set(p, P1_SCROLL, (uint16_t)-0x10);
}

/* ---- the window drawn ------------------------------------------------------------------- */

/* The box's faces chosen by `front` and `back`. */
static void box_faces(unsigned p, bool front, bool back)
{
    wr32(G_FACE_VERTS, G_VERTICES);
    wr16(G_FACE_CENTRE, k_side[p].centre_x);
    wr16(G_FACE_CENTRE + 2, 0xaf);
    if (front) {
        wr16(G_COUNT, 0xc);
        draw_faces(G_BOX_FRONT);
    }
    if (back) {
        wr16(G_COUNT, 0xc);
        draw_faces(G_BOX_BACK);
    }
}

/* Whether the list stands at a ship that can be assembled now. */
static bool can_assemble(unsigned p)
{
    if (pb(p, P1_WINDOW) != 1 || pw(p, P1_AT) != pw(p, P1_TO)) return false;
    const int8_t ship = (int8_t)(pw(p, P1_AT) / 0x50 - 1);
    if (ship < 0) return false;
    if ((rd32(player_field(p, P1_PARTS)) >> (3 * ship & 31) & 7) != 7) return false;
    return (uint8_t)((ship / 3 + 1) << 3) <= pb(p, P1_SHOWN_ENERGY);
}

/* A part just collected: it blinks in its place, goes into the list, and the
 * window closes. False when it has. */
static bool show_part(unsigned p)
{
    const uint32_t time = P1_PART_TIME + 2 * p;
    if (!rd16(time)) wr16(time, 0x90);
    const uint16_t left = (uint16_t)(rd16(time) - 1);
    wr16(time, left);
    if (!left) {
        pb_set(p, P1_TURNED, 0);
        pb_set(p, P1_WINDOW, 0);
        return false;
    }
    if (left == 0x4b) part_into_list(p);
    else if (left > 0x4b && (left & 8))
        mask_rows(rd32(G_FRAME_BUFFER) + k_side[p].screen + 4 + rd32(G_PART_OFFSET), rd32(G_PART_PICTURE),
                  rd16(G_PART_ROWS), 4, 4, 0x140, 0x20);
    return true;
}

void ship_window_draw(unsigned p)
{
    if (!pb(p, P1_WINDOW)) return;
    const uint32_t angles = P1_ANGLES + 0xc * p;
    uint16_t sides = 0;
    if (pb(p, P1_TURNED) != TURNED_IN) {              /* turning in: both sets are drawn over the list */
        sides = 3;
        const uint8_t turned = (uint8_t)(pb(p, P1_TURNED) + 1);
        pb_set(p, P1_TURNED, turned);
        if (turned >= TURNED_IN) {                    /* it stands, and rocks on */
            wr32(angles, 0);
            wr32(angles + 4, 0);
            wr32(angles + 8, k_side[p].reset_step);
        }
    }
    step_angles(angles);
    wr16(G_COUNT, 0x20);
    rotate_vertices(G_BOX, G_VERTICES, angles);
    sides |= (int32_t)rd32(G_VERTICES + 4) < (int32_t)rd32(G_VERTICES + 0x64) ? 1 : 2;   /* the nearer set */
    wr16(G_SIDES, sides);
    const uint32_t away = (uint8_t)(TURNED_IN - pb(p, P1_TURNED));
    add_vectors(G_VERTICES, 0x20, 0, 0x61c0000u - away * 0x148000u, 0);
    normalise_vectors(G_VERTICES, 0x20, G_PROJECTED, G_LENGTHS);
    box_faces(p, !(sides & 1), !(sides & 2));

    /* The list, blinking at a ship that can be assembled; a strip of it
     * shows below the gap. */
    if (!can_assemble(p) || (rd32(G_FRAME) & 8)) {
        const uint32_t from = rd32(G_ARENA_BASE) + k_side[p].list + pw(p, P1_AT);
        const uint32_t to = rd32(G_FRAME_BUFFER) + k_side[p].screen;
        mask_rows(to, from, 0x24, 10, 4, 0x140, 0x370);
        mask_rows(to + 0x24 * 0x140 + 0x500, from + 0x24 * 0x370, 2, 10, 4, 0x140, 0x370);
    }
    if (pw(p, P1_AT) != pw(p, P1_TO)) pw_set(p, P1_AT, (uint16_t)(pw(p, P1_AT) + pw(p, P1_SCROLL)));
    else if (pb(p, P1_WINDOW) == 2 && !show_part(p)) return;
    box_faces(p, sides & 1, sides & 2);
}
