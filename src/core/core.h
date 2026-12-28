/*
 * Hand-written replacements for functions of the recompiled assembly core.
 *
 * A replacement must leave exactly what the original instructions left:
 * registers (also the upper halves it does not use), the flags of the last
 * flag-setting instruction, memory, the emulated stack and, through RET, the
 * return address (recomp_rt.h). The differential build checks this on every
 * call. The helpers below produce the x86 effects the generated code
 * produces, in Ghidra's p-code semantics (no AF for additions).
 */
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "funcs.h"
#include "recomp_rt.h"
#include "game.h"
#include "state.h"

/* Defines the hand-written version of the core function at `addr` (hex,
 * without 0x). Differential builds rename it so a checking wrapper can
 * call both versions (replaced.c). */
#ifdef RT_DIFF
#define HAND_FN(addr) void hand_##addr(void)
#else
#define HAND_FN(addr) void f_##addr(void)
#endif

/* ---- memory and registers ------------------------------------------------- */
#ifndef ASTRO_HAVE_RD32                              /* also defined by astro.h */
static inline uint32_t rd32(uint32_t va) { return (uint32_t)MEM_RD(va, 4); }
static inline void wr32(uint32_t va, uint32_t v) { MEM_WR(va, 4, v); }
#endif
static inline uint16_t rd16(uint32_t va) { return (uint16_t)MEM_RD(va, 2); }
static inline void wr16(uint32_t va, uint16_t v) { MEM_WR(va, 2, v); }
static inline void set_ax(uint16_t v) { WR_REG(R_EAX, 2, v); }

static inline void set_flag(unsigned off, bool v) { WR_REG(off, 1, v ? 1 : 0); }
static inline bool parity_even(uint8_t v) { return !(RT_POPCOUNT(v) & 1); }

/* SF, ZF, PF of a 16-bit result. */
static inline void flags_szp16(uint16_t r)
{
    set_flag(R_SF, (r & 0x8000) != 0);
    set_flag(R_ZF, r == 0);
    set_flag(0x202, parity_even((uint8_t)r));          /* PF */
}

/* ADD r16, x: result, and CF, OF, SF, ZF, PF. */
static inline uint16_t add16(uint16_t a, uint16_t b)
{
    const uint16_t r = (uint16_t)(a + b);
    set_flag(R_CF, r < a);
    set_flag(R_OF, ((a ^ r) & (b ^ r) & 0x8000) != 0);
    flags_szp16(r);
    return r;
}

/* 32-bit counterparts: SF, ZF, PF of a result, ADD and CMP/SUB. */
static inline void flags_szp32(uint32_t r)
{
    set_flag(R_SF, (r & 0x80000000u) != 0);
    set_flag(R_ZF, r == 0);
    set_flag(0x202, parity_even((uint8_t)r));          /* PF */
}
static inline uint32_t add32(uint32_t a, uint32_t b)
{
    const uint32_t r = a + b;
    set_flag(R_CF, r < a);
    set_flag(R_OF, ((a ^ r) & (b ^ r) & 0x80000000u) != 0);
    flags_szp32(r);
    return r;
}
static inline uint32_t sub32(uint32_t a, uint32_t b)
{
    const uint32_t r = a - b;
    set_flag(R_CF, a < b);
    set_flag(R_OF, ((a ^ b) & (a ^ r) & 0x80000000u) != 0);
    flags_szp32(r);
    return r;
}
/* 8-bit counterparts: SF, ZF, PF, CMP/SUB and INC. */
static inline void flags_szp8(uint8_t r)
{
    set_flag(R_SF, (r & 0x80) != 0);
    set_flag(R_ZF, r == 0);
    set_flag(0x202, parity_even(r));                   /* PF */
}
static inline uint8_t sub8(uint8_t a, uint8_t b)
{
    const uint8_t r = (uint8_t)(a - b);
    set_flag(R_CF, a < b);
    set_flag(R_OF, ((a ^ b) & (a ^ r) & 0x80) != 0);
    flags_szp8(r);
    return r;
}
#define cmp8(a, b) ((void)sub8((a), (b)))
static inline uint8_t inc8(uint8_t a)
{
    const uint8_t r = (uint8_t)(a + 1);
    set_flag(R_OF, a == 0x7f);
    flags_szp8(r);
    return r;
}
static inline uint8_t rd8(uint32_t va) { return (uint8_t)MEM_RD(va, 1); }
static inline void wr8(uint32_t va, uint8_t v) { MEM_WR(va, 1, v); }

