/* mk_ytpmv_full.c — Full YTPMV Renderer with Video (R151)
 *
 * Handles unlimited notes by mixing in C11.
 * Video: overlays character clips at note timestamps.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>

#include "wbus/wbus_compositor.h"
#include "wbus/wbus_smf.h"

#define DEPOT "/Users/waefrebeorn/ytpmv_assets"
#define DEPOT_ONESHOT "/Users/waefrebeorn/ytpmv_assets/samples_oneshot"
#define DEPOT_AUDIO "/Users/waefrebeorn/ytpmv_assets/samples_audio"
#define DEPOT_VIDEO "/Users/waefrebeorn/ytpmv_assets/samples_video"
#define FFMPEG_PATH "/Users/waefrebeorn/.local/bin/ffmpeg"
#define PYTHON_PATH "/Users/waefrebeorn/homebrew/bin/python3"
#define MAX_NOTES 16384
#define SAMPLE_RATE 44100
#define MAX_SAMPLES 2048
#define MAX_VIDEOS 512

typedef struct {
    float start_time, duration;
    int midi_note, velocity;
    char audio_path[512];
    char video_path[512];
    float gain;
} note_event;

typedef struct {
    char path[512];
    int midi_note;
} depot_entry;

static depot_entry audio_samples[MAX_SAMPLES];
static depot_entry video_clips[MAX_VIDEOS];
static int n_audio = 0;
static int n_video = 0;

/* ================================================================
 * DEPOT SCAN
 * ================================================================ */

static int scan_depot(const char *character) {
    char cmd[4096];
    
    /* Scan audio */
    snprintf(cmd, sizeof(cmd),
        PYTHON_PATH " -c \""
        "import os, re\n"
        "for f in sorted(os.listdir('%s/samples_audio')):\n"
        "    if not f.endswith('.ogg'): continue\n"
        "    if '%s' not in f.lower(): continue\n"
        "    m = re.search(r'_midi(\\d+)', f)\n"
        "    if m:\n"
        "        print(f'{m.group(1)}|{os.path.join(\\\"%s/samples_audio\\\", f)}')\n"
        "\" 2>/dev/null | head -%d",
        DEPOT, character, DEPOT, MAX_SAMPLES);
    
    FILE *fp = popen(cmd, "r");
    if (fp) {
        char buf[1024];
        while (fgets(buf, sizeof(buf), fp)) {
            int midi;
            char *sep = strchr(buf, '|');
            if (sep) {
                *sep = '\0';
                midi = atoi(buf);
                char *path = sep + 1;
                /* Remove newline */
                size_t len = strlen(path);
                if (len > 0 && path[len-1] == '\n') path[len-1] = '\0';
                if (n_audio < MAX_SAMPLES) {
                    audio_samples[n_audio].midi_note = midi;
                    strncpy(audio_samples[n_audio].path, path, 511);
                    n_audio++;
                }
            }
        }
        pclose(fp);
    }
    
    /* Scan oneshot samples (short attack transients for melody) */
    snprintf(cmd, sizeof(cmd),
        PYTHON_PATH " -c \""
        "import os, re\n"
        "for f in sorted(os.listdir('%s')):\n"
        "    if not f.endswith('.ogg'): continue\n"
        "    if '%s' not in f.lower(): continue\n"
        "    m = re.search(r'_midi(\\d+)', f)\n"
        "    if m:\n"
        "        print(f'{m.group(1)}|{os.path.join(\\\"%s\\\", f)}')\n"
        "\" 2>/dev/null | head -%d",
        DEPOT_ONESHOT, character, DEPOT_ONESHOT, MAX_SAMPLES);
    
    fp = popen(cmd, "r");
    if (fp) {
        char buf[1024];
        while (fgets(buf, sizeof(buf), fp)) {
            int midi;
            char *sep = strchr(buf, '|');
            if (sep) {
                *sep = '\0';
                midi = atoi(buf);
                char *path = sep + 1;
                size_t len = strlen(path);
                if (len > 0 && path[len-1] == '\n') path[len-1] = '\0';
                if (n_audio < MAX_SAMPLES) {
                    audio_samples[n_audio].midi_note = midi;
                    strncpy(audio_samples[n_audio].path, path, 511);
                    n_audio++;
                }
            }
        }
        pclose(fp);
    }
    
    /* Scan video */
    snprintf(cmd, sizeof(cmd),
        PYTHON_PATH " -c \""
        "import os, re\n"
        "for f in sorted(os.listdir('%s/samples_video')):\n"
        "    if not f.endswith('.mp4'): continue\n"
        "    if '%s' not in f.lower(): continue\n"
        "    m = re.search(r'_midi(\\d+)', f)\n"
        "    if m:\n"
        "        print(f'{m.group(1)}|{os.path.join(\\\"%s/samples_video\\\", f)}')\n"
        "\" 2>/dev/null | head -%d",
        DEPOT, character, DEPOT, MAX_VIDEOS);
    
    fp = popen(cmd, "r");
    if (fp) {
        char buf[1024];
        while (fgets(buf, sizeof(buf), fp)) {
            int midi;
            char *sep = strchr(buf, '|');
            if (sep) {
                *sep = '\0';
                midi = atoi(buf);
                char *path = sep + 1;
                size_t len = strlen(path);
                if (len > 0 && path[len-1] == '\n') path[len-1] = '\0';
                if (n_video < MAX_VIDEOS) {
                    video_clips[n_video].midi_note = midi;
                    strncpy(video_clips[n_video].path, path, 511);
                    n_video++;
                }
            }
        }
        pclose(fp);
    }
    
    printf("Found %d audio samples, %d video clips for '%s'\n", n_audio, n_video, character);
    return n_audio;
}

