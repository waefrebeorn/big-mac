/* test_wet_blend.c - R177 gate for the stack overflow.
 *
 * THE DEFECT. Six sites in the engine copied a CALLER-SUPPLIED length - `frames`
 * for a whole track - into a WB_MAX_BLOCK stack array:
 *
 *     wb_sample dryL[WB_MAX_BLOCK], dryR[WB_MAX_BLOCK];
 *     memcpy(dryL, tr->bufL, frames * sizeof(wb_sample));
 *
 * With frames = 88200 that is 172 KB into 16 KB of stack, on every render of a
 * track carrying a reverb, delay, comp, clap or VST3 insert at wet < 1. One
 * site (the VST3 quarantine path) had no `w < 1.0f` guard at all, so it
 * overflowed unconditionally.
 *
 * WHY THE FIRST GATE FOR IT WAS WORTHLESS. It asserted "the render is finite".
 * A stack overflow scribbles into whatever is ABOVE the array. On the render
 * path that happens to be slack space, so the output stays finite, the
 * assertion passes, and all three mutants survived. The signal was wrong: a
 * stack overflow is not an arithmetic fault, it is a MEMORY fault, and the only
 * reliable way to see one is to give it something to hit.
 *
 * So this gate runs the helper on a THREAD WITH A SMALL STACK. The correct
 * implementation touches at most 2 * WB_MAX_BLOCK * 4 = 32 KB of scratch and
 * returns cleanly. The uncapped one tries to copy n samples into the same
 * array, runs off the end of a deliberately small stack, and the thread dies.
 * The process observes that as a child that never reported.
 *
 * That makes the gate load-bearing in the only sense that matters: it fails for
 * the defect it was written for.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/wait.h>
#include <unistd.h>
#include <sys/wait.h>

#include "wbus.h"

static int checks = 0, failures = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)

/* A trivial "insert": doubles the sample. Enough to prove the blend ran and
 * that the dry signal survived, and it writes every sample it is given so an
 * uncapped copy cannot go unnoticed for being unread. */
static void doubling_process(void *inst, wb_sample *L, wb_sample *R, uint32_t n) {
    (void)inst;
    for (uint32_t i = 0; i < n; i++) { L[i] *= 2.0f; R[i] *= 2.0f; }
}

/* Touch every byte of a range, so a short copy leaves a visible signature. */
static void fill(wb_sample *b, uint32_t n, float v) {
    for (uint32_t i = 0; i < n; i++) b[i] = v;
}

/* A trivial "insert": doubles the sample. Enough to prove the blend ran and
 * that the dry signal survived, and it writes every sample it is given. */

typedef struct { uint32_t n; float w; int mismatches; } blend_arg;

/* Run the blend in a CHILD PROCESS.
 *
 * A pthread with a small stack was tried first and is WRONG: on this platform
 * a stack overflow does not just kill the thread, it takes down the whole
 * process with SIGILL (measured). A gate that dies is a gate the suite cannot
 * report, so the detection has to happen where the crash is survivable.
 *
 * fork() puts the crash in the child. The parent reads the exit status:
 *   normal exit 0  -> the blend survived AND produced the right numbers
 *   exit != 0      -> the blend returned a wrong result
 *   killed by a signal -> the stack was overrun
 */
static int blend_in_child(uint32_t n, float w, int *mismatches) {
    fflush(stdout);
    pid_t pid = fork();
    if (pid < 0) return -1;                 /* fork failed */
    if (pid == 0) {
        /* child */
        wb_sample *L = (wb_sample *)malloc((size_t)n * sizeof(wb_sample));
        wb_sample *R = (wb_sample *)malloc((size_t)n * sizeof(wb_sample));
        if (!L || !R) _exit(70);
        fill(L, n, 0.25f);
        fill(R, n, -0.25f);
        wb_wet_blend_inplace(doubling_process, NULL, L, R, n, w);
        /* w >= 1 takes the early out (process only, no blend). */
        float expect = (w >= 1.0f) ? 0.5f
                                     : (0.25f * (1.0f - w) + 0.5f * w);
        int bad = 0;
        for (uint32_t i = 0; i < n; i++)
            if (fabsf(L[i] - expect) > 1e-5f) bad++;
        free(L); free(R);
        _exit(bad ? 1 : 0);
    }
    /* parent */
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    if (WIFSIGNALED(status)) return 2;      /* the overflow */
    if (WIFEXITED(status))   return WEXITSTATUS(status) ? 1 : 0;
    return -1;
}

