/* test_lottie.c — the Lottie JSON property format, and what actually gets drawn.
 *
 * R199. This gate read 6/7 and had been failing, unmeasured, for six cycles.
 * The failure was real and the cause was a format bug, not a bad expectation:
 *
 *   Every animatable property in Lottie is an OBJECT
 *       { "a": <0|1>, "k": <value> }
 *   with both keys required. parse_layer() read them as bare values, so
 *   find_key(ks,"o") returned the '{', strtof("{") is 0.0, and every layer
 *   rendered with opacity 0. render_frame returned 0 - a successful render of
 *   nothing. Confirmed against the published schema
 *   (lottiefiles.github.io/lottie-docs/lottie.schema.json, $defs.properties.*:
 *   scalar-, vector-, position-, color-, bezier- and gradient-property all
 *   require "a" and "k").
 *
 * The old gate asserted only that SOME pixel was non-zero, which is close to
 * what it asserted before the bug and would not have caught a layer drawn at the
 * wrong place, the wrong size, or the wrong colour. Every check below states
 * something with a measured value behind it.
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "wbus.h"

static int checks = 0, fails = 0;
#define CHECK(c, msg) do { checks++; \
    if (c) printf("  [PASS] " msg "\n"); \
    else  { printf("  [FAIL] " msg "\n"); fails++; } } while (0)

/* Statistics over a rendered RGBA frame. */
typedef struct {
    int    opaque;        /* pixels with alpha > 0 */
    double cx, cy;        /* centroid of those pixels */
    int    minx, maxx, miny, maxy;   /* bounding box */
} stats_t;

static stats_t frame_stats(const uint8_t *px, int w, int h) {
    stats_t s;
    s.opaque = 0; s.cx = 0; s.cy = 0;
    s.minx = w; s.maxx = -1; s.miny = h; s.maxy = -1;
    double sx = 0, sy = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t *p = px + (y * w + x) * 4;
            if (p[3] == 0) continue;
            s.opaque++;
            sx += x; sy += y;
            if (x < s.minx) s.minx = x;
            if (x > s.maxx) s.maxx = x;
            if (y < s.miny) s.miny = y;
            if (y > s.maxy) s.maxy = y;
        }
    if (s.opaque) { s.cx = sx / s.opaque; s.cy = sy / s.opaque; }
    return s;
}

#define W 100
#define H 100

/* A one-layer animation. Opacity 100 and scale [100,100] are the schema's
 * "not animated" forms; the point is that both are wrapped in the property
 * object, which is what the parser has to unwrap. */
static const char *JSON_OPAQUE =
    "{\"v\":\"5.7.0\",\"fr\":30,\"ip\":0,\"op\":30,\"w\":100,\"h\":100,"
    "\"layers\":["
      "{\"ty\":0,\"nm\":\"rect\",\"ks\":{"
        "\"o\":{\"a\":0,\"k\":100},"
        "\"p\":{\"a\":0,\"k\":[50,50]},"
        "\"s\":{\"a\":0,\"k\":[100,100]}},"
      "\"shapes\":[]}]}";

/* Half opacity: the schema's scalar-property with k = 50 means 50%, and
 * draw_rect multiplies the colour by alpha, so the frame must be visibly
 * weaker than the opaque one. */
static const char *JSON_HALF =
    "{\"v\":\"5.7.0\",\"fr\":30,\"ip\":0,\"op\":30,\"w\":100,\"h\":100,"
    "\"layers\":["
      "{\"ty\":0,\"nm\":\"rect\",\"ks\":{"
        "\"o\":{\"a\":0,\"k\":50},"
        "\"p\":{\"a\":0,\"k\":[50,50]},"
        "\"s\":{\"a\":0,\"k\":[100,100]}},"
      "\"shapes\":[]}]}";

/* Zero opacity: must render NOTHING, and this is the case the old bug
 * accidentally satisfied. */
