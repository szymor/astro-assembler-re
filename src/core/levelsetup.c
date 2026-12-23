/*
 * The start-up's relocation of the game data (command 7) and the levels'
 * set-up (commands 1..6): the background layers' buffers and the level's
 * graphics pointers, the game's state cleared, the players' start, the
 * background run on for a few frames, then the level played (Core_RunLevel).
 * Plain C over the register-level helpers, every CALL made with the
 * original's registers and return address (see core.h).
 */
#include "core.h"

#define G_DATA      0x556ac8u   /* dword: where the game data starts */
#define G_DATA_END  0x556ad0u   /* dword: and ends */
#define G_LEVEL     0x4c1d98u   /* dword: the level being played (1..6) */

/* A store of a constant: MOV [addr], value, `size` bytes; `reloc`: the
 * value plus the game data's start, through EDX (MOV EDX, value; ADD EDX,
 * [0x556ac8]; MOV [addr], EDX). */
typedef struct { uint32_t addr, value; uint8_t size; bool reloc; } store;
#define D(a, v) {a, v, 4, false}
#define W(a, v) {a, v, 2, false}
#define B(a, v) {a, v, 1, false}
#define R(a, v) {a, v, 4, true}

static void store_all(const store *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        uint32_t v = s[i].value;
        if (s[i].reloc) WR_REG(R_EDX, 4, v += rd32(G_DATA));
        if (s[i].size == 4) wr32(s[i].addr, v);
        else if (s[i].size == 2) wr16(s[i].addr, (uint16_t)v);
        else wr8(s[i].addr, (uint8_t)v);
    }
}
#define STORE_ALL(t) store_all(t, sizeof t / sizeof t[0])

/* ---- Core_PrefaultMemory (0x408ef2) ---------------------------------------- */

/*
 * The game data (ESI up to ECX), the code (0x408c44, 0xfc58 dwords) and the
 * data (0x46ff3c, 0x2f49d dwords) read through (LODSD), then the shell
 * callback at 0x46ffb0 called; EBX times. Keeps ESI and ECX; EAX the last
 * dword read (then as the callback leaves it), EBX 0; the callback sees the
 * flags of the SHR (it saves them).
 */
HAND_FN(408ef2)
{
    do {
        x86_push(ECX);
        x86_push(ESI);
        const uint32_t diff = ECX - ESI, n = diff >> 2;      /* SUB ECX, ESI; SHR ECX, 2 */
        set_flag(R_CF, (diff & 2) != 0);
        set_flag(R_OF, (diff & 0x80000000u) != 0);          /* (as the recompiled SHR by 2 leaves it) */
        flags_szp32(n);
        if (n) WR_REG(R_EAX, 4, rd32(ESI + 4 * (n - 1)));
        WR_REG(R_EAX, 4, rd32(0x408c44u + 4 * (0xfc58 - 1)));
        WR_REG(R_EAX, 4, rd32(0x46ff3cu + 4 * (0x2f49d - 1)));
        WR_REG(R_ESI, 4, 0x46ff3cu + 4 * 0x2f49d);
        WR_REG(R_ECX, 4, 0);
        core_call(f_408cb5, 0x408f18u);
        WR_REG(R_ESI, 4, x86_pop());
        WR_REG(R_ECX, 4, x86_pop());
        WR_REG(R_EBX, 4, dec32(EBX));
    } while (!flag(R_ZF));
    x86_ret();
}

/* ---- command 7: the start-up (0x408ceb) ------------------------------------ */

/* 0x408f1e: the screens at the data's start (0x55c7f4, and 0xfa00 on at
 * 0x55c7f8), the rotation table (0x4434c4), and the pointers in two tables
 * of the game data (0x130b and 0x1359 records of 8 bytes) made absolute. */
static void relocate(void)
{
    const uint32_t base = rd32(G_DATA);
    WR_REG(R_EAX, 4, base);
    wr32(0x55c7f4u, EAX);
    WR_REG(R_EAX, 4, EAX + 0xfa00);
    wr32(0x55c7f8u, EAX);
    WR_REG(R_ECX, 4, rd32(0x4b94b0u));
    WR_REG(R_EBP, 4, 0x4b94a4u);
    core_call(f_4434c4, 0x408f45u);
    static const struct { uint32_t add, at, n; } k_tables[] = {{0x2b6701u, 0x2c3565u, 0x130b}, {0x2ccdb9u, 0x2d9d95u, 0x1359}};
    for (size_t t = 0; t < 2; t++) {
        const uint32_t add = k_tables[t].add + base;
        uint32_t at = k_tables[t].at + base;
        for (uint32_t i = 0; i < k_tables[t].n; i++, at += 8) wr32(at, rd32(at) + add);
    }
}

HAND_FN(408ceb)
{
    const entry_regs regs = entry_regs_save();
    relocate();
    entry_regs_restore(&regs);
    x86_ret();
}

/* ---- the levels' set-up ----------------------------------------------------- */

/*
 * The background layers' buffers after the game data (dword-aligned): layer
 * A (0x4b1f70, 0xa410 dwords of 0 then as many of -1), B (0x4b1fa0, 0x8340
 * and 0x8340, or 0x8340 and none when there is no C) and C (0x4b1fc4, 0x8340
 * and none); `calls`: the three CALLs of 0x40982e. Then 0x4b1f6c.
 */
