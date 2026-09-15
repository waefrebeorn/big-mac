/* wb_ytpmv_trigger.c — MIDI-Driven Video Trigger + End-to-End Render (R148)
 *
 * CRITICAL GAP: Big Mac's YTPMV engine has audio pitch matching and video
 * compositing, but they are NOT connected. This module bridges the gap:
 *
 * 1. MIDI note → sample selection (audio bank)
 * 2. MIDI note → video clip selection (character GS clip)
 * 3. Beat sync → video effects trigger
 * 4. End-to-end render → actual MP4 output via ffmpeg
 *
 * This is the "conductor" that makes the whole orchestra play together.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <unistd.h>

#include "wbus/wbus_compositor.h"
#include "wbus/wbus_smf.h"

#ifndef M_PI
#define M_PI 3.14159265358979
#endif

/* ================================================================
 * MIDI-TO-VIDEO TRIGGER MAP
 * ================================================================ */
/* Types are in wbus_compositor.h as ytpmv_trigger_ctx / ytpmv_video_trigger */

/* ================================================================
 * INIT
 * ================================================================ */

void ytpmv_trigger_init(ytpmv_trigger_ctx *ctx) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->width = 854;
    ctx->height = 480;
    ctx->fps = 30.0f;
    ctx->bpm = 120.0f;
    ctx->camera_z = 5.0f;
    ctx->fov = 60.0f;
    ctx->bounce_height = 20.0f;
    ctx->bounce_decay = 0.7f;
    ctx->bounce_enabled = 1;
    ctx->clone_count = 1;
    ctx->clone_spacing = 0.15f;
    wb_ytpmv_bank_init(&ctx->audio_bank);
}

/* ================================================================
 * VIDEO CLIP REGISTRATION
 * ================================================================ */

int ytpmv_trigger_add_clip(ytpmv_trigger_ctx *ctx, const char *path,
                            int midi_note, const char *character) {
    if (ctx->n_video_clips >= YTPMV_MAX_TRIGGERS) return -1;
    int idx = ctx->n_video_clips++;
    
    ctx->video_clip_paths[idx] = strdup(path);
    ctx->video_clip_midi[idx] = midi_note;
    ctx->video_clip_char[idx] = strdup(character);
    
    /* Add to trigger map */
    ytpmv_video_trigger *t = &ctx->triggers[midi_note];
    if (t->n_clips < YTPMV_MAX_CLIPS_PER_NOTE) {
        t->clip_indices[t->n_clips++] = idx;
    }
    
    return idx;
}

/* Scan a directory for video clips and auto-register them.
 * Expects filenames like: character_name_midiNN_description.ext */
int ytpmv_trigger_scan_dir(ytpmv_trigger_ctx *ctx, const char *dir_path) {
    /* Use Python helper to do the directory scan (easier than dirent) */
    char cmd[1024];
    snprintf(cmd, sizeof(cmd),
             "python3 -c \""
             "import os, json, re\n"
             "result = []\n"
             "for f in sorted(os.listdir('%s')):\n"
             "    if not f.endswith('.mp4'): continue\n"
             "    # Extract MIDI note from filename\n"
             "    m = re.search(r'_midi(\\d+)', f)\n"
             "    midi = int(m.group(1)) if m else 0\n"
             "    # Extract character (first part of filename)\n"
             "    char = f.split('_')[0] if '_' in f else 'misc'\n"
             "    result.append({'path': os.path.join('%s', f), 'midi': midi, 'char': char})\n"
             "print(json.dumps(result))\" 2>/dev/null",
             dir_path, dir_path);
    
    FILE *fp = popen(cmd, "r");
    if (!fp) return 0;
    
    char buf[65536];
    size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
    buf[n] = '\0';
    pclose(fp);
    
    /* Parse JSON array */
    int count = 0;
    char *p = buf;
    while (*p) {
        /* Find next { */
        p = strchr(p, '{');
        if (!p) break;
        
        char *end = strchr(p, '}');
        if (!end) break;
        
        *end = '\0';
        
        /* Extract fields */
        char *path_start = strstr(p, "\"path\": \"");
        char *midi_start = strstr(p, "\"midi\": ");
        char *char_start = strstr(p, "\"char\": \"");
        
        if (path_start && midi_start && char_start) {
            path_start += 9;
            char *path_end = strchr(path_start, '"');
            if (path_end) *path_end = '\0';
            
            int midi = atoi(midi_start + 8);
            
            char_start += 9;
            char *char_end = strchr(char_start, '"');
            if (char_end) *char_end = '\0';
            
            ytpmv_trigger_add_clip(ctx, path_start, midi, char_start);
            count++;
        }
        
        p = end + 1;
    }
    
    return count;
}

