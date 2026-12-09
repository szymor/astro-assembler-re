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
#include "render.h"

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

/* ---- the ship state (Player_ShipState, 0x414884) ------------------------------ */

#define P1_SHOWN_ENERGY 0x47004du   /* byte: the energy shown, counting towards P1_ENERGY */
#define P1_DRAIN_PERIOD 0x470178u   /* words: frames per energy point a special ship uses, */
#define P1_DRAIN_LEFT   0x47017au   /* and frames to the next */
#define P1_LAST_SHIP    0x4700f4u   /* byte: the ship type before it came apart */
#define P1_PARTS_X      0x4700fcu   /* words: where it came apart (pixels) */
#define P1_PARTS_Y      0x4700feu
#define P1_PARTS_FLAG   0x4700f8u   /* dword */
#define G_LEAN_RANGE    0x47003cu   /* bytes: the view's lean range by ship speed (one player), */
#define G_LEAN_RANGE2   0x470041u   /* and with two players */
#define G_TIMERS        0x519d08u   /* the two players' timer pairs (Core_StepTimerPairs) */
#define G_SLIDE_COUNT   0x4abba8u   /* word: pieces flying off */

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
 * free slot from Core_FindFreeSlot50, whose address keeps the caller's
 * upper EBP); false if there was none. */
static bool ship_piece(uint32_t ret, uint16_t dir, uint16_t x, uint16_t y, uint32_t frames, uint16_t spin)
{
    core_call(f_41c49a, ret);
    if (flag(R_CF)) return false;
    const uint32_t s = EBP;
    static const uint8_t zero32[] = {0xa, 0xe, 0x26, 0x2a, 0x2e, 0x32, 0x3a, 0x52};
    static const uint8_t zero16[] = {0x12, 0x14, 0x16, 0x3e, 0x40, 0x42, 0x46, 0x48, 0x4c, 0x50};
    wr32(s, 0x18);
    wr16(s + 4, dir);
    wr16(s + 6, x);
    wr16(s + 8, y);
    for (unsigned i = 0; i < sizeof zero32; i++) wr32(s + zero32[i], 0);
    for (unsigned i = 0; i < sizeof zero16; i++) wr16(s + zero16[i], 0);
    wr16(s + 0x18, 0x10);
    wr16(s + 0x1a, 4);
    wr16(s + 0x1c, 0x5c);
    wr32(s + 0x1e, frames);
    wr32(s + 0x22, 0x4abdf4u);
    wr32(s + 0x36, 8);
    wr16(s + 0x44, spin);
    wr16(s + 0x4a, 6);
    wr16(s + 0x4e, 0x1e0);
    wr32(s + 0x56, 4);
    wr32(s + 0x5a, 0x3000000u);
    wr16(G_SLIDE_COUNT, (uint16_t)(rd16(G_SLIDE_COUNT) + 1));
    return true;
}

/* Ship1_Disassemble (0x414abb) / 0x414d51: player p's special ship comes
 * apart: where and what it was is kept, the main ship's record comes back
 * (Core_CopyRecord1/2), a sound, two pieces fly off, and the music changes
 * back if it was RAIDEN (type 9) and the other player is not. */