static void layer_buffers(bool layer_c, uint32_t extra, const uint32_t calls[3], uint32_t flag6c)
{
    WR_REG(R_EAX, 4, (rd32(G_DATA_END) - rd32(G_DATA) + 3) & 0xfffffffcu);
    wr32(0x4b1f70u, EAX);
    WR_REG(R_EAX, 4, EAX + 0x52080);
    wr32(0x4b1fa0u, EAX);
    if (layer_c) {
        WR_REG(R_EAX, 4, EAX + 0x41a00);
        wr32(0x4b1fc4u, EAX);
        WR_REG(R_EAX, 4, EAX + extra);                      /* (levels 4..6: unused) */
    }
    static const struct { uint32_t at, n, ones; } k_fills[3] = {{0x4b1f70u, 0xa410, 0xa410}, {0x4b1fa0u, 0x8340, 0x8340}, {0x4b1fc4u, 0x8340, 0}};
    for (unsigned i = 0; i < 3; i++) {
        WR_REG(R_ECX, 4, k_fills[i].n);
        WR_REG(R_EDX, 4, layer_c || i == 0 ? k_fills[i].ones : 0);
        WR_REG(R_EDI, 4, rd32(k_fills[i].at));
        core_call(f_40982e, calls[i] + 5);
        if (!layer_c && i == 1) break;
    }
    wr32(0x4b1f6cu, flag6c);
}

static const store k_pointers1[] = {   /* 27 */
    D(0x49677c, 0x2f2d49), D(0x496970, 0x2f5b0d), D(0x471204, 0x301c04), D(0x471228, 0x301c04),
    D(0x49402c, 0x303561), D(0x4941f0, 0x3495bf), D(0x4711c0, 0x3177c8), D(0x4949b4, 0x341559),
    D(0x4955b4, 0x319bc8), D(0x497110, 0x559cd0), D(0x497938, 0x55ba7c), D(0x49793c, 0x55badc),
    D(0x497940, 0x55bb38), D(0x497944, 0x55bba4), D(0x497948, 0x55bc20), D(0x49794c, 0x55bc78),
    D(0x497950, 0x55bcc0), D(0x497954, 0x55bd0c), D(0x497958, 0x55bd60), D(0x49795c, 0x58d2d6),
    D(0x497960, 0x58db16), D(0x497964, 0x58e496), D(0x497968, 0x58ead6), D(0x49796c, 0x58f1d6),
    D(0x497970, 0x58f996), D(0x497974, 0x5902d6), D(0x497978, 0x590556),
};
static const store k_pointers2[] = {   /* 33 */
    D(0x497158, 0x4cbf25), D(0x497194, 0x4ccb7c), D(0x4971d0, 0x4cd779), D(0x49720c, 0x4ce382),
    D(0x497248, 0x4cefb3), D(0x497284, 0x4cfba8), D(0x4972c0, 0x4cfe50), D(0x4972fc, 0x4cffff),
    D(0x497338, 0x4d016c), D(0x497374, 0x4d02cb), D(0x4973b0, 0x4d03a1), D(0x4973ec, 0x4d0536),
    D(0x497428, 0x4d0c68), D(0x497464, 0x4d13a3), D(0x4974a0, 0x4d169a), D(0x4953f8, 0x4d1873),
    D(0x495406, 0x4e57f3), D(0x495416, 0x4e5e77), D(0x496610, 0x535419), D(0x4966bc, 0x536dff),
    D(0x4966fc, 0x5373af), D(0x496748, 0x536dff), D(0x49681c, 0x537f5b), D(0x496970, 0x5455de),
    D(0x495bf4, 0x4e66e7), D(0x495c00, 0x4e66e7), D(0x495e0c, 0x4e8af1), D(0x471204, 0x4f6e62),
    D(0x471228, 0x4f6e62), D(0x49427c, 0x4f87bf), D(0x4945ac, 0x4fc6bf), D(0x4947b0, 0x50e901),
    D(0x494a8c, 0x51de70),
};
static const store k_pointers3[] = {   /* 21 */
    D(0x4954c4, 0x470a8f), D(0x4954d2, 0x48af0f), D(0x4954e2, 0x48ba67), D(0x4960a0, 0x48cef1),
    D(0x494c8c, 0x4bff0c), D(0x49432c, 0x4cf67c), D(0x494448, 0x4d7773), D(0x4966bc, 0x4df8dc),
    D(0x4966fc, 0x4dfe8c), D(0x496748, 0x4df8dc), D(0x49681c, 0x4e0a38), D(0x496ac4, 0x4ee0bb),
    D(0x496c18, 0x4fd0a4), D(0x4974dc, 0x509926), D(0x497518, 0x50b611), D(0x497554, 0x50b873),
    D(0x497590, 0x50ba9b), D(0x4975cc, 0x50bcf1), D(0x497608, 0x50bf0c), D(0x497644, 0x50c086),
    D(0x497680, 0x50c152),
};
static const store k_pointers4[] = {   /* 27 */
    D(0x4966bc, 0x49700a), D(0x4966fc, 0x4975ba), D(0x496d6c, 0x498166), D(0x4955b4, 0x4056e5),
    D(0x495c40, 0x4e8fb8), D(0x4960a0, 0x44461f), D(0x494a8c, 0x42d076), D(0x494c8c, 0x47763a),
    D(0x49432c, 0x486daa), D(0x494448, 0x48eea1), D(0x497938, 0x523894), D(0x49793c, 0x5238f4),
    D(0x497940, 0x523950), D(0x497944, 0x5239bc), D(0x497948, 0x523a38), D(0x49794c, 0x523a90),
    D(0x497950, 0x523ad8), D(0x497954, 0x523b24), D(0x497958, 0x523b78), D(0x49795c, 0x53fcee),
    D(0x497960, 0x54052e), D(0x497964, 0x540eae), D(0x497968, 0x5414ee), D(0x49796c, 0x541bee),
    D(0x497970, 0x5423ae), D(0x497974, 0x542cee), D(0x497978, 0x542f6e),
};
static const store k_pointers5[] = {   /* 8 */
    D(0x4966bc, 0x478c8c), D(0x4966fc, 0x47923c), D(0x496d6c, 0x479de8), D(0x496ac4, 0x489046),
    D(0x4945ac, 0x42ef57), D(0x494e18, 0x441199), D(0x49501c, 0x45d7c3), D(0x495f50, 0x4667b1),
};
static const store k_pointers6[] = {   /* 12 */
    D(0x4966bc, 0x44f4d2), D(0x4966fc, 0x44fa82), D(0x496d6c, 0x45062e), D(0x496ac4, 0x45f88c),
    D(0x4954c4, 0x46e875), D(0x4954d2, 0x488cf5), D(0x4954e2, 0x48984d), D(0x4957a0, 0x48acd7),
    D(0x494a8c, 0x4bfcb9), D(0x494e18, 0x4d7262), D(0x49501c, 0x4f388c), D(0x495f50, 0x4fc87a),
};

