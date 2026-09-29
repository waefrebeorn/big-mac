/* mk_ytpmv_e2e.c — End-to-End YTPMV Renderer (R149)
 *
 * THE MISSING PIECE: takes a MIDI file + character + depot, renders an actual MP4.
 *
 * Pipeline:
 * 1. Load MIDI (wb_smf_load)
 * 2. For each MIDI note: select best sample from depot (wb_ytpmv_bank_select)
 * 3. Pitch-shift sample to exact note (rubberband via ffmpeg)
 * 4. Mix all audio segments into timeline
 * 5. For each note: select video clip from depot
 * 6. Composite: background + character clips + effects
 * 7. Encode: audio + video → MP4
 *
 * Usage: mk_ytpmv_e2e <character> <input.mid> <output.mp4>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>

#include "wbus/wbus_compositor.h"
#include "wbus/wbus_toolpath.h"
#include "wbus/wbus_smf.h"

#define DEPOT_PATH wb_asset_dir()
#define MAX_EVENTS 1024
#define SAMPLE_RATE 44100
#define MAX_CLIPS 256

/* A placed event on the timeline */
typedef struct {
    float start_time;
    float duration;
    int midi_note;
    int velocity;
    char audio_path[512];   /* Path to best matching sample */
    char video_path[512];   /* Path to best matching video clip */
    float pitch_ratio;      /* Ratio for pitch shifting */
} placed_event;

typedef struct {
    placed_event events[MAX_EVENTS];
    int n_events;
    float total_duration;
    float bpm;
    int width;
    int height;
} render_context;

/* Find best audio sample for a MIDI note from the depot.
 * Scans filenames for _midiNNN tags. No python dependency. */
static int find_best_sample(int midi_note, char *out_path, int out_size, const char *character) {
    char scan_dir[512];
    snprintf(scan_dir, sizeof(scan_dir), "%s/samples_audio", DEPOT_PATH);
    
    DIR *d = opendir(scan_dir);
    if (!d) return -1;
    
    int best_dist = 999;
    char best_path[512] = "";
    
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strlen(ent->d_name) < 8) continue;
        const char *ext = strrchr(ent->d_name, '.');
        if (!ext || strcmp(ext, ".ogg") != 0) continue;
        
        /* Check character match */
        if (strcasestr(ent->d_name, character) == NULL) continue;
        
        /* Look for _midiNNN in filename */
        const char *midi_tag = strcasestr(ent->d_name, "_midi");
        if (!midi_tag) continue;
        midi_tag += 5; /* skip "_midi" */
        
        int sample_midi = atoi(midi_tag);
        if (sample_midi <= 0) continue;
        
        int dist = abs(sample_midi - midi_note);
        if (dist < best_dist) {
            best_dist = dist;
            snprintf(best_path, sizeof(best_path), "%s/%s", scan_dir, ent->d_name);
        }
    }
    closedir(d);
    
    if (best_path[0]) {
        strncpy(out_path, best_path, out_size - 1);
        out_path[out_size - 1] = '\0';
        return 0;
    }
    
    return -1;
}

/* Find best video clip for a MIDI note from the depot */
static int find_best_video(int midi_note, char *out_path, int out_size, const char *character) {
    char scan_dir[512];
    snprintf(scan_dir, sizeof(scan_dir), "%s/samples_video", DEPOT_PATH);
    
    DIR *d = opendir(scan_dir);
    if (!d) return -1;
    
    int best_dist = 999;
    char best_path[512] = "";
    
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strlen(ent->d_name) < 8) continue;
        const char *ext = strrchr(ent->d_name, '.');
        if (!ext || strcmp(ext, ".mp4") != 0) continue;
        
        if (strcasestr(ent->d_name, character) == NULL) continue;
        
        const char *midi_tag = strcasestr(ent->d_name, "_midi");
        if (!midi_tag) continue;
        midi_tag += 5;
        
        int sample_midi = atoi(midi_tag);
        if (sample_midi <= 0) continue;
        
        int dist = abs(sample_midi - midi_note);
        if (dist < best_dist) {
            best_dist = dist;
            snprintf(best_path, sizeof(best_path), "%s/%s", scan_dir, ent->d_name);
        }
    }
    closedir(d);
    
    if (best_path[0]) {
        strncpy(out_path, best_path, out_size - 1);
        out_path[out_size - 1] = '\0';
        return 0;
    }
    
    return -1;
}

