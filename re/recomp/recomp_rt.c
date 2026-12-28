/* Runtime support for generated code (see recomp_rt.h). */
#include "recomp_rt.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

rt_cpu cpu;
#ifndef ASTRO_LOW_MEMORY
uint8_t *mem;
#endif
#ifdef RT_ALIGNED_ACCESS
uint32_t rt_rd32_bytes(uint32_t a)
{
    const uint8_t *p = &mem[a];
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
void rt_wr32_bytes(uint32_t a, uint32_t v)
{
    uint8_t *p = &mem[a];
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
#endif

_Noreturn void rt_fail(const char *msg, const char *file, int line)
{
    fprintf(stderr, "recomp: %s (%s:%d) EIP-ish: ret=%08x ESP=%08x\n", msg, file, line, cpu.ret_addr, ESP);
    abort();
}

_Noreturn void rt_bad_access(uint32_t addr, int size)
{
    fprintf(stderr, "recomp: %s of %d bytes outside emulated memory at %08x\n",
            size < 0 ? "write" : "read", size < 0 ? -size : size, addr);
    abort();
}

_Noreturn void rt_divide_error(void)
{
    fprintf(stderr, "recomp: divide error (#DE)\n");
    abort();
}

_Noreturn void rt_bad_return(uint32_t expected, uint32_t got)
{
    fprintf(stderr, "recomp: RET popped %08x, CALL expected %08x (return address manipulated?)\n", got, expected);
    abort();
}

static int cmp_entry(const void *a, const void *b)
{
    const uint32_t x = ((const rt_func_entry *)a)->addr, y = ((const rt_func_entry *)b)->addr;
    return x < y ? -1 : x > y;
}

/* The function at `addr`, or NULL. The table is sorted on first use (the
 * generated one already is; the default build's follows replaced.h). */
rt_func rt_lookup(uint32_t addr)
{
    static rt_func_entry *sorted;
    if (!sorted) {
        sorted = malloc(rt_func_count * sizeof *sorted);
        if (!sorted) { fprintf(stderr, "recomp: out of memory\n"); abort(); }
        memcpy(sorted, rt_func_table, rt_func_count * sizeof *sorted);
        qsort(sorted, rt_func_count, sizeof *sorted, cmp_entry);
    }
    unsigned lo = 0, hi = rt_func_count;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (sorted[mid].addr == addr) return sorted[mid].fn;
        if (sorted[mid].addr < addr) lo = mid + 1; else hi = mid;
    }
    return NULL;
}

/* Computed call. As with RT_CALL, a callee returning to an outer frame leaves
 * cpu.ret_addr != ret; the generated caller then unwinds (it checks
 * cpu.ret_addr right after this call). */
void rt_callind(uint32_t target, uint32_t ret)
{
    rt_func fn = rt_lookup(target);
    if (fn) {
        fn();
        return;
    }
    if (target >= 0x401000u && target < 0x401244u) {
#ifdef RT_DIFF
        if (rt_diff_active) {
            rt_diff_shell(target);
            host_shell_result(target);
            WR_REG(R_ESP, 4, ESP + 4);
            cpu.ret_addr = ret;
            return;
        }
#endif
        host_shell_call(target);
        host_shell_result(target);
        WR_REG(R_ESP, 4, ESP + 4);        /* emulate the callee's RET */
        cpu.ret_addr = ret;
        return;
    }
    fprintf(stderr, "recomp: computed call to unknown address %08x\n", target);
    abort();
}

void rt_jumpind(uint32_t target)
{
    fprintf(stderr, "recomp: computed jump to unexpected address %08x\n", target);
    abort();
}

/* A function that cannot run in the port (re/unreachable.tsv) was reached:
 * the reason given there no longer holds. */
_Noreturn void rt_unreachable(uint32_t addr)
{
    fprintf(stderr, "recomp: function %08x is listed as unreachable (re/unreachable.tsv) but was called\n", addr);
    abort();
}

void rt_callother(unsigned kind, uint32_t at, ...)
{
    fprintf(stderr, "recomp: special instruction (CALLOTHER %#x) at %08x\n", kind, at);
    abort();
}

#ifdef RT_WATCH
#if defined(_MSC_VER)
#define RT_NOINLINE __declspec(noinline)
#else
#define RT_NOINLINE __attribute__((noinline))
#endif
uint32_t rt_watch_lo, rt_watch_hi;
int rt_watch_byte = -1;
static struct { void *caller; unsigned long count, first; } watch_tab[128];
static unsigned long watch_hits;
static void watch_report(void)
{
    fprintf(stderr, "watch summary (%lu hits); resolve with: addr2line -f -e <binary> <offset>\n", watch_hits);
    for (int i = 0; i < 128 && watch_tab[i].caller; i++)
        fprintf(stderr, "  caller offset %#lx: %lu writes, first at hit %lu\n",
                (unsigned long)((char *)watch_tab[i].caller - (char *)rt_watch) , watch_tab[i].count, watch_tab[i].first);
}
RT_NOINLINE void rt_watch(uint32_t addr, uint64_t value, int size)
{
    void *caller = __builtin_return_address(0);
    if (!watch_hits++) atexit(watch_report);
    for (int i = 0; i < 128; i++) {
        if (!watch_tab[i].caller) { watch_tab[i].caller = caller; watch_tab[i].first = watch_hits; }
        if (watch_tab[i].caller == caller) { watch_tab[i].count++; break; }
    }
}
#endif

#ifdef RT_DIFF
/* ---- differential checking of hand-written functions --------------------- */
int rt_diff_active;
static int diff_phase_ref;                  /* 1 while the generated side runs */
static uint8_t *diff_seen;                  /* bitmap of bytes written so far */
static struct diff_byte { uint32_t addr; uint8_t old, ref; } *diff_log;
static size_t diff_len, diff_cap;

/* Shell callbacks inside a check: the generated side really calls the host
 * once and records the target and the bytes the host wrote; the hand-written
 * side must make the same calls in the same order and gets the recorded
 * writes replayed instead of calling the host again. */
static struct shell_rec { uint32_t target; size_t first, count; uint64_t probe; } *shell_log;
uint64_t (*rt_diff_shell_probe)(uint32_t target, size_t index);
static size_t shell_len, shell_cap, shell_pos;
static struct shell_wr { uint32_t addr; uint8_t val; } *shell_wr;
static size_t shell_wr_len, shell_wr_cap;

static int shell_recording;
static const char *diff_cur_name;
static void *grow(void *p, size_t *cap, size_t need, size_t elem)
{
    if (need <= *cap) return p;
    *cap = *cap ? *cap * 2 : 256;
    p = realloc(p, *cap * elem);
    if (!p) { fprintf(stderr, "recomp: out of memory\n"); abort(); }
    return p;
}

void rt_diff_note(uint32_t a, int size)
{
    if (shell_recording) {
        for (int i = 0; i < size; i++) {
            shell_wr = grow(shell_wr, &shell_wr_cap, shell_wr_len + 1, sizeof *shell_wr);
            shell_wr[shell_wr_len++].addr = a + (uint32_t)i;
        }
    }
    for (int i = 0; i < size; i++, a++) {
        if (diff_seen[a >> 3] & (1u << (a & 7))) continue;
        diff_seen[a >> 3] |= (uint8_t)(1u << (a & 7));
        if (diff_len == diff_cap) {
            diff_cap = diff_cap ? diff_cap * 2 : 4096;
            diff_log = realloc(diff_log, diff_cap * sizeof *diff_log);
            if (!diff_log) { fprintf(stderr, "recomp: out of memory\n"); abort(); }
        }
        diff_log[diff_len++] = (struct diff_byte){a, mem[a], 0};
    }
}

void rt_diff_note_range(uint32_t a, uint32_t n)
{
    while (n) {
        const int k = n > 0x40000000u ? 0x40000000 : (int)n;
        rt_diff_note(a, k);
        a += (uint32_t)k;
        n -= (uint32_t)k;
    }
}

void rt_diff_shell(uint32_t target)
{
    if (diff_phase_ref) {
        shell_log = grow(shell_log, &shell_cap, shell_len + 1, sizeof *shell_log);
        struct shell_rec *r = &shell_log[shell_len++];
        r->target = target;
        r->probe = rt_diff_shell_probe ? rt_diff_shell_probe(target, shell_len - 1) : 0;
        r->first = shell_wr_len;
        shell_recording = 1;
        host_shell_call(target);
        shell_recording = 0;
        r->count = shell_wr_len - r->first;
        for (size_t i = r->first; i < shell_wr_len; i++) shell_wr[i].val = mem[shell_wr[i].addr];
        return;
    }
    if (shell_pos >= shell_len || shell_log[shell_pos].target != target) {
        fprintf(stderr, "diff: %s: hand-written version called shell callback %08x (call %zu), generated version %s %08x\n",
                diff_cur_name, target, shell_pos, shell_pos < shell_len ? "called" : "made no more calls, last was",
                shell_pos < shell_len ? shell_log[shell_pos].target : shell_len ? shell_log[shell_len - 1].target : 0);
        abort();
    }
    const struct shell_rec *r = &shell_log[shell_pos++];
    if (rt_diff_shell_probe && rt_diff_shell_probe(target, shell_pos - 1) != r->probe) {
        fprintf(stderr, "diff: %s: memory seen by shell callback %08x (call %zu) differs from the generated version's\n",
                diff_cur_name, target, shell_pos - 1);
        abort();
    }
    for (size_t i = 0; i < r->count; i++) {
        rt_diff_note(shell_wr[r->first + i].addr, 1);
        mem[shell_wr[r->first + i].addr] = shell_wr[r->first + i].val;
    }
}

static void diff_forget(size_t from)
{
    for (size_t i = from; i < diff_len; i++) diff_seen[diff_log[i].addr >> 3] = 0;
    diff_len = from;
}

static struct diff_stat { uint32_t addr; const char *name; unsigned long calls, nested, unchecked; } diff_stats[512];

static struct diff_stat *diff_stat_for(uint32_t addr, const char *name)
{
    for (int i = 0; i < 512; i++) {
        if (!diff_stats[i].name) { diff_stats[i].addr = addr; diff_stats[i].name = name; }
        if (diff_stats[i].addr == addr) return &diff_stats[i];
    }
    return NULL;
}

static void diff_report(void)
{
    for (int i = 0; i < 512 && diff_stats[i].name; i++)
        if (diff_stats[i].unchecked)
            fprintf(stderr, "diff: %s (%06x): %lu calls run unchecked (dispatcher); %lu more inside other checks\n",
                    diff_stats[i].name, diff_stats[i].addr, diff_stats[i].unchecked, diff_stats[i].nested);
        else
            fprintf(stderr, "diff: %s (%06x): %lu calls checked, identical; %lu more inside other checks\n",
                    diff_stats[i].name, diff_stats[i].addr, diff_stats[i].calls, diff_stats[i].nested);
}

static const char *reg_name(unsigned off)
{
    static const struct { unsigned off; const char *name; } k[] = {
        {0x00, "EAX"}, {0x04, "ECX"}, {0x08, "EDX"}, {0x0c, "EBX"}, {0x10, "ESP"}, {0x14, "EBP"},
        {0x18, "ESI"}, {0x1c, "EDI"}, {0x200, "CF"}, {0x202, "PF"}, {0x204, "AF"}, {0x206, "ZF"},
        {0x207, "SF"}, {0x20a, "DF"}, {0x20b, "OF"}, {0x284, "EIP"}};
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++)
        if (off >= k[i].off && off < k[i].off + (k[i].off < 0x200 ? 4u : k[i].off == 0x284 ? 4u : 1u)) return k[i].name;
    return "?";
}