static const char *JSON_CLEAR =
    "{\"v\":\"5.7.0\",\"fr\":30,\"ip\":0,\"op\":30,\"w\":100,\"h\":100,"
    "\"layers\":["
      "{\"ty\":0,\"nm\":\"rect\",\"ks\":{"
        "\"o\":{\"a\":0,\"k\":0},"
        "\"p\":{\"a\":0,\"k\":[50,50]},"
        "\"s\":{\"a\":0,\"k\":[100,100]}},"
      "\"shapes\":[]}]}";

/* ---- 7. ANIMATED PROPERTIES (a: 1) ---------------------------------------
 *
 * R199 made the static {"a":0,"k":value} form work but left {"a":1,"k":[...]}
 * broken: prop_value() returns the keyframe ARRAY, parse_float sees '[' and
 * yields 0, so an animated property held its first element forever. A real
 * Bodymovin export is almost entirely a:1, so this is the difference between
 * a parser that handles the format and one that handles a fixture.
 *
 * This layer slides x from 10 to 90 over 30 frames at 30fps, i.e. one second,
 * with two keyframes - the simplest real animation. If keyframes are not
 * parsed, the centroid sits at 10.5 forever.
 */
static const char *JSON_ANIM =
    "{\"v\":\"5.7.0\",\"fr\":30,\"ip\":0,\"op\":30,\"w\":100,\"h\":100,"
    "\"layers\":[{\"ty\":0,\"nm\":\"mover\",\"ks\":{"
      "\"o\":{\"a\":0,\"k\":100},"
      "\"p\":{\"a\":1,\"k\":["
         "{\"t\":0,\"s\":[20,50],\"i\":{\"x\":[0.5],\"y\":[1]},\"o\":{\"x\":[0.5],\"y\":[0]}},"
         "{\"t\":30,\"s\":[80,50]}]},"
      "\"s\":{\"a\":0,\"k\":[20,20]}},\"shapes\":[]}]}";

