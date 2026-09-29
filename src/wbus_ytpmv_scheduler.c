/* wbus_ytpmv_scheduler.c — R176: turn a phoneme track into a CUT list.
 * See wbus_ytpmv_scheduler.h for the measurement that motivates this. */

#include "wbus/wbus_ytpmv_scheduler.h"
#include "wbus/wbus_ytpmv_beatmap.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

wb_sched_cfg wb_sched_defaults(void) {
    wb_sched_cfg c;
    c.min_shot_beats   = 0.5f;   /* an eighth note is the shortest useful cut */
    c.max_shot_beats   = 2.0f;   /* a half-bar; longer reads as a still       */
    c.prefer_downbeats = 1;
    c.seed             = 0x5EEDu;
    return c;
}

/* A tiny deterministic PRNG. The variation MUST be reproducible: a render that
 * picks different cuts on every run cannot be compared against the last one,
 * and a gate that re-renders would not be testing the same thing twice. */
static unsigned rnd_next(unsigned *s) {
    *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5;
    return *s;
}

/* The syllable active at time t (the one with the greatest start <= t).
 * Returns -1 before the first syllable. */
static int syl_at(const wb_sched_syllable *syl, int n, float t) {
    int best = -1;
    for (int i = 0; i < n; i++) {
        if (syl[i].start_sec <= t + 1e-4f) best = i;
        else break;                       /* sorted by start */
    }
    return best;
}

