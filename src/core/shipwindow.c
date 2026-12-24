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

#define SHIP_PICTURES   0x2ec0du    /* in the arena: the ships with no part, 0x900 bytes each */

/* What differs between the players besides the fields. */
static const struct { uint32_t list, screen, reset_step; uint16_t centre_x; } k_side[2] = {
    {0xfa00, 0xc30e, 0xffec0000u, 0x22},
    {0x17ca0, 0xc40a, 0x140000, 0x11e},
};


void ship_window_open(unsigned p)
{
    PL_SET(p, turned, 1);
    const uint32_t set = rd32(G_TURNS + 4 * (rd16(G_RANDOM_WORD) & 0xfu));
    copy_forward(P1_ANGLES + 0xc * p, G_TURN_SETS + set, 0xc);
    sound(0x44712a, 0);
}

/* Core_MaskBlit (0x415a58): the collected part into player p's list. */
static void part_into_list(unsigned p)
{
    const uint32_t place = SP_GET(list_places[SP_GET(collected)]);
    mask_rows(place + k_side[p].list + 4 + rd32(G_ARENA_BASE), SP_GET(picture), SP_GET(h), 4, 8, 0x370,
              0x20);
}

/* ---- choosing a ship ------------------------------------------------------------------- */

/* One of the two bursts that follow the ship while it is assembled. */
static bool assembly_burst(unsigned p, uint16_t dir, uint32_t frames, uint16_t spin)
{
    const uint32_t s = free_slot50();
    if (!s) return false;
    SET(flying_model, s, life, 0x20);
    SET(flying_model, s, age, dir);
    SET(flying_model, s, x, 2);
    SET(flying_model, s, y, 2);
    SET(flying_model, s, at_x, PL_AT(p, x));
    SET(flying_model, s, at_y, PL_AT(p, y));
    SET(flying_model, s, pos[0], 0);
    SET(flying_model, s, pos[2], 0);
    SET(flying_model, s, speed[0], 0);
    SET(flying_model, s, speed[2], 0);
    SET(flying_model, s, layer, 0);
    SET(flying_model, s, spin[0].angle, 0);
    SET(flying_model, s, spin[0].step, 0);
    SET(flying_model, s, spin[1].angle, 0);
    SET(flying_model, s, spin[2].angle, 0);
    SET(flying_model, s, spin[2].step, 0);
    SET(flying_model, s, trail_steps[0], 0);
    SET(flying_model, s, trail_steps[2], 0);
    SET(flying_model, s, dx, 0x10);
    SET(flying_model, s, dy, 0x12);
    SET(flying_model, s, vertices, 0x10);
    SET(flying_model, s, faces, 4);
    SET(flying_model, s, last, 0x7c);
    SET(flying_model, s, points, frames);
    SET(flying_model, s, models, 0x4abe54);
    SET(flying_model, s, pos[1], 0x140);
    SET(flying_model, s, speed[1], (uint32_t)-10);
    SET(flying_model, s, spin[1].step, spin);
    SET(flying_model, s, copies, 6);
    SET(flying_model, s, trail_steps[1], 0x1e0);
    SET(flying_model, s, model, 0x7c);
    SET(flying_model, s, model_step, (uint32_t)-4);
    SET(flying_model, s, distance, 0x2c00000);
    wr16(MODELS_COUNT, (uint16_t)(rd16(MODELS_COUNT) + 1));
    return true;
}

/* The flash when the pieces meet. */
static void assembly_flash(unsigned p)
{
    const uint32_t s = free_slot100();
    if (!s) return;
    SET(flash_record, s, frame, FLASHES_COUNT);
    SET(flash_record, s, age, (uint16_t)-0x24);
    SET(flash_record, s, x, 2);
    SET(flash_record, s, y, 2);
    SET(flash_record, s, at_x, PL_AT(p, x));
    SET(flash_record, s, at_y, PL_AT(p, y));
    SET(flash_record, s, dx, (uint16_t)-0x53);
    SET(flash_record, s, dy, (uint16_t)-0x41);
    SET(flash_record, s, w, 0xc7);
    SET(flash_record, s, h, 0xa6);
    SET(flash_record, s, every, 1);
    SET(flash_record, s, mask, 0);
    SET(flash_record, s, layer, 0);
    SET(flash_record, s, blend, 8);
    wr16(FLASHES_COUNT, (uint16_t)(rd16(FLASHES_COUNT) + 1));
}

/* The window closes; the ship it stands at is assembled if its three parts
 * are there and the energy lasts (8 for ships 1-3, 16, 24). */
