/*
 * The level script's moving objects (stage C, docs/plan.md), in plain C.
 * Script_Run adds them (its slot finder is 0x414007): sprites that travel in a
 * straight line to a target point, animate as they go and destroy what they
 * touch. Their step, 0x413f32 (HAND_STATE in replaced.h), is one of the
 * frame's steps in Core_RunLevel:
 *
 *   0x413f42  each one moves, animates and is drawn; at its target it goes
 *   0x4140b8  each one against the players and the enemies: its outline (a
 *             polygon whose edges Core_Cross4 tests against the other's box)
 *             or, boxed ones, its box; a player is hit (0x433bd3, 8 energy),
 *             an enemy takes 0x4000 damage for nobody's score (0x46fff8)
 *   0x435c2e  each boxed one against the other objects' lists (0x435cd4,
 *             shared with the beams and still register-level)
 *
 * The record, 0x46 bytes from 0x51bfa2 (the first one unused), 100 of them,
 * the count at 0x4aa27c:
 *   +0x00 dword  frames lived (0: free)       +0x2c dword  frames per animation step
 *   +0x04 dword  x (1/0x8000 px)              +0x30 dword  animation step (bytes)
 *   +0x08 dword  y (1/0x10000 px)             +0x34 dword  width
 *   +0x0c dword  x step                       +0x38 dword  height
 *   +0x10 dword  y step                       +0x3c dword  target x
 *   +0x14 dword  frame (byte offset)          +0x40 dword  target y
 *   +0x18 dword  last frame                   +0x44 word   boxed (else outlined)
 *   +0x1c dword  sprite data offset (in the arena)
 *   +0x20 dword  sprites' frame table
 *   +0x24 dword  outlines' frame table, or (boxed) words: box x, y from the position
 *   +0x28 dword  outline data offset, or (boxed) words: box width, height
 *
 * The register-level callees read: the hitboxes EDI (some the flags of the
 * scan's CMP), Core_Cross4 EAX EBX EBP EDI, the enemies' hit routines AX and
 * EDI, the player's hit DL CX and EBP's upper half, 0x435cd4 ESI (its handlers
 * EAX's upper half): those are set as the original sets them. The entry
 * leaves the registers as it found them.
 */
#include "core.h"
#include "render.h"

#define G_MOVERS        0x4aa27cu   /* word: live records */
#define MOVER0          0x51bfa2u   /* the records start one size later */
#define MOVER_SIZE      0x46u

#define G_OUTLINE       0x46ff84u   /* dword: the outline being tested (count word, then x, y words) */
#define G_OUTLINE_X     0x46ff88u   /* dwords: the object's position on screen (half pixels across) */
#define G_OUTLINE_Y     0x46ff8cu
#define G_OUTLINE_FIRST 0x46ff90u   /* dword: its first point */
#define G_LOOP_LEFT     0x46ffa4u   /* word: points (or records) still to go */
#define G_MOVER_L       0x46ff54u   /* words: a boxed object's box: left, top, right, bottom */
#define G_MOVER_T       0x46ff56u
#define G_MOVER_R       0x46ff58u
#define G_MOVER_B       0x46ff5au
#define G_BOX_L         0x470888u   /* words: the other's box: left, right, top, bottom */
#define G_BOX_R         0x47088au
#define G_BOX_T         0x47088cu
#define G_BOX_B         0x47088eu
#define G_BOX_OFFSETS   0x470890u   /* words: the player's box from its position: x, y, width, height */
#define G_HIT           0x46ffbcu   /* dword: the hit handler (its address in the original) */
#define G_HIT_RECORD    0x46ff7cu   /* dword: the enemy record being tested */
#define G_SHOT_OWNER    0x46ff80u   /* dword: the player hit (0 or 4) */
#define G_SCORE_AT      0x46ffe8u   /* dword: whose score a kill adds to */
#define NOBODYS_SCORE   0x46fff8u
#define P1_FLASHING     0x4700a8u   /* word: frames of flashing after a hit */

static void set16(unsigned r, uint32_t v) { WR_REG(r, 2, v & 0xffff); }
static void set32(unsigned r, uint32_t v) { WR_REG(r, 4, v); }
static uint32_t sxw(uint32_t va) { return (uint32_t)(int32_t)(int16_t)rd16(va); }

/* The position on screen: x in half pixels less the scroll, halved (16-bit
 * arithmetic, as DX), and y. EDX and EBX as the original leaves them. */
static uint16_t screen_x(uint32_t m, uint32_t *edx)
{
    *edx = sar32(rd32(m + 4) + 0x8000u, 15);
    const uint16_t dx = (uint16_t)((int16_t)(uint16_t)(*edx - rd16(G_SCROLL_X)) >> 1);
    *edx = (*edx & 0xffff0000u) | dx;
    return dx;
}
static uint32_t screen_y(uint32_t m) { return sar32(rd32(m + 8) + 0x8000u, 16); }