/* 0x4094b1 .. 0x40ad2d: each level's layers and graphics pointers. */
static void level1_layers(void)                              /* 0x4094b1 */
{
    layer_buffers(true, 0, (const uint32_t[3]){0x4094ebu, 0x409500u, 0x409512u}, 0);
    STORE_ALL(k_pointers1);
    wr16(0x497914u, 0);
}
static void level2_layers(void)                              /* 0x40a14b */
{
    layer_buffers(true, 0, (const uint32_t[3]){0x40a185u, 0x40a19au, 0x40a1acu}, 0);
    STORE_ALL(k_pointers2);
}
static void level3_layers(void)                              /* 0x40a4b7: no layer C */
{
    layer_buffers(false, 0, (const uint32_t[3]){0x40a4e7u, 0x40a4f9u, 0}, 0);
    STORE_ALL(k_pointers3);
}
static void level4_layers(void)                              /* 0x40a78c */
{
    layer_buffers(true, 0x20d00, (const uint32_t[3]){0x40a7cbu, 0x40a7e0u, 0x40a7f2u}, 0);
    STORE_ALL(k_pointers4);
    wr16(0x497914u, 4);
}
static void level5_layers(void)                              /* 0x40aab6 */
{
    layer_buffers(true, 0x20d00, (const uint32_t[3]){0x40aaf5u, 0x40ab0au, 0x40ab1cu}, 0);
    STORE_ALL(k_pointers5);
}
static void level6_layers(void)                              /* 0x40ad2d */
{
    layer_buffers(true, 0x20d00, (const uint32_t[3]){0x40ad6cu, 0x40ad81u, 0x40ad93u}, 1);
    wr16(0x4b1f8au, 0);
    STORE_ALL(k_pointers6);
}

/* 0x4097b2: nine blocks of 0x24 rows copied (0x409818) from 0x2ec0d in the
 * game data to EDI (from the data's start), each 0x7b70 bytes before the
 * last. */
static void level1_block_rows(void)
{
    WR_REG(R_ESI, 4, rd32(G_DATA));
    WR_REG(R_EDI, 4, EDI + ESI);
    WR_REG(R_ESI, 4, ESI + 0x2ec0d);
    WR_REG(R_EBX, 2, 9);
    do {
        WR_REG(R_ECX, 4, 0x24);
        core_call(f_409818, 0x4097ceu);
        WR_REG(R_EDI, 4, EDI - 0x7b70);
        WR_REG(R_EBX, 2, (uint16_t)(RD_REG(R_EBX, 2) - 1));
    } while (RD_REG(R_EBX, 2));
}

/* 0x409710: level 1's two maps in the game data (at 0xfa00 and 0x17ca0):
 * marker pairs (0x409791), rows (0x409818), the nine blocks, tiles
 * (0x4097d9). */
static void level1_maps(void)
{
    static const struct { uint32_t markers, rows, from, blocks, tiles, call; } k_maps[2] = {
        {0xfa00, 0xfa08, 0x39523, 0xfa58, 0x17628, 0x409715u},
        {0x17ca0, 0x17ca8, 0x39e23, 0x17cf8, 0x1f8c8, 0x409755u},
    };
    for (unsigned m = 0; m < 2; m++) {
        const uint32_t at = k_maps[m].call;                 /* the CALLs follow at +0x22, +0x2c, +0x36 */
        WR_REG(R_EDI, 4, k_maps[m].markers);
        core_call(f_409791, at + 5);
        WR_REG(R_EDI, 4, rd32(G_DATA));
        WR_REG(R_EDI, 4, EDI + k_maps[m].rows);
        WR_REG(R_ESI, 4, rd32(G_DATA));
        WR_REG(R_ESI, 4, ESI + k_maps[m].from);
        WR_REG(R_ECX, 4, 0x24);
        core_call(f_409818, at + 0x27);
        WR_REG(R_EDI, 4, k_maps[m].blocks);
        level1_block_rows();
        WR_REG(R_EDI, 4, k_maps[m].tiles);
        core_call(f_4097d9, at + 0x3b);
    }
}

