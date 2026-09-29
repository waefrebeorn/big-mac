
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "wbus/wbus_compositor.h"
#include "wbus/wbus_samplelib.h"
#include "wbus/wbus_toolpath.h"

int main(void) {
    const wb_slib_entry *t = NULL;
    for (int note = 40; note <= 80 && !t; note++)
        t = wb_slib_find(WB_SLIB_AUDIO, "bart", note, 0);
    const wb_slib_entry *e = t ? t : wb_slib_find(WB_SLIB_AUDIO, "bart", 0, 0);
    if (!e) { printf("no bart sample\n"); return 1; }
    printf("resolved: %s\n  series=%s index=%d midi=%d\n", e->path, e->series, e->index, e->midi);

    wb_ytpmv_bank bank;
    wb_ytpmv_bank_init(&bank);
    int add = wb_ytpmv_bank_add_midi(&bank, e->path, 0.0f, 0.5f, e->midi ? e->midi : 60);
    printf("bank_add -> %d  n_samples=%d rate=%.0f\n", add, bank.n_samples, bank.sample_rate);
    if (add < 0) return 1;

    int rc = wb_ytpmv_bank_load_sample(&bank, 0, wb_tool_path("ffmpeg"));
    printf("bank_load_sample -> %d\n", rc);
    wb_ytpmv_sample *s = &bank.samples[0];
    printf("  name=%.60s\n  frames=%d dur=%.3f midi=%d pitch_hz=%.1f range=%.1f\n",
           s->name, s->audio_frames, s->duration, s->midi_note, s->pitch_hz,
           s->usable_range_semitones);
    if (s->audio_data && s->audio_frames > 0) {
        double sum = 0, peak = 0;
        for (int i = 0; i < s->audio_frames; i++) {
            double v = s->audio_data[i];
            sum += v * v;
            if (fabs(v) > peak) peak = fabs(v);
        }
        printf("  rms=%.5f peak=%.5f  (silent=%.0f)\n",
               sqrt(sum / s->audio_frames), peak, peak < 1e-6 ? 1 : 0);
    } else {
        printf("  NO AUDIO DATA (frames=%d ptr=%p)\n", s->audio_frames, (void*)s->audio_data);
    }

    /* Does pitch selection work off this bank? */
    float ratio = 0;
    int sel = wb_ytpmv_bank_select(&bank, 64, &ratio);
    printf("bank_select(midi 64) -> %d ratio=%.4f\n", sel, ratio);
    return 0;
}
