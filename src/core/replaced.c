/*
 * The list of hand-written core functions (replaced.h): in differential builds
 * the wrappers that check each against its generated version; with the
 * generated reference linked, the check that it matches the list; without it
 * (the default build), the table of the functions computed calls can reach.
 */
#include "core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef RT_DIFF
#define HAND(addr, name)                                                    \
    void hand_##addr(void);                                                 \
    void f_##addr(void) { rt_diff_check(ref_##addr, hand_##addr, 0x##addr, #name); }
#define HAND_UNCHECKED(addr, name)                                          \
    void hand_##addr(void);                                                 \
    void f_##addr(void) { rt_diff_pass(ref_##addr, hand_##addr, 0x##addr, #name); }
#define HAND_STATE(addr, name)                                              \
    void hand_##addr(void);                                                 \
    void f_##addr(void) { rt_diff_check_state(ref_##addr, hand_##addr, 0x##addr, #name); }
#include "replaced.h"
#undef HAND
#undef HAND_UNCHECKED
#undef HAND_STATE
#endif

#ifndef ASTRO_GENERATED
/* Every hand-written function by address (rt_lookup sorts the table on
 * first use). Computed calls reach only these: the core's other functions
 * cannot run in the port (re/unreachable.tsv), and a computed call to one
 * aborts (rt_callind). */
const rt_func_entry rt_func_table[] = {
#define HAND(addr, name) {0x##addr##u, f_##addr},
#define HAND_UNCHECKED(addr, name) HAND(addr, name)
#define HAND_STATE(addr, name) HAND(addr, name)
#include "replaced.h"
#undef HAND
#undef HAND_UNCHECKED
#undef HAND_STATE
};
const unsigned rt_func_count = sizeof rt_func_table / sizeof rt_func_table[0];

bool core_check_replaced(void) { return true; }
#else
static int cmp_u32(const void *a, const void *b)
{
    const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

bool core_check_replaced(void)
{
    uint32_t list[] = {
#define HAND(addr, name) 0x##addr,
#define HAND_UNCHECKED(addr, name) 0x##addr,
#define HAND_STATE(addr, name) 0x##addr,
#include "replaced.h"
#undef HAND
#undef HAND_UNCHECKED
#undef HAND_STATE
        0};
    size_t n = sizeof list / sizeof list[0] - 1;
    qsort(list, n, sizeof list[0], cmp_u32);
    char want[4096] = "", item[16];
    for (size_t i = 0; i < n; i++) {
        snprintf(item, sizeof item, i ? " %x" : "%x", (unsigned)list[i]);
        strncat(want, item, sizeof want - strlen(want) - 1);
    }
    if (strcmp(want, GEN_REPLACED) == 0) return true;
    fprintf(stderr, "The generated core does not match src/core/replaced.h (generated: \"%s\", list: \"%s\"):\n"
                    "regenerate it (re/recomp/recomp.py --replaced src/core/replaced.h, see docs/recompiler.md).\n",
            GEN_REPLACED, want);
    return false;
}
#endif
