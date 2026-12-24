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
 * The records and their kinds are in state.h. A record is in use while its
 * first word is not 0. A record that leaves the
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

/* The next picture every so many frames: false when it is the end one. For
 * bullets and hazards: their records and kinds start the same way. */
static bool animate(uint32_t e, uint32_t type)
{
    if (rem8(rd8(G_FRAME), GET(bullet_spec, type, every))) return true;
    uint16_t next = (uint16_t)(GET(bullet_record, e, picture) + 2);
    if (next == GET(bullet_spec, type, loop)) next = 2;
    if (next == GET(bullet_spec, type, end)) return false;
    SET(bullet_record, e, picture, next);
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

/* ---- the bullets (0x41b393) ------------------------------------------------------------------ */

static bool bullet_step(uint32_t e)
{
    const uint32_t type = rd32(GET(bullet_record, e, kind) + BULLET_KINDS);
    const uint16_t picture = GET(bullet_record, e, picture);
    if (!animate(e, type)) return ends(e, BULLETS_COUNT);
    const uint16_t y2 = (uint16_t)(GET(bullet_record, e, y) - GET(bullet_record, e, dy));
    const uint16_t x2 = (uint16_t)(GET(bullet_record, e, x) - GET(bullet_record, e, dx));
    SET(bullet_record, e, y, y2);
    SET(bullet_record, e, x, x2);
    const uint16_t y = (uint16_t)((int16_t)y2 >> 5);
    const uint16_t x = (uint16_t)((int16_t)(uint16_t)(((int16_t)x2 >> 4) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t w = GET(bullet_spec, type, w), h = GET(bullet_spec, type, h);
    if (!on_screen(x, (uint16_t)(y + 0xa), w, h, 0xd2)) return ends(e, BULLETS_COUNT);
    sprite_draw(rd16(picture + GET(bullet_spec, type, pictures)) + GET(bullet_spec, type, sprites) + rd32(G_ARENA_BASE), x, y, w, h);
    return true;
}

/* ---- the hazards (0x41b78c) ------------------------------------------------------------------ */

static bool hazard_step(uint32_t e)
{
    const uint32_t type = rd32(GET(hazard_record, e, kind) + HAZARD_KINDS);
    const uint16_t picture = GET(hazard_record, e, picture);
    if (!animate(e, type)) return ends(e, HAZARDS_COUNT);
    const uint32_t at = GET(hazard_record, e, angle) + rd32(G_ARENA_BASE), speed = GET(hazard_record, e, speed);
    const uint32_t s = (uint32_t)(2 * (int32_t)sw(at + 0x1f4f74)) * speed, c = (uint32_t)(2 * (int32_t)sw(at + 0x1f4f76)) * speed;
    const uint32_t dy = 2u * (uint32_t)(((int64_t)(int32_t)s * 0x6aaaaaab) >> 32);   /* two thirds */
    SET(hazard_record, e, x, GET(hazard_record, e, x) + c);
    SET(hazard_record, e, y, GET(hazard_record, e, y) - dy);
    const int16_t x = (int16_t)((int16_t)(uint16_t)((uint16_t)((int32_t)(GET(hazard_record, e, x) + 0x8000) >> 15) - rd16(G_SCROLL_X)) >> 1);
    const int16_t y = (int16_t)(uint16_t)((int32_t)(GET(hazard_record, e, y) + 0x8000) >> 16);
    const int16_t left = (int16_t)(uint16_t)(x - GET(hazard_spec, type, centre_x)), top = (int16_t)(uint16_t)(y - GET(hazard_spec, type, centre_y));
    wr32(G_TEX_Y, (uint32_t)(int32_t)top);
    wr32(G_TEX_X, (uint32_t)(int32_t)left);
    const uint16_t w = GET(hazard_spec, type, w), h = GET(hazard_spec, type, h);
    if (!on_screen((uint16_t)left, (uint16_t)top, w, h, 0xc8)) return ends(e, HAZARDS_COUNT);
    wr32(0x4b3bd4u, w);
    wr32(0x4b3bdcu, w);
    wr32(0x4b3bd8u, h);
    wr32(0x4b3be0u, h);
    wr32(0x4b3be4u, GET(hazard_spec, type, size));
    wr32(0x4b3becu, 0);
    wr32(0x4b3be8u, rd16(picture + GET(hazard_spec, type, pictures)) + GET(hazard_spec, type, sprites) + rd32(G_ARENA_BASE));
    texture_centred(GET(hazard_record, e, angle));
    uint16_t angle = (uint16_t)(GET(hazard_record, e, turn) + GET(hazard_record, e, angle));
    if (angle & 0x8000) angle = (uint16_t)(angle + 0xb40);
    if ((int16_t)angle >= 0xb40) angle = (uint16_t)(angle - 0xb40);
    SET(hazard_record, e, angle, angle);
    uint16_t left_frames = (uint16_t)(GET(hazard_record, e, turn_left) - speed);
    if (sw(AT(hazard_record, e, turn_left)) <= (int16_t)speed) {                      /* the next turn */
        const uint32_t list = GET(hazard_record, e, turns);
        left_frames = rd16(list);
        SET(hazard_record, e, turn, (uint16_t)(rd16(list + 2) * speed));
        SET(hazard_record, e, turns, list + 4);
    }
    SET(hazard_record, e, turn_left, left_frames);
    return true;
}

/* ---- the shapes (0x41b9e6) ------------------------------------------------------------------- */

/* 0x41bb8c: the angle turns towards the nearer player (0x41bbe6: the angle
 * to it, from -0x5a0 to 0x5a0 away), by no more than `turn_max` either way. */
static void shape_turn(uint32_t e)
{
    pick_nearer_player((uint16_t)((int32_t)GET(shape_record, e, y) >> 15), (uint16_t)((int32_t)GET(shape_record, e, x) >> 15));
    const uint32_t target = rd32(G_TARGET_RECORD);
    const uint32_t vx = (uint32_t)(((int32_t)sw(target + 0x28) + 0x20) << 5) - (uint32_t)((int32_t)(GET(shape_record, e, x) + 0x200) >> 10);
    const uint32_t vy0 = (uint32_t)((int32_t)(GET(shape_record, e, y) + 0x200) >> 10) - (uint32_t)(((int32_t)sw(target + 0x2a) + 0x24) << 5);
    const uint32_t vy = (uint32_t)((int32_t)(vy0 * 0x13333u) >> 16);
    int16_t turn = (int16_t)(uint16_t)((uint16_t)(vector_angle(vx, vy) << 2) - GET(shape_record, e, angle));
    if (turn > 0x5a0) turn = (int16_t)(turn - 0xb40);
    else if (turn < -0x5a0) turn = (int16_t)(turn + 0xb40);
    const int16_t most = sw(AT(shape_record, e, turn_max)), least = (int16_t)(uint16_t)(0u - (uint16_t)most);
    if (turn > most) turn = most;
    if (turn < least) turn = least;
    const int32_t sum = (int32_t)turn + sw(AT(shape_record, e, angle));
    uint16_t angle = (uint16_t)sum;
    if (sum < 0) angle = (uint16_t)(angle + 0xb40);
    if ((int16_t)angle >= 0xb40) angle = (uint16_t)(angle - 0xb40);
    SET(shape_record, e, angle, angle);
}

static bool shape_step(uint32_t e)
{
    const uint32_t type = rd32(GET(shape_record, e, kind) + SHAPE_KINDS);
    if (!rem16(rd16(G_FRAME), GET(shape_spec, type, every))) {
        const uint32_t at = GET(shape_record, e, picture), last = GET(shape_spec, type, loop);
        if (at == last) SET(shape_record, e, picture, 0);
        else if (at < last) SET(shape_record, e, picture, at + GET(shape_spec, type, loop_step));
        else if (at >= GET(shape_spec, type, end)) return ends(e, SHAPES_COUNT);
        else SET(shape_record, e, picture, at + 4);
    }
    if (sw(AT(shape_record, e, speed)) < sw(AT(shape_record, e, speed_max))) add_at(AT(shape_record, e, speed), GET(shape_record, e, accel));
    if (GET(shape_record, e, home) != 1) {
        add_at(AT(shape_record, e, home), 0xffff);
        if (GET(shape_record, e, turn_max)) {
            if (!rem16(rd16(G_FRAME), GET(shape_record, e, less_every))) {
                const int16_t most = sw(AT(shape_record, e, turn_max)), less = sw(AT(shape_record, e, turn_less));
                SET(shape_record, e, turn_max, (uint16_t)(most - less));
                if (most < less) SET(shape_record, e, turn_max, 0);
            }
            shape_turn(e);
        }
    }
    const uint32_t at = GET(shape_record, e, angle) + rd32(G_ARENA_BASE), speed = GET(shape_record, e, speed);
    const uint32_t s = (uint32_t)(int32_t)sw(at + 0x1f4f74) * speed * 0xd5u, c = (uint32_t)(int32_t)sw(at + 0x1f4f76) * speed;
    SET(shape_record, e, x, GET(shape_record, e, x) + (uint32_t)((int32_t)(c + 8) >> 4));
    SET(shape_record, e, y, GET(shape_record, e, y) - (uint32_t)((int32_t)(s + 0x800) >> 12));
    uint32_t list = GET(shape_spec, type, pictures);
    const uint32_t picture = GET(shape_record, e, picture);
    if (picture <= GET(shape_spec, type, loop)) {                       /* by the angle */
        const uint16_t per = GET(shape_spec, type, angle_half), twice = (uint16_t)(per * 2);
        if (!twice) rt_divide_error();
        list += (uint32_t)((uint16_t)(GET(shape_record, e, angle) + per) / twice) << 2;
    }
    const uint32_t data = rd32(list + picture) + GET(shape_spec, type, sprites) + rd32(G_ARENA_BASE);
    const uint16_t w = GET(shape_spec, type, w), h = GET(shape_spec, type, h);
    const uint16_t x = (uint16_t)((int32_t)(GET(shape_record, e, x) - ((uint32_t)w << 15) + 0x8000) >> 16);
    const uint16_t y = (uint16_t)((int32_t)(GET(shape_record, e, y) - ((uint32_t)h << 15) + 0x8000) >> 16);
    if (!on_screen(x, y, w, h, 0xc8)) return ends(e, SHAPES_COUNT);
    sprite_draw(data, x, y, w, h);
    return true;
}

/* ---- the polygons (0x41bd7c) ----------------------------------------------------------------- */

static void polygons_step(void)
{
    const uint16_t n = rd16(POLYGONS_COUNT);
    if (!n) return;
    wr16(G_LEFT, n);
    uint32_t e = POLYGONS;
    do {
        do e += sizeof(polygon_record); while (!GET(polygon_record, e, live));
        const uint32_t type = rd32(GET(polygon_record, e, kind) + POLYGON_KINDS);
        add_at(AT(polygon_record, e, fall), GET(polygon_record, e, fall_step));
        if (sw(AT(polygon_record, e, fall)) > 0x17c) {
            SET(polygon_record, e, live, 0);
            add_at(POLYGONS_COUNT, 0xffff);
        } else if (!(rd16(G_FRAME) & GET(polygon_record, e, skip))) {
            uint32_t at = GET(polygon_spec, type, list);
            uint16_t left = GET(polygon_spec, type, count);
            do {
                const uint32_t points = rd32(at);
                at += 4;
                project_points(at, (uint16_t)points, e);
                at += 4u * ((uint16_t)points ? (uint16_t)points : 0x10000u);
                wr32(G_POLY_COLOUR, rd32(at));
                at += 4;
                wr32(G_POLY_AT, G_POLY_POINTS);
                const int32_t select = (int32_t)GET(polygon_record, e, blend) - 8;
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
    shot_table(BULLETS_COUNT, f_434c32, 0x41b3a7u, BULLETS, sizeof(bullet_record), bullet_step);
    shot_table(HAZARDS_COUNT, f_434cc7, 0x41b7a0u, HAZARDS, sizeof(hazard_record), hazard_step);
    shot_table(SHAPES_COUNT, f_434d5c, 0x41b9fau, SHAPES, sizeof(shape_record), shape_step);
    polygons_step();
    entry_regs_restore(&saved);
    x86_ret();
}
