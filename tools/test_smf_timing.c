/* test_smf_timing.c -- test that wb_smf_load produces correct timing */
#include <stdio.h>
#include <stdlib.h>
#include "wbus/wbus_smf.h"

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "Usage: %s <file.mid>\n", argv[0]); return 1; }
    
    wb_smf *sm = wb_smf_load(argv[1]);
    if (!sm) { fprintf(stderr, "Failed to load %s\n", argv[1]); return 1; }
    
    int n = wb_smf_note_count(sm);
    double dur = wb_smf_duration(sm);
    
    printf("Duration: %.3fs, Notes: %d\n\n", dur, n);
    
    const wb_note *notes = wb_smf_notes(sm);
    
    /* Print first 30 notes */
    int limit = n < 30 ? n : 30;
    for (int i = 0; i < limit; i++) {
        printf("  [%4d] MIDI %3d vel=%3d  start=%7.3fs  dur=%.3fs\n",
               i, notes[i].pitch, notes[i].vel, notes[i].start, notes[i].dur);
    }
    if (n > limit) printf("  ... (%d more)\n", n - limit);
    
    wb_smf_free(sm);
    return 0;
}
