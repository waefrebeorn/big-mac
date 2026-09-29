/* mk_ytpmv_v2.c — YTPMV Renderer v2 (R152)
 *
 * Architecture: Signature Sample Approach
 *
 * 1. Load MIDI → note events
 * 2. Select 3-5 SIGNATURE samples per character (sustained vowels work best)
 * 3. For each note: pick closest signature sample, pitch-shift to match, mix into timeline
 * 4. Video: background loop + character overlay at note times
 * 5. Output: MP4 with proper loudness normalization
 *
 * This replaces the broken "one sample per note" approach that caused cacophony.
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
#include "wbus/wbus_toolpath.h"
#include "wbus/wbus_smf.h"

#define DEPOT wb_asset_dir()
#define FFMPEG_PATH wb_tool_path("ffmpeg")
#define PYTHON_PATH wb_tool_path("python3")
#define MAX_NOTES 16384
#define SAMPLE_RATE 44100
#define MAX_SAMPLES 2048
#define MAX_SIG_SAMPLES 16

typedef struct {
    float start_time, duration;
    int midi_note, velocity;
} note_event;

typedef struct {
    char path[512];
    int midi_note;
    float duration;
    float rms;
} sample_entry;

/* Global sample banks */
static sample_entry audio_samples[MAX_SAMPLES];
static int n_audio = 0;

/* Signature samples — the few we actually use for melody */
static sample_entry sig_samples[MAX_SIG_SAMPLES];
static int n_sig = 0;

/* ================================================================
 * SAMPLE SELECTION
 * ================================================================ */

static float get_sample_rms(const char *path) {
    /* Quick RMS estimate using ffmpeg */
    char cmd[2048];
    snprintf(cmd, sizeof(cmd),
        FFMPEG_PATH " -i \"%s\" -af \"volumedetect\" -f null /dev/null 2>&1 | grep mean_volume",
        path);
    FILE *fp = popen(cmd, "r");
    if (!fp) return 0;
    char buf[256];
    float rms = 0;
    while (fgets(buf, sizeof(buf), fp)) {
        float db;
        if (sscanf(buf, "[Parsed_volumedetect_0 @ %*[^]]] mean_volume: %f dB", &db) == 1) {
            rms = powf(10.0f, db / 20.0f);
        }
    }
    pclose(fp);
    return rms;
}

static int scan_audio_bank(const char *character) {
    char cmd[4096];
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
    if (!fp) return 0;

    char buf[1024];
    while (fgets(buf, sizeof(buf), fp)) {
        int midi;
        char *sep = strchr(buf, '|');
        if (!sep) continue;
        *sep = '\0';
        midi = atoi(buf);
        char *path = sep + 1;
        size_t len = strlen(path);
        if (len > 0 && path[len-1] == '\n') path[len-1] = '\0';

        if (n_audio < MAX_SAMPLES) {
            audio_samples[n_audio].midi_note = midi;
            strncpy(audio_samples[n_audio].path, path, 511);
            audio_samples[n_audio].duration = 0;
            audio_samples[n_audio].rms = 0;
            n_audio++;
        }
    }
    pclose(fp);
    return n_audio;
}

static void select_signature_samples(void) {
    /* Select 12 signature samples covering the full pitch range.
     * Strategy: pick samples at every semitone from MIDI 53-72.
     * This gives maximum variety — each note has its own sample.
     * Prefer shorter samples (<2s) for tighter rhythm. */

    int targets[] = {53, 55, 57, 58, 60, 62, 63, 65, 67, 68, 70, 72};
    int n_targets = sizeof(targets) / sizeof(targets[0]);

    for (int t = 0; t < n_targets && n_sig < MAX_SIG_SAMPLES; t++) {
        int best = -1;
        int best_dist = 999;

        for (int i = 0; i < n_audio; i++) {
            int dist = abs(audio_samples[i].midi_note - targets[t]);
            if (dist < best_dist) {
                best_dist = dist;
                best = i;
            }
        }

        if (best >= 0 && best_dist <= 3) {
            sig_samples[n_sig] = audio_samples[best];
            printf("  Signature %d: MIDI %d (target %d, dist %d) → %.80s\n",
                   n_sig, audio_samples[best].midi_note, targets[t], best_dist,
                   audio_samples[best].path);
            n_sig++;
        }
    }

    printf("Selected %d signature samples\n", n_sig);
}

/* ================================================================
 * AUDIO MIXER (same as v1 but with signature samples)
 * ================================================================ */

