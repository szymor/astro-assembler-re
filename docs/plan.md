# Roadmap

Ground rules:

- **Faithful.** Reproduce the original's timing, RNG and quirks. Any
  divergence (bug fix, improvement) is proposed and agreed on before it is
  implemented.
- **No original data in git.** A legitimate owner runs the asset pipeline,
  which outputs a standalone game in modern formats.
- **Platforms:** Linux and Windows. **Tooling:** Ghidra, Python, CMake, C + SDL3.
- **Display:** strict 640×480 first, with Alt+Enter fullscreen through SDL3
  scaling. The original's resolution option (if any) is researched before
  anything beyond that is built.

## Phase 0 — Setup ✅

- [x] Git repo, `.gitignore` that keeps copyrighted data out
- [x] `tools/extract_assets.py`: CD image → ISO 9660 → CAB (MSZip) → files,
      plus WAV resources from the PE. Standard library only; output checked
      byte for byte against 7-Zip.
- [x] Ghidra project `re/ghidra/astro.gpr`, auto-analysis done, `WinMain` named
- [x] `tools/run_original.sh`: Wine reference run (renders correctly; virtual
      desktop set in the prefix's registry since Wine 11)

## Phase 1 — Mapping the executable ✅

- [x] Disassemble the rest of `.text`: seeds from the ILT, call targets and
      relocations. 1627 functions; code coverage is now ~97% (99.3% in the core)
- [x] C runtime: only checked for what matters. MSVC `rand()` is **not** used,
      so the RNG lives in the core (to find in Phase 3)
- [~] DirectX COM calls identified by vtable offset in the shell functions;
      typed vtable structs in Ghidra deferred (the port replaces this layer)
- [x] `WinMain` → main loop → menu/levels/ending; WndProc; shell ↔ core
      command and callback interface
- [x] Module map in [`docs/modules.md`](modules.md); names in `re/symbols.tsv`

Questions carried forward, all since answered: the tick rate (60 Hz, see
"Other tasks"), the self-modifying code (~35 patched immediates, see the
survey below), FLAC NN = CD track NN+1 (phase 2), and the music running on
into the next tracks (reproduced, port.md, "Audio").

## Phase 2 — Data formats (in progress, see [formats.md](formats.md))

- [x] Runtime memory layout (allocation block, arena, file load offsets)
- [x] RLE sprite encoding, sprite regions in GAME.DAT / LEVELn.DAT
- [x] Palettes (in ASTRO.exe, 6-bit, 240 fadeable colours), level palettes
- [x] Level script location, difficulty variants, commands and stops
- [x] CD track → FLAC mapping confirmed (FLAC NN = track NN+1)
- [x] RNG located (`Core_Random`)
- [x] `tools/datview.py`: segment / render sprite sheets / raw views
- [ ] Sprite descriptor tables (sizes, hotspots), collision masks
- [ ] Non-sprite regions of the level files, GAME.DAT animation directories
- [ ] `Menu.dat` format

The three open items no longer block anything: the DATs ship byte-identical
(below), so each format is worked out when the code reading it is rewritten
(stage C), not as a task of its own.
- [x] WAV resources → sound ids, voices and sets (`sounds.json`)
- [x] Packaging script `tools/package_assets.py`: CD image + FLACs →
      standalone `assets/` directory (verified: DATs identical, PNGs
      pixel-identical to the BMPs)

Decided: the `.DAT` files are packaged **byte-identical**, since the core
addresses them by hard-coded offsets. Only BMP images, WAV sounds and music are
converted or renamed. Sprite PNG export (`tools/datview.py`) is for viewing only.

## Phase 3 — Game logic

### Strategy

Three stages; the first two are done, the third is the way to plain C.

- **A. Static recompilation (done).** The core is translated from Ghidra's
  p-code into C at build time (bit-exact by construction), with a hand-written
  SDL3 shell around it. See [recompiler.md](recompiler.md).
- **B. Register-exact replacements (done, stopped 2026-11-28).** 166 generated
  functions rewritten by hand (`src/core/`, listed in `replaced.h`), each
  leaving exactly the x86 state its original leaves and checked against it on
  every call (differential build `--preset diff`, plus the fuzz check). That is
  about 4 100 of the core's ~60 500 instructions. The approach works but yields
  C shaped like the x86 (registers, flags, an emulated stack) that would need a
  second rewrite to become plain C, so it is not continued. Its functions stay
  as checked helpers until their subsystems are rewritten (stage C).
- **C. Subsystem rewrite into plain C (now).** Top down, a whole subsystem at
  a time, straight into ordinary C: inside a subsystem there are no registers,
  flags or emulated stack, just C functions with parameters and return values.
  The check changes from "the same x86 state after every call" to "the same
  game state after every subsystem call": the generated version and the new C
  run from the same state and all game memory must match afterwards (scratch
  and the stack aside); the replay hashes remain the end-to-end check. Game
  state stays in emulated memory, read through typed views (`src/core/game.h`),
  until nothing compares against the generated code any more. Ghidra remains
  the tool for understanding the code, but no longer a build input at the end.

### Stage C tasks

Where it stands (2026-12-23, default build): 308 functions hand-written (135
game-state entries, 165 register-exact, 8 unchecked), 802 unreachable or
superseded ones stubbed (`re/unreachable.tsv`), no generated function still
linked; the default build does not use the recompiler at all (the generated
code is only the oracle of the checks now).

Order from here:

1. Coverage: the other missing recordings (rare situations), before the
   bosses
2. The bosses' steps, then the rest of the subsystems; milestone: all gameplay
   in C
3. Embedded data, C structs, the build without the recompiler

- [x] **Game-state check mode** in the differential harness (`HAND_STATE`):
      memory only (no registers or flags) after a subsystem call, scratch and
      the stack excluded; the registers and flags are poisoned afterwards, so a
      caller that depends on them fails the replay hashes (recompiler.md,
      "Game-state check"). Proven on `Level_ScrollAndDraw`: all 15 tests pass
      with it poisoned; `Core_Random` poisoned fails them, as it must
- [x] **Boundary audit** tooling: `re/scripts/boundary_audit.py` (static,
      a reading aid) and the poisoning (the test); each subsystem is audited
      when it is rewritten (where a register is used, it becomes the
      subsystem's return value)
- [x] **Unreachable code**: functions that cannot run in the port are not
      rewritten; each is confirmed unreachable and listed with the reason in
      `re/unreachable.tsv`. The recompiler (`--unreachable`) generates each
      listed function as a stub that aborts (`rt_unreachable`) outside the
      differential build, so its row in the function table stays and any
      test that reaches it fails; the functions only it called leave the
      default build through the linker (recompiler.md, "Unreachable
      functions")
  - [x] The core commands the port never issues: the 16/24/32 bpp blitters
        and Direct3D texture uploads (commands 10-12, 16-21), the 16 bpp
        set-up (13) and the 8 bpp palette upload (14). Their addresses are
        stored only in the command table, and only the shell, which the port
        replaces, writes the command index. ~0.48 MB of compiled code
  - [x] Triage of the generated functions no recording runs (profile build,
        all 21 recordings, 2026-12-14): 200 of the 936 still linked. 21 are
        superseded by the hand-written C (the moving objects' 12 hit
        handlers, the starfield's 5 plotting ways, class 1's 3 state
        handlers: their addresses are stored only where nothing but the
        replaced code reads them) and 1 is never called (the leftover cheat
        `0x40b866`, whose "address" is the bytes of a `MOV AX,0x40`); all 22
        are stubbed, and 9 more left with them (`Player_Hit`, `Ship_Explode`,
        the remap helpers). The other 170 are reachable code the recordings
        miss: see Coverage. The plan's other candidates were not: the routine
        with the 16 bpp palette conversion (`0x413616`) runs every frame (only
        its patched-encoding instructions are dead, and trap; it is plain C
        now, `palette.c`, and stops the same way), and the DOS VGA
        palette writes (`OUT`, `0x4137cf`..) are in command 14's handler,
        stubbed above
- [x] **Shared register-level helpers**, as a library like the renderer:
      what the rewritten subsystems still call through `core_call` because
      callers all over the core use their registers. The 3D transforms and
      vector helpers (`Math_RotateVertices`, the angle helpers,
      `Core_NormaliseVectors`, `Core_SortDescending`), sounds and music, the
      timer pairs, the free slots, the record copy, the target and distance
      (`0x4422d6`, `0x41b494`), the bullet spawner `0x41b563`, the enemies'
      death and hit routines. Most of them are stage B's register-exact
      functions; each gets a plain C core that the rewritten subsystems call
      directly, and keeps a register-level entry only while generated
      callers remain
      (`src/core/helpers.h`; recompiler.md, "Shared helpers": in the
      differential build a core poisons what the original call would have
      left in the registers). In batches, each with what it unblocks:
  - [x] The sound cue `Core_AddEntry8`, the six free-slot finders, the
        random fillers `0x41cd6f` / `0x41cae3` (they take the new slot),
        `Core_Random` and `Core_PickNearerPlayer`; their 33 call sites in
        contacts, fire, player, weapons and enemies call the cores
  - [x] The 3D transforms and vector helpers (`Math_RotateVertices`,
        `Math_RotateVerticesScaled`, `Core_AddVectors`,
        `Core_NormaliseVectors`, `Core_StepAngles`), `Core_SortDescending`
        and `Core_ProjectPoints`: one worker each on a register set, which
        the core runs on locals and the register-level entry on the CPU's
        registers (the sort's entry stays a translation, its registers
        depending on every level of the recursion; the plain sort moved
        from `faces.c`). The enemies' models, the player's spheres and the
        outline test call the cores; `draw_faces` keeps the registers, as
        `Render_DrawFaces` does. Fuzz inputs for all seven entries
  - [x] The entry steppers and clearers (`Core_StepEntries*`,
        `Core_ClearFinished*`), the timer pairs, `Core_LookupSigned`,
        `Core_CopyRows`, `Core_StartObject28`: workers on a register set
        (`HELPER_NOARGS` for the steppers), whose cores poison exactly the
        register halves the worker changed (`diff_poison_regs`). The
        weapons' per-frame step, the player's timers, the missiles' homing,
        the parts window and class 8's shot call them. Fuzz inputs for the
        five entries that had none
  - [x] The sound helpers the plain C calls (`src/core/sound.c`):
        `Sound_PlayFromList`, 19 of the helpers at `0x4471ce`..`0x44779f`
        (one table: ids, flags, pan or volume) and `0x4470f4` (the shell's
        Sound_Stop); the rest of the family stays generated. The distance
        `Core_PlayerDistance` and the bullet spawner `0x41b563` (with
        `Core_SpawnShot` and the aim's lookup and wrap inside it) as
        workers on a register set; the 8 enemy classes' aim and fire call
        them. Fuzz inputs for all of them
  - The enemies' hit and death routines, the hitbox routines and the
    pixel test moved to the enemy collision (below): they belong to the
    collision passes, which call them too, and their register plumbing goes
    when those become C
- [x] **Frame loop in C**: the level's per-frame loop (`Core_RunLevel`,
      `src/core/frame.c`) rewritten, still calling the per-frame steps (37,
      then 0x413552, 0x40b7e4 and the shell's frame) as the original calls
      them (the wrappers among them as their calls since): quitting and pausing, the extra lives (13 thresholds at
      0x4b2008), each player's game-over text, lives text, last life and
      respawn, the game over of both and the level's end, with the result at
      0x556ae8 (0 done, 1 game over, 2 quit). A translation that keeps the
      original's register writes, since steps read what the loop and the
      step before leave (upper halves; the text routine 0x4161ab ESI and
      EDI). One call runs a whole level, so it is `HAND_UNCHECKED` like
      `Core_Dispatch`: the steps are checked per call, the loop by the
      replay hashes
- [ ] **Subsystems**, roughly in this order. Each: rewrite, game-state check
      on all recordings plus the fuzz check, and remove the register-exact
      functions it supersedes. Its own entries stay in `replaced.h` (as
      `HAND_STATE`) while generated code calls them; its generated
      functions leave the default build through the linker
  - [x] Background and scrolling, from `Level_ScrollAndDraw` (`0x41cf84`):
        the first one, to prove the approach. 14 generated functions (2 853
        instructions) plus 13 already hand-written; `Script_Run` is the one
        call out. The layer drawing `0x41cfaf` and its routines `0x41e284`
        (970 instructions), `0x41d60d` (647), `0x41dcb5` (570), `0x41d2ad`
        (327), `0x41d2a5`; the overlay sprites `0x413dc3` / `0x413e50`;
        the animated tiles `0x413887`, `0x4138aa`, `0x413904`; the strip
        copies `0x41ed18`, `0x41ede7`, `0x41eefd`
    - [x] In plain C (`src/core/background.c`): the three layers' strips and
          scrolling, and the starfield (`0x413887` with its five plotting
          ways); the 15 register-exact functions they superseded are removed
    - [x] The layer drawing `0x41cfaf` with its four composing routines,
          the layer views, the decoration sprites (`0x413dc3` / `0x413e50`)
          and the starfield as an internal call; 5 more register-exact
          functions removed
    - [x] `Level_ScrollAndDraw`, `Level_Scroll` and `Level_SkipAhead`
          (the script command that fast-forwards the level): the subsystem's
          two entries are now `Level_ScrollAndDraw` and `Level_SkipAhead`;
          `Script_Run` (plain C since) is called through its entry
    - [x] Its generated functions left the default build (the function table
          lists only computed-call targets and the linker collects the rest;
          recompiler.md, "What the default build leaves out"); two starfield
          plotting ways stay, their addresses being in a data table
  - [x] Renderer: sprites, silhouettes, remapped sprites, polygons, the
        texture mapper and the polygon fillers (`0x44392c`, `0x443d40`). A
        library rather than one call tree: its routines are entries of their
        own, called from all over the core with their arguments in registers.
        Their callers keep values in the upper halves of EAX, EBX and EBP
        across a call, so the game-state check now spares (and checks) what
        the original leaves unchanged and poisons only what it computes
    - [x] Sprites (`src/core/sprite.c`): `Core_DrawSprite` with its clipping
          path, `Core_DrawSilhouette` and `Core_DrawSpriteRemap`, one blitter
          with three inks; the background calls it directly
    - [x] The filled discs (`src/core/disc.c`): `0x4428cb` (two colours),
          `0x442b14` (blended) and the blended ring `0x442c57` with its span
          `0x442e3d`; no recording draws the two discs, so the effects' fuzz
          check covers them (called from `effectsdraw.c`, no entries of
          their own)
    - [x] The texture mapper (`src/core/texture.c`): `Render_TextureAffine`
          (`0x442ecc`), its centred entry `0x442e98` and its set-up `0x442fa8`;
          the angle conversion `0x442f91`, which other routines call too,
          stays register-exact
    - [x] 3D: `Render_DrawFaces` (`src/core/faces.c`: culling, the depth
          sort, shading, projection) with the polygon fillers `0x44392c` and
          `0x443d40` (`src/core/polygon.c`, one filler with two inks),
          `Render_BlendFaces` (`0x443859`), `Core_OffsetVectors` (`0x4435fc`;
          both called from `effectsdraw.c` now) and the span shapes `0x44413a` (`src/core/shape.c`). The rotations,
          the other vector helpers and `Core_SortDescending` stay
          register-exact for now: their callers use the registers they
          return (EDX after `Math_RotateVertices`, EBP after the angle and
          vector helpers, the flags after `Core_NormaliseVectors`), so they
          go with those callers
  - [x] The nine enemy classes (update, collision, drawing): each class's
        drivers (called every frame from `0x4244a8`, the 3D ones also from
        `0x42677a`) and its "remove all" (from `KillAll`) in
        `src/core/enemies.c`. What the classes share stays register-level
        for now and is called with `core_call`: the target and distance
        (`0x4422d6`, `0x41b494`), the bullet spawner `0x41b563`, the 3D
        helpers and class 6's turret aim and volley. Collision (`Player_CheckContact_q`,
        and the collision passes the enemy step runs, `0x434c32`..`0x435bd6`)
        and spawning are items of their own below
    - [x] Classes 1-7 (`0x424512`, `0x4247d5`/`0x424828`, `0x424b55`/
          `0x424bb7`, `0x424ff8`, `0x425219`, `0x425403`, `0x425ec0`)
    - [x] Classes 8 and 9 (`0x4259eb`, `0x42622b`); class 8's effect, sound
          and launch slot calls (`0x41bea9`, `0x44779f`, `0x41c27d`,
          `0x4137f4`) stay register-level too
    - [x] The players' shots against everything they can hit
          (`src/core/collide.c`): the 25 collision passes
          (`0x434c32`..`0x435bd6`), the shared scan `0x435cd4` (also used by
          `movers.c`), its 282 handlers (11 weapons by 30 kinds of target,
          one routine on two tables) and the sparks and blasts they make.
          Four sound helpers became plain C with them. The handlers are
          stubbed in `re/unreachable.tsv`. The scan's handler variable
          `0x46ffb0` is also the sounds' callback variable; the C keeps what
          the original does then (the comment at the top of `collide.c`)
    - [x] Hits and deaths: the hit routines of the enemy classes 1-10, the
          armoured objects, the pickups and the script's objects and their
          32 death handlers (`src/core/deaths.c`), of the big enemies and the
          bosses with their smoke, shakes and explosions (`bosses.c`), what
          explosions are made of (`effects.c`: pieces, puffs, rings, debris
          and the scripted bursts, `0x41c05a`), and what hits everything at
          once (`sweep.c`: the blasts that burst `0x436399`, `KillAll`
          `0x4241f2`, the objects' `0x424252`). The shots, the contacts and
          the script's moving objects call them as C. The superseded
          routines are stubbed. The boxes of the small enemies' records
          (`0x4342e0`..`0x4345a6`) and the segment test stay
          register-level (the pixel test `0x433b65` is plain C since), as does what is left of the level 2
          boss's wreck (`0x42753e`)
    - [x] Class 10 (`0x4264e0`, table `0x52a760`; `enemies.c`): ships on a
          fixed course that fire bullets or fans of hazards
    - [x] Spawning (`src/core/waves.c`): what a stop of the level script
          brings in, the second half of `Script_Run`: 15 kinds of group that
          are lists of records (one table), pickups, class 2 formations,
          carriers, class 5 files, big enemies, and the set-up of every boss
  - [x] Player: controls, movement, weapons, special ships, assembling, hits,
        lives and the two-player rules. Each player has its own copy of most
        routines (player 2's on its fields, +0x158). The frame's steps:
        movement `0x4162a4`, the ship state `0x414884`, the weapons and shot
        lists `0x4183ee` (with `0x419aa9`), the ships drawn `0x4174fd`,
        drawing `0x41897e`, the level script's moving objects `0x413f32`
    - [x] Movement (`src/core/player.c`): `Player_Move` (`0x4162a4`) with
          both players' controls and moves (`0x416397`, `0x41679c`), the
          autopilot, swapped controls, the ship window's cursor, the tilt and
          the view's lean and scroll. The control readers, the ship window
          and assembling (`0x416d9b`), the click and the contact checks
          (`0x4328ef`) stay register-level for now
    - [x] The ship state (`Player_ShipState`, `0x414884`): the random seed,
          three sliding values, ship speeds and the view's lean range, the
          shown energy and the energy drain, and a special ship coming apart
          (`Ship1_Disassemble` and player 2's `0x414d51`). The timer pairs,
          the main ship's record, the free slots, sounds and music stay
          register-level
    - [x] The ships drawn (`Player_DrawShips`, `0x4174fd`): each player's
          ship, its flames, the sphere around it, the pieces of a ship that
          came apart and a ship being assembled, with the ship types'
          drawing hooks (`0x41804e`, `0x418278`, `0x4183ca`). The 3D
          transforms, the record copy, sounds and music stay register-level
    - [x] The weapon step (`Player_Weapons`, `0x4183ee`, `weapons.c`): the
          falling bombs, the homing missiles and their targets, the
          satellites, each player's fire cooldown and ship 8's beam gauge.
          The plain shot lists stay register-exact replacements
    - [x] The ships' fire handlers (`fire.c`, the 16 entries of table
          `0x4b0894`): both players' guns, special ship weapons, missiles,
          charge shot, satellites and RAIDEN's bomb. Sounds stay
          register-level
    - [x] Drawing (`Player_DrawBeams`, `0x41897e`): ship 8's beams and
          their 18 frames
    - [x] Contacts and hits (`contacts.c`): `Player1_Contacts` /
          `Player2_Contacts` (`0x4328ef`, `0x432974`) with the pickups,
          the floating part, the contact scan (`0x4329f9`) and the
          player's hit and explosion (`0x433bd3`, `0x433d4d`). What a
          contact does to the enemies is in `deaths.c` and `bosses.c`
    - [x] The level script's moving objects (`movers.c`, `Movers_Step`
          `0x413f32`; listed earlier as the shots against the enemies, which
          they are not): sprites the script sends to a target point
          (`0x51bfa2`), moved, animated and drawn (`0x413f42`), tested by
          outline or box against both players (the player's hit, shared
          with `contacts.c`) and every enemy list (0x4000 damage for nobody's
          score) (`0x4140b8`, `0x414697` and the hit handlers), and the boxed
          ones against the other objects (`0x435c2e`). The shared box scan
          `0x435cd4` is plain C in `collide.c`
  - [x] Level script interpreter (`Script_Run`, `0x41f109`, 2 577
        instructions; `src/core/script.c`): the commands and the stops
        (docs/formats.md, "Level scripts"). With it the text routine (`text_show`,
        `text.c`) and the CD fade (`music_fade`, `sound.c`)
  - [ ] Bosses: what they do every frame (their hits and set-ups are above)
    - [x] Levels 4 and 5 (`src/core/boss45.c`): the chain and the five-part
          model on their recorded courses, drawn before or after the others
          (`Boss4_Step` `0x42f457`, `Boss5_Step` `0x42fd83`, `Boss45_Draw`
          `0x4267c3`), and their guns. `0x41bc3e` (a hazard) is plain C now
    - [x] The final boss (`finalboss.c`, `FinalBoss_Step` `0x43060a`): the
          outer part, the turrets and the dome (one routine set), the core
          and its six attacks; with them the script's objects 4 (`0x423e4e`)
    - [x] The big enemies (`bigenemy.c`, `BigEnemies_Step` `0x4267ce`): the
          boss of level 1, and two in level 4
    - [x] Level 2 (`boss2.c`, `Boss2_Step` `0x4274f3`, `Boss2_Wreck`
          `0x42753e`): the body and its four arms, and their wreck
    - [x] Level 3 (`boss3.c`, `Boss3_Step` `0x42bee4`, `Boss3_Wreck`
          `0x42bf36`): its arrival, the body and its four limbs, and its
          wreck; what it shares with level 2's is `limbs.c`
  - [x] Capsules, ship parts, items and other pickups (`pickups.c`,
        `Capsules_Step` `0x4234a8`; the handlers are called by the contacts)
  - [x] HUD, score, lives (`hud.c`, `Hud_Draw` `0x414fe7`), with the texts
        during play (`text.c`), the ship windows and choosing a ship
        (`shipwindow.c`), the bonuses shown (`Bonus_Draw` `0x415ed2`) and the
        capsules' markers (`Capsule_Markers` `0x415b76`). The hall of fame is
        in the commands outside gameplay
  - [ ] What else of a frame is still generated (steps called by `frame.c`):
    - [x] The script's objects (`src/core/scriptobjs.c`, `0x4227ee`: the
          carriers and objects 1-3, their per-table routines stubbed), with
          the hazard `0x41bc3e` (`hazard_spawn` in `stage.c`, for all the
          plain-C callers; the generated one serves `0x4258ec`)
    - [x] Explosions, effects and decorations drawn by layer
          (`src/core/effectsdraw.c`: the 14 steps over nine tables, their
          per-record routines stubbed; the discs, the ring, the blended faces
          and the vector offsets are called from plain C, their entries
          gone)
    - [x] The players' shots drawn (`src/core/playershots.c`, `0x418593`:
          the ten lists, their seven routines stubbed, and the mega bomb
          `0x4191e1`), and the armoured objects (`0x423d46`); `KillObjects`
          is called from plain C, its entry gone
    - [x] The enemies' bullets and the hazards (`src/core/enemyshots.c`,
          `0x41b37e`: bullets, hazards, shapes and polygon objects, their
          per-table routines stubbed; the point projection, the centred
          texture and both polygon fillers are called from plain C, their
          entries gone)
    - [x] Palette fades and flashes (`src/core/palette.c`, `0x413562`: the
          fade, the timed cue, the flash scripts and the conversion
          `0x413616`, stubbed; `Core_NextFrames` is called from plain C, its
          entry gone). The 16 bpp conversion still stops the program, as the
          generated code did: it runs on code the game patches for the
          screen's pixel format, and the shell sets an 8-bit screen
    - [x] Sounds in sequence and the music's volume (`src/core/sound.c`,
          `0x446ec8`: the hold-offs, the sequences and the volume step, their
          routines stubbed)
    - [x] The keys (`src/core/keys.c`, `0x40b7e4`, register-exact: the
          menus call it too)
    - [x] The wrappers `0x4267b8`, `0x426785`, `0x4244a8`, `0x42677a`,
          `0x413552` (`frame.c`: their calls with the original's return
          addresses; `0x413552` stays generated for the menus); class 6's
          aim and volley `0x4256cc`, `0x4257a0` (`enemies.c`, with a fuzz
          row of its own now) and the contacts' pixel test `0x433b65`
          (`contacts.c`, leaving the registers as the original does)
  - [ ] **Milestone: all gameplay in C** (menus and set-up still generated)
  - [ ] Commands outside gameplay: logos, title, menu and options, hall
        of fame, ending (all in the 640x480 true-colour menu mode; the
        helpers are called by generated code, so register-exact until
        their callers are C)
    - [x] The drawing primitives (`src/core/menudraw.c`): the dirty
          rectangles' presentation `0x446bfc`, the text `0x446cd7`, the
          block copy `0x446d4e`, the additive glyph `0x446da9`, the first
          key `0x446e32`, the hall of fame's lines `0x446e5a` (already
          hand-written before: the dirty rectangle `0x446bc6`, the screen
          copy `0x446c99`, the reset `0x445a93`, the run copy `0x44688f`,
          the hall of fame's insertion `0x444a7c`)
    - [x] The effects and the layout (`menudraw.c`): the slide-in
          `0x446608` and its step `0x4466c3` (its runs `0x446831`,
          `0x44688f` plain C now, stubbed), the text layout
          `0x4468c1` and its reveal `0x44695d`, the blinking prompt
          `0x446b1d`
    - [x] The option lists' helpers `0x445ec1`..`0x44604c` (`menudraw.c`;
          `0x445edc` plain C now, stubbed), and
          `0x4455e0`, `0x4457db`, `0x444e39`, `0x444d33`,
          `0x444dc5`, `0x44535c`
    - [x] The screens' frame loops `0x445aca`, `0x445b4b`, `0x445bf1`,
          `0x445c73`, `0x444b5f`, `0x44590c` (`menus.c`; `0x40b7d4`,
          `0x413552` plain C now, stubbed)
    - [x] The option screens `0x444646`, `0x4444ae`..`0x4445ea`,
          `0x445039`..`0x44567f`, `0x445691`..`0x445987` (`menus.c`,
          together with the menu `0x4443ae` and its `0x445a5f`,
          `0x445e84`, since the screens jump back into the menu's loop;
          the menu is a game-state entry, the rest plain C now, stubbed)
    - [x] The commands: the menu `0x4443ae` (with `0x445a04`, `0x445a5f`,
          `0x445e84`), the ending `0x446195`, the menu mode's set-up
          `0x44607a` (`menus.c`, game-state entries; `0x445a04` plain C now,
          stubbed)
  - [x] Start-up and per-level set-up commands (`levelsetup.c`: the
        start-up's relocation `0x408ceb`, the prefault `0x408ef2`, the six
        levels' set-ups as game-state entries, their helpers plain C now and
        stubbed; the level commands `0x408d06`..`0x408ea0` unchecked
        dispatchers, as they run a whole level)
  - [x] The last generated entries, each reached only through an address
        in the data: the joystick polls `0x416c81`, `0x416ca5`, `0x416cc9`
        (`small.c`), ship 8's fire handlers `0x4184aa`, `0x418518` and
        `0x440000` (bare RETs), the satellites' placing handlers `0x41aec5`,
        `0x41aee4` (`weapons.c`), and the sound routines `0x447104`,
        `0x44781d` (its free entry `0x446fa0` plain C, stubbed),
        `0x447841`..`0x447d83` (`sound.c`), all register-exact
