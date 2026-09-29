
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wbus/wbus_video.h"

int main(int argc, char **argv) {
    const char *path = argv[1];
    double t = argc > 2 ? atof(argv[2]) : 0.5;
    int W = 160, H = 120;
    wb_video_decoder *d = wb_video_decoder_open_scaled(path, W, H);
    if (!d) { printf("OPEN FAILED\n"); return 1; }
    printf("opened %s\n", path);
    printf("  duration=%.3f\n", wb_video_decoder_get_duration(d));
    int sr = wb_video_decoder_seek(d, t);
    printf("  seek(%.3f)=%d\n", t, sr);
    uint8_t *buf = calloc((size_t)W*H*4, 1);
    int w = W, h = H;
    int rc = wb_video_decoder_decode_frame(d, buf, &w, &h);
    printf("  decode=%d  out_w=%d out_h=%d (asked %dx%d)\n", rc, w, h, W, H);
    /* Per-channel stats, and the first-row pattern to expose a stride bug. */
    double sum[4] = {0,0,0,0};
    long mn[4] = {999999,999999,999999,999999}, mx[4] = {0,0,0,0};
    for (int i = 0; i < W*H; i++)
        for (int c = 0; c < 4; c++) {
            int v = buf[i*4+c];
            sum[c] += v; if (v<mn[c]) mn[c]=v; if (v>mx[c]) mx[c]=v;
        }
    for (int c = 0; c < 4; c++)
        printf("  ch%d mean=%.1f min=%ld max=%ld\n", c, sum[c]/(W*H), mn[c], mx[c]);
    /* Dump a PPM so the image itself can be looked at. */
    FILE *f = fopen("/tmp/L1_decoder.ppm", "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W*H; i++)
        fwrite(buf + i*4, 1, 3, f);   /* drop alpha */
    fclose(f);
    printf("  wrote /tmp/L1_decoder.ppm\n");
    free(buf);
    wb_video_decoder_close(d);
    return 0;
}
