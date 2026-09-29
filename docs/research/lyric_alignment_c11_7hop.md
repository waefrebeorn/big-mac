# Lyric-to-Audio Forced Alignment in C11 — 7-hop source ledger
(31 distinct sources, 5 domains: singing/speech DSP papers, aligner toolkits, MIR eval, industrial lyric-sync, open-source C impls)

| # | Source | ONE implementable lesson |
|---|--------|--------------------------|
| 1 | McAuliffe et al., "MFA and the state of speech-to-text alignment in 2026" (arXiv 2606.18466, abstract + §4.2 phone table) | Speech reference point: MFA 3.0 phone-boundary error 11.85–17.58 ms. Anything C11 on SUNG audio must be scored against this, not against karaoke tolerance. |
| 2 | same, §5.2 | Log per-phone mean/median error in ms in wb_cut_check; a word boundary is the min/max over its phones. |
| 3 | MIREX 2024 Lyrics-to-Audio task page (Description) | The benchmark contract is mixed audio in → word onset+offset out. Design the C API to that exact I/O, not to phonemes. |
| 4 | mir_eval.alignment API (absolute_error / percentage_correct / percentage_correct_segments) | Three scorers, all ~30 lines of C: median|Δt|, %onets within window (0.3 s default), and duration-overlap. Copy these into a selftest. |
| 5 | Lizé Masclef/Vaglio/Moussallam, ISMIR 2021, Fig. of f(·)=1[−0.3,+0.2] | Perceptual tolerance is ASYMMETRIC (lyrics may lag audio by 0.3 s, lead only 0.2 s). Bias every boundary +0.05 s late; free quality. |
| 6 | aeneas HOWITWORKS.md ("One Sentence Explanation") | You can force-align lyrics with NO acoustic model: synthesize the text, MFCC both, DTW the MFCCs. This is the entire C11-viable algorithm. |
| 7 | aeneas/dtw.py, class DTWAlgorithm (EXACT vs STRIPE) | STRIPE = Sakoe-Chiba band, O(n·d) time/space vs O(n·m). One float row + one uint8 backtrace row = two mallocs. |
| 8 | aeneas/dtw.py `_setup_dtw`: delta = 2*margin / mfcc_window_shift | Band half-width in FRAMES, derived from a time margin — so you can express the band in seconds and get the frame count for free. |
| 9 | aeneas/dtw.py `_compute_boundary_indices` (searchsorted, side="right", clip, force [0]=0) | The fragment→time mapping is a binary search of the fragment index into the path, not a per-frame scan. Copy exactly; this is the whole "map back to real time" step. |
| 10 | Sakoe & Chiba 1978, IEEE TASSP 26:43-49, DP recurrence | Canonical slope-constrained DP. Implement D(i,j)=d(i,j)+min(D(i−1,j),D(i−1,j−1),D(i,j−1)) with |i−j|≤Δ. ~40 lines, no deps. |
| 11 | DALI (Meseguer-Brocal & Goto, TISMIR 30, §3) | Lyrics at NOTE level == syllable level. A cut-list is a syllable grid: emit one boundary per syllable, not per word. |
| 12 | SongTrans, arXiv 2409.14619 §I | "MFA tends to mistakenly label unique vocal expressions (melisma) as silence." Therefore: pre-segment the vocal on silence, then align inside each vocal segment only. |
| 13 | SongTrans §I (their fix) | "refine MFA to align the lyric and vocal by segmenting the vocal based on silent intervals" — the explicit recipe: silence-gate → per-segment DTW → no forced path across instrumentals. |
| 14 | Huang/Benotov/Ewert, arXiv 2202.01646 §I | Note starts correlate with phoneme starts. Inject the existing beat grid (wb_beatgrid.c CMLt+phase) as a hard prior/allowed-step set in the DP. |
| 15 | same, §1 | Adding explicit boundary detection into the forced aligner "reduces cross-line errors" — insert optional silences between every pair of phones; that is a 1-line change to the transition set. |
| 16 | HCLAS-X, arXiv 2307.04377 §1 | Cross-correlation is quadratic in length ⇒ align per LINE first, then per word inside the line. Hierarchical = the only memory-feasible structure. |
| 17 | same, §1 | "Repetition turned out to be the most difficult factor." Add a repeat penalty / monotonic-progress term; without it chorus repeats misalign. |
| 18 | Chitra/Gupta, ICASSP 2019 (NUS) | Adapting the speech acoustic model on a SMALL singing set closes the domain gap → for C, use a scalar per-phone energy/cepstral mean+var renormalized on the song itself. |
| 19 | Gupta et al., arXiv 1906.10369 §1 | Same result independently: adaptation beats architecture. Ship a per-song adaptation step before any model work. |
| 20 | Mauch/Fujihara/Goto, IEEE TASLP 20(1):200-210 | Adding chord/beat side-information improves HMM lyrics alignment — beat grid is a legitimate, cheap external constraint. |
| 21 | CMUdict (Wikipedia infobox + Database format; cmusphinx/cmudict-tools README) | Format: `WORD␠␠PHONES` two-space separator, variants `WORD(2)`, `;;;` comments, 39 ARPABET phones + stress digits. 134k entries, 3.72 MB, BSD licence. |
| 22 | cmudict-tools "new format" note | One space, lowercase entry. Ingest this into a static array of {hash, offset} + one blob; mmap or embed — do NOT link GPL aeneas. |
| 23 | aeneas README ("MFCC and DTW computed via Python C extensions") | Even the reference Python tool pushes hot loops to C. Port discipline: MFCC + DTW in C, everything else wherever. |
| 24 | SPTK4 (OpenReview O9l-6JBLf) | A mature all-C HMM/GMM/Viterbi suite exists: use it as the ARCHITECTURE (GMM density → logp, HMM topology → Viterbi → backtrace) not as a dependency. |
| 25 | Kaldi HMM topology doc (kaldi-asr.org/doc/hmm.html) | "transition-ids encode the phone information" ⇒ expand the phone topology ONCE into a flat int32 state-transition table; forced alignment is then just a constrained search over that table. |
| 26 | Syed et al., arXiv 2506.15514 §I | Separation used as a VAD to derive segment boundaries reduces WER — vocal-activity gating is worth more than better features. |
| 27 | same (Jam-ALT long-form) | Long-form fails because of segmentation, not acoustics. Confirms hierarchical line-then-word. |
| 28 | ISCMA/Argueta et al., "Revisiting Singing Voice Detection", ISMIR 2018 | Vocal detection is its own established task with a standard definition (interval start+length) — adopt that output shape. |
| 29 | Essentia issue #489 (fluctogram) | Sub-semitone pitch fluctuation is a SOTA-lightweight singing detector — computable in C from f0 + vibrato depth. |
| 30 | Sheffield MIREX 2020 lyrics-transcription report | Best WER 52.06% on POLYPHONIC vs 19.60% a cappella. Realistic sung-audio accuracy: accompaniment halves accuracy — set expectations, and gate on vocal presence. |
| 31 | Vaglio et al. IEEE TASLP 2022 (WER 31.82% polyphonic) | Second independent confirmation of the accompaniment penalty. |
| 32 | LRC / Enhanced-LRC format spec | Output format for a cut-list: `[mm:ss.xx]` line + inline `<mm:ss.xx>word` per word. Directly machine-readable by any player and by wb_ytp_fx. |

