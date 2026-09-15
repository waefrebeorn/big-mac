/* wb_ytpmv_project.c — YTPMV Project Model for Big Mac.
 *
 * The missing data model that ties everything together.
 * A YTPMV project is:
 *   - A set of video sources (characters)
 *   - Each source has: video file, audio sample, root MIDI note, segments
 *   - A MIDI arrangement (tracks with note events)
 *   - A beat grid (BPM + time signature)
 *   - An edit decision list (which video plays when, with what effect)
 *
 * This is the core data model that the AGI agent manipulates.
 * All other tools (audio render, video render) consume this model.
 *
 * File format: .ytpmv (JSON-like text)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>

#define MAX_SOURCES 16
#define MAX_TRACKS 16
#define MAX_EVENTS 16384
#define MAX_SEGMENTS 256

/* A segment: a usable piece of a source sample */
typedef struct {
    char name[64];
    float start_sec;  /* start in source audio */
    float end_sec;    /* end in source audio */
    float duration;
    float rms;        /* energy level */
} ytpmv_segment_t;

/* A video/audio source (character) */
typedef struct {
    char name[64];
    char video_path[256];
    char audio_path[256];
    int root_midi;        /* MIDI note of original pitch */
    float pitch_hz;       /* frequency of original pitch */
    
    /* Segmented audio */
    ytpmv_segment_t segments[MAX_SEGMENTS];
    int n_segments;
} ytpmv_source_t;

/* A MIDI note event */
typedef struct {
    int note;           /* MIDI note number */
    float start_sec;
    float duration_sec;
    float velocity;     /* 0-127 */
    int track;          /* track index */
} ytpmv_note_t;

/* An edit decision: what video to show at what time */
typedef struct {
    int source_idx;     /* which character */
    int segment_idx;    /* which segment of that character (-1 = full) */
    float start_sec;    /* when to show it */
    float duration_sec; /* how long */
    int effect;         /* effect to apply */
    float effect_param; /* effect parameter */
} ytpmv_edit_t;

/* The YTPMV project */
typedef struct {
    /* Sources */
    ytpmv_source_t sources[MAX_SOURCES];
    int n_sources;
    
    /* MIDI arrangement */
    ytpmv_note_t notes[MAX_EVENTS];
    int n_notes;
    
    /* Edit decisions */
    ytpmv_edit_t edits[MAX_EVENTS];
    int n_edits;
    
    /* Tempo */
    float bpm;
    int beats_per_bar;
    float duration_sec;
    
    /* Output settings */
    int width, height;
    int fps;
} ytpmv_project_t;

/* Initialize a project */
/* Initialize a project */
static void project_init(ytpmv_project_t *p) {
    memset(p, 0, sizeof(*p));
    p->bpm = 120.0f;
    p->beats_per_bar = 4;
    p->duration_sec = 60.0f;
    p->width = 480;
    p->height = 480;
    p->fps = 30;
}

