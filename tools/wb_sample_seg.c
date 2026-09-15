/* wb_sample_seg.c — Sample Segmentation Tool for Big Mac.
 * Detects word/syllable/sound boundaries in audio samples.
 * Outputs a segments CSV: start_sec,end_sec,rms,label
 * Usage: wb_sample_seg <input.wav> <output.csv> [--min-gap F] [--threshold F]
 *
 * This is the missing plumbing: before you can rhythmically arrange
 * a sample, you need to know where its natural segments are.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>

#define MAX_SEG 4096

/* Minimal WAV reader */
static float *read_wav(const char *path, int *out_sr, int *out_frames) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char riff[4], wave[4]; uint32_t sz;
    fread(riff,1,4,f); fread(&sz,4,1,f); fread(wave,1,4,f);
    char cid[4]; uint32_t csz;
    uint16_t fmt=0, ch=0, bps=16; uint32_t sr=44100;
    int found_fmt=0, found_data=0;
    float *audio = NULL;
    int n_frames = 0;
    while (!feof(f)) {
        if (fread(cid,1,4,f)!=4) break;
        if (fread(&csz,4,1,f)!=1) break;
        if (memcmp(cid,"fmt ",4)==0) {
            fread(&fmt,2,1,f); fread(&ch,2,1,f); fread(&sr,4,1,f);
            fseek(f,6,SEEK_CUR); fread(&bps,2,1,f);
            if (csz>16) fseek(f,csz-16,SEEK_CUR);
            found_fmt=1;
        } else if (memcmp(cid,"data",4)==0) {
            if (!found_fmt) break;
            n_frames = csz / (bps/8) / ch;
            audio = (float*)malloc(n_frames * sizeof(float));
            if (bps==16) {
                int16_t *buf = malloc(csz);
                fread(buf,1,csz,f);
                for (int i=0;i<n_frames;i++) {
                    if (ch==2)
                        audio[i] = (buf[i*2] + buf[i*2+1]) / 65536.0f;
                    else
                        audio[i] = buf[i] / 32768.0f;
                }
                free(buf);
            }
            found_data=1; break;
        } else fseek(f,csz,SEEK_CUR);
    }
    fclose(f);
    if (!found_data) { free(audio); return NULL; }
    *out_sr = sr; *out_frames = n_frames;
    return audio;
}

/* Compute RMS energy in windows */
static void compute_energy(const float *audio, int n, int sr,
                           float *energy, int *n_windows, float window_sec) {
    int win_size = (int)(sr * window_sec);
    if (win_size < 1) win_size = 1;
    *n_windows = n / win_size;
    for (int i = 0; i < *n_windows; i++) {
        float sum = 0;
        int start = i * win_size;
        for (int j = 0; j < win_size && start+j < n; j++) {
            sum += audio[start+j] * audio[start+j];
        }
        energy[i] = sqrtf(sum / win_size);
    }
}

/* Detect segments using adaptive threshold */
int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <input.wav> <output.csv> [--min-gap F] [--threshold F]\n", argv[0]);
        return 1;
    }
    const char *input = argv[1], *output = argv[2];
    float min_gap = 0.05f;  /* minimum gap between segments */
    float threshold = 0.02f; /* silence threshold */
    
    for (int i=3; i<argc; i++) {
        if (strcmp(argv[i],"--min-gap")==0 && i+1<argc) min_gap = atof(argv[++i]);
        if (strcmp(argv[i],"--threshold")==0 && i+1<argc) threshold = atof(argv[++i]);
    }
    
    int sr, n;
    float *audio = read_wav(input, &sr, &n);
    if (!audio) { fprintf(stderr, "Cannot load %s\n", input); return 1; }
    
    /* Compute energy */
    int n_win;
    float *energy = malloc(n * sizeof(float));
    compute_energy(audio, n, sr, energy, &n_win, 0.01f); /* 10ms windows */
    
    /* Adaptive threshold: use median energy */
    float *sorted = malloc(n_win * sizeof(float));
    memcpy(sorted, energy, n_win * sizeof(float));
    /* Simple sort for median */
    for (int i=0; i<n_win-1; i++)
        for (int j=i+1; j<n_win; j++)
            if (sorted[j] < sorted[i]) { float t=sorted[i]; sorted[i]=sorted[j]; sorted[j]=t; }
    float median = sorted[n_win/2];
    float adaptive_thresh = median * 1.5f;
    if (adaptive_thresh < threshold) adaptive_thresh = threshold;
    free(sorted);
    
    /* Find segments: runs of energy above threshold */
    typedef struct { int start_win, end_win; float peak_rms; } segment_t;
    segment_t segments[MAX_SEG];
    int n_seg = 0;
    
    int in_seg = 0, start = 0;
    float peak = 0;
    int min_gap_win = (int)(min_gap / 0.01f);
    
    for (int i = 0; i < n_win; i++) {
        if (energy[i] > adaptive_thresh) {
            if (!in_seg) { in_seg = 1; start = i; peak = 0; }
            if (energy[i] > peak) peak = energy[i];
        } else {
            if (in_seg) {
                /* Check if gap is long enough */
                int gap_end = i;
                while (gap_end < n_win && energy[gap_end] <= adaptive_thresh) gap_end++;
                int gap_len = gap_end - i;
                if (gap_len >= min_gap_win || gap_end >= n_win) {
                    segments[n_seg].start_win = start;
                    segments[n_seg].end_win = i;
                    segments[n_seg].peak_rms = peak;
                    n_seg++;
                    if (n_seg >= MAX_SEG) break;
                    in_seg = 0;
                }
            }
        }
    }
    if (in_seg && n_seg < MAX_SEG) {
        segments[n_seg].start_win = start;
        segments[n_seg].end_win = n_win;
        segments[n_seg].peak_rms = peak;
        n_seg++;
    }
    
    /* Output segments as CSV */
    FILE *f = fopen(output, "w");
    if (!f) { fprintf(stderr, "Cannot open %s\n", output); return 1; }
    fprintf(f, "# Sample segmentation: %s\n", input);
    fprintf(f, "# Total duration: %.3fs, Segments: %d\n", (float)n/sr, n_seg);
    fprintf(f, "start_sec,end_sec,duration,rms,label\n");
    
    for (int i = 0; i < n_seg; i++) {
        float start_sec = segments[i].start_win * 0.01f;
        float end_sec = segments[i].end_win * 0.01f;
        float dur = end_sec - start_sec;
        fprintf(f, "%.4f,%.4f,%.4f,%.4f,seg%d\n",
                start_sec, end_sec, dur, segments[i].peak_rms, i);
    }
    fclose(f);
    
    printf("Segmented %s: %d segments found\n", input, n_seg);
    printf("Duration: %.3fs, Threshold: %.4f\n", (float)n/sr, adaptive_thresh);
    for (int i = 0; i < n_seg; i++) {
        float s = segments[i].start_win * 0.01f;
        float e = segments[i].end_win * 0.01f;
        printf("  [%d] %.3f-%.3fs (%.3fs) RMS=%.3f\n", i, s, e, e-s, segments[i].peak_rms);
    }
    
    free(audio);
    free(energy);
    return 0;
}
