/* wb_param.h — unit parameter framework (R192).
 *
 * R191 found that wb_unit_vtable declares has_param / set_param / get_param and
 * that all 8 registered units pass 0, 0, 0: the framework exists in the ABI and
 * nobody implements it. This is the implementation.
 *
 * DESIGN SOURCES (see docs/R192-unit-parameter-framework.md). The choices below
 * are not invented; they follow from the two standards the toolkit already
 * speaks and from the one rule that matters most here.
 *
 * PLAIN VALUES, NOT NORMALIZED.
 *   VST3 transmits [0,1] on the wire. CLAP stores plain min/max/default and
 *   leaves normalization to the host. big-mac uses PLAIN values, because
 *   wb_audio_fx's WB_AUDIO_FX_EQ already stores plain dB and milliseconds, the
 *   agent already parses plain numbers, and - decisively - a saved session must
 *   not silently reinterpret itself if a range is ever edited. Normalized
 *   values do exactly that. The 0..1 entry points are kept as a convenience
 *   wrapper for a UI that only speaks normalized, so it does not have to know
 *   the ranges; that is CLAP's `cookie` idea applied in reverse.
 *
 * STRINGS ARE FOR HUMANS, NUMBERS ARE FOR MACHINES.
 *   The string-keyed set_param/get_param/has_param are main-thread APIs (CLAP
 *   annotates its equivalents [main-thread]). The audio path never calls them:
 *   it reads an atomically published array indexed by a compile-time enum.
 *   This is the "cookie" pattern - look the parameter up once, cache the pointer.
 *
 * ANY THREAD, NEVER BLOCK.
 *   parameterChanged can fire on the audio thread in a host, so set_param is
 *   safe from any thread and only ever writes an atomic. It does not call
 *   update_coeffs(), which may reallocate.
 *
 * NAMING.
 *   CLAP: the display name must NOT include the module; the host concatenates.
 *   The module path uses '/' to show a tree ("Oscillators/Wavetable 1"). Here
 *   the module is a short path like "EQ" and names are "Low", "Mid", "High" -
 *   which is exactly the vocabulary wb_agent's `edit-audio-fx ... eq lo mid hi`
 *   already uses.
 */
#ifndef WBUS_WB_PARAM_H
#define WBUS_WB_PARAM_H

#include "wbus.h"

