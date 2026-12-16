/*
 * What explosions are made of (stage C, docs/plan.md), in plain C; see
 * effects.h. The original sets every record up in line, wherever something
 * explodes, and has one routine per burst (0x440067..0x441a86) that writes the
 * burst's pictures to 0x4accec.. and its spread to 0x4acce0 / 0x4acce4 before
 * the shared 0x41c05a runs its script.
 */
#include "core.h"
#include "effects.h"

#define G_PIECES_1      0x4accceu   /* word: pieces in layers 0 and 1 */
#define G_PIECES_2      0x4accd0u   /* word: the same, layer 2 */
#define G_PUFFS_1       0x4acab0u   /* words: smoke, the same */
#define G_PUFFS_2       0x4acab2u
#define G_RINGS_1       0x4acb64u   /* words: rings */
#define G_RINGS_2       0x4acb66u
#define G_DEBRIS_1      0x4ab678u   /* words: debris */
#define G_DEBRIS_2      0x4ab67au
#define G_SPREAD_X      0x4acce0u   /* dwords: a burst's spread */
#define G_SPREAD_Y      0x4acce4u
#define G_BURST_KIND    0x4acce8u   /* 4 bytes: its pieces' +0xd..+0x10 (the last: the layer) */
#define G_BURST_TABLE   0x4accecu   /* its pictures: frame list, width, height (words), sound cue */
#define SINES           0x1f4f74u   /* arena: (sine, cosine) words, 0x2d0 to the turn */
#define SMOKE_TABLE     0x207724u

static void count(uint32_t at1, uint32_t at2, unsigned layer)
{
    const uint32_t at = layer == 2 ? at2 : at1;
    wr16(at, (uint16_t)(rd16(at) + 1));
}

bool piece(uint32_t frames, uint16_t wait, uint16_t x, uint16_t y, const piece_kind *k)
{
    const uint32_t s = free_slot200();
    if (!s) return false;
    wr32(s, frames);
    wr16(s + 4, wait);
    wr16(s + 6, x);
    wr16(s + 8, y);
    wr16(s + 0xa, k->w);
    wr16(s + 0x12, k->h);
    wr8(s + 0xc, 0);
    wr8(s + 0xd, k->d);
    wr8(s + 0xe, k->e);
    wr8(s + 0xf, k->f);
    wr8(s + 0x10, k->layer);
    wr8(s + 0x11, k->last);
    count(G_PIECES_1, G_PIECES_2, k->layer);
    return true;
}

bool puff(uint16_t x, uint16_t y, const puff_kind *k)
{
    const uint32_t s = free_slot30();
    if (!s) return false;
    wr16(s, k->life);
    wr16(s + 2, x);
    wr16(s + 4, y);
    wr32(s + 6, SMOKE_TABLE + rd32(G_ARENA_BASE));
    wr16(s + 0xa, k->n);
    wr8(s + 0xc, k->layer);
    wr8(s + 0xd, 0);
    wr8(s + 0xe, k->e);
    wr8(s + 0xf, k->f);
    count(G_PUFFS_1, G_PUFFS_2, k->layer);
    fill_random_flags(s, k->flags);
    return true;
}

bool ring(uint32_t table, uint16_t n, uint16_t x, uint16_t y, uint16_t layer, uint16_t wait)
{
    const uint32_t s = free_slot10();
    if (!s) return false;
    wr16(s, 0x58);
    wr16(s + 2, x);
    wr16(s + 4, y);
    wr32(s + 6, table + rd32(G_ARENA_BASE));
    wr16(s + 0xa, n);
    wr16(s + 0xc, layer);
    wr16(s + 0xe, wait);
    count(G_RINGS_1, G_RINGS_2, layer);
    fill_random_pairs(s);
    return true;
}

const debris_kind
    k_debris_small  = {0x1e, 0, {0x3c00, 0x3c00, 0x3ac, 0x7800, 0x2ee, 0x355}, 2, 0x4ab8e8},
    k_debris_medium = {0x1e, 0, {0x4000, 0x4000, 0x3ac, 0x7800, 0x2ee, 0x355}, 2, 0x4ab8e8},
    k_debris_large  = {0x1e, 0, {0x4000, 0x4000, 0x3c0, 0xa000, 0x3e8, 0x355}, 2, 0x4ab8e8},
    k_debris_wide   = {0x1e, 0, {0x5000, 0x2000, 0x400, 0xf000, 0x708, 0x355}, 1, 0x4ab728},
    k_debris_boss   = {0x14, 2, {0xc800, 0x2800, 0x3e8, 0x1b800, 0x1518, 0x355}, 1, 0x4ab728},
    k_debris_final  = {0x1e, 0x1e, {0x4000, 0x4000, 0x3ac, 0x7800, 0x2ee, 0x355}, 2, 0x4ab8e8};