static const store k_level1[] = {   /* 4090d5..409404: 93 */
    W(0x4b3ba0, 0x11), D(0x4b1f80, 0x0), D(0x4b1f84, 0x13880), W(0x4b1f88, 0x0),
    W(0x4b1f8c, 0x1e), W(0x4b1f94, 0x1e), D(0x4b1fb0, 0x0), D(0x4b1fb4, 0xfa00),
    W(0x4b1fb8, 0x0), W(0x4b1fba, 0x0), W(0x4b1fc2, 0x0), D(0x4b1fc8, 0x34bea7),
    R(0x4b1fcc, 0x4c503b), D(0x4b1fd0, 0xfa00), W(0x4b1fd4, 0x0), W(0x4b1fd6, 0x4b0),
    W(0x4b1fde, 0x4b0), W(0x4a9ad0, 0x32), W(0x4a9ad2, 0x7e), D(0x4a9ad4, 0x4a9ae4),
    D(0x4a9ad8, 0x5598e8), D(0x4a9aee, 0x4cb107), D(0x4a9afc, 0x4f4d42), D(0x4a9b0a, 0x526749),
    D(0x4a9b18, 0x53cf51), D(0x4a9b26, 0x54e085), D(0x4a9b34, 0x559552), D(0x4a9b42, 0x559667),
    D(0x4a9b50, 0x559749), D(0x4a9b5e, 0x55981f), D(0x4ba90c, 0x0), D(0x4ba910, 0x0),
    D(0x46fff8, 0x0), B(0x47004f, 0x2), D(0x470050, 0x0), D(0x470054, 0x0),
    B(0x4700f2, 0x0), W(0x470058, 0x0), B(0x47005b, 0x0), B(0x470061, 0x0),
    B(0x470062, 0x0), B(0x470188, 0x0), B(0x470189, 0x0), B(0x47018a, 0x0),
    B(0x470088, 0x0), B(0x470089, 0x0), D(0x47008c, 0x0), D(0x470090, 0x0),
    W(0x470094, 0x0), W(0x470096, 0x0), W(0x470098, 0x0), W(0x4b063c, 0x0),
    W(0x47009e, 0x0), W(0x4700a0, 0x0), W(0x4700a2, 0x0), W(0x47019e, 0x2),
    W(0x4701a0, 0x2), B(0x47005a, 0x1), D(0x47005c, 0x0), B(0x470060, 0x4b),
    B(0x47004c, 0x18), B(0x47004d, 0x0), B(0x47004e, 0x0), B(0x4701a7, 0x2),
    D(0x4701a8, 0x0), D(0x4701ac, 0x0), B(0x47024a, 0x0), W(0x4701b0, 0x0),
    B(0x4701b3, 0x0), B(0x4701b9, 0x0), B(0x4701ba, 0x0), B(0x4702e0, 0x0),
    B(0x4702e1, 0x0), B(0x4702e2, 0x0), B(0x4701e0, 0x0), B(0x4701e1, 0x0),
    D(0x4701e4, 0x0), D(0x4701e8, 0x0), W(0x4701ec, 0x0), W(0x4701ee, 0x0),
    W(0x4701f0, 0x0), W(0x4b063e, 0x0), W(0x4701f6, 0x0), W(0x4701f8, 0x0),
    W(0x4701fa, 0x0), W(0x4702f6, 0x2), W(0x4702f8, 0x2), B(0x4701b2, 0x1),
    D(0x4701b4, 0x0), B(0x4701b8, 0x4b), B(0x4701a4, 0x18), B(0x4701a5, 0x0),
    B(0x4701a6, 0x0),
};
static const store k_clear_a[] = {   /* 409856..409c18: 106 */
    D(0x556ab8, 0x0), B(0x4b0620, 0x0), W(0x4b08e4, 0x0), W(0x4b093c, 0x0),
    W(0x4b0a10, 0x0), W(0x4b0aa0, 0x0), D(0x470064, 0x0), D(0x4701bc, 0x0),
    W(0x4b0bb0, 0x0), W(0x470068, 0x0), W(0x4701c0, 0x0), W(0x4b0c60, 0x0),
    W(0x4b0c94, 0x0), W(0x4b0ca8, 0x0), W(0x4b0cac, 0x400), W(0x4b0cae, 0x400),
    W(0x47007c, 0x0), W(0x47007e, 0x0), W(0x4701d4, 0x0), W(0x4701d6, 0x0),
    W(0x4b0d80, 0x0), W(0x470080, 0x0), W(0x4701d8, 0x0), B(0x470082, 0x0),
    B(0x4701da, 0x0), W(0x4b0dc8, 0x0), W(0x470084, 0x0), W(0x4701dc, 0x0),
    D(0x4b0e04, 0x0), D(0x4b0e08, 0x400), D(0x4b0e0c, 0x8c), D(0x4b0e1c, 0x0),
    D(0x4b0e20, 0x0), D(0x4b0e10, 0x0), W(0x470086, 0x0), W(0x4701de, 0x0),
    D(0x4b0e14, 0x400), D(0x4b0e18, 0x8c), W(0x471006, 0x0), W(0x471008, 0x0),
    W(0x47100a, 0x0), W(0x4b203c, 0x0), W(0x4b1048, 0x0), W(0x4b135a, 0x0),
    W(0x4b16b6, 0x0), W(0x4b1b28, 0x0), W(0x4accce, 0x0), W(0x4accd0, 0x0),
    W(0x4b04c8, 0x0), W(0x4abba8, 0x0), W(0x4ab674, 0x0), W(0x4ab676, 0x0),
    W(0x4ab450, 0x0), W(0x4ab678, 0x0), W(0x4ab67a, 0x0), W(0x4acab0, 0x0),
    W(0x4acab2, 0x0), W(0x4acb64, 0x0), W(0x4acb66, 0x0), W(0x4acccc, 0x0),
    W(0x470ff2, 0x0), W(0x4711e8, 0x0), W(0x47125a, 0x0), W(0x479608, 0x0),
    W(0x494010, 0x0), W(0x4711b6, 0x0), W(0x4711b8, 0x0), W(0x494560, 0x0),
    W(0x494584, 0x0), W(0x494586, 0x0), W(0x49512c, 0x0), W(0x495588, 0x0),
    W(0x495bb8, 0x0), W(0x495db4, 0x0), W(0x496090, 0x0), W(0x496334, 0x0),
    W(0x496650, 0x0), W(0x4967fc, 0x0), W(0x496eb8, 0x0), W(0x497908, 0x0),
    W(0x49790a, 0x0), W(0x497ae0, 0x0), W(0x497ae2, 0x0), W(0x497d58, 0x0),
    W(0x497d5a, 0x0), W(0x497e08, 0x0), W(0x497e0a, 0x0), W(0x497eb8, 0x0),
    W(0x497eba, 0x0), W(0x497f68, 0x0), W(0x497f6a, 0x0), W(0x498018, 0x0),
    W(0x497dce, 0x0), W(0x497e7e, 0x0), W(0x497f2e, 0x0), W(0x497fde, 0x0),
    D(0x497d50, 0x0), D(0x497d54, 0x0), W(0x4983a0, 0x0), W(0x4983a2, 0x0),
    W(0x49880a, 0x0), W(0x498904, 0x0), W(0x498906, 0x0), W(0x49e250, 0x0),
    W(0x49e252, 0x0), D(0x49e28c, 0x0),
};
static const store k_clear_b[] = {   /* 409c27..409e90: 68 */
    W(0x4a964c, 0x0), W(0x4b37a8, 0x0), W(0x4b3b7c, 0x0), W(0x4aa27c, 0x0),
    W(0x4711b4, 0x0), W(0x4ba908, 0x0), W(0x4be94c, 0x0), W(0x4ba740, 0x0),
    W(0x4b3ba2, 0x0), W(0x470198, 0x0), W(0x47019a, 0x0), W(0x47019c, 0x0),
    W(0x4702f0, 0x0), W(0x4702f2, 0x0), W(0x4702f4, 0x0), W(0x4700c4, 0x0),
    W(0x4700c6, 0x0), W(0x47021c, 0x0), W(0x47021e, 0x0), D(0x4700c8, 0x0),
    D(0x4700cc, 0x0), D(0x4700d0, 0x0), D(0x4700d4, 0x0), D(0x4700d8, 0x0),
    D(0x470220, 0x0), D(0x470224, 0x0), D(0x470228, 0x0), D(0x47022c, 0x0),
    D(0x470230, 0x0), W(0x55c980, 0x0), W(0x55c984, 0x0), W(0x55c988, 0x0),
    W(0x55c98c, 0x0), W(0x55c990, 0x0), W(0x55c994, 0x0), W(0x4700e8, 0x0),
    W(0x4700ea, 0x0), W(0x4700ec, 0x0), W(0x4700ee, 0x0), W(0x4700f0, 0x0),
    W(0x55c998, 0x0), W(0x55c99c, 0x0), W(0x55c9a0, 0x0), W(0x55c9a4, 0x0),
    W(0x55c9a8, 0x0), W(0x55c9ac, 0x0), W(0x470240, 0x0), W(0x470242, 0x0),
    W(0x470244, 0x0), W(0x470246, 0x0), W(0x470248, 0x0), B(0x4700f3, 0x0),
    B(0x4700f4, 0x0), W(0x4700f6, 0x0), D(0x4700f8, 0x0), W(0x4700fc, 0x0),
    W(0x4700fe, 0x0), B(0x47024b, 0x0), B(0x47024c, 0x0), W(0x47024e, 0x0),
    D(0x470250, 0x0), W(0x470254, 0x0), W(0x470256, 0x0), W(0x4b1f68, 0x0),
    D(0x51891c, 0x0), W(0x4a9528, 0x0), W(0x470048, 0x0), W(0x47004a, 0x0),
};
static const store k_level2[] = {   /* 409fe0..40a0c0: 22 */
    W(0x4b3ba0, 0x13), D(0x4b1f80, 0x0), D(0x4b1f84, 0x13880), W(0x4b1f88, 0x0),
    W(0x4b1f8c, 0x1e), W(0x4b1f94, 0x1e), D(0x4b1fa4, 0x2f2d49), D(0x4b1fa8, 0x2fd609),
    D(0x4b1fac, 0x92e0), R(0x4b1fb0, 0x4c5559), D(0x4b1fb4, 0xfa00), W(0x4b1fb8, 0x0),
    W(0x4b1fba, 0x4b0), W(0x4b1fc2, 0x4b0), D(0x4b1fc8, 0x4994a9), R(0x4b1fcc, 0x4cba19),
    D(0x4b1fd0, 0xfa00), W(0x4b1fd4, 0x0), W(0x4b1fd6, 0x258), W(0x4b1fde, 0x258),
    D(0x4ba90c, 0x0), D(0x4ba910, 0x0),
};
static const store k_level2_after[] = {   /* 40a112..40a136: 4 */
    W(0x4b1fba, 0x14), W(0x4b1fc2, 0x14), W(0x4b1fd6, 0xa), W(0x4b1fde, 0xa),
};
static const store k_level3[] = {   /* 40a36f..40a43e: 21 */
    W(0x4b3ba0, 0x4), D(0x4b1f74, 0x43e149), D(0x4b1f78, 0x469a29), D(0x4b1f7c, 0x3070),
    R(0x4b1f80, 0x46fe95), D(0x4b1f84, 0x13880), W(0x4b1f88, 0x0), W(0x4b1f8c, 0x4b0),
    W(0x4b1f94, 0x4b0), D(0x4b1fb0, 0x0), D(0x4b1fb4, 0xfa00), W(0x4b1fb8, 0x0),
    W(0x4b1fba, 0x0), W(0x4b1fc2, 0x0), D(0x4b1fcc, 0x0), D(0x4b1fd0, 0xfa00),
    W(0x4b1fd4, 0x0), W(0x4b1fd6, 0x0), W(0x4b1fde, 0x0), D(0x4ba90c, 0x0),
    D(0x4ba910, 0x0),
};
static const store k_level3_after[] = {   /* 40a490..40a4a2: 2 */
    W(0x4b1f8c, 0x1e), W(0x4b1f94, 0x1e),
};
static const store k_level4[] = {   /* 40a644..40a713: 21 */
    W(0x4b3ba0, 0x4), D(0x4b1f74, 0x2f60f7), D(0x4b1f78, 0x39a517), D(0x4b1f7c, 0x197d0),
    R(0x4b1f80, 0x2f2d49), D(0x4b1f84, 0x13880), W(0x4b1f88, 0x0), W(0x4b1f8c, 0x4b0),
    W(0x4b1f94, 0x4b0), D(0x4b1fb0, 0x0), D(0x4b1fb4, 0xfa00), W(0x4b1fb8, 0x0),
    W(0x4b1fba, 0x0), W(0x4b1fc2, 0x0), D(0x4b1fcc, 0x0), D(0x4b1fd0, 0xfa00),
    W(0x4b1fd4, 0x0), W(0x4b1fd6, 0x0), W(0x4b1fde, 0x0), D(0x4ba90c, 0x0),
    D(0x4ba910, 0x0),
};
static const store k_level4_after[] = {   /* 40a765..40a777: 2 */
    W(0x4b1f8c, 0x1e), W(0x4b1f94, 0x1e),
};
static const store k_level5[] = {   /* 40a982..40aa3d: 19 */
    W(0x4b3ba0, 0x11), D(0x4b1f80, 0x0), D(0x4b1f84, 0x13880), W(0x4b1f88, 0x0),
    W(0x4b1f8c, 0x1e), W(0x4b1f94, 0x1e), D(0x4b1fb0, 0x0), D(0x4b1fb4, 0xfa00),
    W(0x4b1fb8, 0x0), W(0x4b1fba, 0x0), W(0x4b1fc2, 0x0), D(0x4b1fc8, 0x402ea7),
    R(0x4b1fcc, 0x40299b), D(0x4b1fd0, 0xfa00), W(0x4b1fd4, 0x0), W(0x4b1fd6, 0x4b0),
    W(0x4b1fde, 0x4b0), D(0x4ba90c, 0x0), D(0x4ba910, 0x0),
};
static const store k_level5_after[] = {   /* 40aa8f..40aaa1: 2 */
    W(0x4b1fd6, 0xf), W(0x4b1fde, 0xf),
};
static const store k_level6[] = {   /* 40abe5..40acb4: 21 */
    W(0x4b3ba0, 0x3), D(0x4b1f80, 0x0), D(0x4b1f84, 0x13880), W(0x4b1f88, 0x0),
    W(0x4b1f8c, 0x1e), W(0x4b1f94, 0x1e), D(0x4b1fa4, 0x3b6511), D(0x4b1fa8, 0x3e0041),
    D(0x4b1fac, 0xd610), R(0x4b1fb0, 0x3b5ed3), D(0x4b1fb4, 0xfa00), W(0x4b1fb8, 0x0),
    W(0x4b1fba, 0x4b0), W(0x4b1fc2, 0x4b0), D(0x4b1fcc, 0x0), D(0x4b1fd0, 0xfa00),
    W(0x4b1fd4, 0x0), W(0x4b1fd6, 0x0), W(0x4b1fde, 0x0), D(0x4ba90c, 0x0),
    D(0x4ba910, 0x0),
};
static const store k_level6_after[] = {   /* 40ad06..40ad18: 2 */
    W(0x4b1fba, 0xf), W(0x4b1fc2, 0xf),
};

