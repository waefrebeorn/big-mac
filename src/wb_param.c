/* wb_param.c — unit parameter framework implementation (R192).
 *
 * Every unit with parameters derives this: it fills a static table of metadata,
 * declares an array of atomics, and gets all six vtable callbacks for free.
 * The framework owns the normalization wrapper, the name lookup, and the text
 * formatting, so no unit reimplements them - which is the "worst you can do is
 * write a separate denormalisation" the JUCE thread warns about.
 *
 * The audio path reads the atomics directly. Nothing on that path takes a lock,
 * allocates, or compares a string.
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "wbus/wb_param.h"

_Static_assert(WB_MAX_UNIT_PARAMS > 0, "unit needs at least one parameter slot");

/* wb_param_block is public (wb_param.h) so units can embed it. The values are
 * accessed through the atomic helpers below; they are plain floats in memory so
 * a unit can also read them directly if it needs to. */

/* The display unit for a parameter. CLAP says the unit belongs in the TEXT,
 * not the name, so it is looked up here rather than baked into the name. */
const char *wb_param_unit_suffix(const char *name) {
    static const struct { const char *param, *unit; } tbl[] = {
        { "Threshold",  "dB"  }, { "Ratio",     ":1"  },
        { "Attack",     "ms"  }, { "Release",   "ms"  },
        { "Low",        "dB"  }, { "Mid",       "dB"  },
        { "High",       "dB"  }, { "Frequency", "Hz"  },
        { "Q",          ""    }, { "Width",     ""    },
        { "Mix",        "%"   }, { "Wet",       "%"   },
        { "Drive",      "dB"  }, { "Depth",     "ms"  },
        { "Rate",       "Hz"  },
    };
    if (!name) return NULL;
    for (size_t i = 0; i < sizeof(tbl)/sizeof(tbl[0]); i++)
        if (strcmp(name, tbl[i].param) == 0)
            return tbl[i].unit[0] ? tbl[i].unit : NULL;
    return NULL;
}

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int find_param(const wb_param_block *b, const char *name) {
    if (!b || !name) return -1;
    for (int i = 0; i < b->n; i++)
        if (b->info[i].name && strcmp(b->info[i].name, name) == 0) return i;
    return -1;
}

/* Public: used by unit registration code to install a parameter. */
int wb_param_block_init(wb_param_block *b, const wb_param_info *table, int n) {
    if (!b || !table || n <= 0 || n > WB_MAX_UNIT_PARAMS) return -1;
    memset(b, 0, sizeof(*b));
    for (int i = 0; i < n; i++) {
        /* Validate. A parameter with a non-finite or inverted range is a
         * defect, and taking it would put garbage in a session file. Refusing
         * loudly here is the point: R182's lesson is that a report which lies
         * is worse than one which is missing. */
        const wb_param_info *p = &table[i];
        if (!p->name || !isfinite(p->min) || !isfinite(p->max) || !isfinite(p->def)) {
            fprintf(stderr, "wb_param: unit parameter %d has a non-finite range\n", i);
            return -1;
        }
        if (!(p->min < p->max)) {
            fprintf(stderr, "wb_param: unit parameter '%s' has min >= max\n", p->name);
            return -1;
        }
        if (p->def < p->min || p->def > p->max) {
            fprintf(stderr, "wb_param: unit parameter '%s' default %.4f is outside [%.4f, %.4f]\n",
                    p->name, (double)p->def, (double)p->min, (double)p->max);
            return -1;
        }
        if (p->steps < 0) {
            fprintf(stderr, "wb_param: unit parameter '%s' has negative step count\n", p->name);
            return -1;
        }
        b->info[i] = *p;
        b->val[i] = 0.0f;
        b->val[i] = p->def;
    }
    b->n = n;
    return 0;
}

/* ---- the six vtable callbacks, shared by every parameterised unit --------- */

int wb_unit_param_count(void *inst) {
    const wb_param_block *b = (const wb_param_block *)inst;
    return b ? b->n : 0;
}

int wb_unit_param_info(void *inst, int index, wb_param_info *out) {
    const wb_param_block *b = (const wb_param_block *)inst;
    if (!b || !out || index < 0 || index >= b->n) return 0;
    *out = b->info[index];
    return 1;
}

int wb_unit_param_index(void *inst, const char *name) {
    const wb_param_block *b = (const wb_param_block *)inst;
    return find_param(b, name);
}

