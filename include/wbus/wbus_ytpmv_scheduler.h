/* wbus_ytpmv_scheduler.h — R176: turn a phoneme track into a CUT list.
 *
 * The gap this fills was found by running mk_ytpmv on real audio and reading
 * what it produced. It analyses 25 phonemes, quantizes them to the beat grid,
 * and then hands that to ffmpeg as a cut list. Measured on a 120 BPM groove:
 *
 *   start    dur      overlap with the previous clip
 *   0.000   0.125
 *   0.008   0.125     117 ms   <-- same slot
 *   0.116   0.125      17 ms
 *   0.128   0.125     113 ms   <-- same slot
 *   0.238   0.124      15 ms
 *   0.244   0.124     118 ms   <-- same slot
 *
 * 20 of 24 adjacent pairs overlap, most by ~110 ms. The quantizer is working
 * correctly - every segment lands on a subdivision - but it is quantizing
 * PHONEMES, and a phoneme track is not a cut list. Two phonemes that share a
 * beat are two sounds inside one shot, and a cut drawn between them is a cut
 * you cannot see.
 *
 * So: the phoneme track says WHEN there is singing. This module decides WHERE
 * to cut, by walking the beat grid and choosing a shot length per beat.
 *
 * Design rules, each of which is a gate check:
 *   1. Cuts land on the grid. A cut that misses the beat is the single most
 *      audible way for a cut-along piece to sound wrong.
 *   2. Cuts do NOT overlap. Shot N ends where shot N+1 begins, or the cut is
 *      invisible - which is the defect above, reproduced.
 *   3. Shot length VARIES. A constant 0.5 s shot reads as a flipbook, not a
 *      edit. The variation is deterministic, so a render is reproducible.
 *   4. A held shot is allowed. When the material is a single long phoneme, the
 *      honest answer is to hold, not to invent cuts.
 *   5. No shot is shorter than one frame. A zero-length shot is a dropped
 *      frame, not a cut.
 */

#ifndef WBUS_YTPMV_SCHEDULER_H
#define WBUS_YTPMV_SCHEDULER_H

#include "wbus/wbus_ytpmv_beatmap.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float start_sec;
    float dur_sec;
    int   midi_note;   /* 0 = any pitch */
} wb_sched_syllable;

typedef struct {
    int    n;
    int    capacity;
    int   *grid_index;  /* beat index each shot starts on, or -1 */
    int    on_beat;     /* shots that land on a whole beat       */
    int    subdivided;  /* shots that land on a subdivision     */
    int    held;        /* shots held because the material is long */
    float  shortest;
    float  longest;
} wb_sched_result;

/* Defaults tuned against a 120 BPM groove; all are ratios of the beat so they
 * transfer to any tempo. */
typedef struct {
    float min_shot_beats;   /* floor on a shot, in beats          */
    float max_shot_beats;   /* ceiling on a shot, in beats        */
    int   prefer_downbeats; /* 1 = cut on beats, 0 = allow 1/2, 1/4 */
    unsigned seed;          /* variation seed; fixed = reproducible */
} wb_sched_cfg;

wb_sched_cfg wb_sched_defaults(void);

/* Build a cut list from a syllable track and a beat grid.
 * `grid` is a wb_ytpmv_beatgrid; if it is not usable the syllable times are
 * used as-is and the result is reported, because refusing to schedule is worse
 * than scheduling without a grid.
 * Returns the number of shots written (>=0), or -1 on bad arguments. */
int wb_sched_build(const wb_sched_cfg *cfg,
                   const wb_ytpmv_beatgrid *grid,
                   const wb_sched_syllable *syl, int n_syl,
                   float total_seconds, float fps,
                   wb_sched_syllable **out, wb_sched_result *stats);

void wb_sched_free(wb_sched_syllable *shots);

#ifdef __cplusplus
}
#endif
#endif /* WBUS_YTPMV_SCHEDULER_H */