int wb_sched_build(const wb_sched_cfg *cfg_in,
                   const wb_ytpmv_beatgrid *grid,
                   const wb_sched_syllable *syl, int n_syl,
                   float total_seconds, float fps,
                   wb_sched_syllable **out, wb_sched_result *stats) {
    if (!out || !syl || n_syl <= 0 || total_seconds <= 0.0f) return -1;
    *out = NULL;
    if (stats) memset(stats, 0, sizeof *stats);
    if (fps <= 0.0f) fps = 30.0f;

    wb_sched_cfg cfg = cfg_in ? *cfg_in : wb_sched_defaults();
    const float frame = 1.0f / fps;

    /* With no grid there is nothing to cut ON, so the only honest schedule is
     * the syllable track itself - and then the overlap defect is the CALLER's
     * to own. Report it rather than pretending a grid was used. */
    if (!grid || !grid->usable || !grid->times || grid->n <= 0) {
        int cap = n_syl;
        wb_sched_syllable *s = (wb_sched_syllable *)malloc((size_t)cap * sizeof *s);
        if (!s) return -1;
        memcpy(s, syl, (size_t)cap * sizeof *s);
        /* Clamp so no shot can run past the piece or into the next one. */
        for (int i = 0; i < cap; i++) {
            if (s[i].dur_sec < frame) s[i].dur_sec = frame;
            if (s[i].start_sec + s[i].dur_sec > total_seconds)
                s[i].dur_sec = total_seconds - s[i].start_sec;
            if (s[i].dur_sec < frame) s[i].dur_sec = frame;
        }
        if (stats) {
            stats->n = cap; stats->capacity = cap;
            stats->grid_index = NULL;
            stats->shortest = stats->longest = s[0].dur_sec;
            for (int i = 0; i < cap; i++) {
                if (s[i].dur_sec < stats->shortest) stats->shortest = s[i].dur_sec;
                if (s[i].dur_sec > stats->longest)  stats->longest  = s[i].dur_sec;
            }
        }
        *out = s;
        return cap;
    }

    double ibi = 60.0 / (double)grid->bpm;
    if (ibi < 0.05 || ibi > 4.0) return -1;
    double min_shot = ibi * (double)cfg.min_shot_beats;
    double max_shot = ibi * (double)cfg.max_shot_beats;
    if (max_shot < min_shot) max_shot = min_shot;

    int cap = grid->n + 8;
    wb_sched_syllable *shots = (wb_sched_syllable *)malloc((size_t)cap * sizeof *shots);
    int *gidx = (int *)malloc((size_t)cap * sizeof(int));
    if (!shots || !gidx) { free(shots); free(gidx); return -1; }

    int n = 0;
    unsigned rng = cfg.seed ? cfg.seed : 1u;
    int i = 0;
    while (i < grid->n) {
        float t0 = grid->times[i];
        if (t0 >= total_seconds) break;

        /* How long SHOULD this shot be? If a syllable is still sounding, its
         * length is the material's opinion, and overriding it is how you get
         * a cut that lands in the middle of a word. */
        int si = syl_at(syl, n_syl, t0);
        double want;
        int held = 0;
        if (si >= 0) {
            float syl_end = syl[si].start_sec + syl[si].dur_sec;
            double remaining = (double)(syl_end - t0);
            if (remaining > max_shot) {
                /* The syllable outlasts a shot, so the shot must end before
                 * it. Pinning every such shot to exactly max_shot is what
                 * made a dense vocal track render as a flipbook: the seed was
                 * consulted ONLY in the silence branch, which a track with
                 * singing in every beat never reaches - so a different seed
                 * produced byte-identical cuts (caught by mutation testing).
                 *
                 * Vary the CLAMP between min_shot and max_shot. The material
                 * is respected either way (the shot still ends before the
                 * syllable does); only the rhythm changes. */
                double r = (double)(rnd_next(&rng) % 1000u) / 1000.0;
                want = min_shot + r * (max_shot - min_shot);
            }
            else if (remaining > min_shot) { want = remaining; held = 1; }
            else {
                /* shorter than a min shot: extend to the next grid slot so we
                 * never cut mid-syllable, unless that runs past the piece. */
                int j = i + 1;
                while (j < grid->n && grid->times[j] - t0 < min_shot - 1e-6f) j++;
                double next = (j < grid->n) ? (double)grid->times[j]
                                            : (double)(t0 + min_shot);
                want = next - (double)t0;
                if (want < min_shot) want = min_shot;
            }
        } else {
            /* silence: vary the shot length so the piece does not read as a
             * flipbook. Deterministic, so renders stay comparable. */
            double r = (double)(rnd_next(&rng) % 1000u) / 1000.0;
            want = min_shot + r * (max_shot - min_shot);
        }

        /* How many grid slots is that? Cuts must land ON the grid, so the shot
         * ends at the first grid time at or after t0+want. This is what makes
         * the shots non-overlapping and grid-aligned at the same time. */
        int j = i;
        double t0d = (double)t0;
        while (j < grid->n && (double)grid->times[j] < t0d + want - 1e-6f) j++;
        if (j <= i) j = i + 1;                 /* always advance at least one */
        if (j >= grid->n) j = grid->n;         /* last shot runs to the end */

        float t1 = (j < grid->n) ? grid->times[j] : total_seconds;
        float dur = t1 - t0;
        if (dur < frame) dur = frame;
        if (t0 + dur > total_seconds) dur = total_seconds - t0;
        if (dur < frame) break;                /* nothing left for a real shot */                /* nothing left for a real shot */

        shots[n].start_sec = t0;
        shots[n].dur_sec   = dur;
        shots[n].midi_note = (si >= 0) ? syl[si].midi_note : 0;
        gidx[n] = i;
        n++;
        i = j;
        if (n >= cap) break;
    }

    if (n <= 0) { free(shots); free(gidx); return -1; }

    if (stats) {
        stats->n = n;
        stats->capacity = cap;
        stats->grid_index = gidx;
        stats->shortest = shots[0].dur_sec;
        stats->longest  = shots[0].dur_sec;
        for (int k = 0; k < n; k++) {
            if (shots[k].dur_sec < stats->shortest) stats->shortest = shots[k].dur_sec;
            if (shots[k].dur_sec > stats->longest)  stats->longest  = shots[k].dur_sec;
            if (gidx[k] >= 0) {
                /* which subdivision of the bar this beat index is: a beat at
                 * an even index from a downbeat is a downbeat in 4/4 */
                if (gidx[k] % 4 == 0) stats->on_beat++;
                else stats->subdivided++;
            }
            if (shots[k].dur_sec > max_shot + 1e-4f) stats->held++;
        }
    } else {
        free(gidx);
    }
    *out = shots;
    return n;
}

void wb_sched_free(wb_sched_syllable *shots) { free(shots); }
