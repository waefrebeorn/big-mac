/* wb_ytpmv_render.c — YTPMV World Engine Renderer (R157).
 *
 * Properly uses Big Mac's compositor node graph:
 * - Creates video source nodes for each character
 * - Uses a selector pattern: each video plays in its time slot
 * - Chains transitions between time slots
 * - Renders through the compositor with Metal acceleration
 *
 * The key insight: use wb_node_source_video for each clip, then
 * chain them with transitions at the right t_start times.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>

#include "wbus/wbus_compositor.h"
#include "wbus/wbus_toolpath.h"
#include "wbus/wbus_samplelib.h"

#ifndef M_PI
#define M_PI 3.14159265358979
#endif

#define MAX_CLIPS 64
#define MAX_EVENTS 16384

typedef struct {
    char name[64];
    char video_path[256];
    float start_sec, dur_sec;
    int effect;
    int last_midi;   /* pitch of the clip chosen for this event, so the next
                      * event on the same character can ask for a different
                      * take at the note it needs (R170) */
} edit_event_t;

enum {
    FX_NORMAL = 0, FX_REVERSE, FX_FAST, FX_SLOWMO, FX_STUTTER,
    FX_ZOOM, FX_GLITCH, FX_DEEP_FRY, FX_VHS, FX_COUNT
};

static const char *fx_names[] = {
    "normal", "reverse", "fast", "slowmo", "stutter",
    "zoom", "glitch", "deep_fry", "vhs"
};

static edit_event_t events[MAX_EVENTS];
static int n_events = 0;

