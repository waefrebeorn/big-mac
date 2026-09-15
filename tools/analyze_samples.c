/* tools/analyze_samples.c — Big Mac Sample Analyzer
 *
 * Scans the depot for character samples and scores each one for YTPMV quality:
 * - Pitch clarity: does the sample have a clear fundamental? (YIN confidence)
 * - Pitch stability: is the pitch steady or wobbling? (good for looping)
 * - Sustained vowel: is there a long enough stable region? (not just a bark)
 * - Loop quality: can we find a clean loop point? (zero-crossing, stable)
 *
 * Output: scored list of best samples for instrument building.
 * Usage: ./build/wb_analyze_samples <character> <output_json>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>

#define DEPOT "/Users/waefrebeorn/ytpmv_assets/samples_audio"
#define FFMPEG "/Users/waefrebeorn/.local/bin/ffmpeg"
#define MAX_SAMPLES 2048
#define SR 44100
#define ANALYSIS_WINDOW 2048

/* YIN pitch detection (from wb_yin.c) */
extern float wb_yin_pitch(const float *buf, int n, uint32_t sr);

typedef struct {
    char path[1024];
    char name[256];
    int midi_tag;  /* -1 if no tag */
    int n_frames;
    
    /* Analysis results */
    float pitch_hz;        /* dominant pitch */
    float pitch_confidence; /* 0-1, how clear the pitch is */
    float pitch_stability;  /* 0-1, how steady the pitch is */
    float duration_stable;  /* seconds of stable pitch */
    float rms_energy;       /* overall loudness */
    float loop_score;       /* 0-1, how good for looping */
    float total_score;      /* composite quality score */
    
    /* Best loop region */
    int loop_start_frame;
    int loop_end_frame;
} sample_analysis;

