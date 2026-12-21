/*
 * The enemies' bullets and hazards (stage C, docs/plan.md), in plain C: the
 * frame's step 0x41b37e. Each of the first three tables is first run against
 * the players' shots (collide.c), then moved, animated and drawn:
 *
 *   bullets   0x41b393  0xc bytes from 0x51f498 (0x4b1048), types at 0x4b1050
 *   hazards   0x41b78c  0x18 bytes from 0x51fb94 (0x4b135a), types at 0x4b1634:
 *                       turning textures moving along their angle
 *   shapes    0x41b9e6  0x1e bytes from 0x51fd6e (0x4b16b6), types at 0x4b16b8:
 *                       sprites that speed up and, for a while, home in on the
 *                       nearer player (0x41bc3e starts them, stage.c)
 *   polygons  0x41bd7c  0x1c bytes from 0x520220 (0x4b1b28), types at 0x4b1b7c:
 *                       flat-shaded or blended polygons falling down
 *
 * A record is in use while its first word is not 0. A record that leaves the
 * screen ends; when that was the last of its table, the step ends at once
 * (the others: the bullets, hazards and shapes). The bullets and hazards
 * count down their pictures (the first word: the picture's offset, from 2):
 * every so many frames the next one, the list starting again at its loop
 * point; the type's end picture ends the record. The number of records to
 * look for is taken before the shots' pass, as the original does.
 */
#include "core.h"
#include "render.h"

#define G_LEFT          0x46ffa4u   /* word: records still to find */
#define G_FRAME         0x46ffa0u
#define G_TARGET_RECORD 0x470000u   /* dword: the target player's record (Core_PickNearerPlayer) */
#define G_POLY_POINTS   0x4b1b2au   /* the projected points (Core_ProjectPoints) */
#define G_POLY_AT       0x46ff5cu   /* dword: the points the polygon fillers draw */
#define G_POLY_COLOUR   0x46ff78u
#define G_TEX_X         0x4b3bb4u   /* Render_TextureCentred's set-up (texture.c) */
#define G_TEX_Y         0x4b3bb8u

static int16_t sw(uint32_t at) { return (int16_t)rd16(at); }
static void add_at(uint32_t at, uint16_t v) { wr16(at, (uint16_t)(rd16(at) + v)); }

/* DIV r/m8 and DIV r/m16 with DX = 0, as the original: a zero divisor traps. */
static uint8_t rem8(uint8_t a, uint8_t d)
{
    if (!d) rt_divide_error();
    return (uint8_t)(a % d);
}
static uint16_t rem16(uint16_t a, uint16_t d)
{
    if (!d) rt_divide_error();
    return (uint16_t)(a % d);
}

/* The record ends; false when it was the last of the table (the step ends). */
static bool ends(uint32_t e, uint32_t count)
{
    wr16(e, 0);
    add_at(count, 0xffff);
    return rd16(count) != 0;
}

/* A position on the screen? (y + h) < (200 + h) and (x + w) < (320 + w),
 * unsigned in 16 bits, as the original tests them. */
static bool on_screen(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t height)
{
    return (uint16_t)(y + h) < (uint16_t)(height + h) && (uint16_t)(x + w) < (uint16_t)(0x140 + w);
}

/* The next picture every type[0] frames: false when it is the end one. The
 * type: +0 byte frames per picture, +1 word the loop point, +3 the end. */
static bool animate(uint32_t e, uint32_t type)
{
    if (rem8(rd8(G_FRAME), rd8(type))) return true;
    uint16_t next = (uint16_t)(rd16(e) + 2);
    if (next == rd16(type + 1)) next = 2;
    if (next == rd16(type + 3)) return false;
    wr16(e, next);
    return true;
}

/* The records of a table in use, `n` of them; `step` false: the step ends. */
static void each(uint16_t n, uint32_t first, uint32_t stride, bool (*step)(uint32_t e))
{
    wr16(G_LEFT, n);
    uint32_t e = first;
    do {
        do e += stride; while (!rd16(e));
        if (!step(e)) return;
        wr16(G_LEFT, (uint16_t)(rd16(G_LEFT) - 1));
    } while (rd16(G_LEFT));
}

