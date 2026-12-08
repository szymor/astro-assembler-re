/*
 * The 3D renderer's faces (stage C, docs/plan.md), in plain C. Entries
 * (HAND_STATE in replaced.h): Render_DrawFaces (0x44360c), which culls, sorts,
 * shades and fills a model's faces, Render_BlendFaces (0x443859), which
 * blends a list of faces as they come, and Core_OffsetVectors (0x4435fc).
 * They read their arguments from the registers and write none.
 *
 * The vertices have been rotated and projected before: per vertex, its
 * screen position at 0x4b7504 (x and y words, x 4) and its depth at 0x4b7cd4,
 * at the vertex's byte offset (its index x 4); the rotated vertices (three
 * dwords, 2.14 fixed point) at the dword 0x4b461c, at that offset x 3.
 *
 * A face is 0x14 bytes: flags (bit 0 two-sided, bit 1 shaded, the rest >> 3
 * the colour table + 1 for a blended face, 0 for a flat one), its vertex
 * offsets (a list with its count at -4), the step between the vertices the
 * culling looks at, its number of shades, and its colour or shade table.
 */
#include "core.h"
#include "render.h"

#define G_FACES_LEFT  0x46ffa4u    /* word: faces still to cull */
#define G_FACE_COUNT  0x46ff4au    /* word: visible faces, then faces still to fill */
#define G_FACE_END    0x4b4620u    /* dword: byte offset of the last visible face (-4: none) */
#define G_FACE_DEPTH  0x4b84a4u    /* dwords: the visible faces' average depths */
#define G_FACE_LIST   0x4b8c74u    /* dwords: the visible faces, sorted with them */
#define G_SCREEN_XY   0x4b7504u
#define G_VERTEX_Z    0x4b7cd4u
#define G_VERTICES    0x4b461cu
#define G_LIGHT       0x4b94b4u    /* three dwords: the light direction */
#define G_CENTRE_X    0x4b4618u    /* words: the view's centre on the screen */
#define G_CENTRE_Y    0x4b461au
#define G_FLAGS       0x46ff80u    /* dword: the current face's flags */
#define G_POINTS      0x46ff5cu    /* dword: the polygon's points (also the normal's length) */
#define G_COLOUR      0x46ff78u
#define G_POLYGON     0x4b9444u    /* the polygon's screen points */

/* IMUL r32: the low 32 bits of the signed product. */
static uint32_t imul(uint32_t a, uint32_t b) { return (uint32_t)((int64_t)(int32_t)a * (int32_t)b); }
static uint32_t sar(uint32_t a, unsigned n) { return (uint32_t)((int32_t)a >> n); }
static int32_t sxw(uint32_t va) { return (int16_t)rd16(va); }

/*
 * Core_SortDescending (0x4438bc) as the renderer calls it: a quicksort of the
 * dwords at `keys` from byte offset lo to hi into descending order
 * (unsigned), moving the dwords at `vals` along. The original goes on after
 * each recursive call with the registers that call left, so the test for the
 * right part uses the left part's final position: this returns its own final
 * (ESI, EDI).
 */
typedef struct { uint32_t esi, edi; } sort_end;
static sort_end sort_descending(uint32_t keys, uint32_t vals, uint32_t lo, uint32_t hi)
{
    const uint32_t pivot = rd32(keys + ((lo + hi) >> 1 & ~3u));
    uint32_t i = lo, j = hi;
    for (;;) {
        while (rd32(keys + i) > pivot) i += 4;
        while (rd32(keys + j) < pivot) j -= 4;
        if ((int32_t)i > (int32_t)j) break;
        uint32_t a = rd32(keys + i), b = rd32(keys + j);
        wr32(keys + j, a);
        wr32(keys + i, b);
        a = rd32(vals + i);
        b = rd32(vals + j);
        wr32(vals + j, a);
        wr32(vals + i, b);
        i += 4;
        j -= 4;
        if ((int32_t)i > (int32_t)j) break;
    }
    sort_end e = {i, j};
    if ((int32_t)lo < (int32_t)e.edi) e = sort_descending(keys, vals, lo, e.edi);
    if ((int32_t)hi > (int32_t)e.esi) e = sort_descending(keys, vals, e.esi, hi);
    return e;
}

/* The face's vertices onto the screen (x and y / 4, plus the view's centre)
 * as polygon points at 0x4b9444; returns their count. */
static uint32_t project(uint32_t face)
{
    const uint32_t list = rd32(face + 4), n = rd32(list - 4);
    const uint32_t cy = (uint32_t)rd16(G_CENTRE_Y) << 16;
    const uint16_t cx = rd16(G_CENTRE_X);
    wr32(G_POINTS, G_POLYGON);
    uint32_t out = G_POLYGON, at = list, left = n;
    do {
        const uint32_t v = rd32(rd32(at) + G_SCREEN_XY);
        at += 4;
        const uint16_t x = (uint16_t)((int16_t)v >> 2) + cx;
        wr32(out, ((sar(v, 2) + cy) & 0xffff0000u) | x);
        out += 4;
    } while (--left);
    return n;
}

/* A one-sided face faces away if its first three screen points (those `step`
 * bytes apart in its list) turn clockwise. */
static bool faces_away(uint32_t face)
{
    const uint32_t list = rd32(face + 4), step = rd32(face + 8);
    const uint32_t p0 = rd32(list) + G_SCREEN_XY, p1 = rd32(list + step) + G_SCREEN_XY,
                   p2 = rd32(list + step * 2) + G_SCREEN_XY;
    const uint32_t x0 = (uint32_t)sxw(p0), y0 = (uint32_t)sxw(p0 + 2), x1 = (uint32_t)sxw(p1),
                   y1 = (uint32_t)sxw(p1 + 2), x2 = (uint32_t)sxw(p2), y2 = (uint32_t)sxw(p2 + 2);
    return (int32_t)(imul(x1 - x0, y2 - y1) - imul(y1 - y0, x2 - x1)) < 0;
}

