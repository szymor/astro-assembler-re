/*
 * What explosions are made of (effects.c): an animated piece, a puff of
 * smoke, a ring, flying debris, and the bursts, scripted groups of pieces.
 * Each goes into a free record of its own table; the functions return false
 * when the table is full. Positions: x in pixels of the level, y in 1/30
 * pixels. Layers 0 (its x halved, not scrolled), 1 and 2 are drawn in that
 * order around the game's objects.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* An animated piece (200 records, Core_FindFreeSlot200): its frame list, the
 * frame to wait for, its position; the rest by kind (+0xa, +0x12 and the bytes
 * from +0xd). */
typedef struct {
    uint16_t w, h;
    uint8_t d, e, f, layer, last;
} piece_kind;
bool piece(uint32_t frames, uint16_t wait, uint16_t x, uint16_t y, const piece_kind *k);

/* A puff of `n` smoke particles (30 records). */
typedef struct {
    uint16_t life, n;
    uint8_t layer, e, f;
    uint16_t flags;             /* or'ed into the particles' random flags */
} puff_kind;
bool puff(uint16_t x, uint16_t y, const puff_kind *k);

/* A ring of `n` particles (10 records), after `wait` frames. */
#define RING_WIDE  0x229d24u    /* its table, by arena offset */
#define RING_CLOSE 0x218a24u
bool ring(uint32_t table, uint16_t n, uint16_t x, uint16_t y, uint16_t layer, uint16_t wait);

/* A spray of debris (25 records). */
typedef struct {
    uint16_t n, after;
    uint32_t v[6];              /* speeds and spreads, in the record's order (+6..) */
    uint16_t pieces;
    uint32_t pictures;
} debris_kind;
extern const debris_kind k_debris_small, k_debris_medium, k_debris_large, k_debris_wide, k_debris_boss, k_debris_final;
bool debris(uint16_t x, uint16_t y, uint16_t layer, const debris_kind *k);

/* A burst: pieces thrown around the centre at random angles and distances, in
 * the order of a script (0x41c05a). */
typedef enum {
    BURST_SMALL, BURST_SMALL2, BURST_MEDIUM, BURST_MEDIUM2, BURST_LARGE, BURST_LARGE2, BURST_HUGE, BURST_SHIP, BURST_BOMB,
    BURST_BOSS2, BURST_BOSS3, BURST_SEGMENT, BURST_HEAD, BURST_TAIL, BURST_BOSS5, BURST_FINAL, BURST_FINAL_DOME, BURSTS
} burst_kind;
/* The centre (words at 0x4accdc.. and 0x4accd4..: pixels, and x with y in
 * 1/30), kept where the original keeps it. */
#define G_AT_X   0x4accdcu
#define G_AT_Y   0x4accdeu
#define G_AT_FX  0x4accd4u
#define G_AT_FY  0x4accd6u
void burst_at(uint16_t x, uint16_t y);              /* 0x4accdc, 0x4accde */
void burst_at_fine(uint16_t fx, uint16_t fy);       /* 0x4accd4, 0x4accd6 */
void burst_layer(uint8_t layer);                    /* for the bursts from now on */
void burst(burst_kind kind);

/* 0x429182: a large explosion in layer 2 at (x, y in 1/30). */
void explosion(uint16_t x, uint16_t fy);

/* A sound's pan for a level x: its place on the screen. */
uint32_t pan_of(uint16_t x);
