/* wb_sentence_mix.c — Sentence mixing engine for YTPMV.
 *
 * Takes syllable-level segments and rearranges them into new phrases
 * with precise timing. This is the core of YTPMV speech manipulation.
 *
 * Usage: wb_sentence_mix <syllables.csv> <pattern.txt> <output.wav> [--bpm N]
 *
 * syllables.csv: index,start_sec,end_sec,label,filename
 *   - One row per syllable/word segment
 *   - label = what the syllable sounds like ("pi", "zza", "in", "the", etc.)
 *
 * pattern.txt: sequence of syllable indices/labels to arrange
 *   - Space-separated pattern
 *   - Each syllable placed on the beat grid
 *   - Use "." for rest (silence)
 *   - Use "|" for phrase boundary (slight pause)
 *
 * Example:
 *   wb_sentence_mix syllables.csv "0 1 2 3 4 | 5 6 7 8 9" output.wav --bpm 122.5
 *   -> "Pizza in the morning" at 122.5 BPM
 *
 *   wb_sentence_mix syllables.csv "0 1 . 0 1 . 10 11 12 13 14" output.wav --bpm 122.5
 *   -> "Pizza pizza piz-za-at-supertime" (remix)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>

#define MAX_SYLLABLES 256
#define MAX_PATTERN 16384
#define SAMPLE_RATE 44100

typedef struct {
    int index;
    float start_sec, end_sec;
    char label[64];
    char filename[512];
    /* Loaded audio */
    float *samples;
    int n_samples;
} syllable_t;

typedef struct {
    int type;   /* 0=syllable index, 1=rest, 2=phrase boundary */
    int idx;    /* syllable index for type 0 */
} pattern_step_t;

static syllable_t syllables[MAX_SYLLABLES];
static int n_syllables = 0;
static pattern_step_t pattern[MAX_PATTERN];
static int n_pattern = 0;

/* Load a 16-bit mono WAV */
static float *load_wav(const char *path, int *out_samples, int *out_sr) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    
    char hdr[44];
    if (fread(hdr, 1, 44, f) != 44) { fclose(f); return NULL; }
    
    /* Verify WAV */
    if (memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr+8, "WAVE", 4) != 0) {
        fclose(f); return NULL;
    }
    
    int sr = *(uint32_t*)(hdr+24);
    int bps = *(uint16_t*)(hdr+34);
    int nch = *(uint16_t*)(hdr+22);
    
    /* Find data chunk */
    int data_offset = 44;
    int data_size = 0;
    fseek(f, 12, SEEK_SET);
    while (!feof(f)) {
        char chunk[4];
        uint32_t sz;
        if (fread(chunk, 1, 4, f) != 4) break;
        if (fread(&sz, 4, 1, f) != 1) break;
        if (memcmp(chunk, "data", 4) == 0) {
            data_offset = ftell(f);
            data_size = sz;
            break;
        }
        fseek(f, sz, SEEK_CUR);
    }
    
    fseek(f, data_offset, SEEK_SET);
    int n = data_size / 2; /* 16-bit samples */
    float *s = malloc(n * sizeof(float));
    if (!s) { fclose(f); return NULL; }
    
    int16_t *buf = malloc(data_size);
    if (!buf) { free(s); fclose(f); return NULL; }
    fread(buf, 1, data_size, f);
    fclose(f);
    
    /* Convert to float, mix to mono if stereo */
    if (nch == 1) {
        for (int i = 0; i < n; i++)
            s[i] = buf[i] / 32768.0f;
    } else {
        for (int i = 0; i < n/2; i++)
            s[i] = ((float)buf[i*2] + (float)buf[i*2+1]) / 65536.0f;
        n = n / 2;
    }
    free(buf);
    
    *out_samples = n;
    *out_sr = sr;
    return s;
}

/* Load syllable definitions */
static int load_syllables(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    
    char line[1024];
    /* Skip header */
    if (!fgets(line, sizeof(line), f)) { fclose(f); return -1; }
    
    n_syllables = 0;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n")] = 0;
        if (line[0] == '#' || line[0] == '\0') continue;
        
        syllable_t *s = &syllables[n_syllables];
        char filename_buf[512];
        char label_buf[64];
        
        if (sscanf(line, "%d,%f,%f,%[^,],%s",
                   &s->index, &s->start_sec, &s->end_sec,
                   label_buf, filename_buf) >= 5) {
            strncpy(s->label, label_buf, 63);
            strncpy(s->filename, filename_buf, 251);
            
            /* Load audio */
            int sr;
            s->samples = load_wav(s->filename, &s->n_samples, &sr);
            if (!s->samples) {
                fprintf(stderr, "  Warning: cannot load %s\n", s->filename);
                s->n_samples = 0;
            }
            
            n_syllables++;
            if (n_syllables >= MAX_SYLLABLES) break;
        }
    }
    fclose(f);
    return 0;
}