/* OR r8, r8 / XOR-style result flags of an 8-bit value: CF = OF = 0, SF, ZF, PF. */
static inline void test8(uint8_t a)
{
    set_flag(R_CF, false);
    set_flag(R_OF, false);
    flags_szp8(a);
}
/* DEC r16: OF, SF, ZF, PF; CF is left alone. */
static inline uint16_t dec16(uint16_t a)
{
    const uint16_t r = (uint16_t)(a - 1);
    set_flag(R_OF, a == 0x8000);
    flags_szp16(r);
    return r;
}

/* SAR r32, n for n >= 2: CF = the last bit shifted out, SF, ZF, PF; OF stays as it was. */
static inline uint32_t sar32(uint32_t a, unsigned n)
{
    set_flag(R_CF, (((int32_t)a >> (n - 1)) & 1) != 0);
    const uint32_t r = (uint32_t)((int32_t)a >> n);
    flags_szp32(r);
    return r;
}

/* TEST r32, mask / TEST r16, mask: CF = OF = 0, SF, ZF, PF of the AND. */
static inline void test32(uint32_t a, uint32_t mask)
{
    set_flag(R_CF, false);
    set_flag(R_OF, false);
    flags_szp32(a & mask);
}
static inline void test16m(uint16_t a, uint16_t mask)
{
    set_flag(R_CF, false);
    set_flag(R_OF, false);
    flags_szp16((uint16_t)(a & mask));
}

/* DEC r32: OF, SF, ZF, PF; CF is left alone. */
static inline uint32_t dec32(uint32_t a)
{
    const uint32_t r = a - 1;
    set_flag(R_OF, a == 0x80000000u);
    flags_szp32(r);
    return r;
}
#define cmp32(a, b) ((void)sub32((a), (b)))

static inline uint16_t ror16(uint16_t v, unsigned n) { n &= 15; return (uint16_t)(v >> n | v << ((16 - n) & 15)); }

/* CMP/SUB r16, x: result, and CF, OF, SF, ZF, PF. */
static inline uint16_t sub16(uint16_t a, uint16_t b)
{
    const uint16_t r = (uint16_t)(a - b);
    set_flag(R_CF, a < b);
    set_flag(R_OF, ((a ^ b) & (a ^ r) & 0x8000) != 0);
    flags_szp16(r);
    return r;
}
#define cmp16(a, b) ((void)sub16((a), (b)))
/* NEG r32: CF = (a != 0), the other flags as for 0 - a. */
static inline uint32_t neg32(uint32_t a) { return sub32(0, a); }
/* NEG r16: CF = (a != 0), the other flags as for 0 - a. */
static inline uint16_t neg16(uint16_t a) { return sub16(0, a); }

/* INC r16: OF, SF, ZF, PF; CF is left alone. */
static inline uint16_t inc16(uint16_t a)
{
    const uint16_t r = (uint16_t)(a + 1);
    set_flag(R_OF, a == 0x7fff);
    flags_szp16(r);
    return r;
}

/* OR r16, r16 (the "test for sign" idiom): CF = OF = 0, SF, ZF, PF. */
static inline void test16(uint16_t a)
{
    set_flag(R_CF, false);
    set_flag(R_OF, false);
    flags_szp16(a);
}

/* Conditions of the last flag-setting instruction. */
static inline bool flag(unsigned off) { return RD_REG(off, 1) != 0; }
static inline bool cond_ge(void) { return flag(R_SF) == flag(R_OF); }          /* JGE */
static inline bool cond_l(void) { return flag(R_SF) != flag(R_OF); }           /* JL  */
static inline bool cond_le(void) { return flag(R_ZF) || cond_l(); }            /* JLE */
static inline bool cond_ae(void) { return !flag(R_CF); }                       /* JAE */
static inline bool cond_a(void) { return !flag(R_CF) && !flag(R_ZF); }         /* JA  */

/* REP MOVSB/MOVSD with the direction flag clear (the core sets it only around
 * one copy and clears it right after): n bytes from src to dst, front to
 * back. Writes go through the differential build's recording. */
static inline void copy_forward(uint32_t dst, uint32_t src, uint32_t n)
{
    if (!n) return;
    if ((uint64_t)src + n > RT_MEM_SIZE) rt_bad_access(src, (int)n);
    if ((uint64_t)dst + n > RT_MEM_SIZE) rt_bad_access(dst, -(int)n);
#ifdef RT_DIFF
    if (rt_diff_active) rt_diff_note_range(dst, n);
#endif
    if (dst > src && dst < src + n) {
        for (uint32_t i = 0; i < n; i++) mem[dst + i] = mem[src + i];   /* overlapping: as REP MOVSB does */
    } else {
        memmove(&mem[dst], &mem[src], n);   /* dst below src may overlap too: same as front to back */
    }
}