/* Convert OGG to WAV and load into memory */
float *load_sample(const char *path, int *out_frames) {
    char wav_path[64];
    snprintf(wav_path, sizeof(wav_path), "/tmp/analyze_%d.wav", rand() % 10000);
    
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
    
    /* Find data chunk */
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

/* Compute RMS energy */
float compute_rms(float *buf, int n) {
    float sum = 0;
    for (int i = 0; i < n; i++) sum += buf[i] * buf[i];
    return sqrtf(sum / n);
}

/* Find the region with most stable pitch.
 * Slide a window across the sample, compute pitch at each position,
 * find the longest run where pitch doesn't drift more than 5%.
 * Returns the start/end frames of the best region via pointers. */
void find_stable_region(float *buf, int n, int *out_start, int *out_end) {
    int window = ANALYSIS_WINDOW;
    int hop = window / 4;
    int n_positions = (n - window) / hop;
    if (n_positions < 2) { *out_start = 0; *out_end = n; return; }
    
    /* Compute pitch at each position */
    float *pitches = malloc(n_positions * sizeof(float));
    for (int i = 0; i < n_positions; i++) {
        pitches[i] = wb_yin_pitch(&buf[i * hop], window, SR);
    }
    
    /* Find longest run of stable pitch (within 8% of each other) */
    int best_start = 0, best_len = 1;
    int cur_start = 0, cur_len = 1;
    
    for (int i = 1; i < n_positions; i++) {
        if (pitches[i] > 0 && pitches[cur_start] > 0) {
            float ratio = pitches[i] / pitches[cur_start];
            if (ratio > 0.92f && ratio < 1.08f) {
                cur_len++;
                if (cur_len > best_len) {
                    best_len = cur_len;
                    best_start = cur_start;
                }
                continue;
            }
        }
        cur_start = i;
        cur_len = 1;
    }
    
    *out_start = best_start * hop;
    *out_end = (best_start + best_len) * hop + window;
    if (*out_end > n) *out_end = n;
    
    free(pitches);
}

/* Find best zero-crossing near a target frame for clean looping */
int find_zero_crossing(float *buf, int n_frames, int target, int direction, int max_search) {
    int start = target - max_search;
    if (start < 1) start = 1;
    int end = target + max_search;
    if (end >= n_frames) end = n_frames - 1;
    
    int best = target;
    float best_dist = 999;
    
    for (int i = start; i < end; i++) {
        if ((buf[i] >= 0 && buf[i-1] < 0) || (buf[i] < 0 && buf[i-1] >= 0)) {
            float dist = abs(i - target);
            if (dist < best_dist) {
                best_dist = dist;
                best = i;
            }
        }
    }
    return best;
}

/* Score a sample for YTPMV quality */
void analyze_sample(sample_analysis *sa, float *buf, int n) {
    sa->n_frames = n;
    sa->rms_energy = compute_rms(buf, n);
    
    /* Overall pitch */
    sa->pitch_hz = wb_yin_pitch(buf, n < ANALYSIS_WINDOW ? n : ANALYSIS_WINDOW, SR);
    
    /* Find stable region */
    int stable_start, stable_end;
    find_stable_region(buf, n, &stable_start, &stable_end);
    sa->loop_start_frame = stable_start;
    sa->loop_end_frame = stable_end;
    sa->duration_stable = (float)(stable_end - stable_start) / SR;
    
    /* Pitch stability: compute pitch at multiple points in stable region */
    int window = ANALYSIS_WINDOW;
    int hop = window / 2;
    int n_meas = 0;
    float pitch_sum = 0, pitch_sq_sum = 0;
    float first_pitch = 0;
    for (int pos = stable_start; pos + window < stable_end; pos += hop) {
        float p = wb_yin_pitch(&buf[pos], window, SR);
        if (p > 0) {
            if (n_meas == 0) first_pitch = p;
            pitch_sum += p;
            pitch_sq_sum += p * p;
            n_meas++;
        }
    }
    
    if (n_meas > 1) {
        float mean = pitch_sum / n_meas;
        float var = pitch_sq_sum / n_meas - mean * mean;
        float std = sqrtf(var > 0 ? var : 0);
        sa->pitch_stability = 1.0f - (std / mean);
        if (sa->pitch_stability < 0) sa->pitch_stability = 0;
        if (sa->pitch_stability > 1) sa->pitch_stability = 1;
        sa->pitch_confidence = (float)n_meas / ((stable_end - stable_start) / hop);
    } else {
        sa->pitch_stability = 0;
        sa->pitch_confidence = 0;
    }
    
    /* Loop score: combination of stability and duration */
    float dur_score = sa->duration_stable / 0.3f;  /* ideal: 300ms+ stable */
    if (dur_score > 1) dur_score = 1;
    sa->loop_score = dur_score * 0.4f + sa->pitch_stability * 0.4f + sa->pitch_confidence * 0.2f;
    
    /* Total score: must have clear pitch, stable, and enough duration */
    if (sa->pitch_hz < 60 || sa->pitch_hz > 1500) {
        sa->total_score = 0;  /* no detectable pitch = useless for music */
    } else {
        sa->total_score = sa->loop_score * 0.5f +
                          sa->pitch_confidence * 0.3f +
                          (sa->rms_energy > 0.05f ? 0.2f : sa->rms_energy / 0.05f * 0.2f);
    }
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <character> <output_json>\n", argv[0]);
        return 1;
    }
    
    const char *character = argv[1];
    const char *output_path = argv[2];
    
    /* Scan depot */
    DIR *dir = opendir(DEPOT);
    if (!dir) { fprintf(stderr, "Cannot open depot\n"); return 1; }
    
    sample_analysis samples[MAX_SAMPLES];
    int n_samples = 0;
    
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && n_samples < MAX_SAMPLES) {
        const char *name = ent->d_name;
        int len = strlen(name);
        if (len < 5) continue;
        if (strcmp(name + len - 4, ".ogg") != 0) continue;
        
        /* Check character match */
        if (!strcasestr(name, character)) continue;
        
        sample_analysis *sa = &samples[n_samples];
        memset(sa, 0, sizeof(*sa));
        snprintf(sa->path, sizeof(sa->path), "%s/%s", DEPOT, name);
        strncpy(sa->name, name, sizeof(sa->name) - 1);
        
        /* Parse MIDI tag */
        sa->midi_tag = -1;
        const char *midi_str = strstr(name, "_midi");
        if (midi_str) {
            sa->midi_tag = atoi(midi_str + 5);
        }
        
        /* Load and analyze */
        int n_frames;
        float *buf = load_sample(sa->path, &n_frames);
        if (!buf || n_frames < 1024) {
            if (buf) free(buf);
            sa->total_score = 0;
            n_samples++;
            continue;
        }
        
        analyze_sample(sa, buf, n_frames);
        free(buf);
        
        n_samples++;
        
        if (n_samples % 20 == 0)
            fprintf(stderr, "  analyzed %d samples...\n", n_samples);
    }
    closedir(dir);
    
    fprintf(stderr, "Analyzed %d samples total\n", n_samples);
    
    /* Sort by total score (descending) */
    for (int i = 0; i < n_samples - 1; i++) {
        for (int j = i + 1; j < n_samples; j++) {
            if (samples[j].total_score > samples[i].total_score) {
                sample_analysis tmp = samples[i];
                samples[i] = samples[j];
                samples[j] = tmp;
            }
        }
    }
    
    /* Output JSON */
    FILE *out = fopen(output_path, "w");
    if (!out) { fprintf(stderr, "Cannot open output\n"); return 1; }
    
    fprintf(out, "{\n");
    fprintf(out, "  \"character\": \"%s\",\n", character);
    fprintf(out, "  \"total_analyzed\": %d,\n", n_samples);
    fprintf(out, "  \"samples\": [\n");
    
    for (int i = 0; i < n_samples; i++) {
        sample_analysis *sa = &samples[i];
        fprintf(out, "    {\n");
        fprintf(out, "      \"name\": \"%s\",\n", sa->name);
        fprintf(out, "      \"midi_tag\": %d,\n", sa->midi_tag);
        fprintf(out, "      \"pitch_hz\": %.1f,\n", sa->pitch_hz);
        fprintf(out, "      \"pitch_confidence\": %.3f,\n", sa->pitch_confidence);
        fprintf(out, "      \"pitch_stability\": %.3f,\n", sa->pitch_stability);
        fprintf(out, "      \"stable_duration\": %.3f,\n", sa->duration_stable);
        fprintf(out, "      \"rms_energy\": %.4f,\n", sa->rms_energy);
        fprintf(out, "      \"loop_score\": %.3f,\n", sa->loop_score);
        fprintf(out, "      \"total_score\": %.3f,\n", sa->total_score);
        fprintf(out, "      \"n_frames\": %d\n", sa->n_frames);
        fprintf(out, "    }%s\n", i < n_samples - 1 ? "," : "");
    }
    
    fprintf(out, "  ]\n");
    fprintf(out, "}\n");
    fclose(out);
    
    /* Print top 10 */
    printf("\nTop 10 samples for '%s':\n", character);
    printf("%-4s %-8s %-8s %-8s %-8s %-8s %s\n",
           "Rank", "Score", "Pitch", "Conf", "Stab", "Dur(s)", "Name");
    for (int i = 0; i < 10 && i < n_samples; i++) {
        sample_analysis *sa = &samples[i];
        printf("%-4d %-8.3f %-8.1f %-8.3f %-8.3f %-8.3f %s\n",
               i+1, sa->total_score, sa->pitch_hz, sa->pitch_confidence,
               sa->pitch_stability, sa->duration_stable, sa->name);
    }
    
    return 0;
}