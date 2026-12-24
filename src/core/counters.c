/*
 * Per-player counters, timers and set-up stores. Each step
 * keeps the flags of the instruction it is (see core.h).
 */
#include "core.h"

/*
 * 41b710 / 41b9b6: the first `count` active entries (word 0 non-zero) of a list
 * with the given stride get word 0 reloaded from the word at offset 1 of the
 * frame their field `frame_at` selects in the table at `frames`.
 */
static void reload_entries(uint32_t count_at, uint32_t base, uint32_t stride, uint32_t frame_at, uint32_t frames)
{
    uint16_t cx = 0;
    test16(rd16(count_at));
    cx = rd16(count_at);
    WR_REG(R_ECX, 2, cx);
    if (cx) {
        uint32_t edi = base;
        WR_REG(R_EDI, 4, edi);
        edi = add32(edi, stride);
        do {
            cmp16(rd16(edi), 0);
            if (!flag(R_ZF)) {
                const uint32_t esi0 = rd16(edi + frame_at);
                const uint32_t esi = rd32(esi0 + frames);
                WR_REG(R_ESI, 4, esi);
                const uint16_t bx = rd16(esi + 1);
                WR_REG(R_EBX, 2, bx);
                wr16(edi, bx);
                cx = dec16(cx);
                if (flag(R_ZF)) break;
            }
            edi = add32(edi, stride);
        } while (1);
        WR_REG(R_ECX, 2, cx);
        WR_REG(R_EDI, 4, edi);
    }
    x86_ret();
}
HAND_FN(41b710) { reload_entries(BULLETS_COUNT, BULLETS, sizeof(bullet_record), 0xa, BULLET_KINDS); }
HAND_FN(41b9b6) { reload_entries(HAZARDS_COUNT, HAZARDS, sizeof(hazard_record), 0x16, HAZARD_KINDS); }