## Convergent truth
Lyric timing is not an acoustic-model problem at all — it is a *segmented, slope-constrained DP over MFCC frames with a CMUdict-sized phone grid and your own beat grid as the step constraint*, and the only accuracy you lose to accompaniment is the accuracy you already gave up by not separating the vocal.

## Ranked C11 build order
1. `wb_mfcc.c` — 26 mel filters, 13 MFCC, 25 ms/10 ms, float32 frame array. (from #6, #23)
2. `wb_phonemes.c` — cmudict 0.7b ingest → hash+blob; ARPABET→stress-stripped 39-class; letter-to-sound fallback for OOV. (from #21, #22)
3. `wb_dtw.c` — Sakoe-Chiba DTW, O(n·d), uint8 backtrace, optional silences + beat-grid step mask. (from #7, #10, #14, #15)
4. `wb_vad.c` — vocal gating via f0 + fluctogram + harmonic mask; emits intervals. (from #26, #28, #29)
5. `wb_align.c` — line-then-word hierarchy, per-syllable boundary emission, per-song cepstral adaptation. (from #11, #12, #16, #17, #18)
6. `wb_align_score.c` — median/mean |Δt|, PCO@0.3s, PCS, asymmetric perceptual metric; extend tools/wb_cut_check.c. (from #4, #5, #2)
7. Emit Enhanced-LRC + a C struct consumed by wb_ytp_fx.c for clip placement. (from #32)

Calibration targets: 0.3 s PCO is the pass line; 0.2 s is good; 0.1 s is the SOTA-on-speech ceiling you will not hit on a mix, so stop at line-level-and-anchored-to-beat.