static void choose(unsigned p)
{
    if (PL_GET(p, disabled)) return;
    PL_SET(p, turned, 0);
    PL_SET(p, window, 0);
    const unsigned ship = PL_GET(p, window_cur) / 0x50 & 0xff;
    if (!ship) {                                      /* the main ship */
        if (PL_GET(p, ship_type)) ship_disassemble(p);
        return;
    }
    if (ship == PL_GET(p, ship_type)) return;
    const uint32_t parts = PL_AT(p, parts), set = 7u << (3 * (ship - 1) & 31);
    if ((rd32(parts) & set) != set) return;
    if ((uint8_t)(((ship - 1) / 3 + 1) << 3) > PL_GET(p, energy)) return;
    PL_SET(p, assembling, (uint8_t)ship);
    PL_SET(p, assembly, 0x21c);
    wr32(parts, rd32(parts) & ~set);
    const uint32_t arena = rd32(G_ARENA_BASE);
    copy_rows(arena + SHIP_PICTURES + 0x900 * (ship - 1), arena + k_side[p].list + 8 + 0x50 * ship, 0x24);
    if (assembly_burst(p, (uint16_t)-2, 0x4abbac, (uint16_t)-0x28)) assembly_burst(p, 0, 0x4abc6c, 0x28);
    assembly_flash(p);
    cue_add(0x4bb997, 0);
    sound(0x4471aa, 0);
    if (PL_GET(p, ship_type)) ship_disassemble(p);
}

void ship_window_select(unsigned p)
{
    if (PL_GET(p, window) == 1) {
        choose(p);
        return;
    }
    if (PL_GET(p, window) == 2) {                      /* a part was being shown */
        SP_SET(time[p], 0);
        part_into_list(p);
    }
    PL_SET(p, window, 1);
    if (!PL_GET(p, turned)) ship_window_open(p);
    /* to the main ship when flying a special one, else the first complete one */
    uint16_t to = 0;
    if (!PL_GET(p, ship_type)) {
        uint32_t parts = PL_GET(p, parts);
        for (uint16_t i = 1; i <= 9 && !to; i++, parts >>= 3)
            if ((parts & 7) == 7) to = i;
    }
    PL_SET(p, window_sel, LIST_START);
    PL_SET(p, window_cur, (uint16_t)(to * 0x50));
    PL_SET(p, window_slot, (uint16_t)-0x10);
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
    if (PL_GET(p, window) != 1 || PL_GET(p, window_sel) != PL_GET(p, window_cur)) return false;
    const int8_t ship = (int8_t)(PL_GET(p, window_sel) / 0x50 - 1);
    if (ship < 0) return false;
    if ((PL_GET(p, parts) >> (3 * ship & 31) & 7) != 7) return false;
    return (uint8_t)((ship / 3 + 1) << 3) <= PL_GET(p, shown_energy);
}

/* A part just collected: it blinks in its place, goes into the list, and the
 * window closes. False when it has. */
static bool show_part(unsigned p)
{
    if (!SP_GET(time[p])) SP_SET(time[p], 0x90);
    const uint16_t left = (uint16_t)(SP_GET(time[p]) - 1);
    SP_SET(time[p], left);
    if (!left) {
        PL_SET(p, turned, 0);
        PL_SET(p, window, 0);
        return false;
    }
    if (left == 0x4b) part_into_list(p);
    else if (left > 0x4b && (left & 8))
        mask_rows(rd32(G_FRAME_BUFFER) + k_side[p].screen + 4 + SP_GET(place), SP_GET(picture),
                  SP_GET(h), 4, 4, 0x140, 0x20);
    return true;
}

void ship_window_draw(unsigned p)
{
    if (!PL_GET(p, window)) return;
    const uint32_t angles = P1_ANGLES + 0xc * p;
    uint16_t sides = 0;
    if (PL_GET(p, turned) != TURNED_IN) {              /* turning in: both sets are drawn over the list */
        sides = 3;
        const uint8_t turned = (uint8_t)(PL_GET(p, turned) + 1);
        PL_SET(p, turned, turned);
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
    const uint32_t away = (uint8_t)(TURNED_IN - PL_GET(p, turned));
    add_vectors(G_VERTICES, 0x20, 0, 0x61c0000u - away * 0x148000u, 0);
    normalise_vectors(G_VERTICES, 0x20, G_PROJECTED, G_LENGTHS);
    box_faces(p, !(sides & 1), !(sides & 2));

    /* The list, blinking at a ship that can be assembled; a strip of it
     * shows below the gap. */
    if (!can_assemble(p) || (rd32(G_FRAME) & 8)) {
        const uint32_t from = rd32(G_ARENA_BASE) + k_side[p].list + PL_GET(p, window_sel);
        const uint32_t to = rd32(G_FRAME_BUFFER) + k_side[p].screen;
        mask_rows(to, from, 0x24, 10, 4, 0x140, 0x370);
        mask_rows(to + 0x24 * 0x140 + 0x500, from + 0x24 * 0x370, 2, 10, 4, 0x140, 0x370);
    }
    if (PL_GET(p, window_sel) != PL_GET(p, window_cur)) PL_SET(p, window_sel, (uint16_t)(PL_GET(p, window_sel) + PL_GET(p, window_slot)));
    else if (PL_GET(p, window) == 2 && !show_part(p)) return;
    box_faces(p, sides & 1, sides & 2);
}