static void diff_init(void)
{
    if (diff_seen) return;
    diff_seen = calloc(RT_MEM_SIZE / 8, 1);
    if (!diff_seen) { fprintf(stderr, "recomp: out of memory\n"); abort(); }
    atexit(diff_report);
}

void rt_diff_pass(rt_func ref, rt_func hand, uint32_t addr, const char *name)
{
    diff_init();
    struct diff_stat *st = diff_stat_for(addr, name);
    if (rt_diff_active) {                    /* inside a check: that check's side */
        if (st && !diff_phase_ref) st->nested++;
        (diff_phase_ref ? ref : hand)();
        return;
    }
    if (st) st->unchecked++;
    hand();
}

/* Memory the game-state checks ignore (scratch whose old value no one reads). */
static struct { uint32_t lo, hi; } diff_scratch[64];
static unsigned diff_nscratch;
void rt_diff_add_scratch(uint32_t lo, uint32_t hi)
{
    if (diff_nscratch < sizeof diff_scratch / sizeof diff_scratch[0]) {
        diff_scratch[diff_nscratch].lo = lo;
        diff_scratch[diff_nscratch].hi = hi;
        diff_nscratch++;
    }
}
static int diff_is_scratch(uint32_t a)
{
    for (unsigned i = 0; i < diff_nscratch; i++)
        if (a >= diff_scratch[i].lo && a < diff_scratch[i].hi) return 1;
    return 0;
}

