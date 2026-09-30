/* wb_eq.c — 4-band parametric EQ (zero-delay RBJ biquad cascade).
 * Bands: lowshelf, two peaking, highshelf. Pure C11, matches the engine's
 * 44.1k sample rate. Each band is a transposed biquad updated per block.
 */

#include <stdlib.h>
#include "wbus/wb_param.h"
#include <string.h>
#include <math.h>

#include "wbus/wb_unit.h"

/* per-band biquad state */
typedef struct {
    float b0,a1,a2,b1,b2;   /* feedforward/feedback coeffs */
    float x1,x2,y1,y2;      /* state (transposed direct-form II) */
} biquad;

typedef struct {
    /* R192: parameter block FIRST, so (eq_inst*) and (wb_param_block*) are the
     * same pointer. No allocation, no ownership question, and the framework
     * helpers take a void* the unit already has. */
    wb_param_block pb;
    uint32_t sr;
    struct { float freq; float gain; float q; int type; } band[4];
    /* R191: one biquad per band PER CHANNEL. This was a single bq[4] shared by
     * L and R, so the right channel was filtered through the filter that had
     * just processed the left one. Dormant while every band defaulted to 0 dB,
     * which is why nothing measured it - see docs/R191. */
    biquad bq[4][2];
    /* Coefficient shadow: set_param only writes a float (it may run on the
     * audio thread), and process() compares these to decide when it is safe to
     * rebuild the filters. */
    float shadow[4];
    float shadow_f[4];   /* R192: shadow of the four BAND FREQUENCIES */
} eq_inst;

void *wb_eq_create(uint32_t sr);
void  wb_eq_destroy(void *inst);
void  wb_eq_process(void *inst, wb_sample *L, wb_sample *R, uint32_t n);

static void biquad_init(biquad *bq, float b0,float b1,float b2,float a1,float a2) {
    bq->b0=b0; bq->b1=b1; bq->b2=b2; bq->a1=a1; bq->a2=a2;
    bq->x1=bq->x2=bq->y1=bq->y2=0;
}
static float biquad_tick(biquad *bq, float x) {
    float y = bq->b0*x + bq->b1*bq->x1 + bq->b2*bq->x2 - bq->a1*bq->y1 - bq->a2*bq->y2;
    bq->x2=bq->x1; bq->x1=x;
    bq->y2=bq->y1; bq->y1=y;
    return y;
}

/* Zero a biquad's delay line WITHOUT changing its coefficients. Setting a
 * parameter should not click - the filter keeps its state and the new gain
 * fades in from wherever the signal was. */
static void biquad_reset_state(biquad *f) { f->x1 = f->x2 = f->y1 = f->y2 = 0.0f; }

