/* mk_ytpmv_depot.c — YTPMV Depot Instrument Builder
 *
 * Scans the organized sample depot (~/ytpmv_assets/) and builds
 * a Big Mac sampler instrument bank for YTPMV production.
 *
 * Workflow:
 * 1. Scan samples_audio/ for segmented audio samples
 * 2. For each sample: detect pitch (YIN), classify vowel, measure energy
 * 3. Build wb_ytpmv_bank — chromatic instrument with closest-root selection
 * 4. Scan greenscreen/ for character video clips
 * 5. Link audio samples to video clips by character name
 * 6. Output: instrument bank file + composite-ready project
 *
 * Usage: mk_ytpmv_depot <character> <midi_file.mid> <output.mp4>
 *   character = spongebob|simpsons|family_guy|rick_morty|mario|etc
 *
 * This bridges our Python sample-cutting pipeline to Big Mac's C11 engine.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <dirent.h>
#include <sys/stat.h>

#include "wbus/wbus_compositor.h"
#include "wbus/wbus_toolpath.h"
#include "wbus/wbus_smf.h"

#define MAX_SAMPLES 1024
#define MAX_GS_CLIPS 128
#define MAX_PATH 512
#define SAMPLE_RATE 44100
#define DEPOT_PATH wb_asset_dir()

/* Sample metadata from our Python pipeline */
typedef struct {
    char path[MAX_PATH];
    char character[64];
    float duration;
    int midi_note;       /* 0 = unpitched */
    float pitch_hz;
    char vowel[16];      /* ee/oo/ah/eh/aw/uh/consonant/unknown */
    float energy_db;
    float quality;       /* 0-100 */
} depot_sample;

/* Green screen clip */
typedef struct {
    char path[MAX_PATH];
    char category[64];
    float duration;
} gs_clip;

static depot_sample samples[MAX_SAMPLES];
static int n_samples = 0;

static gs_clip gs_clips[MAX_GS_CLIPS];
static int n_gs_clips = 0;

/* ─── SCAN DEPOT ────────────────────────────────────────────────────────────*/

static int is_audio_file(const char *name) {
    const char *ext = strrchr(name, '.');
    if (!ext) return 0;
    return (strcmp(ext, ".ogg") == 0 || strcmp(ext, ".wav") == 0 ||
            strcmp(ext, ".mp3") == 0);
}

static int is_video_file(const char *name) {
    const char *ext = strrchr(name, '.');
    if (!ext) return 0;
    return (strcmp(ext, ".mp4") == 0 || strcmp(ext, ".mov") == 0 ||
            strcmp(ext, ".webm") == 0);
}

/* Parse filename for metadata: character_source_NNNN_midiNN.ext */
static void parse_sample_metadata(depot_sample *s, const char *filename) {
    /* Extract character from path */
    const char *samples_dir = strstr(s->path, "samples_audio");
    if (samples_dir) {
        const char *after = samples_dir + strlen("samples_audio/");
        char *slash = strchr(after, '/');
        if (slash) {
            int len = slash - after;
            if (len > 63) len = 63;
            strncpy(s->character, after, len);
            s->character[len] = '\0';
        } else {
            /* Flat structure — first part of filename is character */
            char buf[128];
            strncpy(buf, filename, 127);
            buf[127] = '\0';
            char *uscore = strchr(buf, '_');
            if (uscore) {
                int len = uscore - buf;
                if (len > 63) len = 63;
                strncpy(s->character, buf, len);
                s->character[len] = '\0';
            } else {
                strcpy(s->character, "misc");
            }
        }
    } else {
        strcpy(s->character, "misc");
    }
    
    /* Check for MIDI tag in filename */
    const char *midi_tag = strstr(filename, "_midi");
    if (midi_tag) {
        s->midi_note = atoi(midi_tag + 5);
        s->pitch_hz = 440.0f * powf(2.0f, (s->midi_note - 69) / 12.0f);
    } else {
        s->midi_note = 0;
        s->pitch_hz = 0;
    }
    
    strcpy(s->vowel, "unknown");
}

