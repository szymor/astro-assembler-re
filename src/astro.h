/*
 * Astro Assembler port - shared declarations of the common (frontend-neutral)
 * code.
 *
 * The game logic is the recompiled assembly core (build/recomp/gen), which
 * runs on an emulated 32-bit address space (recomp_rt.h: `mem`, `cpu`). The
 * common code replaces the original C++ shell: it sets up that memory the way
 * the shell did, issues core commands, and implements the shell callbacks the
 * core calls (see docs/modules.md). Everything platform-specific goes through
 * platform.h.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "platform.h"
#include "recomp_rt.h"

#if defined(ASTRO_MIYOO) || defined(ASTRO_RETROFW)
#define ASTRO_HANDHELD 1             /* a handheld: 320x240 screen, buttons as keys */
#endif

/* ---- emulated address space layout (chosen by the port) ------------------ */
#define VA_TEXT        0x00401000u   /* ASTRO.exe .text image                 */
#define VA_DATA        0x0046e000u   /* ASTRO.exe .data image                 */
#define VA_STACK_TOP   0x00300000u   /* x86 stack for core calls              */
#define VA_ALLOC       0x01000000u   /* the shell's VirtualAlloc block         */
#define VA_PRIMARY     0x03000000u   /* 640x480x32 "primary surface"          */

#define SCREEN_W 640
#define SCREEN_H 480
#define SCREEN_BPP 4                 /* menu mode: 32 bpp XRGB                */
#define GAME_W 320                   /* gameplay frame                        */
#define GAME_H 200

/* ---- globals of the original program (see re/symbols.tsv) ---------------- */
#define G_CORE_COMMAND     0x556ae4u
#define G_CORE_CALLBACK    0x46ffb0u
#define G_QUIT_GAME        0x556ae8u
#define G_SHELL_PARAM      0x556aecu
#define G_SOUND_FLAGS      0x556af0u
#define G_JOY_SLOT         0x556af0u   /* same slot: player for Input_PollJoystick */
#define G_SOUND_PANX       0x556af4u
#define G_SOUND_VOLUME     0x556af8u
#define G_CD_TRACK         0x556b2cu
#define G_ALLOC_BASE       0x556ac4u
#define G_ARENA_BASE       0x556ac8u
#define G_LOAD_PTR         0x556aa4u
#define G_LEVEL_LOAD_BASE  0x556accu
#define G_LEVEL_DATA_END   0x556ad0u   /* load pointer after LEVELn.DAT */
#define G_SURFACE_PTR      0x55c7fcu
#define G_SURFACE_PITCH    0x55c800u
#define G_SCREEN_BPP       0x55c374u
#define G_KEY_STATE        0x55c9b0u
#define G_APP_ACTIVE       0x556aacu
#define G_APP_QUIT_MSG     0x556ab4u
#define G_SOUND_ENABLED    0x55c814u
#define G_SFX_VOLUME_CTL   0x55c818u   /* the sound card has a volume control for the sounds, */
#define G_CD_ENABLED       0x55c81cu
#define G_CD_VOLUME_CTL    0x55c820u   /* and for the CD */
#define G_CFG_RUNCOUNT     0x55cbe0u
#define G_CFG_PLAYERS      0x46f440u
#define G_CFG_CTRL_P1      0x46f444u
#define G_CFG_CTRL_P2      0x46f448u
#define G_CFG_MODE_INDEX   0x46ec04u
#define G_JOYSTICK_COUNT   0x55cbdcu
#define G_MODE_TABLE       0x55a7c8u   /* stride 0x48 */
#define G_MODE_COUNT       0x556b4cu
#define G_MENU_BPP_BYTES   0x55b5d8u
#define G_MENU_PITCH       0x55b5dcu
#define G_MENU_IMG_SIZE    0x55b5e0u
#define G_MENU_RBYTE       0x55b5e4u
#define G_MENU_GBYTE       0x55b5e8u
#define G_MENU_BBYTE       0x55b5ecu
#define G_MENU_BITCOUNT    0x556970u
#define G_MENU_PIXFMT      0x556964u   /* DDPIXELFORMAT dwords 2..9 */
#define G_PIXSHIFT         0x55c378u   /* R shift,width, G shift,width, B shift,width */
#define G_IMG_LOGO1        0x55b5f0u   /* .. LOGO3 at +8 */
#define G_IMG_FINAL1       0x55b614u   /* FINAL1, FINAL2 */
#define G_IMG_PORTADA      0x55b5fcu   /* PORTADA, FONDO1, FONDO2, NAVES, LETRAS, backup */
#define G_MODE_LABEL_TEXT  0x55b620u   /* per mode: pointer to text record */
#define G_MODE_LABEL_RECT  0x55b6f0u   /* per mode: pointer to rect record */
#define G_MODE_LABEL_BUF   0x55b7b8u
#define G_MODE_RECT_BUF    0x55c050u
#define G_FRAME_BUFFER     0x55c7f4u   /* 320x200 8-bit frame */
#define G_PALETTE_ENTRIES  0x55c3f0u   /* 256 PALETTEENTRY    */
#define G_MODE_FLAG40      0x55c39cu   /* 1: core keeps PALETTEENTRY palette */
#define G_WAIT_VBLANK      0x556828u
#define G_CFG_DIFFICULTY   0x556abcu
#define G_CFG_SFX_VOLUME   0x46ec08u
#define G_CFG_CD_VOLUME    0x46ec0cu
#define G_CFG_PAN_RANGE    0x46ec10u   /* 20000 */
#define G_CFG_VOL_RANGE    0x46ec14u   /* 10000 */
#define G_CD_PLAYING       0x55c834u
#define SOUNDSET_MENU      0x46ec18u
static const uint32_t k_soundset_level[7] = {0, 0x46ec28u, 0x46ed10u, 0x46ee10u, 0x46ef08u, 0x46f000u, 0x46f0e8u};

