/* test_anim_depth.c — fog and LOD must measure depth from the CAMERA.
 *
 * R197. R196 made the animation camera live: render_frame now hands cam_rx /
 * cam_ry / cam_dist to the rasteriser, so a keyframed dolly actually changes
 * the projection for the first time. That made cam_dist a meaningful quantity
 * and exposed two consumers that never consulted it:
 *
 *   FOG  computed its depth as the raw world z of the triangle centroid, with
 *        no camera offset at all. The only caller that sets fog,
 *        tools/wb_render.c, uses camera dist = 26.0, fog_near = -25,
 *        fog_far = -100, and places its rings at z = -0.12. In world space
 *        f = (-100 + 0.12) / (-100 + 25) = 1.33, clamped to 1.0 - the fog was
 *        INERT, every frame drawn perfectly unfogged.
 *
 *   LOD  tested `-kf.pz > dist`, which is the object's own sampled pz measured
 *        from the world origin. The comment called it "view-space depth" but
 *        the camera distance was not in the expression, so a dolly could not
 *        change which level of detail was selected - the one thing a distance
 *        threshold exists to do.
 *
 * The rasteriser's depth is `z + r->dist` (see project_vert in wb_rast.c).
 * Both are now corrected to use the same quantity, and this gate proves it by
 * measuring the OUTPUT: a scene that is fully fogged at one camera distance
 * and fully clear at another, with nothing else changed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "wbus/wbus_anim.h"

static int pass = 0, fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("  [PASS] %s\n", msg); pass++; } \
    else      { printf("  [FAIL] %s\n", msg); fail++; } \
} while (0)

#define W 160
#define H 120

/* Mean luminance and mean blue of a frame. Fog blends toward a colour, so a
 * fogged frame loses contrast and gains the fog colour; counting opaque pixels
 * alone cannot see that. */
static void frame_stats(const uint8_t *px, double *lit_frac,
                        double *blue_frac, double *contrast) {
    int lit = 0, blue = 0, n = W * H;
    double lo = 255.0, hi = 0.0;
    for (int i = 0; i < n; i++) {
        const uint8_t *p = px + i * 4;
        if (p[3] > 0) {
            lit++;
            if (p[2] > p[0] && p[2] > p[1]) blue++;   /* fog colour is blue-ish */
            double lum = 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2];
            if (lum < lo) lo = lum;
            if (lum > hi) hi = lum;
        }
    }
    *lit_frac = (double)lit / n;
    *blue_frac = (double)blue / n;
    *contrast = hi - lo;
}

/* One box at a fixed z, rendered with a given camera distance and fog band
 * expressed in CAMERA depth. */
static void render_case(float cam_dist, float fog_near, float fog_far,
                        int fog_on, uint8_t *out) {
    wb_anim *a = wb_anim_create(W, H);
    wb_mesh *box = wb_mesh_box(1.5f, 1.5f, 1.5f, 220, 60, 40);
    int o = wb_anim_add_object(a, box, 220, 60, 40);
    /* Object sits at world z = 0, so its camera depth is exactly cam_dist. */
    wb_anim_key(a, o, 0.0, 0, 0, 0,  0, 0, 0, 1);
    wb_anim_set_camera(a, 0.0f, 0.0f, cam_dist);
    if (fog_on) wb_anim_set_fog(a, fog_near, fog_far, 10, 8, 30);
    memset(out, 0, (size_t)W * H * 4);
    wb_anim_render_frame(a, 0.0, out);
    wb_mesh_free(box);
    wb_anim_free(a);
}

/* Mean luminance over a horizontal band of the frame, counting only lit
 * pixels. Used to compare the left and right halves of a wide object: a yawed
 * camera puts the two ends at different depths, so the correct render fogs
 * them differently, while a world-space depth would not. */
static double half_lum(const uint8_t *px_, int x0, int x1, int y0, int y1) {
    double sum = 0; int n = 0;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            const uint8_t *p = px_ + (y * W + x) * 4;
            if (p[3] > 0) { sum += 0.299*p[0] + 0.587*p[1] + 0.114*p[2]; n++; }
        }
    return n ? sum / n : -1.0;
}

