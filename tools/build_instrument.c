/* tools/build_instrument.c — Big Mac Instrument Builder
 *
 * Takes the analysis JSON and builds a clean chromatic instrument:
 * 1. Load top-N samples by score
 * 2. For each, extract the stable region (trim silence/transients)
 * 3. Apply fade-in/out for clean looping
 * 4. Save as clean WAV files in an instrument directory
 * 5. Output an instrument manifest (JSON) with pitch, loop points, etc.
 *
 * Usage: ./build/wb_build_instrument <analysis_json> <output_dir> <max_samples>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>

#define SR 44100
#define FFMPEG "/Users/waefrebeorn/.local/bin/ffmpeg"

/* Simple JSON parser for our analysis format */
typedef struct {
    char name[256];
    char path[1024];
    int midi_tag;
    float pitch_hz;
    float total_score;
    float pitch_stability;
    float duration_stable;
    int n_frames;
} instrument_sample;

/* Load OGG to float buffer */
float *load_ogg(const char *path, int *out_frames) {
    char wav_path[64];
    static int counter = 0;
    snprintf(wav_path, sizeof(wav_path), "/tmp/instr_load_%d.wav", counter++);
    
    char cmd[2048];
    snprintf(cmd, sizeof(cmd),
        "%s -y -i \"%s\" -ar %d -ac 1 -c:a pcm_s16le \"%s\" 2>/dev/null",
        FFMPEG, path, SR, wav_path);
    if (system(cmd) != 0) return NULL;
    
    FILE *f = fopen(wav_path, "rb");
    if (!f) return NULL;
    
    char hdr[44];
    if (fread(hdr, 1, 44, f) != 44) { fclose(f); return NULL; }
    if (memcmp(hdr, "RIFF", 4) != 0) { fclose(f); return NULL; }
    
    int data_size = 0, offset = 36;
    while (1) {
        fseek(f, offset, SEEK_SET);
        char chunk[8];
        if (fread(chunk, 1, 8, f) != 8) break;
        int csz = *(int*)(chunk + 4);
        if (memcmp(chunk, "data", 4) == 0) { data_size = csz; offset += 8; break; }
        offset += 8 + csz + (csz & 1);
        if (offset > 256) break;
    }
    if (data_size <= 0) { fclose(f); return NULL; }
    
    int16_t *raw = malloc(data_size);
    if (!raw) { fclose(f); return NULL; }
    fseek(f, offset, SEEK_SET);
    int n_read = fread(raw, 1, data_size, f);
    fclose(f);
    
    int n_frames = n_read / 2;
    float *buf = malloc(n_frames * sizeof(float));
    if (!buf) { free(raw); return NULL; }
    for (int i = 0; i < n_frames; i++)
        buf[i] = (float)raw[i] / 32768.0f;
    free(raw);
    
    *out_frames = n_frames;
    return buf;
}

/* Find the best region to extract:
 * - Skip initial silence/transient
 * - Find the longest stable region
 * - Apply crossfade at boundaries
 */
void extract_clean_region(float *buf, int n, float *out_buf, int *out_len) {
    /* Find onset: first frame above threshold */
    float threshold = 0.02f;
    int onset = 0;
    for (int i = 0; i < n; i++) {
        if (fabsf(buf[i]) > threshold) { onset = i; break; }
    }
    
    /* Find offset: last frame above threshold */
    int offset = n - 1;
    for (int i = n - 1; i >= 0; i--) {
        if (fabsf(buf[i]) > threshold) { offset = i; break; }
    }
    
    /* Extract region with some padding */
    int pad = (int)(0.01f * SR); /* 10ms pad */
    int start = onset - pad;
    if (start < 0) start = 0;
    int end = offset + pad;
    if (end > n) end = n;
    
    int len = end - start;
    if (len < 512) { /* too short, use whole sample */
        start = 0;
        len = n;
    }
    
    /* Copy with fade in/out */
    int fade_in = (int)(0.005f * SR);  /* 5ms fade in */
    int fade_out = (int)(0.010f * SR); /* 10ms fade out */
    
    for (int i = 0; i < len; i++) {
        float env = 1.0f;
        if (i < fade_in) env = (float)i / fade_in;
        if (i > len - fade_out) env = (float)(len - i) / fade_out;
        if (env < 0) env = 0;
        out_buf[i] = buf[start + i] * env;
    }
    
    *out_len = len;
}