static void scan_directory(const char *dir_path, int is_gs) {
    DIR *d = opendir(dir_path);
    if (!d) return;
    
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        
        char full_path[MAX_PATH];
        snprintf(full_path, MAX_PATH, "%s/%s", dir_path, ent->d_name);
        
        struct stat st;
        if (stat(full_path, &st) != 0) continue;
        
        if (S_ISDIR(st.st_mode)) {
            scan_directory(full_path, is_gs);
            continue;
        }
        
        if (!is_gs && is_audio_file(ent->d_name) && n_samples < MAX_SAMPLES) {
            depot_sample *s = &samples[n_samples];
            strncpy(s->path, full_path, MAX_PATH - 1);
            s->duration = 0;
            s->midi_note = 0;
            s->pitch_hz = 0;
            s->energy_db = 0;
            s->quality = 50.0f;
            parse_sample_metadata(s, ent->d_name);
            n_samples++;
        }
        
        if (is_gs && is_video_file(ent->d_name) && n_gs_clips < MAX_GS_CLIPS) {
            gs_clip *g = &gs_clips[n_gs_clips];
            strncpy(g->path, full_path, MAX_PATH - 1);
            strncpy(g->category, ent->d_name, 63);
            g->duration = 0;
            n_gs_clips++;
        }
    }
    closedir(d);
}

/* ─── BUILD INSTRUMENT ──────────────────────────────────────────────────────*/

static void build_instrument(const char *character) {
    printf("Building instrument for '%s'...\n", character);
    
    /* Filter samples by character */
    int char_count = 0;
    for (int i = 0; i < n_samples; i++) {
        if (strstr(samples[i].character, character) || 
            strstr(samples[i].path, character)) {
            char_count++;
        }
    }
    
    printf("  Found %d samples for '%s'\n", char_count, character);
    
    if (char_count == 0) {
        printf("  ERROR: no samples found for character '%s'\n", character);
        printf("  Available characters:\n");
        
        /* List available characters */
        char chars[256][64];
        int n_chars = 0;
        for (int i = 0; i < n_samples; i++) {
            int found = 0;
            for (int j = 0; j < n_chars; j++) {
                if (strcmp(chars[j], samples[i].character) == 0) {
                    found = 1;
                    break;
                }
            }
            if (!found && n_chars < 256) {
                strncpy(chars[n_chars], samples[i].character, 63);
                n_chars++;
            }
        }
        for (int i = 0; i < n_chars && i < 20; i++) {
            printf("    - %s\n", chars[i]);
        }
        return;
    }
    
    /* Build wb_ytpmv_bank */
    wb_ytpmv_bank bank;
    wb_ytpmv_bank_init(&bank);
    
    int added = 0;
    for (int i = 0; i < n_samples && added < 16; i++) {
        if (strstr(samples[i].character, character) || 
            strstr(samples[i].path, character)) {
            
            /* Only add pitched samples with good quality */
            if (samples[i].midi_note > 0 && samples[i].quality > 30) {
                float start = 0.0f;
                float dur = samples[i].duration;
                if (dur <= 0) dur = 1.0f;
                
                wb_ytpmv_bank_add(&bank, samples[i].path, start, dur, samples[i].pitch_hz);
                added++;
            }
        }
    }
    
    printf("  Added %d samples to instrument bank\n", added);
    
    /* Print bank info */
    printf("  Bank: %d samples, sample_rate=%.0f\n", bank.n_samples, bank.sample_rate);
    for (int i = 0; i < bank.n_samples && i < 16; i++) {
        wb_ytpmv_sample *s = &bank.samples[i];
        printf("    [%d] MIDI %d (%.1f Hz) dur=%.3fs: %.40s\n",
               i, s->midi_note, s->pitch_hz, s->duration, s->name);
    }
}

/* ─── MAIN ──────────────────────────────────────────────────────────────────*/

int main(int argc, char **argv) {
    if (argc < 2) {
        printf("Usage: %s <character> [midi_file.mid] [output.mp4]\n", argv[0]);
        printf("\n");
        printf("Scan depot and build YTPMV instrument.\n");
        printf("Characters: spongebob, simpsons, family_guy, rick_morty, mario, etc.\n");
        return 1;
    }
    
    const char *character = argv[1];
    
    printf("=== YTPMV Depot Instrument Builder ===\n\n");
    
    /* Scan sample depot */
    char samples_dir[MAX_PATH];
    snprintf(samples_dir, MAX_PATH, "%s/samples_audio", DEPOT_PATH);
    printf("Scanning: %s\n", samples_dir);
    scan_directory(samples_dir, 0);
    printf("Found %d audio samples\n\n", n_samples);
    
    /* Scan green screen */
    char gs_dir[MAX_PATH];
    snprintf(gs_dir, MAX_PATH, "%s/greenscreen", DEPOT_PATH);
    printf("Scanning: %s\n", gs_dir);
    scan_directory(gs_dir, 1);
    printf("Found %d green screen clips\n\n", n_gs_clips);
    
    /* Build instrument */
    build_instrument(character);
    
    return 0;
}
