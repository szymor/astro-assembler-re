/*
 * The enemy classes (stage C, docs/plan.md), in plain C, one class at a time.
 * Each class has a table of records (state.h); every frame
 * its driver (called from 0x4244a8 with the others) moves each live record,
 * runs its state handler from the class's handler table, and draws it. The
 * drivers are the entries (HAND_STATE in replaced.h); they leave the
 * registers as they found them. How the enemies die is in deaths.c.
 *
 * What the classes share stays register-level for now and is called with
 * core_call: Core_PickNearerPlayer (0x4422d6), Core_PlayerDistance
 * (0x41b494), the bullet spawner (0x41b563), the 3D helpers and the handlers
 * in the handler tables that the C here does not have.
 *
 * Positions: y in half pixels, x in 1/32 half pixels of the
 * playfield; the view's scroll (G_SCROLL_X) is in half pixels.
 */
#include "core.h"
#include "render.h"

#define G_LOOP_LEFT     0x46ffa4u   /* word: records still to step (the drivers' loop) */
#define G_HANDLER       0x46ffb0u   /* dword: the state handler being called */
#define G_FLASH_TABLE   0x470ff8u   /* words: a hit flash's on/off pattern, by frames left */
#define G_SHOT_SPEED    0x46ffc4u   /* dword: the next bullet's speed */
#define G_SHOT_MIN      0x470ff4u   /* words: its limits (the difficulty) */
#define G_SHOT_MAX      0x470ff6u
#define G_SILHOUETTE    0x4b3bb0u   /* dword: the silhouette's fill pattern */

/* The bullet spawner's inputs besides the registers. */
#define G_SHOT_SPREAD   0x46ff42u   /* word: extra pairs of bullets */
#define G_SHOT_ANGLE    0x46ff44u   /* word: angle offset */
#define G_SHOT_EFFECT   0x46ff84u   /* dword: a muzzle effect (0 = none) */

/* ---- the shared steps -------------------------------------------------------- */

static int16_t s16(uint32_t va) { return (int16_t)rd16(va); }
static uint32_t imul(uint32_t a, uint32_t b) { return (uint32_t)((int64_t)(int32_t)a * (int32_t)b); }
static uint32_t sar(uint32_t a, unsigned n) { return (uint32_t)((int32_t)a >> n); }

/* Core_PickNearerPlayer (0x4422d6) for the point (AX, BX): the target
 * (G_TARGET_*) becomes the nearer player. */
static void pick_target(uint16_t ax, uint16_t bx)
{
    pick_nearer_player(ax, bx);
    DIFF_POISON(R_EAX, 2);                         /* the original leaves AX and BX set */
    DIFF_POISON(R_EBX, 2);
}

/* ---- class 1 (table 0x527568, 0x38 bytes) -------------------------------------- */
#define E1_HANDLERS 0x4711ecu

/* 0x424636: the target, then the move; a record that leaves the playfield
 * (x beyond 0x6400 or left of minus its width, y beyond 400) is freed. */
static void e1_move(uint32_t e)
{
    pick_target((uint16_t)(GET(enemy1_record, e, y) + GET(enemy1_record, e, kind.h)),
                (uint16_t)((s16(AT(enemy1_record, e, x)) >> 5) + GET(enemy1_record, e, kind.w) - rd16(G_SCROLL_X)));
    const int16_t x = (int16_t)(GET(enemy1_record, e, x) + GET(enemy1_record, e, dx)),
                  y = (int16_t)(GET(enemy1_record, e, y) + GET(enemy1_record, e, dy));
    const int16_t left = (int16_t)-(int16_t)(GET(enemy1_record, e, kind.w) << 6);
    if (x < 0x6400 && x > left && y < 0x190) {
        SET(enemy1_record, e, x, (uint16_t)x);
        SET(enemy1_record, e, y, (uint16_t)y);
        return;
    }
    SET(enemy1_record, e, health, 0);
    wr16(ENEMIES1_COUNT, (uint16_t)(rd16(ENEMIES1_COUNT) - 1));
}

/* 0x42469a: the gun. Core_PlayerDistance from the gun; if the target is in
 * range and far enough, the distance picks the bullet's speed (within the
 * difficulty's limits) and how fast the delay counts down; when it runs out,
 * a bullet. */
static void e1_fire(uint32_t e)
{
    uint32_t dist;
    const bool aimed = player_distance((uint16_t)(GET(enemy1_record, e, y) + GET(enemy1_record, e, kind.gun_y)),
                                           (uint16_t)((s16(AT(enemy1_record, e, x)) >> 5) + GET(enemy1_record, e, kind.gun_x)), &dist);
    if (!aimed || dist < 0x320000u) return;
    const uint16_t d = (uint16_t)(dist >> 20);
    uint16_t speed = d;
    if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
    if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
    wr32(G_SHOT_SPEED, speed);
    uint16_t step = d < 2 ? 2 : d > 4 ? 4 : d;
    const int16_t left = s16(AT(enemy1_record, e, fire_wait));
    SET(enemy1_record, e, fire_wait, (uint16_t)(left - step));
    if (left > (int16_t)step) return;               /* SUB; JG */
    SET(enemy1_record, e, fire_wait, GET(enemy1_record, e, fire_delay));
    wr16(G_SHOT_SPREAD, 0);
    wr16(G_SHOT_ANGLE, 0);
    wr32(G_SHOT_EFFECT, 0);
    spawn_bullets(dist, GET(enemy1_record, e, kind.bullet));
    DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
    DIFF_POISON(R_EBP, 4);
}

/* Where the target is across the screen from the record: negative if left. */
static int16_t e1_target_side(uint32_t e)
{
    return (int16_t)(rd16(G_TARGET_X) + rd16(G_SCROLL_X) + 0x20 - GET(enemy1_record, e, kind.w) - (s16(AT(enemy1_record, e, x)) >> 5));
}

/* 0x424567: fires, and steers across towards the target (x speed within
 * +-0x40). */
static void e1_steer(uint32_t e)
{
    e1_fire(e);
    const uint16_t acc = GET(enemy1_record, e, accel);
    if (e1_target_side(e) < 0) {
        SET(enemy1_record, e, dx, (uint16_t)(GET(enemy1_record, e, dx) - acc));
        if (s16(AT(enemy1_record, e, dx)) < -0x40) SET(enemy1_record, e, dx, 0xffc0);
    } else {
        SET(enemy1_record, e, dx, (uint16_t)(GET(enemy1_record, e, dx) + acc));
        if (s16(AT(enemy1_record, e, dx)) > 0x40) SET(enemy1_record, e, dx, 0x40);
    }
}

/* 0x4245b7: comes down until the target is within 2/3 of its height below,
 * then turns towards it and speeds up across (within +-0x60), firing. */
static void e1_swoop(uint32_t e)
{
    if (GET(enemy1_record, e, dx)) {
        e1_fire(e);
        SET(enemy1_record, e, dx, (uint16_t)(GET(enemy1_record, e, dx) + GET(enemy1_record, e, accel)));
        if (s16(AT(enemy1_record, e, dx)) <= -0x60) SET(enemy1_record, e, dx, 0xffa0);
        else if (s16(AT(enemy1_record, e, dx)) > 0x60) SET(enemy1_record, e, dx, 0x60);
        return;
    }
    const uint16_t ty = rd16(G_TARGET_Y);
    const int16_t reach = (int16_t)((int16_t)(uint16_t)(ty << 2) / 6);   /* CWD; IDIV CX */
    if ((int16_t)(ty - GET(enemy1_record, e, y)) > reach) return;
    if (e1_target_side(e) >= 0) SET(enemy1_record, e, accel, (uint16_t)-(int16_t)GET(enemy1_record, e, accel));
    SET(enemy1_record, e, dx, GET(enemy1_record, e, accel));
}

/* 0x424730: the frame by x speed ((speed + 0x40) / 26, 0..4); while a hit
 * flashes, every other frame of its pattern as a silhouette. */