static int read_wav(const char *path, float **out_samples, int *out_frames) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char hdr[44];
    if (fread(hdr, 1, 44, f) != 44) { fclose(f); return -1; }
    if (memcmp(hdr, "RIFF", 4) != 0) { fclose(f); return -1; }

    /* Find the 'data' chunk — skip LIST, INFO, etc. */
    int data_size = 0;
    int offset = 36;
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
        offset += 8 + chunk_size + (chunk_size & 1);
        if (offset > 1024) break;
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

static int ogg_to_wav_pitch_shift(const char *ogg_path, const char *wav_path, int semitones) {
    /* Convert OGG to WAV with formant-preserving pitch shift using rubberband.
     * Rubberband preserves vocal character (formants) while changing pitch.
     * This is the same library used by professional YTPMV producers. */
    char cmd[4096];
    if (semitones == 0) {
        snprintf(cmd, sizeof(cmd),
            FFMPEG_PATH " -y -i \"%s\" -ar %d -ac 1 -c:a pcm_s16le \"%s\" 2>/dev/null",
            ogg_path, SAMPLE_RATE, wav_path);
    } else {
        /* rubberband: pitch ratio = 2^(semitones/12), formant preservation on */
        float ratio = powf(2.0f, semitones / 12.0f);
        snprintf(cmd, sizeof(cmd),
            FFMPEG_PATH " -y -i \"%s\" "
            "-af \"rubberband=pitch=%.6f:formant=preserved:smoothing=on\" "
            "-ar %d -ac 1 -c:a pcm_s16le \"%s\" 2>/dev/null",
            ogg_path, ratio, SAMPLE_RATE, wav_path);
    }
    return system(cmd);
}