/* Load edit events from CSV */
static int load_events(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n")] = 0;
        if (line[0] == '#' || line[0] == '\0') continue;
        char char_name[64], effect_name[64];
        float start, dur;
        if (sscanf(line, "%f,%f,%[^,],%s", &start, &dur, char_name, effect_name) >= 3) {
            int fx = FX_NORMAL;
            for (int i = 0; i < FX_COUNT; i++) {
                if (strcmp(effect_name, fx_names[i]) == 0) { fx = i; break; }
            }
            if (n_events < MAX_EVENTS) {
                events[n_events].start_sec = start;
                events[n_events].dur_sec = dur;
                strncpy(events[n_events].name, char_name, 63);
                events[n_events].effect = fx;
                n_events++;
            }
        }
    }
    fclose(f);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <output.mp4> --events <events.csv> [options]\n", argv[0]);
        fprintf(stderr, "  --width N     Output width (default 480)\n");
        fprintf(stderr, "  --height N    Output height (default 480)\n");
        fprintf(stderr, "  --fps N       Framerate (default 30)\n");
        fprintf(stderr, "  --duration N  Duration in seconds\n");
        return 1;
    }
    
    const char *output = argv[1];
    const char *events_path = NULL;
    int width = 480, height = 480, fps = 30;
    float duration = 10.0f;
    
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--events") == 0 && i+1 < argc) events_path = argv[++i];
        else if (strcmp(argv[i], "--width") == 0 && i+1 < argc) width = atoi(argv[++i]);
        else if (strcmp(argv[i], "--height") == 0 && i+1 < argc) height = atoi(argv[++i]);
        else if (strcmp(argv[i], "--fps") == 0 && i+1 < argc) fps = atoi(argv[++i]);
        else if (strcmp(argv[i], "--duration") == 0 && i+1 < argc) duration = atof(argv[++i]);
    }
    
    if (!events_path) { fprintf(stderr, "No events file\n"); return 1; }
    
    printf("YTPMV World Engine Renderer (R157)\n");
    printf("  Resolution: %dx%d @ %d fps, Duration: %.1fs\n", width, height, fps, duration);
    
    /* Load events */
    if (load_events(events_path) != 0) {
        fprintf(stderr, "Cannot load events\n");
        return 1;
    }
    printf("  %d events loaded\n", n_events);
    for (int i = 0; i < n_events && i < 10; i++) {
        printf("    [%.2f-%.2f] %s (%s)\n",
               events[i].start_sec, events[i].start_sec + events[i].dur_sec,
               events[i].name, fx_names[events[i].effect]);
    }
    
    /* Initialize compositor */
    if (wb_compositor_metal_is_available()) {
        wb_compositor_metal_init();
        printf("  Metal GPU: enabled\n");
    }
    
    /*
     * Build the node graph.
     *
     * Strategy: create one video source per event, chain with transitions.
     * Each transition switches from the previous video to the next at the
     * right time.
     *
     * For the simplest correct approach: create a chain of transitions
     * where each transition has a t_start that matches the event time.
     */
    
    /* Background */
    wb_node *bg = wb_node_source_color(0.02f, 0.02f, 0.05f, 1.0f, width, height);
    
    /* Composite for final output */
    wb_node *comp = wb_node_composite();
    wb_composite_add(comp, bg);
    
    /* Create video source + transition for each event */
    wb_node *prev_transition = NULL;
    
    for (int i = 0; i < n_events; i++) {
        edit_event_t *ev = &events[i];
        
        /* Create video source for this event's character */
        char video_path[512];
        snprintf(video_path, 512, "%s/%s", wb_samples_root(), ev->name);
        /* Find the actual video file */
        const char *ext = ".mov";
        if (strcmp(ev->name, "bottle") == 0) ext = ".mp4";

        char full_path[512];
        snprintf(full_path, 512, "%s/%s_*.%s", wb_samples_root(), ev->name, ext);

        /* Resolve the clip from the sample library instead of a compiled-in
         * table (R170). The event names a character; the library answers with
         * a clip, honouring an optional pitch so a renderer can ask for the
         * take that sits at the note it needs. `nth` walks the character's
         * clips so consecutive events on one character do not all show the
         * same frame. */
        int want_midi = (i > 0) ? events[i - 1].last_midi : 0;
        int nth = (i > 0 && strcmp(events[i - 1].name, ev->name) == 0) ? 1 : 0;
        const wb_slib_entry *hit = wb_slib_find(WB_SLIB_VIDEO, ev->name, want_midi, nth);
        if (!hit && nth > 0) hit = wb_slib_find(WB_SLIB_VIDEO, ev->name, want_midi, 0);
        if (!hit) {
            fprintf(stderr, "  no clip for character '%s' (event %d)\n", ev->name, i);
            continue;
        }
        if (i == 0) {
            printf("  sample library: %d video clips indexed\n", wb_slib_count(WB_SLIB_VIDEO));
        }

        wb_node *vid = wb_node_source_video(hit->path, width, height);
        if (!vid) {
            fprintf(stderr, "  Failed to load %s\n", hit->path);
            continue;
        }
        snprintf(ev->video_path, sizeof ev->video_path, "%s", hit->path);
        ev->last_midi = hit->midi;
        if (!vid) {
            continue;
        }
        
        /* Create a transition that switches to this video at the right time */
        wb_node *trans = wb_transition_preset(0, 0.05f); /* short crossfade */
        if (!trans) continue;
        
        /* Set transition start time */
        wb_param_track *tstart = wb_param_track_create();
        wb_param_track_set(tstart, ev->start_sec, ev->start_sec, WB_KF_HOLD);
        wb_node_add_param(trans, "t_start", tstart);
        
        /* Add previous video and this video as inputs */
        if (prev_transition) {
            wb_transition_add(trans, prev_transition);
        }
        wb_transition_add(trans, vid);
        
        prev_transition = trans;
    }
    
    /* Add the final transition chain to composite */
    if (prev_transition) {
        wb_composite_add(comp, prev_transition);
    }
    
    /* Render */
    printf("\nRendering...\n");
    int ret = wb_compositor_export_graph(comp, fps, duration, output, width, height);
    
    if (ret == 0) {
        printf("Done! %s\n", output);
    } else {
        fprintf(stderr, "Export failed (code %d)\n", ret);
    }
    
    wb_compositor_metal_shutdown();
    return 0;
}
