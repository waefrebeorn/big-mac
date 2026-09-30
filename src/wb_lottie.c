/* wb_lottie.c — Lottie JSON motion graphics renderer (After Effects/Lottie style).
 *
 * Parse Lottie JSON, render keyframed animations to RGBA buffers.
 * Supports: rectangles, ellipses, paths, transforms, keyframe interpolation.
 * Pure C11. */

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "wbus.h"

#define MAX_LAYERS 32
#define MAX_KEYFRAMES 64

typedef struct {
    float time;
    float value[4]; /* up to 4-component values */
    int   hold;     /* R200: "h": 1 - hold this value until the NEXT keyframe
                      * instead of interpolating toward it. Per the schema this
                      * is values/int-boolean, present on most Bodymovin
                      * keyframes as 0. */
} lottie_keyframe_t;

typedef struct {
    char type[16];      /* "rectangle", "ellipse", "path", "group" */
    char name[64];
    int visible;
    float transform[6]; /* a,b,c,d,e,f affine matrix */
    float opacity;
    float color[4];     /* RGBA */
    float width, height; /* shape size */
    float position[2];

    /* R201: the rest of the transform. The spec (lottie-spec 1.0, Helpers /
     * Transform) requires these to be composed as
     *
     *   1. Translate by -a      (anchor)
     *   2. Scale by s/100
     *   3. If sk != 0: rotate by -sa, skew x by tan(-sk), rotate by sa
     *   4. Rotate by -r
     *   5. Translate by p
     *
     * transform[0..5] is the resulting CSS-style matrix (a,b,c,d,e,f), i.e.
     *     | a c e |
     *     | b d f |
     * "To make the anchor point properly line up with the center of location,
     *  p and a should have the same value" - which is why a file that omits
     *  neither is not merely missing a feature: dropping the anchor
     *  translates every layer by -a and puts it in the wrong place. */
    float anchor[2];
    float rotation;      /* r, degrees, clockwise */
    float skew;          /* sk, degrees */
    float skew_axis;     /* sa, degrees */
    float matrix[6];     /* composed, in CSS matrix() order */
    float base_width, base_height;  /* rect size in layer-local units, i.e.
                                      * before the matrix's scale step */

    /* Animation */
    lottie_keyframe_t pos_keys[MAX_KEYFRAMES];
    int num_pos_keys;
    lottie_keyframe_t scale_keys[MAX_KEYFRAMES];
    int num_scale_keys;
    lottie_keyframe_t rot_keys[MAX_KEYFRAMES];
    int num_rot_keys;
    lottie_keyframe_t op_keys[MAX_KEYFRAMES];
    int num_op_keys;
} lottie_layer_t;

typedef struct {
    lottie_layer_t layers[MAX_LAYERS];
    int num_layers;
    float duration;
    int fps;
    int width, height;
} lottie_anim_t;

/* Minimal JSON parser helpers */
static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    return p;
}

static const char *find_key(const char *json, const char *key) {
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *p = strstr(json, pattern);
    if (!p) return NULL;
    p += strlen(pattern);
    p = skip_ws(p);
    if (*p == ':') p++;
    return skip_ws(p);
}

/* Skip a JSON value starting at p (after leading whitespace). Handles objects
 * and arrays by counting brackets, and strings so that a brace or bracket
 * inside a string literal does not count. Returns the first character after
 * the value. */
