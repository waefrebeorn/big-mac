/* wb_slideshow.c — build a photo slideshow with Big Mac's compositor.
 *
 * Usage: wb_slideshow <output.mp4> <audio.mp3> <fps> <w> <h> <image1> [image2 ...]
 *
 * Each image is shown for an equal portion of the audio duration.
 * Transitions between images use wb_transition_preset.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "wbus/wbus.h"
#include "wbus/wbus_compositor.h"

int main(int argc, char **argv) {
    if (argc < 7) {
        fprintf(stderr, "Usage: %s <out.mp4> <audio> <fps> <w> <h> <img1> [img2 ...]\n", argv[0]);
        return 1;
    }

    const char *output = argv[1];
    const char *audio = argv[2];
    int fps = atoi(argv[3]);
    int W = atoi(argv[4]);
    int H = atoi(argv[5]);

    /* Collect images */
    const char *images[256];
    int nimgs = 0;
    for (int i = 6; i < argc && nimgs < 256; i++) {
        images[nimgs++] = argv[i];
    }

    if (nimgs == 0) { fprintf(stderr, "No images\n"); return 1; }

    printf("Slideshow: %d images, %dx%d @ %dfps\n", nimgs, W, H, fps);
    for (int i = 0; i < nimgs; i++) {
        printf("  [%d] %s\n", i, images[i]);
    }

    /* Get audio duration */
    double audio_dur = 0;
    {
        char cmd[1024];
        snprintf(cmd, sizeof(cmd),
            "ffprobe -v quiet -show_entries format=duration -of csv=p0 \"%s\"", audio);
        FILE *f = popen(cmd, "r");
        if (f) { fscanf(f, "%lf", &audio_dur); pclose(f); }
    }
    if (audio_dur <= 0) audio_dur = 10.0;
    printf("Audio: %.1fs\n", audio_dur);

    /* Duration per image */
    double img_dur = audio_dur / nimgs;
    double total_dur = audio_dur;

    if (wb_compositor_metal_is_available()) {
        wb_compositor_metal_init();
        printf("Metal: enabled\n");
    }

    /* Create image source nodes */
    wb_node *img_nodes[256];
    for (int i = 0; i < nimgs; i++) {
        img_nodes[i] = wb_node_source_image(images[i], W, H);
        if (!img_nodes[i]) {
            fprintf(stderr, "Failed to load %s\n", images[i]);
            return 1;
        }
    }

    /* Chain with transitions */
    if (nimgs == 1) {
        wb_node *comp = wb_node_composite();
        wb_composite_add(comp, img_nodes[0]);
        int rc = wb_compositor_export_mp4_audio(comp, output, audio, total_dur, fps, W, H);
        printf("Result: %d\n", rc);
        return rc == 0 ? 0 : 1;
    }

    wb_node *prev = img_nodes[0];
    for (int i = 1; i < nimgs; i++) {
        /* Transition preset: 0=cut, 2=wipe, 12=flash, 14=zoom-blur */
        int preset = (i % 4 == 0) ? 2 : (i % 4 == 1) ? 12 : (i % 4 == 2) ? 14 : 0;
        double trans_dur = 0.3;
        wb_node *trans = wb_transition_preset(preset, trans_dur);

        /* Transition starts at the image boundary */
        double start_t = img_dur * i - trans_dur / 2.0;
        if (start_t < 0) start_t = 0;

        wb_param_track *tstart = wb_param_track_create();
        wb_param_track_set(tstart, start_t, start_t, WB_KF_HOLD);
        wb_node_add_param(trans, "t_start", tstart);

        wb_transition_add(trans, prev);
        wb_transition_add(trans, img_nodes[i]);

        prev = trans;
    }

    wb_node *comp = wb_node_composite();
    wb_composite_add(comp, prev);

    printf("Rendering %.1fs...\n", total_dur);
    int rc = wb_compositor_export_mp4_audio(comp, output, audio, total_dur, fps, W, H);

    if (rc == 0) {
        printf("Done! %s\n", output);
    } else {
        fprintf(stderr, "Export failed (code %d)\n", rc);
    }

    wb_compositor_metal_shutdown();
    return rc == 0 ? 0 : 1;
}
