/* Random numbers. */
#include "core.h"

/*
 * Core_Random (0x408f8c): the next 16-bit random number, in AX and as the new
 * seed. The seed is multiplied by 13 and rotated right by 2, then both players'
 * positions, the game time and both scores are added, so the sequence depends
 * on how the game is played (the reason recordings must replay every input).
 *
 * Leaves the flags of the last addition and the upper half of EAX unchanged.
 */
static const uint32_t k_mixed_in[] = {P1_X, P1_Y, P1_X + PLAYER_STRIDE, P1_Y + PLAYER_STRIDE,
                                      G_GAME_TIME, P1_SCORE, P1_SCORE + PLAYER_STRIDE};
#define MIXED_IN (sizeof k_mixed_in / sizeof k_mixed_in[0])

uint16_t core_random(void)
{
    uint16_t x = ror16((uint16_t)(rd16(G_RANDOM_SEED) * 13u), 2);
    for (unsigned i = 0; i < MIXED_IN; i++) x = (uint16_t)(x + rd16(k_mixed_in[i]));
    wr16(G_RANDOM_SEED, x);
    DIFF_POISON(R_EAX, 2);
    DIFF_POISON_FLAGS();
    return x;
}

HAND_FN(408f8c)
{
    const uint16_t x = core_random(), last = rd16(k_mixed_in[MIXED_IN - 1]);
    add16((uint16_t)(x - last), last);                   /* the flags of the last addition */
    set_ax(x);
    x86_ret();
}
