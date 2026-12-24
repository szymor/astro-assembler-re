/*
 * Per-frame steps over entry lists, and a few table set-up routines. Each step
 * keeps the flags of the instruction it is (see core.h); the loops visit the
 * entries of a list at a fixed stride and stop after as many live entries
 * (word 0 non-zero) as the list's counter says.
 */
#include "core.h"

static uint32_t inc32(uint32_t a)
{
    const uint32_t r = a + 1;
    set_flag(R_OF, a == 0x7fffffffu);
    flags_szp32(r);
    return r;
}

/* The start of an entry loop: CX = the counter (flags of OR CX, counter); false
 * if it is 0 (the routine returns at once). */
static bool loop_count(uint32_t counter_at, uint16_t *cx)
{
    *cx = rd16(counter_at);
    test16(*cx);
    WR_REG(R_ECX, 2, *cx);
    return *cx != 0;
}
static bool loop_count_r(regs32 *r, uint32_t counter_at, uint16_t *cx)
{
    *cx = rd16(counter_at);
    test16(*cx);
    set_lo16(&r->ecx, *cx);
    return *cx != 0;
}


/* 41bd40: live entries (stride 0x1e, from 51fd6e) whose deadline at +1a is not
 * above the limit of their kind (the record at +16 of the table at 4b16b8) get a
 * new deadline (limit + step) and the state 1. */
HAND_FN(41bd40)
{
    uint16_t cx;
    if (loop_count(SHAPES_COUNT, &cx)) {
        uint32_t edi = SHAPES;
        for (;;) {
            edi = add32(edi, sizeof(shape_record));
            cmp16(GET(shape_record, edi, home), 0);
            if (flag(R_ZF)) continue;
            const uint32_t esi = rd32(GET(shape_record, edi, kind) + SHAPE_KINDS);
            uint32_t eax = GET(shape_spec, esi, loop);
            WR_REG(R_ESI, 4, esi);
            WR_REG(R_EAX, 4, eax);
            cmp32(GET(shape_record, edi, picture), eax);
            if (!(cond_a())) {
                eax = add32(eax, GET(shape_spec, esi, loop_step));
                WR_REG(R_EAX, 4, eax);
                SET(shape_record, edi, picture, eax);
                SET(shape_record, edi, home, 1);
            }
            cx = dec16(cx);
            if (flag(R_ZF)) break;
        }
        WR_REG(R_ECX, 2, cx);
        WR_REG(R_EDI, 4, edi);
    }
    x86_ret();
}

/* 419446: live entries (stride 0xc, from 51db34): +4 falls by 4 (not below 0), the
 * life at +0 by 10; at 0 or below the entry is freed. */
static void step_entries_a_r(regs32 *r)
{
    uint16_t cx;
    if (loop_count_r(r, GUN_SHOTS_COUNT, &cx)) {
        uint32_t edi = GUN_SHOTS;
        for (;;) {
            edi = add32(edi, sizeof(shot_record));
            cmp16(GET(shot_record, edi, y), 0);
            if (flag(R_ZF)) continue;
            cmp32(GET(shot_record, edi, frame), 0);
            if (!flag(R_ZF)) SET(shot_record, edi, frame, sub32(GET(shot_record, edi, frame), 4));
            const uint16_t life = sub16(GET(shot_record, edi, y), 0xa);
            SET(shot_record, edi, y, life);
            if (!(!flag(R_ZF) && cond_ge())) {
                SET(shot_record, edi, y, 0);
                wr16(GUN_SHOTS_COUNT, dec16(rd16(GUN_SHOTS_COUNT)));
            }
            cx = dec16(cx);
            if (flag(R_ZF)) break;
        }
        set_lo16(&r->ecx, cx);
        r->edi = edi;
    }
}
HELPER_NOARGS(419446, step_entries_a, step_entries_a_r)

/* 419971: live entries (stride 0xc, from 51e3c4): life +0 falls by 12; at 0 the
 * entry is freed and so ends the loop if it was the last; below 0 it is cleared
 * too; +4 grows by 4 for the others. */
static void step_entries_b_r(regs32 *r)
{
    uint16_t cx;
    if (loop_count_r(r, SHIP2_SHOTS_COUNT, &cx)) {
        uint32_t edi = SHIP2_SHOTS;
        set_lo16(&r->eax, 0xc);
        set_lo16(&r->edx, 0);
        for (;;) {
            edi = add32(edi, sizeof(shot_record));
            cmp16(GET(shot_record, edi, y), 0);
            if (flag(R_ZF)) continue;
            SET(shot_record, edi, y, sub16(GET(shot_record, edi, y), 0xc));
            bool freed = flag(R_ZF);
            if (!freed && !flag(R_SF)) goto next;          /* still alive */
            if (!freed) SET(shot_record, edi, y, 0);
            wr16(SHIP2_SHOTS_COUNT, dec16(rd16(SHIP2_SHOTS_COUNT)));
            if (flag(R_ZF)) break;
        next:
            SET(shot_record, edi, frame, add32(GET(shot_record, edi, frame), 4));
            cx = dec16(cx);
            if (flag(R_ZF)) break;
        }
        set_lo16(&r->ecx, cx);
        r->edi = edi;
    }
}
HELPER_NOARGS(419971, step_entries_b, step_entries_b_r)