/* Render audio: mix all samples into a single WAV using ffmpeg */
static int render_audio(render_context *ctx, const char *output_wav) {
    if (ctx->n_events == 0) return -1;
    
    /* Generate ffmpeg filter_complex for audio mixing */
    char cmd[65536];
    int pos = 0;
    
    pos += snprintf(cmd + pos, sizeof(cmd) - pos, "ffmpeg -y ");
    
    /* Input for each event */
    for (int i = 0; i < ctx->n_events && i < 32; i++) {
        if (strlen(ctx->events[i].audio_path) == 0) continue;
        
        /* Pitch shift using rubberband */
        float ratio = ctx->events[i].pitch_ratio;
        if (ratio <= 0) ratio = 1.0f;
        
        pos += snprintf(cmd + pos, sizeof(cmd) - pos,
            "-i \"%s\" ", ctx->events[i].audio_path);
    }
    
    /* Build amix filter */
    pos += snprintf(cmd + pos, sizeof(cmd) - pos, "-filter_complex \"");
    
    int n_active = 0;
    for (int i = 0; i < ctx->n_events && i < 32; i++) {
        if (strlen(ctx->events[i].audio_path) == 0) continue;
        
        /* Delay + pitch shift each input */
        int delay_ms = (int)(ctx->events[i].start_time * 1000);
        
        pos += snprintf(cmd + pos, sizeof(cmd) - pos,
            "[%d]adelay=%d|%d,asetrate=%d*%.6f,atempo=1.0,aresample=%d[a%d]; ",
            i, delay_ms, delay_ms,
            SAMPLE_RATE, ctx->events[i].pitch_ratio,
            SAMPLE_RATE, i);
        
        n_active++;
    }
    
    /* Mix all inputs */
    for (int i = 0; i < ctx->n_events && i < 32; i++) {
        if (strlen(ctx->events[i].audio_path) == 0) continue;
        pos += snprintf(cmd + pos, sizeof(cmd) - pos, "[a%d]", i);
    }
    
    pos += snprintf(cmd + pos, sizeof(cmd) - pos,
        "amix=%d:duration=longest:normalize=0[outa]\" ", n_active);
    
    pos += snprintf(cmd + pos, sizeof(cmd) - pos,
        "-map \"[outa]\" -ar %d -ac 1 -t %.1f \"%s\"",
        SAMPLE_RATE, ctx->total_duration + 1.0f, output_wav);
    
    printf("Rendering audio (%d events)...\n", n_active);
    printf("Command: %.200s...\n", cmd);
    
    int ret = system(cmd);
    return ret;
}

