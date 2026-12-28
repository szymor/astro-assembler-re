/*
 * Headless frontend: no window, no audio device, no frame pacing. Runs the game
 * as fast as possible and prints hashes of everything it would have shown and
 * played, for automated regression tests and cross-platform comparisons.
 *
 *   ASTRO_FRAMES=<n>       stop after n presented frames (default 3600 = 1 min)
 *   ASTRO_HASH_EVERY=<n>   also print the running hashes every n frames
 *   ASTRO_KEYS=...         scripted input (see input.c)
 *   ASTRO_REPLAY=<file>    recorded input (see replay.c); without ASTRO_FRAMES
 *                          the run stops where the recording ends, or, if
 *                          the recorded session quit, where the game quits
 *                          (at most 10 s after the recorded end)
 *   ASTRO_JOY=...          scripted joysticks, a testing aid like ASTRO_KEYS:
 *                          "frame:index:control[:frames],..." holds `control`
 *                          (a, b, left, right, up, down) of joystick `index`
 *                          (0 or 1) from presented frame `frame` for `frames`
 *                          frames (default 10); the joysticks up to the
 *                          highest index named are present from the start
 *
 * The game never reads or writes the user's settings here, so runs depend only
 * on the assets and the input script. Audio is mixed for exactly 1/60 s per
 * frame and hashed after quantising to 16 bits.
 */
#include <stdlib.h>
#include <string.h>

#include "../astro.h"

static uint64_t g_video_hash, g_audio_hash;
static unsigned long g_limit = 3600, g_every;
static plat_mix_fn g_mix;

const char *plat_device_name(void) { return "HEADLESS"; }

static void report(const char *what)
{
    printf("%s frames=%lu video=%016llx audio=%016llx\n", what, video_frame_count(),
           (unsigned long long)g_video_hash, (unsigned long long)g_audio_hash);
    fflush(stdout);
}

bool plat_init(const char *title)
{
    const char *n = getenv("ASTRO_FRAMES"), *e = getenv("ASTRO_HASH_EVERY");
    if (n) g_limit = strtoul(n, NULL, 10);
    else if (getenv("ASTRO_FUZZ")) g_limit = ~0ul;   /* (the menus' frame loops present frames: no limit) */
    else if (replay_end_frame()) g_limit = replay_end_frame() + (replay_ends_with_quit() ? 600 : 0);
    if (e) g_every = strtoul(e, NULL, 10);
    return true;
}

/* The game quit by itself (menu) before the frame limit. */
void plat_shutdown(void) { report("headless"); }
void plat_error(const char *message) { astro_log("%s", message); }

static void show(const void *pixels, int w, int h, size_t size)
{
    uint32_t dims[2] = {(uint32_t)w, (uint32_t)h};
    g_video_hash = astro_hash(g_video_hash, dims, sizeof dims);
    g_video_hash = astro_hash(g_video_hash, pixels, (size_t)w * (size_t)h * size);
    unsigned long frames = video_frame_count();
    if (g_every && frames % g_every == 0) report("at");
    if (frames >= g_limit) {
        report("headless");
        exit(0);
    }
}

void plat_present(const uint32_t *xrgb, int w, int h) { show(xrgb, w, h, 4); }

#ifdef ASTRO_RGB565
/* A 320x240 16-bit screen, unless ASTRO_COLOR_DEPTH=32. */
static uint16_t g_screen[320 * 240];
uint16_t *plat_screen_565(int width, int height, int *pitch)
{
    if (settings.color_depth == 32 || width != 320 || height != 240) return NULL;
    *pitch = width;
    return g_screen;
}
void plat_show_565(void) { show(g_screen, 320, 240, 2); }
#endif

void plat_wait_frame(void)
{
    if (!g_mix) return;
#ifdef ASTRO_NO_FLOAT
    int16_t q[2 * (MIX_RATE / 60)];
    g_mix(q, MIX_RATE / 60);
#else
    static float buf[2 * (MIX_RATE / 60)];
    int16_t q[2 * (MIX_RATE / 60)];
    g_mix(buf, MIX_RATE / 60);
    for (int i = 0; i < 2 * (MIX_RATE / 60); i++) q[i] = (int16_t)(buf[i] * 32767.0f);
#endif
    g_audio_hash = astro_hash(g_audio_hash, q, sizeof q);
}

void plat_pump(void) {}
bool plat_quit_requested(void) { return false; }
bool plat_focused(void) { return true; }
void plat_wait_focus(void) {}

void plat_keys(uint8_t dik[256]) { (void)dik; }
typedef struct { unsigned long at, end; int index, bit; } joy_event;

static joy_event *g_joy;
static size_t g_joy_count;
static int g_joysticks;

/* Parses ASTRO_JOY once; bits as Input_PollJoystick packs them (input.c). */
static void joy_parse(void)
{
    static bool parsed;
    if (parsed) return;
    parsed = true;
    static const char *const k_names[] = {"right", "left", "up", "down", "a", "b"};
    const char *p = getenv("ASTRO_JOY");
    while (p && *p) {
        char *end;
        unsigned long at = strtoul(p, &end, 10), dur = 10;
        int index = -1, bit = -1;
        if (*end == ':') index = (int)strtol(end + 1, &end, 10);
        if (*end == ':') {
            const char *name = ++end;
            while (*end >= 'a' && *end <= 'z') end++;
            for (int i = 0; i < 6; i++)
                if (strlen(k_names[i]) == (size_t)(end - name) && !strncmp(name, k_names[i], (size_t)(end - name))) bit = i;
        }
        if (*end == ':') dur = strtoul(end + 1, &end, 10);
        if (end == p || index < 0 || index > 1 || bit < 0) {
            astro_log("ASTRO_JOY: bad entry at \"%.20s\"", p);
            break;
        }
        joy_event *n = realloc(g_joy, (g_joy_count + 1) * sizeof *n);
        if (!n) break;
        g_joy = n;
        g_joy[g_joy_count++] = (joy_event){at, at + dur, index, bit};
        if (index + 1 > g_joysticks) g_joysticks = index + 1;
        p = *end == ',' ? end + 1 : end;
    }
}

int plat_joystick_count(void) { joy_parse(); return g_joysticks; }

bool plat_joystick(int index, int *ax, int *ay, int *dx, int *dy, bool *b0, bool *b1)
{
    joy_parse();
    if (index >= g_joysticks) return false;
    const unsigned long now = video_frame_count();
    int bits = 0;
    for (size_t i = 0; i < g_joy_count; i++)
        if (g_joy[i].index == index && now >= g_joy[i].at && now < g_joy[i].end) bits |= 1 << g_joy[i].bit;
    *ax = *ay = 0;
    *dx = (bits & 1) ? 1 : (bits & 2) ? -1 : 0;
    *dy = (bits & 8) ? 1 : (bits & 4) ? -1 : 0;
    *b0 = bits & 16;
    *b1 = bits & 32;
    return true;
}

bool plat_audio_open(int rate, plat_mix_fn mix) { g_mix = mix; return true; }
void plat_audio_close(void) { g_mix = NULL; }
void plat_audio_lock(void) {}
void plat_audio_unlock(void) {}

int main(int argc, char **argv)
{
    astro_no_user_files = true;
    return astro_main(argc, argv);
}
