/*
 * The effects drawn (stage C, docs/plan.md), in plain C: the per-frame steps
 * that move, animate and draw what effects.c and the others put into the
 * effect tables, each table once for layer 2 and once for layers 0 and 1
 * where it has layers (frame.c calls them in the original's order):
 *
 *   pieces    0x41bf08 / 0x41bf44  animated sprites (200 of 0x14, from 0x520afc)
 *   flashes   0x41c150             sprites, also following an object (100 of 0x20)
 *   models    0x41c29c             3D pieces, drawn with their trail (50 of 0x5e)
 *   discs     0x41c4b9 / 0x41c4f1  growing discs (0x16 bytes from 0x523978)
 *   glows     0x41c672             discs following an object (0x22 bytes from 0x523ba0)
 *   debris    0x41c790 / 0x41c7cd  rings of shrinking circles (25 of 0x2c)
 *   puffs     0x41c9d9 / 0x41ca13  smoke particles (30 of 0xd8)
 *   rings     0x41cbe0 / 0x41cc20  rings of particles (10 of 0x1a0)
 *   textures  0x41cddc             turning textured quads (0x28 bytes from 0x526cd0)
 *
 * A record is in use while its first word (dword for the pieces and flashes)
 * is not 0; the counts say how many records of each layer to look for.
 * Positions: x in pixels of the level, y in 1/30 pixels; layer 0 is not
 * scrolled and its x is halved, layers 1 and 2 scroll with the view (x minus
 * G_SCROLL_X, halved) and drift down with their layer's speed. A record ends
 * when its time runs out, its frame list ends (a negative entry) or it is
 * more than a screen away above or below.
 */
#include "core.h"
#include "render.h"

#define G_LEFT          0x46ffa4u   /* word: records still to find */
#define G_DRIFT_1       0x4b1f96u   /* words: how far layers 0-1 and 2 move down this frame */
#define G_DRIFT_2       0x4b1f98u
#define G_FRAME         0x46ffa0u
#define FRAME_STEP      0x320u      /* the particles' frame lists, per frame */

/* DIV r/m8 and IDIV r/m16 as the original: a zero divisor or a quotient out
 * of range traps. */
static uint8_t rem8(uint16_t a, uint8_t d)
{
    if (!d || a / d > 0xff) rt_divide_error();
    return (uint8_t)(a % d);
}
static uint16_t idiv16(uint16_t a, uint16_t d)
{
    const int32_t q = d ? (int16_t)a / (int16_t)d : 0;
    if (!d || q > 0x7fff || q < -0x8000) rt_divide_error();
    return (uint16_t)q;
}

static uint16_t drift(bool layer2) { return rd16(layer2 ? G_DRIFT_2 : G_DRIFT_1); }
static uint16_t scrolled(uint16_t x) { return (uint16_t)((int16_t)(uint16_t)(x - rd16(G_SCROLL_X)) >> 1); }

/* y (1/30 pixels) on the screen when within a screen and a half of it
 * (`range` more than 0x2ee0 below it). */
static bool on_screen(uint16_t y, uint32_t range, uint16_t *screen)
{
    const uint32_t v = (uint32_t)(int32_t)(int16_t)y + 0x2ee0;
    if (v >= range) return false;
    *screen = (uint16_t)(v / 0x3c - 0xc8);
    return true;
}

/* A sprite through the colour table `select` + 8, or plain if below 8. */
static void sprite(uint8_t select, uint32_t data, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    if (select < 8) sprite_draw(data, x, y, w, h);
    else sprite_remap(select - 8u, data, x, y, w, h);
}

/* A disc of radius r around (the dword 0x46ff78, y), through the colour table
 * `select` + 8, or in two colours if below 8. */
static void disc(uint8_t select, uint32_t r, uint16_t y)
{
    const uint16_t left = rd16(G_LEFT);
    if (select < 8) render_disc(r, (uint32_t)(int32_t)(int16_t)y);
    else render_blended_disc(select - 8u, r, (uint32_t)(int32_t)(int16_t)y);
    wr16(G_LEFT, left);
}

/* The records of a table in one layer group: `step` for each until `count`
 * have been found (the scan starts after `first`, the unused record 0). */
