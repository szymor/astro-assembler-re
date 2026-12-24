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
    wr16(POLYGONS_COUNT, inc16(rd16(POLYGONS_COUNT)));
    uint32_t e = POLYGONS;
    do e += sizeof(polygon_record); while (GET(polygon_record, e, live) != 0);
    SET(polygon_record, e, live, 1);
    SET(polygon_record, e, x, r->ecx);
    SET(polygon_record, e, y, r->eax);
    SET(polygon_record, e, fall, 0);
    SET(polygon_record, e, fall_step, rd16(0x46ff42u));
    SET(polygon_record, e, skip, (uint16_t)r->ebx);
    SET(polygon_record, e, kind, (uint16_t)r->edx);
    wr16(AT(polygon_record, e, scrolls), rd16(0x46ff44u));
    const uint32_t edi = add32(r->edi, rd32(G_ARENA_BASE));
    const uint32_t eax = (uint32_t)(int32_t)(int16_t)rd16(edi + 0x1f4f74u);
    const uint32_t ebx = (uint32_t)(int32_t)(int16_t)rd16(edi + 0x1f4f76u);
    SET(polygon_record, e, sine, eax);
    SET(polygon_record, e, cosine, ebx);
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
    uint16_t cx = GET(puff_record, rec, n);              /* (the ring_record's are at the same places) */
    const uint16_t room = (uint16_t)(0xc8 - cx);
    r->divided = room != 0;
    if (r->divided) {
        r->random = core_random();
        r->quotient = (uint16_t)(r->random / room);
        r->edx = (uint32_t)(r->random % room) << 2;
        SET(puff_record, rec, places, GET(puff_record, rec, places) + r->edx);
    }
    uint32_t at = AT(puff_record, rec, particles[0]);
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
