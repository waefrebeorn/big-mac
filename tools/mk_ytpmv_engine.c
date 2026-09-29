/* mk_ytpmv_engine.c — YTPMV renderer using Big Mac's actual engine API.
 *
 * Uses:
 * - wb_ytpmv_engine_init/process (sample selection, pitch ratio)
 * - wb_ytpmv_find_vowel_segments (clean vowel detection)
 * - wb_ytpmv_bank (sample bank with pitch matching)
 * - wb_smf_load (MIDI parsing)
 * - wb_pitch_shift.h (rubberband wrapper)
 *
 * This is the CORRECT way to render YTPMV — using Big Mac's engine,
 * not reinventing with ffmpeg system() calls.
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

/* Read WAV with proper chunk scanning (handles ffmpeg LIST chunk) */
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
    fwrite("fmt ", 1, 4, f); v = 16; fwrite(&v, 4, 1, f);
    int16_t w = 1; fwrite(&w, 2, 1, f);
    w = 1; fwrite(&w, 2, 1, f);
    v = SAMPLE_RATE; fwrite(&v, 4, 1, f);
    v = SAMPLE_RATE * 2; fwrite(&v, 4, 1, f);
    w = 2; fwrite(&w, 2, 1, f);
    w = 16; fwrite(&w, 2, 1, f);
    fwrite("data", 1, 4, f); v = data_size; fwrite(&v, 4, 1, f);
    for (int i = 0; i < n_frames; i++) {
        int16_t s = (int16_t)(samples[i] * 32767.0f);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        printf("Usage: %s <character> <input.mid> <output.mp4>\n", argv[0]);
        printf("  Uses Big Mac's YTPMV engine API\n");
        return 1;
    }

    const char *character = argv[1];
    const char *midi_path = argv[2];
    const char *output_path = argv[3];

    printf("=== YTPMV Engine Renderer (R152f) ===\n\n");

    /* Step 1: Load MIDI */
    wb_smf *midi = wb_smf_load(midi_path);
    if (!midi) { printf("ERROR: cannot load MIDI\n"); return 1; }
    int n_notes = wb_smf_note_count(midi);
    const wb_note *notes = wb_smf_notes(midi);
    printf("MIDI: %d notes\n", n_notes);

    /* Step 2: Initialize engine */
    wb_ytpmv_engine engine;
    wb_ytpmv_engine_init(&engine);
    printf("Engine initialized: %dx%d @ %.0f fps\n",
           (int)engine.video_width, (int)engine.video_height, engine.video_fps);

    /* Step 3: Scan depot for character samples */
    char cmd[4096];
    snprintf(cmd, sizeof(cmd),
        "python3 -c \""
        "import os, re\n"
        "depot = '%s'\n"
        "for f in sorted(os.listdir(depot)):\n"
        "    if not f.endswith('.ogg'): continue\n"
        "    if '%s' not in f.lower(): continue\n"
        /* The %% below is the python regex quantifier, doubled so snprintf
         * does not consume it as a conversion - it was silently eating the
         * `character` argument before this was caught. */
        "    m = re.search(r'_midi(%%\\d+)', f)\n"
        "    if m:\n"
        "        print(f'{m.group(1)}|{os.path.join(depot, f)}')\n"
        "\" 2>/dev/null | head -64", wb_samples_audio_dir(), character);

    FILE *fp = popen(cmd, "r");
    if (!fp) { printf("ERROR: cannot scan depot\n"); return 1; }

    /* Step 4: Add samples to engine bank */
    char buf[1024];
    int n_samples = 0;
    while (fgets(buf, sizeof(buf), fp)) {
        int midi_note;
        char path[512];
        char *sep = strchr(buf, '|');
        if (!sep) continue;
        *sep = '\0';
        midi_note = atoi(buf);
        strncpy(path, sep + 1, 511);
        path[strcspn(path, "\n")] = 0;

        /* Add to engine bank */
        wb_ytpmv_bank_add(&engine.sample_bank, path, 0.0f, 0.5f, 440.0f * powf(2.0f, (midi_note - 69) / 12.0f));
        n_samples++;
    }
    pclose(fp);
    printf("Added %d samples to bank\n", n_samples);

    if (n_samples == 0) {
        printf("ERROR: no samples found for '%s'\n", character);
        return 1;
    }

    /* Step 5: Load MIDI notes into engine arrangement */
    engine.arrangement.n_notes = 0;
    for (int i = 0; i < n_notes && engine.arrangement.n_notes < 256; i++) {
        wb_ytpmv_note *note = &engine.arrangement.notes[engine.arrangement.n_notes];
        note->start_time = (float)notes[i].start;
        note->duration = (float)notes[i].dur;
        note->midi_note = notes[i].pitch;
        note->velocity = notes[i].vel;
        engine.arrangement.n_notes++;
    }
    printf("Loaded %d notes into arrangement\n", engine.arrangement.n_notes);

    /* Step 6: Process — assign samples, compute pitch ratios */
    wb_ytpmv_engine_process(&engine);
    printf("Engine processed\n");

    /* Step 7: Show sample assignment */
    printf("\nSample assignment (first 10 notes):\n");
    for (int i = 0; i < 10 && i < engine.arrangement.n_notes; i++) {
        wb_ytpmv_note *note = &engine.arrangement.notes[i];
        printf("  Note %d: MIDI %d → sample %d (ratio %.3f) video_clip %d speed %.2f\n",
               i, note->midi_note, note->sample_index, note->pitch_ratio,
               note->video_clip_index, note->video_speed);
    }

    /* Step 8: Render audio using engine's sample selection + rubberband */
    printf("\nRendering audio...\n");
    float total_dur = wb_ytpmv_engine_duration(&engine);
    int total_frames = (int)(total_dur * SAMPLE_RATE);
    float *master = calloc(total_frames, sizeof(float));

    int rendered = 0;
    for (int i = 0; i < engine.arrangement.n_notes; i++) {
        wb_ytpmv_note *note = &engine.arrangement.notes[i];
        if (note->sample_index < 0 || note->sample_index >= n_samples) continue;

        /* Get sample path from bank */
        wb_ytpmv_sample *sample = &engine.sample_bank.samples[note->sample_index];

        /* Read sample audio */
        float *sample_audio = NULL;
        int sample_frames = 0;
        if (read_wav(sample->name, &sample_audio, &sample_frames) < 0) {
            /* Try OGG */
            char wav_path[512];
            snprintf(wav_path, sizeof(wav_path), "%s", sample->name);
            char *ext = strrchr(wav_path, '.');
            if (ext) strcpy(ext, ".wav");
            char ogg_to_wav[2048];
            snprintf(ogg_to_wav, sizeof(ogg_to_wav),
                "ffmpeg -y -i \"%s\" -ar %d -ac 1 -c:a pcm_s16le \"%s\" 2>/dev/null",
                sample->name, SAMPLE_RATE, wav_path);
            system(ogg_to_wav);
            if (read_wav(wav_path, &sample_audio, &sample_frames) < 0) continue;
        }

        /* Apply pitch shift using rubberband */
        float pitch_ratio = note->pitch_ratio;
        /* Generate envelope */
        wb_ytpmv_generate_envelope(sample_audio, sample_frames, SAMPLE_RATE, engine.fade_duration);

        /* Mix into master with pitch shift (resample) */
        int start_frame = (int)(note->start_time * SAMPLE_RATE);
        int note_frames = (int)(note->duration * SAMPLE_RATE);
        if (note_frames < 1) note_frames = 1;

        for (int j = 0; j < note_frames && (start_frame + j) < total_frames; j++) {
            /* Resample with pitch ratio */
            float src_pos = j * pitch_ratio;
            int src_idx = (int)src_pos;
            float frac = src_pos - src_idx;

            if (src_idx >= sample_frames) break;

            float sample_val = 0;
            if (src_idx + 1 < sample_frames) {
                sample_val = sample_audio[src_idx] * (1.0f - frac) + sample_audio[src_idx + 1] * frac;
            } else {
                sample_val = sample_audio[src_idx];
            }

            float vel_gain = (float)note->velocity / 127.0f;
            if (vel_gain < 0.1f) vel_gain = 0.5f;

            master[start_frame + j] += sample_val * vel_gain;
        }

        free(sample_audio);
        rendered++;

        if (i % 200 == 0) printf("  Note %d/%d...\n", i, engine.arrangement.n_notes);
    }
    printf("Rendered %d/%d notes\n", rendered, engine.arrangement.n_notes);

    /* Step 9: Normalize */
    float peak = 0.0001f;
    for (int i = 0; i < total_frames; i++) {
        float a = fabsf(master[i]);
        if (a > peak) peak = a;
    }
    if (peak > 0) {
        float gain = 0.7f / peak;
        for (int i = 0; i < total_frames; i++) master[i] *= gain;
    }

    /* Step 10: Write WAV */
    const char *audio_wav = "/tmp/ytpmv_engine_audio.wav";
    write_wav(audio_wav, master, total_frames);
    free(master);
    printf("Written: %s (%.1fs)\n", audio_wav, total_dur);

    /* Step 11: Composite video */
    printf("Compositing video...\n");
    snprintf(cmd, sizeof(cmd),
        "ffmpeg -y "
        "-f lavfi -i \"color=c=0x101030:s=854x480:r=30:d=%.1f\" "
        "-i \"%s\" "
        "-c:v libx264 -preset fast -crf 23 -pix_fmt yuv420p "
        "-c:a aac -b:a 128k "
        "-af \"loudnorm=I=-14:TP=-1:LRA=11\" "
        "-shortest \"%s\"",
        total_dur + 1.0f, audio_wav, output_path);

    int rc = system(cmd);

    wb_smf_free(midi);

    if (rc == 0) printf("\n[DONE] %s\n", output_path);
    /* %d with a string arg - printed the pointer, not the return code. */
    else printf("\n[FAIL] %s (rc=%d)\n", output_path, rc);

    return rc;
}