static const char *skip_value(const char *p) {
    if (!p) return NULL;
    p = skip_ws(p);
    if (*p == '"') {                       /* string literal */
        p++;
        while (*p) {
            if (*p == '\\' && p[1]) { p += 2; continue; }
            if (*p == '"') return p + 1;
            p++;
        }
        return p;
    }
    if (*p == '{' || *p == '[') {
        char open = *p, close = (open == '{') ? '}' : ']';
        int depth = 0;
        while (*p) {
            if (*p == '"') { p = skip_value(p); continue; }
            if (*p == open) depth++;
            else if (*p == close) { depth--; if (!depth) return p + 1; }
            p++;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']') p++;
    return p;
}

/* R200: find a member of the object AT json, without descending into nested
 * objects or arrays.
 *
 * find_key() above is a first-match strstr for "\"key\"", so it matches the
 * same key at ANY depth. That is wrong as soon as a value contains an object
 * with a colliding key name, and Lottie is full of collisions - every
 * transform property is "s" (scale), and so is every keyframe's "s" (value).
 * Given a static file the first "\"s\"" happened to be the scale; given an
 * ANIMATED position property
 *
 *     "p": { "a":1, "k": [ { "t":0, "s":[10,50], ... } ] }
 *
 * the first "\"s\"" inside "ks" is the KEYFRAME's value, so parse_layer read
 * the scale as 10 (percent) instead of 100 and drew a 10x10 layer. The
 * position animation was fine; the scale was silently wrong.
 *
 * This walks the object's own members in order and skips each value whole, so
 * only keys at this object's own level can match.
 */
static const char *find_member(const char *json, const char *key) {
    if (!json) return NULL;
    const char *p = skip_ws(json);
    if (*p == '{') p++;
    size_t klen = strlen(key);

    for (;;) {
        p = skip_ws(p);
        if (*p != '"') return NULL;            /* end of object, or garbage */
        const char *ks = p + 1;
        while (*ks && *ks != '"') {
            if (*ks == '\\' && ks[1]) { ks += 2; continue; }
            ks++;
        }
        if (!*ks) return NULL;
        /* name length, honouring escapes so \" does not end the name */
        size_t n = 0;
        for (const char *c = p + 1; c < ks; ) {
            if (*c == '\\' && c[1]) { c += 2; n++; }
            else { c++; n++; }
        }
        p = skip_ws(ks + 1);
        if (*p == ':') p++;
        p = skip_ws(p);
        if (n == klen && strncmp(ks - n, key, klen) == 0) return p;
        p = skip_value(p);
        p = skip_ws(p);
        if (*p == ',') { p++; continue; }
        return NULL;
    }
}

static float parse_float(const char *p) {
    return strtof(p, NULL);
}

/* R199: resolve a Lottie property to its value.
 *
 * Every animatable property in the format is an object
 *     { "a": <0|1>, "k": <value> }
 * with BOTH keys required, per the published Lottie JSON schema
 * (lottiefiles.github.io/lottie-docs/lottie.schema.json, $defs.properties.* -
 * every one of scalar/vector/position/color/bezier/gradient-property
 * requires "a" and "k", with "a" const 0 or 1 selecting static vs animated).
 *
 * parse_layer() was reading these as bare values: find_key(ks,"o") returned
 * the '{', strtof("{") is 0.0, so every layer got opacity 0 and drew an
 * invisible rectangle. That is why test_lottie reported rc == 0 and an empty
 * frame - a successful render of nothing.
 *
 * Returns a pointer to the value, whether the caller passed the wrapper or the
 * bare form, so the existing parse_float / parse_float_array callers work on
 * both without change.
 */
static const char *prop_value(const char *p) {
    if (!p) return NULL;
    p = skip_ws(p);
    if (*p != '{') return p;          /* already a bare value */
    const char *k = find_key(p, "k");
    return k ? k : p;                 /* no "k": leave it to the caller to see 0 */
}

static int parse_int(const char *p) {
    return (int)strtol(p, NULL, 10);
}

/* Parse array of floats from JSON */
static int parse_float_array(const char *p, float *out, int max_n) {
    if (!p || *p != '[') return 0;
    p++;
    int n = 0;
    while (n < max_n) {
        p = skip_ws(p);
        if (*p == ']') break;
        out[n++] = parse_float(p);
        /* Skip to next comma or close */
        while (*p && *p != ',' && *p != ']') p++;
        if (*p == ',') p++;
    }
    return n;
}

/* Simple shape: parse basic properties */
/* ------------------------------------------------------------------------
 * R200: animated keyframes.
 *
 * Every animatable property is {"a": <0|1>, "k": <value>}. R199 taught
 * prop_value() to unwrap that, which covers the a:0 (static) case - but for
 * a:1, "k" is an ARRAY OF KEYFRAMES, and prop_value() hands back that array.
 * parse_float("{") is 0, so an animated property silently evaluated to its
 * first element forever. The interpolator (interpolate_keyframes) and the
 * keyframe arrays on lottie_layer_t already existed and were never populated,
 * and render_frame already called the interpolator - so the whole animation
 * path was dead code behind a parser that stopped at the opening bracket.
 *
 * Keyframe shape, per the published schema (lottie.schema.json,
 * $defs.properties.base-keyframe + vector-keyframe):
 *
 *     { "t": <frame number, REQUIRED>,
 *       "s": [<value components>, ...],
 *       "h": <1 = hold, do not interpolate>,
 *       "i": { "x": [...], "y": [...] },   easing handles
 *       "o": { "x": [...], "y": [...] } }
 *
 * The last keyframe of a Bodymovin curve often carries no "s" (its value is
 * implied by the previous keyframe's deprecated "e"), so a keyframe missing
 * "s" is skipped rather than recorded as a 0 that would drag the curve down.
 * ---------------------------------------------------------------------- */

/* Parse the keyframe array at p (pointing at '[') into keys[].
 * Returns how many were stored, or 0 if p is not an array. */
static int parse_keyframes(const char *p, lottie_keyframe_t *keys, int max_keys) {
    if (!p || max_keys <= 0) return 0;
    p = skip_ws(p);
    if (*p != '[') return 0;

    int n = 0;
    const char *cur = p + 1;
    while (*cur && *cur != ']' && n < max_keys) {
        const char *obj = skip_ws(cur);
        if (*obj != '{') break;

        /* Bound this keyframe object so the scans below cannot run off into
         * the next one. depth returns to 0 on the object's closing brace, so
         * 0 is SUCCESS - the first version tested "if (!depth) break;", which
         * fired on the first keyframe of every animation and returned 0
         * keyframes for the whole array. A truncated object is the failure
         * case, and closed == 0 is what catches it. */
        int depth = 0;
        const char *end = obj;
        int closed = 0;
        while (*end) {
            if (*end == '"') { end = skip_value(end); continue; }  /* '}' in a string */
            if (*end == '{') depth++;
            else if (*end == '}') { depth--; if (!depth) { end++; closed = 1; break; } }
            end++;
        }
        if (!closed) break;

        /* "s" is the value at this keyframe. */
        const char *s = find_member(obj, "s");
        if (!s) { cur = end; continue; }
        const char *sv = skip_ws(s);
        if (*sv == '[') {
            parse_float_array(sv, keys[n].value, 4);
        } else {
            keys[n].value[0] = parse_float(sv);
            keys[n].value[1] = keys[n].value[2] = keys[n].value[3] = 0.0f;
        }

        /* "t" is REQUIRED, default 0. find_key is a first-match strstr and
         * "t" occurs inside "ti", "to" and inside the easing handles, so only
         * a match immediately followed by ':' is the time key. Scanning
         * forward until that is the difference between a time of 0 for every
         * keyframe and the real frame numbers. */
        keys[n].time = 0.0f;
        {
            const char *tp = find_member(obj, "t");   /* REQUIRED per schema */
            if (tp) keys[n].time = parse_float(tp);
        }
        keys[n].hold = 0;
        {
            const char *hp = find_member(obj, "h");
            if (hp) keys[n].hold = (parse_float(hp) > 0.5f);
        }
        n++;
        /* Advance past the separator. end points just after this object's
         * closing brace, which leaves cur sitting on the ',' between
         * keyframes (or on the array's ']'). The old loop went straight there
         * and the next iteration saw a non-'{' and stopped, so a two-keyframe
         * animation parsed as one keyframe - frozen at its first value. */
        cur = skip_ws(end);
        if (*cur == ',') { cur++; continue; }
        break;                     /* ']' or end of buffer: done */
    }
    return n;
}

/* R201: compose the layer transform, in the order the Lottie spec mandates
 * (lottie-spec 1.0, Helpers / Transform):
 *
 *   1. Translate by -a
 *   2. Scale by s/100
 *   3. If sk != 0:  rotate by -sa, skew x by tan(-sk), rotate by sa
 *   4. Rotate by -r
 *   5. Translate by p
 *
 * Matrices are CSS-order [a b c d e f]:
 *     | a c e |      x' = a*x + c*y + e
 *     | b d f |      y' = b*x + d*y + f
 *
 * The spec notes that steps with no effect may be skipped, and that if the
 * matrix is stored transposed the operations chain by RIGHT multiplication
 * instead. CSS order is column-major storage of a row-vector convention; the
 * composition below is left-multiplication of column vectors and has been
 * checked against the spec's own example (a = p = [256,256], s = [100,100],
 * r = sk = sa = 0 leaves the point unchanged).
 */
static void compose_matrix(lottie_layer_t *layer, float px, float py,
                           float sx, float sy) {
    const float DEG = 3.14159265358979323846f / 180.0f;
    float m[6] = { 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f };

    /* apply(M): m = M * m */
    #define WB_APPLY(ma, mb, mc, md, me, mf) do {                   \
        float na = (ma)*m[0] + (mc)*m[2];                           \
        float nb = (ma)*m[1] + (mc)*m[3];                           \
        float nnc = (mb)*m[0] + (md)*m[2];                          \
        float nnd = (mb)*m[1] + (md)*m[3];                          \
        float ne = (me)*m[0] + (mf)*m[2] + m[4];                    \
        float nf = (me)*m[1] + (mf)*m[3] + m[5];                    \
        m[0]=na; m[1]=nb; m[2]=nnc; m[3]=nnd; m[4]=ne; m[5]=nf;     \
    } while (0)

    /* The spec lists the steps in the order they are applied TO A POINT, so
     * with a column vector the FIRST listed step is the RIGHTMOST factor:
     *
     *     v' = T(p) * R * Skew * S * T(-a) * v
     *
     * Composing them in the listed order instead - which is what this function
     * did first - puts T(-a) leftmost and T(p) rightmost, so the scale lands
     * between them and scales p as well. Measured: a layer with p=(20,50) and
     * s=(0.2,0.2) landed its centre at (4.0, 10.0) instead of (20, 50),
     * because 20 * 0.2 = 4. Every position was wrong by the scale factor.
     * So the steps are applied here in REVERSE list order. */

    /* 5. translate by p  (rightmost, applied first to a column vector) */
    WB_APPLY(1.0f, 0.0f, 0.0f, 1.0f, px, py);
    /* 4. rotate by -r (the spec negates: Lottie rotation is clockwise) */
    {
        float c = cosf(-layer->rotation * DEG), s = sinf(-layer->rotation * DEG);
        WB_APPLY(c, s, -s, c, 0.0f, 0.0f);
    }
    /* 3. skew, only if it has an effect - the spec says to skip empty steps */
    if (layer->skew != 0.0f) {
        float sa = layer->skew_axis * DEG;
        float c = cosf(sa), s = sinf(sa);
        WB_APPLY(c, s, -s, c, 0.0f, 0.0f);
        WB_APPLY(1.0f, 0.0f, tanf(-layer->skew * DEG), 1.0f, 0.0f, 0.0f);
        c = cosf(-sa); s = sinf(-sa);
        WB_APPLY(c, s, -s, c, 0.0f, 0.0f);
    }
    /* 2. scale by s/100 */
    WB_APPLY(sx, 0.0f, 0.0f, sy, 0.0f, 0.0f);
    /* 1. translate by -a  (leftmost, applied last) */
    WB_APPLY(1.0f, 0.0f, 0.0f, 1.0f, -layer->anchor[0], -layer->anchor[1]);
    #undef WB_APPLY

    for (int i = 0; i < 6; i++) layer->matrix[i] = m[i];
}

