/* The pickups (pickups.c). */
#pragma once
#include <stdint.h>

/* Player `player` (0 or 1) takes a pickup of `kind` (0-0x1f) at (x, y) on the
 * screen (640x400). */
void pickup_take(unsigned player, uint32_t kind, uint16_t x, uint16_t y);

/* An extra life (0x4240b6, 0x4243a6): a pickup, or the score. */
void extra_life(unsigned player);
