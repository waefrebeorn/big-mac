#!/usr/bin/env python3
"""
R153 reference: barwise music structure segmentation.

Implements the pipeline described in docs/R153-msa-lyric-video-align.md with the
measured parameters, so the numbers in that document are checkable rather than
decorative:

  1. barwise TF features      (80 log-mel, 96 frames/bar)
  2. RBF self-similarity      (gamma = 1/(2*sigma), sigma = std of pairwise sq. L2)
  3. CBM boundary DP          (7-band kernel, modulo-8 penalty, lambda = 0.04)
  4. Foote novelty            (checkerboard kernel, bar-synchronous, size 16) for comparison
  5. LSD spectral clustering  (McFee & Ellis) -> A/B/C labels

Deps: numpy, scipy only. Reads a WAV via the stdlib `wave` module (PCM16/24/32),
or synthesises a test track if given --self-test.

Run:
    python3 docs/R153_msa_reference.py --self-test
    python3 docs/R153_msa_reference.py track.wav --bpm 140 --bars-per-beat 4

Tested on: numpy 2.5.2, scipy 1.18.1, Python 3.11.
"""

import argparse
import sys
import wave

import numpy as np

try:
    from scipy.ndimage import median_filter
    from scipy.sparse.csgraph import laplacian
    from scipy.linalg import eigh
except ImportError:  # pragma: no cover
    sys.exit("needs scipy")


# ---------------------------------------------------------------------------
# parameters, all from R153 (cited in the doc)
# ---------------------------------------------------------------------------

N_MEL = 80            # log-mel coefficients per bar
FRAMES_PER_BAR = 96   # time frames flattened into the bar descriptor
KERNEL_BANDS = 7      # CBM band kernel: 1 <= |i-j| <= 7
PENALTY_LAMBDA = 0.04 # CBM modulo-8 balance weight
MAX_SEG_BARS = 32     # CBM max admissible segment length
MODULO_TARGET = 8     # modal section length in bars (RWC-Pop, SALAMI)

FOOTE_KERNEL = 16     # bar-synchronous Foote kernel size (MSAF uses 66 for beats)
FOOTE_VAR = 0.5       # Gaussian taper parameter

LSD_WIDTH = 3         # recurrence_matrix band width
LSD_MEDIAN = (1, 7)   # median filter on the recurrence matrix
LSD_EVEC_MEDIAN = (9, 1)

SR = 22050            # analysis rate (essentia rhythm stack wants 44.1k, but we
                      # do our own framing, so this is a free choice)


# ---------------------------------------------------------------------------
# audio
# ---------------------------------------------------------------------------

def load_wav(path):
    """Read a PCM wav file as float64 mono in [-1, 1]."""
    with wave.open(path, "rb") as w:
        n_ch, sw, sr, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        raw = w.readframes(n)
    if sw == 2:
        x = np.frombuffer(raw, "<i2").astype(np.float64) / 32768.0
    elif sw == 3:
        b = np.frombuffer(raw, np.uint8).reshape(-1, 3).astype(np.int32)
        v = (b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16))
        v = np.where(v & 0x800000, v - 0x1000000, v)
        x = v.astype(np.float64) / 8388608.0
    elif sw == 4:
        x = np.frombuffer(raw, "<i4").astype(np.float64) / 2147483648.0
    else:
        sys.exit(f"unsupported sample width {sw} bytes")
    if n_ch > 1:
        x = x.reshape(-1, n_ch).mean(axis=1)
    if sr != SR:
        # linear resample; adequate for structural analysis
        t_old = np.arange(len(x)) / sr
        t_new = np.linspace(0, len(x) / sr, int(round(len(x) * SR / sr)), endpoint=False)
        x = np.interp(t_new, t_old, x)
    return x