/* Render video: composite all clips with effects */
static int render_video(render_context *ctx, const char *output_mp4) {
    if (ctx->n_events == 0) return -1;
    
    char cmd[65536];
    int pos = 0;
    
    /* Collect unique video clips (deduplicate) */
    char *vid_paths[64];
    int vid_indices[64]; /* which event index uses this clip */
    int n_unique = 0;
    
    for (int i = 0; i < ctx->n_events && i < 64; i++) {
        if (strlen(ctx->events[i].video_path) == 0) continue;
        
        /* Check if we already have this clip */
        int found = -1;
        for (int j = 0; j < n_unique; j++) {
            if (strcmp(vid_paths[j], ctx->events[i].video_path) == 0) {
                found = j;
                break;
            }
        }
        
        if (found < 0 && n_unique < 64) {
            vid_paths[n_unique] = ctx->events[i].video_path;
            vid_indices[n_unique] = i;
            n_unique++;
        }
    }
    
    if (n_unique == 0) {
        fprintf(stderr, "No video clips found\n");
        return -1;
    }
    
    /* Build ffmpeg command: video inputs + audio input */
    pos += snprintf(cmd + pos, sizeof(cmd) - pos, "ffmpeg -y ");
    
    /* Video inputs */
    for (int i = 0; i < n_unique; i++) {
        pos += snprintf(cmd + pos, sizeof(cmd) - pos,
            "-i \"%s\" ", vid_paths[i]);
    }
    
    /* Audio input (last input) */
    int audio_input = n_unique;
    pos += snprintf(cmd + pos, sizeof(cmd) - pos,
        "-i /tmp/ytpmv_e2e_audio.wav ");
    
    /* Build filter_complex: scale all videos, then overlay with timing */
    pos += snprintf(cmd + pos, sizeof(cmd) - pos, "-filter_complex \"");
    
    /* Scale each video input */
    for (int i = 0; i < n_unique; i++) {
        float speed = ctx->events[vid_indices[i]].pitch_ratio;
        if (speed <= 0.01f) speed = 1.0f;
        
        pos += snprintf(cmd + pos, sizeof(cmd) - pos,
            "[%d:v]scale=%d:%d,setsar=1[v%d]; ",
            i, ctx->width, ctx->height, i);
    }
    
    /* Build overlay chain: [v0] → overlay v1 → [ov1] → overlay v2 → [ov2] → ... */
    if (n_unique > 1) {
        for (int i = 1; i < n_unique; i++) {
            /* Find earliest start time for this clip */
            float earliest = 9999.0f;
            for (int e = 0; e < ctx->n_events; e++) {
                if (strcmp(ctx->events[e].video_path, vid_paths[i]) == 0) {
                    if (ctx->events[e].start_time < earliest)
                        earliest = ctx->events[e].start_time;
                }
            }
            
            /* Chain: previous output + this video → new output */
            if (i == 1) {
                pos += snprintf(cmd + pos, sizeof(cmd) - pos,
                    "[v0][v1]overlay=shortest=0:x=(W-w)/2:y=(H-h)/2:enable='gte(t,%.3f)'[ov1]; ",
                    earliest);
            } else {
                pos += snprintf(cmd + pos, sizeof(cmd) - pos,
                    "[ov%d][v%d]overlay=shortest=0:x=(W-w)/2:y=(H-h)/2:enable='gte(t,%.3f)'[ov%d]; ",
                    i-1, i, earliest, i);
            }
        }
    }
    
    pos += snprintf(cmd + pos, sizeof(cmd) - pos, "\" ");
    
    /* Map: video from filter, audio from last input */
    if (n_unique > 1) {
        pos += snprintf(cmd + pos, sizeof(cmd) - pos,
            "-map \"[ov%d]\" -map %d:a ",
            n_unique - 1, audio_input);
    } else {
        pos += snprintf(cmd + pos, sizeof(cmd) - pos,
            "-map \"[v0]\" -map %d:a ",
            audio_input);
    }
    
    /* Codec settings */
    pos += snprintf(cmd + pos, sizeof(cmd) - pos,
        "-c:v libx264 -preset fast -crf 23 -pix_fmt yuv420p "
        "-c:a aac -b:a 128k -shortest -t %.1f \"%s\"",
        ctx->total_duration + 1.0f, output_mp4);
    
    fprintf(stderr, "Rendering video (%d unique clips)...\n", n_unique);
    fprintf(stderr, "Command: %.300s...\n", cmd);
    
    int ret = system(cmd);
    return ret;
}

