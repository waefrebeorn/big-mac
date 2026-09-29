/* wbus_ytpmv_audio.c — assemble a YTPMV audio track from the sample library.
 *
 * NOT to be confused with src/wb_ytpmv_audio.c, which is an older R150b module
 * (LUFS normalisation, crossfades, declicker, phoneme bank). Both are in
 * CORE_SRCS and both link; they share no symbols. This file owns the
 * wb_yta_* entry points declared in include/wbus/wbus_ytpmv_audio.h.
 *
 * See wbus_ytpmv_audio.h for why. Short version: the video half works, the
 * library is indexed, and every audio piece existed but nothing joined them to
 * a timeline. This is that join.
 *
 * Flow per event:
 *   1. wb_slib_find() resolves a clip for (character, pitch). An exact pitch
 *      match is preferred; a miss falls back to the character and is COUNTED,
 *      because a silent substitution is worse than a reported one.
 *   2. wb_ytpmv_bank_load_sample() decodes the OGG to float PCM via ffmpeg.
 *      One decode per distinct file, cached: a 20k-sample library re-decoded
 *      per event would dominate the render.
 *   3. The samples are placed at start_sec, resampled if the clip's rate
 *      differs, and accumulated with the event's gain.
 *   4. The mix is peak-limited and written as 16-bit PCM WAV for the muxer.
 *
 * Peak limiting is the one piece of processing here, and it is there for a
 * specific reason: N overlapping clips sum, and a dozen simultaneous voices
 * each at 0.9 peak reach 10.8, which clips to a distorted mess in pcm16. One
 * pass of lookahead-free peak normalisation over the finished mix is enough —
 * the mix is short and the alternative is unusable output.
 */

#include "wbus/wbus_ytpmv_audio.h"
#include "wbus/wbus_samplelib.h"
#include "wbus/wbus_toolpath.h"
#include "wbus/wbus_compositor.h"
#include "wbus/wbus.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ---- decode cache ------------------------------------------------------
 * A render of N events usually repeats characters, and often the same file
 * (a 2-second loop under four notes). Decoding is the expensive step, so
 * cache by path. Linear scan: the working set is tens of entries, and a hash
 * would be more code than the problem deserves. */
#define CACHE_MAX 64

typedef struct {
    char  path[1024];
    float *data;
    int    frames;
    int    rate;
} cached_clip;

static cached_clip g_cache[CACHE_MAX];
static int g_cache_n = 0;

static const cached_clip *cache_get(const char *path) {
    for (int i = 0; i < g_cache_n; i++)
        if (strcmp(g_cache[i].path, path) == 0) return &g_cache[i];
    return NULL;
}

static void cache_clear(void) {
    for (int i = 0; i < g_cache_n; i++) free(g_cache[i].data);
    g_cache_n = 0;
}

/* Decode via the bank (which shells out to ffmpeg) and take ownership of the
 * samples. Returns 0 on success. */
static int cache_load(const char *path, int want_rate) {
    if (g_cache_n >= CACHE_MAX) return -1;

    wb_ytpmv_bank bank;
    wb_ytpmv_bank_init(&bank);
    /* Add with a neutral pitch: the filename's _midiNN already told us what we
     * want, and bank_add_midi keeps the note honest. 60 is arbitrary here and
     * does not affect the decoded audio. */
    if (wb_ytpmv_bank_add_midi(&bank, path, 0.0f, 0.0f, 60) < 0) return -1;
    if (wb_ytpmv_bank_load_sample(&bank, 0, wb_tool_path("ffmpeg")) != 0) return -1;

    wb_ytpmv_sample *s = &bank.samples[0];
    if (!s->audio_data || s->audio_frames <= 0) return -1;

    cached_clip *c = &g_cache[g_cache_n];
    snprintf(c->path, sizeof c->path, "%s", path);
    c->frames = s->audio_frames;
    c->rate   = bank.sample_rate > 0 ? (int)bank.sample_rate : want_rate;
    c->data   = (float *)malloc((size_t)c->frames * sizeof(float));
    if (!c->data) return -1;
    memcpy(c->data, s->audio_data, (size_t)c->frames * sizeof(float));
    g_cache_n++;
    return 0;
}

void wb_yta_analyze(const float *buf, int frames, int channels,
                    float *out_peak, float *out_rms) {
    double sum = 0.0, peak = 0.0;
    long n = (long)frames * (channels > 0 ? channels : 1);
    for (long i = 0; i < n; i++) {
        double v = buf[i];
        sum += v * v;
        if (fabs(v) > peak) peak = fabs(v);
    }
    if (out_peak) *out_peak = (float)peak;
    if (out_rms)  *out_rms  = n > 0 ? (float)sqrt(sum / (double)n) : 0.0f;
}

