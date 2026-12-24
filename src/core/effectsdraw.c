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
 * piece_record: an animated sprite. */

static bool piece_layer2(uint32_t e) { return GET(piece_record, e, layer) == 2; }
static bool piece_layer01(uint32_t e) { return GET(piece_record, e, layer) != 2; }

static void piece_step(uint32_t e)
{
    const bool layer2 = GET(piece_record, e, layer) == 2;
    SET(piece_record, e, y, (uint16_t)(GET(piece_record, e, y) + drift(layer2)));
    if (GET(piece_record, e, wait)) {
        SET(piece_record, e, wait, (uint16_t)(GET(piece_record, e, wait) - 1));
        return;
    }
    uint32_t frame = GET(piece_record, e, frame);
    if (!rem8(GET(piece_record, e, shown), GET(piece_record, e, every))) frame += 4;
    const uint32_t picture = rd32(frame);
    uint16_t y;
    if (!((int32_t)picture < 0)) {
        SET(piece_record, e, frame, frame);
        if (on_screen(GET(piece_record, e, y), 0x5dc1, &y)) {
            uint16_t x = GET(piece_record, e, x);
            if (GET(piece_record, e, layer)) x = scrolled(x);
            if (rem8(GET(piece_record, e, shown), GET(piece_record, e, blink_every)) < GET(piece_record, e, blink_on))
                sprite(GET(piece_record, e, blend), picture + rd32(G_ARENA_BASE), x, y,
                       GET(piece_record, e, w), GET(piece_record, e, h));
            SET(piece_record, e, shown, (uint8_t)(GET(piece_record, e, shown) + 1));
            return;
        }
    }
    SET(piece_record, e, frame, 0);
    const uint32_t count = layer2 ? PIECES_COUNT2 : PIECES_COUNT1;
    wr16(count, (uint16_t)(rd16(count) - 1));
}