/* REP STOSB: n bytes of `value` from dst on (direction flag clear). */
static inline void fill_bytes(uint32_t dst, uint8_t value, uint32_t n)
{
    if (!n) return;
    if ((uint64_t)dst + n > RT_MEM_SIZE) rt_bad_access(dst, -(int)n);
#ifdef RT_DIFF
    if (rt_diff_active) rt_diff_note_range(dst, n);
#endif
    memset(&mem[dst], value, n);
}

/* REP STOSD: n dwords of `value` (little-endian) from dst on. */
static inline void fill_dwords(uint32_t dst, uint32_t value, uint32_t n)
{
    if (!n) return;
    if ((uint64_t)dst + 4ull * n > RT_MEM_SIZE) rt_bad_access(dst, -(int)(4 * n));
#ifdef RT_DIFF
    if (rt_diff_active) rt_diff_note_range(dst, 4 * n);
#endif
#ifdef RT_ALIGNED_ACCESS
    for (uint32_t i = 0; i < n; i++) rt_wr32(dst + 4 * i, value);
#else
    for (uint32_t i = 0; i < n; i++) memcpy(&mem[dst + 4 * i], &value, 4);
#endif
}

/* The general registers, for functions written as a translation of their
 * register usage; loaded at the start, stored before returning. */
typedef struct { uint32_t eax, ecx, edx, ebx, ebp, esi, edi; } regs32;
static inline regs32 regs_load(void) { return (regs32){EAX, ECX, EDX, EBX, EBP, ESI, EDI}; }
static inline void regs_store(const regs32 *r)
{
    WR_REG(R_EAX, 4, r->eax); WR_REG(R_ECX, 4, r->ecx); WR_REG(R_EDX, 4, r->edx); WR_REG(R_EBX, 4, r->ebx);
    WR_REG(R_EBP, 4, r->ebp); WR_REG(R_ESI, 4, r->esi); WR_REG(R_EDI, 4, r->edi);
}
/* Low 16 bits of a 32-bit register: read, and write leaving the top alone. */
static inline uint16_t lo16(uint32_t r) { return (uint16_t)r; }
static inline void set_lo16(uint32_t *r, uint16_t v) { *r = (*r & 0xffff0000u) | v; }

/* For a helper's core that runs its register-level worker on a copy of the
 * registers (regs_load): in the differential build the 16-bit halves the
 * worker changed, and the flags, are poisoned (DIFF_POISON below). */
#ifdef RT_DIFF
void rt_diff_poison(unsigned off, unsigned size);
static inline void diff_poison_regs(const regs32 *before, const regs32 *after)
{
    static const unsigned off[7] = {0x0, 0x4, 0x8, 0xc, 0x14, 0x18, 0x1c};
    const uint32_t b[7] = {before->eax, before->ecx, before->edx, before->ebx, before->ebp, before->esi, before->edi};
    const uint32_t a[7] = {after->eax, after->ecx, after->edx, after->ebx, after->ebp, after->esi, after->edi};
    for (int i = 0; i < 7; i++) {
        if ((uint16_t)a[i] != (uint16_t)b[i]) rt_diff_poison(off[i], 2);
        if (a[i] >> 16 != b[i] >> 16) rt_diff_poison(off[i] + 2, 2);
    }
    rt_diff_poison(0x200u, 0xcu);
}
#else
static inline void diff_poison_regs(const regs32 *before, const regs32 *after) { (void)before; (void)after; }
#endif

/* A shared helper without arguments, written as one worker on a register set:
 * `name` (helpers.h) runs it on a copy of the registers, the register-level
 * entry at `addr` on the CPU's registers. */
#define HELPER_NOARGS(addr, name, worker)                                      \
    void name(void)                                                            \
    {                                                                          \
        const regs32 before = regs_load();                                     \
        regs32 r = before;                                                     \
        worker(&r);                                                            \
        diff_poison_regs(&before, &r);                                         \
    }                                                                          \
    HAND_FN(addr)                                                              \
    {                                                                          \
        regs32 r = regs_load();                                                \
        worker(&r);                                                            \
        regs_store(&r);                                                        \
        x86_ret();                                                             \
    }

/* RET: pop the return address (Ghidra keeps it in its EIP slot, 0x284) and
 * report it to the caller's check (RT_CALL). */