/* 0x40983e: the game's state for a new level: 0x13778 bytes at 0x519a38
 * cleared, then the counters, flags and lists' heads (with those of the
 * final boss's parts, 0x4311f8, 0x431a72, 0x4328a7). */
static void clear_state(void)
{
    WR_REG(R_EDI, 4, 0x519a38u);
    WR_REG(R_EAX, 4, 0);
    for (uint32_t i = 0; i < 0x13778; i += 4) wr32(0x519a38u + i, 0);
    WR_REG(R_EDI, 4, 0x519a38u + 0x13778);
    WR_REG(R_ECX, 4, 0);
    STORE_ALL(k_clear_a);
    wr32(0x4a95b4u, 0);                                     /* 0x4311f8 */
    wr32(0x4a95bcu, 0);
    wr32(0x4a9774u, 0);                                     /* 0x431a72 */
    wr32(0x4a977cu, 0);
    wr32(0x4a9990u, 0);                                     /* 0x4328a7 */
    wr32(0x4a9998u, 0);
    STORE_ALL(k_clear_b);
}

/* Core_StoreFrameConstants (0x409658, at the CALL `call`) with EAX, EBX,
 * ECX, EDX the level's four offsets in the game data made absolute. */
static void frame_constants(const uint32_t offsets[4], uint32_t call)
{
    static const unsigned k_regs[4] = {R_EAX, R_EBX, R_ECX, R_EDX};
    for (unsigned i = 0; i < 4; i++) WR_REG(k_regs[i], 4, offsets[i]);
    for (unsigned i = 0; i < 4; i++) WR_REG(k_regs[i], 4, (uint32_t)RD_REG(k_regs[i], 4) + rd32(G_DATA));
    core_call(f_409658, call + 5);
}