/* Pieces_Draw2 (0x41bf08), Pieces_Draw01 (0x41bf44). */
HAND_FN(41bf08)
{
    const entry_regs saved = entry_regs_save();
    each(PIECES_COUNT2, PIECES, sizeof(piece_record), true, piece_layer2, piece_step);
    entry_regs_restore(&saved);
    x86_ret();
}
HAND_FN(41bf44)
{
    const entry_regs saved = entry_regs_save();
    each(PIECES_COUNT1, PIECES, sizeof(piece_record), true, piece_layer01, piece_step);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- flashes and models: placed alone or on an object ----------------------------------
 * The two records begin alike (flash_record's names serve both). The place is
 * x, y, or, with an address in at_x, the words at_x and at_y point to divided
 * by x and y (y in 1/30 pixels), plus dx and dy (dy x 30). */
static bool placed(uint32_t e, bool scroll, uint16_t *x, uint16_t *y)
{
    uint16_t px, py;
    if (!GET(flash_record, e, at_x)) {
        px = GET(flash_record, e, x);
        py = GET(flash_record, e, y);
        if (scroll) px = scrolled(px);
    } else {
        px = idiv16(rd16(GET(flash_record, e, at_x)), GET(flash_record, e, x));
        if (scroll) px = scrolled(px);
        px = (uint16_t)(px + GET(flash_record, e, dx));
        py = idiv16(rd16(GET(flash_record, e, at_y)), GET(flash_record, e, y));
        py = (uint16_t)((uint16_t)(py + GET(flash_record, e, dy)) * 0x3c);
    }
    if ((int16_t)py >= 0x2ee0 || (int16_t)py + 0x2ee0 < 0) return false;
    *x = px;
    *y = (uint16_t)((uint16_t)(py + 0x2ee0) / 0x3c - 0xc8);
    return true;
}

/* The age counts up from below 0 (waiting): true while it waits. */
static bool waits(uint32_t e)
{
    const uint16_t age = GET(flash_record, e, age);
    SET(flash_record, e, age, (uint16_t)(age + 1));
    return (int16_t)age < -1;
}

/* ---- flashes (0x41c180) -----------------------------------------------------------------
 * flash_record. */

static void flash_step(uint32_t e)
{
    const uint8_t layer = GET(flash_record, e, layer);
    if (!GET(flash_record, e, at_x)) SET(flash_record, e, y, (uint16_t)(GET(flash_record, e, y) + drift(layer == 2)));
    if (waits(e)) return;
    uint32_t frame = GET(flash_record, e, frame);
    if (!rem8(GET(flash_record, e, age), rd8(AT(flash_record, e, every)))) frame += 4;
    const uint32_t picture = rd32(frame);
    uint16_t x, y;
    if (!((int32_t)picture < 0)) {
        SET(flash_record, e, frame, frame);
        if (GET(flash_record, e, age) & GET(flash_record, e, mask)) return;
        if (placed(e, layer != 0, &x, &y)) {
            sprite(GET(flash_record, e, blend), picture + rd32(G_ARENA_BASE), x, y,
                   GET(flash_record, e, w), GET(flash_record, e, h));
            return;
        }
    }
    SET(flash_record, e, frame, 0);
    wr16(FLASHES_COUNT, (uint16_t)(rd16(FLASHES_COUNT) - 1));
}

/* Flashes_Draw (0x41c150). */
HAND_FN(41c150)
{
    const entry_regs saved = entry_regs_save();
    each(FLASHES_COUNT, FLASHES, sizeof(flash_record), true, NULL, flash_step);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- models (0x41c2c4) --------------------------------------------------------------------
 * flying_model: a trail of `copies`, each turned by trail_steps from the one
 * before. */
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
    if (!GET(flying_model, e, at_x))
        SET(flying_model, e, y, (uint16_t)(GET(flying_model, e, y) + drift(GET(flying_model, e, layer) == 2)));
    if (waits(e)) return;
    uint16_t x, y;
    if (GET(flying_model, e, age) == GET(flying_model, e, life) || !placed(e, GET(flying_model, e, layer) != 0, &x, &y)) {
        SET(flying_model, e, life, 0);
        wr16(MODELS_COUNT, (uint16_t)(rd16(MODELS_COUNT) - 1));
        return;
    }
    wr16(G_FACE_CENTRE, x);
    wr16(G_FACE_CENTRE + 2, y);
    const uint16_t vertices = GET(flying_model, e, vertices);
    offset_vectors(GET(flying_model, e, points), G_MOVED, vertices,
                   GET(flying_model, e, pos[0]), GET(flying_model, e, pos[2]), GET(flying_model, e, pos[1]));
    for (unsigned i = 0; i < 3; i++) {
        wr16(G_TRAIL_ANGLES + 4 * i, GET(flying_model, e, spin[i].angle));
        wr16(G_TRAIL_ANGLES + 4 * i + 2, GET(flying_model, e, trail_steps[i]));
    }
    uint16_t copies = GET(flying_model, e, copies);
    do {
        wr16(G_LEFT, vertices);
        rotate_vertices(G_MOVED, G_VERTICES, G_TRAIL_ANGLES);
        add_vectors(G_VERTICES, vertices, 0, GET(flying_model, e, distance), rd32(G_ROTATION_LAST));
        normalise_vectors(G_VERTICES, vertices, G_PROJECTED, G_LENGTHS);
        const uint16_t faces = GET(flying_model, e, faces);
        wr16(G_LEFT, faces);
        uint32_t model = GET(flying_model, e, model) & ~3u;
        if ((int32_t)model < 0) model = 0;
        if ((int16_t)model > (int16_t)GET(flying_model, e, last)) model = GET(flying_model, e, last);
        wr32(G_FACE_VERTS, G_VERTICES);
        blend_faces(rd32(model + GET(flying_model, e, models)), faces);
        step_angles(G_TRAIL_ANGLES);
    } while (--copies);
    step_angles(AT(flying_model, e, spin[0].angle));
    for (unsigned i = 0; i < 3; i++)
        SET(flying_model, e, pos[i], GET(flying_model, e, pos[i]) + GET(flying_model, e, speed[i]));
    SET(flying_model, e, model, GET(flying_model, e, model) + GET(flying_model, e, model_step));
}

/* Models_Draw (0x41c29c). */
HAND_FN(41c29c)
{
    const entry_regs saved = entry_regs_save();
    uint32_t e = MODELS;
    for (uint16_t n = rd16(MODELS_COUNT); n; n--) {
        do e += sizeof(flying_model); while (!GET(flying_model, e, life));
        model_step(e);
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- discs (0x41c55f) ---------------------------------------------------------------------
 * disc_record. */

static bool disc_layer2(uint32_t e) { return GET(disc_record, e, layer) == 2; }
static bool disc_layer01(uint32_t e) { return GET(disc_record, e, layer) != 2; }

/* Its size, and the radius from it. */
static uint32_t disc_size(uint16_t size, uint16_t per)
{
    wr32(0x46ff5cu, (uint32_t)size >> 8);
    return ((uint32_t)size * per + 0x8000) >> 16;
}

static void disc_step(uint32_t e)
{
    const uint8_t layer = GET(disc_record, e, layer);
    SET(disc_record, e, y, (uint16_t)(GET(disc_record, e, y) + drift(layer == 2)));
    const uint16_t left = (uint16_t)(GET(disc_record, e, left) - 1);
    SET(disc_record, e, left, left);
    uint16_t y;
    if (left) {
        if (!rem8(left, GET(disc_record, e, grow_every)))
            SET(disc_record, e, size, (uint16_t)(GET(disc_record, e, size) + GET(disc_record, e, growth)));
        const uint32_t colours = GET(disc_record, e, colours);
        if (!rem8(left, GET(disc_record, e, colour_every))) SET(disc_record, e, colours, colours + 4);
        if (on_screen(GET(disc_record, e, y), 0x8ca0, &y)) {
            uint16_t x = GET(disc_record, e, x);
            if (layer) x = scrolled(x);
            if (rd16(G_FRAME) & GET(disc_record, e, mask)) return;
            wr32(0x46ff74u, rd32(colours));
            wr32(0x46ff78u, (uint32_t)(int32_t)(int16_t)x);
            disc(GET(disc_record, e, blend), disc_size(GET(disc_record, e, size), GET(disc_record, e, radius)), y);
            return;
        }
    }
    SET(disc_record, e, left, 0);
    const uint32_t count = layer == 2 ? DISCS_COUNT2 : DISCS_COUNT1;
    wr16(count, (uint16_t)(rd16(count) - 1));
}

/* Discs_Draw2 (0x41c4b9), Discs_Draw01 (0x41c4f1). */
HAND_FN(41c4b9)
{
    const entry_regs saved = entry_regs_save();
    each(DISCS_COUNT2, DISCS, sizeof(disc_record), false, disc_layer2, disc_step);
    entry_regs_restore(&saved);
    x86_ret();
}
HAND_FN(41c4f1)
{
    const entry_regs saved = entry_regs_save();
    each(DISCS_COUNT1, DISCS, sizeof(disc_record), false, disc_layer01, disc_step);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- glows (0x41c672) ---------------------------------------------------------------------
 * glow_record; its steps go by the time before it counts down. */

/* Glows_Draw (0x41c672). */
HAND_FN(41c672)
{
    const entry_regs saved = entry_regs_save();
    const uint16_t n = rd16(GLOWS_COUNT);
    if (n) {
        wr16(G_LEFT, n);
        uint32_t e = GLOWS;
        do {
            do e += sizeof(glow_record); while (!GET(glow_record, e, left));
            const uint16_t time = GET(glow_record, e, left);              /* before the step */
            SET(glow_record, e, left, (uint16_t)(time - 1));
            if (!GET(glow_record, e, left)) {
                wr16(GLOWS_COUNT, (uint16_t)(rd16(GLOWS_COUNT) - 1));
            } else {
                if (!rem8(time, GET(glow_record, e, grow_every)))
                    SET(glow_record, e, size, (uint16_t)(GET(glow_record, e, size) + GET(glow_record, e, growth)));
                if (!rem8(time, GET(glow_record, e, colour_every)))
                    SET(glow_record, e, colours, GET(glow_record, e, colours) + 4);
                if (!(rd16(G_FRAME) & GET(glow_record, e, mask))) {
                    uint16_t x = idiv16(rd16(GET(glow_record, e, at_x)), GET(glow_record, e, div_x));
                    if (GET(glow_record, e, layer)) x = scrolled(x);
                    wr32(0x46ff78u, (uint32_t)(int32_t)(int16_t)(uint16_t)(x + GET(glow_record, e, dx)));
                    const uint16_t at = idiv16(rd16(GET(glow_record, e, at_y)), GET(glow_record, e, div_y));
                    const uint16_t y = (uint16_t)(at + GET(glow_record, e, dy));
                    wr32(0x46ff74u, rd32(GET(glow_record, e, colours)));
                    disc(GET(glow_record, e, blend), disc_size(GET(glow_record, e, size), GET(glow_record, e, radius)), y);
                }
            }
            wr16(G_LEFT, (uint16_t)(rd16(G_LEFT) - 1));
        } while (rd16(G_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- debris (0x41c80a) --------------------------------------------------------------------
 * debris_record. Each circle is a ring between two sizes, the next one the
 * spread / circles smaller (only the inner size steps on after a circle too
 * small to draw). */
#define G_OUTER         0x46ff5cu   /* dwords: the circle's sizes */
#define G_INNER         0x46ff64u
#define G_RING_COLOURS  0x4ab684u

static bool debris_layer2(uint32_t e) { return GET(debris_record, e, layer) == 2; }
static bool debris_layer01(uint32_t e) { return GET(debris_record, e, layer) != 2; }

static uint32_t imul(uint32_t a, uint32_t b) { return (uint32_t)((int64_t)(int32_t)a * (int32_t)b); }
static uint32_t sar(uint32_t a, unsigned n) { return (uint32_t)((int32_t)a >> n); }

static void debris_step(uint32_t e)
{
    const bool layer2 = GET(debris_record, e, layer) == 2;
    SET(debris_record, e, y, (uint16_t)(GET(debris_record, e, y) + drift(layer2)));
    if (GET(debris_record, e, wait)) {
        SET(debris_record, e, wait, (uint16_t)(GET(debris_record, e, wait) - 1));
        return;
    }
    const uint16_t left = (uint16_t)(GET(debris_record, e, left) - 1);
    SET(debris_record, e, left, left);
    uint16_t y;
    if (left) {
        const uint32_t grown = GET(debris_record, e, outer) + GET(debris_record, e, growth);
        SET(debris_record, e, outer, sar(imul(grown, GET(debris_record, e, factor)) + 0x200, 10));
        SET(debris_record, e, spread, GET(debris_record, e, spread) - GET(debris_record, e, closing));
        const uint16_t circles = GET(debris_record, e, circles);
        if (!rem8(left, rd8(AT(debris_record, e, colour_every))))
            SET(debris_record, e, colours, GET(debris_record, e, colours) + 4u * circles);
        if (on_screen(GET(debris_record, e, y), 0x8ca0, &y)) {
            if (rd16(G_FRAME) & GET(debris_record, e, mask)) return;
            uint16_t x = GET(debris_record, e, x);
            if (GET(debris_record, e, layer)) x = scrolled(x);
            wr32(0x46ff78u, (uint32_t)(int32_t)(int16_t)x);
            wr32(0x46ff80u, (uint32_t)(int32_t)(int16_t)y);
            if (!circles) rt_divide_error();
            const uint32_t step = GET(debris_record, e, spread) / circles;
            wr32(G_OUTER, GET(debris_record, e, outer));
            wr32(G_INNER, GET(debris_record, e, outer) - step);
            uint32_t colours = GET(debris_record, e, colours);
            for (uint32_t n = circles; n; n--) {
                const uint32_t outer = rd32(G_OUTER), inner = rd32(G_INNER);
                const uint32_t r = sar(imul(outer, GET(debris_record, e, radius)) + 0x80000, 20);
                uint32_t r_in = sar(imul(inner, GET(debris_record, e, radius)) + 0x80000, 20);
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
    SET(debris_record, e, left, 0);
    const uint32_t count = layer2 ? DEBRIS_COUNT2 : DEBRIS_COUNT1;
    wr16(count, (uint16_t)(rd16(count) - 1));
}

/* Debris_Draw2 (0x41c790), Debris_Draw01 (0x41c7cd). */
HAND_FN(41c790)
{
    const entry_regs saved = entry_regs_save();
    each(DEBRIS_COUNT2, DEBRIS, sizeof(debris_record), false, debris_layer2, debris_step);
    entry_regs_restore(&saved);
    x86_ret();
}
HAND_FN(41c7cd)
{
    const entry_regs saved = entry_regs_save();
    each(DEBRIS_COUNT1, DEBRIS, sizeof(debris_record), false, debris_layer01, debris_step);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- puffs (0x41ca4d) ---------------------------------------------------------------------
 * puff_record; the places move on FRAME_STEP a frame, times its speed. */
#define G_PUFF_PICTURES 0x4acab4u
#define G_AT_X          0x46ff3cu   /* words: where they are drawn from */
#define G_AT_Y          0x46ff3eu

static bool puff_layer2(uint32_t e) { return GET(puff_record, e, layer) == 2; }
static bool puff_layer01(uint32_t e) { return GET(puff_record, e, layer) != 2; }

static bool puff_on(uint32_t e)
{
    uint16_t y;
    if (!on_screen(GET(puff_record, e, y), 0x8ca0, &y)) return false;
    uint16_t x = GET(puff_record, e, x);
    if (GET(puff_record, e, layer)) x = scrolled(x);
    wr16(G_AT_X, x);
    wr16(G_AT_Y, y);
    uint32_t at = GET(puff_record, e, places), p = AT(puff_record, e, particles[0]);
    uint16_t n = GET(puff_record, e, n);
    do {
        const uint8_t c = rd8(p);
        if ((c & 0x3f) != 0x2c)
            sprite_remap(8, rd32(G_PUFF_PICTURES + 4 * (c & 0x3fu)) + (c >> 6) * 0x35cu + rd32(G_ARENA_BASE),
                         (uint16_t)(rd16(at) + rd16(G_AT_X)), (uint16_t)(rd16(at + 2) + rd16(G_AT_Y)), 4, 3);
        at += 4;
        p++;
    } while (--n);
    SET(puff_record, e, places, GET(puff_record, e, places) + GET(puff_record, e, speed) * FRAME_STEP);
    if (!(GET(puff_record, e, left) & GET(puff_record, e, age_mask))) {
        n = GET(puff_record, e, n);
        p = AT(puff_record, e, particles[0]);
        do {
            if ((rd8(p) & 0x3f) != 0x2c) wr8(p, (uint8_t)(rd8(p) + 1));
            p++;
        } while (--n);
    }
    SET(puff_record, e, left, (uint16_t)(GET(puff_record, e, left) - 1));
    return GET(puff_record, e, left) != 0;
}

static void puff_step(uint32_t e)
{
    SET(puff_record, e, y, (uint16_t)(GET(puff_record, e, y) + drift(GET(puff_record, e, layer) == 2)));
    if (GET(puff_record, e, wait)) {
        SET(puff_record, e, wait, (uint8_t)(GET(puff_record, e, wait) - 1));
        return;
    }
    if (puff_on(e)) return;
    SET(puff_record, e, left, 0);
    const uint32_t count = GET(puff_record, e, layer) == 2 ? PUFFS_COUNT2 : PUFFS_COUNT1;
    wr16(count, (uint16_t)(rd16(count) - 1));
}

/* Puffs_Draw2 (0x41c9d9), Puffs_Draw01 (0x41ca13). */
HAND_FN(41c9d9)
{
    const entry_regs saved = entry_regs_save();
    each(PUFFS_COUNT2, PUFFS, sizeof(puff_record), false, puff_layer2, puff_step);
    entry_regs_restore(&saved);
    x86_ret();
}
HAND_FN(41ca13)
{
    const entry_regs saved = entry_regs_save();
    each(PUFFS_COUNT1, PUFFS, sizeof(puff_record), false, puff_layer01, puff_step);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- rings (0x41cc60) ---------------------------------------------------------------------
 * ring_record; a particle's picture set is an offset in 0x4acb68. */
#define G_RING_SETS     0x4acb68u
#define RING_PICTURES   0x1cd883u   /* arena */
#define G_PICTURES      0x46ff64u

static bool ring_layer2(uint32_t e) { return GET(ring_record, e, layer) == 2; }
static bool ring_layer01(uint32_t e) { return GET(ring_record, e, layer) != 2; }

static void ring_step(uint32_t e)
{
    SET(ring_record, e, y, (uint16_t)(GET(ring_record, e, y) + drift(GET(ring_record, e, layer) == 2)));
    if (GET(ring_record, e, wait)) {
        SET(ring_record, e, wait, (uint16_t)(GET(ring_record, e, wait) - 1));
        return;
    }
    uint16_t y;
    if (on_screen(GET(ring_record, e, y), 0x8ca0, &y)) {
        uint16_t x = GET(ring_record, e, x);
        if (GET(ring_record, e, layer)) x = scrolled(x);
        wr16(G_AT_X, (uint16_t)(x - 8));
        wr16(G_AT_Y, (uint16_t)(y - 6));
        uint32_t at = GET(ring_record, e, places), p = AT(ring_record, e, particles[0].frame);
        wr32(G_PICTURES, RING_PICTURES + rd32(G_ARENA_BASE));
        uint16_t n = GET(ring_record, e, n);
        do {
            const uint8_t c = rd8(p);
            if (c != 0x58)
                sprite_draw(rd32(rd32(G_RING_SETS + rd8(p + 1)) + 4u * c) + rd32(G_PICTURES),
                            (uint16_t)(rd16(at) + rd16(G_AT_X)), (uint16_t)(rd16(at + 2) + rd16(G_AT_Y)), 0x10, 0xd);
            at += 4;
            p += 2;
        } while (--n);
        SET(ring_record, e, places, GET(ring_record, e, places) + FRAME_STEP);
        n = GET(ring_record, e, n);
        p = AT(ring_record, e, particles[0].frame);
        do {
            if (rd8(p) != 0x58) wr8(p, (uint8_t)(rd8(p) + 1));
            p += 2;
        } while (--n);
        SET(ring_record, e, left, (uint16_t)(GET(ring_record, e, left) - 1));
        if (GET(ring_record, e, left)) return;
    }
    SET(ring_record, e, left, 0);
    const uint32_t count = GET(ring_record, e, layer) == 2 ? RINGS_COUNT2 : RINGS_COUNT1;
    wr16(count, (uint16_t)(rd16(count) - 1));
}

/* Rings_Draw2 (0x41cbe0), Rings_Draw01 (0x41cc20). */
HAND_FN(41cbe0)
{
    const entry_regs saved = entry_regs_save();
    each(RINGS_COUNT2, RINGS, sizeof(ring_record), false, ring_layer2, ring_step);
    entry_regs_restore(&saved);
    x86_ret();
}
HAND_FN(41cc20)
{
    const entry_regs saved = entry_regs_save();
    each(RINGS_COUNT1, RINGS, sizeof(ring_record), false, ring_layer01, ring_step);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- textures (0x41cddc) ------------------------------------------------------------------
 * texture_record. */
#define G_TEX_X         0x4b3bb4u   /* Render_TextureCentred's arguments */
#define G_TEX_Y         0x4b3bb8u

static void texture_step(uint32_t e)
{
    if (GET(texture_record, e, wait)) {
        SET(texture_record, e, wait, (uint16_t)(GET(texture_record, e, wait) - 1));
        return;
    }
    const uint32_t fx = GET(texture_record, e, x) + GET(texture_record, e, dx);
    const uint32_t fy = GET(texture_record, e, y) + GET(texture_record, e, dy);
    SET(texture_record, e, x, fx);
    SET(texture_record, e, y, fy);
    uint16_t x = (uint16_t)sar(fx + 0x8000, 15);
    const uint32_t y = sar(fy + 0x8000, 16);
    if (GET(texture_record, e, scrolls)) x = (uint16_t)(x - rd16(G_SCROLL_X));
    x = (uint16_t)((int16_t)x >> 1);
    wr32(G_TEX_Y, y);
    wr32(G_TEX_X, (uint32_t)(int32_t)(int16_t)x);
    const uint16_t hw = GET(texture_record, e, half_w), hh = GET(texture_record, e, half_h);
    if ((uint16_t)(y + hh) >= (uint16_t)(0xc8 + hh) || (uint16_t)(x + hw) >= (uint16_t)(0x140 + hw)) {
        SET(texture_record, e, used, 0);
        wr16(TEXTURES_COUNT, (uint16_t)(rd16(TEXTURES_COUNT) - 1));
        return;
    }
    wr32(0x4b3bd4u, hw);
    wr32(0x4b3bdcu, hw);
    wr32(0x4b3bd8u, hh);
    wr32(0x4b3be0u, hh);
    wr32(0x4b3be4u, GET(texture_record, e, size));
    wr32(0x4b3becu, 0);
    wr32(0x4b3be8u, GET(texture_record, e, texture));
    texture_centred(GET(texture_record, e, angle));
    uint16_t a = (uint16_t)(GET(texture_record, e, turn) + GET(texture_record, e, angle));
    if ((int16_t)a < 0) a = (uint16_t)(a + 0xb40);
    if ((int16_t)a >= 0xb40) a = (uint16_t)(a - 0xb40);
    SET(texture_record, e, angle, a);
    for (unsigned i = 0; i < 2; i++) {
        const uint32_t v = AT(texture_record, e, dx) + 4 * i;
        wr32(v, (uint32_t)(((int64_t)(int32_t)rd32(v) * (int32_t)GET(texture_record, e, factor)) >> 16));
    }
}

/* Textures_Draw (0x41cddc). */
HAND_FN(41cddc)
{
    const entry_regs saved = entry_regs_save();
    each(TEXTURES_COUNT, TEXTURES, sizeof(texture_record), false, NULL, texture_step);
    entry_regs_restore(&saved);
    x86_ret();
}