/* ================================================================
 * SAMPLE/VIDEO SELECTION
 * ================================================================ */

static int find_best_audio(int midi_note, char *out_path, int out_size, float min_duration) {
    /* Find closest MIDI match, preferring ONESHOT (short) samples.
     * Strategy: find all within ±2 semitones, pick shortest one.
     * This prevents cacophony from overlapping full-phrase samples. */
    int best = -1;
    int best_dist = 999;
    
    /* First pass: look for oneshot samples (short hits) within ±2 semitones */
    for (int i = 0; i < n_audio; i++) {
        int dist = abs(audio_samples[i].midi_note - midi_note);
        if (dist > 2) continue; /* tight match only for oneshots */
        
        /* Prefer oneshot samples (path contains "oneshot" or "_hit") */
        int is_oneshot = (strstr(audio_samples[i].path, "oneshot") != NULL ||
                          strstr(audio_samples[i].path, "_hit") != NULL);
        if (!is_oneshot) continue;
        
        if (dist < best_dist) {
            best_dist = dist;
            best = i;
        }
    }
    
    /* Fallback: any sample within ±5 semitones */
    if (best < 0) {
        for (int i = 0; i < n_audio; i++) {
            int dist = abs(audio_samples[i].midi_note - midi_note);
            if (dist > 5) continue;
            if (dist < best_dist) {
                best_dist = dist;
                best = i;
            }
        }
    }
    
    if (best >= 0) {
        strncpy(out_path, audio_samples[best].path, out_size - 1);
        return audio_samples[best].midi_note;
    }
    return -1;
}

static int find_best_video(int midi_note, char *out_path, int out_size, int *idx_state) {
    /* Find all videos matching this MIDI note (±2), then round-robin */
    int best = -1;
    int best_dist = 999;
    
    /* First pass: find closest */
    for (int i = 0; i < n_video; i++) {
        int dist = abs(video_clips[i].midi_note - midi_note);
        if (dist < best_dist) { best_dist = dist; best = i; }
    }
    
    if (best >= 0) {
        /* Collect all within ±3 semitones for variety */
        int candidates[64];
        int n_cand = 0;
        for (int i = 0; i < n_video && n_cand < 64; i++) {
            int dist = abs(video_clips[i].midi_note - midi_note);
            if (dist <= 3) {
                candidates[n_cand++] = i;
            }
        }
        
        if (n_cand > 0) {
            /* Round-robin through candidates for variety */
            int idx = idx_state[midi_note % 128] % n_cand;
            idx_state[midi_note % 128]++;
            strncpy(out_path, video_clips[candidates[idx]].path, out_size - 1);
            return video_clips[candidates[idx]].midi_note;
        }
    }
    return -1;
}