/* Add a source */
int ytpmv_add_source(ytpmv_project_t *p, const char *name,
                     const char *video, const char *audio,
                     int root_midi) {
    if (p->n_sources >= MAX_SOURCES) return -1;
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

/* Add a segment to a source */
int ytpmv_add_segment(ytpmv_project_t *p, int source_idx,
                      const char *name, float start, float end, float rms) {
    if (source_idx < 0 || source_idx >= p->n_sources) return -1;
    ytpmv_source_t *s = &p->sources[source_idx];
    if (s->n_segments >= MAX_SEGMENTS) return -1;
    int idx = s->n_segments++;
    ytpmv_segment_t *seg = &s->segments[idx];
    strncpy(seg->name, name, 63);
    seg->start_sec = start;
    seg->end_sec = end;
    seg->duration = end - start;
    seg->rms = rms;
    return idx;
}

/* Add a MIDI note */
int ytpmv_add_note(ytpmv_project_t *p, int note, float start,
                   float dur, float vel, int track) {
    if (p->n_notes >= MAX_EVENTS) return -1;
    int idx = p->n_notes++;
    p->notes[idx].note = note;
    p->notes[idx].start_sec = start;
    p->notes[idx].duration_sec = dur;
    p->notes[idx].velocity = vel > 0 ? vel : 100;
    p->notes[idx].track = track;
    return idx;
}

/* Add an edit decision */
int ytpmv_add_edit(ytpmv_project_t *p, int source_idx, int seg_idx,
                   float start, float dur, int effect) {
    if (p->n_edits >= MAX_EVENTS) return -1;
    int idx = p->n_edits++;
    p->edits[idx].source_idx = source_idx;
    p->edits[idx].segment_idx = seg_idx;
    p->edits[idx].start_sec = start;
    p->edits[idx].duration_sec = dur;
    p->edits[idx].effect = effect;
    p->edits[idx].effect_param = 0;
    return idx;
}

/* Quantize all notes to the beat grid */
void ytpmv_quantize(ytpmv_project_t *p, float grid_sec) {
    for (int i = 0; i < p->n_notes; i++) {
        float pos = p->notes[i].start_sec;
        float quantized = roundf(pos / grid_sec) * grid_sec;
        float shift = quantized - pos;
        p->notes[i].start_sec = quantized;
        /* Also shift end to maintain duration */
        p->notes[i].duration_sec -= shift;
        if (p->notes[i].duration_sec < 0.01f)
            p->notes[i].duration_sec = grid_sec;
    }
}

/* Print project summary */
void ytpmv_project_summary(ytpmv_project_t *p) {
    printf("YTPMV Project Summary\n");
    printf("  BPM: %.1f, Duration: %.1fs, Grid: %d/%d\n",
           p->bpm, p->duration_sec, p->beats_per_bar, 4);
    printf("  Resolution: %dx%d @ %d fps\n", p->width, p->height, p->fps);
    printf("  Sources: %d\n", p->n_sources);
    for (int i = 0; i < p->n_sources; i++) {
        ytpmv_source_t *s = &p->sources[i];
        printf("    [%d] %s (MIDI %d, %d segments)\n",
               i, s->name, s->root_midi, s->n_segments);
        for (int j = 0; j < s->n_segments && j < 8; j++) {
            printf("      seg[%d] %s: %.3f-%.3fs (%.3fs)\n", j,
                   s->segments[j].name,
                   s->segments[j].start_sec, s->segments[j].end_sec,
                   s->segments[j].duration);
        }
        if (s->n_segments > 8) printf("      ... (%d more)\n", s->n_segments - 8);
    }
    printf("  MIDI notes: %d\n", p->n_notes);
    printf("  Edit decisions: %d\n", p->n_edits);
}

/* Export project to .ytpmv file */
int ytpmv_export(ytpmv_project_t *p, const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    
    fprintf(f, "# YTPMV Project v1\n");
    fprintf(f, "bpm %.2f\n", p->bpm);
    fprintf(f, "duration %.2f\n", p->duration_sec);
    fprintf(f, "resolution %d %d\n", p->width, p->height);
    fprintf(f, "fps %d\n", p->fps);
    fprintf(f, "beats_per_bar %d\n", p->beats_per_bar);
    
    fprintf(f, "\nsources %d\n", p->n_sources);
    for (int i = 0; i < p->n_sources; i++) {
        ytpmv_source_t *s = &p->sources[i];
        fprintf(f, "source %s \"%s\" \"%s\" %d\n",
                s->name, s->video_path, s->audio_path, s->root_midi);
        for (int j = 0; j < s->n_segments; j++) {
            fprintf(f, "  segment %s %.4f %.4f %.4f\n",
                    s->segments[j].name,
                    s->segments[j].start_sec, s->segments[j].end_sec,
                    s->segments[j].rms);
        }
    }
    
    fprintf(f, "\nnotes %d\n", p->n_notes);
    for (int i = 0; i < p->n_notes; i++) {
        fprintf(f, "note %d %.4f %.4f %.1f %d\n",
                p->notes[i].note, p->notes[i].start_sec,
                p->notes[i].duration_sec, p->notes[i].velocity,
                p->notes[i].track);
    }
    
    fprintf(f, "\nedits %d\n", p->n_edits);
    for (int i = 0; i < p->n_edits; i++) {
        fprintf(f, "edit %d %d %.4f %.4f %d\n",
                p->edits[i].source_idx, p->edits[i].segment_idx,
                p->edits[i].start_sec, p->edits[i].duration_sec,
                p->edits[i].effect);
    }
    
    fclose(f);
    return 0;
}

/* Load project from .ytpmv file */
int ytpmv_load(ytpmv_project_t *p, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    project_init(p);
    
    char line[1024];
    int cur_source = -1;
    
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n")] = 0;
        if (line[0] == '#' || line[0] == '\0') continue;
        
        char str[256]; int n; float a, b, c, d;
        
        if (sscanf(line, "bpm %f", &a) == 1) { p->bpm = a; continue; }
        if (sscanf(line, "duration %f", &a) == 1) { p->duration_sec = a; continue; }
        if (sscanf(line, "resolution %d %d", &n, &n) == 2) {
            int w, h;
            if (sscanf(line, "resolution %d %d", &w, &h) == 2) {
                p->width = w; p->height = h;
            }
            continue;
        }
        if (sscanf(line, "fps %d", &n) == 1) { p->fps = n; continue; }
        if (sscanf(line, "source %[^,],%[^,],%[^,],%d", str) >= 1) {
            /* Parse source line */
            char name[64], video[256], audio[256];
            int midi;
            /* Remove quotes */
            if (sscanf(line, "source %s \"%[^\"]\" \"%[^\"]\" %d",
                       name, video, audio, &midi) >= 4) {
                cur_source = ytpmv_add_source(p, name, video, audio, midi);
            }
            continue;
        }
        if (strncmp(line, "  segment ", 9) == 0 && cur_source >= 0) {
            char seg_name[64];
            float start, end, rms;
            if (sscanf(line + 9, "%s %f %f %f", seg_name, &start, &end, &rms) >= 3) {
                ytpmv_add_segment(p, cur_source, seg_name, start, end, rms);
            }
            continue;
        }
        if (sscanf(line, "note %d %f %f %f %d", &n, &a, &b, &c, &n) >= 4) {
            int note, track;
            float start, dur, vel;
            if (sscanf(line, "note %d %f %f %f %d", &note, &start, &dur, &vel, &track) >= 5) {
                ytpmv_add_note(p, note, start, dur, vel, track);
            }
            continue;
        }
    }
    fclose(f);
    return 0;
}
