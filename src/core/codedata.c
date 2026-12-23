/*
 * The data the core keeps inside its code section, as C tables: the command
 * table (0x408c59, read by Core_Dispatch) and the two tables of the option
 * screens (0x4455f4, 0x4457ee). These are the only bytes of the code section
 * read before anything writes them (logged over every recording and the fuzz
 * check); the fields the game patches into its own instructions all start at
 * 0 and are written before they are read, so they stay where they are in the
 * emulated memory. The default build therefore does not load the code image
 * (ASTRO_TEXT.BIN); the differential build still does, for the generated
 * code it checks against.
 */
#include "core.h"

typedef struct {
    uint32_t va;
    uint32_t n;                 /* dwords */
    const uint32_t *v;
} code_table;

/* 0x408c59: the commands' routines by index (0x556ae4), 0 for none. */
static const uint32_t k_commands[23] = {
    0x408cc2, 0x408d06, 0x408d58, 0x408daa, 0x408dfc, 0x408e4e, 0x408ea0, 0x408ceb,
    0,        0x4443ae, 0x40b8d5, 0x40cd0f, 0x40dd09, 0x408fd2, 0x413797, 0x446195,
    0x41103c, 0x412249, 0x41308d, 0x40e24d, 0x40f8ba, 0x410a70, 0x44607a,
};
/* 0x4455f4: the players' line of the start screen, by the number of players
 * (0x4455e0). */
static const uint32_t k_players_lines[2] = {0x51587c, 0x515893};
/* 0x4457ee: the controls screen's scheme names, by the scheme's offset
 * (0x4457db). */
static const uint32_t k_scheme_names[6] = {0x51598d, 0x5159a4, 0x5159bb, 0x5159d2, 0x5159e9, 0x515a00};

static const code_table k_tables[] = {
    {0x408c59, 23, k_commands},
    {0x4455f4, 2, k_players_lines},
    {0x4457ee, 6, k_scheme_names},
};

#ifdef RT_DIFF
/* Differential builds: every byte of the tables against the code image,
 * once it is loaded (the command table's routines are not checked per call,
 * and most commands are never issued). */
void codedata_check(void)
{
    for (size_t t = 0; t < sizeof k_tables / sizeof k_tables[0]; t++)
        for (uint32_t i = 0; i < k_tables[t].n; i++)
            if (k_tables[t].v[i] != rd32(k_tables[t].va + 4 * i))
                rt_fail("a table of codedata.c differs from the code image", __FILE__, __LINE__);
}
#endif

/* The dword at `va` in one of the tables (any byte offset, as the original's
 * reads); a read outside them would be of the code itself. */
uint32_t code_rd32(uint32_t va)
{
    for (size_t t = 0; t < sizeof k_tables / sizeof k_tables[0]; t++) {
        const code_table *c = &k_tables[t];
        if (va >= c->va && va + 4 <= c->va + 4 * c->n) {
            const uint32_t off = va - c->va;
            uint32_t v = 0;
            for (uint32_t i = 0; i < 4; i++)
                v |= ((c->v[(off + i) / 4] >> (8 * ((off + i) % 4))) & 0xffu) << (8 * i);
            return v;
        }
    }
    rt_fail("a read of the code section outside its tables", __FILE__, __LINE__);
}
