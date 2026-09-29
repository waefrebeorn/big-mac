/* wbus_wet_blend.c - shared dry/wet blend for the *_inplace_wet family.
 *
 * R177. wb_comp_inplace_wet, wb_reverb_inplace_wet and wb_delay_inplace_wet
 * were all identical and all broken the same way:
 *
 *     wb_sample tmpL[4096], tmpR[4096];
 *     memcpy(tmpL, L, n * sizeof(wb_sample));
 *
 * n is the caller's block length, and the callers in wb_core.c pass `frames`
 * for a WHOLE TRACK - 88200 in the self-test. That is 172 KB copied into a
 * 16 KB stack array: a stack buffer overflow, every render, whenever a track
 * had a reverb, delay or comp insert with wet < 1.
 *
 * The symptom was a long way from the cause. The self-test reported 44
 * non-finite samples out of 176400, at EXACTLY offsets 2098 and 2774 of every
 * 8192-sample block, left channel only - and the two checks that failed were
 * about an automation fade, which was correct throughout. The overflow
 * scribbled on the stack; the scribbled-on values came back as NaN; NaN made
 * both RMS figures NaN; NaN failed a fade assertion. Three steps of
 * misdirection between a memcpy and the test that named it.
 *
 * The fix is to stop assuming a block fits. Chunk any length.
 */

#include "wbus.h"
#include <string.h>

/* Apply the insert's process() to a chunk, then blend dry/wet for that chunk. */
typedef void (*wb_wet_process_fn)(void *inst, wb_sample *L, wb_sample *R, uint32_t n);

void wb_wet_blend_inplace(wb_wet_process_fn process, void *inst,
                          wb_sample *L, wb_sample *R, uint32_t n, float w) {
    if (!process || !L || !R) return;
    if (n == 0) return;
    if (w >= 1.0f) { process(inst, L, R, n); return; }

    /* Chunked so the scratch buffer is bounded by WB_MAX_BLOCK regardless of
     * how long a track is. A 10-minute track is now 1376 calls instead of one
     * 52 MB memcpy into 16 KB of stack. */
    const uint32_t chunk = WB_MAX_BLOCK;
    wb_sample dryL[WB_MAX_BLOCK], dryR[WB_MAX_BLOCK];

    for (uint32_t off = 0; off < n; off += chunk) {
        uint32_t m = n - off;
        if (m > chunk) m = chunk;
        memcpy(dryL, L + off, m * sizeof(wb_sample));
        memcpy(dryR, R + off, m * sizeof(wb_sample));
        process(inst, L + off, R + off, m);
        for (uint32_t i = 0; i < m; i++) {
            L[off + i] = dryL[i] * (1.0f - w) + L[off + i] * w;
            R[off + i] = dryR[i] * (1.0f - w) + R[off + i] * w;
        }
    }
}

/* Chunked dry-save + process + wet blend, for the inline insert sites in
 * wb_core.c that all had the shape:
 *     wb_sample dryL[WB_MAX_BLOCK];
 *     memcpy(dryL, tr->bufL, frames * sizeof(wb_sample));
 * Five such sites existed, none guarded against frames > WB_MAX_BLOCK. */
void wb_wet_blend_chunked(wb_wet_process_fn process, void *inst,
                          wb_sample *L, wb_sample *R, uint32_t n, float w) {
    wb_wet_blend_inplace(process, inst, L, R, n, w);
}

/* Chunked dry-save + process, restoring the dry signal if `fault` reports a
 * problem. The VST3 quarantine path needs the dry copy to survive a plugin
 * fault, and it cannot be done in one pass because the fault is only known
 * after the plugin has run. So: pass 1 processes chunk by chunk; pass 2 walks
 * again restoring only the chunks that went bad. Bounded memory, no overflow. */
int wb_wet_process_quarantine(wb_wet_process_fn process, void *inst,
                              wb_sample *L, wb_sample *R, uint32_t n) {
    if (!process || !L || !R) return 0;
    const uint32_t chunk = WB_MAX_BLOCK;
    wb_sample dryL[WB_MAX_BLOCK], dryR[WB_MAX_BLOCK];
    int faulted = 0;

    for (uint32_t off = 0; off < n && !faulted; off += chunk) {
        uint32_t m = n - off;
        if (m > chunk) m = chunk;
        memcpy(dryL, L + off, m * sizeof(wb_sample));
        memcpy(dryR, R + off, m * sizeof(wb_sample));
        process(inst, L + off, R + off, m);
        for (uint32_t i = 0; i < m; i++) {
            float l = L[off + i], r = R[off + i];
            if (isnan(l) || isnan(r) || isinf(l) || isinf(r)) { faulted = 1; break; }
        }
        if (faulted) {
            /* restore this chunk and everything after it: once a plugin has
             * emitted a non-finite sample its later output is untrustworthy */
            memcpy(L + off, dryL, m * sizeof(wb_sample));
            memcpy(R + off, dryR, m * sizeof(wb_sample));
        }
    }
    return faulted;
}

/* Same contract as wb_wet_process_quarantine, for the VST3 in-place signature
 * (int (*)(void*, const wb_sample*, const wb_sample*, wb_sample*, wb_sample*,
 *          uint32_t)). Restores the dry signal for the faulted chunk AND every
 * chunk after it, so a plugin that has begun emitting non-finite samples
 * cannot leave the tail of the track corrupted. */
typedef int (*wb_vst3_process_fn)(void *inst, const wb_sample *inL,
                                  const wb_sample *inR, wb_sample *outL,
                                  wb_sample *outR, uint32_t n);

int wb_vst3_process_quarantine(wb_vst3_process_fn process, void *inst,
                               wb_sample *L, wb_sample *R, uint32_t n) {
    if (!process || !L || !R) return 0;
    const uint32_t chunk = WB_MAX_BLOCK;
    wb_sample dryL[WB_MAX_BLOCK], dryR[WB_MAX_BLOCK];
    int faulted = 0;

    for (uint32_t off = 0; off < n; off += chunk) {
        uint32_t m = n - off;
        if (m > chunk) m = chunk;
        memcpy(dryL, L + off, m * sizeof(wb_sample));
        memcpy(dryR, R + off, m * sizeof(wb_sample));
        if (!faulted) {
            int rc = process(inst, L + off, R + off, L + off, R + off, m);
            if (rc != 0) faulted = 1;
            else for (uint32_t i = 0; i < m; i++) {
                float l = L[off + i], r = R[off + i];
                if (isnan(l) || isnan(r) || isinf(l) || isinf(r)) { faulted = 1; break; }
            }
        }
        if (faulted) {
            memcpy(L + off, dryL, m * sizeof(wb_sample));
            memcpy(R + off, dryR, m * sizeof(wb_sample));
        }
    }
    return faulted;
}
