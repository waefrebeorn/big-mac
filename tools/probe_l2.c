
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wbus/wbus_compositor.h"
#include "wbus/wbus_samplelib.h"

int main(int argc, char **argv) {
    const char *path = argv[1];
    double t = argc > 2 ? atof(argv[2]) : 0.3;
    int W = 160, H = 120;

    /* L2: the SOURCE NODE only - no compositor, no transitions. If this frame
     * is already wrong, the bug is in the node; if it is right, the bug is in
     * the composite/encode stage above it. */
    wb_node *n = wb_node_source_video(path, W, H);
    if (!n) { printf("NODE FAILED\n"); return 1; }
    wb_frame *f = wb_node_pull(n, t, 0, 0, W, H);
    if (!f) { printf("PULL FAILED\n"); return 1; }
    printf("frame %dx%d roi=%d,%d %dx%d gpu=%d refs=%d\n",
           f->w, f->h, f->roi_x, f->roi_y, f->roi_w, f->roi_h, f->gpu, f->refs);

    double sum[4] = {0,0,0,0};
    float mn[4] = {9e9,9e9,9e9,9e9}, mx[4] = {-9e9,-9e9,-9e9,-9e9};
    for (int i = 0; i < f->w*f->h; i++)
        for (int c = 0; c < 4; c++) {
            float v = f->px[i].r;  /* wb_px layout check below */
            (void)v;
        }
    /* Print the actual struct so the channel layout is not assumed. */
    printf("sizeof(wb_px)=%zu\n", sizeof(wb_px));
    { const unsigned char *b = (const unsigned char *)f->px;
      printf("first pixel bytes:");
      for (int i = 0; i < 8; i++) printf(" %02x", b[i]);
      printf("\n"); }
    /* Aggregate treating the struct as 4 floats (r,g,b,a). */
    for (int i = 0; i < f->w*f->h; i++) {
        float v[4] = { f->px[i].r, f->px[i].g, f->px[i].b, f->px[i].a };
        for (int c = 0; c < 4; c++) { sum[c]+=v[c]; if(v[c]<mn[c])mn[c]=v[c]; if(v[c]>mx[c])mx[c]=v[c]; }
    }
    for (int c = 0; c < 4; c++)
        printf("  ch%d mean=%.4f min=%.4f max=%.4f\n", c, sum[c]/(W*H), mn[c], mx[c]);

    FILE *fp = fopen("/tmp/L2_node.ppm", "wb");
    fprintf(fp, "P6\n%d %d\n255\n", f->w, f->h);
    for (int i = 0; i < f->w*f->h; i++) {
        int r = (int)(f->px[i].r*255.0f), g = (int)(f->px[i].g*255.0f), b = (int)(f->px[i].b*255.0f);
        if(r<0)r=0; if(r>255)r=255; if(g<0)g=0; if(g>255)g=255; if(b<0)b=0; if(b>255)b=255;
        fputc(r,fp); fputc(g,fp); fputc(b,fp);
    }
    fclose(fp);
    printf("wrote /tmp/L2_node.ppm\n");
    wb_frame_free(f);
    wb_node_destroy(n);
    return 0;
}