/* ================================================================
 * AUDIO I/O
 * ================================================================ */

static int read_wav(const char *path, float **out_samples, int *out_frames) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char hdr[44];
    if (fread(hdr, 1, 44, f) != 44) { fclose(f); return -1; }
    if (memcmp(hdr, "RIFF", 4) != 0) { fclose(f); return -1; }
    
    /* Find the 'data' chunk — skip over LIST, INFO, etc. */
    int data_size = 0;
    int offset = 36; /* after RIFF+size+WAVE+fmt+size */
    while (1) {
        fseek(f, offset, SEEK_SET);
        char chunk_hdr[8];
        if (fread(chunk_hdr, 1, 8, f) != 8) break;
        int chunk_size = *(int*)(chunk_hdr + 4);
        if (memcmp(chunk_hdr, "data", 4) == 0) {
            data_size = chunk_size;
            offset += 8;
            break;
        }
        /* Skip this chunk (pad to even) */
        offset += 8 + chunk_size + (chunk_size & 1);
        if (offset > 1024) break; /* safety */
    }
    
    if (data_size <= 0) { fclose(f); return -1; }
    
    fseek(f, offset, SEEK_SET);
    int16_t *raw = malloc(data_size);
    if (!raw) { fclose(f); return -1; }
    int n_read = fread(raw, 1, data_size, f);
    fclose(f);
    int n_frames = n_read / 2;
    float *buf = calloc(n_frames, sizeof(float));
    for (int i = 0; i < n_frames; i++) buf[i] = (float)raw[i] / 32768.0f;
    free(raw);
    *out_samples = buf;
    *out_frames = n_frames;
    return 0;
}

static int ogg_to_wav(const char *ogg_path, const char *wav_path) {
    char cmd[1024];
    snprintf(cmd, sizeof(cmd),
        FFMPEG_PATH " -y -i \"%s\" -ar %d -ac 1 -c:a pcm_s16le \"%s\" 2>/dev/null",
        ogg_path, SAMPLE_RATE, wav_path);
    return system(cmd);
}

static int write_wav(const char *path, float *samples, int n_frames) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int data_size = n_frames * 2;
    int file_size = 44 + data_size;
    fwrite("RIFF", 1, 4, f);
    int32_t val = file_size - 8; fwrite(&val, 4, 1, f);
    fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f);
    val = 16; fwrite(&val, 4, 1, f);
    int16_t sval = 1; fwrite(&sval, 2, 1, f);
    sval = 1; fwrite(&sval, 2, 1, f);
    val = SAMPLE_RATE; fwrite(&val, 4, 1, f);
    val = SAMPLE_RATE * 2; fwrite(&val, 4, 1, f);
    sval = 2; fwrite(&sval, 2, 1, f);
    sval = 16; fwrite(&sval, 2, 1, f);
    fwrite("data", 1, 4, f);
    val = data_size; fwrite(&val, 4, 1, f);
    for (int i = 0; i < n_frames; i++) {
        int16_t s = (int16_t)(samples[i] * 32767.0f);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
    return 0;
}

/* ================================================================
 * AUDIO MIXER
 * ================================================================ */

static void mix_sample(float *timeline, int timeline_frames,
                       const char *sample_path, float start_sec, float gain) {
    char wav_path[512];
    snprintf(wav_path, sizeof(wav_path), "%s", sample_path);
    char *ext = strrchr(wav_path, '.');
    if (ext && strcmp(ext, ".ogg") == 0) {
        strcpy(ext, ".wav");
        if (access(wav_path, F_OK) != 0) {
            ogg_to_wav(sample_path, wav_path);
        }
    } else if (!ext || strcmp(ext, ".wav") != 0) {
        return;
    }
    
    float *sample_data = NULL;
    int sample_frames = 0;
    if (read_wav(wav_path, &sample_data, &sample_frames) < 0) {
        fprintf(stderr, "  read_wav failed: %.80s\n", wav_path);
        return;
    }
    
    int start_frame = (int)(start_sec * SAMPLE_RATE);
    
    /* Short fade in/out to prevent clicking at sample boundaries */
    int fade = 220; /* ~5ms at 44100Hz */
    if (fade > sample_frames / 4) fade = sample_frames / 4;
    
    for (int i = 0; i < sample_frames && (start_frame + i) < timeline_frames; i++) {
        float env = 1.0f;
        if (i < fade) env = (float)i / fade;
        else if (i >= sample_frames - fade) env = (float)(sample_frames - i) / fade;
        timeline[start_frame + i] += sample_data[i] * gain * env;
    }
    free(sample_data);
}

