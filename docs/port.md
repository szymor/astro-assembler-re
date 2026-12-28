# The port: frontends and common code

The game logic is the assembly core rewritten in C (`src/core`), each function
checked against its recompiled version ([recompiler.md](recompiler.md)).
The common code in `src/` replaces the original C++ shell: it prepares the
emulated memory the way the shell did, drives the core with its commands, and
implements the shell callbacks. Everything platform-specific sits behind a
small interface (`src/platform.h`) implemented by the **frontends**:

| Executable | Frontend | Notes |
|---|---|---|
| `astro` | SDL3 (`src/frontend/sdl3.c`) | the main one; GPU scaling, gamepads, Linux and Windows |
| `astro-sdl2` | SDL2 (`src/frontend/sdl2.c`) | SDL 2.0.12+; GPU scaling, game controllers |
| `astro-sdl1` | SDL 1.2 (`src/frontend/sdl1.c`) | also on sdl12-compat; software scaling (`src/scale.c`), raw joysticks |
| `astro-headless` | none (`src/frontend/headless.c`) | no window/sound/pacing; prints frame and audio hashes for tests |

## Building and running

1. Package the assets: `python3 tools/package_assets.py img/Astro_Assembler.cue --flac flac -o assets`
2. Only for the differential build (`cmake --preset diff`) and the profile
   build: generate the recompiled core, see [recompiler.md](recompiler.md)
   (output in `build/recomp/gen`); the other builds do not use it
3. Build (Linux; SDL2/SDL1 frontends are built when found):

```bash
cmake --preset linux
```

```bash
cmake --build --preset linux -j
```

4. Run: `build/cmake/astro assets` (or `astro-sdl2`, `astro-sdl1`). Without
   an argument the game uses `assets` next to the executable if it is there
   (packages), else `assets` in the current directory.

Optimised builds use link-time optimisation when the compiler supports it
(`-DASTRO_LTO=OFF` turns it off, e.g. for quicker rebuilds); builds with the
generated core and the coverage build never do.

Dependencies: zlib for every frontend, plus SDL3 (3.4+), SDL2 (2.0.12+) or
SDL 1.2 for the respective frontend. FLAC decoding uses the vendored
[dr_flac](../third_party/dr_flac/README.md) (public domain / MIT-0).

### Windows

- **MinGW-w64 cross-build from Linux** (tested; the result runs under Wine):
  `cmake --preset mingw` then `cmake --build --preset mingw -j`. Needs the
  MinGW toolchain with Windows builds of SDL3 and zlib (e.g. distribution
  `mingw-w64-sdl3` and `mingw-w64-zlib` packages; `cmake/mingw-w64-x86_64.cmake`
  takes `MINGW_ROOT`). Output in `build/mingw`: `astro.exe`,
  `astro-headless.exe`, `SDL3.dll`, and `libssp-0.dll` when the toolchain's
  SDL3 needs it. zlib and libgcc are linked statically.
- **Visual Studio + vcpkg** (prepared, not tested here): with `VCPKG_ROOT`
  set, `cmake --preset msvc` then `cmake --build --preset msvc`; dependencies
  come from `vcpkg.json`.
- Windows builds contain the SDL3 and headless frontends.
- The Windows headless build produces exactly the same frame and audio hashes
  as the Linux build for the same input script.

Controls are the original game's own (redefinable in its options menu and
saved in the configuration). Defaults with no gamepad connected:

| | Left | Right | Up | Down | Fire | Fire 2 |
|---|---|---|---|---|---|---|
| Player 1 (scheme 8) | O | P | Q | A | Space | Enter |
| Player 2 (scheme 12) | ← | → | ↑ | ↓ | Right Shift | Keypad 0 |

