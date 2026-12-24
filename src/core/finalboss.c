/*
 * The final boss (stage C, docs/plan.md), in plain C: what it does every
 * frame. Its hits and deaths are in bosses.c, its set-up in waves.c.
 *
 * Its parts come one after the other, each scrolled in with the level:
 *   the outer part (0x4a95b4), a hull that opens and closes; while open it
 *     makes one of four attacks;
 *   the turrets (records of 0x34 bytes from 0x52d148) and the dome
 *     (0x4a9774), which turn towards the nearer player and fire;
 *   the core (0x4a9990), with six attacks that take turns.
 * Positions: x in half pixels of the level, y in 1/30 half pixels from some
 * way above the screen.
 *
 * A volley, the timing of every attack (words):
 *   +0  on            +2  frames left when it starts firing
 *   +4  frames left   +6  shots left
 *   then, at +8 or a little later, the delay between shots, the frames to
 *   the next one, and how many of those are left when the muzzle flash shows.
 */
#include "core.h"
#include "effects.h"
#include "render.h"

#define G_FRAME      0x46ffa0u   /* dword: the frames' counter */
#define G_SEED       0x46ffa6u   /* word: the random seed */
#define G_ADVANCE    0x4b1f98u   /* word: the level's scroll this frame */
#define G_SHOT_SPEED 0x46ffc4u   /* dword */
#define G_SHOT_MIN   0x470ff4u   /* word */
#define G_SHOT_STEP  0x46ff40u   /* words: the bullet spawner's inputs */
#define G_SHOT_PAIRS 0x46ff42u
#define G_SHOT_ANGLE 0x46ff44u
#define G_SHOT_EFFECT 0x46ff84u  /* dword */
#define G_SILHOUETTE 0x4b3bb0u
#define G_SIN        0x1f4f74u   /* arena offset: sine, cosine word pairs (2.14) */
#define G_AIM_Y      0x46ff54u   /* words: where an attack fires from */
#define G_AIM_X      0x46ff56u
#define G_MUZZLE_X   0x46ff90u   /* dwords: a turret's middle, and its barrel's angle */
#define G_MUZZLE_Y   0x46ff94u
#define G_MUZZLE_AT  0x46ff98u

#define OUTER   0x4a95b4u        /* +0 dword health, +4 divisor, +8 frames here (0 = not there), */
#define CORE    0x4a9990u        /* +c words x, y */
#define DOME    0x4a9774u
#define TURRET  0x52d148u
#define TURRETS 0x4a964cu        /* word: how many */

static int32_t s16(uint32_t at) { return (int16_t)rd16(at); }
static void add16_at(uint32_t at, int n) { wr16(at, (uint16_t)(rd16(at) + n)); }
static uint32_t wide(int32_t v, int32_t by) { return (uint32_t)((int64_t)v * by); }

/* ---- what the parts share ---------------------------------------------------------------- */

/* The health stage and its blink at `to` (words: stage, period, frames on;
 * 0x431c25). */
static void health_stage(uint32_t health, uint32_t divisor, uint32_t to)
{
    static const uint8_t period[9] = {6, 7, 8, 9, 0xa, 0xc, 0xe, 0x10, 1}, on[9] = {2, 2, 2, 2, 1, 1, 1, 1, 0};
    if (!divisor) rt_divide_error();
    const uint16_t stage = (uint16_t)(health / divisor);
    const unsigned row = stage < 8 ? stage : 8;
    wr16(to, stage);
    wr16(to + 2, period[row]);
    wr16(to + 4, on[row]);
}

/* The sprite of a hit flash (`at`: its position dword, then its pattern), or
 * the one for the blink at `blink`, or 0. */
static uint32_t flash(uint32_t at, uint32_t blink)
{
    uint32_t state = rd32(at);
    if (state) {
        wr32(at, state - 4);
        state = rd32(state + rd32(at + 4));
    }
    if (!state && blink) {
        const uint16_t period = rd16(blink);
        if (!period) rt_divide_error();
        if (rd16(G_FRAME) % period < rd16(blink + 2)) state = 8;
    }
    return state;
}

static uint16_t screen_x(uint32_t x) { return (uint16_t)((int16_t)(rd16(x) - rd16(G_SCROLL_X)) >> 1); }

/* The outer part and the core smoke the more the more health they lost
 * (0x4306bd, 0x431b20): +0 dword of 1000 lost, +4 frames x 2 to the next
 * clouds. */
