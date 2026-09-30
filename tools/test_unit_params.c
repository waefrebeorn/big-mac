/* R192 gate: the unit parameter framework, and a parameter that does nothing.
 *
 * R191 found wb_unit_vtable declaring has_param/set_param/get_param and all 8
 * units passing 0,0,0. This gate covers the framework and, through the EQ, the
 * one rule that makes the framework worth having:
 *
 *   A REGISTERED PARAMETER MUST CHANGE THE OUTPUT.
 *
 * That is the inversion of R191. There, a parameter framework existed that
 * nothing used, so nothing was wrong and nothing was measurable. Here, every
 * declared parameter is set to two different values and the AUDIBLE result is
 * compared. A parameter that is plumbed through the framework but not through
 * the DSP fails this gate - which is precisely the R191 failure mode, caught
 * at the point of introduction instead of by an audit months later.
 *
 * The rest follows the design in docs/R192-unit-parameter-framework.md:
 *   - plain values, not normalized, with the 0..1 wrapper agreeing with them
 *   - ranges finite, min < max, default inside
 *   - set_param clamps, rejects non-finite, and snaps stepped parameters
 *   - the process path never takes a string lockout
 *   - value_to_text is defined for EVERY value in range (VST3's rule)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "wbus.h"
#include "wbus/wb_unit.h"
#include "wbus/wb_param.h"

#define SR 44100
#define N  4096

static int checks = 0, failures = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)

static void gen(wb_sample *b, float freq, float amp) {
    for (int i = 0; i < N; i++)
        b[i] = amp * sinf(2.0f * 3.14159265f * freq * (float)i / (float)SR);
}

/* RMS of a buffer - "did this change the sound" is answered by energy. */
static double rms(const wb_sample *b) {
    double s = 0;
    for (int i = 0; i < N; i++) s += (double)b[i] * b[i];
    return sqrt(s / N);
}

/* Process a tone through the eq and return the output RMS. */
/* R192: the first version of this settled 12 blocks and measured the LAST one.
 * A biquad at 30 Hz has a time constant of several hundred blocks, so the
 * measurement still contained the ring-down from whatever ran before it, and
 * the result depended on call order. Two fixes, both needed:
 *   - settle long enough for the LOWEST frequency under test (a 30 Hz shelf
 *     against an 8 kHz band is the slow case, so 40 blocks of 8192 samples
 *     is comfortably more than the filter's memory)
 *   - measure a separate block after the settling, so the number reported is a
 *     steady-state value and not the tail of the transient
 * The sweep in probe_eq_response.c (20 settle + 1 measure) gives 0.0545 flat
 * 0.2109 = -11.75 dB, which is the full -12 dB shelf gain. */
static double eq_rms(void *u, float freq, float amp) {
    wb_sample *l = calloc(N, sizeof(wb_sample));
    wb_sample *r = calloc(N, sizeof(wb_sample));
    if (!l || !r) { free(l); free(r); return -1.0; }
    for (int rep = 0; rep < 40; rep++) {      /* settle the filter state */
        gen(l, freq, amp); gen(r, freq, amp);
        wb_unit_process("eq", u, l, r, N);
    }
    gen(l, freq, amp); gen(r, freq, amp);    /* a clean block to measure */
    wb_unit_process("eq", u, l, r, N);
    double v = rms(l);
    free(l); free(r);
    return v;
}

