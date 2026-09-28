/* wbus_yin.h — YIN pitch detection (de Cheveigné & Kawahara, JASA 2002).
 *
 * R160: this was previously a private symbol. Every caller hand-wrote
 * `extern float wb_yin_pitch(...)` in its own .c file (wb_pitch_shift.c,
 * wb_pitch_correct.c, wb_audio_to_midi.c, tools/analyze_samples.c) and
 * tools/test_yin.c re-declared wb_yin_cfg by hand, so any change to the
 * struct silently desynced the test. One declaration, in one place.
 *
 * Note: wb_yin.c currently exposes the functions as plain externs rather than
 * through this header, but the definitions are compatible, so linking works.
 */
#ifndef WBUS_YIN_H
#define WBUS_YIN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t sr;                    /* sample rate of the input buffer      */
    float    threshold;             /* CMND absolute threshold for the dip   */
    int      min_tau;               /* smallest lag considered (~max f0)    */
    int      max_tau;               /* largest lag considered  (~min f0)    */
    /* R160: CMND value at the chosen lag. This IS the aperiodicity measure
     * YIN is defined around: near 0 = strongly periodic, near 1 = no
     * periodicity. A frame with dn >= this is reported as UNVOICED (0.0 Hz)
     * rather than returning whatever period the curve happened to offer.
     * Set 0.0 to disable the check (the pre-R160 behaviour). */
    float    voicing_threshold;     /* recommended 0.15 */
} wb_yin_cfg;

/* Detect pitch. Returns Hz, or 0.0 if the frame is unvoiced/invalid. */
float wb_yin_detect(const float *buf, int n, const wb_yin_cfg *cfg);

/* Convenience: default config, voicing-gated. Returns Hz or 0.0. */
float wb_yin_pitch(const float *buf, int n, uint32_t sr);

/* R160: as wb_yin_pitch(), but also reports the CMND value at the chosen lag
 * (0 = perfectly periodic, 1 = no periodicity). Use this when you need to
 * distinguish "confidently pitched" from "guessed a period in noise".
 * Does NOT apply the voicing gate; inspect out_conf yourself. */
float wb_yin_pitch_conf(const float *buf, int n, uint32_t sr, float *out_conf);

#ifdef __cplusplus
}
#endif

#endif /* WBUS_YIN_H */
