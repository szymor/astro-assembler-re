/*
 * Arithmetic on small arrays of fixed-point values: angle updates, vector
 * addition and normalisation. Written as translations of the original
 * register use (see core.h).
 */
#include "core.h"

/*
 * Core_AddVectors (0x4435ec): ECX vectors of three dwords at ESI each get
 * (EAX, EBX, EDX) added. ESI ends after the last one, ECX at 0 (a count of
 * 0 would run 2^32 times, as in the original).
 */
static void add_vectors_r(regs32 *r)
{
    do {
        wr32(r->esi, rd32(r->esi) + r->eax);
        wr32(r->esi + 4, rd32(r->esi + 4) + r->ebx);
        wr32(r->esi + 8, rd32(r->esi + 8) + r->edx);
        r->esi = add32(r->esi, 0xc);
        r->ecx = dec32(r->ecx);
    } while (!flag(R_ZF));
}

void add_vectors(uint32_t at, uint32_t n, uint32_t x, uint32_t y, uint32_t z)
{
    regs32 r = {.eax = x, .ebx = y, .edx = z, .ecx = n, .esi = at};
    add_vectors_r(&r);
    DIFF_POISON(R_EAX, 4);                         /* the arguments, left set */
    DIFF_POISON(R_EBX, 4);
    DIFF_POISON(R_EDX, 4);
    DIFF_POISON(R_ESI, 4);
    DIFF_POISON(R_ECX, 4);
    DIFF_POISON_FLAGS();
}

HAND_FN(4435ec)
{
    regs32 r = regs_load();
    add_vectors_r(&r);
    regs_store(&r);
    x86_ret();
}

/*
 * Core_StepAngles (0x44359c): three angles (words at ESI, +4 and +8; the
 * steps are the words after them) advance by their step and wrap into
 * [0, 0xb40) (0xb40 = 2880 = 360 * 8). CX = 0xb40; AX = the last angle.
 */
static uint16_t step_angles_r(uint32_t at)
{
    const uint16_t period = 0xb40;
    uint16_t ax = 0;
    for (unsigned i = 0; i < 3; i++) {
        const uint32_t a = at + 4 * i;
        ax = add16(rd16(a), rd16(a + 2));
        if (ax & 0x8000) ax = add16(ax, period);         /* JNS not taken */
        cmp16(ax, period);
        if (!cond_l()) ax = sub16(ax, period);
        wr16(a, ax);
    }
    return ax;
}

void step_angles(uint32_t at)
{
    step_angles_r(at);
    DIFF_POISON(R_ESI, 4);                         /* the argument, left set */
    DIFF_POISON(R_EAX, 2);
    DIFF_POISON(R_ECX, 2);
    DIFF_POISON_FLAGS();
}

HAND_FN(44359c)
{
    const uint16_t ax = step_angles_r(ESI);
    WR_REG(R_ECX, 2, 0xb40);
    set_ax(ax);
    x86_ret();
}

/*
 * Core_NormaliseVectors (0x443554): EBX vectors (x, y, z dwords) at ESI.
 * For each: the integer parts of the squares summed (the high dwords of the
 * 64-bit products, so a 16.16 length squared) go to a dword at EBP; with
 * n = that sum >> 6, the words x / n and z / n * 0xd5 >> 8 go to EDI (y is
 * skipped). The registers keep the last vector's intermediate values.
 */
static void normalise_vectors_r(regs32 *rp)
{
    regs32 r = *rp;
    do {
        uint64_t p = (uint64_t)((int64_t)(int32_t)rd32(r.esi) * (int32_t)rd32(r.esi));
        r.eax = (uint32_t)p; r.edx = (uint32_t)(p >> 32); r.esi += 4;
        r.ecx = r.edx;
        p = (uint64_t)((int64_t)(int32_t)rd32(r.esi) * (int32_t)rd32(r.esi));
        r.eax = (uint32_t)p; r.edx = (uint32_t)(p >> 32); r.esi += 4;
        r.ecx += r.edx;
        p = (uint64_t)((int64_t)(int32_t)rd32(r.esi) * (int32_t)rd32(r.esi));
        r.eax = (uint32_t)p; r.edx = (uint32_t)(p >> 32);
        r.ecx += r.edx;
        wr32(r.ebp, r.ecx);
        r.ecx = (uint32_t)((int32_t)r.ecx >> 6);
        r.ebp += 4;
        int32_t num = (int32_t)rd32(r.esi - 8), den = (int32_t)r.ecx;
        r.eax = (uint32_t)(num / den); r.edx = (uint32_t)(num % den);
        wr16(r.edi, (uint16_t)r.eax);
        r.edi += 2;
        num = (int32_t)rd32(r.esi);
        r.eax = (uint32_t)(num / den); r.edx = (uint32_t)(num % den);
        r.esi = add32(r.esi, 4);
        r.eax = (uint32_t)((int32_t)(r.eax * 0xd5u) >> 8);
        wr16(r.edi, (uint16_t)r.eax);
        r.edi = add32(r.edi, 2);
        r.ebx = dec32(r.ebx);
    } while (!flag(R_ZF));
    *rp = r;
}