static void e1_draw(uint32_t e)
{
    const int16_t q = (int16_t)(int16_t)(GET(enemy1_record, e, dx) + 0x40) / 26;   /* IDIV BL: AL */
    uint8_t frame = (uint8_t)q;
    if (frame & 0x80) frame = 0;
    if (frame > 4) frame = 4;
    const uint32_t data = rd16(GET(enemy1_record, e, kind.frames) + frame * 2u) + GET(enemy1_record, e, kind.sprites) + rd32(G_ARENA_BASE);
    const uint16_t y = (uint16_t)(s16(AT(enemy1_record, e, y)) >> 1);
    const uint16_t x = (uint16_t)((int16_t)((s16(AT(enemy1_record, e, x)) >> 5) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t w = GET(enemy1_record, e, kind.w), h = GET(enemy1_record, e, kind.h), flash = GET(enemy1_record, e, flash);
    if (flash) {
        SET(enemy1_record, e, flash, (uint16_t)(flash - 2));
        if (rd16(flash + G_FLASH_TABLE)) {
            wr32(G_SILHOUETTE, 0xababababu);
            sprite_silhouette(data, x, y, w, h);
            return;
        }
    }
    sprite_draw(data, x, y, w, h);
}

/* The state handler: the C one for the class's own table entries, else the
 * register-level one (with EBP at the record; the driver goes on with the
 * EBP it leaves). */
static uint32_t e1_state(uint32_t e)
{
    const uint32_t handler = rd32(GET(enemy1_record, e, state) + E1_HANDLERS);
    wr32(G_HANDLER, handler);
    switch (handler) {
    case 0x42469au: e1_fire(e); return e;
    case 0x424567u: e1_steer(e); return e;
    case 0x4245b7u: e1_swoop(e); return e;
    default:
        WR_REG(R_EDX, 4, handler);
        WR_REG(R_EBP, 4, e);
        core_callind(handler, 0x424557u);
        return EBP;
    }
}

/* Enemy1_Step (0x424512). */
HAND_FN(424512)
{
    const entry_regs saved = entry_regs_save();
    const uint16_t n = rd16(ENEMIES1_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = ENEMIES1;
        do {
            do e += sizeof(enemy1_record); while (!GET(enemy1_record, e, health));
            e1_move(e);
            if (GET(enemy1_record, e, health)) {
                const uint32_t at = e;
                e1_draw(e1_state(e));
                e = at;
            }
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- class 2 (table 0x5278b0, 0x9a bytes): a 3D model -------------------------
 * Its origin and the template's two corners are projected with its vertices: a
 * record whose corners leave the screen while leaving is freed. */
#define G_VERTS     0x4b5d94u   /* the rotated vertices */
#define G_SCREEN_XY 0x4b7504u   /* per vertex: projected x, y words */
#define G_DEPTHS    0x4b7cd4u
#define G_FACE_VERTS 0x4b461cu  /* dword: the vertices Render_DrawFaces reads */
#define G_VIEW_X    0x4b4618u   /* words: the view's centre on the screen */
#define G_VIEW_Y    0x4b461au

/* 0x424880: the model rotated by its angles (Math_RotateVertices), with its
 * origin and two box points after the vertices; all moved to its position
 * (Core_AddVectors) and projected (Core_NormaliseVectors); the three extra
 * points give its screen position and box; the angles step; then its faces
 * (by hit flash) are drawn around the screen's centre (160, 100). */
static void e2_model(uint32_t e)
{
    const uint32_t n = GET(enemy2_record, e, kind.vertex_count);
    wr16(G_LOOP_LEFT, (uint16_t)n);
    rotate_vertices(GET(enemy2_record, e, kind.vertices), G_VERTS, AT(enemy2_record, e, spin));
    uint32_t at = G_VERTS + n * 12;
    for (int i = 0; i < 3; i++, at += 4) wr32(at, 0);
    for (int i = 0; i < 6; i++, at += 4) wr32(at, GET(enemy2_record, e, kind.corners[i]));
    add_vectors(G_VERTS, n + 3, GET(enemy2_record, e, pos[0]), GET(enemy2_record, e, pos[2]), GET(enemy2_record, e, pos[1]));
    normalise_vectors(G_VERTS, n + 3, G_SCREEN_XY, G_DEPTHS);
    static const uint8_t field[6] = {
        offsetof(enemy2_record, x), offsetof(enemy2_record, y), offsetof(enemy2_record, left),
        offsetof(enemy2_record, top), offsetof(enemy2_record, right), offsetof(enemy2_record, bottom)};
    for (int i = 0; i < 6; i++)
        wr16(e + field[i], (uint16_t)((s16(G_SCREEN_XY + n * 4 + 2 * i) >> 2) + (i & 1 ? 0x64 : 0xa0)));
    step_angles(AT(enemy2_record, e, spin));
    uint32_t state = GET(enemy2_record, e, flash);
    if (state) {
        SET(enemy2_record, e, flash, state - 2);
        state = rd16(state + G_FLASH_TABLE);
    }
    const uint32_t faces = rd32(GET(enemy2_record, e, kind.faces) + state * 4);
    wr32(G_FACE_VERTS, G_VERTS);
    wr16(G_LOOP_LEFT, GET(enemy2_record, e, kind.face_count));
    wr16(G_VIEW_X, 0xa0);
    wr16(G_VIEW_Y, 0x64);
    draw_faces(faces);
}

/* 0x4249a8: waits to appear; arrives (state 1) by its step until it is
 * where it should be; leaves (state 2) by its step until its box is off the
 * screen, then is freed; else (state 0, and while arriving) its gun: as
 * class 1's, the fire delay shortening with time; and after `stay` frames it
 * leaves. */
static void e2_update(uint32_t e)
{
    if (GET(enemy2_record, e, wait)) {
        SET(enemy2_record, e, wait, (uint16_t)(GET(enemy2_record, e, wait) - 1));
        return;
    }
    const uint16_t state = GET(enemy2_record, e, state);
    if (state == 1) {
        for (int i = 0; i < 3; i++) SET(enemy2_record, e, pos[i], GET(enemy2_record, e, pos[i]) - GET(enemy2_record, e, arrive[i]));
        if (!(((((GET(enemy2_record, e, pos[0]) ^ GET(enemy2_record, e, dest[0])) | GET(enemy2_record, e, pos[1])) ^ GET(enemy2_record, e, dest[1]))
               | GET(enemy2_record, e, pos[2])) ^ GET(enemy2_record, e, dest[2]))) {
            SET(enemy2_record, e, state, 0);
            return;
        }
    } else if (state) {
        if (s16(AT(enemy2_record, e, left)) >= 0x140 || s16(AT(enemy2_record, e, top)) >= 0xc8
            || s16(AT(enemy2_record, e, right)) < 0 || s16(AT(enemy2_record, e, bottom)) < 0) {
            SET(enemy2_record, e, health, 0);
            wr16(ENEMIES2_COUNT, (uint16_t)(rd16(ENEMIES2_COUNT) - 1));
            return;
        }
        for (int i = 0; i < 3; i++) SET(enemy2_record, e, pos[i], GET(enemy2_record, e, pos[i]) - GET(enemy2_record, e, leave[i]));
        return;
    }
    if (GET(enemy2_record, e, fire_delay) != GET(enemy2_record, e, fire_least)) {
        const uint16_t d = GET(enemy2_record, e, fire_every);
        if (!d) rt_divide_error();
        if (!(rd16(G_GAME_TIME) % d)) SET(enemy2_record, e, fire_delay, (uint16_t)(GET(enemy2_record, e, fire_delay) - 1));
    }
    uint32_t dist;
    const bool aimed = player_distance((uint16_t)(GET(enemy2_record, e, y) * 2 - GET(enemy2_record, e, kind.gun_y)),
                                           (uint16_t)(GET(enemy2_record, e, x) * 2 + rd16(G_SCROLL_X) - GET(enemy2_record, e, kind.gun_x)), &dist);
    if (aimed && dist >= 0x300000u) {
        const uint16_t d = (uint16_t)(dist >> 20);
        uint16_t speed = d;
        if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
        if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
        wr32(G_SHOT_SPEED, speed);
        const uint16_t step = d < 2 ? 2 : d > 4 ? 4 : d;
        const int16_t left = s16(AT(enemy2_record, e, fire_wait));
        SET(enemy2_record, e, fire_wait, (uint16_t)(left - step));
        if (left <= (int16_t)step) {
            SET(enemy2_record, e, fire_wait, GET(enemy2_record, e, fire_delay));
            wr16(0x46ff40u, GET(enemy2_record, e, shot_step));
            wr16(G_SHOT_SPREAD, GET(enemy2_record, e, shot_pairs));
            wr16(G_SHOT_ANGLE, 0);
            wr32(G_SHOT_EFFECT, 0);
            spawn_bullets(dist, GET(enemy2_record, e, kind.bullet));
            DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
            DIFF_POISON(R_EBP, 4);
        }
    }
    if (GET(enemy2_record, e, stay)) {
        SET(enemy2_record, e, stay, (uint16_t)(GET(enemy2_record, e, stay) - 1));
        if (!GET(enemy2_record, e, stay)) SET(enemy2_record, e, state, 2);
    }
}

/* The two drivers: the frame's enemy step draws the records holding still
 * (0x4247d5); a later step (0x424828) draws the others and updates them all.
 * A record not yet appeared is not drawn. The model uses the loop's counter
 * word, which the driver saves around it. */
static void e2_drive(bool second)
{
    const uint16_t n = rd16(ENEMIES2_COUNT);
    if (!n) return;
    wr16(G_LOOP_LEFT, n);
    uint32_t e = ENEMIES2;
    do {
        do e += sizeof(enemy2_record); while (!GET(enemy2_record, e, health));
        if ((GET(enemy2_record, e, state) != 0) == second && !GET(enemy2_record, e, wait)) {
            const uint16_t left = rd16(G_LOOP_LEFT);
            e2_model(e);
            wr16(G_LOOP_LEFT, left);
        }
        if (second) e2_update(e);
        wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
    } while (rd16(G_LOOP_LEFT));
}

/* Enemy2_DrawHolding (0x4247d5). */
HAND_FN(4247d5)
{
    const entry_regs saved = entry_regs_save();
    e2_drive(false);
    entry_regs_restore(&saved);
    x86_ret();
}

/* Enemy2_Step (0x424828). */
HAND_FN(424828)
{
    const entry_regs saved = entry_regs_save();
    e2_drive(true);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- class 3 (table 0x527e20, 0x98 bytes): a 3D model on a path ----------------
 * From swap2 on, a far record whose corners leave the playfield is freed. */
#define E3_DEPTHS    0x527d80u  /* dwords: the records' depths, sorted far first, */
#define E3_ORDER     0x527dd0u  /* with the records */
#define E3_POINT     0x47960cu  /* the current path point: x, y, z dwords, */
#define E3_ANGLES    0x479618u  /* and its angles (dwords: +0, +8, +4) */
#define G_SCALED     0x4b4624u  /* the vertices turned by the angle script */
#define G_MODEL      0x46ff5cu  /* dword: the vertices to place */

/* Frees a class-3 record (0x424eb0). */
static void e3_free(uint32_t e)
{
    SET(enemy3_record, e, health, 0);
    wr16(ENEMIES3_COUNT, (uint16_t)(rd16(ENEMIES3_COUNT) - 1));
}

/* 0x424c0d: every record's depth (its path point's z plus its z offset)
 * next to it, for Core_SortDescending; a record at the path's end is freed
 * (0x424c4c). */
static void e3_sort(uint16_t n)
{
    uint32_t e = ENEMIES3, slot = E3_DEPTHS;
    do {
        do e += sizeof(enemy3_record); while (!GET(enemy3_record, e, health));
        const uint32_t point = GET(enemy3_record, e, path) + rd32(G_ARENA_BASE);
        if (rd32(point) == 0x80000000u) {
            e3_free(e);
        } else {
            wr32(slot + 0x50, e);
            wr32(slot, rd32(point + 8) + GET(enemy3_record, e, offset_z));
            slot += 4;
        }
    } while (--n);
    const uint32_t last = rd16(ENEMIES3_COUNT) - 1u;
    if ((int32_t)last <= 0) return;
    sort_descending(E3_DEPTHS, E3_ORDER, 0, last << 2);
}

/* 0x424c6c: the model turned by its spin angles (which step) or by the next
 * angles of its script (Math_RotateVerticesScaled); then at its next path
 * point (a record at the path's end is freed), rotated by that point's
 * angles, placed and projected as class 2's, around the playfield's centre. */
static void e3_model(uint32_t e)
{
    wr32(G_MODEL, GET(enemy3_record, e, kind.vertices));
    wr16(G_LOOP_LEFT, GET(enemy3_record, e, kind.vertex_count));
    uint32_t angles = 0;
    if (rd32(AT(enemy3_record, e, spin[0])) | rd32(AT(enemy3_record, e, spin[1])) | rd32(AT(enemy3_record, e, spin[2]))) {
        angles = AT(enemy3_record, e, spin);
        step_angles(angles);
    } else if (GET(enemy3_record, e, angles)) {
        const uint32_t at = GET(enemy3_record, e, angles) + rd32(G_ARENA_BASE);
        if (rd16(at) != 0x8000) {
            wr32(E3_ANGLES, rd16(at));
            wr32(E3_ANGLES + 8, rd16(at + 2));
            wr32(E3_ANGLES + 4, rd16(at + 4));
            SET(enemy3_record, e, angles, GET(enemy3_record, e, angles) + 6);
            angles = E3_ANGLES;
        }
    }
    if (angles) {
        const uint32_t model = rd32(G_MODEL);
        wr32(G_MODEL, G_SCALED);
        rotate_vertices_scaled(model, G_SCALED, angles);
    }
    const uint32_t point = GET(enemy3_record, e, path) + rd32(G_ARENA_BASE);
    if (rd32(point) == 0x80000000u) {
        e3_free(e);
        return;
    }
    wr32(E3_POINT, rd32(point) + GET(enemy3_record, e, offset_x));
    wr32(E3_POINT + 4, rd32(point + 4) + GET(enemy3_record, e, offset_y));
    wr32(E3_POINT + 8, rd32(point + 8) + GET(enemy3_record, e, offset_z));
    wr32(E3_ANGLES, rd16(point + 12));
    wr32(E3_ANGLES + 8, rd16(point + 14));
    wr32(E3_ANGLES + 4, rd16(point + 16));
    SET(enemy3_record, e, path, GET(enemy3_record, e, path) + 0x12);

    const uint32_t n = GET(enemy3_record, e, kind.vertex_count);
    wr16(G_LOOP_LEFT, (uint16_t)n);
    rotate_vertices(rd32(G_MODEL), G_VERTS, E3_ANGLES);
    uint32_t at = G_VERTS + n * 12;
    for (int i = 0; i < 3; i++, at += 4) wr32(at, 0);
    for (int i = 0; i < 6; i++, at += 4) wr32(at, GET(enemy3_record, e, kind.corners[i]));
    add_vectors(G_VERTS, n + 3, rd32(E3_POINT), rd32(E3_POINT + 8), rd32(E3_POINT + 4));
    normalise_vectors(G_VERTS, n + 3, G_SCREEN_XY, G_DEPTHS);
    static const uint8_t field[6] = {
        offsetof(enemy3_record, x), offsetof(enemy3_record, y), offsetof(enemy3_record, left),
        offsetof(enemy3_record, top), offsetof(enemy3_record, right), offsetof(enemy3_record, bottom)};
    for (int i = 0; i < 6; i++)
        wr16(e + field[i], (uint16_t)((s16(G_SCREEN_XY + n * 4 + 2 * i) >> 1) + (i & 1 ? 0xc8 : 0x190)));
    uint32_t state = GET(enemy3_record, e, flash);
    if (state) {
        SET(enemy3_record, e, flash, state - 2);
        state = rd16(state + G_FLASH_TABLE);
    }
    const uint32_t faces = rd32(GET(enemy3_record, e, kind.faces) + state * 4);
    wr32(G_FACE_VERTS, G_VERTS);
    wr16(G_LOOP_LEFT, GET(enemy3_record, e, kind.face_count));
    wr16(G_VIEW_X, (uint16_t)((int16_t)(uint16_t)(0x190 - rd16(G_SCROLL_X)) >> 1));
    wr16(G_VIEW_Y, 0x64);
    draw_faces(faces);
}

/* 0x424f61: the sound cues due at this frame count (0: none). */
static void e3_sounds(uint32_t e)
{
    const uint32_t frame = GET(enemy3_record, e, sound_time);
    if (!frame) return;
    wr32(0x5188ecu, 1);
    wr32(0x556af4u, (uint32_t)(int32_t)(int16_t)(GET(enemy3_record, e, x) - rd16(G_SCROLL_X)));
    uint32_t cue = AT(enemy3_record, e, cues), left = 2;
    do {
        if (rd32(cue) == frame) {
            wr32(0x5188f0u, rd32(cue + 4));
            wr32(0x556af0u, 2);
            const uint32_t option = rd32(cue + 8);
            if (option) {
                wr32(0x556af0u, rd32(0x556af0u) | 4);
                wr32(0x556af8u, option);
            }
            sound_play_list();
            DIFF_POISON(R_EAX, 4);                 /* left set in the original */
            DIFF_POISON(R_ECX, 4);
            DIFF_POISON(R_ESI, 4);
            DIFF_POISON(R_EBX, 4);
        }
        cue += 0xc;
    } while (--left);
    SET(enemy3_record, e, sound_time, GET(enemy3_record, e, sound_time) + 1);
}

/* 0x424e5a: counts its frames (nothing before 0); the sound cues; swaps
 * near and far at swap1 and swap2; a far one from swap2 on is freed once its box
 * leaves the playfield; a near one fires (as class 2). */
static void e3_update(uint32_t e)
{
    SET(enemy3_record, e, time, (uint16_t)(GET(enemy3_record, e, time) + 1));
    if (s16(AT(enemy3_record, e, time)) < 0) return;
    e3_sounds(e);
    const uint16_t t = GET(enemy3_record, e, time);
    if (t == GET(enemy3_record, e, swap1)) SET(enemy3_record, e, far, GET(enemy3_record, e, far) ^ 1);
    if (t == GET(enemy3_record, e, swap2)) SET(enemy3_record, e, far, GET(enemy3_record, e, far) ^ 1);
    if (GET(enemy3_record, e, far)) {
        if (t < GET(enemy3_record, e, swap2)) return;
        if (s16(AT(enemy3_record, e, left)) >= 0x320 || s16(AT(enemy3_record, e, top)) >= 0x190
            || s16(AT(enemy3_record, e, right)) < 0 || s16(AT(enemy3_record, e, bottom)) < 0) e3_free(e);
        return;
    }
    uint32_t dist;
    const bool aimed = player_distance((uint16_t)(GET(enemy3_record, e, y) - GET(enemy3_record, e, kind.gun_y)),
                                           (uint16_t)(GET(enemy3_record, e, x) - GET(enemy3_record, e, kind.gun_x)), &dist);
    if (!aimed || dist < 0x360000u) return;
    const uint16_t d = (uint16_t)(dist >> 20);
    uint16_t speed = d;
    if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
    if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
    wr32(G_SHOT_SPEED, speed);
    const uint16_t step = d < 2 ? 2 : d > 4 ? 4 : d;
    const int16_t left = s16(AT(enemy3_record, e, fire_wait));
    SET(enemy3_record, e, fire_wait, (uint16_t)(left - step));
    if (left > (int16_t)step) return;
    SET(enemy3_record, e, fire_wait, GET(enemy3_record, e, fire_delay));
    wr16(0x46ff40u, GET(enemy3_record, e, shot_step));
    wr16(G_SHOT_SPREAD, GET(enemy3_record, e, shot_pairs));
    wr16(G_SHOT_ANGLE, 0);
    wr32(G_SHOT_EFFECT, 0);
    spawn_bullets(dist, GET(enemy3_record, e, kind.bullet));
    DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
    DIFF_POISON(R_EBP, 4);
}

/* The two drivers walk the records in depth order (far first): the frame
 * step sorts them and draws the near ones (0x424b55), the later step draws
 * the far ones and updates them all (0x424bb7). A record not yet started is
 * neither drawn nor moved on. */
static void e3_drive(bool second)
{
    if (!rd16(ENEMIES3_COUNT)) return;
    if (!second) {
        e3_sort(rd16(ENEMIES3_COUNT));
        if (!rd16(ENEMIES3_COUNT)) return;
    }
    wr16(G_LOOP_LEFT, rd16(ENEMIES3_COUNT));
    uint32_t at = E3_ORDER;
    do {
        uint32_t e;
        do { e = rd32(at); at += 4; } while (!GET(enemy3_record, e, health));
        if ((GET(enemy3_record, e, far) != 0) == second && s16(AT(enemy3_record, e, time)) >= 0) {
            const uint16_t left = rd16(G_LOOP_LEFT);
            e3_model(e);
            wr16(G_LOOP_LEFT, left);
        }
        if (second) e3_update(e);
        wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
    } while (rd16(G_LOOP_LEFT));
}

/* Enemy3_DrawNear (0x424b55). */
HAND_FN(424b55)
{
    const entry_regs saved = entry_regs_save();
    e3_drive(false);
    entry_regs_restore(&saved);
    x86_ret();
}

/* Enemy3_Step (0x424bb7). */
HAND_FN(424bb7)
{
    const entry_regs saved = entry_regs_save();
    e3_drive(true);
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- class 4 (table 0x528a00, 0x42 bytes) -------------------------------------
 * The bob is a list of y steps in the arena (E4_BOB, 0x80 ends); after it the
 * record goes up at 2 a frame until it is above the screen, and is freed. It
 * fires from place 0x46 of the bob on. */
#define E4_BOB    0x23b631u         /* arena offset of the bob's y steps */

/* 0x424ff8 for one record; false when it was freed and was the last. */
static bool e4_step(uint32_t e)
{
    if (GET(enemy4_record, e, wait)) {
        SET(enemy4_record, e, wait, (uint16_t)(GET(enemy4_record, e, wait) - 1));
        return true;
    }
    SET(enemy4_record, e, x, (uint16_t)(GET(enemy4_record, e, x) + GET(enemy4_record, e, dx)));
    const uint16_t past = GET(enemy4_record, e, grow_at);
    if (GET(enemy4_record, e, enter)) {
        SET(enemy4_record, e, enter, (uint16_t)(GET(enemy4_record, e, enter) - 1));
        SET(enemy4_record, e, y, (uint16_t)(GET(enemy4_record, e, y) + 2));
    } else {
        if (GET(enemy4_record, e, frame) != GET(enemy4_record, e, frame_max) && GET(enemy4_record, e, bob) >= past) {
            const uint16_t d = GET(enemy4_record, e, frame_every);
            if (!d) rt_divide_error();
            if (!(rd16(G_GAME_TIME) % d)) SET(enemy4_record, e, frame, (uint16_t)(GET(enemy4_record, e, frame) + 2));
        }
        const int8_t dy = (int8_t)rd8(GET(enemy4_record, e, bob) + E4_BOB + rd32(G_ARENA_BASE));
        if ((uint8_t)dy != 0x80) {
            SET(enemy4_record, e, bob, (uint16_t)(GET(enemy4_record, e, bob) + 1));
            SET(enemy4_record, e, y, (uint16_t)(GET(enemy4_record, e, y) + dy));
        } else {
            SET(enemy4_record, e, y, (uint16_t)(GET(enemy4_record, e, y) - 2));
            if (s16(AT(enemy4_record, e, y)) <= (int16_t)-(int16_t)GET(enemy4_record, e, kind.h)) {
                SET(enemy4_record, e, health, 0);
                wr16(ENEMIES4_COUNT, (uint16_t)(rd16(ENEMIES4_COUNT) - 1));
                return rd16(ENEMIES4_COUNT) != 0;
            }
        }
    }
    /* The frame: one back on every fourth game frame while it is still
     * growing towards frame_max and the bob is short of grow_at, or once it is full. */
    uint32_t frame = GET(enemy4_record, e, frame);
    if ((uint16_t)frame == GET(enemy4_record, e, frame_max) || GET(enemy4_record, e, bob) < past)
        if (!(rd32(G_GAME_TIME) & 3)) frame -= 2;
    const uint32_t data = rd32(frame * 2 + GET(enemy4_record, e, kind.frames)) + GET(enemy4_record, e, kind.sprites) + rd32(G_ARENA_BASE);

    if (GET(enemy4_record, e, bob) >= 0x46) {
        uint32_t dist;
        const bool aimed = player_distance((uint16_t)(GET(enemy4_record, e, y) * 2 + GET(enemy4_record, e, kind.gun_y)),
                                               (uint16_t)((s16(AT(enemy4_record, e, x)) >> 5) + GET(enemy4_record, e, kind.gun_x)), &dist);
        if (aimed && dist >= 0x320000u) {
            const uint16_t d = (uint16_t)(dist >> 20);
            uint16_t speed = d;
            if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
            if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
            wr32(G_SHOT_SPEED, speed);
            const uint16_t step = d < 2 ? 2 : d > 8 ? 8 : d;
            const int16_t left = s16(AT(enemy4_record, e, fire_wait));
            SET(enemy4_record, e, fire_wait, (uint16_t)(left - step));
            if (left <= (int16_t)step) {
                SET(enemy4_record, e, fire_wait, GET(enemy4_record, e, fire_delay));
                wr16(G_SHOT_SPREAD, 0);
                wr16(G_SHOT_ANGLE, 0);
                wr32(G_SHOT_EFFECT, 0);
                spawn_bullets(dist, GET(enemy4_record, e, kind.bullet));
                DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
                DIFF_POISON(R_EBP, 4);
            }
        }
    }
    const uint16_t x = (uint16_t)((int16_t)((s16(AT(enemy4_record, e, x)) >> 5) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t y = GET(enemy4_record, e, y), w = GET(enemy4_record, e, kind.w), h = GET(enemy4_record, e, kind.h), flash = GET(enemy4_record, e, flash);
    if (flash) {
        SET(enemy4_record, e, flash, (uint16_t)(flash - 2));
        if (rd16(flash + G_FLASH_TABLE)) {
            wr32(G_SILHOUETTE, 0xababababu);
            sprite_silhouette(data, x, y, w, h);
            return true;
        }
    }
    sprite_draw(data, x, y, w, h);
    return true;
}

/* Enemy4_Step (0x424ff8). When the last record is freed, the original
 * returns at once, leaving the loop's counter as it is. */
HAND_FN(424ff8)
{
    const entry_regs saved = entry_regs_save();
    const uint16_t n = rd16(ENEMIES4_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = ENEMIES4;
        do {
            do e += sizeof(enemy4_record); while (!GET(enemy4_record, e, health));
            if (!e4_step(e)) break;
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- class 5 (table 0x528ff0, 0x3e bytes) -------------------------------------
 * The x steps of a wave start again after 0x80. A record that reaches y 400 is
 * freed; when the last one goes, so does the wave's bonus countdown (0x494584). */
#define E5_PATTERNS 0x494564u   /* dwords: the wave patterns (arena offsets) */
#define E5_BONUS    0x494584u   /* word: kills left to the wave's bonus */

/* 0x425219 for one record; false when it was freed and was the last. */
static bool e5_step(uint32_t e)
{
    if (GET(enemy5_record, e, wait)) {
        SET(enemy5_record, e, wait, (uint16_t)(GET(enemy5_record, e, wait) - 1));
        return true;
    }
    const int16_t y = (int16_t)(GET(enemy5_record, e, y) + GET(enemy5_record, e, dy));
    if (y >= 0x190) {
        SET(enemy5_record, e, health, 0);
        wr16(ENEMIES5_COUNT, (uint16_t)(rd16(ENEMIES5_COUNT) - 1));
        if (rd16(ENEMIES5_COUNT)) return true;
        wr16(E5_BONUS, 0);
        return false;
    }
    SET(enemy5_record, e, y, (uint16_t)y);
    const uint32_t pattern = rd32(GET(enemy5_record, e, wave) + E5_PATTERNS) + rd32(G_ARENA_BASE);
    int8_t dx = (int8_t)rd8(pattern + GET(enemy5_record, e, wave_pos));
    if ((uint8_t)dx == 0x80) {
        SET(enemy5_record, e, wave_pos, 0);
        dx = (int8_t)rd8(pattern);
    }
    SET(enemy5_record, e, wave_pos, (uint8_t)(GET(enemy5_record, e, wave_pos) + 1));
    SET(enemy5_record, e, x, (uint16_t)(GET(enemy5_record, e, x) + dx));
    const uint16_t every = GET(enemy5_record, e, frame_every);
    if (!every) rt_divide_error();
    if (!(rd16(G_GAME_TIME) % every)) {
        const int16_t wrap = s16(AT(enemy5_record, e, frame_wrap));
        const int32_t sum = s16(AT(enemy5_record, e, frame)) + s16(AT(enemy5_record, e, frame_step));   /* ADD; JGE: the true sum */
        int16_t frame = (int16_t)sum;
        if (sum < 0) frame = (int16_t)(frame + wrap);
        if (frame >= wrap) frame = (int16_t)(frame - wrap);
        SET(enemy5_record, e, frame, (uint16_t)frame);
    }
    const uint32_t data = rd32(GET(enemy5_record, e, frame) + GET(enemy5_record, e, kind.frames)) + GET(enemy5_record, e, kind.sprites) + rd32(G_ARENA_BASE);
    const uint16_t sy = (uint16_t)(s16(AT(enemy5_record, e, y)) >> 1);
    const uint16_t sx = (uint16_t)((int16_t)(GET(enemy5_record, e, x) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t w = GET(enemy5_record, e, kind.w), h = GET(enemy5_record, e, kind.h), flash = GET(enemy5_record, e, flash);
    bool drawn = false;
    if (flash) {
        SET(enemy5_record, e, flash, (uint16_t)(flash - 2));
        if (rd16(flash + G_FLASH_TABLE)) {
            wr32(G_SILHOUETTE, 0xababababu);
            sprite_silhouette(data, sx, sy, w, h);
            drawn = true;
        }
    }
    if (!drawn) sprite_draw(data, sx, sy, w, h);

    uint32_t dist;
    const bool aimed = player_distance((uint16_t)(GET(enemy5_record, e, y) + GET(enemy5_record, e, kind.gun_y)),
                                           (uint16_t)(GET(enemy5_record, e, x) + GET(enemy5_record, e, kind.gun_x)), &dist);
    if (!aimed || dist < 0x360000u) return true;
    const uint16_t d = (uint16_t)(dist >> 20);
    uint16_t speed = d;
    if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
    if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
    wr32(G_SHOT_SPEED, speed);
    const uint16_t step = d < 2 ? 2 : d > 8 ? 8 : d;
    const int16_t left = s16(AT(enemy5_record, e, fire_wait));
    SET(enemy5_record, e, fire_wait, (uint16_t)(left - step));
    if (left > (int16_t)step) return true;
    SET(enemy5_record, e, fire_wait, GET(enemy5_record, e, fire_delay));
    wr16(G_SHOT_SPREAD, 0);
    wr16(G_SHOT_ANGLE, 0);
    wr32(G_SHOT_EFFECT, 0);
    spawn_bullets(dist, GET(enemy5_record, e, kind.bullet));
    DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
    DIFF_POISON(R_EBP, 4);
    return true;
}

/* Enemy5_Step (0x425219). */
HAND_FN(425219)
{
    const entry_regs saved = entry_regs_save();
    const uint16_t n = rd16(ENEMIES5_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = ENEMIES5;
        do {
            do e += sizeof(enemy5_record); while (!GET(enemy5_record, e, health));
            if (!e5_step(e)) break;
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- class 6 (table 0x529600, 0xbe bytes): a turret ship on a path ---------------
 * The damage stage makes the parts blink (0x495134: 4 on blinking frames).
 * A recoil falls back by 12 every third frame.
 * The turret's aim (0x4256cc) and its volley (0x4257a0) follow. */
#define E6_BLINK  0x495134u   /* dword: 4 on the damage blink's frames, else 0 */
#define E6_ANGLE  0x49512eu   /* word: the turret angle this frame */
#define E6_FLASH  0x495138u   /* words: the hit flash's frame offsets */

/* The texture mapper's set-up (texture.c), for the turret. */
#define G_TEX_X      0x4b3bb4u
#define G_TEX_Y      0x4b3bb8u
#define G_TEX_W      0x4b3bd4u
#define G_TEX_H      0x4b3bd8u
#define G_TEX_HALF_U 0x4b3bdcu
#define G_TEX_HALF_V 0x4b3be0u
#define G_TEX_PITCH  0x4b3be4u
#define G_TEX_DATA   0x4b3be8u
#define G_TEX_ZOOM   0x4b3becu

/* 0x425731: the turn from the turret's angle toward the target point
 * (x, y: Core_PickNearerPlayer's), from the turret's centre (the record's
 * position doubled plus turret_w, turret_h), in 32nds, y scaled by 0x13333 (16.16),
 * within -0x5a0..0x5a0 (each wrap tested once, signed). */
static uint16_t e6_turn_to(uint32_t e, uint16_t x, uint16_t y)
{
    const uint16_t cx = (uint16_t)(((uint16_t)(x + 0x20) << 5) - ((uint16_t)(2 * GET(enemy6_record, e, x) + GET(enemy6_record, e, turret_w)) << 5));
    const uint16_t dy = (uint16_t)(((uint16_t)(2 * GET(enemy6_record, e, y) + GET(enemy6_record, e, turret_h)) << 5)
                                   - ((uint16_t)(y + 0x24) << 5));
    const uint32_t vy = (uint32_t)((int32_t)((uint32_t)(int32_t)(int16_t)dy * 0x13333u) >> 16);
    uint16_t turn = (uint16_t)((uint16_t)(vector_angle((uint32_t)(int32_t)(int16_t)cx, vy) << 2) + 0x2d0 - GET(enemy6_record, e, angle));
    if ((int16_t)turn > 0x5a0) return (uint16_t)(turn - 0xb40);
    if ((int16_t)turn < -0x5a0) turn = (uint16_t)(turn + 0xb40);
    return turn;
}

/* 0x4256cc: the turret turns toward the nearer player, at most 0x20 a
 * frame; the new angle is kept only outside 0x411..0x72f (it cannot point
 * up). The sum's wrap tests the sign bit (JNS), its upper one is signed. */
static void e6_aim(uint32_t e)
{
    pick_nearer_player((uint16_t)(2 * GET(enemy6_record, e, y)), (uint16_t)(2 * GET(enemy6_record, e, x)));
    int16_t turn = (int16_t)e6_turn_to(e, rd16(G_TARGET_X), rd16(G_TARGET_Y));
    if (turn > 0x20) turn = 0x20;
    if (turn < -0x20) turn = -0x20;
    uint16_t a = (uint16_t)(turn + GET(enemy6_record, e, angle));
    if (a & 0x8000) a = (uint16_t)(a + 0xb40);
    if ((int16_t)a >= 0xb40) a = (uint16_t)(a - 0xb40);
    if ((int16_t)a >= 0x730 || (int16_t)a <= 0x410) SET(enemy6_record, e, angle, a);
}

/* Math_AngleToTable (0x442f91). */
static uint32_t e6_table(uint32_t a)
{
    a = 0xca4 - a;
    return (int32_t)a >= 0xb40 ? a - 0xb40 : a;
}

/* 0x4257f4: one shot of the volley, as the gun record g (turret_gun)
 * says: the muzzle effect in
 * a record of Core_FindFreeSlot100 at the gun's end, then a shape (`polygons` 0:
 * 0x4258ec, its values from the record's shot_speed .., and a sound) or a polygon
 * object (0x42596f: Core_StartObject28, and a sound), at the volley's angle
 * (0x495130). Nothing at all without a free record. */
static void e6_shot(uint32_t e, uint32_t g)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    const uint32_t at = e6_table(wrap_index(rd16(E6_ANGLE) + (uint32_t)(int32_t)(int16_t)GET(turret_gun, g, angle))) + arena;
    const uint32_t bx = (uint32_t)((int32_t)((uint32_t)(int32_t)(int16_t)rd16(at + 0x1f4f74u) * GET(turret_gun, g, reach_y) + 0x8000) >> 16);
    const uint32_t dx = (uint32_t)((int32_t)((uint32_t)(int32_t)(int16_t)rd16(at + 0x1f4f76u) * GET(turret_gun, g, reach_x) + 0x8000) >> 16);
    const uint32_t s = free_slot100();
    if (!s) return;
    SET(flash_record, s, age, 0);
    SET(flash_record, s, x, 1);
    SET(flash_record, s, y, 1);
    SET(flash_record, s, every, 1);
    SET(flash_record, s, mask, 0);
    SET(flash_record, s, layer, 0);
    SET(flash_record, s, blend, 8);
    SET(flash_record, s, at_x, AT(enemy6_record, e, x));
    SET(flash_record, s, at_y, AT(enemy6_record, e, y));
    const uint32_t muzzle = rd32(GET(turret_gun, g, muzzle) + 0x4953c8u);
    SET(flash_record, s, frame, rd32(muzzle));
    const uint16_t ox = (uint16_t)((uint16_t)((int16_t)(uint16_t)(GET(enemy6_record, e, turret_w) + 1) >> 1) + (uint16_t)dx);
    SET(flash_record, s, dx, (uint16_t)(ox + rd16(muzzle + 4)));
    const uint16_t oy = (uint16_t)((uint16_t)((int16_t)(uint16_t)(GET(enemy6_record, e, turret_h) + 1) >> 1) + (uint16_t)bx);
    SET(flash_record, s, dy, (uint16_t)(oy + rd16(muzzle + 6)));
    SET(flash_record, s, w, rd16(muzzle + 8));
    SET(flash_record, s, h, rd16(muzzle + 0xa));
    wr16(FLASHES_COUNT, (uint16_t)(rd16(FLASHES_COUNT) + 1));
    const uint16_t y = (uint16_t)(oy + GET(enemy6_record, e, y)), x = (uint16_t)(ox + GET(enemy6_record, e, x));
    const uint16_t angle = rd16(0x495130u);
    if (!GET(enemy6_record, e, polygons)) {
        wr16(0x46ff46u, GET(enemy6_record, e, shot_turn_max));
        wr16(0x46ff44u, GET(enemy6_record, e, shot_turn_less));
        wr16(0x46ff42u, GET(enemy6_record, e, shot_speed));
        wr16(0x46ff40u, GET(enemy6_record, e, shot_accel));
        wr16(0x46ff3eu, GET(enemy6_record, e, shot_speed_max));
        wr16(0x46ff3cu, GET(enemy6_record, e, shot_less_every));
        wr16(0x46ff48u, 0x2710);
        wr32(0x46ff84u, 0);
        hazard_spawn((uint16_t)(2 * x), (uint16_t)(2 * y), angle, GET(enemy6_record, e, bullet));
        sound(0x44777bu, 0);
    } else {
        wr16(0x46ff44u, 0x800);
        wr16(0x46ff42u, GET(enemy6_record, e, shot_speed));
        start_object28((uint32_t)(int32_t)(int16_t)x << 14, (uint32_t)(int32_t)(int16_t)y << 14, 0, GET(enemy6_record, e, bullet),
                       wrap_index(angle + 0x2d0u));
        sound(0x4472c6u, 0x398);
    }
}

/* 0x4257a0: a volley: a sound cue, the recoil (from recoil_from, its counter
 * cleared), the volley's angle (0x495130) a quarter turn back from the
 * turret's, and a shot from each of its gun_count guns (0 of them would be 65536). */
static void e6_volley(uint32_t e)
{
    cue_add(0x4bc1e4u, 0);
    SET(enemy6_record, e, recoil, GET(enemy6_record, e, recoil_from));
    SET(enemy6_record, e, recoil_time, 0);
    wr16(0x495130u, (uint16_t)wrap_index(rd16(E6_ANGLE) + 0xfffffd30u));
    uint32_t g = AT(enemy6_record, e, guns);
    uint16_t n = GET(enemy6_record, e, gun_count);
    do {
        e6_shot(e, g);
        g += sizeof(turret_gun);
    } while (--n);
}

/* An angle step within 0..0xb40 (ADD; JGE tests the true sum). */
static uint16_t e6_turn(uint16_t angle, uint16_t step)
{
    const int32_t sum = (int16_t)angle + (int16_t)step;
    int16_t a = (int16_t)sum;
    if (sum < 0) a = (int16_t)(a + 0xb40);
    if (a >= 0xb40) a = (int16_t)(a - 0xb40);
    return (uint16_t)a;
}

/* The damage stage and its blink (classes 6 to 8). */
static uint16_t damage_blink(uint32_t e, uint32_t blink_at)
{
    const uint16_t per = rd16(e + 2);
    if (!per) rt_divide_error();
    const uint16_t stage = (uint16_t)(rd16(e) / per);
    const uint16_t mask = stage >= 4 ? 0 : stage >= 2 ? 0xf : stage >= 1 ? 6 : 4;
    wr32(blink_at, mask && !(mask & rd16(G_GAME_TIME)) ? 4 : 0);
    return stage;
}

static uint32_t e6_step(uint32_t e)
{
    damage_blink(e, E6_BLINK);
    if (!GET(enemy6_record, e, path_wait)) {
        uint32_t at = GET(enemy6_record, e, path);
        if (rd16(at) == 0xffff) {
            SET(enemy6_record, e, health, 0);
            wr16(ENEMIES6_COUNT, (uint16_t)(rd16(ENEMIES6_COUNT) - 1));
            return e;
        }
        for (uint32_t i = 0; i < 10; i++) wr8(AT(enemy6_record, e, path_wait) + i, rd8(at + i));
        at += 10;
        SET(enemy6_record, e, x, (uint16_t)(GET(enemy6_record, e, x) + GET(enemy6_record, e, path_x)));
        SET(enemy6_record, e, y, (uint16_t)(GET(enemy6_record, e, y) + GET(enemy6_record, e, path_y)));
        SET(enemy6_record, e, path, at);
        if (GET(enemy6_record, e, path_wait)) SET(enemy6_record, e, path_wait, GET(enemy6_record, e, path_every));
    } else {
        SET(enemy6_record, e, path_wait, (uint16_t)(GET(enemy6_record, e, path_wait) - 1));
    }
    if (GET(enemy6_record, e, recoil)) {
        SET(enemy6_record, e, recoil_time, (uint16_t)(GET(enemy6_record, e, recoil_time) + 1));
        if (!(GET(enemy6_record, e, recoil_time) % 3)) SET(enemy6_record, e, recoil, (uint16_t)(GET(enemy6_record, e, recoil) - 0xc));
    }
    if (!GET(enemy6_record, e, sweep_wait)) {
        SET(enemy6_record, e, sweep_wait, GET(enemy6_record, e, sweep_delay));
        SET(enemy6_record, e, sweep_left, GET(enemy6_record, e, sweep_length));
    }
    SET(enemy6_record, e, sweep_wait, (uint16_t)(GET(enemy6_record, e, sweep_wait) - 1));
    if (GET(enemy6_record, e, sweep_left)) {                             /* the sweep */
        const uint32_t at = GET(enemy6_record, e, sweep_left) + GET(enemy6_record, e, sweep);
        SET(enemy6_record, e, sweep_left, (uint16_t)(GET(enemy6_record, e, sweep_left) - 4));
        wr16(E6_ANGLE, e6_turn(GET(enemy6_record, e, angle), rd16(at)));
        if (rd16(at + 2)) e6_volley(e);
    } else {                                          /* aimed, single shots and bursts */
        e6_aim(e);
        wr16(E6_ANGLE, GET(enemy6_record, e, angle));
        if (GET(enemy6_record, e, burst_left)) {
            if (!GET(enemy6_record, e, gap_wait)) {
                SET(enemy6_record, e, gap_wait, GET(enemy6_record, e, gap_delay));
                SET(enemy6_record, e, burst_left, (uint16_t)(GET(enemy6_record, e, burst_left) - 1));
                e6_volley(e);
            }
            SET(enemy6_record, e, gap_wait, (uint16_t)(GET(enemy6_record, e, gap_wait) - 1));
        } else {
            if (!GET(enemy6_record, e, fire_wait)) {
                SET(enemy6_record, e, fire_wait, GET(enemy6_record, e, fire_delay));
                e6_volley(e);
            }
            SET(enemy6_record, e, fire_wait, (uint16_t)(GET(enemy6_record, e, fire_wait) - 1));
        }
        if (!GET(enemy6_record, e, burst_wait)) {
            SET(enemy6_record, e, burst_wait, GET(enemy6_record, e, burst_delay));
            SET(enemy6_record, e, burst_left, GET(enemy6_record, e, burst));
        }
        SET(enemy6_record, e, burst_wait, (uint16_t)(GET(enemy6_record, e, burst_wait) - 1));
    }

    /* The body (blended, its frame alternating every four game frames), the
     * hull and the turret (by hit flash, else the damage blink). */
    const uint16_t x = GET(enemy6_record, e, x), y = GET(enemy6_record, e, y);
    uint32_t frames = GET(enemy6_record, e, body_frame) + GET(enemy6_record, e, body_frames);
    if ((rd16(G_GAME_TIME) / 4) & 1) frames += 4;
    sprite_remap(8, rd32(frames) + GET(enemy6_record, e, body_sprites) + rd32(G_ARENA_BASE), (uint16_t)(x + GET(enemy6_record, e, body_x)),
                 (uint16_t)(y + GET(enemy6_record, e, body_y)), GET(enemy6_record, e, body_w), GET(enemy6_record, e, body_h));
    uint32_t shade = 0;
    const uint16_t flash = GET(enemy6_record, e, flash);
    if (flash) {
        SET(enemy6_record, e, flash, (uint16_t)(flash - 2));
        shade = rd16(flash + E6_FLASH);
    }
    if (!shade) shade = rd32(E6_BLINK);
    sprite_draw(rd32(GET(enemy6_record, e, hull_frame) + GET(enemy6_record, e, hull_frames) + shade)
                + GET(enemy6_record, e, hull_sprites) + rd32(G_ARENA_BASE),
                (uint16_t)(x + GET(enemy6_record, e, hull_x)), (uint16_t)(y + GET(enemy6_record, e, hull_y)),
                GET(enemy6_record, e, hull_w), GET(enemy6_record, e, hull_h));
    wr32(G_TEX_DATA, rd32(GET(enemy6_record, e, recoil) + GET(enemy6_record, e, turret_frames) + shade)
                + GET(enemy6_record, e, turret_sprites) + rd32(G_ARENA_BASE));
    wr32(G_TEX_W, GET(enemy6_record, e, turret_w));
    wr32(G_TEX_HALF_U, GET(enemy6_record, e, turret_w));
    wr32(G_TEX_H, GET(enemy6_record, e, turret_h));
    wr32(G_TEX_HALF_V, GET(enemy6_record, e, turret_h));
    wr32(G_TEX_PITCH, GET(enemy6_record, e, turret_pitch));
    wr32(G_TEX_ZOOM, 0);
    wr32(G_TEX_X, (uint32_t)(int32_t)s16(AT(enemy6_record, e, x)));
    wr32(G_TEX_Y, (uint32_t)(int32_t)s16(AT(enemy6_record, e, y)));
    texture_centred(rd16(E6_ANGLE));
    return e;
}

/* Enemy6_Step (0x425403). */
HAND_FN(425403)
{
    const entry_regs saved = entry_regs_save();
    const uint16_t n = rd16(ENEMIES6_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = ENEMIES6;
        do {
            do e += sizeof(enemy6_record); while (!GET(enemy6_record, e, health));
            e = e6_step(e);
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- class 7 (table 0x52a014, 0x74 bytes): a cruiser on a path ----------------- */
#define E7_STAGE  0x495bc0u   /* word: the damage stage */
#define E7_BLINK  0x495bbcu   /* dword: 4 on the damage blink's frames */
#define E7_STEP   0x495bc2u   /* word: the shots' countdown step */
#define E7_DIST   0x495bc4u   /* dword: the distance to the target */
#define E7_FLASH  0x495bc8u   /* words: the hit flash's frame offsets */
#define G_SHOT_DX 0x46ffc8u   /* dwords: the aim's two components (Core_PlayerDistance) */
#define G_SHOT_DY 0x46ffccu

/* Whether a gun fires at this damage stage (its mode word). */
static bool e7_gun_on(uint16_t mode, uint32_t stage_at)
{
    if (!mode) return false;
    return rd16(stage_at) >= 2 ? mode != 2 : mode != 1;
}

/* DEC word; JG: true while it was above 1. */
static bool count_on(uint32_t at)
{
    const int16_t v = s16(at);
    wr16(at, (uint16_t)(v - 1));
    return v > 1;
}

/* ---- the guns of classes 7 and 8 (two_guns) -------------------------------------
 * Where the record has them, and the shared values: the damage stage, the
 * shots' countdown step, the distance. */
typedef struct {
    uint8_t guns, kind;
    uint32_t stage_at, step_at, dist_at;
} gun_fields;

static void fire_guns(uint32_t e, const gun_fields *f)
{
    const uint32_t g = e + f->guns, k = e + f->kind;
    if (e7_gun_on(GET(two_guns_kind, k, mode), f->stage_at)) {
        const int16_t left = s16(AT(two_guns, g, fire_wait));
        SET(two_guns, g, fire_wait, (uint16_t)(left - rd16(f->step_at)));
        if (left <= (int16_t)rd16(f->step_at)) {
            SET(two_guns, g, fire_wait, GET(two_guns, g, fire_delay));
            wr16(0x46ff40u, GET(two_guns, g, shot_step));
            wr16(G_SHOT_SPREAD, GET(two_guns, g, shot_pairs));
            wr16(G_SHOT_ANGLE, 0);
            wr32(G_SHOT_EFFECT, 0);
            spawn_bullets(rd32(f->dist_at), GET(two_guns_kind, k, bullet));
            DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
            DIFF_POISON(R_EBP, 4);
        }
    }
    if (!e7_gun_on(GET(two_guns_kind, k, salvo_mode), f->stage_at)) return;
    if (!count_on(AT(two_guns, g, salvo_wait))) {
        SET(two_guns, g, speed, rd32(G_SHOT_SPEED));
        SET(two_guns, g, dx, rd32(G_SHOT_DX));
        SET(two_guns, g, dy, rd32(G_SHOT_DY));
        SET(two_guns, g, dist, rd32(f->dist_at));
        SET(two_guns, g, angle, GET(two_guns, g, salvo_angle));
        SET(two_guns, g, left, GET(two_guns, g, salvo_shots));
        SET(two_guns, g, salvo_wait, GET(two_guns, g, salvo_delay));
    }
    if (!GET(two_guns, g, left) || count_on(AT(two_guns, g, gap_wait))) return;
    wr32(G_SHOT_SPEED, GET(two_guns, g, speed));
    wr32(G_SHOT_DX, GET(two_guns, g, dx));
    wr32(G_SHOT_DY, GET(two_guns, g, dy));
    wr16(0x46ff40u, 0);
    wr16(G_SHOT_SPREAD, 0);
    wr16(G_SHOT_ANGLE, GET(two_guns, g, angle));
    wr32(G_SHOT_EFFECT, 0);
    spawn_bullets(GET(two_guns, g, dist), GET(two_guns_kind, k, salvo_bullet));
    DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
    DIFF_POISON(R_EBP, 4);
    SET(two_guns, g, gap_wait, GET(two_guns, g, gap_delay));
    SET(two_guns, g, left, (uint16_t)(GET(two_guns, g, left) - 1));
    SET(two_guns, g, angle, (uint16_t)(GET(two_guns, g, angle) - GET(two_guns, g, salvo_step)));
}

static const gun_fields k_e7_guns = {
    offsetof(enemy7_record, guns), offsetof(enemy7_record, guns_kind), E7_STAGE, E7_STEP, E7_DIST};

static void e7_step(uint32_t e)
{
    wr16(E7_STAGE, damage_blink(e, E7_BLINK));
    uint32_t at = GET(enemy7_record, e, path);
    if (rd16(at) == 0xffff) {
        SET(enemy7_record, e, health, 0);
        wr16(ENEMIES7_COUNT, (uint16_t)(rd16(ENEMIES7_COUNT) - 1));
        return;
    }
    for (uint32_t i = 0; i < 6; i++) wr8(AT(enemy7_record, e, frame) + i, rd8(at + i));
    SET(enemy7_record, e, path, at + 6);

    uint32_t dist;
    const bool aimed = player_distance((uint16_t)(GET(enemy7_record, e, y) * 2 + GET(enemy7_record, e, guns_kind.gun_y)),
                                       (uint16_t)(GET(enemy7_record, e, x) * 2 + GET(enemy7_record, e, offset_x) + GET(enemy7_record, e, guns_kind.gun_x)), &dist);
    if (aimed && dist >= 0x1c0000u) {
        wr32(E7_DIST, dist);
        const uint16_t d = (uint16_t)(dist >> 20);
        uint16_t speed = d;
        if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
        if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
        wr32(G_SHOT_SPEED, speed);
        wr16(E7_STEP, d < 2 ? 2 : d > 10 ? 10 : d);
        fire_guns(e, &k_e7_guns);
    }

    const uint16_t sx = (uint16_t)((int16_t)(GET(enemy7_record, e, x) * 2 - rd16(G_SCROLL_X) + GET(enemy7_record, e, offset_x)) >> 1);
    if (GET(enemy7_record, e, exhaust_frames)) {                                         /* the exhaust */
        uint32_t frames = GET(enemy7_record, e, exhaust_frames);
        if ((rd16(G_GAME_TIME) / 3) & 1) frames += 4;
        sprite_draw(rd32(frames) + GET(enemy7_record, e, exhaust_sprites) + rd32(G_ARENA_BASE),
                    (uint16_t)((int16_t)((uint16_t)((GET(enemy7_record, e, x) + GET(enemy7_record, e, exhaust_x)) * 2) - rd16(G_SCROLL_X) +
                                         GET(enemy7_record, e, offset_x)) >> 1),
                    (uint16_t)(GET(enemy7_record, e, y) + GET(enemy7_record, e, exhaust_y)), GET(enemy7_record, e, exhaust_w),
                    GET(enemy7_record, e, exhaust_h));
    }
    uint32_t shade = 0;
    const uint16_t flash = GET(enemy7_record, e, flash);
    if (flash) {
        SET(enemy7_record, e, flash, (uint16_t)(flash - 2));
        shade = rd16(flash + E7_FLASH);
    }
    if (!shade) shade = rd32(E7_BLINK);
    uint32_t fill = 0;                     /* without an exhaust: a flash shows as a silhouette */
    if (!GET(enemy7_record, e, exhaust_sprites) && shade) {
        if (shade != 4) fill = 0xababababu;
        shade = 0;
    }
    wr32(G_SILHOUETTE, fill);
    const uint32_t data = rd32(GET(enemy7_record, e, frame) + GET(enemy7_record, e, frames) + shade)
                + GET(enemy7_record, e, sprites) + rd32(G_ARENA_BASE);
    if (rd32(G_SILHOUETTE)) sprite_silhouette(data, sx, GET(enemy7_record, e, y), GET(enemy7_record, e, w), GET(enemy7_record, e, h));
    else sprite_draw(data, sx, GET(enemy7_record, e, y), GET(enemy7_record, e, w), GET(enemy7_record, e, h));
}

/* Enemy7_Step (0x425ec0). */
HAND_FN(425ec0)
{
    const entry_regs saved = entry_regs_save();
    const uint16_t n = rd16(ENEMIES7_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = ENEMIES7;
        do {
            do e += sizeof(enemy7_record); while (!GET(enemy7_record, e, health));
            e7_step(e);
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- class 8 (table 0x5298f8, 0xb6 bytes): a bomber that launches craft ----------
 * It drifts by +-0x400 more a frame, within +-0x10000. At frame launch_at with
 * the target below and within 50 across, the launch starts. The craft is a
 * 0x20-byte object whose position points at the bomber's. */
#define E8_STAGE  0x495590u
#define E8_BLINK  0x49558cu
#define E8_STEP   0x495592u
#define E8_DIST   0x495594u
#define E8_FLASH  0x495598u

static const gun_fields k_e8_guns = {
    offsetof(enemy8_record, guns), offsetof(enemy8_record, guns_kind), E8_STAGE, E8_STEP, E8_DIST};

/* The animation, the effect and the launch (when the game frame is a
 * multiple of the period). The calls may leave EBP elsewhere: returns it. */
static uint32_t e8_animate(uint32_t e)
{
    uint32_t step = GET(enemy8_record, e, frame_step), wrap = GET(enemy8_record, e, launch_from);
    uint16_t period = GET(enemy8_record, e, frame_every);
    if (GET(enemy8_record, e, frame) >= wrap) {
        step = 4;
        wrap = GET(enemy8_record, e, launch_end);
        period = GET(enemy8_record, e, launch_every);
    }
    if (!period) rt_divide_error();
    if (rd16(G_GAME_TIME) % period) return e;
    const int64_t sum = (int64_t)(int32_t)GET(enemy8_record, e, frame) + (int32_t)step;   /* ADD; JGE */
    uint32_t frame = (uint32_t)sum;
    if (sum < 0) frame += wrap;
    if (frame >= wrap) frame = 0;
    SET(enemy8_record, e, frame, frame);
    if (frame == GET(enemy8_record, e, bomb_frame)) {
        wr16(G_SHOT_ANGLE, 0x801);
        wr16(G_SHOT_SPREAD, GET(enemy8_record, e, bomb_spread));
        start_object28(sar(GET(enemy8_record, e, x) + GET(enemy8_record, e, bomb_x), 3),
                       sar(GET(enemy8_record, e, y) + GET(enemy8_record, e, bomb_y), 3),
                       0, GET(enemy8_record, e, bomb_kind), GET(enemy8_record, e, bomb_angle));
        sound(0x44779f, 0x3e8);
        DIFF_POISON(R_ECX, 4);                     /* left set in the original */
        DIFF_POISON(R_EBP, 4);
    }
    if (GET(enemy8_record, e, craft_frame) != GET(enemy8_record, e, frame)) return e;
    const uint32_t slot = free_slot100(), rec = e;
    DIFF_POISON(R_EAX, 4);                         /* EAX = the record in the original */
    if (slot) {
        SET(flash_record, slot, frame, GET(enemy8_record, rec, craft));
        SET(flash_record, slot, age, 0);
        SET(flash_record, slot, x, 1);
        SET(flash_record, slot, y, 2);
        SET(flash_record, slot, at_x, AT(enemy8_record, rec, x) + 2);
        SET(flash_record, slot, at_y, AT(enemy8_record, rec, y) + 2);
        for (uint32_t i = 0; i < 4; i++) wr16(AT(flash_record, slot, dx) + 2 * i, rd16(AT(enemy8_record, rec, craft_x) + 2 * i));
        SET(flash_record, slot, every, 1);
        SET(flash_record, slot, mask, 0);
        SET(flash_record, slot, layer, 1);
        SET(flash_record, slot, blend, 8);
        wr16(FLASHES_COUNT, (uint16_t)(rd16(FLASHES_COUNT) + 1));
    }
    if (GET(enemy8_record, e, cue)) {
        cue_add(GET(enemy8_record, e, cue), 0);
        DIFF_POISON(R_EBX, 4);                     /* the original leaves EBX and ECX set */
        DIFF_POISON(R_ECX, 4);
    }
    return e;
}

static void e8_step(uint32_t e)
{
    if (GET(enemy8_record, e, wait)) {
        SET(enemy8_record, e, wait, GET(enemy8_record, e, wait) - 1);
        return;
    }
    wr16(E8_STAGE, damage_blink(e, E8_BLINK));
    const uint32_t at = GET(enemy8_record, e, path);
    if (rd32(at) == 0x80000000u) {
        SET(enemy8_record, e, health, 0);
        wr16(ENEMIES8_COUNT, (uint16_t)(rd16(ENEMIES8_COUNT) - 1));
        return;
    }
    SET(enemy8_record, e, x, rd32(at));
    SET(enemy8_record, e, y, rd32(at + 4));
    SET(enemy8_record, e, path, at + 8);
    SET(enemy8_record, e, x, GET(enemy8_record, e, x) + GET(enemy8_record, e, drift));
    e = e8_animate(e);

    const uint16_t bx = (uint16_t)(rd16(AT(enemy8_record, e, x) + 2) + GET(enemy8_record, e, w) - rd16(G_SCROLL_X));
    const uint16_t ax = (uint16_t)(rd16(AT(enemy8_record, e, y) + 2) + GET(enemy8_record, e, h));
    pick_target(ax, bx);
    const uint16_t cx = (uint16_t)(rd16(G_TARGET_X) + 0x20), dy = (uint16_t)(rd16(G_TARGET_Y) + 0x24);
    if (GET(enemy8_record, e, steers)) {                                /* the drift towards the target */
        int32_t v = (int32_t)GET(enemy8_record, e, drift_speed) + ((int16_t)(cx - bx) >= 0 ? 0x400 : -0x400);
        if (v > 0x10000) v = 0x10000;
        if (v < -0x10000) v = -0x10000;
        SET(enemy8_record, e, drift_speed, (uint32_t)v);
        SET(enemy8_record, e, drift, GET(enemy8_record, e, drift) + (uint32_t)v);
    }
    if (GET(enemy8_record, e, frame) == GET(enemy8_record, e, launch_at) && (int16_t)ax < (int16_t)dy) {
        uint16_t across = (uint16_t)(cx - bx);
        if ((int16_t)across < 0) across = (uint16_t)-(int16_t)across;
        if (across <= 0x32) SET(enemy8_record, e, frame, GET(enemy8_record, e, launch_from));
    }

    uint32_t dist;
    const bool aimed = player_distance((uint16_t)(rd16(AT(enemy8_record, e, y) + 2) + GET(enemy8_record, e, guns_kind.gun_y)),
                                       (uint16_t)(rd16(AT(enemy8_record, e, x) + 2) + GET(enemy8_record, e, guns_kind.gun_x)), &dist);
    if (aimed && dist >= 0x1c0000u) {
        wr32(E8_DIST, dist);
        const uint16_t d = (uint16_t)(dist >> 20);
        uint16_t speed = d;
        if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
        if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
        wr32(G_SHOT_SPEED, speed);
        wr16(E8_STEP, d < 2 ? 2 : d > 10 ? 10 : d);
        fire_guns(e, &k_e8_guns);
    }

    uint32_t flash = GET(enemy8_record, e, flash), shade = 0;
    if (flash) {
        SET(enemy8_record, e, flash, flash - 2);
        shade = rd16(flash + E8_FLASH);
    }
    const uint32_t data = rd32(GET(enemy8_record, e, frame) + GET(enemy8_record, e, frames)) + GET(enemy8_record, e, sprites) + rd32(G_ARENA_BASE);
    const uint16_t x = (uint16_t)((int16_t)(rd16(AT(enemy8_record, e, x) + 2) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t y = (uint16_t)(s16(AT(enemy8_record, e, y) + 2) >> 1), w = GET(enemy8_record, e, w), h = GET(enemy8_record, e, h);
    if (!shade) {
        sprite_draw(data, x, y, w, h);
        return;
    }
    wr32(G_SILHOUETTE, 0xababababu);
    sprite_silhouette(data, x, y, w, h);
}

/* Enemy8_Step (0x4259eb). */
HAND_FN(4259eb)
{
    const entry_regs saved = entry_regs_save();
    const uint16_t n = rd16(ENEMIES8_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = ENEMIES8;
        do {
            do e += sizeof(enemy8_record); while (!GET(enemy8_record, e, health));
            e8_step(e);
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- class 9 (table 0x52a2cc, 0x4e bytes): a diving fighter --------------------
 * The distance to the target the other way (/ 100, at most 2) and the side
 * pick the dive from its six paths (3 left, 3 right). Once off, it is freed
 * outside the playfield. */
#define E9_PATHS  0x495db8u

/* 0x426486: the dive along the path picked by the distance (/ 100, at most
 * 2) from the set at `set`. */
static void e9_dive(uint32_t e, uint16_t distance, uint32_t set)
{
    uint16_t pick = distance / 100;
    if (pick >= 2) pick = 2;
    SET(enemy9_record, e, path, rd32((uint32_t)(uint16_t)(pick << 2) + set + E9_PATHS) + rd32(G_ARENA_BASE));
    SET(enemy9_record, e, state, 1);
}

static void e9_step(uint32_t e)
{
    const uint32_t speed = GET(enemy9_record, e, path_speed);
    if (GET(enemy9_record, e, state)) {
        const uint32_t at = GET(enemy9_record, e, path);
        if (rd16(at) == 0xffff) {
            SET(enemy9_record, e, state, 2);
        } else {
            for (uint32_t i = 0; i < 10; i++) wr8(AT(enemy9_record, e, frame) + i, rd8(at + i));
            SET(enemy9_record, e, path, GET(enemy9_record, e, path) + speed * 10);
        }
    }
    SET(enemy9_record, e, x, GET(enemy9_record, e, x) + imul(GET(enemy9_record, e, dx), speed));
    SET(enemy9_record, e, y, GET(enemy9_record, e, y) + imul(GET(enemy9_record, e, dy), speed));
    if (!GET(enemy9_record, e, state)) {                               /* waiting: dive when the target comes near */
        const uint16_t cx = (uint16_t)((uint16_t)sar(GET(enemy9_record, e, x), 15) + GET(enemy9_record, e, kind.w) - rd16(G_SCROLL_X));
        const uint16_t dx = (uint16_t)((uint16_t)sar(GET(enemy9_record, e, y), 15) + GET(enemy9_record, e, kind.h));
        pick_target(dx, cx);
        uint16_t ax = (uint16_t)(rd16(G_TARGET_X) + 0x20), bx = (uint16_t)(rd16(G_TARGET_Y) + 0x24);
        uint32_t set = GET(enemy9_record, e, dives);
        const uint16_t near_y = GET(enemy9_record, e, near_y);
        if (near_y) {
            bx = (uint16_t)(bx - dx);
            if ((int16_t)bx < 0) bx = (uint16_t)-(int16_t)bx;
            if (bx <= near_y) {
                ax = (uint16_t)(ax - cx);
                if ((int16_t)ax < 0) {
                    set += 0xc;
                    ax = (uint16_t)-(int16_t)ax;
                }
                e9_dive(e, ax, set);
            }
        } else {
            ax = (uint16_t)(ax - cx);
            if ((int16_t)ax < 0) ax = (uint16_t)-(int16_t)ax;
            if (ax <= GET(enemy9_record, e, near_x)) {
                bx = (uint16_t)(bx - dx);
                if ((int16_t)bx < 0) {
                    set += 0xc;
                    bx = (uint16_t)-(int16_t)bx;
                }
                e9_dive(e, bx, set);
            }
        }
    }
    if (GET(enemy9_record, e, state) == 2) {
        const int32_t x = (int32_t)GET(enemy9_record, e, x), y = (int32_t)GET(enemy9_record, e, y);
        if (x < (int32_t)0xffb00000 || x > 0x1400000 || y < (int32_t)0xffb00000 || y > 0xc80000) {
            SET(enemy9_record, e, health, 0);
            wr16(ENEMIES9_COUNT, (uint16_t)(rd16(ENEMIES9_COUNT) - 1));
            return;
        }
    }
    uint32_t dist;
    const bool aimed = player_distance((uint16_t)((uint16_t)sar(GET(enemy9_record, e, y), 15) + GET(enemy9_record, e, kind.gun_y)),
                                       (uint16_t)((uint16_t)sar(GET(enemy9_record, e, x), 15) + GET(enemy9_record, e, kind.gun_x)), &dist);
    if (aimed && dist >= 0x360000u) {
        const uint16_t d = (uint16_t)(dist >> 20);
        uint16_t shot = d;
        if (shot < rd16(G_SHOT_MIN)) shot = rd16(G_SHOT_MIN);
        if (shot > rd16(G_SHOT_MAX)) shot = rd16(G_SHOT_MAX);
        wr32(G_SHOT_SPEED, shot);
        const uint16_t step = d < 2 ? 2 : d > 10 ? 10 : d;
        const int16_t left = s16(AT(enemy9_record, e, fire_wait));
        SET(enemy9_record, e, fire_wait, (uint16_t)(left - step));
        if (left <= (int16_t)step) {
            SET(enemy9_record, e, fire_wait, GET(enemy9_record, e, fire_delay));
            wr16(0x46ff40u, 0);
            wr16(G_SHOT_SPREAD, 0);
            wr16(G_SHOT_ANGLE, 0);
            wr32(G_SHOT_EFFECT, 0);
            spawn_bullets(dist, GET(enemy9_record, e, kind.bullet));
            DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
            DIFF_POISON(R_EBP, 4);
        }
    }
    const uint32_t data = rd32(GET(enemy9_record, e, frame) + GET(enemy9_record, e, kind.frames))
                + GET(enemy9_record, e, kind.sprites) + rd32(G_ARENA_BASE);
    const uint16_t x = (uint16_t)((int16_t)((uint16_t)sar(GET(enemy9_record, e, x) + 0x8000, 15) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t y = (uint16_t)sar(GET(enemy9_record, e, y) + 0x8000, 16), w = GET(enemy9_record, e, kind.w),
        h = GET(enemy9_record, e, kind.h);
    const uint32_t flash = GET(enemy9_record, e, flash);
    if (flash) {
        SET(enemy9_record, e, flash, flash - 2);
        if (rd16(flash + G_FLASH_TABLE)) {
            wr32(G_SILHOUETTE, 0xababababu);
            sprite_silhouette(data, x, y, w, h);
            return;
        }
    }
    sprite_draw(data, x, y, w, h);
}

/* Enemy9_Step (0x42622b). */
HAND_FN(42622b)
{
    const entry_regs saved = entry_regs_save();
    const uint16_t n = rd16(ENEMIES9_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = ENEMIES9;
        do {
            do e += sizeof(enemy9_record); while (!GET(enemy9_record, e, health));
            e9_step(e);
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}


/* ---- class 10 (table 0x52a760, 0x52 bytes): a ship on a fixed course ------------ */
#define E10_GUN_X  0x496092u   /* words: the gun's place this frame */
#define E10_GUN_Y  0x496094u

/* 0x4265f3: 2 * pairs + 1 hazards around the aim (0x41bc3e each), and
 * their sound. */
static void e10_fan(uint32_t e, uint32_t dist)
{
    wr32(0x46ffc8u, 0u - rd32(0x46ffc8u));
    const uint16_t step = GET(enemy10_record, e, shot_step), pairs = GET(enemy10_record, e, fan_pairs);
    wr16(G_SHOT_ANGLE, 0);
    uint16_t angle = lookup_signed(dist);
    if ((int16_t)angle < 0) angle = (uint16_t)(angle + 0x2d0);   /* Core_WrapAngle16 */
    if ((int16_t)angle >= 0x2d0) angle = (uint16_t)(angle - 0x2d0);
    wr16(0x46ff54u, step);
    angle = (uint16_t)(angle - step * pairs);
    uint16_t n = (uint16_t)(2 * pairs + 1);
    do {
        uint16_t a = angle;
        if ((int16_t)a < 0) a = (uint16_t)(a + 0x2d0);
        if ((int16_t)a >= 0x2d0) a = (uint16_t)(a - 0x2d0);
        wr16(0x46ff46u, GET(enemy10_record, e, shot_turn_max));
        wr16(0x46ff44u, GET(enemy10_record, e, shot_turn_less));
        wr16(0x46ff42u, GET(enemy10_record, e, speed_min));
        wr16(0x46ff40u, GET(enemy10_record, e, shot_accel));
        wr16(0x46ff3eu, GET(enemy10_record, e, speed_max));
        wr16(0x46ff3cu, GET(enemy10_record, e, shot_less_every));
        wr16(0x46ff48u, 0x2710);
        wr32(G_SHOT_EFFECT, 0);
        hazard_spawn((uint16_t)(rd16(E10_GUN_X) - rd16(G_SCROLL_X)), rd16(E10_GUN_Y), (uint16_t)(a << 2), GET(enemy10_record, e, bullet));
        angle = (uint16_t)(angle + step);
    } while (--n);
    cue_add(0x4bc1d1u, 0);
}

static void e10_fire(uint32_t e)
{
    wr16(E10_GUN_X, (uint16_t)(GET(enemy10_record, e, x) + GET(enemy10_record, e, course_x) + GET(enemy10_record, e, gun_x)));
    wr16(E10_GUN_Y, (uint16_t)(GET(enemy10_record, e, y) + GET(enemy10_record, e, course_y) + GET(enemy10_record, e, gun_y)));
    uint32_t dist;
    if (!player_distance(rd16(E10_GUN_Y), rd16(E10_GUN_X), &dist) || dist < 0x1c0000u) return;
    const uint16_t d = (uint16_t)(dist >> 20);
    uint16_t speed = d;
    if (speed < GET(enemy10_record, e, speed_min)) speed = GET(enemy10_record, e, speed_min);
    if (speed > GET(enemy10_record, e, speed_max)) speed = GET(enemy10_record, e, speed_max);
    wr32(G_SHOT_SPEED, speed);
    const uint16_t step = d < 2 ? 2 : d > 5 ? 5 : d;
    const int16_t left = s16(AT(enemy10_record, e, fire_wait));
    SET(enemy10_record, e, fire_wait, (uint16_t)(left - step));
    if (left > (int16_t)step) return;               /* SUB; JG */
    SET(enemy10_record, e, fire_wait, GET(enemy10_record, e, fire_delay));
    const uint16_t gun = GET(enemy10_record, e, gun);
    if (gun == 0) {
        wr16(0x46ff40u, GET(enemy10_record, e, shot_step));
        wr16(G_SHOT_SPREAD, GET(enemy10_record, e, shot_turn_max));
        wr16(G_SHOT_ANGLE, 0);
        wr32(G_SHOT_EFFECT, 0);
        spawn_bullets(dist, GET(enemy10_record, e, bullet));
        DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
        DIFF_POISON(R_EBP, 4);
    } else if (gun == 1) {
        e10_fan(e, dist);
    }
}

static void e10_step(uint32_t e)
{
    if (GET(enemy10_record, e, wait)) {
        SET(enemy10_record, e, wait, GET(enemy10_record, e, wait) - 1);
        return;
    }
    const uint32_t at = GET(enemy10_record, e, path);
    if (rd16(at) == 0xffff) {
        SET(enemy10_record, e, health, 0);
        wr16(ENEMIES10_COUNT, (uint16_t)(rd16(ENEMIES10_COUNT) - 1));
        return;
    }
    wr32(AT(enemy10_record, e, no_fire), rd32(at));
    wr32(AT(enemy10_record, e, course_y), rd32(at + 4));
    SET(enemy10_record, e, path, at + 8);
    if (!GET(enemy10_record, e, no_fire)) e10_fire(e);

    uint32_t flash = GET(enemy10_record, e, flash);
    if (flash) {
        SET(enemy10_record, e, flash, flash - 2);
        flash = rd16(flash + E8_FLASH);
    }
    const uint32_t data = rd32(GET(enemy10_record, e, frame) + GET(enemy10_record, e, frames))
                + GET(enemy10_record, e, sprites) + rd32(G_ARENA_BASE);
    const uint16_t x = (uint16_t)((int16_t)(GET(enemy10_record, e, x) + GET(enemy10_record, e, course_x) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t y = (uint16_t)((int16_t)(GET(enemy10_record, e, y) + GET(enemy10_record, e, course_y)) >> 1),
        w = GET(enemy10_record, e, w), h = GET(enemy10_record, e, h);
    if (flash) {
        wr32(G_SILHOUETTE, 0xababababu);
        sprite_silhouette(data, x, y, w, h);
        return;
    }
    sprite_draw(data, x, y, w, h);
}

/* Class10_Step (0x4264e0). */
HAND_FN(4264e0)
{
    const entry_regs saved = entry_regs_save();
    const uint16_t n = rd16(ENEMIES10_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = ENEMIES10;
        do {
            do e += sizeof(enemy10_record); while (!GET(enemy10_record, e, health));
            e10_step(e);
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}