int wb_yta_build(const char *out_wav_path, const wb_yta_event *events, int n_events,
                 int sample_rate, int max_out_frames, wb_yta_stats *out_stats) {
    wb_yta_stats st;
    memset(&st, 0, sizeof st);
    if (out_stats) *out_stats = st;

    if (!out_wav_path || !events || n_events <= 0) return -1;
    if (sample_rate <= 0) sample_rate = 44100;
    if (max_out_frames <= 0) max_out_frames = WB_YTA_MAX_AUDIO;
    if (n_events > WB_YTA_MAX_EVENTS) n_events = WB_YTA_MAX_EVENTS;
    st.events = n_events;

    /* One bank reused across events, so the decode path is warm. */
    wb_ytpmv_bank bank;
    wb_ytpmv_bank_init(&bank);
    cache_clear();

    float *mix = (float *)calloc((size_t)max_out_frames, sizeof(float));
    if (!mix) return -1;

    for (int i = 0; i < n_events; i++) {
        const wb_yta_event *ev = &events[i];
        if (!ev->character[0]) continue;

        /* Resolve: exact pitch first, then the character. */
        const wb_slib_entry *hit = NULL;
        int exact = 0;
        if (ev->midi_note > 0) {
            hit = wb_slib_find(WB_SLIB_AUDIO, ev->character, ev->midi_note, 0);
            if (hit && hit->midi == ev->midi_note) exact = 1;
        }
        /* Fall back to ANY clip of this character. Note the check: a NULL
         * `hit` here means the CHARACTER is absent, and wb_slib_find's
         * internal fallback only relaxes the PITCH, never the character — so
         * an unknown character must still come back NULL. Verify rather than
         * assume, because a renderer that silently plays the wrong character
         * is worse than one that drops the event and says so. */
        if (!hit) hit = wb_slib_find(WB_SLIB_AUDIO, ev->character, 0, 0);
        if (!hit) { st.missing++; continue; }
        if (exact) st.exact_pitch++;
        else {
            st.substituted++;
            if (ev->midi_note > 0 && hit->midi > 0)
                st.shifted_semitones += abs(hit->midi - ev->midi_note);
        }

        /* Decode (cached by path). */
        const cached_clip *c = cache_get(hit->path);
        if (!c) {
            if (cache_load(hit->path, sample_rate) != 0) { st.missing++; continue; }
            c = &g_cache[g_cache_n - 1];
        }
        if (!c->data || c->frames <= 0) { st.missing++; continue; }

        /* Place it. */
        int start = (int)(ev->start_sec * sample_rate);
        if (start < 0) start = 0;
        if (start >= max_out_frames) continue;          /* past the buffer */
        int want = ev->dur_sec > 0.0f ? (int)(ev->dur_sec * sample_rate) : c->frames;
        if (want > c->frames) want = c->frames;         /* never invent samples */
        if (want <= 0) want = c->frames;
        if (start + want > max_out_frames) want = max_out_frames - start;
        if (want <= 0) continue;

        /* Resample if the clip's rate differs from the track's. */
        float gain = ev->gain > 0.0f ? ev->gain : 1.0f;
        if (c->rate == sample_rate) {
            for (int k = 0; k < want; k++) mix[start + k] += c->data[k] * gain;
        } else {
            double step = (double)c->rate / (double)sample_rate;
            for (int k = 0; k < want; k++) {
                int si = (int)(k * step);
                if (si >= c->frames) break;
                mix[start + k] += c->data[si] * gain;
            }
        }
        st.placed++;
    }

    /* How much of the buffer did we actually use? */
    int used = 0;
    for (int i = max_out_frames - 1; i >= 0; i--) {
        if (mix[i] != 0.0f) { used = i + 1; break; }
    }
    if (used <= 0) {
        /* Publish the stats on the failure path too. A caller that gets -1
         * needs to know WHY: "no library", "character absent" and "buffer too
         * small" are different problems, and returning a zeroed struct makes
         * all three look identical. */
        if (out_stats) *out_stats = st;
        free(mix);
        cache_clear();
        return -1;
    }
    st.total_frames = used;

    /* Peak limit. Overlapping clips sum, and pcm16 clips hard. */
    float peak = 0.0f, rms = 0.0f;
    wb_yta_analyze(mix, used, 1, &peak, &rms);
    st.peak = peak;
    st.rms  = rms;
    if (peak > 1.0f) {
        float g = 0.98f / peak;      /* a touch of headroom, not full-scale */
        for (int i = 0; i < used; i++) mix[i] *= g;
    }

    int rc = wb_wav_write_pcm16(out_wav_path, (const wb_sample *)mix,
                                (uint32_t)used, 1, (uint32_t)sample_rate);
    free(mix);
    cache_clear();
    if (out_stats) *out_stats = st;
    return rc == 0 ? 0 : -1;
}
