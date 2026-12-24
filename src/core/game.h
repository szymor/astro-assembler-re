/*
 * Named views of the game state that the hand-written core functions use:
 * the emulated memory addresses of fields whose meaning is known (see
 * docs/modules.md, "Game logic", and re/symbols.tsv). Fields still unknown
 * stay as plain addresses in the code, with a comment where it helps.
 *
 * Coordinates: x and y are 16-bit words in half pixels of a playfield 400
 * pixels wide; the view scrolls sideways over it by G_SCROLL_X.
 */
#pragma once
#include <stdint.h>

/* ---- the frame ------------------------------------------------------------- */
#define G_GAME_TIME     0x46ffa0u   /* dword: gameplay frames since the game began (not reset per level) */
#define G_RANDOM_SEED   0x46ffa6u   /* word: Core_Random's state */
#define G_SCROLL_X      0x4b1f9au   /* word: horizontal scroll of the view over the playfield */
#define G_ARENA_BASE    0x556ac8u   /* dword: the level data's arena (also in astro.h) */
#define G_PLAYER_MASK   0x46ffe4u   /* dword: bit 0 player 1 takes part, bit 1 player 2 */

/* ---- players ------------------------------------------------------------------
 * The players' records are the `player_state` layout (state.h: PL_GET, PL_SET,
 * PL_AT); player 2's is player 1's plus PLAYER_STRIDE, and player_field()
 * moves an address in player 1's record (a field picked at run time, from a
 * table) to the given player (0 or 1). */
#define PLAYER_STRIDE   0x158u
static inline uint32_t player_field(unsigned player, uint32_t p1_field) { return p1_field + player * PLAYER_STRIDE; }

#define P1_CONTROLS         0x55c980u   /* six words 4 bytes apart: player 1's controls (2-bit history), in this order: */
#define CTRL_RIGHT          0x00u
#define CTRL_LEFT           0x04u
#define CTRL_UP             0x08u
#define CTRL_DOWN           0x0cu
#define CTRL_FIRE           0x10u
#define CTRL_FIRE2          0x14u       /* opens the ship window / assembles */
#define P2_CONTROLS         0x55c998u
#define G_KEY_HISTORY       0x55cab0u   /* 256 bytes: per key, the 2-bit history (previous, current) */
#define G_KEY_STATE         0x55c9b0u   /* 256 bytes: the keys as the shell read them (bit 7 = down) */
#define G_KEY_LAYOUTS       0x46f450u   /* four lists of six key codes, one per control layout */

/* The player the enemies aim at (Core_PickNearerPlayer). */
#define G_TARGET_X      0x46fffcu   /* word */
#define G_TARGET_Y      0x46fffeu   /* word */
#define G_TARGET_RECORD 0x470000u   /* dword: a pointer into that player's record */
#define G_TARGET_PLAYER 0x470004u   /* dword: 0 player 1, 4 player 2 */

/* ---- the hall of fame -------------------------------------------------------- */
#define G_HALL_OF_FAME  0x46f498u   /* 8 entries of 8 bytes: name, score (dword at +4), best first */