static void mix_sample_pitch_shift(float *timeline, int timeline_frames,
                                    const char *sample_path, int sample_midi,
                                    int target_midi, float start_sec, float gain) {
    char wav_path[512];
    int semitones = target_midi - sample_midi;

    /* Create a unique WAV path based on the pitch shift */
    if (semitones == 0) {
        snprintf(wav_path, sizeof(wav_path), "%s.wav", sample_path);
    } else {
        snprintf(wav_path, sizeof(wav_path), "%s_p%d.wav", sample_path, semitones);
    }

    char *ext = strrchr(wav_path, '.');
    /* Find the .ogg extension in the source path to replace */
    char *src_ext = strrchr(sample_path, '.');
    if (src_ext && strcmp(src_ext, ".ogg") == 0) {
        if (access(wav_path, F_OK) != 0) {
            ogg_to_wav_pitch_shift(sample_path, wav_path, semitones);
        }
    } else {
        snprintf(wav_path, sizeof(wav_path), "%s", sample_path);
        if (!src_ext || strcmp(src_ext, ".wav") != 0) return;
    }

    float *sample_data = NULL;
    int sample_frames = 0;
    if (read_wav(wav_path, &sample_data, &sample_frames) < 0) return;

    int start_frame = (int)(start_sec * SAMPLE_RATE);
    int fade = 220; /* ~5ms fade */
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
 * VIDEO COMPOSITING
 * ================================================================ */

static int render_video(const char *audio_wav, float total_dur, const char *output_mp4) {
    /* Use a looping SpongeBob video as background.
     * Pick a good clip and loop it for the full song duration. */
    static char bg_video_p[512];
    snprintf(bg_video_p, sizeof bg_video_p, "%s/misc_spongebob_official_SpongeBob and Patrick_0050_midi62.mp4", wb_samples_video_dir());
    const char *bg_video = bg_video_p;

    char cmd[8192];
    snprintf(cmd, sizeof(cmd),
        FFMPEG_PATH " -y "
        "-i \"%s\" "           /* Input 0: background video */
        "-i \"%s\" "           /* Input 1: audio WAV */
        "-filter_complex \""
        "[0:v]scale=854:480,setsar=1,loop=loop=-1:size=240:start=0,fps=30[bg]\" "
        "-map \"[bg]\" -map 1:a "
        "-c:v libx264 -preset fast -crf 23 -pix_fmt yuv420p "
        "-c:a aac -b:a 128k "
        "-shortest "
        "-af \"loudnorm=I=-16:TP=-1.5:LRA=11\" "
        "\"%s\"",
        bg_video, audio_wav, output_mp4);

    printf("Rendering video with background loop...\n");
    printf("Background: %s\n", bg_video);
    return system(cmd);
}

/* ================================================================
 * MAIN
 * ================================================================ */

int main(int argc, char **argv) {
    if (argc < 4) {
        printf("Usage: %s <character> <input.mid> <output.mp4>\n", argv[0]);
        return 1;
    }

    const char *character = argv[1];
    const char *midi_path = argv[2];
    const char *output_path = argv[3];

    printf("=== YTPMV Renderer v2 (R152) ===\n");
    printf("Character: %s\nMIDI: %s\nOutput: %s\n\n", character, midi_path, output_path);

    /* Step 1: Scan audio bank */
    printf("Scanning audio bank...\n");
    if (scan_audio_bank(character) == 0) {
        printf("ERROR: no samples found\n");
        return 1;
    }
    printf("Found %d audio samples\n", n_audio);

    /* Step 2: Select signature samples */
    printf("Selecting signature samples...\n");
    select_signature_samples();
    if (n_sig == 0) {
        printf("ERROR: could not select signature samples\n");
        return 1;
    }

    /* Step 3: Load MIDI */
    wb_smf *midi = wb_smf_load(midi_path);
    if (!midi) { printf("ERROR: failed to load MIDI\n"); return 1; }
    int n_notes = wb_smf_note_count(midi);
    const wb_note *notes = wb_smf_notes(midi);
    printf("MIDI: %d notes\n", n_notes);

    if (n_notes == 0) { wb_smf_free(midi); return 1; }

    /* Step 4: Calculate duration */
    float total_dur = 0;
    for (int i = 0; i < n_notes; i++) {
        float end = notes[i].start + notes[i].dur;
        if (end > total_dur) total_dur = end;
    }
    total_dur += 1.0f;
    printf("Duration: %.1f seconds\n", total_dur);

    /* Step 5: Allocate timeline */
    int timeline_frames = (int)(total_dur * SAMPLE_RATE);
    float *timeline = calloc(timeline_frames, sizeof(float));
    if (!timeline) { printf("ERROR: alloc failed\n"); wb_smf_free(midi); return 1; }

    /* Step 6: Process notes — use signature samples with pitch matching */
    printf("Processing notes with signature samples...\n");
    int processed = 0, skipped = 0;
    float last_trigger[128] = {0};
    float debounce = 0.05f; /* 50ms */

    for (int i = 0; i < n_notes; i++) {
        if (i % 200 == 0) printf("  Note %d/%d...\n", i, n_notes);

        /* Debounce */
        int pitch = notes[i].pitch;
        if (pitch >= 0 && pitch < 128) {
            float elapsed = (float)notes[i].start - last_trigger[pitch];
            if (elapsed < debounce && elapsed >= 0) { skipped++; continue; }
            last_trigger[pitch] = (float)notes[i].start;
        }

        /* Find closest signature sample */
        int best_sig = -1;
        int best_dist = 999;
        for (int s = 0; s < n_sig; s++) {
            int dist = abs(sig_samples[s].midi_note - notes[i].pitch);
            if (dist < best_dist) { best_dist = dist; best_sig = s; }
        }

        if (best_sig < 0) { skipped++; continue; }

        /* Gain from velocity */
        float gain = (float)notes[i].vel / 127.0f;
        if (gain < 0.1f) gain = 0.5f;

        /* Mix signature sample into timeline, pitch-shifted to match note */
        mix_sample_pitch_shift(timeline, timeline_frames, sig_samples[best_sig].path,
                               sig_samples[best_sig].midi_note, notes[i].pitch,
                               (float)notes[i].start, gain);
        processed++;
    }

    printf("Processed %d notes, skipped %d\n", processed, skipped);

    /* Step 7: Analyze timeline */
    int non_silent = 0;
    float peak = 0;
    for (int i = 0; i < timeline_frames; i++) {
        if (fabsf(timeline[i]) > 0.001f) non_silent++;
        if (fabsf(timeline[i]) > peak) peak = fabsf(timeline[i]);
    }
    printf("Timeline: %d/%d non-silent (%.1f%%), peak=%.4f\n",
           non_silent, timeline_frames, 100.0f*non_silent/timeline_frames, peak);

    /* Step 8: Normalize */
    normalize_timeline(timeline, timeline_frames);

    /* Step 9: Write WAV */
    printf("Writing audio...\n");
    int wav_ret = write_wav("/tmp/ytpmv_v2_audio.wav", timeline, timeline_frames);
    free(timeline);

    /* Step 10: Render video */
    int vid_ret = render_video("/tmp/ytpmv_v2_audio.wav", total_dur, output_path);

    wb_smf_free(midi);

    printf("\n=== DONE ===\n");
    printf("Audio: %s\n", wav_ret == 0 ? "OK" : "FAILED");
    printf("Video: %s\n", vid_ret == 0 ? "OK" : "FAILED");
    printf("Output: %s\n", output_path);

    return (wav_ret == 0 && vid_ret == 0) ? 0 : 1;
}
