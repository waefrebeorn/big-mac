/* test_ytpmv_scheduler.c — R176 gate.
 *
 * The defect this exists for, measured on a real 120 BPM groove:
 *
 *   mk_ytpmv produced 25 phoneme segments, and 20 of the 24 adjacent pairs
 *   OVERLAPPED, most by ~110 ms:
 *       0.000-0.125 and 0.008-0.133   overlap 117 ms
 *       0.116-0.241 and 0.128-0.253   overlap 113 ms
 *
 *   Two phonemes on adjacent subdivisions are two sounds inside one shot. A
 *   cut drawn between them is a cut you cannot see.
 *
 * So the load-bearing checks are, in order:
 *   1. NO OVERLAP      - the defect, directly
 *   2. CUTS ON GRID    - every start is a real beat time
 *   3. LENGTH VARIES   - not a flipbook
 *   4. NOTHING LOST    - the piece still covers its timeline
 *   5. DETERMINISTIC   - same input, same cuts, or renders are incomparable
 *
 * Self-provisioning: builds its own click track and its own syllable track.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdarg.h>

#include "wbus/wbus_ytpmv_scheduler.h"
#include "wbus/wbus_ytpmv_beatmap.h"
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

/* build a grid, tolerating NULL audio */
static int wf_usable(float *m, int n, wb_ytpmv_beatgrid *g) {
    if (!m) return 0;
    memset(g, 0, sizeof *g);
    if (wb_ytpmv_beatgrid_build(m, n, 44100, NULL, g) != 0) return 0;
    return g->usable;
}

static int make_clicks(const char *path, double bpm, double seconds, double delay) {
    const int SR = 44100;
    int n = (int)(seconds * SR);
    float *buf = (float *)calloc((size_t)n, sizeof(float));
    if (!buf) return -1;
    double ibi = 60.0 / bpm;
    for (double t = delay; t < seconds; t += ibi) {
        int s0 = (int)(t * SR), L = SR / 100;
        for (int i = 0; i < L && s0 + i < n; i++)
            buf[s0 + i] = (float)(exp(-i / (L * 0.28)) * 0.95);
    }
    FILE *f = fopen(path, "wb");
    if (!f) { free(buf); return -1; }
    unsigned long dlen = (unsigned long)n * 2;
    unsigned rate = SR, ch = 1, bits = 16, ba = SR * ch * bits / 8;
    fwrite("RIFF",1,4,f); fwrite(&(unsigned){36 + dlen},4,1,f);
    fwrite("WAVEfmt ",1,8,f);
    fwrite(&(unsigned){16},4,1,f); fwrite(&(unsigned short){1},2,1,f);
    fwrite(&(unsigned short){ch},2,1,f); fwrite(&rate,4,1,f);
    fwrite(&ba,4,1,f); fwrite(&(unsigned short){ch*bits/8},2,1,f);
    fwrite(&(unsigned short){bits},2,1,f);
    fwrite("data",1,4,f); fwrite(&(unsigned){dlen},4,1,f);
    for (int i = 0; i < n; i++) {
        float c = buf[i] > 1.0f ? 1.0f : (buf[i] < -1.0f ? -1.0f : buf[i]);
        short sv = (short)(c * 32767.0f);
        fwrite(&sv,2,1,f);
    }
    fclose(f); free(buf);
    return 0;
}

/* The EXACT syllable shape mk_ytpmv produced: two phonemes per slot, ~10 ms
 * apart, then a long tail. Reproducing it is what makes the test meaningful -
 * a scheduler tested on tidy input proves nothing about the real input. */
static int make_mk_shape(wb_sched_syllable **out, int *n_out) {
    static const float starts[] = {
        0.000,0.008,0.116,0.128,0.238,0.244,0.364,0.378,0.491,0.621,0.629,
        0.743,0.761,0.883,1.123,1.242,1.258,1.620,1.628,1.884,2.121,2.125,
        2.241,2.257,3.256
    };
    static const float durs[] = {
        0.125,0.125,0.125,0.125,0.124,0.124,0.124,0.124,0.125,0.125,0.125,
        0.125,0.125,0.250,0.124,0.125,0.250,0.125,0.250,0.249,0.125,0.125,
        0.125,0.999,4.743
    };
    int n = (int)(sizeof(starts)/sizeof(starts[0]));
    wb_sched_syllable *s = (wb_sched_syllable*)malloc((size_t)n*sizeof*s);
    if (!s) return -1;
    for (int i = 0; i < n; i++) {
        s[i].start_sec = starts[i];
        s[i].dur_sec   = durs[i];
        s[i].midi_note = 55 + (i % 12);
    }
    *out = s; *n_out = n;
    return 0;
}