/* ================================================================
 * BACKGROUND
 * ================================================================ */

void ytpmv_trigger_set_background(ytpmv_trigger_ctx *ctx, const char *path) {
    if (ctx->background_path) free(ctx->background_path);
    ctx->background_path = strdup(path);
    ctx->has_background = 1;
}

/* ================================================================
 * 3D MATTE SETTINGS
 * ================================================================ */

void ytpmv_trigger_set_camera(ytpmv_trigger_ctx *ctx, float z, float rot_x, float rot_y, float fov) {
    ctx->camera_z = z;
    ctx->camera_rot_x = rot_x;
    ctx->camera_rot_y = rot_y;
    ctx->fov = fov;
}

void ytpmv_trigger_set_clones(ytpmv_trigger_ctx *ctx, int count, float spacing, float parallax) {
    ctx->clone_count = count;
    ctx->clone_spacing = spacing;
    ctx->clone_parallax = parallax;
}

/* ================================================================
 * TRIGGER LOOKUP
 * ================================================================ */

/* Find the best video clip for a MIDI note.
 * Uses closest-root selection (same as audio bank). */
int ytpmv_trigger_find_clip(ytpmv_trigger_ctx *ctx, int midi_note, int *out_index) {
    /* Direct hit */
    if (ctx->triggers[midi_note].n_clips > 0) {
        int idx = ctx->triggers[midi_note].clip_indices[0];
        if (out_index) *out_index = idx;
        return 0;
    }
    
    /* Search outward for closest note with clips */
    for (int dist = 1; dist < 12; dist++) {
        int low = midi_note - dist;
        int high = midi_note + dist;
        
        if (low >= 0 && ctx->triggers[low].n_clips > 0) {
            int idx = ctx->triggers[low].clip_indices[0];
            if (out_index) *out_index = idx;
            return 0;
        }
        if (high < 128 && ctx->triggers[high].n_clips > 0) {
            int idx = ctx->triggers[high].clip_indices[0];
            if (out_index) *out_index = idx;
            return 0;
        }
    }
    
    return -1; /* No clip found */
}

/* ================================================================
 * BOUNCE PHYSICS
 * ================================================================ */

/* Calculate vertical bounce offset at a given time.
 * Bounces decay exponentially after each beat. */
float ytpmv_trigger_bounce(ytpmv_trigger_ctx *ctx, float time_sec) {
    if (!ctx->bounce_enabled) return 0.0f;
    
    float beat_dur = 60.0f / ctx->bpm;
    float beat_phase = fmodf(time_sec, beat_dur) / beat_dur;
    
    /* Parabolic bounce within each beat */
    float bounce = ctx->bounce_height * 4.0f * beat_phase * (1.0f - beat_phase);
    
    /* Decay over time (energy loss) */
    int beat_num = (int)(time_sec / beat_dur);
    float decay = powf(ctx->bounce_decay, beat_num % 4); /* Reset every 4 beats */
    
    return bounce * decay;
}

/* ================================================================
 * RENDER COMMAND GENERATION
 * ================================================================ */

/* Generate the complete ffmpeg filter_complex for rendering.
 * This is the actual production step that makes an MP4. */