/* ---- 0x413f42: move, animate, draw ----------------------------------------------------- */

static void movers_step(void)
{
    uint16_t left = rd16(G_MOVERS);
    if (!left) return;
    uint32_t m = MOVER0, eax = EAX;
    do {
        do m += MOVER_SIZE; while (!rd32(m));
        wr32(m, rd32(m) + 1);
        uint32_t x = rd32(m + 4), y = rd32(m + 8);
        eax = x;
        if (x == rd32(m + 0x3c) && y == rd32(m + 0x40)) {          /* arrived */
            wr32(m, 0);
            wr16(G_MOVERS, (uint16_t)(rd16(G_MOVERS) - 1));
            continue;
        }
        x += rd32(m + 0xc);
        y += rd32(m + 0x10);
        wr32(m + 4, x);
        wr32(m + 8, y);
        const uint32_t period = rd32(m + 0x2c);
        if (!period) rt_divide_error();
        eax = rd32(m) / period;
        if (rd32(m) % period == 0) {                                /* the next frame, wrapping both ways */
            const uint32_t last = rd32(m + 0x18);
            eax = rd32(m + 0x14) + rd32(m + 0x30);
            if (eax & 0x80000000u) eax = last;
            if (eax > last) eax = 0;
            wr32(m + 0x14, eax);
        }
        uint32_t edx;
        const uint32_t data = rd32(rd32(m + 0x14) + rd32(m + 0x20)) + rd32(m + 0x1c) + rd32(G_ARENA_BASE);
        sprite_draw(data, screen_x(m, &edx), (uint16_t)screen_y(m), (uint16_t)rd32(m + 0x34), (uint16_t)rd32(m + 0x38));
    } while (--left);
    set32(R_EAX, eax);
}

/* ---- 0x4140b8: against the players and the enemies --------------------------------------- */

/* The hit handlers (0x414754.., their addresses go to 0x46ffbc). */
typedef struct {
    uint32_t addr;
    rt_func hit;           /* the enemy's hit routine; NULL: player `player` */
    uint32_t hit_at;       /* its CALL */
    unsigned player;
} handler;

static void run_handler(const handler *h)
{
    if (!h->hit) {
        WR_REG(R_EDX, 1, 8);
        set16(R_ECX, 0x10);
        wr32(G_SHOT_OWNER, h->player ? 4 : 0);
        (void)hit_player();
        return;
    }
    set32(R_EDI, rd32(G_HIT_RECORD));
    set16(R_EAX, 0x4000);
    wr32(G_SCORE_AT, NOBODYS_SCORE);
    core_call(h->hit, h->hit_at + 5);
}

/* 0x414697: the object m against the box at 0x470888; on a hit the handler. */
static void collide(uint32_t m, const handler *h)
{
    const uint32_t ebp = EBP, edi = EDI, esi = ESI;
    set32(R_EBP, m);
    if (rd16(m + 0x44)) {                                           /* boxed: box against box */
        if (!((int16_t)rd16(G_BOX_L) > (int16_t)rd16(G_MOVER_R) || (int16_t)rd16(G_BOX_R) < (int16_t)rd16(G_MOVER_L)
              || (int16_t)rd16(G_BOX_T) > (int16_t)rd16(G_MOVER_B) || (int16_t)rd16(G_BOX_B) < (int16_t)rd16(G_MOVER_T))) {
            set16(R_ECX, rd16(G_BOX_L));
            set16(R_EDX, rd16(G_BOX_R));
            set16(R_EAX, rd16(G_BOX_T));
            set16(R_EBX, rd16(G_BOX_B));
            run_handler(h);
        } else {
            set16(R_ECX, rd16(G_BOX_L));
            set16(R_EDX, rd16(G_BOX_R));
            set16(R_EAX, rd16(G_BOX_T));
            set16(R_EBX, rd16(G_BOX_B));
        }
        set32(R_ESI, esi);
        set32(R_EDI, edi);
        set32(R_EBP, ebp);
        return;
    }
    /* outlined: every edge, from the outline's points, must cross the box */
    uint32_t p = rd32(G_OUTLINE);
    set16(R_EAX, rd16(p));
    wr16(G_LOOP_LEFT, rd16(p));
    p += 2;
    wr32(G_OUTLINE_FIRST, p);
    for (;;) {
        set32(R_EAX, sxw(p) + rd32(G_OUTLINE_X));
        set32(R_EBX, sxw(p + 2) + rd32(G_OUTLINE_Y));
        p += 4;
        if (rd16(G_LOOP_LEFT) == 1) p = rd32(G_OUTLINE_FIRST);     /* the last edge closes the outline */
        set32(R_ESI, p);
        set32(R_EBP, sxw(p) + rd32(G_OUTLINE_X));
        set32(R_EDI, sxw(p + 2) + rd32(G_OUTLINE_Y));
        core_call(f_433acd, 0x4146f2u);
        if (flag(R_ZF)) break;                                      /* an edge that misses */
        wr16(G_LOOP_LEFT, dec16(rd16(G_LOOP_LEFT)));
        if (rd16(G_LOOP_LEFT)) continue;
        run_handler(h);
        break;
    }
    set32(R_ESI, p);
    set32(R_EDI, edi);
    set32(R_EBP, ebp);
}

