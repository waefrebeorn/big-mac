/* test_video_node.c — headless gate for the compositor VIDEO source node.
 *
 * The node had no gate at all, so a real defect shipped silently: `eof` was
 * a permanent latch, so one transient seek failure blacked the node for
 * every later frame. That is invisible until a source is asked to loop,
 * which is exactly what a YTPMV render does.
 *
 * This gate asserts on FRAME CONTENT, not return codes: a looping source
 * asked for t = duration + 0.2 must return the same pixels as t = 0.2.
 * A clamp-to-last-frame implementation returns the final frame and fails
 * this comparison, which is the defect being pinned.
 *
 * Hermetic (PITFALL 18): synthesizes its own clip with ffmpeg via
 * FFmpeg_BIN, and removes its fixture directory on exit.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include "wbus/wbus_compositor.h"
#include "wbus/wbus_video.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)

/* Mean of the green channel over the whole frame. A distinct-enough summary
 * of frame identity: two pulls of the same source time agree to within a
 * few LSBs, different source times differ by far more. */
static double frame_green_mean(const wb_frame *f) {
    if (!f || !f->px) return -1.0;
    long n = (long)f->w * f->h;
    double acc = 0.0;
    for (long i = 0; i < n; i++) acc += f->px[i].g;
    return acc / (double)n;
}

/* Locate ffmpeg: $WB_FFMPEG → $TOOL → common paths → PATH. Never a
 * hardcoded absolute home path (PITFALL 26). */
static const char *resolve_ffmpeg(void) {
    static char buf[1024];
    const char *e = getenv("WB_FFMPEG");
    if (!e || !e[0]) e = getenv("TOOL");
    if (e && e[0] && access(e, X_OK) == 0) { snprintf(buf, sizeof buf, "%s", e); return buf; }
    const char *cands[] = {
        "/usr/local/bin/ffmpeg", "/opt/homebrew/bin/ffmpeg",
        "/usr/bin/ffmpeg", "ffmpeg", NULL,
    };
    for (int i = 0; cands[i]; i++) {
        if (access(cands[i], X_OK) == 0) { snprintf(buf, sizeof buf, "%s", cands[i]); return buf; }
    }
    return "ffmpeg";
}

static void ensure_clip(const char *dir, const char *path) {
    FILE *f = fopen(path, "rb");
    if (f) { fclose(f); return; }
    char cmd[1024];
    const char *ff = resolve_ffmpeg();
    /* testsrc is a moving colour-bar pattern: consecutive source times
     * produce genuinely different frames, so a wrong seek is detectable. */
    snprintf(cmd, sizeof(cmd),
             "mkdir -p \"%s\" && \"%s\" -y -f lavfi -i "
             "\"testsrc=size=160x120:rate=10:duration=3\" "
             "-c:v mpeg4 -pix_fmt yuv420p \"%s\" > /dev/null 2>&1",
             dir, ff, path);
    int rc = system(cmd);
    (void)rc;
}