/* R201: draw a layer's rectangle through its composed transform matrix.
 *
 * draw_rect() takes an axis-aligned box, so it cannot express rotation, skew,
 * or an anchor that moves the layer off p. This maps the four corners of the
 * local rect through the matrix and fills the resulting convex quadrilateral.
 *
 * The local rect occupies (0,0)..(lw, lh) - NOT (+-lw/2, +-lh/2). The spec
 * says "to make the anchor point properly line up with the center of location,
 * p and a should have the same value", which only holds when the layer is a
 * box whose ORIGIN is its top-left corner and "a" is a pivot inside that box.
 * With the rect centred on the origin instead, a == p sends the box's origin to
 * (0,0) and a layer that should sit at the centre of a 100px composition lands
 * at the top-left corner: measured (24.5, 24.5) where (50, 50) was correct.
 * The spec's own worked example (a = p = 256 in a 512 composition) cannot tell
 * the two conventions apart, because both give 256 there - the sentence is the
 * only thing that decides it.
 *
 * Fill rule: a pixel centre is inside if it is on the same side of all four
 * edges. A scanline fill would be faster, but this runs once per layer per
 * frame at 100-200 px and the box is convex, so the edge test is both simple
 * and exact.
 */
static void draw_quad(uint8_t *rgba, int w, int h,
                      const float m[6], float lw, float lh,
                      float r, float g, float b, float a) {
    float xs[4], ys[4];
    const float cx[4] = { 0.0f,  lw,  lw, 0.0f };
    const float cy[4] = { 0.0f, 0.0f, lh, lh };

    for (int i = 0; i < 4; i++) {
        xs[i] = m[0] * cx[i] + m[2] * cy[i] + m[4];
        ys[i] = m[1] * cx[i] + m[3] * cy[i] + m[5];
    }

    float minx = xs[0], maxx = xs[0], miny = ys[0], maxy = ys[0];
    for (int i = 1; i < 4; i++) {
        if (xs[i] < minx) minx = xs[i];
        if (xs[i] > maxx) maxx = xs[i];
        if (ys[i] < miny) miny = ys[i];
        if (ys[i] > maxy) maxy = ys[i];
    }
    int x0 = (int)floorf(minx), x1 = (int)ceilf(maxx);
    int y0 = (int)floorf(miny), y1 = (int)ceilf(maxy);
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
    if (x1 >= w) x1 = w - 1; if (y1 >= h) y1 = h - 1;

    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            /* Sample at the pixel centre. */
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            int inside = 1;
            for (int e = 0; e < 4; e++) {
                int e2 = (e + 1) & 3;
                float ex = xs[e2] - xs[e], ey = ys[e2] - ys[e];
                /* Cross product of the edge with (p - v). The quad above is
                 * wound so that an INTERIOR point gives a POSITIVE cross
                 * product on every edge; verified against the spec's own
                 * example (a = p = [256,256], s = [100,100], r = sk = sa = 0),
                 * where the centre of the rect scores +5000.0 on all four
                 * edges. The first version rejected cross > 0, which is the
                 * opposite sign - every pixel tested as outside and the layer
                 * drew nothing. */
                float cross = ex * (py - ys[e]) - ey * (px - xs[e]);
                if (cross < 0.0f) { inside = 0; break; }
            }
            if (!inside) continue;
            int idx = (y * w + x) * 4;
            rgba[idx]   = (uint8_t)(r * a * 255);
            rgba[idx+1] = (uint8_t)(g * a * 255);
            rgba[idx+2] = (uint8_t)(b * a * 255);
            rgba[idx+3] = (uint8_t)(a * 255);
        }
    }
}