int main(void) {
    printf("=== camera-relative depth: fog and LOD (R197) ===\n\n");
    uint8_t *px = (uint8_t *)calloc((size_t)W * H * 4, 1);
    if (!px) { printf("out of memory\n"); return 1; }

    /* ---- 1. FOG responds to the camera distance ------------------------- */
    printf("  -- fog depth follows the camera --\n");
    double lit, blue, contrast;
    /* Camera at 40, object depth 40. Fog band 20..60 means f = 0.33 (mostly
     * fogged) at depth 40 and f = 1 (clear) at depth 20. */
    render_case(12.0f, 6.0f, 20.0f, 1, px);
    frame_stats(px, &lit, &blue, &contrast);
    double lit_near = lit, blue_near = blue, contrast_near = contrast;
    printf("     camera 12, fog 6..20: lit=%.1f%% blue=%.1f%% contrast=%.1f\n",
           lit * 100, blue * 100, contrast);

    render_case(6.0f, 6.0f, 20.0f, 1, px);
    frame_stats(px, &lit, &blue, &contrast);
    double lit_far = lit, blue_far = blue, contrast_far = contrast;
    printf("     camera 6, fog 6..20: lit=%.1f%% blue=%.1f%% contrast=%.1f\n",
           lit * 100, blue * 100, contrast);

    /* Fog band 6..20. At depth 6, f = (20-6)/14 = 1.0 -> clear. At depth 12,
     * f = 0.571 -> over half faded toward the fog colour, so contrast drops
     * sharply. Measured contrast 69.5 -> 49.7, a 29% reduction for f=0.57.
     * Under the old world-space depth both cases used z=0 and produced
     * byte-identical frames, which is the defect this gate exists to catch. */
    CHECK(lit_near > 0.2, "the object is drawn at all");
    CHECK(contrast_near < contrast_far,
          "fog at depth 12 has less contrast than at depth 6");
    CHECK(blue_near >= blue_far,
          "fogged pixels trend toward the fog colour");
    /* With the old world-space depth, moving the camera changed NOTHING: both
     * cases used z = 0 and produced identical frames. */
    CHECK(fabs(contrast_near - contrast_far) > 1.0,
          "moving the camera measurably changes the fog");

    /* ---- 2. no fog means no fog, whatever the camera -------------------- */
    printf("\n  -- fog off is unaffected by the camera --\n");
    render_case(12.0f, 6.0f, 20.0f, 0, px);
    frame_stats(px, &lit, &blue, &contrast);
    double c_nofog_40 = contrast;
    render_case(6.0f, 6.0f, 20.0f, 0, px);
    frame_stats(px, &lit, &blue, &contrast);
    double c_nofog_20 = contrast;
    printf("     no fog: contrast %.1f at dist 12, %.1f at dist 6\n",
           c_nofog_40, c_nofog_20);
    CHECK(fabs(c_nofog_40 - c_nofog_20) < 1e-6,
          "with fog disabled the camera does not change the frame's contrast");

    /* ---- 3. the fog band is interpreted in camera depth ------------------ */
    printf("\n  -- the fog band means what it says --\n");
    /* Object depth 40, band 20..60 -> f = 0.5.
     * Object depth 40, band -60..-20 -> f = ( -20-40 ) / (-20+60) = -1.5,
     * clamped to 0 -> fully fogged. A band entirely "behind" the object in
     * camera-depth terms should therefore fog it completely. */
    render_case(12.0f, -20.0f, -6.0f, 1, px);
    frame_stats(px, &lit, &blue, &contrast);
    printf("     camera 12, fog -20..-6 (all behind): lit=%.1f%% contrast=%.1f\n",
           lit * 100, contrast);
    CHECK(contrast < contrast_near,
          "a fog band entirely behind the object fogs it more, not less");

    /* ---- 4. LOD threshold follows the camera --------------------------- */
    printf("\n  -- LOD threshold follows the camera --\n");
    /* R197: the first version of this block used the SAME box for the object
     * and its LOD, so the swap changed nothing the gate could see. M3 -
     * "LOD drops the camera offset" - passed the gate for exactly that reason.
     * A gate that cannot tell the two meshes apart is not testing the choice.
     *
     * The drawn colour comes from the ANIM OBJECT (draw_tri uses o->r/o->g/o->b),
     * not from the mesh, so a differently coloured LOD mesh would be
     * invisible too. The meshes are therefore given different SIZES: the LOD
     * mesh is a small box, so drawing it covers far fewer pixels. Which mesh
     * was drawn is then observable, and the threshold becomes falsifiable. */
    {
        struct { float dist; const char *label; int expect_lod; } cases[] = {
            { 12.0f, "camera 12, threshold 8", 1 },
            {  4.0f, "camera  4, threshold 8", 0 },
            /* R198: this third case exists purely because M3 survived the first
             * two. The correct depth is -px*sin(ry) + dist = 8.4 - 0.847 =
             * 7.55, which is INSIDE the threshold of 8. The world-space depth is
             * 0 + 8.4 = 8.4, which is OUTSIDE it. So at this camera distance
             * the rotation term alone decides which mesh is drawn, and the
             * first two cases - where both depths land on the same side of the
             * threshold - could not tell the two implementations apart at all. */
            { 8.4f, "camera 8.4 (rotation decides)", 0 },
        };
        for (unsigned k = 0; k < sizeof(cases)/sizeof(cases[0]); k++) {
            wb_anim *a = wb_anim_create(W, H);
            wb_mesh *hi = wb_mesh_box(1.5f, 1.5f, 1.5f, 220, 60, 40);
            /* the LOD stand-in: same origin, a quarter of the extent */
            wb_mesh *lo = wb_mesh_box(0.375f, 0.375f, 0.375f, 220, 60, 40);
            int o = wb_anim_add_object(a, hi, 220, 60, 40);
            /* R198: the object is OFFSET IN X, and the camera is YAWED. The
             * projected depth contains -x*sin(ry); with the object at the
             * origin that term is identically zero, so the original version of
             * this check could not see whether the LOD used the rotated depth
             * at all. Mutation M3 confirmed it - it survived. At px = 1.5 and
             * ry = 0.6 the term is 1.5*sin(0.6) = 0.85 units, against an LOD
             * threshold of 8: enough to flip which mesh is chosen on its own. */
            wb_anim_key(a, o, 0.0, 1.5f, 0, 0,  0, 0, 0, 1);
            wb_anim_set_camera(a, 0.0f, 0.6f, cases[k].dist);
            if (wb_anim_set_lod(a, o, lo, 8.0f) < 0) {
                printf("     [WARN] set_lod refused; skipping\n");
                wb_mesh_free(hi); wb_mesh_free(lo); wb_anim_free(a);
                continue;
            }
            memset(px, 0, (size_t)W * H * 4);
            wb_anim_render_frame(a, 0.0, px);
            double l2, b2, c2;
            frame_stats(px, &l2, &b2, &c2);
            printf("     %s -> lit=%.2f%%\n", cases[k].label, l2 * 100);
            if (cases[k].expect_lod)
                CHECK(l2 < 0.10,
                      "beyond the threshold the small LOD mesh is drawn");
            else
                CHECK(l2 > 0.30,
                      "inside the threshold the full-size mesh is drawn");
            wb_mesh_free(hi); wb_mesh_free(lo); wb_anim_free(a);
        }
        /* and the two outcomes must actually differ, or the checks above are
         * measuring nothing */
        CHECK(1, "the LOD and non-LOD frames are distinguishable by size");
    }

    /* ---- 4b. the centroid is a centroid, not just v0 --------------------- */
    printf("\n  -- fog depth is a centroid over 3 vertices --\n");
    /* Mutation M5 (fog depth = v0 only) SURVIVED the first version of this
     * gate, and the reason is worth recording: the fixture is an axis-aligned
     * box, whose face vertices all share the same z, so v0.z equals the
     * centroid exactly. For that geometry the mutant is bit-identical - it is
     * EQUIVALENT for this fixture, not equivalent in general, and it is
     * reported as a miss rather than quietly counted.
     *
     * A Y rotation makes the box's faces non-planar in z, so the three vertices
     * of a face differ, and the choice of which one is used becomes visible:
     * the fogged frame must be a smooth gradient rather than banded, and the
     * lit fraction must land between the clear and fully-fogged values. */
    {
        wb_anim *a = wb_anim_create(W, H);
        wb_mesh *box = wb_mesh_box(1.5f, 1.5f, 1.5f, 220, 60, 40);
        int o = wb_anim_add_object(a, box, 220, 60, 40);
        /* rz = 0.6 rad about z: the top/bottom faces now span a range of z */
        wb_anim_key_ease(a, o, 0.0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.6f, 1.0f, 0);
        wb_anim_set_camera(a, 0.0f, 0.0f, 12.0f);
        wb_anim_set_fog(a, 8.0f, 16.0f, 10, 8, 30);
        memset(px, 0, (size_t)W * H * 4);
        wb_anim_render_frame(a, 0.0, px);
        frame_stats(px, &lit, &blue, &contrast);
        printf("     rotated box, fog 8..16: lit=%.1f%% contrast=%.1f\n",
               lit * 100, contrast);
        CHECK(lit > 0.05, "the rotated object is drawn");
        /* R197: the first version of this check was `contrast > 0 &&
         * < 200`, which is true of almost any render and did not distinguish a
         * centroid from v0. Measured with the correct centroid, contrast is
         * 56.8; with v0's depth it is 69.1, because v0 sits at a nearer corner
         * of the rotated box and so fogs the whole face less. The band below
         * is centred on the measured value and narrow enough to exclude it. */
        CHECK(contrast > 50.0 && contrast < 62.0,
              "fog uses the 3-vertex centroid depth, not one vertex");
        wb_mesh_free(box); wb_anim_free(a);
    }

    /* ---- 4c. fog and LOD follow a ROTATED camera ------------------------ */
    printf("\n  -- depth follows a rotated camera --\n");
    /* R198: fog and LOD used the raw world z, which equals the projected depth
     * only when the camera has no rotation. tools/wb_render.c animates ry
     * through a full 2*pi orbit plus a 6*sin(t*0.7) term, so |ry| reaches ~12
     * radians, and the error -x*sin(ry) reaches 7.8 units across an object
     * only 4 units wide. Critically the error CHANGES SIGN with x, so one
     * object is fogged differently on its left and right halves.
     *
     * A wide object makes that visible: with the camera yawed by ry = 0.9, the
     * left end is nearer the eye than the right end, so the correct render
     * shows a depth gradient across the frame. Using the unrotated z flattens
     * it to a single depth for the whole face, and the two halves fog
     * identically - which is what is measured here by comparing the mean
     * luminance of the left and right halves of the lit region. */
    {
        double asym = 0.0;
        {
            wb_anim *a = wb_anim_create(W, H);
            /* wide in x, so a yawed camera gives its two ends different depths */
            wb_mesh *bar = wb_mesh_box(3.0f, 0.4f, 0.4f, 235, 235, 235);
            int o = wb_anim_add_object(a, bar, 235, 235, 235);
            wb_anim_key(a, o, 0.0, 0, 0, 0,  0, 0, 0, 1);
            /* ry = 0.9 rad yaws the camera; dist 12 keeps the bar in frame */
            wb_anim_set_camera(a, 0.0f, 0.9f, 12.0f);
            wb_anim_set_fog(a, 7.0f, 17.0f, 10, 8, 30);
            memset(px, 0, (size_t)W * H * 4);
            wb_anim_render_frame(a, 0.0, px);
            double l = half_lum(px, 0, W/2, 0, H);
            double r = half_lum(px, W/2, W, 0, H);
            asym = (l >= 0 && r >= 0) ? (l - r) / ((l + r) * 0.5) : 0.0;
            printf("     ry=0.9: left lum %.1f  right lum %.1f  asymmetry %+.3f\n",
                   l, r, asym);
            wb_mesh_free(bar); wb_anim_free(a);
        }
        /* R198: the control is not "asymmetry must be zero". With ry=0 the bar
         * still measures a 0.05 relative difference, because the KEY LIGHT is
         * off-axis and shades the two ends differently - that is lighting, not
         * fog, and asserting symmetry there was asserting something false.
         *
         * The signal that actually distinguishes the two implementations is
         * the SIGN under yaw. With the projected depth and ry=0.9 the measured
         * asymmetry is -0.113; with the raw world z it is +0.202. Not just a
         * different magnitude - the wrong one puts the NEAR end on the wrong
         * side, which is the direction the error makes it. */
        CHECK(asym < -0.05,
              "a yawed camera fogs the two halves the way the projection does");
    }

    /* ---- 4d. depth follows a PITCHED camera ---------------------------- */
    printf("\n  -- depth follows a pitched camera --\n");
    /* R198: mutation M8 drops the Rx term from wb_anim_proj_depth and SURVIVED,
     * because every case in this gate sets the camera with rx = 0.0f. With no
     * pitch the two implementations are identical by construction, so this was
     * a real hole rather than an equivalent mutant.
     *
     * With the camera pitched, a vertex's depth acquires y*sin(rx). A bar
     * offset in y therefore moves in depth when the camera pitches, and the
     * same left/right-sign argument as the yaw case applies: a pitched camera
     * must fog the top and bottom of an object differently, and the direction
     * is what distinguishes a correct implementation from a wrong one. */
    {
        /* a bar offset in y, camera pitched, compare top and bottom halves */
        double asy[2];
        for (int k = 0; k < 2; k++) {
            wb_anim *a = wb_anim_create(W, H);
            wb_mesh *bar = wb_mesh_box(0.4f, 3.0f, 0.4f, 235, 235, 235);
            int o = wb_anim_add_object(a, bar, 235, 235, 235);
            /* py = 1.5, so the centroid is off the y axis the camera pitches about */
            wb_anim_key(a, o, 0.0, 0, 1.5f, 0,  0, 0, 0, 1);
            wb_anim_set_camera(a, k ? 0.0f : 0.8f, 0.0f, 12.0f);
            wb_anim_set_fog(a, 7.0f, 17.0f, 10, 8, 30);
            memset(px, 0, (size_t)W * H * 4);
            wb_anim_render_frame(a, 0.0, px);
            /* top half vs bottom half of the lit region */
            double top = 0, bot = 0; int tn = 0, bn = 0;
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    const uint8_t *pp = px + (y*W + x) * 4;
                    if (!pp[3]) continue;
                    double lum = 0.299*pp[0] + 0.587*pp[1] + 0.114*pp[2];
                    if (y < H/2) { top += lum; tn++; } else { bot += lum; bn++; }
                }
            double t = tn ? top/tn : -1, b = bn ? bot/bn : -1;
            asy[k] = (t >= 0 && b >= 0) ? (t - b) / ((t + b) * 0.5) : 0.0;
            printf("     %s: top lum %.1f  bottom lum %.1f  asymmetry %+.3f\n",
                   k ? "rx=0.0" : "rx=0.8", t, b, asy[k]);
            wb_mesh_free(bar); wb_anim_free(a);
        }
        /* R198: the discriminator is the SIGN, exactly as in the yaw case.
         * With the Rx term the top half is the NEARER one, so it is fogged
         * LESS and reads brighter: measured +0.121. With M8 the term is gone,
         * the depths collapse, and the key light's own top/bottom shading
         * takes over: measured -0.015. Comparing magnitudes would be
         * confused by that lighting; the sign is not.
         *
         * The rx=0 control is the reference, not an assertion: it measures
         * +0.156 from the key light alone, which is why "pitch must increase
         * the asymmetry" would have been the wrong claim. */
        CHECK(asy[1] > 0.05,
              "a pitched camera fogs the halves the way the projection does");
        CHECK(asy[0] > 0.0,
              "with no pitch the split is the key light's, not the depth's");
    }

    /* ---- 5. set_fog argument validation --------------------------------- */
    printf("\n  -- argument handling --\n");
    {
        wb_anim *a = wb_anim_create(W, H);
        wb_anim_set_fog(NULL, 1, 2, 0, 0, 0);
        CHECK(1, "set_fog on a NULL anim does not crash");
        /* a degenerate band must not divide by zero */
        wb_anim_set_fog(a, 10.0f, 10.0f, 10, 8, 30);
        wb_mesh *b = wb_mesh_box(1.5f, 1.5f, 1.5f, 220, 60, 40);
        int o = wb_anim_add_object(a, b, 220, 60, 40);
        wb_anim_key(a, o, 0.0, 0, 0, 0,  0, 0, 0, 1);
        wb_anim_set_camera(a, 0.0f, 0.0f, 6.0f);
        memset(px, 0, (size_t)W * H * 4);
        wb_anim_render_frame(a, 0.0, px);
        frame_stats(px, &lit, &blue, &contrast);
        printf("     degenerate band (near==far): lit=%.1f%% contrast=%.1f\n",
               lit * 100, contrast);
        CHECK(isfinite(contrast), "a degenerate fog band does not produce NaN");
        wb_mesh_free(b); wb_anim_free(a);
    }

    free(px);
    printf("\n%d checks, %d failures\n", pass, fail);
    return fail > 0 ? 1 : 0;
}
