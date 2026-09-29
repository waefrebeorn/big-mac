/* test_ytpmv_tempo.c — R175 gate: the tempo is real.
 *
 * Two defects this cycle, both found by reading rather than by testing, which
 * is why they need tests that would have caught them:
 *
 *  1. wb_ytpmv_detect_beats() averaged EVERY inter-onset interval to get a
 *     tempo. A hi-hat and the kick beside it are 20 ms apart, so the mean sat
 *     between the eighth-notes: 73 "beats" and 202.2 bpm for a 120 BPM loop.
 *     It now takes tempo and times from the verified grid.
 *
 *  2. mk_ytpmv's --auto-bpm flag was advertised in --help and did NOTHING. It
 *     formatted two ffmpeg commands, ran one into a temp file it never read,
 *     never ran the other, and never assigned `bpm` - while printing
 *     "using beat detection (fallback to 120)". Every run that asked for
 *     detection got 120 and believed it had asked.
 *
 * A defect that only shows up in a flag's behaviour is exactly what a test
 * that only checks return values misses. So the checks here are on REPORTED
 * values: what tempo comes out, and what happens when there is no tempo.
 *
 * Self-provisioning: builds its own click tracks and noise. No assets, no
 * sibling gate's fixtures.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "wbus/wbus_beatgrid.h"
#include "wbus/wbus_compositor.h"
#include "wbus/wbus_toolpath.h"

static int checks = 0, failures = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)

static float *load_mono(const char *path, int *n) {
    char cmd[2048];
    snprintf(cmd, sizeof cmd,
             "%s -v error -i \"%s\" -f f32le -ac 1 -ar 44100 - 2>/dev/null",
             wb_tool_path("ffmpeg"), path);
    FILE *f = popen(cmd, "r");
    if (!f) return NULL;
    size_t cap = 1 << 20;
    float *buf = (float *)malloc(cap);
    if (!buf) { pclose(f); return NULL; }
    size_t got = 0;
    for (;;) {
        if (got + 4096 > cap / sizeof(float)) {
            float *nb = (float *)realloc(buf, cap * 2);
            if (!nb) break;
            buf = nb; cap *= 2;
        }
        size_t r = fread((char *)buf + got, 1, 4096, f);
        if (r == 0) break;
        got += r;
    }
    pclose(f);
    *n = (int)(got / sizeof(float));
    if (*n <= 0) { free(buf); return NULL; }
    return buf;
}

/* A click train with hi-hats at the eighth notes - the exact structure that
 * made the mean-interval tempo read 202 instead of 120. */