/* The level's script (0x408cf1, at the CALL `call`) into 0x4b1f64. */
static void script(uint32_t call)
{
    WR_REG(R_EDX, 4, rd32(G_LEVEL));
    WR_REG(R_EAX, 4, 0);
    core_call(f_408cf1, call + 5);
    wr32(0x4b1f64u, EAX);
}

/* The players' ships placed (0x409e91, 0x409f04) at y = BX = 0x1f4, the
 * background run on for `frames` frames (0x41cf84), from the CALL `call`
 * of 0x409e91 on. */
static void ships_and_background(uint32_t frames, uint32_t call)
{
    WR_REG(R_EBX, 2, 0x1f4);
    core_call(f_409e91, call + 5);
    core_call(f_409f04, call + 10);
    WR_REG(R_ECX, 4, frames);
    do {
        x86_push(ECX);
        core_call(f_41cf84, call + 0x15);
        WR_REG(R_ECX, 4, x86_pop());
        WR_REG(R_ECX, 4, dec32(ECX));
    } while (!flag(R_ZF));
}

/* The first cue (0x4137f4, EBX = 0x4ba9d4, ECX = 0) and the CD's volume
 * (0x409639), from the CALL `call` of 0x4137f4 on. */
static void cue_and_volume(uint32_t call)
{
    WR_REG(R_EBX, 4, 0x4ba9d4u);
    WR_REG(R_ECX, 4, 0);
    core_call(f_4137f4, call + 5);
    core_call(f_409639, call + 10);
}

