/* wbus_beatgrid.h — beat-grid VALIDITY analysis (R161).
 *
 * Distinct from wb_beat_grid.h's quantisation helpers: this decides whether
 * audio HAS a beat grid worth conforming to, before anything is cut to it.
 *
 * The point of this module is refusal. It is easy to emit a tempo number
 * from any audio; the valuable behaviour is saying "no usable pulse here" so
 * a cut is not silently aligned to audience laughter.
 */
#ifndef WBUS_BEATGRID_H
#define WBUS_BEATGRID_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* comb-filtered autocorrelation peak, normalised to lag-0 = 1, so it is a
 * correlation coefficient in [-1,1] and comparable across material.
 *
 * Measured reference ranges:
 *     beat clearly present ....... 0.80 - 0.87
 *     absent or deeply buried .... 0.03 - 0.16
 * Provisional threshold sits in the gap. Recalibrate on real music before
 * treating it as a production constant. */
#define WBT_BEAT_COMB_MIN 0.30f

/* R165: CMLt (mir_eval continuity) - fraction of the longest continuous run
 * of beats that carry an onset within 0.175 of the inter-beat interval.
 * Length-invariant, unlike comb_peak. */
#define WBT_BEAT_CMLT_MIN 0.25f

/* R165: onset strength at beats vs midpoints. Below 1.0 = off-phase, which is
 * the signature of a half-tempo artefact (Oya, ISMIR 2021). */
#define WBT_BEAT_PHASE_MIN 1.00f

typedef enum {
    WBT_VERDICT_NONE = 0,   /* no usable estimate (see boundary_lock)       */
    WBT_VERDICT_WEAK,       /* comb_peak below threshold: do NOT cut to this */
    WBT_VERDICT_VALID       /* safe to conform a cut list to                 */
} wb_beat_verdict;

typedef struct {
    float  bpm;              /* estimated tempo                             */
    float  comb_peak;        /* [-1,1] correlation; the tempo-peak strength  */
    /* R165 CMLt: fraction of beats in the LONGEST CONTINUOUS run that each
     * has a real onset within 0.175 of the inter-beat interval. This is the
     * metric the field actually uses (mir_eval CMLt, Davies C4DM-TR-09-06)
     * and it is LENGTH-INVARIANT BY CONSTRUCTION: it divides by total beat
     * count, so a 179 s track and its 8 s prefix score the same. comb_peak
     * is not - measured 0.673 on a truncated 8 s window and 0.297 on the same
     * file's full 179 s, which is what let a half-tempo artefact through. */
    float  cmlt;
    /* Phase test: mean onset strength AT grid points divided by the mean at
     * midpoints. Below 1.0 means the grid is off-phase (Oya ISMIR 2021). */
    float  phase_ratio;
    float  octave_margin;    /* best comb minus best double/half competitor   */
    int    boundary_lock;    /* argmax sat on the edge of the search range    */
    wb_beat_verdict verdict;
} wb_beat_analysis;

/* Analyse mono audio for a usable beat grid.
 * Returns 0 on success (check out->verdict), -1 on bad input. */
int wb_beat_analyze(const float *mono, int n, int sr, wb_beat_analysis *out);

#ifdef __cplusplus
}
#endif

#endif /* WBUS_BEATGRID_H */
