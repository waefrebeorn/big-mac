/* wbus_ytpmv_beatmap.h — R174: a beat grid you are allowed to cut on.
 *
 * There are five beat subsystems in this repo. Measured on real audio, they
 * fall into two groups:
 *
 *   TRUSTWORTHY, but gives only a tempo and a VERDICT:
 *     wb_beat_analyze()  (wb_beatgrid.c, R165) - comb filter + CMLt + phase.
 *     On a real 120 BPM drum loop: 120.2 bpm, VALID. On a talk-over-music intro:
 *     184.6 bpm, WEAK, correctly refusing. It can say NO.
 *
 *   UNUSABLE for beat-aligned cutting, but gives TIMES:
 *     wb_ytpmv_detect_beats()  (wb_ytpmv_sync.c) - energy-flux onsets.
 *     On the same 120 BPM loop it returned 73 beats in 8 s (16 are correct) and
 *     reported 202.2 bpm. Those are ONSET spikes: every hi-hat, plus the kick
 *     and snare that land on the same instant. Snapping cuts to them would put
 *     cuts on eighth-notes and report a tempo nobody wrote.
 *
 * So the piece that was missing is a grid: take the tempo the comb estimator
 * verified, find its PHASE against the actual onsets, and emit real beat times.
 *
 * Two rules this module exists to enforce:
 *   1. A grid is only produced when the verdict is VALID. WEAK is not a
 *      maybe - wb_beat_analyze can tell the difference and a renderer that
 *      ignores the answer will confidently cut to garbage.
 *   2. A refused grid is reported as refused, never silently returned empty.
 */

#ifndef WBUS_YTPMV_BEATMAP_H
#define WBUS_YTPMV_BEATMAP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float    *times;        /* beat times in seconds, ascending      */
    int       n;           /* number of beats                      */
    float     bpm;         /* verified tempo                        */
    float     phase;       /* offset of beat 0, seconds             */
    int       usable;      /* 1 only if the verdict was VALID       */
    int       verdict;     /* the wb_beat_verdict that was returned */
} wb_ytpmv_beatgrid;

typedef struct {
    float  threshold;      /* onset sensitivity; 0.5 was sane on drums */
    int    max_beats;      /* 0 = no cap                            */
} wb_ytpmv_beatgrid_cfg;

/* Defaults: the values that behaved on the drum loop. */
wb_ytpmv_beatgrid_cfg wb_ytpmv_beatgrid_defaults(void);

/* Build a grid from mono audio.
 * Returns 0 on success (check grid->usable), -1 on bad arguments.
 * When the verdict is not VALID, grid is filled with usable=0 and the reason
 * in `verdict`; `times` is NULL. That is the honest answer, not a failure. */
int wb_ytpmv_beatgrid_build(const float *mono, int n, int sr,
                            const wb_ytpmv_beatgrid_cfg *cfg,
                            wb_ytpmv_beatgrid *out);

void wb_ytpmv_beatgrid_free(wb_ytpmv_beatgrid *g);

/* Snap a time to the nearest beat. Returns `t` unchanged when the grid is not
 * usable or is empty, so callers never have to branch. */
float wb_ytpmv_beatgrid_snap(const wb_ytpmv_beatgrid *g, float t);

/* Distance in seconds from `t` to the nearest beat (0 if snapped exactly). */
float wb_ytpmv_beatgrid_distance(const wb_ytpmv_beatgrid *g, float t);

const char *wb_ytpmv_beatgrid_verdict_name(int verdict);

#ifdef __cplusplus
}
#endif
#endif /* WBUS_YTPMV_BEATMAP_H */
