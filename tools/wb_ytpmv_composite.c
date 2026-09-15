/* wb_ytpmv_composite.c — YTPMV video via Big Mac's compositor.
 *
 * Builds a node graph from per-track video assignments and switch times,
 * then exports through wb_compositor_export_mp4_audio.
 *
 * Usage: wb_ytpmv_composite <output.mp4> <audio.wav> <fps> <duration> <w> <h>
 *        [--video <path> <start_sec> <char_id> ...]
 *
 * Input format: after the positional args, provide video segments as:
 *   --video <path> <start_sec> <duration_sec>
 *
 * Example:
 *   wb_ytpmv_composite out.mp4 audio.wav 30 60 480 480 \
 *     --video brian.mov 0 5.0 \
 *     --video monkey.mov 5.0 3.0 \
 *     --video brian.mov 8.0 10.0
 *
 * This creates a chain of transitions between looping video sources.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "wbus/wbus.h"
#include "wbus/wbus_compositor.h"

int main(int argc, char **argv) {
    if (argc < 7) {
        fprintf(stderr, "Usage: %s <out.mp4> <audio.wav> <fps> <duration> <w> <h> --video <path> <start> <dur> ...\n", argv[0]);
        return 1;
    }

    const char *output = argv[1];
    const char *audio = argv[2];
    double fps = atof(argv[3]);
    double duration = atof(argv[4]);
    int W = atoi(argv[5]);
    int H = atoi(argv[6]);

    /* Parse video segments */
    typedef struct { char path[512]; double start, dur; } seg_t;
    seg_t segs[256];
    int nsegs = 0;

    for (int i = 7; i < argc; i++) {
        if (strcmp(argv[i], "--video") == 0 && i+3 < argc) {
            strncpy(segs[nsegs].path, argv[i+1], 511);
            segs[nsegs].start = atof(argv[i+2]);
            segs[nsegs].dur = atof(argv[i+3]);
            nsegs++;
            i += 3;
        }
    }

    if (nsegs == 0) {
        fprintf(stderr, "No video segments specified\n");
        return 1;
    }

    printf("YTPMV Compositor: %d segments, %.1fs @ %dx%d %.0ffps\n", nsegs, duration, W, H, fps);
    for (int i = 0; i < nsegs; i++) {
        printf("  [%d] t=%.2fs dur=%.2fs %s\n", i, segs[i].start, segs[i].dur, segs[i].path);
    }

    /* Initialize compositor */
    if (wb_compositor_metal_is_available()) {
        wb_compositor_metal_init();
        printf("  Metal: enabled\n");
    }

    /*
     * Build node graph:
     * For each segment, create a looping video source.
     * Chain with transitions: each transition switches at the segment boundary.
     *
     * Graph: seg0 -> trans(seg0, seg1) -> trans(result, seg2) -> ... -> composite
     *
     * We use wb_node_source_video with loop enabled, and transition_preset(0, 0.05)
     * for hard cuts at segment boundaries.
     */

    /* Create video source nodes (one per segment, looped) */
    wb_node *vids[256];
    for (int i = 0; i < nsegs; i++) {
        vids[i] = wb_node_source_video(segs[i].path, W, H);
        if (!vids[i]) {
            fprintf(stderr, "  Failed to load %s\n", segs[i].path);
            return 1;
        }
        /* Set loop */
        wb_param_track *loop = wb_param_track_create();
        wb_param_track_set(loop, 0.0, 1.0, WB_KF_HOLD);
        wb_node_add_param(vids[i], "loop", loop);
    }

    if (nsegs == 1) {
        /* Single segment — just composite it */
        wb_node *comp = wb_node_composite();
        wb_composite_add(comp, vids[0]);
        int rc = wb_compositor_export_mp4_audio(comp, output, audio, duration, fps, W, H);
        printf("Result: %d\n", rc);
        return rc == 0 ? 0 : 1;
    }

    /* Chain transitions */
    wb_node *prev = vids[0];
    for (int i = 1; i < nsegs; i++) {
        /* Hard cut transition (preset 0 = cut, duration 0.03s) */
        wb_node *trans = wb_transition_preset(0, 0.03);

        /* Set transition start time = segment boundary */
        wb_param_track *tstart = wb_param_track_create();
        wb_param_track_set(tstart, segs[i].start, segs[i].start, WB_KF_HOLD);
        wb_node_add_param(trans, "t_start", tstart);

        /* Add previous and current video as inputs */
        wb_transition_add(trans, prev);
        wb_transition_add(trans, vids[i]);

        prev = trans;
    }

    /* Final composite */
    wb_node *comp = wb_node_composite();
    wb_composite_add(comp, prev);

    /* Render */
    printf("Rendering...\n");
    int rc = wb_compositor_export_mp4_audio(comp, output, audio, duration, fps, W, H);

    if (rc == 0) {
        printf("Done! %s\n", output);
    } else {
        fprintf(stderr, "Export failed (code %d)\n", rc);
    }

    wb_compositor_metal_shutdown();
    return rc == 0 ? 0 : 1;
}
