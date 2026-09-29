/* probe_beat_times.c — R174 probe: does the beat-time API work on real audio?
 *
 * There are FIVE beat subsystems in this repo. Two of them matter here:
 *   wb_beat_analyze()       (wb_beatgrid.c)  -> a VERDICT: is this grid usable?
 *   wb_ytpmv_detect_beats() (wb_ytpmv_sync.c) -> beat TIMES, for snapping cuts
 *
 * The first can refuse. The second cannot. A renderer that snaps cuts to a grid
 * needs both: the times to snap to, and permission to snap at all.
 *
 * This probe exists to answer before anything is built on it: on a known-good
 * 120 BPM loop and on real music, do the detected beat times actually land on
 * the beats?
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wbus/wbus_ytpmv_beatmap.h"
#include "wbus/wbus_compositor.h"
#include "wbus/wbus_beatgrid.h"
#include "wbus/wbus_toolpath.h"

static float *load_mono(const char *path, int *n) {
    char cmd[2048];
    snprintf(cmd, sizeof cmd,
             "%s -v error -i \"%s\" -f f32le -ac 1 -ar 44100 - 2>/dev/null",
             wb_tool_path("ffmpeg"), path);
    /* A PIPE is not seekable: fseek/ftell on it fail, which made this return
     * NULL for a file that exists and is perfectly readable. Grow the buffer by
     * doubling and read once, start to finish. */
    FILE *f = popen(cmd, "r");
    if (!f) return NULL;
    size_t cap = 1 << 20;                      /* 1 MiB = 256k samples */
    float *buf = (float *)malloc(cap);
    if (!buf) { pclose(f); return NULL; }
    size_t got = 0;
    for (;;) {
        if (got + 4096 > cap / sizeof(float)) {
            size_t ncap = cap * 2;
            float *nb = (float *)realloc(buf, ncap);
            if (!nb) break;
            buf = nb; cap = ncap;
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

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "/tmp/loop120.wav";
    float threshold = argc > 2 ? (float)atof(argv[2]) : 0.5f;

    int n = 0;
    float *a = load_mono(path, &n);
    if (!a) { printf("could not load %s\n", path); return 1; }
    printf("%s: %d samples (%.1f s)\n", path, n, n / 44100.0f);

    /* 1. the verdict */
    wb_beat_analysis an;
    if (wb_beat_analyze(a, n, 44100, &an) == 0) {
        /* Order matters: WBT_VERDICT_NONE=0, WBT_VERDICT_WEAK, WBT_VERDICT_VALID.
         * Guessing this order once reported a VALID grid as WEAK and a WEAK one
         * as VALID - inverting the safety decision the whole check exists for. */
        const char *vs[] = { "NONE", "WEAK", "VALID" };
        printf("  verdict %s  bpm %.1f  comb %.3f  cmlt %.3f  phase %.3f\n",
               vs[an.verdict], an.bpm, an.comb_peak, an.cmlt, an.phase_ratio);
    }

    /* 2. the times */
    wb_beat_map *m = wb_beat_map_create(8192);
    if (!m) { printf("map alloc failed\n"); return 1; }
    int nb = wb_ytpmv_detect_beats(a, n, 1, 44100.0f, threshold, m);
    printf("  detect_beats(thr=%.2f) -> %d beats, bpm=%.1f\n", threshold, nb, m->bpm);

    int shown = nb < 12 ? nb : 12;
    printf("  first %d times: ", shown);
    for (int i = 0; i < shown; i++) printf("%.3f ", m->beat_times[i]);
    printf("\n");

    /* 3. THE question: do the times sit on a regular grid? */
    if (nb >= 3) {
        double sum = 0;
        int cnt = 0, maxn = nb < 400 ? nb : 400;
        double mn = 1e9, mx = -1e9;
        for (int i = 1; i < maxn; i++) {
            double d = m->beat_times[i] - m->beat_times[i - 1];
            sum += d; cnt++;
            if (d < mn) mn = d;
            if (d > mx) mx = d;
        }
        double mean = sum / cnt;
        /* jitter: mean absolute deviation from the mean interval */
        double dev = 0;
        for (int i = 1; i < maxn; i++) {
            double d = m->beat_times[i] - m->beat_times[i - 1];
            dev += (d - mean); dev < 0 ? (dev = -dev) : 0;
        }
        dev /= cnt;
        printf("  IBI mean %.4f s -> %.1f bpm | min %.4f max %.4f | jitter %.4f s\n",
               mean, 60.0 / mean, mn, mx, dev);
    }
    {   /* R174: what the CUTTABLE grid says, not just what the sync engine says */
        wb_ytpmv_beatgrid g;
        wb_ytpmv_beatgrid_build(a, n, 44100, NULL, &g);
        printf("  BEATGRID: usable=%d n=%d bpm=%.1f phase=%.3f verdict=%s\n",
               g.usable, g.n, g.bpm, g.phase,
               wb_ytpmv_beatgrid_verdict_name(g.verdict));
        if (g.usable && g.n) {
            printf("    first 8: ");
            for (int i = 0; i < 8 && i < g.n; i++) printf("%.3f ", g.times[i]);
            printf("\n");
        }
        wb_ytpmv_beatgrid_free(&g);
    }
    wb_beat_map_free(m);
    free(a);
    return 0;
}
