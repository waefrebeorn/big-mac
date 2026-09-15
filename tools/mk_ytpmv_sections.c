/* mk_ytpmv_sections.c — Analyze MIDI structure for video section switching.
 * Outputs a JSON file with section boundaries and recommended video clips.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "wbus/wbus_smf.h"

int main(int argc, char **argv) {
    if (argc < 2) {
        printf("Usage: %s <input.mid>\n", argv[0]);
        return 1;
    }

    wb_smf *midi = wb_smf_load(argv[1]);
    if (!midi) { printf("Cannot load MIDI\n"); return 1; }

    int n = wb_smf_note_count(midi);
    const wb_note *notes = wb_smf_notes(midi);

    // Divide into 4-second windows, compute avg pitch and density
    float total_dur = 0;
    for (int i = 0; i < n; i++) {
        float end = notes[i].start + notes[i].dur;
        if (end > total_dur) total_dur = end;
    }

    int window_sec = 4;
    int n_windows = (int)(total_dur / window_sec) + 1;

    printf("{\"duration\": %.1f, \"sections\": [\n", total_dur);

    int section_start = 0;
    int section_id = 0;
    float prev_avg_pitch = 0;
    int prev_density = 0;

    for (int w = 0; w < n_windows; w++) {
        float t_start = w * window_sec;
        float t_end = t_start + window_sec;

        // Count notes and avg pitch in this window
        int count = 0;
        float pitch_sum = 0;
        int min_pitch = 999, max_pitch = 0;

        for (int i = 0; i < n; i++) {
            if (notes[i].start >= t_start && notes[i].start < t_end) {
                count++;
                pitch_sum += notes[i].pitch;
                if (notes[i].pitch < min_pitch) min_pitch = notes[i].pitch;
                if (notes[i].pitch > max_pitch) max_pitch = notes[i].pitch;
            }
        }

        float avg_pitch = count > 0 ? pitch_sum / count : 0;
        int density = count;
        int pitch_range = max_pitch - min_pitch;

        // Detect section change: significant change in density or pitch
        int changed = 0;
        if (w > 0) {
            if (abs(density - prev_density) > 5) changed = 1;
            if (fabs(avg_pitch - prev_avg_pitch) > 3 && avg_pitch > 0 && prev_avg_pitch > 0) changed = 1;
            if (w - section_start >= 3) changed = 1; // force change every 12s max
        }

        if (changed && w > 0) {
            printf("  {\"id\": %d, \"start\": %.1f, \"end\": %.1f, \"density\": %d, \"avg_pitch\": %.0f, \"pitch_range\": %d},\n",
                   section_id, (section_start) * window_sec, t_start, prev_density, prev_avg_pitch, pitch_range);
            section_start = w;
            section_id++;
        }

        if (count > 0) {
            prev_avg_pitch = avg_pitch;
            prev_density = density;
        }
    }

    // Last section
    printf("  {\"id\": %d, \"start\": %.1f, \"end\": %.1f, \"density\": %d, \"avg_pitch\": %.0f}\n",
           section_id, section_start * window_sec, total_dur, prev_density, prev_avg_pitch);

    printf("]}\n");

    wb_smf_free(midi);
    return 0;
}
