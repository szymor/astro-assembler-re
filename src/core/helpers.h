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

/* Core_NextFrames (0x413849, tables.c): the 16 colour animations' next
 * frames copied into the palette from its colour 240. */
void next_frames(void);
uint32_t code_rd32(uint32_t va);   /* codedata.c: the tables in the code section */

/* Core_FindFreeSlotN (pools.c): the first free record of each fixed table,
 * or 0 when the table is full (the original: EBP, CF). */
uint32_t free_slot200(void);     /* 0x41c033: 0x14-byte records from 0x520afc */
uint32_t free_slot100(void);     /* 0x41c27d: 0x20-byte records from 0x521a9c */
uint32_t free_slot50(void);      /* 0x41c49a: 0x5e-byte records from 0x52271c */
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

/* The 3D helpers (math.c, vectors.c). Their register-level entries run the
 * same worker on the CPU's registers, so these cores are only called from
 * plain C: in the differential build they also poison the argument registers
 * the original callers set. */
/* Math_RotateVertices (0x4431db) and Math_RotateVerticesScaled (0x44334b):
 * the word at 0x46ffa4 vertices (three dwords each) from `from` rotated by
 * the three angles at `angles` into `to` (the original: ESI, EDI, EBP); the
 * scaled variant scales the results back by 2^14. */
void rotate_vertices(uint32_t from, uint32_t to, uint32_t angles);
void rotate_vertices_scaled(uint32_t from, uint32_t to, uint32_t angles);
/* Core_AddVectors (0x4435ec): (x, y, z) added to the n vectors at `at` (the
 * original: ESI, ECX, EAX, EBX, EDX; n = 0 runs 2^32 times). */
void add_vectors(uint32_t at, uint32_t n, uint32_t x, uint32_t y, uint32_t z);
/* Core_NormaliseVectors (0x443554): the n vectors at `from` projected to
 * word pairs at `to`, their squared lengths as dwords at `lengths` (the
 * original: ESI, EBX, EDI, EBP). */
void normalise_vectors(uint32_t from, uint32_t n, uint32_t to, uint32_t lengths);
/* Core_StepAngles (0x44359c): the three angles at `at` advance by their steps,
 * wrapped into [0, 0xb40) (the original: ESI). */
void step_angles(uint32_t at);
/* Core_SortDescending (0x4438bc): the dwords at `keys` from byte offset lo to
 * hi sorted descending, the dwords at `vals` moved along (the original: EBP,
 * EAX, EBX, ECX). */
void sort_descending(uint32_t keys, uint32_t vals, uint32_t lo, uint32_t hi);
/* Core_ProjectPoints (0x41be2a): n word pairs at `points` transformed by the
 * object at `obj` into the screen table at 0x4b1b2a (the original: EDI, CX,
 * EBP). */
void project_points(uint32_t points, uint16_t n, uint32_t obj);

/* Math_VectorAngle (0x42aab2, math.c): the angle of the vector (x, y) (the
 * original: ECX, EDX; the vector also goes to 0x46ffc8 / 0x46ffcc). */
uint16_t vector_angle(uint32_t x, uint32_t y);

/* Math_PlanMove3D (0x41faa8, only called from here now): the move from the
 * point at `from` to the one at `to` at the speed in 0x46ff6c: the velocity
 * at `vel`, and `to` where its whole frames end. */
void plan_move(uint32_t from, uint32_t to, uint32_t vel);

/* Per-frame steps and small table routines (lists.c, tables.c, stage.c,
 * init.c, spawn.c): one worker on a register set each, which the core runs
 * on a copy of the registers (poisoning what it changed, and the argument
 * registers, in the differential build). */
void step_entries_a(void);       /* 0x419446: entries from 0x51db34 (stride 0xc) */
void step_entries_b(void);       /* 0x419971: entries from 0x51e3c4 (stride 0xc) */
void step_entries_c(void);       /* 0x41abba: entries from 0x51ef10 (stride 0x24) */
void step_entries24(void);       /* 0x419819: entries from 0x51e070 (stride 0x18) */
void step_entries14(void);       /* 0x41aa6d: entries from 0x51ed90 (stride 0xe) */
void clear_finished_a(void);     /* 0x41a93d: entries from 0x51e700 (stride 0xc) */
void clear_finished_b(void);     /* 0x41b026: entries from 0x51f354 (stride 0xe) */
/* Core_StepTimerPairs (0x414a91): the eight (counter, flag) word pairs at `at`. */
void timer_pairs(uint32_t at);
/* Core_LookupSigned (0x41b740): the angle (the original's BX) towards the
 * offset at 0x46ffc8 / 0x46ffcc, divided by `divisor` (EBX). */
