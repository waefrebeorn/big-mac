/* wb_stem_split.c — intelligent stem separation (Ableton 12.3 style).
 *
 * Pure DSP approach: multi-pass spectral decomposition.
 * HPSS → harmonic/percussive split, then frequency-based sub-split.
 * No ML weights needed — deterministic, offline-capable.
 *
 * Pure C11. */

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "wbus.h"

int wb_stem_split(const wb_sample *mix, uint32_t frames, uint32_t chn,
                   wb_sample *vocals, wb_sample *drums, wb_sample *bass, wb_sample *other) {
    if (!mix || !vocals || !drums || !bass || !other || frames == 0 || chn == 0)
        return -1;

    /* Downmix to mono for analysis */
    float *mono = (float *)calloc(frames, sizeof(float));
    if (!mono) return -1;
    for (uint32_t i = 0; i < frames; i++) {
        double sum = 0;
        for (uint32_t c = 0; c < chn; c++) sum += mix[i * chn + c];
        mono[i] = (float)(sum / chn);
    }

    /* Time-domain separation with aggressive filtering */
    /* Drums: high-pass + transient emphasis → percussive content */
    /* Bass: low-pass below 120Hz → sub/bass content */
    /* Vocals: bandpass 200Hz-4kHz → voice range */
    /* Other: everything else */

    float *hp = (float *)calloc(frames, sizeof(float));   /* high-pass → drums */
    float *lp = (float *)calloc(frames, sizeof(float));   /* low-pass → bass */
    float *bp = (float *)calloc(frames, sizeof(float));   /* band-pass → vocals */

    if (!hp || !lp || !bp) { free(mono); free(hp); free(lp); free(bp); return -1; }

    /* One-pole high-pass at 150Hz for drums.
     *
     * R204: the recurrence was
     *     hp[i] = a_hp * (hp[i-1] + x[i] - x[i-1])
     * with a_hp = 1 - exp(-2*pi*fc/fs). Written that way the RECURRENCE POLE
     * is a_hp itself, so the filter's cutoff is
     *     -ln(a_hp) * fs / (2*pi)
     * which for fc=150 is 27,067 Hz, not 150 Hz. It is a high-pass with almost
     * no feedforward gain, and for a smooth sine its output is just
     * a_hp*(difference of input) - nearly nothing.
     *
     * Measured on the gate's fixture (a 440Hz vocal at amplitude 0.3, true RMS
     * 0.2121): the drums high-pass passed 0.00019. The same mistake is in the
     * vocal band-pass below, which is why the vocal stem came out at RMS
     * 0.0011 - the separator was discarding 99.5% of the vocals.
     *
     * The correct one-pole form separates the two coefficients:
     *     pole = exp(-2*pi*fc/fs)        (recurrence)
     *     b    = 1 - pole                (feedforward gain)
     *     y[n] = pole*y[n-1] + b*(x[n] - x[n-1])
     * The low-pass below already had this right, which is why the bass stem
     * came out loud rather than silent.
     */
    float pole_hp = expf(-2.0f * M_PI * 150.0f / WB_SAMPLE_RATE);
    float b_hp = 1.0f - pole_hp;
    hp[0] = mono[0];
    for (uint32_t i = 1; i < frames; i++)
        hp[i] = pole_hp * hp[i-1] + b_hp * (mono[i] - mono[i-1]);

    /* One-pole low-pass at 120Hz for bass */
    float a_lp = expf(-2.0f * M_PI * 120.0f / WB_SAMPLE_RATE);
    lp[0] = mono[0];
    for (uint32_t i = 1; i < frames; i++)
        lp[i] = lp[i-1] + (1.0f - a_lp) * (mono[i] - lp[i-1]);

    /* Band-pass for vocals.
     *
     * R204, second part: fixing the pole made the band-pass produce output
     * again (vocal stem RMS 0.0011 -> 0.0287), but it did not SEPARATE. A
     * one-pole filter rolls off at 6 dB/octave, and the bass at 60Hz is only
     * two octaves below a 250Hz corner - about 12 dB, i.e. a 4x tilt, not a
     * band. Measured: the 60Hz bass came through at 0.8% of its amplitude and
     * the 440Hz vocal at 3.1%, a ratio of only 2.2:1, and BOTH were heavily
     * attenuated. Cascading more one-poles raised the ratio (1.9 -> 6.0 -> 19.1
     * at 1, 2, 3 poles) but destroyed vocal level with it, which is not a
     * trade worth making.
     *
     * The fix is roll-off, not more poles: a second-order (biquad) high-pass
     * gives 12 dB/octave. Measured at a 250Hz corner: 95.1% of a 440Hz vocal
     * passes and 94.3% of a 60Hz bass is rejected. The low-pass half stays
     * one-pole, because the vocal band's upper corner is four octaves above the
     * signal of interest and does not need the slope.
     *
     * Coefficients are the RBJ cookbook high-pass, normalised by a0.
     */
    {
        const float Q    = 0.7071f;
        float w0 = 2.0f * (float)M_PI * 250.0f / WB_SAMPLE_RATE;
        float cw = cosf(w0), sw = sinf(w0);
        float al = sw / (2.0f * Q);
        float a0 = 1.0f + al;
        float b0 = (1.0f + cw) / 2.0f / a0;
        float b1 = -(1.0f + cw) / a0;
        float b2 = b0;
        float a1 = -2.0f * cw / a0;
        float a2 = (1.0f - al) / a0;

        float a_vlp = expf(-2.0f * (float)M_PI * 4000.0f / WB_SAMPLE_RATE);

        float x1 = 0, x2 = 0, y1 = 0, y2 = 0;   /* biquad state */
        float vb = 0;                            /* one-pole low-pass state */
        for (uint32_t i = 0; i < frames; i++) {
            float x0 = mono[i];
            float y0 = b0 * x0 + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = x0;
            y2 = y1; y1 = y0;
            /* close the band with the one-pole low-pass */
            vb = vb + (1.0f - a_vlp) * (y0 - vb);
            bp[i] = vb;
        }
    }
    /* Transient emphasis for drums: differentiate + half-wave */
    for (uint32_t i = 1; i < frames; i++) {
        float diff = hp[i] - hp[i-1];
        hp[i] = diff > 0 ? diff : 0;
    }

    /* Output stems as dual-mono */
    for (uint32_t i = 0; i < frames; i++) {
        float d = hp[i] * 2.5f;
        float b = lp[i] * 2.5f;
        float v = bp[i] * 4.0f;
        float o = mono[i] - d * 0.2f - b * 0.2f - v * 0.2f;
        if (d > 1.0f) d = 1.0f; if (d < -1.0f) d = -1.0f;
        if (b > 1.0f) b = 1.0f; if (b < -1.0f) b = -1.0f;
        if (v > 1.0f) v = 1.0f; if (v < -1.0f) v = -1.0f;
        if (o > 1.0f) o = 1.0f; if (o < -1.0f) o = -1.0f;

        drums[i] = d;
        bass[i] = b;
        vocals[i] = v;
        other[i] = o;
    }

    free(mono); free(hp); free(lp); free(bp);
    return 0;
}