/* A player's box from its position (halved), unless it is invulnerable or flashing. */
static void against_player(uint32_t m, unsigned p, const handler *h)
{
    const uint32_t f = PLAYER_STRIDE * p;
    if (!(rd32(G_PLAYER_MASK) & (1u << p)) || rd16(P1_INVULNERABLE + f) || rd16(P1_FLASHING + f)) return;
    uint16_t ax = (uint16_t)(rd16(P1_X + f) + rd16(G_BOX_OFFSETS));
    wr16(G_BOX_L, ax);
    ax = (uint16_t)(ax + rd16(G_BOX_OFFSETS + 4));
    wr16(G_BOX_R, ax);
    ax = (uint16_t)(rd16(P1_Y + f) + rd16(G_BOX_OFFSETS + 2));
    wr16(G_BOX_T, ax);
    ax = (uint16_t)(ax + rd16(G_BOX_OFFSETS + 6));
    wr16(G_BOX_B, ax);
    set16(R_EAX, ax);
    for (uint32_t b = G_BOX_L; b <= G_BOX_B; b += 2) wr16(b, (uint16_t)((int16_t)rd16(b) >> 1));
    wr32(G_HIT, h->addr);
    collide(m, h);
}

/* An enemy list, in the order the collision routines take them. */
typedef struct {
    uint32_t count, base, stride, skip;      /* skip: a word that, set, leaves the record out */
    rt_func box;
    uint32_t box_at;
    handler h;
} enemy_list;

static const enemy_list k_lists[] = {
    {0x4711e8, 0x527530, 0x38, 0, f_4342e0, 0x4142a9, {0x414780, f_438c23, 0x414794, 0}},
    {0x494010, 0x5289be, 0x42, 0, f_43435e, 0x41430c, {0x41479a, f_439bb9, 0x4147ae, 0}},
    {0x494560, 0x528fb2, 0x3e, 0x14, f_43438b, 0x414376, {0x4147b4, f_439ffe, 0x4147c8, 0}},
    {0x495db4, 0x52a27e, 0x4e, 0, f_43457c, 0x4143d9, {0x4147ce, f_43fa51, 0x4147e2, 0}},
    {0x49512c, 0x529542, 0xbe, 0, f_4343d4, 0x41443f, {0x4147e8, f_43ba76, 0x4147fc, 0}},
    {0x495588, 0x529842, 0xb6, 0, f_434429, 0x4144a5, {0x414802, f_43c54c, 0x414816, 0}},
    {0x495bb8, 0x529fa0, 0x74, 0, f_4343f9, 0x414508, {0x41481c, f_43c0b3, 0x414830, 0}},
    {0x47125a, 0x527816, 0x9a, 6, f_43430a, 0x414575, {0x414836, f_439024, 0x41484a, 0}},
    {0x479608, 0x527d88, 0x98, 6, f_434338, 0x4145e2, {0x414850, f_439421, 0x414864, 0}},
    {0x496090, 0x52a70e, 0x52, 0, f_4345a6, 0x414645, {0x41486a, f_43fdf2, 0x41487e, 0}},
};
static const handler k_player[2] = {{0x414754, NULL, 0, 0}, {0x41476a, NULL, 0, 1}};

static void against_enemies(uint32_t m, const enemy_list *k)
{
    uint16_t left = rd16(k->count);
    set16(R_ECX, left);
    if (!left) return;
    uint32_t e = k->base;
    do {
        set16(R_ECX, left);
        do e += k->stride; while (!rd16(e));
        cmp16(rd16(e), 0);                                          /* the flags the hitboxes may read */
        if (k->skip) {
            cmp16(rd16(e + k->skip), 0);
            if (rd16(e + k->skip)) continue;
        }
        set32(R_EDI, e);
        core_call(k->box, k->box_at + 5);
        const uint16_t l = (uint16_t)((int16_t)RD_REG(R_ECX, 2) >> 1), r = (uint16_t)((int16_t)RD_REG(R_EDX, 2) >> 1),
                       t = (uint16_t)((int16_t)RD_REG(R_EAX, 2) >> 1), b = (uint16_t)((int16_t)RD_REG(R_EBX, 2) >> 1);
        set16(R_ECX, l);
        set16(R_EDX, r);
        set16(R_EAX, t);
        set16(R_EBX, b);
        wr16(G_BOX_L, l);
        wr16(G_BOX_R, r);
        wr16(G_BOX_T, t);
        wr16(G_BOX_B, b);
        wr32(G_HIT_RECORD, e);
        wr32(G_HIT, k->h.addr);
        collide(m, &k->h);
    } while (--left);
    set16(R_ECX, 0);
}

