/* wb_word_splice.c — Word Splicing Arranger for Big Mac.
 *
 * Takes sliced speech segments (from wb_sample_slice) and arranges them
 * rhythmically to match a target beat pattern.
 *
 * This is the core "intelligence" of YTPMV speech arrangement:
 * - Input: segments (words/phrases with timing) + target BPM + pattern
 * - Output: arranged events (which segment plays when, at what speed/pitch)
 *
 * Usage: wb_word_splice <segments.csv> <output_events.csv> --bpm N --pattern PATTERN
 *
 * segments.csv: index,start_sec,end_sec,duration,rms,filename
 *   (output from wb_sample_slice)
 *
 * pattern: a string like "0123" or "0,1,0,2" referencing segment indices
 *   - Each character = one beat position
 *   - Numbers = which segment to play
 *   - '.' or '-' = silence/rest
 *   - '*' = repeat previous
 *
 * output_events.csv: segment_idx,start_sec,dur_sec,speed,pitch_shift
 *
 * Example:
 *   wb_word_splice ted_slices.csv arranged.csv --bpm 122.5 --pattern "0,1,2,3,0,1,2,3"
 *   -> arranges "pizza in the morning pizza at supertime" in a 4-beat loop
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>

#define MAX_SEGMENTS 64
#define MAX_EVENTS 4096

typedef struct {
    int index;
    float start_sec, end_sec, duration, rms;
    char filename[256];
    char label[64];
} slice_segment_t;

typedef struct {
    int segment_idx;
    float start_sec, dur_sec;
    float speed;        /* playback speed multiplier */
    float pitch_shift;  /* semitones */
    float volume;       /* 0..1 */
} arranged_event_t;

static slice_segment_t segments[MAX_SEGMENTS];
static int n_segments = 0;
static arranged_event_t events[MAX_EVENTS];
static int n_events = 0;

/* Parse segments CSV (from wb_sample_slice output) */
static int load_segments(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n")] = 0;
        if (line[0] == '#' || line[0] == '\0') continue;
        
        slice_segment_t *s = &segments[n_segments];
        char filename[256], label[64];
        /* Parse: index,start_sec,end_sec,duration,rms,filename */
        if (sscanf(line, "%d,%f,%f,%f,%f,%s",
                   &s->index, &s->start_sec, &s->end_sec,
                   &s->duration, &s->rms, filename) >= 5) {
            strncpy(s->filename, filename, 255);
            snprintf(s->label, 64, "seg%d", s->index);
            n_segments++;
            if (n_segments >= MAX_SEGMENTS) break;
        }
    }
    fclose(f);
    return 0;
}

/* Parse a pattern string like "0,1,2,3,0,1,2,3" or "01230123" */
static int parse_pattern(const char *pattern, int *indices, int max_len) {
    int n = 0;
    const char *p = pattern;
    
    while (*p && n < max_len) {
        if (*p == '.' || *p == '-' || *p == ' ') {
            /* Rest/silence */
            indices[n++] = -1;
            p++;
        } else if (*p == '*') {
            /* Repeat previous */
            indices[n] = (n > 0) ? indices[n-1] : -1;
            n++;
            p++;
        } else if (*p >= '0' && *p <= '9') {
            /* Parse number (could be multi-digit) */
            int val = 0;
            while (*p >= '0' && *p <= '9') {
                val = val * 10 + (*p - '0');
                p++;
            }
            indices[n++] = val;
        } else {
            p++; /* skip unknown chars */
        }
    }
    
    return n;
}

/* Arrange segments to match a beat pattern */
static int arrange(float bpm, int *pattern, int pattern_len,
                   float total_duration, float swing, int speech_mode) {
    n_events = 0;
    float beat_dur = 60.0f / bpm;
    
    float pos = 0.0f;
    int pattern_pos = 0;
    
    while (pos < total_duration && n_events < MAX_EVENTS) {
        int seg_idx = pattern[pattern_pos % pattern_len];
        
        if (seg_idx >= 0 && seg_idx < n_segments) {
            slice_segment_t *s = &segments[seg_idx];
            
            arranged_event_t *e = &events[n_events];
            e->segment_idx = seg_idx;
            
            /* Apply swing to odd beats */
            float swing_offset = (pattern_pos % 2 == 1) ? swing * beat_dur : 0;
            e->start_sec = pos + swing_offset;
            
            if (speech_mode) {
                /* Speech: play at natural speed, no pitch shift.
                 * Duration = original segment length, not beat grid.
                 * Word sits at beat position but keeps natural timing. */
                e->dur_sec = s->duration;
                e->speed = 1.0f;
                e->pitch_shift = 0.0f;
            } else {
                /* Musical: stretch/compress to fit beat grid */
                e->dur_sec = beat_dur;
                if (e->dur_sec > 0) {
                    e->speed = s->duration / e->dur_sec;
                    if (e->speed > 3.0f) e->speed = 3.0f;
                    if (e->speed < 0.3f) e->speed = 0.3f;
                } else {
                    e->speed = 1.0f;
                }
                /* Pitch compensation for speed change */
                e->pitch_shift = -12.0f * log2f(e->speed);
            }
            
            /* Volume based on segment energy */
            e->volume = fminf(1.0f, s->rms * 2.0f);
            
            n_events++;
        }
        
        pos += beat_dur;
        pattern_pos++;
    }
    
    return n_events;
}

