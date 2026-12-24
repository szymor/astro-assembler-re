/*
 * The players (stage C, docs/plan.md), in plain C. Player_Move (0x4162a4,
 * HAND_STATE in replaced.h) is the frame's movement step: each taking part
 * player's controls are read and the ship moves (0x416397 for player 1,
 * 0x41679c for player 2, the same code on the other player's fields), then
 * the view scrolls by what the players asked for, and each player's
 * contacts are checked (0x4328ef, 0x432974, register-level for now: the
 * collision code). It leaves the registers as it found them.
 *
 * A player's fields are player 1's plus PLAYER_STRIDE (game.h); the controls
 * are 0x55c980 (player 1) and 0x55c998 (player 2), six words 4 apart, each
 * a 2-bit history (bit 0: held now).
 */
#include "core.h"
#include "hud.h"
#include "render.h"

#define G_INTRO_TIMER   0x47004au   /* word: the level's intro countdown (fire skips it to 0x12b) */
#define G_SCROLL_ASK    0x4b1f9cu   /* word: the scroll the players ask for this frame (+-) */
#define G_VIEW_FLAGS    0x4b3ba0u   /* word: bit 2 the ships push the view sideways */
#define G_CONTROL_SET   0x46f444u   /* dwords: each player's control scheme (offset in its reader table) */

#define CONTROLS(p)     (P1_CONTROLS + (p) * 0x18u)

/* A sound cue (Core_AddEntry8) as the original makes it: EBX = id (left set),
 * ECX = 0 (restored). */
static void cue(uint32_t id)
{
    cue_add(id, 0);
    DIFF_POISON(R_EBX, 4);
}

/* The four direction controls, and the five with fire. */
static void read_dirs(uint32_t c, uint16_t v[4])
{
    for (int i = 0; i < 4; i++) v[i] = rd16(c + 4 * i);
}

