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

#define G_INTRO_TIMER   0x47004au   /* word: the level's intro countdown (fire skips it to 0x12b) */
#define G_SCROLL_ASK    0x4b1f9cu   /* word: the scroll the players ask for this frame (+-) */
#define G_VIEW_FLAGS    0x4b3ba0u   /* word: bit 2 the ships push the view sideways */
#define G_CONTROL_SET   0x46f444u   /* dwords: each player's control scheme (offset in its reader table) */

/* Player 1's fields; player 2's are PLAYER_STRIDE further. */
#define P1_READERS      0x4700acu   /* dwords: the control readers, by scheme */
#define P1_DISABLED     0x4700a4u   /* word: frames it cannot act (P1_INVULNERABLE): fire held as it was */
#define P1_AUTO         0x4700e8u   /* word: autopilot: 0 off, 1 on, else until the controls change */
#define P1_AUTO_X       0x4700eau   /* words: where it flies, and its speeds */
#define P1_AUTO_Y       0x4700ecu
#define P1_AUTO_DX      0x4700eeu
#define P1_AUTO_DY      0x4700f0u
#define P1_SWAPPED      0x4700c4u   /* word: controls swapped (left-right, up-down) while +2 counts down */
#define P1_SWAP_LEFT    0x4700c6u
#define P1_WINDOW       0x470089u   /* byte: 1 while the ship window is open */
#define P1_WINDOW_SEL   0x470094u   /* word: the window's selection (x 0x50), its cursor and the */
#define P1_WINDOW_CUR   0x470096u   /* cursor's slot (x 8) */
#define P1_WINDOW_SLOT  0x470098u
#define P1_STEP_X       0x470168u   /* words: the ship's speed across and up and down */
#define P1_STEP_Y       0x47016au
#define P1_TILT_MAX     0x47016cu   /* byte: the most it tilts */
#define P1_TILT_RIGHT   0x470188u   /* bytes: its tilt each way, and whether it moved across */
#define P1_TILT_LEFT    0x470189u
#define P1_MOVED        0x47018au
#define P1_VERTICAL     0x470190u   /* dword: 2 moving down, 1 up, 0 neither */
#define P1_LEAN_MAX     0x47009au   /* words: the view's lean range and position */
#define P1_LEAN         0x47009cu

#define CONTROLS(p)     (P1_CONTROLS + (p) * 0x18u)

static uint16_t pw(unsigned p, uint32_t f) { return rd16(player_field(p, f)); }
static void pw_set(unsigned p, uint32_t f, uint16_t v) { wr16(player_field(p, f), v); }
static uint8_t pb(unsigned p, uint32_t f) { return rd8(player_field(p, f)); }
static void pb_set(unsigned p, uint32_t f, uint8_t v) { wr8(player_field(p, f), v); }

/* The four direction controls, and the five with fire. */
static void read_dirs(uint32_t c, uint16_t v[4])
{
    for (int i = 0; i < 4; i++) v[i] = rd16(c + 4 * i);
}

