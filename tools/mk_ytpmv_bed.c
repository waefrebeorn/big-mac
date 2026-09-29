
#include <stdio.h>
#include <string.h>
#include "wbus/wbus_ytpmv_audio.h"
#include "wbus/wbus_samplelib.h"

/* R172: a real 4-second YTPMV audio bed over a simple chord progression,
 * using the library's own pitch tags. */
int main(void) {
    /* a minor-ish progression in semitones from the root */
    const int prog[8] = { 0, 0, 3, 3, 5, 5, 7, 10 };
    const char *chars[2] = { "bart", "spongebob" };
    wb_yta_event ev[8];
    memset(ev, 0, sizeof ev);
    for (int i = 0; i < 8; i++) {
        snprintf(ev[i].character, sizeof ev[i].character, "%s", chars[i % 2]);
        ev[i].start_sec = 0.5f * (float)i;
        ev[i].dur_sec   = 0.55f;                 /* slight overlap = legato */
        ev[i].midi_note = 45 + prog[i];          /* A2-ish register */
        ev[i].gain      = 0.8f;
    }
    wb_yta_stats st;
    int rc = wb_yta_build("/tmp/ytpmv_bed.wav", ev, 8, 44100, 44100 * 5, &st);
    printf("rc=%d\n", rc);
    printf("  events=%d placed=%d exact=%d substituted=%d missing=%d\n",
           st.events, st.placed, st.exact_pitch, st.substituted, st.missing);
    printf("  frames=%d (%.2fs)  pre-limit peak=%.3f rms=%.4f\n",
           st.total_frames, st.total_frames / 44100.0, st.peak, st.rms);
    printf("  pitch substitutions totalled %d semitones\n", st.shifted_semitones);
    return rc == 0 ? 0 : 1;
}
