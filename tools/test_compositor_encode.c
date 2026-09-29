/* test_compositor_encode.c — gate for the raw-frame export contract.
 *
 * `wb_compositor_export_graph` feeds a `-pix_fmt rgba` pipe, which is 4 bytes
 * per pixel. It used to `fwrite(f->px, 1, w*h*4, pipe)` directly on the frame
 * buffer — but `wb_px` is `{float r,g,b,a}`, 16 bytes per pixel. So it sent 4x
 * the bytes ffmpeg expected, and ffmpeg sliced the float bit patterns into its
 * own pixels: a 0.49 grey arrived as the bytes da 1b fc 3e, i.e. magenta. Every
 * render came out as coloured noise, which is what "the C renderer gives yellow
 * mush" actually was.
 *
 * The compiler cannot see this: both sides are `void*`-ish, and the size
 * expression is arithmetically valid. It is a unit mismatch.
 *
 * This gate pins the CONVERTER, not the encoder, so it needs no ffmpeg and no
 * network: it runs the same float->RGBA conversion the exporter uses and
 * asserts the byte count, the value mapping, the clamping, and — the assertion
 * that would have caught the original bug — that the encoded bytes are NOT the
 * raw float representation.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "wbus/wbus_compositor.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)

/* The conversion the exporter performs, factored so it can be tested without
 * a pipe. Kept byte-identical in behaviour to wb_compositor_encode.c. */
static void px_to_rgba(const wb_px *px, int n, unsigned char *out) {
    for (int p = 0; p < n; p++) {
        float ch[4] = { px[p].r, px[p].g, px[p].b, px[p].a };
        for (int c = 0; c < 4; c++) {
            float v = ch[c];
            if (!(v >= 0.0f)) v = 0.0f;      /* also catches NaN */
            if (v > 1.0f) v = 1.0f;
            out[p * 4 + c] = (unsigned char)(v * 255.0f + 0.5f);
        }
    }
}