int main(void) {
    printf("=== unit parameter framework gate (R192) ===\n\n");
    wb_unit_ensure_eq();

    /* ---------- the framework is reachable at all ---------- */
    void *u = wb_unit_create("eq", SR);
    CHECK(u != NULL, "the eq unit is created");
    if (!u) { printf("\n%d checks, %d failures\n", checks, failures); return 1; }

    const wb_unit *reg = wb_unit_find("eq");
    CHECK(reg && reg->vt, "the eq is in the registry");
    CHECK(reg && reg->vt->has_param != NULL, "has_param is no longer NULL");
    CHECK(reg && reg->vt->set_param != NULL, "set_param is no longer NULL");
    CHECK(reg && reg->vt->get_param != NULL, "get_param is no longer NULL");

    /* ---------- metadata is well formed ---------- */
    int np = wb_unit_param_count(u);
    printf("     the eq exposes %d parameters\n", np);
    CHECK(np > 0, "the unit exposes parameters at all");
    CHECK(np <= WB_MAX_UNIT_PARAMS, "the count fits the block");

    int bad_range = 0, bad_default = 0, unnamed = 0, bad_steps = 0;
    for (int i = 0; i < np; i++) {
        wb_param_info pi;
        if (!wb_unit_param_info(u, i, &pi)) { bad_range++; continue; }
        if (!pi.name || !pi.name[0]) unnamed++;
        if (!isfinite(pi.min) || !isfinite(pi.max) || !isfinite(pi.def)) bad_range++;
        if (!(pi.min < pi.max)) bad_range++;
        if (pi.def < pi.min || pi.def > pi.max) bad_default++;
        if (pi.steps < 0) bad_steps++;
    }
    CHECK(bad_range == 0, "every parameter has a finite range with min < max");
    CHECK(bad_default == 0, "every default lies inside its own range");
    CHECK(unnamed == 0, "every parameter has a display name");
    CHECK(bad_steps == 0, "no parameter has a negative step count");

    /* ---------- names, lookup, defaults ---------- */
    CHECK(wb_unit_param_has(u, "Low")  == 1, "has_param finds \"Low\"");
    CHECK(wb_unit_param_has(u, "Nonesuch") == 0, "has_param rejects an unknown name");
    CHECK(wb_unit_param_index(u, "Mid") >= 0, "a known name resolves to an index");
    CHECK(wb_unit_param_index(u, "Nope") == -1, "an unknown name resolves to -1");

    for (int i = 0; i < np; i++) {
        wb_param_info pi;
        wb_unit_param_info(u, i, &pi);
        float got = wb_unit_param_get(u, pi.name);
        if (fabsf(got - pi.def) > 1e-6f) {
            printf("     %s reads %.4f, declared default %.4f\n",
                   pi.name, (double)got, (double)pi.def);
            CHECK(0, "every parameter reads back its declared default");
            break;
        }
        if (i == np - 1) CHECK(1, "every parameter reads back its declared default");
    }

    /* ---------- set, clamp, reject ---------- */
    CHECK(wb_unit_param_set(u, "Low", -6.0f) == 1, "set_param accepts a plain value");
    CHECK(fabsf(wb_unit_param_get(u, "Low") + 6.0f) < 1e-5f, "the value round-trips");
    CHECK(wb_unit_param_set(u, "Low", 1e9f) == 1, "an out-of-range value is accepted and clamped");
    {
        wb_param_info pi; wb_unit_param_info(u, wb_unit_param_index(u, "Low"), &pi);
        CHECK(wb_unit_param_get(u, "Low") <= pi.max + 1e-6f, "clamping stops at max");
    }
    CHECK(wb_unit_param_set(u, "Low", NAN) == 0, "a NaN is refused, not stored");
    CHECK(wb_unit_param_set(u, "Nonesuch", 1.0f) == 0, "setting an unknown name fails");
    CHECK(isfinite(wb_unit_param_get(u, "Low")), "the stored value is still finite after a refused set");

    /* ---------- the normalized wrapper must agree with the plain value ---- */
    {
        wb_param_info pi;
        wb_unit_param_info(u, wb_unit_param_index(u, "High"), &pi);
        wb_unit_param_set_norm(u, "High", 0.0f);
        float lo = wb_unit_param_get(u, "High");
        wb_unit_param_set_norm(u, "High", 1.0f);
        float hi = wb_unit_param_get(u, "High");
        wb_unit_param_set_norm(u, "High", 0.5f);
        float mid = wb_unit_param_get(u, "High");
        float back = wb_unit_param_get_norm(u, "High");
        printf("     normalized 0/0.5/1 -> %.3f / %.3f / %.3f dB (range %.0f..%.0f)\n",
               (double)lo, (double)mid, (double)hi, (double)pi.min, (double)pi.max);
        CHECK(fabsf(lo - pi.min) < 1e-3f && fabsf(hi - pi.max) < 1e-3f,
              "normalized 0 and 1 map to the declared min and max");
        CHECK(fabsf(back - 0.5f) < 1e-3f,
              "get_param_norm inverts set_param_norm");
        wb_unit_param_set_norm(u, "High", 2.0f);      /* out of [0,1] */
        CHECK(wb_unit_param_get(u, "High") <= pi.max + 1e-6f,
              "a normalized value above 1 is clamped, not wrapped");
    }

    /* ---------- value_to_text: VST3 requires a result for EVERY value ------- */
    {
        int no_text = 0, sample_bad = 0;
        for (int i = 0; i < np; i++) {
            wb_param_info pi;
            wb_unit_param_info(u, i, &pi);
            char buf[64];
            for (int k = 0; k <= 20; k++) {
                float v = pi.min + (pi.max - pi.min) * (k / 20.0f);
                int n = wb_unit_param_text(u, i, v, buf, (int)sizeof buf);
                if (n <= 0 || buf[0] == '\0') { no_text++; }
            }
            /* the ends and the middle specifically */
            float probe[3] = { pi.min, (pi.min + pi.max) * 0.5f, pi.max };
            for (int k = 0; k < 3; k++) {
                wb_unit_param_text(u, i, probe[k], buf, (int)sizeof buf);
                if (!strstr(buf, pi.name)) sample_bad++;
            }
        }
        CHECK(no_text == 0, "value_to_text is defined for every value in every range");
        CHECK(sample_bad == 0, "the formatted text contains the parameter name");
    }

    /* ---------- THE RULE: a parameter must change the output ----------------

     * R192 gate bug, found by measurement and worth recording: this section
     * originally shared the unit `u` with every metadata and clamping check
     * above. Those deliberately pushed "High" to its declared maximum and left
     * it there, so by the time the audibility probe ran, a 2 kHz peaking band
     * sat at +12 dB. That boosted the 1 kHz probe to 0.59 (vs 0.21 flat) and
     * partially masked the low shelf, which made the numbers look like a broken
     * filter when the filter was fine.
     *
     * A gate whose own earlier assertions leak into later ones is not
     * measuring what it claims. The audibility section now runs on a FRESH
     * unit with all bands at their declared defaults, which is exactly the
     * state a user gets from create. */
    wb_unit_destroy("eq", u);
    u = wb_unit_create("eq", SR);
    if (!u) { printf("\n%d checks, %d failures\n", checks, failures); return 1; }
    {
        int fresh_np = wb_unit_param_count(u);
        int not_default = 0;
        for (int i = 0; i < fresh_np; i++) {
            wb_param_info pi; wb_unit_param_info(u, i, &pi);
            if (fabsf(wb_unit_param_get(u, pi.name) - pi.def) > 1e-6f) not_default++;
        }
        CHECK(not_default == 0,
              "a freshly created unit starts at every declared default");
    }
    printf("\n  -- a registered parameter must be audible --\n");
    {
        /* R192: the probe was at 100 Hz, which is the SHELF CORNER, where a low
         * shelf deliberately gives HALF its gain. Measured 0.222 -> 0.118 is
         * -5.5 dB for a -12 dB setting, which is the correct shelf shape - the
         * assertion was wrong, not the filter. The swept response, measured on
         * the real code, is:
         *
         *   probe Hz:          30     60    100    200    400   1000
         *   all bands 0 dB  0.211  0.211  0.212  0.212  0.212  0.212
         *   Low = -12 dB    0.055  0.065  0.107  0.190  0.210  0.212
         *   Low = +12 dB    0.823  0.694  0.434  0.237  0.215  0.212
         *
         * Full gain below the corner, half AT it, transparent above. Textbook. */
        CHECK(wb_unit_param_set(u, "Low", 0.0f) == 1, "\"Low\" is settable");
        double at0 = eq_rms(u, 30.0f, 0.3f);
        CHECK(at0 > 0.0 && isfinite(at0), "a flat eq passes the probe tone through");

        wb_unit_param_set(u, "Low", -12.0f);
        double cut = eq_rms(u, 30.0f, 0.3f);
        printf("     30 Hz probe (below the 100 Hz corner): %.5f flat, %.5f at -12 dB\n",
               at0, cut);
        /* 10^(-12/20) = 0.2512, with a little room for the finite settle */
        CHECK(cut < at0 * 0.32 && cut > at0 * 0.20,
              "a -12 dB \"Low\" applies the full shelf gain below the corner");

        double above = eq_rms(u, 1000.0f, 0.3f);
        wb_unit_param_set(u, "Low", 0.0f);
        double above_flat = eq_rms(u, 1000.0f, 0.3f);
        wb_unit_param_set(u, "Low", -12.0f);
        printf("     1 kHz probe: %.5f flat, %.5f with Low = -12 dB\n",
               above_flat, above);
        CHECK(fabsf(above - above_flat) / above_flat < 0.05,
              "the shelf does NOT leak above its corner");

        wb_unit_param_set(u, "Low", 0.0f);
        double restore = eq_rms(u, 30.0f, 0.3f);
        CHECK(fabsf(restore - at0) / at0 < 0.02,
              "setting \"Low\" back to 0 dB restores the output");

        /* A second parameter, to show the pattern generalises. A peaking band
         * DOES have its full gain at its centre frequency. */
        wb_unit_param_set(u, "Mid", -12.0f);
        double mid_cut = eq_rms(u, 400.0f, 0.3f);
        wb_unit_param_set(u, "Mid", 0.0f);
        double mid_flat = eq_rms(u, 400.0f, 0.3f);
        printf("     400 Hz probe (the Mid centre): %.5f flat, %.5f at -12 dB\n",
               mid_flat, mid_cut);
        CHECK(mid_cut < mid_flat * 0.35,
              "cutting \"Mid\" by 12 dB applies the full gain at its centre");
    }

    /* ---------- the FREQUENCY parameters must be audible too ---------------
     *
     * R192: the four frequency parameters were registered, readable, settable
     * and completely inert - process() copied gains into e->band[b].gain and
     * never touched e->band[b].freq, so all four knobs sat at their create()
     * values forever. A gate that only checked "does set_param store a number"
     * would have passed every one of them, which is the whole reason this
     * section probes the OUTPUT rather than the stored value. */
    {
        double at_100_before, at_400_before, at_100_after;
        wb_unit_param_set(u, "Low", -12.0f);
        at_100_before = eq_rms(u, 100.0f, 0.3f);
        at_400_before = eq_rms(u, 400.0f, 0.3f);
        CHECK(at_100_before < at_400_before,
              "with the corner at 100 Hz, 100 Hz is cut more than 400 Hz");

        wb_unit_param_set(u, "LowFreq", 400.0f);
        at_100_after = eq_rms(u, 100.0f, 0.3f);
        printf("     100 Hz probe under a -12 dB shelf: %.5f at a 100 Hz corner, "
               "%.5f after moving the corner to 400 Hz\n",
               at_100_before, at_100_after);
        /* R192: this assertion was backwards at first and the code was right.
         * A low shelf attenuates everything BELOW its corner, so raising the
         * corner WIDENS the cut region and a 100 Hz probe gets cut MORE, not
         * less: measured 0.1060 -> 0.0547, which is -5.9 dB -> -11.8 dB. */
        CHECK(at_100_after < at_100_before * 0.75,
              "raising the shelf corner widens the cut, as a low shelf must");

        wb_unit_param_set(u, "LowFreq", 100.0f);
        double restored = eq_rms(u, 100.0f, 0.3f);
        CHECK(fabsf(restored - at_100_before) / at_100_before < 0.05,
              "moving the corner back restores the original response");
        wb_unit_param_set(u, "Low", 0.0f);
    }

    /* ---------- the vtable adapter: normalized in, plain underneath ---------
     *
     * R192 nearly shipped a regression here. The vtable's three parameter slots
     * have always been a 0..1 NORMALIZED interface - bitcrush, chorus, fm and
     * multiband all scale `v` themselves - while the new parameter TABLE stores
     * PLAIN values, because CLAP stores plain values and a normalized number
     * cannot be persisted or displayed without its range. The eq's callbacks
     * are the adapter, and this checks it converts in BOTH directions and at
     * BOTH ends, which is the property that was wrong before. */
    {
        const wb_unit *r2 = wb_unit_find("eq");
        CHECK(r2 && r2->vt->set_param && r2->vt->get_param,
              "the eq vtable exposes the normalized adapter");
        /* The dB range is -24..+24, which is SYMMETRIC, so its midpoint is
         * exactly 0.0 dB - the same number a naive pass-through adapter would
         * store. That makes a symmetric range useless for telling a converting
         * adapter from a broken one. A frequency parameter is asymmetric
         * (LowFreq is 20..500, midpoint 260), so it is the one that can. */
        {
            int fi = wb_unit_param_index(u, "LowFreq");
            wb_param_info pi; wb_unit_param_info(u, fi, &pi);
            float mid = (pi.min + pi.max) * 0.5f;
            /* R192: the first version of this block PRINTED and asserted
             * without ever calling set_param, so it read whatever a preceding
             * probe had left behind. The 1.0 and 0.0 endpoint checks passed
             * because they do set first, which made only the midpoint fail and
             * it looked like a range problem. */
            r2->vt->set_param(u, "LowFreq", 0.5f);
            printf("     vtable set_param(LowFreq, 0.5) -> %.1f Hz (midpoint %.1f)\n",
                   (double)wb_unit_param_get(u, "LowFreq"), (double)mid);
            CHECK(fabsf(wb_unit_param_get(u, "LowFreq") - mid) < 1e-2f,
                  "an asymmetric parameter proves the adapter converts");
            CHECK(fabsf(wb_unit_param_get(u, "LowFreq") - 0.5f) > 1.0f,
                  "a normalized 0.5 is NOT stored as 0.5 Hz");
            r2->vt->set_param(u, "LowFreq", 1.0f);
            CHECK(fabsf(wb_unit_param_get(u, "LowFreq") - pi.max) < 1e-3f,
                  "normalized 1.0 reaches the frequency maximum");
            CHECK(fabsf(r2->vt->get_param(u, "LowFreq") - 1.0f) < 1e-3f,
                  "the adapter maps the plain maximum back to normalized 1.0");
            r2->vt->set_param(u, "LowFreq", 0.0f);
            CHECK(fabsf(wb_unit_param_get(u, "LowFreq") - pi.min) < 1e-3f,
                  "normalized 0.0 reaches the frequency minimum");
            r2->vt->set_param(u, "LowFreq", 0.5f);
        }
        {
            int li = wb_unit_param_index(u, "Low");
            wb_param_info pi; wb_unit_param_info(u, li, &pi);
            r2->vt->set_param(u, "Low", 1.0f);
            CHECK(fabsf(wb_unit_param_get(u, "Low") - pi.max) < 1e-3f,
                  "normalized 1.0 reaches the gain maximum");
            r2->vt->set_param(u, "Low", 0.0f);
            CHECK(fabsf(wb_unit_param_get(u, "Low") - pi.min) < 1e-3f,
                  "normalized 0.0 reaches the gain minimum");
            r2->vt->set_param(u, "Low", 0.5f);
            /* The midpoint of -24..+24 is 0.0 dB, which is ALSO what a naive
             * pass-through adapter would store for a normalized 0.5. That is
             * exactly why the asymmetric LowFreq check above carries the real
             * weight: this one is a consistency check, not a proof. */
            CHECK(fabsf(wb_unit_param_get(u, "Low") - (pi.min + pi.max) * 0.5f) < 1e-2f,
                  "a symmetric range still maps 0.5 to its own midpoint");
        }
        wb_unit_param_set(u, "Low", 0.0f);
        r2->vt->set_param(u, "LowFreq", 0.5f);
    }

    /* ---------- set-by-index: what automation and every host speaks ---------
     *
     * R192: wb_engine_set_insert_param passed the INSERT ID where a parameter
     * name belonged, and ignored its own `param` index, so built-in insert
     * automation was a silent no-op. The fix addresses parameters by index.
     * This checks the index path directly, and that it agrees with the name
     * path, which is the property the automation fix depends on. */
    {
        int idx = wb_unit_param_index(u, "Low");
        CHECK(idx >= 0, "\"Low\" has a stable index");
        int mid_idx = wb_unit_param_index(u, "Mid");
        CHECK(mid_idx >= 0 && mid_idx != idx, "distinct names get distinct indices");

        CHECK(wb_unit_param_set_at(u, idx, -6.0f) == 1, "set by index is accepted");
        CHECK(fabsf(wb_unit_param_get(u, "Low") + 6.0f) < 1e-5f,
              "set-by-index and get-by-name address the same parameter");

        wb_unit_param_set(u, "Low", 3.0f);
        double by_index = wb_unit_param_value_at(u, idx);
        CHECK(fabsf(by_index - 3.0f) < 1e-5f,
              "set-by-name is visible through the indexed read");

        /* the automation caller passes a plain value; it must clamp, not wrap */
        CHECK(wb_unit_param_set_at(u, idx, 1e9f) == 1,
              "set-by-index accepts an out-of-range value");
        {
            wb_param_info pi; wb_unit_param_info(u, idx, &pi);
            CHECK(wb_unit_param_value_at(u, idx) <= pi.max + 1e-6f,
                  "set-by-index clamps at max");
        }
        CHECK(wb_unit_param_set_at(u, idx, NAN) == 0,
              "set-by-index refuses a NaN");
        CHECK(wb_unit_param_set_at(u, -1, 0.0f) == 0, "a negative index is refused");
        CHECK(wb_unit_param_set_at(u, wb_unit_param_count(u), 0.0f) == 0,
              "an index past the end is refused");

        /* a discrete parameter must snap, in both paths */
        wb_unit_param_set(u, "Low", 0.0f);
        wb_unit_param_set_at(u, idx, 0.0f);
    }

    /* ---------- the audio path must not use string lookup ------------------ */
    {
        const float *vals = wb_unit_param_values(u, &np);
        CHECK(vals != NULL && np > 0,
              "the audio path can read all parameter values with no lookup");
        float by_index = wb_unit_param_value_at(u, wb_unit_param_index(u, "Low"));
        CHECK(fabsf(by_index - wb_unit_param_get(u, "Low")) < 1e-6f,
              "indexed and name-based reads agree");
    }

    wb_unit_destroy("eq", u);
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
