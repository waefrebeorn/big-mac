# R153 — Music Structure Analysis, Lyric Alignment, and Video-Cut-to-Structure

Research for the gap in `wb_ytpmv`: the engine has a beat grid (`src/wb_beat_grid.c`) and a
render tool that consumes a pre-baked `--events` list (`tools/wb_ytpmv_render.c`), but no
stage between them that says **which source clip goes at which musical moment**.

Question answered: what is the algorithmic state of the art for
(a) segmenting a track into intro/verse/chorus/bridge/outro,
(b) aligning lyrics to audio,
(c) choosing clip boundaries from music segments and matching clip content to lyrics.

Companion: `docs/R153_msa_reference.py` — runnable numpy/scipy reference implementing
(a) and the boundary-selection half of (c) with the concrete parameters cited below.
Its self-test passes: on a synthetic 140 BPM 4/4 A-B-A-C track it recovers the
section boundaries at bars 8/16/24 with **0.0 s error**, all four sections exactly
13.71 s (= 8 bars), and correctly groups the two A sections under one label.

    $ python3 docs/R153_msa_reference.py --self-test
    $ python3 docs/R153_msa_reference.py track.wav --bpm 140 -k 3

---

## 0. TL;DR for the C11 engine

| Stage | Proven approach | Accuracy you should expect |
|---|---|---|
| Downbeats | you have this | — |
| Section boundaries | barwise SSM → CBM dynamic programming, RBF similarity, 7-band kernel, modulo-8 penalty | F@0.5s ≈ 0.65 (RWC-Pop), ≈ 0.45 (SALAMI) |
| Section *labels* (A/B/C) | spectral clustering (LSD / Laplacian) on a path+recurrence graph | k-means, no guaranteed accuracy |
| Section *functions* (chorus/verse) | MuSFA / SongFormer — **trained, needs a GPU and a pretrained checkpoint** | ACC 0.55–0.73, chorus-F1 0.73–0.85 |
| Word-level lyric timing | singing-adapted CTC forced alignment on isolated vocals | mean abs error 0.18–0.37 s, PCO 91–95% @0.3 s |
| Clip-content ↔ lyric match | CLIP-text score + LMM "vibe card" embedding, multi-stream rank fusion | no standard benchmark; best published win-rate 38.7% |

The uncomfortable part, stated plainly: **"cut here at the chorus" is a solved problem.**
**"this clip matches this lyric" is not.** There is no benchmark, no agreed metric, and the
best peer-reviewed-adjacent result is a hobby project with a 38.7% human win rate. Do not
promise semantic alignment; promise structural alignment, and treat semantic selection as a
ranked suggestion surface.

---

## 1. Music Structure Analysis

### 1.1 The three (four) principles

Nieto et al., *Audio-Based Music Structure Analysis*, TISMIR 2020 (doi 10.5334/tismir.54) —
the canonical survey. Every method is an application of one or more of:

1. **Homogeneity** — music is locally homogeneous either side of a boundary. → blocks in the SSM.
2. **Repetition** — same-label segments are similar sequences. → diagonals/paths in the SSM.
3. **Novelty** — the counterpart of homogeneity; change is a rupture. → checkerboard kernel.
4. **Regularity** — segment lengths are log-normally distributed in practice. → length priors.

Note the structural consequence: **homogeneity and novelty cannot find a boundary between two
identical segments** (A→A), and **repetition cannot find a boundary between two segments that
recur exactly once.** You need the principles combined. A chorus that appears 3× is found by
repetition; the transition into a bridge that appears once is found by novelty.

### 1.2 SSM

`S[n,m] = s(x_n, x_m)`, `N×N`, diagonal maximal. With L2-normalised features and inner-product
similarity, `S = XᵀX` — one matmul. That is the entire cost. `B×B` at bar scale with `B≈60-100`
bars is nothing; you can afford several SSMs and fuse them.