static inline void x86_ret(void)
{
    const uint32_t ra = (uint32_t)MEM_RD(ESP, 4);
    WR_REG(0x284, 4, ra);
    WR_REG(R_ESP, 4, ESP + 4);
    RT_RET(ra);
}

/* CALL to another core function (f_<addr>, generated or hand-written): pushes
 * the return address `ret` and runs it, as the generated code does; returns
 * from the calling hand-written function if the callee returned somewhere
 * else (a caller further up dropped the return address). Use only directly
 * in a HAND_FN body. */
#define HAND_CALL(fn, ret)                                                  \
    do {                                                                    \
        WR_REG(R_ESP, 4, ESP - 4);                                          \
        MEM_WR(ESP, 4, (ret));                                              \
        RT_CALL(fn, (ret));                                                 \
    } while (0)

/* PUSH / POP of a dword on the emulated stack. */
static inline void x86_push(uint32_t v) { WR_REG(R_ESP, 4, ESP - 4); MEM_WR(ESP, 4, v); }
static inline uint32_t x86_pop(void) { const uint32_t v = (uint32_t)MEM_RD(ESP, 4); WR_REG(R_ESP, 4, ESP + 4); return v; }

/* PUSHF / POPF: the flags are packed into the word kept in Ghidra's EFLAGS
 * slot (0x280) and pushed, and unpacked again by POPF. */
static inline void x86_pushf(void)
{
    const uint16_t w = (uint16_t)((flag(0x20d) << 14) | (flag(R_OF) << 11) | (flag(0x20a) << 10) |
                                  (flag(0x209) << 9) | (flag(0x208) << 8) | (flag(R_SF) << 7) |
                                  (flag(R_ZF) << 6) | (flag(0x204) << 4) | (flag(0x202) << 2) | flag(R_CF));
    WR_REG(0x280, 2, w);
    WR_REG(R_ESP, 4, ESP - 2);
    MEM_WR(ESP, 2, w);
}
static inline void x86_popf(void)
{
    const uint16_t w = (uint16_t)MEM_RD(ESP, 2);
    WR_REG(0x280, 2, w);
    WR_REG(R_ESP, 4, ESP + 2);
    set_flag(0x20d, (w & 0x4000) != 0);
    set_flag(R_OF, (w & 0x800) != 0);
    set_flag(0x20a, (w & 0x400) != 0);
    set_flag(0x209, (w & 0x200) != 0);
    set_flag(0x208, (w & 0x100) != 0);
    set_flag(R_SF, (w & 0x80) != 0);
    set_flag(R_ZF, (w & 0x40) != 0);
    set_flag(0x204, (w & 0x10) != 0);
    set_flag(0x202, (w & 0x4) != 0);
    set_flag(R_CF, (w & 0x1) != 0);
}
/* PUSHAD / POPAD (POPAD drops the saved ESP). */
static inline void x86_pushad(void)
{
    const uint32_t v[8] = {EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI};
    for (int i = 0; i < 8; i++) {
        WR_REG(R_ESP, 4, ESP - 4);
        MEM_WR(ESP, 4, v[i]);
    }
}
static inline void x86_popad(void)
{
    static const unsigned reg[8] = {R_EDI, R_ESI, R_EBP, 0, R_EBX, R_EDX, R_ECX, R_EAX};
    for (int i = 0; i < 8; i++) {
        const uint32_t v = (uint32_t)MEM_RD(ESP, 4);
        WR_REG(R_ESP, 4, ESP + 4);
        if (i != 3) WR_REG(reg[i], 4, v);
    }
}

/* CALL through a pointer (the handler tables): the target may be another core
 * function or a shell callback. Same rules as HAND_CALL. */
#define HAND_CALLIND(target, ret)                                           \
    do {                                                                    \
        WR_REG(R_ESP, 4, ESP - 4);                                          \
        MEM_WR(ESP, 4, (ret));                                              \
        rt_callind((uint32_t)(target), (ret));                              \
        if (cpu.ret_addr != (ret)) return;                                  \
    } while (0)

/*
 * FILD m32 / FSQRT / FISTP m32 on the dword at `at`, as the generated code does
 * them (Ghidra's p-code, the x87 registers held as doubles): stores and returns
 * the square root of the signed dword v, rounded to nearest (the x87 default).
 * ST0-ST6 end as they were and ST7 holds the old ST6 (the push and the pop
 * rotate the register file); the FPU instruction pointer (0x10ac) is left at
 * `fistp`, the address of the FISTP.
 */
