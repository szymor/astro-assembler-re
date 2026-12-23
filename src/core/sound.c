/*
 * The sound helpers (shared helpers, helpers.h): Sound_PlayFromList and the
 * small routines at 0x447222.. that each set up a list of sound ids, the
 * flags and a pan or volume, and play from the list; and 0x4470f4, which
 * stops a sound. The sound itself is the shell's (Sound_Play 0x40122b,
 * Sound_Stop 0x40119f, through Core_CallShell, which keeps every register and
 * flag). Only the helpers the plain-C code calls are here; the
 * rest of the family (0x447104..0x4478e9) is still generated. At the end,
 * the frame's sound step (0x446ec8): the hold-offs, the sounds in sequence
 * and the music's volume.
 */
#include "core.h"

#define SND_COUNT   0x5188ecu   /* dword: ids in the list */
#define SND_LIST    0x5188f0u   /* dwords: the ids */
#define SND_PICK    0x556aecu   /* dword: the shell's parameter (the id played, or a track) */
#define SND_FLAGS   0x556af0u   /* dword: 2 pan given, 4 volume given */
#define SND_PAN     0x556af4u   /* dword: 0..0x280 */
#define SND_VOLUME  0x556af8u   /* dword: 0..0x3e8 */
#define SND_PLAYING 0x5199e0u   /* dword: 0x4472f0's hold-off (frames) */
#define G_RNG_SEED  0x46ffa6u   /* word: Core_Random's seed, picking the id */

/* The shell callback `callback` through Core_CallShell (all registers and
 * flags kept), its CALL returning to `ret`. */
static void shell(uint32_t callback, uint32_t ret)
{
    wr32(0x46ffb0u, callback);
    core_call(f_408cb5, ret);
}

/* Sound_PlayFromList (0x44705b): the id picked by the random seed, the pan
 * and the volume clamped where the flags say they are given, then the shell's
 * Sound_Play. The TESTs and CMPs set the flags as the original's do: they are
 * what Core_CallShell saves (PUSHF) and restores, so the routine ends with
 * the last one's. */
static void play_from_list(void)
{
    const uint32_t n = rd32(SND_COUNT);
    if (!n) rt_divide_error();
    wr32(SND_PICK, rd32(SND_LIST + 4 * (rd16(G_RNG_SEED) % n)));
    test32(rd32(SND_FLAGS), 2);
    if (!flag(R_ZF)) {
        cmp32(rd32(SND_PAN), 0);
        if (cond_le()) wr32(SND_PAN, 0);              /* JG skips */
        cmp32(rd32(SND_PAN), 0x280);
        if (!cond_l()) wr32(SND_PAN, 0x280);
    }
    test32(rd32(SND_FLAGS), 4);
    if (!flag(R_ZF)) {
        cmp32(rd32(SND_VOLUME), 0);
        if (cond_le()) wr32(SND_VOLUME, 0);
        cmp32(rd32(SND_VOLUME), 0x3e8);
        if (!cond_l()) wr32(SND_VOLUME, 0x3e8);
    }
    shell(0x40122bu, 0x4470f1u);
}

void sound_play_list(void)
{
    play_from_list();
    DIFF_POISON_FLAGS();
}

HAND_FN(44705b)
{
    play_from_list();
    x86_ret();
}

/* A helper: its list of ids, the flags it sets, and where the pan and the
 * volume come from (none, a constant, or the caller's EAX / ECX). */
typedef enum { FROM_NONE, FROM_CONST, FROM_ARG } source;
typedef struct {
    uint32_t addr;
    uint8_t n;
    uint8_t ids[7];
    uint8_t flags;
    source pan, volume;
    uint32_t volume_value;
    uint32_t hold_off;          /* a hold-off (dword, frames): silent while set, */
    uint32_t hold_frames;       /* and then set to this */
} sound_helper;

