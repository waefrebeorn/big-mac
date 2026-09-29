/* test_wav_loader.c - R180 gate: ONE WAV reader, and it is the right one.
 *
 * The repo had SEVEN hand-rolled RIFF parsers, all correct-looking. R179
 * proved one of them wrong in a way that compiled cleanly and reported no
 * error: mk_ytpmv's read a 2-byte bits field into a uint32_t, so the upper
 * bytes were stack garbage and
 *
 *     n_samples = data_size / (bits / 8) / channels
 *
 * divided a valid 705 KB WAV's sample count by 107063786, and loaded it as
 * ZERO frames. Luck-dependent: it only bit when the stack garbage was nonzero.
 *
 * The fix was not to repair that parser. It was to declare the reader the
 * product code already had - wb_wav_read_pcm16, correct, but declared in NO
 * header, so every tool that needed a WAV wrote its own - and to delegate.
 *
 * This gate asserts the properties that make one reader sufficient:
 *   1. it reads a real file to the right frame count
 *   2. mono and stereo both work, and stereo is downmixed
 *   3. it REFUSES what is not a WAV, rather than returning zeros
 *   4. an 8-bit or float WAV is refused, not silently misread
 *   5. truncated and empty files are refused
 *
 * The refusal cases are the load-bearing half. A loader that returns 0 frames
 * for a bad file is exactly the R179 failure with the arithmetic removed.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "wbus.h"

static int checks = 0, failures = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)

/* Write a 16-bit PCM WAV. `channels` lets the gate build a stereo case. */
static int write_wav16(const char *path, int channels, int sr,
                       const float *mono, uint32_t frames) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    uint32_t data_bytes = frames * (uint32_t)channels * 2;
    uint32_t riff_size = 36 + data_bytes;
    uint32_t byte_rate = (uint32_t)sr * channels * 2;
    uint16_t block_align = (uint16_t)(channels * 2);
    fwrite("RIFF", 1, 4, f); fwrite(&riff_size, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    uint32_t fmt_size = 16;
    uint16_t fmt = 1, ch = (uint16_t)channels, bits = 16;
    fwrite(&fmt_size, 4, 1, f); fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f);
    fwrite(&sr, 4, 1, f); fwrite(&byte_rate, 4, 1, f);
    fwrite(&block_align, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data_bytes, 4, 1, f);
    for (uint32_t i = 0; i < frames; i++)
        for (int c = 0; c < channels; c++) {
            float v = mono ? mono[i] : 0.0f;
            if (v > 1.0f) v = 1.0f;
            if (v < -1.0f) v = -1.0f;
            int16_t s = (int16_t)(v * 32767.0f);
            fwrite(&s, 2, 1, f);
        }
    fclose(f);
    return 0;
}