static void diff_check(rt_func ref, rt_func hand, uint32_t addr, const char *name, int state_only);
void rt_diff_check(rt_func ref, rt_func hand, uint32_t addr, const char *name) { diff_check(ref, hand, addr, name, 0); }
void rt_diff_check_state(rt_func ref, rt_func hand, uint32_t addr, const char *name) { diff_check(ref, hand, addr, name, 1); }

/* The register bytes and flags a game-state check deals with: the general
 * registers except ESP, and the flags except DF (always clear). */
static int diff_state_reg(unsigned off)
{
    if (off < 0x20) return !(off >= R_ESP && off < R_ESP + 4);
    return off == 0x200 || off == 0x202 || off == 0x204 || off == 0x206 || off == 0x207 || off == 0x20b;
}

void rt_diff_poison(unsigned off, unsigned size)
{
    static uint32_t poison = 0x7f4a7c15u;
    for (unsigned k = off; k < off + size && k < sizeof cpu.r; k++) {
        if (k >= 0x200 && (!diff_state_reg(k) || k == 0x204)) continue;   /* AF: not modelled */
        poison = poison * 1664525u + 1013904223u;
        cpu.r[k] = k >= 0x200 ? (uint8_t)(poison >> 16 & 1) : (uint8_t)(poison >> 16);
    }
}

