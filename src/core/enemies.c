/*
 * The enemy classes (stage C, docs/plan.md), in plain C, one class at a time.
 * Each class has a table of records (k_enemy_class in game.h); every frame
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
 * Positions: y (+4) in half pixels, x (+6) in 1/32 half pixels of the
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

/* ---- class 1 (table 0x527568, 0x38 bytes) --------------------------------------
 *   +0  word  in use            +2  byte  state (offset in the handler table)
 *   +4  word  y                 +6  word  x
 *   +8  word  y speed           +a  word  x speed
 *   +c  word  hit flash (frames x 2)
 *   +e  word  fire delay        +10 word  frames to the next shot
 *   +14 word  acceleration      +16 dword frame table (words, by x speed)
 *   +1a dword sprites (arena offset)
 *   +1e word  width             +20 word  height
 *   +2a dword score             +2e dword death handler
 *   +32 word  gun x             +34 word  gun y        +36 word  bullet type */
#define E1_COUNT    0x4711e8u
#define E1_HANDLERS 0x4711ecu
#define E1_BEFORE   0x527530u   /* the record before the first */
#define E1_STRIDE   0x38u

/* 0x424636: the target, then the move; a record that leaves the playfield
 * (x beyond 0x6400 or left of minus its width, y beyond 400) is freed. */
static void e1_move(uint32_t e)
{
    pick_target((uint16_t)(rd16(e + 4) + rd16(e + 0x20)),
                (uint16_t)((s16(e + 6) >> 5) + rd16(e + 0x1e) - rd16(G_SCROLL_X)));
    const int16_t x = (int16_t)(rd16(e + 6) + rd16(e + 0xa)), y = (int16_t)(rd16(e + 4) + rd16(e + 8));
    const int16_t left = (int16_t)-(int16_t)(rd16(e + 0x1e) << 6);
    if (x < 0x6400 && x > left && y < 0x190) {
        wr16(e + 6, (uint16_t)x);
        wr16(e + 4, (uint16_t)y);
        return;
    }
    wr16(e, 0);
    wr16(E1_COUNT, (uint16_t)(rd16(E1_COUNT) - 1));
}

/* 0x42469a: the gun. Core_PlayerDistance from the gun; if the target is in
 * range and far enough, the distance picks the bullet's speed (within the
 * difficulty's limits) and how fast the delay counts down; when it runs out,
 * a bullet. */
static void e1_fire(uint32_t e)
{
    uint32_t dist;
    const bool aimed = player_distance((uint16_t)(rd16(e + 4) + rd16(e + 0x34)), (uint16_t)((s16(e + 6) >> 5) + rd16(e + 0x32)), &dist);
    if (!aimed || dist < 0x320000u) return;
    const uint16_t d = (uint16_t)(dist >> 20);
    uint16_t speed = d;
    if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
    if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
    wr32(G_SHOT_SPEED, speed);
    uint16_t step = d < 2 ? 2 : d > 4 ? 4 : d;
    const int16_t left = s16(e + 0x10);
    wr16(e + 0x10, (uint16_t)(left - step));
    if (left > (int16_t)step) return;               /* SUB; JG */
    wr16(e + 0x10, rd16(e + 0xe));
    wr16(G_SHOT_SPREAD, 0);
    wr16(G_SHOT_ANGLE, 0);
    wr32(G_SHOT_EFFECT, 0);
    spawn_bullets(dist, rd16(e + 0x36));
    DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
    DIFF_POISON(R_EBP, 4);
}

/* Where the target is across the screen from the record: negative if left. */
static int16_t e1_target_side(uint32_t e)
{
    return (int16_t)(rd16(G_TARGET_X) + rd16(G_SCROLL_X) + 0x20 - rd16(e + 0x1e) - (s16(e + 6) >> 5));
}

/* 0x424567: fires, and steers across towards the target (x speed within
 * +-0x40). */
static void e1_steer(uint32_t e)
{
    e1_fire(e);
    const uint16_t acc = rd16(e + 0x14);
    if (e1_target_side(e) < 0) {
        wr16(e + 0xa, (uint16_t)(rd16(e + 0xa) - acc));
        if (s16(e + 0xa) < -0x40) wr16(e + 0xa, 0xffc0);
    } else {
        wr16(e + 0xa, (uint16_t)(rd16(e + 0xa) + acc));
        if (s16(e + 0xa) > 0x40) wr16(e + 0xa, 0x40);
    }
}

/* 0x4245b7: comes down until the target is within 2/3 of its height below,
 * then turns towards it and speeds up across (within +-0x60), firing. */
static void e1_swoop(uint32_t e)
{
    if (rd16(e + 0xa)) {
        e1_fire(e);
        wr16(e + 0xa, (uint16_t)(rd16(e + 0xa) + rd16(e + 0x14)));
        if (s16(e + 0xa) <= -0x60) wr16(e + 0xa, 0xffa0);
        else if (s16(e + 0xa) > 0x60) wr16(e + 0xa, 0x60);
        return;
    }
    const uint16_t ty = rd16(G_TARGET_Y);
    const int16_t reach = (int16_t)((int16_t)(uint16_t)(ty << 2) / 6);   /* CWD; IDIV CX */
    if ((int16_t)(ty - rd16(e + 4)) > reach) return;
    if (e1_target_side(e) >= 0) wr16(e + 0x14, (uint16_t)-(int16_t)rd16(e + 0x14));
    wr16(e + 0xa, rd16(e + 0x14));
}

/* 0x424730: the frame by x speed ((speed + 0x40) / 26, 0..4); while a hit
 * flashes, every other frame of its pattern as a silhouette. */