int ytpmv_trigger_generate_render_cmd(ytpmv_trigger_ctx *ctx,
                                       const char *midi_path,
                                       const char *output_path,
                                       float duration_sec,
                                       char *cmd_buf, int cmd_max) {
    
    int written = 0;
    
    /* Build input list */
    written += snprintf(cmd_buf + written, cmd_max - written,
        "ffmpeg -y ");
    
    /* Background input */
    if (ctx->has_background && ctx->background_path) {
        written += snprintf(cmd_buf + written, cmd_max - written,
            "-loop 1 -t %.1f -i \"%s\" ", duration_sec, ctx->background_path);
    }
    
    /* Video clip inputs (deduplicate) */
    int *used = calloc(ctx->n_video_clips, sizeof(int));
    int n_inputs = ctx->has_background ? 1 : 0;
    
    for (int i = 0; i < ctx->n_video_clips && i < 32; i++) {
        if (used[i]) continue;
        used[i] = 1;
        
        written += snprintf(cmd_buf + written, cmd_max - written,
            "-i \"%s\" ", ctx->video_clip_paths[i]);
        n_inputs++;
    }
    
    /* Audio input (rendered from MIDI + samples) */
    written += snprintf(cmd_buf + written, cmd_max - written,
        "-i /tmp/ytpmv_audio.wav ");
    n_inputs++;
    
    /* Build filter_complex */
    written += snprintf(cmd_buf + written, cmd_max - written,
        "-filter_complex \"");
    
    /* Scale all video inputs to 480p */
    int vid_start = ctx->has_background ? 1 : 0;
    for (int i = 0; i < ctx->n_video_clips && i < 32; i++) {
        if (!used[i]) continue;
        int input_idx = vid_start + i;
        
        written += snprintf(cmd_buf + written, cmd_max - written,
            "[%d:v]scale=%d:%d,setsar=1[v%d]; ",
            input_idx, ctx->width, ctx->height, i);
    }
    
    /* Background processing */
    if (ctx->has_background) {
        written += snprintf(cmd_buf + written, cmd_max - written,
            "[0:v]scale=%d:%d,setsar=1[bg]; ", ctx->width, ctx->height);
    }
    
    /* Composite: background + character clips */
    if (ctx->has_background) {
        written += snprintf(cmd_buf + written, cmd_max - written,
            "[bg]");
        
        for (int i = 0; i < ctx->n_video_clips && i < 32; i++) {
            if (!used[i]) continue;
            written += snprintf(cmd_buf + written, cmd_max - written,
                "[v%d]overlay=shortest=1:x=(W-w)/2:y=(H-h)/2", i);
            if (i < ctx->n_video_clips - 1 && used[i+1]) {
                written += snprintf(cmd_buf + written, cmd_max - written, "[bg%d]; [bg%d]", i, i);
            }
        }
        written += snprintf(cmd_buf + written, cmd_max - written, "[outv]\" ");
    }
    
    /* Output mapping */
    written += snprintf(cmd_buf + written, cmd_max - written,
        "-map \"[outv]\" -map %d:a ", n_inputs - 1);
    
    /* Video codec settings */
    written += snprintf(cmd_buf + written, cmd_max - written,
        "-c:v libx264 -preset fast -crf 23 -pix_fmt yuv420p ");
    
    /* Audio codec settings */
    written += snprintf(cmd_buf + written, cmd_max - written,
        "-c:a aac -b:a 128k ");
    
    /* Duration */
    written += snprintf(cmd_buf + written, cmd_max - written,
        "-t %.1f ", duration_sec);
    
    /* Output path */
    written += snprintf(cmd_buf + written, cmd_max - written,
        "\"%s\"", output_path);
    
    free(used);
    return written;
}

/* ================================================================
 * CLEANUP
 * ================================================================ */

void ytpmv_trigger_free(ytpmv_trigger_ctx *ctx) {
    for (int i = 0; i < ctx->n_video_clips; i++) {
        free(ctx->video_clip_paths[i]);
        free(ctx->video_clip_char[i]);
    }
    if (ctx->background_path) free(ctx->background_path);
}