static void diff_check(rt_func ref, rt_func hand, uint32_t addr, const char *name, int state_only)
{
    if (rt_diff_active) {                    /* nested: same side as the outer call */
        struct diff_stat *n = diff_stat_for(addr, name);
        if (n && !diff_phase_ref) n->nested++;
        (diff_phase_ref ? ref : hand)();
        return;
    }
    diff_init();
    struct diff_stat *st = diff_stat_for(addr, name);

    static rt_cpu before, after_ref;
    shell_len = shell_wr_len = shell_pos = 0;
    diff_cur_name = name;
    before = cpu;
    rt_diff_active = 1;
    diff_phase_ref = 1;
    ref();
    diff_phase_ref = 0;
    after_ref = cpu;
    size_t nref = diff_len;
    for (size_t i = 0; i < nref; i++) {      /* remember the results, then undo */
        diff_log[i].ref = mem[diff_log[i].addr];
    }
    for (size_t i = nref; i-- > 0;) mem[diff_log[i].addr] = diff_log[i].old;
    cpu = before;
    hand();
    rt_diff_active = 0;
    if (shell_pos != shell_len) {
        fprintf(stderr, "diff: %s: hand-written version made %zu shell calls, generated version %zu\n", name, shell_pos, shell_len);
        abort();
    }

    unsigned long call = st ? ++st->calls : 0;
    int bad = 0;
    for (unsigned off = 0; off < sizeof cpu.r; off++) {
        if (cpu.r[off] == after_ref.r[off]) continue;
        /* Game state: ESP counts, and the registers and flags the generated
         * version left as they were (callers may keep relying on those);
         * what it changed is poisoned below. */
        if (state_only && !(off >= R_ESP && off < R_ESP + 4) &&
            !(diff_state_reg(off) && after_ref.r[off] == before.r[off])) continue;
        if (bad++ < 16)
            fprintf(stderr, "diff: %s call %lu: register byte %#x (%s): generated %02x, hand-written %02x\n",
                    name, call, off, reg_name(off), after_ref.r[off], cpu.r[off]);
    }
    if (cpu.ret_addr != after_ref.ret_addr) {
        bad++;
        fprintf(stderr, "diff: %s call %lu: return address generated %08x, hand-written %08x\n", name, call,
                after_ref.ret_addr, cpu.ret_addr);
    }
    const uint32_t esp = (uint32_t)RD_REG(R_ESP, 4);
    for (size_t i = 0; i < diff_len; i++) {
        const uint32_t a = diff_log[i].addr;
        if (a < esp && a >= esp - 0x10000u) continue;        /* dead stack */
        if (state_only && diff_is_scratch(a)) continue;
        const uint8_t want = i < nref ? diff_log[i].ref : diff_log[i].old;
        if (mem[a] == want) continue;
        if (bad++ < 32)
            fprintf(stderr, "diff: %s call %lu: memory %08x: generated %02x, hand-written %02x\n", name, call, a,
                    want, mem[a]);
    }
    /* Entries before nref were written by the generated version (and maybe
     * by the hand-written one): the result must be the generated value. Later
     * entries were written by the hand-written version only: they must still
     * hold their old value. */
    diff_forget(0);
    if (state_only) {
        /* The callers must not use what the subsystem computes in registers
         * or flags: what the generated version changed is poisoned, so a
         * caller that uses it diverges (and the replay hashes show it). What
         * it left alone was checked above and stays. */
        static uint32_t poison = 0x9e3779b9u;
        for (unsigned off = 0; off < sizeof cpu.r; off++) {
            if (!diff_state_reg(off) || after_ref.r[off] == before.r[off]) continue;
            poison = poison * 1664525u + 1013904223u;
            cpu.r[off] = off >= 0x200 ? (uint8_t)(poison >> 16 & 1) : (uint8_t)(poison >> 16);
        }
    }
    if (bad) {
        fprintf(stderr, "diff: %s (%06x) differs from the generated version (call %lu)\n", name, addr, call);
        abort();
    }
}
#endif