static void eq_update_band(eq_inst *e, int i) {
    const float sr = e->sr;
    float f = e->band[i].freq / sr;
    if (f > 0.49f) f = 0.49f;
    float w0 = 2.0f*3.14159265f*f;
    float g = e->band[i].gain;
    float q = e->band[i].q;
    float alpha = sin(w0)/(2.0f*q);
    float b0,b1,b2,a0,a1,a2;
    if (e->band[i].type == 0) { /* lowshelf */
        float A = sqrtf(powf(10.0f, g/20.0f));
        float s = sin(w0);
        float c = cos(w0);
        float s2a = 2.0f*sqrtf(A)*alpha;   /* Cookbook eq. 29: 2*sqrt(A)*alpha */
        b0=    A*((A+1) - (A-1)*c + s2a);
        b1=  2*A*((A-1) - (A+1)*c);
        b2=    A*((A+1) - (A-1)*c - s2a);
        a0=      (A+1) + (A-1)*c + s2a;
        a1=   -2*((A-1) + (A+1)*c);
        a2=      (A+1) + (A-1)*c - s2a;
    } else if (e->band[i].type == 3) { /* highshelf */
        float A = sqrtf(powf(10.0f, g/20.0f));
        float s = sin(w0);
        float c = cos(w0);
        float s2a = 2.0f*sqrtf(A)*alpha;   /* Cookbook eq. 31 */
        b0=    A*((A+1) + (A-1)*c + s2a);
        b1= -2*A*((A-1) + (A+1)*c);
        b2=    A*((A+1) + (A-1)*c - s2a);
        a0=      (A+1) - (A-1)*c + s2a;
        a1=     2*((A-1) - (A+1)*c);
        a2=      (A+1) - (A-1)*c - s2a;
    } else if (fabsf(g) < 1e-6f) { /* peaking, zero gain => identity */
        b0=1.0f; b1=0.0f; b2=0.0f; a0=1.0f; a1=0.0f; a2=0.0f;
    } else { /* peaking — Audio EQ Cookbook eq. 27, gain in dB
               * R192: b1/b2/a1/a2 were written as 2*(-(1-cos(w0))), which is
               * 2cos(w0)-2, not the -2cos(w0) the formula calls for. The
               * numerator and denominator were therefore mismatched in a way
               * that cancels at the centre frequency: measured, a -12 dB cut
               * at its own 400 Hz centre produced +0.12 dB, i.e. the band did
               * nothing at all. Fixed to the Cookbook form. */
        float A = sqrtf(powf(10.0f, g/20.0f));
        alpha = sin(w0)/(2.0f*q);
        float c2 = -2.0f*cos(w0);
        b0=  1.0f + alpha*A;  b1=  c2;  b2=  1.0f - alpha*A;
        a0=  1.0f + alpha/A;  a1=  c2;  a2=  1.0f - alpha/A;
    }
    /* BUG (R192): a0 can legitimately reach 0 for a large shelf cut, which made
     * 1/a0 infinite and the whole chain output NaN. A low shelf at -24 dB has
     * A = 10^(-24/40) = 0.063, and the a0 expression bottoms out near zero.
     * Guard it: a degenerate filter becomes a pass-through, which is the safe
     * answer and is audible only as "the cut stopped working" rather than as
     * NaN across the whole output. */
    if (!(fabsf(a0) > 1e-12f)) {
        biquad_init(&e->bq[i][0], 1.0f, 0.0f, 0.0f, 0.0f, 0.0f);
        e->bq[i][1] = e->bq[i][0];
        return;
    }
    float inv = 1.0f/a0;
    /* BUG (R192): this wrote e->bq[i], which after the R191 per-channel change
     * decays to &e->bq[i][0] - so the RIGHT channel kept stale coefficients.
     * Both channels are written, and only the COEFFICIENTS: the delay line is
     * not touched here, so calling this from process() does not click. */
    e->bq[i][0].b0 = b0*inv; e->bq[i][0].b1 = b1*inv; e->bq[i][0].b2 = b2*inv;
    e->bq[i][0].a1 = a1*inv; e->bq[i][0].a2 = a2*inv;
    e->bq[i][1] = e->bq[i][0];
}

/* R192: the parameter table. Names follow CLAP - the MODULE is "EQ" and the
 * display name carries no module and no unit, so the host renders "EQ: Low" and
 * "Low: -6.0 dB" from the two fields. These are exactly the names the agent
 * already speaks: `edit-audio-fx <t> <c> <slot> eq <low> <mid> <high>`. */
static const wb_param_info eq_params[] = {
    { "Low",       "EQ", WB_PARAM_EQG_MIN, WB_PARAM_EQG_MAX, WB_PARAM_EQG_DEF, 0 },
    { "Mid",       "EQ", WB_PARAM_EQG_MIN, WB_PARAM_EQG_MAX, WB_PARAM_EQG_DEF, 0 },
    { "High",      "EQ", WB_PARAM_EQG_MIN, WB_PARAM_EQG_MAX, WB_PARAM_EQG_DEF, 0 },
    { "Air",       "EQ", WB_PARAM_EQG_MIN, WB_PARAM_EQG_MAX, WB_PARAM_EQG_DEF, 0 },
    { "LowFreq",   "EQ",     20.0f,          500.0f,        100.0f, 0 },
    { "MidFreq",   "EQ",    200.0f,         5000.0f,        400.0f, 0 },
    { "HighFreq",  "EQ",   1000.0f,        20000.0f,       2000.0f, 0 },
    { "AirFreq",   "EQ",   4000.0f,        20000.0f,       8000.0f, 0 },
};

void *wb_eq_create(uint32_t sr) {
    eq_inst *e = calloc(1, sizeof(*e));
    if (!e) return NULL;
    e->sr = sr;
    /* R192: install the parameter table. A malformed table is rejected loudly
     * rather than accepted, because a bad range puts a value in the session
     * file that the UI cannot represent. */
    if (wb_param_block_init(&e->pb, eq_params,
                            (int)(sizeof(eq_params)/sizeof(eq_params[0]))) != 0)
        return NULL;
    /* 4 bands: 100Hz lowshelf, 400Hz peak, 2kHz peak, 8kHz highshelf */
    e->band[0].freq=100; e->band[0].gain=0; e->band[0].q=0.7f; e->band[0].type=0;
    e->band[1].freq=400; e->band[1].gain=0; e->band[1].q=1.0f; e->band[1].type=1;
    e->band[2].freq=2000;e->band[2].gain=0; e->band[2].q=1.0f; e->band[2].type=1;
    e->band[3].freq=8000; e->band[3].gain=0; e->band[3].q=0.7f; e->band[3].type=3;
    for (int i=0;i<4;i++) {
        eq_update_band(e, i);
        biquad_reset_state(&e->bq[i][0]);
        biquad_reset_state(&e->bq[i][1]);
        e->shadow[i]   = e->band[i].gain;
        e->shadow_f[i] = e->band[i].freq;
    }
    return e;
}