static const sound_helper k_helpers[] = {
    {0x4471ce, 1, {0x03}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x4471f8, 1, {0x2c}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447222, 1, {0x04}, 4, FROM_NONE, FROM_CONST, 0x3ac, 0, 0},
    {0x447250, 1, {0x05}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x447274, 1, {0x2c}, 4, FROM_NONE, FROM_CONST, 0x3c0, 0, 0},
    {0x4472a2, 1, {0x06}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x4472c6, 1, {0x08}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x4472f0, 1, {0x07}, 0, FROM_NONE, FROM_NONE, 0, SND_PLAYING, 6},
    {0x447327, 1, {0x30}, 4, FROM_NONE, FROM_CONST, 0x384, 0, 0},
    {0x447355, 1, {0x0c}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x447379, 1, {0x0b}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x4473a3, 1, {0x09}, 1, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x4473c7, 1, {0x0a}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x4473eb, 1, {0x0d}, 1, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x44740f, 1, {0x1c}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447439, 1, {0x1d}, 4, FROM_NONE, FROM_ARG, 0, 0x5199e4, 4},
    {0x447476, 1, {0x1e}, 4, FROM_NONE, FROM_ARG, 0, 0x5199e8, 4},
    {0x4474b3, 1, {0x1f}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x4474dd, 1, {0x20}, 6, FROM_ARG, FROM_ARG, 0, 0, 0},
    {0x44750c, 4, {0x21, 0x22, 0x23, 0x24}, 6, FROM_ARG, FROM_ARG, 0, 0, 0},
    {0x447559, 1, {0x25}, 6, FROM_ARG, FROM_ARG, 0, 0, 0},
    {0x447588, 2, {0x26, 0x27}, 6, FROM_ARG, FROM_ARG, 0, 0, 0},
    {0x4475c1, 3, {0x28, 0x29, 0x2a}, 6, FROM_ARG, FROM_CONST, 0x3e8, 0, 0},
    {0x447608, 1, {0x2b}, 6, FROM_ARG, FROM_CONST, 0x3e8, 0, 0},
    {0x447670, 1, {0x0e}, 6, FROM_ARG, FROM_CONST, 0x3e8, 0, 0},
    {0x4476a3, 1, {0x15}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x44712a, 1, {0x19}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x44714e, 1, {0x1a}, 2, FROM_ARG, FROM_NONE, 0, 0, 0},
    {0x4471aa, 1, {0x1b}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x4476c7, 1, {0x16}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x4476eb, 1, {0x17}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x44770f, 1, {0x18}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x44779f, 1, {0x12}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447967, 1, {0x39}, 4, FROM_NONE, FROM_ARG, 0, 0x5199ec, 0x3c},
    {0x4479a4, 1, {0x3a}, 4, FROM_NONE, FROM_ARG, 0, 0x5199f0, 0x96},
    {0x447a0b, 2, {0x43, 0x45}, 4, FROM_NONE, FROM_ARG, 0, 0x5199f4, 0xb4},
    {0x447a52, 1, {0x42}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447aa6, 3, {0x3c, 0x3d, 0x3e}, 4, FROM_NONE, FROM_ARG, 0, 0x5199f8, 0xa0},
    {0x447af7, 1, {0x3f}, 4, FROM_NONE, FROM_ARG, 0, 0x5199fc, 0x78},
    {0x447733, 1, {0x0f}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x447757, 1, {0x10}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x44777b, 1, {0x11}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x4477c9, 1, {0x14}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x4477f3, 1, {0x13}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447841, 1, {0x49}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x44786b, 1, {0x4a}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x4478bf, 1, {0x4c}, 5, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x4478e9, 1, {0x4d}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447913, 1, {0x32}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x44793d, 1, {0x33}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447a7c, 1, {0x44}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447be0, 1, {0x47}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x447b88, 1, {0x31}, 4, FROM_NONE, FROM_CONST, 0x3e8, 0, 0},
    {0x447c04, 7, {0x21, 0x25, 0x22, 0x25, 0x23, 0x25, 0x24}, 6, FROM_ARG, FROM_ARG, 0, 0, 0},
    {0x447c6f, 1, {0x34}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447c99, 1, {0x35}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447cc3, 1, {0x36}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447ced, 1, {0x38}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447895, 1, {0x4b}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x4479e1, 1, {0x3b}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447b34, 1, {0x40}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447b5e, 1, {0x41}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447bb6, 1, {0x46}, 4, FROM_NONE, FROM_ARG, 0, 0, 0},
    {0x447d17, 1, {0x48}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x447d3b, 1, {0x01}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x447d5f, 1, {0x02}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
    {0x447d83, 1, {0x00}, 0, FROM_NONE, FROM_NONE, 0, 0, 0},
};

static const sound_helper *find_helper(uint32_t addr)
{
    for (size_t i = 0; i < sizeof k_helpers / sizeof k_helpers[0]; i++)
        if (k_helpers[i].addr == addr) return &k_helpers[i];
    return NULL;
}
static const sound_helper *helper(uint32_t addr)
{
    const sound_helper *h = find_helper(addr);
    if (!h) rt_fail("not a sound helper written in C", __FILE__, __LINE__);
    return h;
}

/* The helper's work (`pan` and `volume` stand for EAX and ECX); the hold-off's
 * compare leaves its flags when it keeps the helper silent. */
static void helper_run(const sound_helper *h, uint32_t pan, uint32_t volume)
{
    if (h->hold_off) {
        cmp32(rd32(h->hold_off), 0);
        if (!flag(R_ZF)) return;
    }
    wr32(SND_COUNT, h->n);
    for (unsigned i = 0; i < h->n; i++) wr32(SND_LIST + 4 * i, h->ids[i]);
    wr32(SND_FLAGS, h->flags);
    if (h->pan == FROM_ARG) wr32(SND_PAN, pan);
    if (h->volume == FROM_CONST) wr32(SND_VOLUME, h->volume_value);
    else if (h->volume == FROM_ARG) wr32(SND_VOLUME, volume);
    play_from_list();
    if (h->hold_off) wr32(h->hold_off, h->hold_frames);
}

void sound(uint32_t addr, uint32_t arg)
{
    helper_run(helper(addr), arg, arg);
    DIFF_POISON_FLAGS();
}

void sound_panned(uint32_t addr, uint32_t pan, uint32_t volume)
{
    helper_run(helper(addr), pan, volume);
    DIFF_POISON_FLAGS();
}

static void helper_entry(uint32_t addr)
{
    helper_run(helper(addr), EAX, ECX);
    x86_ret();
}

HAND_FN(4471ce) { helper_entry(0x4471ce); }
HAND_FN(4471f8) { helper_entry(0x4471f8); }
HAND_FN(447222) { helper_entry(0x447222); }
HAND_FN(447250) { helper_entry(0x447250); }
HAND_FN(447274) { helper_entry(0x447274); }
HAND_FN(4472a2) { helper_entry(0x4472a2); }
HAND_FN(4472c6) { helper_entry(0x4472c6); }
HAND_FN(4472f0) { helper_entry(0x4472f0); }
HAND_FN(447327) { helper_entry(0x447327); }
HAND_FN(447355) { helper_entry(0x447355); }
HAND_FN(447379) { helper_entry(0x447379); }
HAND_FN(4473a3) { helper_entry(0x4473a3); }
HAND_FN(4473c7) { helper_entry(0x4473c7); }
HAND_FN(4473eb) { helper_entry(0x4473eb); }
HAND_FN(4474b3) { helper_entry(0x4474b3); }
HAND_FN(447588) { helper_entry(0x447588); }
HAND_FN(4475c1) { helper_entry(0x4475c1); }
HAND_FN(447608) { helper_entry(0x447608); }
HAND_FN(447670) { helper_entry(0x447670); }
HAND_FN(4476a3) { helper_entry(0x4476a3); }
HAND_FN(44779f) { helper_entry(0x44779f); }
HAND_FN(447841) { helper_entry(0x447841); }
HAND_FN(44786b) { helper_entry(0x44786b); }
HAND_FN(447895) { helper_entry(0x447895); }
HAND_FN(4479e1) { helper_entry(0x4479e1); }
HAND_FN(447b34) { helper_entry(0x447b34); }
HAND_FN(447b5e) { helper_entry(0x447b5e); }
HAND_FN(447bb6) { helper_entry(0x447bb6); }
HAND_FN(447d17) { helper_entry(0x447d17); }
HAND_FN(447d3b) { helper_entry(0x447d3b); }
HAND_FN(447d5f) { helper_entry(0x447d5f); }
HAND_FN(447d83) { helper_entry(0x447d83); }

/* 0x447104: the one id in EDX, at the volume in ECX. */
HAND_FN(447104)
{
    wr32(SND_COUNT, 1);
    wr32(SND_LIST, EDX);
    wr32(SND_FLAGS, 4);
    wr32(SND_VOLUME, ECX);
    x86_push(0x447129u);                    /* (the CALL of Sound_PlayFromList) */
    play_from_list();
    x86_pop();
    x86_ret();
}

/* 0x4470f4: the shell's Sound_Stop (0x40119f) for the id in SND_PICK, all
 * registers and flags kept. */
void sound_stop(uint32_t id)
{
    wr32(SND_PICK, id);
    shell(0x40119fu, 0x447103u);
}

HAND_FN(4470f4)
{
    shell(0x40119fu, 0x447103u);
    x86_ret();
}

/* 0x44763b: the sounds of the list at `list`, one after the other, at the
 * pan and volume (the parameters at 0x518920), in a free entry of the ten at
 * 0x52d028; nothing when all are in use. */
void sound_sequence(uint32_t pan, uint32_t volume, uint32_t list)
{
    if (rd32(0x51891c) == 10) return;
    uint32_t e = 0x52d018;
    do e += 0x10; while (rd32(e));
    wr32(e, 1);
    wr32(0x518938, volume);
    wr32(0x518924, pan);
    wr32(0x518930, pan);
    wr32(0x51893c, pan);
    wr32(e + 4, 0x518920);
    wr32(e + 8, list);
    wr32(e + 0xc, 0);
    wr32(0x51891c, rd32(0x51891c) + 1);
}

/* 0x446fa0: a free entry of the ten sequences at 0x52d028 in EBP, CF clear;
 * CF set when all are in use (EBP the count then). The flags are the last
 * compare's. */
static bool sequence_free(void)
{
    WR_REG(R_EBP, 4, rd32(0x51891c));
    cmp32(EBP, 10);
    if (flag(R_ZF)) {
        set_flag(R_CF, true);
        return false;
    }
    WR_REG(R_EBP, 4, 0x52d018);
    do {
        WR_REG(R_EBP, 4, add32(EBP, 0x10));
        cmp32(rd32(EBP), 0);
    } while (!flag(R_ZF));
    set_flag(R_CF, false);
    return true;
}

/* 0x44781d: the sequence of the list in EDX started, its parameters at
 * 0x518ca4 and EBX in its last dword; nothing when all ten are in use. All
 * registers kept (PUSHAD / POPAD); the flags are the INC's, or the compare's. */
HAND_FN(44781d)
{
    x86_pushad();
    x86_push(0x447823u);                    /* (the CALL of 0x446fa0) */
    const bool found = sequence_free();
    x86_pop();
    if (found) {
        wr32(EBP, 1);
        wr32(EBP + 4, 0x518ca4);
        wr32(EBP + 8, EDX);
        wr32(EBP + 0xc, EBX);
        const uint32_t n = rd32(0x51891c) + 1;
        wr32(0x51891c, n);
        set_flag(R_OF, n == 0x80000000u);   /* INC: CF kept */
        flags_szp32(n);
    }
    x86_popad();
    x86_ret();
}

/* 0x44703d: the music's volume goes to `percent` of the player's setting
 * (both 20.12 here) in `frames` frames (0x446fe8 steps it). */
void music_fade(uint32_t percent, uint32_t frames)
{
    const uint32_t to = (uint32_t)((int32_t)(percent * rd32(0x46ec0cu)) >> 12);
    const uint32_t d = to - rd32(0x518910u);
    if (!frames || (d == 0x80000000u && frames == 0xffffffffu)) rt_divide_error();
    wr32(0x518914u, to);
    wr32(0x518918u, (uint32_t)((int32_t)d / (int32_t)frames));
}

/* ---- the frame's sound step (0x446ec8) ---------------------------------------- */

/* 0x446ed8: the helpers' eight hold-offs count down. */
static void hold_offs(void)
{
    for (uint32_t at = SND_PLAYING; at <= 0x5199fcu; at += 4)
        if (rd32(at)) wr32(at, rd32(at) - 1);
}

/* 0x446f31: the sounds in sequence (0x51891c of the ten entries of 0x10
 * bytes from 0x52d028: the next step, from 1; a table of 12-byte entries:
 * ECX, EAX and a helper; the list of steps; a delay). After its delay, in
 * odd frames, an entry takes its next step: a negative one ends it, 0 is a
 * pause, else the table's entry (from 1) calls its helper (through the
 * pointer 0x46ffb0, as the original) with its ECX and EAX. Helpers written
 * in C are called as such, any other by its address. */
static void sequences(void)
{
    uint32_t n = rd32(0x51891cu);
    if (!n) return;
    uint32_t e = 0x52d018u;
    do {
        do e += 0x10; while (!rd32(e));
        const uint32_t step = rd32(e);
        if (rd32(e + 0xc)) {
            wr32(e + 0xc, rd32(e + 0xc) - 1);
        } else if (rd32(0x46ffa0u) & 1) {
            wr32(e, step + 1);
            const uint32_t k = rd32(rd32(e + 8) + 4 * (step - 1));
            if (k & 0x80000000u) {
                wr32(e, 0);
                wr32(0x51891cu, rd32(0x51891cu) - 1);
            } else if (k) {
                const uint32_t entry = (k - 1) * 0xc + rd32(e + 4);
                const uint32_t ecx = rd32(entry), eax = rd32(entry + 4), h = rd32(entry + 8);
                wr32(0x46ffb0u, h);
                const sound_helper *c = find_helper(h);
                if (c) {
                    helper_run(c, eax, ecx);
                } else {
                    WR_REG(R_ECX, 4, ecx); WR_REG(R_EAX, 4, eax); WR_REG(R_EBX, 4, h);
                    WR_REG(R_ESI, 4, e); WR_REG(R_EDI, 4, entry);
                    core_callind(h, 0x446f8cu);
                }
            }
        }
    } while (--n);
}

/* 0x446fe8: the music's volume (0x518910) a step (0x518918) nearer its
 * target (0x518914), or at it when the step would pass it (signed
 * compares); then the shell's Music_SetVolume (0x401235) with it in place of
 * the player's setting (0x46ec0c), which is put back. */
static void music_volume(void)
{
    const uint32_t to = rd32(0x518914u), step = rd32(0x518918u), now = rd32(0x518910u);
    const int32_t d = (int32_t)(to - now);
    if (!d) return;
    if (d < 0 ? d < (int32_t)step : d > (int32_t)step) wr32(0x518910u, now + step);
    else wr32(0x518910u, to);
    const uint32_t setting = rd32(0x46ec0cu);
    wr32(0x46ec0cu, rd32(0x518910u));
    shell(0x401235u, 0x447036u);
    wr32(0x46ec0cu, setting);
}

/* Sound_Step (0x446ec8). */
HAND_FN(446ec8)
{
    const entry_regs saved = entry_regs_save();
    hold_offs();
    sequences();
    music_volume();
    entry_regs_restore(&saved);
    x86_ret();
}
