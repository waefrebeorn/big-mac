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

    wb_lottie_destroy(l);
    CHECK(1, "destroy does not crash");

    printf("\n%d checks, %d failures\n", checks, fails);
    return fails > 0 ? 1 : 0;
}
