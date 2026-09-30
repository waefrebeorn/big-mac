/* test_sampler_inst.c — Sampler Instrument + Piano Roll tests (R102) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

extern "C" {
#include "wbus/wbus_compositor.h"
}

#define CHECK(c, m) do { if (c) { p++; printf("  PASS: %s\n", m); } \
                         else { f++; printf("  FAIL: %s\n", m); } } while(0)

int main(void) {
    int p = 0, f = 0;

    printf("=== R102: Sampler Instrument + Piano Roll ===\n\n");

    /* ---- Sampler Instrument ---- */
    printf("--- Sampler Instrument ---\n");
    wb_sampler_inst s;
    wb_sampler_init(&s);
    CHECK(s.volume == 1.0f, "sampler: default volume=1.0");
    CHECK(s.n_regions == 0, "sampler: starts empty");

    /* Create a test sample: 1kHz sine, 4800 frames @ 48kHz */
    int n_frames = 4800;
    float *sample = (float *)malloc(n_frames * sizeof(float));
    for (int i = 0; i < n_frames; i++)
        sample[i] = sinf(i * 2.0f * M_PI * 1000.0f / 48000.0f);

    int region = wb_sampler_add_region(&s, sample, n_frames, 1, 60, "phoneme_a");
    CHECK(region == 0, "sampler: first region index=0");
    CHECK(s.n_regions == 1, "sampler: 1 region added");
    CHECK(strcmp(s.regions[0].name, "phoneme_a") == 0, "sampler: region name");

    /* Play the sample at root note (should be original pitch) */
    float output[4800] = {0};
    int written = wb_sampler_play_note(&s, 60, 1.0f, output, 4800, 1, 48000.0f);
    CHECK(written > 0, "sampler: played note produces output");

    /* Check that output has content */
    float max_val = 0;
    for (int i = 0; i < written; i++)
        if (fabsf(output[i]) > max_val) max_val = fabsf(output[i]);
    CHECK(max_val > 0.1f, "sampler: output has signal");

    /* Play at higher note (should be shorter due to pitch shift) */
    float output2[4800] = {0};
    int written2 = wb_sampler_play_note(&s, 72, 1.0f, output2, 4800, 1, 48000.0f);
    CHECK(written2 > 0, "sampler: played higher note");
    CHECK(written2 < written, "sampler: higher note = shorter (pitch up)");

    /* Velocity check */
    float output3[4800] = {0};
    wb_sampler_play_note(&s, 60, 0.5f, output3, 4800, 1, 48000.0f);
    float max3 = 0;
    for (int i = 0; i < 4800; i++)
        if (fabsf(output3[i]) > max3) max3 = fabsf(output3[i]);
    CHECK(max3 < max_val, "sampler: lower velocity = quieter");

    wb_sampler_free(&s);
    free(sample);
    CHECK(1, "sampler: freed");

    /* ---- Piano Roll ---- */
    printf("\n--- Piano Roll ---\n");
    wb_piano_roll pr;
    wb_piano_init(&pr, 120.0f, 4, 4);
    CHECK(pr.bpm == 120.0f, "piano: BPM=120");
    CHECK(pr.beats_per_bar == 4, "piano: 4/4 time");
    CHECK(pr.bars == 4, "piano: 4 bars");

    /* Add notes */
    int n1 = wb_piano_add_note(&pr, 0, 0, 0, 60, 1.0f, TICKS_PER_BEAT);
    CHECK(n1 == 0, "piano: first note index=0");
    int n2 = wb_piano_add_note(&pr, 0, 1, 0, 64, 0.8f, TICKS_PER_BEAT);
    CHECK(n2 == 1, "piano: second note index=1");
    int n3 = wb_piano_add_note(&pr, 0, 2, 0, 67, 0.9f, TICKS_PER_BEAT);
    CHECK(n3 == 2, "piano: third note index=2");
    CHECK(pr.n_notes == 3, "piano: 3 notes added");

    /* Get notes at a tick */
    int indices[16];
    int count = wb_piano_get_notes_at(&pr, 0, indices, 16);
    CHECK(count >= 1, "piano: found notes at tick 0");

    /* Transpose */
    wb_piano_transpose(&pr, 2);
    CHECK(pr.notes[0].note == 62, "piano: transposed +2 semitones");

    /* Total ticks */
    int total = wb_piano_total_ticks(&pr);
    CHECK(total == 4 * 4 * TICKS_PER_BEAT, "piano: total ticks");

    /* Quantize test: use init's default grid (4 = 16th notes) */
    wb_piano_roll pr2;
    wb_piano_init(&pr2, 120.0f, 4, 1);
    /* quantize_grid=4 (16th), quantize_strength=100 by default */
    /* Add note at tick 50 (should snap to 0 since 50 < 60) */
    int qn = wb_piano_add_note(&pr2, 0, 0, 50, 60, 1.0f, TICKS_PER_BEAT);
    int snapped_tick = pr2.notes[qn].tick_position;
    /* With 16th-note grid (120 ticks), 50 should snap to 0 */
    CHECK(snapped_tick == 0, "piano: quantized 50->0");

    /* ---- Clip Triggers ---- */
    printf("\n--- Clip Triggers ---\n");
    wb_clip_triggers ct;
    wb_clip_triggers_init(&ct);
    wb_clip_triggers_map(&ct, 60, 0, 0.0f);
    wb_clip_triggers_map(&ct, 64, 1, -12.0f);
    wb_clip_triggers_map(&ct, 67, 2, 0.0f);

    float pitch_shift;
    int clip = wb_clip_triggers_find(&ct, 60, &pitch_shift);
    CHECK(clip == 0, "clips: note 60 -> clip 0");
    clip = wb_clip_triggers_find(&ct, 64, &pitch_shift);
    CHECK(clip == 1, "clips: note 64 -> clip 1");
    CHECK(pitch_shift == -12.0f, "clips: note 64 pitch shift -12");

    /* ---- Harmony Generator ---- */
    printf("\n--- Harmony Generator ---\n");
    wb_harmony_gen hg;
    wb_harmony_init(&hg);
    CHECK(hg.n_voices == 1, "harmony: default 1 voice");
    CHECK(hg.voices[0].interval_semitones == 4, "harmony: default third");

    wb_harmony_add_voice(&hg, 7, 0.7f); /* fifth */
    CHECK(hg.n_voices == 2, "harmony: added fifth");

    /* Generate harmony from source piano roll */
    wb_piano_roll source;
    wb_piano_init(&source, 120.0f, 4, 1);
    wb_piano_add_note(&source, 0, 0, 0, 60, 1.0f, TICKS_PER_BEAT);
    wb_piano_add_note(&source, 0, 1, 0, 64, 0.8f, TICKS_PER_BEAT);

    wb_piano_roll harmony;
    wb_piano_init(&harmony, 120.0f, 4, 1);
    int added = wb_harmony_generate(&hg, &source, &harmony);
    CHECK(added == 4, "harmony: generated 4 notes (2 melody x 2 voices)");

    /* ---- Stutter Retrigger ---- */
    printf("\n--- Stutter Retrigger ---\n");
    wb_stutter_cfg stutter;
    stutter.retrigger_count = 4;
    stutter.retrigger_div = 4; /* 16th notes */
    stutter.velocity_decay = 0.8f;

    wb_piano_roll stutter_output;
    wb_piano_init(&stutter_output, 120.0f, 4, 1);
    stutter_output.quantize_strength = 0; /* disable quantize for precise stutter */
    wb_piano_note source_note;
    memset(&source_note, 0, sizeof(source_note));
    source_note.active = 1;
    source_note.note = 60;
    source_note.velocity = 1.0f;
    source_note.length = TICKS_PER_BEAT;
    int stutters = wb_stutter_apply(&stutter, &source_note, &stutter_output, 0, 0, 0);
    printf("     stutters=%d n_notes=%d div=%d decay=%.2f vel=%.2f\n",
           stutters, stutter_output.n_notes,
           stutter.retrigger_div, stutter.velocity_decay, source_note.velocity);
    for (int i = 0; i < stutter_output.n_notes && i < 8; i++)
        printf("       note %d: pitch=%d tick=%d len=%d vel=%.4f\n", i,
               stutter_output.notes[i].note, stutter_output.notes[i].tick_position,
               stutter_output.notes[i].length, stutter_output.notes[i].velocity);
    if (stutters < 0) printf("     DIAG stutter returned -%d\n", -stutters);
    CHECK(stutters == 4, "stutter: 4 retriggers");

    /* R205: the count was the ONLY assertion, and it is satisfied by writing
     * four copies of anything at all. Mutation M1 - reading source->length
     * where the function means source->velocity, which is the exact mechanism
     * of the field-swap bug this milestone fixed - SURVIVED at 35/0, because
     * with length = 480 as the velocity every retrigger still gets written
     * (480 * 0.8^r stays above 0.05 for all four) and still comes to 4.
     *
     * The note CONTENT is what distinguishes a stutter from four arbitrary
     * notes, so it is asserted here: the pitch must be carried through, the
     * retriggers must be SPACED (sub_ticks = TICKS_PER_BEAT/retrigger_div =
     * 120 ticks apart), and the velocities must follow 1.0 * 0.8^r.
     */
    CHECK(stutter_output.n_notes == 4, "stutter: four notes written to the roll");
    if (stutter_output.n_notes == 4) {
        int pitches_ok = 1, spacing_ok = 1, decay_ok = 1;
        for (int i = 0; i < 4; i++) {
            const wb_piano_note *n = &stutter_output.notes[i];
            printf("       retrig %d: pitch=%d tick=%d len=%d vel=%.4f\n",
                   i, n->note, n->tick_position, n->length, n->velocity);
            if (n->note != 60) pitches_ok = 0;
            if (n->tick_position != i * (TICKS_PER_BEAT / 4)) spacing_ok = 0;
            float want = 1.0f * powf(0.8f, (float)i);
            if (fabsf(n->velocity - want) > 0.01f) decay_ok = 0;
        }
        CHECK(pitches_ok, "stutter: every retrigger keeps the source pitch (60)");
        CHECK(spacing_ok, "stutter: retriggers are spaced 120 ticks apart (16ths)");
        CHECK(decay_ok, "stutter: velocities follow 1.0 * 0.8^r");
        /* The decayed velocities must actually be audible, i.e. the decay is
         * applied to the SOURCE velocity and not to some other field. */
        CHECK(stutter_output.notes[0].velocity < 1.5f,
              "stutter: the first retrigger is at the source velocity, not scaled by length");

    /* R205: the 0.05 decay floor is only reached when the decay is steep
     * enough or the count is high enough - at 0.8 over 4 notes the last
     * velocity is 0.512, so the floor is never consulted and mutation M6
     * (moving the floor to 1e-7) SURVIVED at 40/0. A floor nobody can observe
     * is not a floor. This case reaches it: 32 retriggers at 0.7 decay ends at
     * 0.7^31 = 1.1e-5, far below 0.05, so the loop must stop early and the
     * number written must be the count of velocities that clear the floor. */
    {
        wb_stutter_cfg deep;
        deep.retrigger_count = 32;
        deep.retrigger_div = 8;
        deep.velocity_decay = 0.7f;
        wb_piano_roll deep_out;
        wb_piano_init(&deep_out, 120.0f, 4, 1);
        deep_out.quantize_strength = 0;
        int got = wb_stutter_apply(&deep, &source_note, &deep_out, 0, 0, 0);
        int want = 0;
        for (int r = 0; r < 32; r++) { if (powf(0.7f, (float)r) < 0.05f) break; want++; }
        printf("     deep decay: 32 requested, %d written, floor reached at %d\n",
               got, want);
        CHECK(got > 4, "a deep decay writes more than the shallow case");
        CHECK(got == want,
              "the decay floor stops the retriggers at the right index");
        CHECK(deep_out.n_notes == got, "and the roll holds exactly those notes");
    }
    }

    /* ---- Bass Drop ---- */
    printf("\n--- Bass Drop ---\n");
    wb_bass_drop_cfg bass_cfg;
    wb_bass_drop_init(&bass_cfg);
    CHECK(bass_cfg.bass_threshold == 48, "bass: threshold=C3");

    wb_piano_roll bass_roll;
    wb_piano_init(&bass_roll, 120.0f, 4, 1);
    wb_piano_add_note(&bass_roll, 0, 0, 0, 36, 1.0f, TICKS_PER_BEAT); /* C2 = bass */
    wb_piano_add_note(&bass_roll, 0, 1, 0, 60, 0.8f, TICKS_PER_BEAT); /* C4 = not bass */

    int bass_processed = wb_bass_drop_process(&bass_cfg, &bass_roll);
    CHECK(bass_processed == 1, "bass: processed 1 bass note");
    CHECK(bass_roll.notes[0].note == 24, "bass: C2 dropped to C1");
    CHECK(bass_roll.notes[1].note == 60, "bass: non-bass unchanged");

    /* ---- NULL Safety ---- */
    printf("\n--- NULL Safety ---\n");
    wb_sampler_init(NULL);
    wb_sampler_add_region(NULL, NULL, 0, 0, 0, NULL);
    wb_sampler_play_note(NULL, 0, 0, NULL, 0, 0, 0);
    wb_sampler_free(NULL);
    wb_piano_init(NULL, 0, 0, 0);
    wb_piano_add_note(NULL, 0, 0, 0, 0, 0, 0);
    wb_piano_get_notes_at(NULL, 0, NULL, 0);
    wb_piano_dedupe(NULL);
    wb_piano_transpose(NULL, 0);
    wb_clip_triggers_init(NULL);
    wb_clip_triggers_map(NULL, 0, 0, 0);
    wb_clip_triggers_find(NULL, 0, NULL);
    wb_harmony_init(NULL);
    wb_harmony_add_voice(NULL, 0, 0);
    wb_harmony_generate(NULL, NULL, NULL);
    wb_bass_drop_init(NULL);
    wb_bass_drop_process(NULL, NULL);
    CHECK(1, "NULL inputs don't crash");

    printf("\n=== Results: %d/%d passed ===\n", p, p + f);
    return f > 0 ? 1 : 0;
}
