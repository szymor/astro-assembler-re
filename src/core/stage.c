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

/*
 * The enemies' bullet spawner, entered at 0x41b563 (shared helper,
 * helpers.h). 0x41b53f turns the aim (0x46ffc8 / 0x46ffcc, left by
 * Core_PlayerDistance) and the distance in EBX into an angle
 * (Core_LookupSigned), adds the offset at 0x46ff44 and wraps it into
 * [0, 0x2d0) (it runs on into Core_WrapAngle16). 0x41b568 then makes the
 * muzzle effect if 0x46ff84 names one (a record from Core_FindFreeSlot100
 * placed by the bullet type's sprite, EDI an offset into the table at
 * 0x4b1050), and the bullet (Core_SpawnShot, 0x41b676) at the angle times
 * 32, then 0x46ff42 pairs more, 0x46ff40 apart on either side (angles mod
 * 0x5a00). EBP and EDI are kept; the flags are those of the last pair's
 * DEC (or of the compare with no pairs).
 */
#define G_SHOT_STEP     0x46ff40u   /* word: the angle between the pairs */
#define G_SHOT_SPREAD   0x46ff42u   /* word: pairs of bullets beyond the first */
#define G_SHOT_ANGLE    0x46ff44u   /* word: added to the aim's angle */
#define G_SHOT_FROM     0x46ff64u   /* dword: where the bullets start (x, y words, times 16) */
#define G_SHOT_EFFECT   0x46ff84u   /* dword: the muzzle effect (0: none) */
#define G_SHOT_SPEED    0x46ffc4u   /* dword */

/* Core_SpawnShot (0x41b676): the next free bullet (12-byte records after the
 * one at ESI; word 2 = live) at G_SHOT_FROM, type DI, moving at the angle BP
 * (rounded to 32, mod 0x5a00, as an offset into the sine/cosine pairs). */
static void spawn_shot_r(regs32 *r)
{
    do { r->esi = add32(r->esi, sizeof(bullet_record)); cmp16(GET(bullet_record, r->esi, picture), 0); } while (!flag(R_ZF));
    SET(bullet_record, r->esi, kind, (uint16_t)r->edi);
    SET(bullet_record, r->esi, picture, 2);
    r->eax = rd32(G_SHOT_FROM);
    wr32(AT(bullet_record, r->esi, y), r->eax);
    uint16_t bp = add16((uint16_t)r->ebp, 0x10);
    bp &= 0xffe0;
    cmp16(bp, 0x5a00);
    if (!flag(R_CF)) bp = sub16(bp, 0x5a00);
    bp = (uint16_t)(bp >> 3);
    set_lo16(&r->ebp, bp);
    r->ebp = add32(r->ebp, rd32(G_ARENA_BASE));
    int64_t p = (int64_t)(int16_t)rd16(r->ebp + 0x1f4f74u) * (int32_t)rd32(G_SHOT_SPEED);
    p = (int64_t)(int32_t)(uint32_t)p * (int32_t)rd32(0x4b104cu);
    r->edx = sar32((uint32_t)((uint64_t)p >> 32) + 0x100u, 9);
    SET(bullet_record, r->esi, dy, (uint16_t)r->edx);
    p = (int64_t)(int16_t)rd16(r->ebp + 0x1f4f76u) * (int32_t)rd32(G_SHOT_SPEED);
    r->edx = (uint32_t)((uint64_t)p >> 32);
    r->eax = sar32(add32((uint32_t)p, 0x200), 0xa);
    SET(bullet_record, r->esi, dx, (uint16_t)r->eax);
}

static void spawn_angle_r(regs32 *r)                                /* 0x41b568 */
{
    uint16_t bx;
    const uint32_t ebp = r->ebp;                                    /* PUSH EBP */
    r->esi = rd32(G_SHOT_EFFECT);
    if (r->esi) {
        const uint32_t slot = free_slot100();                       /* EBX, EDI pushed around it */
        if (slot) {
            SET(flash_record, slot, frame, r->esi);
            SET(flash_record, slot, age, 0);
            const uint32_t sprite = rd32(r->edi + BULLET_KINDS);
            uint16_t cx = (uint16_t)(0x1b - GET(bullet_spec, sprite, h));
            const uint16_t sbx = (uint16_t)(0x20 - GET(bullet_spec, sprite, w));
            cx = (uint16_t)(cx * 0x1e);
            SET(flash_record, slot, x, (uint16_t)(((int16_t)rd16(G_SHOT_FROM + 2) >> 4) - sbx));
            r->eax = (uint32_t)(((int32_t)(int16_t)rd16(G_SHOT_FROM) * 0x1e) >> 4);
            set_lo16(&r->eax, (uint16_t)(r->eax - cx));
            SET(flash_record, slot, y, (uint16_t)r->eax);
            SET(flash_record, slot, at_x, 0);
            SET(flash_record, slot, at_y, 0);
            SET(flash_record, slot, dx, 0);
            SET(flash_record, slot, dy, 0);
            SET(flash_record, slot, w, 0x20);
            SET(flash_record, slot, h, 0x1b);
            SET(flash_record, slot, every, 1);
            SET(flash_record, slot, mask, 0);
            SET(flash_record, slot, layer, 2);
            SET(flash_record, slot, blend, 8);
            set_lo16(&r->ecx, cx);
            wr16(FLASHES_COUNT, (uint16_t)(rd16(FLASHES_COUNT) + 1));
        }
    }
    bx = (uint16_t)((uint16_t)r->ebx << 5);                         /* SHL BX, 5 */
    set_lo16(&r->ebx, bx);
    r->ebp = bx;
    r->esi = BULLETS;
    wr16(BULLETS_COUNT, (uint16_t)(rd16(BULLETS_COUNT) + 1));
    spawn_shot_r(r);
    cmp16(rd16(G_SHOT_SPREAD), 0);
    if (!flag(R_ZF)) {
        uint16_t cx = bx;
        do {
            wr16(BULLETS_COUNT, (uint16_t)(rd16(BULLETS_COUNT) + 2));
            set_lo16(&r->edx, 0x5a00);
            bx = (uint16_t)(bx + rd16(G_SHOT_STEP));
            cx = sub16(cx, rd16(G_SHOT_STEP));
            if (flag(R_SF)) cx = (uint16_t)(cx + 0x5a00);
            if (bx >= 0x5a00) bx = (uint16_t)(bx - 0x5a00);
            set_lo16(&r->ebx, bx);
            set_lo16(&r->ecx, cx);
            r->ebp = bx;
            spawn_shot_r(r);
            r->ebp = cx;
            spawn_shot_r(r);
            wr16(G_SHOT_SPREAD, dec16(rd16(G_SHOT_SPREAD)));
        } while (!flag(R_ZF));
    }
    r->ebp = ebp;                                                   /* POP EBP */
}