static void e1_draw(uint32_t e)
{
    const int16_t q = (int16_t)(int16_t)(rd16(e + 0xa) + 0x40) / 26;   /* IDIV BL: AL */
    uint8_t frame = (uint8_t)q;
    if (frame & 0x80) frame = 0;
    if (frame > 4) frame = 4;
    const uint32_t data = rd16(rd32(e + 0x16) + frame * 2u) + rd32(e + 0x1a) + rd32(G_ARENA_BASE);
    const uint16_t y = (uint16_t)(s16(e + 4) >> 1);
    const uint16_t x = (uint16_t)((int16_t)((s16(e + 6) >> 5) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t w = rd16(e + 0x1e), h = rd16(e + 0x20), flash = rd16(e + 0xc);
    if (flash) {
        wr16(e + 0xc, (uint16_t)(flash - 2));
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
    const uint32_t handler = rd32(rd8(e + 2) + E1_HANDLERS);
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
    const uint16_t n = rd16(E1_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = E1_BEFORE;
        do {
            do e += E1_STRIDE; while (!rd16(e));
            e1_move(e);
            if (rd16(e)) {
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
 *   +0  word  in use            +2  word  screen x (its origin, projected)
 *   +4  word  screen y          +6  word  state: 0 holds, 1 arrives, 2 leaves
 *   +8  word  frames to leaving +a  dword x, +e z, +12 y (the model's origin, 3D)
 *   +16 dword, +1a, +1e: where it arrives (state 1 ends there)
 *   +22 dword, +26, +2a: its step while arriving; +2e, +32, +36: while leaving
 *   +3a       angles and their steps (Core_StepAngles)
 *   +46 word  frames to the next shot  +48 word fire delay (shortens to +4a,
 *             a frame every +4c game frames)
 *   +4e word, +50, +52, +54: two more projected points (its box; a record
 *             whose box leaves the screen while leaving is freed)
 *   +56 dword hit flash         +5a dword face lists, by flash state
 *   +5e dword vertices          +62 word  vertex count     +64 word face count
 *   +66 .. +7a: the two box points (3D)
 *   +8e word  gun x, +90 gun y  +92 word  bullet type
 *   +94 word  frames before it appears
 *   +96 word, +98: the shot's spread (0x46ff40, 0x46ff42) */
#define E2_COUNT    0x47125au
#define E2_BEFORE   0x527816u
#define E2_STRIDE   0x9au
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
    const uint32_t n = rd16(e + 0x62);
    wr16(G_LOOP_LEFT, (uint16_t)n);
    rotate_vertices(rd32(e + 0x5e), G_VERTS, e + 0x3a);
    uint32_t at = G_VERTS + n * 12;
    for (int i = 0; i < 3; i++, at += 4) wr32(at, 0);
    for (uint32_t f = 0x66; f <= 0x7a; f += 4, at += 4) wr32(at, rd32(e + f));
    add_vectors(G_VERTS, n + 3, rd32(e + 0xa), rd32(e + 0x12), rd32(e + 0xe));
    normalise_vectors(G_VERTS, n + 3, G_SCREEN_XY, G_DEPTHS);
    static const uint8_t field[6] = {0x2, 0x4, 0x4e, 0x50, 0x52, 0x54};
    for (int i = 0; i < 6; i++)
        wr16(e + field[i], (uint16_t)((s16(G_SCREEN_XY + n * 4 + 2 * i) >> 2) + (i & 1 ? 0x64 : 0xa0)));
    step_angles(e + 0x3a);
    uint32_t state = rd32(e + 0x56);
    if (state) {
        wr32(e + 0x56, state - 2);
        state = rd16(state + G_FLASH_TABLE);
    }
    const uint32_t faces = rd32(rd32(e + 0x5a) + state * 4);
    wr32(G_FACE_VERTS, G_VERTS);
    wr16(G_LOOP_LEFT, rd16(e + 0x64));
    wr16(G_VIEW_X, 0xa0);
    wr16(G_VIEW_Y, 0x64);
    draw_faces(faces);
}

/* 0x4249a8: waits to appear; arrives (state 1) by its step until it is
 * where it should be; leaves (state 2) by its step until its box is off the
 * screen, then is freed; else (state 0, and while arriving) its gun: as
 * class 1's, the fire delay shortening with time; and after +8 frames it
 * leaves. */
static void e2_update(uint32_t e)
{
    if (rd16(e + 0x94)) {
        wr16(e + 0x94, (uint16_t)(rd16(e + 0x94) - 1));
        return;
    }
    const uint16_t state = rd16(e + 6);
    if (state == 1) {
        for (int i = 0; i < 3; i++) wr32(e + 0xa + 4 * i, rd32(e + 0xa + 4 * i) - rd32(e + 0x22 + 4 * i));
        if (!(((((rd32(e + 0xa) ^ rd32(e + 0x16)) | rd32(e + 0xe)) ^ rd32(e + 0x1a)) | rd32(e + 0x12)) ^ rd32(e + 0x1e))) {
            wr16(e + 6, 0);
            return;
        }
    } else if (state) {
        if (s16(e + 0x4e) >= 0x140 || s16(e + 0x50) >= 0xc8 || s16(e + 0x52) < 0 || s16(e + 0x54) < 0) {
            wr16(e, 0);
            wr16(E2_COUNT, (uint16_t)(rd16(E2_COUNT) - 1));
            return;
        }
        for (int i = 0; i < 3; i++) wr32(e + 0xa + 4 * i, rd32(e + 0xa + 4 * i) - rd32(e + 0x2e + 4 * i));
        return;
    }
    if (rd16(e + 0x48) != rd16(e + 0x4a)) {
        const uint16_t d = rd16(e + 0x4c);
        if (!d) rt_divide_error();
        if (!(rd16(G_GAME_TIME) % d)) wr16(e + 0x48, (uint16_t)(rd16(e + 0x48) - 1));
    }
    uint32_t dist;
    const bool aimed = player_distance((uint16_t)(rd16(e + 4) * 2 - rd16(e + 0x90)), (uint16_t)(rd16(e + 2) * 2 + rd16(G_SCROLL_X) - rd16(e + 0x8e)), &dist);
    if (aimed && dist >= 0x300000u) {
        const uint16_t d = (uint16_t)(dist >> 20);
        uint16_t speed = d;
        if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
        if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
        wr32(G_SHOT_SPEED, speed);
        const uint16_t step = d < 2 ? 2 : d > 4 ? 4 : d;
        const int16_t left = s16(e + 0x46);
        wr16(e + 0x46, (uint16_t)(left - step));
        if (left <= (int16_t)step) {
            wr16(e + 0x46, rd16(e + 0x48));
            wr16(0x46ff40u, rd16(e + 0x96));
            wr16(G_SHOT_SPREAD, rd16(e + 0x98));
            wr16(G_SHOT_ANGLE, 0);
            wr32(G_SHOT_EFFECT, 0);
            spawn_bullets(dist, rd16(e + 0x92));
            DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
            DIFF_POISON(R_EBP, 4);
        }
    }
    if (rd16(e + 8)) {
        wr16(e + 8, (uint16_t)(rd16(e + 8) - 1));
        if (!rd16(e + 8)) wr16(e + 6, 2);
    }
}

/* The two drivers: the frame's enemy step draws the records holding still
 * (0x4247d5); a later step (0x424828) draws the others and updates them all.
 * A record not yet appeared is not drawn. The model uses the loop's counter
 * word, which the driver saves around it. */
static void e2_drive(bool second)
{
    const uint16_t n = rd16(E2_COUNT);
    if (!n) return;
    wr16(G_LOOP_LEFT, n);
    uint32_t e = E2_BEFORE;
    do {
        do e += E2_STRIDE; while (!rd16(e));
        if ((rd16(e + 6) != 0) == second && !rd16(e + 0x94)) {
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
 *   +0  word  in use            +2  word  screen x (half pixels)
 *   +4  word  screen y          +6  word  0 near, 1 far (the frame step draws
 *                                         the near ones, the later step the far)
 *   +8  word  frames on the path (negative: not yet started)
 *   +a  word, +c: frames at which near and far swap; from +c on, a far record
 *             whose box leaves the playfield is freed
 *   +e  dword x, +12 y, +16 z offsets added to the path's points
 *   +1a dword path position (arena offset; 0x12-byte points, 0x80000000 ends)
 *   +1e dword angle script (arena offset; three words per frame, 0x8000 ends)
 *   +22 dword hit flash         +26 word frames to the next shot, +28 delay
 *   +2a word, +2c, +2e, +30: its box on the screen
 *   +32 dword face lists, by flash state
 *   +36 dword vertices          +3a word vertex count     +3c word face count
 *   +3e .. +52: the two box points (3D)
 *   +5e dword score             +62 dword death handler
 *   +66 word  gun x, +68 gun y  +6a word bullet type
 *   +6c dword, +70, +74: spin angles (Core_StepAngles); when 0, the angle script
 *   +78 word, +7a: the shot's spread
 *   +7c dword frames counted for the sound cues
 *   +80       two cues of three dwords: frame, sound, its option (0 none) */
#define E3_COUNT     0x479608u
#define E3_BEFORE    0x527d88u
#define E3_STRIDE    0x98u
#define E3_DEPTHS    0x527d80u  /* dwords: the records' depths, sorted far first, */
#define E3_ORDER     0x527dd0u  /* with the records */
#define E3_POINT     0x47960cu  /* the current path point: x, y, z dwords, */
#define E3_ANGLES    0x479618u  /* and its angles (dwords: +0, +8, +4) */
#define G_SCALED     0x4b4624u  /* the vertices turned by the angle script */
#define G_MODEL      0x46ff5cu  /* dword: the vertices to place */

/* Frees a class-3 record (0x424eb0). */
static void e3_free(uint32_t e)
{
    wr16(e, 0);
    wr16(E3_COUNT, (uint16_t)(rd16(E3_COUNT) - 1));
}

/* 0x424c0d: every record's depth (its path point's z plus its z offset)
 * next to it, for Core_SortDescending; a record at the path's end is freed
 * (0x424c4c). */
static void e3_sort(uint16_t n)
{
    uint32_t e = E3_BEFORE, slot = E3_DEPTHS;
    do {
        do e += E3_STRIDE; while (!rd16(e));
        const uint32_t point = rd32(e + 0x1a) + rd32(G_ARENA_BASE);
        if (rd32(point) == 0x80000000u) {
            e3_free(e);
        } else {
            wr32(slot + 0x50, e);
            wr32(slot, rd32(point + 8) + rd32(e + 0x16));
            slot += 4;
        }
    } while (--n);
    const uint32_t last = rd16(E3_COUNT) - 1u;
    if ((int32_t)last <= 0) return;
    sort_descending(E3_DEPTHS, E3_ORDER, 0, last << 2);
}

/* 0x424c6c: the model turned by its spin angles (which step) or by the next
 * angles of its script (Math_RotateVerticesScaled); then at its next path
 * point (a record at the path's end is freed), rotated by that point's
 * angles, placed and projected as class 2's, around the playfield's centre. */
static void e3_model(uint32_t e)
{
    wr32(G_MODEL, rd32(e + 0x36));
    wr16(G_LOOP_LEFT, rd16(e + 0x3a));
    uint32_t angles = 0;
    if (rd32(e + 0x6c) | rd32(e + 0x70) | rd32(e + 0x74)) {
        angles = e + 0x6c;
        step_angles(angles);
    } else if (rd32(e + 0x1e)) {
        const uint32_t at = rd32(e + 0x1e) + rd32(G_ARENA_BASE);
        if (rd16(at) != 0x8000) {
            wr32(E3_ANGLES, rd16(at));
            wr32(E3_ANGLES + 8, rd16(at + 2));
            wr32(E3_ANGLES + 4, rd16(at + 4));
            wr32(e + 0x1e, rd32(e + 0x1e) + 6);
            angles = E3_ANGLES;
        }
    }
    if (angles) {
        const uint32_t model = rd32(G_MODEL);
        wr32(G_MODEL, G_SCALED);
        rotate_vertices_scaled(model, G_SCALED, angles);
    }
    const uint32_t point = rd32(e + 0x1a) + rd32(G_ARENA_BASE);
    if (rd32(point) == 0x80000000u) {
        e3_free(e);
        return;
    }
    wr32(E3_POINT, rd32(point) + rd32(e + 0xe));
    wr32(E3_POINT + 4, rd32(point + 4) + rd32(e + 0x12));
    wr32(E3_POINT + 8, rd32(point + 8) + rd32(e + 0x16));
    wr32(E3_ANGLES, rd16(point + 12));
    wr32(E3_ANGLES + 8, rd16(point + 14));
    wr32(E3_ANGLES + 4, rd16(point + 16));
    wr32(e + 0x1a, rd32(e + 0x1a) + 0x12);

    const uint32_t n = rd16(e + 0x3a);
    wr16(G_LOOP_LEFT, (uint16_t)n);
    rotate_vertices(rd32(G_MODEL), G_VERTS, E3_ANGLES);
    uint32_t at = G_VERTS + n * 12;
    for (int i = 0; i < 3; i++, at += 4) wr32(at, 0);
    for (uint32_t f = 0x3e; f <= 0x52; f += 4, at += 4) wr32(at, rd32(e + f));
    add_vectors(G_VERTS, n + 3, rd32(E3_POINT), rd32(E3_POINT + 8), rd32(E3_POINT + 4));
    normalise_vectors(G_VERTS, n + 3, G_SCREEN_XY, G_DEPTHS);
    static const uint8_t field[6] = {0x2, 0x4, 0x2a, 0x2c, 0x2e, 0x30};
    for (int i = 0; i < 6; i++)
        wr16(e + field[i], (uint16_t)((s16(G_SCREEN_XY + n * 4 + 2 * i) >> 1) + (i & 1 ? 0xc8 : 0x190)));
    uint32_t state = rd32(e + 0x22);
    if (state) {
        wr32(e + 0x22, state - 2);
        state = rd16(state + G_FLASH_TABLE);
    }
    const uint32_t faces = rd32(rd32(e + 0x32) + state * 4);
    wr32(G_FACE_VERTS, G_VERTS);
    wr16(G_LOOP_LEFT, rd16(e + 0x3c));
    wr16(G_VIEW_X, (uint16_t)((int16_t)(uint16_t)(0x190 - rd16(G_SCROLL_X)) >> 1));
    wr16(G_VIEW_Y, 0x64);
    draw_faces(faces);
}

/* 0x424f61: the sound cues due at this frame count (0: none). */
static void e3_sounds(uint32_t e)
{
    const uint32_t frame = rd32(e + 0x7c);
    if (!frame) return;
    wr32(0x5188ecu, 1);
    wr32(0x556af4u, (uint32_t)(int32_t)(int16_t)(rd16(e + 2) - rd16(G_SCROLL_X)));
    uint32_t cue = e + 0x80, left = 2;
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
    wr32(e + 0x7c, rd32(e + 0x7c) + 1);
}

/* 0x424e5a: counts its frames (nothing before 0); the sound cues; swaps
 * near and far at +a and +c; a far record from +c on is freed once its box
 * leaves the playfield; a near one fires (as class 2). */
static void e3_update(uint32_t e)
{
    wr16(e + 8, (uint16_t)(rd16(e + 8) + 1));
    if (s16(e + 8) < 0) return;
    e3_sounds(e);
    const uint16_t t = rd16(e + 8);
    if (t == rd16(e + 0xa)) wr16(e + 6, rd16(e + 6) ^ 1);
    if (t == rd16(e + 0xc)) wr16(e + 6, rd16(e + 6) ^ 1);
    if (rd16(e + 6)) {
        if (t < rd16(e + 0xc)) return;
        if (s16(e + 0x2a) >= 0x320 || s16(e + 0x2c) >= 0x190 || s16(e + 0x2e) < 0 || s16(e + 0x30) < 0) e3_free(e);
        return;
    }
    uint32_t dist;
    const bool aimed = player_distance((uint16_t)(rd16(e + 4) - rd16(e + 0x68)), (uint16_t)(rd16(e + 2) - rd16(e + 0x66)), &dist);
    if (!aimed || dist < 0x360000u) return;
    const uint16_t d = (uint16_t)(dist >> 20);
    uint16_t speed = d;
    if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
    if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
    wr32(G_SHOT_SPEED, speed);
    const uint16_t step = d < 2 ? 2 : d > 4 ? 4 : d;
    const int16_t left = s16(e + 0x26);
    wr16(e + 0x26, (uint16_t)(left - step));
    if (left > (int16_t)step) return;
    wr16(e + 0x26, rd16(e + 0x28));
    wr16(0x46ff40u, rd16(e + 0x78));
    wr16(G_SHOT_SPREAD, rd16(e + 0x7a));
    wr16(G_SHOT_ANGLE, 0);
    wr32(G_SHOT_EFFECT, 0);
    spawn_bullets(dist, rd16(e + 0x6a));
    DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
    DIFF_POISON(R_EBP, 4);
}

/* The two drivers walk the records in depth order (far first): the frame
 * step sorts them and draws the near ones (0x424b55), the later step draws
 * the far ones and updates them all (0x424bb7). A record not yet started is
 * neither drawn nor moved on. */
static void e3_drive(bool second)
{
    if (!rd16(E3_COUNT)) return;
    if (!second) {
        e3_sort(rd16(E3_COUNT));
        if (!rd16(E3_COUNT)) return;
    }
    wr16(G_LOOP_LEFT, rd16(E3_COUNT));
    uint32_t at = E3_ORDER;
    do {
        uint32_t e;
        do { e = rd32(at); at += 4; } while (!rd16(e));
        if ((rd16(e + 6) != 0) == second && s16(e + 8) >= 0) {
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
 *   +0  word  in use            +2  word  x               +4  word  y (pixels)
 *   +6  word  x speed           +8  word  hit flash
 *   +a  word  frames sinking at 2 a frame before the bob starts
 *   +c  word  frame (x 2), growing to +e every +40 game frames once the bob
 *             is past +10
 *   +12 word  position in the bob (bytes of y steps in the arena at
 *             0x23b631, 0x80 ends: then it sinks at 2 a frame until it is
 *             above the screen by its height, and is freed)
 *   +16 word  frames to the next shot, +18 delay (from bob position 0x46 on)
 *   +1a word  frames before it appears
 *   +1c dword frame table (dwords)  +20 dword sprites (arena offset)
 *   +24 word  width, +26 height     +30 dword score, +34 death handler
 *   +38 word  gun x, +3a gun y      +3c word  bullet type */
#define E4_COUNT  0x494010u
#define E4_BEFORE 0x5289beu
#define E4_STRIDE 0x42u
#define E4_BOB    0x23b631u         /* arena offset of the bob's y steps */

/* 0x424ff8 for one record; false when it was freed and was the last. */
static bool e4_step(uint32_t e)
{
    if (rd16(e + 0x1a)) {
        wr16(e + 0x1a, (uint16_t)(rd16(e + 0x1a) - 1));
        return true;
    }
    wr16(e + 2, (uint16_t)(rd16(e + 2) + rd16(e + 6)));
    const uint16_t past = rd16(e + 0x10);
    if (rd16(e + 0xa)) {
        wr16(e + 0xa, (uint16_t)(rd16(e + 0xa) - 1));
        wr16(e + 4, (uint16_t)(rd16(e + 4) + 2));
    } else {
        if (rd16(e + 0xc) != rd16(e + 0xe) && rd16(e + 0x12) >= past) {
            const uint16_t d = rd16(e + 0x40);
            if (!d) rt_divide_error();
            if (!(rd16(G_GAME_TIME) % d)) wr16(e + 0xc, (uint16_t)(rd16(e + 0xc) + 2));
        }
        const int8_t dy = (int8_t)rd8(rd16(e + 0x12) + E4_BOB + rd32(G_ARENA_BASE));
        if ((uint8_t)dy != 0x80) {
            wr16(e + 0x12, (uint16_t)(rd16(e + 0x12) + 1));
            wr16(e + 4, (uint16_t)(rd16(e + 4) + dy));
        } else {
            wr16(e + 4, (uint16_t)(rd16(e + 4) - 2));
            if (s16(e + 4) <= (int16_t)-(int16_t)rd16(e + 0x26)) {
                wr16(e, 0);
                wr16(E4_COUNT, (uint16_t)(rd16(E4_COUNT) - 1));
                return rd16(E4_COUNT) != 0;
            }
        }
    }
    /* The frame: one back on every fourth game frame while it is still
     * growing towards +e and the bob is short of +10, or once it is full. */
    uint32_t frame = rd16(e + 0xc);
    if ((uint16_t)frame == rd16(e + 0xe) || rd16(e + 0x12) < past)
        if (!(rd32(G_GAME_TIME) & 3)) frame -= 2;
    const uint32_t data = rd32(frame * 2 + rd32(e + 0x1c)) + rd32(e + 0x20) + rd32(G_ARENA_BASE);

    if (rd16(e + 0x12) >= 0x46) {
        uint32_t dist;
        const bool aimed = player_distance((uint16_t)(rd16(e + 4) * 2 + rd16(e + 0x3a)), (uint16_t)((s16(e + 2) >> 5) + rd16(e + 0x38)), &dist);
        if (aimed && dist >= 0x320000u) {
            const uint16_t d = (uint16_t)(dist >> 20);
            uint16_t speed = d;
            if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
            if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
            wr32(G_SHOT_SPEED, speed);
            const uint16_t step = d < 2 ? 2 : d > 8 ? 8 : d;
            const int16_t left = s16(e + 0x16);
            wr16(e + 0x16, (uint16_t)(left - step));
            if (left <= (int16_t)step) {
                wr16(e + 0x16, rd16(e + 0x18));
                wr16(G_SHOT_SPREAD, 0);
                wr16(G_SHOT_ANGLE, 0);
                wr32(G_SHOT_EFFECT, 0);
                spawn_bullets(dist, rd16(e + 0x3c));
                DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
                DIFF_POISON(R_EBP, 4);
            }
        }
    }
    const uint16_t x = (uint16_t)((int16_t)((s16(e + 2) >> 5) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t y = rd16(e + 4), w = rd16(e + 0x24), h = rd16(e + 0x26), flash = rd16(e + 8);
    if (flash) {
        wr16(e + 8, (uint16_t)(flash - 2));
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
    const uint16_t n = rd16(E4_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = E4_BEFORE;
        do {
            do e += E4_STRIDE; while (!rd16(e));
            if (!e4_step(e)) break;
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- class 5 (table 0x528ff0, 0x3e bytes) -------------------------------------
 *   +0  word  in use            +2  word  x (half pixels)  +4  word  y
 *   +6  word  y speed           +8  byte  wave pattern (offset in 0x494564),
 *   +9  byte  position in it (x steps, 0x80 starts it again)
 *   +a  word  fire delay, +c frames to the next shot
 *   +e  word  frame (byte offset), stepping by +10 every +12 game frames,
 *             wrapping within +3a
 *   +14 word  frames before it appears
 *   +18 dword frame table (dwords)  +1c dword sprites (arena offset)
 *   +20 word  width, +22 height     +2c dword score, +30 death handler
 *   +34 word  gun x, +36 gun y      +38 word bullet type   +3c word hit flash
 * A record that reaches y 400 is freed; when the last one goes, so does the
 * wave's bonus countdown (0x494584). */
#define E5_COUNT    0x494560u
#define E5_BEFORE   0x528fb2u
#define E5_STRIDE   0x3eu
#define E5_PATTERNS 0x494564u   /* dwords: the wave patterns (arena offsets) */
#define E5_BONUS    0x494584u   /* word: kills left to the wave's bonus */

/* 0x425219 for one record; false when it was freed and was the last. */
static bool e5_step(uint32_t e)
{
    if (rd16(e + 0x14)) {
        wr16(e + 0x14, (uint16_t)(rd16(e + 0x14) - 1));
        return true;
    }
    const int16_t y = (int16_t)(rd16(e + 4) + rd16(e + 6));
    if (y >= 0x190) {
        wr16(e, 0);
        wr16(E5_COUNT, (uint16_t)(rd16(E5_COUNT) - 1));
        if (rd16(E5_COUNT)) return true;
        wr16(E5_BONUS, 0);
        return false;
    }
    wr16(e + 4, (uint16_t)y);
    const uint32_t pattern = rd32(rd8(e + 8) + E5_PATTERNS) + rd32(G_ARENA_BASE);
    int8_t dx = (int8_t)rd8(pattern + rd8(e + 9));
    if ((uint8_t)dx == 0x80) {
        wr8(e + 9, 0);
        dx = (int8_t)rd8(pattern);
    }
    wr8(e + 9, (uint8_t)(rd8(e + 9) + 1));
    wr16(e + 2, (uint16_t)(rd16(e + 2) + dx));
    const uint16_t every = rd16(e + 0x12);
    if (!every) rt_divide_error();
    if (!(rd16(G_GAME_TIME) % every)) {
        const int16_t wrap = s16(e + 0x3a);
        const int32_t sum = s16(e + 0xe) + s16(e + 0x10);   /* ADD; JGE: the true sum */
        int16_t frame = (int16_t)sum;
        if (sum < 0) frame = (int16_t)(frame + wrap);
        if (frame >= wrap) frame = (int16_t)(frame - wrap);
        wr16(e + 0xe, (uint16_t)frame);
    }
    const uint32_t data = rd32(rd16(e + 0xe) + rd32(e + 0x18)) + rd32(e + 0x1c) + rd32(G_ARENA_BASE);
    const uint16_t sy = (uint16_t)(s16(e + 4) >> 1);
    const uint16_t sx = (uint16_t)((int16_t)(rd16(e + 2) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t w = rd16(e + 0x20), h = rd16(e + 0x22), flash = rd16(e + 0x3c);
    bool drawn = false;
    if (flash) {
        wr16(e + 0x3c, (uint16_t)(flash - 2));
        if (rd16(flash + G_FLASH_TABLE)) {
            wr32(G_SILHOUETTE, 0xababababu);
            sprite_silhouette(data, sx, sy, w, h);
            drawn = true;
        }
    }
    if (!drawn) sprite_draw(data, sx, sy, w, h);

    uint32_t dist;
    const bool aimed = player_distance((uint16_t)(rd16(e + 4) + rd16(e + 0x36)), (uint16_t)(rd16(e + 2) + rd16(e + 0x34)), &dist);
    if (!aimed || dist < 0x360000u) return true;
    const uint16_t d = (uint16_t)(dist >> 20);
    uint16_t speed = d;
    if (speed < rd16(G_SHOT_MIN)) speed = rd16(G_SHOT_MIN);
    if (speed > rd16(G_SHOT_MAX)) speed = rd16(G_SHOT_MAX);
    wr32(G_SHOT_SPEED, speed);
    const uint16_t step = d < 2 ? 2 : d > 8 ? 8 : d;
    const int16_t left = s16(e + 0xc);
    wr16(e + 0xc, (uint16_t)(left - step));
    if (left > (int16_t)step) return true;
    wr16(e + 0xc, rd16(e + 0xa));
    wr16(G_SHOT_SPREAD, 0);
    wr16(G_SHOT_ANGLE, 0);
    wr32(G_SHOT_EFFECT, 0);
    spawn_bullets(dist, rd16(e + 0x38));
    DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
    DIFF_POISON(R_EBP, 4);
    return true;
}

/* Enemy5_Step (0x425219). */
HAND_FN(425219)
{
    const entry_regs saved = entry_regs_save();
    const uint16_t n = rd16(E5_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = E5_BEFORE;
        do {
            do e += E5_STRIDE; while (!rd16(e));
            if (!e5_step(e)) break;
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- class 6 (table 0x529600, 0xbe bytes): a turret ship on a path ---------------
 *   +0  word  health (non-zero: in use)   +2 word  health per damage stage
 *   +4  dword path position (10-byte entries copied to +8, 0xffff ends:
 *             frames, body frame, hull frame, x, y)
 *   +8  word  frames left on this entry (from +ae when non-zero)
 *   +a  word  hull frame        +c  word  body frame
 *   +e  word  x, +10 y (pixels, moved by +ba, +bc per entry)
 *   +12 word  hit flash (pattern at 0x495138)
 *   +14 word  turret angle
 *   +16 word  burst length, +18/+1a single shots' countdown/period,
 *   +1c/+1e   bursts' countdown/period, +20 shots left in a burst,
 *   +22/+24   their countdown/period
 *   +26/+28   countdown/period of the sweep, +2a sweep script (angle steps,
 *             a volley flag), +2e its position (counting down from +aa)
 *   +30 word  recoil (turret frame offset, falling back by 12 every third
 *             frame, counted in +ac; a volley sets it from +32)
 *   +34 dword turret frames, +38 sprites, +3c/+3e/+40 its size and pitch
 *   +42 dword hull frames, +46 sprites, +4a/+4c size, +4e/+50 offset
 *   +52 dword body frames (blended), +56 sprites, +5a/+5c size, +5e/+60 offset
 * The damage stage makes the parts blink (0x495134: 4 on blinking frames).
 * The turret's aim (0x4256cc) and its volley (0x4257a0) follow. */
#define E6_COUNT  0x49512cu
#define E6_BEFORE 0x529542u
#define E6_STRIDE 0xbeu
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

/* 0x425731: the turn from the turret's angle (+14) toward the target point
 * (x, y: Core_PickNearerPlayer's), from the turret's centre (the record's
 * position doubled plus +3c, +3e), in 32nds, y scaled by 0x13333 (16.16),
 * within -0x5a0..0x5a0 (each wrap tested once, signed). */
static uint16_t e6_turn_to(uint32_t e, uint16_t x, uint16_t y)
{
    const uint16_t cx = (uint16_t)(((uint16_t)(x + 0x20) << 5) - ((uint16_t)(2 * rd16(e + 0xe) + rd16(e + 0x3c)) << 5));
    const uint16_t dy = (uint16_t)(((uint16_t)(2 * rd16(e + 0x10) + rd16(e + 0x3e)) << 5) - ((uint16_t)(y + 0x24) << 5));
    const uint32_t vy = (uint32_t)((int32_t)((uint32_t)(int32_t)(int16_t)dy * 0x13333u) >> 16);
    uint16_t turn = (uint16_t)((uint16_t)(vector_angle((uint32_t)(int32_t)(int16_t)cx, vy) << 2) + 0x2d0 - rd16(e + 0x14));
    if ((int16_t)turn > 0x5a0) return (uint16_t)(turn - 0xb40);
    if ((int16_t)turn < -0x5a0) turn = (uint16_t)(turn + 0xb40);
    return turn;
}

/* 0x4256cc: the turret turns toward the nearer player, at most 0x20 a
 * frame; the new angle is kept only outside 0x411..0x72f (it cannot point
 * up). The sum's wrap tests the sign bit (JNS), its upper one is signed. */
static void e6_aim(uint32_t e)
{
    pick_nearer_player((uint16_t)(2 * rd16(e + 0x10)), (uint16_t)(2 * rd16(e + 0xe)));
    int16_t turn = (int16_t)e6_turn_to(e, rd16(G_TARGET_X), rd16(G_TARGET_Y));
    if (turn > 0x20) turn = 0x20;
    if (turn < -0x20) turn = -0x20;
    uint16_t a = (uint16_t)(turn + rd16(e + 0x14));
    if (a & 0x8000) a = (uint16_t)(a + 0xb40);
    if ((int16_t)a >= 0xb40) a = (uint16_t)(a - 0xb40);
    if ((int16_t)a >= 0x730 || (int16_t)a <= 0x410) wr16(e + 0x14, a);
}

/* Math_AngleToTable (0x442f91). */
static uint32_t e6_table(uint32_t a)
{
    a = 0xca4 - a;
    return (int32_t)a >= 0xb40 ? a - 0xb40 : a;
}

/* 0x4257f4: one shot of the volley, as the gun record g (+0 its angle off the
 * turret's, +2 and +6 its distances, +a its kind) says: the muzzle effect in
 * a record of Core_FindFreeSlot100 at the gun's end, then a hazard (no +72:
 * 0x4258ec, its values from the record's +a8.., and a sound) or a polygon
 * object (0x42596f: Core_StartObject28, and a sound), at the volley's angle
 * (0x495130). Nothing at all without a free record. */
static void e6_shot(uint32_t e, uint32_t g)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    const uint32_t at = e6_table(wrap_index(rd16(E6_ANGLE) + (uint32_t)(int32_t)(int16_t)rd16(g))) + arena;
    const uint32_t bx = (uint32_t)((int32_t)((uint32_t)(int32_t)(int16_t)rd16(at + 0x1f4f74u) * rd32(g + 2) + 0x8000) >> 16);
    const uint32_t dx = (uint32_t)((int32_t)((uint32_t)(int32_t)(int16_t)rd16(at + 0x1f4f76u) * rd32(g + 6) + 0x8000) >> 16);
    const uint32_t s = free_slot100();
    if (!s) return;
    wr16(s + 4, 0);
    wr16(s + 6, 1);
    wr16(s + 8, 1);
    wr16(s + 0x1a, 1);
    wr16(s + 0x1c, 0);
    wr8(s + 0x1e, 0);
    wr8(s + 0x1f, 8);
    wr32(s + 0xa, e + 0xe);
    wr32(s + 0xe, e + 0x10);
    const uint32_t muzzle = rd32(rd32(g + 0xa) + 0x4953c8u);
    wr32(s, rd32(muzzle));
    const uint16_t ox = (uint16_t)((uint16_t)((int16_t)(uint16_t)(rd16(e + 0x3c) + 1) >> 1) + (uint16_t)dx);
    wr16(s + 0x12, (uint16_t)(ox + rd16(muzzle + 4)));
    const uint16_t oy = (uint16_t)((uint16_t)((int16_t)(uint16_t)(rd16(e + 0x3e) + 1) >> 1) + (uint16_t)bx);
    wr16(s + 0x14, (uint16_t)(oy + rd16(muzzle + 6)));
    wr16(s + 0x16, rd16(muzzle + 8));
    wr16(s + 0x18, rd16(muzzle + 0xa));
    wr16(0x4b04c8u, (uint16_t)(rd16(0x4b04c8u) + 1));
    const uint16_t y = (uint16_t)(oy + rd16(e + 0x10)), x = (uint16_t)(ox + rd16(e + 0xe));
    const uint16_t angle = rd16(0x495130u);
    if (!rd16(e + 0x72)) {
        wr16(0x46ff46u, rd16(e + 0xb0));
        wr16(0x46ff44u, rd16(e + 0xb2));
        wr16(0x46ff42u, rd16(e + 0xa8));
        wr16(0x46ff40u, rd16(e + 0xb6));
        wr16(0x46ff3eu, rd16(e + 0xb8));
        wr16(0x46ff3cu, rd16(e + 0xb4));
        wr16(0x46ff48u, 0x2710);
        wr32(0x46ff84u, 0);
        hazard_spawn((uint16_t)(2 * x), (uint16_t)(2 * y), angle, rd16(e + 0x74));
        sound(0x44777bu, 0);
    } else {
        wr16(0x46ff44u, 0x800);
        wr16(0x46ff42u, rd16(e + 0xa8));
        start_object28((uint32_t)(int32_t)(int16_t)x << 14, (uint32_t)(int32_t)(int16_t)y << 14, 0, rd16(e + 0x74),
                       wrap_index(angle + 0x2d0u));
        sound(0x4472c6u, 0x398);
    }
}

/* 0x4257a0: a volley: a sound cue, the recoil (+30 from +32, its counter +ac
 * cleared), the volley's angle (0x495130) a quarter turn back from the
 * turret's, and a shot from each of its +76 guns (records of 0x10 bytes from
 * +78; 0 of them would be 65536). */
static void e6_volley(uint32_t e)
{
    cue_add(0x4bc1e4u, 0);
    wr16(e + 0x30, rd16(e + 0x32));
    wr16(e + 0xac, 0);
    wr16(0x495130u, (uint16_t)wrap_index(rd16(E6_ANGLE) + 0xfffffd30u));
    uint32_t g = e + 0x78;
    uint16_t n = rd16(e + 0x76);
    do {
        e6_shot(e, g);
        g += 0x10;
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
    if (!rd16(e + 8)) {
        uint32_t at = rd32(e + 4);
        if (rd16(at) == 0xffff) {
            wr16(e, 0);
            wr16(E6_COUNT, (uint16_t)(rd16(E6_COUNT) - 1));
            return e;
        }
        for (uint32_t i = 0; i < 10; i++) wr8(e + 8 + i, rd8(at + i));
        at += 10;
        wr16(e + 0xe, (uint16_t)(rd16(e + 0xe) + rd16(e + 0xba)));
        wr16(e + 0x10, (uint16_t)(rd16(e + 0x10) + rd16(e + 0xbc)));
        wr32(e + 4, at);
        if (rd16(e + 8)) wr16(e + 8, rd16(e + 0xae));
    } else {
        wr16(e + 8, (uint16_t)(rd16(e + 8) - 1));
    }
    if (rd16(e + 0x30)) {
        wr16(e + 0xac, (uint16_t)(rd16(e + 0xac) + 1));
        if (!(rd16(e + 0xac) % 3)) wr16(e + 0x30, (uint16_t)(rd16(e + 0x30) - 0xc));
    }
    if (!rd16(e + 0x26)) {
        wr16(e + 0x26, rd16(e + 0x28));
        wr16(e + 0x2e, rd16(e + 0xaa));
    }
    wr16(e + 0x26, (uint16_t)(rd16(e + 0x26) - 1));
    if (rd16(e + 0x2e)) {                             /* the sweep */
        const uint32_t at = rd16(e + 0x2e) + rd32(e + 0x2a);
        wr16(e + 0x2e, (uint16_t)(rd16(e + 0x2e) - 4));
        wr16(E6_ANGLE, e6_turn(rd16(e + 0x14), rd16(at)));
        if (rd16(at + 2)) e6_volley(e);
    } else {                                          /* aimed, single shots and bursts */
        e6_aim(e);
        wr16(E6_ANGLE, rd16(e + 0x14));
        if (rd16(e + 0x20)) {
            if (!rd16(e + 0x22)) {
                wr16(e + 0x22, rd16(e + 0x24));
                wr16(e + 0x20, (uint16_t)(rd16(e + 0x20) - 1));
                e6_volley(e);
            }
            wr16(e + 0x22, (uint16_t)(rd16(e + 0x22) - 1));
        } else {
            if (!rd16(e + 0x18)) {
                wr16(e + 0x18, rd16(e + 0x1a));
                e6_volley(e);
            }
            wr16(e + 0x18, (uint16_t)(rd16(e + 0x18) - 1));
        }
        if (!rd16(e + 0x1c)) {
            wr16(e + 0x1c, rd16(e + 0x1e));
            wr16(e + 0x20, rd16(e + 0x16));
        }
        wr16(e + 0x1c, (uint16_t)(rd16(e + 0x1c) - 1));
    }

    /* The body (blended, its frame alternating every four game frames), the
     * hull and the turret (by hit flash, else the damage blink). */
    const uint16_t x = rd16(e + 0xe), y = rd16(e + 0x10);
    uint32_t frames = rd16(e + 0xc) + rd32(e + 0x52);
    if ((rd16(G_GAME_TIME) / 4) & 1) frames += 4;
    sprite_remap(8, rd32(frames) + rd32(e + 0x56) + rd32(G_ARENA_BASE), (uint16_t)(x + rd16(e + 0x5e)),
                 (uint16_t)(y + rd16(e + 0x60)), rd16(e + 0x5a), rd16(e + 0x5c));
    uint32_t shade = 0;
    const uint16_t flash = rd16(e + 0x12);
    if (flash) {
        wr16(e + 0x12, (uint16_t)(flash - 2));
        shade = rd16(flash + E6_FLASH);
    }
    if (!shade) shade = rd32(E6_BLINK);
    sprite_draw(rd32(rd16(e + 0xa) + rd32(e + 0x42) + shade) + rd32(e + 0x46) + rd32(G_ARENA_BASE),
                (uint16_t)(x + rd16(e + 0x4e)), (uint16_t)(y + rd16(e + 0x50)), rd16(e + 0x4a), rd16(e + 0x4c));
    wr32(G_TEX_DATA, rd32(rd16(e + 0x30) + rd32(e + 0x34) + shade) + rd32(e + 0x38) + rd32(G_ARENA_BASE));
    wr32(G_TEX_W, rd16(e + 0x3c));
    wr32(G_TEX_HALF_U, rd16(e + 0x3c));
    wr32(G_TEX_H, rd16(e + 0x3e));
    wr32(G_TEX_HALF_V, rd16(e + 0x3e));
    wr32(G_TEX_PITCH, rd16(e + 0x40));
    wr32(G_TEX_ZOOM, 0);
    wr32(G_TEX_X, (uint32_t)(int32_t)s16(e + 0xe));
    wr32(G_TEX_Y, (uint32_t)(int32_t)s16(e + 0x10));
    texture_centred(rd16(E6_ANGLE));
    return e;
}

/* Enemy6_Step (0x425403). */
HAND_FN(425403)
{
    const entry_regs saved = entry_regs_save();
    const uint16_t n = rd16(E6_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = E6_BEFORE;
        do {
            do e += E6_STRIDE; while (!rd16(e));
            e = e6_step(e);
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- class 7 (table 0x52a014, 0x74 bytes): a cruiser on a path -----------------
 *   +0  word  health (non-zero: in use)   +2 word  health per damage stage
 *   +4  dword path position (6-byte entries copied to +8, 0xffff ends:
 *             frame, x, y)
 *   +8  word  frame             +a  word  x, +c y (half pixels)
 *   +e  word  hit flash (pattern at 0x495bc8)
 *   +10 word  gun 1: frames to the next shot, +12 delay, +14/+16 spread
 *   +18 word  gun 2: salvo angle start, +1a angle step, +1c shots,
 *             +1e/+20 countdown/period between salvos, +22 shots left,
 *             +24 angle, +26/+28 countdown/period between shots,
 *             +2a..+36 the aim kept for the salvo (speed, the two
 *             components, distance)
 *   +3a word  x offset          +3c dword hull frames, +40 sprites,
 *   +44 word  width, +46 height +48 dword exhaust frames (0: none), +4c
 *             sprites, +50/+52 offset, +54/+56 size
 *   +68 word, +6c: when the guns fire (0 never, 1 from damage stage 2, 2
 *             before it, else always); +6a, +6e their bullet types
 *   +70 word  gun x, +72 gun y */
#define E7_COUNT  0x495bb8u
#define E7_BEFORE 0x529fa0u
#define E7_STRIDE 0x74u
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

/* ---- the guns of classes 7 and 8 ------------------------------------------------
 * Gun 1 fires single aimed shots; gun 2 aimed salvos (its aim kept from the
 * salvo's start, the angle stepping per shot). Offsets of their fields in
 * the record; the shared values (the step, the distance) at `step_at` and
 * `dist_at`, the damage stage at `stage_at`. */
typedef struct {
    uint8_t mode1, type1, count1, delay1, spread1;      /* gun 1 */
    uint8_t mode2, type2, angle0, angle_step, shots, wait, period, left, angle, gap, gap_period, kept;
    uint32_t stage_at, step_at, dist_at, ret1, ret2;
} gun_fields;

static void fire_guns(uint32_t e, const gun_fields *g)
{
    if (e7_gun_on(rd16(e + g->mode1), g->stage_at)) {
        const int16_t left = s16(e + g->count1);
        wr16(e + g->count1, (uint16_t)(left - rd16(g->step_at)));
        if (left <= (int16_t)rd16(g->step_at)) {
            wr16(e + g->count1, rd16(e + g->delay1));
            wr16(0x46ff40u, rd16(e + g->spread1));
            wr16(G_SHOT_SPREAD, rd16(e + g->spread1 + 2));
            wr16(G_SHOT_ANGLE, 0);
            wr32(G_SHOT_EFFECT, 0);
            spawn_bullets(rd32(g->dist_at), rd16(e + g->type1));
            DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
            DIFF_POISON(R_EBP, 4);
        }
    }
    if (!e7_gun_on(rd16(e + g->mode2), g->stage_at)) return;
    if (!count_on(e + g->wait)) {
        wr32(e + g->kept, rd32(G_SHOT_SPEED));
        wr32(e + g->kept + 4, rd32(G_SHOT_DX));
        wr32(e + g->kept + 8, rd32(G_SHOT_DY));
        wr32(e + g->kept + 12, rd32(g->dist_at));
        wr16(e + g->angle, rd16(e + g->angle0));
        wr16(e + g->left, rd16(e + g->shots));
        wr16(e + g->wait, rd16(e + g->period));
    }
    if (!rd16(e + g->left) || count_on(e + g->gap)) return;
    wr32(G_SHOT_SPEED, rd32(e + g->kept));
    wr32(G_SHOT_DX, rd32(e + g->kept + 4));
    wr32(G_SHOT_DY, rd32(e + g->kept + 8));
    wr16(0x46ff40u, 0);
    wr16(G_SHOT_SPREAD, 0);
    wr16(G_SHOT_ANGLE, rd16(e + g->angle));
    wr32(G_SHOT_EFFECT, 0);
    spawn_bullets(rd32(e + g->kept + 12), rd16(e + g->type2));
    DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
    DIFF_POISON(R_EBP, 4);
    wr16(e + g->gap, rd16(e + g->gap_period));
    wr16(e + g->left, (uint16_t)(rd16(e + g->left) - 1));
    wr16(e + g->angle, (uint16_t)(rd16(e + g->angle) - rd16(e + g->angle_step)));
}

static const gun_fields k_e7_guns = {
    0x68, 0x6a, 0x10, 0x12, 0x14,
    0x6c, 0x6e, 0x18, 0x1a, 0x1c, 0x1e, 0x20, 0x22, 0x24, 0x26, 0x28, 0x2a,
    E7_STAGE, E7_STEP, E7_DIST, 0x42602fu, 0x4260f1u};

static void e7_step(uint32_t e)
{
    wr16(E7_STAGE, damage_blink(e, E7_BLINK));
    uint32_t at = rd32(e + 4);
    if (rd16(at) == 0xffff) {
        wr16(e, 0);
        wr16(E7_COUNT, (uint16_t)(rd16(E7_COUNT) - 1));
        return;
    }
    for (uint32_t i = 0; i < 6; i++) wr8(e + 8 + i, rd8(at + i));
    wr32(e + 4, at + 6);

    uint32_t dist;
    const bool aimed = player_distance((uint16_t)(rd16(e + 0xc) * 2 + rd16(e + 0x72)), (uint16_t)(rd16(e + 0xa) * 2 + rd16(e + 0x3a) + rd16(e + 0x70)), &dist);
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

    const uint16_t sx = (uint16_t)((int16_t)(rd16(e + 0xa) * 2 - rd16(G_SCROLL_X) + rd16(e + 0x3a)) >> 1);
    if (rd32(e + 0x48)) {                                         /* the exhaust */
        uint32_t frames = rd32(e + 0x48);
        if ((rd16(G_GAME_TIME) / 3) & 1) frames += 4;
        sprite_draw(rd32(frames) + rd32(e + 0x4c) + rd32(G_ARENA_BASE),
                    (uint16_t)((int16_t)((uint16_t)((rd16(e + 0xa) + rd16(e + 0x50)) * 2) - rd16(G_SCROLL_X) +
                                         rd16(e + 0x3a)) >> 1),
                    (uint16_t)(rd16(e + 0xc) + rd16(e + 0x52)), rd16(e + 0x54), rd16(e + 0x56));
    }
    uint32_t shade = 0;
    const uint16_t flash = rd16(e + 0xe);
    if (flash) {
        wr16(e + 0xe, (uint16_t)(flash - 2));
        shade = rd16(flash + E7_FLASH);
    }
    if (!shade) shade = rd32(E7_BLINK);
    uint32_t fill = 0;                     /* without an exhaust: a flash shows as a silhouette */
    if (!rd32(e + 0x4c) && shade) {
        if (shade != 4) fill = 0xababababu;
        shade = 0;
    }
    wr32(G_SILHOUETTE, fill);
    const uint32_t data = rd32(rd16(e + 8) + rd32(e + 0x3c) + shade) + rd32(e + 0x40) + rd32(G_ARENA_BASE);
    if (rd32(G_SILHOUETTE)) sprite_silhouette(data, sx, rd16(e + 0xc), rd16(e + 0x44), rd16(e + 0x46));
    else sprite_draw(data, sx, rd16(e + 0xc), rd16(e + 0x44), rd16(e + 0x46));
}

/* Enemy7_Step (0x425ec0). */
HAND_FN(425ec0)
{
    const entry_regs saved = entry_regs_save();
    const uint16_t n = rd16(E7_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = E7_BEFORE;
        do {
            do e += E7_STRIDE; while (!rd16(e));
            e7_step(e);
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- class 8 (table 0x5298f8, 0xb6 bytes): a bomber that launches craft ----------
 *   +0  word  health (non-zero: in use)   +2 word  health per damage stage
 *   +4  dword steers across towards the target when non-zero
 *   +8  dword path position (8-byte entries copied to +c, 0x80000000 ends)
 *   +c  dword x (16.16, plus the drift +1c), +10 y (16.16)
 *   +14 dword hit flash (pattern at 0x495598)
 *   +18 dword drift speed (+-0x400 a frame, within +-0x10000)
 *   +20 dword frame (byte offset), stepping by +24 every +b2 game frames
 *             and wrapping within +80; from +80 on by 4 every +b4 frames,
 *             wrapping to 0 at +88. At +84 with the target below and within
 *             50 across, it jumps to +80 (the launch); at +9a an effect
 *             (0x41bea9, 0x44779f), at +9e a craft is launched (a 0x20-byte
 *             object whose position points at the bomber's, handler +a2,
 *             fields +a6..+ac) with sound +ae
 *   +28 dword frames before it appears
 *   +2c..+52  its guns (as class 7's, at other offsets), +56 the effect's
 *             spread, +58 dword frames, +5c sprites, +60 width, +62 height,
 *   +74/+76, +78/+7a the guns' modes and bullet types, +7c/+7e gun x, y,
 *   +8c/+90 the effect's offset, +94 its kind, +96 its type */
#define E8_COUNT  0x495588u
#define E8_BEFORE 0x529842u
#define E8_STRIDE 0xb6u
#define E8_STAGE  0x495590u
#define E8_BLINK  0x49558cu
#define E8_STEP   0x495592u
#define E8_DIST   0x495594u
#define E8_FLASH  0x495598u

static const gun_fields k_e8_guns = {
    0x74, 0x76, 0x2c, 0x2e, 0x30,
    0x78, 0x7a, 0x34, 0x36, 0x38, 0x3a, 0x3c, 0x3e, 0x40, 0x42, 0x44, 0x46,
    E8_STAGE, E8_STEP, E8_DIST, 0x425d46u, 0x425e08u};

/* The animation, the effect and the launch (when the game frame is a
 * multiple of the period). The calls may leave EBP elsewhere: returns it. */
static uint32_t e8_animate(uint32_t e)
{
    uint32_t step = rd32(e + 0x24), wrap = rd32(e + 0x80);
    uint16_t period = rd16(e + 0xb2);
    if (rd32(e + 0x20) >= wrap) {
        step = 4;
        wrap = rd32(e + 0x88);
        period = rd16(e + 0xb4);
    }
    if (!period) rt_divide_error();
    if (rd16(G_GAME_TIME) % period) return e;
    const int64_t sum = (int64_t)(int32_t)rd32(e + 0x20) + (int32_t)step;   /* ADD; JGE */
    uint32_t frame = (uint32_t)sum;
    if (sum < 0) frame += wrap;
    if (frame >= wrap) frame = 0;
    wr32(e + 0x20, frame);
    if (frame == rd32(e + 0x9a)) {
        wr16(G_SHOT_ANGLE, 0x801);
        wr16(G_SHOT_SPREAD, rd16(e + 0x56));
        start_object28(sar(rd32(e + 0xc) + rd32(e + 0x8c), 3), sar(rd32(e + 0x10) + rd32(e + 0x90), 3),
                       0, rd16(e + 0x94), rd32(e + 0x96));
        sound(0x44779f, 0x3e8);
        DIFF_POISON(R_ECX, 4);                     /* left set in the original */
        DIFF_POISON(R_EBP, 4);
    }
    if (rd32(e + 0x9e) != rd32(e + 0x20)) return e;
    const uint32_t slot = free_slot100(), rec = e;
    DIFF_POISON(R_EAX, 4);                         /* EAX = the record in the original */
    if (slot) {
        wr32(slot, rd32(rec + 0xa2));
        wr16(slot + 4, 0);
        wr16(slot + 6, 1);
        wr16(slot + 8, 2);
        wr32(slot + 0xa, rec + 0xe);
        wr32(slot + 0xe, rec + 0x12);
        for (uint32_t i = 0; i < 4; i++) wr16(slot + 0x12 + 2 * i, rd16(rec + 0xa6 + 2 * i));
        wr16(slot + 0x1a, 1);
        wr16(slot + 0x1c, 0);
        wr8(slot + 0x1e, 1);
        wr8(slot + 0x1f, 8);
        wr16(0x4b04c8u, (uint16_t)(rd16(0x4b04c8u) + 1));
    }
    if (rd32(e + 0xae)) {
        cue_add(rd32(e + 0xae), 0);
        DIFF_POISON(R_EBX, 4);                     /* the original leaves EBX and ECX set */
        DIFF_POISON(R_ECX, 4);
    }
    return e;
}

static void e8_step(uint32_t e)
{
    if (rd32(e + 0x28)) {
        wr32(e + 0x28, rd32(e + 0x28) - 1);
        return;
    }
    wr16(E8_STAGE, damage_blink(e, E8_BLINK));
    const uint32_t at = rd32(e + 8);
    if (rd32(at) == 0x80000000u) {
        wr16(e, 0);
        wr16(E8_COUNT, (uint16_t)(rd16(E8_COUNT) - 1));
        return;
    }
    wr32(e + 0xc, rd32(at));
    wr32(e + 0x10, rd32(at + 4));
    wr32(e + 8, at + 8);
    wr32(e + 0xc, rd32(e + 0xc) + rd32(e + 0x1c));
    e = e8_animate(e);

    const uint16_t bx = (uint16_t)(rd16(e + 0xe) + rd16(e + 0x60) - rd16(G_SCROLL_X));
    const uint16_t ax = (uint16_t)(rd16(e + 0x12) + rd16(e + 0x62));
    pick_target(ax, bx);
    const uint16_t cx = (uint16_t)(rd16(G_TARGET_X) + 0x20), dy = (uint16_t)(rd16(G_TARGET_Y) + 0x24);
    if (rd32(e + 4)) {                                /* the drift towards the target */
        int32_t v = (int32_t)rd32(e + 0x18) + ((int16_t)(cx - bx) >= 0 ? 0x400 : -0x400);
        if (v > 0x10000) v = 0x10000;
        if (v < -0x10000) v = -0x10000;
        wr32(e + 0x18, (uint32_t)v);
        wr32(e + 0x1c, rd32(e + 0x1c) + (uint32_t)v);
    }
    if (rd32(e + 0x20) == rd32(e + 0x84) && (int16_t)ax < (int16_t)dy) {
        uint16_t across = (uint16_t)(cx - bx);
        if ((int16_t)across < 0) across = (uint16_t)-(int16_t)across;
        if (across <= 0x32) wr32(e + 0x20, rd32(e + 0x80));
    }

    uint32_t dist;
    const bool aimed = player_distance((uint16_t)(rd16(e + 0x12) + rd16(e + 0x7e)), (uint16_t)(rd16(e + 0xe) + rd16(e + 0x7c)), &dist);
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

    uint32_t flash = rd32(e + 0x14), shade = 0;
    if (flash) {
        wr32(e + 0x14, flash - 2);
        shade = rd16(flash + E8_FLASH);
    }
    const uint32_t data = rd32(rd32(e + 0x20) + rd32(e + 0x58)) + rd32(e + 0x5c) + rd32(G_ARENA_BASE);
    const uint16_t x = (uint16_t)((int16_t)(rd16(e + 0xe) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t y = (uint16_t)(s16(e + 0x12) >> 1), w = rd16(e + 0x60), h = rd16(e + 0x62);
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
    const uint16_t n = rd16(E8_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = E8_BEFORE;
        do {
            do e += E8_STRIDE; while (!rd16(e));
            e8_step(e);
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}

/* ---- class 9 (table 0x52a2cc, 0x4e bytes): a diving fighter --------------------
 *   +0  word  in use            +2  word  0 waits, 1 dives along a path,
 *                                         2 flies off (freed off the playfield)
 *   +4  dword x, +8 y (17.15)   +c  dword path position (10-byte entries:
 *             frame, x step, y step; 0xffff ends the dive)
 *   +10 word  frame             +12 dword x step, +16 y step (times +4c)
 *   +1a dword hit flash         +1e word frames to the next shot, +20 delay
 *   +22 word, +24: how near across (or, if +24 is set, how near up and
 *             down) the target must be for the dive; the distance the other
 *             way (/ 100, at most 2) and the side pick the path from +26
 *   +26 dword the dive paths (3 left, 3 right, arena offsets at 0x495db8)
 *   +2a dword frames, +2e sprites, +32 width, +34 height
 *   +46 word  gun x, +48 gun y  +4a word bullet type
 *   +4c word  path speed (entries per frame) */
#define E9_COUNT  0x495db4u
#define E9_BEFORE 0x52a27eu
#define E9_STRIDE 0x4eu
#define E9_PATHS  0x495db8u

/* 0x426486: the dive along the path picked by the distance (/ 100, at most
 * 2) from the set at `set`. */
static void e9_dive(uint32_t e, uint16_t distance, uint32_t set)
{
    uint16_t pick = distance / 100;
    if (pick >= 2) pick = 2;
    wr32(e + 0xc, rd32((uint32_t)(uint16_t)(pick << 2) + set + E9_PATHS) + rd32(G_ARENA_BASE));
    wr16(e + 2, 1);
}

static void e9_step(uint32_t e)
{
    const uint32_t speed = rd16(e + 0x4c);
    if (rd16(e + 2)) {
        const uint32_t at = rd32(e + 0xc);
        if (rd16(at) == 0xffff) {
            wr16(e + 2, 2);
        } else {
            for (uint32_t i = 0; i < 10; i++) wr8(e + 0x10 + i, rd8(at + i));
            wr32(e + 0xc, rd32(e + 0xc) + speed * 10);
        }
    }
    wr32(e + 4, rd32(e + 4) + imul(rd32(e + 0x12), speed));
    wr32(e + 8, rd32(e + 8) + imul(rd32(e + 0x16), speed));
    if (!rd16(e + 2)) {                               /* waiting: dive when the target comes near */
        const uint16_t cx = (uint16_t)((uint16_t)sar(rd32(e + 4), 15) + rd16(e + 0x32) - rd16(G_SCROLL_X));
        const uint16_t dx = (uint16_t)((uint16_t)sar(rd32(e + 8), 15) + rd16(e + 0x34));
        pick_target(dx, cx);
        uint16_t ax = (uint16_t)(rd16(G_TARGET_X) + 0x20), bx = (uint16_t)(rd16(G_TARGET_Y) + 0x24);
        uint32_t set = rd32(e + 0x26);
        const uint16_t near_y = rd16(e + 0x24);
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
            if (ax <= rd16(e + 0x22)) {
                bx = (uint16_t)(bx - dx);
                if ((int16_t)bx < 0) {
                    set += 0xc;
                    bx = (uint16_t)-(int16_t)bx;
                }
                e9_dive(e, bx, set);
            }
        }
    }
    if (rd16(e + 2) == 2) {
        const int32_t x = (int32_t)rd32(e + 4), y = (int32_t)rd32(e + 8);
        if (x < (int32_t)0xffb00000 || x > 0x1400000 || y < (int32_t)0xffb00000 || y > 0xc80000) {
            wr16(e, 0);
            wr16(E9_COUNT, (uint16_t)(rd16(E9_COUNT) - 1));
            return;
        }
    }
    uint32_t dist;
    const bool aimed = player_distance((uint16_t)((uint16_t)sar(rd32(e + 8), 15) + rd16(e + 0x48)), (uint16_t)((uint16_t)sar(rd32(e + 4), 15) + rd16(e + 0x46)), &dist);
    if (aimed && dist >= 0x360000u) {
        const uint16_t d = (uint16_t)(dist >> 20);
        uint16_t shot = d;
        if (shot < rd16(G_SHOT_MIN)) shot = rd16(G_SHOT_MIN);
        if (shot > rd16(G_SHOT_MAX)) shot = rd16(G_SHOT_MAX);
        wr32(G_SHOT_SPEED, shot);
        const uint16_t step = d < 2 ? 2 : d > 10 ? 10 : d;
        const int16_t left = s16(e + 0x1e);
        wr16(e + 0x1e, (uint16_t)(left - step));
        if (left <= (int16_t)step) {
            wr16(e + 0x1e, rd16(e + 0x20));
            wr16(0x46ff40u, 0);
            wr16(G_SHOT_SPREAD, 0);
            wr16(G_SHOT_ANGLE, 0);
            wr32(G_SHOT_EFFECT, 0);
            spawn_bullets(dist, rd16(e + 0x4a));
            DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
            DIFF_POISON(R_EBP, 4);
        }
    }
    const uint32_t data = rd32(rd16(e + 0x10) + rd32(e + 0x2a)) + rd32(e + 0x2e) + rd32(G_ARENA_BASE);
    const uint16_t x = (uint16_t)((int16_t)((uint16_t)sar(rd32(e + 4) + 0x8000, 15) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t y = (uint16_t)sar(rd32(e + 8) + 0x8000, 16), w = rd16(e + 0x32), h = rd16(e + 0x34);
    const uint32_t flash = rd32(e + 0x1a);
    if (flash) {
        wr32(e + 0x1a, flash - 2);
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
    const uint16_t n = rd16(E9_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = E9_BEFORE;
        do {
            do e += E9_STRIDE; while (!rd16(e));
            e9_step(e);
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}


/* ---- class 10 (table 0x52a760, 0x52 bytes): a ship on a fixed course ------------
 *   +0  word  in use            +2  word  x, +4 y: where its course starts
 *   +6  dword course position (8-byte entries: 0 = may fire, x, y (from its
 *             start), frame; 0xffff ends the course and the ship)
 *   +a  the current entry       +12 dword hit flash
 *   +16 dword frames before it appears
 *   +1a word  the gun: 0 bullets, 1 a fan of hazards (0x51fd6e)
 *   +1c word  frames to the next shot, +1e delay
 *   +20 word  angle between the shots, +22 the fan's pairs
 *   +24, +26, +28, +2a: the hazards' values for 0x41bc3e (+24: the bullets' pairs)
 *   +2c word  the most speed, +50 the least
 *   +2e dword frames, +32 sprites, +36 width, +38 height
 *   +4a word  bullet type       +4c word gun x, +4e gun y */
#define E10_COUNT  0x496090u
#define E10_BEFORE 0x52a70eu
#define E10_STRIDE 0x52u
#define E10_GUN_X  0x496092u   /* words: the gun's place this frame */
#define E10_GUN_Y  0x496094u

/* 0x4265f3: 2 * pairs + 1 hazards around the aim (0x41bc3e each), and
 * their sound. */
static void e10_fan(uint32_t e, uint32_t dist)
{
    wr32(0x46ffc8u, 0u - rd32(0x46ffc8u));
    const uint16_t step = rd16(e + 0x20), pairs = rd16(e + 0x22);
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
        wr16(0x46ff46u, rd16(e + 0x24));
        wr16(0x46ff44u, rd16(e + 0x26));
        wr16(0x46ff42u, rd16(e + 0x50));
        wr16(0x46ff40u, rd16(e + 0x2a));
        wr16(0x46ff3eu, rd16(e + 0x2c));
        wr16(0x46ff3cu, rd16(e + 0x28));
        wr16(0x46ff48u, 0x2710);
        wr32(G_SHOT_EFFECT, 0);
        hazard_spawn((uint16_t)(rd16(E10_GUN_X) - rd16(G_SCROLL_X)), rd16(E10_GUN_Y), (uint16_t)(a << 2), rd16(e + 0x4a));
        angle = (uint16_t)(angle + step);
    } while (--n);
    cue_add(0x4bc1d1u, 0);
}

static void e10_fire(uint32_t e)
{
    wr16(E10_GUN_X, (uint16_t)(rd16(e + 2) + rd16(e + 0xc) + rd16(e + 0x4c)));
    wr16(E10_GUN_Y, (uint16_t)(rd16(e + 4) + rd16(e + 0xe) + rd16(e + 0x4e)));
    uint32_t dist;
    if (!player_distance(rd16(E10_GUN_Y), rd16(E10_GUN_X), &dist) || dist < 0x1c0000u) return;
    const uint16_t d = (uint16_t)(dist >> 20);
    uint16_t speed = d;
    if (speed < rd16(e + 0x50)) speed = rd16(e + 0x50);
    if (speed > rd16(e + 0x2c)) speed = rd16(e + 0x2c);
    wr32(G_SHOT_SPEED, speed);
    const uint16_t step = d < 2 ? 2 : d > 5 ? 5 : d;
    const int16_t left = s16(e + 0x1c);
    wr16(e + 0x1c, (uint16_t)(left - step));
    if (left > (int16_t)step) return;               /* SUB; JG */
    wr16(e + 0x1c, rd16(e + 0x1e));
    const uint16_t gun = rd16(e + 0x1a);
    if (gun == 0) {
        wr16(0x46ff40u, rd16(e + 0x20));
        wr16(G_SHOT_SPREAD, rd16(e + 0x24));
        wr16(G_SHOT_ANGLE, 0);
        wr32(G_SHOT_EFFECT, 0);
        spawn_bullets(dist, rd16(e + 0x4a));
        DIFF_POISON(R_EDI, 4);                         /* left set in the original, with EBP */
        DIFF_POISON(R_EBP, 4);
    } else if (gun == 1) {
        e10_fan(e, dist);
    }
}

static void e10_step(uint32_t e)
{
    if (rd32(e + 0x16)) {
        wr32(e + 0x16, rd32(e + 0x16) - 1);
        return;
    }
    const uint32_t at = rd32(e + 6);
    if (rd16(at) == 0xffff) {
        wr16(e, 0);
        wr16(E10_COUNT, (uint16_t)(rd16(E10_COUNT) - 1));
        return;
    }
    wr32(e + 0xa, rd32(at));
    wr32(e + 0xe, rd32(at + 4));
    wr32(e + 6, at + 8);
    if (!rd16(e + 0xa)) e10_fire(e);

    uint32_t flash = rd32(e + 0x12);
    if (flash) {
        wr32(e + 0x12, flash - 2);
        flash = rd16(flash + E8_FLASH);
    }
    const uint32_t data = rd32(rd16(e + 0x10) + rd32(e + 0x2e)) + rd32(e + 0x32) + rd32(G_ARENA_BASE);
    const uint16_t x = (uint16_t)((int16_t)(rd16(e + 2) + rd16(e + 0xc) - rd16(G_SCROLL_X)) >> 1);
    const uint16_t y = (uint16_t)((int16_t)(rd16(e + 4) + rd16(e + 0xe)) >> 1), w = rd16(e + 0x36), h = rd16(e + 0x38);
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
    const uint16_t n = rd16(E10_COUNT);
    if (n) {
        wr16(G_LOOP_LEFT, n);
        uint32_t e = E10_BEFORE;
        do {
            do e += E10_STRIDE; while (!rd16(e));
            e10_step(e);
            wr16(G_LOOP_LEFT, (uint16_t)(rd16(G_LOOP_LEFT) - 1));
        } while (rd16(G_LOOP_LEFT));
    }
    entry_regs_restore(&saved);
    x86_ret();
}
