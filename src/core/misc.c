/*
 * Clamped steppers, free-slot searches, frame-buffer row copies and small
 * arithmetic helpers. Each step keeps the flags of the instruction it is (see
 * core.h).
 */
#include "core.h"

/*
 * The first free slot (word 0 is zero) after the first in a table of
 * `stride`-byte slots at `base`, unless the count at `count_at` says it is
 * full. Carry set: full; clear: EBP points at a free slot.
 */
static bool find_free_slot(uint32_t count_at, uint16_t full, uint32_t base, uint32_t stride)
{
    const uint16_t bp = rd16(count_at);
    WR_REG(R_EBP, 2, bp);
    cmp16(bp, full);
    if (flag(R_ZF)) { set_flag(R_CF, true); return false; }
    uint32_t ebp = base;
    do {
        ebp = add32(ebp, stride);
        cmp16(rd16(ebp), 0);
    } while (!flag(R_ZF));
    WR_REG(R_EBP, 4, ebp);
    set_flag(R_CF, false);
    return true;
}
HAND_FN(41cf17) { find_free_slot(0x4acccc, 0x32, 0x526ca8, 0x28); x86_ret(); }

/* 44688f: EAX is a row offset and ECX the length; copy a run from the source (row * pitch + EAX) to the frame buffer. */
HAND_FN(44688f)
{
    uint32_t esi = rd32(0x55b5dc) * rd32(0x46ff9c);
    esi = add32(esi, EAX);
    esi = add32(esi, rd32(0x50f2ac));
    const uint32_t eax = add32(EAX, rd32(0x46ff64));
    uint32_t edi = add32(rd32(0x55c7fc), eax);
    const uint32_t n = ECX;
    copy_forward(edi, esi, n & ~3u);
    copy_forward(edi + (n & ~3u), esi + (n & ~3u), n & 3u);
    test32(n, 3);
    WR_REG(R_EAX, 4, eax);
    WR_REG(R_EBX, 4, n);
    WR_REG(R_ECX, 4, 0);
    WR_REG(R_ESI, 4, esi + n);
    WR_REG(R_EDI, 4, edi + n);
    x86_ret();
}

/* 446c99: if the flag at 0x55c804 is set, copy the 480 rows from 0x55b610 to the frame buffer and clear the flag. */
HAND_FN(446c99)
{
    cmp32(rd32(0x55c804), 0);
    if (flag(R_ZF)) { x86_ret(); return; }
    uint32_t esi = rd32(0x55b610), edi = rd32(0x55c7fc), ebx = rd32(0x55c800);
    const uint32_t width = rd32(0x55b5dc);
    ebx = sub32(ebx, width);
    const uint32_t eax = width >> 2, bytes = 4 * eax;
    uint32_t edx = 0x1e0;
    do {
        copy_forward(edi, esi, bytes);
        esi += bytes;
        edi += bytes;
        edi = add32(edi, ebx);
        edx = dec32(edx);
    } while (!flag(R_ZF));
    wr32(0x55c804, 0);
    WR_REG(R_EAX, 4, eax);
    WR_REG(R_EBX, 4, ebx);
    WR_REG(R_ECX, 4, 0);
    WR_REG(R_EDX, 4, edx);
    WR_REG(R_ESI, 4, esi);
    WR_REG(R_EDI, 4, edi);
    x86_ret();
}

/* 4233c9: AX, BX = the position (0x46ff50, 0x46ff52) moved by the table vector at index EDX (times the radius at EBP+0x48). */
HAND_FN(4233c9)
{
    uint16_t ax = rd16(0x46ff50), bx = rd16(0x46ff52);
    const uint32_t edx = (EDX << 2) + rd32(G_ARENA_BASE);
    int32_t ecx = (int16_t)rd16(edx + 0x1f4f74), dx = (int16_t)rd16(edx + 0x1f4f76);
    const uint32_t esi = rd16(EBP + 0x48);
    ecx = (int32_t)((uint32_t)ecx * esi);
    dx = (int32_t)((uint32_t)dx * esi);
    ecx = (int32_t)((uint32_t)ecx * 0xd5u);
    dx >>= 14;
    ecx >>= 22;
    bx = add16(bx, (uint16_t)dx);
    ax = sub16(ax, (uint16_t)ecx);
    WR_REG(R_EAX, 2, ax);
    WR_REG(R_EBX, 2, bx);
    WR_REG(R_ECX, 4, (uint32_t)ecx);
    WR_REG(R_EDX, 4, (uint32_t)dx);
    WR_REG(R_ESI, 4, esi);
    x86_ret();
}
