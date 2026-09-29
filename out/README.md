# Reference renders (R164)

Regenerable; media is gitignored. All numbers below were MEASURED on the
finished files, not on the plans that produced them.

| file | dur | visible cuts | grid | structure |
|---|---|---|---|---|
| `ytp/ytp_barbie_beats_140bpm.mp4` | 41.1s | 84 | 140 BPM (comb 0.8173 VALID) | beat-sync montage, 3 distinct sources |
| `ytp/ytp_poopisms_140bpm.mp4` | 29.5s | 51 | 140 BPM | genre YTP: stutter/reverse/zoom/fry + earrape |
| `ytpmv/ytpmv_iwerks_117bpm_sections.mp4` | 37.1s | 87 | 117.5 BPM (comb 0.5451 VALID) | section-aware, 3 sections from SSM novelty |

Measured with:
  ffmpeg -i <f> -vf "fps=15,scale=64:36,format=gray" -f rawvideo - \
    | ./build/wb_cut_check 64 36 50

## The two are different genres, and the difference is structural

**YTP** is absurdist collage defined by its *poopisms* - stutter loop,
forward-reverse, mysterious zoom, earrape. Sources are interchangeable; the
technique is the content. Cutting to a beat grid is necessary but not
sufficient: a YTP with no poopisms is just a montage.

**YTPMV** is a musical performance where the video is *downstream of the
audio* - clips are cut to the music's phrasing, not to a generic grid. The
hard test: mute it and a listener can still name the melody. Shot length
follows section boundaries found by self-similarity novelty.

## What is NOT here

No voice synthesis of a real person. The YTPMV genre treats pitch-shifted
speech as its core technique, but that is a choice about real, identifiable
people's voices and it is not one this pipeline makes.