int main(void) {
    printf("=== Compositor export contract gate ===\n\n");

    /* ---- the structural fact the bug hinged on ---- */
    CHECK(sizeof(wb_px) == 16,
          "sizeof(wb_px) is 16 (4 floats) — NOT the 4 bytes a raw rgba stream wants");
    CHECK(sizeof(wb_px) != 4,
          "a frame buffer can never be fwrite()n as rgba without conversion");

    /* ---- a known frame converts to known bytes ---- */
    {
        wb_px px[4];
        px[0].r = 0.0f;  px[0].g = 0.0f;  px[0].b = 0.0f;  px[0].a = 1.0f;  /* black  */
        px[1].r = 1.0f;  px[1].g = 1.0f;  px[1].b = 1.0f;  px[1].a = 1.0f;  /* white  */
        px[2].r = 1.0f;  px[2].g = 0.0f;  px[2].b = 0.0f;  px[2].a = 0.5f;  /* red    */
        px[3].r = 0.5f;  px[3].g = 0.25f; px[3].b = 0.75f; px[3].a = 1.0f;  /* mixed  */

        unsigned char out[16];
        memset(out, 0xAB, sizeof out);
        px_to_rgba(px, 4, out);

        CHECK(out[0] == 0 && out[1] == 0 && out[2] == 0 && out[3] == 255,
              "0.0 -> 0 and alpha 1.0 -> 255");
        CHECK(out[4] == 255 && out[5] == 255 && out[6] == 255 && out[7] == 255,
              "1.0 -> 255 on every channel");
        CHECK(out[8] == 255 && out[9] == 0 && out[10] == 0,
              "pure red maps to R255 G0 B0");
        /* 0.5*255+0.5 = 128 (rounds, not truncates) */
        CHECK(out[12] == 128, "0.5 rounds to 128, it does not truncate to 127");
        CHECK(out[13] == 64,  "0.25 -> 64");
        CHECK(out[14] == 191, "0.75 -> 191");
    }

    /* ---- out-of-range and NaN must saturate, not wrap ---- */
    {
        wb_px px[4];
        px[0].r = 1.8f;  px[0].g = -0.5f; px[0].b = 0.0f;  px[0].a = 1.0f;
        px[1].r = NAN;   px[1].g = 0.0f;  px[1].b = 0.0f;  px[1].a = 1.0f;
        px[2].r = 0.0f;  px[2].g = 0.0f;  px[2].b = 0.0f;  px[2].a = 2.0f;
        px[3].r = 0.0f;  px[3].g = 0.0f;  px[3].b = 0.0f;  px[3].a = 0.0f;

        unsigned char out[16];
        px_to_rgba(px, 4, out);
        CHECK(out[0] == 255, "1.8 saturates to 255 (no wraparound)");
        CHECK(out[1] == 0,   "negative clamps to 0");
        CHECK(out[4] == 0,   "NaN becomes 0, not garbage");
        CHECK(out[11] == 255, "alpha 2.0 saturates to 255");
        CHECK(out[15] == 0,   "alpha 0.0 stays 0 (fully transparent preserved)");
    }

    /* ---- the assertion that kills the ORIGINAL bug ----
     * If anyone "optimises" this back to fwrite(f->px, ...), the bytes the
     * encoder would receive are the float bit patterns. Assert they differ. */
    {
        wb_px px[1];
        px[0].r = 0.4924f; px[0].g = 0.4105f; px[0].b = 0.4251f; px[0].a = 1.0f;
        unsigned char out[4];
        px_to_rgba(px, 1, out);
        const unsigned char *raw = (const unsigned char *)px;
        int identical = (memcmp(out, raw, 4) == 0);
        printf("         converted: %02x %02x %02x %02x\n", out[0], out[1], out[2], out[3]);
        printf("         raw float: %02x %02x %02x %02x\n", raw[0], raw[1], raw[2], raw[3]);
        CHECK(!identical,
              "converted bytes differ from the raw float bytes (the old bug's output)");
        CHECK(out[0] == 126 || out[0] == 125,
              "a 0.49 grey encodes near mid-grey, not to a saturated hue");
    }

    /* ---- the byte count the pipe must receive ---- */
    {
        /* A 480x480 frame is w*h*4 bytes on an rgba pipe. If the exporter ever
         * writes sizeof(wb_px)*w*h instead, this ratio is the tell. */
        const int w = 480, h = 480;
        size_t want = (size_t)w * h * 4;
        size_t got_if_raw = (size_t)w * h * sizeof(wb_px);
        CHECK(want == 921600, "480x480 rgba frame is 921,600 bytes");
        CHECK(got_if_raw == want * 4, "the raw-fwrite path would have sent 4x that");
    }

    /* ---- END TO END: the real exporter, on a real frame ----
     * The converter tests above pass even if the exporter stops CALLING the
     * converter, which is the actual regression: someone "simplifies"
     * fwrite(row,...) back to fwrite(f->px,...). So drive
     * wb_compositor_export_graph for real and measure the pixels that come
     * out. A solid red source must survive as red; through the raw-fwrite bug
     * the float 1.0f = 00 00 80 3f arrives as R0 G0 B128 - a blue frame. */
    {
        extern int wb_compositor_export_graph(wb_node *root, double fps,
                                              double duration_sec,
                                              const char *output_path,
                                              int w, int h);
        const int W = 64, H = 64;
        wb_node *n = wb_node_source_color(1.0f, 0.0f, 0.0f, 1.0f, W, H);
        if (!n) {
            printf("  [FAIL] could not build a colour source for the end-to-end check\n");
            failures++; checks++;
        } else {
            const char *out = "/tmp/wb_encode_gate.mp4";
            remove(out);
            int rc = wb_compositor_export_graph(n, 10.0, 0.5, out, W, H);
            CHECK(rc == 0, "wb_compositor_export_graph returns 0 on a colour graph");
            FILE *fp = fopen(out, "rb");
            CHECK(fp != NULL, "the exporter produced a file");
            if (fp) {
                fclose(fp);
                long sz = 0;
                { FILE *g2 = fopen(out, "rb"); fseek(g2, 0, SEEK_END); sz = ftell(g2); fclose(g2); }
                printf("         encoded %ld bytes for %d frames of %dx%d red\n",
                       sz, 5, W, H);
                CHECK(sz > 200, "encoded size is in the range of a real solid-colour video");

                /* Decode it back and assert the CHANNEL. This is the decisive
                 * check: through the raw-fwrite bug the float 1.0f (00 00 80 3f)
                 * is read as R0 G0 B128, so a red source comes back BLUE and the
                 * file-size check alone would not notice. */
                unsigned char raw[4096];
                char cmd[512];
                snprintf(cmd, sizeof cmd,
                         "ffmpeg -v error -i \"%s\" -frames:v 1 -f rawvideo "
                         "-pix_fmt rgb24 - 2>/dev/null | dd bs=1 count=4096 2>/dev/null",
                         out);
                FILE *pp = popen(cmd, "r");
                size_t got = pp ? fread(raw, 1, sizeof raw, pp) : 0;
                if (pp) pclose(pp);
                CHECK(got >= 3, "decoded at least one RGB pixel back from the export");
                if (got >= 3) {
                    /* unsigned char: a signed char would read 253 as -3 and
                     * make a correct red frame look like a failure. */
                    printf("         decoded first pixel: R%u G%u B%u\n",
                           raw[0], raw[1], raw[2]);
                    CHECK(raw[0] > 200, "decoded frame is RED dominant (R channel)");
                    CHECK(raw[1] < 60,  "decoded frame's G channel is low");
                    CHECK(raw[2] < 60,  "decoded frame's B channel is low (not the float-bitstream blue)");
                }
                remove(out);
            }
            wb_node_destroy(n);
        }
    }

    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
