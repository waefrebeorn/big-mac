/* test_vowels.c — Find sustained vowel segments in SpongeBob audio using Big Mac's engine */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "wbus/wbus_compositor.h"

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "Usage: %s <audio.wav>\n", argv[0]); return 1; }

    /* Read WAV */
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror("open"); return 1; }
    char riff[4], wave[4], cid[4]; uint32_t sz;
    fread(riff,1,4,f); fread(&sz,4,1,f); fread(wave,1,4,f);
    uint16_t fmt=0, ch=0, bps=16; uint32_t sr=44100;
    int found_fmt=0;
    while (!feof(f)) {
        if (fread(cid,1,4,f)!=4) break;
        if (fread(&sz,4,1,f)!=1) break;
        if (memcmp(cid,"fmt ",4)==0) {
            fread(&fmt,2,1,f); fread(&ch,2,1,f); fread(&sr,4,1,f);
            fseek(f,6,SEEK_CUR); fread(&bps,2,1,f);
            if (sz>16) fseek(f,sz-16,SEEK_CUR);
            found_fmt=1;
        } else if (memcmp(cid,"data",4)==0) {
            if (!found_fmt) break;
            int n = (int)(sz / (bps/8));
            float *buf = malloc(n * sizeof(float));
            if (bps==16) {
                int16_t *tmp = malloc(sz);
                fread(tmp,1,sz,f);
                for (int i=0;i<n;i++) buf[i] = tmp[i]/32768.0f;
                free(tmp);
            }
            printf("Loaded %d frames, %d ch, %u Hz\n", n, ch, sr);

            /* Find vowels using Big Mac's engine */
            wb_ytpmv_vowel_segment segments[256];
            int n_segs = wb_ytpmv_find_vowels(buf, n, ch, (float)sr, segments, 256);
            printf("Found %d vowel segments\n", n_segs);

            /* Print top segments by duration */
            for (int i = 0; i < n_segs && i < 30; i++) {
                printf("  [%2d] t=%6.2fs  dur=%5.0fms  pitch=%6.1f Hz  MIDI %3d  quality=%.3f\n",
                    i, segments[i].start_time, segments[i].duration * 1000,
                    segments[i].pitch_hz, segments[i].midi_note, segments[i].quality);
            }

            free(buf);
            fclose(f);
            return 0;
        } else fseek(f,(long)sz,SEEK_CUR);
    }
    fclose(f);
    return 1;
}
