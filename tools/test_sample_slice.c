/* R186 gate: the sample slicer must actually slice.
 *
 * R182 found that wb_sample_slice printed "4 segments written" and wrote zero.
 * The report was fixed, and the slicer itself was deliberately left alone
 * because the threshold had never been measured. It has now been measured, and
 * three defects were fixed. This gate keeps them fixed.
 *
 * Fixtures are SYNTHESIZED here so the gate is hermetic - no library files, no
 * network, nothing to provision. The two cases are the two real failure modes
 * measured against actual library samples in R186:
 *
 *   A. a 0.7 s tone whose peak never reaches twice its own median. Under the
 *      old `median * 2.0` rule, ZERO windows qualified and the tool reported
 *      "1 candidate, none long enough". This is the case the fix addresses.
 *   B. two bursts separated by a long silence. The old code emitted ONE
 *      segment spanning the silence; the fix emits two.
 *
 * A sustained tone is the hard case for any energy slicer: the whole file is
 * loud, so "loud" selects everything. That is why the threshold has to come
 * from the distribution's upper decile rather than a multiple of the median.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int checks = 0, failures = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)

#define SR 44100

static void wr_wav(const char *path, float *a, int n) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    /* RIFF size counts everything after the size field: the 8-byte WAVE, the
     * 24-byte fmt chunk and the 8-byte data header, then the samples. */
    int32_t dsz = n * 2;
    int32_t rn  = 4 + (8 + 16) + (8 + dsz);   /* 'WAVE' + fmt + data */
    fwrite("RIFF", 1, 4, f); fwrite(&rn, 4, 1, f); fwrite("WAVE", 1, 4, f);
    /* A RIFF chunk is a 4-byte id then a 4-byte SIZE, then the payload.
     * R186 wrote `fmt ` and went straight into the payload, so the reader
     * consumed the first four payload bytes as the chunk size - 65537, from
     * the little-endian bytes 01 00 01 00. The file was structurally
     * invalid and the shared reader correctly refused it. */
    int32_t fsz = 16;
    fwrite("fmt ", 1, 4, f); fwrite(&fsz, 4, 1, f);
    /* The fmt chunk is 16 bytes and its fields are NOT all 4 bytes:
     *   uint16 format, uint16 channels, uint32 rate,
     *   uint32 byteRate, uint16 blockAlign, uint16 bitsPerSample.
     * Writing them as five 4-byte ints shifts every field after `format`,
     * which is why the first version of this fixture produced a file the
     * shared reader refused. */
    uint16_t fmt = 1, ch = 1, bl = 2, bits = 16;
    uint32_t sr = SR, byt = SR * 2;
    fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f);
    fwrite(&byt, 4, 1, f); fwrite(&bl, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data",1,4,f); fwrite(&dsz,4,1,f);
    for (int i = 0; i < n; i++) {
        float v = a[i]; if (v > 1) v = 1; if (v < -1) v = -1;
        int16_t s = (int16_t)(v * 32000);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
}

/* Fixture A: sustained material. Uniform energy, a decaying tail, a dip. */
static void fx_sustained(const char *path) {
    int n = SR * 7 / 10;
    float *a = calloc(n, sizeof(float));
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float env = 0.5f + 0.12f * sinf(2.0f * 3.14159f * 3.0f * t);  /* +/-12% */
        if (i > n*6/10 && i < n*7/10) env *= 0.35f;                  /* a dip */
        a[i] = env * 0.6f * sinf(2.0f * 3.14159f * 220.0f * t);
    }
    wr_wav(path, a, n); free(a);
}

/* Fixture B: two bursts separated by a 200 ms silence. */
static void fx_two_bursts(const char *path) {
    int n = SR * 2;
    float *a = calloc(n, sizeof(float));
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float env = 0.0f;
        if (i < SR * 3 / 10)       env = 0.9f;      /* burst 1: 0.00-0.30 s */
        if (i > SR * 5 / 10 && i < SR * 9 / 10)    /* burst 2: 0.50-0.90 s */
            env = 0.9f;
        a[i] = env * sinf(2.0f * 3.14159f * 330.0f * t) * 0.7f;
    }
    wr_wav(path, a, n); free(a);
}

static int count_wavs(const char *prefix) {
    char cmd[512];
    snprintf(cmd, sizeof cmd,
             "ls %s_*.wav 2>/dev/null | wc -l", prefix);
    FILE *p = popen(cmd, "r");
    int c = 0;
    if (p) { if (fscanf(p, "%d", &c) != 1) c = 0; pclose(p); }
    return c;
}

static long total_bytes(const char *prefix) {
    char cmd[512];
    snprintf(cmd, sizeof cmd,
             "cat %s_*.wav 2>/dev/null | wc -c", prefix);
    FILE *p = popen(cmd, "r");
    long c = 0;
    if (p) { if (fscanf(p, "%ld", &c) != 1) c = 0; pclose(p); }
    return c;
}

static int index_rows(const char *prefix) {
    char cmd[512];
    snprintf(cmd, sizeof cmd, "tail -n +2 %s_index.csv 2>/dev/null | wc -l", prefix);
    FILE *p = popen(cmd, "r");
    int c = 0;
    if (p) { if (fscanf(p, "%d", &c) != 1) c = 0; pclose(p); }
    return c;
}

