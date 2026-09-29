/* wbus_ytpmv_beatmap.c — R174: a beat grid you are allowed to cut on.
 * See wbus_ytpmv_beatmap.h for why this exists and what it refuses to do. */

#include "wbus/wbus_ytpmv_beatmap.h"
#include "wbus/wbus_beatgrid.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Onset envelope, 10 ms hop, one value per hop. Same resolution the sync
 * engine used, which is coarse enough to be cheap and fine enough to find a
 * phase offset to within a tenth of a beat. */
#define BM_HOP_MS 10

typedef struct {
    float *v;
    int    n;
} bm_env;

static int bm_onset_env(const float *mono, int n, int sr, bm_env *out) {
    out->v = NULL; out->n = 0;
    if (!mono || n <= 0 || sr <= 0) return -1;
    int hop = (sr * BM_HOP_MS) / 1000;
    if (hop < 1) hop = 1;
    int nb = n / hop;
    if (nb < 4) return -1;
    float *e = (float *)calloc((size_t)nb, sizeof(float));
    if (!e) return -1;
    for (int b = 0; b < nb; b++) {
        int s0 = b * hop;
        int s1 = s0 + hop; if (s1 > n) s1 = n;
        double acc = 0.0;
        for (int i = s0; i < s1; i++) acc += mono[i] * mono[i];
        e[b] = (float)(acc / (s1 - s0));
    }
    /* half-wave rectified difference: positive energy rises only */
    for (int b = 1; b < nb; b++) {
        float d = e[b] - e[b - 1];
        e[b] = d > 0.0f ? d : 0.0f;
    }
    out->v = e; out->n = nb;
    return 0;
}

wb_ytpmv_beatgrid_cfg wb_ytpmv_beatgrid_defaults(void) {
    wb_ytpmv_beatgrid_cfg c;
    c.threshold = 0.5f;
    c.max_beats = 0;
    return c;
}

const char *wb_ytpmv_beatgrid_verdict_name(int verdict) {
    switch (verdict) {
    case WBT_VERDICT_NONE:  return "NONE";
    case WBT_VERDICT_WEAK:  return "WEAK";
    case WBT_VERDICT_VALID: return "VALID";
    default: return "?";
    }
}