/* Each player's 0x47009c / 0x4701f4 set to half its 0x47009a / 0x4701f2
 * (SAR, through AX). */
static void halves(void)
{
    set_ax((uint16_t)((int16_t)rd16(0x47009au) >> 1));
    wr16(0x47009cu, (uint16_t)EAX);
    set_ax((uint16_t)((int16_t)rd16(0x4701f2u) >> 1));
    wr16(0x4701f4u, (uint16_t)EAX);
}

/* ---- Core_Level1Setup (0x409067) ----------------------------------------- */

/* Level 1 starts the game: its layers and maps, its state, both players'
 * fields (0x46fff8 .., 0x47009a and 0x4701f2 200, 0x47009c and 0x4701f4
 * 100), who plays (0x46ffe4: 1, or 3 with two players), the background run
 * on for 9 frames, the 0x400 bytes at 0x4bfe98 cleared. */
HAND_FN(409067)
{
    const entry_regs regs = entry_regs_save();
    wr32(G_LEVEL, 1);
    frame_constants((const uint32_t[4]){0x5908f6u, 0x5a08f6u, 0x5f08f6u, 0x6008f6u}, 0x40909du);
    level1_layers();
    level1_maps();
    wr32(0x4be944u, 0x4c0298u);
    wr32(0x4bcb10u, 0x4bcb14u);
    script(0x4090cbu);
    STORE_ALL(k_level1);
    WR_REG(R_EAX, 4, rd32(0x46f440u) == 2 ? 3 : 1);
    wr32(0x46ffe4u, EAX);
    clear_state();
    core_call(f_4096ae, 0x409424u);
    core_call(f_4096df, 0x409429u);
    wr16(0x4b1f9au, 0x50);
    wr16(0x4b1f9cu, 0);
    wr16(0x47009au, 0xc8);
    wr16(0x47009cu, 0x64);
    wr16(0x4701f2u, 0xc8);
    wr16(0x4701f4u, 0x64);
    ships_and_background(9, 0x409463u);
    wr16(0x4b1fd6u, 0xa);
    wr16(0x4b1fdeu, 0xa);
    cue_and_volume(0x409498u);
    WR_REG(R_EAX, 4, 0);
    for (uint32_t i = 0; i < 0x400; i += 4) wr32(0x4bfe98u + i, 0);
    WR_REG(R_EDI, 4, 0x4bfe98u + 0x400);
    WR_REG(R_ECX, 4, 0);
    entry_regs_restore(&regs);
    x86_ret();
}