static void rm_prefix(const char *prefix) {
    char cmd[512];
    snprintf(cmd, sizeof cmd, "rm -f %s_*.wav %s_index.csv", prefix, prefix);
    if (system(cmd) != 0) { /* best effort */ }
}

static int run_slice(const char *in, const char *prefix, char *out, size_t outn) {
    char cmd[900];
    snprintf(cmd, sizeof cmd, "./build/wb_sample_slice %s %s 2>&1", in, prefix);
    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    size_t got = fread(out, 1, outn - 1, p);
    out[got] = '\0';
    int rc = pclose(p);
    return WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
}

int main(void) {
    printf("=== sample-slicer gate (R186) ===\n\n");
    const char *A = "/tmp/r186_sustained.wav";
    const char *B = "/tmp/r186_bursts.wav";
    const char *pa = "/tmp/r186_sa";
    const char *pb = "/tmp/r186_sb";
    rm_prefix(pa); rm_prefix(pb);

    fx_sustained(A);
    fx_two_bursts(B);
    CHECK(access(A, R_OK) == 0, "fixture A (sustained) was written");
    CHECK(access(B, R_OK) == 0, "fixture B (two bursts) was written");

    char out[4096];

    /* ---- A: sustained material must yield at least one segment ---- */
    int rca = run_slice(A, pa, out, sizeof out);
    printf("  A: %s", out);
    int na = count_wavs(pa), ra = index_rows(pa);
    long ba = total_bytes(pa);
    printf("     -> %d files, %d index rows, %ld bytes\n", na, ra, ba);
    CHECK(rca == 0, "sustained material exits cleanly");
    /* The defect produced ZERO files. This is the assertion the old code fails. */
    CHECK(na > 0, "a threshold derived from the distribution detects sustained material");
    CHECK(ra == na, "the index has exactly one row per written segment");
    CHECK(ba > 44, "the written WAVs contain audio, not just headers");
    if (strstr(out, "of 0 ") == NULL && na > 0)
        printf("  [PASS] the report says what it wrote\n");
    else
        CHECK(0, "the report says what it wrote");

    /* ---- B: two bursts must NOT become one segment spanning the silence ---- */
    int rcb = run_slice(B, pb, out, sizeof out);
    printf("  B: %s", out);
    int nb = count_wavs(pb);
    long bb = total_bytes(pb);
    printf("     -> %d files, %ld bytes\n", nb, bb);
    CHECK(rcb == 0, "two-burst material exits cleanly");
    /* The defect emitted ONE segment spanning both bursts. Two bursts
     * separated by a 200 ms pause with min-gap 80 ms must come out as two. */
    CHECK(nb >= 2, "two bursts separated by silence yield two segments, not one long one");
    CHECK(bb > 88, "both segments contain audio");

    /* M2 is NOT visible in the file COUNT - the defect still produced two
     * files. It is visible in the BOUNDARIES: the first segment ends at
     * 0.520 s (spanning the 200 ms silence) instead of 0.280 s. So the gate
     * reads the index and checks the durations against the fixture. */
    {
        FILE *ix = fopen("/tmp/r186_sb_index.csv", "r");
        double d0 = -1, d1 = -1, e0 = -1;
        if (ix) {
            char line[512];
            if (fgets(line, sizeof line, ix)) {          /* header */
                if (fgets(line, sizeof line, ix)) {      /* first segment */
                    int idx; double st, en, dur, rms; char fn[256];
                    if (sscanf(line, "%d,%lf,%lf,%lf,%lf,%255s",
                               &idx, &st, &en, &dur, &rms, fn) == 6) {
                        d0 = dur; e0 = en;
                    }
                    if (fgets(line, sizeof line, ix)) {
                        if (sscanf(line, "%d,%lf,%lf,%lf,%lf,%255s",
                                   &idx, &st, &en, &dur, &rms, fn) == 6) d1 = dur;
                    }
                }
            }
            fclose(ix);
        }
        printf("     segment durations: %.3f s, %.3f s (first ends at %.3f s)\n",
               d0, d1, e0);
        /* burst 1 is 0.00-0.30 s; a 10 ms window trim is expected. */
        CHECK(d0 > 0.15 && d0 < 0.40,
              "the first segment covers burst 1, not the silence after it");
        CHECK(e0 < 0.45,
              "the first segment ENDS before the 0.50 s silence starts");
    }

    /* ---- the report must not claim more than it wrote ---- */
    {
        /* The line is "Sliced <in>: N of M segments written". N is the number
         * WRITTEN and must equal the number of files on disk. M is the number
         * of candidates, which may legitimately exceed N. Parsing the wrong
         * integer here produced a false failure on correct behaviour. */
        int claimed = -1;
        const char *w = strstr(out, "segments written");
        const char *c1 = w ? strstr(out, ": ") : NULL;
        if (c1) claimed = atoi(c1 + 2);
        printf("     reported %d written, %d files on disk\n", claimed, nb);
        CHECK(claimed == nb, "the reported count equals the number of files on disk");
    }

    rm_prefix(pa); rm_prefix(pb);
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