/* Find syllable by label */
static int find_by_label(const char *label) {
    for (int i = 0; i < n_syllables; i++) {
        if (strcmp(syllables[i].label, label) == 0) return i;
    }
    return -1;
}

/* Parse pattern text into steps */
static int parse_pattern(const char *text) {
    n_pattern = 0;
    const char *p = text;
    
    while (*p && n_pattern < MAX_PATTERN) {
        /* Skip whitespace */
        while (*p == ' ' || *p == '\t' || *p == '\n') p++;
        if (!*p) break;
        
        if (*p == '.') {
            /* Rest */
            pattern[n_pattern].type = 1;
            pattern[n_pattern].idx = 0;
            n_pattern++;
            p++;
        } else if (*p == '|') {
            /* Phrase boundary */
            pattern[n_pattern].type = 2;
            pattern[n_pattern].idx = 0;
            n_pattern++;
            p++;
        } else if (*p >= '0' && *p <= '9') {
            /* Syllable index */
            int idx = atoi(p);
            pattern[n_pattern].type = 0;
            pattern[n_pattern].idx = idx;
            n_pattern++;
            while (*p >= '0' && *p <= '9') p++;
        } else {
            /* Try label */
            char label[64];
            int li = 0;
            while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '.' && *p != '|' && li < 63) {
                label[li++] = *p++;
            }
            label[li] = 0;
            int idx = find_by_label(label);
            if (idx >= 0) {
                pattern[n_pattern].type = 0;
                pattern[n_pattern].idx = idx;
                n_pattern++;
            }
        }
    }
    return n_pattern;
}