uint16_t lookup_signed(uint32_t divisor);
/* Core_CopyRows (0x409818): `rows` rows of 16 dwords from `from` to `to`, the
 * destination skipping 0x330 bytes after each (ESI, EDI, CX; 0 rows = 65536). */
void copy_rows(uint32_t from, uint32_t to, uint16_t rows);
/* Core_StartObject28 (0x41bea9): a new entry of the 28-byte table after
 * 0x520220 with the dwords a2, a6 (ECX, EAX), the words w16, w18 (BX, DX)
 * and the direction of the sine/cosine table offset `angle` (EDI). */
void start_object28(uint32_t a2, uint32_t a6, uint16_t w16, uint16_t w18, uint32_t angle);

/* The sound helpers (sound.c). */
/* One of the helpers at 0x447222.. by its address (sound.c lists them): sets
 * up its sound ids, flags and pan or volume and plays (Sound_PlayFromList);
 * `arg` stands for the caller's EAX (a pan) or ECX (a volume) where the
 * helper takes one. */
void sound(uint32_t helper, uint32_t arg);
/* The same for a helper that takes both a pan and a volume. */
void sound_panned(uint32_t helper, uint32_t pan, uint32_t volume);
/* 0x44763b: the sounds of `list` one after the other (an entry of ten). */
void sound_sequence(uint32_t pan, uint32_t volume, uint32_t list);
/* Sound_PlayFromList (0x44705b) on the list the caller set up (0x5188ec..). */
void sound_play_list(void);
/* 0x4470f4: the shell's Sound_Stop for sound `id` (as the caller's store
 * at 0x556aec). */
void sound_stop(uint32_t id);
/* 0x44703d: the music's volume goes to `percent` (20.12) of the player's
 * setting in `frames` frames. */
void music_fade(uint32_t percent, uint32_t frames);

/* The enemies' aim and bullets (init.c, stage.c). */
/* Core_PlayerDistance (0x41b494): the target player for the point y, x (AX,
 * BX; Core_PickNearerPlayer), the aim at 0x46ffc8 / 0x46ffcc and the point
 * times 16 at 0x46ff64; true (the original's CF clear) when the point is on
 * screen and the distance (16.16, in `dist`: the original's EBX) is above
 * 0x100000. */
bool player_distance(uint16_t y, uint16_t x, uint32_t *dist);
/* The bullet spawner (0x41b563): bullets of `type` (EDI) along the aim, at
 * the distance `dist` (EBX, as Core_PlayerDistance leaves it), with the
 * muzzle effect, angle offset and spread pairs set at 0x46ff40.. . */
void spawn_bullets(uint32_t dist, uint32_t type);
/* 0x41b6e8: `n` bullets of `type` from the point Core_PlayerDistance left, the
 * first at `angle`, each `step` further; with the muzzle effect. */
void spawn_fan(uint16_t angle, uint16_t step, uint16_t n, uint32_t type);
/* 0x41bc3e: a hazard (a shape of the table at 0x51fd6e) at the point (x, y)
 * (the original: CX, AX; nothing when y is outside 0..0x15e), moving at
 * `angle` (BX), of `type` (DX), with the values the caller set at 0x46ff3c..
 * 0x46ff48, and the muzzle effect 0x46ff84 names (0: none). */
void hazard_spawn(uint16_t x, uint16_t y, uint16_t angle, uint16_t type);

/* An angle wrapped once into [0, 0x2d0) (Core_WrapAngle16, 0x41b54b), and a
 * byte offset into the sine table into [0, 0xb40) (Core_WrapIndex, 0x41cf6b). */
static inline uint16_t wrap_angle(uint16_t a)
{
    if ((int16_t)a < 0) a = (uint16_t)(a + 0x2d0);
    return (int16_t)a >= 0x2d0 ? (uint16_t)(a - 0x2d0) : a;
}
static inline uint32_t wrap_index(uint32_t a)
{
    if ((int32_t)a < 0) a += 0xb40;
    return (int32_t)a >= 0xb40 ? a - 0xb40 : a;
}

/* The scan of the players' shots (0x435cd4, collide.c) for the level script's
 * boxed object m with the box l..r, t..b; true when those objects are gone. */
bool shots_against_mover(uint32_t m, uint16_t l, uint16_t t, uint16_t r, uint16_t b);

/* 0x427312 (bigenemy.c): the next path of the big enemy at e, picked at random:
 * its start and first point into the record; returns the place in the path. */
uint32_t big_enemy_path(uint32_t e);