static void ship_disassemble(unsigned p)
{
    static const rt_func copy_fn[2] = {f_4096ae, f_4096df};
    static const uint32_t ret_copy[2] = {0x414b40u, 0x414dd6u}, ret_sound[2] = {0x414b50u, 0x414de6u};
    static const uint32_t ret_piece[2][2] = {{0x414b56u, 0x414c52u}, {0x414decu, 0x414ee8u}};
    static const uint32_t ret_music[2] = {0x414d50u, 0x414fe6u};
    pw_set(p, P1_PARTS_X, (uint16_t)((int16_t)pw(p, P1_X) >> 1));
    pw_set(p, P1_PARTS_Y, (uint16_t)((int16_t)pw(p, P1_Y) >> 1));
    pb_set(p, P1_LAST_SHIP, pb(p, P1_SHIP_TYPE));
    wr32(player_field(p, P1_PARTS_FLAG), 1);
    pw_set(p, 0x47007cu, 0);
    pw_set(p, 0x47007eu, 0);
    pw_set(p, 0x470084u, 0);
    const uint32_t gauge = 0x4b0e04u + 0xc * p;       /* a gauge cut back if it was mid-way */
    if (rd32(gauge) >= 0x15 && rd32(gauge) < 0xc0) wr32(gauge, 0xc0);
    pb_set(p, P1_TILT_RIGHT, 0);
    pb_set(p, P1_TILT_LEFT, 0);
    pb_set(p, P1_MOVED, 0);
    pb_set(p, P1_SHIP_TYPE, 0);
    core_call(copy_fn[p], ret_copy[p]);
    const uint32_t ecx = ECX;
    WR_REG(R_EBX, 4, 0x4bbdf8u);
    WR_REG(R_ECX, 4, 0);
    core_call(f_4137f4, ret_sound[p]);
    WR_REG(R_ECX, 4, ecx);
    const uint16_t x = (uint16_t)((int16_t)(pw(p, P1_X) + 0x20) >> 1);
    const uint16_t y = (uint16_t)(pw(p, P1_Y) * 0x1e + 0x438);
    if (ship_piece(ret_piece[p][0], 0, x, y, 0x4abbacu, 0x1c))
        ship_piece(ret_piece[p][1], 0xfffd, x, y, 0x4abc6cu, 0xffe4);
    if (pb(p, P1_LAST_SHIP) == 9 && pb(p ^ 1, P1_SHIP_TYPE) != 9) {
        wr32(0x556aecu, 0xd);
        core_call(f_4470f4, ret_music[p]);
    }
}

/* Player_ShipState (0x414884): the random seed moves on; three values slide;
 * each taking part player's ship speed (the main ship and type 4 take
 * P1_SPEED) and the view's lean range; each player's timers, its shown
 * energy counts towards its energy (a special ship comes apart when it
 * shows 0) and a special ship uses up its energy. */