#ifdef __cplusplus
extern "C" {
#endif

/* How many parameters one unit may expose. The largest planned unit is a 4-band
 * EQ with a gain per band plus per-band type, which is 8; 16 leaves headroom
 * without letting one unit's parameter count become a per-block cost. */
#define WB_MAX_UNIT_PARAMS 16

/* One parameter's metadata. Values are PLAIN and finite. */
typedef struct wb_param_info {
    const char *name;    /* display name, no module, no unit  e.g. "Low"      */
    const char *module;  /* module path, '/' separated    e.g. "EQ"          */
    float min;           /* finite */
    float max;           /* finite, > min */
    float def;           /* in [min, max] */
    int   steps;         /* 0 = continuous, n = n+1 discrete states */
} wb_param_info;

/* The per-unit parameter block. A unit embeds this as its FIRST member and
 * passes a pointer to itself to the framework helpers, so no separate
 * allocation and no ownership question. `val` is an array of atomics: the audio
 * path reads them with relaxed ordering and never blocks. */
struct wb_param_block {
    int           n;
    wb_param_info info[WB_MAX_UNIT_PARAMS];
    float         val[WB_MAX_UNIT_PARAMS];
};


/* Ranges, from the domain literature rather than from taste.
 * Threshold/attack/release/ratio: Paul White, "Compression & Limiting",
 * Sound On Sound - attack 1-20 ms typical, release 0.2-0.6 s starting point,
 * ratio 1:1 to infinity. ratio is capped at 20:1 because infinity cannot be
 * represented in a finite field and a limiter is a separate unit here.
 * EQ gain: +/-24 dB, symmetric, which is standard for a 4-band shelf/peak. */
#define WB_PARAM_THR_MIN   (-60.0f)
#define WB_PARAM_THR_MAX   (   0.0f)
#define WB_PARAM_THR_DEF   (-18.0f)
#define WB_PARAM_RATIO_MIN (  1.0f)
#define WB_PARAM_RATIO_MAX ( 20.0f)
#define WB_PARAM_RATIO_DEF (  4.0f)
#define WB_PARAM_ATK_MIN   ( 0.1f)   /* ms */
#define WB_PARAM_ATK_MAX   (100.0f)  /* ms */
#define WB_PARAM_ATK_DEF   (  5.0f)  /* ms */
#define WB_PARAM_REL_MIN   ( 10.0f)  /* ms */
#define WB_PARAM_REL_MAX   (1000.0f) /* ms */
#define WB_PARAM_REL_DEF   (120.0f)  /* ms */
#define WB_PARAM_EQG_MIN   (-24.0f)  /* dB */
#define WB_PARAM_EQG_MAX   ( 24.0f)
#define WB_PARAM_EQG_DEF   (  0.0f)

/* ---- main-thread API (any-thread safe, never blocks) --------------------- */

/* Number of parameters the unit exposes. 0 means "this unit has none", which
 * is a defect for a registered effect - see docs. */
int   wb_unit_param_count(void *inst);

/* Copy parameter `index`'s metadata. Returns 1 on success, 0 if out of range. */
int   wb_unit_param_info(void *inst, int index, wb_param_info *out);

/* Resolve a display name to an index, or -1. */
int   wb_unit_param_index(void *inst, const char *name);

int   wb_unit_param_has(void *inst, const char *name);
int   wb_unit_param_set(void *inst, const char *name, float plain);
float wb_unit_param_get(void *inst, const char *name);

/* Normalized convenience wrappers. v01 is clamped to [0,1] then mapped through
 * the parameter's own min/max. Exists so a plain slider needs no range table. */
int   wb_unit_param_set_norm(void *inst, const char *name, float v01);
/* Set by INDEX rather than by name. This is what automation and any host
 * integration needs: CLAP and VST3 both address parameters by a stable integer
 * (clap_param_info.id, VST3 getParamIdByIndex), and resolving a name to an
 * index on every block is exactly the lookup the audio path must not do.
 * Returns 1 on success, 0 if the index is out of range. Takes a PLAIN value,
 * like every setter here. */
int   wb_unit_param_set_at(void *inst, int index, float plain);
float wb_unit_param_get_norm(void *inst, const char *name);

/* The value as a display string, e.g. "-6.0 dB". VST3 requires a result for
 * EVERY value in range; a gap here is a defect, not a nicety. Returns the number
 * of characters written, or 0 on failure. */
int   wb_unit_param_text(void *inst, int index, float plain, char *buf, int cap);

/* ---- for unit implementations (not the public surface) ------------------- */

/* Install a unit's parameter table. Returns 0 on success, -1 if the table is
 * malformed - every range must be finite with min < max and def inside it, and
 * steps >= 0. A rejected table is a loud failure on purpose: silently accepting
 * one puts a value in the session file that the UI cannot represent. */
typedef struct wb_param_block wb_param_block;
int wb_param_block_init(wb_param_block *b, const wb_param_info *table, int n);

/* The unit suffix a parameter displays with, or NULL if it is unitless.
 * "Threshold" -> "dB", "Attack" -> "ms", "Ratio" -> ":1", "Width" -> NULL. */
const char *wb_param_unit_suffix(const char *name);

/* ---- audio-thread API ---------------------------------------------------- */

/* A snapshot of every parameter as plain values. The returned array is owned by
 * the unit and is only valid until the next set_param - the process path must
 * copy what it needs, or read it immediately. Never a string lookup. */
const float *wb_unit_param_values(void *inst, int *n);

/* Convenience: read one parameter by INDEX on the audio thread. */
float wb_unit_param_value_at(void *inst, int index);

#ifdef __cplusplus
}
#endif

#endif /* WBUS_WB_PARAM_H */
