/* wb_sample_slice.c — Sample Slicer for Big Mac.
 * Slices a sample into segments based on energy boundaries,
 * writes each segment as a separate WAV file.
 * Usage: wb_sample_slice <input.wav> <output_prefix> [--min-gap F] [--threshold F]
 *
 * Outputs:
 * - output_prefix_0000.wav, output_prefix_0001.wav, etc.
 * - output_prefix_index.csv (start, end, duration for each slice)
 *
 * This is the missing plumbing for word-splicing and rhythmic rearrangement.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "wbus.h"

#define MAX_SEG 256


static void write_wav(const char *path, const float *audio, int n, int sr) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int16_t *buf = malloc(n * sizeof(int16_t));
    for (int i=0;i<n;i++) {
        float s = audio[i];
        if (s > 1.0f) s = 1.0f; if (s < -1.0f) s = -1.0f;
        buf[i] = (int16_t)(s * 32767);
    }
    uint32_t data_size = n * 2;
    uint32_t file_size = 36 + data_size;
    fwrite("RIFF",1,4,f); fwrite(&file_size,4,1,f); fwrite("WAVE",1,4,f);
    fwrite("fmt ",1,4,f);
    uint32_t fmt_size = 16; fwrite(&fmt_size,4,1,f);
    uint16_t fmt_tag = 1; fwrite(&fmt_tag,2,1,f);
    uint16_t channels = 1; fwrite(&channels,2,1,f);
    fwrite(&sr,4,1,f);
    uint32_t byte_rate = sr * 2; fwrite(&byte_rate,4,1,f);
    uint16_t block_align = 2; fwrite(&block_align,2,1,f);
    uint16_t bits = 16; fwrite(&bits,2,1,f);
    fwrite("data",1,4,f); fwrite(&data_size,4,1,f);
    fwrite(buf,2,n,f);
    free(buf);
    fclose(f);
}

typedef struct { int start, end; float peak_rms; } seg_t;

static int slicer_cmp(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <input.wav> <output_prefix> [--min-gap F] [--threshold F]\n", argv[0]);
        return 1;
    }
    const char *input = argv[1], *prefix = argv[2];
    float min_gap = 0.08f;
    float threshold = 0.02f;
    
    for (int i=3; i<argc; i++) {
        if (strcmp(argv[i],"--min-gap")==0 && i+1<argc) min_gap = atof(argv[++i]);
        if (strcmp(argv[i],"--threshold")==0 && i+1<argc) threshold = atof(argv[++i]);
    }
    
    int sr, n;
    /* R182: the shared reader. This file had its own RIFF parser; six tools did,
     * and one of them (R179) read a 2-byte field into a uint32_t and loaded a
     * valid WAV as zero frames. wb_wav_read_mono is that parser, downmixed. */
    uint32_t n32 = 0;
    float *audio = wb_wav_read_mono(input, &sr, &n32);
    n = (int)n32;
    if (!audio) { fprintf(stderr, "Cannot load %s\n", input); return 1; }
    
    /* Energy windows */
    int win_size = sr / 100; /* 10ms */
    int n_win = n / win_size;
    float *energy = malloc(n_win * sizeof(float));
    for (int i = 0; i < n_win; i++) {
        float sum = 0;
        for (int j = 0; j < win_size && i*win_size+j < n; j++)
            sum += audio[i*win_size+j] * audio[i*win_size+j];
        energy[i] = sqrtf(sum / win_size);
    }
    
    /* Adaptive threshold */
    float *sorted = malloc(n_win * sizeof(float));
    memcpy(sorted, energy, n_win * sizeof(float));
    qsort(sorted, (size_t)n_win, sizeof(float), slicer_cmp);
    float median = sorted[n_win/2];
    /* R186: the rule was `thresh = median * 2.0`, then only ever RAISED it.
     * That cannot detect material whose peak never reaches twice its own
     * median - measured on a real library sample: max=0.038 against med*2=0.048,
     * so 0 of 74 windows qualified and the tool reported "1 candidate, none
     * long enough". The top decile is used instead, and the caller's
     * --threshold stays a FLOOR they can raise. */
    float thresh = sorted[n_win - 1 - n_win / 10];
    if (thresh < threshold) thresh = threshold;
    free(sorted);
    
    /* Find segments */
    seg_t segments[MAX_SEG];
    int n_seg = 0;
    int in_seg = 0, start = 0, peak_frame = 0;
    float peak = 0;
    int min_gap_win = (int)(min_gap / 0.01f);
    
    for (int i = 0; i < n_win; i++) {
        if (energy[i] > thresh) {
            if (!in_seg) { in_seg = 1; start = i; peak = 0; }
            if (energy[i] > peak) { peak = energy[i]; peak_frame = i; }
        } else if (in_seg) {
            /* R186: --min-gap is the shortest SILENCE that separates two
             * segments. The old code measured the silent run and, when it was
             * long enough, emitted one segment spanning start..i - so a pause
             * longer than min-gap produced ONE long segment mostly made of
             * silence instead of two segments, and it never advanced past the
             * silence so the same windows were re-examined every step. */
            int gap_end = i;
            while (gap_end < n_win && energy[gap_end] <= thresh) gap_end++;
            if (gap_end - i >= min_gap_win || gap_end >= n_win) {
                segments[n_seg].start = start * win_size;
                segments[n_seg].end = i * win_size;
                segments[n_seg].peak_rms = peak;
                n_seg++;
                if (n_seg >= MAX_SEG) break;
                in_seg = 0;
                i = gap_end - 1;
            }
        }
    }
    if (in_seg && n_seg < MAX_SEG) {
        segments[n_seg].start = start * win_size;
        segments[n_seg].end = n_win * win_size;
        segments[n_seg].peak_rms = peak;
        n_seg++;
    }
    
    /* Write each segment as WAV */
    char index_path[512];
    snprintf(index_path, 512, "%s_index.csv", prefix);
    FILE *idx = fopen(index_path, "w");
    fprintf(idx, "index,start_sec,end_sec,duration,rms,filename\n");
    
    int n_written = 0;   /* R182: n_seg counts CANDIDATES; the length guard
                           * below drops some, and the summary reported
                           * n_seg anyway - so the tool printed "N segments
                           * written" while writing none and leaving an index
                           * with only its header. Report what was written. */
    for (int i = 0; i < n_seg; i++) {
        int len = segments[i].end - segments[i].start;
        if (len < sr / 50) continue; /* skip very short (<20ms) */
        
        char path[512];
        snprintf(path, 512, "%s_%04d.wav", prefix, i);
        
        /* Add small fade in/out to avoid clicks */
        int fade = sr / 200; /* 5ms fade */
        float *seg_audio = malloc(len * sizeof(float));
        memcpy(seg_audio, audio + segments[i].start, len * sizeof(float));
        for (int j = 0; j < fade && j < len; j++) {
            float env = (float)j / fade;
            seg_audio[j] *= env;
            seg_audio[len-1-j] *= env;
        }
        
        write_wav(path, seg_audio, len, sr);
        free(seg_audio);
        
        float start_sec = (float)segments[i].start / sr;
        float end_sec = (float)segments[i].end / sr;
        fprintf(idx, "%d,%.4f,%.4f,%.4f,%.4f,%s\n",
                i, start_sec, end_sec, end_sec-start_sec, segments[i].peak_rms, path);
        
        printf("  [%d] %.3f-%.3fs (%.3fs) -> %s\n", i, start_sec, end_sec, end_sec-start_sec, path);
        n_written++;
    }
    fclose(idx);
    
    printf("\nSliced %s: %d of %d segments written\n", input, n_written, n_seg);
    if (n_written == 0) {
        fprintf(stderr, "wb_sample_slice: nothing was written. %d candidate(s) "
                        "were all shorter than %d frames; lower --min-gap or "
                        "--threshold.\n", n_seg, sr / 50);
    }
    printf("Index: %s\n", index_path);
    
    free(audio);
    free(energy);
    return 0;
}