void normalise_vectors(uint32_t from, uint32_t n, uint32_t to, uint32_t lengths)
{
    regs32 r = {.esi = from, .ebx = n, .edi = to, .ebp = lengths};
    normalise_vectors_r(&r);
    DIFF_POISON(R_EAX, 4);
    DIFF_POISON(R_ECX, 4);
    DIFF_POISON(R_EDX, 4);
    DIFF_POISON(R_EBX, 4);
    DIFF_POISON(R_EBP, 4);
    DIFF_POISON(R_ESI, 4);
    DIFF_POISON(R_EDI, 4);
    DIFF_POISON_FLAGS();
}

HAND_FN(443554)
{
    regs32 r = regs_load();
    normalise_vectors_r(&r);
    regs_store(&r);
    x86_ret();
}

/*
 * Core_WrapAngle16 (0x41b54b): BX wrapped once into [0, 0x2d0) (720 = 360 * 2),
 * 16-bit arithmetic; flags of the last compare or subtraction.
 */
HAND_FN(41b54b)
{
    uint16_t bx = (uint16_t)EBX;
    cmp16(bx, 0);
    if (!cond_ge()) bx = add16(bx, 0x2d0);
    cmp16(bx, 0x2d0);
    if (!cond_l()) bx = sub16(bx, 0x2d0);
    WR_REG(R_EBX, 2, bx);
    x86_ret();
}

/*
 * Core_SpawnShot (0x41b676): takes the first free entry (first word zero,
 * 12 bytes, from ESI + 0xc on) and fills it in: word 2 at +0, the dword at
 * 0x46ff64 at +2, DI at +0xa, and the two components of a velocity at +6 and +8:
 * the sine/cosine table at 0x1f4f74 (indexed by the angle BP, advanced by 16,
 * masked to 0xffe0, wrapped at 0x5a00 and divided by 8, plus the arena offset)
 * scaled by the dwords at 0x46ffc4 and 0x4b104c. EBP = the table index, EAX and
 * EDX the last products' parts. Flags: those of the last arithmetic shift.
 */
HAND_FN(41b676)
{
    uint32_t esi = ESI;
    do { esi = add32(esi, 0xc); cmp16(rd16(esi), 0); } while (!flag(R_ZF));
    wr16(esi + 0xa, (uint16_t)EDI);
    wr16(esi, 2);
    wr32(esi + 2, rd32(0x46ff64u));
    uint16_t bp = add16((uint16_t)EBP, 0x10);
    bp &= 0xffe0;
    cmp16(bp, 0x5a00);
    if (flag(R_CF) == 0) bp = sub16(bp, 0x5a00);
    bp >>= 3;
    const uint32_t ebp = ((EBP & 0xffff0000u) | bp) + rd32(G_ARENA_BASE);
    int64_t p = (int64_t)(int16_t)rd16(ebp + 0x1f4f74u) * (int32_t)rd32(0x46ffc4u);
    p = (int64_t)(int32_t)(uint32_t)p * (int32_t)rd32(0x4b104cu);
    uint32_t edx = add32((uint32_t)((uint64_t)p >> 32), 0x100);
    edx = sar32(edx, 9);
    wr16(esi + 6, (uint16_t)edx);
    p = (int64_t)(int16_t)rd16(ebp + 0x1f4f76u) * (int32_t)rd32(0x46ffc4u);
    edx = (uint32_t)((uint64_t)p >> 32);
    uint32_t eax = add32((uint32_t)p, 0x200);
    eax = sar32(eax, 10);
    wr16(esi + 8, (uint16_t)eax);
    WR_REG(R_ESI, 4, esi);
    WR_REG(R_EBP, 4, ebp);
    WR_REG(R_EDX, 4, edx);
    WR_REG(R_EAX, 4, eax);
    x86_ret();
}

/*
 * Core_ProjectPoints (0x41be2a): CX points (word pairs at EDI) are transformed
 * by the factors in the object at EBP (+0xa, +0xe multipliers; +2 and +6
 * offsets; +0x12 added to the second coordinate, which is set to 0 when the sum
 * is not positive) and written as screen words to the table at
 * 0x4b1b2a (x halved, adjusted by the word at 0x4b1f9a when the byte at +0x1a
 * is set). ESI is preserved; EDI ends after the input. Flags: those of the DEC CX
 * (CF of the last ESI addition). Called from plain C (enemyshots.c); its entry
 * is gone.
 */