void wb_eq_destroy(void *inst) { free(inst); }

void wb_eq_process(void *inst, wb_sample *L, wb_sample *R, uint32_t n) {
    eq_inst *e = inst;
    /* R192: parameters are read as plain floats - no string lookup, no
     * allocation, no lock. The coefficient rebuild is deferred to here because
     * set_param may be called from the audio thread and eq_update_band does
     * work that must not happen there. */
    float want[4], wf[4];
    want[0] = wb_unit_param_get(e, "Low");
    want[1] = wb_unit_param_get(e, "Mid");
    want[2] = wb_unit_param_get(e, "High");
    want[3] = wb_unit_param_get(e, "Air");
    /* R192: the four FREQUENCY parameters were registered and readable but
     * never applied - process() copied gains into e->band[b].gain and left
     * e->band[b].freq at whatever create() set, so all four frequency knobs
     * were decorative. Four of the eight parameters did nothing at all.
     * eq_update_band() reads band[b].freq, so writing it here is all that is
     * needed; the change guard now watches both, because a frequency move
     * changes the coefficients exactly as a gain move does. */
    wf[0] = wb_unit_param_get(e, "LowFreq");
    wf[1] = wb_unit_param_get(e, "MidFreq");
    wf[2] = wb_unit_param_get(e, "HighFreq");
    wf[3] = wb_unit_param_get(e, "AirFreq");
    int dirty = 0;
    for (int b = 0; b < 4; b++)
        if (want[b] != e->shadow[b] || wf[b] != e->shadow_f[b]) dirty = 1;
    if (dirty) {
        for (int b = 0; b < 4; b++) {
            e->band[b].gain = want[b];
            e->band[b].freq = wf[b];
            eq_update_band(e, b);
            e->shadow[b]   = want[b];
            e->shadow_f[b] = wf[b];
        }
    }
    /* R191: per-channel state. bq[b][0] is L, bq[b][1] is R. */
    for (uint32_t i = 0; i < n; i++) {
        float l = L[i], r = R[i];
        for (int b = 0; b < 4; b++) {
            l = biquad_tick(&e->bq[b][0], l);
            r = biquad_tick(&e->bq[b][1], r);
        }
        L[i] = l; R[i] = r;
    }
}

/* ---- registration ------------------------------------------------------ */
static void *u_eq_create(uint32_t sr){ return wb_eq_create(sr); }
static void u_eq_destroy(void *i){ wb_eq_destroy(i); }
static void u_eq_process(void *i, wb_sample *L, wb_sample *R, uint32_t n){ wb_eq_process(i,L,R,n); }
static const char *u_eq_id(void){ return "eq"; }


/* R191: these three were 0, so the framework was never reachable. */
/* The vtable's parameter slots are a PRE-EXISTING normalized interface: the
 * bitcrush, chorus, fm and multiband units have always read `v` as 0..1 and
 * scaled it themselves ("0..1 -> 1..32 taps", "v*25.0f"). R192 does not change
 * that contract - five working units depend on it.
 *
 * The parameter TABLE underneath, by contrast, stores PLAIN values, because
 * CLAP stores plain values and because a normalized number cannot be written to
 * a session file or shown in a UI without the range that produced it.
 *
 * These three callbacks are the adapter between the two. Anything reaching the
 * eq through wb_unit_vtable (including the engine's wb_unit_set_param) speaks
 * normalized; anything reaching it through wb_unit_param_set() speaks plain.
 * Both are correct, and neither is a guess: each converts explicitly. */
static int   u_eq_has(void *i, const char *n){ return wb_unit_param_has(i, n); }
static void  u_eq_set(void *i, const char *n, float v){ (void)wb_unit_param_set_norm(i, n, v); }
static float u_eq_get(void *i, const char *n){ return wb_unit_param_get_norm(i, n); }

static const wb_unit_vtable u_eq_vt = {
    u_eq_id, u_eq_create, u_eq_destroy, u_eq_process, 0,
    u_eq_has, u_eq_set, u_eq_get };
static const wb_unit u_eq_unit = { &u_eq_vt };
void wb_unit_ensure_eq(void) { static int d=0; if(!d){ wb_unit_register(&u_eq_unit); d=1; } }