def mel_filterbank(n_fft, n_mel=N_MEL, sr=SR, fmin=30.0, fmax=None):
    """Slaney-style triangular mel filterbank. Returns (n_mel, n_fft//2+1)."""
    fmax = fmax or sr / 2

    def hz2mel(f):
        return 2595.0 * np.log10(1.0 + f / 700.0)

    def mel2hz(m):
        return 700.0 * (10.0 ** (m / 2595.0) - 1.0)

    pts = mel2hz(np.linspace(hz2mel(fmin), hz2mel(fmax), n_mel + 2))
    bins = np.floor((n_fft + 1) * pts / sr).astype(int)
    bins = np.clip(bins, 0, n_fft // 2)
    fb = np.zeros((n_mel, n_fft // 2 + 1))
    for i in range(n_mel):
        l, c, r = bins[i], bins[i + 1], bins[i + 2]
        if c == l:
            c = min(l + 1, n_fft // 2)
        if r == c:
            r = min(c + 1, n_fft // 2)
        for k in range(l, c):
            fb[i, k] = (k - l) / max(c - l, 1)
        for k in range(c, r):
            fb[i, k] = (r - k) / max(r - c, 1)
    return fb


# ---------------------------------------------------------------------------
# stage 1: barwise TF matrix
# ---------------------------------------------------------------------------

def barwise_tf(x, n_bars, sec_per_bar, n_fft=1024, hop=256):
    """One FRAMES_PER_BAR-normalised log-mel descriptor per bar.

    Returns exactly `n_bars` rows: row b is the descriptor for the b-th bar,
    i.e. the interval [b*sec_per_bar, (b+1)*sec_per_bar). The caller supplies
    n_bars rather than a bar *times* array precisely so that row b and bar
    index b cannot drift apart by one.
    """
    n_spec = n_fft // 2 + 1
    fb = mel_filterbank(n_fft)
    win = np.hanning(n_fft)

    # power spectrogram, log-compressed
    n_frames = 1 + (len(x) - n_fft) // hop
    S = np.empty((n_spec, n_frames))
    for i in range(n_frames):
        seg = x[i * hop:i * hop + n_fft] * win
        S[:, i] = np.abs(np.fft.rfft(seg)) ** 2
    logmel = np.log1p(1000.0 * (fb @ S))

    rows = []
    for b in range(n_bars):
        s = int(round(b * sec_per_bar * SR / hop))
        e = int(round((b + 1) * sec_per_bar * SR / hop))
        s = max(0, min(s, logmel.shape[1] - 1))
        e = max(s + 1, min(e, logmel.shape[1]))
        rows.append(_resample_block(logmel[:, s:e], FRAMES_PER_BAR))
    return np.asarray(rows)


def _resample_block(block, out_n):
    """Linear-interpolate a (F, T) block onto a fixed (F, out_n) grid."""
    T = block.shape[1]
    if T < out_n:
        src = np.linspace(0, T - 1, out_n)
    else:
        src = np.linspace(0, T - 1, out_n)
    t_dst = np.arange(out_n)
    out = np.empty((block.shape[0], out_n))
    for f in range(block.shape[0]):
        out[f] = np.interp(src, np.arange(T), block[f])
    return out.ravel()


# ---------------------------------------------------------------------------
# stage 2: RBF self-similarity
# ---------------------------------------------------------------------------

def rbf_ssm(X, gamma=None):
    """A[i,j] = exp(-gamma * ||X~_i - X~_j||^2) on L2-normalised rows.

    gamma defaults to 1/(2*sigma), sigma = std of all pairwise squared
    Euclidean distances, self-pairs excluded.
    """
    Xn = X / np.maximum(np.linalg.norm(X, axis=1, keepdims=True), 1e-12)
    d2 = np.maximum(
        np.sum(Xn ** 2, axis=1)[:, None] + np.sum(Xn ** 2, axis=1)[None, :]
        - 2.0 * (Xn @ Xn.T), 0.0)
    iu = np.triu_indices(len(Xn), k=1)
    if gamma is None:
        sigma = float(np.std(d2[iu])) if iu[0].size else 1.0
        gamma = 1.0 / (2.0 * max(sigma, 1e-12))
    return np.exp(-gamma * d2)


# ---------------------------------------------------------------------------
# stage 3: CBM boundary DP
# ---------------------------------------------------------------------------

def _segment_score(A, s, e, bands=KERNEL_BANDS):
    """u^K for bars [s, e) under a v-band kernel, normalised by segment length.

    1/n normalises the n^2 similarity values to a linear contribution so an
    n-bar segment and n one-bar segments score comparably in the longest path.
    """
    n = e - s
    if n < 2:
        return 0.0
    blk = A[s:e, s:e]
    mask = np.abs(np.subtract.outer(np.arange(n), np.arange(n)))
    sel = (mask >= 1) & (mask <= bands)
    return float(blk[sel].sum() / n)


def _penalty(n):
    """modulo-8: 0 for 8 bars, 1/4 for multiples of 4, 1/2 for even, else 1."""
    if n == MODULO_TARGET:
        return 0.0
    if n % 4 == 0:
        return 0.25
    if n % 2 == 0:
        return 0.5
    return 1.0


def score_max8(A):
    """u^K8_max: best 8-bar segment score in this song, used to scale the penalty.

    Without this normaliser the penalty term would be in units of "some
    arbitrary song", and lambda would not transfer between tracks.
    """
    B = A.shape[0]
    if B < MODULO_TARGET:
        return 1.0
    return max(_segment_score(A, i, i + MODULO_TARGET) for i in range(B - MODULO_TARGET + 1))


def cbm_segment(A, lam=PENALTY_LAMBDA, max_seg=MAX_SEG_BARS, bands=KERNEL_BANDS):
    """Longest-path DP over bar boundaries.

    Boundary b (0 <= b <= B) is the START of bar b; boundary B is the end of the
    song. A is B x B, indexed by bar 0..B-1. Segment [i, j) spans bars i..j-1,
    i.e. the bars between boundary i and boundary j, and has length n = j - i.

    Returns (boundaries, total_score) where boundaries includes 0 and B.
    """
    B = A.shape[0]
    mx = score_max8(A)

    # segscore[i, j] = score of the segment running from boundary i to boundary j
    segscore = np.full((B + 1, B + 1), -np.inf)
    for i in range(B):
        for j in range(i + 2, min(B + 1, i + max_seg + 1)):
            segscore[i, j] = _segment_score(A, i, j, bands) - mx * lam * _penalty(j - i)

    # U[k] = best score of a segmentation of bars 0..k-1
    U = np.full(B + 1, -np.inf)
    pred = np.zeros(B + 1, dtype=int)
    U[0] = 0.0
    for k in range(1, B + 1):
        best, best_i = -np.inf, 0
        for i in range(k):
            if not (np.isfinite(segscore[i, k]) and np.isfinite(U[i])):
                continue
            v = U[i] + segscore[i, k]
            if v > best:
                best, best_i = v, i
        U[k], pred[k] = best, best_i

    bounds, z = [], B
    while z > 0:
        bounds.append(z)
        z = pred[z]
    bounds.append(0)
    bounds.reverse()
    return bounds, float(U[B])


# ---------------------------------------------------------------------------
# stage 4: Foote novelty, for comparison
# ---------------------------------------------------------------------------

def foote_novelty(A, size=FOOTE_KERNEL, var=FOOTE_VAR):
    """Checkerboard-kernel novelty along the main diagonal of the SSM."""
    L = size // 2
    axis = np.arange(-L, L + 1)
    taper = np.sqrt(0.5) / max(L * var, 1e-9)
    g = np.exp(-(taper ** 2) * (axis ** 2))
    K = np.outer(np.sign(axis), np.sign(axis)) * np.outer(g, g)
    K /= np.abs(K).sum()
    N = A.shape[0]
    P = np.pad(A, L, mode="constant")
    nov = np.zeros(N)
    M = 2 * L + 1
    for n in range(N):
        nov[n] = np.sum(P[n:n + M, n:n + M] * K)
    nov[:L] = 0.0
    nov[N - L:] = 0.0
    return nov


def pick_peaks(nov, min_sep):
    """Adaptive threshold (exceed local mean by `delta`) + minimum separation."""
    if nov.size == 0:
        return []
    thr = np.convolve(nov, np.ones(9) / 9.0, mode="same")
    cand = [i for i in range(1, len(nov) - 1)
            if nov[i] >= nov[i - 1] and nov[i] > nov[i + 1] and nov[i] > thr[i]]
    out = []
    for c in sorted(cand, key=lambda i: -nov[i]):
        if all(abs(c - k) >= min_sep for k in out):
            out.append(c)
    return sorted(out)


# ---------------------------------------------------------------------------
# stage 5: LSD spectral clustering -> A/B/C labels
# ---------------------------------------------------------------------------

def path_similarity(X):
    """S_loc: exp(-d^2/sigma) between temporally adjacent frames.

    McFee & Ellis define sigma as the MEDIAN inter-frame distance, so the
    similarities are ~0.37 at the median and decay for larger jumps. Without
    this term (i.e. reusing the SSM as the path term) the combined graph has no
    local structure and the Laplacian degenerates.
    """
    d = np.sum(np.diff(X, axis=0) ** 2, axis=1)
    sigma = float(np.median(d)) if len(d) else 1.0
    return np.exp(-d / max(sigma, 1e-12))


def lsd_labels(A, k, X=None, path_sim=None):
    """McFee & Ellis Laplacian segmentation over a combined graph.

    A is the recurrence (similarity) matrix. X is the feature matrix the
    adjacency came from; if given, the path term is derived from it unless
    `path_sim` is supplied explicitly.
    """
    Rf = median_filter(A, LSD_MEDIAN) if A.shape[0] > LSD_MEDIAN[1] else A
    if path_sim is None and X is not None:
        path_sim = path_similarity(X)
    if path_sim is None:
        # No separate path term available: fall back to the recurrence matrix.
        # mu=0.5 then reduces to A, which is why this path is second-best.
        R_path = Rf
    else:
        n = Rf.shape[0]
        p = np.asarray(path_sim, dtype=float)
        idx = np.arange(min(len(p), n - 1))
        R_path = np.zeros_like(Rf)
        R_path[idx, idx + 1] = p[idx]
        R_path[idx + 1, idx] = p[idx]
    deg_rec = Rf.sum(axis=1)
    deg_path = R_path.sum(axis=1)
    tot = deg_path + deg_rec
    denom = float((tot ** 2).sum())
    mu = float(deg_path.dot(tot) / denom) if denom > 0 else 0.5
    Acomb = mu * Rf + (1 - mu) * R_path
    np.fill_diagonal(Acomb, 0.0)
    L = laplacian(Acomb, normed=True)
    _, evecs = eigh(L)
    evecs = median_filter(evecs, LSD_EVEC_MEDIAN)
    cnorm = np.cumsum(evecs ** 2, axis=1) ** 0.5
    k = max(2, min(k, evecs.shape[1]))
    Xemb = evecs[:, :k] / np.maximum(cnorm[:, k - 1:k], 1e-12)

    # k-means with deterministic, spread-out seeding; several restarts to avoid
    # a bad initialisation deciding the answer.
    best_lab = None
    best_inertia = np.inf
    seeds = [np.linspace(0, len(Xemb) - 1, k).astype(int)]
    for off in (1, 2, 3):
        seeds.append(np.clip(np.linspace(off, len(Xemb) - 1 + off, k).astype(int),
                             0, len(Xemb) - 1))
    for init in seeds:
        centers = Xemb[init].copy()
        lab = np.zeros(len(Xemb), dtype=int)
        for _ in range(50):
            d2 = np.sum((Xemb[:, None, :] - centers[None, :, :]) ** 2, axis=2)
            new_lab = np.argmin(d2, axis=1)
            new_centers = centers.copy()
            for j in range(k):
                if np.any(new_lab == j):
                    new_centers[j] = Xemb[new_lab == j].mean(axis=0)
            if np.array_equal(new_lab, lab) and np.allclose(new_centers, centers):
                break
            lab, centers = new_lab, new_centers
        inertia = float(np.min(np.sum(
            (Xemb[:, None, :] - centers[None, :, :]) ** 2, axis=2), axis=1).sum())
        if inertia < best_inertia:
            best_inertia, best_lab = inertia, lab.copy()
    return best_lab


# ---------------------------------------------------------------------------
# analysis driver
# ---------------------------------------------------------------------------

def bars_from_beats(beats, bpb):
    """Downbeat times from a beat list: every `bpb` beats.

    Falls back to a uniform grid if the beat list is too short to have a bar.
    """
    beats = np.asarray(beats, dtype=float)
    if len(beats) < bpb:
        dur = beats[-1] if len(beats) else 0.0
        return np.arange(0.0, dur, 0.5)
    return beats[::bpb]


def _fmt(vals, nd=2):
    """Format a list of numbers (numpy scalars included) for printing."""
    return "[" + ", ".join(f"{float(v):.{nd}f}" for v in vals) + "]"


def analyse(x, bpm, bpb=4, k_labels=None, verbose=True, downbeats=None):
    """Segment a track into sections.

    `downbeats` is an array of downbeat TIMES in seconds. The engine's beat grid
    should supply it (beats[::beats_per_bar]); when absent, a uniform grid at
    `bpm` is used, which is only correct for a metronomic track.
    """
    dur = len(x) / SR
    sec_per_bar = 60.0 / bpm * bpb

    # defaults: a uniform grid at `bpm`, correct only for a metronomic track
    n_bars = max(int(dur // sec_per_bar), 4)
    bar_t0 = np.arange(n_bars) * sec_per_bar
    grid = "uniform"

    if downbeats is not None and len(downbeats) >= 2:
        dts = np.asarray(downbeats, dtype=float)
        dts = dts[dts < dur]
        bar_len = np.diff(dts)
        # a supplied grid is only trusted if it is actually regular
        cv = float(np.std(bar_len) / max(np.mean(bar_len), 1e-9)) if len(bar_len) else 1.0
        if cv < 0.10 and len(dts) - 1 >= 4:
            n_bars = len(dts) - 1
            bar_t0 = dts[:n_bars]           # start time of each bar
            grid = f"downbeat grid (CV={cv:.3f})"
        else:
            grid = f"uniform (downbeat CV={cv:.2f} rejected)"

    X = barwise_tf(x, n_bars, sec_per_bar)
    A = rbf_ssm(X)

    bounds, U = cbm_segment(A)
    nov = foote_novelty(A)
    foote_b = pick_peaks(nov, min_sep=2)

    labels = None
    if k_labels:
        labels = lsd_labels(A, k_labels, X=X)

    # bounds are 0..n_bars, where b is the start of bar b. The internal
    # boundaries are bounds[1:-1]; each is the start time of that bar.
    internal = [float(bar_t0[b]) for b in bounds[1:-1]]

    out = {
        "bpm": bpm, "bpb": bpb, "n_bars": n_bars, "duration": dur,
        "sec_per_bar": sec_per_bar, "grid": grid,
        "bound_bar_idx": [int(b) for b in bounds[1:-1]],
        "cbm_bounds": internal,
        "foote_bounds": [float(bar_t0[b]) for b in foote_b if 0 <= b < n_bars],
        "labels": labels,
        "n_segments": len(bounds) - 1,
    }
    if verbose:
        print(f"  bars={n_bars}  bar={sec_per_bar:.2f}s  duration={dur:.1f}s  [{grid}]")
        print(f"  CBM: {out['n_segments']} segments, {len(internal)} internal boundaries")
        print(f"       bar idx {[int(b) for b in bounds[1:-1]]}")
        print(f"       times    {_fmt(internal)}")
        print(f"  Foote: {len(out['foote_bounds'])} boundaries "
              f"{_fmt(out['foote_bounds'])}")
        if labels is not None:
            print(f"  LSD labels (k={k_labels}): {labels.tolist()}")
    return out


# ---------------------------------------------------------------------------
# self test: synthesise a track with a known structure
# ---------------------------------------------------------------------------

def synth(n_bars, sec_per_bar, seed=7, section_bars=8):
    """Build a track with A B A C structure in `section_bars`-bar sections.

    Section s (0-indexed) gets a distinct spectral centre, so the SSM has real
    blocks to find. The repetition of A is deliberate: a homogeneous-segment
    score should recover it, and an LSD clustering should group bars 0..8 and
    16..24 into the same label even though the two are not adjacent.
    """
    rng = np.random.default_rng(seed)
    total = int(n_bars * sec_per_bar * SR)
    x = np.zeros(total)
    # one "instrument" per section: fundamental frequency in Hz
    section_f = [220.0, 330.0, 220.0, 440.0]  # A, B, A(repeat), C
    beat_hz = bpm_of(sec_per_bar) / 60.0
    t_all = np.arange(total) / SR

    n_sec = int(np.ceil(n_bars / section_bars))
    for s in range(n_sec):
        b0 = int(s * section_bars * sec_per_bar * SR)
        b1 = int(min((s + 1) * section_bars, n_bars) * sec_per_bar * SR)
        b0, b1 = min(b0, total), min(b1, total)
        if b1 <= b0:
            continue
        f = section_f[s % len(section_f)]
        t = t_all[b0:b1]
        # amplitude envelope pulsed at the beat rate, phase continuous per section
        env = 0.5 + 0.5 * np.cos(2 * np.pi * beat_hz * t)
        tone = np.sin(2 * np.pi * f * t) + 0.5 * np.sin(2 * np.pi * f * 1.5 * t)
        x[b0:b1] = 0.3 * tone * env
        x[b0:b1] += 0.05 * rng.standard_normal(b1 - b0)
    peak = float(np.max(np.abs(x))) or 1.0
    return x / peak


def bpm_of(sec_per_bar):
    return 60.0 / (sec_per_bar / 4.0)


def self_test():
    print("=" * 74)
    print("R153 self-test: 140 BPM, 4/4, barwise CBM vs ground truth")
    print("=" * 74)
    bpm, bpb, sec_bars = 140.0, 4, 8
    sec_per_bar = 60.0 / bpm * bpb
    n_bars = 32
    x = synth(n_bars, sec_per_bar, section_bars=sec_bars)
    # ground-truth internal boundaries, in bars and in seconds
    truth_bars = [8, 16, 24]
    truth_t = [b * sec_per_bar for b in truth_bars]
    # A B A C has 4 segments but only 3 distinct sections
    n_sec = 3
    print(f"\nsynthetic: {n_bars} bars @ {sec_per_bar:.3f}s = {n_bars*sec_per_bar:.1f}s")
    print(f"true structure A B A C ({sec_bars}-bar sections) "
          f"-> {n_sec} distinct sections, {n_sec} distinct labels")
    print(f"ground-truth internal boundaries: bars {truth_bars} "
          f"= {[round(v,2) for v in truth_t]}\n")

    # feed the real downbeat grid the engine's beat tracker would produce
    beats = np.arange(int(n_bars * bpb) + 1) * (60.0 / bpm)
    downbeats = bars_from_beats(beats, bpb)
    # k must equal the number of DISTINCT sections (A, B, C), not the number of
    # segments. Passing k=4 for an A B A C track forces the clustering to split
    # A in two, which is a parameter error, not an algorithm failure.
    r = analyse(x, bpm, bpb, k_labels=n_sec, downbeats=downbeats)

    # --- boundary recall, in seconds, at the tolerances the literature uses ---
    print("\n--- boundary recall (CBM) ---")
    for tol in (0.5, 1.0, 3.0):
        hits = sum(1 for t in truth_t
                   if any(abs(e - t) <= tol for e in r["cbm_bounds"]))
        print(f"  tol={tol:>3}s : {hits}/{len(truth_t)}")
    errs = [min((abs(e - t) for e in r["cbm_bounds"]), default=float("inf"))
            for t in truth_t]
    bar_errs = [e / sec_per_bar for e in errs]
    print(f"  nearest-boundary errors (s):    {_fmt(errs, 3)}")
    print(f"  nearest-boundary errors (bars): {_fmt(bar_errs, 2)}")

    # --- Foote comparison ---
    ferr = [min((abs(e - t) for e in r["foote_bounds"]), default=float("inf"))
            for t in truth_t]
    print(f"  Foote nearest-boundary errors (bars): {_fmt([e / sec_per_bar for e in ferr], 2)}")

    # --- segment durations ---
    durs = np.diff([0.0] + r["cbm_bounds"] + [n_bars * sec_per_bar])
    print(f"\n  CBM section durations (s): {_fmt(durs, 2)}")
    print(f"  expected {sec_bars}-bar section = {sec_bars*sec_per_bar:.2f}s")

    # --- the A B A C repetition must survive clustering ---
    lab = r["labels"]
    a_first, a_second = lab[0], lab[2 * sec_bars]
    repeated = a_first == a_second
    print(f"\n  LSD: bar 0 label={a_first}, bar {2*sec_bars} label={a_second} "
          f"(both are section A) -> {'REPEATED' if repeated else 'not grouped'}")

    # --- pass criterion ---
    # Structure is recovered if every true boundary lands within ONE BAR. The
    # literature's F@0.5s is ~0.4-0.6 precisely because a one-bar miss is the
    # typical error, so demanding sub-bar accuracy here would be dishonest.
    ok_bounds = all(e < sec_per_bar for e in errs)
    ok_count = len(r["bound_bar_idx"]) == len(truth_bars)
    ok_repeat = repeated
    ok = ok_bounds and ok_count and ok_repeat
    print(f"\n  checks: boundaries within 1 bar={ok_bounds}  "
          f"boundary count={ok_count} ({len(r['bound_bar_idx'])} vs {len(truth_bars)})  "
          f"A-repeat grouped={ok_repeat}")
    print(f"  (one bar = {sec_per_bar:.3f}s, one beat = {60/bpm:.3f}s)")
    print(f"\n{'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


# ---------------------------------------------------------------------------

def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("wav", nargs="?", help="input wav (ignored with --self-test)")
    ap.add_argument("--bpm", type=float, default=140.0)
    ap.add_argument("--bars-per-beat", type=int, default=4, help="time signature numerator")
    ap.add_argument("-k", type=int, default=0, help="LSD cluster count (0 = skip labels)")
    ap.add_argument("--self-test", action="store_true")
    a = ap.parse_args()

    if a.self_test:
        sys.exit(self_test())
    if not a.wav:
        ap.error("need a wav file or --self-test")

    x = load_wav(a.wav)
    print(f"{a.wav}: {len(x)/SR:.1f}s @ {SR} Hz")
    analyse(x, a.bpm, a.bars_per_beat, a.k or None)


if __name__ == "__main__":
    main()
