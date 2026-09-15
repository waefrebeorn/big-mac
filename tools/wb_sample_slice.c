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

#define MAX_SEG 256

static float *read_wav(const char *path, int *out_sr, int *out_frames) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char riff[4], wave[4]; uint32_t sz;
    fread(riff,1,4,f); fread(&sz,4,1,f); fread(wave,1,4,f);
    char cid[4]; uint32_t csz;
    uint16_t fmt=0, ch=0, bps=16; uint32_t sr=44100;
    int found_fmt=0, found_data=0;
    float *audio = NULL; int n_frames = 0;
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
            audio = malloc(n_frames * sizeof(float));
            if (bps==16) {
                int16_t *buf = malloc(csz);
                fread(buf,1,csz,f);
                for (int i=0;i<n_frames;i++)
                    audio[i] = (ch==2) ? (buf[i*2]+buf[i*2+1])/65536.0f : buf[i]/32768.0f;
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
    float *audio = read_wav(input, &sr, &n);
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
    for (int i=0;i<n_win-1;i++) for (int j=i+1;j<n_win;j++)
        if (sorted[j]<sorted[i]) { float t=sorted[i]; sorted[i]=sorted[j]; sorted[j]=t; }
    float median = sorted[n_win/2];
    float thresh = median * 2.0f;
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
            int gap_end = i;
            while (gap_end < n_win && energy[gap_end] <= thresh) gap_end++;
            if (gap_end - i >= min_gap_win || gap_end >= n_win) {
                segments[n_seg].start = start * win_size;
                segments[n_seg].end = i * win_size;
                segments[n_seg].peak_rms = peak;
                n_seg++;
                if (n_seg >= MAX_SEG) break;
                in_seg = 0;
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
    }
    fclose(idx);
    
    printf("\nSliced %s: %d segments written\n", input, n_seg);
    printf("Index: %s\n", index_path);
    
    free(audio);
    free(energy);
    return 0;
}
