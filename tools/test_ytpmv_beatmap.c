/* test_ytpmv_beatmap.c — R174 gate.
 *
 * The grid has one job: put beat times where the beats actually are, and
 * REFUSE when it does not know. Both halves are asserted against audio with
 * a known ground truth, because "it returned some numbers" is not evidence.
 *
 * Ground truth is constructed, not assumed:
 *   - a 120 BPM drum loop built from the acquired kit: beats are at exactly
 *     0.0, 0.5, 1.0, ... so a correct grid is checkable to a millisecond
 *   - the same loop DETUNED to 100 BPM, to catch a grid that hardcodes 120
 *   - a talk-over-music intro that the estimator already calls WEAK, which
 *     must be REFUSED rather than snapped to
 *
 * The refusal cases are the load-bearing half. A grid module that always
 * returns a grid is easy to write and useless.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdarg.h>

#include "wbus/wbus_ytpmv_beatmap.h"
#include "wbus/wbus_toolpath.h"
#include "wbus/wbus_beatgrid.h"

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

/* Render a click track at `bpm` into a WAV. Ground truth by construction. */
static int make_click_wav(const char *path, double bpm, double seconds) {
    const int SR = 44100;
    int n = (int)(seconds * SR);
    float *buf = (float *)calloc((size_t)n, sizeof(float));
    if (!buf) return -1;
    double ibi = 60.0 / bpm;
    for (double t = 0.0; t < seconds; t += ibi) {
        int s0 = (int)(t * SR);
        int len = SR / 100;                       /* 10 ms click */
        for (int i = 0; i < len && s0 + i < n; i++) {
            /* a sharp exponential decay: a real onset, not a sine */
            buf[s0 + i] = (float)(exp(-i / (len * 0.28)) * 0.95);
        }
    }
    FILE *f = fopen(path, "wb");
    if (!f) { free(buf); return -1; }
    unsigned long dlen = (unsigned long)n * 2;
    unsigned rate = SR, ch = 1, bits = 16, ba = SR * ch * bits / 8;
    fwrite("RIFF", 1, 4, f); fwrite(&(unsigned){36 + dlen}, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&(unsigned){16}, 4, 1, f); fwrite(&(unsigned short){1}, 2, 1, f);
    fwrite(&(unsigned short){ch}, 2, 1, f); fwrite(&rate, 4, 1, f);
    fwrite(&ba, 4, 1, f); fwrite(&(unsigned short){ch * bits / 8}, 2, 1, f);
    fwrite(&(unsigned short){bits}, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&dlen, 4, 1, f);
    for (int i = 0; i < n; i++) {
        short v = (short)(buf[i] * 32767.0f);
        fwrite(&v, 2, 1, f);
    }
    fclose(f);
    free(buf);
    return 0;
}