#ifdef RT_PROFILE
/* ---- call counts of generated functions ------------------------------------ */
#define PROF_LO 0x401000u
#define PROF_HI 0x449000u
static unsigned long *prof_count;

static void profile_write(void)
{
    const char *path = getenv("ASTRO_PROFILE_OUT");
    FILE *f = path ? fopen(path, "a") : NULL;
    if (!f) return;
    for (uint32_t a = PROF_LO; a < PROF_HI; a++)
        if (prof_count[a - PROF_LO]) fprintf(f, "%x %lu\n", a, prof_count[a - PROF_LO]);
    fclose(f);
}

void rt_profile_enter(uint32_t addr)
{
    if (!prof_count) {
        prof_count = calloc(PROF_HI - PROF_LO, sizeof *prof_count);
        if (!prof_count) { fprintf(stderr, "recomp: out of memory\n"); abort(); }
        atexit(profile_write);
    }
    if (addr >= PROF_LO && addr < PROF_HI) prof_count[addr - PROF_LO]++;
}
#endif

#ifdef RT_TEXTLOG
static uint8_t textlog_rw[0x46a558 - 0x401000];          /* 1 read, 2 written */
static void textlog_dump(void)
{
    const char *path = getenv("ASTRO_TEXTLOG");
    if (!path) return;
    FILE *f = fopen(path, "ab");
    if (!f) return;
    for (uint32_t i = 0; i < sizeof textlog_rw; i++)
        if (textlog_rw[i]) fprintf(f, "%06x %d\n", 0x401000 + i, textlog_rw[i]);
    fclose(f);
}
void rt_textlog(uint32_t a, int size, int write)
{
    static int registered;
    if (!registered) { registered = 1; atexit(textlog_dump); }
    static long trap = -1;
    if (trap == -1) { const char *t = getenv("ASTRO_TEXTLOG_TRAP"); trap = t ? strtol(t, NULL, 16) : 0; }
    for (int i = 0; i < size; i++)
        if (a + (uint32_t)i >= 0x401000u && a + (uint32_t)i < 0x46a558u) {
            uint8_t *b = &textlog_rw[a + (uint32_t)i - 0x401000u];
            if (!write && !(*b & 2)) *b |= 4;               /* read before any write */
            *b |= (uint8_t)(write ? 2 : 1);
            if (trap && a + (uint32_t)i == (uint32_t)trap) abort();
        }
}
#endif
