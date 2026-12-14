/*
 * Small leaf routines on fixed-size object tables: the sound-cue table, the
 * "find the first free slot" scans and the wrap-around of a position. The cue
 * and the free slots are shared helpers (helpers.h): plain-C cores, with
 * register-level entries for the generated callers, which continue with the
 * slot address in EBP and test the carry flag ("table full"). The wraps are
 * translations of the original register use.
 */
#include "core.h"

/*
 * Core_AddEntry8 (0x4137f4): a table of 25 entries of 8 bytes (0x519c40 on,
 * first dword of an entry zero = free) with its count at 0x4ba908. Unless the
 * count is 25, the first free entry receives EBX and ECX and the count goes up.
 * EBP is preserved; the flags are those of the count's INC (or of the compare
 * with 25 when the table is full).
 */
#define CUE_COUNT 0x4ba908u

bool cue_add(uint32_t a, uint32_t b)
{
    const uint16_t n = rd16(CUE_COUNT);
    DIFF_POISON_FLAGS();
    if (n == 0x19) return false;
    uint32_t e = 0x519c38u;
    do e += 8; while (rd32(e) != 0);
    wr32(e, a);
    wr32(e + 4, b);
    wr16(CUE_COUNT, (uint16_t)(n + 1));
    return true;
}

HAND_FN(4137f4)
{
    const uint16_t n = rd16(CUE_COUNT);
    if (cue_add(EBX, ECX)) {
        cmp32(0, 0);                                   /* the last flag-setting scan step */
        inc16(n);
    } else {
        cmp16(n, 0x19);
    }
    x86_ret();
}

/*
 * The shared shape of the "find a free slot" routines: `used` is the number of
 * used entries (read into BP); if it equals `capacity` the table is full (CF
 * set, EBP's low half = used). Otherwise EBP = the address of the first entry
 * whose first dword/word (`width` 4 or 2) is zero, scanning from base+stride
 * on, and CF = 0. The flags are those of the last compare, CF aside.
 */
typedef struct { uint32_t used_a, used_b; uint16_t capacity; uint32_t base, stride; int width; } slot_table;

static uint16_t slot_used(const slot_table *t)
{
    return (uint16_t)(rd16(t->used_a) + (t->used_b ? rd16(t->used_b) : 0));
}

static uint32_t free_slot(const slot_table *t)
{
    DIFF_POISON_FLAGS();
    if (slot_used(t) == t->capacity) {
        DIFF_POISON(R_EBP, 2);
        return 0;
    }
    uint32_t e = t->base;
    do e += t->stride; while ((t->width == 4 ? rd32(e) : rd16(e)) != 0);
    DIFF_POISON(R_EBP, 4);
    return e;
}

static void free_slot_entry(const slot_table *t)
{
    const uint16_t used = slot_used(t);
    const uint32_t e = free_slot(t);
    cmp16(used, t->capacity);
    if (!e) {
        WR_REG(R_EBP, 2, used);
        set_flag(R_CF, true);
    } else {
        if (t->width == 4) cmp32(0, 0); else cmp16(0, 0);
        WR_REG(R_EBP, 4, e);
        set_flag(R_CF, false);
    }
    x86_ret();
}

/* 0x41c033: 200 entries of 0x14 bytes at 0x520afc (first dword), used = the
 * sum of the words at 0x4accce and 0x4accd0. */
static const slot_table k_slot200 = {0x4accceu, 0x4accd0u, 200, 0x520ae8u, 0x14, 4};
/* 0x41cb30: 30 entries of 0xd8 bytes at 0x524340 (first word), used = the
 * sum of the words at 0x4acab0 and 0x4acab2. */
static const slot_table k_slot30 = {0x4acab0u, 0x4acab2u, 30, 0x524268u, 0xd8, 2};
/* 0x41c27d: 100 entries of 0x20 bytes at 0x521a9c (first dword), used = the
 * word at 0x4b04c8. */
static const slot_table k_slot100 = {0x4b04c8u, 0, 100, 0x521a7cu, 0x20, 4};
/* 0x41c49a: 50 entries of 0x5e bytes at 0x522728 (first dword), used = the
 * word at 0x4abba8. */
static const slot_table k_slot50 = {0x4abba8u, 0, 50, 0x5226beu, 0x5e, 4};
/* 0x41c9b2: 25 entries of 0x2c bytes at 0x523ef4 (first word), used = the
 * sum of the words at 0x4ab678 and 0x4ab67a. */
static const slot_table k_slot25 = {0x4ab678u, 0x4ab67au, 25, 0x523ec8u, 0x2c, 2};
/* 0x41cdb2: 10 entries of 0x1a0 bytes at 0x525c90 (first word), used = the
 * sum of the words at 0x4acb64 and 0x4acb66. */
static const slot_table k_slot10 = {0x4acb64u, 0x4acb66u, 10, 0x525af0u, 0x1a0, 2};

uint32_t free_slot200(void) { return free_slot(&k_slot200); }
uint32_t free_slot100(void) { return free_slot(&k_slot100); }
uint32_t free_slot50(void) { return free_slot(&k_slot50); }
uint32_t free_slot30(void) { return free_slot(&k_slot30); }
uint32_t free_slot25(void) { return free_slot(&k_slot25); }
uint32_t free_slot10(void) { return free_slot(&k_slot10); }
HAND_FN(41c033) { free_slot_entry(&k_slot200); }
HAND_FN(41cb30) { free_slot_entry(&k_slot30); }
HAND_FN(41c27d) { free_slot_entry(&k_slot100); }
HAND_FN(41c49a) { free_slot_entry(&k_slot50); }
HAND_FN(41c9b2) { free_slot_entry(&k_slot25); }
HAND_FN(41cdb2) { free_slot_entry(&k_slot10); }

/*
 * Core_WrapPosition (0x42be97): ESI += EAX, then wrapped into [0, 0x1680000)
 * (0x168 = 360 in 16.16 fixed point, presumably an angle in degrees). The
 * flags are those of the last compare with 0x1680000.
 */
HAND_FN(42be97)
{
    uint32_t esi = add32(ESI, EAX);
    while ((int32_t)esi < 0) esi += 0x1680000u;
    for (;;) {
        cmp32(esi, 0x1680000u);
        if (cond_l()) break;
        esi -= 0x1680000u;
    }
    WR_REG(R_ESI, 4, esi);
    x86_ret();
}

/*
 * Core_WrapIndex (0x41cf6b): ESI += EAX, wrapped once into [0, 0xb40) (a
 * single step each way, unlike Core_WrapPosition). Flags of the last
 * arithmetic instruction.
 */
HAND_FN(41cf6b)
{
    uint32_t esi = add32(ESI, EAX);
    if (esi & 0x80000000u) esi += 0xb40u;               /* flags overwritten by the compare */
    cmp32(esi, 0xb40u);
    if (!cond_l()) esi = sub32(esi, 0xb40u);
    WR_REG(R_ESI, 4, esi);
    x86_ret();
}

/*
 * Core_FineToIndex (0x42beb7): ESI = (ESI + 0x4000) >> 15 << 2, reduced by 0xb40
 * if that is not below it (the fixed-point position in 1/32768 steps, rounded,
 * as a multiple of 4).
 */
HAND_FN(42beb7)
{
    uint32_t esi = ((ESI + 0x4000u) >> 15) << 2;
    cmp32(esi, 0xb40u);
    if (!flag(R_CF)) esi = sub32(esi, 0xb40u);
    WR_REG(R_ESI, 4, esi);
    x86_ret();
}