/* ---- Core_Level2Setup .. Core_Level6Setup ---------------------------------- */

/* The later levels: the same steps with the level's values; the players'
 * fields are kept, but for the halves. `at`: the function's address
 * (its first CALLs at +0x36 and +0x5f); the CALLs of 0x40983e and 0x4137f4. */
typedef struct {
    uint32_t at, level, offsets[4];
    void (*layers)(void);
    uint32_t list_a, list_b;                                /* 0x4be944, 0x4bcb10 */
    const store *before;
    size_t n_before;
    uint32_t clear_call, frames;
    const store *after;
    size_t n_after;
    uint32_t cue_call;
} level_def;

#define LEVEL_STORES(t) t, sizeof t / sizeof t[0]
static const level_def k_levels[5] = {
    {0x409f77u, 2, {0x62dc4bu, 0x63dc4bu, 0x66dc4bu, 0x67dc4bu}, level2_layers, 0x4c0b98u, 0x4bcb14u,
     LEVEL_STORES(k_level2), 0x40a0c0u, 0x14, LEVEL_STORES(k_level2_after), 0x40a140u},
    {0x40a306u, 3, {0x579d53u, 0x589d53u, 0x599d53u, 0x5a9d53u}, level3_layers, 0x4c1198u, 0x4bcc94u,
     LEVEL_STORES(k_level3), 0x40a43eu, 0xb, LEVEL_STORES(k_level3_after), 0x40a4acu},
    {0x40a5dbu, 4, {0x54330eu, 0x55330eu, 0x56330eu, 0x57330eu}, level4_layers, 0x4c1498u, 0x4bcc94u,
     LEVEL_STORES(k_level4), 0x40a713u, 0xb, LEVEL_STORES(k_level4_after), 0x40a781u},
    {0x40a919u, 5, {0x5abcb2u, 0x5bbcb2u, 0x5cbcb2u, 0x5dbcb2u}, level5_layers, 0x4c1798u, 0x4bcd14u,
     LEVEL_STORES(k_level5), 0x40aa3du, 0xb, LEVEL_STORES(k_level5_after), 0x40aaabu},
    {0x40ab7cu, 6, {0x596307u, 0x5a6307u, 0x5b6307u, 0x5c6307u}, level6_layers, 0x4c1a98u, 0x4bcd94u,
     LEVEL_STORES(k_level6), 0x40acb4u, 3, LEVEL_STORES(k_level6_after), 0x40ad22u},
};

static void level_setup(const level_def *d)
{
    const entry_regs regs = entry_regs_save();
    wr32(G_LEVEL, d->level);
    frame_constants(d->offsets, d->at + 0x36);
    d->layers();
    wr32(0x4be944u, d->list_a);
    wr32(0x4bcb10u, d->list_b);
    script(d->at + 0x5f);
    store_all(d->before, d->n_before);
    clear_state();
    wr16(0x4b1f9au, 0x50);
    wr16(0x4b1f9cu, 0);
    halves();
    ships_and_background(d->frames, d->clear_call + 0x39);
    store_all(d->after, d->n_after);
    cue_and_volume(d->cue_call);
    entry_regs_restore(&regs);
    x86_ret();
}
HAND_FN(409f77) { level_setup(&k_levels[0]); }
HAND_FN(40a306) { level_setup(&k_levels[1]); }
HAND_FN(40a5db) { level_setup(&k_levels[2]); }
HAND_FN(40a919) { level_setup(&k_levels[3]); }
HAND_FN(40ab7c) { level_setup(&k_levels[4]); }

/* ---- commands 1..6: a level (0x408d06 .. 0x408ea0, 0x52 bytes each) -------- */

/* Memory prefaulted with the level's sound set primed (`prime`, 8 times),
 * the level set up, its CD track (0x556b2c = `track`) played, the level
 * run (0x40ae24), the CD stopped. */
static void level_command(uint32_t at, uint32_t prime, rt_func setup, uint16_t track)
{
    const entry_regs regs = entry_regs_save();
    WR_REG(R_EBX, 4, 8);
    WR_REG(R_ESI, 4, rd32(G_DATA));
    WR_REG(R_ECX, 4, rd32(G_DATA_END));
    wr32(0x46ffb0u, prime);
    core_call(f_408ef2, at + 0x20);
    core_call(setup, at + 0x25);
    wr16(0x556b2cu, track);
    wr32(0x46ffb0u, 0x401145u);
    core_call(f_408cb5, at + 0x3d);
    core_call(f_40ae24, at + 0x42);
    wr32(0x46ffb0u, 0x401104u);
    core_call(f_408cb5, at + 0x51);
    entry_regs_restore(&regs);
    x86_ret();
}
HAND_FN(408d06) { level_command(0x408d06u, 0x401041u, f_409067, 0x4); }
HAND_FN(408d58) { level_command(0x408d58u, 0x401046u, f_409f77, 0x6); }
HAND_FN(408daa) { level_command(0x408daau, 0x401050u, f_40a306, 0x8); }
HAND_FN(408dfc) { level_command(0x408dfcu, 0x401055u, f_40a5db, 0xa); }
HAND_FN(408e4e) { level_command(0x408e4eu, 0x40105au, f_40a919, 0xc); }
HAND_FN(408ea0) { level_command(0x408ea0u, 0x40105fu, f_40ab7c, 0xe); }
