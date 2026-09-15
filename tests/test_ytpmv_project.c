/* test_ytpmv_project.c — Test YTPMV project model (R153).
 * Verifies the project data model works end-to-end.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>

/* Include the project model directly */
typedef struct {
    char name[64];
    float start_sec, end_sec, duration, rms;
} ytpmv_segment_t;

typedef struct {
    char name[64];
    char video_path[256];
    char audio_path[256];
    int root_midi;
    float pitch_hz;
    ytpmv_segment_t segments[256];
    int n_segments;
} ytpmv_source_t;

typedef struct {
    int note;
    float start_sec, duration_sec, velocity;
    int track;
} ytpmv_note_t;

typedef struct {
    int source_idx, segment_idx;
    float start_sec, duration_sec;
    int effect;
    float effect_param;
} ytpmv_edit_t;

typedef struct {
    ytpmv_source_t sources[16];
    int n_sources;
    ytpmv_note_t notes[16384];
    int n_notes;
    ytpmv_edit_t edits[16384];
    int n_edits;
    float bpm;
    int beats_per_bar;
    float duration_sec;
    int width, height, fps;
} ytpmv_project_t;

void ytpmv_project_init(ytpmv_project_t *p) {
    memset(p, 0, sizeof(*p));
    p->bpm = 120.0f;
    p->beats_per_bar = 4;
    p->duration_sec = 90.0f;
    p->width = 480;
    p->height = 480;
    p->fps = 30;
}

int ytpmv_add_source(ytpmv_project_t *p, const char *name,
                     const char *video, const char *audio, int root_midi) {
    if (p->n_sources >= 16) return -1;
    int idx = p->n_sources++;
    ytpmv_source_t *s = &p->sources[idx];
    strncpy(s->name, name, 63);
    strncpy(s->video_path, video, 255);
    strncpy(s->audio_path, audio, 255);
    s->root_midi = root_midi;
    s->pitch_hz = 440.0f * powf(2.0f, (root_midi - 69) / 12.0f);
    s->n_segments = 0;
    return idx;
}

int ytpmv_add_segment(ytpmv_project_t *p, int si, const char *name,
                      float start, float end, float rms) {
    if (si < 0 || si >= p->n_sources) return -1;
    ytpmv_source_t *s = &p->sources[si];
    if (s->n_segments >= 256) return -1;
    int idx = s->n_segments++;
    s->segments[idx].start_sec = start;
    s->segments[idx].end_sec = end;
    s->segments[idx].duration = end - start;
    s->segments[idx].rms = rms;
    strncpy(s->segments[idx].name, name, 63);
    return idx;
}

int ytpmv_add_note(ytpmv_project_t *p, int note, float start,
                   float dur, float vel, int track) {
    if (p->n_notes >= 16384) return -1;
    int idx = p->n_notes++;
    p->notes[idx].note = note;
    p->notes[idx].start_sec = start;
    p->notes[idx].duration_sec = dur;
    p->notes[idx].velocity = vel > 0 ? vel : 100;
    p->notes[idx].track = track;
    return idx;
}

int ytpmv_add_edit(ytpmv_project_t *p, int si, int seg,
                   float start, float dur, int effect) {
    if (p->n_edits >= 16384) return -1;
    int idx = p->n_edits++;
    p->edits[idx].source_idx = si;
    p->edits[idx].segment_idx = seg;
    p->edits[idx].start_sec = start;
    p->edits[idx].duration_sec = dur;
    p->edits[idx].effect = effect;
    return idx;
}

void ytpmv_quantize(ytpmv_project_t *p, float grid_sec) {
    for (int i = 0; i < p->n_notes; i++) {
        float pos = p->notes[i].start_sec;
        float quantized = roundf(pos / grid_sec) * grid_sec;
        float shift = quantized - pos;
        p->notes[i].start_sec = quantized;
        p->notes[i].duration_sec -= shift;
        if (p->notes[i].duration_sec < 0.01f)
            p->notes[i].duration_sec = grid_sec;
    }
}

static int tests_run = 0, tests_passed = 0;
#define ASSERT(c, m) do { tests_run++; if (c) { tests_passed++; printf("  PASS: %s\n", m); } else { printf("  FAIL: %s\n", m); } } while(0)

