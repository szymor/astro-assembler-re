/*
 * What is drawn over the game (hud.c, text.c, shipwindow.c): the status
 * display, the texts whose letters fly in, and the players' ship windows.
 */
#pragma once
#include <stdint.h>

/* Rows of dword pairs (an AND mask, OR bits) from `from` (the next pair 8
 * bytes on, the next row `from_pitch` on) combined into `to` (the next dword
 * `step` on, the next row `pitch` on). 0 rows = 65536. */
void mask_rows(uint32_t to, uint32_t from, uint16_t rows, unsigned n, uint32_t step, uint32_t pitch, uint32_t from_pitch);

/* Text_Show (0x4161ab): the text at `text` (places and letters, 0x71 at its
 * end), each letter after its delay in the word list `delays`, in the style
 * set at 0x46ff40.. . */
void text_show(uint32_t text, uint32_t delays);
/* 0x41620f: the letters standing on the screen are drawn and count down. */
void text_letters(void);
/* 0x415f5b: the letters still flying in (or out) are drawn and move. */
void text_flying(void);

/* Player `player`'s ship window (shipwindow.c): */
/* ShipWindow1_Open (0x416d3b) / 0x416d6b: it starts to turn in. */
void ship_window_open(unsigned player);
/* Ship1_SelectOrAssemble (0x416d9b) / 0x41714c: the second fire button: opens
 * it, or closes it and assembles the ship it stands at (or takes the
 * present one apart). */
void ship_window_select(unsigned player);
/* The window's part of the HUD step (0x415362 / 0x41567b). */
void ship_window_draw(unsigned player);

/* Ship1_Disassemble (0x414abb) / 0x414d51 (player.c). */
void ship_disassemble(unsigned player);
