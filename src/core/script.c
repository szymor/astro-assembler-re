/*
 * The level script's interpreter (stage C, docs/plan.md), in plain C:
 * Script_Run (0x41f109), run by Level_Scroll (background.c) every 0x4b0 units
 * of the main scroll. It goes on from G_SCRIPT through the commands (words
 * with a high byte of 0xef and up; docs/formats.md, "Level scripts") to the
 * next stop: a word with the background layers that are on from here, what the
 * layers newly turned on need, and the groups of enemies and objects that
 * appear (waves.c). The word after them is the way to the next commands.
 */
#include "core.h"
#include "script.h"

#define G_SCRIPT        0x4b1f64u   /* dword: where it goes on */
#define G_SKIP_AHEAD    0x4b1f68u   /* word: frames left to fast-forward */
#define G_LAYERS        0x4b3ba0u   /* word: 2 layer B, 4 layer A, 8 decorations, 0x10 layer C */
#define G_SPEED_LIST_ON 0x4b3ba2u   /* word */
#define G_CALLBACK      0x46ffb0u   /* dword: the routine Core_CallShell calls */
#define DECO_COUNT      0x4a9ad0u   /* word */
#define DECO_LIST       0x4a9ad8u   /* dword, an arena offset */
#define DECO_TARGET     0x4a9adeu   /* words: how many to show, and how fast the number changes */
#define DECO_PERIOD     0x4a9ae0u

/* A background layer's fields: its map (an address in the arena), its tiles,
 * the list of its strips (two dwords; layer C has none), its speed, the speed
 * it goes to with the step and period of the change, and its scroll. */
typedef struct {
    uint16_t bit;
    uint32_t map, tiles, list, speed, target, step, period, scroll;
    uint32_t skip_ret, setup_ret;                       /* the calls' return addresses */
} script_layer;
static const script_layer k_layers[3] = {
    {4, 0x4b1f80, 0x4b1f74, 0x4b1f78, 0x4b1f94, 0x4b1f8c, 0x4b1f8e, 0x4b1f92, 0x4b1f88, 0x41f1fc, 0x41f026},
    {2, 0x4b1fb0, 0x4b1fa4, 0x4b1fa8, 0x4b1fc2, 0x4b1fba, 0x4b1fbc, 0x4b1fc0, 0x4b1fb8, 0x41f2b6, 0x41f084},
    {0x10, 0x4b1fcc, 0x4b1fc8, 0, 0x4b1fde, 0x4b1fd6, 0x4b1fd8, 0x4b1fdc, 0x4b1fd4, 0x41f350, 0x41f0cc},
};

/* F5: the layer alone, fast-forwarded by the operand's frames at the
 * operand's speed (a strip of map is brought in unseen); then everything but
 * its map is as before. */
static void skip_ahead(const script_layer *l, unsigned i, uint32_t at)
{
    wr16(G_SKIP_AHEAD, rd16(at));
    const uint16_t layers = rd16(G_LAYERS), speed = rd16(l->speed), target = rd16(l->target);
    const uint32_t tiles = rd32(l->tiles), list0 = l->list ? rd32(l->list) : 0, list1 = l->list ? rd32(l->list + 4) : 0;
    if (rd32(at + 4)) wr32(l->map, rd32(at + 4) + rd32(G_ARENA_BASE));
    if (rd32(at + 8)) wr32(l->tiles, rd32(at + 8));
    const uint32_t list = rd32(at + 0xc);
    if (l->list && (i == 0 ? !(list & 0x80000000u) : list != 0)) {  /* layer A: -1 keeps it, B: 0 */
        wr32(l->list + 4, list);
        wr32(l->list, rd32(at + 0x10));
    }
    wr16(G_LAYERS, l->bit);
    wr16(l->speed, rd16(at + 2));
    wr16(l->target, rd16(at + 2));
    WR_REG(R_EBP, 4, at);
    core_call(f_41f0d0, l->skip_ret);
    if (l->list) {
        wr32(l->list + 4, list1);
        wr32(l->list, list0);
    }
    wr32(l->tiles, tiles);
    wr16(l->target, target);
    wr16(l->speed, speed);
    wr16(G_LAYERS, layers);
}

/* A layer's set-up (0x41efcc, 0x41f02a, 0x41f088): F7, and a stop that turns
 * the layer on. 0 (for layer A's and B's strips: -1) keeps a field; a routine
 * may follow (0x41f0e1 is the only one the game uses). Returns the position
 * after the operands (the routine's EBP, as in the original). */