/* Main pipeline */
int main(int argc, char **argv) {
    if (argc < 4) {
        printf("Usage: %s <character> <input.mid> <output.mp4>\n", argv[0]);
        printf("\n");
        printf("End-to-end YTPMV render from depot.\n");
        printf("Example: %s spongebob /tmp/gourmet_race.mid /tmp/sb_gourmet.mp4\n", argv[0]);
        return 1;
    }
    
    const char *character = argv[1];
    const char *midi_path = argv[2];
    const char *output_path = argv[3];
    
    fprintf(stderr, "=== YTPMV End-to-End Render ===\n");
    fprintf(stderr, "Character: %s\n", character);
    fprintf(stderr, "MIDI: %s\n", midi_path);
    fprintf(stderr, "Output: %s\n\n", output_path);
    
    /* Load MIDI */
    fprintf(stderr, "Loading MIDI...\n");
    wb_smf *midi = wb_smf_load(midi_path);
    if (!midi) {
        fprintf(stderr, "ERROR: failed to load MIDI: %s\n", midi_path);
        return 1;
    }
    fprintf(stderr, "MIDI loaded OK\n");
    
    /* Get parsed notes */
    int n_notes = wb_smf_note_count(midi);
    const wb_note *notes = wb_smf_notes(midi);
    
    printf("MIDI loaded: %d notes\n", n_notes);
    
    if (n_notes == 0) {
        printf("ERROR: no notes found in MIDI\n");
        printf("Trying to load with SMF debug...\n");
        wb_smf_free(midi);
        return 1;
    }
    
    /* DEBUG: print first few notes */
    for (int i = 0; i < n_notes && i < 5; i++) {
        fprintf(stderr, "  Note %d: pitch=%d vel=%d start=%.3fs dur=%.3fs\n",
               i, notes[i].pitch, notes[i].vel,
               notes[i].start, notes[i].dur);
    }
    
    /* Build render context */
    render_context ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.width = 854;
    ctx.height = 480;
    ctx.bpm = 120.0f;
    
    /* Convert notes to placed events */
    for (int i = 0; i < n_notes && ctx.n_events < MAX_EVENTS; i++) {
        const wb_note *n = &notes[i];
        
        placed_event *pe = &ctx.events[ctx.n_events];
        pe->start_time = (float)n->start; /* already in seconds */
        pe->duration = (float)n->dur;     /* already in seconds */
        pe->midi_note = n->pitch;
        pe->velocity = n->vel;
        pe->pitch_ratio = 1.0f;
        
        /* Find best sample */
        if (find_best_sample(pe->midi_note, pe->audio_path, sizeof(pe->audio_path), character) == 0) {
            /* Calculate pitch ratio from sample's natural MIDI vs target */
            const char *midi_tag = strstr(pe->audio_path, "_midi");
            if (midi_tag) {
                int sample_midi = atoi(midi_tag + 5);
                float sample_freq = 440.0f * powf(2.0f, (sample_midi - 69) / 12.0f);
                float target_freq = 440.0f * powf(2.0f, (pe->midi_note - 69) / 12.0f);
                pe->pitch_ratio = target_freq / sample_freq;
            }
        }
        
        /* Find best video */
        find_best_video(pe->midi_note, pe->video_path, sizeof(pe->video_path), character);
        
        ctx.n_events++;
        
        float end_time = pe->start_time + pe->duration;
        if (end_time > ctx.total_duration) {
            ctx.total_duration = end_time;
        }
    }
    
    printf("Placed %d events (%.1f seconds)\n", ctx.n_events, ctx.total_duration);
    
    if (ctx.n_events == 0) {
        printf("ERROR: no notes found in MIDI\n");
        wb_smf_free(midi);
        return 1;
    }
    
    /* Render audio */
    printf("\n--- Audio Render ---\n");
    int audio_ret = render_audio(&ctx, "/tmp/ytpmv_e2e_audio.wav");
    
    /* Render video */
    printf("\n--- Video Render ---\n");
    int video_ret = render_video(&ctx, output_path);
    
    /* Cleanup */
    wb_smf_free(midi);
    
    printf("\n=== DONE ===\n");
    printf("Audio: %s\n", audio_ret == 0 ? "OK" : "FAILED");
    printf("Video: %s\n", video_ret == 0 ? "OK" : "FAILED");
    printf("Output: %s\n", output_path);
    
    return (audio_ret == 0 && video_ret == 0) ? 0 : 1;
}
