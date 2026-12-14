/*
 * A table search that shifts the table down, a sign-folded lookup with a
 * 64-bit division, and a countdown over eight timer pairs. Each step keeps the
 * flags of the instruction it is (see core.h).
 */
#include "core.h"

/* INC r32: OF, SF, ZF, PF; CF is left alone. */
static uint32_t inc32(uint32_t a)
{
    const uint32_t r = a + 1;
    set_flag(R_OF, a == 0x7fffffffu);
    flags_szp32(r);
    return r;
}

/*
 * Core_InsertRank (0x444a7c): makes room in the hall of fame (G_HALL_OF_FAME,
 * eight (name, score) entries, best first) for the score EAX: the first entry
 * with a lower score (unsigned) and those after it move down one place, the
 * last dropping out (a backward copy). CF = 1 and EDX = the free place when the
 * score qualifies; CF = 0 otherwise.
 */
HAND_FN(444a7c)
{
    uint32_t ebp = G_HALL_OF_FAME, edx = 0, ecx = 8;
    const uint32_t eax = EAX;
    for (;;) {
        cmp32(eax, rd32(ebp + 4));
        if (flag(R_CF) || flag(R_ZF)) {                      /* JBE: not here, next */
            ebp = add32(ebp, 8);
            edx = inc32(edx);
            ecx = dec32(ecx);
            if (!flag(R_ZF)) continue;
            WR_REG(R_EBP, 4, ebp); WR_REG(R_EDX, 4, edx); WR_REG(R_ECX, 4, ecx);
            set_flag(R_CF, false);                           /* CLC */
            x86_ret();
            return;
        }
        break;
    }
    ecx = dec32(ecx);
    if (!(flag(R_ZF) || cond_l())) {                         /* not JLE: move the tail down */
        ecx = add32(ecx, ecx);
        uint32_t esi = G_HALL_OF_FAME + 0x34, edi = G_HALL_OF_FAME + 0x3c;     /* the last dwords */
        for (uint32_t i = 0; i < ecx; i++, esi -= 4, edi -= 4) wr32(edi, rd32(esi));
        WR_REG(R_ESI, 4, esi); WR_REG(R_EDI, 4, edi);
        ecx = 0;
        set_flag(0x20a, false);                              /* STD ... CLD */
    }
    WR_REG(R_EBP, 4, ebp); WR_REG(R_EDX, 4, edx); WR_REG(R_ECX, 4, ecx);
    set_flag(R_CF, true);                                    /* STC */
    x86_ret();
}

/*
 * 41b740: bits 0-2 of the table row (ECX) from the signs of 0x46ffc8 and of
 * the quotient (0x46ffcc:0 / EBX, rounded and scaled by 256); BX = a distance
 * looked up with the quotient's magnitude, taken from the row.
 */
static void lookup_signed_r(regs32 *r)
{
    uint32_t ecx = 0;
    if ((int32_t)rd32(0x46ffc8) < 0) ecx |= 2;
    const uint32_t edx = rd32(0x46ffcc);
    const int64_t dividend = (int64_t)((uint64_t)edx << 32);
    const int32_t divisor = (int32_t)r->ebx;
    const int32_t quot = (int32_t)(dividend / divisor);
    const int32_t rem = (int32_t)(dividend % divisor);
    int32_t esi = (int32_t)(0x80u + (uint32_t)quot) >> 8;
    if (esi < 0) { ecx |= 4; esi = -esi; }
    const uint32_t eax = rd32(G_ARENA_BASE);
    r->eax = (eax & 0xffff0000u) | rd8(eax + (uint32_t)esi + 0x1f4e73u);
    ecx = add32(ecx, 0x4b0bbe);
    uint16_t bx = sub16(rd16(ecx + 8), (uint16_t)rd8(eax + (uint32_t)esi + 0x1f4e73u));
    if (flag(R_SF)) bx = neg16(bx);
    bx = add16(bx, rd16(ecx));
    set_lo16(&r->ebx, bx);
    r->ecx = ecx;
    r->edx = (uint32_t)rem;
    r->esi = (uint32_t)esi;
}

uint16_t lookup_signed(uint32_t divisor)
{
    const regs32 before = regs_load();
    regs32 r = before;
    r.ebx = divisor;
    lookup_signed_r(&r);
    diff_poison_regs(&before, &r);
    return (uint16_t)r.ebx;
}

HAND_FN(41b740)
{
    regs32 r = regs_load();
    lookup_signed_r(&r);
    regs_store(&r);
    x86_ret();
}

/* 414a91: eight pairs (counter word, flag word) at ESI: a nonzero counter counts down and the flag toggles whenever it reaches a multiple of 8. */
static void timer_pairs_r(regs32 *r)
{
    uint32_t esi = r->esi;
    uint16_t cx = 8, ax = (uint16_t)r->eax;
    do {
        cmp16(rd16(esi), 0);
        if (!flag(R_ZF)) {
            const uint16_t c = (uint16_t)(rd16(esi) - 1);
            wr16(esi, c);
            ax = (uint16_t)((c % 8) << 8 | c / 8);
            if ((ax >> 8) == 0) wr16(esi + 2, rd16(esi + 2) ^ 1);
        }
        esi = add32(esi, 4);
        cx = dec16(cx);
    } while (!flag(R_ZF));
    set_lo16(&r->eax, ax);
    r->ebx = (r->ebx & 0xffffff00u) | 8;
    set_lo16(&r->ecx, cx);
    set_lo16(&r->edx, 0);
    set_lo16(&r->edi, 1);
    r->esi = esi;
}

void timer_pairs(uint32_t at)
{
    const regs32 before = regs_load();
    regs32 r = before;
    r.esi = at;
    timer_pairs_r(&r);
    diff_poison_regs(&before, &r);
}

HAND_FN(414a91)
{
    regs32 r = regs_load();
    timer_pairs_r(&r);
    regs_store(&r);
    x86_ret();
}