/* 0x416397 / 0x41679c: player p's controls and movement. */
static void player_move(unsigned p)
{
    static const rt_func select_fn[2] = {f_416d9b, f_41714c}, click_fn[2] = {f_44714e, f_44717c};
    static const uint32_t ret_reader[2] = {0x416426u, 0x41682bu}, ret_click[2][2] = {{0x4165acu, 0x4165c8u},
                                                                                       {0x4169b1u, 0x4169cdu}};
    static const uint32_t ret_select[2] = {0x4165e4u, 0x4169e9u};
    if (!(rd32(G_PLAYER_MASK) & (1u << p))) return;
    const uint32_t c = CONTROLS(p);

    /* Not moving across: the view's lean returns to the middle and the tilt
     * unwinds. */
    if (!pb(p, P1_MOVED)) {
        const uint16_t mid = pw(p, P1_LEAN_MAX) >> 1, lean = pw(p, P1_LEAN);
        if (lean != mid) pw_set(p, P1_LEAN, (uint16_t)(lean > mid ? lean - 1 : lean + 1));
        if (pb(p, P1_TILT_RIGHT)) pb_set(p, P1_TILT_RIGHT, (uint8_t)(pb(p, P1_TILT_RIGHT) - 1));
        else if (pb(p, P1_TILT_LEFT)) pb_set(p, P1_TILT_LEFT, (uint8_t)(pb(p, P1_TILT_LEFT) - 1));
    }

    /* The controls, through the reader of the player's scheme; while it
     * cannot act, fire stays as it was. */
    uint16_t before[4];
    read_dirs(c, before);
    const uint16_t fire_before = rd16(c + CTRL_FIRE);
    const uint32_t entry = rd32(G_CONTROL_SET + 4 * p) + player_field(p, P1_READERS);
    WR_REG(R_ESI, 4, entry);
    core_callind(rd32(entry), ret_reader[p]);
    if (pw(p, P1_DISABLED)) wr16(c + CTRL_FIRE, fire_before);
    uint16_t now[4];
    read_dirs(c, now);                                /* restored after the move */

    /* The autopilot flies it to its point, the controls ignored; it ends at
     * the point, or (mode 2) when it is on the screen and the controls
     * change. */
    const uint16_t mode = pw(p, P1_AUTO);
    if (mode) {
        const int16_t x = (int16_t)pw(p, P1_X), y = (int16_t)pw(p, P1_Y);
        bool fly = mode == 1 || x < -0x10 || y < -0xc || x > 0x250 || y > 0x160;
        if (!fly) fly = before[3] == now[3] && before[2] == now[2] && before[1] == now[1] && before[0] == now[0];
        if (fly) {
            bool moved = true;
            if (!pw(p, P1_DISABLED)) {
                moved = false;
                if ((uint16_t)(x - pw(p, P1_AUTO_X))) {
                    moved = true;
                    const uint16_t d = pw(p, P1_AUTO_DX);
                    pw_set(p, P1_X, (uint16_t)(x + ((int16_t)(x - pw(p, P1_AUTO_X)) < 0 ? d : -d)));
                }
                if ((uint16_t)(y - pw(p, P1_AUTO_Y))) {
                    moved = true;
                    const uint16_t d = pw(p, P1_AUTO_DY);
                    pw_set(p, P1_Y, (uint16_t)(y + ((int16_t)(y - pw(p, P1_AUTO_Y)) < 0 ? d : -d)));
                }
            }
            if (moved) {
                for (int i = 0; i < 4; i++) wr16(c + 4 * i, 0);
            } else {
                pw_set(p, P1_AUTO, 0);
            }
        } else {
            pw_set(p, P1_AUTO, 0);
        }
    }

    /* Swapped controls (0x416ced / 0x416d14) while they count down. */
    if (pw(p, P1_SWAPPED)) {
        pw_set(p, P1_SWAP_LEFT, (uint16_t)(pw(p, P1_SWAP_LEFT) - 1));
        if (pw(p, P1_SWAP_LEFT)) {
            const uint16_t r = rd16(c + CTRL_RIGHT), u = rd16(c + CTRL_UP);
            wr16(c + CTRL_RIGHT, rd16(c + CTRL_LEFT));
            wr16(c + CTRL_LEFT, r);
            wr16(c + CTRL_UP, rd16(c + CTRL_DOWN));
            wr16(c + CTRL_DOWN, u);
        } else {
            pw_set(p, P1_SWAPPED, (uint16_t)~pw(p, P1_SWAPPED));
        }
    }

    /* The ship window: right and left move its cursor (with a click) once
     * it has caught up with the selection. */
    if (pb(p, P1_WINDOW) == 1) {
        uint16_t sel = pw(p, P1_WINDOW_SEL), slot = 0;
        if (sel == pw(p, P1_WINDOW_CUR)) {
            if (rd16(c + CTRL_RIGHT) == 1 && sel != 0x2d0) {
                sel = (uint16_t)(sel + 0x50);
                slot = (uint16_t)(slot + 8);
                core_call(click_fn[p], ret_click[p][0]);
            }
            if (rd16(c + CTRL_LEFT) == 1 && sel) {
                sel = (uint16_t)(sel - 0x50);
                slot = (uint16_t)(slot - 8);
                core_call(click_fn[p], ret_click[p][1]);
            }
            pw_set(p, P1_WINDOW_CUR, sel);
            pw_set(p, P1_WINDOW_SLOT, slot);
        }
    }
    if (rd16(c + CTRL_FIRE2) == 1) {                  /* the ship window, or assembling */
        WR_REG(R_EBP, 2, before[0]);
        core_call(select_fn[p], ret_select[p]);
    }

    /* The move: across (tilting, and pushing the view when that is on),
     * up and down. */
    pb_set(p, P1_MOVED, 0);
    int16_t x = (int16_t)pw(p, P1_X), y = (int16_t)pw(p, P1_Y);
    const bool push = (rd16(G_VIEW_FLAGS) & 4) != 0;
    if (!pw(p, P1_DISABLED)) {
        if (rd16(c + CTRL_RIGHT) & 1) {
            if (pb(p, P1_TILT_RIGHT)) pb_set(p, P1_TILT_RIGHT, (uint8_t)(pb(p, P1_TILT_RIGHT) - 1));
            else if (pb(p, P1_TILT_LEFT) != pb(p, P1_TILT_MAX)) pb_set(p, P1_TILT_LEFT, (uint8_t)(pb(p, P1_TILT_LEFT) + 1));
            if (push) {
                pw_set(p, P1_LEAN, (uint16_t)(pw(p, P1_LEAN) - 1));
                if ((int16_t)pw(p, P1_LEAN) < 0) {
                    pw_set(p, P1_LEAN, 0);
                    wr16(G_SCROLL_ASK, (uint16_t)(rd16(G_SCROLL_ASK) + 1));
                }
            }
            x = (int16_t)(x + pw(p, P1_STEP_X));
            pb_set(p, P1_MOVED, 1);
        }
        if (rd16(c + CTRL_LEFT) & 1) {
            if (pb(p, P1_TILT_LEFT)) pb_set(p, P1_TILT_LEFT, (uint8_t)(pb(p, P1_TILT_LEFT) - 1));
            else if (pb(p, P1_TILT_RIGHT) != pb(p, P1_TILT_MAX)) pb_set(p, P1_TILT_RIGHT, (uint8_t)(pb(p, P1_TILT_RIGHT) + 1));
            if (push) {
                pw_set(p, P1_LEAN, (uint16_t)(pw(p, P1_LEAN) + 1));
                if (pw(p, P1_LEAN) > pw(p, P1_LEAN_MAX)) {
                    pw_set(p, P1_LEAN, pw(p, P1_LEAN_MAX));
                    wr16(G_SCROLL_ASK, (uint16_t)(rd16(G_SCROLL_ASK) - 1));
                }
            }
            x = (int16_t)(x - pw(p, P1_STEP_X));
            pb_set(p, P1_MOVED, (uint8_t)(pb(p, P1_MOVED) ^ 1));
        }
        uint32_t vertical = 0;
        if (rd16(c + CTRL_DOWN) & 1) {
            y = (int16_t)(y + pw(p, P1_STEP_Y));
            vertical += 2;
        }
        if (rd16(c + CTRL_UP) & 1) {
            y = (int16_t)(y - pw(p, P1_STEP_Y));
            vertical += 1;
        }
        if (vertical == 3) vertical = 0;
        wr32(player_field(p, P1_VERTICAL), vertical);
    }
    for (int i = 0; i < 4; i++) wr16(c + 4 * i, now[i]);

    /* Kept within the playfield (not under the autopilot); at the sides the
     * view's lean goes to that side's end. */
    if (!pw(p, P1_AUTO)) {
        if (x < -0x10) {
            x = -0x10;
            if (push) pw_set(p, P1_LEAN, pw(p, P1_LEAN_MAX));
        }
        if (y < -0xc) y = -0xc;
        if (x > 0x250) {
            x = 0x250;
            if (push) pw_set(p, P1_LEAN, 0);
        }
        if (y > 0x160) y = 0x160;
    }
    pw_set(p, P1_X, (uint16_t)x);
    pw_set(p, P1_Y, (uint16_t)y);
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
    if ((rd32(G_PLAYER_MASK) & 1) && !pw(0, P1_DISABLED)) core_call(f_4328ef, 0x41637bu);
    if ((rd32(G_PLAYER_MASK) & 2) && !pw(1, P1_DISABLED)) core_call(f_432974, 0x416396u);
    entry_regs_restore(&saved);
    x86_ret();
}