int main(void) {
    printf("=== Compositor video source node gate ===\n\n");

    const char *dir  = "/tmp/wbvidnode";
    const char *clip = "/tmp/wbvidnode/src.mp4";
    ensure_clip(dir, clip);

    FILE *probe = fopen(clip, "rb");
    if (!probe) {
        printf("  [FAIL] could not synthesize test clip at %s\n", clip);
        printf("\n1 checks, 1 failures\n");
        return 1;
    }
    fclose(probe);
    CHECK(1, "test clip synthesized");

    /* ---- construction ---- */
    wb_node *n = wb_node_source_video(clip, 160, 120);
    CHECK(n != NULL, "wb_node_source_video opens the clip");
    if (!n) { printf("\n%d checks, %d failures\n", checks, failures); return 1; }

    CHECK(wb_node_source_video_width(n) == 160, "width reported as requested");
    CHECK(wb_node_source_video_height(n) == 120, "height reported as requested");

    double dur = wb_node_source_video_duration(n);
    CHECK(dur > 2.5 && dur < 3.5, "duration is ~3s as synthesized");

    /* ---- null-safety on the new setters ---- */
    CHECK(wb_node_source_video_set_loop(NULL, 1) == 0, "set_loop rejects NULL");
    CHECK(wb_node_source_video_set_range(NULL, 0.0, 1.0) == 0, "set_range rejects NULL");

    /* ---- a looping source wraps; it does not hold the last frame ----
     * The contract: with loop on, asking for t = k*duration + x must show
     * the SAME pixels as asking for t = x. The reference is pulled from a
     * fresh node at t = x, so the two decodes are independent and the
     * comparison is genuinely about the time mapping, not decoder state.
     * A clamp-to-last-frame implementation returns the final frame and
     * differs from the reference — that is the defect being pinned. */
    CHECK(wb_node_source_video_set_loop(n, 1) == 1, "set_loop accepted on a live node");

    wb_frame *f1 = wb_node_pull(n, 1.0, 0, 0, 160, 120);
    CHECK(f1 != NULL, "pull at t=1.0 returns a frame");
    double g1 = frame_green_mean(f1);
    CHECK(g1 >= 0.0, "pulled frame has pixel content");

    /* Reference: a second node asked for the plain in-range time. */
    wb_node *nref = wb_node_source_video(clip, 160, 120);
    wb_node_source_video_set_loop(nref, 1);
    wb_frame *fref = wb_node_pull(nref, 1.0, 0, 0, 160, 120);
    CHECK(fref != NULL, "reference pull at t=1.0 returns a frame");
    double gref = frame_green_mean(fref);
    CHECK(fabs(g1 - gref) < 1e-6, "two nodes at t=1.0 agree (decoder is deterministic)");

    /* Now the wrap itself: t = duration + 1.0 must equal the reference. */
    wb_node *n2 = wb_node_source_video(clip, 160, 120);
    wb_node_source_video_set_loop(n2, 1);
    double dur2 = wb_node_source_video_duration(n2);
    CHECK(dur2 > 0.0, "looping node reports a positive duration");
    wb_frame *f2 = wb_node_pull(n2, 1.0 + dur2, 0, 0, 160, 120);
    CHECK(f2 != NULL, "pull at t=duration+1.0 returns a frame (not NULL)");
    double g2 = frame_green_mean(f2);
    CHECK(fabs(gref - g2) < 1e-6,
          "loop wraps: t=duration+1.0 yields the same frame as t=1.0");

    /* Two full periods must land identically — proves the wrap is periodic,
     * not an accidental single-shot match. */
    wb_node *n2b = wb_node_source_video(clip, 160, 120);
    wb_node_source_video_set_loop(n2b, 1);
    wb_frame *f2b = wb_node_pull(n2b, 1.0 + 2.0 * dur2, 0, 0, 160, 120);
    double g2b = frame_green_mean(f2b);
    CHECK(fabs(gref - g2b) < 1e-6,
          "loop is periodic: t=1.0+2*duration matches t=1.0 too");

    /* ---- and a NON-looping source clamps, holding the last frame ---- */
    wb_node *n3 = wb_node_source_video(clip, 160, 120);
    double dur3 = wb_node_source_video_duration(n3);
    wb_frame *f3 = wb_node_pull(n3, 1.0, 0, 0, 160, 120);
    double g3 = frame_green_mean(f3);
    wb_frame *f4 = wb_node_pull(n3, dur3 + 5.0, 0, 0, 160, 120);
    CHECK(f4 != NULL, "clamped pull past the end still returns a frame");
    double g4 = frame_green_mean(f4);
    /* Past the end the clamp holds the LAST frame, which is NOT t=1.0. */
    CHECK(fabs(g3 - g4) > 1e-6,
          "without loop, a pull past the end holds the last frame, not t=1.0");
    /* A clamped source must never wrap: pulling far past the end still
     * shows the final frame, so a second far pull agrees with the first. */
    wb_frame *f4b = wb_node_pull(n3, dur3 + 900.0, 0, 0, 160, 120);
    double g4b = frame_green_mean(f4b);
    CHECK(fabs(g4 - g4b) < 1e-6,
          "clamped source is stable however far past the end it is pulled");

    /* ---- range restriction ---- */
    wb_node *n4 = wb_node_source_video(clip, 160, 120);
    CHECK(wb_node_source_video_set_range(n4, -1.0, 1.0) == 0,
          "set_range rejects a negative start");
    CHECK(wb_node_source_video_set_range(n4, 0.0, -1.0) == 0,
          "set_range rejects a negative duration");
    CHECK(wb_node_source_video_set_range(n4, 0.5, 100.0) == 1,
          "set_range accepts a valid range");
    /* A duration past the media end is clamped, not accepted verbatim. */
    CHECK(fabs(wb_node_source_video_duration(n4) - dur) < 0.001,
          "set_range clamps an over-long duration to the media length");

    CHECK(wb_node_source_video_set_range(n4, 0.5, 1.0) == 1,
          "set_range accepts a sub-range");
    CHECK(fabs(wb_node_source_video_duration(n4) - 1.0) < 1e-9,
          "sub-range duration is what the caller asked for");

    /* ---- phase 0 is the request phase; a source must not answer it ---- */
    wb_frame *f5 = n4->pull(n4, 0.0, 0, 0, 160, 120, 0);
    CHECK(f5 == NULL, "pull with phase 0 returns NULL (nothing to request)");

    wb_frame_free(f1);
    wb_frame_free(fref);
    wb_frame_free(f2);
    wb_frame_free(f2b);
    wb_frame_free(f3);
    wb_frame_free(f4);
    wb_frame_free(f4b);
    wb_node_destroy(n);
    wb_node_destroy(nref);
    wb_node_destroy(n2);
    wb_node_destroy(n2b);
    wb_node_destroy(n3);
    wb_node_destroy(n4);

    char rm[256];
    snprintf(rm, sizeof(rm), "rm -rf \"%s\"", dir);
    int rc = system(rm);
    (void)rc;

    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