/* Write float buffer to WAV */
int write_wav(const char *path, float *buf, int n_frames) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    
    int data_size = n_frames * 2; /* 16-bit mono */
    int file_size = 36 + data_size;
    
    /* RIFF header */
    fwrite("RIFF", 1, 4, f);
    int tmp = file_size;
    fwrite(&tmp, 4, 1, f);
    fwrite("WAVE", 1, 4, f);
    
    /* fmt chunk */
    fwrite("fmt ", 1, 4, f);
    tmp = 16; fwrite(&tmp, 4, 1, f); /* chunk size */
    int16_t stmp = 1; fwrite(&stmp, 2, 1, f); /* PCM */
    stmp = 1; fwrite(&stmp, 2, 1, f); /* mono */
    tmp = SR; fwrite(&tmp, 4, 1, f); /* sample rate */
    tmp = SR * 2; fwrite(&tmp, 4, 1, f); /* byte rate */
    stmp = 2; fwrite(&stmp, 2, 1, f); /* block align */
    stmp = 16; fwrite(&stmp, 2, 1, f); /* bits per sample */
    
    /* data chunk */
    fwrite("data", 1, 4, f);
    tmp = data_size; fwrite(&tmp, 4, 1, f);
    
    for (int i = 0; i < n_frames; i++) {
        int16_t s = (int16_t)(buf[i] * 32767.0f);
        if (s > 32767) s = 32767;
        if (s < -32768) s = -32768;
        fwrite(&s, 2, 1, f);
    }
    
    fclose(f);
    return 0;
}