/* A rotated vertex's three coordinates, by its byte offset. */
static void vertex(uint32_t offset, uint32_t v[3])
{
    const uint32_t at = imul(offset, 3) + rd32(G_VERTICES);
    for (int i = 0; i < 3; i++) v[i] = rd32(at + 4 * i);
}

/*
 * A shaded face's colour: the normal from its first three vertices (/ 2^14,
 * then / 16), its length through the FPU (FILD, FSQRT, FISTP into 0x46ff5c),
 * the cosine with the light (/ the length), times the shades / 256, clamped
 * to 0..shades, picks the entry of the shade table.
 */
static uint32_t shade(uint32_t face)
{
    const uint32_t list = rd32(face + 4);
    uint32_t a[3], b[3], c[3], e1[3], e2[3];
    vertex(rd32(list), a);
    vertex(rd32(list + 4), b);
    vertex(rd32(list + 8), c);
    for (int i = 0; i < 3; i++) {
        e1[i] = sar(a[i] - b[i], 14);
        e2[i] = sar(c[i] - b[i], 14);
    }
    const uint32_t nx = sar(imul(e2[2], e1[1]) - imul(e2[1], e1[2]), 4);
    const uint32_t ny = sar(imul(e1[2], e2[0]) - imul(e1[0], e2[2]), 4);
    const uint32_t nz = sar(imul(e1[0], e2[1]) - imul(e1[1], e2[0]), 4);
    const uint32_t len2 = imul(nx, nx) + imul(ny, ny) + imul(nz, nz);
    wr32(G_POINTS, len2);
    const uint32_t dot = imul(nx, rd32(G_LIGHT)) + imul(ny, rd32(G_LIGHT + 4)) + imul(nz, rd32(G_LIGHT + 8));
    const uint32_t len = x87_isqrt(G_POINTS, (int32_t)len2, 0x4437b6u);
    if (!len) rt_divide_error();
    const uint32_t shades = rd32(face + 0xc);
    int32_t level = (int32_t)sar(imul((uint32_t)((int64_t)(int32_t)dot / (int32_t)len), shades), 8);
    if (level < 0) level = 0;
    if (!(level < (int32_t)shades)) level = (int32_t)shades;
    return rd32(rd32(face + 0x10) + (uint32_t)level * 4);
}

static void draw_faces(uint32_t faces)
{
    wr16(G_FACE_COUNT, 0);
    wr32(G_FACE_END, 0xfffffffcu);
    do {                                              /* cull, and the depth of the others */
        if ((rd32(faces) & 1) || !faces_away(faces)) {
            const uint32_t list = rd32(faces + 4), n = rd32(list - 4);
            uint32_t sum = 0, at = list, left = n;
            do {
                sum += rd32(rd32(at) + G_VERTEX_Z);
                at += 4;
            } while (--left);
            const uint32_t depth = (uint32_t)RT_UDIV(sum, n);
            wr32(G_FACE_END, rd32(G_FACE_END) + 4);
            const uint32_t end = rd32(G_FACE_END);
            wr32(end + G_FACE_DEPTH, depth);
            wr32(end + G_FACE_LIST, faces);
            wr16(G_FACE_COUNT, (uint16_t)(rd16(G_FACE_COUNT) + 1));
        }
        faces += 0x14;
        wr16(G_FACES_LEFT, (uint16_t)(rd16(G_FACES_LEFT) - 1));
    } while (rd16(G_FACES_LEFT));

    if (!rd16(G_FACE_COUNT)) return;
    sort_descending(G_FACE_DEPTH, G_FACE_LIST, 0, rd32(G_FACE_END));
    uint32_t at = G_FACE_LIST;
    do {                                              /* far ones first: shade and fill */
        const uint32_t face = rd32(at), flags = rd32(face);
        wr32(G_FLAGS, flags);
        wr32(G_COLOUR, (flags & 2) ? shade(face) : rd32(face + 0x10));
        const uint32_t n = project(face);
        const uint32_t table = rd32(G_FLAGS) & ~7u;
        if (!table) polygon_fill(n);
        else polygon_blend(table - 8, n);
        at += 4;
        wr16(G_FACE_COUNT, (uint16_t)(rd16(G_FACE_COUNT) - 1));
    } while (rd16(G_FACE_COUNT));
}

/* Render_DrawFaces (0x44360c): the 0x46ffa4 faces at ESI. */
HAND_FN(44360c)
{
    draw_faces(ESI);
    x86_ret();
}

/* Render_BlendFaces (0x443859): ECX faces at ESI, in that order, each
 * blended through the first colour table, its colour (the table row) at +0x10. */
HAND_FN(443859)
{
    uint32_t faces = ESI, left = ECX;
    do {
        wr32(G_COLOUR, rd32(faces + 0x10));
        polygon_blend(0, project(faces));
        faces += 0x14;
    } while (--left);
    x86_ret();
}

/* Core_OffsetVectors (0x4435fc): ECX vectors of three dwords from ESI to EDI,
 * each with (EBP, EBX, EDX) added (a count of 0 runs 2^32 times, as in the
 * original). */
HAND_FN(4435fc)
{
    uint32_t src = ESI, dst = EDI, left = ECX;
    const uint32_t add[3] = {EBP, EBX, EDX};
    do {
        for (int i = 0; i < 3; i++) wr32(dst + 4 * i, rd32(src + 4 * i) + add[i]);
        src += 12;
        dst += 12;
    } while (--left);
    x86_ret();
}