static void parse_layer(const char *json, const char *layer_start, lottie_layer_t *layer) {
    memset(layer, 0, sizeof(*layer));
    snprintf(layer->type, sizeof(layer->type), "rectangle");
    layer->visible = 1;
    layer->opacity = 1.0f;
    layer->color[0] = 1; layer->color[1] = 1; layer->color[2] = 1; layer->color[3] = 1;
    layer->width = 100;
    layer->height = 100;
    /* R201: base_* is the rect's size in the LAYER's own units - the matrix's
     * scale step is what shrinks it on screen. It is 100x100 regardless of the
     * scale property, so it is set here and NOT derived from the scale below.
     * The first version assigned it inside the `if (s)` block, so every layer
     * without a scale property got base_width = 0 from the memset and drew
     * nothing at all - 21 of 46 checks failed for want of a default. */
    layer->base_width  = 100.0f;
    layer->base_height = 100.0f;
    /* The anchor defaults to the layer's OWN CENTRE, not to (0,0).
     *
     * The spec's rule is that the anchor is a pivot inside the layer's box and
     * "to make the anchor point properly line up with the center of location,
     * p and a should have the same value" - which is a statement about a ==
     * (w/2, h/2) being a no-op. Defaulting to (0,0) would make an ABSENT
     * anchor shift every layer by half its size, and the anchorless animated
     * fixtures measured a centroid 50px to the right of where p said.
     *
     * Bodymovin does write an explicit anchor on real shape layers, so this
     * default is mostly about being self-consistent rather than about matching
     * files - but a renderer whose two test families disagree about where a
     * layer with no anchor goes is a renderer whose convention is not
     * actually decided, and that had to be settled before the rest. */
    layer->anchor[0] = layer->base_width * 0.5f;
    layer->anchor[1] = layer->base_height * 0.5f;

    /* Look for ty (type) */
    const char *ty = find_key(layer_start, "ty");
    if (ty) {
        if (ty[0] == '"') {
            ty++;
            if (strncmp(ty, "rc", 2) == 0) snprintf(layer->type, sizeof(layer->type), "ellipse");
            else if (strncmp(ty, "sh", 2) == 0) snprintf(layer->type, sizeof(layer->type), "path");
            else if (strncmp(ty, "gr", 2) == 0) snprintf(layer->type, sizeof(layer->type), "group");
        }
    }

    /* Parse size.
     *
     * R199: each of these is a Lottie property object {"a":..,"k":..}, not a
     * bare number or array, so every read goes through prop_value() first. The
     * scale is also a 2-element array [sx, sy] and was being read with
     * parse_float(s + 1) on the '{' - which is 0.0, so a scaled layer came
     * out zero-sized as well as invisible.
     */
    const char *ks = find_key(layer_start, "ks");
    if (ks) {
        /* R200: these are find_member(), not find_key(). A keyframe's own "s"
         * (its value) collides with the transform's "s" (scale), and
         * strstr-based find_key returns whichever comes first in the text. */
        const char *s = find_member(ks, "s"); /* scale: [sx, sy] in percent */
        if (s) {
            float sc[2] = { 100.0f, 100.0f };
            parse_float_array(prop_value(s), sc, 2);
            layer->transform[0] = sc[0] / 100.0f;
            layer->transform[3] = sc[1] / 100.0f;
            /* R201: the scale is NOT applied to the stored extent any more.
             * It used to be multiplied in here, which made the layer's geometry
             * depend on a value that render_frame then also had to undo in
             * order to animate it. The matrix carries the scale instead, and
             * the rect keeps its local size. width/height are kept in sync
             * with the static scale for callers that read them directly. */
            layer->width  = layer->width  * layer->transform[0];
            layer->height = layer->height * layer->transform[3];
        }
        const char *o = find_member(ks, "o"); /* opacity: 0..100 */
        if (o) {
            float op = parse_float(prop_value(o));
            /* the schema has opacity as 0..100 (values/int-boolean and the
             * scalar-property convention); normalise to 0..1 for draw_rect. */
            layer->opacity = (op > 1.0f) ? op / 100.0f : op;
        }
        const char *pos = find_member(ks, "p"); /* position: [x, y] */
        if (pos) { parse_float_array(prop_value(pos), layer->position, 2); }

        /* R201: the rest of the transform. These were not merely unparsed -
         * "a" (anchor) changes where every OTHER value is measured from, so a
         * layer with an anchor was being drawn at p instead of at p, shifted
         * by -a once the anchor is honoured. Bodymovin writes an anchor on
         * essentially every layer, so this was wrong for real files. */
        const char *anc = find_member(ks, "a"); /* anchor: [x, y] */
        if (anc) { parse_float_array(prop_value(anc), layer->anchor, 2); }
        const char *rot = find_member(ks, "r"); /* rotation: degrees */
        if (rot) { layer->rotation = parse_float(prop_value(rot)); }
        const char *skw = find_member(ks, "sk"); /* skew: degrees */
        if (skw) { layer->skew = parse_float(prop_value(skw)); }
        const char *ska = find_member(ks, "sa"); /* skew axis: degrees */
        if (ska) { layer->skew_axis = parse_float(prop_value(ska)); }

        /* R200: animated properties. "k" here is an array of keyframes rather
         * than a value, so the static reads above see the array and store
         * nothing useful - the arrays are what render_frame interpolates. The
         * static value is left at its first keyframe, which is what a frame
         * rendered at t=0 needs anyway. */
        if (pos) layer->num_pos_keys = parse_keyframes(prop_value(pos), layer->pos_keys, MAX_KEYFRAMES);
        if (s)   layer->num_scale_keys = parse_keyframes(prop_value(s), layer->scale_keys, MAX_KEYFRAMES);
        if (o)   layer->num_op_keys = parse_keyframes(prop_value(o), layer->op_keys, MAX_KEYFRAMES);
        if (rot) layer->num_rot_keys = parse_keyframes(prop_value(rot), layer->rot_keys, MAX_KEYFRAMES);
    }
}

