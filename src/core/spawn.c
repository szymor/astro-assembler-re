/*
 * Small routines that read a table entry or start an object, written as
 * translations of the original register use (see core.h).
 */
#include "core.h"

/*
 * Core_GetLevelScript (0x408cf1): EAX = LevelScriptTable[level - 1][section * 3
 * + difficulty], with EDX = level (1..6) and EAX = section. The table at
 * 0x4c1da4 holds one pointer per level; each points to the level's script
 * variants, three per section (g_cfgDifficulty selects one).
 *
 * EDX ends as the level's table pointer. Flags: those of the final addition
 * of the difficulty.
 */
HAND_FN(408cf1)
{
    const uint32_t level = rd32(0x4c1da4u + 4u * (EDX - 1));
    const uint32_t index = add32(EAX * 3u, rd32(0x556abcu));
    WR_REG(R_EDX, 4, level);
    WR_REG(R_EAX, 4, rd32(level + 4u * index));
    x86_ret();
}

/*
 * Core_StartObject28 (0x41bea9): takes the first free entry (first word zero)
 * of the table of 28-byte entries after 0x520220 and fills it in: in-use word 1;
 * ECX and EAX as dwords at +2 and +6; zero at +0x12; the words at 0x46ff42,
 * BX, DX and 0x46ff44 at +0x14..+0x1a; and from the table at 0x1f4f74 (indexed
 * by EDI plus the dword at 0x556ac8) two sign-extended words at +0xe and +0xa.
 * The count word at 0x4b1b28 goes up. EAX, EBX are left as those two values and
 * EDI as the offset; ESI is preserved. Flags: those of the addition to EDI.
 */
static void start_object28_r(regs32 *r)
{
    wr16(0x4b1b28u, inc16(rd16(0x4b1b28u)));
    uint32_t e = 0x520220u;
    do e += 0x1c; while (rd16(e) != 0);
    wr16(e, 1);
    wr32(e + 2, r->ecx);
    wr32(e + 6, r->eax);
    wr16(e + 0x12, 0);
    wr16(e + 0x14, rd16(0x46ff42u));
    wr16(e + 0x16, (uint16_t)r->ebx);
    wr16(e + 0x18, (uint16_t)r->edx);
    wr16(e + 0x1a, rd16(0x46ff44u));
    const uint32_t edi = add32(r->edi, rd32(G_ARENA_BASE));
    const uint32_t eax = (uint32_t)(int32_t)(int16_t)rd16(edi + 0x1f4f74u);
    const uint32_t ebx = (uint32_t)(int32_t)(int16_t)rd16(edi + 0x1f4f76u);
    wr32(e + 0xe, eax);
    wr32(e + 0xa, ebx);
    r->edi = edi;
    r->eax = eax;
    r->ebx = ebx;
}

void start_object28(uint32_t a2, uint32_t a6, uint16_t w16, uint16_t w18, uint32_t angle)
{
    const regs32 before = regs_load();
    regs32 r = before;
    r.ecx = a2;
    r.eax = a6;
    set_lo16(&r.ebx, w16);
    set_lo16(&r.edx, w18);
    r.edi = angle;
    start_object28_r(&r);
    diff_poison_regs(&before, &r);
}

HAND_FN(41bea9)
{
    regs32 r = regs_load();
    start_object28_r(&r);
    regs_store(&r);
    x86_ret();
}

/*
 * Core_StartTimedEntry (0x423f3f): adds EBX to the dword the pointer at
 * 0x46ffe8 points to (clamped at 0 if the sum is negative), then takes the
 * first free entry (first word zero) of the table of 10-byte entries after
 * 0x51f436 and fills it in: 0x78 (the time to live, 120 frames), BP, 0, DI,
 * AX. The count word at 0x4b203c goes up. ESI = the entry. Flags: those of the
 * free-entry scan.
 */
HAND_FN(423f3f)
{
    const uint32_t target = rd32(0x46ffe8u);
    uint32_t v = add32(rd32(target), EBX);
    if (v & 0x80000000u) v = 0;
    wr32(target, v);
    wr16(0x4b203cu, inc16(rd16(0x4b203cu)));
    uint32_t e = 0x51f436u;
    do e += 0xa; while (rd16(e) != 0);
    cmp16(0, 0);
    wr16(e, 0x78);
    wr16(e + 2, (uint16_t)EBP);
    wr16(e + 4, 0);
    wr16(e + 6, (uint16_t)EDI);
    wr16(e + 8, (uint16_t)EAX);
    WR_REG(R_ESI, 4, e);
    x86_ret();
}

/*
 * Core_FillRandomPairs (0x41cd6f) and Core_FillRandomFlags (0x41cae3): the
 * record at EBP has a count word at +0xa; if it is below 200, a random number
 * (Core_Random) mod (200 - count), times 4, is added to the dword at +6. Then
 * `count` steps write from EBP + 0x10, starting from (level time | 1) and
 * adding it at each step: pairs ((sum & 0x3f), 0), or flag bytes (sum & 0xf)
 * OR'ed with DL when bit 2 of it is set and with DH otherwise (DX preserved).
 * A count of 0 runs 65536 steps, as the original.
 */
typedef struct {
    bool divided;                /* the random offset was added */
    uint16_t random, quotient;   /* Core_Random's number, and it / (200 - count) */
    uint32_t edx;                /* the offset added (the remainder times 4) */
    uint16_t ax, bx;             /* the last step's sum, and the step */
    uint32_t end;                /* EBP after the last step */
    uint8_t last;                /* the flags variant: the last byte written */
} fill_result;