/* ---- the bullets (0x41b393) ------------------------------------------------------------------
 *   +0 word the picture, +2 y, +4 x (times 32 and 16), +6 / +8 their steps
 *      (subtracted), +a the type (an offset into 0x4b1050)
 * type: +5 dword the pictures' offsets (words), +9 the sprites, +12 width,
 *   +14 height */

static bool bullet_step(uint32_t e)
{
    const uint32_t type = rd32(rd16(e + 0xa) + 0x4b1050u);
    const uint16_t picture = rd16(e);
    if (!animate(e, type)) return ends(e, 0x4b1048u);
    const uint16_t y2 = (uint16_t)(rd16(e + 2) - rd16(e + 6)), x2 = (uint16_t)(rd16(e + 4) - rd16(e + 8));
    wr16(e + 2, y2);
    wr16(e + 4, x2);
    const uint16_t y = (uint16_t)((int16_t)y2 >> 5);
    const uint16_t x = (uint16_t)((int16_t)(uint16_t)(((int16_t)x2 >> 4) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t w = rd16(type + 0x12), h = rd16(type + 0x14);
    if (!on_screen(x, (uint16_t)(y + 0xa), w, h, 0xd2)) return ends(e, 0x4b1048u);
    sprite_draw(rd16(picture + rd32(type + 5)) + rd32(type + 9) + rd32(G_ARENA_BASE), x, y, w, h);
    return true;
}

/* ---- the hazards (0x41b78c) ------------------------------------------------------------------
 *   +0 word the picture, +2 dword x (17.15), +6 y (16.16), +a word the angle
 *   (an offset into the sine/cosine pairs, 0..0xb3f), +c its turn per frame,
 *   +e frames left of the turn, +10 dword the list of (frames, turn) pairs,
 *   +14 word the speed, +16 the type (an offset into 0x4b1634)
 * type: +5 dword the pictures, +9 the textures, +e / +10 the centre, +12
 *   width, +14 height, +16 the texture's size */

static bool hazard_step(uint32_t e)
{
    const uint32_t type = rd32(rd16(e + 0x16) + 0x4b1634u);
    const uint16_t picture = rd16(e);
    if (!animate(e, type)) return ends(e, 0x4b135au);
    const uint32_t at = rd16(e + 0xa) + rd32(G_ARENA_BASE), speed = rd16(e + 0x14);
    const uint32_t s = (uint32_t)(2 * (int32_t)sw(at + 0x1f4f74)) * speed, c = (uint32_t)(2 * (int32_t)sw(at + 0x1f4f76)) * speed;
    const uint32_t dy = 2u * (uint32_t)(((int64_t)(int32_t)s * 0x6aaaaaab) >> 32);   /* two thirds */
    wr32(e + 2, rd32(e + 2) + c);
    wr32(e + 6, rd32(e + 6) - dy);
    const int16_t x = (int16_t)((int16_t)(uint16_t)((uint16_t)((int32_t)(rd32(e + 2) + 0x8000) >> 15) - rd16(G_SCROLL_X)) >> 1);
    const int16_t y = (int16_t)(uint16_t)((int32_t)(rd32(e + 6) + 0x8000) >> 16);
    const int16_t left = (int16_t)(uint16_t)(x - rd16(type + 0xe)), top = (int16_t)(uint16_t)(y - rd16(type + 0x10));
    wr32(G_TEX_Y, (uint32_t)(int32_t)top);
    wr32(G_TEX_X, (uint32_t)(int32_t)left);
    const uint16_t w = rd16(type + 0x12), h = rd16(type + 0x14);
    if (!on_screen((uint16_t)left, (uint16_t)top, w, h, 0xc8)) return ends(e, 0x4b135au);
    wr32(0x4b3bd4u, w);
    wr32(0x4b3bdcu, w);
    wr32(0x4b3bd8u, h);
    wr32(0x4b3be0u, h);
    wr32(0x4b3be4u, rd16(type + 0x16));
    wr32(0x4b3becu, 0);
    wr32(0x4b3be8u, rd16(picture + rd32(type + 5)) + rd32(type + 9) + rd32(G_ARENA_BASE));
    texture_centred(rd16(e + 0xa));
    uint16_t angle = (uint16_t)(rd16(e + 0xc) + rd16(e + 0xa));
    if (angle & 0x8000) angle = (uint16_t)(angle + 0xb40);
    if ((int16_t)angle >= 0xb40) angle = (uint16_t)(angle - 0xb40);
    wr16(e + 0xa, angle);
    uint16_t left_frames = (uint16_t)(rd16(e + 0xe) - speed);
    if (sw(e + 0xe) <= (int16_t)speed) {                      /* the next turn */
        const uint32_t list = rd32(e + 0x10);
        left_frames = rd16(list);
        wr16(e + 0xc, (uint16_t)(rd16(list + 2) * speed));
        wr32(e + 0x10, list + 4);
    }
    wr16(e + 0xe, left_frames);
    return true;
}

/* ---- the shapes (0x41b9e6) -------------------------------------------------------------------
 *   +0 word frames to home in (counts down to 1), +2 dword x (16.16, the
 *   screen's), +6 y, +a word the angle, +c the most it turns a frame (0: it
 *   does not), +e what that loses every +18 frames, +10 the speed, +12 its
 *   step up to +14, +16 the type (an offset into 0x4b16b8), +1a dword the
 *   picture (an offset into the list)
 * type: +0 dword the list of pictures, +4 the sprites, +8 word the angle per
 *   picture, +c width, +e height, +18 dword the last picture by angle, +1c
 *   the step up to it, +20 word frames per picture, +22 dword past the last
 *   picture (the end) */

/* 0x41bb8c: the angle turns towards the nearer player (0x41bbe6: the angle
 * to it, from -0x5a0 to 0x5a0 away), by no more than +c either way. */
static void shape_turn(uint32_t e)
{
    pick_nearer_player((uint16_t)((int32_t)rd32(e + 6) >> 15), (uint16_t)((int32_t)rd32(e + 2) >> 15));
    const uint32_t target = rd32(G_TARGET_RECORD);
    const uint32_t vx = (uint32_t)(((int32_t)sw(target + 0x28) + 0x20) << 5) - (uint32_t)((int32_t)(rd32(e + 2) + 0x200) >> 10);
    const uint32_t vy0 = (uint32_t)((int32_t)(rd32(e + 6) + 0x200) >> 10) - (uint32_t)(((int32_t)sw(target + 0x2a) + 0x24) << 5);
    const uint32_t vy = (uint32_t)((int32_t)(vy0 * 0x13333u) >> 16);
    int16_t turn = (int16_t)(uint16_t)((uint16_t)(vector_angle(vx, vy) << 2) - rd16(e + 0xa));
    if (turn > 0x5a0) turn = (int16_t)(turn - 0xb40);
    else if (turn < -0x5a0) turn = (int16_t)(turn + 0xb40);
    const int16_t most = sw(e + 0xc), least = (int16_t)(uint16_t)(0u - (uint16_t)most);
    if (turn > most) turn = most;
    if (turn < least) turn = least;
    const int32_t sum = (int32_t)turn + sw(e + 0xa);
    uint16_t angle = (uint16_t)sum;
    if (sum < 0) angle = (uint16_t)(angle + 0xb40);
    if ((int16_t)angle >= 0xb40) angle = (uint16_t)(angle - 0xb40);
    wr16(e + 0xa, angle);
}

static bool shape_step(uint32_t e)
{
    const uint32_t type = rd32(rd16(e + 0x16) + 0x4b16b8u);
    if (!rem16(rd16(G_FRAME), rd16(type + 0x20))) {
        const uint32_t at = rd32(e + 0x1a), last = rd32(type + 0x18);
        if (at == last) wr32(e + 0x1a, 0);
        else if (at < last) wr32(e + 0x1a, at + rd32(type + 0x1c));
        else if (at >= rd32(type + 0x22)) return ends(e, 0x4b16b6u);
        else wr32(e + 0x1a, at + 4);
    }
    if (sw(e + 0x10) < sw(e + 0x14)) add_at(e + 0x10, rd16(e + 0x12));
    if (rd16(e) != 1) {
        add_at(e, 0xffff);
        if (rd16(e + 0xc)) {
            if (!rem16(rd16(G_FRAME), rd16(e + 0x18))) {
                const int16_t most = sw(e + 0xc), less = sw(e + 0xe);
                wr16(e + 0xc, (uint16_t)(most - less));
                if (most < less) wr16(e + 0xc, 0);
            }
            shape_turn(e);
        }
    }
    const uint32_t at = rd16(e + 0xa) + rd32(G_ARENA_BASE), speed = rd16(e + 0x10);
    const uint32_t s = (uint32_t)(int32_t)sw(at + 0x1f4f74) * speed * 0xd5u, c = (uint32_t)(int32_t)sw(at + 0x1f4f76) * speed;
    wr32(e + 2, rd32(e + 2) + (uint32_t)((int32_t)(c + 8) >> 4));
    wr32(e + 6, rd32(e + 6) - (uint32_t)((int32_t)(s + 0x800) >> 12));
    uint32_t list = rd32(type);
    const uint32_t picture = rd32(e + 0x1a);
    if (picture <= rd32(type + 0x18)) {                       /* by the angle */
        const uint16_t per = rd16(type + 8), twice = (uint16_t)(per * 2);
        if (!twice) rt_divide_error();
        list += (uint32_t)((uint16_t)(rd16(e + 0xa) + per) / twice) << 2;
    }
    const uint32_t data = rd32(list + picture) + rd32(type + 4) + rd32(G_ARENA_BASE);
    const uint16_t w = rd16(type + 0xc), h = rd16(type + 0xe);
    const uint16_t x = (uint16_t)((int32_t)(rd32(e + 2) - ((uint32_t)w << 15) + 0x8000) >> 16);
    const uint16_t y = (uint16_t)((int32_t)(rd32(e + 6) - ((uint32_t)h << 15) + 0x8000) >> 16);
    if (!on_screen(x, y, w, h, 0xc8)) return ends(e, 0x4b16b6u);
    sprite_draw(data, x, y, w, h);
    return true;
}

/* ---- the polygons (0x41bd7c) -----------------------------------------------------------------
 *   +2 .. +11 their place and turn (Core_ProjectPoints), +12 word y, +14 its
 *   step, +16 the frames it is drawn in (those with no bit of it set), +18
 *   the type (an offset into 0x4b1b7c), +1a byte scrolled with the view, +1b
 *   below 8: filled, else 8 + the colour table's offset
 * type: +0 word the polygons, +4 dword their list (each: the points, the
 *   point pairs, the colour) */

static void polygons_step(void)
{
    const uint16_t n = rd16(0x4b1b28u);
    if (!n) return;
    wr16(G_LEFT, n);
    uint32_t e = 0x520220u;
    do {
        do e += 0x1c; while (!rd16(e));
        const uint32_t type = rd32(rd16(e + 0x18) + 0x4b1b7cu);
        add_at(e + 0x12, rd16(e + 0x14));
        if (sw(e + 0x12) > 0x17c) {
            wr16(e, 0);
            add_at(0x4b1b28u, 0xffff);
        } else if (!(rd16(G_FRAME) & rd16(e + 0x16))) {
            uint32_t at = rd32(type + 4);
            uint16_t left = rd16(type);
            do {
                const uint32_t points = rd32(at);
                at += 4;
                project_points(at, (uint16_t)points, e);
                at += 4u * ((uint16_t)points ? (uint16_t)points : 0x10000u);
                wr32(G_POLY_COLOUR, rd32(at));
                at += 4;
                wr32(G_POLY_AT, G_POLY_POINTS);
                const int32_t select = (int32_t)rd8(e + 0x1b) - 8;
                if (select < 0) polygon_fill(points);
                else polygon_blend((uint32_t)select, points);
            } while (--left);
        }
        wr16(G_LEFT, (uint16_t)(rd16(G_LEFT) - 1));
    } while (rd16(G_LEFT));
}

/* A table whose shots' pass runs first: the count is taken before it. */
static void shot_table(uint32_t count, rt_func pass, uint32_t ret, uint32_t first, uint32_t stride, bool (*step)(uint32_t e))
{
    const uint16_t n = rd16(count);
    if (!n) return;
    core_call(pass, ret);
    each(n, first, stride, step);
}

/* EnemyShots_Step (0x41b37e). */
HAND_FN(41b37e)
{
    const entry_regs saved = entry_regs_save();
    shot_table(0x4b1048u, f_434c32, 0x41b3a7u, 0x51f498u, 0xc, bullet_step);
    shot_table(0x4b135au, f_434cc7, 0x41b7a0u, 0x51fb94u, 0x18, hazard_step);
    shot_table(0x4b16b6u, f_434d5c, 0x41b9fau, 0x51fd6eu, 0x1e, shape_step);
    polygons_step();
    entry_regs_restore(&saved);
    x86_ret();
}