static void smoke(uint32_t part, uint32_t at, int32_t dx, int32_t dy, uint16_t spread)
{
    static const piece_kind k_cloud = {0x40, 0x36, 1, 1, 1, 2, 0x10};
    const uint32_t lost = 0x3e8 - (rd32(part) << 8) / rd32(part + 4);
    if (lost <= 0x3e8) wr32(at, lost);
    wr32(0x46ff5c, (uint32_t)(s16(part + 0xe) - dy));
    wr32(0x46ff64, (uint32_t)(s16(part + 0xc) + dx));

    const uint32_t level = rd32(at);
    if (!level) return;
    wr32(at + 4, rd32(at + 4) - 2);
    if ((int32_t)rd32(at + 4) > 0) return;
    wr32(at + 4, 0x28 - level / 0x1e);
    for (uint32_t n = level / 0x1f4 + 1; n; n--) {
        if (!free_slot200()) continue;
        const uint32_t kind = rd16(G_SEED) & 7u, frames = B2_GET(smoke_pictures[kind]);
        const uint32_t fy = (core_random() % 0xb4u - 0x5a) * 0x1e + rd32(0x46ff5c);
        const uint32_t x = core_random() % (uint32_t)spread - spread / 2u + rd32(0x46ff64);
        piece(frames, 0, (uint16_t)(x - 0x40), (uint16_t)(fy - 0x654), &k_cloud);
        if (!(rd16(G_SEED) & 1)) sound_panned(0x447c04, x, 0x3ac + 8 * kind);
    }
}

/* One frame of the volley v with its delay at v + at; a new one has `shots`. */
typedef enum { IDLE, STARTS, FIRES, FLASHES } volley_step;
static volley_step volley(uint32_t v, uint32_t at, uint16_t shots)
{
    if (!rd16(v)) return IDLE;
    add16_at(v + 4, -1);
    const uint16_t left = rd16(v + 4);
    if (!left) {
        wr16(v, 0);
        wr16(v + 6, 0);
        return IDLE;
    }
    if (left > rd16(v + 2)) return IDLE;
    if (left == rd16(v + 2)) {
        wr16(v + 6, shots);
        wr16(v + at + 2, rd16(v + at));
        return STARTS;
    }
    if (!rd16(v + 6)) return IDLE;
    add16_at(v + at + 2, -1);
    if (rd16(v + at + 2)) return rd16(v + at + 2) == rd16(v + at + 4) ? FLASHES : IDLE;
    wr16(v + at + 2, rd16(v + at));
    return FIRES;
}
static void volley_start(uint32_t v, uint16_t frames, uint16_t from)
{
    wr16(v, 1);
    wr16(v + 4, frames);
    wr16(v + 2, from);
}

/* A muzzle flash, and its sound cue. */
static void muzzle_flash(uint32_t slot, uint16_t x, uint16_t y)
{
    if (slot) {
        wr32(slot, 0x4b0564);
        wr16(slot + 4, 0);
        wr16(slot + 6, x);
        wr16(slot + 8, y);
        wr32(slot + 0xa, 0);
        wr32(slot + 0xe, 0);
        wr16(slot + 0x12, 0);
        wr16(slot + 0x14, 0);
        wr16(slot + 0x16, 0x9f);
        wr16(slot + 0x18, 0x85);
        wr16(slot + 0x1a, 1);
        wr16(slot + 0x1c, 0);
        wr8(slot + 0x1e, 2);
        wr8(slot + 0x1f, 8);
        add16_at(0x4b04c8, 1);
    }
    cue_add(0x4bc7a6, 0);
}

/* A point of a part as the shots' 17.15 position. */
static uint32_t shot_x(uint32_t x, int32_t dx) { return (uint32_t)(s16(x) + dx) << 13; }
static uint32_t shot_y(uint32_t y, int32_t dy) { return (uint32_t)((s16(y) - dy) / 15) << 12; }

/* n shots of a kind `step` apart (angles as byte offsets into the sine table;
 * 0: the one at `angle`) from the angle kept there, which then turns by `turn`. */
static void ring_shots(uint32_t angle, unsigned n, uint32_t step, uint16_t speed, uint16_t kind, uint32_t x, uint32_t y, uint32_t turn)
{
    const uint32_t from = rd16(angle);
    uint32_t a = from;
    while (n--) {
        if (step) a = wrap_index((uint16_t)a + step);
        wr16(G_SHOT_PAIRS, speed);
        wr16(G_SHOT_ANGLE, 0x801);
        start_object28(x, y, 0, kind, a);
    }
    wr16(angle, (uint16_t)wrap_index(from + turn));
}

/* Bullets are fired from a part's middle (G_AIM_*); false when the nearer
 * player is out of reach. `speed` is added to the level's lowest. */