typedef bool (*in_group)(uint32_t e);
static void each(uint32_t count_at, uint32_t first, uint32_t stride, bool dword, in_group want, void (*step)(uint32_t e))
{
    const uint16_t n = rd16(count_at);
    if (!n) return;
    wr16(G_LEFT, n);
    uint32_t e = first;
    do {
        do e += stride; while (dword ? !rd32(e) : !rd16(e));
        if (want && !want(e)) continue;
        step(e);
        wr16(G_LEFT, (uint16_t)(rd16(G_LEFT) - 1));
    } while (rd16(G_LEFT));
}

/* ---- pieces (0x41bf80) ---------------------------------------------------------------
 * +0 dword the frame, +4 word wait, +6 x, +8 y, +a width, +c byte frames
 * shown, +d frames per picture, +e and +f: it shows in the first f of every e
 * frames, +10 layer, +11 colour table + 8 (below 8: none), +12 height. */
#define PIECES          0x520ae8u
#define G_PIECES_1      0x4accceu
#define G_PIECES_2      0x4accd0u

static bool piece_layer2(uint32_t e) { return rd8(e + 0x10) == 2; }
static bool piece_layer01(uint32_t e) { return rd8(e + 0x10) != 2; }

static void piece_step(uint32_t e)
{
    const bool layer2 = rd8(e + 0x10) == 2;
    wr16(e + 8, (uint16_t)(rd16(e + 8) + drift(layer2)));
    if (rd16(e + 4)) {
        wr16(e + 4, (uint16_t)(rd16(e + 4) - 1));
        return;
    }
    uint32_t frame = rd32(e);
    if (!rem8(rd8(e + 0xc), rd8(e + 0xd))) frame += 4;
    const uint32_t picture = rd32(frame);
    uint16_t y;
    if (!((int32_t)picture < 0)) {
        wr32(e, frame);
        if (on_screen(rd16(e + 8), 0x5dc1, &y)) {
            uint16_t x = rd16(e + 6);
            if (rd8(e + 0x10)) x = scrolled(x);
            if (rem8(rd8(e + 0xc), rd8(e + 0xe)) < rd8(e + 0xf))
                sprite(rd8(e + 0x11), picture + rd32(G_ARENA_BASE), x, y, rd16(e + 0xa), rd16(e + 0x12));
            wr8(e + 0xc, (uint8_t)(rd8(e + 0xc) + 1));
            return;
        }
    }
    wr32(e, 0);
    const uint32_t count = layer2 ? G_PIECES_2 : G_PIECES_1;
    wr16(count, (uint16_t)(rd16(count) - 1));
}