bool debris(uint16_t x, uint16_t y, uint16_t layer, const debris_kind *k)
{
    const uint32_t s = free_slot25();
    if (!s) return false;
    wr16(s, k->n);
    wr16(s + 2, x);
    wr16(s + 4, y);
    for (unsigned i = 0; i < 6; i++) wr32(s + 6 + 4 * i, k->v[i]);
    wr16(s + 0x1e, 0);
    wr16(s + 0x20, k->pieces);
    wr16(s + 0x22, 8);
    wr32(s + 0x24, k->pictures);
    wr16(s + 0x28, layer);
    wr16(s + 0x2a, k->after);
    count(G_DEBRIS_1, G_DEBRIS_2, layer);
    return true;
}

/* ---- the bursts --------------------------------------------------------------------- */

void burst_at(uint16_t x, uint16_t y)
{
    wr16(G_AT_X, x);
    wr16(G_AT_Y, y);
}
void burst_at_fine(uint16_t fx, uint16_t fy)
{
    wr16(G_AT_FX, fx);
    wr16(G_AT_FY, fy);
}
void burst_layer(uint8_t layer)
{
    wr8(G_BURST_KIND, 1);
    wr8(G_BURST_KIND + 1, 1);
    wr8(G_BURST_KIND + 2, 1);
    wr8(G_BURST_KIND + 3, layer);
}

/* 0x41c05a: a burst's script, (picture, distance) word pairs: none for 0, the
 * end below it. The pair's place is the frame its piece starts. */
static void burst_run(uint32_t script)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    for (uint32_t n = 0;; n++, script += 4) {
        const int16_t picture = (int16_t)rd16(script);
        if (!picture) continue;
        if (picture < 0) return;
        const uint32_t s = free_slot200();
        if (!s) continue;
        wr32(s + 0xd, rd32(G_BURST_KIND));
        const uint32_t t = G_BURST_TABLE + 0xcu * ((uint32_t)picture - 1);
        const uint32_t angle = arena + SINES + 4u * (core_random() % 0x2d0u);
        uint32_t dy = (uint32_t)(int32_t)(int16_t)rd16(angle) * rd32(G_SPREAD_Y);
        uint32_t dx = (uint32_t)(int32_t)(int16_t)rd16(angle + 2) * rd32(G_SPREAD_X);
        const uint16_t range = rd16(script + 2);
        if (!range) rt_divide_error();
        const uint32_t distance = (uint32_t)(core_random() % range);
        dx = (uint32_t)((int32_t)(dx * distance) >> 20);
        dy = (uint32_t)((int32_t)(dy * distance) >> 20);
        const uint16_t y = (uint16_t)((dy + rd16(G_AT_Y) - rd16(t + 6)) * 0x1e);
        uint16_t x = (uint16_t)(dx + rd16(G_AT_X) - rd16(t + 4));
        const uint8_t layer = rd8(s + 0x10);
        if (!layer) x = (uint16_t)((int16_t)x >> 1);
        wr16(s + 6, x);
        wr16(s + 8, y);
        wr32(s, rd32(t));
        wr16(s + 4, (uint16_t)n);
        wr16(s + 0xa, rd16(t + 4));
        wr16(s + 0x12, rd16(t + 6));
        wr8(s + 0xc, 0);
        wr8(s + 0x11, 0x10);
        count(G_PIECES_1, G_PIECES_2, layer);
        if (rd32(t + 8)) cue_add(rd32(t + 8), n);
    }
}