/* 0x416397 / 0x41679c: player p's controls and movement. */
static void player_move(unsigned p)
{
    static const uint32_t ret_reader[2] = {0x416426u, 0x41682bu};
    if (!(rd32(G_PLAYER_MASK) & (1u << p))) return;
    const uint32_t c = CONTROLS(p);

    /* Not moving across: the view's lean returns to the middle and the tilt
     * unwinds. */
    if (!PL_GET(p, moved)) {
        const uint16_t mid = PL_GET(p, lean_max) >> 1, lean = PL_GET(p, lean);
        if (lean != mid) PL_SET(p, lean, (uint16_t)(lean > mid ? lean - 1 : lean + 1));
        if (PL_GET(p, tilt_right)) PL_SET(p, tilt_right, (uint8_t)(PL_GET(p, tilt_right) - 1));
        else if (PL_GET(p, tilt_left)) PL_SET(p, tilt_left, (uint8_t)(PL_GET(p, tilt_left) - 1));
    }

    /* The controls, through the reader of the player's scheme; while it
     * cannot act, fire stays as it was. */
    uint16_t before[4];
    read_dirs(c, before);
    const uint16_t fire_before = rd16(c + CTRL_FIRE);
    const uint32_t entry = rd32(G_CONTROL_SET + 4 * p) + PL_AT(p, readers);
    WR_REG(R_ESI, 4, entry);
    core_callind(rd32(entry), ret_reader[p]);
    if (PL_GET(p, disabled)) wr16(c + CTRL_FIRE, fire_before);
    uint16_t now[4];
    read_dirs(c, now);                                /* restored after the move */

    /* The autopilot flies it to its point, the controls ignored; it ends at
     * the point, or (mode 2) when it is on the screen and the controls
     * change. */
    const uint16_t mode = PL_GET(p, autopilot);
    if (mode) {
        const int16_t x = (int16_t)PL_GET(p, x), y = (int16_t)PL_GET(p, y);
        bool fly = mode == 1 || x < -0x10 || y < -0xc || x > 0x250 || y > 0x160;
        if (!fly) fly = before[3] == now[3] && before[2] == now[2] && before[1] == now[1] && before[0] == now[0];
        if (fly) {
            bool moved = true;
            if (!PL_GET(p, disabled)) {
                moved = false;
                if ((uint16_t)(x - PL_GET(p, auto_x))) {
                    moved = true;
                    const uint16_t d = PL_GET(p, auto_dx);
                    PL_SET(p, x, (uint16_t)(x + ((int16_t)(x - PL_GET(p, auto_x)) < 0 ? d : -d)));
                }
                if ((uint16_t)(y - PL_GET(p, auto_y))) {
                    moved = true;
                    const uint16_t d = PL_GET(p, auto_dy);
                    PL_SET(p, y, (uint16_t)(y + ((int16_t)(y - PL_GET(p, auto_y)) < 0 ? d : -d)));
                }
            }
            if (moved) {
                for (int i = 0; i < 4; i++) wr16(c + 4 * i, 0);
            } else {
                PL_SET(p, autopilot, 0);
            }
        } else {
            PL_SET(p, autopilot, 0);
        }
    }

    /* Swapped controls (0x416ced / 0x416d14) while they count down. */
    if (PL_GET(p, swapped)) {
        PL_SET(p, swap_left, (uint16_t)(PL_GET(p, swap_left) - 1));
        if (PL_GET(p, swap_left)) {
            const uint16_t r = rd16(c + CTRL_RIGHT), u = rd16(c + CTRL_UP);
            wr16(c + CTRL_RIGHT, rd16(c + CTRL_LEFT));
            wr16(c + CTRL_LEFT, r);
            wr16(c + CTRL_UP, rd16(c + CTRL_DOWN));
            wr16(c + CTRL_DOWN, u);
        } else {
            PL_SET(p, swapped, (uint16_t)~PL_GET(p, swapped));
        }
    }

    /* The ship window: right and left move its cursor (with a click) once
     * it has caught up with the selection. */
    if (PL_GET(p, window) == 1) {
        uint16_t sel = PL_GET(p, window_sel), slot = 0;
        if (sel == PL_GET(p, window_cur)) {
            if (rd16(c + CTRL_RIGHT) == 1 && sel != 0x2d0) {
                sel = (uint16_t)(sel + 0x50);
                slot = (uint16_t)(slot + 8);
                sound(0x44714e, 0x280 * p);                /* a click, on the player's side */
            }
            if (rd16(c + CTRL_LEFT) == 1 && sel) {
                sel = (uint16_t)(sel - 0x50);
                slot = (uint16_t)(slot - 8);
                sound(0x44714e, 0x280 * p);                /* a click, on the player's side */
            }
            PL_SET(p, window_cur, sel);
            PL_SET(p, window_slot, slot);
        }
    }
    if (rd16(c + CTRL_FIRE2) == 1) ship_window_select(p);

    /* The move: across (tilting, and pushing the view when that is on),
     * up and down. */
    PL_SET(p, moved, 0);
    int16_t x = (int16_t)PL_GET(p, x), y = (int16_t)PL_GET(p, y);
    const bool push = (rd16(G_VIEW_FLAGS) & 4) != 0;
    if (!PL_GET(p, disabled)) {
        if (rd16(c + CTRL_RIGHT) & 1) {
            if (PL_GET(p, tilt_right)) PL_SET(p, tilt_right, (uint8_t)(PL_GET(p, tilt_right) - 1));
            else if (PL_GET(p, tilt_left) != PL_GET(p, ship.tilt_max)) PL_SET(p, tilt_left, (uint8_t)(PL_GET(p, tilt_left) + 1));
            if (push) {
                PL_SET(p, lean, (uint16_t)(PL_GET(p, lean) - 1));
                if ((int16_t)PL_GET(p, lean) < 0) {
                    PL_SET(p, lean, 0);
                    wr16(G_SCROLL_ASK, (uint16_t)(rd16(G_SCROLL_ASK) + 1));
                }
            }
            x = (int16_t)(x + PL_GET(p, ship.step_x));
            PL_SET(p, moved, 1);
        }
        if (rd16(c + CTRL_LEFT) & 1) {
            if (PL_GET(p, tilt_left)) PL_SET(p, tilt_left, (uint8_t)(PL_GET(p, tilt_left) - 1));
            else if (PL_GET(p, tilt_right) != PL_GET(p, ship.tilt_max)) PL_SET(p, tilt_right, (uint8_t)(PL_GET(p, tilt_right) + 1));
            if (push) {
                PL_SET(p, lean, (uint16_t)(PL_GET(p, lean) + 1));
                if (PL_GET(p, lean) > PL_GET(p, lean_max)) {
                    PL_SET(p, lean, PL_GET(p, lean_max));
                    wr16(G_SCROLL_ASK, (uint16_t)(rd16(G_SCROLL_ASK) - 1));
                }
            }
            x = (int16_t)(x - PL_GET(p, ship.step_x));
            PL_SET(p, moved, (uint8_t)(PL_GET(p, moved) ^ 1));
        }
        uint32_t vertical = 0;
        if (rd16(c + CTRL_DOWN) & 1) {
            y = (int16_t)(y + PL_GET(p, ship.step_y));
            vertical += 2;
        }
        if (rd16(c + CTRL_UP) & 1) {
            y = (int16_t)(y - PL_GET(p, ship.step_y));
            vertical += 1;
        }
        if (vertical == 3) vertical = 0;
        PL_SET(p, vertical, vertical);
    }
    for (int i = 0; i < 4; i++) wr16(c + 4 * i, now[i]);

    /* Kept within the playfield (not under the autopilot); at the sides the
     * view's lean goes to that side's end. */
    if (!PL_GET(p, autopilot)) {
        if (x < -0x10) {
            x = -0x10;
            if (push) PL_SET(p, lean, PL_GET(p, lean_max));
        }
        if (y < -0xc) y = -0xc;
        if (x > 0x250) {
            x = 0x250;
            if (push) PL_SET(p, lean, 0);
        }
        if (y > 0x160) y = 0x160;
    }
    PL_SET(p, x, (uint16_t)x);
    PL_SET(p, y, (uint16_t)y);
}