/* Pieces_Draw2 (0x41bf08), Pieces_Draw01 (0x41bf44). */
HAND_FN(41bf08)
{
    const entry_regs saved = entry_regs_save();
    each(G_PIECES_2, PIECES, 0x14, true, piece_layer2, piece_step);
    entry_regs_restore(&saved);
    x86_ret();
}
HAND_FN(41bf44)
{
    const entry_regs saved = entry_regs_save();
    each(G_PIECES_1, PIECES, 0x14, true, piece_layer01, piece_step);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- flashes and models: placed alone or on an object ----------------------------------
 * The place is +6 x, +8 y, or, with a dword at +a, the words its +a and +e
 * point to divided by +6 and +8 (y in 1/30 pixels), plus +12 and +14 (+14 x
 * 30). */
static bool placed(uint32_t e, bool scroll, uint16_t *x, uint16_t *y)
{
    uint16_t px, py;
    if (!rd32(e + 0xa)) {
        px = rd16(e + 6);
        py = rd16(e + 8);
        if (scroll) px = scrolled(px);
    } else {
        px = idiv16(rd16(rd32(e + 0xa)), rd16(e + 6));
        if (scroll) px = scrolled(px);
        px = (uint16_t)(px + rd16(e + 0x12));
        py = (uint16_t)((uint16_t)(idiv16(rd16(rd32(e + 0xe)), rd16(e + 8)) + rd16(e + 0x14)) * 0x3c);
    }
    if ((int16_t)py >= 0x2ee0 || (int16_t)py + 0x2ee0 < 0) return false;
    *x = px;
    *y = (uint16_t)((uint16_t)(py + 0x2ee0) / 0x3c - 0xc8);
    return true;
}

/* The age (+4) counts up from below 0 (waiting): true while it waits. */
static bool waits(uint32_t e)
{
    const uint16_t age = rd16(e + 4);
    wr16(e + 4, (uint16_t)(age + 1));
    return (int16_t)age < -1;
}

/* ---- flashes (0x41c180) -----------------------------------------------------------------
 * +0 dword the frame, +4 word age, +16 width, +18 height, +1a frames per
 * picture, +1c drawn when age & this is 0, +1e layer, +1f colour table + 8. */
#define FLASHES         0x521a7cu
#define G_FLASHES       0x4b04c8u

static void flash_step(uint32_t e)
{
    const uint8_t layer = rd8(e + 0x1e);
    if (!rd32(e + 0xa)) wr16(e + 8, (uint16_t)(rd16(e + 8) + drift(layer == 2)));
    if (waits(e)) return;
    uint32_t frame = rd32(e);
    if (!rem8(rd16(e + 4), rd8(e + 0x1a))) frame += 4;
    const uint32_t picture = rd32(frame);
    uint16_t x, y;
    if (!((int32_t)picture < 0)) {
        wr32(e, frame);
        if (rd16(e + 4) & rd16(e + 0x1c)) return;
        if (placed(e, layer != 0, &x, &y)) {
            sprite(rd8(e + 0x1f), picture + rd32(G_ARENA_BASE), x, y, rd16(e + 0x16), rd16(e + 0x18));
            return;
        }
    }
    wr32(e, 0);
    wr16(G_FLASHES, (uint16_t)(rd16(G_FLASHES) - 1));
}

/* Flashes_Draw (0x41c150). */
HAND_FN(41c150)
{
    const entry_regs saved = entry_regs_save();
    each(G_FLASHES, FLASHES, 0x20, true, NULL, flash_step);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- models (0x41c2c4) --------------------------------------------------------------------
 * +0 dword its life, +4 word age, +16 word layer, +18 vertices, +1a faces,
 * +1c the last model's offset, +1e dword the vertices, +22 the models (face
 * lists, by offset), +26, +2a, +2e its place in 3D (x, z, y) and +32.. their
 * speeds, +3e three angles with their steps, +4a the copies drawn (a trail;
 * they turn by the steps at +4c, +4e, +50), +52 dword the model's offset and
 * +56 its step, +5a the distance. */
#define MODELS          0x5226beu
#define G_MODELS        0x4abba8u
#define G_TRAIL_ANGLES  0x479618u   /* the copies' angles and steps */
#define G_MOVED         0x4b4624u   /* the vertices moved to its place */
#define G_VERTICES      0x4b5d94u
#define G_PROJECTED     0x4b7504u
#define G_LENGTHS       0x4b7cd4u
#define G_FACE_VERTS    0x4b461cu
#define G_FACE_CENTRE   0x4b4618u
#define G_ROTATION_LAST 0x443328u   /* where Math_RotateVertices keeps its last factor */

static void model_step(uint32_t e)
{
    if (!rd32(e + 0xa)) wr16(e + 8, (uint16_t)(rd16(e + 8) + drift(rd16(e + 0x16) == 2)));
    if (waits(e)) return;
    uint16_t x, y;
    if (rd16(e + 4) == rd32(e) || !placed(e, rd16(e + 0x16) != 0, &x, &y)) {
        wr32(e, 0);
        wr16(G_MODELS, (uint16_t)(rd16(G_MODELS) - 1));
        return;
    }
    wr16(G_FACE_CENTRE, x);
    wr16(G_FACE_CENTRE + 2, y);
    const uint16_t vertices = rd16(e + 0x18);
    offset_vectors(rd32(e + 0x1e), G_MOVED, vertices, rd32(e + 0x26), rd32(e + 0x2e), rd32(e + 0x2a));
    static const uint8_t trail[6] = {0x3e, 0x4c, 0x42, 0x4e, 0x46, 0x50};
    for (unsigned i = 0; i < 6; i++) wr16(G_TRAIL_ANGLES + 2 * i, rd16(e + trail[i]));
    uint16_t copies = rd16(e + 0x4a);
    do {
        wr16(G_LEFT, vertices);
        rotate_vertices(G_MOVED, G_VERTICES, G_TRAIL_ANGLES);
        add_vectors(G_VERTICES, vertices, 0, rd32(e + 0x5a), rd32(G_ROTATION_LAST));
        normalise_vectors(G_VERTICES, vertices, G_PROJECTED, G_LENGTHS);
        const uint16_t faces = rd16(e + 0x1a);
        wr16(G_LEFT, faces);
        uint32_t model = rd32(e + 0x52) & ~3u;
        if ((int32_t)model < 0) model = 0;
        if ((int16_t)model > (int16_t)rd16(e + 0x1c)) model = rd16(e + 0x1c);
        wr32(G_FACE_VERTS, G_VERTICES);
        blend_faces(rd32(model + rd32(e + 0x22)), faces);
        step_angles(G_TRAIL_ANGLES);
    } while (--copies);
    step_angles(e + 0x3e);
    for (unsigned i = 0; i < 3; i++) wr32(e + 0x26 + 4 * i, rd32(e + 0x26 + 4 * i) + rd32(e + 0x32 + 4 * i));
    wr32(e + 0x52, rd32(e + 0x52) + rd32(e + 0x56));
}

/* Models_Draw (0x41c29c). */
HAND_FN(41c29c)
{
    const entry_regs saved = entry_regs_save();
    uint32_t e = MODELS;
    for (uint16_t n = rd16(G_MODELS); n; n--) {
        do e += 0x5e; while (!rd32(e));
        model_step(e);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- discs (0x41c55f) ---------------------------------------------------------------------
 * +0 word time left, +2 x, +4 y, +6 size (x 256) and +8 its growth every +e
 * frames, +a the radius per size, +c drawn when the frame & this is 0, +f
 * frames per colour, +10 dword the colours, +14 layer, +15 colour table + 8. */
#define DISCS           0x523962u
#define G_DISCS_1       0x4ab674u
#define G_DISCS_2       0x4ab676u

static bool disc_layer2(uint32_t e) { return rd8(e + 0x14) == 2; }
static bool disc_layer01(uint32_t e) { return rd8(e + 0x14) != 2; }

/* Its size, and the radius from it. */
static uint32_t disc_size(uint16_t size, uint16_t per)
{
    wr32(0x46ff5cu, (uint32_t)size >> 8);
    return ((uint32_t)size * per + 0x8000) >> 16;
}

static void disc_step(uint32_t e)
{
    const uint8_t layer = rd8(e + 0x14);
    wr16(e + 4, (uint16_t)(rd16(e + 4) + drift(layer == 2)));
    const uint16_t left = (uint16_t)(rd16(e) - 1);
    wr16(e, left);
    uint16_t y;
    if (left) {
        if (!rem8(left, rd8(e + 0xe))) wr16(e + 6, (uint16_t)(rd16(e + 6) + rd16(e + 8)));
        const uint32_t colours = rd32(e + 0x10);
        if (!rem8(left, rd8(e + 0xf))) wr32(e + 0x10, colours + 4);
        if (on_screen(rd16(e + 4), 0x8ca0, &y)) {
            uint16_t x = rd16(e + 2);
            if (layer) x = scrolled(x);
            if (rd16(G_FRAME) & rd16(e + 0xc)) return;
            wr32(0x46ff74u, rd32(colours));
            wr32(0x46ff78u, (uint32_t)(int32_t)(int16_t)x);
            disc(rd8(e + 0x15), disc_size(rd16(e + 6), rd16(e + 0xa)), y);
            return;
        }
    }
    wr16(e, 0);
    const uint32_t count = layer == 2 ? G_DISCS_2 : G_DISCS_1;
    wr16(count, (uint16_t)(rd16(count) - 1));
}

/* Discs_Draw2 (0x41c4b9), Discs_Draw01 (0x41c4f1). */
HAND_FN(41c4b9)
{
    const entry_regs saved = entry_regs_save();
    each(G_DISCS_2, DISCS, 0x16, false, disc_layer2, disc_step);
    entry_regs_restore(&saved);
    x86_ret();
}
HAND_FN(41c4f1)
{
    const entry_regs saved = entry_regs_save();
    each(G_DISCS_1, DISCS, 0x16, false, disc_layer01, disc_step);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- glows (0x41c672) ---------------------------------------------------------------------
 * +0 word time left (the steps go by the time before it counts down), +2,
 * +6 dwords: the words x and y are taken from, +a, +c
 * what they are divided by, +e, +10 added (screen pixels), +12 size and +14
 * its growth every +1a frames, +16 the radius per size, +18 drawn when the
 * frame & this is 0, +1b frames per colour, +1c dword the colours, +20 layer,
 * +21 colour table + 8. */
#define GLOWS           0x523b7eu
#define G_GLOWS         0x4ab450u

/* Glows_Draw (0x41c672). */
HAND_FN(41c672)
{
    const entry_regs saved = entry_regs_save();
    const uint16_t n = rd16(G_GLOWS);
    if (n) {
        wr16(G_LEFT, n);
        uint32_t e = GLOWS;
        do {
            do e += 0x22; while (!rd16(e));
            const uint16_t time = rd16(e);              /* before the step */
            wr16(e, (uint16_t)(time - 1));
            if (!rd16(e)) {
                wr16(G_GLOWS, (uint16_t)(rd16(G_GLOWS) - 1));
            } else {
                if (!rem8(time, rd8(e + 0x1a))) wr16(e + 0x12, (uint16_t)(rd16(e + 0x12) + rd16(e + 0x14)));
                if (!rem8(time, rd8(e + 0x1b))) wr32(e + 0x1c, rd32(e + 0x1c) + 4);
                if (!(rd16(G_FRAME) & rd16(e + 0x18))) {
                    uint16_t x = idiv16(rd16(rd32(e + 2)), rd16(e + 0xa));
                    if (rd8(e + 0x20)) x = scrolled(x);
                    wr32(0x46ff78u, (uint32_t)(int32_t)(int16_t)(uint16_t)(x + rd16(e + 0xe)));
                    const uint16_t y = (uint16_t)(idiv16(rd16(rd32(e + 6)), rd16(e + 0xc)) + rd16(e + 0x10));
                    wr32(0x46ff74u, rd32(rd32(e + 0x1c)));
                    disc(rd8(e + 0x21), disc_size(rd16(e + 0x12), rd16(e + 0x16)), y);
                }
            }
            wr16(G_LEFT, (uint16_t)(rd16(G_LEFT) - 1));
        } while (rd16(G_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- debris (0x41c80a) --------------------------------------------------------------------
 * +0 word time left, +2 x, +4 y, +6 dword the outer size (22.10) and +a, +e
 * its growth and factor, +12 the spread and +16 how fast it closes, +1a the
 * radius per size, +1e drawn when the frame & this is 0, +20 frames per step
 * of the colours, +22 the circles, +24 dword their colours, +28 word layer,
 * +2a the wait. Each circle is a ring between two sizes, the next one the
 * spread / circles smaller (only the inner size steps on after a circle
 * too small to draw). */
#define DEBRIS          0x523ec8u
#define G_DEBRIS_1      0x4ab678u
#define G_DEBRIS_2      0x4ab67au
#define G_OUTER         0x46ff5cu   /* dwords: the circle's sizes */
#define G_INNER         0x46ff64u
#define G_RING_COLOURS  0x4ab684u

static bool debris_layer2(uint32_t e) { return rd16(e + 0x28) == 2; }
static bool debris_layer01(uint32_t e) { return rd16(e + 0x28) != 2; }

static uint32_t imul(uint32_t a, uint32_t b) { return (uint32_t)((int64_t)(int32_t)a * (int32_t)b); }
static uint32_t sar(uint32_t a, unsigned n) { return (uint32_t)((int32_t)a >> n); }

static void debris_step(uint32_t e)
{
    const bool layer2 = rd16(e + 0x28) == 2;
    wr16(e + 4, (uint16_t)(rd16(e + 4) + drift(layer2)));
    if (rd16(e + 0x2a)) {
        wr16(e + 0x2a, (uint16_t)(rd16(e + 0x2a) - 1));
        return;
    }
    const uint16_t left = (uint16_t)(rd16(e) - 1);
    wr16(e, left);
    uint16_t y;
    if (left) {
        wr32(e + 6, sar(imul(rd32(e + 6) + rd32(e + 0xa), rd32(e + 0xe)) + 0x200, 10));
        wr32(e + 0x12, rd32(e + 0x12) - rd32(e + 0x16));
        const uint16_t circles = rd16(e + 0x22);
        if (!rem8(left, rd8(e + 0x20))) wr32(e + 0x24, rd32(e + 0x24) + 4u * circles);
        if (on_screen(rd16(e + 4), 0x8ca0, &y)) {
            if (rd16(G_FRAME) & rd16(e + 0x1e)) return;
            uint16_t x = rd16(e + 2);
            if (rd16(e + 0x28)) x = scrolled(x);
            wr32(0x46ff78u, (uint32_t)(int32_t)(int16_t)x);
            wr32(0x46ff80u, (uint32_t)(int32_t)(int16_t)y);
            if (!circles) rt_divide_error();
            const uint32_t step = rd32(e + 0x12) / circles;
            wr32(G_OUTER, rd32(e + 6));
            wr32(G_INNER, rd32(e + 6) - step);
            uint32_t colours = rd32(e + 0x24);
            for (uint32_t n = circles; n; n--) {
                const uint32_t outer = rd32(G_OUTER), inner = rd32(G_INNER);
                const uint32_t r = sar(imul(outer, rd32(e + 0x1a)) + 0x80000, 20);
                uint32_t r_in = sar(imul(inner, rd32(e + 0x1a)) + 0x80000, 20);
                wr32(G_OUTER, sar(outer + 0x200, 10));
                wr32(G_INNER, sar(inner + 0x200, 10));
                if ((int32_t)r_in < 1) r_in = 1;
                if ((int32_t)rd32(G_INNER) < 1) wr32(G_INNER, 1);
                wr32(G_RING_COLOURS, rd32(colours));
                colours += 4;
                const bool drawn = (int32_t)rd32(G_OUTER) > (int32_t)rd32(G_INNER) && (int32_t)r > (int32_t)r_in;
                if (drawn) render_ring(0, r, (uint16_t)r_in, rd32(0x46ff80u));
                wr32(G_OUTER, drawn ? outer - step : outer);   /* a circle not drawn leaves the outer size */
                wr32(G_INNER, inner - step);
            }
            return;
        }
    }
    wr16(e, 0);
    const uint32_t count = layer2 ? G_DEBRIS_2 : G_DEBRIS_1;
    wr16(count, (uint16_t)(rd16(count) - 1));
}

/* Debris_Draw2 (0x41c790), Debris_Draw01 (0x41c7cd). */
HAND_FN(41c790)
{
    const entry_regs saved = entry_regs_save();
    each(G_DEBRIS_2, DEBRIS, 0x2c, false, debris_layer2, debris_step);
    entry_regs_restore(&saved);
    x86_ret();
}
HAND_FN(41c7cd)
{
    const entry_regs saved = entry_regs_save();
    each(G_DEBRIS_1, DEBRIS, 0x2c, false, debris_layer01, debris_step);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- puffs (0x41ca4d) ---------------------------------------------------------------------
 * +0 word time left, +2 x, +4 y, +6 dword the particles' places (word pairs,
 * FRAME_STEP a frame), +a word particles, +c byte layer, +d wait, +e frames
 * the places move on, +f they age when the time & this is 0, +10 a byte each:
 * the picture (0x2c: none left) and its shade (bits 6, 7). */
#define PUFFS           0x524268u
#define G_PUFFS_1       0x4acab0u
#define G_PUFFS_2       0x4acab2u
#define G_PUFF_PICTURES 0x4acab4u
#define G_AT_X          0x46ff3cu   /* words: where they are drawn from */
#define G_AT_Y          0x46ff3eu

static bool puff_layer2(uint32_t e) { return rd8(e + 0xc) == 2; }
static bool puff_layer01(uint32_t e) { return rd8(e + 0xc) != 2; }

static bool puff_on(uint32_t e)
{
    uint16_t y;
    if (!on_screen(rd16(e + 4), 0x8ca0, &y)) return false;
    uint16_t x = rd16(e + 2);
    if (rd8(e + 0xc)) x = scrolled(x);
    wr16(G_AT_X, x);
    wr16(G_AT_Y, y);
    uint32_t at = rd32(e + 6), p = e + 0x10;
    uint16_t n = rd16(e + 0xa);
    do {
        const uint8_t c = rd8(p);
        if ((c & 0x3f) != 0x2c)
            sprite_remap(8, rd32(G_PUFF_PICTURES + 4 * (c & 0x3fu)) + (c >> 6) * 0x35cu + rd32(G_ARENA_BASE),
                         (uint16_t)(rd16(at) + rd16(G_AT_X)), (uint16_t)(rd16(at + 2) + rd16(G_AT_Y)), 4, 3);
        at += 4;
        p++;
    } while (--n);
    wr32(e + 6, rd32(e + 6) + rd8(e + 0xe) * FRAME_STEP);
    if (!(rd16(e) & rd8(e + 0xf))) {
        n = rd16(e + 0xa);
        p = e + 0x10;
        do {
            if ((rd8(p) & 0x3f) != 0x2c) wr8(p, (uint8_t)(rd8(p) + 1));
            p++;
        } while (--n);
    }
    wr16(e, (uint16_t)(rd16(e) - 1));
    return rd16(e) != 0;
}

static void puff_step(uint32_t e)
{
    wr16(e + 4, (uint16_t)(rd16(e + 4) + drift(rd8(e + 0xc) == 2)));
    if (rd8(e + 0xd)) {
        wr8(e + 0xd, (uint8_t)(rd8(e + 0xd) - 1));
        return;
    }
    if (puff_on(e)) return;
    wr16(e, 0);
    const uint32_t count = rd8(e + 0xc) == 2 ? G_PUFFS_2 : G_PUFFS_1;
    wr16(count, (uint16_t)(rd16(count) - 1));
}

/* Puffs_Draw2 (0x41c9d9), Puffs_Draw01 (0x41ca13). */
HAND_FN(41c9d9)
{
    const entry_regs saved = entry_regs_save();
    each(G_PUFFS_2, PUFFS, 0xd8, false, puff_layer2, puff_step);
    entry_regs_restore(&saved);
    x86_ret();
}
HAND_FN(41ca13)
{
    const entry_regs saved = entry_regs_save();
    each(G_PUFFS_1, PUFFS, 0xd8, false, puff_layer01, puff_step);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- rings (0x41cc60) ---------------------------------------------------------------------
 * +0 word time left, +2 x, +4 y, +6 dword the particles' places (as the
 * puffs'), +a word particles, +c layer, +e wait, +10 two bytes each: the
 * frame (0x58: gone) and the picture set (an offset in 0x4acb68). */
#define RINGS           0x525af0u
#define G_RINGS_1       0x4acb64u
#define G_RINGS_2       0x4acb66u
#define G_RING_SETS     0x4acb68u
#define RING_PICTURES   0x1cd883u   /* arena */
#define G_PICTURES      0x46ff64u

static bool ring_layer2(uint32_t e) { return rd16(e + 0xc) == 2; }
static bool ring_layer01(uint32_t e) { return rd16(e + 0xc) != 2; }

static void ring_step(uint32_t e)
{
    wr16(e + 4, (uint16_t)(rd16(e + 4) + drift(rd16(e + 0xc) == 2)));
    if (rd16(e + 0xe)) {
        wr16(e + 0xe, (uint16_t)(rd16(e + 0xe) - 1));
        return;
    }
    uint16_t y;
    if (on_screen(rd16(e + 4), 0x8ca0, &y)) {
        uint16_t x = rd16(e + 2);
        if (rd16(e + 0xc)) x = scrolled(x);
        wr16(G_AT_X, (uint16_t)(x - 8));
        wr16(G_AT_Y, (uint16_t)(y - 6));
        uint32_t at = rd32(e + 6), p = e + 0x10;
        wr32(G_PICTURES, RING_PICTURES + rd32(G_ARENA_BASE));
        uint16_t n = rd16(e + 0xa);
        do {
            const uint8_t c = rd8(p);
            if (c != 0x58)
                sprite_draw(rd32(rd32(G_RING_SETS + rd8(p + 1)) + 4u * c) + rd32(G_PICTURES),
                            (uint16_t)(rd16(at) + rd16(G_AT_X)), (uint16_t)(rd16(at + 2) + rd16(G_AT_Y)), 0x10, 0xd);
            at += 4;
            p += 2;
        } while (--n);
        wr32(e + 6, rd32(e + 6) + FRAME_STEP);
        n = rd16(e + 0xa);
        p = e + 0x10;
        do {
            if (rd8(p) != 0x58) wr8(p, (uint8_t)(rd8(p) + 1));
            p += 2;
        } while (--n);
        wr16(e, (uint16_t)(rd16(e) - 1));
        if (rd16(e)) return;
    }
    wr16(e, 0);
    const uint32_t count = rd16(e + 0xc) == 2 ? G_RINGS_2 : G_RINGS_1;
    wr16(count, (uint16_t)(rd16(count) - 1));
}

/* Rings_Draw2 (0x41cbe0), Rings_Draw01 (0x41cc20). */
HAND_FN(41cbe0)
{
    const entry_regs saved = entry_regs_save();
    each(G_RINGS_2, RINGS, 0x1a0, false, ring_layer2, ring_step);
    entry_regs_restore(&saved);
    x86_ret();
}
HAND_FN(41cc20)
{
    const entry_regs saved = entry_regs_save();
    each(G_RINGS_1, RINGS, 0x1a0, false, ring_layer01, ring_step);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- textures (0x41cddc) ------------------------------------------------------------------
 * +0 word in use, +2, +6 dwords x (17.15) and y (16.16), +a, +e their speeds,
 * +12, +14, +16 the texture's half width, half height and size, +18 word its
 * angle and +1a its turn, +1c the wait, +1e it scrolls, +20 dword the
 * texture, +24 the speeds' factor (16.16). */
#define TEXTURES        0x526ca8u
#define G_TEXTURES      0x4acccc
#define G_TEX_X         0x4b3bb4u   /* Render_TextureCentred's arguments */
#define G_TEX_Y         0x4b3bb8u

static void texture_step(uint32_t e)
{
    if (rd16(e + 0x1c)) {
        wr16(e + 0x1c, (uint16_t)(rd16(e + 0x1c) - 1));
        return;
    }
    const uint32_t fx = rd32(e + 2) + rd32(e + 0xa), fy = rd32(e + 6) + rd32(e + 0xe);
    wr32(e + 2, fx);
    wr32(e + 6, fy);
    uint16_t x = (uint16_t)sar(fx + 0x8000, 15);
    const uint32_t y = sar(fy + 0x8000, 16);
    if (rd16(e + 0x1e)) x = (uint16_t)(x - rd16(G_SCROLL_X));
    x = (uint16_t)((int16_t)x >> 1);
    wr32(G_TEX_Y, y);
    wr32(G_TEX_X, (uint32_t)(int32_t)(int16_t)x);
    const uint16_t hw = rd16(e + 0x12), hh = rd16(e + 0x14);
    if ((uint16_t)(y + hh) >= (uint16_t)(0xc8 + hh) || (uint16_t)(x + hw) >= (uint16_t)(0x140 + hw)) {
        wr16(e, 0);
        wr16(G_TEXTURES, (uint16_t)(rd16(G_TEXTURES) - 1));
        return;
    }
    wr32(0x4b3bd4u, hw);
    wr32(0x4b3bdcu, hw);
    wr32(0x4b3bd8u, hh);
    wr32(0x4b3be0u, hh);
    wr32(0x4b3be4u, rd16(e + 0x16));
    wr32(0x4b3becu, 0);
    wr32(0x4b3be8u, rd32(e + 0x20));
    texture_centred(rd16(e + 0x18));
    uint16_t a = (uint16_t)(rd16(e + 0x1a) + rd16(e + 0x18));
    if ((int16_t)a < 0) a = (uint16_t)(a + 0xb40);
    if ((int16_t)a >= 0xb40) a = (uint16_t)(a - 0xb40);
    wr16(e + 0x18, a);
    for (unsigned i = 0; i < 2; i++) {
        const uint32_t v = e + 0xa + 4 * i;
        wr32(v, (uint32_t)(((int64_t)(int32_t)rd32(v) * (int32_t)rd32(e + 0x24)) >> 16));
    }
}

/* Textures_Draw (0x41cddc). */
HAND_FN(41cddc)
{
    const entry_regs saved = entry_regs_save();
    each(G_TEXTURES, TEXTURES, 0x28, false, NULL, texture_step);
    entry_regs_restore(&saved);
    x86_ret();
}