static void spawn_bullets_r(regs32 *r)
{
    lookup_signed_r(r);                                             /* 0x41b53f */
    uint16_t bx = add16((uint16_t)r->ebx, rd16(G_SHOT_ANGLE));
    cmp16(bx, 0);                                                   /* Core_WrapAngle16 */
    if (!cond_ge()) bx = add16(bx, 0x2d0);
    cmp16(bx, 0x2d0);
    if (!cond_l()) bx = sub16(bx, 0x2d0);
    set_lo16(&r->ebx, bx);
    spawn_angle_r(r);
}

/* 0x41b6e8 in plain C (its callers are plain C now; the generated version is stubbed). */
void spawn_fan(uint16_t angle, uint16_t step, uint16_t n, uint32_t type)
{
    const regs32 before = regs_load();
    regs32 r = before;
    wr16(G_SHOT_STEP, step);
    wr16(G_SHOT_ANGLE, n);
    wr16(G_SHOT_SPREAD, 0);
    r.edi = type;
    do {
        set_lo16(&r.ebx, angle);
        spawn_angle_r(&r);
        angle = wrap_angle((uint16_t)(angle + rd16(G_SHOT_STEP)));
        wr16(G_SHOT_ANGLE, (uint16_t)(rd16(G_SHOT_ANGLE) - 1));
    } while (rd16(G_SHOT_ANGLE));
    diff_poison_regs(&before, &r);
}

/* 0x41bc3e in plain C: the muzzle effect first, if any, in a record of
 * Core_FindFreeSlot100 placed as spawn_angle_r places it, then the hazard in
 * the next free shape (0x1e bytes after 0x51fd6e; 0x4b16b6 counts them),
 * its position as 17.15. The original changes EAX and ECX. */
void hazard_spawn(uint16_t x16, uint16_t y16, uint16_t angle, uint16_t type)
{
    const uint32_t x = (uint32_t)(int32_t)(int16_t)x16, y = (uint32_t)(int32_t)(int16_t)y16;
    if (y <= 0x15eu) {
        const uint32_t effect = rd32(G_SHOT_EFFECT);
        const uint32_t slot = effect ? free_slot100() : 0;
        if (slot) {
            SET(flash_record, slot, frame, effect);
            SET(flash_record, slot, age, 0);
            SET(flash_record, slot, x, (uint16_t)(x - 0x20 + rd16(G_SCROLL_X)));
            SET(flash_record, slot, y, (uint16_t)((y - 0x1b) * 0x1e));
            SET(flash_record, slot, at_x, 0);
            SET(flash_record, slot, at_y, 0);
            SET(flash_record, slot, dx, 0);
            SET(flash_record, slot, dy, 0);
            SET(flash_record, slot, w, 0x20);
            SET(flash_record, slot, h, 0x1b);
            SET(flash_record, slot, every, 1);
            SET(flash_record, slot, mask, 0);
            SET(flash_record, slot, layer, 2);
            SET(flash_record, slot, blend, 8);
            wr16(FLASHES_COUNT, (uint16_t)(rd16(FLASHES_COUNT) + 1));
        }
        wr16(SHAPES_COUNT, (uint16_t)(rd16(SHAPES_COUNT) + 1));
        uint32_t h = SHAPES;
        do h += sizeof(shape_record); while (GET(shape_record, h, home));
        SET(shape_record, h, x, x << 15);
        SET(shape_record, h, y, y << 15);
        SET(shape_record, h, angle, angle);
        SET(shape_record, h, turn_max, rd16(0x46ff46u));
        SET(shape_record, h, turn_less, rd16(0x46ff44u));
        SET(shape_record, h, speed, rd16(0x46ff42u));
        SET(shape_record, h, accel, rd16(0x46ff40u));
        SET(shape_record, h, speed_max, rd16(0x46ff3eu));
        SET(shape_record, h, kind, type);
        SET(shape_record, h, less_every, rd16(0x46ff3cu));
        SET(shape_record, h, picture, 0);
        SET(shape_record, h, home, rd16(0x46ff48u));
    }
    DIFF_POISON(R_EAX, 4);
    DIFF_POISON(R_ECX, 4);
    DIFF_POISON_FLAGS();
}

void spawn_bullets(uint32_t dist, uint32_t type)
{
    const regs32 before = regs_load();
    regs32 r = before;
    r.ebx = dist;
    r.edi = type;
    spawn_bullets_r(&r);
    diff_poison_regs(&before, &r);
}

HAND_FN(41b563)
{
    regs32 r = regs_load();
    spawn_bullets_r(&r);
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
            ax = (uint16_t)((c % 8) << 8 | (uint8_t)(c / 8));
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