static int make_groove_wav(const char *path, double bpm, double seconds) {
    const int SR = 44100;
    int n = (int)(seconds * SR);
    float *buf = (float *)calloc((size_t)n, sizeof(float));
    if (!buf) return -1;
    double ibi = 60.0 / bpm;
    /* a kick every beat, a hat on every eighth, decaying transients */
    for (double t = 0.0; t < seconds; t += ibi) {
        for (int k = 0; k < 2; k++) {
            double tt = t + k * ibi * 0.5;
            int s0 = (int)(tt * SR);
            int L = SR / (k ? 200 : 100);     /* hat shorter than kick */
            float amp = k ? 0.45f : 0.95f;
            for (int i = 0; i < L && s0 + i < n; i++)
                buf[s0 + i] += (float)(exp(-i / (L * 0.28)) * amp);
        }
    }
    FILE *f = fopen(path, "wb");
    if (!f) { free(buf); return -1; }
    /* Header bytes copied from the writer in test_ytpmv_beatmap.c, which is
     * known good. (An earlier note here blamed an unsigned-long length; that
     * was wrong - the header was fine and the SAMPLES were silent. One wrong
     * diagnosis written into a comment is worth correcting rather than
     * leaving, because the next reader inherits it.) */
    unsigned long dlen = (unsigned long)n * 2;
    unsigned rate = SR, ch = 1, bits = 16, ba = SR * ch * bits / 8;
    fwrite("RIFF", 1, 4, f); fwrite(&(unsigned){36 + dlen}, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&(unsigned){16}, 4, 1, f); fwrite(&(unsigned short){1}, 2, 1, f);
    fwrite(&(unsigned short){ch}, 2, 1, f); fwrite(&rate, 4, 1, f);
    fwrite(&ba, 4, 1, f); fwrite(&(unsigned short){ch * bits / 8}, 2, 1, f);
    fwrite(&(unsigned short){bits}, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&(unsigned){dlen}, 4, 1, f);
    /* Clamp in FLOAT, then scale. The first version cast to short FIRST:
     *   short v = (short)(clamp(buf[i]));  short s = v * 32767;
     * Every sample in an exponential decay is below 1.0, so (short) truncated
     * every one of them to 0 and the file was eight seconds of SILENCE - the
     * same length, the same header, peak 0.0000. The detector correctly
     * refused it (verdict NONE) and the gate reported four failures that had
     * nothing to do with the code under test.
     *
     * A silent fixture is the most expensive kind of broken fixture: it looks
     * exactly like a broken fix. CHECK THE PEAK before believing a "no tempo"
     * result. */
    for (int i = 0; i < n; i++) {
        float c = buf[i] > 1.0f ? 1.0f : (buf[i] < -1.0f ? -1.0f : buf[i]);
        short s = (short)(c * 32767.0f);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
    free(buf);
    return 0;
}

int main(void) {
    printf("=== tempo gate (R175) ===\n\n");

    const char *W = "/tmp/wbtempo_120.wav";
    const int SR = 44100;

    /* ---- 1. detect_beats reports a TEMPO, not an onset rate ---- */
    printf("  -- detect_beats on a 120 BPM groove with eighth-note hats --\n");
    CHECK(make_groove_wav(W, 120.0, 8.0) == 0, "built a 120 BPM groove (kick + hats)");
    int n = 0;
    float *m = load_mono(W, &n);
    CHECK(m != NULL, "loaded the groove");
    if (!m) { printf("\n%d checks, %d failures\n", checks + 1, failures + 1); return 1; }

    wb_beat_map *map = wb_beat_map_create(4096);
    CHECK(map != NULL, "beat map allocated");
    int nb = wb_ytpmv_detect_beats(m, n, 1, (float)SR, 0.3f, map);
    printf("     n_beats=%d bpm=%.2f\n", nb, map->bpm);
    /* 8 s at 120 BPM is 16 beats. The old code reported 73. */
    CHECK(nb >= 14 && nb <= 18,
          "beat COUNT is 16 +/- 2, not the 73 onsets the old code found");
    CHECK(fabsf(map->bpm - 120.0f) < 3.0f,
          "the reported TEMPO is 120, not the 202 the mean-interval gave");

    /* and the times must be evenly spaced, which onsets were not */
    if (nb >= 3) {
        double sum = 0; int c = 0, lim = nb < 200 ? nb : 200;
        double mn = 1e9, mx = -1e9;
        for (int i = 1; i < lim; i++) {
            double d = map->beat_times[i] - map->beat_times[i - 1];
            sum += d; c++;
            if (d < mn) mn = d;
            if (d > mx) mx = d;
        }
        printf("     IBI mean %.4f s, spread %.4f..%.4f\n", sum / c, mn, mx);
        CHECK(fabs((sum / c) - 0.5) < 0.03, "mean interval is 0.5 s (120 BPM)");
        CHECK(mx - mn < 0.06, "intervals are UNIFORM - onsets were not");
    }

    /* ---- 2. the same tempo for a different one ---- */
    printf("\n  -- the tempo follows the audio (100 BPM) --\n");
    const char *W2 = "/tmp/wbtempo_100.wav";
    CHECK(make_groove_wav(W2, 100.0, 8.0) == 0, "built a 100 BPM groove");
    free(m);
    m = load_mono(W2, &n);
    wb_beat_map *map2 = wb_beat_map_create(4096);
    int nb2 = wb_ytpmv_detect_beats(m, n, 1, (float)SR, 0.3f, map2);
    printf("     n_beats=%d bpm=%.2f\n", nb2, map2->bpm);
    CHECK(fabsf(map2->bpm - 100.0f) < 3.0f, "reports 100 BPM, not a constant 120");
    CHECK(nb2 >= 12 && nb2 <= 15, "8 s at 100 BPM is ~13 beats");
    wb_beat_map_free(map2);

    /* ---- 3. no pulse means NO tempo, not a confident guess ---- */
    printf("\n  -- noise has no tempo, and must not be given one --\n");
    {
        int nn = SR * 6;
        unsigned seed = 99991u;
        float *noise = (float *)malloc((size_t)nn * sizeof(float));
        for (int i = 0; i < nn; i++) {
            seed = seed * 1103515245u + 12345u;
            noise[i] = ((float)((seed >> 16) & 0x7fff) / 16384.0f - 1.0f) * 0.4f;
        }
        wb_beat_map *nm = wb_beat_map_create(4096);
        int nn2 = wb_ytpmv_detect_beats(noise, nn, 1, (float)SR, 0.3f, nm);
        printf("     n_beats=%d bpm=%.2f\n", nn2, nm->bpm);
        /* The contract: when the grid refuses, bpm is 0.0, not a number the
         * caller will quantise a whole video to. */
        CHECK(nm->bpm == 0.0f,
              "noise yields bpm == 0.0, not a fabricated tempo");
        wb_beat_map_free(nm);
        free(noise);
    }

    /* ---- 4. argument safety on the changed function ---- */
    printf("\n  -- argument safety --\n");
    {
        wb_beat_map *g = wb_beat_map_create(16);
        CHECK(wb_ytpmv_detect_beats(NULL, 0, 1, 44100.0f, 0.3f, g) == 0,
              "NULL audio returns 0 beats, not a crash");
        float d = 0.0f;
        CHECK(wb_ytpmv_detect_beats(&d, 1, 1, 44100.0f, 0.3f, g) == 0,
              "a 1-sample buffer is handled");
        CHECK(g->bpm == 0.0f, "a too-short buffer leaves bpm at 0, not garbage");
        wb_beat_map_free(g);
    }

    wb_beat_map_free(map);
    free(m);
    remove(W); remove(W2);
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
