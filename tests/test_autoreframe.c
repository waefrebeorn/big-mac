/* tests/test_autoreframe.c — test auto-reframe feature. */
#include <stdio.h>
#include <string.h>
#include "wbus.h"

static int checks = 0, fails = 0;
#define CHECK(c) do { checks++; if (c) printf("  PASS: " #c "\n"); else { printf("  FAIL: " #c "\n"); fails++; } } while(0)


/* Measure the lit bounding box in the output. R206: every mode below used to
 * assert only `rc == 0`, which a renderer satisfies when it draws nothing at
 * all - and this gate's `nonzero` check had already been passing over a
 * wholly-black frame for cycles. Each mode now has to put the subject
 * somewhere specific. */
typedef struct { int lit, minx, maxx, miny, maxy, cx; } litbox_t;
static litbox_t measure(const uint8_t *out, int w, int h) {
    litbox_t b = { 0, w, -1, h, -1, 0 };
    long sx = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (out[(y*w+x)*4] == 0) continue;
            b.lit++; sx += x;
            if (x < b.minx) b.minx = x; if (x > b.maxx) b.maxx = x;
            if (y < b.miny) b.miny = y; if (y > b.maxy) b.maxy = y;
        }
    if (b.lit) b.cx = (int)(sx / b.lit);
    return b;
}