With gamepads connected on the first run, the game assigns joysticks first
(one pad: player 1 = joystick 1, player 2 = keyboard). Gamepads behave like the
original DirectInput joysticks: stick or d-pad (digital beyond half
deflection, as the original's 50% dead zone), south button = fire, east button
= fire 2. Escape on the title quits; Alt+Enter toggles fullscreen.

### Handhelds (Bittboy, RetroFW)

Options for small handhelds, in particular the Bittboy and its relatives with
[MiyooCFW](https://github.com/TriForceX/MiyooCFW) (Allwinner F1C100s: ARMv5
without an FPU, 32 MB, a 320x240 16-bit screen). All are **off by default**,
and without them the other builds are what they were.

| CMake option | Effect |
|---|---|
| `ASTRO_RGB565` | SDL 1.2: 320x240 pictures are drawn straight into a 16-bit screen (`src/rgb565.c`), without the 32-bit picture in between; other sizes and filters are converted. Adds the setting `color_depth = auto \| 16 \| 32` |
| `ASTRO_LOW_MEMORY` | the emulated memory costs only the pages in use (`src/lowmem.c`), the sounds stay as they are in the WAV files, and the menus' pictures are given back during levels and decoded again afterwards. Same picture and sound |
| `ASTRO_NO_FLOAT` | mixer, limiter (`src/audio_fixed.h`) and the core's square roots in whole numbers |
| `ASTRO_MIX_RATE` | with `ASTRO_NO_FLOAT`: 44100 (default) or 22050 |
| `ASTRO_MIYOO` | the handhelds' buttons, a 320x240 screen, and as defaults `resolution = 320x240` and `gameplay_aspect = 16:10` (gameplay 1:1 between black bars, no stretching; `4:3` fills the screen) |
| `ASTRO_RETROFW` | the same screen and defaults for RetroFW handhelds, with their buttons; settings and scores in `~/.astro-assembler`, where the game also looks for `assets` |
| `ASTRO_ALIGNED_ACCESS` | whole-word access to the emulated memory only at aligned addresses. ARM before v6 always gets this (it would otherwise read every word byte by byte); the option turns it on elsewhere, for tests |

`ASTRO_RGB565` and `ASTRO_NO_FLOAT` need the SDL3, SDL2 and astro-bot builds
off. Four presets use the options:

- `miyoo`: the build for the device, with the MiyooCFW SDK in `/opt/miyoo`
  (`-DMIYOO_ROOT=<dir>` for another place; `cmake/miyoo.cmake`). It builds
  `build/miyoo/astro-sdl1`; `python3 tools/make_package.py miyoo` packs it.
- `retrofw`: the build for [RetroFW](https://github.com/retrofw/retrofw.github.io)
  handhelds (Ingenic JZ4760: MIPS32), with the SDK of RetroFW 2.3 in
  `/opt/retrofw` (`-DRETROFW_ROOT=<dir>` or the environment variable for
  another place, after its `relocate-sdk.sh`; `cmake/retrofw.cmake`).
  `python3 tools/make_package.py retrofw` packs `build/retrofw/astro-sdl1`.
- `handheld`: the same options on the PC (SDL 1.2 and headless), for testing.
- `compact`: low memory and aligned access only (headless); must give exactly
  the usual results.

| Button (Bittboy) | Stands for |
|---|---|
| direction pad | O, P, Q, A |
| A, TB | Space (fire) |
| B, TA | Enter (fire 2; select in the menus) |
| Start | Enter in the menus, F5 (pause) in the game |
| Select | Escape |

RetroFW's buttons do the same: A and X fire, B and Y are fire 2.

What was measured on the PC:

- the stretch to 240 lines from tables gives the same pixels as the 32-bit
  way cut to 16 bits (46 frames of level 1, 3.5 million pixels) in about half
  the time
- whole-number sound at 44.1 kHz differs from the usual by 64 to 72 dB below
  the signal
- game memory and sounds take about 21 MB in the menus and 15 MB in level 1,
  before the program, its libraries and the system

**Not tried on a device.** The `miyoo` preset builds with the SDKs of MiyooCFW
2.0.0-beta-2, uClibc and musl. Its core with the headless frontend
(`-DASTRO_HEADLESS=ON`), run under `qemu-arm` (ARM926), gives the expected
`handheld` pictures and sound for six recordings (level 1 in both resolutions,
starts of levels 3 and 5, menus, ending). So does the `retrofw` preset with the
SDK of RetroFW 2.3 under `qemu-mipsel`. The SDL 1.2 programs of all three run
there on SDL's dummy screen and draw the same level 1 pictures. QEMU does not
check alignment like the real processors. The real screens (some RetroFW
models have 320x480 or 480x272 panels), speed, free memory and the buttons are
open.

### Packages

`tools/make_package.py` packs a build and the assets into one archive, a
folder that runs from anywhere:

```bash
python3 tools/make_package.py linux
```

```bash
python3 tools/make_package.py windows
```

`python3 tools/make_package.py miyoo` makes the handheld one from
`build/miyoo`: a `.zip` of about 150 MB whose music is converted to 22050 Hz
with ffmpeg (`--music-rate 44100` keeps it). `--libc uclibc` or `--libc musl`
adds the firmware's C library to the name.

`python3 tools/make_package.py retrofw` makes an `.opk` from `build/retrofw`, the
package file RetroFW's menu starts (needs `mksquashfs`), also with 22050 Hz
music. It is read-only, so a package without game data finds `assets` in
`/home/retrofw/.astro-assembler/`. The menu entry and the icon, drawn for the
port, are in `tools/retrofw/`.

`--no-assets` packs the program alone; the README in it says how to add the
`assets` folder.

Output in `dist/`: `astro-assembler-<git describe>-linux-x86_64.tar.gz`
(from `build/cmake`) or `…-windows-x86_64.zip` (from `build/mingw`), about
240 MB, mostly the FLAC soundtrack. Contents:

- `astro` / `astro.exe`, with debug information stripped (`--no-strip` keeps
  it; `--frontends astro,astro-sdl2` adds frontends, which then use the
  system's SDL2 / SDL 1.2)
- Linux: `lib/libSDL3.so.0`, found through the executables' RUNPATH
  `$ORIGIN/lib`. zlib and the C library come from the system: the package
  needs a glibc at least as new as the build machine's (2.34 here), so a
  build meant for older distributions has to be made on one (or in a
  container).
- Windows: the DLLs next to `astro.exe` in the build folder (`SDL3.dll`,
  `libssp-0.dll`). `astro.exe` is a GUI program (no console window); errors
  are shown in message boxes.
- `assets/`, checked against its manifest (size and SHA-256 of every file)
  before packing
- `README.txt` (starting, settings, controls) and `licenses/` (SDL3, zlib on
  Windows, dr_flac; the SDL3 license is taken from the distribution, or
  `--sdl-license`)

Entries get the last commit's time (or `SOURCE_DATE_EPOCH`) and no owner.
The package contains the original game's data and the core rewritten from
`ASTRO.exe`: it is for the game's owner who built it, not for
redistribution.

Checked: both packages unpacked elsewhere and started from another
directory without arguments (Windows under Wine) run into level 1 with
music; the Linux one uses its bundled SDL3.

### Automatic builds

`.github/workflows/build.yml` builds five packages without game data, and
compiles the `handheld` and `compact` presets, on every push to `master`,
pull request and manual start. On `master` the packages then replace the files
of the [`latest`](https://github.com/szymor/astro-assembler-re/releases/tag/latest)
release, so its download links stay the same. The tag `latest` moves along;
package versions ignore it. It is the repository's main ("Latest") release.

| Target | Container | Package |
|---|---|---|
| `linux` | `ubuntu:22.04` (needs glibc 2.34), SDL3 built from source | `astro-assembler-linux.tar.gz` |
| `windows` | `ubuntu:24.04`, MinGW-w64, SDL3's own MinGW build | `astro-assembler-windows.zip` |
| `miyoo-uclibc` | `miyoocfw/toolchain-shared-uclibc:2.0.0-beta-2` | `astro-assembler-miyoo-uclibc.zip` |
| `miyoo-musl` | `miyoocfw/toolchain-shared-musl:2.0.0-beta-2` | `astro-assembler-miyoo-musl.zip` |
| `retrofw` | `ubuntu:22.04`, the SDK of RetroFW 2.3 (checked by its SHA-256) | `astro-assembler-retrofw.opk` |

The Miyoo images are the SDKs of the latest released MiyooCFW, fixed by their
digests in the workflow. uClibc programs do not run on the musl firmware, or
the other way round. All the work is in `tools/ci/build_release.sh`, which runs
the same way here (`docker` works like `podman`), with the output in `dist/ci/`:

```bash
podman run --rm -v .:/src -w /src docker.io/miyoocfw/toolchain-shared-uclibc:2.0.0-beta-2 sh -c "apt-get update && apt-get install -y cmake && tools/ci/build_release.sh miyoo-uclibc"
```

The packages each container needs are listed in the workflow.

The regression tests need the game data and so run only locally.

## Source layout

| File | Role |
|---|---|
| `src/platform.h` | The frontend interface (present, pacing, events, keys, joysticks, audio output) |
| `src/astro.h` | Common declarations, emulated address layout, addresses of the original globals |
| `src/game.c` | `astro_main()`, called by every frontend's `main()` |
| `src/shell.c` | `WinMain` flow: memory setup, `Config_Validate`, mode table, menu/level loop (`Game_RunMenu`, `Game_RunLevels`) |
| `src/callbacks.c` | `host_shell_call()`: the ~20 shell callbacks (ILT slots) |
| `src/video.c` | Palette conversion of the game frame, frame counter, `ASTRO_DUMP` |
| `src/input.c` | DirectInput key state and joystick histories, USB-scancode → DIK table |
| `src/audio.c` | Sound-effect mixer with DirectSound semantics, CD-audio emulation from FLAC (dr_flac), limiter, WAV loading |
| `src/assets.c`, `src/png.c` | Loading the packaged assets; PNG reader (zlib) |
| `src/config.c` | `ASTRO_CC.CFG` in the original binary format |
| `src/settings.c` | The port's own settings, `astro-port.ini` (filter, fullscreen, resolution) |
| `src/util.c` | Logging, UTF-8 file access (Windows-safe), per-user folder, BMP writer, hash |
| `src/scale.c` | 4:3 rectangle and the software scaler (sharp/nearest/smooth) |
| `src/rgb565.c`, `src/lowmem.c`, `src/audio_fixed.h` | Only in handheld builds: 16-bit drawing, memory use, whole-number mixer |
| `src/replay.c` | Input recording and playback (`ASTRO_RECORD`, `ASTRO_REPLAY`) |
| `src/fuzz.c` | The fuzz check: core functions called on random inputs (`ASTRO_FUZZ`; see recompiler.md) |
| `src/core/` | The game itself: the assembly core rewritten in C (`replaced.h` lists its entry points; see recompiler.md) |
| `src/frontend/*.c` | SDL3, SDL2, SDL1 and headless frontends; `bot.c` and `bot_goals.c`: astro-bot (search and goals) |

## Emulated memory

| Address | Contents |
|---|---|
| `0x00300000` | top of the x86 stack used for core calls |
| `0x00401000` | `.text` section: the fields the core patches into its own code (all 0 at the start); the image (`ASTRO_TEXT.BIN`) is loaded only by the differential build, for the generated code (`src/core/codedata.c` holds the tables the core reads from it) |
| `0x0046e000` | `.data` image (`ASTRO_DATA.BIN`) |
| `0x01000000` | the shell's allocation block: MENU.DAT, menu images, arena (frame buffers, GAME.DAT, LEVELn.DAT, level scratch buffers) |
| `0x03000000` | 640×480×32 "primary surface" for the menus |

## Display

- **Menus** (commands 9, 15, 22) draw into the primary surface, which the port
  presents on `DD_WaitVBlank`. The menu mode is 640×480×32 XRGB; the menu
  images are converted to that format at load time, as `Gfx_LoadBitmap` did.
- **Gameplay**: the port configures the game mode as 8 bpp with the mode flag
  that makes the core keep a converted palette (256 `PALETTEENTRY` at
  `0x55c3f0`). `Video_PresentFrame` converts the 320×200 frame with that
  palette and the frontend scales it. This avoids the core's 16/24/32 bpp converters (which
  contain the instruction-changing self-modification).
- Both pictures fill the largest **4:3** area of the window, like the
  original's screen (the 320×200 frame gets the same slightly tall pixels).
- **Filter** (decided): `sharp` by default: integer nearest-neighbour upscale,
  then a linear stretch of the remaining fraction. This keeps pixels crisp
  without the uneven rows plain nearest gives at 200 → 480 lines (2.4×).
  `nearest` and `smooth` (bilinear) are available. SDL3/SDL2 do this on the
  GPU (render target), SDL1 with the software scaler; the results match. The original's look
  depended on the graphics card (unfiltered DirectDraw stretch or filtered
  Direct3D), so there is no single reference.
- **Options → Display** lists one mode, `640X480X32 <FRONTEND>` (SDL3, SDL2,
  SDL1), with the text and rectangle records laid out exactly as the
  original's `DD_Init` built them. With a reduced output resolution the label
  shows it (`320X240X32 SDL3`), with 16:10 gameplay at 640x480 output the
  original's own `640X400X32`.

### Resolution and gameplay aspect

Two independent settings in `astro-port.ini` (both port additions):

- `resolution = 640x480 | 320x240`: the detail of the picture handed to the
  frontend (default 640x480, the behaviour above). It is not the window
  size; the frontend scales the picture to any window or fullscreen size.
- `gameplay_aspect = 4:3 | 16:10`: the shape gameplay is shown in. Menus are
  always 4:3.

| | `gameplay_aspect = 4:3` (default) | `gameplay_aspect = 16:10` |
|---|---|---|
| `resolution = 640x480` (default) | the original's look: menus as drawn, the 320×200 frame shown 4:3 (pixels 1.2× tall) | square gameplay pixels: the frame shown 16:10; Options → Display says `640X400X32` |
| `resolution = 320x240` | menus averaged 2×2 → 320×240; gameplay stretched to 240 lines (`sharp`: area resampling, rows blended only where an output row straddles two; `nearest`/`smooth` as named) | menus as on the left; gameplay 1:1 between 20-line black bars |

**Why 16:10.** The original always reached the player as 4:3: a CRT
stretched every mode, including the 640×400 one in its mode list, to its
screen. 16:10 shows the 320×200 frame with square pixels instead: on a 16:9
screen gameplay is 20% wider at the same height (1728×1080 instead of
1440×1080 at 1080p), with the same content. The picture's shape changes
between menus and gameplay, as with the original's mode switch. Which shape
the artists drew for is open: the game descends from a DOS mode 13h game
(tall pixels), but the sprites look pre-rendered (usually square pixels).

**Why 320x240.** A low-resolution look, or a real 320×240 display (CRT, old
handhelds) with `exclusive = 1`. The original's mode list started at
640×400, although its presenter had 320×200 code paths.

- The reduction to 320x240 happens in common code (`video.c`, `scale_area`
  in `scale.c`); placing the picture in the window is the frontends' job
  (`video_picture_aspect`, `scale_place`). So all frontends show the same
  thing, and `gameplay_aspect` does not change the pictures or the headless
  hashes at 640x480. Averaging (not point sampling) keeps the thin strokes of
  the menu font legible at 320x240. The steps this resolution uses have
  their own fast paths in `scale.c`, with the same pixels as the general
  code: menus halved, rows copied or blended for 200 → 240 lines, and a plain
  copy when the picture already has the output's size (a 320x240 screen).
- Higher resolutions are not needed as settings: the frontend scales the
  picture (GPU in SDL3/SDL2, software scaler in SDL1), which covers what the
  original's 800×600 and 1024×768 modes did.
- 320x240 opens a 960×720 window (3×), or 640×480 on small desktops.
- `exclusive = 1`: fullscreen switches the display to a mode of exactly the
  picture's size when the display offers one (CRTs, old hardware), and the
  picture fills it (the display shows it as 4:3). Otherwise fullscreen uses
  the desktop mode as usual. With 16:10 at 640x480, gameplay asks for a
  640×400 mode and the display switches between menus and gameplay, as the
  original did; without one, gameplay stays in the 640×480 mode with bars.
  Only the detection and the fallbacks have been tested (no display mode was
  actually switched).

## Audio

- **Sound effects** are mixed by `src/audio.c` (44.1 kHz stereo float; the
  frontend's audio callback pulls the mix), reproducing what the original's
  DirectSound code did. The 8/16-bit 11/22 kHz WAVs are converted once to the
  mix rate with linear interpolation, close to DirectSound's software mixer:
  - each sound id has the number of voices from the sound table; a play uses
    the current voice if idle, otherwise a 1-voice sound is not restarted and
    a multi-voice sound cuts off the next voice round-robin;
  - looping only for 1-voice sounds;
  - pan and volume (hundredths of dB, computed with the original's integer
    formulas) apply only when flagged and persist per voice;
  - sound sets are loaded around the menu and each level, as in the original.
- **Music** emulates the MCI CD player: `CD_PlayTrack` plays
  `music/trackNN.flac` and continues through the following tracks up to 16,
  like a CD played without an end position. Pause remembers the position,
  resume seeks back to it.
- **Volumes**: the configured wave and CD levels (originally `auxSetVolume`,
  0..0xFFFF) are applied as linear gains. The options' sliders move only if
  the sound card has volume controls (flags `0x55c818` for the sounds,
  `0x55c820` for the CD, from the original's `0x407af0`); the port sets both.
- **Focus**: when the window loses focus the CD pauses and the game waits, as
  the original `WndProc`/`App_PumpMessages` did.
- **Limiter** (decided): the original mixed the CD music in the sound card's
  analog mixer, separately from the effects, so the two never clipped against
  each other. The port sums them digitally, so a look-ahead limiter sits on
  the final mix: below 0.9 of full scale it does nothing (music alone never
  gets there), above it the whole mix is turned down just enough, seen 1.45 ms
  ahead so the gain arrives in time, and released over ~200 ms. Measured on an
  explosion-heavy run: 3 673 clipped samples before, 0 after, quiet passages
  unchanged. It searches its look-ahead only while something in it is too
  loud; that search was the port's largest cost.

## Configuration and quitting

The port's own settings live in `astro-port.ini` next to the game's config:
`filter = sharp | nearest | smooth`, `fullscreen = 0 | 1` (Alt+Enter
toggles and is remembered), `resolution = 640x480 | 320x240`,
`gameplay_aspect = 4:3 | 16:10` and `exclusive = 0 | 1` (see "Resolution and
gameplay aspect"). The file's comments repeat the combination table.

- `ASTRO_CC.CFG` uses the original layout (`RHO!` magic, run counter, players,
  controls, settings/high-score blocks, display mode, volumes, difficulty).
  The original wrote it to the Windows directory; the port uses a per-user
  folder shared by all frontends (Linux `~/.local/share/Astro Assembler/`,
  Windows `%APPDATA%\Astro Assembler\`; `ASTRO_CONFIG_DIR` overrides it). A file from
  the original game can be copied there. A file with a different magic is left
  alone and not overwritten, as in the original.
- Quitting from the game's menu (Escape on the title) ends the main loop and
  saves the configuration, as in the original.
- Closing the window also saves and exits. The original ignored the close
  button, since it ran in exclusive fullscreen; a windowed port has to react.

## Timing

Frames are paced at 60 Hz (`plat_wait_frame`), standing in for the vertical
blank waits; one core logic tick per presented frame, as in the original. The
original used the driver's default refresh rate, which for a 640×480 DirectX 7
game on Windows 98/2000 was almost always 60 Hz (decided).

## Debugging aids

| Variable | Effect |
|---|---|
| `ASTRO_DUMP=<dir>` | save every 60th frame as BMP (`frame*.bmp` menus, `game*.bmp` gameplay; gameplay also `.raw` = indices + palette; with a 320x240 also `*-out.bmp`, the reduced picture) |
| `ASTRO_DUMP_EVERY=<n>` | dump every n-th frame instead of every 60th |
| `ASTRO_RESOLUTION=<WxH>` | override `resolution` (also for the headless frontend); not saved |
| `ASTRO_GAMEPLAY_ASPECT=4:3\|16:10` | override `gameplay_aspect` likewise |
| `ASTRO_COLOR_DEPTH=16\|32\|auto` | builds with `ASTRO_RGB565`: override `color_depth` likewise |
| `ASTRO_DUMP_OUTPUT=<dir>` | SDL frontends: save the scaled window image every 300th gameplay frame |
| `ASTRO_FRAMES=<n>` | headless: stop after n frames and print the hashes (default 3600) |
| `ASTRO_HASH_EVERY=<n>` | headless: also print the running hashes every n frames |
| `ASTRO_CONFIG_DIR=<dir>` | use this folder instead of the per-user one |
| `ASTRO_NO_FOCUS_PAUSE=1` | do not pause when the window loses focus (automated runs) |
| `SDL_AUDIO_DRIVER=disk` | SDL writes the mixed audio to `sdlaudio.raw` (F32 stereo 44.1 kHz) instead of playing it |
| `ASTRO_LEVEL=<1-6>` | start the game at that level (state from earlier levels is missing) |
| `ASTRO_MODE_LIST=original` | Options > Display lists the original's twelve modes instead of the port's one (for tests: the list scrolls); the choice has no effect |
| `ASTRO_ENDING=1` | show the ending right after the logos |
| `ASTRO_VPAD="frame:control[:frames],…"` | SDL3: attach a virtual gamepad and press `a`, `b`, `left`, `right`, `up`, `down` at given frames |
| `ASTRO_RECORD=<file>` | record every input the core reads (any frontend), see below |
| `ASTRO_REPLAY=<file>` | play a recording back instead of live input; the user's configuration is not saved |
| `ASTRO_KEYS_FILE=<file>` | read the `ASTRO_KEYS` script from a file (one environment string is limited to 128 KiB on Linux) |
| `ASTRO_KEYS="frame:dik[:frames],…"` | hold DirectInput key `dik` (hex) from a given frame; e.g. `800:39` presses Space at frame 800 |
| `ASTRO_JOY="frame:index:control[:frames],…"` | headless: scripted joysticks; hold `a`, `b`, `left`, `right`, `up` or `down` of joystick `index` (0 or 1) from a given frame; the joysticks up to the highest index named are present from the start |
| `ASTRO_WATCH=<byte>` | debug builds with `-DRT_WATCH` only: histogram of writes of that byte into the frame buffer, or into a level-relative range with `ASTRO_WATCH_RANGE=<lo>:<hi>` |
| `ASTRO_TEXTLOG=<file>` | builds with `-DRT_TEXTLOG` only: the bytes of the code section (0x401000-0x46a558) read and written, appended to the file at exit (`1` read, `2` written, `4` read before any write); `ASTRO_TEXTLOG_TRAP=<addr>` aborts at an access of that byte (for a backtrace) |

A watch build: `cmake -S . -B build/cmake-watch -DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_FLAGS=-DRT_WATCH`.

### Regression testing with the headless frontend

The headless frontend runs about 17× faster than real time and is fully
deterministic, so the same input always gives the same hashes:

```bash
ASTRO_FRAMES=3000 ASTRO_KEYS="800:39,1100:1c,1700:39:600,1700:19:120" build/cmake/astro-headless assets
```

Reference for that script (menus, then level 1):
`frames=3000 video=e04b81cb0fd8b668 audio=40fe3f64feb8a717`, identical on
Linux and on the Windows build. With `ASTRO_RESOLUTION=320x240`:
`video=48fc6fa2b3e21f17`, with `320x240` and `ASTRO_GAMEPLAY_ASPECT=16:10`:
`video=98d15455507f8503` (audio unchanged). A changed hash after a code change means the
game's output changed; `ASTRO_HASH_EVERY` narrows down where.

### Input recordings

`ASTRO_RECORD=<file>` writes the starting state (configuration as loaded,
unless it is the built-in default; joystick count; `ASTRO_LEVEL`/`ASTRO_ENDING`)
and the answer to every keyboard and joystick poll of the core, numbered in the
order the core asked (format: `src/replay.c`). `ASTRO_REPLAY=<file>` feeds
those answers back. Since the core only depends on these, a session played in
the SDL3 window replays bit-exactly in `astro-headless`, on Linux or Windows:
every dumped frame (`ASTRO_DUMP`) of an SDL3 session with keyboard and gamepad
was identical in the headless replay, and the MinGW build under Wine gives the
same hashes as Linux. Each record also notes the frame it was made at, so a
replay that drifts out of step reports `replay out of step at poll …` once.

The headless run stops where the recording ends; a recorded session that ended
by itself (quit from the menu, the ending) replays until the game quits. In
the SDL frontends live input takes over when the recording runs out.

```bash
ASTRO_RECORD=mygame.rec build/cmake/astro assets            # play
ASTRO_REPLAY=mygame.rec build/cmake/astro-headless assets   # hashes of that session
```

### Playthroughs by search (astro-bot)

`astro-bot` (Linux, built with the headless frontend) plays the game by
itself and writes the inputs it chose as an `ASTRO_KEYS` script; `ASTRO_RECORD`
with astro-headless then turns the script into a recording. It is the same
deterministic game as astro-headless, plus a search:

- every 20 gameplay frames it forks copies of itself ("rollouts") that each
  play a random plan of six 20-frame segments (O/P/Q/A, fire held or tapped,
  assembling RAIDEN at the final boss)
  and report back: a death, else level, lives, score, hits (plays of the
  impact sounds 28-31, since hitting a boss scores nothing until it dies),
  RAIDEN's parts (other ships' parts count against it) and energy; the main line keeps
  the first segment of the best plan
- every second decision it leaves a paused fork behind as a save state; when
  every rollout dies it resumes an earlier save state (twice as far back after
  each further failure there) with a new random seed and more rollouts
- a death is accepted only after that keeps failing and a ship is left; the
  older save states are then dropped, so later failures cannot undo it
- the process that was started stays as a supervisor and exits with the
  search's result; stopping it stops the whole search

It reads player 1's lives (`0x47004f`), the "player in game" flag
(`0x46ffe4`, cleared by the last death), the score (`0x470050`), the level
the shell runs (`shell_current_level`) and the sound play counts
(`sound_play_count`).

```bash
ASTRO_KEYS="800:39,1100:1c" ASTRO_BOT_OUT=run.keys build/cmake/astro-bot assets
ASTRO_KEYS_FILE=run.keys ASTRO_FRAMES=<frames it printed> ASTRO_RECORD=run.rec build/cmake/astro-headless assets
```

What the search plays for is its goal (`src/frontend/bot_goals.c`, the
search itself is `bot.c`): a goal adds its terms to the fitness of a rollout
that survived (on top of the level, lives, score and hits), says when the
"assemble" action is offered, and reports its progress.

- `full` (default): the whole game. Rewards RAIDEN's parts and energy,
  penalises other ships' parts, offers "assemble" at the final boss (below).
- `ships`, or `ships:<n>[,<n>...]` for a chosen set (1-9): flies special
  ships one after another, for test coverage of their weapons (by default
  1-8; RAIDEN at the final boss is the full game's). Rewards every part of
  the ships not flown yet (a part that wipes a started set scores less), the
  energy they need and every flight (counted when the ship appears), plus
  staying in a target ship; penalises parts of ships already flown or not
  targeted, and offers "assemble" as soon as a target can be assembled. When
  every target has flown, they all count as not flown again. A ship's
  weight stays below a life's, so the search never trades a life for one.
  Which ship a capsule's part goes to is the game's choice (modules.md,
  "Special-ship parts"), so a goal steers by taking or leaving capsules:
  `ships` gets 1, 3, 4, 5, 6 and the sets of 7 and 8 in one run (their
  24 energy each runs out); `ships:2` leaves level 1's first capsule so
  that the next one can start SEEKER, when the random seed picks its
  choice; `ships:7,8` leaves everything before level 3.
- `pickups:<kind>[p1|p2][,...]`: takes capsule items of the given kinds
  (0-31, the index into the handler table `0x471014`), with the given player
  or with either, for test coverage of their handlers; the run ends 200
  frames after the last one. Rewards, in rising order and all below a life: a
  closed capsule holding a wanted item (better with the right player lined up
  below it), an open one (better the nearer that player is), and the item
  taken. A capsule's contents depend on the random seed and so on the play,
  so rewarding a wanted one as soon as it appears also makes the search steer
  the choice. The goal tells who took an item by distance; the
  profiling build shows which handler really ran.

Two players (`ASTRO_BOT_PLAYERS=2`): each decision holds a move for each
player (player 2 on keyboard set 2: the arrows, Right Shift, Keypad 0), drawn
independently; lives and scores count both players, and a rollout fails when
either player loses a ship or leaves the game. The goals look at one
player's parts and ships, the pilot's (`ASTRO_BOT_PILOT`, player 1 by
default); every part the other player holds counts against them, because a
capsule's part depends on both players' parts together (left free, player 2
took 8 parts by level 5 and RAIDEN never came; a RAIDEN set split between
the players is lost to both). A rollout still running after 30 s (seen
once, cause unknown) is dropped as a failed plan and logged. The game has to be set up as a two-player game
by the menu keys, e.g. the start of `tests/replays/two-players.rec`:
`800:39:10,1000:1e:6,1100:1c:32,1300:1c:32,1500:19:6,1560:1e:6,1620:1e:6,1680:1e:6,1740:1c:32,1920:1e:6,1980:1e:6,2040:1e:6,2100:1e:6,2160:1c:32,2340:1c:32`.

| Variable | Default | |
|---|---|---|
| `ASTRO_BOT_GOAL` | `full` | the goal: `full`, `ships`, `ships:<n>[,<n>...]` or `pickups:<kind>[p1\|p2][,...]` |
| `ASTRO_BOT_PLAYERS` | 1 | 2: play both players of a two-player game (set up in the menus through `ASTRO_KEYS`); player 2 on keyboard set 2 |
| `ASTRO_BOT_PILOT` | 1 | the player the goal is about (2 only in a two-player game): its parts, energy and ships, and its fire 2 assembles |
| `ASTRO_BOT_OUT` | | output script (also written at every level change) |
| `ASTRO_BOT_LEVEL` | 6 | stop when this level is done |
| `ASTRO_BOT_FRAMES` | | stop at this frame |
| `ASTRO_BOT_FROM` | | press nothing before this frame, to continue an earlier script passed as `ASTRO_KEYS_FILE` |
| `ASTRO_BOT_SEG`, `ASTRO_BOT_HORIZON`, `ASTRO_BOT_ROLLOUTS` | 20, 6, 24 | segment length (frames), plan length (segments), rollouts per decision |
| `ASTRO_BOT_CP_EVERY`, `ASTRO_BOT_JOBS`, `ASTRO_BOT_SEED` | 2, CPUs, fixed | save state interval (decisions), parallel rollouts, random seed |

Results (8 cores, one run from the start, 40 minutes):

| Level | Ended at frame | Score | Notes |
|---|---|---|---|
| 1 | 20 400 | 39 700 | |
| 2 | 49 200 | 203 600 | one death |
| 3 | 67 200 | 348 300 | |
| 4 | 88 800 | 561 450 | RAIDEN's three parts collected |
| 5 | 111 600 | 809 900 | |
| 6 | 131 252 | 1 615 950 | dome: RAIDEN's mega bomb; core: plain fire |

`tests/replays/full/bot-full-game.rec` began as that run. Since 2026-12-15 it
is the same up to frame 38 800 and a new search from there (the shell's
Sound_Play then returned what the original's does, which changed some hits;
recompiler.md, "Shell callbacks"): level 6 done at frame 130 873 with
1 616 350 points and one death. The ending, a hall of fame entry ("BOT",
first place) and Escape follow, after which the game quits by itself at frame
136 779 (test `replay-full-bot-full-game`, about 1:40 min). A search does not
repeat exactly, even with the same seed.

Bosses: hitting a boss scores nothing until it dies, so the search also
rewards hits (impact sounds); with score alone it survived the level 4 boss
for 60 000 frames without aiming at it. The final boss (the station's dome)
takes no damage from any shot at all: only RAIDEN's mega bomb kills it (see
modules.md, "Game logic: special ships and bosses"). So the search rewards
collecting RAIDEN's parts, penalises every other ship's part (which would
block RAIDEN's), rewards energy (RAIDEN needs 24), and at the dome offers an
"assemble" action (fire 2 twice, 14 frames apart); the bomb's 100 000 points
do the rest.

Action set: directions, fire held, fire tapped (3 of every 8 frames: each press
fires the missiles, which the manual recommends against ground targets), and
"assemble" when RAIDEN can be used. The output script expands the taps into single
presses, so it is long: pass it with `ASTRO_KEYS_FILE`.

The play looks nothing like a person's, which does not matter for regression
tests.

### Test suite (ctest)

`tests/` holds recordings (`tests/replays/*.rec`, inputs only, no game data)
and the hashes they produced (`tests/expected/*.txt`); the expected hashes are
the port's own earlier output, not the original game's.

```bash
ctest --test-dir build/cmake -j8 --output-on-failure
```

| Test | What it covers |
|---|---|
| `keys-level1`, `replay-level1` | menus and level 1 via `ASTRO_KEYS`, and the same session as a recording (same hashes) |
| `replay-level1-320x240`, `…-320x240-16x10` | the reduced output resolution and square gameplay pixels |
| `replay-level1-gamepad` | recorded in the SDL3 frontend with a (virtual) gamepad |
| `replay-hall-of-fame` | game over, then a hall of fame name entry ("ACE"); the recording starts from a made-up table of low scores so a 750-point game qualifies |
| `replay-full-bot-two-players` | (long) astro-bot's two-player game through the ending (player 1 assembles RAIDEN for the dome), both players' hall of fame entries ("TWO" first, "BOT" second) and quitting, 123 028 frames; reaches player 2's capsule-item handlers (table `0x471090`) |
| `replay-full-bot-full-game-medium`, `replay-full-bot-full-game-difficult` | (long) astro-bot's full goal with Options > Difficulty set to MEDIUM or DIFFICULT (the other recordings play on EASY, apart from the short game of `replay-menus`): the whole game, the ending, a hall of fame entry and quitting (154 146 and 156 119 frames) |
| `replay-full-bot-two-players-ships` | (long) astro-bot's two-player game with player 2 as the pilot (`ASTRO_BOT_PILOT=2`): goal `ships` through level 5 (from frame 87 600 `ships:6,7`), then `ships:8` in level 6; player 2 assembles and flies ships 1-8 (120 000 frames) |
| `replay-full-bot-two-players-raiden` | (long) astro-bot's two-player game through the ending with player 2 as the pilot of the full goal: player 2 collects RAIDEN's parts and assembles it at the dome; both hall of fame entries and quitting (128 828 frames) |
| `replay-full-bot-two-players-pickups` | (long) astro-bot's two-player game with the `pickups` goal: takes nine capsule items no other recording does (player 1: kinds 7, 21, 27; player 2: 8, 10, 20; either: 4, 5, 29); levels 1-5 and half of 6, then Escape and quitting (102 528 frames) |
| `replay-two-players` | TWO PLAYERS chosen in Options > Controls, then a two-player game: player 1 runs out of ships first, player 2 plays on, game over |
| `replay-menus` | the title's attract cycle, every options screen (both players' schemes, a key redefinition, display, sound volumes, difficulty), a short two-player game on the changed controls with pause, abandoned with Escape, and Escape on the title to quit |
| `replay-mode-list` | Options > Display with the original's twelve modes (`ASTRO_MODE_LIST`): the list scrolled past both ends, a mode chosen |
| `replay-ship-dismissed` | `bot-ships-13456` up to the third part of ship 1 (frame 17 080), then scripted: the ship window opened while the part is shown, ship 1 assembled, then given up for the main ship while it has energy; Escape and quitting |
| `replay-joysticks` | two joysticks (scripted with `ASTRO_JOY`), chosen in Options > Controls: a two-player game with player 1 on joystick 2 and player 2 on joystick 1, then one with player 1 on keyboard 1 and player 2 on joystick 2 |
| `replay-level2-start` … `replay-level6-start` | 70 s of each later level started with `ASTRO_LEVEL` (no state from earlier levels; on level 6 no player ship appears) |
| `replay-ending` | the ending sequence to the game's own quit |
| `fuzz-core` | 211 core functions on random inputs, for paths no recording takes (no expected hashes: it checks that nothing fails, and in the differential build that every call matches the generated version) |
| `replay-full-<name>` | every `tests/replays/full/*.rec`, labelled `long` (`ctest -LE long` skips them); `bot-full-game` is astro-bot's playthrough of the whole game, the ending and a hall of fame entry; `bot-ships-13456` and `bot-ships-278` are its special-ship runs through level 5 (goals `ships`, and `ships:2` continued with `ships:7,8`), which between them fly ships 1-8 |

Menu keys for writing `ASTRO_KEYS` scripts: Q/A (`10`/`1e`) move up/down,
Enter (`1c`) selects, O/P (`18`/`19`) change a value; Space (`39`) skips the
logos. In the default keyboard set 1 the ship uses O/P/Q/A and Space, set 2
(player 2) the arrows and Right Shift (`36`). In the name entry O/P change the
letter and Space confirms it; each letter starts from the previous one. With
the default table a game needs 10 000 points to enter the hall of fame.

The menus are driven by player 1's controls (its scheme's left, right, up and
down; Enter selects), so after player 1's scheme changes the keys above
change with it. They put the cursor on the top row whenever they open, and a
change animates for about 70 frames, during which presses are ignored: 100
frames between presses is safe. A player's scheme cycles keyboard 1, 2, 3 and
REDEFINE KEYS (one redefined set, shared by both players); Enter on REDEFINE
KEYS takes left, right, up, down, fire and select in turn (pause F5 and abort
Escape are fixed). Escape in a game abandons it to the title, where Escape
quits; held for more than a frame, the one press does both.

In the differential build (`cmake --preset diff`, see recompiler.md,
"Replacing generated functions") the same tests also check every hand-written
core function against its generated version on each call.

The `compact` preset must give the usual hashes; the `handheld` preset has its
own (`tests/expected/handheld/`), because its sound and its 320x240 pictures
differ. Its 640x480 pictures have the usual hashes, so the game itself plays
the same. `replay-level1-320x240-32bit` is its 320x240 test without the 16-bit
drawing.

The tests need the packaged assets (`assets/`, or `-DASTRO_TEST_ASSETS=<dir>`)
and are skipped without them. After an intended output change, or for a new
recording, `ASTRO_BLESS=1 ctest --test-dir build/cmake -R <test>` writes the
expected hashes; commit them together with the change that explains them.

## Checking against the original (Wine)

`tools/run_original.sh` runs ASTRO.exe in a Wine virtual desktop. For
captures it runs on a private X server (`Xvfb :99 -screen 0 640x480x24`, Wine's
default OpenGL renderer on Mesa llvmpipe; the GDI renderer cannot create the
game's video-memory surface), frames are grabbed with `ffmpeg -f x11grab` at
10 per second, and keys are sent with `xdotool`. The original then runs in its
default mode, 640×480×16.

Results (2026-11-24):

- **Menus and attract mode: identical.** Every non-black frame of a 38 s
  capture (logo, title, hall of fame, capsule items, special ships, all credit
  screens, including frames in the middle of fades and scroll-ins: 355 frames)
  equals a port frame exactly once both are reduced to RGB565, the original's
  16-bit format. The port's frames were dumped with `ASTRO_DUMP_EVERY=1`.
- **Gameplay: same content, same order.** Wine shows the 320×200 frame
  through a filtered stretch to 640×480, so frames cannot match bit for bit.
  Compared at 160×100, each of 93 captured gameplay frames of an idle level 1
  game is closest to a port frame of the same game (frames 1186–4232, never out
  of order, up to game over); the remaining differences are edges from the
  filtering. Terrain, enemies, explosions, bullets, score and ships are the same.
- **Timing cannot be compared under Wine.** `WaitForVerticalBlank` is a stub
  there, so the original runs unpaced: about 270 frames per second in gameplay
  and about 6× too fast in the menus. Its frame *sequence* is unaffected.
- A first gameplay capture differed by an extra ship at the bottom left; that
  was input, not the port: the key presses meant for the menus arrived during
  play, and Return (fire 2 of keyboard set 1) calls that ship. The same press
  in the port gives the same picture.

Menu input has to wait for the screen: a key sent while a menu fades in is
ignored. The capture used one Space on the title screen and one Return on the
START/OPTIONS menu, each sent once that screen was seen.

## Status

The whole game works: logos, title, hall of fame, menus with all options
submenus (controls, display, sound, difficulty), all six levels with their
bosses, one and two players, the special ships, the ending, sound effects,
music (title: track 3, levels: tracks 4/6/…/14, bosses 5/7/…/13 and 15,
ending: 16), configuration load/save, keyboard and gamepad controls. The core
is all hand-written C; the generated code is only the reference of the
differential and profile builds.

How far it has been checked:

- the test suite plays the whole game through on every difficulty and with
  two players, on Linux and with the Windows build under Wine
- levels 1, 2 and 6 were also checked by eye, menus and level 1 side by side
  with the original (above)
- gamepads were tested with a virtual SDL pad

Not done:

- running the handheld build on a Bittboy, or building it with the MiyooCFW SDK
- running the Windows build on a real Windows machine
- MSVC build: prepared (`msvc` preset, `vcpkg.json`) but not tested
- Windows builds of the SDL2/SDL1 frontends (not planned for now)