static void movers_collide(void)
{
    uint16_t left = rd16(G_MOVERS);
    if (!left) return;
    uint32_t m = MOVER0;
    do {
        do m += MOVER_SIZE; while (!rd32(m));
        set32(R_EBP, m);
        uint32_t edx;
        const uint16_t x = screen_x(m, &edx);
        const uint32_t y = screen_y(m);
        if (!rd16(m + 0x44)) {                                      /* its outline for this frame */
            const uint32_t at = rd32(rd32(m + 0x14) + rd32(m + 0x24)) + rd32(m + 0x28) + rd32(G_ARENA_BASE);
            set32(R_ESI, at);
            wr32(G_OUTLINE, at);
            edx = (uint32_t)(int32_t)(int16_t)x;
            wr32(G_OUTLINE_X, edx);
            wr32(G_OUTLINE_Y, y);
            set32(R_EBX, y);
        } else {                                                    /* its box */
            uint16_t dx = (uint16_t)(x + rd16(m + 0x24)), bx = (uint16_t)(y + rd16(m + 0x26));
            wr16(G_MOVER_L, dx);
            wr16(G_MOVER_T, bx);
            dx = (uint16_t)(dx + rd16(m + 0x28));
            bx = (uint16_t)(bx + rd16(m + 0x2a));
            wr16(G_MOVER_R, dx);
            wr16(G_MOVER_B, bx);
            edx = (edx & 0xffff0000u) | dx;
            set32(R_EBX, (y & 0xffff0000u) | bx);
        }
        set32(R_EDX, edx);
        against_player(m, 0, &k_player[0]);
        against_player(m, 1, &k_player[1]);
        for (unsigned i = 0; i < sizeof k_lists / sizeof k_lists[0]; i++) against_enemies(m, &k_lists[i]);
    } while (--left);
}

/* ---- 0x435c2e: boxed ones against the other objects ------------------------------------- */

static void movers_scan(void)
{
    const uint16_t n = rd16(G_MOVERS);
    set16(R_EAX, n);
    if (!n) return;
    wr16(G_LOOP_LEFT, n);
    set32(R_ESI, 0x470d94);                                         /* the handlers, one per list */
    uint32_t m = MOVER0;
    do {
        do m += MOVER_SIZE; while (!rd16(m));                       /* (its low word only) */
        set16(R_EAX, rd16(m));
        if (!rd16(m + 0x44)) continue;
        uint32_t edx;
        uint16_t l = screen_x(m, &edx), t = (uint16_t)screen_y(m);
        l = (uint16_t)(l + rd16(m + 0x24));
        t = (uint16_t)(t + rd16(m + 0x26));
        const uint16_t r = (uint16_t)(l + rd16(m + 0x28)), b = (uint16_t)(t + rd16(m + 0x2a));
        wr16(G_BOX_L, (uint16_t)(l + l));
        wr16(G_BOX_T, (uint16_t)(t + t));
        wr16(G_BOX_R, (uint16_t)(r + r));
        wr16(G_BOX_B, (uint16_t)(b + b));
        set16(R_EAX, (uint16_t)(l + l));
        set16(R_ECX, (uint16_t)(t + t));
        set32(R_EDX, (edx & 0xffff0000u) | (uint16_t)(r + r));
        set32(R_EBX, (screen_y(m) & 0xffff0000u) | (uint16_t)(b + b));
        set32(R_EDI, m);
        core_call(f_435cd4, 0x435cc4u);
        if (!flag(R_ZF)) return;                                    /* the objects are all gone */
        m = EDI;                                                    /* (as the handlers leave it) */
    } while ((wr16(G_LOOP_LEFT, dec16(rd16(G_LOOP_LEFT))), rd16(G_LOOP_LEFT)));
}

/* 0x413f32: the moving objects' frame step. */
HAND_FN(413f32)
{
    const entry_regs saved = entry_regs_save();
    movers_step();
    movers_collide();
    movers_scan();
    entry_regs_restore(&saved);
    x86_ret();
}
