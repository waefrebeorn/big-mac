/* wb_bpm_detect.c — BPM Detection and Beat Grid for Big Mac.
 * Detects the natural tempo of a sample and generates a beat grid.
 * Usage: wb_bpm_detect <input.wav> [--min-bpm N] [--max-bpm N]
 *
 * Outputs:
 * - Detected BPM
 * - Beat positions (onset times)
 * - Suggested quantization grid
 *
 * This is the missing plumbing for rhythmic arrangement.
 * Before you can arrange samples to music, you need to know their natural tempo.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>

#define MAX_ONSETS 4096
#define MAX_BEATS 2048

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
                    if (ch==2) audio[i] = (buf[i*2]+buf[i*2+1])/65536.0f;
                    else audio[i] = buf[i]/32768.0f;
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

/* Detect onsets using spectral flux */
static int detect_onsets(const float *audio, int n, int sr,
                         float *onset_times, int max_onsets,
                         float threshold) {
    /* Compute energy in short windows */
    int win_size = sr / 100; /* 10ms windows */
    int n_win = n / win_size;
    float *energy = malloc(n_win * sizeof(float));
    float *prev_energy = calloc(n_win, sizeof(float));
    
    for (int i = 0; i < n_win; i++) {
        float sum = 0;
        int start = i * win_size;
        for (int j = 0; j < win_size && start+j < n; j++)
            sum += audio[start+j] * audio[start+j];
        energy[i] = sqrtf(sum / win_size);
    }
    
    /* Spectral flux: positive difference between consecutive windows */
    float *flux = malloc(n_win * sizeof(float));
    flux[0] = 0;
    for (int i = 1; i < n_win; i++) {
        float diff = energy[i] - energy[i-1];
        flux[i] = diff > 0 ? diff : 0;
    }
    
    /* Find peaks in flux (onsets) */
    int n_onsets = 0;
    int min_gap = sr / 200; /* minimum 5ms gap between onsets */
    int last_onset = -min_gap;
    
    for (int i = 1; i < n_win - 1; i++) {
        if (flux[i] > flux[i-1] && flux[i] > flux[i+1] && flux[i] > threshold) {
            int sample_pos = i * win_size;
            if (sample_pos - last_onset >= min_gap) {
                onset_times[n_onsets++] = (float)sample_pos / sr;
                last_onset = sample_pos;
                if (n_onsets >= max_onsets) break;
            }
        }
    }
    
    free(energy);
    free(prev_energy);
    free(flux);
    return n_onsets;
}

/* Detect BPM from onset intervals */
static float detect_bpm(const float *onset_times, int n_onsets,
                        float min_bpm, float max_bpm) {
    if (n_onsets < 2) return 120.0f;
    
    /* Compute inter-onset intervals */
    int n_intervals = n_onsets - 1;
    float *intervals = malloc(n_intervals * sizeof(float));
    for (int i = 0; i < n_intervals; i++)
        intervals[i] = onset_times[i+1] - onset_times[i];
    
    /* Histogram of intervals */
    float best_bpm = 120.0f;
    float best_score = 0;
    
    for (float bpm = min_bpm; bpm <= max_bpm; bpm += 0.5f) {
        float beat_dur = 60.0f / bpm;
        float score = 0;
        
        /* Check how many intervals match beat duration or multiples */
        for (int i = 0; i < n_intervals; i++) {
            float ratio = intervals[i] / beat_dur;
            float nearest = roundf(ratio);
            if (nearest < 1) nearest = 1;
            float error = fabsf(ratio - nearest);
            if (error < 0.15f) {
                score += 1.0f - error;
            }
        }
        
        if (score > best_score) {
            best_score = score;
            best_bpm = bpm;
        }
    }
    
    free(intervals);
    return best_bpm;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <input.wav> [--min-bpm N] [--max-bpm N]\n", argv[0]);
        return 1;
    }
    const char *input = argv[1];
    float min_bpm = 60, max_bpm = 200;
    
    for (int i=2; i<argc; i++) {
        if (strcmp(argv[i],"--min-bpm")==0 && i+1<argc) min_bpm = atof(argv[++i]);
        if (strcmp(argv[i],"--max-bpm")==0 && i+1<argc) max_bpm = atof(argv[++i]);
    }
    
    int sr, n;
    float *audio = read_wav(input, &sr, &n);
    if (!audio) { fprintf(stderr, "Cannot load %s\n", input); return 1; }
    
    /* Detect onsets */
    float onset_times[MAX_ONSETS];
    float threshold = 0.01f;
    int n_onsets = detect_onsets(audio, n, sr, onset_times, MAX_ONSETS, threshold);
    
    /* Detect BPM */
    float bpm = detect_bpm(onset_times, n_onsets, min_bpm, max_bpm);
    
    printf("BPM Detection: %s\n", input);
    printf("  Duration: %.3fs\n", (float)n/sr);
    printf("  Onsets: %d\n", n_onsets);
    printf("  Detected BPM: %.1f\n", bpm);
    
    printf("  Onset times:");
    for (int i = 0; i < n_onsets && i < 20; i++)
        printf(" %.3f", onset_times[i]);
    if (n_onsets > 20) printf(" ...");
    printf("\n");
    
    /* Generate beat grid */
    float beat_dur = 60.0f / bpm;
    float total_dur = (float)n / sr;
    int n_beats = (int)(total_dur / beat_dur);
    
    printf("  Beat grid (%.1f BPM, %.3f s/beat):\n", bpm, beat_dur);
    printf("  beats: %d\n", n_beats);
    
    /* Output beat positions */
    printf("  Beat positions:");
    for (int i = 0; i < n_beats && i < 16; i++)
        printf(" %.3f", i * beat_dur);
    if (n_beats > 16) printf(" ...");
    printf("\n");
    
    free(audio);
    return 0;
}