#ifdef ASTRO_NO_FLOAT
/* The same result in whole numbers, for processors without an FPU (a
 * negative v gives 0, the low half of the "integer indefinite"). */
static inline uint32_t isqrt_nearest(int32_t v)
{
    if (v <= 0) return 0;
    uint32_t rest = (uint32_t)v, root = 0, bit = 1u << 30;
    while (bit > rest) bit >>= 2;
    for (; bit; bit >>= 2) {
        if (rest >= root + bit) { rest -= root + bit; root = (root >> 1) + bit; }
        else root >>= 1;
    }
    return root + (rest > root);                 /* above root + 1/2 */
}
#endif
static inline uint32_t x87_isqrt(uint32_t at, int32_t v, uint32_t fistp)
{
#ifndef ASTRO_NO_FLOAT
    const double root = nearbyint(sqrt((double)v));
#endif
    WR_F80(0x1170, RD_F80(0x1160));
    WR_REG(0x10ac, 4, fistp);
#ifdef ASTRO_NO_FLOAT
    const uint32_t r = isqrt_nearest(v);
#else
    const uint32_t r = (uint32_t)(uint64_t)(int64_t)root;
#endif
    wr32(at, r);
    return r;
}

/*
 * Stage C (plain C) calling a register-level core function (generated, or a
 * register-exact replacement): the caller sets the registers the callee reads
 * (WR_REG; re/scripts/boundary_audit.py lists them), then this pushes `ret`
 * as a CALL would and runs it. Plain C cannot unwind, so a callee returning
 * anywhere else is a fatal error.
 */
static inline void core_call(rt_func fn, uint32_t ret)
{
    x86_push(ret);
    fn();
    if (cpu.ret_addr != ret) rt_fail("register-level callee returned elsewhere", __FILE__, __LINE__);
}

/*
 * The shared helpers' plain-C cores (helpers.h) leave the registers alone. In
 * the differential build they poison what the register-level routine would
 * have written (and call sites poison the argument registers the original
 * caller left set), so plain C that still hands a stale register to a
 * register-level callee fails the game-state check instead of passing by
 * chance. Offsets as WR_REG's; DIFF_POISON_FLAGS covers CF PF ZF SF OF (AF is
 * not modelled: the generated code leaves it alone in these routines).
 */
#ifdef RT_DIFF
#define DIFF_POISON(off, size) rt_diff_poison((off), (size))
#else
#define DIFF_POISON(off, size) ((void)0)
#endif
#define DIFF_POISON_FLAGS() DIFF_POISON(0x200u, 0xcu)

#include "helpers.h"

/* The player's hit (0x433bd3) in plain C (contacts.c): the player that
 * 0x46ff80 names (0 or 4) is hit by DL, CX for the spark; EBP's upper half
 * as the original leaves it. True (CF) when it cost the main ship. */
bool hit_player(void);

/* 0x413552 in plain C (frame.c): the palette out through the shell
 * (0x4011ef), called as a register-level function (core_call). */
void palette_out(void);

/* The same through a pointer (a handler table or a record's handler field):
 * the target may be a core function or a shell callback (rt_callind). */
static inline void core_callind(uint32_t target, uint32_t ret)
{
    x86_push(ret);
    rt_callind(target, ret);
    if (cpu.ret_addr != ret) rt_fail("register-level callee returned elsewhere", __FILE__, __LINE__);
}

/*
 * A stage C entry leaves the registers and flags as it found them: then what
 * the original preserves stays preserved for its callers, and the
 * differential build's game-state check poisons what the original computes
 * (recompiler.md, "Game-state check"). Plain C that writes no registers does
 * so by itself; an entry that runs register-level code (core_call) saves them
 * on entry and restores them before its return (ESP excepted).
 */
typedef struct { uint8_t gpr[0x20], flags[0x0c]; } entry_regs;
static inline entry_regs entry_regs_save(void)
{
    entry_regs s;
    memcpy(s.gpr, cpu.r, sizeof s.gpr);
    memcpy(s.flags, cpu.r + 0x200, sizeof s.flags);
    return s;
}
static inline void entry_regs_restore(const entry_regs *s)
{
    for (unsigned off = 0; off < sizeof s->gpr; off++)
        if (!(off >= R_ESP && off < R_ESP + 4)) cpu.r[off] = s->gpr[off];
    memcpy(cpu.r + 0x200, s->flags, sizeof s->flags);
}

/* Startup check that the generated core was made with the current list of
 * replacements (replaced.h); false with a message otherwise. */
bool core_check_replaced(void);