static bool aimed(int speed)
{
    uint32_t dist;
    if (!player_distance(rd16(G_AIM_Y), rd16(G_AIM_X), &dist)) return false;
    wr32(G_SHOT_SPEED, (uint32_t)(rd16(G_SHOT_MIN) + speed));
    wr32(G_SHOT_EFFECT, 0x4b0600);
    return true;
}
static void aim_from(uint32_t part, uint16_t dx, uint16_t dy)
{
    wr16(G_AIM_Y, (uint16_t)(s16(part + 0xe) / 0x1e - dy));
    wr16(G_AIM_X, (uint16_t)(rd16(part + 0xc) + dx));
}

/* ---- the outer part ---------------------------------------------------------------------- */

#define OUTER_X      0x4a95c0u
#define OUTER_Y      0x4a95c2u
#define OUTER_OPEN   0x4a95c4u   /* dword: 0 shut .. 0x24 open */
#define OUTER_TIMER  0x4a95c8u
#define OUTER_DIR    0x4a95ccu   /* dword: 1 opens, -1 shuts */
#define OUTER_ATTACK 0x4a95d0u   /* dword: 0..3 */
#define OUTER_STAGE  0x4a95d4u
#define OUTER_FLASH  0x4a95e4u
#define RINGS_V      0x4a9604u   /* the attacks' volleys */
#define FANS1_V      0x4a9616u
#define FANS3_V      0x4a9628u
#define FANS2_V      0x4a963au

/* 0x4307c2: opens for 0x15e frames with the next attack (made once it is
 * quite open), shuts for a random time, shorter at lower health; scrolls on
 * and is gone below the screen. */
static void outer_move(void)
{
    wr32(OUTER_TIMER, rd32(OUTER_TIMER) - 1);
    if ((int32_t)rd32(OUTER_TIMER) <= 0) {
        wr32(OUTER_DIR, 0u - rd32(OUTER_DIR));
        if ((int32_t)rd32(OUTER_DIR) >= 0) {
            wr32(OUTER_TIMER, 0x15e);
            uint32_t attack;
            do attack = core_random() & 3u; while (attack == rd32(OUTER_ATTACK));
            wr32(OUTER_ATTACK, attack);
            sound(0x447841, 0x3e8);
        } else {
            wr32(OUTER_TIMER, rd16(G_SEED) % ((uint16_t)(rd16(OUTER_STAGE) * 0x19) + 1u) + 0x14);
            sound(0x44786b, 0x3e8);
        }
    }
    const int64_t open = (int64_t)(int32_t)rd32(OUTER_OPEN) + (int32_t)rd32(OUTER_DIR);
    if (open == 0x24) {
        switch (rd32(OUTER_ATTACK)) {
        case 0: volley_start(RINGS_V, 0xc8, 0xa0); break;
        case 1: volley_start(FANS1_V, 0x140, 0x118); wr16(0x4a9624, 0xffa6); wr16(0x4a9626, 0x10e); break;
        case 2: volley_start(FANS2_V, 0x140, 0x118); wr16(0x4a9648, 0); wr16(0x4a964a, 0x168); break;
        case 3: volley_start(FANS3_V, 0x140, 0x118); wr16(0x4a9636, 0xff79); wr16(0x4a9638, 0xff); break;
        }
    }
    wr32(OUTER_OPEN, open < 0 ? 0 : open > 0x24 ? 0x24 : (uint32_t)open);
    add16_at(OUTER_Y, rd16(G_ADVANCE));
    if (s16(OUTER_Y) >= 0x549c) {
        wr32(OUTER, 0);
        wr32(OUTER + 8, 0);
    }
}

/* 0x430950: two rings of three shots turning against each other. */
static void outer_rings(void)
{
    switch (volley(RINGS_V, 8, 0xc)) {
    case STARTS:
        wr16(0x4a9612, 0);
        wr16(0x4a9614, 0x1e0);
        break;
    case FIRES: {
        const uint32_t x = shot_x(OUTER_X, 0xca), y = shot_y(OUTER_Y, 0x12de);
        const uint16_t speed = (uint16_t)(rd16(G_SHOT_MIN) - 4);
        ring_shots(0x4a9612, 3, 0x3c0, speed, 8, x, y, 0x78);
        ring_shots(0x4a9614, 3, 0x3c0, speed, 8, x, y, 0u - 0x78u);
        sound(0x4477f3, 0x3ac);
        add16_at(RINGS_V + 6, -1);
        break;
    }
    case FLASHES:
        muzzle_flash(free_slot100(), (uint16_t)(rd16(OUTER_X) + 0x2b), (uint16_t)(rd16(OUTER_Y) - 0x2274));
        break;
    default: break;
    }
}

/* 0x430bac, 0x430d03, 0x430e60: two fans of bullets, their angles (the words
 * at `angles`) turning against each other. */
