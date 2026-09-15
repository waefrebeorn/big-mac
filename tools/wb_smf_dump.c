/* wb_smf_dump.c -- dump per-track MIDI notes as CSV using wb_smf_load.
 * Usage: wb_smf_dump <file.mid>
 * Output: per-track CSV to stdout, separated by "--- TRACK N ---"
 */
#include <stdio.h>
#include "wbus/wbus_smf.h"

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "Usage: %s <file.mid>\n", argv[0]); return 1; }
    
    wb_smf *sm = wb_smf_load(argv[1]);
    if (!sm) { fprintf(stderr, "Cannot load\n"); return 1; }
    
    int ntracks = wb_smf_track_count(sm);
    for (int ti = 0; ti < ntracks; ti++) {
        int nc = wb_smf_track_note_count(sm, ti);
        const wb_note *notes = wb_smf_track_notes(sm, ti);
        printf("--- TRACK %d %d ---\n", ti, nc);
        for (int i = 0; i < nc; i++) {
            printf("%d %.6f %.6f %d\n", notes[i].pitch, notes[i].start, notes[i].dur, notes[i].vel);
        }
    }
    
    wb_smf_free(sm);
    return 0;
}