static void normalize_timeline(float *timeline, int n_frames) {
    float peak = 0;
    for (int i = 0; i < n_frames; i++) {
        float a = fabsf(timeline[i]);
        if (a > peak) peak = a;
    }
    if (peak > 0.01f) {
        float scale = 0.95f / peak;
        for (int i = 0; i < n_frames; i++) timeline[i] *= scale;
    }
}

/* ================================================================
 * VIDEO COMPOSITING
 * ================================================================ */

static int render_video(note_event *events, int n_events, float total_dur,
                        const char *output_mp4) {
    printf("render_video: events=%p, n=%d, dur=%.1f, out=%s\n", (void*)events, n_events, total_dur, output_mp4);
    
    /* Collect unique video clips used (limit 8 for ffmpeg stability) */
    char unique_videos[8][512];
    float unique_starts[8];
    int n_unique = 0;
    
    for (int i = 0; i < n_events; i++) {
        if (strlen(events[i].video_path) == 0) continue;
        
        printf("  event %d: video='%s'\n", i, events[i].video_path);
        
        int found = 0;
        for (int j = 0; j < n_unique; j++) {
            if (strcmp(unique_videos[j], events[i].video_path) == 0) {
                found = 1;
                break;
            }
        }
        if (!found && n_unique < 8) {
            strncpy(unique_videos[n_unique], events[i].video_path, 511);
            unique_starts[n_unique] = events[i].start_time;
            n_unique++;
        }
    }
    
    if (n_unique == 0) {
        /* No video — black background */
        char cmd[2048];
        snprintf(cmd, sizeof(cmd),
            FFMPEG_PATH " -y -f lavfi -i \"color=c=black:s=854x480:r=30:d=%.1f\" "
            "-i /tmp/ytpmv_full_audio.wav "
            "-c:v libx264 -preset fast -crf 23 -pix_fmt yuv420p "
            "-c:a aac -b:a 128k -shortest \"%s\"",
            total_dur + 1.0f, output_mp4);
        return system(cmd);
    }
    
    /* Build ffmpeg command with overlay chain */
    #define CMD_BUF_SIZE 131072
    char *cmd = malloc(CMD_BUF_SIZE);
    if (!cmd) return -1;
    int pos = 0;
    
    pos += snprintf(cmd + pos, CMD_BUF_SIZE - pos, FFMPEG_PATH " -y ");
    
    /* Background */
    pos += snprintf(cmd + pos, CMD_BUF_SIZE - pos,
        "-f lavfi -i \"color=c=black:s=854x480:r=30:d=%.1f\" ", total_dur + 1.0f);
    
    /* Video inputs */
    for (int i = 0; i < n_unique; i++) {
        pos += snprintf(cmd + pos, CMD_BUF_SIZE - pos,
            "-i \"%s\" ", unique_videos[i]);
    }
    
    /* Audio input */
    pos += snprintf(cmd + pos, CMD_BUF_SIZE - pos,
        "-i /tmp/ytpmv_full_audio.wav ");
    
    /* Filter complex */
    pos += snprintf(cmd + pos, CMD_BUF_SIZE - pos, "-filter_complex \"");
    
    /* Scale each video */
    for (int i = 0; i < n_unique; i++) {
        pos += snprintf(cmd + pos, CMD_BUF_SIZE - pos,
            "[%d:v]scale=854:480,setsar=1,format=yuva420p[v%d]; ",
            i + 1, i);
    }
    
    /* Overlay chain */
    if (n_unique == 1) {
        pos += snprintf(cmd + pos, CMD_BUF_SIZE - pos,
            "[0:v][v0]overlay=shortest=0:x=(W-w)/2:y=(H-h)/2:enable='gte(t,%.3f)'[outv]\"",
            unique_starts[0]);
    } else {
        pos += snprintf(cmd + pos, CMD_BUF_SIZE - pos,
            "[0:v][v0]overlay=shortest=0:x=(W-w)/2:y=(H-h)/2:enable='gte(t,%.3f)'[ov0]; ",
            unique_starts[0]);
        
        for (int i = 1; i < n_unique - 1; i++) {
            pos += snprintf(cmd + pos, CMD_BUF_SIZE - pos,
                "[ov%d][v%d]overlay=shortest=0:x=(W-w)/2:y=(H-h)/2:enable='gte(t,%.3f)'[ov%d]; ",
                i-1, i, unique_starts[i], i);
        }
        
        pos += snprintf(cmd + pos, CMD_BUF_SIZE - pos,
            "[ov%d][v%d]overlay=shortest=0:x=(W-w)/2:y=(H-h)/2:enable='gte(t,%.3f)'[outv]\"",
            n_unique - 2, n_unique - 1, unique_starts[n_unique - 1]);
    }
    
    pos += snprintf(cmd + pos, CMD_BUF_SIZE - pos, " ");
    
    /* Map: video from filter, audio from last input */
    pos += snprintf(cmd + pos, CMD_BUF_SIZE - pos,
        "-map \"[outv]\" -map %d:a ",
        n_unique + 1);
    
    /* Codecs */
    pos += snprintf(cmd + pos, CMD_BUF_SIZE - pos,
        "-c:v libx264 -preset fast -crf 23 -pix_fmt yuv420p "
        "-c:a aac -b:a 128k -shortest \"%s\"", output_mp4);
    
    printf("Compositing %d video clips...\n", n_unique);
    printf("CMD len: %d\n", pos);
    printf("Output: %s\n", output_mp4);
    int ret = system(cmd);
    free(cmd);
    return ret;
}