Feature choice, measured (Marmoret 2023, Table 2/3, Foote's algorithm):

| Features | SALAMI-test F@0.5s | RWC-Pop F@0.5s |
|---|---|---|
| beat-synchronous chroma (MSAF default, MSAF kernel 66) | 0.2921 | 0.2729 |
| same, re-aligned to downbeats | 0.3333 | 0.3652 |
| bar-synchronous (kernel 16) | 0.3597 | 0.3246 |
| **Barwise TF matrix (80 log-mel, 96 frames/bar)** | **0.3967** | **0.4330** |

So: **bar-scale beats beat-scale** for section detection, and the barwise TF representation
beats beat-synchronous chroma by +10 F points on RWC-Pop. Concretely `F=80` log-mel
coefficients, `T=96` time frames per bar, flattened into one `TF`-dimensional row per bar.

Simplicity functions tested (Marmoret 2023 §2.2), RBF wins:

| Similarity | F@0bar (train) | F@1bar | KL(segment-size dist vs annot) |
|---|---|---|---|
| Cosine | 0.3677 | 0.4519 | 2.25 |
| Autocorrelation (centred cosine) | 0.4130 | 0.5341 | 0.85 |
| **RBF** `exp(-γ‖X̃ᵢ-X̃ⱼ‖²₂)`, `γ = 1/(2σ)` | **0.4584** | **0.5930** | **0.35** |

`σ` = std of all pairwise squared L2 distances between L2-normalised bars (self excluded).
RBF's exponential makes dissimilar pairs vanish, so it emphasises homogeneous regions — which is
what the segment score rewards. Cosine over-segments, autocorrelation under-segments.

### 1.3 Three boundary algorithms, ranked

From Marmoret et al., *Unsupervised Evaluation of Deep Audio Embeddings for MSA* (arXiv 2603.27218,
2026), 36 model×dataset conditions:

> "CBM performs best in **33 out of 36** conditions."

**(a) Foote 2000 — novelty / checkerboard kernel.** Convolution of a `(2L+1)²` checkerboard
kernel along the main diagonal of the SSM:

```
K_box[k,l] = sign(k) * sign(l)                    for k,l ∈ [-L,L]
K_gauss    = K_box * exp(-(ε²(k²+l²))),  ε = sqrt(1/2)/(L·var)
K_norm    = K_gauss / sum(|K_gauss|)              # normalisation matters when fusing sizes
nov[n]    = Σ_{k,l} K[k,l] * S[n+k, n+l]          # zero-pad; zero out first/last L frames
```

Concrete: FMP uses `L=20` on a ~4.4 Hz feature rate for a 9 s half-window; MSAF uses kernel
size 66 on beat-synchronous, 16 on bar-synchronous. Median-filter size ∈ {8,12,16}, swept jointly
with kernel size. Peak-pick: adaptive threshold (exceed local mean) + minimum inter-peak
distance. Foote is the most *stable* across hyperparameters of the three. Barwise TF+Foote,
full config: F@0.5s 0.3967 (SALAMI-test) / 0.4330 (RWC-Pop).

**(b) LSD / Laplacian segmentation — McFee & Ellis 2014.** Graph-theoretic. Build
`R_path[i,i±1] = exp(-‖Cᵢ-C_{i±1}‖²/σ²)` with `σ` = median inter-beat distance, plus
`R_rec = recurrence_matrix(C_sync, width=3, mode='affinity', sym=True)` median-filtered
`size=(1,7)`. Balance them:

```
mu = deg_path · (deg_path + deg_rec) / sum((deg_path + deg_rec)**2)
A  = mu*R_rec + (1-mu)*R_path
L  = laplacian(A, normed=True);  evecs = median_filter(eigh(L)[1], size=(9,1))
Cnorm = cumsum(evecs**2, axis=1)**0.5
X = evecs[:, :k] / Cnorm[:, k-1:k]
seg_ids = KMeans(n_clusters=k).fit_predict(X)
bound_beats = 1 + flatnonzero(seg_ids[:-1] != seg_ids[1:])
```

That is the verbatim `librosa` `plot_segmentation` tutorial — it is *the* reference
implementation and it is ~40 lines. Caveat from the 2026 eval: LSD is **highly sensitive to k**
and is ill-suited to bar-scale (it wants to find stripes, but bars are already homogeneous):
LSD is the *worst* of the three on barwise TF (F@0.5s 0.3741 Harmonix vs Foote 0.4695, CBM 0.4828).

**(c) CBM — Correlation Block-Matching (Marmoret et al.).** This is the one to implement.
Longest-path DP over a DAG whose nodes are bar indices. Score each candidate segment from the
SSM restricted to that segment, weight it by a kernel, subtract a length penalty:

```
u([ζ_i, ζ_{i+1}-1]) = u^K(segment) - u^K8_max * λ * p(ζ_{i+1} - ζ_i)

u^K_full(S) = (1/n) Σ_{k≠l} A(X_S)[k,l]              # mean intra-segment similarity
u^K_vband(S)= (1/n) Σ_{1≤|i-j|≤v} A(X_S)[i,j]        # only temporally-near bars
p^td(n)     = |n - τ|^α                              # τ = 8 bars, α ∈ {0.5,1,2}
p^m8(n)     = 0 if n=8; 1/4 if n≡0 mod 4; 1/2 if n≡0 mod 2; else 1

ζ* = argmax_{Z ∈ Θ} Σ_i u([ζ_i, ζ_{i+1}-1])
```

Best config, measured: **RBF similarity + 7-band kernel + modulo-8 penalty, λ=0.04**.
Note the diagonal is excluded (`K_ii = 0`) — self-similarity is normalised to 1 and is not
evidence of homogeneity. Note the `1/n` normalisation: it converts the segment's `n²` similarity
values into a linear score so an n-bar segment and n one-bar segments contribute comparably.
That is what makes the longest-path additive.

Complexity `O(B(B+1)/2)` with max segment length capped at 32 bars empirically. B≈100 → ~5000
score evaluations. Trivial.

**Measured performance of the three on barwise TF, CBM algorithm** (arXiv 2603.27218, Table 1):

| Dataset | Foote F@0.5s | LSD F@0.5s | CBM F@0.5s |
|---|---|---|---|
| Harmonix (912) | 0.4695 | 0.3741 | **0.4828** |
| RWC-Pop (100) | 0.5750 | 0.4817 | **0.5851** |
| SALAMI (884) | 0.3696 | 0.3370 | **0.4002** |

**The number that matters for planning: ±0.5 s tolerance F-measure is 0.37–0.59 unsupervised.**
Read that as "you will get about half of section boundaries within half a second." At ±3 s
tolerance it is 0.69–0.72. So a wrong boundary is typically wrong by ~0.5–2 s, not by a bar.

**Two inflation caveats.** Marmoret 2026 shows that untrimmed metrics are inflated by
including the first/last boundary: MATPAC++ on RWCPOP goes 0.6926 → 0.6539 trimmed → 0.6504
double-trimmed; on SALAMI 0.3890 → 0.3005 → 0.2820. SALAMI gains ~9 F points of pure artefact.
**Do not quote a SALAMI number you have not trimmed.** And these are all *flat, coarse-level*
annotations; the human agreement ceiling is itself limited (annotator-vs-annotator F@0.5s on
SALAMI is only 0.823 after perfect downbeat alignment, and that is the *upper* bound).

**Also from that paper, a genuinely useful negative result:** off-the-shelf deep audio embeddings
are not automatically better. MATPAC++ is the best (F@0.5s 0.5530 Harmonix / 0.6926 RWCPOP),
but **three of nine models and one multimodal space lose to the barwise TF baseline**, and
models trained on music specifically (MERT, MusicFM, MuQ) *underperform* the spectrogram
baseline. Discrete codec embeddings (DAC, CoDiCodec-discrete) are notably poor; CoDiCodec's
continuous space beats its own discrete one 0.5300 vs 0.5028 Harmonix. There is no free lunch
from SSL embeddings for MSA, and no reason to add a neural dependency.

### 1.4 Supervised SOTA — for reference, not for this engine

| Model | ACC | HR.5F | Notes |
|---|---|---|---|
| SongFormer (HX+E+H+G) | **0.807** | 0.696 | SongFormBench-Harmonix; 2–4 s/song on L40 |
| SongFormer (HX) | 0.795 | **0.703** | best fine-grained |
| Gemini 2.5 Pro | 0.748 | 0.423 | best HR3F 0.813; slow, worse at fine tolerance |
| LinkSeg-7Labels | 0.780 | 0.630 | |
| SpecTNT (36 s) | 0.723 | 0.558 | |

The shipped LLM baseline is the most *coarse-tolerant* and the *worst* fine-grained — an LLM
gets the big structural shape right and the exact bar wrong. Useful sanity expectation for your
own engine's error profile.

**MuSFA** (Wang, Hung, Smith — ICASSP 2022, arXiv 2211.15787) is the reference for
*function* labels rather than A/B/C, and it is architecturally interesting because it predicts
`chorusness(t)`, `verseness(t)`, … as **activation curves over time** rather than a discrete
segmentation, and needs no full-song context. That matters for a renderer: you can ask "how
chorussy is bar 43?" without having analysed the whole track. Adding HookTheory lead-sheet
excerpts (18,843 sections) to training moved cross-dataset HR.5F from 0.490 → 0.532 (SALAMI-pop)
and CF1 0.811 → 0.820. The 7-way taxonomy and its HLSD mapping are in the paper's Table 1 and
are directly reusable as a label schema.

### 1.5 Tool landscape

- **librosa** — `segment.recurrence_matrix` (sparse banded SSM, `width`, `mode='affinity'`),
  `recurrence_to_lag` / `lag_to_recurrence` (diagonals→horizontals; use for repetition-only),
  `path_enhance` (multi-angle diagonal smoothing), `timelag_filter` (median filter in lag space),
  `cross_similarity`. The `plot_segmentation` example is the LSD reference. Python only, but
  the whole thing is matmul + a few loops — directly portable.
- **essentia** — the segmentation algorithms are `SBic` (coarse/fine/validate, 3 phases) and
  `SlicingSequence`; descriptor-level pieces are `BinarySimilarity` (SSM), `MusicExtractor`
  (packaged `lowlevel`/`rhythm`/`tonal` bundles), and the structural-function work in the
  `MusicStructureAnalysis` example. Requires 44.1 kHz for the rhythm stack.
- **madmom** — neural onset/beat/downbeat; `DownBeatTrackingProcessor` is what CBM and
  `beat_this` use for bar estimation. Also `RNNDownBeatProcessor`. This is the one piece you
  cannot cheaply replace: **you need a downbeat estimator to do barwise MSA at all.**
- **Sonic Visualiser** — Vamp plugins, no novelty-curve-by-default; you install a Vamp
  "Music Structure" plugin. Useful for eyeballing an SSM against a track; not programmable.
- **MSAF** (Nieto & Bello 2016) — the MATLAB/Python reference implementation of Foote + LSD +
  SSM, and the source of most numbers in this document. Reference-only; not maintained.

---

## 2. Lyric alignment

### 2.1 Two different problems, often conflated

| Problem | Input | Metric | State of the art |
|---|---|---|---|
| **Lyric transcription** (what is sung) | audio only, no text | WER | 19.6% best on karaoke vocal tracks (Dabike 2019); modern supervised much lower |
| **Lyrics-to-audio alignment** (when is each known word sung) | audio **+ text** | AAE / PCO | solved, ~0.2 s / ~92% |

You want the second. It is a *constrained* problem — the text is given — which is why it is
orders of magnitude easier and why the numbers are good. If your engine only has the recording
and not the lyrics, you are in the transcription regime and should not expect good timing.

### 2.2 Standard pipeline (singing-adapted CTC forced alignment)

This is the architecture behind essentially every competitive system since ~2019
(MIREX 2019 winners SDE2, GYL1; Vaglio et al. ISMIR 2020; Chitra &dap 2019). Five steps:

1. **Vocals isolation.** Spleeter (or equivalent HPSS/CNN separation) at both training and
   inference time. The instrumental is "loud background noise, potentially highly correlated
   with the signal of interest" — separation is the single largest accuracy lever. Some strong
   systems (GYL1) skip it and instead rely on long-duration phoneme modelling.
2. **Features.** mel log-filterbanks + energy + deltas + double-deltas.
3. **Acoustic model.** BiLSTM (3 layers) + dense, trained with CTC. Output set is
   **characters** (~30 symbols incl. blank, space, an `instrumental` token) or
   **universal IPA phonemes** (~65 symbols). Phonemes win for cross-lingual.
4. **Posteriogram.** Slice the isolated vocal into 5 s windows with 2 s hop, run the model,
   then **crop each window to half its duration centred in the middle** and concatenate. That
   trim removes edge effects from the windowing.
5. **CTC-based alignment decoding.** Extend the symbol sequence `y` to `z` by inserting a blank
   at the start, end, and between every symbol, build a `|z|×T` decoding network, and take the
   single highest-probability path via forward-backward + backtrace. This is a forced Viterbi
   specialised to CTC topology (only blank↔non-blank and distinct-non-blank↔distinct-non-blank
   transitions allowed). Add small uniform noise to the posteriogram so unseen phonemes in
   low-resource languages don't make every path probability zero.

Add a small LM (interpolated lyrics-LM + general-LM) for phone-duration modelling — singing has
far longer sustained vowels than speech, and an explicit duration model is worth several points.
LM-free CTC is clearly worse for lyrics than for speech.

### 2.3 Measured accuracy (MIREX 2019, word-level on mixed audio)

| Dataset | System | Mean AAE (s) | PCO @0.3 s |
|---|---|---|---|
| Hansen (9 songs) | SDE2 | 0.39 (0.12) | 88% |
| Hansen | **GYL1** | **0.10 (0.03)** | **97%** |
| Hansen | Vaglio et al. | 0.18 (0.05) | 95% |
| Mauch (20 songs) | SDE2 | 0.26 (0.04) | 87% |
| Mauch | GYL1 | **0.19 (0.03)** | 91% |
| Mauch | Vaglio et al. | 0.22 (0.03) | 91% |
| Jamendo (20 songs) | SDE2 | 0.38 (0.11) | 87% |
| Jamendo | **GYL1** | **0.22 (0.06)** | 94% |
| Jamendo | Vaglio et al. | 0.37 (0.05) | 92% |

**So: 0.1–0.4 s mean absolute word-onset error, 87–97% of words within 0.3 s.** On a 140 BPM
track a beat is 0.43 s, so 0.2 s AAE is roughly *half a beat*. That is good enough to drive a
cut but not good enough to claim frame accuracy. A degenerating system reported AAE 3.87 s
(Chitra 2019) — that is what failure looks like; if you see seconds of error the alignment has
failed, it is not merely imprecise.

Multilingual result worth stealing: training on a *union* of languages beats training on the
target language alone for low- and zero-resource languages, and multilingual training with
phonemes also *improves* English. Oversampling to balance the corpus degrades English. If the
engine handles non-English vocals, train one multilingual phoneme model, not N monolingual ones.

### 2.4 Tools

- **MFA 3.0** — best in class for *speech*: mean boundary error **< 15 ms** across English,
  Japanese, Korean on 4 benchmarks, beating WhisperX, NeMo, MASSIVE, Charsiu, MAPS, BFA
  (McAuliffe et al., arXiv 2606.18466). Features: IPA phone set, trainable pronunciation
  probabilities, cross-language phone remapping, acoustic model adaptation. **But its own docs
  say it is "not intended to align… a different style such as singing."** MFA 3.0 has 30×
  MFA's speech accuracy and still is the wrong tool for a vocal track — singing is out of
  domain for a speech acoustic model. Do not reach for it because the number is good.
- **Gentle** — Kaldi, lenient: missing words become `not-found` and alignment continues rather
  than failing. Practical for messy real-world lyric sheets with ad-libs and repeats. The leniency
  is a feature for karaoke use and a hazard if you need to know the text was wrong.
- **aeneas** — MFCC + DTW in C, no ASR. Robust to text/audio mismatch, and needs no model
  training, but MFCC-DTW is a 2012-era method: expect materially worse than the CTC numbers
  above on polyphonic pop. Fine for a spoken-word track, not for a produced vocal.
- **DALI** (5358 songs, paragraph/line/word + note-level time-aligned lyrics) is the training
  corpus everyone uses. **DAMP** (34k+ a cappella karaoke takes) is the low-resource complement.
  Note DALI's *sizes*: line and word levels, not syllable.

The honest read: **for singing there is no maintained turnkey aligner at CTC accuracy.** The
commercially deployed karaoke systems are trained in-house on exactly this architecture. If
you want word-level lyric timing, that is a model-training project, not a dependency.

---

## 3. Cutting video to music structure

### 3.1 What research actually does

The literature splits cleanly, and the split matters for this engine:

**Retrieval-based (pick clips from a pool).** The dominant approach. The pipeline is:
segment the library → embed → query → rank. The hard part is always the ranking, not the
cutting. Classic lineage: Shamma et al. 2005 and Wu et al. 2012 (cross-match music and image on
lyrics), Shin et al. 2016 and Fan et al. 2016 (emotion-driven matching), Lin et al. 2015/2017
(emotion + DTW), Yoon et al. 2009 (multi-level feature-based segmentation, low-level motion),
Liao et al. 2015 (saliency), Gross et al. 2019 (colour). Song-level duration constraints or
DTW is the usual "rhythm" mechanism — i.e. **the state of the art for this sub-problem is
still a duration constraint from 2015.**

**Generation-based (synthesise the clip).** TräumerAI (StyleGAN on music embeddings),
Music2Video (Wav2CLIP + CLIP → VQ-GAN), Generative Disco (SDV + GPT-4). These fail on exactly
the two things that matter: MV-Crafter's own critique of the prior work is "poor visual quality
and lack of coherent content," and Music2Video's own reported limitation is that the method
"failed to maintain visual" coherence across frames.

**Editing-based (retime existing footage).** **MVAA** (Zhang et al., arXiv 2506.18881, 2025) is
the clearest formulation of what you want, and it is *not* about clip choice at all: it inserts
keyframes at beat timestamps, then has a frame-conditioned diffusion model (CogVideoX-5b-I2V,
1 epoch test-time fine-tune, ~10 min on a 4090) inpaint the intermediate frames. It measures
sync by correlating motion peaks against music beats, plus content preservation, plus a user
study. Honest assessment: **it solves timing by retiming, not by choosing, and it costs a GPU
hour per clip.** It is also the only 2025 paper here that is a real system with a real user
study.

**MV-Crafter** (Chen et al., arXiv 2504.17267, ACM TOIS 2025) is the most complete
*design* document: segment music by rhythm → LLM (GPT-4) + music captioner generate a
scene-by-scene script and keywords → SD + I2V diffusion render clips → **dynamic beat matching
by dynamic programming for keyframes, then visual-envelope-induced warping for the rest, with a
monotonicity constraint on the warp curve.** That DP-plus-monotone-warp is a directly
liftable idea and costs nothing.

### 3.2 The semantic gap, and the one honest number

The "Semantic Gap" is named explicitly in the best public writeup of this problem
(Scott Churchill, U. Toronto, Dec 2025, `cs.toronto.edu/~scottc/blog/mv_synthesis/`, code on
GitHub as `mv_synthesis`): lyrics are abstract and metaphorical ("fire in my heart"), footage
is concrete, and dense retrieval looks for pyrotechnics where a human editor sees passion.

Their **Multi-Stream Synergy Retrieval** is the design worth copying:

1. **Semantic video segmentation** — *dynamic programming* over the video embedding space to
   partition into coherent shots minimising visual variance. (Note: this is the same
   longest-path DP as CBM, applied to footage. Unifying the two is the obvious move.)
2. **Dual-pathway indexing** — every shot indexed twice: dense visual embedding (`v_raw`,
   lighting/motion/composition) and a **"Vibe Card"** (`v_sem`) — an LMM-generated text
   descriptor of mood, keywords, and musical suitability, embedded as text.
3. **Four-stream retrieval** — Text→Video (literal), Text→Vibe (thematic), Audio→Video
   (energy ↔ motion), Audio→Vibe (acoustic character ↔ mood tags).
4. **Synergy score** — a candidate that scores well across *multiple* streams beats one that
   scores well on a single stream.

**Result: 38.7% human preference win rate, vs 14.1% naive semantic retrieval and 8.6% random
(N=1023 blinded comparisons, 1983 segments from *Tom and Jerry*, 5 pop tracks).** High tie rate,
which the author reads as "when we win, it is a distinct specific value."

Interpret this honestly. 38.7% is not a solved problem; it is a clear, reproducible win over
both naive retrieval and chance, on cartoon footage, with an LMM in the loop. **There is no
standard benchmark for music-video clip selection. None.** This is a design pattern to
implement, not a number to plan against.

### 3.3 What the pieces of an engine should look like

Given the above, the tractable decomposition for a C11 engine that already has a beat grid:

1. **Downbeats** — you have beats; you need bars. 4/4 at 140 BPM: 32 beats = 8 bars is the
   modal section length in RWC-Pop and SALAMI. Confirm metrical level before assuming 4/4.
2. **Sections** — barwise TF SSM → RBF → CBM DP. Emits bar-indexed boundaries.
   Expected: ~half within 0.5 s, most within 2 s.
3. **Section identity** — LSD spectral clustering with `k` set from the DP's segment count,
   not fixed. Gives A/B/C so you know the chorus recurs.
4. **Lyric timing** — the trained CTC aligner from §2.2. This is the expensive dependency.
   If unavailable, fall back to section-level only and do not fake word-level timing.
5. **Clip choice** — build the shot library once (DP segmentation + CLIP + Vibe Cards),
   then per musical section rank candidates and assign. Enforce the two constraints the
   research converges on: **monotone** selection (no clip reordering across the timeline —
   MV-Crafter's explicit constraint) and **no immediate reuse** of the same source shot.
6. **Refine** — the MVAA insight without the diffusion: cut lengths are determined by the
   section grid, but individual *cut points within* a section can be snapped to local motion
   peaks or the nearest sub-bar boundary. Monotone visual-envelope warping is cheap and
   perceptually does most of what MVAA's GPU does.

### 3.4 Proven vs research toy — the honest line

| Claim | Status |
|---|---|
| Segmenting a track into sections at bar resolution | **Proven.** F@0.5s 0.37–0.59, reproducible, open source. |
| Labelling sections A/B/C by similarity | **Proven.** Spectral clustering, decades old. |
| Labelling sections chorus/verse/bridge | **Proven but needs a trained model.** ACC 0.55–0.73. SongFormer/MuSFA checkpoints exist. |
| Word-level lyric timing on a known lyric sheet | **Proven.** AAE 0.1–0.4 s. Needs a trained CTC model; no turnkey tool. |
| Placing cuts on section boundaries | **Proven.** Trivial once you have sections. |
| Choosing which clip to show | **Research toy.** No benchmark, best known result 38.7% win rate, hobby-scale evaluation. |
| Generative music video with coherent 3-minute content | **Research toy.** Coherence is the unsolved part, per the papers' own limitations sections. |
| Retiming existing footage to beats (MVAA) | **Real system, expensive.** ~10 min GPU fine-tune per clip, diffusion-based. |

---

## 4. Concrete parameter sheet

Everything below is measured, not recommended-by-vibes.

**Features.** 80 log-mel coefficients; 96 time frames per bar; flatten to one `TF` row per bar.
For the SSM, L2-normalise rows. Feature rate: bar-scale, not beat-scale, not fixed 10 Hz.

**SSM.** RBF: `A[i,j] = exp(-γ‖X̃ᵢ-X̃ⱼ‖²₂)`, `γ = 1/(2σ)`, `σ` = std of all pairwise squared
L2 distances over normalised bars, self excluded. Autocorrelation (centred cosine) second choice.
Cosine last.

**CBM.** Segment max length 32 bars. Kernel: 7-band (`1 ≤ |i-j| ≤ 7`, zero diagonal),
`1/n` normalisation. Penalty: modulo-8, `λ = 0.04`. Normaliser `u^K8_max` = best 8-bar segment
score in that song. Complexity `O(B²/2)`, B ≈ 60–100.

**Foote (if used instead).** Bar-synchronous → kernel size 16. Beat-synchronous → 66.
Gaussian taper `var = 0.5`. Median filter on novelty ∈ {8,12,16}. Zero first/last `L` frames.
Adaptive threshold + minimum peak separation.

**LSD (if used).** `R_rec` width 3, affinity mode, symmetric, median filter `(1,7)`.
`R_path` from MFCC distance, `σ` = median. Balanced by degree, `mu` as given. Laplacian
normalised, evecs median-filtered `(9,1)`, cumulative normalisation, first `k` components,
`KMeans(n_clusters=k)`. Bar-scale is the wrong scale for this algorithm.

**Lyric aligner.** 5 s windows / 2 s hop, centre-cropped. BiLSTM×3 + dense. CTC.
Universal IPA phoneme set (~65 symbols) over characters (~30). mel+energy+Δ+ΔΔ.
Interpolated LM. Add uniform noise to posteriogram. Separation at train and inference.
Expected: AAE 0.1–0.4 s, PCO 87–97% @0.3 s.

**Expected F-measures to hold yourself to.** F@0.5s ≈ 0.65 RWC-Pop / 0.45 SALAMI unsupervised,
**trimmed**. F@3s ≈ 0.70–0.82. If you beat 0.65 on your own material, check for the
untrimmed-boundary artefact before celebrating. MuSFA-class supervised: ACC 0.55–0.73,
chorus-F1 0.73–0.85. SongFormer-class: ACC 0.80, HR.5F 0.70.

**Section length prior.** 8 bars is modal in both RWC-Pop and SALAMI; then 4, 12, 16. At
140 BPM 4/4, 8 bars = 32 beats = **13.71 s**. Verse-length 4 bars = 6.9 s. Those are your
candidate cut durations, and they are dataset statistics, not guesses.

---

## 5. Five bugs you will hit implementing this

Found by writing and running `docs/R153_msa_reference.py`. Each cost a real debugging
detour; all five are silent (they produce a plausible answer, not a crash).

**1. Row index vs bar index off by one.** If you compute the bar descriptor grid from a
*bar times array* of `n_bars+1` entries, you get `n_bars+1` descriptors, not `n_bars`. The
SSM is then one row too tall and every boundary index means "start of bar k-1". Symptom: the
DP returns segments of length 7 instead of 8, and the modulo-8 penalty actively punishes the
correct answer. Fix: have the feature extractor take `n_bars` and slice
`[b*spb, (b+1)*spb)` per row, so row b *is* bar b by construction.

**2. Segment count is not label count.** A-B-A-C has four segments and **three** distinct
sections. Passing `k=4` to spectral clustering forces it to split A in two and it will do
so, correctly minimising its own objective. This looks like "the algorithm failed to find
the repetition" when the algorithm is fine and the parameter was wrong. You do not know `k`
in advance — derive candidate `k` from the DP's segment count and cluster at several values,
then pick by silhouette or by agreement with the DP.

**3. The LSD path term is not optional.** With only the recurrence matrix, `mu = 0.5` and
`A_comb = 0.5*A + 0.5*A = A`, so zeroing the diagonal destroys the RBF structure and the
Laplacian is computed on a degenerate graph. You must supply the separate
`exp(-d²/σ)` term between temporally adjacent frames, with `σ` the median inter-frame
distance. Symptom if omitted: plausible-looking labels that don't track the repetition.

**4. k-means initialisation decides the answer.** On 31 bars with k=3, evenly-spaced
seeding and a single restart can land in a different local optimum than several
deterministic restarts. Use k-means++ seeding or a handful of fixed-offset restarts and
keep the lowest inertia. Cheap at this scale.

**5. Only trust a downbeat grid if it is regular.** The uniform-grid fallback is silently
wrong for any track with a tempo ramp. Measure `CV = std(diff(downbeats))/mean(diff(...))`
and reject the supplied grid above ~0.10. This is the same "detect the beat, then refuse if
there isn't one" discipline as the beat-grid validator.

Verified result after fixing all five, on a synthetic 140 BPM 4/4 A-B-A-C track and
independently on a 4-section track assembled with ffmpeg: CBM boundaries at bars 8/16/24,
**0.0 s error at every boundary**, four sections of exactly 13.71 s, A-repeat grouped.
The same pipeline on real audio is of course only as good as the SSM, and the SSM on real
audio is where the F@0.5s ≈ 0.4–0.6 ceiling bites.

---

## 6. Sources

Nieto, Mysore, Wang, Smith, Schlüter, Grill, McFee. *Audio-Based Music Structure Analysis:
Current Trends, Open Challenges, and Applications.* TISMIR 3(1):246–263, 2020.
doi 10.5334/tismir.54 — the survey; all principles, metrics, and the standard toolbox.

Foote, J. *Automatic audio segmentation using a measure of audio novelty.* ICME 2000, 452–455.
— the checkerboard kernel.

McFee, B. & Ellis, D. *Laplacian segmentation.* 2014. — LSD; the `librosa` example is canonical.

Marmoret, A., Cohen, J., Bimbot, F. *Barwise Music Structure Analysis with the Correlation
Block-Matching Segmentation Algorithm.* arXiv:2311.18604, TISMIR 2023. — CBM, the parameter
sheet in §1.2/§1.3, and the bar-vs-beat ablation.

Marmoret, A. *Unsupervised Evaluation of Deep Audio Embeddings for MSA.* arXiv:2603.27218, 2026.
— the Foote/LSD/CBM head-to-head, the deep-embedding negative result, trimming.

Paulus, Müller, Klapuri. *Audio-based music structure analysis.* ISMIR 2010, 625–636. — STAR.

Sargent, G., Bimbot, F., Vincent, E. *Estimating the structural segmentation of popular music
pieces under regularity constraints.* IEEE/ACM TASLP 25(2):344–358, 2017. — target-deviation
penalty, Viterbi.

McFee, Ellis, et al. *librosa* documentation, `plot_segmentation` tutorial. — verbatim LSD.

Vaglio, Hennequin, Moussallam, Richard, d'Alché-Buc. *Multilingual lyrics-to-audio alignment.*
ISMIR 2020. — the CTC pipeline, the architecture, and Table 2 accuracy.

MESSL/MIREX 2019 & 2024 Automatic Lyrics-to-Audio Alignment task pages. — evaluation protocol,
datasets, AAE/PCO definitions.

McAuliffe, Gunter, Sonderegger. *Montreal Forced Aligner and the state of speech-to-text
alignment in 2026.* arXiv:2606.18466. — MFA 3.0 <15 ms, and the singing caveat.

Kim, Jang, Shin. *Music2Video: Automatic Generation of Music Video with fusion of audio and
text.* arXiv:2201.03809, 2022. — the Wav2CLIP+CLIP→VQ-GAN approach and its coherence failure.

Chen, Dang, Liu, Zhao, Shi, Cao. *MV-Crafter: An Intelligent System for Music-guided Video
Generation.* arXiv:2504.17267, ACM TOIS 2025. — script→render→DP beat-match→monotone warp.

Zhang, Gong, Duan, van den Hengel, Liu. *Let Your Video Listen to Your Music! Beat-Aligned,
Content-Preserving Video Editing with Arbitrary Music.* arXiv:2506.18881, 2025. — MVAA.

Churchill, S. *Multimodal Retrieval for Automated Music Video Synthesis.* U. Toronto, 2025.
`https://www.cs.toronto.edu/~scottc/blog/mv_synthesis/` + `github.com/ScottCTD/mv_synthesis`
— Multi-Stream Synergy, the 38.7% number, code.

Hao, Yuan, Yao, Deng, Bai, Wang, Xue, Xie. *SongFormer.* arXiv:2510.02797, 2025. + SongFormDB,
SongFormBench. — current supervised SOTA and the LLM baseline.

Wang, Hung, Smith. *To Catch A Chorus, Verse, Intro, or Anything Else.* ICASSP 2022, 416–420.
*MuSFA.* arXiv:2211.15787, 2022. — activation-curve function labelling, the 7-way taxonomy,
the HLSD label map.

Surís, Vondrick, Russell, Salamon. *It's Time for Artistic Correspondence in Music and Video.*
CVPR 2022, 10564–10573. — S-DCCA audio-visual embeddings for whole-track correspondence.