static uint32_t set_up_layer(const script_layer *l, uint32_t at)
{
    if (rd32(at)) wr32(l->map, rd32(at) + rd32(G_ARENA_BASE));
    if (rd32(at + 4)) wr32(l->tiles, rd32(at + 4));
    if (l->list && !(rd32(at + 8) & 0x80000000u)) {
        wr32(l->list + 4, rd32(at + 8));
        wr32(l->list, rd32(at + 0xc));
    }
    wr16(l->target, rd16(at + 0x14));
    wr16(l->speed, rd16(at + 0x14));
    wr16(l->scroll, 0);
    const uint32_t routine = rd32(at + 0x10);
    if (routine) {
        WR_REG(R_EDX, 4, routine);
        WR_REG(R_EBP, 4, at);
        core_callind(routine, l->setup_ret);
        at = EBP;
    }
    return at + 0x16;
}

/* The decorations all back at their start, x jittered by the random seed. */
static void restart_decorations(uint32_t at)
{
    uint32_t e = rd32(DECO_LIST) + rd32(G_ARENA_BASE);
    const uint8_t jitter = rd16(G_RANDOM_SEED) & 0x3f;
    uint16_t n = rd16(DECO_COUNT);
    do {
        wr32(e + 0x10, rd32(e + 0xc));
        wr8(e + 0x11, rd8(e + 0x11) ^ jitter);
        e += 0x14;
    } while (--n);
    wr16(DECO_TARGET, rd16(at));
    wr16(DECO_PERIOD, rd16(at + 2));
}

/* FC: a text for a while: the message, the positions and the style of the
 * text routine (0x4161ab) in the shared scratch block. */
static void show_text(uint32_t at)
{
    for (uint32_t i = 0; i < 6; i++) wr32(0x46ff5cu + 4 * i, rd32(at + 8 + 4 * i));
    for (uint32_t i = 0; i < 6; i++) wr32(0x46ff74u + 4 * i, rd32(at + 0x24 + 4 * i));
    wr16(0x46ff40u, rd16(at + 0x20));
    wr16(0x46ff42u, rd16(at + 0x22));
    wr16(0x46ff44u, rd16(at + 0x3c));
    wr16(0x46ff46u, rd16(at + 0x3e));
    wr32(0x46ff8cu, rd32(at + 0x40));
    wr32(0x46ff90u, rd32(at + 0x44));
    WR_REG(R_ESI, 4, rd32(at));
    WR_REG(R_EDI, 4, rd32(at + 4));
    core_call(f_4161ab, 0x41f52fu);
}

/* FB: the palette (0x4be944), the four arena tables of the level's colours
 * (Core_StoreFrameConstants) and the colour cycling's frames (0x4bcb10); 0
 * keeps each. */
static void set_tables(uint32_t at)
{
    if (rd32(at)) wr32(0x4be944u, rd32(at));
    if (rd32(at + 4)) {
        const uint32_t arena = rd32(G_ARENA_BASE);
        WR_REG(R_EAX, 4, rd32(at + 4) + arena);
        WR_REG(R_EBX, 4, rd32(at + 8) + arena);
        WR_REG(R_ECX, 4, rd32(at + 0xc) + arena);
        WR_REG(R_EDX, 4, rd32(at + 0x10) + arena);
        core_call(f_409658, 0x41f576u);
    }
    if (rd32(at + 0x14)) wr32(0x4bcb10u, rd32(at + 0x14));
}

/* F1: a routine of the game with four register arguments, unless the level is
 * being rushed. (The scripts use it for sounds.) */
static uint32_t call_routine(uint32_t at)
{
    if (rd16(G_SPEED_LIST_ON)) return at + 0x14;
    const uint32_t routine = rd32(at + 0x10);
    wr32(G_CALLBACK, routine);
    WR_REG(R_EAX, 4, rd32(at));
    WR_REG(R_ECX, 4, rd32(at + 4));
    WR_REG(R_EDX, 4, rd32(at + 8));
    WR_REG(R_EBX, 4, rd32(at + 0xc));
    WR_REG(R_EBP, 4, at);
    core_callind(routine, 0x41f6a2u);
    return EBP + 0x14;
}

static void shell_call(uint32_t callback, uint32_t ret)
{
    wr32(G_CALLBACK, callback);
    core_call(f_408cb5, ret);
}

/* One command, its operands at *at; false (and nothing done) for a word that
 * is not one. F5, F7, FE and FF name a layer in their low byte, which has to
 * be 0 to 2. */
