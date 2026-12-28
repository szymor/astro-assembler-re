# Data formats

The sprite encoding, palettes and memory layout are confirmed by rendering,
the level scripts by parsing all of them. Descriptor tables, MENU.DAT and
parts of the non-sprite regions of the `.DAT` files are not documented; the
port does not need them to be, as it uses the files unchanged (see "Still
open").

## Memory layout at runtime

All files are read raw (no parsing) into one `VirtualAlloc` block:

```
g_allocBase
  +0              MENU.DAT (970 200 bytes)
  then            PORTADA, FONDO1, FONDO2, NAVES, LETRAS .BMP, each converted by
                  LoadImage+StretchBlt to the 640x480 menu mode's pixel format
                  (640*480*bytesPerPixel each)
  then            one more 640x480 slot (g_imgScreenBackup)
g_arenaBase
  +0x000000       g_frameBuffer: 320x200 8-bit frame
  +0x00FA00       second 320x200 buffer
  +0x01FF40       GAME.DAT  (2 960 905 bytes, ends at +0x2F2D49)
  +0x2F2D49       LEVELn.DAT (reloaded at the same place for every level)
  g_levelDataEnd  level scratch buffers (tile layers, masks), placed by the level
                  setup right after the level data
```

The core addresses this data with **hard-coded arena offsets** (constants added
to `g_arenaBase`) and with offsets stored in tables in its own `.data`. For
example, `Core_Level1Setup` stores `0x4cb107` (= LEVEL1.DAT + 0x1D83BE, the start
of a sprite bank). Command 7 (`Core_RelocateGameData`) adds the arena address to
two offset tables inside GAME.DAT once, after loading.

**Consequence:** the `.DAT` files are not self-describing archives. Their layout
is part of the program. Moving anything inside them means rewriting every
reference in code and tables.

## RLE sprites

No header. Width and height are not stored; callers pass them to
`Core_DrawSprite` (`0x442454`) from descriptor tables, entity fields or
constants.

```
sprite := line ( 0xFFFE line )* 0xFFFF
line   := run*
run    := u16 skip      ; transparent pixels, >= 0 (sign bit clear)
          u16 count     ; opaque pixels
          u8  pixel[count]
```

- The last line ends directly with `0xFFFF` (no `0xFFFE` before it).
- Empty lines are a bare `0xFFFE`.
- Pixel values are palette indices; transparency only comes from skips.
- Some sprites are preceded by a 1-bit mask, one big-endian `u32` per line
  (e.g. GAME.DAT `0x3fd`, a 5x5 circle). Probably collision masks; which sprites
  have them is not known yet.
- The blitter draws into the 320x200 frame buffer, with a fast path when the
  sprite is fully on screen and a clipping path otherwise.

`tools/datview.py segment|sheet` maps and renders sprite runs.

### Sprite regions found by segmentation

GAME.DAT: ~2 300 sprites in `0x0–0x1d4f33` (fonts, HUD, explosions, shockwaves,
shots…), then tables (below), then 16 more sprites at `0x2c38a6`.

LEVEL1.DAT (the other levels have the same kind of layout):

| Range | Contents |
|---|---|
| `0x000000–0x05915e` | 390 sprites: enemy ships with rotation/animation frames |
| `0x05915e–0x1cf02e` | 1.5 MB of **background tiles**, 20×20 pixels, 400 bytes each (tile set base `[0x4b1fc8]`, drawn by `0x41ef8b`) |
| `0x1cf02e–0x1d22f2` | 38 sprites |
| `0x1d83be–0x266b9f` | 454 sprites; sprite-bank table entries point here |
| `0x266b9f–0x35dbad` | 1 MB, including four **64 KB blend tables** (`table[new][old]`, used for translucent particles; addresses patched into `0x413a8x…` by `0x409658`) |
| `0x35dbad–0x4ef507` | 120 large sprites (asteroids, ~13.7 KB each) |

## GAME.DAT tables

| Offset in file | Contents |
|---|---|
| `0x1d5034` | Sin/cos table: 720 pairs of `s16` (sin, cos), 14-bit fixed point (16384 = 1.0), half-degree steps |
| `0x1e77e4`, `0x1f8ae4`, `0x209de4` | Three blocks of 0x11300 bytes of small `s16` pairs (particle/debris offsets?) |
| `0x2967c1` + `0x2a3625` | 8-byte record array + directory of 4875 entries `{u32 offset into the records, u32 flag}`; offsets relocated by command 7. Probably animation sequences |
| `0x2ace79` + `0x2b9e55` | Second array + directory, 4953 entries, same structure |

## Palettes

- Stored in **ASTRO.exe** `.data`, 768 bytes (256 x RGB), **6-bit components**
  (0..63; the game shifts them left by 2).
- Level palettes: `0x4c0298` (L1), `0x4c0b98` (L2), `0x4c1198` (L3),
  `0x4c1498` (L4), `0x4c1798` (L5), `0x4c1a98` (L6). There are more slots between
  L1 and L2 (used by script fades).
- Only the first **240 colours** take part in fades. `Palette_StartFade` keeps
  them as 8.8 fixed point with a per-frame delta; colours 240–255 stay fixed.
- For 16/24/32 bpp output the core builds lookup tables with self-modifying code
  (masks/shifts patched in), which the port does not need.

## Level scripts

- Also in ASTRO.exe `.data`. `LevelScriptTable` (`0x4c1da4`) holds a pointer per
  level to 12 script pointers: 4 sections x 3 difficulties (`g_cfgDifficulty`).
  A level's section 0 is the previous level's section 3.
- Interpreted by `Script_Run` (`0x41f109`; in C `src/core/script.c` and
  `waves.c`), every `0x4b0` units of the main scroll, from the position at
  `0x4b1f64`. Words with high byte `0xEF..0xFF` are commands; they run one after
  the other up to the next **stop**, any other word. All 45 scripts parse with
  the tables below.
- Layers in a low byte: 0 = A (`0x4b1f70..`, layer bit 4), 1 = B (`0x4b1fa0..`,
  bit 2), 2 = C (`0x4b1fc4..`, bit 0x10). "Offset" is relative to the arena.

| Command word | Operand bytes | Meaning |
|---|---|---|
| `EFxx` | 0 | `0x47004a` (the level-end counter) = 0x1f3 |
| `F0xx` | 8 | CD volume fade: u32 percent, u32 frames (`0x44703d`; not used) |
| `F1xx` | 20 | call the routine at +16 with eax/ecx/edx/ebx; skipped while a speed list runs. Only used for sounds |
| `F2xx` | 0 | stop CD audio (not used) |
| `F3xx` | 2 | play CD track |
| `F4xx` | 4 | the enemies' lowest and highest bullet speed (`0x470ff4/6`) |
| `F500..F502` | 20 | fast-forward one layer unseen: u16 frames, u16 speed, offset of the map (0: keep), tiles (0: keep), u32 last tile and offset of the second plane's tiles (A: negative keeps both, B: 0 does; C has none). Everything but the map position is put back |
| `F6xx` | 4, or 8 if low byte != 0 | a sound cue, or the two pointers at `0x4ba90c/10` |
| `F700..F702` | 22 | set a layer up: offset of the map, tiles, last tile, second plane's tiles (kept as with `F5`, but B like A), a routine to call or 0 (`0x41f0e1`), u16 speed |
| `F8nn` | 4 | random branch: jump to the u32 pointer unless `Core_Random() % nn == 0` |
| `F9xx` | 6 | palette fade: u16 frames, u32 target palette; skipped while one runs |
| `FAxx` | 0 | the level is cleared: `0x47004a` = 1, unless the game is over |
| `FBxx` | 24 | the palette (`0x4be944`), four offsets of colour tables (`0x409658`), the colour cycling's frames (`0x4bcb10`); 0 keeps each |
| `FCxx` | 72 | show a text (`0x4161ab`): string, times, and its style |
| `FDnn` | 2 | decorations: nn shown, one more or less every u16 frames (not used) |
| `FE00..FE02` | 6 | a layer's speed changes little by little: u16 target, step, period |
| `FF00..FF02` | 2 | a layer's speed, at once |

### Stops

1. u16: the layer bits on from here (1 stars, 2 B, 4 A, 8 decorations, 0x10 C).
2. For each bit that was off before, in this order: C, B, A: 22 bytes as `F7`;
   decorations: 4 bytes (u16 how many, u16 period).
3. u16: the number of groups; then each group: u16 kind and its data.
4. i16: the distance from this word to where the script goes on next time.

Most kinds are a u16 count and that many records. y positions are relative to
the stop. A "template" is an offset in the kind's list of pointers to the rest
of a record. The kinds marked * are left out while a speed list runs
(`0x4b3ba2`: the level is rushed to its end).

| Kind | Bytes per record | What appears (table) |
|---|---|---|
| `02` * | 24 | enemy class 1 (`0x527568`) |
| `04` | 6 + 2n | pickups (`0x51f3c0`): x, y, n, then n contents, one picked by the random seed. `FCxx`/`FDxx`: a part missing from the ships in bits 0-8 |
| `05` * | 40 in all | class 2 (`0x5278b0`): one formation: count, frames they stay, places, turning, ... |
| `08` * | 24 | class 4 (`0x528a00`); with no vertical speed it is thrown at the nearer player from the screen's edge |
| `0c` | u16 at +4 in all | a carrier (`0x528f28`) with its own list at +12 |
| `0d` * | 28 | class 5 (`0x528ff0`): a header of four words (item, its content, files, type), then files of ships |
| `0e` | 18 | armoured objects (`0x52b270`) |
| `10` | 56 in all | a big enemy (`0x52b860`) |
| `11` *, `12` *, `16` * | 48, 32, 34 | classes 6, 7 and 9 |
| `13` * | 12 | objects 1 (`0x52a94c`) |
| `14`, `17` | 22 | objects 2 and 3 (`0x52abf4`, `0x52af28`) |
| `18` *, `19` *, `1a` * | 80, 58, 38 | classes 3, 8 and 10 (`0x52a760`) |
| `1b` * | 4 | moving objects (`0x51bfe8`, at most 100) on a random course |
| `1f` | 26 | objects 4 (`0x52d0c8`, at most 4) |
| `15`, `1c` | 26 in all | the bosses of levels 2 and 3 |
| `1d`, `1e` | 0 | the bosses of levels 4 and 5 |
| `20`, `21`, `22` | 0 | the final boss: outer part, core, dome (the one to destroy) |
| `23` | 14 | its turrets (`0x52d148`) |

## Music: CD tracks → FLAC

Confirmed by the code (commands) and the level scripts (`F3`):

| CD track | FLAC | Use |
|---|---|---|
| 2 | 01 (0:41) | menu, special state |
| 3 | 02 (5:05) | title / menu |
| 4, 6, 8, 10, 12, 14 | 03, 05, 07, 09, 11, 13 | levels 1–6 |
| 5, 7, 9, 11, 13 | 04, 06, 08, 10, 12 | bosses of levels 1–5 (near the end of each level script) |
| 15 | 14 (9:05) | level 6 final battle |
| 16 | 15 (0:48) | ending |

`CD_PlayTrack` plays from the track **to the end of the disc**, so on a real CD
a level track that ran out before the boss would continue straight into the
boss track.

## Sound effects

- 78 `WAV` resources (PCM mono, 8/16-bit, 11 025/22 050 Hz). The sound table
  `0x46f1d0` (`{char *name; int voices}` x 78) gives each a global **sound id
  0–77** (the value the core passes in `g_shellParam` to `Sound_Play`) and a
  number of DirectSound buffers ("voices") that can play at the same time.
- Sets (`-1`-terminated id lists) are loaded per game phase by `Sound_LoadSet`:
  menu `0x46ec18` (ids 0–2), levels `0x46ec28`, `0x46ed10`, `0x46ee10`,
  `0x46ef08`, `0x46f000`, `0x46f0e8`. Every level set contains ids 3–56
  (shots, impacts, explosions, ship assembly, HUD) plus its own enemy, door and
  ambience sounds (57–77).
- The packaged `sounds.json` lists id, name, voices and sets.

## RNG

`Core_Random` (`0x408f8c`): `seed = ror16(seed * 13, 2) + w1 + … + w8`, where the
`w` are live game-state words (`0x470164`, `0x470166`, `0x4702bc`, `0x4702be`,
`0x46ffa0`, `0x470050`, `0x4701a8`). Deterministic, but it depends on game state,
so the port has to keep those variables bit-exact.

## Still open

- Sprite descriptor tables (sizes, hotspots) and the full sprite catalogue
- Collision masks: which sprites have them
- Rest of the non-sprite level data (tile maps), the directories in GAME.DAT
- MENU.DAT (66 distinct byte values, mostly 0 and 255, not RLE, not a plain image)

## Packaged assets (`tools/package_assets.py`)

```
assets/
  data/GAME.DAT, LEVEL1-6.DAT, MENU.DAT   byte-identical
  data/ASTRO_TEXT.BIN   ASTRO.exe .text image (VA 0x401000): tables embedded in
                        the core's code and the fields it patches at runtime;
                        needed only by the recompiler and the differential
                        build (the default build has the tables in
                        src/core/codedata.c)
  data/ASTRO_DATA.BIN   ASTRO.exe .data image (VA 0x46e000, file size 0xe8600,
                        virtual size 0xf1880; the rest is zero at runtime).
                        Holds palettes, level scripts, tables, sound table.
                        Pointers in it are absolute VAs (image base 0x400000).
  images/*.png          the ten 640x480 BMPs, lossless
  sfx/NN_Name.wav       by sound id
  music/trackNN.flac    CD tracks 02..16 (from flac/NN.flac, NN = track - 1)
  sounds.json, manifest.json (source SHA-256s, file list), Manual.pdf
```

The script refuses to run (without `--force`) if `ASTRO.exe` or a `.DAT` file
does not match the known release, because the port depends on exact offsets.