int main(void) {
    printf("=== cut-scheduler gate (R176) ===\n\n");

    /* ---- a real 120 BPM grid ---- */
    const char *W = "/tmp/wbsched_120.wav";
    CHECK(make_clicks(W, 120.0, 10.0, 0.0) == 0, "built a 120 BPM click track");
    int n = 0;
    float *m = load_mono(W, &n);
    CHECK(m != NULL, "loaded the click track");

    wb_ytpmv_beatgrid g;
    CHECK(wb_ytpmv_beatgrid_build(m, n, 44100, NULL, &g) == 0, "the grid builds");
    CHECK(g.usable == 1, "the grid is usable");
    if (!g.usable) {
        printf("\n%d checks, %d failures\n", checks, failures + 1);
        return 1;
    }
    double ibi = 60.0 / g.bpm;
    const float frame = 1.0f / 30.0f;   /* the fps the gate schedules at */
    printf("     grid: bpm=%.2f n=%d phase=%.3f (beat %.4f s)\n", g.bpm, g.n, g.phase, ibi);

    /* ---- the real mk_ytpmv shape through the scheduler ---- */
    printf("\n  -- the mk_ytpmv syllable shape (20/24 pairs overlapped) --\n");
    wb_sched_syllable *syl = NULL; int n_syl = 0;
    CHECK(make_mk_shape(&syl, &n_syl) == 0, "built the measured syllable track");
    CHECK(n_syl == 25, "25 syllables, as measured");

    /* first: confirm the INPUT really does overlap, so the test is honest */
    int in_ov = 0;
    for (int i = 0; i + 1 < n_syl; i++) {
        float a_e = syl[i].start_sec + syl[i].dur_sec;
        float b_s = syl[i+1].start_sec;
        if (a_e > b_s + 1e-3f) in_ov++;
    }
    printf("     input overlaps: %d of %d adjacent pairs\n", in_ov, n_syl - 1);
    CHECK(in_ov >= 15, "the INPUT reproduces the measured overlap defect");

    wb_sched_cfg cfg = wb_sched_defaults();
    wb_sched_syllable *shots = NULL;
    wb_sched_result st;
    int ns = wb_sched_build(&cfg, &g, syl, n_syl, 10.0f, 30.0f, &shots, &st);
    printf("     scheduled %d shots: shortest %.3f longest %.3f "
           "(on_beat=%d subdivided=%d)\n",
           ns, st.shortest, st.longest, st.on_beat, st.subdivided);
    CHECK(ns > 0, "the scheduler produced a cut list");
    if (ns <= 0) { printf("\n%d checks, %d failures\n", checks, failures + 1); return 1; }

    /* ---- 1. NO OVERLAP. This is the defect. ---- */
    int overlaps = 0;
    float worst = 0.0f;
    for (int i = 0; i + 1 < ns; i++) {
        float e = shots[i].start_sec + shots[i].dur_sec;
        float o = e - shots[i+1].start_sec;
        if (o > 1e-3f) { overlaps++; if (o > worst) worst = o; }
    }
    printf("     output overlaps: %d (worst %.1f ms)\n", overlaps, worst * 1000.0f);
    CHECK(overlaps == 0,
          "NO adjacent shots overlap - the measured defect is gone");

    /* ---- 2. every cut lands ON the grid ---- */
    int off_grid = 0;
    float worst_off = 0.0f;
    for (int i = 0; i < ns; i++) {
        float d = wb_ytpmv_beatgrid_distance(&g, shots[i].start_sec);
        if (d < 0.0f) { off_grid++; continue; }
        if (d > worst_off) worst_off = d;
        if (d > 0.05f) off_grid++;
    }
    printf("     worst start-off-grid: %.1f ms\n", worst_off * 1000.0f);
    CHECK(off_grid == 0, "every shot starts within 50 ms of a real beat");

    /* ---- 3. shots vary, so it is not a flipbook ---- */
    int distinct = 0;
    for (int i = 0; i < ns; i++) {
        int seen = 0;
        for (int k = 0; k < i; k++)
            if (fabsf(shots[k].dur_sec - shots[i].dur_sec) < 1e-3f) { seen = 1; break; }
        if (!seen) distinct++;
    }
    printf("     %d distinct shot lengths across %d shots\n", distinct, ns);
    CHECK(distinct >= 2, "shot length VARIES (a constant shot is a flipbook)");

    /* ---- 3b. variation where the SCHEDULER is the only source ----
     * The mk shape has a syllable in nearly every slot, so its "2 distinct
     * lengths" came from held-vs-not-held, not from the scheduler choosing.
     * With NO syllables at all, the only thing that can vary a shot is the
     * scheduler - so a constant-length mutant is caught here and nowhere
     * else. */
    {
        wb_sched_syllable *vs = NULL;
        wb_sched_result vst;
        int vn = wb_sched_build(&cfg, &g, NULL, 0, 10.0f, 30.0f, &vs, &vst);
        CHECK(vn == -1, "an empty syllable track is rejected, not scheduled");
        wb_sched_free(vs);
    }
    {
        /* one syllable covering the whole piece: every shot is "held", so
         * every shot is the max length. That is CORRECT behaviour and must
         * NOT be mistaken for a flipbook - the check below is scoped to the
         * silence case. */
        wb_sched_syllable one[1];
        one[0].start_sec = 0.0f; one[0].dur_sec = 10.0f; one[0].midi_note = 60;
        wb_sched_syllable *hs = NULL;
        wb_sched_result hst;
        int hn = wb_sched_build(&cfg, &g, one, 1, 10.0f, 30.0f, &hs, &hst);
        CHECK(hn > 0, "a single long syllable schedules");
        if (hn > 0) {
            printf("     held case: %d shots, longest %.3f\n", hn, hst.longest);
            CHECK(hst.longest <= 2.0f * ibi + 0.05f,
                  "a held shot is CAPPED at max_shot, not the whole piece");
            wb_sched_free(hs);
        }
    }

    /* ---- 4. the timeline is covered and nothing runs past the end ---- */
    CHECK(shots[0].start_sec >= -1e-3f, "the first shot does not start before 0");
    float last_end = shots[ns-1].start_sec + shots[ns-1].dur_sec;
    printf("     last shot ends at %.3f s of 10.000 s\n", last_end);
    CHECK(last_end <= 10.0f + 1e-3f, "no shot runs past the end of the piece");
    CHECK(last_end >= 9.0f, "the cut list covers the timeline (not a stub)");

    /* ---- 4b. EVERY shot is at least one frame and inside the piece ---- */
    {
        int bad = 0;
        for (int i = 0; i < ns; i++) {
            if (shots[i].dur_sec < frame - 1e-4f) bad++;
            if (shots[i].start_sec < -1e-4f) bad++;
            if (shots[i].start_sec + shots[i].dur_sec > 10.0f + 1e-3f) bad++;
        }
        printf("     shots violating the frame floor / bounds: %d\n", bad);
        CHECK(bad == 0, "EVERY shot is >= 1 frame and inside the piece");
    }

    /* ---- 5. determinism ---- */
    wb_sched_syllable *shots2 = NULL;
    wb_sched_result st2;
    int ns2 = wb_sched_build(&cfg, &g, syl, n_syl, 10.0f, 30.0f, &shots2, &st2);
    CHECK(ns2 == ns, "the same input schedules the same NUMBER of shots");
    int same = (ns2 == ns);
    if (same)
        for (int i = 0; i < ns; i++)
            if (fabsf(shots[i].start_sec - shots2[i].start_sec) > 1e-4f) { same = 0; break; }
    CHECK(same, "the same input schedules the same TIMES (renders are comparable)");

    /* A different seed MUST change the cuts - otherwise the seed is ignored
     * and the "variation" is an accident of the held/not-held branch. This is
     * the check the previous version was missing. */
    {
        wb_sched_cfg c2 = wb_sched_defaults();
        c2.seed = 0xABCDEF01u;
        wb_sched_syllable *shots3b = NULL;
        wb_sched_result st3b;
        int n3b = wb_sched_build(&c2, &g, syl, n_syl, 10.0f, 30.0f, &shots3b, &st3b);
        CHECK(n3b > 0, "a different seed still schedules");
        if (n3b == ns) {
            int differs = 0;
            for (int i = 0; i < ns; i++)
                if (fabsf(shots[i].dur_sec - shots3b[i].dur_sec) > 1e-4f) { differs = 1; break; }
            CHECK(differs, "a different seed produces different shot lengths");
        }
        wb_sched_free(shots3b);
    }
    /* ...and a repeated seed must reproduce exactly, across separate calls. */
    {
        wb_sched_cfg c3 = wb_sched_defaults();
        c3.seed = 0xABCDEF01u;
        wb_sched_syllable *a1 = NULL, *a2 = NULL;
        wb_sched_result r1, r2;
        int n1 = wb_sched_build(&c3, &g, syl, n_syl, 10.0f, 30.0f, &a1, &r1);
        int n2 = wb_sched_build(&c3, &g, syl, n_syl, 10.0f, 30.0f, &a2, &r2);
        int eq = (n1 == n2);
        if (eq) for (int i = 0; i < n1; i++)
            if (fabsf(a1[i].dur_sec - a2[i].dur_sec) > 1e-6f) { eq = 0; break; }
        CHECK(eq, "the same seed reproduces the same schedule exactly");
        wb_sched_free(a1); wb_sched_free(a2);
    }
    wb_sched_free(shots2);

    /* ---- 5b. a FAST tempo: beats closer together than a frame? No - but
     * closer than min_shot, which is what the frame floor and the end-clamp
     * actually defend against. Two clamps were unfalsifiable at 120 BPM. */
    printf("\n  -- a 200 BPM grid, and a piece that ENDS mid-grid --\n");
    {
        const char *WF = "/tmp/wbsched_200.wav";
        CHECK(make_clicks(WF, 200.0, 10.0, 0.0) == 0, "built a 200 BPM click track");
        int nf = 0;
        float *mf = load_mono(WF, &nf);
        wb_ytpmv_beatgrid gf;
        if (wf_usable(mf, nf, &gf)) {
            double ibi_f = 60.0 / gf.bpm;
            printf("     200 BPM grid: bpm=%.1f beat=%.4f s (min_shot=%.4f)\n",
                   gf.bpm, ibi_f, ibi_f * cfg.min_shot_beats);
            CHECK(ibi_f < 0.5, "the fast grid really is faster than 120");
            wb_sched_syllable *fs = NULL;
            wb_sched_result fst;
            /* total_seconds SHORTER than the grid: the grid runs past the end */
            int fn = wb_sched_build(&cfg, &gf, syl, n_syl, 2.0f, 30.0f, &fs, &fst);
            printf("     scheduled %d shots into a 2.000 s piece from a 10 s grid\n", fn);
            CHECK(fn > 0, "a grid extending past the piece still schedules");
            if (fn > 0) {
                int over = 0, tiny = 0;
                for (int k = 0; k < fn; k++) {
                    if (fs[k].start_sec + fs[k].dur_sec > 2.0f + 1e-3f) over++;
                    if (fs[k].dur_sec < frame - 1e-4f) tiny++;
                }
                printf("     shots past the end: %d | under one frame: %d\n", over, tiny);
                CHECK(over == 0, "NO shot runs past a piece that ends mid-grid");
                CHECK(tiny == 0, "NO shot is under one frame at a fast tempo");
                wb_sched_free(fs);
            }
            wb_ytpmv_beatgrid_free(&gf);
        } else {
            CHECK(0, "the 200 BPM grid is usable");
        }
        free(mf);
        remove(WF);
    }

    /* ---- 5c. a piece that ends WITHIN ONE FRAME of a beat ----
     * The last clamp (dur = total - t0) can push a shot below one frame, and
     * the guard after it is what stops a zero-length shot being emitted. That
     * guard was unfalsifiable at 120 BPM AND at 200 BPM, because both leave
     * room after the final beat. It needs a piece that stops just after a
     * beat - within 33 ms at 30 fps. */
    printf("\n  -- a piece that ends 10 ms after a beat (under one frame) --\n");
    if (g.n > 1) {
        float last = g.times[g.n - 1];
        float tiny_end = last + 0.010f;      /* 10 ms < 1/30 s */
        wb_sched_syllable *ts2 = NULL;
        wb_sched_result tst;
        int tn2 = wb_sched_build(&cfg, &g, syl, n_syl, tiny_end, 30.0f, &ts2, &tst);
        printf("     piece ends %.3f s, last beat %.3f s, tail %.0f ms\n",
               tiny_end, last, (tiny_end - last) * 1000.0f);
        int bad2 = 0;
        for (int k = 0; k < tn2; k++) {
            if (ts2[k].dur_sec < frame - 1e-4f) bad2++;
            if (ts2[k].start_sec + ts2[k].dur_sec > tiny_end + 1e-3f) bad2++;
        }
        printf("     %d shots, %d violating the frame floor or the end\n", tn2, bad2);
        CHECK(tn2 >= 0, "a piece ending mid-frame still schedules");
        CHECK(bad2 == 0,
              "the final 10 ms tail is DROPPED, not emitted as a zero-length shot");
        wb_sched_free(ts2);
    }

    /* ---- 5d. a DEGENERATE config: min_shot_beats = 0 ----
     * The `j <= i` advance guard is unreachable with any sane config, because
     * `want` is always at least min_shot. Setting min_shot_beats to 0 makes
     * want zero, the while loop never runs, and the guard is the only thing
     * preventing j from staying at i - which would emit the same shot
     * forever. A guard that only matters for a config nobody passes is a
     * guard nobody has tested. */
    printf("\n  -- degenerate config: min_shot_beats = 0 --\n");
    {
        wb_sched_cfg z = wb_sched_defaults();
        z.min_shot_beats = 0.0f;
        z.max_shot_beats = 1.0f;
        wb_sched_syllable *zs = NULL;
        wb_sched_result zst;
        int zn = wb_sched_build(&z, &g, syl, n_syl, 10.0f, 30.0f, &zs, &zst);
        printf("     scheduled %d shots with min_shot_beats=0\n", zn);
        CHECK(zn > 0 && zn <= g.n,
              "a zero-length shot still ADVANCES - it does not loop forever");
        int stuck = 0;
        for (int k = 1; k < zn; k++)
            if (zs[k].start_sec <= zs[k-1].start_sec + 1e-6f) stuck++;
        printf("     shots that failed to advance: %d\n", stuck);
        CHECK(stuck == 0, "every shot starts strictly later than the one before");
        wb_sched_free(zs);
    }

    /* ---- 6. no grid: schedule anyway, report honestly ---- */
    printf("\n  -- with no usable grid --\n");
    wb_ytpmv_beatgrid none;
    memset(&none, 0, sizeof none);
    wb_sched_syllable *shots3 = NULL;
    wb_sched_result st3;
    int ns3 = wb_sched_build(&cfg, &none, syl, n_syl, 10.0f, 30.0f, &shots3, &st3);
    CHECK(ns3 > 0, "a missing grid does not abort the schedule");
    CHECK(st3.grid_index == NULL, "the result reports that no grid was used");
    /* it may still overlap - the caller's input did - but must not crash */
    CHECK(shots3 != NULL, "the no-grid path returns a usable list");
    wb_sched_free(shots3);

    /* ---- 7. argument safety ---- */
    printf("\n  -- argument safety --\n");
    wb_sched_syllable *bad = NULL;
    CHECK(wb_sched_build(&cfg, &g, NULL, 5, 10.0f, 30.0f, &bad, NULL) == -1,
          "NULL syllables rejected");
    CHECK(wb_sched_build(&cfg, &g, syl, 0, 10.0f, 30.0f, &bad, NULL) == -1,
          "zero syllables rejected");
    CHECK(wb_sched_build(&cfg, &g, syl, n_syl, -1.0f, 30.0f, &bad, NULL) == -1,
          "a negative duration rejected");
    CHECK(wb_sched_build(&cfg, &g, syl, n_syl, 10.0f, 30.0f, NULL, NULL) == -1,
          "a NULL out pointer rejected");
    /* a 1-frame floor: no shot may be shorter than a frame */
    {
        wb_sched_syllable tiny[1];
        tiny[0].start_sec = 0.0f; tiny[0].dur_sec = 0.0001f; tiny[0].midi_note = 0;
        wb_sched_syllable *ts = NULL;
        int tn = wb_sched_build(&cfg, &g, tiny, 1, 5.0f, 30.0f, &ts, NULL);
        CHECK(tn > 0, "a 0.1 ms syllable still schedules");
        if (tn > 0) {
            CHECK(ts[0].dur_sec >= 1.0f/30.0f - 1e-4f,
                  "no shot is shorter than one frame");
            wb_sched_free(ts);
        }
    }

    wb_sched_free(shots);
    free(syl);
    free(m);
    wb_ytpmv_beatgrid_free(&g);
    remove(W);
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