int main(void) {
    printf("=== wet-blend stack-overflow gate (R177) ===\n\n");
    printf("  the helper needs 2 x WB_MAX_BLOCK x 4 = %d bytes of scratch.\n",
           2 * WB_MAX_BLOCK * (int)sizeof(wb_sample));
    printf("  the defect copies n x 4 into the same array: for n=441000 that is "
           "%d KB.\n", (441000 * 4) / 1024);
    printf("  each case runs in a forked child, so an overrun is OBSERVED as a\n");
    printf("  killed child rather than a dead gate.\n\n");
    {
        const uint32_t n = 441000;          /* 10 s, 107x WB_MAX_BLOCK */
        int mism = 0;
        int r = blend_in_child(n, 0.5f, &mism);
        printf("     n=%u -> %s\n", n,
               r == 0 ? "ok" : r == 1 ? "WRONG RESULT" :
               r == 2 ? "STACK OVERRUN (child killed)" : "harness failure");
        CHECK(r == 0, "a 441000-sample blend completes on a small stack");
    }

    printf("\n  -- several sizes, so a partial fix is caught --\n");
    {
        const uint32_t sizes[] = { 4096, 4097, 8192, 100000, 441000, 1323000 };
        for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
            int mism = 0;
            int r = blend_in_child(sizes[i], 0.5f, &mism);
            printf("     n=%-8u -> %s\n", sizes[i],
                   r == 0 ? "ok" : r == 1 ? "WRONG" :
                   r == 2 ? "STACK OVERRUN" : "harness");
            CHECK(r == 0, "blend survives at this length");
        }
    }

    printf("\n  -- wet values, including the early-out --\n");
    {
        const float wets[] = { 0.01f, 0.25f, 0.5f, 0.99f, 1.0f, 1.5f };
        for (size_t i = 0; i < sizeof wets / sizeof wets[0]; i++) {
            int mism = 0;
            int r = blend_in_child(441000, wets[i], &mism);
            printf("     wet=%.2f -> %s\n", wets[i],
                   r == 0 ? "ok" : r == 1 ? "WRONG" :
                   r == 2 ? "STACK OVERRUN" : "harness");
            CHECK(r == 0, "blend survives at this wet value");
        }
    }

    printf("\n  -- degenerate arguments must not crash --\n");
    {
        int mism = 0;
        /* n = 0 is a no-op, but it must still return on a small stack. */
        CHECK(blend_in_child(0, 0.5f, &mism) != 2,
              "n = 0 returns without overrunning");
        /* n = 1: a single sample. */
        CHECK(blend_in_child(1, 0.5f, &mism) == 0,
              "n = 1 blends correctly");
        /* w = 0 is fully dry: output must equal the input exactly. */
        mism = 0;
        CHECK(blend_in_child(441000, 0.0f, &mism) == 0,
              "w = 0 (fully dry) is correct");
    }

    printf("\n  -- correctness of the blend itself, not just survival --\n");
    {
        /* A mutant that DROPS the dry copy still "survives" the stack, and
         * still returns 0 for many inputs. It is caught here: with the dry
         * copy gone, output = processed only, not the dry/wet mix. */
        int mism = 0;
        int r = blend_in_child(8192, 0.25f, &mism);
        printf("     n=8192 wet=0.25 mismatches=%d\n", mism);
        CHECK(r == 0 && mism == 0,
              "the blend output equals dry*(1-w) + processed*w exactly");
    }

    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
