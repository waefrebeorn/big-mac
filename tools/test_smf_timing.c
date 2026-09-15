/* test_smf_timing.c -- test per-track MIDI timing from wb_smf_load */
#include <stdio.h>
#include <stdlib.h>
#include "wbus/wbus_smf.h"

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "Usage: %s <file.mid>\n", argv[0]); return 1; }

    wb_smf *sm = wb_smf_load(argv[1]);
    if (!sm) { fprintf(stderr, "Failed to load %s\n", argv[1]); return 1; }

    printf("Tracks: %d, Total notes: %d, Duration: %.1fs, BPM: %.1f, TPQN: %d\n\n",
           wb_smf_track_count(sm), wb_smf_note_count(sm),
           wb_smf_duration(sm), wb_smf_bpm(sm), wb_smf_tpqn(sm));

    int ntracks = wb_smf_track_count(sm);
    for (int ti = 0; ti < ntracks; ti++) {
        int nc = wb_smf_track_note_count(sm, ti);
        const wb_note *notes = wb_smf_track_notes(sm, ti);
        if (nc == 0) {
            printf("Track %d: empty\n\n", ti);
            continue;
        }
        int min_p = notes[0].pitch, max_p = notes[0].pitch;
        double min_t = notes[0].start, max_t = notes[0].start + notes[0].dur;
        for (int i = 1; i < nc; i++) {
            if (notes[i].pitch < min_p) min_p = notes[i].pitch;
            if (notes[i].pitch > max_p) max_p = notes[i].pitch;
            double end = notes[i].start + notes[i].dur;
            if (notes[i].start < min_t) min_t = notes[i].start;
            if (end > max_t) max_t = end;
        }
        printf("Track %d: %d notes, MIDI %d-%d, time %.3fs-%.1fs\n",
               ti, nc, min_p, max_p, min_t, max_t);

        /* Show first 5 notes */
        int show = nc < 8 ? nc : 5;
        for (int i = 0; i < show; i++) {
            printf("  [%3d] MIDI %3d vel=%3d  start=%7.3fs  dur=%.3fs\n",
                   i, notes[i].pitch, notes[i].vel, notes[i].start, notes[i].dur);
        }
        if (nc > 8) {
            printf("  ...\n");
            for (int i = nc-2; i < nc; i++) {
                printf("  [%3d] MIDI %3d vel=%3d  start=%7.3fs  dur=%.3fs\n",
                       i, notes[i].pitch, notes[i].vel, notes[i].start, notes[i].dur);
            }
        }
        printf("\n");
    }

    wb_smf_free(sm);
    return 0;
}