static void fill_random(uint32_t rec, bool flags, uint16_t dx, fill_result *r)
{
    uint16_t cx = rd16(rec + 0xa);
    const uint16_t room = (uint16_t)(0xc8 - cx);
    r->divided = room != 0;
    if (r->divided) {
        r->random = core_random();
        r->quotient = (uint16_t)(r->random / room);
        r->edx = (uint32_t)(r->random % room) << 2;
        wr32(rec + 6, rd32(rec + 6) + r->edx);
    }
    uint32_t at = rec + 0x10;
    const uint16_t step = (uint16_t)(rd16(G_RANDOM_SEED) | 1);
    uint16_t ax = step;
    do {
        ax = (uint16_t)(ax + step);
        if (flags) {
            ax &= 0xf;
            r->last = (uint8_t)(ax | ((ax & 4) ? (uint8_t)dx : (uint8_t)(dx >> 8)));
            wr8(at, r->last);
            at++;
        } else {
            ax &= 0x3f;
            wr8(at, (uint8_t)ax);
            wr8(at + 1, 0);
            at += 2;
        }
    } while (--cx);
    r->ax = ax;
    r->bx = step;
    r->end = at;
}

static void fill_poison(const fill_result *r)
{
    DIFF_POISON(R_EAX, r->divided ? 4 : 2);
    DIFF_POISON(R_EBX, 2);
    DIFF_POISON(R_ECX, 2);
    if (r->divided) DIFF_POISON(R_EDX, 4);
    DIFF_POISON(R_EBP, 4);
    DIFF_POISON_FLAGS();
}

void fill_random_pairs(uint32_t rec)
{
    fill_result r;
    fill_random(rec, false, 0, &r);
    fill_poison(&r);
}

void fill_random_flags(uint32_t rec, uint16_t dx)
{
    fill_result r;
    fill_random(rec, true, dx, &r);
    fill_poison(&r);
}

/* The register-level entries: what the original leaves in the registers. The
 * flags are the last step's: its ADD (pairs, whose CF survives the DEC) or
 * TEST (flags), then the count's DEC to 0. */
static void fill_entry(bool flags)
{
    fill_result r;
    const uint32_t eax_in = EAX;
    fill_random(EBP, flags, (uint16_t)EDX, &r);
    if (r.divided) {
        WR_REG(R_EAX, 4, (eax_in & 0xffff0000u) | r.quotient);
        WR_REG(R_EDX, 4, flags ? ((r.edx & 0xffff0000u) | (uint16_t)EDX) : r.edx);
    }
    if (flags) test8(r.last); else add32(r.end - 2, 2);
    dec16(1);
    set_ax(r.ax);
    WR_REG(R_EBX, 2, r.bx);
    WR_REG(R_ECX, 2, 0);
    WR_REG(R_EBP, 4, r.end);
    x86_ret();
}

HAND_FN(41cd6f) { fill_entry(false); }
HAND_FN(41cae3) { fill_entry(true); }

/* 437c3a: a live record (EDI) has its running total (through the pointer at
 * 46ffe8) advanced by its field 2c, calls the handler stored at field 30
 * (a core function or a shell callback), then is marked free. */
HAND_FN(437c3a)
{
    cmp16(rd16(EDI), 0);
    if (!flag(R_ZF)) {
        const uint32_t eax = rd32(EDI + 0x2c);
        WR_REG(R_EAX, 4, eax);
        const uint32_t ebp = rd32(0x46ffe8);
        WR_REG(R_EBP, 4, ebp);
        wr32(ebp, add32(rd32(ebp), eax));
        const uint32_t h = rd32(EDI + 0x30);
        WR_REG(R_EAX, 4, h);
        wr32(0x46ffb8, h);
        HAND_CALLIND(rd32(0x46ffb8), 0x437c5au);
        wr16(EDI, 0);
        wr16(0x496334, dec16(rd16(0x496334)));
    }
    x86_ret();
}

/* 437ea0 and 4384b7: a record (EDI) in state 1 advances the running total by
 * its field 36, calls the handler in field 3a, copies a word from `src` to
 * field 0e and moves to state 2. */
#define OBJECT_START(addr, src)                                             \
    HAND_FN(addr)                                                           \
    {                                                                       \
        cmp16(rd16(EDI), 1);                                                \
        if (flag(R_ZF)) {                                                   \
            const uint32_t eax = rd32(EDI + 0x36);                          \
            WR_REG(R_EAX, 4, eax);                                          \
            const uint32_t ebp = rd32(0x46ffe8);                            \
            WR_REG(R_EBP, 4, ebp);                                          \
            wr32(ebp, add32(rd32(ebp), eax));                               \
            const uint32_t h = rd32(EDI + 0x3a);                            \
            WR_REG(R_EAX, 4, h);                                            \
            wr32(0x46ffb8, h);                                              \
            HAND_CALLIND(rd32(0x46ffb8), 0x##addr + 0x20u);                 \
            const uint16_t w = rd16(EDI + (src));                           \
            set_ax(w);                                                      \
            wr16(EDI + 0xe, w);                                             \
            wr16(EDI, 2);                                                   \
        }                                                                   \
        x86_ret();                                                          \
    }
OBJECT_START(437ea0, 0x4a)
OBJECT_START(4384b7, 0x44)
