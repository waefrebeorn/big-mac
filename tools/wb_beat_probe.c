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
static float *read_wav_mono(const char *path, int *n_out, int *sr_out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    unsigned char h[12];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) {
        fclose(f); return NULL;
    }
    int ch = 0, bits = 0, have = 0;
    long rate = 0;
    for (;;) {
        unsigned char c[8];
        if (fread(c, 1, 8, f) != 8) break;
        uint32_t sz = (uint32_t)c[4] | ((uint32_t)c[5] << 8) |
                      ((uint32_t)c[6] << 16) | ((uint32_t)c[7] << 24);
        if (!memcmp(c, "fmt ", 4) && sz >= 16) {
            unsigned char b[16];
            if (fread(b, 1, 16, f) != 16) break;
            ch = b[2] | (b[3] << 8);
            rate = (long)b[4] | ((long)b[5] << 8) | ((long)b[6] << 16) | ((long)b[7] << 24);
            bits = b[14] | (b[15] << 8);
            have = 1;
            if (sz > 16) fseek(f, (long)(sz - 16), SEEK_CUR);
        } else if (!memcmp(c, "data", 4)) {
            if (!have || ch < 1 || bits != 16) { fclose(f); return NULL; }
            int n = (int)(sz / 2 / ch);
            if (n <= 0) { fclose(f); return NULL; }
            int16_t *raw = (int16_t *)malloc((size_t)n * ch * sizeof(int16_t));
            if (!raw) { fclose(f); return NULL; }
            if (fread(raw, sizeof(int16_t) * (size_t)ch, (size_t)n, f) != (size_t)n) {
                free(raw); fclose(f); return NULL;
            }
            fclose(f);
            float *m = (float *)malloc((size_t)n * sizeof(float));
            if (!m) { free(raw); return NULL; }
            for (int i = 0; i < n; i++) m[i] = raw[i * ch] / 32768.0f;
            free(raw);
            *n_out = n; *sr_out = (int)rate;
            return m;
        } else {
            if (fseek(f, (long)sz + (sz & 1), SEEK_CUR) != 0) break;
        }
    }
    fclose(f);
    return NULL;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <file.wav>\n", argv[0]);
        return 2;
    }
    int n = 0, sr = 0;
    float *a = read_wav_mono(argv[1], &n, &sr);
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