typedef struct { uint32_t v; uint16_t shots; uint32_t angles; int turn, speed; uint16_t step; uint8_t n, type; } fans;
static void outer_fans(const fans *f)
{
    if (volley(f->v, 8, f->shots) != FIRES) return;
    aim_from(OUTER, 0xc0, 0xab);
    bool both = true;
    for (uint32_t i = 0; i < 2 && both; i++) {
        both = aimed(f->speed);
        if (!both) break;
        const uint16_t angle = wrap_angle((uint16_t)(rd16(f->angles + 2 * i) + (i ? -f->turn : f->turn)));
        wr16(f->angles + 2 * i, angle);
        spawn_fan(angle, f->step, f->n, f->type);
    }
    if (both) sound(0x44777b, 0);
    add16_at(f->v + 6, -1);
}

/* 0x430fbd: the hull's halves and insides, moved apart by how open it is. */
static void outer_draw(void)
{
    wr16(0x46ff54, (uint16_t)(s16(OUTER_Y) / 0x3c - 0xa1));
    wr16(0x46ff56, screen_x(OUTER_X));
    const uint32_t open = rd32(OUTER_OPEN);
    wr16(0x46ff58, (uint16_t)(open > 0x1e ? 0x1e : open));
    wr16(0x46ff5a, (uint16_t)(open > 0x24 ? 0x24 : open));
    const uint32_t state = flash(OUTER_FLASH, OUTER_STAGE + 2);
    static const struct { uint32_t data; uint8_t w, h, x, y; int8_t by_x, by_y; bool blended; } k_parts[] = {
        {0x522e49, 0x61, 0x4f, 0x35, 0x2b, 0, 0, false},   /* (by the flash) */
        {0x528d66, 0x28, 0x28, 0x34, 0x51, -1, 0, true},
        {0x528f37, 0x2a, 0x40, 0x5a, 0x2b, 0, -1, true},
        {0x527510, 0x65, 0x2c, 0x32, 0x25, 0, -1, false},
        {0x528486, 0x60, 0x2b, 0x34, 0x51, 0, 1, false},
        {0x526f05, 0x2a, 0x4c, 0x2f, 0x2a, -1, 0, false},
        {0x527eff, 0x29, 0x49, 0x71, 0x2b, 1, 0, false},
        {0x50ed55, 0xca, 0xa1, 0, 0, 0, 0, false},         /* (the same) */
    };
    const unsigned n = sizeof k_parts / sizeof k_parts[0];
    for (unsigned i = 0; i < n; i++) {
        uint32_t data = k_parts[i].data + rd32(G_ARENA_BASE);
        if (i == 0) data += rd32(state + 0x4a95f8);
        if (i == n - 1) data += rd32(state + 0x4a95ec);
        const uint16_t x = (uint16_t)(rd16(0x46ff56) + k_parts[i].x + k_parts[i].by_x * rd16(0x46ff5a));
        const uint16_t y = (uint16_t)(rd16(0x46ff54) + k_parts[i].y + k_parts[i].by_y * rd16(0x46ff58));
        if (k_parts[i].blended) sprite_remap(0, data, x, y, k_parts[i].w, k_parts[i].h);
        else sprite_draw(data, x, y, k_parts[i].w, k_parts[i].h);
    }
}

static void outer_step(void)
{
    static const fans k_fans1 = {FANS1_V, 0x18, 0x4a9624, -0x1e, 0, 0xb4, 2, 0x1c},
                      k_fans3 = {FANS3_V, 0xc, 0x4a9636, -0x14, -2, 0x50, 4, 0x10},
                      k_fans2 = {FANS2_V, 0x18, 0x4a9648, 0x1e, -2, 0xb4, 4, 0xc};
    if (!rd32(OUTER)) return;
    wr32(OUTER + 8, rd32(OUTER + 8) + 1);
    health_stage(rd32(OUTER), rd32(OUTER + 4), OUTER_STAGE);
    smoke(OUTER, 0x4a95dc, 0xca, 0x12de, 0xf0);
    outer_move();
    outer_rings();
    outer_fans(&k_fans1);
    outer_fans(&k_fans3);
    outer_fans(&k_fans2);
    outer_draw();
}

/* ---- the turrets and the dome ------------------------------------------------------------ */

/*   +4  dword frames here (0 = not there)
 *   +8  word x, +a y
 *   +c  direction (1/72 or 1/120 turns), +e the one it turns to, +10 +-1
 *   +12 health stage, +14 blink period, +16 frames on
 *   +18 dword hit flash, +1c its pattern
 *   +20 delay between volleys, +22 frames to the next
 *   +24 its volley (the delay at +2e), +2c the shots' speed
 * The turrets' health is at +0, the dome's 4 further back. */
