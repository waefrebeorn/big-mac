/* wb_midi_render.c -- render a .mid file to WAV using wb_smf_load timing.
 * Uses sine wave synth so we can verify the MIDI parser timing is correct.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "wbus/wbus_smf.h"

#define SR 44100

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <in.mid> <out.wav>\n", argv[0]);
        return 1;
    }

    wb_smf *sm = wb_smf_load(argv[1]);
    if (!sm) { fprintf(stderr, "Cannot load %s\n", argv[1]); return 1; }

    int n = wb_smf_note_count(sm);
    double dur = wb_smf_duration(sm);
    const wb_note *notes = wb_smf_notes(sm);

    fprintf(stderr, "Notes: %d, Duration: %.1fs\n", n, dur);

    int total = (int)((dur + 1.0) * SR);
    float *buf = calloc(total, sizeof(float));
    if (!buf) return 1;

    for (int i = 0; i < n; i++) {
        double freq = 440.0 * pow(2.0, (notes[i].pitch - 69.0) / 12.0);
        int ss = (int)(notes[i].start * SR);
        int es = (int)((notes[i].start + notes[i].dur) * SR);
        if (ss < 0 || ss >= total) continue;
        if (es > total) es = total;
        float vel = notes[i].vel / 127.0f * 0.3f;
        for (int s = ss; s < es; s++) {
            double t = (double)s / SR;
            double env = 1.0;
            double local_t = t - notes[i].start;
            if (local_t < 0.005) env = local_t / 0.005;
            double remain = (notes[i].start + notes[i].dur) - t;
            if (remain < 0.02) env = fmin(env, remain / 0.02);
            float val = (float)(sin(2.0 * M_PI * freq * t) * env * vel);
            buf[s] += val;
        }
    }

    /* Normalize */
    float peak = 0.0001f;
    for (int i = 0; i < total; i++) {
        float a = buf[i]; if (a < 0) a = -a;
        if (a > peak) peak = a;
    }
    float scale = 0.8f / peak;
    for (int i = 0; i < total; i++) buf[i] *= scale;

    /* Write WAV */
    FILE *f = fopen(argv[2], "wb");
    if (!f) { free(buf); return 1; }
    uint16_t nch = 1, bps = 16, code = 1, block = 2;
    uint32_t sr = SR, byterate = SR * 2;
    uint32_t dsize = (uint32_t)(total * 2);
    uint32_t fsize = 36 + dsize;
    fwrite("RIFF", 1, 4, f); fwrite(&fsize, 4, 1, f); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f);
    uint32_t fmtsz = 16; fwrite(&fmtsz, 4, 1, f);
    fwrite(&code, 2, 1, f);
    fwrite(&nch, 2, 1, f);
    fwrite(&sr, 4, 1, f);
    fwrite(&byterate, 4, 1, f);
    fwrite(&block, 2, 1, f);
    fwrite(&bps, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&dsize, 4, 1, f);
    for (int i = 0; i < total; i++) {
        int16_t s = (int16_t)(buf[i] * 32767.0f);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
    free(buf);
    wb_smf_free(sm);
    fprintf(stderr, "Written: %s\n", argv[2]);
    return 0;
}