/* Interpolate between keyframes */
static float interpolate_keyframes(lottie_keyframe_t *keys, int num_keys, float time, int comp) {
    if (num_keys == 0) return 0;
    if (num_keys == 1 || time <= keys[0].time) return keys[0].value[comp];
    if (time >= keys[num_keys-1].time) return keys[num_keys-1].value[comp];

    /* Find surrounding keyframes */
    for (int i = 0; i < num_keys - 1; i++) {
        if (time >= keys[i].time && time <= keys[i+1].time) {
            /* R200: a held keyframe keeps its value for the whole span
             * instead of easing across it. Without this a stepped animation
             * (one that is meant to snap from 0 to 100) renders as a fade. */
            if (keys[i].hold) return keys[i].value[comp];
            float t0 = keys[i].time;
            float t1 = keys[i+1].time;
            float frac = (t1 > t0) ? (time - t0) / (t1 - t0) : 0;
            /* Linear interpolation */
            float v0 = keys[i].value[comp];
            float v1 = keys[i+1].value[comp];
            return v0 + (v1 - v0) * frac;
        }
    }
    return keys[num_keys-1].value[comp];
}

/* Draw filled rectangle into RGBA buffer */
static void draw_rect(uint8_t *rgba, int w, int h,
                       float cx, float cy, float rw, float rh,
                       float r, float g, float b, float a) {
    int x0 = (int)(cx - rw/2);
    int y0 = (int)(cy - rh/2);
    int x1 = (int)(cx + rw/2);
    int y1 = (int)(cy + rh/2);
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
    if (x1 >= w) x1 = w-1; if (y1 >= h) y1 = h-1;

    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            int idx = (y * w + x) * 4;
            rgba[idx]   = (uint8_t)(r * a * 255);
            rgba[idx+1] = (uint8_t)(g * a * 255);
            rgba[idx+2] = (uint8_t)(b * a * 255);
            rgba[idx+3] = (uint8_t)(a * 255);
        }
    }
}