typedef struct {
    int turns;                  /* directions in a circle */
    uint8_t unit, half;         /* of 0x2d0 units, and half of that */
    uint8_t x, y;               /* its middle */
    uint16_t frames, from;      /* its volley */
    uint8_t shots;
    uint8_t w, h;
    uint32_t pictures, sprites; /* by direction; the last is the wreck */
} gun_kind;
static const gun_kind k_turret = {0x48, 0xa, 5, 0x2a, 0x24, 0xa0, 0x78, 5, 0x2a, 0x24, 0x4a9650, 0x529175},
                      k_dome = {0x78, 6, 3, 0x5e, 0x47, 0x73, 0x4b, 4, 0x5e, 0x47, 0x4a97ac, 0x5403f9};

static int wrap_turn(int a, int turns)
{
    if (a >= turns) return (int16_t)(a - turns);
    return a < 0 ? (int16_t)(a + turns) : a;
}

/* One step towards the direction it turns to; there, the nearer player gives
 * the next one. True with a new one. */
static bool gun_turn(uint32_t e, const gun_kind *k, uint32_t ret, uint16_t *direction)
{
    if (rd16(e + 0xc) != rd16(e + 0xe)) {
        wr16(e + 0xc, (uint16_t)wrap_turn((int16_t)(rd16(e + 0xc) + rd16(e + 0x10)), k->turns));
        return false;
    }
    const uint16_t x = (uint16_t)(rd16(e + 8) + k->x - rd16(G_SCROLL_X)), y = (uint16_t)(s16(e + 0xa) / 0x1e - k->y);
    pick_nearer_player(y, x);
    const int16_t dx = (int16_t)(rd16(G_TARGET_X) + 0x20 - x), dy = (int16_t)(y - (rd16(G_TARGET_Y) + 0x24));
    WR_REG(R_ECX, 4, (uint32_t)(int32_t)dx << 5);
    WR_REG(R_EDX, 4, (uint32_t)((int32_t)wide(dy, 0x13333) >> 11));
    core_call(f_42aab2, ret);
    *direction = (uint16_t)((uint16_t)wrap_turn((int16_t)((uint16_t)EBX + k->half), 0x2d0) / k->unit);
    return true;
}

/* The shorter way round from where it points. */
static int gun_way(uint32_t e, uint16_t to, int turns)
{
    int d = (int16_t)(to - rd16(e + 0xc));
    if (d > turns / 2) d = (int16_t)(d - turns);
    else if (d < -turns / 2) d = (int16_t)(d + turns);
    return d < 0 ? -1 : 1;
}

static volley_step gun_volley(uint32_t e, const gun_kind *k)
{
    add16_at(e + 0x22, -1);
    if (s16(e + 0x22) <= 0) {
        wr16(e + 0x22, rd16(e + 0x20));
        volley_start(e + 0x24, k->frames, k->from);
    }
    return volley(e + 0x24, 0xa, k->shots);
}

/* The end of its barrel at the sine table offset `a`, along an ellipse. */
static void muzzle(uint32_t a, int32_t rx, int32_t ry, uint32_t *x, uint32_t *y)
{
    const uint32_t sine = a + rd32(G_ARENA_BASE) + G_SIN;
    *y = (uint32_t)(s16(sine) * ry) + rd32(G_MUZZLE_Y);
    *x = (uint32_t)(s16(sine + 2) * rx) + rd32(G_MUZZLE_X);
}
/* Math_AngleToTable (0x442f91). */
static uint32_t to_table(uint32_t a)
{
    a = 0xca4 - a;
    return (int32_t)a >= 0xb40 ? a - 0xb40 : a;
}

static void gun_draw(uint32_t e, const gun_kind *k, uint32_t state, bool alive)
{
    const uint32_t picture = alive ? rd16(e + 0xc) : (uint32_t)k->turns;
    const uint32_t data = rd32(4 * picture + k->pictures) + k->sprites + rd32(G_ARENA_BASE);
    const uint16_t y = (uint16_t)(s16(e + 0xa) / 0x3c - k->h), x = screen_x(e + 8);
    if (!state) {
        sprite_draw(data, x, y, k->w, k->h);
        return;
    }
    wr32(G_SILHOUETTE, 0xdcdcdcdc);
    sprite_silhouette(data, x, y, k->w, k->h);
}

/* 0x43126c: scrolled on, and gone below the screen; else it turns. */
static void turret_move(uint32_t e)
{
    add16_at(e + 0xa, rd16(G_ADVANCE));
    if (s16(e + 0xa) >= 0x3750) {
        wr32(e, 0);
        wr32(e + 4, 0);
        add16_at(TURRETS, -1);
        return;
    }
    uint16_t to;
    if (!rd32(e) || !gun_turn(e, &k_turret, 0x431313u, &to)) return;
    wr16(e + 0xe, to);
    wr16(e + 0x10, (uint16_t)gun_way(e, to, k_turret.turns));
}