/* 41abba: live entries (stride 0x24, from 51ef10): +4 falls by 10; below -132 the
 * entry is freed, and the loop ends when no live entries are left. */
static void step_entries_c_r(regs32 *r)
{
    uint16_t cx;
    if (loop_count_r(r, CHARGES_COUNT, &cx)) {
        uint32_t edi = CHARGES;
        set_lo16(&r->eax, 0xa);
        set_lo16(&r->edx, 0);
        for (;;) {
            edi = add32(edi, sizeof(charge_record));
            cmp16(GET(charge_record, edi, power), 0);
            if (flag(R_ZF)) continue;
            SET(charge_record, edi, y, sub16(GET(charge_record, edi, y), 0xa));
            cmp16(GET(charge_record, edi, y), 0xff7c);
            if (!cond_ge()) {
                SET(charge_record, edi, power, 0);
                wr16(CHARGES_COUNT, dec16(rd16(CHARGES_COUNT)));
                if (flag(R_ZF)) break;
            }
            cx = dec16(cx);
            if (flag(R_ZF)) break;
        }
        set_lo16(&r->ecx, cx);
        r->edi = edi;
    }
}
HELPER_NOARGS(41abba, step_entries_c, step_entries_c_r)

/* 446bc6: the first free entry (stride 0x14, from 517c5c) of a list is filled
 * with the state 1 and four values from 517ec8..517ed4; its counter grows. */
HAND_FN(446bc6)
{
    uint32_t edi = 0x517c5c;
    do {
        edi = add32(edi, 0x14);
        cmp32(rd32(edi), 0);
    } while (!flag(R_ZF));
    wr32(edi, 1);
    wr32(edi + 4, rd32(0x517ec8));
    wr32(edi + 8, rd32(0x517ecc));
    wr32(edi + 0xc, rd32(0x517ed0));
    wr32(edi + 0x10, rd32(0x517ed4));
    wr32(0x517c6c, inc32(rd32(0x517c6c)));
    x86_ret();
}

/*
 * 41b944: a new entry (stride 0x18, from 51fb94) is added to a list: kind DX, a
 * position from ECX/EAX (in 17.15 fixed point), a phase from the table at EDI
 * and BX wrapped into 0..0xb3f. EDI ends 4 further.
 */
HAND_FN(41b944)
{
    const uint32_t edi0 = EDI;
    uint32_t eax = EAX, ecx = ECX;
    wr16(HAZARDS_COUNT, inc16(rd16(HAZARDS_COUNT)));
    uint32_t esi = HAZARDS;
    do {
        esi = add32(esi, sizeof(hazard_record));
        cmp16(GET(hazard_record, esi, picture), 0);
    } while (!flag(R_ZF));
    WR_REG(R_ESI, 4, esi);
    SET(hazard_record, esi, kind, (uint16_t)EDX);
    SET(hazard_record, esi, picture, 2);
    ecx <<= 15;
    eax <<= 15;
    SET(hazard_record, esi, x, ecx);
    SET(hazard_record, esi, y, eax);
    uint16_t dx = rd16(0x46ff42);
    SET(hazard_record, esi, speed, dx);
    uint16_t ax = rd16(edi0);
    uint16_t cx = rd16(edi0 + 2);
    SET(hazard_record, esi, turn_left, ax);
    dx = (uint16_t)((int16_t)dx * (int16_t)cx);
    SET(hazard_record, esi, turn, dx);
    ax = (uint16_t)((int16_t)ax * (int16_t)cx);
    ax = (uint16_t)((int16_t)ax >> 1);
    uint16_t bx = sub16((uint16_t)EBX, ax);
    if (flag(R_SF)) bx = add16(bx, 0xb40);
    cmp16(bx, 0xb40);
    if (!cond_l()) bx = sub16(bx, 0xb40);
    SET(hazard_record, esi, angle, bx);
    const uint32_t edi = add32(edi0, 4);
    SET(hazard_record, esi, turns, edi);
    set_lo16(&eax, ax); set_lo16(&ecx, cx);
    WR_REG(R_EAX, 4, eax); WR_REG(R_ECX, 4, ecx);
    WR_REG(R_EBX, 2, bx);
    WR_REG(R_EDX, 2, dx);
    WR_REG(R_EDI, 4, edi);
    x86_ret();
}