/* The bursts' pictures: their sizes (S, M, L) and frame lists. */
static const struct {
    uint16_t spread_x, spread_y;
    uint32_t script;
    const char *sizes;
    uint16_t cued;              /* bits: those that make a sound */
    uint32_t frames[20];
} k_bursts[BURSTS] = {
    [BURST_SMALL] = {0x18, 0x14, 0x4ad344, "SSSSSSSSSSSSS", 0,
        {0x4ae7bc, 0x4ae84c, 0x4ae8d4, 0x4ae954, 0x4ae9c4, 0x4aea50, 0x4aeae0, 0x4aeb58, 0x4aebd0, 0x4aec90, 0x4aed1c, 0x4af570, 0x4af6f8}},
    [BURST_SMALL2] = {0x1a, 0x16, 0x4ad382, "SSSSSSSSSSSSS", 0,
        {0x4ae7bc, 0x4ae84c, 0x4ae8d4, 0x4ae954, 0x4ae9c4, 0x4aea50, 0x4aeae0, 0x4aeb58, 0x4aebd0, 0x4aec90, 0x4aed1c, 0x4af570, 0x4af6f8}},
    [BURST_MEDIUM] = {0x1e, 0x19, 0x4ad3c0, "SSSSSSSSSSSSSM", 0,
        {0x4ae7bc, 0x4ae84c, 0x4ae8d4, 0x4ae954, 0x4ae9c4, 0x4aea50, 0x4aeae0, 0x4aeb58, 0x4aebd0, 0x4aec90, 0x4aed1c, 0x4aedc0, 0x4afa3c, 0x4af80c}},
    [BURST_MEDIUM2] = {0x24, 0x1e, 0x4ad250, "SSSSSSSSSSSSSM", 0,
        {0x4ae7bc, 0x4ae84c, 0x4ae8d4, 0x4ae954, 0x4ae9c4, 0x4aea50, 0x4aeae0, 0x4aeb58, 0x4aebd0, 0x4aec90, 0x4aed1c, 0x4aedc0, 0x4af70c, 0x4af80c}},
    [BURST_LARGE] = {0x30, 0x28, 0x4ad2c6, "SSSSSSSSSSSSML", 0,
        {0x4ae7bc, 0x4ae84c, 0x4ae8d0, 0x4ae950, 0x4ae9c4, 0x4aea50, 0x4aeadc, 0x4aeb54, 0x4aebd0, 0x4aec90, 0x4aed18, 0x4aedbc, 0x4afc50, 0x4afd50}},
    [BURST_LARGE2] = {0x32, 0x28, 0x4ad1ca, "SSSSSSSSSSSSML", 0,
        {0x4ae7bc, 0x4ae84c, 0x4ae8d4, 0x4ae954, 0x4ae9c4, 0x4aea50, 0x4aeae0, 0x4aeb58, 0x4aebd0, 0x4aec90, 0x4aed1c, 0x4aedc0, 0x4af820, 0x4af920}},
    [BURST_HUGE] = {0x48, 0x3c, 0x4ad42a, "SSSSSSSSSSSSSML", 0x7000,
        {0x4ae7bc, 0x4ae84c, 0x4ae8d0, 0x4ae950, 0x4ae9c4, 0x4aea50, 0x4aeadc, 0x4aeb54, 0x4aebd0, 0x4aec90, 0x4aed18, 0x4aedbc, 0x4af704, 0x4af818, 0x4af92c}},
    [BURST_SHIP] = {0x42, 0x37, 0x4ad6dc, "SSSSSSSSSSSSLL", 0,
        {0x4ae7bc, 0x4ae84c, 0x4ae8d0, 0x4ae950, 0x4ae9c4, 0x4aea50, 0x4aeadc, 0x4aeb54, 0x4aebd0, 0x4aec90, 0x4aed18, 0x4aedbc, 0x4afd64, 0x4afd50}},
    [BURST_BOMB] = {0x42, 0x37, 0x4ad0b4, "SSSSSSSSSSSSL", 0,
        {0x4ae7bc, 0x4ae84c, 0x4ae8d4, 0x4ae954, 0x4ae9c4, 0x4aea50, 0x4aeae0, 0x4aeb58, 0x4aebd0, 0x4aec90, 0x4aed1c, 0x4aedc0, 0x4af934}},
    [BURST_BOSS3] = {0x78, 0x64, 0x4acf46, "SMLSML", 0x3f,
        {0x4afb34, 0x4afc48, 0x4afd5c, 0x4af704, 0x4af818, 0x4af92c}},
    [BURST_SEGMENT] = {0x30, 0x28, 0x4ad792, "SSSSSSSSSSSSML", 0,
        {0x4ae7bc, 0x4ae84c, 0x4ae8d0, 0x4ae950, 0x4ae9c4, 0x4aea50, 0x4aeadc, 0x4aeb54, 0x4aebd0, 0x4aec90, 0x4aed18, 0x4aedbc, 0x4afc50, 0x4afd50}},
    [BURST_HEAD] = {0x32, 0x28, 0x4ad820, "SSSSSSSSSSSSML", 0,
        {0x4ae7bc, 0x4ae84c, 0x4ae8d4, 0x4ae954, 0x4ae9c4, 0x4aea50, 0x4aeae0, 0x4aeb58, 0x4aebd0, 0x4aec90, 0x4aed1c, 0x4aedc0, 0x4afc50, 0x4afd50}},
    [BURST_TAIL] = {0x48, 0x3c, 0x4ad42a, "SSSSSSSSSSSSSML", 0x7000,
        {0x4ae7bc, 0x4ae84c, 0x4ae8d0, 0x4ae950, 0x4ae9c4, 0x4aea50, 0x4aeadc, 0x4aeb54, 0x4aebd0, 0x4aec90, 0x4aed18, 0x4aedbc, 0x4afb34, 0x4afc48, 0x4afd5c}},
    [BURST_BOSS5] = {0x84, 0x6e, 0x4ad5be, "SSSSSSSSSSSSSML", 0x7000,
        {0x4ae7bc, 0x4ae84c, 0x4ae8d0, 0x4ae950, 0x4ae9c4, 0x4aea50, 0x4aeadc, 0x4aeb54, 0x4aebd0, 0x4aec90, 0x4aed18, 0x4aedbc, 0x4af704, 0x4af818, 0x4af92c}},
    [BURST_FINAL] = {0xc8, 0xa6, 0x4ad98c, "SSSSSSSSSMLSMLSMLSML", 0,
        {0x4ae9c4, 0x4aea50, 0x4aeadc, 0x4aeb54, 0x4aebcc, 0x4aec8c, 0x4aed18, 0x4aedbc, 0x4af704, 0x4af818, 0x4af92c, 0x4af6f8, 0x4af80c, 0x4af920, 0x4afb34, 0x4afc48, 0x4afd5c, 0x4afb28, 0x4afc3c, 0x4afd50}},
    [BURST_FINAL_DOME] = {0x78, 0x64, 0x4addda, "SSSSSSSSSMLSMLSMLSML", 0,
        {0x4ae9c4, 0x4aea50, 0x4aeadc, 0x4aeb54, 0x4aebcc, 0x4aec8c, 0x4aed18, 0x4aedbc, 0x4af704, 0x4af818, 0x4af92c, 0x4af6f8, 0x4af80c, 0x4af920, 0x4afb34, 0x4afc48, 0x4afd5c, 0x4afb28, 0x4afc3c, 0x4afd50}},
};