HAND_FN(414884)
{
    const entry_regs saved = entry_regs_save();
    core_random();
    for (int i = 0; i < 3; i++) slide(k_slides[i]);
    for (unsigned p = 0; p < 2; p++) {
        if (!(rd32(G_PLAYER_MASK) & (1u << p))) continue;
        const uint8_t type = pb(p, P1_SHIP_TYPE);
        if (type == 4 || type == 0) {
            const uint16_t speed = pw(p, P1_SPEED);     /* a word read of the speed byte */
            pw_set(p, P1_STEP_X, speed);
            pw_set(p, P1_STEP_Y, speed);
        }
        const uint32_t step = pw(p, P1_STEP_X);
        pw_set(p, P1_LEAN_MAX, rd8(step + (rd32(G_PLAYER_MASK) == 3 ? G_LEAN_RANGE2 : G_LEAN_RANGE)));
    }
    for (unsigned p = 0; p < 2; p++) {
        WR_REG(R_ESI, 4, G_TIMERS + 0x20 * p);
        core_call(f_414a91, p ? 0x414a1au : 0x4149e6u);
        const int8_t d = (int8_t)(pb(p, P1_SHOWN_ENERGY) - pb(p, P1_ENERGY));
        if (d) {
            const uint8_t shown = (uint8_t)(pb(p, P1_SHOWN_ENERGY) + (d < 0 ? 1 : -1));
            pb_set(p, P1_SHOWN_ENERGY, shown);
            if (!shown && pb(p, P1_SHIP_TYPE)) ship_disassemble(p);
        }
    }
    for (unsigned p = 0; p < 2; p++) {
        uint16_t left = pw(p, P1_DRAIN_LEFT);
        if (!left) continue;
        if (!--left) {
            pb_set(p, P1_ENERGY, (uint8_t)(pb(p, P1_ENERGY) - 1));
            if (pb(p, P1_ENERGY)) left = pw(p, P1_DRAIN_PERIOD);
        }
        pw_set(p, P1_DRAIN_LEFT, left);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- the ships drawn (Player_DrawShips, 0x4174fd) ----------------------------- */

#define P1_DRAW_HOOK    0x470184u   /* dword (ship record +0x1c): the ship type's drawing hook, or 0 */
#define P1_TILT_STEPS   0x47016du   /* byte (record +5): tilt per frame of the ship's sprite */
#define P1_TILT_FRAME0  0x47016eu   /* word (record +6): the level sprite (0: the ship does not tilt) */
#define P1_SPRITES      0x470170u   /* dword (record +8): the ship's sprites by tilt */
#define P1_FLAMES       0x47017cu   /* dword (record +0x14): the exhaust flames (0: none), */
#define P1_FLAME_Y      0x470180u   /* word (record +0x18): their offset down, */
#define P1_FLAME_ROW    0x470182u   /* word (record +0x1a): and the distance between rows by P1_VERTICAL */
#define P1_FRAME        0x47018cu   /* dword: the sprite drawn (by tilt) */
#define P1_BURST        0x470198u   /* words: a flame burst's countdown, frames per step and */
#define P1_BURST_RATE   0x47019au   /* last step (bytes 0x47019a used) */
#define P1_BURST_LAST   0x47019cu
#define P1_FLASHING     0x4700a8u   /* word: the ship flashes white every 8th frame while it counts */
#define P1_ASSEMBLING   0x4700f3u   /* byte: the special ship being assembled */
#define P1_ASSEMBLY     0x4700f6u   /* word: the assembly's spread (pixels x2), down by 0x12 a frame */
#define P1_SPHERE       0x4700c8u   /* dwords: the sphere around the ship: shown, countdown to growing, */
#define P1_SPHERE_WAIT  0x4700ccu   /* model offset (in G_SPHERE_MODELS), its step and the last one; */
#define P1_SPHERE_SIZE  0x4700d0u   /* the angles (Core_StepAngles) follow at 0x4700dc */
#define P1_SPHERE_STEP  0x4700d4u
#define P1_SPHERE_END   0x4700d8u
#define P1_SPHERE_ANGLES 0x4700dcu
#define P1_SHIELD_SIZE  0x47006cu   /* dword: ship 4's shield, as the sphere (angles at 0x470070) */
#define P1_SHIELD_ANGLES 0x470070u
#define P1_CHARGE       0x47007eu   /* word: ship 6's charge */
#define G_GAUGES        0x4b0e04u   /* dwords, 0xc apart: each player's gauge (blinks under 0x15) */
#define G_FLAME_BURSTS  0x470860u   /* dwords: the flame burst's sprites by step */
#define G_PART_OFFSETS  0x470308u   /* by ship type, 0x20 apart: the pieces' offsets down (words) */
#define G_PART_HEIGHTS  0x4b067au   /* by ship type - 1, 0x30 apart: their heights (words at +0, +0x20) */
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
 * (Core_NormaliseVectors); the angles step. `ret` is the first call's return;
 * the others follow at the same distances in every copy. */
static void sphere_model(uint32_t size, uint32_t angles, uint32_t ret)
{
    WR_REG(R_ESI, 4, rd32(size + G_SPHERE_MODELS) + rd32(G_ARENA_BASE));
    WR_REG(R_EDI, 4, G_VERTICES);
    WR_REG(R_EBP, 4, angles);
    wr16(G_FACE_COUNT, 0xc);
    core_call(f_4431db, ret);
    WR_REG(R_EAX, 4, rd32(G_EYE));
    WR_REG(R_EDX, 4, rd32(G_EYE + 4));
    WR_REG(R_EBX, 4, rd32(G_EYE + 8));
    WR_REG(R_ESI, 4, G_VERTICES);
    WR_REG(R_ECX, 4, 0xc);
    core_call(f_4435ec, ret + 0x20);
    WR_REG(R_ESI, 4, G_VERTICES);
    WR_REG(R_EDI, 4, G_PROJECTED);
    WR_REG(R_EBP, 4, G_LENGTHS);
    WR_REG(R_EBX, 4, 0xc);
    core_call(f_443554, ret + 0x39);
    WR_REG(R_ESI, 4, angles);
    core_call(f_44359c, ret + 0x43);
}

/* Four faces of the projected model, centred on player p's ship. */
static void ship_faces(unsigned p, uint32_t faces)
{
    wr32(G_FACE_VERTS, G_VERTICES);
    wr16(G_FACE_COUNT, 4);
    wr16(G_FACE_CENTRE, half((uint16_t)(pw(p, P1_X) + 0x20)));
    wr16(G_FACE_CENTRE + 2, half((uint16_t)(pw(p, P1_Y) + 0x24)));
    draw_faces(faces);
}

/* 0x417d74 / 0x417ee1: the sphere around player p's ship, while it waits or
 * grows: shown while either; when the wait ends it grows from its size by 4
 * up to 0x88, with a sound; its back faces are drawn. */
static void sphere_back(unsigned p)
{
    const uint32_t f = 0x16du * p;
    const uint32_t shown = (rd32(player_field(p, P1_SPHERE_END)) - rd32(player_field(p, P1_SPHERE_SIZE)))
        | rd32(player_field(p, P1_SPHERE_WAIT));
    wr32(player_field(p, P1_SPHERE), shown);
    if (!shown) return;
    const uint32_t wait = rd32(player_field(p, P1_SPHERE_WAIT));
    if (wait) {
        wr32(player_field(p, P1_SPHERE_WAIT), wait - 1);
        if (wait == 1) {
            wr32(player_field(p, P1_SPHERE_STEP), 4);
            wr32(player_field(p, P1_SPHERE_END), 0x88);
            const uint32_t ecx = ECX;
            WR_REG(R_EBX, 4, 0x4bbc18u);
            WR_REG(R_ECX, 4, 0);
            core_call(f_4137f4, 0x417dc5u + f);
            WR_REG(R_ECX, 4, ecx);
        }
    }
    sphere_model(rd32(player_field(p, P1_SPHERE_SIZE)), player_field(p, P1_SPHERE_ANGLES), 0x417df0u + f);
    ship_faces(p, 0x47eb54u);
    const uint32_t size = rd32(player_field(p, P1_SPHERE_SIZE));
    if (size != rd32(player_field(p, P1_SPHERE_END)))
        wr32(player_field(p, P1_SPHERE_SIZE), size + rd32(player_field(p, P1_SPHERE_STEP)));
}

/* The ship type's drawing hook, before (0) and after (1) the ship. */
static void draw_hook(unsigned p, uint32_t after, uint32_t ret)
{
    const uint32_t hook = rd32(player_field(p, P1_DRAW_HOOK));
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

    uint32_t frame = pw(p, P1_TILT_FRAME0);                   /* CX; CL moves by the tilts */
    if (frame) {
        const uint8_t steps = pb(p, P1_TILT_STEPS);
        uint8_t cl = (uint8_t)(frame - div8(pb(p, P1_TILT_RIGHT), steps));
        cl = (uint8_t)(cl + div8(pb(p, P1_TILT_LEFT), steps));
        frame = (frame & 0xff00u) | cl;
    }
    wr32(player_field(p, P1_FRAME), frame);
    uint32_t pattern = 0;
    const uint32_t gauge = rd32(G_GAUGES + 0xc * p);
    if (gauge && gauge < 0x15 && !(gauge & 2)) pattern = 0xdbdbdbdbu;
    const uint16_t flash = pw(p, P1_FLASHING);
    if (flash && !(flash & 7)) pattern = 0xbfbfbfbfu;
    const uint32_t sprite = rd32(rd32(player_field(p, P1_SPRITES)) + frame * 4) + arena;
    const uint16_t x = half(pw(p, P1_X)), y = half(pw(p, P1_Y));
    if (!pattern) {
        sprite_draw(sprite, x, y, 0x20, 0x24);
    } else {
        wr32(G_SILHOUETTE, pattern);
        sprite_silhouette(sprite, x, y, 0x20, 0x24);
    }

    uint32_t flame;
    bool flames = true;
    const uint16_t burst = pw(p, P1_BURST);
    if (burst) {
        pw_set(p, P1_BURST, (uint16_t)(burst - 1));
        uint32_t step = div8((uint16_t)(burst - 1), pb(p, P1_BURST_RATE));
        if (step > pw(p, P1_BURST_LAST)) {
            step = pw(p, P1_BURST_LAST);
            if (!(rd32(G_GAME_TIME) & 2)) step++;
        }
        flame = rd32(G_FLAME_BURSTS + step * 4);
    } else {
        flame = rd32(player_field(p, P1_FLAMES));
        flames = flame != 0;
        if (flames) {
            flame += pw(p, P1_FLAME_ROW) * rd32(player_field(p, P1_VERTICAL));
            flame += rd32(player_field(p, P1_FRAME)) << 3;
            if (!(div8(rd8(G_GAME_TIME), rd8(0x470046u)) & 1)) flame += 4;   /* the flicker's period */
            flame = rd32(flame);
        }
    }
    if (flames)
        sprite_remap(8, flame + arena, (uint16_t)(x + 9), (uint16_t)(y + pw(p, P1_FLAME_Y)), 0xe, 0x17);

    draw_hook(p, 1, 0x417bc7u + 0x1a7u * p);
    if (rd32(player_field(p, P1_SPHERE))) ship_faces(p, 0x47ea74u);   /* 0x417e92 / 0x417fff */
}

/* 0x417586 / 0x4177d6: the three pieces of player p's ship flying apart
 * where it came apart, along the pieces' path until its end. */
static void parts_draw(unsigned p)
{
    const uint32_t at = rd32(player_field(p, P1_PARTS_FLAG));
    if (!at) return;
    const uint32_t move = at + G_PARTS_PATH + rd32(G_ARENA_BASE);
    if (!rd16(move)) {
        wr32(player_field(p, P1_PARTS_FLAG), 0);
        return;
    }
    const uint32_t type = pb(p, P1_LAST_SHIP);
    const uint32_t offs = type * 0x20 + G_PART_OFFSETS;
    const uint32_t heights = (type - 1) * 0x30 + G_PART_HEIGHTS;
    const uint32_t set = (type - 1) * 0xc + G_PART_SPRITES;
    wr32(G_PART_SPRITE_SET, set);
    const uint32_t arena = rd32(G_ARENA_BASE);
    const uint16_t px = pw(p, P1_PARTS_X), py = pw(p, P1_PARTS_Y);
    const uint16_t y = (uint16_t)(py + rd16(offs) + rd16(move + 2));
    const uint16_t h = rd16(heights);
    sprite_draw(rd32(set) + arena, (uint16_t)(px - rd16(move)), y, 0x10, h);
    sprite_draw(rd32(set + 4) + arena, (uint16_t)(px + 0x10 + rd16(move)), y, 0x10, h);
    sprite_draw(rd32(set + 8) + arena, (uint16_t)(px + 8), (uint16_t)(py + rd16(offs + 2) - rd16(move + 4)),
                0x10, rd16(heights + 0x20));
    wr32(player_field(p, P1_PARTS_FLAG), at + 6);
}

/* 0x41767f / 0x4178cf: the special ship being assembled: its three pieces
 * close in; when they meet the ship is player p's (its record, ship 4's
 * shield, RAIDEN's music unless the other player has it already). */
static void assembly_draw(unsigned p)
{
    static const rt_func copy_fn[2] = {f_4096ae, f_4096df};
    const uint16_t spread = pw(p, P1_ASSEMBLY);
    if (!spread) return;
    const uint32_t type = pb(p, P1_ASSEMBLING);
    const uint32_t offs = type * 0x20 + G_PART_OFFSETS;
    const uint32_t heights = (type - 1) * 0x30 + G_PART_HEIGHTS;
    const uint32_t set = (type - 1) * 0xc + G_PART_SPRITES;
    wr32(G_PART_SPRITE_SET, set);
    const uint32_t arena = rd32(G_ARENA_BASE);
    const uint16_t px = pw(p, P1_X), py = pw(p, P1_Y);
    const uint16_t x = half((uint16_t)(px - spread));
    const uint16_t y = (uint16_t)(half(py) + rd16(offs));
    const uint16_t h = rd16(heights);
    sprite_draw(rd32(set) + arena, x, y, 0x10, h);
    sprite_draw(rd32(set + 4) + arena, (uint16_t)(x + 0x10 + spread), y, 0x10, h);
    sprite_draw(rd32(set + 8) + arena, half((uint16_t)(px + 0x10)),
                (uint16_t)(half((uint16_t)(py - spread)) + rd16(offs + 2)), 0x10, rd16(heights + 0x20));
    const uint16_t left = (uint16_t)(rd16(player_field(p, P1_ASSEMBLY)) - 0x12);
    pw_set(p, P1_ASSEMBLY, left);
    if (left) return;
    pb_set(p, P1_TILT_RIGHT, 0);
    pb_set(p, P1_TILT_LEFT, 0);
    pb_set(p, P1_MOVED, 0);
    pb_set(p, P1_SHIP_TYPE, (uint8_t)type);
    core_call(copy_fn[p], 0x417799u + 0x250u * p);
    pw_set(p, P1_AUTO, 0);
    if (pb(p, P1_ASSEMBLING) == 4) wr32(player_field(p, P1_SHIELD_SIZE), 0x88);
    if (pb(p, P1_ASSEMBLING) == 9) {
        pw_set(p, 0x470086u, 0);
        if (pb(p ^ 1, P1_SHIP_TYPE) != 9) core_call(f_4473eb, 0x4177d5u + 0x250u * p);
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
        if (!pw(p, P1_DISABLED)
            && !(pb(p, P1_SHIP_TYPE) && pb(p, P1_SHOWN_ENERGY) == 1 && !(rd32(G_GAME_TIME) & 7)))
            ship_draw(p);
        parts_draw(p);
        assembly_draw(p);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* The drawing hooks (P1_DRAW_HOOK), EAX 0 before the ship, 1 after; EBX the
 * player. 0x41804e (ship 4): its shield, before as the sphere shrinking by 4
 * to 4 (back faces), after the front faces. */
HAND_FN(41804e)
{
    const entry_regs saved = entry_regs_save();
    const unsigned p = EBX != 0;
    if (!EAX) {
        sphere_model(rd32(player_field(p, P1_SHIELD_SIZE)), player_field(p, P1_SHIELD_ANGLES), 0x418088u + 0x111u * p);
        ship_faces(p, 0x47eb04u);
        const uint32_t size = rd32(player_field(p, P1_SHIELD_SIZE));
        if (size != 4) wr32(player_field(p, P1_SHIELD_SIZE), size - 4);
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
        uint16_t steps = (uint16_t)(pw(p, P1_CHARGE) / rate);
        if (steps) {
            if (steps > 4) steps = 4;
            const uint32_t disc = G_CHARGE_DISC + 2 * p;
            wr16(disc, (uint16_t)(rd16(disc) + (steps << 6)));
            if (rd16(disc) >= 0x1400) {
                wr16(disc, 0x400);
                core_call(f_447355, 0x4182cfu + 0xa1u * p);
            }
            if (!(pw(p, P1_CHARGE) & 1)) {
                const uint16_t size = (uint16_t)(rd16(disc) + 0x9a);
                const uint32_t colour = size >> 8;
                wr32(G_DISC_SCALE, colour);
                wr32(G_DISC_X, (uint32_t)(((int32_t)(int16_t)pw(p, P1_X) >> 1) + 0x10));
                wr32(G_DISC_COLOURS, rd32(G_DISC_PALETTE + colour * 4));
                render_disc((uint32_t)(int32_t)(int16_t)(size / 0x133),
                            (uint32_t)(((int32_t)(int16_t)pw(p, P1_Y) >> 1) + 6));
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
        WR_REG(R_EBX, 4, 0x4bb812u);
        WR_REG(R_ECX, 4, 0);
        core_call(f_4137f4, 0x4183ecu);
    }
    entry_regs_restore(&saved);
    x86_ret();
}