/* 0x431369: two shots side by side. */
static void turret_fire(uint32_t e)
{
    const volley_step step = gun_volley(e, &k_turret);
    if (step == FLASHES) cue_add(0x4bc7a6, 0);
    if (step != FIRES) return;
    wr32(G_MUZZLE_X, shot_x(e + 8, 0x28));
    wr32(G_MUZZLE_Y, shot_y(e + 0xa, 0x492));
    const uint32_t angle = wrap_index(rd16(e + 0xc) * 0x28u + 0x2d0);
    wr32(G_MUZZLE_AT, wrap_index(to_table(angle) + 0x28));
    for (int i = 0; i < 2; i++) {
        uint32_t x, y;
        wr16(G_SHOT_PAIRS, rd16(e + 0x2c));
        wr32(G_MUZZLE_AT, wrap_index(rd32(G_MUZZLE_AT) + 0xdc));
        muzzle(rd32(G_MUZZLE_AT), 0x12, 0xf, &x, &y);
        wr16(G_SHOT_ANGLE, 0x801);
        start_object28(x, y, 0, 4, angle);
    }
    sound(0x4477c9, 0x3b6);
    add16_at(e + 0x2a, -1);
}

static void turrets_step(void)
{
    uint32_t e = TURRET - 0x34;
    for (uint16_t n = rd16(TURRETS); n; n--) {
        do e += 0x34; while (!rd32(e + 4));
        wr32(e + 4, rd32(e + 4) + 1);
        health_stage(rd32(e), 0xbb, e + 0x12);
        turret_move(e);
        if (rd32(e)) turret_fire(e);
        const bool alive = rd32(e) != 0;
        gun_draw(e, &k_turret, flash(e + 0x18, alive ? e + 0x14 : 0), alive);
    }
}

#define DOME_GUN  (DOME + 4)     /* the dome's record as a turret's */

/* 0x4315f1: as a turret, but it does not point into the hull (directions 5
 * to 0x37): it stops at the nearer end, and goes from one end to the other
 * the long way round. */
static void dome_move(void)
{
    const uint32_t e = DOME_GUN;
    add16_at(e + 0xa, rd16(G_ADVANCE));
    if (s16(e + 0xa) >= 0x3f84) {
        wr32(DOME, 0);
        wr32(DOME + 8, 0);
        return;
    }
    uint16_t to;
    if (!rd32(DOME) || !gun_turn(e, &k_dome, 0x4316aeu, &to)) return;
    if (to >= 5 && to <= 0x37) to = to > 0x1e ? 0x37 : 5;
    const uint16_t from = rd16(e + 0xe);
    wr16(e + 0xe, to);
    int way = gun_way(e, to, k_dome.turns);
    if ((from == 0x37 && (to <= 5 || to > 0x73)) || (from == 5 && to >= 0x37 && to < 0x41)) way = -way;
    wr16(e + 0x10, (uint16_t)way);
}

/* 0x43175c: five shots, spread along its edge. */
static void dome_fire(void)
{
    const uint32_t e = DOME_GUN;
    const volley_step step = gun_volley(e, &k_dome);
    if (step != FIRES && step != FLASHES) return;
    const uint32_t slot = step == FLASHES ? free_slot100() : 0;
    const uint32_t angle = wrap_index(rd16(e + 0xc) * 0x18u + 0x2d0);
    uint32_t x, y;
    if (step == FIRES || slot) {
        wr32(G_MUZZLE_X, shot_x(e + 8, 0x5c));
        wr32(G_MUZZLE_Y, shot_y(e + 0xa, 0x924));
    }
    if (step == FLASHES) {
        muzzle(wrap_index(to_table(angle) + 0x168), 0x25, 0x1f, &x, &y);
        muzzle_flash(slot, (uint16_t)(((int32_t)x >> 13) - 0x9f), (uint16_t)(((int32_t)(y * 0x1e) >> 13) - 0xf96));
        return;
    }
    wr32(G_MUZZLE_AT, to_table(angle));
    for (int i = 0; i < 5; i++) {
        wr16(G_SHOT_PAIRS, rd16(e + 0x2c));
        wr32(G_MUZZLE_AT, wrap_index(rd32(G_MUZZLE_AT) + 0x78));
        muzzle(rd32(G_MUZZLE_AT), 0x25, 0x1f, &x, &y);
        wr16(G_SHOT_ANGLE, 0x801);
        start_object28(x, y, 0, 0, angle);
    }
    sound(0x4477f3, 0x3ac);
    add16_at(e + 0x2a, -1);
}

