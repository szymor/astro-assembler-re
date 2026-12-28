/*
 * The mixer of builds without floating point (ASTRO_NO_FLOAT), included by
 * audio.c in place of the usual one: the same voices, gains and limiter in
 * whole numbers, giving 16-bit samples.
 *
 * Units: samples are 16-bit values in 32-bit sums, gains are 1.15 fixed point
 * (32768 = 1), the limiter's gain 2.30.
 */
#define GAIN_ONE   (1 << 15)
#define LIM_ONE    (1 << 30)
#define LIM_THRESHOLD 29491                        /* 0.9 of full scale */
#define LIM_LOOKAHEAD (64 * MIX_RATE / 44100)      /* 1.45 ms */
#if MIX_RATE == 44100                              /* 1 - exp(-1 / (0.2 s * rate)) */
#define LIM_RELEASE 121733
#elif MIX_RATE == 22050
#define LIM_RELEASE 243451
#else
#error "ASTRO_NO_FLOAT: the mix rate must be 44100 or 22050"
#endif
#define CHUNK 256

static int32_t g_sfx_gain = GAIN_ONE, g_music_gain = GAIN_ONE;
static uint16_t g_db_gain[10001];                  /* by hundredths of dB below full volume */

/* Filled once at the start, so that no sound needs a power function later. */
static void gains_init(void)
{
    for (int i = 0; i <= 10000; i++) g_db_gain[i] = (uint16_t)(powf(10.0f, (float)-i / 2000.0f) * 32768.0f + 0.5f);
}

static int32_t db100_to_gain(int db100)
{
    return db100 >= 0 ? GAIN_ONE : db100 < -10000 ? 0 : g_db_gain[-db100];
}

static int32_t volume_gain(unsigned level) { return (int32_t)((level & 0xffff) * 32768u / 65535u); }

static int32_t g_lim_gain = LIM_ONE;
static int32_t g_lim_buf[2 * LIM_LOOKAHEAD];       /* delayed samples (stereo) */
static int32_t g_lim_req[LIM_LOOKAHEAD];           /* gain each delayed frame needs; 0 = LIM_ONE */
static int g_lim_pos;                              /* oldest frame = next output */
static int g_lim_loud;                             /* how many of g_lim_req are below LIM_ONE */

static int16_t clamp16(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
static int32_t magnitude(int32_t v) { return v < 0 ? -v : v; }

static void limit(const int32_t *in, int16_t *out, int frames)
{
    if (!g_lim_loud && g_lim_gain == LIM_ONE) {    /* nothing to do: only the delay */
        int i = 0;
        while (i < 2 * frames && magnitude(in[i]) <= LIM_THRESHOLD) i++;
        if (i == 2 * frames) {
            for (i = 0; i < frames; i++) {
                int32_t *d = &g_lim_buf[2 * g_lim_pos];
                out[2 * i] = (int16_t)d[0];
                out[2 * i + 1] = (int16_t)d[1];
                d[0] = in[2 * i];
                d[1] = in[2 * i + 1];
                if (++g_lim_pos == LIM_LOOKAHEAD) g_lim_pos = 0;
            }
            return;
        }
    }
    for (int i = 0; i < frames; i++) {
        int32_t *d = &g_lim_buf[2 * g_lim_pos];
        const int32_t l = d[0], r = d[1];
        const int32_t ml = magnitude(in[2 * i]), mr = magnitude(in[2 * i + 1]), peak = ml > mr ? ml : mr;
        const int32_t req_out = g_lim_req[g_lim_pos] ? g_lim_req[g_lim_pos] : LIM_ONE;
        const int32_t req_in = peak > LIM_THRESHOLD ? (int32_t)(((int64_t)LIM_THRESHOLD << 30) / peak) : LIM_ONE;
        d[0] = in[2 * i];
        d[1] = in[2 * i + 1];
        g_lim_req[g_lim_pos] = req_in;
        g_lim_loud += (req_in < LIM_ONE) - (req_out < LIM_ONE);
        if (++g_lim_pos == LIM_LOOKAHEAD) g_lim_pos = 0;

        int32_t need = req_out;                    /* the lowest gain needed within the look-ahead */
        int dist = 0;
        if (g_lim_loud) {
            for (int k = 0, p = g_lim_pos; k < LIM_LOOKAHEAD; k++) {
                const int32_t q = g_lim_req[p];
                if (q && q < need) { need = q; dist = k + 1; }
                if (++p == LIM_LOOKAHEAD) p = 0;
            }
        }
        if (need < g_lim_gain) {
            g_lim_gain -= (g_lim_gain - need) / (dist + 1);
        } else {
            const int32_t step = (int32_t)(((int64_t)(need - g_lim_gain) * LIM_RELEASE) >> 30);
            g_lim_gain = step ? g_lim_gain + step : need;
        }
        if (g_lim_gain > req_out) g_lim_gain = req_out;
        out[2 * i] = clamp16((int32_t)(((int64_t)l * g_lim_gain) >> 30));
        out[2 * i + 1] = clamp16((int32_t)(((int64_t)r * g_lim_gain) >> 30));
    }
}

/* Adds the music; a 44.1 kHz track at a 22.05 kHz mix gives the mean of two frames. */
static void mix_music(int32_t *sum, int frames)
{
    music_t *m = &g_music;
    while (frames > 0 && music_ready(m)) {
        const int step = m->dec->sampleRate >= 2 * MIX_RATE ? 2 : 1;
        const int16_t *p = &m->buf[2 * m->buf_pos];
        int n = (m->buf_frames - m->buf_pos) / step;
        if (n > frames) n = frames;
        for (int i = 0; i < n; i++, p += 2 * step, sum += 2) {
            const int32_t l = step == 2 ? (p[0] + p[2]) >> 1 : p[0], r = step == 2 ? (p[1] + p[3]) >> 1 : p[1];
            sum[0] += (l * g_music_gain) >> 15;
            sum[1] += (r * g_music_gain) >> 15;
        }
        int used = n * step;
        if (!n) used = m->buf_frames - m->buf_pos;  /* a single frame left over at a track's end */
        m->buf_pos += used;
        m->track_pos += (uint64_t)used;
        frames -= n;
    }
}

void audio_mix(mix_sample *out, int frames)
{
    static int32_t sum[2 * CHUNK];
    for (; frames > 0; frames -= CHUNK, out += 2 * CHUNK) {
        const int n = frames > CHUNK ? CHUNK : frames;
        memset(sum, 0, sizeof sum);
        for (int s = 0; s < g_sound_count; s++) {
            const sound_t *snd = &g_sounds[s];
            if (!snd->loaded || !snd->pcm) continue;
            for (int k = 0; k < snd->voices; k++) {
                voice_t *v = &g_sounds[s].v[k];
                if (!v->playing) continue;
                const int32_t g = (db100_to_gain(v->volume) * g_sfx_gain) >> 15;
                const int32_t gl = v->pan > 0 ? (g * db100_to_gain(-v->pan)) >> 15 : g;
                const int32_t gr = v->pan < 0 ? (g * db100_to_gain(v->pan)) >> 15 : g;
                for (int i = 0; i < n; i++) {
                    const int32_t x = sample16_at(snd, v->pos);
                    sum[2 * i] += (x * gl) >> 15;
                    sum[2 * i + 1] += (x * gr) >> 15;
                    if (++v->pos >= snd->frames) {
                        v->pos = 0;
                        if (!v->loop) { v->playing = false; break; }
                    }
                }
            }
        }
        mix_music(sum, n);
        limit(sum, out, n);
    }
}
