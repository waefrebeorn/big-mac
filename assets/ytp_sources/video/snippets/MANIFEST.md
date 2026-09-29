# YTP source snippets — R163
#
# Media is gitignored (.gitignore: assets/ytp_sources/video/**/*.mp4); this
# manifest is the tracked record. Probe numbers come from `build/wb_beat_probe`
# (src/wb_beatgrid.c), not from eyeballing.
#
# Columns: file | WxH | dur | est BPM | comb_peak | verdict
# comb_peak is the validity metric, threshold 0.30. Measured reference bands:
#   0.80-0.87  beat clearly present        0.03-0.16  no usable pulse
#
314cfa6d953b_480p.mp4   480x256    2.97s    78.3    0.1234  WEAK
4295ac44e39a_480p.mp4   480x352   13.10s   184.6    0.4056  VALID
b4b47740d7c0_480p.mp4   256x480    3.53s   198.8    0.4278  VALID
e8560bd43c7b_480p.mp4   480x256   13.07s   103.4    0.2115  WEAK

## Content

- **4295ac44e39a** (VALID, 184.6 BPM) — SpongeBob SquarePants solo dance in his
  pineapple house; dimming lights at the end. Cartoon character, upbeat rhythm.
- **b4b47740d7c0** (VALID, 198.8) — tabby kitten mid-meow, shot on a green
  screen (chroma key), 256x480 vertical so it needs a fit, not a crop.
  Single vocalisation arc, ideal as a cut-in accent.
- **e8560bd43c7b** (WEAK, 103.4) — live singer on a stage with a handheld mic.
  A real performer, NOT a voice-synthesis target: the recorded audio is
  quotable as-is, but it must not be repitched into a synthetic performance.
- **314cfa6d953b** (WEAK, 78.3) — short clip, no usable pulse.

## Why two are VALID

These are the first real-world files in this repo to come back VALID from
wb_beatgrid, and they do so for a reason worth recording: both contain
genuine rhythmic performance (a dance, a single loud vocal onset). That is
the property the SNL sketch lacks — it measures comb_peak 0.0000 / NONE
because a studio-audience bed has no pulse. The validator is discriminating
on real material, not just synthetic click tracks.

## Suggested use

Cut the dance and the meow to a beat grid. For the meow, a 4-on-the-floor
grid at ~200 BPM puts the vocal onset on a downbeat with minimal repitching
(none). See the standing note in the repo about real performers.