static void dome_step(void)
{
    const uint32_t e = DOME_GUN;
    if (!rd32(e + 4)) return;
    wr32(e + 4, rd32(e + 4) + 1);
    health_stage(rd32(DOME), rd32(DOME + 4), e + 0x12);
    dome_move();
    if (rd32(DOME)) dome_fire();
    gun_draw(e, &k_dome, flash(e + 0x18, 0), rd32(DOME) != 0);
}

/* ---- the core ----------------------------------------------------------------------------- */

#define CORE_X       0x4a999cu
#define CORE_Y       0x4a999eu
#define CORE_STAGE   0x4a99a0u
#define CORE_FLASH   0x4a99b0u
#define RING_V       0x4a99f4u   /* the attacks' volleys; the word before each */
#define SPIRAL_V     0x4a9a0au   /* counts down to it, reloaded from the one */
#define STAR_V       0x4a9a20u   /* before that */
#define BURST_V      0x4a9a34u
#define SPRAY_V      0x4a9a4cu
#define CROSS_V      0x4a9a60u
#define BURST_SPEED  0x4a9a3cu   /* words: the burst's speed now, and at most */

/* 0x431cbb: the attacks take turns: each counts down while no other is on;
 * three of them only below some health stage. */
static void core_attacks(void)
{
    static const struct { uint32_t v; uint16_t below, frames, from; } k_attacks[6] = {
        {RING_V, 8, 0xc8, 0xa0},       {SPIRAL_V, 10, 0x140, 0x118},    {STAR_V, 0, 0x140, 0x118},
        {BURST_V, 12, 0x140, 0x118},   {SPRAY_V, 0, 0x140, 0x118},      {CROSS_V, 0, 0x140, 0x118},
    };
    for (unsigned i = 0; i < 6; i++) {
        const uint32_t v = k_attacks[i].v;
        if (k_attacks[i].below && rd16(CORE_STAGE) >= k_attacks[i].below) continue;
        bool other = false;
        for (unsigned j = 0; j < 6; j++) other |= j != i && rd16(k_attacks[j].v);
        if (other) continue;
        add16_at(v - 2, -1);
        if (s16(v - 2) > 0) continue;
        wr16(v - 2, rd16(v - 4));
        volley_start(v, k_attacks[i].frames, k_attacks[i].from);
        if (v == BURST_V) wr16(BURST_SPEED, (uint16_t)(rd16(BURST_SPEED + 2) - 2));
    }
}

/* 0x431f54, 0x4321b0, 0x432366, 0x43249e: rings of shots, one or two of them, turning. */
typedef struct {
    uint32_t v;
    uint8_t at, shots, rings;
    uint32_t angles;
    uint16_t first[2];
    uint8_t n;
    uint16_t step;
    int turn;
    uint8_t slower[2], kind;
} core_ring;
static void core_rings(const core_ring *c)
{
    const bool is_burst = c->v == BURST_V;
    switch (volley(c->v, c->at, c->shots)) {
    case STARTS:
        for (uint32_t i = 0; i < c->rings; i++) wr16(c->angles + 2 * i, c->first[i]);
        break;
    case FIRES:
        for (uint32_t i = 0; i < c->rings; i++) {
            const uint16_t speed = is_burst ? rd16(BURST_SPEED) : (uint16_t)(rd16(G_SHOT_MIN) - c->slower[i]);
            ring_shots(c->angles + 2 * i, c->n, c->step, speed, c->kind, shot_x(CORE_X, 0x92), shot_y(CORE_Y, 0xc8a),
                       (uint32_t)(i ? -c->turn : c->turn));
        }
        if (is_burst && rd16(BURST_SPEED) < rd16(BURST_SPEED + 2)) add16_at(BURST_SPEED, 1);
        sound(0x4477f3, 0x3ac);
        add16_at(c->v + 6, -1);
        break;
    case FLASHES:
        muzzle_flash(free_slot100(), (uint16_t)(rd16(CORE_X) - 0xd), (uint16_t)(rd16(CORE_Y) - 0x1c20));
        break;
    default: break;
    }
}

/* 0x4325e8: 31 bullets around the aim. */
static void core_spray(void)
{
    if (volley(SPRAY_V, 8, 4) != FIRES) return;
    uint32_t dist;
    if (player_distance((uint16_t)(s16(CORE_Y) / 0x1e - 0x75), (uint16_t)(rd16(CORE_X) + 0x88), &dist)) {
        wr32(G_SHOT_SPEED, rd16(G_SHOT_MIN) - 3u);
        wr16(G_SHOT_STEP, 0x2e7);
        wr16(G_SHOT_PAIRS, 0xf);
        wr16(G_SHOT_ANGLE, 0);
        wr32(G_SHOT_EFFECT, 0x4b0600);
        spawn_bullets(dist, 0x14);
        sound(0x44777b, 0);
    }
    add16_at(SPRAY_V + 6, -1);
}

