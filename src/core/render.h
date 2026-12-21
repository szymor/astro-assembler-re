/*
 * The renderer's plain-C routines (stage C), for the other plain-C modules.
 * Positions and sizes are 16-bit, as the original passes them.
 */
#pragma once
#include <stdint.h>

/* Core_DrawSprite (0x442454): the RLE sprite at `data` (an address in emulated
 * memory), top left at (x, y), size w x h, clipped to the 320x200 frame. */
void sprite_draw(uint32_t data, uint16_t x, uint16_t y, uint16_t w, uint16_t h);
/* Core_DrawSilhouette (0x4425dc): the same sprite's shape filled with the
 * pattern at 0x4b3bb0. */
void sprite_silhouette(uint32_t data, uint16_t x, uint16_t y, uint16_t w, uint16_t h);
/* Core_DrawSpriteRemap (0x442758): the sprite blended with the screen
 * through the colour table at the dword 0x46ffd4 + select. */
void sprite_remap(uint32_t select, uint32_t data, uint16_t x, uint16_t y, uint16_t w, uint16_t h);

/* The polygon fillers (0x44392c, 0x443d40): `count` points at the dword
 * 0x46ff5c through the offset list for that count, filled with the colour at
 * 0x46ff78 or blended through the colour table at the dword 0x46ffd8 + select. */
void polygon_fill(uint32_t count);
void polygon_blend(uint32_t select, uint32_t count);

/* Render_Disc (0x4428cb): a disc of radius r around (the dword 0x46ff78, y)
 * in the colours at 0x46ff74, scaled by 0x46ff5c (disc.c). */
void render_disc(uint32_t r, uint32_t y);

/* Render_DrawFaces (0x44360c): the 0x46ffa4 faces at `faces` (faces.c). */
void draw_faces(uint32_t faces);

/* Render_TextureCentred (0x442e98): the texture set up at 0x4b3bb4.. centred
 * in its quad, rotated by `angle` (texture.c). */
void texture_centred(uint32_t angle);
/* Render_TextureAffine (0x442ecc): the same with its half size and offsets set
 * up by the caller too. */
void texture_affine(uint32_t angle);

/* Render_SpanShape (0x44413a): the shape whose arguments are at 0x4b3b80.. and
 * 0x46ff6c (shape.c). */
void span_shape(void);

/* Render_BlendedDisc (0x442b14) and Render_BlendedRing (0x442c57): Render_Disc's
 * disc blended through the colour table at the dword 0x46ffd8 + select, and a
 * ring of radius r with an inner radius (disc.c). */
void render_blended_disc(uint32_t select, uint32_t r, uint32_t y);
void render_ring(uint32_t select, uint32_t r, uint16_t inner, uint32_t y);

/* Render_BlendFaces (0x443859): n faces at `faces`, in that order, blended
 * through the first colour table; Core_OffsetVectors (0x4435fc): n vectors
 * from `from` to `to` with (x, y, z) added (faces.c). n = 0 runs 2^32 times. */
void blend_faces(uint32_t faces, uint32_t n);
void offset_vectors(uint32_t from, uint32_t to, uint32_t n, uint32_t x, uint32_t y, uint32_t z);