/* Write output WAV */
static int write_wav(const char *path, float *samples, int n, int sr) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    
    uint16_t nch = 1, bps = 16;
    uint32_t sr32 = (uint32_t)sr;
    uint32_t byte_rate = sr32 * nch * bps / 8;
    uint16_t block_align = nch * bps / 8;
    uint32_t data_size = (uint32_t)(n * 2);
    uint32_t file_size = 36 + data_size;
    
    fwrite("RIFF", 1, 4, f);
    fwrite(&file_size, 4, 1, f);
    fwrite("WAVE", 1, 4, f);
    
    /* fmt chunk */
    fwrite("fmt ", 1, 4, f);
    uint32_t fmt_size = 16;
    fwrite(&fmt_size, 4, 1, f);
    uint16_t fmt_code = 1; /* PCM */
    fwrite(&fmt_code, 2, 1, f);
    fwrite(&nch, 2, 1, f);
    fwrite(&sr32, 4, 1, f);
    fwrite(&byte_rate, 4, 1, f);
    fwrite(&block_align, 2, 1, f);
    fwrite(&bps, 2, 1, f);
    
    /* data chunk */
    fwrite("data", 1, 4, f);
    fwrite(&data_size, 4, 1, f);
    
    for (int i = 0; i < n; i++) {
        float v = samples[i];
        if (v > 1.0f) v = 1.0f;
        if (v < -1.0f) v = -1.0f;
        int16_t s = (int16_t)(v * 32767.0f);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <syllables.csv> <pattern> <output.wav> [options]\n", argv[0]);
        fprintf(stderr, "\n");
        fprintf(stderr, "syllables.csv: index,start_sec,end_sec,label,filename\n");
        fprintf(stderr, "pattern: space-separated syllable indices/labels\n");
        fprintf(stderr, "  . = rest, | = phrase boundary\n");
        fprintf(stderr, "\n");
        fprintf(stderr, "Options:\n");
        fprintf(stderr, "  --bpm N      Beat tempo (default 120)\n");
        fprintf(stderr, "  --swing F    Swing amount 0-0.5 (default 0)\n");
        fprintf(stderr, "  --bars N     Number of bars to generate\n");
        fprintf(stderr, "  --beats N    Beats per bar (default 4)\n");
        fprintf(stderr, "\n");
        fprintf(stderr, "Example:\n");
        fprintf(stderr, "  %s syl.csv \"0 1 2 3 4 | 5 6 7 8 9\" out.wav --bpm 122.5\n", argv[0]);
        return 1;
    }
    
    const char *syl_path = argv[1];
    const char *pattern_text = argv[2];
    const char *output_path = argv[3];
    float bpm = 120.0f, swing = 0.0f;
    int bars = 0, beats_per_bar = 4;
    
    for (int i = 4; i < argc; i++) {
        if (strcmp(argv[i], "--bpm") == 0 && i+1 < argc) bpm = atof(argv[++i]);
        else if (strcmp(argv[i], "--swing") == 0 && i+1 < argc) swing = atof(argv[++i]);
        else if (strcmp(argv[i], "--bars") == 0 && i+1 < argc) bars = atoi(argv[++i]);
        else if (strcmp(argv[i], "--beats") == 0 && i+1 < argc) beats_per_bar = atoi(argv[++i]);
    }
    
    printf("Sentence Mix Engine\n");
    
    /* Load syllables */
    if (load_syllables(syl_path) != 0) {
        fprintf(stderr, "Cannot load syllables: %s\n", syl_path);
        return 1;
    }
    printf("  %d syllables loaded\n", n_syllables);
    for (int i = 0; i < n_syllables; i++) {
        printf("    [%2d] %-12s %s (%.0f samples)\n",
               syllables[i].index, syllables[i].label,
               syllables[i].filename, (float)syllables[i].n_samples);
    }
    
    /* Parse pattern */
    parse_pattern(pattern_text);
    printf("  Pattern: %d steps\n", n_pattern);
    for (int i = 0; i < n_pattern; i++) {
        if (pattern[i].type == 0)
            printf("    [%d] syllable %d (%s)\n", i, pattern[i].idx,
                   pattern[i].idx < n_syllables ? syllables[pattern[i].idx].label : "???");
        else if (pattern[i].type == 1)
            printf("    [%d] rest\n", i);
        else
            printf("    [%d] phrase boundary\n", i);
    }
    
    /* Calculate timing */
    float beat_dur = 60.0f / bpm;
    
    /* If bars specified, repeat pattern to fill */
    int total_beats = bars * beats_per_bar;
    
    /* Generate output */
    /* First pass: calculate total duration */
    float total_dur = 0;
    for (int i = 0; i < n_pattern; i++) {
        if (pattern[i].type == 0) {
            int idx = pattern[i].idx;
            if (idx >= 0 && idx < n_syllables) {
                /* Use the longer of syllable duration or beat duration */
                float syl_dur = (float)syllables[idx].n_samples / SAMPLE_RATE;
                total_dur += (syl_dur > beat_dur) ? syl_dur : beat_dur;
            } else {
                total_dur += beat_dur;
            }
        } else if (pattern[i].type == 1) {
            total_dur += beat_dur;
        } else {
            total_dur += beat_dur * 0.5f; /* phrase boundary = half beat pause */
        }
    }
    
    /* If bars specified, extend */
    if (total_beats > 0) {
        float bar_dur = total_dur;
        if (bar_dur > 0) {
            int repeats = (total_beats * beat_dur) / bar_dur;
            total_dur = bar_dur * repeats;
        }
    }
    
    int total_samples = (int)(total_dur * SAMPLE_RATE) + SAMPLE_RATE; /* +1s padding */
    float *output = calloc(total_samples, sizeof(float));
    
    /* Second pass: place syllables */
    int out_pos = 0;
    printf("\n  Mixing...\n");
    for (int i = 0; i < n_pattern; i++) {
        if (pattern[i].type == 0) {
            int idx = pattern[i].idx;
            if (idx >= 0 && idx < n_syllables && syllables[idx].samples) {
                syllable_t *s = &syllables[idx];
                float syl_dur = (float)s->n_samples / SAMPLE_RATE;
                
                /* Place syllable at current position, play at natural speed */
                int end_pos = out_pos + s->n_samples;
                if (end_pos <= total_samples) {
                    for (int j = 0; j < s->n_samples; j++) {
                        output[out_pos + j] += s->samples[j];
                    }
                }
                
                /* Advance by max(syllable duration, beat duration) */
                int advance = (int)((syl_dur > beat_dur ? syl_dur : beat_dur) * SAMPLE_RATE);
                out_pos += advance;
                
                printf("    t=%.3fs: %s (%.3fs)\n",
                       (float)(out_pos - advance) / SAMPLE_RATE, s->label, syl_dur);
            } else {
                out_pos += (int)(beat_dur * SAMPLE_RATE);
            }
        } else if (pattern[i].type == 1) {
            out_pos += (int)(beat_dur * SAMPLE_RATE);
        } else {
            out_pos += (int)(beat_dur * 0.5f * SAMPLE_RATE);
        }
    }
    
    /* Normalize */
    float maxv = 0.0001f;
    for (int i = 0; i < total_samples; i++) {
        float a = output[i];
        if (a < 0) a = -a;
        if (a > maxv) maxv = a;
    }
    float scale = 0.85f / maxv;
    for (int i = 0; i < total_samples; i++)
        output[i] *= scale;
    
    /* Write output */
    write_wav(output_path, output, total_samples, SAMPLE_RATE);
    printf("\n  Written: %s (%.1fs)\n", output_path, (float)total_samples / SAMPLE_RATE);
    
    free(output);
    return 0;
}