- [ ] **Coverage**: more recordings, since a check only covers what is played,
      and the comparison ends with the generated code. Done: the special
      ships 1-8 (astro-bot's ship goals, two long recordings; until then no
      recording flew ships 1-8, so their weapons were checked only by the
      fuzz check); every options screen, the keyboard schemes and a key
      redefinition, the title's attract cycle (`replay-menus`); a
      two-player playthrough to the ending (`replay-full-bot-two-players`:
      player 2's main ship and capsule items) and player 2 flying ships 1-8
      (`replay-full-bot-two-players-ships`) and RAIDEN at the final boss
      (`replay-full-bot-two-players-raiden`); the joystick schemes
      (`replay-joysticks`, scripted with the headless `ASTRO_JOY`: player 1
      on joystick 2, player 2 on joystick 1 and on joystick 2, which run the
      readers `0x416ca5`, `0x416c81` and `0x416cc9`). Full games
      on the other two difficulty settings (`replay-full-bot-full-game-medium`,
      `-difficult`): they run no function the other recordings do not, and
      one new branch of the C code (`e1_fire`'s minimum shot speed), but other data: the level
      scripts' values (mostly higher counts and shorter delays) and
      `Script_Run`'s checks of the setting. Left before the bosses and the
      script: rare situations (the bot can produce many of these). The generated functions no recording runs
      (triage of 2026-12-14, 170 functions, ~0.1 MB of compiled code):
  - [x] The enemy collision passes' handler tables (`0x470898`-`0x470dbf`,
        282 handlers, of which the recordings run 131): one table-driven
        routine now (`collide.c`); the fuzz check runs it against the
        original's handlers
  - [x] Pickup handlers (table `0x471014`: 32 kinds for player 1, then 32
        for player 2): one routine for both players now (`pickup_take`); the
        fuzz check of the contacts runs every kind against the original's
        handlers. `replay-full-bot-two-players-pickups` (astro-bot's `pickups`
        goal) runs nine that no other recording did. Kind 28 is in no capsule
        of the level scripts and the choice for `0xff` never gives it
  - [x] The joystick schemes' readers (above; `replay-joysticks`)
  - [x] Branches no recording took in functions that run (coverage build
        over all recordings, 2026-12-24): a special ship given up for the main
        one, and the ship window opened while a part is shown
        (`replay-ship-dismissed`); a ship out of energy or swapped for another
        is in the ship runs since. The option list's scrolling (`0x446011`,
        `0x44604c`) needs over ten display modes: `replay-mode-list`, with the
        original's twelve (`ASTRO_MODE_LIST`). The volume sliders never moved
        in the port, as it left the flags of the sound card's volume controls
        unset (`0x55c818`, `0x55c820`): fixed, and `replay-menus` moves them.
        Never taken: the discs (`0x41c55f`) and glows (`0x41c672`), since
        nothing in the original makes one
  - Still in no recording, but run by the fuzz check: the bosses of levels 2
        to 4 firing faster when a fight lasts long, ship 5's beams and ship
        6's charges hitting a boss's arms, a player hit by a hazard or by
        boss 4
