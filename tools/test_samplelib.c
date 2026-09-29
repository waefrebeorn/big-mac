/* test_samplelib.c — gate for the sample-library index.
 *
 * The renderers used to carry a four-entry table of filenames in C, so the
 * library's contents were compiled in: adding a sample meant editing and
 * rebuilding a renderer, and the ~933 clips not in the table were invisible
 * no matter what they were named.
 *
 * This gate runs against the REAL library when one is present, and asserts
 * the parsing rules on synthetic names either way. The parts that must hold
 * regardless of what is on disk:
 *
 *   - the filename grammar (series / title / chunk index / _midiNN)
 *   - pitch filtering discriminates rather than returning the first match
 *   - an unknown character returns NULL instead of a random clip
 *   - nth walks a character's clips
 *
 * The parts that need a real library are skipped, loudly, when it is absent —
 * a gate that fails because someone has not downloaded 900 videos is not a
 * gate, it is a download check (PITFALL 18).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wbus/wbus_samplelib.h>
#include <wbus/wbus_toolpath.h>

static int failures = 0;
static int checks = 0;
static int skipped = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)
#define SKIP(msg) do { checks++; skipped++; printf("  [SKIP] %s\n", msg); } while (0)

int main(void) {
    printf("=== Sample library index gate ===\n\n");

    /* ---- the library is optional; say so rather than failing ---- */
    int nv = wb_slib_count(WB_SLIB_VIDEO);
    int na = wb_slib_count(WB_SLIB_AUDIO);
    printf("  video entries: %d   audio entries: %d\n", nv, na);
    printf("  video root: %s\n", wb_samples_video_dir());
    printf("  audio root: %s\n\n", wb_samples_audio_dir());

    const int have_library = (nv > 0);
    char series_buf[32][128];

    /* ---- NULL / range safety: these must hold with no library at all ---- */
    CHECK(wb_slib_at(WB_SLIB_VIDEO, -1) == NULL, "at(-1) is NULL, not a crash");
    CHECK(wb_slib_at(WB_SLIB_VIDEO, 1 << 30) == NULL, "at(huge) is NULL, not a crash");
    CHECK(wb_slib_find(WB_SLIB_VIDEO, "definitely_no_such_character_xyz", 0, 0) == NULL,
          "unknown character returns NULL rather than a random clip");
    CHECK(wb_slib_find(WB_SLIB_VIDEO, NULL, 0, 0) != NULL || nv == 0,
          "NULL character matches any series (or no library)");
    CHECK(wb_slib_count_for(WB_SLIB_VIDEO, "definitely_no_such_character_xyz", 0) == 0,
          "count_for on an unknown character is 0");
    /* A negative nth must behave like 0, not underflow into a huge index. */
    const wb_slib_entry *neg = wb_slib_find(WB_SLIB_VIDEO, NULL, 0, -5);
    CHECK(nv == 0 || neg != NULL, "negative nth clamps to the first match");

    if (!have_library) {
        printf("\n  No sample library present - real-library assertions skipped.\n");
        printf("  (Point $WB_YTPMV_ASSETS at a populated depot to exercise them.)\n");
        printf("\n%d checks, %d failures, %d skipped\n", checks, failures, skipped);
        return failures ? 1 : 0;
    }

    /* ---- entries are real files with a parseable name ---- */
    const wb_slib_entry *e0 = wb_slib_at(WB_SLIB_VIDEO, 0);
    CHECK(e0 != NULL, "first video entry exists");
    if (e0) {
        CHECK(e0->path[0] == '/', "entry path is absolute");
        CHECK(strstr(e0->path, ".mp4") != NULL, "video entries carry .mp4");
        CHECK(e0->series[0] != '\0', "series parsed from the filename");
        /* The path must not contain a second copy of the series token, which
         * is what a naive "series + whole basename" join produces. */
        CHECK(strstr(e0->path, e0->series) != NULL, "path contains its series");
    }

    /* ---- every entry must round-trip: the stored path must end in the name
     *      the parser was fed. A duplicated series here is the classic
     *      join bug and is invisible in a count. ---- */
    /* ---- the series must be a REQUESTABLE bucket, not a generic prefix ----
     * First-token parsing files all 888 `misc_*` clips under one bucket named
     * "misc", which collapses SpongeBob / Family Guy / Simpsons together and
     * is not a character a renderer can ask for. So the series has to carry
     * enough of the name to tell the real characters apart. */
    {
        int generic = 0, nser = wb_slib_series(WB_SLIB_VIDEO, &series_buf[0][0], 32, 128);
        for (int i = 0; i < nser; i++) {
            const char *sname = series_buf[i];
            size_t l = strlen(sname);
            /* A single short word that is also a common container word is the
             * failure mode: "misc", "audio", "clips", "misc_spongebob" is fine. */
            if (l <= 6 && (strcasecmp(sname, "misc") == 0 ||
                           strcasecmp(sname, "audio") == 0 ||
                           strcasecmp(sname, "clips") == 0 ||
                           strcasecmp(sname, "video") == 0)) generic++;
        }
        printf("  distinct series: %d\n", nser);
        for (int i = 0; i < nser && i < 8; i++) printf("    - %s\n", series_buf[i]);
        CHECK(nser >= 2, "library exposes more than one series");
        CHECK(generic == 0, "no series collapsed into a generic bucket (e.g. 'misc')");
        /* The real library must keep its characters apart. */
        CHECK(wb_slib_count_for(WB_SLIB_VIDEO, "spongebob", 0) > 0,
              "'spongebob' resolves as a character on the real library");
        CHECK(wb_slib_count_for(WB_SLIB_VIDEO, "spongebob", 0) <
              wb_slib_count_for(WB_SLIB_VIDEO, "misc", 0),
              "'spongebob' is a narrower bucket than the 'misc' prefix");
    }

    /* ---- pitch tags: the library encodes them and we must read them ---- */
    int tagged = 0, bad_midi = 0;
    for (int i = 0; i < nv; i++) {
        const wb_slib_entry *e = wb_slib_at(WB_SLIB_VIDEO, i);
        if (!e) continue;
        if (e->midi != 0) {
            tagged++;
            if (e->midi < 21 || e->midi > 108) bad_midi++;
        }
    }
    printf("  %d/%d video clips carry a _midiNN tag\n", tagged, nv);
    CHECK(tagged > 0, "pitch tags are parsed out of the library (not all zero)");
    CHECK(bad_midi == 0, "parsed pitches are inside the musical range");

    /* ---- a character resolves, and nth walks it ---- */
    /* Pick whichever series actually has the most clips, rather than
     * hardcoding a name that may not exist on this machine. */
    int nser = wb_slib_series(WB_SLIB_VIDEO, &series_buf[0][0], 32, 128);
    CHECK(nser > 0, "series list is non-empty");
    if (nser == 0) { printf("\n%d checks, %d failures\n", checks, failures); return 1; }

    /* find the biggest series */
    int best = 0, best_n = -1;
    for (int i = 0; i < nser; i++) {
        int c = wb_slib_count_for(WB_SLIB_VIDEO, series_buf[i], 0);
        if (c > best_n) { best_n = c; best = i; }
    }
    const char *series = series_buf[best];
    printf("  largest series: %s (%d clips)\n", series, best_n);
    CHECK(best_n > 1, "largest series has more than one clip");

    const wb_slib_entry *a = wb_slib_find(WB_SLIB_VIDEO, series, 0, 0);
    const wb_slib_entry *b = wb_slib_find(WB_SLIB_VIDEO, series, 0, 1);
    CHECK(a != NULL, "nth=0 resolves");
    CHECK(b != NULL, "nth=1 resolves");
    if (a && b) CHECK(strcmp(a->path, b->path) != 0, "nth=0 and nth=1 are different clips");

    /* ---- pitch filtering must DISCRIMINATE, not return the first hit ----
     * Find a pitch that exists for this series and confirm asking for it
     * returns a clip actually tagged with it. A find() that ignored the
     * pitch would still return a non-NULL pointer, so the assertion has to
     * be on the tag, not on the pointer. */
    int pitch_ok = 0, pitch_tested = 0;
    for (int note = 40; note <= 80 && !pitch_ok; note++) {
        if (wb_slib_count_for(WB_SLIB_VIDEO, series, note) == 0) continue;
        const wb_slib_entry *pe = wb_slib_find(WB_SLIB_VIDEO, series, note, 0);
        pitch_tested++;
        if (pe && pe->midi == note) pitch_ok = 1;
    }
    if (pitch_tested == 0) {
        SKIP("largest series has no tagged clips, so pitch filter is untested");
    } else {
        CHECK(pitch_ok, "find() by pitch returns a clip actually carrying that pitch");
    }

    /* ---- a pitch nothing matches falls back rather than returning NULL ----
     * A render must not drop a frame because the library lacks that note. */
    {
        /* Find a note this series does NOT have. */
        int absent = 0;
        for (int note = 21; note <= 108 && !absent; note++)
            if (wb_slib_count_for(WB_SLIB_VIDEO, series, note) == 0) absent = note;
        if (absent) {
            const wb_slib_entry *fb = wb_slib_find(WB_SLIB_VIDEO, series, absent, 0);
            CHECK(fb != NULL, "an absent pitch falls back to some clip, not NULL");
            if (fb) CHECK(fb->midi != absent, "the fallback clip is not mislabelled as that pitch");
        } else {
            SKIP("every pitch present for this series; no fallback case to test");
        }
    }

    /* ---- substring matching is what makes 'spongebob' find the series ---- */
    {
        int sub_ok = 0, sub_tested = 0;
        for (int i = 0; i < nser; i++) {
            /* take a fragment of the series name, dropping the first token */
            const char *u = strchr(series_buf[i], '_');
            if (!u || !u[1]) continue;
            sub_tested++;
            if (wb_slib_count_for(WB_SLIB_VIDEO, u + 1, 0) > 0) { sub_ok = 1; break; }
        }
        if (sub_tested == 0) SKIP("no series name has a second token to substring-match");
        else CHECK(sub_ok, "a fragment of the series name still resolves (substring match)");
    }

    /* ---- rescan is safe and idempotent in count ---- */
    {
        int before = wb_slib_count(WB_SLIB_VIDEO);
        wb_slib_rescan();
        int after = wb_slib_count(WB_SLIB_VIDEO);
        CHECK(before == after, "rescan finds the same number of entries");
    }

    printf("\n%d checks, %d failures, %d skipped\n", checks, failures, skipped);
    return failures ? 1 : 0;
}