static void project_points_r(regs32 *r)
{
    uint32_t esi = 0x4b1b2au, edi = r->edi;
    const uint32_t ebp = r->ebp;
    uint16_t cx = (uint16_t)r->ecx;
    uint32_t eax = r->eax, ebx = r->ebx, ecx = r->ecx, edx = r->edx;
    do {
        uint16_t bx = add16(rd16(edi + 2), GET(polygon_record, ebp, fall));
        if (!(!flag(R_ZF) && flag(R_SF) == flag(R_OF))) bx = 0;       /* not JG */
        ecx = (uint32_t)(int32_t)(int16_t)rd16(edi);
        ebx = (uint32_t)(int32_t)(int16_t)bx;
        edx = ecx;
        eax = ebx;
        edx *= GET(polygon_record, ebp, cosine);
        eax *= GET(polygon_record, ebp, cosine);
        ecx *= GET(polygon_record, ebp, sine);
        ebx *= GET(polygon_record, ebp, sine);
        eax = sub32(eax, ecx);
        edx = add32(edx, ebx);
        eax *= 0xd5;
        eax = add32(eax, 0x80);
        eax = sar32(eax, 8);
        edx = add32(edx, GET(polygon_record, ebp, x));
        eax = add32(eax, GET(polygon_record, ebp, y));
        edx = add32(edx, 0x1000);
        eax = add32(eax, 0x2000);
        edx = sar32(edx, 13);
        eax = sar32(eax, 14);
        uint16_t dx = (uint16_t)edx;
        cmp8(GET(polygon_record, ebp, scrolls), 0);
        if (!flag(R_ZF)) dx = (uint16_t)(dx - rd16(G_SCROLL_X));
        dx = (uint16_t)(dx + 1);
        dx = (uint16_t)((int16_t)dx >> 1);
        edx = (edx & 0xffff0000u) | dx;
        wr16(esi, dx);
        wr16(esi + 2, (uint16_t)eax);
        edi += 4;
        esi = add32(esi, 4);
        ecx = (ecx & 0xffff0000u) | cx;
        cx = dec16(cx);
    } while (!flag(R_ZF));
    r->eax = eax; r->ebx = ebx; r->ecx = (ecx & 0xffff0000u) | cx; r->edx = edx; r->edi = edi;
}

void project_points(uint32_t points, uint16_t n, uint32_t obj)
{
    regs32 r = {.edi = points, .ecx = n, .ebp = obj};
    project_points_r(&r);
    DIFF_POISON(R_EBP, 4);                         /* the argument, left set */
    DIFF_POISON(R_EAX, 4);
    DIFF_POISON(R_EBX, 4);
    DIFF_POISON(R_ECX, 4);
    DIFF_POISON(R_EDX, 4);
    DIFF_POISON(R_EDI, 4);
    DIFF_POISON_FLAGS();
}

/*
 * Math_BuildRotation (0x4434c4): three angles (words at EBP, +4, +8: indices into
 * the sine table at 0x1f4f74 of the arena) and the factor ECX give three
 * values at 0x4b94b4, 0x4b94b8 and 0x4b94bc (products of sines and cosines, in
 * 14-bit fixed point). EAX, EBX, ECX, EDX, EDI keep the last intermediate
 * values. Flags: those of the last arithmetic shift (OF of the preceding addition).
 */
HAND_FN(4434c4)
{
    const uint32_t arena = rd32(G_ARENA_BASE);
    uint32_t ebp = EBP, ecx = ECX;
#define SIN(i) ((uint32_t)(int32_t)(int16_t)rd16((i) + 0x1f4f74u))
#define COS(i) ((uint32_t)(int32_t)(int16_t)rd16((i) + 0x1f4f76u))
#define SAR14(v) ((uint32_t)((int32_t)(v) >> 14))
    uint32_t edx = rd16(ebp) + arena;
    uint32_t eax = SAR14(0u - SIN(edx) * ecx);
    uint32_t ebx = COS(edx);
    ecx = SAR14(ecx * ebx);
    edx = rd16(ebp + 8) + arena;
    ebx = SAR14(0u - SIN(edx) * ecx);
    edx = COS(edx);
    ecx = SAR14(ecx * edx);
    wr32(0x4b94b8u, ecx);
    edx = rd16(ebp + 4) + arena;
    ecx = SIN(edx);
    edx = COS(edx);
    uint32_t edi = edx;
    edx *= eax;
    edi *= ebx;
    eax *= ecx;
    ebx *= ecx;
    edx = sub32(edx, ebx);
    eax = add32(eax, edi);
    edx = sar32(edx, 14);
    eax = sar32(eax, 14);
    wr32(0x4b94b4u, edx);
    wr32(0x4b94bcu, eax);
#undef SIN
#undef COS
#undef SAR14
    WR_REG(R_EAX, 4, eax); WR_REG(R_EBX, 4, ebx); WR_REG(R_ECX, 4, ecx); WR_REG(R_EDX, 4, edx); WR_REG(R_EDI, 4, edi);
    x86_ret();
}