- [x] **Embedded data**: jump tables and the constants the game patches into
      its own code become C tables and variables, so the code image
      (`ASTRO_TEXT.BIN`) is no longer needed. Done: logged over every
      recording and the fuzz check (`-DRT_TEXTLOG`), the hand-written core
      reads only three tables of the code before writing it, the command table
      `0x408c59` and the option screens' `0x4455f4`, `0x4457ee`: C tables in
      `codedata.c` now (the differential build checks them against the image
      at start). The 62 patched fields are all 0 in the image and written
      before they are read, so they stay in the emulated memory (zeroed) like
      the rest of the game state, for the C structs below; the default build
      loads no code image, only the differential build does
- [ ] **Game state in C structs** (Ghidra ⇄ C headers), once the subsystems
      no longer compare against the generated code. First as typed layouts
      over the emulated memory (`src/core/state.h`: `GET`, `SET`, `AT`), so
      the checks keep working; native structs later only change the macros.
      The layouts go into Ghidra with `ApplyLayouts.java`
    - [x] The players' records (`player_state`, 0x158 bytes at `0x47004c`,
          with the ship record and the position trail): every access
          through `PL_GET` / `PL_SET` / `PL_AT` instead of the `P1_` address
          names; reads at another width than the
          field's stay explicit (`rd16(PL_AT(p, speed))`); the set-up's store
          tables (`levelsetup.c`) and the fuzz inputs' raw addresses left as
          they are
    - [x] The shots: the players' eleven lists and the enemies' four
          (bullets, hazards, shapes, polygons) with their kinds, in 13 files.
          The lists lie one after the other, which confirms the records'
          sizes and counts. Checked also by comparing the compiled code with
          that from before the change: the same but for the registers used
          in `enemyshots.c` and two long statements split in `weapons.c`
    - [x] The enemy classes 1 to 5 (`enemy1_record` to `enemy5_record`), in
          9 files, with the blocks they share: the templates a wave copies
          into each record (`sprite_kind`, `model_kind`), `turning`,
          `sound_cue`. The tables adjoin (class 5's but for 2 bytes), which
          confirms sizes and counts. Compiled code: the same but for the
          registers used in one function of `enemies.c`
    - [x] The enemy classes 6 to 10 (`enemy6_record` to `enemy10_record`), in
          the same 9 files. Classes 7 and 8 hold the same two blocks for their
          guns (`two_guns`, `two_guns_kind`), so their shared gun code works
          on those instead of a table of offsets. These tables adjoin too
          (class 9's but for 2 bytes). Compiled code: the same but for that
          gun code and the registers used in three functions
    - [x] The big enemies (`big_enemy_record`, level 1's boss among them)
          and the bosses of levels 4 and 5 (`boss4_state` with its nine
          segments, `boss4_guns`, `boss5_state`), in 8 files. What is at a
          fixed address goes by field (`B4_GET(age)`), as the players do.
          Compiled code: the same but for three address calculations
          written another way in `bigenemy.c`
    - [x] The bosses of levels 2 and 3 (`boss2_state`, `boss3_state`), in 14
          files, with what they share: their limbs (`limb_record`), how those
          move (`limb_motion`), the shakes. The two states and boss 4's lie
          one after the other without a gap, which confirms their sizes; the
          drift and phase lists the scripts point at are in them. Boss 3's
          word for being far away lies in its last limb's record
          (`B3_FAR_AWAY`). Compiled code: the same but for the registers
          used, the limbs' addresses calculated another way, and the
          shakes' entries written in two branches
    - [x] The final boss (`final_state`: the hull, the dome and the core; its
          two turrets are `final_gun` records), in 8 files. The dome's gun is
          a `final_gun` too, and all its attacks share the bosses'
          `shot_attack`. The parts' data lies in one piece, and the turrets'
          two records fill the space up to the next known data.
          Compiled code: the same but for the attacks' waiting times passed
          by address instead of offset, smaller tables, and the registers
          used
    - [x] The pickups and the level script's objects, in 15 files: the
          capsules, the floating ship part (`ship_part_state`), the carriers,
          objects 1 to 4 (2 and 3 share `gun_object`), the armoured objects
          and the moving ones (`mover_record`). Objects 1 to 3 and the
          armoured ones lie one after the other, which confirms sizes and
          counts. The hit routines are now named after these lists
          (`carrier_hit`, `object1_hit` to `object3_hit`; they counted the
          carriers as objects 1). Compiled code: the same but for those names,
          the registers used in one function and a mask in another
    - [x] The effects, in 21 files: the nine lists `effects.c` and others fill
          and `effectsdraw.c` draws (`piece_record`, `flash_record`,
          `flying_model`, `disc_record`, `glow_record`, `debris_record`,
          `puff_record`, `ring_record`, `texture_record`) and the bonuses
          shown (`bonus_record`). The nine lie one after the other, with 2
          bytes left over in two places, which confirms sizes and counts.
          Compiled code: the same but for the models' angles and places and
          the fields set to 0 when one starts, written out instead of
          looped over offsets, and the order of two loads
- [x] **Build without the recompiler**: the generated code moves to an
      optional reference build (kept as the oracle for checks); the default
      build needs neither the Ghidra export nor `recomp.py`. Done:
      `ASTRO_REFERENCE` (on with `ASTRO_DIFF` and `ASTRO_PROFILE`) links it;
      without it the core is `src/core` alone (`funcs.h`, the function table
      from `replaced.h`); checked by building and testing with no generated
      directory at all

### Other tasks

- [x] Timing model: no refresh rate is requested (driver default, typically
      60 Hz on Win98/2000 with DX7); logic runs once per frame. Decided: 60 Hz
- [x] Resolution option: the mechanism is known (see modules.md, "Display").
      Decided: 4:3 scaling with sharp/nearest/smooth filters, plus reduced
      320x240 resolution and 16:10 gameplay aspect (port.md, "Resolution and
      gameplay aspect")
- [ ] Flag-liveness optimisation of the generated code (only matters while it
      is still built by default)

### Done so far (stages A and B)

- [x] p-code export, translator, runtime; whole core translates and links
- [x] Prototype tests pass (RNG, sprite blitter, dispatcher)
- [x] Self-modifying instructions read their immediates from memory (texture mapper test passes)
- [x] Differential build: each hand-written function checked against the
      generated version on every call in the regression recordings
      (recompiler.md, "Replacing generated functions"); fuzz check for paths
      the recordings miss; coverage build (gcov) of the hand-written code;
      profiling build counting the calls of every generated function
- [x] 166 functions replaced (recompiler.md lists them), including ones with
      self-modifying code, the x87 square root and recursion
- [x] SDL3 host layer (`src/`, see [port.md](port.md)): logos, title, menus
      and gameplay run on the recompiled core
- [x] Sound effects and CD music from FLAC (see port.md, "Audio")
- [x] Configuration (original format), quitting, ending
- [x] Gamepads as DirectInput joysticks; keyboard uses the game's own redefinable sets
- [x] Options menu mode list (exact record layout); all options submenus work
- [x] Decided: 60 Hz tick rate; 4:3 with sharp-bilinear default (nearest/smooth selectable)
- [x] Audio: look-ahead limiter on the final mix (clipping 3 673 → 0 samples)
- [x] Frontend interface (`src/platform.h`); frontends SDL3, SDL2, SDL 1.2 and
      headless (deterministic frame/audio hashes for regression tests)
- [x] libFLAC replaced by vendored dr_flac; PNG via zlib; no SDL in common code
- [x] Windows: MinGW-w64 cross-build tested under Wine (hashes identical to
      Linux); MSVC + vcpkg preset prepared, untested
- [ ] Bittboy (MiyooCFW): build options, `miyoo` preset and package built
      with the SDK (uClibc and musl), core checked under QEMU; not yet run on a
      device
- [ ] RetroFW: `retrofw` preset and `.opk` package, checked under QEMU; not yet
      run on a device
- [x] Automatic builds on GitHub: Linux, Windows, Bittboy and RetroFW packages without
      game data in the `latest` release

### Survey that led to the hybrid decision (2026-11-23)

The core is 58 272 instructions of hand-written x86. Survey results:

- only 85 distinct mnemonics, plain integer code (a few `fsqrt`)
- 60 indirect calls (command, callback and handler tables in `.data`),
  4 jump tables, status returned in the carry flag in places
- self-modifying code limited to ~35 patched immediates in rendering routines
  (pixel format, palette, sprite, 3D/polygon, two in the menu); no control flow
  is rewritten
- no OS calls; everything platform-related goes through the shell callbacks
- data pointers are 32-bit absolute addresses into `.data` and the arena

Options then:

1. **Static recompilation**: a translator turns each core function into C
   (registers and flags as variables, memory as a flat array laid out like the
   original address space). Bit-exact by construction and playable early, but
   the generated code is unreadable at first.
2. **Hand reimplementation**: rewrite the game logic in idiomatic C from
   understanding. Readable, but very slow for this size and hard to keep
   bit-exact (RNG inputs, fixed-point math, quirks).
3. **Hybrid (chosen)**: start with 1, rewrite the shell by hand on SDL3,
   then replace generated functions with readable C, each checked against the
   generated version (same input state → same output state). Stage C above
   is how this ends: the check is the same idea, applied per subsystem.

## Phase 4 — Port (C + SDL3) ✅

- [x] Asset loaders, then an 8-bit 640×480 framebuffer with palette conversion
- [x] Main loop with the original timing, then menus
- [x] Gameplay (levels 1, 2 and 6 checked by eye; all levels run in the test suite)
- [x] Sound effects (SDL3 audio) and FLAC music streaming (dr_flac)
- [x] Gamepads, Alt+Enter fullscreen, saved settings
- [x] Packaging: CD image + FLACs → standalone game directory, single-archive packages

## Phase 5 — Checking against the original

- [x] Input recording and deterministic playback (`ASTRO_RECORD` /
      `ASTRO_REPLAY`, any frontend → headless); ctest regression suite in
      `tests/` (see port.md, "Test suite")
- [x] Scripted recordings: game over with a hall of fame entry, a
      two-player game set up through the options menu
- [x] `astro-bot`: playthroughs by search (fork-based rollouts and save
      states); its playthrough of the whole game, ending and hall of fame
      entry is a test (`replay-full-bot-full-game`)
- [x] The final boss: only RAIDEN's mega bomb hurts it (modules.md, "Game
      logic: special ships and bosses")
- [x] A two-player playthrough to the ending (`replay-full-bot-two-players`);
      and two with player 2 as the pilot (ships 1-8; RAIDEN at the final
      boss)
- [x] Side-by-side runs against Wine: menus and attract mode identical (RGB565),
      level 1 gameplay the same frame sequence (see port.md, "Checking against
      the original"); timing not comparable (unpaced under Wine)
