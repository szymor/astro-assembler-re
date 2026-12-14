/*
 * The shared helpers' plain-C cores (stage C), for the other plain-C modules:
 * small routines called from all over the core. Each keeps its register-level
 * entry (register-exact, a thin wrapper around the core) for the generated
 * callers that remain. The cores leave the registers alone; in the
 * differential build they poison what the original wrote (DIFF_POISON in
 * core.h).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Core_Random (0x408f8c, random.c): advances the seed and returns it. */
uint16_t core_random(void);

/* Core_AddEntry8 (0x4137f4, pools.c): the pair (a, b) into the first free
 * entry of the 25-entry table at 0x519c40 (a sound cue); false when full. The
 * original callers pass a in EBX and b in ECX. */
bool cue_add(uint32_t a, uint32_t b);

/* Core_FindFreeSlotN (pools.c): the first free record of each fixed table,
 * or 0 when the table is full (the original: EBP, CF). */
uint32_t free_slot200(void);     /* 0x41c033: 0x14-byte records from 0x520afc */
uint32_t free_slot100(void);     /* 0x41c27d: 0x20-byte records from 0x521a9c */
uint32_t free_slot50(void);      /* 0x41c49a: 0x5e-byte records from 0x522728 */
uint32_t free_slot30(void);      /* 0x41cb30: 0xd8-byte records from 0x524340 */
uint32_t free_slot25(void);      /* 0x41c9b2: 0x2c-byte records from 0x523ef4 */
uint32_t free_slot10(void);      /* 0x41cdb2: 0x1a0-byte records from 0x525c90 */

/* Core_FillRandomPairs (0x41cd6f) and Core_FillRandomFlags (0x41cae3)
 * (spawn.c) on the record at `rec` (the original: EBP); the flags variant ORs
 * in the low or high byte of `dx`. */
void fill_random_pairs(uint32_t rec);
void fill_random_flags(uint32_t rec, uint16_t dx);

/* Core_PickNearerPlayer (0x4422d6, init.c): the target player (the dword at
 * 0x46ffc0, its position and record) for the point y, x (the original: AX,
 * BX; the nearer one when both play). */
void pick_nearer_player(uint16_t y, uint16_t x);