/* Simple JSON parsing: extract sample entries from analysis JSON */
int parse_analysis(const char *path, instrument_sample *samples, int max_samples) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    
    char *json = malloc(size + 1);
    if (!json) { fclose(f); return 0; }
    fread(json, 1, size, f);
    json[size] = 0;
    fclose(f);
    
    int count = 0;
    char *pos = json;
    
    while (count < max_samples) {
        /* Find next "name" field */
        char *name_pos = strstr(pos, "\"name\":");
        if (!name_pos) break;
        
        /* Extract name */
        char *quote = strchr(name_pos + 7, '"');
        if (!quote) break;
        char *end_quote = strchr(quote + 1, '"');
        if (!end_quote) break;
        
        int len = end_quote - quote - 1;
        if (len > 255) len = 255;
        strncpy(samples[count].name, quote + 1, len);
        samples[count].name[len] = 0;
        
        /* Find path (construct from name) */
        snprintf(samples[count].path, sizeof(samples[count].path),
                 "/Users/waefrebeorn/ytpmv_assets/samples_audio/%s", samples[count].name);
        
        /* Find midi_tag */
        char *midi_pos = strstr(end_quote, "\"midi_tag\":");
        samples[count].midi_tag = midi_pos ? atoi(midi_pos + 11) : -1;
        
        /* Find pitch_hz */
        char *pitch_pos = strstr(end_quote, "\"pitch_hz\":");
        samples[count].pitch_hz = pitch_pos ? atof(pitch_pos + 11) : 0;
        
        /* Find total_score */
        char *score_pos = strstr(end_quote, "\"total_score\":");
        samples[count].total_score = score_pos ? atof(score_pos + 14) : 0;
        
        /* Find pitch_stability */
        char *stab_pos = strstr(end_quote, "\"pitch_stability\":");
        samples[count].pitch_stability = stab_pos ? atof(stab_pos + 17) : 0;
        
        /* Find stable_duration */
        char *dur_pos = strstr(end_quote, "\"stable_duration\":");
        samples[count].duration_stable = dur_pos ? atof(dur_pos + 17) : 0;
        
        count++;
        pos = end_quote;
    }
    
    free(json);
    return count;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <analysis_json> <output_dir> <max_samples>\n", argv[0]);
        return 1;
    }
    
    const char *analysis_path = argv[1];
    const char *output_dir = argv[2];
    int max_samples = atoi(argv[3]);
    
    /* Create output dir */
    mkdir(output_dir, 0755);
    
    /* Parse analysis */
    instrument_sample samples[256];
    int n_samples = parse_analysis(analysis_path, samples, max_samples);
    fprintf(stderr, "Parsed %d samples from analysis\n", n_samples);
    
    if (n_samples == 0) {
        fprintf(stderr, "No samples found in analysis\n");
        return 1;
    }
    
    /* Process each sample */
    FILE *manifest = NULL;
    char manifest_path[1024];
    snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.json", output_dir);
    manifest = fopen(manifest_path, "w");
    fprintf(manifest, "{\n  \"samples\": [\n");
    
    int processed = 0;
    for (int i = 0; i < n_samples; i++) {
        fprintf(stderr, "  [%d/%d] %s (score=%.3f pitch=%.1f)\n",
                i+1, n_samples, samples[i].name, samples[i].total_score, samples[i].pitch_hz);
        
        /* Skip very low scores */
        if (samples[i].total_score < 0.3f) {
            fprintf(stderr, "    SKIP: low score\n");
            continue;
        }
        
        /* Load sample */
        int n_frames;
        float *buf = load_ogg(samples[i].path, &n_frames);
        if (!buf) {
            fprintf(stderr, "    SKIP: cannot load\n");
            continue;
        }
        
        /* Extract clean region */
        float *clean = malloc(n_frames * sizeof(float));
        int clean_len;
        extract_clean_region(buf, n_frames, clean, &clean_len);
        free(buf);
        
        /* Save as WAV */
        char out_name[256];
        char *ext = strrchr(samples[i].name, '.');
        if (ext) {
            int name_len = ext - samples[i].name;
            strncpy(out_name, samples[i].name, name_len);
            out_name[name_len] = 0;
        } else {
            strncpy(out_name, samples[i].name, 255);
        }
        
        char out_path[1024];
        snprintf(out_path, sizeof(out_path), "%s/%s_clean.wav", output_dir, out_name);
        
        write_wav(out_path, clean, clean_len);
        free(clean);
        
        /* Compute MIDI note from detected pitch */
        int midi_note = samples[i].midi_tag;
        if (midi_note < 0 && samples[i].pitch_hz > 0) {
            midi_note = (int)roundf(69 + 12 * log2f(samples[i].pitch_hz / 440.0f));
        }
        
        /* Write manifest entry */
        fprintf(manifest, "    {\n");
        fprintf(manifest, "      \"name\": \"%s_clean.wav\",\n", out_name);
        fprintf(manifest, "      \"source\": \"%s\",\n", samples[i].name);
        fprintf(manifest, "      \"midi_note\": %d,\n", midi_note);
        fprintf(manifest, "      \"pitch_hz\": %.1f,\n", samples[i].pitch_hz);
        fprintf(manifest, "      \"score\": %.3f,\n", samples[i].total_score);
        fprintf(manifest, "      \"stability\": %.3f,\n", samples[i].pitch_stability);
        fprintf(manifest, "      \"duration_frames\": %d,\n", clean_len);
        fprintf(manifest, "      \"duration_seconds\": %.3f\n", (float)clean_len / SR);
        fprintf(manifest, "    }%s\n", i < n_samples - 1 ? "," : "");
        
        processed++;
    }
    
    fprintf(manifest, "  ],\n");
    fprintf(manifest, "  \"total\": %d\n", processed);
    fprintf(manifest, "}\n");
    fclose(manifest);
    
    fprintf(stderr, "\nBuilt instrument: %d clean samples in %s/\n", processed, output_dir);
    fprintf(stderr, "Manifest: %s\n", manifest_path);
    
    return 0;
}