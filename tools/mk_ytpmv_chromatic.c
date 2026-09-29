/* mk_ytpmv_chromatic.c — Build chromatic instrument from single sample + render YTPMV.
 *
 * The REAL YTPMV technique (from Cantersoft tutorial):
 * 1. Take ONE good vocal sample
 * 2. Create chromatic scale: duplicate + pitch-shift each semitone
 * 3. Build instrument where each MIDI note triggers its pre-tuned sample
 * 4. Feed MIDI → output
 *
 * This avoids real-time pitch shift quality loss.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "wbus/wbus_compositor.h"
#include "wbus/wbus_toolpath.h"
#include "wbus/wbus_smf.h"

#define SAMPLE_RATE 44100
#define MAX_NOTES 16384
#define FFMPEG_PATH wb_tool_path("ffmpeg")

static int ogg_to_wav(const char *ogg_path, const char *wav_path) {
    char cmd[2048];
    snprintf(cmd, sizeof(cmd),
        FFMPEG_PATH " -y -i \"%s\" -ar %d -ac 1 -c:a pcm_s16le \"%s\" 2>/dev/null",
        ogg_path, SAMPLE_RATE, wav_path);
    return system(cmd);
}

static int read_wav(const char *path, float **out_samples, int *out_frames) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char hdr[44];
    if (fread(hdr, 1, 44, f) != 44) { fclose(f); return -1; }
    if (memcmp(hdr, "RIFF", 4) != 0) { fclose(f); return -1; }

    int data_size = 0, offset = 36;
    while (1) {
        fseek(f, offset, SEEK_SET);
        char chunk_hdr[8];
        if (fread(chunk_hdr, 1, 8, f) != 8) break;
        int chunk_size = *(int*)(chunk_hdr + 4);
        if (memcmp(chunk_hdr, "data", 4) == 0) { data_size = chunk_size; offset += 8; break; }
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

static int write_wav(const char *path, float *samples, int n_frames) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int data_size = n_frames * 2;
    fwrite("RIFF", 1, 4, f);
    int32_t v = 36 + data_size; fwrite(&v, 4, 1, f);
    fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f);
    v = 16; fwrite(&v, 4, 1, f);
    int16_t w = 1; fwrite(&w, 2, 1, f);
    w = 1; fwrite(&w, 2, 1, f);
    v = SAMPLE_RATE; fwrite(&v, 4, 1, f);
    v = SAMPLE_RATE * 2; fwrite(&v, 4, 1, f);
    w = 2; fwrite(&w, 2, 1, f);
    w = 16; fwrite(&w, 2, 1, f);
    fwrite("data", 1, 4, f);
    v = data_size; fwrite(&v, 4, 1, f);
    for (int i = 0; i < n_frames; i++) {
        int16_t s = (int16_t)(samples[i] * 32767.0f);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        printf("Usage: %s <sample.ogg> <input.mid> <output.mp4>\n", argv[0]);
        printf("  sample.ogg - single vocal sample (will build chromatic instrument)\n");
        printf("  input.mid  - MIDI file to play through the instrument\n");
        printf("  output.mp4 - output video\n");
        return 1;
    }

    const char *sample_ogg = argv[1];
    const char *midi_path = argv[2];
    const char *output_path = argv[3];

    printf("=== YTPMV Chromatic Instrument Renderer ===\n");
    printf("Sample: %s\nMIDI: %s\nOutput: %s\n\n", sample_ogg, midi_path, output_path);

    /* Step 1: Convert sample to WAV */
    printf("Loading sample...\n");
    char sample_wav[] = "/tmp/ytpmv_chromatic_sample.wav";
    if (ogg_to_wav(sample_ogg, sample_wav) != 0) {
        printf("ERROR: cannot convert sample\n");
        return 1;
    }

    float *sample_audio = NULL;
    int sample_frames = 0;
    if (read_wav(sample_wav, &sample_audio, &sample_frames) < 0) {
        printf("ERROR: cannot read sample WAV\n");
        return 1;
    }
    printf("Sample: %d frames (%.2fs)\n", sample_frames, (float)sample_frames / SAMPLE_RATE);

    /* Step 2: Build chromatic instrument.
     * For each semitone from -12 to +12, pitch-shift the sample.
     * Store as individual WAV files for each note. */
    printf("Building chromatic instrument (25 semitones)...\n");

    #define NUM_NOTES 25
    #define ROOT_MIDI 60  /* Middle C */

    float *note_audio[NUM_NOTES];
    int note_frames[NUM_NOTES];

    for (int i = 0; i < NUM_NOTES; i++) {
        int semitones = i - 12;  /* -12 to +12 */
        float ratio = powf(2.0f, semitones / 12.0f);

        char shifted_wav[256];
        snprintf(shifted_wav, sizeof(shifted_wav), "/tmp/ytpmv_note_%02d.wav", i);

        /* Use rubberband for formant-preserving pitch shift */
        char cmd[2048];
        snprintf(cmd, sizeof(cmd),
            FFMPEG_PATH " -y -i \"%s\" -af \"rubberband=pitch=%.6f\" "
            "-ar %d -ac 1 -c:a pcm_s16le \"%s\" 2>/dev/null",
            sample_wav, ratio, SAMPLE_RATE, shifted_wav);

        int ret = system(cmd);
        if (ret != 0) {
            printf("  Note %+3d: FAILED\n", semitones);
            note_audio[i] = NULL;
            note_frames[i] = 0;
            continue;
        }

        /* Read back */
        if (read_wav(shifted_wav, &note_audio[i], &note_frames[i]) < 0) {
            printf("  Note %+3d: read failed\n", semitones);
            note_audio[i] = NULL;
            note_frames[i] = 0;
            continue;
        }

        printf("  Note %+3d (MIDI %d): %d frames\n", semitones, ROOT_MIDI + semitones, note_frames[i]);
    }

    /* Step 3: Load MIDI */
    printf("Loading MIDI...\n");
    wb_smf *midi = wb_smf_load(midi_path);
    if (!midi) { printf("ERROR: cannot load MIDI\n"); return 1; }
    int n_notes = wb_smf_note_count(midi);
    const wb_note *notes = wb_smf_notes(midi);
    printf("MIDI: %d notes\n", n_notes);

    /* Step 4: Render — for each MIDI note, play the closest chromatic note */
    printf("Rendering...\n");
    float total_dur = 0;
    for (int i = 0; i < n_notes; i++) {
        float end = notes[i].start + notes[i].dur;
        if (end > total_dur) total_dur = end;
    }
    total_dur += 1.0f;

    int total_frames = (int)(total_dur * SAMPLE_RATE);
    float *master = calloc(total_frames, sizeof(float));
    if (!master) { printf("ERROR: OOM\n"); return 1; }

    int rendered = 0;
    for (int i = 0; i < n_notes; i++) {
        int target_midi = notes[i].pitch;

        /* Find closest chromatic note */
        int best_note = 12;  /* root */
        int best_dist = 999;
        for (int n = 0; n < NUM_NOTES; n++) {
            if (!note_audio[n]) continue;
            int dist = abs((ROOT_MIDI + (n - 12)) - target_midi);
            if (dist < best_dist) { best_dist = dist; best_note = n; }
        }

        if (!note_audio[best_note]) continue;

        /* Calculate legato duration */
        float start_sec = (float)notes[i].start;
        float dur_sec;
        if (i + 1 < n_notes) {
            dur_sec = (float)notes[i+1].start - (float)notes[i].start;
        } else {
            dur_sec = notes[i].dur > 0 ? (float)notes[i].dur : 0.15f;
        }
        if (dur_sec > 0.6f) dur_sec = 0.6f;
        if (dur_sec <= 0.01f) dur_sec = 0.15f;

        float vel_gain = (float)notes[i].vel / 127.0f;
        if (vel_gain < 0.1f) vel_gain = 0.5f;

        /* Mix into master */
        int offset = (int)(start_sec * SAMPLE_RATE);
        int len = (int)(dur_sec * SAMPLE_RATE);
        int max_len = note_frames[best_note];
        if (len > max_len) len = max_len;

        int fade = (int)(SAMPLE_RATE * 0.005f);
        if (fade > len / 4) fade = len / 4;

        for (int j = 0; j < len && (offset + j) < total_frames; j++) {
            float env = 1.0f;
            if (j < fade) env = (float)j / fade;
            if (j > len - fade) env = (float)(len - j) / fade;
            master[offset + j] += note_audio[best_note][j] * vel_gain * env;
        }
        rendered++;

        if (i % 200 == 0) printf("  Note %d/%d...\n", i, n_notes);
    }
    printf("Rendered %d/%d notes\n", rendered, n_notes);

    /* Step 5: Normalize */
    float peak = 0.0001f;
    for (int i = 0; i < total_frames; i++) {
        float a = fabsf(master[i]);
        if (a > peak) peak = a;
    }
    if (peak > 0) {
        float gain = 0.7f / peak;
        for (int i = 0; i < total_frames; i++) master[i] *= gain;
    }

    /* Step 6: Write WAV */
    printf("Writing audio...\n");
    const char *audio_wav = "/tmp/ytpmv_chromatic_audio.wav";
    write_wav(audio_wav, master, total_frames);
    free(master);

    /* Step 7: Composite video */
    printf("Compositing video...\n");
    char cmd[4096];
    snprintf(cmd, sizeof(cmd),
        FFMPEG_PATH " -y "
        "-f lavfi -i \"color=c=0x101030:s=854x480:r=30:d=%.1f\" "
        "-i \"%s\" "
        "-c:v libx264 -preset fast -crf 23 -pix_fmt yuv420p "
        "-c:a aac -b:a 128k "
        "-af \"loudnorm=I=-14:TP=-1:LRA=11\" "
        "-shortest \"%s\"",
        total_dur + 1.0f, audio_wav, output_path);

    int rc = system(cmd);

    /* Cleanup */
    for (int i = 0; i < NUM_NOTES; i++) {
        if (note_audio[i]) free(note_audio[i]);
    }
    free(sample_audio);
    wb_smf_free(midi);

    if (rc == 0) printf("\n[DONE] %s\n", output_path);
    else printf("\n[FAIL] rc=%d\n", rc);

    return rc;
}