/* Generate a rhythmic pattern from a string of words */
static int generate_pattern(const char *words, int *pattern, int max_len) {
    /* Parse space-separated word indices */
    int n = 0;
    const char *p = words;
    
    while (*p && n < max_len) {
        if (*p >= '0' && *p <= '9') {
            int val = 0;
            while (*p >= '0' && *p <= '9') {
                val = val * 10 + (*p - '0');
                p++;
            }
            pattern[n++] = val;
        } else if (*p == '.' || *p == '-' || *p == '_') {
            pattern[n++] = -1; /* rest */
            p++;
        } else {
            p++;
        }
    }
    
    return n;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <segments.csv> <output.csv> [options]\n", argv[0]);
        fprintf(stderr, "\nOptions:\n");
        fprintf(stderr, "  --bpm N          Target BPM (default 120)\n");
        fprintf(stderr, "  --pattern STR    Pattern like 0,1,2,3 or 0123\n");
        fprintf(stderr, "  --words STR      Space-separated indices: '0 1 2 3'\n");
        fprintf(stderr, "  --duration N     Total duration in seconds\n");
        fprintf(stderr, "  --swing F        Swing amount 0-0.5 (default 0)\n");
        fprintf(stderr, "  --repeat N       Repeat pattern N times\n");
        fprintf(stderr, "  --speech         Speech mode: no pitch shift, natural timing\n");
        fprintf(stderr, "\nExample:\n");
        fprintf(stderr, "  %s ted_slices.csv arranged.csv --bpm 122.5 --pattern 0,1,2,3 --speech --duration 30\n", argv[0]);
        return 1;
    }
    
    const char *input = argv[1], *output = argv[2];
    float bpm = 120.0f, swing = 0.0f, duration = 30.0f;
    int pattern_indices[256];
    int pattern_len = 0;
    int repeat = 1;
    
    int speech_mode = 0;
    
    /* Parse options */
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--bpm") == 0 && i+1 < argc) {
            bpm = atof(argv[++i]);
        } else if (strcmp(argv[i], "--pattern") == 0 && i+1 < argc) {
            pattern_len = parse_pattern(argv[++i], pattern_indices, 256);
        } else if (strcmp(argv[i], "--words") == 0 && i+1 < argc) {
            pattern_len = generate_pattern(argv[++i], pattern_indices, 256);
        } else if (strcmp(argv[i], "--duration") == 0 && i+1 < argc) {
            duration = atof(argv[++i]);
        } else if (strcmp(argv[i], "--swing") == 0 && i+1 < argc) {
            swing = atof(argv[++i]);
        } else if (strcmp(argv[i], "--repeat") == 0 && i+1 < argc) {
            repeat = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--speech") == 0) {
            speech_mode = 1;
        }
    }
    
    /* Default pattern if none specified */
    if (pattern_len == 0) {
        /* Default: play all segments in order */
        pattern_len = n_segments;
        for (int i = 0; i < pattern_len; i++)
            pattern_indices[i] = i;
    }
    
    /* Expand repeat */
    int expanded[4096];
    int expanded_len = 0;
    for (int r = 0; r < repeat && expanded_len < 4096; r++) {
        for (int i = 0; i < pattern_len && expanded_len < 4096; i++) {
            expanded[expanded_len++] = pattern_indices[i];
        }
    }
    
    printf("Word Splice Arranger\n");
    printf("  Loading segments from: %s\n", input);
    
    if (load_segments(input) != 0) {
        fprintf(stderr, "Cannot load %s\n", input);
        return 1;
    }
    
    printf("  %d segments loaded\n", n_segments);
    for (int i = 0; i < n_segments; i++) {
        printf("    [%d] %.3fs (RMS %.3f) -> %s\n",
               segments[i].index, segments[i].duration,
               segments[i].rms, segments[i].filename);
    }
    
    printf("  BPM: %.1f, Pattern: ", bpm);
    for (int i = 0; i < pattern_len; i++) {
        if (expanded[i] < 0) printf(". ");
        else printf("%d ", expanded[i]);
    }
    printf("\n");
    
    /* Arrange */
    int n = arrange(bpm, expanded, expanded_len, duration, swing, speech_mode);
    
    printf("  Arranged %d events\n", n);
    
    /* Write output CSV */
    FILE *f = fopen(output, "w");
    if (!f) {
        fprintf(stderr, "Cannot open %s\n", output);
        return 1;
    }
    
    fprintf(f, "# Word-spliced arrangement\n");
    fprintf(f, "# BPM: %.1f, Duration: %.1fs, Events: %d\n", bpm, duration, n);
    fprintf(f, "segment_idx,start_sec,dur_sec,speed,pitch_shift,volume,filename\n");
    
    for (int i = 0; i < n; i++) {
        arranged_event_t *e = &events[i];
        slice_segment_t *s = &segments[e->segment_idx];
        fprintf(f, "%d,%.4f,%.4f,%.3f,%.2f,%.3f,%s\n",
                e->segment_idx, e->start_sec, e->dur_sec,
                e->speed, e->pitch_shift, e->volume, s->filename);
        printf("    t=%.3fs: seg%d (%.2fx speed, %+.1fst, vol=%.2f)\n",
               e->start_sec, e->segment_idx, e->speed, e->pitch_shift, e->volume);
    }
    
    fclose(f);
    printf("  Written: %s\n", output);
    
    return 0;
}
