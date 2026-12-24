# Static recompiler

Part of the hybrid porting strategy (see [plan.md](plan.md)): the hand-written
assembly core (`0x408c44–0x447da7`) is translated to C mechanically, so the
port is bit-exact from the start. Generated functions are later replaced one by
one with readable C, each checked against the generated version.

**The generated C is derived from `ASTRO.exe` and must never be committed.**
It is produced at build time into `build/recomp/` (git-ignored), like the
assets.

Since 2026-12-23 every function the port runs is hand-written: the default
build links no generated code (`src/core/funcs.h` declares the hand-written
functions and `replaced.c` builds the computed calls' table from
`replaced.h`), so it needs neither the Ghidra export nor `recomp.py`. The
generated core is the reference of the checks: CMake links it only with
`ASTRO_REFERENCE`, which the differential and profile builds turn on.

## Pipeline

```
ASTRO.exe ──Ghidra──▶ ExportPcode.java ──▶ core.pcode ──recomp.py──▶ gen_*.c, gen_table.c, gen_funcs.h
                     (p-code per instruction)                         + re/recomp/recomp_rt.{h,c}
```

1. Ghidra database prepared as in [modules.md](modules.md#rebuilding-the-database),
   including `FixInlineTables.java re/inline_tables.txt`
2. `ExportPcode.java build/recomp/core.pcode 408c44 447da7`
3. `python3 re/scripts/find_seeds.py extracted/game/ASTRO.exe build/recomp/seeds.txt`
   (remove the four jump-table bases listed in `re/inline_tables.txt`), giving
   `build/recomp/entries.txt`
4. `python3 re/recomp/recomp.py build/recomp/core.pcode -o build/recomp/gen --entries build/recomp/entries.txt --smc re/smc_fields.txt --tables re/inline_tables.txt --text assets/data/ASTRO_TEXT.BIN --replaced src/core/replaced.h`

Once `build/recomp/core.pcode` and `entries.txt` exist, CMake runs step 4
itself whenever the recompiler or the list of hand-written functions
changes (it takes a few seconds; only changed files are rewritten, so only
those are recompiled). Without them, CMake uses the files in
`build/recomp/gen` as they are, and the game refuses to start if they were
generated for a different list.

`re/smc_fields.txt` is produced by `SmcFields.java` from the list of patched
code fields (every p-code write into the core's code range); it is kept in the
repository because it only holds addresses and p-code templates.

Translating p-code means no x86 semantics are written by hand: Ghidra's
SLEIGH spec defines every instruction, including all flags. The translator
only maps about 40 p-code operations to C.

## Execution model

- **Registers**: `cpu.r[]`, laid out like Ghidra's x86 register space (so
  partial registers like `AH`/`AX` alias correctly). Flags are separate bytes.
  x87 registers hold `double` (only `fsqrt` + `fistp` are used, where double
  gives identical results).
- **Memory**: one flat 64 MB array `mem[]` addressed with the original 32-bit
  addresses. `.data` is loaded at its original VA (`0x46e000`) from
  `ASTRO_DATA.BIN`, so the absolute pointers inside it stay valid. The stack and
  the game's allocation block get fixed addresses chosen by the host. Every
  access is bounds-checked.
- **Calls**: a direct `CALL` becomes a C call. The x86 return address is still
  pushed on the emulated stack (by the p-code). After the call, the address the
  callee's `RET` popped is compared with this call's return address. If they
  differ, the callee returned to an outer frame: the core does this on purpose
  (e.g. `0x41851f` discards its return address to exit from its caller
  `0x419481` as well). The C function then returns immediately too, and each
  caller compares again until a frame matches (unwinding). A return to an
  address no frame expects ends at the outermost caller, which aborts.
- **Branches**: gotos inside a function; a branch or fall-through into another
  function's entry is a tail call.
- **Computed calls** (`rt_callind`): generated functions are looked up in a
  sorted table; addresses in the ILT (`0x401000–0x401244`) go to
  `host_shell_call()`, which the SDL3 platform layer implements (these are the
  shell callbacks listed in [modules.md](modules.md)).
- **Computed jumps**: the 4 jump tables become `switch` statements. Their targets are read from the table contents in the code image (`--tables`/`--text`), not from Ghidra's references, which the table repair can drop.
- **Special instructions**: lock markers are ignored; the dead DOS `OUT` palette
  writes abort if ever reached.
- **Self-modifying code**: the core patches 68 code fields at runtime (all
  direct writes; there are no writes into code through pointers). The code
  section is loaded at its VA from `ASTRO_TEXT.BIN`, so the patches land in
  emulated memory, and the 62 affected instructions read their patched
  constants from there. (Only the differential build still loads the image:
  every patched field is 0 in it and written before it is read, so the
  default build has them in zeroed memory, and the three tables the
  hand-written core reads from the code are C tables in `codedata.c`.) `SmcFields.java` finds those constants by decoding each
  instruction with two different sentinel values in its fields: constants that
  follow the sentinel are field reads (zero- or sign-extended). The p-code of
  the sentinel variant replaces the original, because Ghidra drops constants
  that are 0 in the original bytes (e.g. `[edx+0x0]` becomes `[edx]`).
  Three instructions (`0x41373f`, `0x413742`, `0x413745`) get their ModRM byte
  patched, which changes the operation itself. They belong to the 16/24/32 bpp
  palette converter, which the port never runs, and trap if reached.
- **Handler pointers**: code addresses that the core stores as values (and
  calls later) are made entries automatically.

## Status

- Whole core: **1272 functions, 0 translation problems**, self-modifying code
  handled; compiles and links (gcc `-O1`, ~3 min for 32 files in parallel).
- `re/recomp/test_proto.c` checks generated code against independent reference
  implementations. All pass:
  - `Core_Random`: 10 000 random states
  - `Core_DrawSprite`: fast path, clipping on every edge, fully off screen,
    small and large sprites (pixel-identical frame buffer)
  - `Core_Dispatch` command 0: computed call through the command table,
    `pushf/pushad` … `popad/popf` preserve registers and flags
- `re/recomp/test_smc.c` runs the self-modifying affine texture mapper
  (`0x442ed6`; patches its shift count, texture base and step values) against
  a hand transcription: pixel-identical in 4 cases, with the patched fields
  pre-filled with garbage so stale values cannot pass. It is generated on its
  own (`--only 442ed6`) because that address is inside a function.

Building the test:

```bash
gcc -O1 -std=c11 -w -Ire/recomp -Ibuild/recomp/gen -Isrc/core re/recomp/recomp_rt.c re/recomp/test_proto.c src/core/*.c build/recomp/gen/gen_*.c -lm -o build/recomp/test_full
```

```bash
build/recomp/test_full assets
```

## Replacing generated functions with hand-written C

The second half of the hybrid plan: generated functions are replaced one by
one with readable C, each checked against the generated version.

This section describes stage B of the plan ([plan.md](plan.md), Phase 3):
register-exact replacements, checked on every call. It stopped on 2026-11-28
in favour of stage C, rewriting whole subsystems into plain C checked by the
game state after each subsystem call; the machinery below (differential
build, fuzz check, coverage and profiling builds) carries over.

- **Where**: `src/core/`. `replaced.h` lists the replaced functions
  (`HAND(<hex>, <name>)`); each is written as `HAND_FN(<hex>) { ... }`
  (`core.h`) in a source file of its own subject (`random.c`, ...), and the
  file is added to `ASTRO_HAND_SOURCES` in `CMakeLists.txt`.
- **How it is linked in**: the recompiler generates listed functions as
  `ref_<hex>` instead of `f_<hex>`, so every direct, tail and computed call
  reaches the hand-written `f_<hex>`.
- **What the default build leaves out**: the function table for computed
  calls (`gen_table.c`) lists, outside the differential build, only the
  functions whose address the original stores (any 4-byte value in the code or
  data image equal to an entry: 500 of 1 272). The generated code is compiled
  one section per function and linked with `--gc-sections` (`/OPT:REF` with
  MSVC), so the linker drops what nothing reaches: all `ref_` functions and
  the generated functions only the replaced code called (104 so far, among them
  the whole background but two starfield routines whose addresses sit in a
  data table, and the players' movement, ship drawing, weapons, fire
  handlers, beams and contacts). On 64-bit Windows the generated code is compiled without
  unwind tables, whose entries would otherwise keep every function.
- **Unreachable functions**: functions that cannot run in the port are
  listed in `re/unreachable.tsv` (address, name, and why: e.g. a core command
  the port never issues, whose handler's address is stored only in the
  command table). `recomp.py --unreachable` generates each as
  `f_<hex>(void) { rt_unreachable(0x<hex>u); }`, which aborts with the
  address: the table row stays valid, any test that reaches the function
  fails, and the functions only it called leave the default build through
  the linker. The differential build keeps the generated code, since the
  generated reference versions of hand-written functions may still call a
  function the C has superseded (e.g. the moving objects' hit handlers). A
  function cannot be both replaced and unreachable.
- **What it must do**: leave exactly what the original instructions left:
  registers (including the halves it does not use), the flags of the last
  flag-setting instruction (in p-code semantics: additions do not set AF),
  memory, the emulated stack, and on return the popped address in ESP, in
  Ghidra's EIP slot (`0x284`) and in `cpu.ret_addr` (`x86_ret()`).
  `core.h` has helpers for the common cases.
- **Names for the data**: `game.h` names the game state whose meaning is known:
  the frame (game time, random seed, horizontal scroll, arena), the target
  player, the hall of fame, the control words and
  the nine enemy classes' tables.
  Functions that work on these use the names and take the player or part as a
  parameter where the original repeats the code (`init_ship`, `energy_up`,
  `copy_record`, `limb_reach`); fields still unknown stay as addresses.
- **Records as structs**: `state.h` declares the records' layouts as packed C
  structs with the original's offsets and widths: the players'
  (`player_state`; `PL_GET(p, x)`, `PL_SET`, `PL_AT` for player 0 or 1),
  the shots' (`GET(missile_record, m, angle)`, `SET`, `AT`; with each list's
  address, count and size: `MISSILES`, `MISSILES_COUNT`, `MISSILES_MAX`) and
  those of the enemy classes (`enemy1_record`, `ENEMIES1`; what a wave
  copies from a template is a struct within, `GET(enemy1_record, e, kind.w)`),
  and the big enemies' and the bosses' (one of each, at a fixed address:
  `B4_GET(age)`, `B5_SET`, `B5_AT`, the final boss's `FB_GET(core.stage)`;
  the limbs of bosses 2 and 3 share a `limb_record`), the pickups
  (`capsule_record`, `ship_part_state`) and the level script's objects
  (`carrier_record`, `object1_record`, `mover_record`...), and the effects'
  (`piece_record`, `flash_record`, `puff_record`...; lists with a count for
  each layer have `PIECES_COUNT1`, layers 0 and 1, and `PIECES_COUNT2`).
  The data stays in the emulated memory and the macros still go through `MEM_RD` /
  `MEM_WR`, so the differential check sees every access. An access of another
  width than the field's stays explicit (`rd16(PL_AT(p, speed))`).
- **How it is checked**: the differential build (`cmake --preset diff`,
  `build/diff`, headless only) defines `RT_DIFF`. Every call of a replaced
  function then runs the generated version, records and undoes its memory
  writes, restores the registers, runs the hand-written version and compares
  the whole register file, the return address and every byte either version
  wrote (the stack below the final ESP is dead and ignored). A difference
  aborts with the call number, the register or address, and both values; at
  exit each function's number of checked calls is printed. Running the
  regression suite in that build checks the replacements on every state the
  recordings reach:

  ```bash
  cmake --preset diff && cmake --build --preset diff -j
  ctest --test-dir build/diff -j8 --output-on-failure
  ```

  The normal build's suite must then still give the same hashes.
- **Nested replacements**: a replaced function called during a check runs
  its generated version on the generated side and its hand-written version on
  the other, so the whole call tree is compared (this is how a function that
  is only ever reached from another one, like the blitter's clipping path,
  gets checked).
- **Shell callbacks**: a function that reaches a shell callback (sound,
  input, presentation) must not run the host twice. During a check the
  generated side really calls the host once and records the callback and every
  byte it wrote (`rt_diff_shell`); the hand-written side must make the same
  callbacks in the same order and gets the recorded writes replayed. A
  different sequence aborts the check. Host code must write emulated memory
  through the memory macros or call `rt_diff_note_range` first (the keyboard
  poll does); a write that bypasses both is invisible to the replay and makes
  the hand-written side diverge. A fuzz input can also set `rt_diff_shell_probe`: it
  is called before each callback on both sides and must give the same value,
  so what the shell sees can be compared even where a later write erases it
  (the menu's input hashes the frames it presents, which its exit slides
  over). `Core_CallShell` hides the registers a
  callback returns with; where the core calls one directly,
  `host_shell_result()` (`src/callbacks.c`) sets them, in a check too. One
  case is known: after a hit with a sound, the shots' collision scan calls
  Sound_Play in place of its hit handler and reads EAX and ZF. Until
  2026-12-15 the port left both as they were, so the remaining shots of that
  list could still hit, or the whole pass could end early.
- **Dispatchers**: `Core_Dispatch` runs a whole shell command (a level, a
  menu, the ending) per call. Checking it would compare once per level, say
  nothing about which function differs, let errors that later frames overwrite
  go unnoticed, and in recordings that end inside a level never run the
  hand-written side at all. It is listed as `HAND_UNCHECKED` in `replaced.h`:
  differential builds run its hand-written version without a check of its own
  (`rt_diff_pass`), so everything it reaches is checked per call. The six
  level commands (`0x408d06`..`0x408ea0`), which run a whole level through
  `Core_RunLevel` (`0x40ae24`), are dispatchers in the same way.
- **Game-state check** (stage C, `HAND_STATE` in `replaced.h`): for a
  subsystem rewritten in plain C, `rt_diff_check_state` compares memory
  (minus scratch registered with `rt_diff_add_scratch`), ESP and the return
  address, and of the registers and flags only those the generated version
  left as they were: those the hand-written side must leave alone too, since
  callers may rely on them (the renderer's callers keep values in the upper
  halves of EAX, EBX and EBP across a call). Every register byte and flag the
  generated version changed is then filled with garbage, so a caller that
  uses what the subsystem computes makes the game diverge and the replay
  hashes fail (checked: `Core_Random` marked this way fails both level-1 tests
  at once, because its callers use AX). For this a stage C entry leaves all
  registers and flags as it found them (`entry_regs` in `core.h` for entries
  that run register-level code); a value the original only happens to leave
  unchanged on some calls is poisoned on the others. `re/scripts/boundary_audit.py <address>` lists, per call
  site, the registers and flags the caller reads after the call before
  writing them (callees counted by what they read first and write on every
  path); it is a reading aid, since partial registers and cycles make it
  over-report, and the poisoning is the test.
- **Shared helpers** (stage C, `src/core/helpers.h`): small routines called
  from all over the core get a plain-C core that the rewritten subsystems
  call directly, and keep a register-level entry, a thin register-exact
  wrapper around the core, for the generated callers. Called directly, a
  core writes no registers, where the register-level call left results and
  arguments behind. So in the differential build the core poisons the
  registers and flags the original writes (`DIFF_POISON`,
  `DIFF_POISON_FLAGS` in `core.h`; AF is left alone, since the generated
  code does not model it), and the call site poisons the argument registers
  the original caller left set. Plain C that still hands such a stale
  register to a register-level callee then fails the game-state check
  instead of passing by chance; the wrappers overwrite the poison with the
  exact values. Where the entry runs the same worker on the CPU's registers
  rather than calling the core, the core is called from plain C only and
  poisons the argument registers too. Plain C that stands for a routine
  which keeps the registers (`draw_faces` for `Render_DrawFaces`) saves and
  restores them around the poisoning cores it calls. A core that runs its
  worker on a copy of the CPU's registers poisons just the 16-bit halves
  the worker changed (`diff_poison_regs`), so a path that leaves a register
  alone does not poison it.
- **Limits**: a function nobody calls in any recording cannot be checked, so
  it is not kept unless the fuzz check below calls it (`0x40b866`, `0x4422c2`).
- **What is left** (survey of 2026-11-27, `ASTRO_PROFILE` below): of 1 272
  functions 1 106 are still generated, about 660 of them called in the
  recordings. Few have anything in the way: none of the obstacles once
  expected stops a replacement. Self-modifying code is read from (and patched
  into) the code bytes in emulated memory, the x87 square root has a helper
  (`x87_isqrt`, which leaves the FPU registers as the p-code does), recursion
  and jumps into other functions are calls (`HAND_CALL`, or a plain call and
  return for a jump), and jump tables are switches. Of the functions with such
  features, these are still generated: two that patch or read patched code
  (`0x44413a`
  in the menu; `0x442b14`, never called, since rewritten in `disc.c`), and 16 menu functions with jump tables
  (11 never called). 137 functions share instructions with a neighbour, which
  only means the generated code has copies; the hand-written one replaces its
  own entry.
- **Call counts** (`cmake -DASTRO_PROFILE=ON`): every generated function
  starts with `RT_ENTER(<address>)`, empty in normal builds; in a profiling
  build it counts the calls, and at exit the counts are appended to the file
  named by `ASTRO_PROFILE_OUT` (`<hex address> <calls>` per line, one block per
  run), e.g. `ASTRO_PROFILE_OUT=calls.txt ctest` in that build directory.
- **Coverage**: a check only covers the paths that get run. The coverage
  build (`cmake --preset coverage && cmake --build --preset coverage -j`, then
  `ctest` in `build/coverage` and `gcov -b` on the `.gcda` files in
  `build/coverage/CMakeFiles/astro_core.dir/src/core`) instruments only the
  hand-written sources. The 14 recordings alone (measured 2026-11-26) reach
  every line and branch of 145 of the 189 functions and helpers: some lists
  are always empty (eight per-frame steps only ever took their early exit),
  some tables never full, some pointers never null.
- **Fuzz check** (`src/fuzz.c`, test `fuzz-core`): `ASTRO_FUZZ=all` (or a
  comma-separated list of names) calls 138 hand-written functions on random but
  consistent inputs after the shell's start-up and exits: their tables are
  filled with edge values (counts matching the live entries, a free slot where
  the code scans for one, full tables, null path offsets, non-zero divisors).
  In the differential build every call is compared with the generated version;
  `ASTRO_FUZZ_ITER` (default 2000, the test uses 5000) and `ASTRO_FUZZ_SEED`
  vary the run. It found two differences no recording reaches:
  `Core_FindEntryOrFree` overwrote ESI when the table is full (the original
  jumps out before setting it), and `Core_FillRandomPairs` left the carry of
  its `ADD AX, BX` instead of that of `ADD EBP, 2`. With it, 175 of the 189
  are fully covered (measured 2026-11-27). Still not reached: three edge cases
  of the blitters (a silhouette entirely right of the screen, zero-length lines
  and runs in `Core_DrawSpriteRemap`), one condition that cannot be true
  (`Core_InsertRank`: the count after the DEC is never negative), and paths not
  expected to run: the unwinding after a call whose callee returned elsewhere
  (`HAND_CALL`), the divide-overflow abort in `Core_PlayerDistance`, and the
  startup list mismatch.

Replaced so far (counts are of the hand-written side's calls, including
those inside the checks of other replaced functions):

| Address | Name | File | Checked on |
|---|---|---|---|
| `0x408f8c` | `Core_Random` | `random.c` | every call in the 14 regression recordings (166 538 in the full-game one); a wrong flag or a missing write is reported on the first call |
| `0x4137f4` | `Core_AddEntry8` | `pools.c` | 2 444 calls in the full-game recording |
| `0x41c033` | `Core_FindFreeSlot200` | `pools.c` | 219 063 calls in the full-game recording |
| `0x41cb30` | `Core_FindFreeSlot30` | `pools.c` | 5 335 calls in the full-game recording |
| `0x41c27d` | `Core_FindFreeSlot100` | `pools.c` | 2 376 calls in the full-game recording |
| `0x41c9b2` | `Core_FindFreeSlot25` | `pools.c` | 61 calls in the full-game recording |
| `0x41cdb2` | `Core_FindFreeSlot10` | `pools.c` | 88 calls in the full-game recording |
| `0x41cf6b` | `Core_WrapIndex` | `pools.c` | 1 390 calls in the full-game recording |
| `0x408cf1` | `Core_GetLevelScript` | `spawn.c` | 14 calls in the full-game recording |
| `0x41bea9` | `Core_StartObject28` | `spawn.c` | 1 043 calls in the full-game recording |
| `0x4435ec` | `Core_AddVectors` | `vectors.c` | 194 389 calls in the full-game recording |
| `0x44359c` | `Core_StepAngles` | `vectors.c` | 175 525 calls in the full-game recording |
| `0x443554` | `Core_NormaliseVectors` | `vectors.c` | 165 637 calls in the full-game recording; the IDIV by a zero sum would fault as in the original (never reached) |
| `0x41b54b` | `Core_WrapAngle16` | `vectors.c` | 3 670 calls in the full-game recording |
| `0x41c49a` | `Core_FindFreeSlot50` | `pools.c` | 46 calls in the full-game recording |
| `0x409658` | `Core_StoreFrameConstants` | `init.c` | 9 calls in the full-game recording |
| `0x409e91` / `0x409f04` | `Core_InitPlayer1Ship` / `2Ship` | `init.c` | 7 and 6 calls in the full-game recording |
| `0x445a93` | `Core_ClearTables` | `init.c` | 52 calls in the full-game recording |
| `0x40982e` | `Core_FillZeroThenOnes` | `init.c` | 17 calls in the full-game recording |
| `0x409818` | `Core_CopyRows` | `init.c` | 21 calls in the full-game recording |
| `0x41851f` / `0x418559` | `Player1_CanFire` / `Player2_CanFire` | `init.c` | 129 991 calls in the full-game recording (player 1); 3 403 in the two-player recording (player 2). They drop the caller's return address too (`ADD ESP, 4; RET`) |
| `0x4422d6` | `Core_PickNearerPlayer` | `init.c` | 384 489 calls in the full-game recording, 8 640 in the two-player one |
| `0x416ba1`, `0x416ba8`, `0x416baf`, `0x416bb6` / `0x416bff`, `0x416c06`, `0x416c0d`, `0x416c14` | `Input_KeyboardP1_Layout1`-`4` / `Input_KeyboardP2_Layout1`-`4` | `keys.c` | P1 layout 1: 163 657 calls, P2 layout 2: 3 403 (all recordings). The other six are **not called by any recording**: they share the checked body and differ only in the start of the key list; the fuzz check calls them |
| `0x41a93d` | `Core_ClearFinishedA` | `tables.c` | 130 092 calls in the full-game recording |
| `0x41b026` | `Core_ClearFinishedB` | `tables.c` | 130 092 calls in the full-game recording |
| `0x413849` | `Core_NextFrames` | `tables.c` | 130 092 calls in the full-game recording; now called from plain C (`palette.c`), its entry gone |
| `0x4135ba` | `Palette_StartFade` | `tables.c` | one call (its 720 components) in the full-game recording |
| `0x430874` | `Core_SetRecordFields` | `tables.c` | 9 calls in the full-game recording (which of its four cases are reached is not recorded) |
| `0x41b676` | `Core_SpawnShot` | `vectors.c` | 6 607 calls in the full-game recording |
| `0x419819` / `0x41aa6d` | `Core_StepEntries24` / `Core_StepEntries14` | `tables.c` | 130 092 calls each in the full-game recording |
| `0x4097d9` | `Core_CopyTiles` | `init.c` | 2 calls in the full-game recording |
| `0x433acd` | `Core_Cross4` | `init.c` | 151 974 calls in the full-game recording |
| `0x41be2a` | `Core_ProjectPoints` | `vectors.c` | 430 584 calls in the full-game recording; now called from plain C (`enemyshots.c`), its entry gone |
| `0x4434c4` | `Math_BuildRotation` | `vectors.c` | one call per recording that reaches it |
| `0x41cd6f`, `0x41cae3` | `Core_FillRandomPairs`, `Core_FillRandomFlags` | `spawn.c` | 88 and 5 335 calls in the full-game recording; they call `Core_Random` (the first hand-written functions to call another core function, through `HAND_CALL` in `core.h`) |
| `0x41b494` | `Core_PlayerDistance` | `init.c` | 200 720 calls in the full-game recording; calls `Core_PickNearerPlayer` |
| `0x408cb5` | `Core_CallShell` | `shellcall.c` | 455 182 calls in the full-game recording (454 962 checked on their own); the shell callbacks it makes are recorded and replayed |
| `0x408c44` | `Core_Dispatch` | `shellcall.c` | not checked itself (`HAND_UNCHECKED`): one call runs a whole command, 4 to 12 per recording; what it calls is checked per call |
| `0x409639` | `Core_ApplyCdVolume` | `shellcall.c` | 1 to 8 calls |
| `0x4096ae`, `0x4096df` | `Core_CopyRecord1/2` | `shellcall.c` | 1 to 3 calls each |
| `0x409791` | `Core_FillMarkerPairs` | `shellcall.c` | 2 calls |
| `0x408cc2` | `Core_Cmd00_GetRanges` | `small.c` | 11 calls |
| `0x40b81c` | `Core_ClearBlock55cab0` | `small.c` | 19 calls |
| `0x416c5d` | `Core_PollJoy00` | `small.c` | 1 128 calls (the other three joystick polls are written further down) |
| `0x41f0e1` | `Core_SetScrollWindow` | `small.c` | 1 call |
| `0x4342e0`, `0x43430a`, `0x434338`, `0x43435e`, `0x43438b`, `0x4343d4`, `0x4343f9`, `0x434429`, `0x43457c` | `Enemy1_TwinPod_Box_q`, `Enemy2_Orb_…`, `Enemy3_Dome_…`, `Enemy4_Claw_…`, `Enemy5_Gunship_…`, `Enemy6_Mech_…`, `Enemy7_Cruiser_…`, `Enemy8_Bomber_…`, `Enemy9_Turner_Box_q` | `hitbox.c` | 5 371 to 67 776 calls each (bounding boxes of objects) |
| `0x43444f`, `0x434472`, `0x434495`, `0x4344b8`, `0x4344db` | `BossArm_SegmentBox1_q`-`5_q` | `hitbox.c` | about 31 000 calls each |
| `0x41b710`, `0x41b9b6` | `Core_ReloadEntries1/2` | `counters.c` | 46 calls each |
| `0x41bd40`, `0x419446`, `0x419971`, `0x41abba` | `Core_StepDeadlines`, `Core_StepEntriesA/B/C` | `lists.c` | 46 and 137 037 calls each (per-frame steps over entry lists) |
| `0x446bc6`, `0x41b944` | `Core_AddEntry5`, `Core_AddPhaseEntry` | `lists.c` | 6 542 and 62 calls |
| `0x41cf17` | `Core_FindFreeSlot50b` | `misc.c` | 80 calls (carry = table full; named by capacity, like those in `pools.c`) |
| `0x44688f`, `0x446c99` | `Core_CopyRun`, `Core_CopyScreen` | `misc.c` | 1 200 057 and 22 690 calls (`0x42d529`, `0x446e32` and `0x424320` are not called by any recording) |
| `0x444a7c`, `0x41b740`, `0x414a91` | `Core_InsertRank`, `Core_LookupSigned`, `Core_StepTimerPairs` | `stage.c` | 1 (thin: the carry-set path with the backward copy), 1 530 and 274 074 calls |
| `0x42aab2` | `Math_VectorAngle` | `math.c` | 61 933 calls; the x87 square root through `x87_isqrt`. One worker on a register set: `vector_angle` runs it for plain C (`scriptobjs.c`) |
| `0x4438bc` | `Core_SortDescending` | `math.c` | quicksort; registers pass through `cpu` around the recursive calls. Its callers `0x424c0d` and `0x42f64e`; `Render_DrawFaces` sorts with a plain-C copy (`faces.c`), which returns the registers the recursion leaves, as the original goes on with them |
| `0x4431db`, `0x44334b` | `Math_RotateVertices`, `Math_RotateVerticesScaled` | `math.c` | 165 637 and 71 443 calls in the full-game recording (they patch the rotation matrix into their own IMUL immediates) |
| `0x442f91` | `Math_AngleToTable` | `texture.c` | 202 calls in the full-game recording (outside the texture mapper, which now converts the angle in plain C) and 4 000 fuzz calls |

### Stage C modules

Whole subsystems in plain C, checked by the game state (`HAND_STATE`, see
"Game-state check"). Their entry points are listed in `replaced.h`; the
functions below them are plain C and no longer listed, and the register-exact
functions they superseded were removed.

Plain C calls a function that is still register-level (generated or
register-exact) by setting the registers the callee reads and calling
`core_call` (`core.h`), which pushes the original return address and stops if
the callee returns anywhere else.

| Entry | Name | File | What it covers | Checked on |
|---|---|---|---|---|
| `0x41cf84` | `Level_ScrollAndDraw` | `background.c` | the whole background, one frame: the main scroll (`Level_Scroll`, with the speed list and the level script through `core_call` of `Script_Run`), the parallax layers B and C and their new strips, layer A's new strips (two planes), and the frame composed from the layers: the layer views, plain copies and clears, the three composing routines and layer A in front, the decoration sprites (drawn by the plain-C sprite routine) and the starfield (moves, colour cycling, five plotting ways). Superseded 20 register-exact functions (`Core_CopyStripA`, `Core_CopyStripB`, `Core_CopyBlock16x20`, the seven record loops of `recs.c`, `Core_StepBytes10`, `Core_StepWords10`, the three record-set drivers, `Core_LayerOffset0/1/2`, `Core_ClearBlock3e80`, `Core_CopyRowsSkip`) and the register-exact `Level_Scroll` and `Level_ScrollAndDraw` | 130 157 calls in the full-game recording, each checked |
| `0x41f0d0` | `Level_SkipAhead` | `background.c` | the level-script command that fast-forwards the level (`Level_ScrollAndDraw` repeated; the script waits meanwhile; keeps EBP) | 4 calls (inside `Level_ScrollAndDraw`'s checks) |
| `0x442454`, `0x4425dc`, `0x442758` | `Core_DrawSprite`, `Core_DrawSilhouette`, `Core_DrawSpriteRemap` | `sprite.c` | RLE sprites: one blitter (visibility tests, the whole-sprite path, the clipping path with the original's 16-bit edge arithmetic) with three inks: the pixels, a fill pattern, a blend through a colour table (whose address the original patches into its own code, stored too). `Core_DrawSpriteClipped` (`0x4424f0`) is internal. Callers keep the upper halves of EAX and EBX across a call | 4 813 188, 1 464 and 6 485 695 calls in the full-game recording, each checked |
| (`0x4428cb`, `0x442b14`, `0x442c57`) | `Render_Disc`, `Render_BlendedDisc`, `Render_BlendedRing` | `disc.c` | filled discs and a ring (the explosion and shield effects): line pairs mirrored about the centre row, half widths from a cosine table in the arena, clipped with the original's signed comparisons; two colours with edge pixels, or blended through a colour table whose address the original patches into its own code. The ring's segments (`0x442e3d`, superseding the register-exact `Render_RemapSpan2_q`) are internal. The working values stay in memory as the original leaves them. Called from plain C (`effectsdraw.c`) since the effects were rewritten; their own entries are gone | inside the effects' checks: the ring in the recordings, the two discs (which no recording draws) in the effects' fuzz inputs; before, 2 000 fuzz calls each of their own (planted bugs in each of the three were caught within 34 calls) |
| `0x442ecc`, `0x442e98` | `Render_TextureAffine`, `Render_TextureCentred` | `texture.c` | the affine texture mapper: steps per pixel and row from the angle (a sine table in the arena), the zoom and the quad's size, the first pixel's texture coordinates, clipping with the true signed values; then a colour-keyed loop over 16.16 coordinates (v with its halves swapped, so that its fraction carries into the row). The set-up `0x442fa8` is internal; the centred one fills in the reach and offsets first (called from plain C, `enemyshots.c`, its entry gone). The temporaries at `0x46ff5c..` and the fields the original patches into its own loop are written as it leaves them | 94 419 and 139 096 calls in the full-game recording, each checked; 2 000 fuzz calls each (planted bugs in the loop, the clipping, the set-up and the centring are caught) |
| `0x44392c`, `0x443d40` | `Render_FillPolygon`, `Render_BlendPolygon` | `polygon.c` | the polygon fillers, one routine with two inks (a fill with the original's byte and dword stores, or a blend through a colour table whose address the original patches into its own code): the top point, the direction from its neighbours' slopes, both sides walked edge by edge with 10-bit fractions, clipping row by row when a point is off the screen (16-bit unsigned tests). The working values stay in memory. Both are called from plain C (`enemyshots.c`, `faces.c`), their entries gone | the blended one: 362 462 direct calls in the full-game recording, each checked, the flat one only inside `Render_DrawFaces`; 2 000 fuzz calls each (planted bugs in the span stores, the top point's ties, the direction, the clipping order and the off-screen flags are caught) |
| `0x44360c`, (`0x443859`, `0x4435fc`) | `Render_DrawFaces`, `Render_BlendFaces`, `Core_OffsetVectors` | `faces.c` | the 3D renderer's faces: culling by the screen points' cross product, the average depths, the depth sort (a copy of `Core_SortDescending`), shading against the light with the normal's length through `x87_isqrt`, projection, and the fillers called directly. The other two are called from plain C (`effectsdraw.c`) and no longer have entries | 148 132 calls in the full-game recording, each checked; the other two inside the 3D pieces' checks (before: 19 326 and 2 033 calls of their own) |
| `0x424512`, `0x4247d5`, `0x424828`, `0x424b55`, `0x424bb7`, `0x424ff8`, `0x425219`, `0x425403`, `0x425ec0`, `0x4259eb`, `0x42622b` | `Enemy1_Step` .. `Enemy9_Step` | `enemies.c` | the nine enemy classes: each class's drivers (movement, paths and wave patterns, state handlers, damage stages and their blink, guns, sprites, the 3D models of classes 2 and 3 with class 3's depth sort, class 6's turret through the texture mapper, class 8's launches, class 9's dives). What the classes share is called register-level with `core_call` (the target, `Core_PlayerDistance`, the bullet spawner, the 3D helpers, class 8's effect, sound and launch slot), with the registers the original has at each call, and the drivers go on with the registers those calls leave where the original does | 130 092 frames of every driver in the full-game recording, each checked; classes 1, 8 and 9 also 2 000 fuzz calls each (the players on the screen, as the aim's square root needs). Class 6's aim and volley (`0x4256cc`, `0x4257a0`, with `0x425731`, `0x4257f4`, `0x4258ec`, `0x42596f`) are plain C, and class 6 has 2 000 fuzz calls of its own: sweeping or aiming at the nearer player near the arc it may not point into, volleys of one to three guns as hazards or polygon objects, with room for their muzzle effects or none, the turret's texture at the game's texture sizes, and sometimes the turn exactly on its wrap. Of 110 planted bugs in that code 8 are not caught: 7 that cannot change the result (boundaries at values the game's angles, multiples of 4, never take; clamps and a wrap giving the same value; an argument the sound ignores) and a rounding constant off by 4, which moves a shot only for 4 products in 65 536. Planted bugs in classes 2 to 9 are caught by the full game, except class 8's launch distance and class 9's dive side, which only the fuzz reaches, as with class 1's |
| `0x4162a4` | `Player_Move` | `player.c` | the players' movement: controls through each player's reader (register-level), fire held while a player cannot act, the autopilot, swapped controls, the ship window's cursor, tilt and the view's lean, the move within the playfield, the view's scroll by what the players ask; one routine for both players on their fields | 130 092 frames in the full-game recording and 3 832 in the two-player one, each checked; 2 000 fuzz calls (both players, random keys through the four keyboard schemes; planted bugs in the clamps, the autopilot, fire, the window, the lean, the scroll, the intro and the swap are caught) |
| `0x414884` | `Player_ShipState` | `player.c` | the ship state: the random seed (`core_random`, a plain-C Core_Random), three values sliding towards their targets, ship speeds and the view's lean range, the shown energy and the drain, a special ship coming apart (both players' `Ship*_Disassemble`; its pieces go into free slots whose addresses keep the caller's upper EBP, as the original's do) | 130 092 frames in the full-game recording and 3 832 in the two-player one, each checked; 2 000 fuzz calls (planted bugs in the slides, speeds, lean ranges, coming apart, the gauge, the music, the drain and the pieces are caught) |
| `0x4174fd` | `Player_DrawShips` | `player.c` | the ships drawn: each player's ship by tilt (plain or in a silhouette while its gauge blinks or it flashes, blinking out at 1 shown energy), a flame burst or the exhaust flames, the sphere around it (its models rotated, moved and projected register-level, its faces by `draw_faces`), the pieces of a ship that came apart and a ship being assembled (which becomes the player's at the end); the ship types' drawing hooks are entries of their own: `Ship4_DrawHook` (`0x41804e`, the shield), `Ship6_DrawHook` (`0x418278`, the charge's disc through `render_disc`) and `Ship9_DrawHook` (`0x4183ca`, a sound) | 130 092 frames in the full-game recording and 3 832 in the two-player one, each checked (the bot never flies ships 4 or 6); 1 000 fuzz calls with one-pixel sprites, a small model and flat faces in scratch memory, every hook among them (planted bugs in the blinking, the silhouettes, the flames and bursts, the pieces, the assembly, the sphere, the shield, the disc, RAIDEN's sound and the hooks' order are caught) |
| `0x4183ee` | `Player_Weapons` | `weapons.c` | the weapon step: the falling bombs that drop small shots, the homing missiles (the targets on the screen are listed from every kind of enemy, boss and part; each missile turns towards the nearest by its turn rate, with the original's Newton square root and Core_LookupSigned, moves along its angle and leaves trails), the satellites (ship 6's going back to it while fire is held, through their placing handlers), each player's fire cooldown, fire handler (register-level for now) and ship 8's beam gauge; the plain shot lists stay the register-exact replacements they were | 130 092 frames in the full-game recording and 3 832 in the two-player one, each checked; 1 000 fuzz calls with a few records in every list and every target source |
| `0x418471`.. | `Ship*_Fire1`, `Ship*_Fire2` | `fire.c` | the ships' fire handlers, the 16 entries of the handler table (player 1's and player 2's for ship types 0/4, 1, 2, 3, 5, 6, 7 and 9; type 8's is a bare RET): the main gun and the second weapon, each special ship's shots, ship 2's homing missiles, ship 6's charge shot and satellites, RAIDEN's mega bomb; Player1/2_CanFire, which return past their caller, become a test; the shared spawners take the player's mark (`0x46ff80`); the sounds stay register-level | inside `Player_Weapons`: 129 991 calls of the main ship's player-1 handler and 101 of RAIDEN's in the full-game recording, both players' in the two-player one; 400 fuzz calls of each entry with every shot list near or at its cap |
| `0x41897e` | `Player_DrawBeams` | `weapons.c` | both players' ship 8 beams by their gauges: the charging disc (`render_disc`), the beam's frames starting, firing and fading from three tables (the 18 frames, `0x418cb7`..`0x41919a`, are entries of their own, one table-driven routine: a head sprite, a column of pieces, a cap, a sound), the energy drain, and the music following the beams fired at full charge | 130 092 frames in the full-game recording, each checked (the bot never flies ship 8); 1 000 fuzz calls with one-pixel sprites in the arena, every frame reached (planted bugs in the frames, the gauge's stretches, the disc, the drain and the music are caught) |
| `0x4328ef`, `0x432974` | `Player1_Contacts`, `Player2_Contacts` | `contacts.c` | each player's contacts: its box, the pickups it touches (their handlers by kind), the floating ship part (sparks, the ship window, the parts' bits and the window's pictures), and its contact with every enemy, big enemy part, boss outline (segment tests) and arm, hazard, shape and pixel-tested object; the player's hit (`0x433bd3`: a special ship's energy and spark, the main ship's losses and its explosion `0x433d4d`) is plain C too, and a hit that costs the ship unwinds the scan as the original's saved ESP does. The hits it deals are in `deaths.c` and `bosses.c`; the small enemies' boxes and the segment test stay register-level; the pixel test (`0x433b65`) is plain C and leaves the registers as the original does; its fuzz masks are sometimes rows of one bit against a dense ship, so the shift, the side and the row count decide (of 19 planted bugs in it 4 are not caught: 3 registers nothing reads, and a row count off by one, which matters only when it comes out exactly zero) | inside `Player_Move`: 129 953 calls of player 1's in the full-game recording, both players' in the two-player one; 4 000 fuzz calls in four kinds (the enemies; the hazards, shapes and pixel-tested objects near the ship; the pickups and the part; the bosses with their health and level), on a special ship and with box edges on a record's (planted bugs in the boxes, edges, lists, parts, outlines, arms, hazards, pickups, the part and a special ship's hit are caught; the main ship's hit, explosion and the unwinding, which the fuzz cannot reach without the level's sprites, by the full-game recording) |
| `0x434c32` .. `0x435bd6` (25 entries) | `Shots_VsEnemyShots` .. `Shots_VsClass10` | `collide.c` | the players' shots against everything they can hit: one pass per kind of target (its box, then the scan `0x435cd4` over the eight shot lists, the blasts' second boxes and the two sweeping ships), and one routine for the original's 282 hit handlers, driven by a table of weapons and one of targets: the damage, the score's owner, the hit, the spark, the shot's end, a blast's wear, the bosses' stagger and shake. What the hit does is in `deaths.c` and `bosses.c`. The original calls the handlers through `0x46ffb0`, which every sound overwrites with the shell callback's address, so after a hit with a sound the next shot of the list calls the sound routine instead: kept as it is | every recording; fuzz inputs for all 25 passes, with each weapon alone and mixed, held-off sounds, blasts of each strength and targets off the screen: every line and all but two branch outcomes of the file |
| `0x436399`, `0x4241f2`, `0x424252` | `Blasts_Burst`, `KillAll`, `KillObjects` (now called from plain C, `playershots.c`, its entry gone) | `sweep.c`, `deaths.c`, `bosses.c`, `effects.c` | the hits and deaths of everything that can be hit. `deaths.c`: one hit and one death routine for the enemy classes 1-10 on a table (flash, health, points or a bonus shown), the armoured objects' plates, the pickups and objects 1-4, and the 32 death handlers their records name by address (a table of explosions, a table of object wrecks and six of their own; an address that is none of them is called register-level). `bosses.c`: the big enemies (flinching parts, the wreck's 20 pieces) and the bosses of all levels: smoke by health, shakes, arms that share the damage, the explosions and the next script. `effects.c`: an animated piece, a puff of smoke, a ring, debris and 16 scripted bursts; a full table ends an explosion where it ends the original's. `sweep.c`: a blast that bursts (everything within 30 steps of 8 pixels, the harder the nearer), and "destroy everything". These are also called directly by `collide.c`, `contacts.c` and `movers.c` | every recording (`KillAll` 46 times in the full-game one); fuzz inputs with every death handler, dying and healthy bosses, all targets at once and full or nearly full effect tables: every line of the four files. Planted bugs in the tables, the shared damage, the wreck, the sweep's order and the boxes are caught. One input the original cannot meet is left out: a contact with a boss whose stagger counter has run out passes leftover registers as the shake (the counter is reset as soon as it does) |
| `0x41f109` | `Script_Run` | `script.c`, `waves.c` | the level script: the commands (layers, speeds, texts, fades, music, jumps) and the stops with everything they bring in: one table for the 15 kinds of group that are lists of records, seven routines for the other kinds, and the bosses' set-ups as tables of zeros and constants. `Math_PlanMove3D` became plain C with it | every recording; fuzz inputs with every command (also those the game's scripts do not use), every kind of group, full tables, all ship-part sets and the bosses' memory filled with junk first: every line of both files. Of 45 planted bugs (with the next entry's) one is not caught, because it changes nothing: the fast-forward puts the field back |
| `0x4264e0` | `Class10_Step` | `enemies.c` | the class 10 ships: the course, the gun (bullets, or a fan of hazards through `hazard_spawn`, `0x41bc3e` in plain C), the sprite | recordings; fuzz inputs: every line |
| `0x42f457`, `0x42fd83`, `0x4267c3` | `Boss4_Step`, `Boss5_Step`, `Boss45_Draw` | `boss45.c` | the bosses of levels 4 and 5: health stages and the fire delays they set, the recorded courses, the models (sorted segments; a body with four turning arms), what is drawn before and after the other enemies, eight guns | recordings; fuzz inputs on short courses: every line |
| `0x43060a` | `FinalBoss_Step` | `finalboss.c` | the final boss: the outer part that opens and shuts with four attacks, the turrets and the dome, the core with six attacks, its smoke; one timing routine for all twelve attacks; and the script's objects 4 | recordings; fuzz inputs: every line. Of 39 planted bugs (with the bosses above) three are not caught, and reading the code shows why they have no effect: the guns' range divisors are constants, so the quotient's high word is always 0; of the level 5 boss's arms only two ever count as turning, so the order they are checked in is the same; and `Core_SpawnShot` wraps a fan's angle itself |
| `0x4267ce` | `BigEnemies_Step` | `bigenemy.c` | the big enemies (the boss of level 1, two in level 4): the head on random paths or after the player, the trail its ten parts are drawn along, the rays and two guns, the next script when they are gone | recordings; fuzz inputs: every line. Of 51 planted bugs two are not caught and have no effect: a fire delay of 200 set to 200, and a lower limit the range divisor (a constant) never lets the count reach |
| `0x4274f3`, `0x42753e` | `Boss2_Step`, `Boss2_Wreck` | `boss2.c` | the boss of level 2: its phases, path, shakes and turn, its four jointed arms, four attacks and five guns, its drawing; and its wreck and the arms shot off it, falling and lying on the ground, then the next script | recordings; fuzz inputs: every line. Of 75 planted bugs one is not caught and has no effect: a second muzzle flash tried although the first found no free record (there is none for it either) |
| `0x42bee4`, `0x42bf36` | `Boss3_Step`, `Boss3_Wreck` | `boss3.c`, `limbs.c` | the boss of level 3: its arrival from far away, its phases, path, shakes and turn, its trunk, tail and four limbs, five attacks and three guns, its drawing; and its wreck. What it shares with the boss of level 2 is `limbs.c` | recordings; fuzz inputs: every line, and all of 86 planted bugs caught |
| `0x4234a8` | `Capsules_Step` | `pickups.c` | the capsules: opening, what comes out (a ship part, a pickup, or one chosen by what the player lacks), moving and drawing, with the floating part. `pickup_take`, called by the contacts, replaces both players' 32 pickup handlers (`0x471014`, `0x471094`) | recordings; fuzz inputs (its own and the contacts'): every line, and all of 85 planted bugs caught |
| `0x414fe7` | `Hud_Draw` | `hud.c`, `shipwindow.c`, `text.c`, `shape.c` | the status display: scores, lives, the weapon's cells, energy; the players' ship windows (the turning box, the ships' list, a part just collected), which also open and choose a ship here (called by the movement and the contacts); the texts' letters, flying in as scaled span shapes and standing as sprites (`text_show`, called by the frame loop and the script) | recordings; fuzz inputs (its own, the movement's and the script's): every line |
| `0x415ed2`, `0x415b76` | `Bonus_Draw`, `Capsule_Markers` | `hud.c` | the bonuses shown where they were earned; the markers that turn in over a closed capsule when a player is lined up with it | recordings; fuzz inputs: every line. Of 540 planted bugs in the three files (generated: a number, a comparison or a step changed) 19 are not caught, none of which the game can show: sizes of pictures that are never cut at an edge, limits that other checks keep, arguments that are ignored |
| `0x41bf08`, `0x41bf44`, `0x41c150`, `0x41c29c`, `0x41c4b9`, `0x41c4f1`, `0x41c672`, `0x41c790`, `0x41c7cd`, `0x41c9d9`, `0x41ca13`, `0x41cbe0`, `0x41cc20`, `0x41cddc` | `Pieces_Draw2`, `Pieces_Draw01`, `Flashes_Draw`, `Models_Draw`, `Discs_Draw2`, `Discs_Draw01`, `Glows_Draw`, `Debris_Draw2`, `Debris_Draw01`, `Puffs_Draw2`, `Puffs_Draw01`, `Rings_Draw2`, `Rings_Draw01`, `Textures_Draw` | `effectsdraw.c` | the effects drawn layer by layer, each table once for layer 2 and once for layers 0 and 1 where it has layers: animated sprites, sprites placed alone or on an object, 3D pieces with their trail, growing discs alone or on an object, rings of shrinking circles (a circle too small to draw steps only its inner size on, as in the original), smoke and particle rings, turning textured quads; each moves with its layer, counts down and ends off the screen or at the end of its frame list. Superseded the nine per-record routines and the entries of `Render_Disc`, `Render_BlendedDisc`, `Render_BlendedRing`, `Render_BlendFaces` and `Core_OffsetVectors`, which plain C calls directly now | recordings; fuzz inputs (one per table, both layer groups, records alone or on an object, near the ends of the screen range, radii just short of rounding): every line, and every line of `disc.c`. Of 354 planted bugs (generated: a number, a comparison or a step changed, a call dropped) 11 are not caught: four change only when the original traps (a divide out of range), seven cannot change the result (a clamp to 1 of 1, an angle of 0 wrapped to 0xb40 and back) |
| `0x4227ee` | `ScriptObjects_Step` | `scriptobjs.c` | the level script's objects: the players' shots against the four tables (`collide.c`), then the carriers (moving by their own list of steps, firing, their light blinking; shot down, they fall), and objects 1, 2 and 3 (moving by their lists, their guns animated: bullets, a fan, a hazard aimed back along the aim, or a ring of hazards; objects 3 turn a step at a time to the nearer player and fire once facing it; shot down, objects 2 and 3 play their end). The hazard spawner `0x41bc3e` is plain C in `stage.c` (`hazard_spawn`) for every plain-C caller (the bosses of levels 2, 3 and 5, class 10, these objects); its generated version serves `0x4258ec`. Superseded the four per-table routines, `Core_VectorOffset` (its entry gone), `Core_AimAngle`, `0x41b568`, `0x41b6e8` and the sound helpers `0x447733`, `0x447757` | recordings; fuzz inputs (up to four records of each table, some shot down by the shots' pass first, guns of every kind, objects 3 facing their direction or a step from it, guns at the hazards' lowest place): every line, and every line of `hazard_spawn`. Of 350 planted bugs (one does not compile) 17 are not caught, none of which can change the result: a clamp's bound moved onto the value it clamps to, a sound helper's unused argument, a call's return address, the size of a poisoned register, the objects' smallest distance step (the distance is at least 3), an angle offset of 0, and branches the values never take (a negative angle, the turn's sign after its wrap) |
| `0x41b37e` | `EnemyShots_Step` | `enemyshots.c` | the enemies' bullets, hazards and shapes, each table after its pass of the players' shots (`collide.c`), then the polygon objects. Bullets animate, move by their steps and are drawn from the picture before the step; hazards move along their angle at their speed, turn by their list of turns and are drawn by the centred texture mapper; shapes ramp up their speed and, while their counter runs, turn toward the nearer player within a limit that shrinks every few frames, drawn by the picture for their angle; polygon objects move away, end past their depth and, every few frames, project their polygons and fill or blend them. A record that leaves the screen or reaches its end picture frees its slot; at the last record the table's step ends. Superseded the four per-table routines and the shapes' turn and aim (`0x41b393`, `0x41b78c`, `0x41b9e6`, `0x41bb8c`, `0x41bbe6`, `0x41bd7c`), and the entries of `Core_ProjectPoints`, `Render_TextureCentred` and both polygon fillers | recordings; fuzz inputs (the game's types with pictures in scratch memory, up to twelve records of each table near and past the screen's edges and at the ends of their pictures, shapes with wide and narrow turn limits aiming at either player, polygon objects at every depth and blend): every line. Of 200 planted bugs 6 are not caught, none of which can change the result: a clamp's bound moved onto the value it clamps to (twice), the turn's wrap moved to an odd angle (twice; angles are multiples of 4), a zero point count (no polygon type has one) and a call's return address |
| `0x418593`, `0x423d46` | `PlayerShots_Step`, `Armoured_Step` | `playershots.c` | the players' shots drawn, list by list (the second weapon's bombs, the main gun's shots, ALPHA's, the homing missiles by their angle, ships 2, 3, 5, 6 and 7, the satellites but those just launched), each with its picture from the game's tables, some blended; then the mega bombs: from their eighth frame everything is killed every frame for their player (`KillAll`, `KillObjects`), by frame two puffs go up and a sound cue is queued, and the bomb ends at its table's end. The armoured objects after their shots' pass: they scroll with the layer, follow their list of steps, end past the bottom, and are drawn through their two picture lists, blended or not. Superseded the seven drawing routines, the mega bomb `0x4191e1`, `0x423d51` and the entry of `KillObjects` | recordings; fuzz inputs (every list up to twelve records, past the screen's edges, at every picture the game's tables give, missiles at the angle's wrap, waves at their last frames, mega bombs at every frame with the puffs' table full or nearly and the cue table full; armoured objects at the bottom, with and without steps and picture lists): every line. Of 224 planted bugs 5 are not caught, none of which can change the result: two calls' return addresses and three sprites' widths one larger (the width only picks between skipping, clipping and the fast path, and the pictures fit their widths) |
| `0x413562` | `Palette_Step` | `palette.c` | the palette's frame step: a fade (720 words in 8.8, each by its own step, rounded into the faded palette; at its end the palette becomes the fade's target), the colour animations (`Core_NextFrames`), a flash cue every so many frames, then the flashes: each script in the cue table (after its delay) adds signed offsets to red, green and blue, clamped to -0x3f..0x3f, 3 bytes a frame, and ends at 0x7f; with any cues the palette goes through a copy with the offsets added (the true sum below 0 is 0; above 0x3f as a signed byte, 0x3f). Then the conversion for the screen's depth: bytes at the channels' offsets (24 and 32 bits), the pointer kept (8 bits for command 14) or `PALETTEENTRY`s (the port's 8-bit screen). The 16-bit conversion runs on masks and rotations the game patches into its own code; reaching it stops the program, as the generated code did. Superseded `0x413577`, `0x41381c`, `0x413616` and the entry of `Core_NextFrames` | recordings; fuzz inputs (palettes of 6-bit colours and of any byte, fades at their last steps, the animations with signed frame offsets, flash scripts with small and large offsets in a cue table empty, part full or full, every depth but 16 bits with the channels anywhere): every line but the 16-bit stop. Of 94 planted bugs 6 are not caught: three cannot change the result (a clamp's bound moved onto the value it clamps to, twice, and a zero sum, 0 either way) and three change only what a 16-bit screen does, which stops both sides |
| `0x446ec8` | `Sound_Step` | `sound.c` | the frame's sound step: the sound helpers' eight hold-offs count down; the sounds in sequence (up to ten entries: after its delay, in odd frames, an entry takes its next step: a negative one ends it, 0 is a pause, else the step names an entry of its table, whose helper is called with that entry's ECX and EAX, through the pointer 0x46ffb0 as the original; helpers written in C are called as such, any other by its address); then the music's volume a step nearer its target, or at it when the step would pass it (signed compares), and the shell's `Music_SetVolume` with it in place of the player's setting, which is put back. Superseded `0x446ed8`, `0x446f29`, `0x446f31`, `0x446fe8` | recordings; fuzz inputs (the game's step lists and table at every step and their ends, a scratch table with helpers of every kind, hold-offs set and clear, delays, odd and even frames, the volume at, a step from and far from its target either way): every line. Of 46 planted bugs 7 are not caught: the registers and return address of the call by address (the generated helper reads neither), a call's return address, a compare's bound moved onto the value it picks, and the volume passed to the shell (the target instead of the new volume): the check compares the shell's callbacks and their writes, and the headless one reads no memory |
| `0x40b7e4` | `Keys_Read` | `keys.c` | the shell's keyboard read (`Input_PollKeyboard`, through `Core_CallShell`), then each key's 2-bit history shifts in its state (bit 7), a dword of four keys at a time, so a history's bit 7 carries into the next key's bit 0 as in the original. Register-exact (the menus call it): ESI and EDI after the tables, ECX 0, EAX and EBX the last dword's, the flags of the last `DEC ECX` | recordings (every frame and menu); fuzz inputs (keys held down through a test hook in `input.c`, `input_fuzz_keys`, OR'ed into the host's keys and cleared before every input; histories of any byte): every line. Of 18 planted bugs 4 are not caught, none of which can change the result: a call's return address, two starting values the loop overwrites, and a mask bit the shift drops |
| `0x446bfc`, `0x446cd7`, `0x446d4e`, `0x446da9`, `0x446e32`, `0x446e5a` | `Menu_Present`, `Menu_DrawText`, `Menu_CopyBlock`, `Menu_AddGlyph`, `Menu_FirstKey`, `Menu_HallOfFameLines` | `menudraw.c` | the menus' drawing primitives in the 640x480 true-colour mode: the dirty rectangles copied to the screen (after the whole-screen copy `0x446c99` if asked), lines of text in a colour, each glyph added (saturated) to the back buffer's three channels, a block of the background picture copied back, the first key just pressed (one found last of the 256 reads as none, as `REPNE SCASB` leaves it), the hall of fame's eight lines with the scores' places from the glyphs' advances. Register-exact (the generated menus call them): translations that leave the registers and flags as the original does | recordings (`replay-menus`); fuzz inputs on a back buffer of 3 or 4 bytes a pixel with the channels in any order and rows sometimes padded, glyphs some without a picture, rectangles of no width, keys found at the end: every line. Of 105 planted bugs 6 are not caught, none of which can change the result: a saturation test that gives 0xff either way, a call's return address, a remainder the next loop overwrites, and register writes one byte too wide whose extra byte is written again or unused |
| `0x446608`, `0x4466c3`, `0x4468c1`, `0x44695d`, `0x446b1d` | `Menu_SlideStart`, `Menu_SlideStep`, `Menu_TextLayout`, `Menu_TextReveal`, `Menu_PromptBlink` | `menudraw.c` | the menus' effects: a new picture sliding in line by line from either side behind a glow added to it (its start: the lines' positions, the glow's ramps; each frame: the lines moved, clipped to the row, the glow and the picture drawn on the screen; the run copies `0x44688f` and `0x446831` are plain C now and stubbed), the text laid out character by character and revealed (the background restored under the characters on the way, their states stepped by 4, one reaching 0x18 at a time, the characters added and marked dirty), the blinking prompt. Register-exact, as the generated menus call them | recordings (`replay-menus`); fuzz inputs on the menu back buffer: lines starting across and off the row from either side, glows up to 64 pixels wide, pictures differing from the buffer, up to five lines of up to 20 of the font's characters (space to `Z`: the glyph records end at `0x510994`), lines part-way through their reveal or waiting: every line. Of 229 planted bugs 7 are not caught, none of which can change the result: flags written again before anything reads them, a saturation test, clips at 0 that change nothing, a test of a bit that is clear there, a call's return address |
| `0x445ec1`, `0x445ed0`, `0x445f1d`, `0x445f57`, `0x445fd7`, `0x445fea`, `0x446011`, `0x44604c`, `0x4455e0`, `0x4457db`, `0x444e39`, `0x444d33`, `0x444dc5`, `0x44535c` | `Menu_PickedBoxRestore`, `Menu_BoxRestore`, `Menu_PickedTextCycle`, `Menu_OptionsScroll`, `Menu_OptionsUnscroll`, `Menu_OptionsMove`, `Menu_ShownBoxesRestore`, `Menu_ShownTextsDraw`, `Menu_PickByPlayers`, `Menu_PickByOffset`, `Menu_NameWrap`, `Menu_CursorBlink`, `Menu_CursorRedraw`, `Menu_SliderDraw` | `menudraw.c` | the option lists: an option's box restored from the background and marked dirty (`0x445edc` is plain C now and stubbed), the picked option's text in the next colour of a cycle, the list scrolled so that the picked option is shown (the texts shown listed, the boxes' common left and width), moved back, the shown boxes restored and texts drawn; two values from tables in the code (by the number of players, by an offset); the hall of fame name's place wrapped; the name's cursor blinking and redrawn; a slider drawn from the full and the empty bar's pictures. Register-exact, as the generated menus call them | recordings (`replay-menus`); fuzz inputs with one to eight options within the screen, the picked, first and last shown as the menus keep them, the boxes' common left and width sometimes stale, sliders at and between the ends: every line. Of 92 planted bugs 12 are not caught, none of which can change the result: return addresses, a register written again, starting values any box on the screen replaces, ties, register writes one byte too wide, a test of a bit that is clear there |
| `0x445aca`, `0x445b4b`, `0x445bf1`, `0x445c73`, `0x444b5f`, `0x44590c` | `Menu_RevealLoop`, `Menu_PromptLoop`, `Menu_TimedLoop`, `Menu_OptionLoop`, `Menu_NameLoop`, `Menu_KeyLoop` | `menus.c` | the menus' frame loops: each frame the keys, player 1's control reader (through the scheme's table, as the original), the palette (`0x413552`, now `palette_out` in `frame.c`), the screen's part, the wait for the frame (`0x40b7d4`, plain C now; both stubbed), the presentation between the shell's lock and unlock, then the keys that end it: the text reveal and slide-in until both are done or quit; the prompt until its count, fire or quit; a screen for a count of frames; an option list (up and down, wrapping when it is all shown, else scrolling a line with a sound; fire, left or right, quit, or the end of the picked option's flashing); the hall of fame's names (three letters each for one or both players, on and back through the alphabet); a line of options until any key. Register-exact, as the generated commands call them, every CALL with its return address | recordings (`replay-menus`); fuzz inputs: keys that change from frame to frame through a per-read hook in `input.c` (`input_fuzz_next`), each input favouring the keys that end or move it, all bound keys down and up every other frame after 60 frames so every loop ends; the effects, option lists and names as for their helpers, short lists with the pick at the window's foot. In fuzz runs the headless shell has no frame limit (`ASTRO_FRAMES` aside), and the fuzz font and text sit above the shell's primary surface (`0x03000000`), which the loops present to: every line. Of 218 planted bugs 92 are not caught, none of which can change the result: 61 return addresses, 20 register writes one byte too wide (the next register is written again), flags and registers written again, an option list's tests whose other outcome cannot happen there (the first shown going below 0, the end test when the pick is one past the window) or changes nothing (scrolling a list that is all shown) |
| `0x4443ae` | `Core_Cmd09_Menu` | `menus.c` | the menu mode, with the option screens, which are not functions but pieces of it reached through its jump tables and jumping back into its loop: the start (`0x445a5f`: the shell's page touches, the key histories, the CD volume, the menus' tables cleared); after a game, the players whose scores qualify placed in the hall of fame (`0x444aab`, `0x444b05`, the level they reached shown) and their names taken; then the attract screens in turn (the title, the hall of fame, the prompt, two more pictures, the credits' five pictures) until quit leaves the game or fire brings the main menu: start, or the options: the display mode (up to ten of the modes shown; a new one clears `0x55c370`), the music and CD volumes (sliders stepped by 0x200 with left and right, while the sound or CD is there), the difficulty, the controls (one or two players; each player's scheme among those the joysticks allow, the custom scheme's six keys redefined). Plain C over the register-level screens and loops, every CALL made with the original's registers and return address (game-state check). Its 25 pieces (`0x4444ae`..`0x444646`, `0x444aab`, `0x444b05`, `0x445039`..`0x44567f`, `0x445691`, `0x445806`, `0x445975`, the key lines `0x445987`, `0x445a5f`, `0x445e84`) are plain C now and stubbed | recordings (`replay-menus`, `replay-hall-of-fame`, `replay-joysticks`); a fuzz input running the whole menu from the state after the start-up (the data and bss put back as it left them, since other inputs leave states the game cannot): settings, scores, joysticks and display modes random, distinct bindings, five distinct pictures, what an earlier menu leaves random, random keys for up to 1 000 frames (sometimes after up to 6 000 frames of none, for the attract screens and the credits; often the main menu's, the options', the controls' and a scheme's picks made straight away, the deepest more often, to reach the screens behind them), then quit alone every other frame (every key while names are entered, an unbound key while custom keys are set), as the option lists see fire before quit; every 8th frame presented is hashed and compared (`rt_diff_shell_probe`), since the exit slides over the screen: 682 of 701 lines of `menus.c` (the rest: the option lists' scrolling, which the loop's own input covers, two branches that need long idle runs, and the jump tables' impossible defaults). Of 425 planted bugs (7 do not compile), 384 are caught; the 34 missed: 13 slide brightnesses changed by 1..4 (16.16, below what shows), 6 return addresses (`core_call` checks only that the callee comes back), 4 equivalent (a table one entry longer, `<= 0` for `< 0` on a clamp), 4 byte registers read or written as words, 5 stores the game overwrites before reading (not checked one by one), and 2 branches on fire pressed during the credits' first page, which random keys rarely hit |
| `0x44607a`, `0x446195` | `Core_Cmd22_MenuSetUp`, `Core_Cmd15_Ending` | `menus.c` | the menu mode's set-up: three logos slid in, each shown for a while (fire skips the wait, quit ends it); the ending: both players' level set to 6, the music, a picture, then six screens of a picture with one or two texts and a wait (quit on a picture, or a key on a text, skips to the last picture), which leaves as the menu does (`0x445a04`, plain C now and stubbed). Plain C over the register-level screens and loops, every CALL made with the original's registers and return address (game-state check) | recordings (each runs the set-up; `replay-ending` the ending); fuzz inputs from the menu's (its state, the logos and the ending's pictures among its five), no key for up to 800 / 4 500 frames (sometimes under 40, for the first picture), then fire and quit more often than the other keys, then quit; the frames compared as for the menu: every line of both. Of 65 planted bugs, 47 are caught (one, in the menus' slide, by the menu's input); the 18 missed: 8 equivalent (comments, tables' sizes, a text's CALL address where there is no text), 5 brightnesses and positions changed by 1..4 (16.16, below what shows), 4 return addresses, 1 register written 5 bytes wide |
| `0x408ef2` | `Core_PrefaultMemory` | `levelsetup.c` | the game data, the code and the data read through, then the shell callback at `0x46ffb0` (a sound set's warm-up) called, EBX times; keeps ESI and ECX, leaves the flags of its SHR for the callback, which saves them (register-exact) | recordings (each level's start, the menu's start); a fuzz input: a stretch of the data (sometimes empty or not a whole number of dwords), 1..8 rounds, each warm-up callback |
| `0x408ceb` | `Core_Cmd07_Init` | `levelsetup.c` | the start-up: the screens at the game data's start, the rotation table, the pointers of two tables in the game data made absolute (`0x408f1e`, plain C now and stubbed) | recordings (one call each); a fuzz input running it again from the state after the start-up |
| `0x409067`, `0x409f77`, `0x40a306`, `0x40a5db`, `0x40a919`, `0x40ab7c` | `Core_Level1Setup` .. `Core_Level6Setup` | `levelsetup.c` | each level's set-up: the frame constants, the background layers' buffers and the level's graphics pointers (`0x4094b1`, `0x40a14b`, `0x40a4b7`, `0x40a78c`, `0x40aab6`, `0x40ad2d`), level 1's maps (`0x409710`, `0x4097b2`), the level script, the layers' values, the game's state cleared (`0x40983e`, with the final boss's `0x4311f8`, `0x431a72`, `0x4328a7`), the players' fields (level 1: reset, and who plays; later levels: two of them set to half of two others), the ships placed, the background run on for 3..20 frames, the first cue, the CD volume. Plain C over the register-level helpers, every CALL made with the original's registers and return address (game-state check); the 13 functions named are plain C now and stubbed | recordings (`replay-level1-keys`, `replay-level2-start`..`6-start` and the full games); a fuzz input from the state after the start-up (the players, the fields halved and the CD volume random, and what the set-ups store to made to differ, so a store left out shows): every line but the level commands'. Of 492 planted bugs (the level commands' checked against `replay-level2-start`'s end hash), 392 are caught; the 100 missed: 38 return addresses, 31 registers written or read 3 or 5 bytes wide, 12 equivalent (tables' sizes), 13 register values nothing reads afterwards (before the shell call, EDI after the fills, the unused `+0x20d00`), 1 value overwritten after the background run, 3 changes to the warm-up callbacks (no-ops in the port), 2 in the CD's stop after the level, which that recording does not reach |
| `0x408d06` .. `0x408ea0` | `Core_Cmd01_Level1` .. `Core_Cmd06_Level6` | `levelsetup.c` | a level: memory prefaulted with its sound set primed, its set-up, its CD track, the level run (`Core_RunLevel`), the CD stopped. Not checked themselves (`HAND_UNCHECKED`, see "Dispatchers") | the recordings' end hashes |
| `0x416c81`, `0x416ca5`, `0x416cc9`, `0x4184aa`, `0x418518`, `0x440000`, `0x41aec5`, `0x41aee4`, `0x447104`, `0x44781d`, `0x447841`, `0x44786b`, `0x447895`, `0x4479e1`, `0x447b34`, `0x447b5e`, `0x447bb6`, `0x447d17`, `0x447d3b`, `0x447d5f`, `0x447d83` | `Core_PollJoy01/10/11`, `Ship8_Fire1/2`, `Core_Ret440000`, `Satellites_PlaceP1/P2`, `Sound_PlayEdx`, `Sound_StartSequence`, `Sound_Play49` .. `Sound_Play00` | `small.c`, `weapons.c`, `sound.c` | the last generated entries, each reached only through an address in the data: the other three joystick polls (stick and slot, then the shell's poll), ship 8's fire handlers and a RET whose address is a value in the data (bare RETs), the satellites' placing handlers (the satellite at EDI to player 1's or 2's ship + (4, 0xc)), the sound by the id in EDX, a sequence of sounds started (PUSHAD / POPAD; its free entry `0x446fa0` plain C now, stubbed) and eleven more sound helpers in the table of `sound.c` (register-exact) | recordings (the three joystick polls in `replay-joysticks`, 1 342 to 4 274 calls each; ship 8's first fire handler, 28 259 calls, and seven of the sounds in `bot-ships-278`; not checked there: ship 8's second, the RET, the satellites' handlers, three sounds); fuzz inputs: registers, the satellite records and the ships' positions, the sound list made to differ, the sequences in use. Of 165 planted bugs, 125 are caught (one only after the list was made to differ); the 40 missed: 12 return addresses, 10 renamed entries (unused functions), 8 in older lines of the same text that no row runs, 7 widths of EBP (restored by POPAD), 3 equivalent (a CLC after a compare with 0, the INC's overflow at a count that stays under 11) |

## Known gaps / next steps

- **Compile time / speed**: flags are written to `cpu.r` after every
  instruction even when dead. A flag-liveness pass in `recomp.py` would remove
  most of that code.
- **Reference testing**: an x86 emulator (e.g. the Unicorn engine, not
  installed) would allow differential tests of every function against the
  original machine code.
- **Host layer**: `host_shell_call()` and the memory/stack/arena setup are the
  next piece: the SDL3 shell.