/* Player_Move (0x4162a4). */
HAND_FN(4162a4)
{
    const entry_regs saved = entry_regs_save();
    player_move(0);
    player_move(1);

    /* Fire skips the rest of the level's intro. */
    const uint16_t intro = rd16(G_INTRO_TIMER);
    if (intro && intro < 0x12b) {
        if ((rd32(G_PLAYER_MASK) & 1) && (rd16(CONTROLS(0) + CTRL_FIRE) & 1)) wr16(G_INTRO_TIMER, 0x12b);
        if ((rd32(G_PLAYER_MASK) & 2) && (rd16(CONTROLS(1) + CTRL_FIRE) & 1)) wr16(G_INTRO_TIMER, 0x12b);
    }

    /* The view scrolls one step the way the players asked (with two
     * players, only when they agree), within 0..0x9f. */
    const bool both = rd32(G_PLAYER_MASK) == 3;
    const int16_t ask = (int16_t)rd16(G_SCROLL_ASK);
    int16_t step = 0;
    if (ask < (both ? -1 : 0)) step = -1;
    if (ask > (both ? 1 : 0)) step = 1;
    int16_t scroll = (int16_t)(step + rd16(G_SCROLL_X));
    if (scroll < 0) scroll = 0;
    if (scroll > 0x9f) scroll = 0x9f;
    wr16(G_SCROLL_X, (uint16_t)scroll);
    wr16(G_SCROLL_ASK, 0);

    /* Each player's contacts, unless it cannot act. */
    if ((rd32(G_PLAYER_MASK) & 1) && !PL_GET(0, disabled)) core_call(f_4328ef, 0x41637bu);
    if ((rd32(G_PLAYER_MASK) & 2) && !PL_GET(1, disabled)) core_call(f_432974, 0x416396u);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- the ship state (Player_ShipState, 0x414884) ------------------------------ */

#define G_LEAN_RANGE    0x47003cu   /* bytes: the view's lean range by ship speed (one player), */
#define G_LEAN_RANGE2   0x470041u   /* and with two players */
#define G_TIMERS        0x519d08u   /* the two players' timer pairs (Core_StepTimerPairs) */

/* Three values sliding towards their targets, a step every so many frames:
 * target, countdown, period, step, value (words). */
static const uint32_t k_slides[3] = {0x4b1f8cu, 0x4b1fbau, 0x4b1fd6u};

static void slide(uint32_t at)
{
    const int16_t d = (int16_t)(rd16(at) - rd16(at + 8));
    if (!d) return;
    const uint16_t step = d < 0 ? (uint16_t)-(int16_t)rd16(at + 6) : rd16(at + 6);
    const int16_t left = (int16_t)rd16(at + 2);
    wr16(at + 2, (uint16_t)(left - 1));
    if (left > 1) return;                             /* DEC; JG */
    wr16(at + 2, rd16(at + 4));
    wr16(at + 8, (uint16_t)(rd16(at + 8) + step));
}

/* One of the two pieces a special ship leaves when it comes apart (into a
 * free slot from Core_FindFreeSlot50); false if there was none. */
static bool ship_piece(uint16_t dir, uint16_t x, uint16_t y, uint32_t frames, uint16_t spin)
{
    const uint32_t s = free_slot50();
    if (!s) return false;
    SET(flying_model, s, life, 0x18);
    SET(flying_model, s, age, dir);
    SET(flying_model, s, x, x);
    SET(flying_model, s, y, y);
    SET(flying_model, s, at_x, 0);
    SET(flying_model, s, at_y, 0);
    SET(flying_model, s, pos[0], 0);
    SET(flying_model, s, pos[1], 0);
    SET(flying_model, s, pos[2], 0);
    SET(flying_model, s, speed[0], 0);
    SET(flying_model, s, speed[2], 0);
    SET(flying_model, s, model, 0);
    SET(flying_model, s, dx, 0);
    SET(flying_model, s, dy, 0);
    SET(flying_model, s, layer, 0);
    SET(flying_model, s, spin[0].angle, 0);
    SET(flying_model, s, spin[0].step, 0);
    SET(flying_model, s, spin[1].angle, 0);
    SET(flying_model, s, spin[2].angle, 0);
    SET(flying_model, s, spin[2].step, 0);
    SET(flying_model, s, trail_steps[0], 0);
    SET(flying_model, s, trail_steps[2], 0);
    SET(flying_model, s, vertices, 0x10);
    SET(flying_model, s, faces, 4);
    SET(flying_model, s, last, 0x5c);
    SET(flying_model, s, points, frames);
    SET(flying_model, s, models, 0x4abdf4u);
    SET(flying_model, s, speed[1], 8);
    SET(flying_model, s, spin[1].step, spin);
    SET(flying_model, s, copies, 6);
    SET(flying_model, s, trail_steps[1], 0x1e0);
    SET(flying_model, s, model_step, 4);
    SET(flying_model, s, distance, 0x3000000u);
    wr16(MODELS_COUNT, (uint16_t)(rd16(MODELS_COUNT) + 1));
    return true;
}

/* Ship1_Disassemble (0x414abb) / 0x414d51: player p's special ship comes
 * apart: where and what it was is kept, the main ship's record comes back
 * (Core_CopyRecord1/2), a sound, two pieces fly off, and the music changes
 * back if it was RAIDEN (type 9) and the other player is not. */
void ship_disassemble(unsigned p)
{
    static const rt_func copy_fn[2] = {f_4096ae, f_4096df};
    static const uint32_t ret_copy[2] = {0x414b40u, 0x414dd6u};
    PL_SET(p, parts_x, (uint16_t)((int16_t)PL_GET(p, x) >> 1));
    PL_SET(p, parts_y, (uint16_t)((int16_t)PL_GET(p, y) >> 1));
    PL_SET(p, last_ship, PL_GET(p, ship_type));
    PL_SET(p, parts_flag, 1);
    PL_SET(p, charge_wait, 0);
    PL_SET(p, charge, 0);
    PL_SET(p, wave_wait, 0);
    const uint32_t gauge = 0x4b0e04u + 0xc * p;       /* a gauge cut back if it was mid-way */
    if (rd32(gauge) >= 0x15 && rd32(gauge) < 0xc0) wr32(gauge, 0xc0);
    PL_SET(p, tilt_right, 0);
    PL_SET(p, tilt_left, 0);
    PL_SET(p, moved, 0);
    PL_SET(p, ship_type, 0);
    core_call(copy_fn[p], ret_copy[p]);
    cue(0x4bbdf8u);
    const uint16_t x = (uint16_t)((int16_t)(PL_GET(p, x) + 0x20) >> 1);
    const uint16_t y = (uint16_t)(PL_GET(p, y) * 0x1e + 0x438);
    if (ship_piece(0, x, y, 0x4abbacu, 0x1c))
        ship_piece(0xfffd, x, y, 0x4abc6cu, 0xffe4);
    if (PL_GET(p, last_ship) == 9 && PL_GET(p ^ 1, ship_type) != 9) {
        sound_stop(0xd);
    }
}

/* Player_ShipState (0x414884): the random seed moves on; three values slide;
 * each taking part player's ship speed (the main ship and type 4 take
 * player 1's `speed`) and the view's lean range; each player's timers, its shown
 * energy counts towards its energy (a special ship comes apart when it
 * shows 0) and a special ship uses up its energy. */
HAND_FN(414884)
{
    const entry_regs saved = entry_regs_save();
    core_random();
    for (int i = 0; i < 3; i++) slide(k_slides[i]);
    for (unsigned p = 0; p < 2; p++) {
        if (!(rd32(G_PLAYER_MASK) & (1u << p))) continue;
        const uint8_t type = PL_GET(p, ship_type);
        if (type == 4 || type == 0) {
            const uint16_t speed = rd16(PL_AT(p, speed));     /* a word read of the speed byte */
            PL_SET(p, ship.step_x, speed);
            PL_SET(p, ship.step_y, speed);
        }
        const uint32_t step = PL_GET(p, ship.step_x);
        PL_SET(p, lean_max, rd8(step + (rd32(G_PLAYER_MASK) == 3 ? G_LEAN_RANGE2 : G_LEAN_RANGE)));
    }
    for (unsigned p = 0; p < 2; p++) {
        timer_pairs(G_TIMERS + 0x20 * p);
        const int8_t d = (int8_t)(PL_GET(p, shown_energy) - PL_GET(p, energy));
        if (d) {
            const uint8_t shown = (uint8_t)(PL_GET(p, shown_energy) + (d < 0 ? 1 : -1));
            PL_SET(p, shown_energy, shown);
            if (!shown && PL_GET(p, ship_type)) ship_disassemble(p);
        }
    }
    for (unsigned p = 0; p < 2; p++) {
        uint16_t left = PL_GET(p, ship.drain_left);
        if (!left) continue;
        if (!--left) {
            PL_SET(p, energy, (uint8_t)(PL_GET(p, energy) - 1));
            if (PL_GET(p, energy)) left = PL_GET(p, ship.drain_period);
        }
        PL_SET(p, ship.drain_left, left);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- the ships drawn (Player_DrawShips, 0x4174fd) ----------------------------- */

#define G_GAUGES        0x4b0e04u   /* dwords, 0xc apart: each player's gauge (blinks under 0x15) */
#define G_FLAME_BURSTS  0x470860u   /* dwords: the flame burst's sprites by step */
#define G_PART_OFFSETS  0x470308u   /* by ship type, 0x20 apart: the pieces' offsets down (words) */
#define G_PART_SPRITES  0x4b0828u   /* by ship type - 1, 0xc apart: their three sprites */
#define G_PART_SPRITE_SET 0x46ff94u /* dword: the ship's entry there */
#define G_PARTS_PATH    0x1d468eu   /* in the arena: the pieces' moves, 6 bytes a frame from +1 */
#define G_SPHERE_MODELS 0x47e998u   /* dwords: the sphere's models by size (arena offsets) */
#define G_HOOK          0x46ffb0u   /* dword: the hook being called */
#define G_FACE_COUNT    0x46ffa4u   /* word: vertices to rotate, then faces to draw */
#define G_VERTICES      0x4b5d94u
#define G_PROJECTED     0x4b7504u
#define G_LENGTHS       0x4b7cd4u
#define G_EYE           0x470008u   /* dwords: x, y, z added to every vertex */
#define G_FACE_VERTS    0x4b461cu   /* dword: the vertices Render_DrawFaces reads */
#define G_FACE_CENTRE   0x4b4618u   /* words: where it centres them */
#define G_SILHOUETTE    0x4b3bb0u   /* dword: Core_DrawSilhouette's pattern */
#define G_DISC_SCALE    0x46ff5cu   /* dword: Render_Disc's scale, edge colours and centre x */
#define G_DISC_COLOURS  0x46ff74u
#define G_DISC_X        0x46ff78u
#define G_DISC_PALETTE  0x4ab444u   /* dwords: the charge disc's colours by size */
#define G_CHARGE_RATE   0x4b0caau   /* word: ship 6's charge per step of its disc */
#define G_CHARGE_DISC   0x4b0cacu   /* words, one per player: the disc's size (x 0x100) */

/* DIV r/m8: AX / d into AL (the original traps on 0 or a quotient over 0xff). */
static uint8_t div8(uint16_t ax, uint8_t d)
{
    if (!d || ax / d > 0xff) rt_divide_error();
    return (uint8_t)(ax / d);
}

static uint16_t half(uint16_t v) { return (uint16_t)((int16_t)v >> 1); }

/* The model at G_SPHERE_MODELS + `size` rotated by `angles` (Math_RotateVertices,
 * 12 vertices), moved by the eye (Core_AddVectors) and projected
 * (Core_NormaliseVectors); the angles step. */
static void sphere_model(uint32_t size, uint32_t angles)
{
    wr16(G_FACE_COUNT, 0xc);
    rotate_vertices(rd32(size + G_SPHERE_MODELS) + rd32(G_ARENA_BASE), G_VERTICES, angles);
    add_vectors(G_VERTICES, 0xc, rd32(G_EYE), rd32(G_EYE + 8), rd32(G_EYE + 4));
    normalise_vectors(G_VERTICES, 0xc, G_PROJECTED, G_LENGTHS);
    step_angles(angles);
}

/* Four faces of the projected model, centred on player p's ship. */
static void ship_faces(unsigned p, uint32_t faces)
{
    wr32(G_FACE_VERTS, G_VERTICES);
    wr16(G_FACE_COUNT, 4);
    wr16(G_FACE_CENTRE, half((uint16_t)(PL_GET(p, x) + 0x20)));
    wr16(G_FACE_CENTRE + 2, half((uint16_t)(PL_GET(p, y) + 0x24)));
    draw_faces(faces);
}

/* 0x417d74 / 0x417ee1: the sphere around player p's ship, while it waits or
 * grows: shown while either; when the wait ends it grows from its size by 4
 * up to 0x88, with a sound; its back faces are drawn. */
static void sphere_back(unsigned p)
{
    const uint32_t shown = (PL_GET(p, sphere_end) - PL_GET(p, sphere_size))
        | PL_GET(p, sphere_wait);
    PL_SET(p, sphere, shown);
    if (!shown) return;
    const uint32_t wait = PL_GET(p, sphere_wait);
    if (wait) {
        PL_SET(p, sphere_wait, wait - 1);
        if (wait == 1) {
            PL_SET(p, sphere_step, 4);
            PL_SET(p, sphere_end, 0x88);
            cue(0x4bbc18u);
        }
    }
    sphere_model(PL_GET(p, sphere_size), PL_AT(p, sphere_angles));
    ship_faces(p, 0x47eb54u);
    const uint32_t size = PL_GET(p, sphere_size);
    if (size != PL_GET(p, sphere_end))
        PL_SET(p, sphere_size, size + PL_GET(p, sphere_step));
}

/* The ship type's drawing hook, before (0) and after (1) the ship. */
static void draw_hook(unsigned p, uint32_t after, uint32_t ret)
{
    const uint32_t hook = PL_GET(p, ship.draw_hook);
    if (!hook) return;
    wr32(G_HOOK, hook);
    WR_REG(R_ESI, 4, G_HOOK);
    WR_REG(R_EAX, 4, after);
    WR_REG(R_EBX, 4, p);
    core_callind(hook, ret);
}

/* 0x417a26 / 0x417bcd: player p's ship: the sphere's back, the hook, the
 * sprite by tilt (in a silhouette while the gauge blinks or the ship
 * flashes), a flame burst or the exhaust flames, the hook again, the
 * sphere's front. */
static void ship_draw(unsigned p)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    sphere_back(p);
    draw_hook(p, 0, 0x417a45u + 0x1a7u * p);

    uint32_t frame = PL_GET(p, ship.tilt_frame0);                   /* CX; CL moves by the tilts */
    if (frame) {
        const uint8_t steps = PL_GET(p, ship.tilt_steps);
        uint8_t cl = (uint8_t)(frame - div8(PL_GET(p, tilt_right), steps));
        cl = (uint8_t)(cl + div8(PL_GET(p, tilt_left), steps));
        frame = (frame & 0xff00u) | cl;
    }
    PL_SET(p, frame, frame);
    uint32_t pattern = 0;
    const uint32_t gauge = rd32(G_GAUGES + 0xc * p);
    if (gauge && gauge < 0x15 && !(gauge & 2)) pattern = 0xdbdbdbdbu;
    const uint16_t flash = PL_GET(p, flashing);
    if (flash && !(flash & 7)) pattern = 0xbfbfbfbfu;
    const uint32_t sprite = rd32(PL_GET(p, ship.sprites) + frame * 4) + arena;
    const uint16_t x = half(PL_GET(p, x)), y = half(PL_GET(p, y));
    if (!pattern) {
        sprite_draw(sprite, x, y, 0x20, 0x24);
    } else {
        wr32(G_SILHOUETTE, pattern);
        sprite_silhouette(sprite, x, y, 0x20, 0x24);
    }

    uint32_t flame;
    bool flames = true;
    const uint16_t burst = PL_GET(p, burst);
    if (burst) {
        PL_SET(p, burst, (uint16_t)(burst - 1));
        uint32_t step = div8((uint16_t)(burst - 1), rd8(PL_AT(p, burst_rate)));
        if (step > PL_GET(p, burst_last)) {
            step = PL_GET(p, burst_last);
            if (!(rd32(G_GAME_TIME) & 2)) step++;
        }
        flame = rd32(G_FLAME_BURSTS + step * 4);
    } else {
        flame = PL_GET(p, ship.flames);
        flames = flame != 0;
        if (flames) {
            flame += PL_GET(p, ship.flame_row) * PL_GET(p, vertical);
            flame += PL_GET(p, frame) << 3;
            if (!(div8(rd8(G_GAME_TIME), rd8(0x470046u)) & 1)) flame += 4;   /* the flicker's period */
            flame = rd32(flame);
        }
    }
    if (flames)
        sprite_remap(8, flame + arena, (uint16_t)(x + 9), (uint16_t)(y + PL_GET(p, ship.flame_y)), 0xe, 0x17);

    draw_hook(p, 1, 0x417bc7u + 0x1a7u * p);
    if (PL_GET(p, sphere)) ship_faces(p, 0x47ea74u);   /* 0x417e92 / 0x417fff */
}

/* 0x417586 / 0x4177d6: the three pieces of player p's ship flying apart
 * where it came apart, along the pieces' path until its end. */
static void parts_draw(unsigned p)
{
    const uint32_t at = PL_GET(p, parts_flag);
    if (!at) return;
    const uint32_t move = at + G_PARTS_PATH + rd32(G_ARENA_BASE);
    if (!rd16(move)) {
        PL_SET(p, parts_flag, 0);
        return;
    }
    const uint32_t type = PL_GET(p, last_ship);
    const uint32_t offs = type * 0x20 + G_PART_OFFSETS;
    const uint32_t kinds = SHIP_PART_KINDS + (type - 1) * 3 * (uint32_t)sizeof(ship_part_kind);
    const uint32_t set = (type - 1) * 0xc + G_PART_SPRITES;
    wr32(G_PART_SPRITE_SET, set);
    const uint32_t arena = rd32(G_ARENA_BASE);
    const uint16_t px = PL_GET(p, parts_x), py = PL_GET(p, parts_y);
    const uint16_t y = (uint16_t)(py + rd16(offs) + rd16(move + 2));
    const uint16_t h = GET(ship_part_kind, kinds, h);
    sprite_draw(rd32(set) + arena, (uint16_t)(px - rd16(move)), y, 0x10, h);
    sprite_draw(rd32(set + 4) + arena, (uint16_t)(px + 0x10 + rd16(move)), y, 0x10, h);
    sprite_draw(rd32(set + 8) + arena, (uint16_t)(px + 8), (uint16_t)(py + rd16(offs + 2) - rd16(move + 4)),
                0x10, GET(ship_part_kind, kinds + 2 * sizeof(ship_part_kind), h));
    PL_SET(p, parts_flag, at + 6);
}

/* 0x41767f / 0x4178cf: the special ship being assembled: its three pieces
 * close in; when they meet the ship is player p's (its record, ship 4's
 * shield, RAIDEN's music unless the other player has it already). */
static void assembly_draw(unsigned p)
{
    static const rt_func copy_fn[2] = {f_4096ae, f_4096df};
    const uint16_t spread = PL_GET(p, assembly);
    if (!spread) return;
    const uint32_t type = PL_GET(p, assembling);
    const uint32_t offs = type * 0x20 + G_PART_OFFSETS;
    const uint32_t kinds = SHIP_PART_KINDS + (type - 1) * 3 * (uint32_t)sizeof(ship_part_kind);
    const uint32_t set = (type - 1) * 0xc + G_PART_SPRITES;
    wr32(G_PART_SPRITE_SET, set);
    const uint32_t arena = rd32(G_ARENA_BASE);
    const uint16_t px = PL_GET(p, x), py = PL_GET(p, y);
    const uint16_t x = half((uint16_t)(px - spread));
    const uint16_t y = (uint16_t)(half(py) + rd16(offs));
    const uint16_t h = GET(ship_part_kind, kinds, h);
    sprite_draw(rd32(set) + arena, x, y, 0x10, h);
    sprite_draw(rd32(set + 4) + arena, (uint16_t)(x + 0x10 + spread), y, 0x10, h);
    sprite_draw(rd32(set + 8) + arena, half((uint16_t)(px + 0x10)),
                (uint16_t)(half((uint16_t)(py - spread)) + rd16(offs + 2)), 0x10, GET(ship_part_kind, kinds + 2 * sizeof(ship_part_kind), h));
    const uint16_t left = (uint16_t)(PL_GET(p, assembly) - 0x12);
    PL_SET(p, assembly, left);
    if (left) return;
    PL_SET(p, tilt_right, 0);
    PL_SET(p, tilt_left, 0);
    PL_SET(p, moved, 0);
    PL_SET(p, ship_type, (uint8_t)type);
    core_call(copy_fn[p], 0x417799u + 0x250u * p);
    PL_SET(p, autopilot, 0);
    if (PL_GET(p, assembling) == 4) PL_SET(p, shield_size, 0x88);
    if (PL_GET(p, assembling) == 9) {
        PL_SET(p, bomb_wait, 0);
        if (PL_GET(p ^ 1, ship_type) != 9) sound(0x4473eb, 0);
    }
}

/* Player_DrawShips (0x4174fd): each taking part player's ship (not while it
 * cannot act, and blinking out every 8th frame when a special ship shows 1
 * energy), the pieces of a ship that came apart and a ship being assembled. */
HAND_FN(4174fd)
{
    const entry_regs saved = entry_regs_save();
    for (int p = 1; p >= 0; p--) {
        if (!(rd32(G_PLAYER_MASK) & (1u << p))) continue;
        if (!PL_GET(p, disabled)
            && !(PL_GET(p, ship_type) && PL_GET(p, shown_energy) == 1 && !(rd32(G_GAME_TIME) & 7)))
            ship_draw(p);
        parts_draw(p);
        assembly_draw(p);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* The drawing hooks (player 1's `ship.draw_hook`), EAX 0 before the ship, 1 after; EBX the
 * player. 0x41804e (ship 4): its shield, before as the sphere shrinking by 4
 * to 4 (back faces), after the front faces. */
HAND_FN(41804e)
{
    const entry_regs saved = entry_regs_save();
    const unsigned p = EBX != 0;
    if (!EAX) {
        sphere_model(PL_GET(p, shield_size), PL_AT(p, shield_angles));
        ship_faces(p, 0x47eb04u);
        const uint32_t size = PL_GET(p, shield_size);
        if (size != 4) PL_SET(p, shield_size, size - 4);
    } else {
        ship_faces(p, 0x47ea24u);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* 0x418278 (ship 6), after the ship: its charge grows a disc in front of it,
 * by the charge's steps (at most 4 a frame); past 0x1400 it starts again at
 * 0x400 with a sound; drawn every other charge. */
HAND_FN(418278)
{
    const entry_regs saved = entry_regs_save();
    const unsigned p = EBX != 0;
    if (EAX) {
        const uint16_t rate = rd16(G_CHARGE_RATE);
        if (!rate) rt_divide_error();
        uint16_t steps = (uint16_t)(PL_GET(p, charge) / rate);
        if (steps) {
            if (steps > 4) steps = 4;
            const uint32_t disc = G_CHARGE_DISC + 2 * p;
            wr16(disc, (uint16_t)(rd16(disc) + (steps << 6)));
            if (rd16(disc) >= 0x1400) {
                wr16(disc, 0x400);
                sound(0x447355, 0);
            }
            if (!(PL_GET(p, charge) & 1)) {
                const uint16_t size = (uint16_t)(rd16(disc) + 0x9a);
                const uint32_t colour = size >> 8;
                wr32(G_DISC_SCALE, colour);
                wr32(G_DISC_X, (uint32_t)(((int32_t)(int16_t)PL_GET(p, x) >> 1) + 0x10));
                wr32(G_DISC_COLOURS, rd32(G_DISC_PALETTE + colour * 4));
                render_disc((uint32_t)(int32_t)(int16_t)(size / 0x133),
                            (uint32_t)(((int32_t)(int16_t)PL_GET(p, y) >> 1) + 6));
            }
        }
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* 0x4183ca (ship 9, RAIDEN), before and after: a sound every 45 frames. */
HAND_FN(4183ca)
{
    const entry_regs saved = entry_regs_save();
    if (!(rd32(G_GAME_TIME) % 0x2d)) {
        cue(0x4bb812u);
    }
    entry_regs_restore(&saved);
    x86_ret();
}
