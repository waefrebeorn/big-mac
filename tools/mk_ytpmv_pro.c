/* mk_ytpmv_pro.c — Big Mac YTPMV Production Tool
 *
 * Uses the engine API end-to-end:
 * 1. Scan depot for character samples
 * 2. Load samples into engine bank
 * 3. Load MIDI
 * 4. Engine processes (assign samples, debounce, legato)
 * 5. Engine renders audio
 * 6. Engine outputs MP4
 *
 * Usage: mk_ytpmv_pro <character> <input.mid> <output.mp4>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "wbus/wbus_compositor.h"
#include "wbus/wbus_toolpath.h"
#include "wbus/wbus_smf.h"

#define DEPOT wb_asset_dir()
#define FFMPEG wb_tool_path("ffmpeg")
#define PYTHON wb_tool_path("python3")

int main(int argc, char **argv) {
    if (argc < 4) {
        printf("Usage: %s <character> <input.mid> <output.mp4>\n", argv[0]);
        return 1;
    }

    const char *character = argv[1];
    const char *midi_path = argv[2];
    const char *output_path = argv[3];

    printf("=== Big Mac YTPMV Production ===\n");
    printf("Character: %s\nMIDI: %s\nOutput: %s\n\n", character, midi_path, output_path);

    /* Step 1: Initialize engine */
    wb_ytpmv_engine engine;
    wb_ytpmv_engine_init(&engine);

    /* Step 2: Scan depot for character samples (tagged + untagged) */
    printf("Scanning depot for '%s' samples...\n", character);
    char cmd[4096];
    snprintf(cmd, sizeof(cmd),
        PYTHON " -c \""
        "import os, re, json\n"
        "# Try instrument manifest first\n"
        "manifest = '/tmp/sb_instrument/manifest.json'\n"
        "if os.path.exists(manifest):\n"
        "    with open(manifest) as f:\n"
        "        data = json.load(f)\n"
        "    for s in data.get('samples', [])[:128]:\n"
        "        path = '/tmp/sb_instrument/' + s['name']\n"
        "        if os.path.exists(path):\n"
        "            print(f\\\"{s['midi_note']}|{path}\\\")\n"
        "    exit()\n"
        "# Fallback: scan raw depot\n"
        "files = []\n"
        "for f in sorted(os.listdir('%s/samples_audio')):\n"
        "    if not f.endswith('.ogg'): continue\n"
        "    if '%s' not in f.lower(): continue\n"
        "    m = re.search(r'_midi(\\d+)', f)\n"
        "    if m:\n"
        "        print(f'{m.group(1)}|{os.path.join(\\\"%s/samples_audio\\\", f)}')\n"
        "    else:\n"
        "        files.append(f)\n"
        "if files:\n"
        "    for i, f in enumerate(files):\n"
        "        midi = 48 + (i * 36 // max(1, len(files)))\n"
        "        print(f'{midi}|{os.path.join(\\\"%s/samples_audio\\\", f)}')\n"
        "\" 2>/dev/null | head -256",
        DEPOT, character, DEPOT, DEPOT);

    FILE *fp = popen(cmd, "r");
    if (!fp) { printf("ERROR: cannot scan depot\n"); return 1; }

    char buf[1024];
    int n_samples = 0;
    while (fgets(buf, sizeof(buf), fp)) {
        int midi_note;
        char *sep = strchr(buf, '|');
        if (!sep) continue;
        *sep = '\0';
        midi_note = atoi(buf);
        char *path = sep + 1;
        path[strcspn(path, "\n")] = 0;

        wb_ytpmv_bank_add(&engine.sample_bank, path, 0.0f, 0.5f,
                          440.0f * powf(2.0f, (midi_note - 69) / 12.0f));
        n_samples++;
    }
    pclose(fp);
    printf("Found %d samples\n", n_samples);

    if (n_samples == 0) {
        printf("ERROR: no samples found\n");
        return 1;
    }

    /* Step 3: Load sample audio (up to 128) */
    printf("Loading sample audio...\n");
    int load_count = 0;
    int load_limit = n_samples < 128 ? n_samples : 128;
    for (int i = 0; i < load_limit; i++) {
        if (wb_ytpmv_bank_load_sample(&engine.sample_bank, i, FFMPEG) == 0) {
            load_count++;
        }
    }
    printf("Loaded %d/%d samples\n", load_count, n_samples);
    
    /* Debug: show first 5 samples' detected pitches */
    for (int i = 0; i < 5 && i < n_samples; i++) {
        printf("  sample[%d]: midi=%d pitch_hz=%.1f frames=%d has_audio=%d\n",
            i, engine.sample_bank.samples[i].midi_note,
            engine.sample_bank.samples[i].pitch_hz,
            engine.sample_bank.samples[i].audio_frames,
            engine.sample_bank.samples[i].audio_data != NULL);
    }

    /* Step 4: Load MIDI */
    printf("Loading MIDI...\n");
    wb_smf *midi = wb_smf_load(midi_path);
    if (!midi) { printf("ERROR: cannot load MIDI\n"); return 1; }
    int n_notes = wb_smf_note_count(midi);
    const wb_note *notes = wb_smf_notes(midi);
    printf("MIDI: %d notes\n", n_notes);

    /* Step 5: Load MELODY notes only (skip bass/out-of-range) */
    engine.arrangement.n_notes = 0;
    int skipped_bass = 0;
    for (int i = 0; i < n_notes && engine.arrangement.n_notes < 16384; i++) {
        /* Skip bass notes (below MIDI 50) and out-of-range */
        if (notes[i].pitch < 50 || notes[i].pitch > 88) {
            skipped_bass++;
            continue;
        }
        wb_ytpmv_note *note = &engine.arrangement.notes[engine.arrangement.n_notes];
        note->start_time = (float)notes[i].start;
        note->duration = (float)notes[i].dur;
        note->midi_note = notes[i].pitch;
        note->velocity = notes[i].vel;
        engine.arrangement.n_notes++;
    }
    printf("Loaded %d melody notes (skipped %d bass/out-of-range)\n", engine.arrangement.n_notes, skipped_bass);

    /* Step 6: Process */
    printf("Processing...\n");
    wb_ytpmv_engine_process(&engine);

    /* Count assigned vs skipped */
    int assigned = 0, skipped = 0;
    for (int i = 0; i < engine.arrangement.n_notes; i++) {
        if (engine.arrangement.notes[i].sample_index >= 0) assigned++;
        else skipped++;
    }
    printf("Assigned: %d, Skipped (debounce): %d\n", assigned, skipped);

    /* Step 7: Render MP4 with video background */
    printf("Rendering MP4...\n");
    static char video_bg_p[512];
    snprintf(video_bg_p, sizeof video_bg_p, "%s/misc_spongebob_official_SpongeBob and Patrick_0050_midi62.mp4", wb_samples_video_dir());
    const char *video_bg = video_bg_p;
    int ret = wb_ytpmv_engine_render_mp4(&engine, output_path, FFMPEG, video_bg);

    /* Cleanup */
    if (engine.audio_buffer) free(engine.audio_buffer);
    for (int i = 0; i < engine.sample_bank.n_samples; i++) {
        if (engine.sample_bank.samples[i].audio_data)
            free(engine.sample_bank.samples[i].audio_data);
    }
    wb_smf_free(midi);

    if (ret == 0) {
        printf("\n[DONE] %s\n", output_path);
        
        /* Print output info */
        char info_cmd[512];
        snprintf(info_cmd, sizeof(info_cmd),
            FFMPEG " -i \"%s\" 2>&1 | grep -E 'Duration|Stream'", output_path);
        system(info_cmd);
    } else {
        printf("\n[FAIL] rc=%d\n", ret);
    }

    return ret;
}