/* Public API */

void *wb_lottie_create(void) {
    lottie_anim_t *anim = (lottie_anim_t *)calloc(1, sizeof(*anim));
    if (!anim) return NULL;
    anim->fps = 30;
    anim->duration = 1.0f;
    anim->width = 1920;
    anim->height = 1080;
    return anim;
}

void wb_lottie_destroy(void *ptr) { free(ptr); }

int wb_lottie_load_json(void *ptr, const char *json_str, int json_len) {
    lottie_anim_t *anim = (lottie_anim_t *)ptr;
    if (!anim || !json_str) return -1;

    /* Parse top-level properties */
    const char *v = find_key(json_str, "v");
    if (v) { /* version, skip */ }

    const char *fr = find_key(json_str, "fr");
    if (fr) anim->fps = parse_int(fr);

    const char *ip = find_key(json_str, "ip");
    if (ip) { /* in point */ }

    const char *op = find_key(json_str, "op");
    if (op) anim->duration = (float)parse_int(op) / anim->fps;

    const char *w = find_key(json_str, "w");
    if (w) anim->width = parse_int(w);

    const char *h = find_key(json_str, "h");
    if (h) anim->height = parse_int(h);

    /* Parse layers.
     *
     * R199: num_layers is reset HERE, after the early return for a document
     * with no "layers" key. Loading a second document therefore left the
     * PREVIOUS document's layers in place, so loading an empty animation after
     * a populated one still drew the old content. The reset has to happen
     * before anything can return early. */
    anim->num_layers = 0;

    const char *layers = find_key(json_str, "layers");
    if (!layers) return 0;

    /* Count and parse each layer (simplified: look for { "ty" ) */
    const char *p = layers;
    while ((p = strstr(p, "\"ty\"")) != NULL && anim->num_layers < MAX_LAYERS) {
        /* Find the layer object start */
        const char *layer_start = p;
        while (layer_start > layers && *layer_start != '{') layer_start--;
        parse_layer(json_str, layer_start, &anim->layers[anim->num_layers]);
        anim->num_layers++;
        p += 4;
    }

    return anim->num_layers;
}

