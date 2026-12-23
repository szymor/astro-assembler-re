/*
 * Reading the controls from the keyboard (Input_KeyboardP1/P2_Layout1-4, the
 * keyboard sets of the control reader table at player 1's `readers`): each of the six
 * keys of one of the four layouts (G_KEY_LAYOUTS, six key codes each) has its
 * 2-bit history looked up in G_KEY_HISTORY and stored in the player's control
 * words (P1_CONTROLS / P2_CONTROLS). Eight entry points share the body: they
 * differ only in the layout (the original jumps into the common code).
 */
#include "core.h"

/* ESI = the layout's list; dest[i] = the history of key list[i]. Leaves ESI
 * after the list, EDI = the history table, EAX = the last history, the flags
 * of XOR EAX, EAX. */
static void bind_keys(uint32_t esi, const uint32_t dest[6])
{
    const uint32_t table = G_KEY_HISTORY;
    uint32_t eax = 0;
    for (unsigned i = 0; i < 6; i++) {
        eax = rd8(table + rd8(esi + i));
        wr16(dest[i], (uint16_t)eax);
    }
    flags_szp32(0);
    set_flag(R_CF, false);
    set_flag(R_OF, false);
    WR_REG(R_ESI, 4, esi + 6);
    WR_REG(R_EDI, 4, table);
    WR_REG(R_EAX, 4, eax);
    x86_ret();
}

/* A layout lists its keys as left, right, up, down, fire, fire 2. */
#define LAYOUT_ORDER(c) {c + CTRL_LEFT, c + CTRL_RIGHT, c + CTRL_UP, c + CTRL_DOWN, c + CTRL_FIRE, c + CTRL_FIRE2}
static const uint32_t k_dest_p1[6] = LAYOUT_ORDER(P1_CONTROLS);
static const uint32_t k_dest_p2[6] = LAYOUT_ORDER(P2_CONTROLS);

/* Player 1's keys from the lists at 0x46f450, 0x46f456, 0x46f45c and 0x46f462
 * (0x416ba1, 0x416ba8, 0x416baf, 0x416bb6) and player 2's (0x416bff, 0x416c06,
 * 0x416c0d, 0x416c14). */
HAND_FN(416ba1) { bind_keys(G_KEY_LAYOUTS + 0 * 6, k_dest_p1); }
HAND_FN(416ba8) { bind_keys(G_KEY_LAYOUTS + 1 * 6, k_dest_p1); }
HAND_FN(416baf) { bind_keys(G_KEY_LAYOUTS + 2 * 6, k_dest_p1); }
HAND_FN(416bb6) { bind_keys(G_KEY_LAYOUTS + 3 * 6, k_dest_p1); }
HAND_FN(416bff) { bind_keys(G_KEY_LAYOUTS + 0 * 6, k_dest_p2); }
HAND_FN(416c06) { bind_keys(G_KEY_LAYOUTS + 1 * 6, k_dest_p2); }
HAND_FN(416c0d) { bind_keys(G_KEY_LAYOUTS + 2 * 6, k_dest_p2); }
HAND_FN(416c14) { bind_keys(G_KEY_LAYOUTS + 3 * 6, k_dest_p2); }

/*
 * Keys_Read (0x40b7e4), register-exact (the menus call it too): the shell's
 * Input_ReadKeyboard (0x401091, through Core_CallShell) fills the key state
 * (G_KEY_STATE, 256 bytes, bit 7 = down); then each key's history byte
 * shifts in its state, a dword (four keys) at a time: ((history << 1) &
 * 0x03030303) | ((state & 0x80808080) >> 7). The doubled dword carries a
 * key's bit 7 into the next key's bit 0, as the original. Leaves ESI after
 * the state, EDI after the history, ECX = 0, EAX and EBX the last dword's
 * values, and the flags of the last DEC ECX (CF from the OR, clear).
 */
HAND_FN(40b7e4)
{
    wr32(0x46ffb0u, 0x401091u);
    core_call(f_408cb5, 0x40b7f3u);
    uint32_t eax = 0, ebx = 0;
    for (uint32_t i = 0; i < 0x100; i += 4) {
        eax = (rd32(G_KEY_STATE + i) & 0x80808080u) >> 7;
        ebx = (rd32(G_KEY_HISTORY + i) * 2) & 0x03030303u;
        eax |= ebx;
        wr32(G_KEY_HISTORY + i, eax);
    }
    set_flag(R_CF, false);
    (void)dec32(1);
    WR_REG(R_EAX, 4, eax); WR_REG(R_EBX, 4, ebx); WR_REG(R_ECX, 4, 0);
    WR_REG(R_ESI, 4, G_KEY_STATE + 0x100); WR_REG(R_EDI, 4, G_KEY_HISTORY + 0x100);
    x86_ret();
}