#define ASTRO_HAVE_RD32
static inline uint32_t rd32(uint32_t va) { return (uint32_t)MEM_RD(va, 4); }
static inline void wr32(uint32_t va, uint32_t v) { MEM_WR(va, 4, v); }

/* ---- game.c ------------------------------------------------------------------ */
int astro_main(int argc, char **argv);      /* called by each frontend's main() */
void astro_exit(void);                      /* save settings/config and leave    */

#ifdef ASTRO_LOW_MEMORY
/* ---- lowmem.c: the emulated memory of low-memory builds ----------------- */
bool lowmem_map(void);
void lowmem_discard(uint32_t va, uint32_t size);   /* zeroed and given back */
#endif

/* ---- shell.c: the original WinMain flow -------------------------------- */
bool shell_init(const char *assets_dir);
void shell_run(void);
void core_command(uint32_t cmd);
#ifdef RT_DIFF
void codedata_check(void);   /* src/core/codedata.c: its tables against the code image */
#endif
extern int shell_current_level;             /* 1-6 playing, 7 ending, 0 menus */

/* ---- settings.c (the port's own settings) ------------------------------- */
typedef enum { FILTER_SHARP, FILTER_NEAREST, FILTER_SMOOTH } scale_filter;
typedef enum { RES_640X480, RES_320X240 } out_resolution;
typedef enum { ASPECT_4_3, ASPECT_16_10 } gameplay_aspect;
typedef struct {
    scale_filter filter;
    bool fullscreen;
    out_resolution resolution;        /* detail of the picture handed to the frontend */
    gameplay_aspect gameplay_aspect;  /* 16:10 = square gameplay pixels (menus stay 4:3) */
    bool exclusive;                   /* fullscreen: switch the display to the picture's size */
#ifdef ASTRO_RGB565
    int color_depth;                  /* 16, 32, or 0 = as the display has it */
#endif
} port_settings;
extern port_settings settings;
void settings_load(void);
void settings_save(void);

/* ---- config.c ------------------------------------------------------------ */
void config_load(void);
void config_save(void);
const uint8_t *config_image(size_t *size);              /* the fields, for recordings */
void config_set_image(const uint8_t *data, size_t size);

/* ---- replay.c: input recording and playback ----------------------------- */
void replay_init(void);                     /* ASTRO_RECORD / ASTRO_REPLAY        */
void replay_start(int joysticks, const uint8_t *defaults, size_t size);   /* after Config_Load */
bool replay_playing(void);                  /* inputs come from a recording       */
unsigned long replay_end_frame(void);       /* frame the recording ends at, or 0  */
bool replay_ends_with_quit(void);           /* the recorded session quit by itself */
void replay_quit(void);                     /* the game is ending by itself        */
int replay_joystick_count(int live);
int replay_start_level(void);               /* ASTRO_LEVEL or the recording's     */
bool replay_ending(void);                   /* ASTRO_ENDING or the recording's    */
void replay_keys(uint8_t state[256]);
int replay_joystick(int index, int slot, int bits);