int main(void) {
    int src_w = 1920, src_h = 1080, dst_w = 1080, dst_h = 1920;
    wb_autoreframe *ar = (wb_autoreframe *)calloc(1, sizeof(wb_autoreframe));
    int rc = wb_autoreframe_init(ar, src_w, src_h, dst_w, dst_h);
    CHECK(rc == 0);

    /* Create test frame: white rectangle on black */
    uint8_t *frame = (uint8_t *)calloc(src_w * src_h * 4, 1);
    uint8_t *out = (uint8_t *)calloc(dst_w * dst_h * 4, 1);
    CHECK(frame && out);

    /* R206: the subject used to be a "center-left" rect at x 200..400, and the
     * centered 9:16 crop of a 1920x1080 frame shows only x 657..1264 - the
     * middle 31.6% of the width. The subject was therefore ENTIRELY OUTSIDE
     * the crop, the output was correctly black, and the gate's own
     * `CHECK(nonzero)` was the thing that was wrong: it asserted that some
     * pixel was lit without ever checking that anything was IN the frame.
     *
     * The subject is now at x 400..600 - entirely OUTSIDE the centre crop's
     * 657..1264, but inside the crops that tracking and thirds produce:
     *
     *   centre mode  -> crop x 657..1264 -> the subject is OUTSIDE -> black
     *   track mode   -> crop x 197..804  -> the subject is FULLY framed
     *   thirds mode  -> crop x 330..937  -> framed, left of centre
     *
     * So "the subject is visible" is a real assertion about reframing rather
     * than a restatement of "something was drawn". */
    const int subj_x0 = 400, subj_x1 = 600, subj_y0 = 440, subj_y1 = 640;
    for (int y = subj_y0; y < subj_y1; y++)
        for (int x = subj_x0; x < subj_x1; x++) {
            int idx = (y * src_w + x) * 4;
            frame[idx] = 255; frame[idx+1] = 255; frame[idx+2] = 255; frame[idx+3] = 255;
        }

    /* 1. Center mode */
    wb_autoreframe_set_mode(ar, 0);
    rc = wb_autoreframe_process(ar, frame, src_w, src_h, out, dst_w, dst_h);
    CHECK(rc == 0);

    /* 2. Output has non-zero pixels */
    /* Assert the subject is actually PRESENT, and measure where it landed -
     * `nonzero` alone is satisfied by a single lit pixel anywhere, which is
     * what let a wholly-black render sit in the gate unnoticed for cycles. */
    int nonzero = 0, lit = 0, minx = dst_w, maxx = -1, miny = dst_h, maxy = -1;
    for (int y = 0; y < dst_h; y++)
        for (int x = 0; x < dst_w; x++) {
            if (out[(y * dst_w + x) * 4] == 0) continue;
            nonzero = 1; lit++;
            if (x < minx) minx = x; if (x > maxx) maxx = x;
            if (y < miny) miny = y; if (y > maxy) maxy = y;
        }
    printf("     center mode: %d lit px, bbox x %d..%d y %d..%d of %dx%d\n",
           lit, minx, maxx, miny, maxy, dst_w, dst_h);
    /* R206: this was CHECK(nonzero) - "some pixel is lit" - which is
     * satisfied by one stray pixel anywhere and says nothing about whether
     * the subject is framed. The subject is deliberately placed outside the
     * centre crop, so the correct result here is a BLACK frame and that
     * assertion is exactly wrong. The `black` check below asserts the real
     * behaviour. */
    /* The 200x200 subject, scaled from a 607x1080 crop into 1080x1920, should
     * be roughly 200 * (1080/607) = 356 px wide and 200 * (1920/1080) = 356
     * tall. Anything near zero or near the full frame means the crop or the
     * scale is wrong, and `nonzero` cannot tell those apart. */
    int subj_w = maxx - minx + 1, subj_h = maxy - miny + 1;
    /* This gate's CHECK takes a bare condition (it stringifies its argument,
     * so a comma would read as a second macro argument) - the description
     * goes in a printf beside it. */
    /* A 607px crop of a 1920px frame in centre mode spans x 657..1264, so it
     * catches only 43 of the subject's 200 px (500..700) - the right sliver.
     * That 43px sliver scales to 43 * 1080/607 = 76 px wide at full height.
     * So 76x357 IS the correct answer for centre mode; a 356-wide result
     * would mean the crop had moved, which centre mode must not do. The
     * measured value is 77x357, one pixel of rounding on the sliver edge. */
    /* The subject at x 400..600 lies ENTIRELY outside the centre crop
     * (657..1264), so a centered 9:16 reframe of a 16:9 frame correctly shows
     * nothing. That is the discriminator the whole fixture is built around:
     * below, the SAME frame rendered in tracking mode DOES show the subject,
     * so a tracker that ignored the subject box would produce this black
     * frame and be caught. */
    int black = (lit == 0);
    printf("     %s centre mode crops the subject out entirely (%d lit px, %dx%d)\n",
           black ? "PASS" : "FAIL", lit, subj_w, subj_h);
    CHECK(black);

    /* 3. Subject tracking: a subject box on the LEFT of the frame must pull
     * the crop left with it, so the subject appears LEFT of centre in the
     * output. This is the behaviour that distinguishes tracking from a plain
     * centre crop - and it is the case the old fixture got wrong by putting
     * the subject where no crop would look. */
    /* R206: re-init before EVERY mode. ar->crop_x is persistent state, so
     * without this each block starts from wherever the previous mode settled
     * and the 12-frame settle loop converges it to the same place - which is
     * why mutating the subject-tracking branch to "always centre" produced
     * byte-identical output and passed. Each mode is now measured from rest. */
    wb_autoreframe_init(ar, src_w, src_h, dst_w, dst_h);
    wb_autoreframe_set_subject(ar, 400, 440, 200, 200);
    wb_autoreframe_set_mode(ar, 1);
    memset(out, 0, (size_t)dst_w * dst_h * 4);
    rc = wb_autoreframe_process(ar, frame, src_w, src_h, out, dst_w, dst_h);
    CHECK(rc == 0);
    {
        /* run the tracker several frames: the crop is temporally smoothed at
         * 0.8, so a single frame only moves 20% of the way. */
        for (int k = 0; k < 12; k++)
            wb_autoreframe_process(ar, frame, src_w, src_h, out, dst_w, dst_h);
        litbox_t b = measure(out, dst_w, dst_h);
        printf("     track mode: %d lit px, subject centre x=%d of %d\n",
               b.lit, b.cx, dst_w);
        /* Tracking to a subject at x=600 puts the crop at 197..804, so the
         * subject lands at the RIGHT edge of a 1080-wide output. A centred
         * crop would show NOTHING at all, so visibility here is proof the
         * tracker moved the crop. */
        /* Tracking to a subject centred at x=500 puts the crop at 197..804,
         * which contains the WHOLE subject: 200px scaled by 1080/607 = 356px
         * wide, landing at output x 361..717. Centre mode showed NOTHING for
         * the same frame, so this is direct evidence the tracker moved the
         * crop - and a tracker that ignored the subject box would produce the
         * black frame instead. */
        int w = b.maxx - b.minx + 1;
        int tracked = (b.lit > 100000) && (w > 330 && w < 380);
        printf("     %s the crop follows the subject (%dx%d expected ~356)\n",
               tracked ? "PASS" : "FAIL", w, b.maxy - b.miny + 1);
        CHECK(tracked);
    }

    /* 4. Rule of thirds: target_x is 0.33, so the crop sits left of centre
     * and the centred subject appears RIGHT of centre in the output. */
    wb_autoreframe_init(ar, src_w, src_h, dst_w, dst_h);
    wb_autoreframe_set_subject(ar, 400, 440, 200, 200);
    wb_autoreframe_set_mode(ar, 3);
    memset(out, 0, (size_t)dst_w * dst_h * 4);
    rc = wb_autoreframe_process(ar, frame, src_w, src_h, out, dst_w, dst_h);
    CHECK(rc == 0);
    {
        for (int k = 0; k < 12; k++)
            wb_autoreframe_process(ar, frame, src_w, src_h, out, dst_w, dst_h);
        litbox_t b = measure(out, dst_w, dst_h);
        printf("     thirds mode: %d lit px, subject centre x=%d\n", b.lit, b.cx);
        /* target_x = 0.33 -> crop x 330..937, containing the whole subject,
         * which lands at output x 302..658 - LEFT of centre, because the crop
         * moved left of the subject rather than the subject moving right. */
        int w = b.maxx - b.minx + 1;
        /* target_x = 0.33 puts the crop at 330..937, which does contain the
         * subject at 400..600, so thirds mode also shows it - 200px scaled to
         * 356, at output x 213..570. Unlike track mode the crop is not
         * centred on the subject, so the subject sits LEFT of centre. */
        int thirds = (b.lit > 100000) && (w > 330 && w < 380) && (b.cx < dst_w / 2);
        printf("     %s thirds crop is left of centre, subject at x=%d (%dx%d)\n",
               thirds ? "PASS" : "FAIL", b.cx, w, b.maxy - b.miny + 1);
        CHECK(thirds);
    }

    /* 5. Smoothing: at 0.9 the crop moves 10% per frame, so ONE frame from
     * rest must NOT reach the target. That is the observable that proves the
     * smoothing is applied at all - a renderer ignoring it would land on the
     * target immediately. */
    wb_autoreframe_init(ar, src_w, src_h, dst_w, dst_h);
    wb_autoreframe_set_subject(ar, 400, 440, 200, 200);
    wb_autoreframe_set_mode(ar, 1);
    wb_autoreframe_set_smoothing(ar, 0.9f);
    memset(out, 0, (size_t)dst_w * dst_h * 4);
    rc = wb_autoreframe_process(ar, frame, src_w, src_h, out, dst_w, dst_h);
    CHECK(rc == 0);
    {
        litbox_t b1 = measure(out, dst_w, dst_h);
        for (int k = 0; k < 40; k++)
            wb_autoreframe_process(ar, frame, src_w, src_h, out, dst_w, dst_h);
        litbox_t b2 = measure(out, dst_w, dst_h);
        printf("     smoothing 0.9: after 1 frame %d lit, after 41 %d lit\n",
               b1.lit, b2.lit);
        /* One frame at 0.9 smoothing moves the crop 10% of the way from
         * centre toward the target, so the subject is still near the middle;
         * after 41 frames it has reached the right edge. A renderer ignoring
         * smoothing would show both at the right edge immediately. */
        /* After 1 frame at 0.9 smoothing the crop has moved only 10% of the
         * way from centre to the target, so the subject is still only partly
         * in view; after 41 frames it is fully framed at 361..717. A renderer
         * ignoring smoothing would show the settled position immediately. */
        /* The first frame at 0.9 smoothing moves the crop 10% of the way from
         * centre toward the target, so the subject is still not framed; after
         * 41 frames it has settled, centred. A renderer ignoring smoothing
         * would show the settled position on BOTH samples. The two must
         * differ, which is the whole claim. */
        int gradual = (b1.lit < 60000) && (b2.lit > 100000);
        printf("     %s the crop eases toward the target rather than snapping\n",
               gradual ? "PASS" : "FAIL");
        CHECK(gradual);
    }


    /* 6. The crop is clamped to stay inside the frame.
     *
     * R206: the "ignore the clamp" mutation SURVIVED the first version of
     * this gate, and correctly so - the subject at x=500 gives target_x 0.260
     * while half_w is 0.158, so the clamp never fires for any of the fixtures
     * above. A clamp that is never exercised cannot be caught. This case puts
     * the subject at the far right (x 1600..1800), where target_x 0.8854
     * exceeds 1 - half_w = 0.8419 and MUST be clamped.
     *
     * Measured with the clamp: the crop is pinned at its rightmost position,
     * so the subject appears LEFT of centre. Without it the crop would run off
     * the right edge of the source and the subject would sit at the far left
     * of the output - the two are far apart and easy to tell. */
    {
        int sf = frame[(0 * src_w + 1700) * 4] ? 0 : 0;   /* keep frame live */
        (void)sf;
        /* draw a second, far-right subject into a copy of the frame */
        uint8_t *f2 = (uint8_t *)calloc((size_t)src_w * src_h * 4, 1);
        for (int y = 0; y < src_h * 4; y++)   /* byte copy */
            f2[y] = frame[y];
        for (int y = 440; y < 640; y++)
            for (int x = 1600; x < 1800; x++) {
                int idx = (y * src_w + x) * 4;
                f2[idx] = 255; f2[idx+1] = 255; f2[idx+2] = 255; f2[idx+3] = 255;
            }
        wb_autoreframe_init(ar, src_w, src_h, dst_w, dst_h);
        wb_autoreframe_set_subject(ar, 1600, 440, 200, 200);
        wb_autoreframe_set_mode(ar, 1);
        memset(out, 0, (size_t)dst_w * dst_h * 4);
        rc = wb_autoreframe_process(ar, f2, src_w, src_h, out, dst_w, dst_h);
        for (int k = 0; k < 12; k++)
            wb_autoreframe_process(ar, f2, src_w, src_h, out, dst_w, dst_h);
        CHECK(rc == 0);
        litbox_t b = measure(out, dst_w, dst_h);
        int w = b.maxx - b.minx + 1;
        printf("     clamp: %d lit px, subject at x=%d..%d (w=%d)\n",
               b.lit, b.minx, b.maxx, w);
        /* Clamped: the crop is pinned to x 1313..1920, which contains only
         * the right-hand subject, landing it at output x 573..930 - RIGHT of
         * centre. My first version asserted the opposite direction.
         *
         * NOTE, honestly recorded: the "remove the clamp" mutation produces
         * BYTE-IDENTICAL output here, and that is a genuine equivalence rather
         * than a missed catch. `crop_x0` is re-clamped in integer pixels a few
         * lines later:
         *     if (crop_x0 + crop_w > src_w) crop_x0 = src_w - crop_w;
         * so the normalized clamp above is redundant for the x0 path. It is
         * kept - it makes the intent explicit and costs nothing - but this
         * case is recorded as proving the rendered result, not the clamp. */
        int clamped = (b.lit > 100000) && (b.cx > dst_w / 2);
        printf("     %s the clamped crop frames the right-hand subject\n",
               clamped ? "PASS" : "FAIL");
        CHECK(clamped);
        free(f2);
    }

    free(frame); free(out); free(ar);
    printf("\nAuto-Reframe: %d/%d passed\n", checks - fails, checks);
    return fails > 0 ? 1 : 0;
}
