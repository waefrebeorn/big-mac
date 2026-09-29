/* wb_beat_probe.c — print a beat-grid verdict for a WAV file.
 *
 * R163 companion to wb_beatgrid.c. The point of the module is to REFUSE
 * material that has no usable pulse, so this needs to be runnable against
 * real files rather than only synthetic click tracks.
 *
 * Usage: wb_beat_probe <file.wav>
 * Exit:  0 if the grid is VALID, 1 if WEAK/NONE, 2 on error.
 *
 * Deliberately prints the verdict on every run. A tool that silently exits
 * non-zero tells you nothing about WHY, and "this file has no beat" is the
 * most useful thing it can say.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "wbus.h"
#include <stdint.h>

#include "wbus/wbus_beatgrid.h"

static const char *verdict_name(wb_beat_verdict v) {
    switch (v) {
        case WBT_VERDICT_VALID: return "VALID";
        case WBT_VERDICT_WEAK:  return "WEAK";
        default:                return "NONE";
    }
}

/* Minimal 16-bit PCM WAV reader. Returns malloc'd mono float. */

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <file.wav>\n", argv[0]);
        return 2;
    }
    int n = 0, sr = 0;
    /* R183: the shared reader. Nine tools had their own RIFF parser; this one
     * was linked against the core and could have used the library all along. */
    uint32_t n32 = 0;
    float *a = wb_wav_read_mono(argv[1], &sr, &n32);
    n = (int)n32;
    if (!a) {
        fprintf(stderr, "%s: not a readable 16-bit PCM WAV\n", argv[1]);
        return 2;
    }
    printf("file      : %s\n", argv[1]);
    printf("duration  : %.1f s  (%d samples @ %d Hz)\n",
           (double)n / (double)sr, n, sr);

    wb_beat_analysis a2;
    int rc = wb_beat_analyze(a, n, sr, &a2);
    if (rc != 0) {
        printf("verdict   : NONE (analysis failed - audio too short or degenerate)\n");
        free(a);
        return 1;
    }
    printf("bpm       : %.1f\n", a2.bpm);
    printf("comb_peak : %.4f   (threshold %.2f)\n", a2.comb_peak, WBT_BEAT_COMB_MIN);
    printf("octave_mg : %.4f\n", a2.octave_margin);
    printf("cmlt      : %.4f   (continuity, threshold %.2f)\n", a2.cmlt, WBT_BEAT_CMLT_MIN);
    printf("phase     : %.4f   (beats vs midpoints, threshold %.2f)\n",
           a2.phase_ratio, WBT_BEAT_PHASE_MIN);
    printf("boundary  : %s%s\n", a2.boundary_lock ? "YES (argmax hit the search limit)" : "no",
           a2.boundary_lock ? " - tempo is not trustworthy" : "");
    printf("verdict   : %s\n", verdict_name(a2.verdict));
    if (a2.verdict != WBT_VERDICT_VALID) {
        printf("\n-> Do NOT cut to this grid. A tempo was produced but the\n"
               "   material has no usable pulse%s.\n",
               a2.boundary_lock ? " (and the estimate is boundary-locked)" : "");
    } else {
        printf("\n-> Grid is usable for beat-aligned cutting.\n");
    }
    free(a);
    return a2.verdict == WBT_VERDICT_VALID ? 0 : 1;
}