static bool command(uint16_t op, uint32_t *at)
{
    const uint32_t s = *at;
    const uint8_t low = (uint8_t)op;
    switch (op >> 8) {
    case 0xfa:                                          /* the level's end, unless it is over already */
        if (!rd16(0x470048u)) wr16(0x47004au, 1);
        return true;
    case 0xef:
        wr16(0x47004au, 0x1f3);
        return true;
    case 0xf8: {                                        /* a jump, but for one time in `low` */
        const uint16_t r = core_random();
        if (!low) rt_divide_error();
        *at = r % low ? rd32(s) : s + 4;
        return true;
    }
    case 0xf5:
        if (low > 2) return false;
        skip_ahead(&k_layers[low], low, s);
        *at = s + 0x14;
        return true;
    case 0xff:                                          /* a layer's speed, at once */
        if (low > 2) return false;
        wr16(k_layers[low].speed, rd16(s));
        wr16(k_layers[low].target, rd16(s));
        *at = s + 2;
        return true;
    case 0xfe:                                          /* and little by little */
        if (low > 2) return false;
        wr16(k_layers[low].target, rd16(s));
        wr16(k_layers[low].step, rd16(s + 2));
        wr16(k_layers[low].step + 2, rd16(s + 2));
        wr16(k_layers[low].period, rd16(s + 4));
        *at = s + 6;
        return true;
    case 0xfd:                                          /* the number of decorations */
        wr16(DECO_TARGET, (uint16_t)(int8_t)low);
        wr16(DECO_PERIOD, rd16(s));
        *at = s + 2;
        return true;
    case 0xfc:
        show_text(s);
        *at = s + 0x48;
        return true;
    case 0xfb:
        set_tables(s);
        *at = s + 0x18;
        return true;
    case 0xf9:                                          /* a palette fade, unless one is running */
        if (!rd16(0x4be94cu)) {
            WR_REG(R_ECX, 2, rd16(s));
            WR_REG(R_EDI, 4, rd32(s + 2));
            core_call(f_4135ba, 0x41f5a6u);
        }
        *at = s + 6;
        return true;
    case 0xf7:
        if (low > 2) return false;
        *at = set_up_layer(&k_layers[low], s);
        return true;
    case 0xf6:                                          /* a sound cue, or the two at 0x4ba90c */
        if (!low) {
            cue_add(rd32(s), 0);
            *at = s + 4;
        } else {
            wr32(0x4ba90cu, rd32(s));
            wr32(0x4ba910u, rd32(s + 4));
            *at = s + 8;
        }
        return true;
    case 0xf4:                                          /* the enemies' bullet speeds: least, most */
        wr16(0x470ff4u, rd16(s));
        wr16(0x470ff6u, rd16(s + 2));
        *at = s + 4;
        return true;
    case 0xf3:                                          /* CD track */
        wr16(0x556b2cu, rd16(s));
        shell_call(0x401145u, 0x41f658u);
        *at = s + 2;
        return true;
    case 0xf2:                                          /* CD stop */
        shell_call(0x401104u, 0x41f674u);
        return true;
    case 0xf1:
        *at = call_routine(s);
        return true;
    case 0xf0:                                          /* a CD volume fade: percent, frames */
        WR_REG(R_EAX, 4, rd32(s));
        WR_REG(R_EBX, 4, rd32(s + 4));
        core_call(f_44703d, 0x41f6bau);
        *at = s + 8;
        return true;
    default:
        return false;
    }
}

/* A stop (0x41f6c2): `layers` is its first word. */
static uint32_t stop(uint16_t layers, uint32_t at)
{
    const uint16_t on = (uint16_t)((rd16(G_LAYERS) ^ layers) & layers);     /* newly turned on */
    if (on & 0x10) at = set_up_layer(&k_layers[2], at);
    if (on & 2) at = set_up_layer(&k_layers[1], at);
    if (on & 4) at = set_up_layer(&k_layers[0], at);
    if (on & 8) {
        restart_decorations(at);
        at += 4;
    }
    wr16(G_LAYERS, layers);
    at = spawn_groups(at);
    return at + (uint32_t)(int16_t)rd16(at);
}

HAND_FN(41f109)
{
    if (!rd16(G_SKIP_AHEAD)) {                          /* (running it: skip_ahead) */
        const entry_regs saved = entry_regs_save();
        uint32_t at = rd32(G_SCRIPT);
        uint16_t op;
        do {
            op = rd16(at);
            at += 2;
        } while (command(op, &at));
        wr32(G_SCRIPT, stop(op, at));
        entry_regs_restore(&saved);
    }
    x86_ret();
}