int wb_ytpmv_beatgrid_build(const float *mono, int n, int sr,
                            const wb_ytpmv_beatgrid_cfg *cfg_in,
                            wb_ytpmv_beatgrid *out) {
    if (!out) return -1;
    memset(out, 0, sizeof *out);
    if (!mono || n <= 0 || sr <= 0) return -1;

    wb_ytpmv_beatgrid_cfg cfg = cfg_in ? *cfg_in : wb_ytpmv_beatgrid_defaults();

    /* 1. The tempo AND the permission, from the estimator that can say no. */
    wb_beat_analysis an;
    if (wb_beat_analyze(mono, n, sr, &an) != 0) return -1;
    out->bpm     = an.bpm;
    out->verdict = (int)an.verdict;

    if (an.bpm <= 0.0f || an.boundary_lock) { out->usable = 0; return 0; }

    /* Adjudicate a WEAK verdict rather than obeying it blindly.
     *
     * Measured: a synthetic 120 BPM click train - the most periodic material
     * that exists - scores comb 0.855 and cmlt 0.947, both far above their
     * thresholds, and is refused for ONE reason only: phase_ratio 0.958
     * against WBT_BEAT_PHASE_MIN 1.00.
     *
     * That phase test evaluates `at = b * best_lag` with NO phase-offset
     * search. best_lag is an integer frame count, so a correctly-phased grid
     * is measured at a position that rounds away from the true onset, and a
     * material with a razor-sharp pulse can land just under the bar. Obedience
     * here would refuse the most obviously beatable audio in existence.
     *
     * So: when comb and cmlt both PASS and phase is the only failure, defer to
     * the phase SEARCH below, which actually looks for the best offset. When
     * comb or cmlt fails, the material has no pulse and the verdict stands --
     * noise and applause are still refused. */
    /* Gate on comb_peak ONLY, and defer continuity + phase to the search below.
     *
     * Measured on a click train DELAYED by an eighth note - a grid perfectly
     * valid, just not anchored at zero: comb 0.858, cmlt 0.000, phase 0.472,
     * verdict WEAK. cmlt is computed over a lattice at `at = b * best_lag`
     * with NO phase offset, so it measures "are there onsets on the grid that
     * STARTS AT ZERO", not "are these beats regular". A track whose downbeat
     * lands anywhere but zero scores 0.0 and is refused.
     *
     * comb_peak is the one metric that is phase-independent: it is an
     * autocorrelation peak, so it says the TEMPO is real no matter where the
     * downbeat falls. That is exactly the question this module can then
     * answer for itself, because it searches for the offset.
     *
     * The refusal discipline is preserved: comb below threshold means no pulse
     * at any phase, and noise/applause still fail it (0.073 on the talk-over
     * track). What is refused is no longer "not phase zero", which was never a
     * defect worth refusing for. */
    int comb_ok = an.comb_peak >= WBT_BEAT_COMB_MIN;
    int phase_locked_only = (an.verdict == WBT_VERDICT_WEAK) && comb_ok;
    if (an.verdict != WBT_VERDICT_VALID && !phase_locked_only) {
        /* Refused. `times` stays NULL and usable stays 0. Callers that ignore
         * usable get no grid, which is the correct outcome, not an empty one. */
        out->usable = 0;
        return 0;
    }

    bm_env env;
    if (bm_onset_env(mono, n, sr, &env) != 0) { out->usable = 0; return 0; }

    const float hop_s = (float)BM_HOP_MS / 1000.0f;
    double ibi = 60.0 / (double)an.bpm;          /* seconds per beat */
    if (ibi < 0.05 || ibi > 4.0) { free(env.v); out->usable = 0; return 0; }

    /* 2. Find the phase: which offset within one beat puts the most onset
     * energy ON the grid rather than between grid points. Scanning the offset
     * is what separates a grid in phase from the same tempo rotated by an
     * eighth note - identical BPM, completely different cuts. */
    int steps = 32;                              /* 1/32 of a beat resolution */
    double best_phase = 0.0, best_score = -1.0;
    for (int s = 0; s < steps; s++) {
        double phase = ibi * (double)s / (double)steps;
        double on = 0.0, between = 0.0;
        int n_on = 0, n_between = 0;
        for (double t = phase; t < (double)env.n * hop_s; t += ibi) {
            int b = (int)(t / hop_s);
            if (b >= 0 && b < env.n) { on += env.v[b]; n_on++; }
            int m = (int)((t + ibi * 0.5) / hop_s);
            if (m >= 0 && m < env.n) { between += env.v[m]; n_between++; }
        }
        if (!n_on || !n_between) continue;
        double score = (on / n_on) - (between / n_between);
        if (score > best_score) { best_score = score; best_phase = phase; }
    }
    /* No second continuity gate here, and that is a deliberate omission.
     *
     * An earlier version re-checked the on-beat/midpoint ratio here and
     * refused when it was <= 1. Mutation testing showed the check CANNOT fail:
     * every input that reaches this point has already passed comb_peak, and
     * nothing in the suite could build a signal that is periodic enough to
     * pass comb yet has no energy peak for the search to find. A check that no
     * known input can falsify is not protection - it is a branch that reads
     * like one. The comb gate is the single, testable refusal, and M4 proves
     * it is load-bearing (removing it fails 4 checks).
     */
    out->phase = (float)best_phase;

    /* 3. Emit the grid. */
    double dur = (double)n / (double)sr;
    int cap = (int)(dur / ibi) + 2;
    if (cfg.max_beats > 0 && cap > cfg.max_beats) cap = cfg.max_beats;
    if (cap < 1) cap = 1;
    float *t = (float *)malloc((size_t)cap * sizeof(float));
    if (!t) { free(env.v); out->usable = 0; return 0; }

    int count = 0;
    for (double beat = best_phase; beat < dur && count < cap; beat += ibi) {
        if (beat < 0.0) continue;
        t[count++] = (float)beat;
    }
    free(env.v);

    if (count < 2) { free(t); out->usable = 0; return 0; }
    out->times = t;
    out->n = count;
    out->usable = 1;
    return 0;
}

void wb_ytpmv_beatgrid_free(wb_ytpmv_beatgrid *g) {
    if (!g) return;
    free(g->times);
    g->times = NULL;
    g->n = 0;
    g->usable = 0;
}

float wb_ytpmv_beatgrid_snap(const wb_ytpmv_beatgrid *g, float t) {
    if (!g || !g->usable || !g->times || g->n <= 0) return t;
    float best = t;
    float bestd = 1e30f;
    for (int i = 0; i < g->n; i++) {
        float d = g->times[i] - t;
        if (d < 0) d = -d;
        if (d < bestd) { bestd = d; best = g->times[i]; }
    }
    return best;
}

float wb_ytpmv_beatgrid_distance(const wb_ytpmv_beatgrid *g, float t) {
    if (!g || !g->usable || !g->times || g->n <= 0) return -1.0f;
    float s = wb_ytpmv_beatgrid_snap(g, t);
    return s > t ? s - t : t - s;
}