void burst(burst_kind kind)
{
    static const struct { char size; uint16_t w, h; uint32_t cue; } sizes[] = {
        {'S', 0x40, 0x36, 0x4bcad1}, {'M', 0x5a, 0x4b, 0x4bcae1}, {'L', 0x78, 0x64, 0x4bcaf7},
    };
    for (unsigned i = 0; k_bursts[kind].sizes[i]; i++) {
        const uint32_t t = G_BURST_TABLE + 0xcu * i;
        unsigned s = 0;
        while (sizes[s].size != k_bursts[kind].sizes[i]) s++;
        wr32(t, k_bursts[kind].frames[i]);
        wr16(t + 4, sizes[s].w);
        wr16(t + 6, sizes[s].h);
        wr32(t + 8, k_bursts[kind].cued >> i & 1 ? sizes[s].cue : 0);
    }
    wr32(G_SPREAD_X, k_bursts[kind].spread_x);
    wr32(G_SPREAD_Y, k_bursts[kind].spread_y);
    burst_run(k_bursts[kind].script);
}

uint32_t pan_of(uint16_t x) { return (uint32_t)(int32_t)(int16_t)(x - rd16(G_SCROLL_X)); }

void explosion(uint16_t x, uint16_t fy)
{
    static const puff_kind smoke = {0x58, 0x3c, 2, 1, 1, 0xc0};
    burst_at_fine(x, fy);
    burst_at(x, (uint16_t)((int16_t)fy / 30));
    burst_layer(2);
    burst(BURST_LARGE);
    ring(RING_CLOSE, 0x50, x, fy, 2, 2);
    puff(x, fy, &smoke);
    debris(x, fy, 2, &k_debris_small);
    cue_add(0x4bc20f, 0);
    sound_panned(0x447588, pan_of(x), 0x3de);
}

/* ---- the entries, for the generated callers that are left ------------------------------ */

/* 0x41c05a: the script at ESI (the level 2 boss's wreck, 0x44115e). */
HAND_FN(41c05a)
{
    const entry_regs saved = entry_regs_save();
    burst_run(ESI);
    entry_regs_restore(&saved);
    x86_ret();
}

/* 0x429182: x in EAX, y in EBX (the same wreck's parts). */
HAND_FN(429182)
{
    const entry_regs saved = entry_regs_save();
    explosion((uint16_t)EAX, (uint16_t)EBX);
    entry_regs_restore(&saved);
    x86_ret();
}