int main(void) {
    uint8_t rgba[W*H*4];
    stats_t st;

    printf("=== Lottie JSON property format (R199) ===\n\n");

    /* ---- 1. load and metadata ------------------------------------------- */
    void *l = wb_lottie_create();
    CHECK(l != NULL, "a lottie instance is created");
    if (!l) { printf("\n%d checks, %d failures\n", checks, fails); return 1; }

    int nl = wb_lottie_load_json(l, JSON_OPAQUE, (int)strlen(JSON_OPAQUE));
    CHECK(nl > 0, "a one-layer animation loads");
    CHECK(wb_lottie_get_duration(l) > 0, "duration is positive");
    CHECK(wb_lottie_get_fps(l) == 30, "framerate is read from the composition");

    /* ---- 2. an opaque layer actually draws, in the right place ---------- */
    printf("\n  -- the property object is unwrapped --\n");
    memset(rgba, 0, sizeof rgba);
    int rc = wb_lottie_render_frame(l, rgba, W, H, 0.0f);
    CHECK(rc == 0, "render_frame succeeds");
    st = frame_stats(rgba, W, H);
    printf("     opaque layer: %d px, centroid (%.1f, %.1f), bbox x %d..%d y %d..%d\n",
           st.opaque, st.cx, st.cy, st.minx, st.maxx, st.miny, st.maxy);
    CHECK(st.opaque > 500, "the layer is actually drawn");
    /* position [50,50] in a 100x100 comp, rendered 1:1 -> the centre. The old
     * parser never read "p" at all (parse_float_array saw '{', not '['), so the
     * layer sat at the origin and this assertion is what would have caught it. */
    CHECK(fabs(st.cx - 50.0) < 2.0 && fabs(st.cy - 50.0) < 2.0,
          "the layer is drawn at the position its p property declares");

    /* ---- 3. opacity is honoured, and 0 means nothing --------------------- */
    printf("\n  -- opacity is a 0..100 property --\n");
    {
        double a_full = 0;
        for (int i = 0; i < W*H; i++) a_full = a_full + rgba[i*4+3];
        a_full /= (W*H);

        void *lh = wb_lottie_create();
        wb_lottie_load_json(lh, JSON_HALF, (int)strlen(JSON_HALF));
        memset(rgba, 0, sizeof rgba);
        wb_lottie_render_frame(lh, rgba, W, H, 0.0f);
        double a_half = 0;
        for (int i = 0; i < W*H; i++) a_half = a_half + rgba[i*4+3];
        a_half /= (W*H);
        printf("     mean alpha: opaque %.1f, half %.1f\n", a_full, a_half);
        /* a_half is a MEAN ALPHA on a 0..255 scale, so the band has to be
         * expressed against a_full, not against 0.30/0.70 - the first version
         * of this check compared a 127 against 0.70 and failed. The code was
         * right: 127/255 = 0.498, which is half strength. */
        CHECK(a_half > a_full * 0.30 && a_half < a_full * 0.70,
              "an opacity of 50 renders at roughly half strength");
        CHECK(a_half < a_full * 0.75, "half opacity is measurably weaker");
        wb_lottie_destroy(lh);

        void *lc = wb_lottie_create();
        wb_lottie_load_json(lc, JSON_CLEAR, (int)strlen(JSON_CLEAR));
        memset(rgba, 0, sizeof rgba);
        rc = wb_lottie_render_frame(lc, rgba, W, H, 0.0f);
        st = frame_stats(rgba, W, H);
        printf("     opacity 0: %d opaque pixels, rc=%d\n", st.opaque, rc);
        CHECK(rc == 0, "a fully transparent layer still reports success");
        CHECK(st.opaque == 0, "an opacity of 0 draws nothing at all");
        wb_lottie_destroy(lc);
    }

    /* ---- 4. scale is a 2-element array, not a number -------------------- */
    printf("\n  -- scale is [sx, sy] in percent --\n");
    {
        const char *json =
            "{\"v\":\"5.7.0\",\"fr\":30,\"ip\":0,\"op\":30,\"w\":100,\"h\":100,"
            "\"layers\":[{\"ty\":0,\"nm\":\"r\",\"ks\":{"
              "\"o\":{\"a\":0,\"k\":100},"
              "\"p\":{\"a\":0,\"k\":[50,50]},"
              "\"s\":{\"a\":0,\"k\":[50,50]}},\"shapes\":[]}]}";
        void *ls = wb_lottie_create();
        wb_lottie_load_json(ls, json, (int)strlen(json));
        memset(rgba, 0, sizeof rgba);
        wb_lottie_render_frame(ls, rgba, W, H, 0.0f);
        st = frame_stats(rgba, W, H);
        int w_span = st.maxx - st.minx + 1, h_span = st.maxy - st.miny + 1;
        printf("     scale 50%%: %d px, %dx%d px\\n", st.opaque, w_span, h_span);
        /* the default layer extent is 100x100 in a 100x100 comp, so a 50%
         * scale should roughly halve both spans. The old code read
         * parse_float(s+1) on the '{' - which is 0.0 - giving a zero-sized
         * layer, i.e. nothing at all. */
        CHECK(st.opaque > 200, "a 50%% scaled layer still draws something");
        CHECK(w_span > 20 && w_span < 80,
              "a 50%% scale roughly halves the drawn width");
        CHECK(h_span > 20 && h_span < 80,
              "a 50%% scale roughly halves the drawn height");
        CHECK(fabs(st.cx - 50.0) < 2.0, "scaling does not move the centre");
        wb_lottie_destroy(ls);
    }

    /* ---- 5. render at a different time still succeeds ------------------- */
    printf("\n  -- time is accepted --\n");
    memset(rgba, 0, sizeof rgba);
    CHECK(wb_lottie_render_frame(l, rgba, W, H, 0.5f) == 0,
          "rendering at a later time succeeds");
    st = frame_stats(rgba, W, H);
    CHECK(st.opaque > 500, "and still draws the layer");

    /* ---- 6. argument handling ------------------------------------------ */
    printf("\n  -- argument handling --\n");
    CHECK(wb_lottie_render_frame(NULL, rgba, W, H, 0.0f) == -1,
          "a NULL instance is refused");
    CHECK(wb_lottie_render_frame(l, NULL, W, H, 0.0f) == -1,
          "a NULL output buffer is refused");
    /* R199: the implementation returns -1 for a refused load, matching
     * render_frame's convention. Asserting 0 was asserting a different API. */
    CHECK(wb_lottie_load_json(NULL, "{}", 2) == -1,
          "loading into a NULL instance is refused with -1");
    CHECK(wb_lottie_load_json(l, NULL, 0) == -1,
          "loading a NULL document is refused with -1");
    CHECK(wb_lottie_load_json(l, "", 0) == 0, "an empty document loads nothing");
    memset(rgba, 0, sizeof rgba);
    CHECK(wb_lottie_render_frame(l, rgba, W, H, 0.0f) == 0,
          "an animation with no layers still renders without crashing");
    st = frame_stats(rgba, W, H);
    CHECK(st.opaque == 0, "and draws nothing");

    /* ---- 7. animated keyframes ------------------------------------------- */
    printf("\n  -- animated properties (a:1) are interpolated --\n");
    {
        void *la = wb_lottie_create();
        CHECK(wb_lottie_load_json(la, JSON_ANIM, (int)strlen(JSON_ANIM)) == 1,
              "an animated one-layer animation loads");

        /* Sample the drawn LEFT EDGE across the one-second slide.
         *
         * The layer is 100x100 in a 100x100 comp and slides x from 10 to 90,
         * so for most of that range a large part of the rect is off-screen and
         * draw_rect clips it. The CENTROID is therefore not the position: at
         * key x=10 the rect covers output x 0..60 and its centroid is 30, not
         * 10. The first version of this check asserted on the centroid and
         * failed at 30.0 with a band of 10 +/- 2 - the animation was correct
         * and the observable was wrong.
         *
         * The left edge is the position exactly wherever the rect is not
         * clipped, which is the whole point of the slide, so it is both exact
         * and rotation-free. */
        /* The layer is scaled to 20% (a 20x20 rect) and slides x from 20 to
         * 80, so it is NEVER clipped by the 100px frame and the centroid of
         * the drawn pixels IS the layer's position.
         *
         * Getting this fixture right took two corrections. It was originally a
         * 100x100 layer sliding 10 -> 90, which is off-screen for most of its
         * travel, and draw_rect clips to the frame: at key x=10 the drawn
         * pixels span 0..60 and their centroid is 30, not 10. The first fix
         * read whichever edge was on-screen, but that observable is
         * discontinuous - it jumps between the left and right edge mid-slide,
         * so "the layer moves monotonically" failed even though the animation
         * was exact. A small layer that stays on-screen removes the clipping
         * and the centroid becomes a single continuous, exact observable. */
        float xs[5]; int t_i[5] = { 0, 7, 15, 22, 29 };
        for (int i = 0; i < 5; i++) {
            memset(rgba, 0, sizeof rgba);
            CHECK(wb_lottie_render_frame(la, rgba, W, H, (float)t_i[i] / 30.0f) == 0,
                  "an animated frame renders");
            st = frame_stats(rgba, W, H);
            xs[i] = (float)st.cx;
            printf("     frame %2d -> centroid x %5.1f (linear predicts %5.1f)\n",
                   t_i[i], xs[i], 20.0f + 60.0f * t_i[i] / 30.0f);
        }
        /* The layer is 20 wide, so the pixel span is 21 and the centroid sits
         * half a pixel below the true centre. That is the whole bias. */
        CHECK(fabs(xs[0] - 20.0) <= 0.5, "frame 0 sits at the first keyframe (x=20)");
        CHECK(fabs(xs[2] - 50.0) <= 0.5, "the midpoint of the slide is x=50");
        CHECK(fabs(xs[4] - 78.0) <= 0.5, "frame 29 is near the last keyframe (x=80)");
        CHECK(xs[0] < xs[1] && xs[1] < xs[2] && xs[2] < xs[3] && xs[3] < xs[4],
              "the layer moves forward monotonically over time");
        /* The decisive one. With time handed to the interpolator in SECONDS
         * instead of frames, every sample past the first would clamp to the
         * final keyframe and this spread would collapse to zero. */
        CHECK(xs[4] - xs[0] > 55.0,
              "the layer traverses most of the frame - keyframes are honoured");
        /* Against a real linear reference, not just its endpoints: a parser
         * that snapped to keyframes instead of interpolating would report
         * 20 / 20 / 50 / 50 / 80 here. */
        CHECK(fabs(xs[1] - (20.0f + 60.0f * 7.0f / 30.0f)) <= 0.5,
              "an intermediate frame is INTERPOLATED, not snapped to a keyframe");
        CHECK(fabs(xs[3] - (20.0f + 60.0f * 22.0f / 30.0f)) <= 0.5,
              "and a second intermediate frame agrees with the same line");

        /* Rendering the same time twice must give the same picture. */
        memset(rgba, 0, sizeof rgba);
        wb_lottie_render_frame(la, rgba, W, H, 0.5f);
        double a1 = 0; for (int i = 0; i < W*H; i++) a1 += rgba[i*4+3];
        memset(rgba, 0, sizeof rgba);
        wb_lottie_render_frame(la, rgba, W, H, 0.5f);
        double a2 = 0; for (int i = 0; i < W*H; i++) a2 += rgba[i*4+3];
        CHECK(a1 == a2, "rendering the same time twice is deterministic");
        wb_lottie_destroy(la);
    }

    /* ---- 8. an animated OPACITY is on the right scale --------------------- */
    printf("\n  -- animated opacity keeps the 0-100 -> 0-1 convention --\n");
    {
        /* Fades 0 -> 100 over 30 frames. draw_rect multiplies opacity into an
         * 8-bit alpha expecting 0-1; an interpolated 50 written raw would be
         * (uint8_t)(50 * 255) = 142, a wrap-around, not half brightness. */
        const char *json =
            "{\"v\":\"5.7.0\",\"fr\":30,\"ip\":0,\"op\":30,\"w\":100,\"h\":100,"
            "\"layers\":[{\"ty\":0,\"nm\":\"fade\",\"ks\":{"
              "\"o\":{\"a\":1,\"k\":["
                 "{\"t\":0,\"s\":[0]},"
                 "{\"t\":30,\"s\":[100]}]},"
              "\"p\":{\"a\":0,\"k\":[50,50]},"
              "\"s\":{\"a\":0,\"k\":[100,100]}},\"shapes\":[]}]}";
        void *lf = wb_lottie_create();
        wb_lottie_load_json(lf, json, (int)strlen(json));

        double means[3]; int fi[3] = { 0, 15, 30 };
        for (int i = 0; i < 3; i++) {
            memset(rgba, 0, sizeof rgba);
            wb_lottie_render_frame(lf, rgba, W, H, (float)fi[i] / 30.0f);
            double m = 0; for (int k = 0; k < W*H; k++) m += rgba[k*4+3];
            means[i] = m / (W*H);
            printf("     frame %2d -> mean alpha %6.1f\n", fi[i], means[i]);
        }
        CHECK(means[0] < 5.0,  "an animated opacity of 0 renders transparent");
        CHECK(means[1] > 100.0 && means[1] < 160.0,
              "at the midpoint an opacity of 50 renders at about half alpha");
        CHECK(means[2] > 240.0, "an animated opacity of 100 renders opaque");
        CHECK(means[0] < means[1] && means[1] < means[2],
              "the fade is monotonic");
        wb_lottie_destroy(lf);
    }

    /* ---- 9. a keyframe with no value is skipped, not zeroed -------------- */
    printf("\n  -- a trailing keyframe with no \"s\" is skipped --\n");
    {
        /* Bodymovin frequently emits a final keyframe carrying only the time.
         * Recording it as a value of 0 would drag the last third of the slide
         * down to the corner. */
        const char *json =
            "{\"v\":\"5.7.0\",\"fr\":30,\"ip\":0,\"op\":30,\"w\":100,\"h\":100,"
            "\"layers\":[{\"ty\":0,\"nm\":\"m\",\"ks\":{"
              "\"o\":{\"a\":0,\"k\":100},"
              "\"p\":{\"a\":1,\"k\":["
                 "{\"t\":0,\"s\":[20,50]},"
                 "{\"t\":20,\"s\":[60,50]},"
                 "{\"t\":30}]},"
              "\"s\":{\"a\":0,\"k\":[20,20]}},\"shapes\":[]}]}";
        void *lk = wb_lottie_create();
        wb_lottie_load_json(lk, json, (int)strlen(json));
        memset(rgba, 0, sizeof rgba);
        wb_lottie_render_frame(lk, rgba, W, H, 0.966f);   /* frame 29 */
        st = frame_stats(rgba, W, H);
        printf("     frame 29 (last keyframe has no s) -> centroid x %.1f (predicts 60.0)\n",
               st.cx);
        CHECK(fabs(st.cx - 60.0) <= 0.5,
              "the curve holds the previous value instead of collapsing to 0");
        wb_lottie_destroy(lk);
    }

    /* ---- 10. a hold keyframe steps instead of interpolating -------------- */
    printf("\n  -- \"h\":1 holds its value --\n");
    {
        /* With linear interpolation a 0->100 fade over 30 frames reaches ~50 at
         * frame 15. A hold keyframe keeps the first value until the NEXT
         * keyframe, so frame 15 must still be fully transparent. */
        const char *json =
            "{\"v\":\"5.7.0\",\"fr\":30,\"ip\":0,\"op\":30,\"w\":100,\"h\":100,"
            "\"layers\":[{\"ty\":0,\"nm\":\"h\",\"ks\":{"
              "\"o\":{\"a\":1,\"k\":["
                 "{\"t\":0,\"s\":[0],\"h\":1},"
                 "{\"t\":20,\"s\":[100]}]},"
              "\"p\":{\"a\":0,\"k\":[50,50]},"
              "\"s\":{\"a\":0,\"k\":[100,100]}},\"shapes\":[]}]}";
        void *lhd = wb_lottie_create();
        wb_lottie_load_json(lhd, json, (int)strlen(json));
        memset(rgba, 0, sizeof rgba);
        wb_lottie_render_frame(lhd, rgba, W, H, 15.0f/30.0f);
        double m = 0; for (int k = 0; k < W*H; k++) m += rgba[k*4+3];
        m /= (W*H);
        printf("     hold keyframe, frame 15 -> mean alpha %.1f (linear would be ~127)\n", m);
        CHECK(m < 5.0, "a held keyframe does not interpolate toward the next");
        memset(rgba, 0, sizeof rgba);
        wb_lottie_render_frame(lhd, rgba, W, H, 25.0f/30.0f);
        m = 0; for (int k = 0; k < W*H; k++) m += rgba[k*4+3];
        m /= (W*H);
        printf("     hold keyframe, frame 25 -> mean alpha %.1f\n", m);
        CHECK(m > 240.0, "and reaches the next value after the hold ends");
        wb_lottie_destroy(lhd);
    }

    wb_lottie_destroy(l);
    CHECK(1, "destroy does not crash");

    printf("\n%d checks, %d failures\n", checks, fails);
    return fails > 0 ? 1 : 0;
}