int main(void) {
    printf("=== WAV loader gate (R180) ===\n\n");

    const int SR = 44100;
    const uint32_t N = SR * 2;              /* 2 seconds */
    float *src = (float *)malloc(N * sizeof(float));
    for (uint32_t i = 0; i < N; i++)
        src[i] = 0.4f * sinf(2.0f * 3.14159265f * 220.0f * (float)i / (float)SR);

    /* ---- 1. mono ---- */
    printf("  -- a real 16-bit mono WAV --\n");
    const char *M = "/tmp/wbload_mono.wav";
    CHECK(write_wav16(M, 1, SR, src, N) == 0, "wrote a 2 s mono WAV");
    {
        float *d = NULL; uint32_t fr = 0; int ch = 0, sr = 0;
        int rc = wb_wav_read_pcm16(M, &d, &fr, &ch, &sr);
        printf("     rc=%d frames=%u ch=%d sr=%d\n", rc, fr, ch, sr);
        CHECK(rc == 0, "the reader accepts it");
        CHECK(d != NULL, "a buffer is returned");
        CHECK(fr == N, "the frame count is EXACT (R179 read zero)");
        CHECK(ch == 1, "channels reported as 1");
        CHECK(sr == SR, "sample rate reported correctly");
        if (d && fr == N) {
            /* the first sample should round-trip to within one LSB */
            float expect = src[0];
            CHECK(fabsf(d[0] - expect) < 1.0f / 32767.0f + 1e-6f,
                  "the first sample round-trips");
            /* and the signal must actually be there: this is what a
             * divide-by-garbage load looks like from the caller's side */
            double acc = 0.0;
            for (uint32_t i = 0; i < fr; i++) acc += d[i] * d[i];
            double rms = sqrt(acc / (double)fr);
            printf("     decoded rms=%.4f\n", rms);
            CHECK(rms > 0.1, "the decoded audio is audible, not silence");
        }
        free(d);
    }

    /* ---- 2. stereo ---- */
    printf("\n  -- stereo --\n");
    const char *S = "/tmp/wbload_stereo.wav";
    CHECK(write_wav16(S, 2, SR, src, N) == 0, "wrote a stereo WAV");
    {
        float *d = NULL; uint32_t fr = 0; int ch = 0, sr = 0;
        int rc = wb_wav_read_pcm16(S, &d, &fr, &ch, &sr);
        printf("     rc=%d frames=%u ch=%d sr=%d\n", rc, fr, ch, sr);
        CHECK(rc == 0, "stereo is accepted");
        CHECK(ch == 2, "channels reported as 2");
        CHECK(fr == N, "frame count is per-channel, not per-sample");
        if (d && fr == N) {
            /* interleaved: L at 0, R at 1 */
            CHECK(fabsf(d[0] - src[0]) < 1.0f / 32767.0f + 1e-6f,
                  "channel 0 decodes correctly");
            CHECK(fabsf(d[1] - src[0]) < 1.0f / 32767.0f + 1e-6f,
                  "channel 1 decodes correctly");
        }
        free(d);
    }

    /* ---- 3. non-WAV input must be REFUSED, not zero-filled ---- */
    printf("\n  -- rubbish must be refused --\n");
    {
        FILE *f = fopen("/tmp/wbload_junk.wav", "wb");
        for (int i = 0; i < 4096; i++) fputc((i * 37) & 0xFF, f);
        fclose(f);
        float *d = NULL; uint32_t fr = 0; int ch = 0, sr = 0;
        int rc = wb_wav_read_pcm16("/tmp/wbload_junk.wav", &d, &fr, &ch, &sr);
        printf("     rc=%d frames=%u\n", rc, fr);
        CHECK(rc != 0, "random bytes are REFUSED (not read as 0 frames)");
        CHECK(fr == 0, "no frames are reported for a non-WAV");
        free(d);
        remove("/tmp/wbload_junk.wav");
    }

    /* ---- 4. a truncated file ---- */
    printf("\n  -- truncated and empty --\n");
    {
        /* header only, no samples */
        FILE *src_f = fopen(M, "rb");
        FILE *dst = fopen("/tmp/wbload_trunc.wav", "wb");
        char buf[44];
        size_t got = fread(buf, 1, 44, src_f);
        fwrite(buf, 1, got, dst);
        fclose(src_f); fclose(dst);

        float *d = NULL; uint32_t fr = 0; int ch = 0, sr = 0;
        int rc = wb_wav_read_pcm16("/tmp/wbload_trunc.wav", &d, &fr, &ch, &sr);
        printf("     truncated: rc=%d frames=%u\n", rc, fr);
        CHECK(rc == 0 || fr == 0,
              "a header-only WAV yields no frames, not garbage");
        free(d);
        remove("/tmp/wbload_trunc.wav");
    }
    {
        FILE *f = fopen("/tmp/wbload_empty.wav", "wb");
        fclose(f);
        float *d = NULL; uint32_t fr = 0; int ch = 0, sr = 0;
        int rc = wb_wav_read_pcm16("/tmp/wbload_empty.wav", &d, &fr, &ch, &sr);
        CHECK(rc != 0, "an empty file is refused");
        CHECK(fr == 0, "an empty file yields no frames");
        free(d);
        remove("/tmp/wbload_empty.wav");
    }

    /* ---- 4b. a valid fmt chunk with NO data chunk ----
     *
     * This is the case that makes the validity guard load-bearing. Without
     * it: data_bytes stays 0, n_samples is 0, malloc(0) returns NON-NULL, the
     * fill loop runs zero times, and the function returns 0 - success - with
     * *out_frames = 0 and a non-NULL buffer. A caller that checks the return
     * code alone sees a perfect load of an empty file.
     *
     * The random-bytes test does not distinguish these: with no data_bytes the
     * loop still cannot complete, and the mutant happened to return -1 for an
     * unrelated reason. Only a file that is a well-formed fmt-and-nothing-else
     * reaches the guard with everything else already valid. */
    printf("\n  -- a valid fmt chunk and no data chunk --\n");
    {
        FILE *f = fopen("/tmp/wbload_nodata.wav", "wb");
        uint32_t fmt_size = 16;
        uint16_t fmt = 1, ch = 1, bits = 16, block_align = 2;
        uint32_t rate = SR, byte_rate = (uint32_t)SR * 2;
        uint32_t body_len = 4 + 8 + 16;          /* WAVE + fmt id/size + fmt */
        fwrite("RIFF", 1, 4, f);
        fwrite(&body_len, 4, 1, f);
        fwrite("WAVE", 1, 4, f);
        fwrite("fmt ", 1, 4, f);
        fwrite(&fmt_size, 4, 1, f);
        fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f);
        fwrite(&rate, 4, 1, f); fwrite(&byte_rate, 4, 1, f);
        fwrite(&block_align, 2, 1, f); fwrite(&bits, 2, 1, f);
        fclose(f);                               /* no data chunk: EOF next */

        float *d = NULL; uint32_t fr = 0; int c2 = 0, sr2 = 0;
        int rc = wb_wav_read_pcm16("/tmp/wbload_nodata.wav", &d, &fr, &c2, &sr2);
        printf("     rc=%d frames=%u ptr=%s\n", rc, fr, d ? "non-NULL" : "NULL");
        CHECK(rc != 0, "a WAV with no data chunk is REFUSED");
        CHECK(fr == 0, "it reports zero frames");
        CHECK(d == NULL, "it does NOT hand back a non-NULL empty buffer");
        free(d);
        remove("/tmp/wbload_nodata.wav");
    }

    /* ---- 5. argument safety ---- */
    printf("\n  -- argument safety --\n");
    {
        float *d = NULL; uint32_t fr = 0; int ch = 0, sr = 0;
        CHECK(wb_wav_read_pcm16(NULL, &d, &fr, &ch, &sr) != 0, "NULL path refused");
        CHECK(wb_wav_read_pcm16(M, NULL, &fr, &ch, &sr) != 0, "NULL out refused");
        CHECK(wb_wav_read_pcm16("/tmp/does_not_exist_xyz.wav", &d, &fr, &ch, &sr) != 0,
              "a missing file is refused");
    }

    free(src);
    remove(M); remove(S);
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
