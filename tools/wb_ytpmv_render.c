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
#include "wbus/wbus_ytpmv_audio.h"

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
    int want_midi;   /* note the CSV asked for; 0 = any. Drives BOTH the video
                      * clip choice and the audio sample (R173). */
    float gain;      /* audio gain for this event; 0 -> 1.0 */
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
static int no_audio = 0;   /* --no-audio: video only, for a quick look */
static int n_events = 0;

/* Load edit events from CSV */
static int load_events(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n")] = 0;
        if (line[0] == '#' || line[0] == '\0') continue;
        char char_name[64], effect_name[64], note_s[32], gain_s[32];
        float start, dur;
        note_s[0] = '\0'; gain_s[0] = '\0';
        /* start,dur,character,effect[,note[,gain]] - the last two are optional
         * so existing 4-column event files keep working unchanged. `note` is a
         * MIDI number, which is what the sample library is indexed in. */
        int nf = sscanf(line, "%f,%f,%[^,],%63[^,],%31[^,],%31s",
                        &start, &dur, char_name, effect_name, note_s, gain_s);
        if (nf >= 3) {
            int fx = FX_NORMAL;
            for (int i = 0; i < FX_COUNT; i++) {
                if (strcmp(effect_name, fx_names[i]) == 0) { fx = i; break; }
            }
            if (n_events < MAX_EVENTS) {
                events[n_events].start_sec = start;
                events[n_events].dur_sec = dur;
                strncpy(events[n_events].name, char_name, 63);
                events[n_events].name[63] = '\0';
                events[n_events].effect = fx;
                events[n_events].want_midi = note_s[0] ? atoi(note_s) : 0;
                events[n_events].gain = gain_s[0] ? (float)atof(gain_s) : 1.0f;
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
        fprintf(stderr, "  --no-audio    Skip the audio track (video only)\n");
        fprintf(stderr, "\nEvent CSV: start,dur,character,effect[,note,gain]\n");
        fprintf(stderr, "  note is a MIDI number (0 or absent = any pitch);\n");
        fprintf(stderr, "  gain is linear, default 1.0. The last two are optional.\n");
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
        else if (strcmp(argv[i], "--no-audio") == 0) no_audio = 1;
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
        int want_midi = ev->want_midi;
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
    
    /* Audio: build the track from the same events that drove the video, so one
     * CSV describes the whole piece (R173). Without --no-audio the track is
     * always built — a YTPMV with no sound is not a YTPMV. */
    char wav_path[1024];
    snprintf(wav_path, sizeof wav_path, "%s.wav", output);
    int have_audio = 0;
    if (!no_audio && n_events > 0) {
        printf("\nBuilding audio track...\n");
        int rate = 44100;
        int frames = (int)(duration * rate) + rate / 2;   /* a little tail */
        wb_yta_event *aev = (wb_yta_event *)calloc((size_t)n_events, sizeof *aev);
        if (aev) {
            for (int i = 0; i < n_events; i++) {
                snprintf(aev[i].character, sizeof aev[i].character, "%s", events[i].name);
                aev[i].start_sec = events[i].start_sec;
                aev[i].dur_sec   = events[i].dur_sec;
                aev[i].midi_note = events[i].want_midi;
                aev[i].gain      = events[i].gain;
            }
            wb_yta_stats st;
            int arc = wb_yta_build(wav_path, aev, n_events, rate, frames, &st);
            free(aev);
            if (arc == 0) {
                have_audio = 1;
                printf("  %d/%d placed, %d exact pitch, %d substituted, %d missing\n",
                       st.placed, st.events, st.exact_pitch, st.substituted, st.missing);
                printf("  %.2fs, peak %.3f rms %.4f, %d semitones of substitution\n",
                       st.total_frames / (float)rate, st.peak, st.rms, st.shifted_semitones);
            } else {
                fprintf(stderr, "  audio build failed (%d); continuing video-only\n", arc);
            }
        }
    }

    /* Render */
    printf("\nRendering...\n");
    int ret = -1;
    int muxed = 0;   /* did the FINAL file actually carry audio? */
    if (have_audio) {
        ret = wb_compositor_export_graph_with_audio(comp, fps, duration,
                                                    wav_path, output, width, height);
        if (ret == 0) { muxed = 1; printf("  muxed with %s\n", wav_path); }
        else fprintf(stderr, "  mux failed (code %d); retrying video-only\n", ret);
    }
    if (!muxed) {
        ret = wb_compositor_export_graph(comp, fps, duration, output, width, height);
    }

    /* Report what the file IS, not what we intended. have_audio says we built
     * a track; muxed says the delivered file carries one. They differ when the
     * mux fails and we fall back — and "Done! x.mp4 (with audio)" over a
     * silent file is exactly the kind of lie that costs an hour later. */
    if (ret == 0) {
        printf("Done! %s%s\n", output, muxed ? " (with audio)" : " (video only)");
    } else {
        fprintf(stderr, "Export failed (code %d)\n", ret);
    }
    
    wb_compositor_metal_shutdown();
    return 0;
}