/* ---- util.c ------------------------------------------------------------------ */
void astro_log(const char *fmt, ...);
FILE *astro_fopen(const char *utf8_path, const char *mode);   /* UTF-8 paths on Windows too */
void *astro_read_file(const char *path, size_t *size);        /* malloc'd, NULL on error */
const char *astro_pref_dir(void);           /* per-user settings folder, with trailing '/' */
const char *astro_exe_dir(void);            /* executable's folder, trailing separator, or "" */
extern bool astro_no_user_files;            /* headless: never read/write user settings */
bool astro_write_bmp(const char *path, const uint32_t *xrgb, int width, int height);
int astro_strcasecmp(const char *a, const char *b);
uint64_t astro_hash(uint64_t h, const void *data, size_t size);  /* FNV-1a 64 */

/* ---- png.c --------------------------------------------------------------------- */
uint32_t *png_decode_xrgb(const void *data, size_t size, int *width, int *height);  /* malloc'd */

/* ---- assets.c ------------------------------------------------------------ */
void *assets_read(const char *rel, size_t *size);          /* malloc'd, NULL on error */
FILE *assets_open(const char *rel);
bool assets_load_to_mem(const char *rel, uint32_t va, uint32_t *size_out);
bool assets_load_image(const char *rel, uint32_t va);      /* 640x480 -> XRGB8888 */
void assets_set_dir(const char *dir);
const char *assets_dir(void);

/* ---- video.c (common part of presentation) ------------------------------- */
void video_present_primary(void);           /* show the 640x480 primary surface */
void video_present_game(uint32_t frame_va); /* show the 320x200 frame           */
unsigned long video_frame_count(void);      /* frames presented so far          */
bool video_is_game(void);                   /* last picture was a gameplay frame */
/* Output resolution (settings.resolution): the picture the frontend gets is
 * at most this big (640x480: 640x480 menus, 320x200 gameplay frames). */
void video_output_size(int *w, int *h);
/* Default window size for the output resolution, within the desktop size
 * (0 = unknown). */
void video_window_size(int desktop_w, int desktop_h, int *w, int *h);
/* Shape the frontend shows the last picture in: 4:3, or 16:10 for gameplay
 * frames with gameplay_aspect = 16:10. */
void video_picture_aspect(int *num, int *den);
/* exclusive = 1: display mode wanted for menus / gameplay (640x400 for
 * 16:10 gameplay at 640x480 output, as in the original's mode list). */
void video_exclusive_size(bool game, int *w, int *h);

/* ---- audio.c ------------------------------------------------------------- */
#ifndef MIX_RATE                            /* ASTRO_MIX_RATE, only with ASTRO_NO_FLOAT */
#define MIX_RATE 44100
#endif
bool audio_init(void);
void audio_shutdown(void);
void audio_mix(mix_sample *out, int frames);    /* the frontend's audio callback calls this */
void audio_load_set(uint32_t list_va, bool load);   /* Sound_LoadSet / Sound_FreeSet */
void audio_stop_set(uint32_t list_va);              /* Sound_StopSet */
void audio_play(int id, unsigned flags, int pan, int volume);
void audio_stop(int id);
void audio_set_volumes(unsigned sfx, unsigned cd);  /* auxSetVolume levels 0..0xffff */
bool cd_play_track(int track);
void cd_stop(void);
void cd_pause(void);
void cd_resume(void);

/* ---- callbacks.c ---------------------------------------------------------- */
extern unsigned long sound_play_count[256];  /* Sound_Play calls per sound id */

/* ---- input.c (common part of input) ------------------------------------------- */
void input_fill_keystate(void);                /* Input_PollKeyboard */
void input_poll_joystick(int index, int slot); /* Input_PollJoystick */
uint8_t input_dik_from_usb(int usb_scancode);  /* SDL2/SDL3 scancode -> DIK */
extern void (*input_fuzz_next)(void);           /* the fuzz check's per-read hook (NULL: none) */
extern const uint8_t *input_fuzz_keys;         /* the fuzz check's keys, OR'ed in (NULL: none) */
const char *input_key_script(void);            /* ASTRO_KEYS_FILE contents or ASTRO_KEYS */