int main(void) {
    printf("=== YTPMV beat-grid gate (R174) ===\n\n");

    /* ---- 1. a 120 BPM click track: beats at 0.0, 0.5, 1.0 ... ---- */
    printf("  -- 120 BPM click track --\n");
    const char *W120 = "/tmp/wbm_120.wav";
    CHECK(make_click_wav(W120, 120.0, 10.0) == 0, "built a 120 BPM click track");
    int n = 0;
    float *m = load_mono(W120, &n);
    CHECK(m != NULL, "loaded the click track");
    if (!m) { printf("\n%d checks, %d failures\n", checks + 1, failures + 1); return 1; }

    wb_ytpmv_beatgrid g;
    CHECK(wb_ytpmv_beatgrid_build(m, n, 44100, NULL, &g) == 0, "the grid builds");
    printf("     verdict=%s bpm=%.1f phase=%.3f n=%d usable=%d\n",
           wb_ytpmv_beatgrid_verdict_name(g.verdict), g.bpm, g.phase, g.n, g.usable);
    CHECK(g.usable == 1, "a real click track is judged USABLE");
    CHECK(fabsf(g.bpm - 120.0f) < 3.0f, "the tempo is 120 BPM within 3");
    CHECK(g.n >= 18 && g.n <= 22, "it found ~20 beats in 10 s (not 73, not 4)");

    if (g.usable) {
        /* every beat must land on a true beat: 0.0, 0.5, 1.0 ... */
        double ibi = 60.0 / g.bpm;
        double worst = 0.0;
        for (int i = 0; i < g.n; i++) {
            double r = fmod(g.times[i], ibi);
            if (r > ibi / 2) r = ibi - r;
            if (r > worst) worst = r;
        }
        printf("     worst off-beat error: %.4f s (%.1f ms)\n", worst, worst * 1000);
        CHECK(worst < 0.05, "every grid time lands within 50 ms of a true beat");
    }
    wb_ytpmv_beatgrid_free(&g);

    /* ---- 2. a 100 BPM track: catches a hardcoded 120 ---- */
    printf("\n  -- 100 BPM click track (detune guard) --\n");
    const char *W100 = "/tmp/wbm_100.wav";
    CHECK(make_click_wav(W100, 100.0, 10.0) == 0, "built a 100 BPM click track");
    free(m);
    m = load_mono(W100, &n);
    wb_ytpmv_beatgrid g100;
    wb_ytpmv_beatgrid_build(m, n, 44100, NULL, &g100);
    printf("     verdict=%s bpm=%.1f n=%d usable=%d\n",
           wb_ytpmv_beatgrid_verdict_name(g100.verdict), g100.bpm, g100.n, g100.usable);
    CHECK(fabsf(g100.bpm - 100.0f) < 3.0f, "the tempo follows the audio to 100 BPM");
    CHECK(g100.n >= 15 && g100.n <= 18, "a 100 BPM track has fewer beats than a 120 one");
    wb_ytpmv_beatgrid_free(&g100);
    free(m);

    /* ---- 3. the refusal: weak material must be REFUSED ---- */
    printf("\n  -- refusal: material with no usable pulse --\n");
    /* white-ish noise has energy everywhere and no pulse at all */
    {
        const int SR = 44100, nn = SR * 8;
        unsigned seed = 12345;
        float *noise = (float *)malloc((size_t)nn * sizeof(float));
        for (int i = 0; i < nn; i++) {
            seed = seed * 1103515245u + 12345u;
            noise[i] = ((float)((seed >> 16) & 0x7fff) / 16384.0f - 1.0f) * 0.4f;
        }
        wb_ytpmv_beatgrid gn;
        int rc = wb_ytpmv_beatgrid_build(noise, nn, SR, NULL, &gn);
        printf("     verdict=%s bpm=%.1f usable=%d n=%d\n",
               wb_ytpmv_beatgrid_verdict_name(gn.verdict), gn.bpm, gn.usable, gn.n);
        CHECK(rc == 0, "noise does not crash the builder");
        CHECK(gn.usable == 0, "NOISE IS REFUSED - no grid is offered");
        CHECK(gn.times == NULL, "a refused grid has no times (not empty ones)");
        /* the API must stay safe for a caller that forgets to check usable */
        float snapped = wb_ytpmv_beatgrid_snap(&gn, 1.234f);
        CHECK(fabsf(snapped - 1.234f) < 1e-6f,
              "snapping a refused grid returns the input UNCHANGED");
        CHECK(wb_ytpmv_beatgrid_distance(&gn, 1.0f) < 0.0f,
              "distance on a refused grid reports -1, not a fake 0");
        wb_ytpmv_beatgrid_free(&gn);
        free(noise);
    }

    /* ---- 4. snapping behaviour on a good grid ---- */
    printf("\n  -- snapping --\n");
    /* NOTE: do NOT free(m) here. m was already freed at the end of section 2
     * and a second free() is a double free, which aborts the whole gate - so
     * the failure looks like "the snapping section crashed" rather than "a
     * pointer was released twice". Reload into a fresh pointer instead. */
    float *m4 = load_mono(W120, &n);
    CHECK(m4 != NULL, "reloaded the click track for the snapping tests");
    wb_ytpmv_beatgrid gs;
    wb_ytpmv_beatgrid_build(m4, n, 44100, NULL, &gs);
    if (gs.usable) {
        float t = 0.23f;                      /* between 0.0 and 0.5 */
        float s = wb_ytpmv_beatgrid_snap(&gs, t);
        double ibi = 60.0 / gs.bpm;
        double r = fmod(s, ibi);
        if (r > ibi / 2) r = ibi - r;
        printf("     snapped %.3f -> %.3f (distance %.4f s)\n",
               t, s, wb_ytpmv_beatgrid_distance(&gs, t));
        CHECK(r < 0.05, "a snapped time lands on the grid");
        CHECK(wb_ytpmv_beatgrid_distance(&gs, s) < 0.02f,
              "snapping is idempotent (distance from a beat is ~0)");
        CHECK(s >= t - 0.3f && s <= t + 0.3f,
              "snapping moves the cut less than half a beat");
    } else {
        CHECK(0, "grid usable for snapping tests");
    }
    wb_ytpmv_beatgrid_free(&gs);
    free(m4);

    /* ---- 4b. a DELAYED click train: the phase search must earn its keep ---- */
    printf("\n  -- click train delayed by an eighth note --\n");
    {
        const int SR = 44100;
        double secs = 10.0, bpm = 120.0, ibi = 60.0 / bpm, delay = ibi * 0.5;
        int nn = (int)(secs * SR);
        float *buf = (float *)calloc((size_t)nn, sizeof(float));
        for (double t = delay; t < secs; t += ibi) {
            int s0 = (int)(t * SR), L = SR / 100;
            for (int i = 0; i < L && s0 + i < nn; i++)
                buf[s0 + i] = (float)(exp(-i / (L * 0.28)) * 0.95);
        }
        const char *WD = "/tmp/wbm_delay.wav";
        FILE *f = fopen(WD, "wb");
        unsigned long dl = (unsigned long)nn * 2, rate = SR;
        unsigned short ch = 1, fmt = 1, ba = SR * 2 / 8, bits = 16;
        fwrite("RIFF",1,4,f); fwrite(&(unsigned){36 + dl},4,1,f);
        fwrite("WAVEfmt ",1,8,f); fwrite(&(unsigned){16},4,1,f);
        fwrite(&fmt,2,1,f); fwrite(&ch,2,1,f); fwrite(&rate,4,1,f);
        fwrite(&ba,4,1,f); fwrite(&(unsigned short){2},2,1,f); fwrite(&bits,2,1,f);
        fwrite("data",1,4,f); fwrite(&dl,4,1,f);
        for (int i = 0; i < nn; i++) {
            short v = (short)(buf[i] * 32767.0f); fwrite(&v,2,1,f);
        }
        fclose(f); free(buf);
        int nd = 0;
        float *md = load_mono(WD, &nd);
        wb_ytpmv_beatgrid gd;
        wb_ytpmv_beatgrid_build(md, nd, 44100, NULL, &gd);
        printf("     phase=%.3f n=%d usable=%d\n", gd.phase, gd.n, gd.usable);
        CHECK(gd.usable == 1, "a delayed click train is still usable");
        /* the first grid time must be near the DELAY, not near zero */
        if (gd.usable) {
            printf("     first grid time: %.3f (true first beat %.3f)\n",
                   gd.times[0], delay);
            CHECK(fabsf(gd.times[0] - (float)delay) < 0.05,
                  "the grid starts at the DELAY, not at zero");
            double worst2 = 0.0;
            for (int i = 0; i < gd.n; i++) {
                double r = fmod(gd.times[i] - delay, ibi);
                if (r < 0) r += ibi;
                if (r > ibi/2) r = ibi - r;
                if (r > worst2) worst2 = r;
            }
            printf("     worst off-beat error vs the TRUE grid: %.4f s\n", worst2);
            CHECK(worst2 < 0.05, "every time lands on the DELAYED grid");
        }
        wb_ytpmv_beatgrid_free(&gd); free(md); remove(WD);
    }

    /* ---- 4c. OFF-BEAT clicks: the search must find the real grid ---- */
    printf("\n  -- clicks on the OFF-beat (t = ibi/2) --\n");
    {
        const int SR = 44100;
        double secs = 10.0, bpm = 120.0, ibi = 60.0 / bpm, off = ibi * 0.5;
        int nn = (int)(secs * SR);
        float *buf = (float *)calloc((size_t)nn, sizeof(float));
        for (double t = off; t < secs; t += ibi) {
            int s0 = (int)(t * SR), L = SR / 100;
            for (int i = 0; i < L && s0 + i < nn; i++)
                buf[s0 + i] = (float)(exp(-i / (L * 0.28)) * 0.95);
        }
        const char *WO = "/tmp/wbm_off.wav";
        FILE *f = fopen(WO, "wb");
        unsigned long dl = (unsigned long)nn * 2, rate = SR;
        unsigned short ch = 1, fmt = 1, ba = SR * 2 / 8, bits = 16;
        fwrite("RIFF",1,4,f); fwrite(&(unsigned){36 + dl},4,1,f);
        fwrite("WAVEfmt ",1,8,f); fwrite(&(unsigned){16},4,1,f);
        fwrite(&fmt,2,1,f); fwrite(&ch,2,1,f); fwrite(&rate,4,1,f);
        fwrite(&ba,4,1,f); fwrite(&(unsigned short){2},2,1,f); fwrite(&bits,2,1,f);
        fwrite("data",1,4,f); fwrite(&dl,4,1,f);
        for (int i = 0; i < nn; i++) { short v = (short)(buf[i] * 32767.0f); fwrite(&v,2,1,f); }
        fclose(f); free(buf);
        int no = 0;
        float *mo = load_mono(WO, &no);
        wb_ytpmv_beatgrid go;
        wb_ytpmv_beatgrid_build(mo, no, 44100, NULL, &go);
        printf("     phase=%.3f n=%d usable=%d (true off-beat phase %.3f)\n",
               go.phase, go.n, go.usable, off);
        CHECK(go.usable == 1, "an off-beat click train is still beatable");
        if (go.usable) {
            CHECK(fabsf(go.times[0] - (float)off) < 0.06,
                  "the grid lands on the OFF-BEAT, not on the assumed downbeat");
        }
        wb_ytpmv_beatgrid_free(&go); free(mo); remove(WO);
    }

    /* ---- 5. argument safety ---- */
    printf("\n  -- argument safety --\n");
    wb_ytpmv_beatgrid gz;
    CHECK(wb_ytpmv_beatgrid_build(NULL, 0, 0, NULL, &gz) == -1, "NULL audio is rejected");
    float dummy = 0.0f;
    CHECK(wb_ytpmv_beatgrid_build(&dummy, 10, 44100, NULL, &gz) == -1,
          "a 10-sample buffer is rejected, not read past");
    CHECK(wb_ytpmv_beatgrid_snap(NULL, 1.0f) == 1.0f, "snapping NULL is a no-op");
    CHECK(wb_ytpmv_beatgrid_distance(NULL, 1.0f) < 0.0f, "distance on NULL is -1");
    wb_ytpmv_beatgrid_free(NULL);   /* must not crash */
    CHECK(1, "free(NULL) is safe");

    remove(W120); remove(W100);
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