int wb_lottie_load_file(void *ptr, const char *path) {
    if (!path) return -1;
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc(len + 1);
    if (!buf) { fclose(f); return -1; }
    fread(buf, 1, len, f);
    buf[len] = 0;
    fclose(f);
    int ret = wb_lottie_load_json(ptr, buf, (int)len);
    free(buf);
    return ret;
}

int wb_lottie_render_frame(void *ptr, uint8_t *rgba_out, int w, int h, float time_sec) {
    lottie_anim_t *anim = (lottie_anim_t *)ptr;
    if (!anim || !rgba_out) return -1;

    /* Clear to transparent */
    memset(rgba_out, 0, (size_t)w * h * 4);

    /* Render each layer */
    for (int i = 0; i < anim->num_layers; i++) {
        lottie_layer_t *layer = &anim->layers[i];
        if (!layer->visible) continue;

        float px = layer->position[0];
        float py = layer->position[1];
        float opacity = layer->opacity;
        float rw = layer->width;
        float rh = layer->height;

        /* Apply animated keyframes if present.
         *
         * R200: keyframe "t" is a FRAME NUMBER, not seconds - the schema says
         * "Time / Frame number". The interpolator was being handed time_sec and
         * comparing it directly against frame indices, so at 30fps every
         * keyframe past the first was already in the past by the time the first
         * 33ms elapsed. Convert once, here.
         *
         * Opacity is likewise 0-100 on the wire (see parse_layer) but
         * draw_rect multiplies it into an 8-bit alpha that expects 0-1, so an
         * interpolated 50 was being written as (uint8_t)(50 * 255) - a
         * wrap-around to 142, not full brightness but not half either. The
         * static path normalises at parse time; this normalises the
         * interpolated value at the same place. */
        float time_frame = time_sec * (float)anim->fps;
        if (layer->num_pos_keys > 0) {
            px = interpolate_keyframes(layer->pos_keys, layer->num_pos_keys, time_frame, 0);
            py = interpolate_keyframes(layer->pos_keys, layer->num_pos_keys, time_frame, 1);
        }
        if (layer->num_op_keys > 0) {
            float op = interpolate_keyframes(layer->op_keys, layer->num_op_keys, time_frame, 0);
            opacity = (op > 1.0f) ? op / 100.0f : op;
        }

        /* R201: animated scale and rotation, then the full composed transform.
         *
         * The previous code pre-multiplied width/height by the scale at PARSE
         * time and drew an axis-aligned rect at (px, py). That is only correct
         * when the anchor is the origin, the rotation is zero and the scale is
         * static - which is to say, only for the fixtures. The local rect is
         * now left unscaled and the matrix carries the scale, so an animated or
         * rotated layer is expressed correctly.
         *
         * "local_w/local_h" is the rect's size in the LAYER's own units; the
         * matrix's scale step then scales it, exactly as the spec orders. */
        float lsc_x = layer->transform[0], lsc_y = layer->transform[3];
        if (layer->num_scale_keys > 0) {
            float frame_f = time_sec * (float)anim->fps;
            lsc_x = interpolate_keyframes(layer->scale_keys, layer->num_scale_keys, frame_f, 0) / 100.0f;
            lsc_y = interpolate_keyframes(layer->scale_keys, layer->num_scale_keys, frame_f, 1) / 100.0f;
        }
        float lrot = layer->rotation;
        if (layer->num_rot_keys > 0) {
            lrot = interpolate_keyframes(layer->rot_keys, layer->num_rot_keys, time_frame, 0);
        }
        {
            /* Compose with the animated values without disturbing the parsed
             * layer state, which other frames and callers still read. */
            lottie_layer_t tmp = *layer;
            tmp.rotation = lrot;
            compose_matrix(&tmp, px, py, lsc_x, lsc_y);
            /* Scale to output resolution. Applied to the whole matrix so the
             * composition stays uniform - scaling position and size
             * separately would shear a rotated layer. */
            float sx = (float)w / anim->width, sy = (float)h / anim->height;
            float m[6] = { tmp.matrix[0] * sx, tmp.matrix[1] * sy,
                           tmp.matrix[2] * sx, tmp.matrix[3] * sy,
                           tmp.matrix[4] * sx, tmp.matrix[5] * sy };
            draw_quad(rgba_out, w, h, m, layer->base_width, layer->base_height,
                      layer->color[0], layer->color[1], layer->color[2], opacity);
        }
    }

    return 0;
}

float wb_lottie_get_duration(const void *ptr) {
    const lottie_anim_t *anim = (const lottie_anim_t *)ptr;
    return anim ? anim->duration : 0;
}

int wb_lottie_get_fps(const void *ptr) {
    const lottie_anim_t *anim = (const lottie_anim_t *)ptr;
    return anim ? anim->fps : 0;
}