int main() {
    printf("=== YTPMV Project Model Tests ===\n\n");
    
    ytpmv_project_t proj;
    ytpmv_project_init(&proj);
    
    /* Test 1: Add sources */
    printf("Test 1: Add sources\n");
    int brian = ytpmv_add_source(&proj, "brian",
        "/Users/waefrebeorn/Documents/ytpmv-samples/brian_09s.mov",
        "/Users/waefrebeorn/Documents/ytpmv-samples/audio/brian_09s.wav", 81);
    ASSERT(brian >= 0, "Brian source added");
    
    int monkey = ytpmv_add_source(&proj, "monkey",
        "/Users/waefrebeorn/Documents/ytpmv-samples/monkey_woo_1s.mov",
        "/Users/waefrebeorn/Documents/ytpmv-samples/audio/monkey_woo_1s.wav", 83);
    ASSERT(monkey >= 0, "Monkey source added");
    
    int ted = ytpmv_add_source(&proj, "ted",
        "/Users/waefrebeorn/Documents/ytpmv-samples/ted_pizza_61s.mov",
        "/Users/waefrebeorn/Documents/ytpmv-samples/audio/ted_pizza_61s.wav", 83);
    ASSERT(ted >= 0, "Ted source added");
    
    int bottle = ytpmv_add_source(&proj, "bottle",
        "/Users/waefrebeorn/Documents/ytpmv-samples/bottle_explosion_53s.mp4",
        "/Users/waefrebeorn/Documents/ytpmv-samples/audio/bottle_explosion_53s.wav", 67);
    ASSERT(bottle >= 0, "Bottle source added");
    
    ASSERT(proj.n_sources == 4, "4 sources total");
    ASSERT(fabsf(proj.sources[brian].pitch_hz - 878.0f) < 20.0f, "Brian pitch ~878 Hz");
    ASSERT(fabsf(proj.sources[monkey].pitch_hz - 985.0f) < 20.0f, "Monkey pitch ~985 Hz");
    
    /* Test 2: Add segments (from segmentation) */
    printf("\nTest 2: Add segments\n");
    /* Ted's speech segments (from wb_sample_seg output) */
    ytpmv_add_segment(&proj, ted, "pizza_morning", 0.0f, 0.52f, 0.125f);
    ytpmv_add_segment(&proj, ted, "pizza_evening", 0.57f, 1.06f, 0.144f);
    ytpmv_add_segment(&proj, ted, "connector1", 1.15f, 1.24f, 0.068f);
    ytpmv_add_segment(&proj, ted, "pizza_supertime", 1.31f, 1.91f, 0.072f);
    ASSERT(proj.sources[ted].n_segments == 4, "Ted has 4 segments");
    
    /* Monkey's "woo" segment */
    ytpmv_add_segment(&proj, monkey, "woo", 0.02f, 0.36f, 0.486f);
    ASSERT(proj.sources[monkey].n_segments == 1, "Monkey has 1 main segment");
    
    /* Test 3: Add MIDI notes */
    printf("\nTest 3: Add MIDI notes");
    ytpmv_add_note(&proj, 72, 0.0f, 0.15f, 100, 0); /* Brian C5 */
    ytpmv_add_note(&proj, 74, 0.15f, 0.15f, 90, 0);  /* Brian D5 */
    ytpmv_add_note(&proj, 77, 0.3f, 0.15f, 110, 1);  /* Monkey F5 */
    ytpmv_add_note(&proj, 72, 0.45f, 0.1f, 80, 2);   /* Ted C5 (rhythm) */
    ASSERT(proj.n_notes == 4, "4 notes added");
    
    /* Test 4: Quantize to beat grid */
    printf("\nTest 4: Quantize to beat grid\n");
    float bpm = 122.5f;
    float beat_dur = 60.0f / bpm;
    ytpmv_quantize(&proj, beat_dur / 2); /* 8th note grid */
    
    /* After quantization, note positions should be on grid */
    int on_grid = 1;
    float grid = beat_dur / 2;
    for (int i = 0; i < proj.n_notes; i++) {
        float remainder = fmodf(proj.notes[i].start_sec, grid);
        if (remainder > grid * 0.1f && remainder < grid * 0.9f) {
            on_grid = 0;
            printf("    Note %d at %.4f not on grid (rem=%.4f)\n", i, proj.notes[i].start_sec, remainder);
        }
    }
    ASSERT(on_grid, "All notes quantized to grid");
    
    /* Test 5: Edit decisions */
    printf("\nTest 5: Edit decisions\n");
    ytpmv_add_edit(&proj, brian, -1, 0.0f, 0.15f, 0); /* normal */
    ytpmv_add_edit(&proj, monkey, 0, 0.3f, 0.15f, 5); /* zoom */
    ytpmv_add_edit(&proj, ted, 0, 0.45f, 0.52f, 0); /* pizza_morning */
    ASSERT(proj.n_edits == 3, "3 edit decisions");
    
    /* Test 6: Project summary */
    printf("\nTest 6: Project summary\n");
    printf("  BPM: %.1f, Duration: %.1fs\n", proj.bpm, proj.duration_sec);
    printf("  Sources: %d, Notes: %d, Edits: %d\n",
           proj.n_sources, proj.n_notes, proj.n_edits);
    ASSERT(proj.n_sources == 4, "Summary: 4 sources");
    ASSERT(proj.n_notes == 4, "Summary: 4 notes");
    
    printf("\n=== Results: %d/%d passed ===\n", tests_passed, tests_run);
    return (tests_passed == tests_run) ? 0 : 1;
}