/* 0x4326c6: two fans of five in two of eight directions. */
static void core_cross(void)
{
    if (volley(CROSS_V, 8, 0x10) != FIRES) return;
    const uint32_t pair = 0x4a9a70u + 4u * (rd16(CROSS_V + 6) & 3);
    wr16(0x46ff58, rd16(pair));
    wr16(0x46ff5a, rd16(pair + 2));
    aim_from(CORE, 0x88, 0x75);
    bool both = true;
    for (uint32_t i = 0; i < 2 && both; i++) {
        both = aimed(1);
        if (both) spawn_fan(rd16(0x46ff58 + 2 * i), 0x1f, 5, 0x20);
    }
    if (both) sound(0x44777b, 0);
    add16_at(CROSS_V + 6, -1);
}

static void core_step(void)
{
    static const core_ring k_rings[4] = {
        {RING_V, 8, 0xc, 2, 0x4a9a02, {0, 0x1e0}, 3, 0x3c0, 0xb4, {3, 4}, 0},
        {SPIRAL_V, 8, 0x18, 2, 0x4a9a18, {0x2f8, 0x848}, 1, 0, -0xa0, {4, 4}, 0x10},
        {STAR_V, 8, 0x18, 1, 0x4a9a2e, {0}, 5, 0x240, -0xa0, {4}, 0x10},
        {BURST_V, 0xc, 8, 1, 0x4a9a46, {0}, 10, 0x120, 0x64, {0}, 0x10},
    };
    if (!rd32(CORE)) return;
    wr32(CORE + 8, rd32(CORE + 8) + 1);
    health_stage(rd32(CORE), rd32(CORE + 4), CORE_STAGE);
    smoke(CORE, 0x4a99a8, 0x92, 0xc8a, 0xd8);
    add16_at(CORE_Y, rd16(G_ADVANCE));                   /* 0x431c9e */
    if (s16(CORE_Y) >= 0x47f4) {
        wr32(CORE, 0);
        wr32(CORE + 8, 0);
    }
    core_attacks();
    for (unsigned i = 0; i < 4; i++) core_rings(&k_rings[i]);
    core_spray();
    core_cross();
    const uint32_t state = flash(CORE_FLASH, CORE_STAGE + 2);   /* 0x432826 */
    sprite_draw(rd32(state + 0x4a99e4) + 0x58abbc + rd32(G_ARENA_BASE), screen_x(CORE_X), (uint16_t)(s16(CORE_Y) / 0x3c - 0x6b), 0x92, 0x6b);
}

/* ---- the step ------------------------------------------------------------------------------- */

/* 0x423e4e: the script's objects 4 (0x20 bytes from 0x52d0c8), animated
 * sprites that scroll with the level:
 *   +0 word in use, +2 x, +4 y, +6 dword frames before it appears
 *   +a dword position in its list of sprites (-1 starts again), +e the start,
 *   +12 the list, +16 the sprites, +1a width, +1c height
 *   +1e word 8 + the colour table's offset to blend with, or less: solid */
static void objects4_step(void)
{
    uint32_t e = 0x52d0a8;
    for (uint16_t n = rd16(0x4a9528); n; n--) {
        do e += 0x20; while (!rd16(e));
        add16_at(e + 4, rd16(G_ADVANCE));
        if (s16(e + 4) > 0x2ee0) {
            wr16(e, 0);
            add16_at(0x4a9528, -1);
            continue;
        }
        if (rd32(e + 6)) {
            wr32(e + 6, rd32(e + 6) - 1);
            continue;
        }
        uint32_t at = rd32(e + 0xa);
        while (rd32(at + rd32(e + 0x12)) == 0xffffffffu) at = rd32(e + 0xe);
        wr32(e + 0xa, at + 4);
        const uint32_t data = rd32(at + rd32(e + 0x12)) + rd32(e + 0x16) + rd32(G_ARENA_BASE), blend = rd16(e + 0x1e);
        const uint16_t x = screen_x(e + 2), y = (uint16_t)(s16(e + 4) / 0x3c);
        if (blend < 8) sprite_draw(data, x, y, rd16(e + 0x1a), rd16(e + 0x1c));
        else sprite_remap(blend - 8, data, x, y, rd16(e + 0x1a), rd16(e + 0x1c));
    }
}

/* FinalBoss_Step (0x43060a): the frame's step; and the shots against it. */
HAND_FN(43060a)
{
    const entry_regs saved = entry_regs_save();
    objects4_step();
    outer_step();
    turrets_step();
    dome_step();
    core_step();
    core_call(f_435a81, 0x430623u);
    entry_regs_restore(&saved);
    x86_ret();
}
