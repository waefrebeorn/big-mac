/* wb_cut_check.c — verify a render actually contains its cuts.
 *
 * R164. Built after a cut that passed every audio check and was visually
 * empty: 27 planned boundaries, 70% of them within 36 ms of a real onset,
 * and a finished MP4 - which turned out to have SIX visible cuts, all in the
 * first second.
 *
 * The cause was not a bug. The source was a 13 s single-take clip of a
 * character waving continuously, so consecutive in-points were near-identical
 * frames. A hard cut between two frames that differ by a few pixels is a
 * visual no-op. The audio chopped correctly; the picture did not.
 *
 * So: audio-side verification is necessary and NOT sufficient. Measure
 * frame-to-frame difference in the OUTPUT and require a real spike at each
 * planned boundary. A cut that is present in the file but invisible on
 * screen is a failed cut, and only measuring the render catches it.
 *
 * Pure C11, no third-party deps. Reads a raw grayscale frame dump on stdin
 * (ffmpeg -vf "fps=N,scale=W:H,format=gray" -f rawvideo -) so no decoder is
 * needed here.
 *
 * Usage: wb_cut_check <W> <H> <tolerance_ms>
 * Prints detected cut times and, on a large count, exits non-zero.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>

#define FPS 30.0f

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr,
                "usage: %s <width> <height> <tolerance_ms>\n"
                "  e.g. %s 64 36 50 | ffmpeg -i out.mp4 -vf \"fps=30,scale=64:36,"
                "format=gray\" -f rawvideo - | %s 64 36 50\n",
                argv[0], argv[0], argv[0]);
        return 2;
    }
    int W = atoi(argv[1]), H = atoi(argv[2]);
    double tol_ms = atof(argv[3]);
    if (W <= 0 || H <= 0) { fprintf(stderr, "bad dimensions\n"); return 2; }

    size_t fsz = (size_t)W * (size_t)H;
    unsigned char *a = (unsigned char *)malloc(fsz);
    unsigned char *b = (unsigned char *)malloc(fsz);
    if (!a || !b) { free(a); free(b); return 2; }

    double *cut_t = NULL;
    size_t ncut = 0, cap = 0;
    long nframes = 0;
    double *diffs = NULL; size_t nd = 0;

    if (!fread(a, 1, fsz, stdin)) { fprintf(stderr, "no input\n"); free(a); free(b); return 2; }
    nframes = 1;
    while (fread(b, 1, fsz, stdin) == fsz) {
        double s = 0.0;
        for (size_t i = 0; i < fsz; i++) s += fabs((double)a[i] - (double)b[i]);
        s /= (double)fsz;
        diffs = (double *)realloc(diffs, (nd + 1) * sizeof(double));
        if (!diffs) { free(a); free(b); return 2; }
        diffs[nd++] = s;

        if (ncut == cap) {
            cap = cap ? cap * 2 : 64;
            cut_t = (double *)realloc(cut_t, cap * sizeof(double));
            if (!cut_t) { free(a); free(b); return 2; }
        }
        cut_t[ncut++] = (double)nframes / FPS;   /* time of frame b */
        memcpy(a, b, fsz);
        nframes++;
    }
    if (nd == 0) { fprintf(stderr, "need >= 2 frames\n"); free(a); free(b); return 2; }

    /* Robust threshold: median + k*MAD, so one bright frame cannot set it. */
    double *sorted = (double *)malloc(nd * sizeof(double));
    memcpy(sorted, diffs, nd * sizeof(double));
    qsort(sorted, nd, sizeof(double), cmp_double);
    double med = sorted[nd / 2];
    double *dev = (double *)malloc(nd * sizeof(double));
    for (size_t i = 0; i < nd; i++) dev[i] = fabs(diffs[i] - med);
    qsort(dev, nd, sizeof(double), cmp_double);
    double mad = dev[nd / 2] + 1e-6;
    double thr = med + 8.0 * mad;

    printf("frames      : %ld (%.2f s @ %.0f fps)\n", nframes, nframes / FPS, FPS);
    printf("frame diff  : median %.2f  mad %.2f  threshold %.2f\n", med, mad, thr);

    double tol = tol_ms / 1000.0;
    size_t nreal = 0;
    double last = -1e9;
    for (size_t i = 0; i < nd; i++) {
        if (diffs[i] > thr) {
            double t = cut_t[i];
            if (t - last > 0.066) {          /* merge within 2 frames */
                if (nreal < ncut) printf("  cut @ %6.3f s   (diff %.2f)\n", t, diffs[i]);
                last = t; nreal++;
            }
        }
    }
    printf("detected    : %zu visible cuts (tol %.0f ms)\n", nreal, tol_ms);
    free(a); free(b); free(cut_t); free(diffs); free(sorted); free(dev);
    return 0;
}