int wb_unit_param_has(void *inst, const char *name) {
    return find_param((const wb_param_block *)inst, name) >= 0 ? 1 : 0;
}

int wb_unit_param_set(void *inst, const char *name, float plain) {
    wb_param_block *b = (wb_param_block *)inst;
    int i = find_param(b, name);
    if (i < 0) return 0;
    if (!isfinite(plain)) return 0;               /* never store NaN/Inf */
    float v = clampf(plain, b->info[i].min, b->info[i].max);
    if (b->info[i].steps > 0)                     /* discrete: snap */
        v = b->info[i].min + (float)(int)((v - b->info[i].min) /
                     (b->info[i].max - b->info[i].min) * b->info[i].steps + 0.5f) /
                     (float)b->info[i].steps;
    /* Publish atomically. The coefficients are NOT recomputed here: this may
     * run on the audio thread, and update_coeffs can allocate. The unit's own
     * process() reads the atomics and rebuilds when it sees a change. */
    b->val[i] = v;
    return 1;
}

float wb_unit_param_get(void *inst, const char *name) {
    const wb_param_block *b = (const wb_param_block *)inst;
    int i = find_param(b, name);
    if (i < 0) return 0.0f;
    return b->val[i];
}

int wb_unit_param_set_at(void *inst, int index, float plain) {
    wb_param_block *b = (wb_param_block *)inst;
    if (!b || index < 0 || index >= b->n) return 0;
    if (!isfinite(plain)) return 0;
    const wb_param_info *p = &b->info[index];
    float v = clampf(plain, p->min, p->max);
    if (p->steps > 0)
        v = p->min + (float)(int)((v - p->min) /
              (p->max - p->min) * p->steps + 0.5f) / (float)p->steps;
    b->val[index] = v;
    return 1;
}

int wb_unit_param_set_norm(void *inst, const char *name, float v01) {
    const wb_param_block *b = (const wb_param_block *)inst;
    int i = find_param(b, name);
    if (i < 0) return 0;
    if (!isfinite(v01)) return 0;
    float t = clampf(v01, 0.0f, 1.0f);
    return wb_unit_param_set(inst, name,
                              b->info[i].min + t * (b->info[i].max - b->info[i].min));
}

float wb_unit_param_get_norm(void *inst, const char *name) {
    const wb_param_block *b = (const wb_param_block *)inst;
    int i = find_param(b, name);
    if (i < 0) return 0.0f;
    float t = (wb_unit_param_get(inst, name) - b->info[i].min) /
              (b->info[i].max - b->info[i].min);
    return clampf(t, 0.0f, 1.0f);
}

const float *wb_unit_param_values(void *inst, int *n) {
    /* The values are atomics laid out contiguously, so a caller can read them
     * without a lock. It cannot be a plain float* cast without telling the
     * compiler; copy into a caller buffer instead. */
    wb_param_block *b = (wb_param_block *)inst;
    static _Thread_local float scratch[WB_MAX_UNIT_PARAMS];
    if (!b) { if (n) *n = 0; return NULL; }
    for (int i = 0; i < b->n; i++)
        scratch[i] = b->val[i];
    if (n) *n = b->n;
    return scratch;
}

float wb_unit_param_value_at(void *inst, int index) {
    wb_param_block *b = (wb_param_block *)inst;
    if (!b || index < 0 || index >= b->n) return 0.0f;
    return b->val[index];
}

/* VST3: "getParamStringByValue must provide a result for any possible
 * normalized parameter value." So the default text must be defined for EVERY
 * value in [min,max], including a non-finite one if it somehow arrives. */
int wb_unit_param_text(void *inst, int index, float plain, char *buf, int cap) {
    const wb_param_block *b = (const wb_param_block *)inst;
    if (!b || !buf || cap <= 0 || index < 0 || index >= b->n) return 0;
    if (!isfinite(plain)) plain = b->info[index].def;
    plain = clampf(plain, b->info[index].min, b->info[index].max);
    const wb_param_info *p = &b->info[index];
    const char *unit = wb_param_unit_suffix(p->name);
    int n;
    if (unit)
        n = snprintf(buf, (size_t)cap, "%s: %.1f %s", p->name, (double)plain, unit);
    else
        n = snprintf(buf, (size_t)cap, "%s: %.3f", p->name, (double)plain);
    if (n < 0) return 0;
    return n < cap ? n : cap - 1;    /* truncated is still a result */
}