/* ================================================================
 * MAIN
 * ================================================================ */

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0); /* unbuffered output */
    printf("START\n"); fflush(stdout);
    
    if (argc < 4) {
        printf("Usage: %s <character> <input.mid> <output.mp4>\n", argv[0]);
        return 1;
    }
    
    const char *character = argv[1];
    const char *midi_path = argv[2];
    const char *output_path = argv[3];
    
    printf("=== YTPMV Full Render (R151) ===\n");
    printf("Character: %s\nMIDI: %s\nOutput: %s\n\n", character, midi_path, output_path);
    
    /* Scan depot */
    printf("Scanning depot...\n");
    if (scan_depot(character) == 0) {
        printf("ERROR: no samples found\n");
        return 1;
    }
    printf("Depot scan complete: %d audio, %d video\n", n_audio, n_video);
    
    /* Load MIDI */
    wb_smf *midi = wb_smf_load(midi_path);
    if (!midi) { printf("ERROR: failed to load MIDI\n"); return 1; }
    
    int n_notes = wb_smf_note_count(midi);
    const wb_note *notes = wb_smf_notes(midi);
    printf("MIDI: %d notes\n", n_notes);
    
    // Trace first 10 notes
    for (int i = 0; i < 10 && i < n_notes; i++) {
        fprintf(stderr, "  Note %d: pitch=%d vel=%d start=%.3f dur=%.3f\n",
                i, notes[i].pitch, notes[i].vel, notes[i].start, notes[i].dur);
    }
    
    // Count zero-duration notes
    int zero_dur = 0;
    for (int i = 0; i < n_notes; i++) if (notes[i].dur <= 0.001) zero_dur++;
    fprintf(stderr, "  Zero-duration notes: %d/%d\n", zero_dur, n_notes);
    
    if (n_notes == 0) { wb_smf_free(midi); return 1; }
    
    /* Calculate duration */
    float total_dur = 0;
    for (int i = 0; i < n_notes; i++) {
        float end = notes[i].start + notes[i].dur;
        if (end > total_dur) total_dur = end;
    }
    total_dur += 1.0f;
    printf("Duration: %.1f seconds\n", total_dur);
    
    /* Allocate timeline */
    int timeline_frames = (int)(total_dur * SAMPLE_RATE);
    float *timeline = calloc(timeline_frames, sizeof(float));
    if (!timeline) { printf("ERROR: alloc failed\n"); wb_smf_free(midi); return 1; }
    
    /* Process notes with debouncing to prevent machine-gun effect */
    note_event *events = calloc(MAX_NOTES, sizeof(note_event));
    if (!events) { printf("ERROR: alloc events failed\n"); wb_smf_free(midi); return 1; }
    
    int n_events = 0;
    int processed = 0, skipped = 0;
    float last_trigger_time[128] = {0}; /* per-pitch debounce */
    float debounce_time = 0.05f; /* 50ms minimum between same-pitch triggers */
    
    printf("Processing notes...\n");
    for (int i = 0; i < n_notes && n_events < MAX_NOTES; i++) {
        if (i % 200 == 0) printf("  Note %d/%d...\n", i, n_notes);
        
        /* Debounce: skip if same pitch triggered too recently */
        int pitch = notes[i].pitch;
        if (pitch >= 0 && pitch < 128) {
            float elapsed = (float)notes[i].start - last_trigger_time[pitch];
            if (elapsed < debounce_time && elapsed >= 0) {
                skipped++;
                continue;
            }
            last_trigger_time[pitch] = (float)notes[i].start;
        }
        
        /* Find best audio sample */
        char audio_path[512];
        int sample_midi = find_best_audio(notes[i].pitch, audio_path, sizeof(audio_path), 0);
        if (sample_midi < 0) { skipped++; continue; }
        
        /* Find best video clip (round-robin for variety) */
        char video_path[512] = {0};
        static int idx_state[128] = {0};
        find_best_video(notes[i].pitch, video_path, sizeof(video_path), idx_state);
        
        /* Calculate gain: velocity-based with boost for oneshots */
        float gain = (float)notes[i].vel / 127.0f;
        if (gain < 0.1f) gain = 0.5f;
        /* Boost oneshot samples since they're normalized */
        if (strstr(audio_path, "oneshot") != NULL) {
            gain *= 1.5f;
        }
        if (gain > 2.0f) gain = 2.0f;
        
        /* Mix audio into timeline */
        mix_sample(timeline, timeline_frames, audio_path, (float)notes[i].start, gain);
        
        /* Store event for video */
        events[n_events].start_time = (float)notes[i].start;
        events[n_events].duration = (float)notes[i].dur;
        events[n_events].midi_note = notes[i].pitch;
        events[n_events].velocity = notes[i].vel;
        events[n_events].gain = gain;
        strncpy(events[n_events].audio_path, audio_path, 511);
        strncpy(events[n_events].video_path, video_path, 511);
        n_events++;
        processed++;
    }
    
    printf("Processed %d notes, skipped %d\n", processed, skipped);
    
    // Trace: how much audio is in the timeline?
    int tz = 0; float tp = 0;
    for (int i = 0; i < timeline_frames; i++) {
        if (fabsf(timeline[i]) > 0.001f) tz++;
        if (fabsf(timeline[i]) > tp) tp = fabsf(timeline[i]);
    }
    fprintf(stderr, "Timeline: %d/%d non-silent (%.1f%%), peak=%.4f\n", 
            tz, timeline_frames, 100.0f*tz/timeline_frames, tp);
    
    /* Normalize audio */
    normalize_timeline(timeline, timeline_frames);
    
    /* Write WAV */
    printf("Writing audio...\n");
    int wav_ret = write_wav("/tmp/ytpmv_full_audio.wav", timeline, timeline_frames);
    free(timeline);
    
    /* Render video */
    printf("Rendering video...\n");
    int vid_ret = render_video(events, n_events, total_dur, output_path);
    free(events);
    
    wb_smf_free(midi);
    
    printf("\n=== DONE ===\n");
    printf("Audio: %s\n", wav_ret == 0 ? "OK" : "FAILED");
    printf("Video: %s\n", vid_ret == 0 ? "OK" : "FAILED");
    printf("Output: %s\n", output_path);
    
    return (wav_ret == 0 && vid_ret == 0) ? 0 : 1;
}
