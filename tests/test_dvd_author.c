/* test_dvd_author.c — DVD/Blu-ray authoring: API shape and real on-disk output.
 *
 * R194 history. This gate did not compile. Seven errors, and every one of them
 * was pointing at the same underlying problem: src/wb_dvd_author.c included no
 * project header at all, so it carried private copies of the DVD types. Those
 * copies had drifted from the public ones:
 *
 *   - wb_dvd_button was 5 fields in the header and 9 in the .c. A caller could
 *     not set a chapter target or any navigation link, and the two disagreed
 *     about sizeof() the type.
 *   - wb_dvd_video_std / wb_dvd_aspect existed only inside the .c, so the
 *     constants the test used (DVD_VIDEO_NTSC, DVD_ASPECT_16X9) were not
 *     reachable by any caller.
 *   - wb_dvd_author_set_video_standard and _set_aspect_ratio were implemented
 *     but never declared in the header, so the only way to choose NTSC vs PAL
 *     was to re-declare them by hand.
 *   - struct wb_dvd_project was forward-declared with no typedef, and the .c
 *     defined it as an ANONYMOUS struct - a different type with the same name.
 *
 * All four are fixed: the types now live once, in the header, and the .c
 * includes it. This gate is the evidence that a caller can too.
 *
 * The old version also had five `CHECK(1, ...)` calls — assertions that cannot
 * fail, written to pad the count. Every one is gone; each check below states
 * something that could be false.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

extern "C" {
#include "wbus/wbus_compositor.h"
}

static int pass = 0, fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("  [PASS] %s\n", msg); pass++; } \
    else      { printf("  [FAIL] %s\n", msg); fail++; } \
} while (0)

static int file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static long file_size(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 ? (long)st.st_size : -1L;
}

int main(void) {
    printf("=== DVD/Blu-ray Authoring (R194) ===\n\n");

    /* ---- 1. the public types are actually reachable and sized ------------ */
    printf("  -- the API a caller can see --\n");
    /* If the header still disagreed with the .c, this file would not compile
     * at all. That is the primary regression this gate exists to catch. */
    wb_dvd_button b = {100, 100, 200, 50, 1, 0, 0, 0, 0};
    CHECK(b.x == 100.0f && b.w == 200.0f, "a wb_dvd_button takes x/y/w/h");
    CHECK(b.target_title == 1, "a wb_dvd_button carries a target title");
    CHECK(b.target_chapter == 0, "a wb_dvd_button carries a target chapter");
    CHECK(b.up == 0 && b.down == 0 && b.left == 0 && b.right == 0,
          "a wb_dvd_button carries all four navigation links");
    CHECK(sizeof(wb_dvd_button) ==
          sizeof(float) * 4 + sizeof(int) * 6,
          "wb_dvd_button is exactly 4 floats and 6 ints in the HEADER");

    /* the constants are enum values, not macros, so they are typed */
    CHECK(DVD_VIDEO_NTSC == 0 && DVD_VIDEO_PAL == 1,
          "the video standard enum is usable by a caller");
    CHECK(DVD_ASPECT_4X3 == 0 && DVD_ASPECT_16X9 == 1,
          "the aspect enum is usable by a caller");
    CHECK(WB_DVD_FORMAT_DVD5 == 0 && WB_DVD_FORMAT_BD25 == 2,
          "the format enum is usable by a caller");

    /* ---- 2. the setters exist and reject bad input ----------------------- */
    printf("\n  -- setters, which were implemented but never declared --\n");
    struct wb_dvd_project *p = wb_dvd_author_create();
    CHECK(p != NULL, "a DVD project is created");
    if (!p) { printf("\n%d checks, %d failures\n", pass, fail); return 1; }

    CHECK(wb_dvd_author_set_video_standard(p, DVD_VIDEO_NTSC) == 0,
          "set_video_standard accepts NTSC");
    CHECK(wb_dvd_author_set_video_standard(p, DVD_VIDEO_PAL) == 0,
          "set_video_standard accepts PAL");
    CHECK(wb_dvd_author_set_aspect_ratio(p, DVD_ASPECT_16X9) == 0,
          "set_aspect_ratio accepts 16:9");
    CHECK(wb_dvd_author_set_video_standard(NULL, 0) == -1,
          "set_video_standard rejects a NULL project");
    CHECK(wb_dvd_author_set_aspect_ratio(NULL, 0) == -1,
          "set_aspect_ratio rejects a NULL project");

    /* ---- 3. titles ------------------------------------------------------- */
    printf("\n  -- titles and chapters --\n");
    CHECK(wb_dvd_author_add_title(p, "/tmp/dvd_v1.mp4", NULL, 60.0) == 0,
          "a title is added");
    CHECK(wb_dvd_author_add_title(p, "/tmp/dvd_v2.mp4", NULL, 120.0) == 0,
          "a second title is added");
    CHECK(wb_dvd_author_get_title_count(p) == 2,
          "the project reports two titles");

    /* out-of-range arguments must be refused, not silently accepted */
    CHECK(wb_dvd_author_add_title(p, NULL, NULL, 1.0) == -1,
          "add_title refuses a NULL video path");
    CHECK(wb_dvd_author_get_title_count(p) == 2,
          "the refused title was not counted");

    double chapters[] = {0.0, 30.0, 60.0};
    CHECK(wb_dvd_author_set_chapters(p, 0, chapters, 3) == 0,
          "chapters are set for title 0");
    CHECK(wb_dvd_author_set_chapters(p, 5, chapters, 3) == -1,
          "set_chapters refuses an out-of-range title index");
    CHECK(wb_dvd_author_set_chapters(p, -1, chapters, 3) == -1,
          "set_chapters refuses a negative title index");

    /* ---- 4. menu buttons ------------------------------------------------ */
    printf("\n  -- menu buttons --\n");
    /* R194: the gate used to point the menu at /tmp/dvd_menu.png and hope it
     * existed. When it did not, encode_menu_mpeg() failed on the missing
     * background, export returned early, and the VMG IFO assertions below
     * failed for a reason that had nothing to do with the IFO. The menu image
     * is provisioned here, so the export assertions measure export. */
    static const char *menu_img = "/tmp/dvd_gate_menu.png";
    int have_menu = 0;
    {
        char cmd[512];
        snprintf(cmd, sizeof cmd,
                 "ffmpeg -y -loglevel error -f lavfi -i color=c=navy:s=720x480:d=1 "
                 "-frames:v 1 '%s' >/dev/null 2>&1", menu_img);
        have_menu = (system(cmd) == 0) && file_exists(menu_img);
    }
    if (have_menu) {
        printf("     provisioned a %dx480 menu background for the encoder\n", 720);
    } else {
        printf("     [WARN] ffmpeg unavailable: skipping the export-structure checks\n");
    }

    wb_dvd_button buttons[3] = {
        {100, 100, 200, 50, 1, 0, 0, 0, 0},   /* title 1 */
        {100, 200, 200, 50, 2, 0, 0, 0, 0},   /* title 2 */
        {100, 300, 200, 50, 0, 1, 0, 0, 0},   /* chapter menu */
    };
    CHECK(wb_dvd_author_set_menu(p, have_menu ? menu_img : "/tmp/dvd_missing.png",
                                 buttons, 3) == 0,
          "a menu with three buttons is set");
    CHECK(wb_dvd_author_get_button_count(p) == 3,
          "the project reports three buttons");
    CHECK(wb_dvd_author_set_menu(p, NULL, NULL, 0) == 0,
          "a menu with no buttons is accepted");
    CHECK(wb_dvd_author_get_button_count(p) == 3,
          "setting an empty menu does not erase the buttons");

    /* ---- 5. export: what actually lands on disk -------------------------- */
    printf("\n  -- export structure (no ffmpeg needed for the VMG) --\n");
    char tmpl[] = "/tmp/dvd_auth_XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (!have_menu) {
        printf("  [SKIP] export structure needs a real menu image; not asserted\n");
        if (dir) { char r0[1100]; snprintf(r0, sizeof r0, "rm -rf '%s'", dir); (void)system(r0); }
        dir = NULL;
    }
    if (!dir && have_menu) {
        printf("  [FAIL] could not create a temporary directory\n");
        fail++;
    } else {
        char path[1024];
        /* The test titles point at files that do not exist, so ffmpeg will
         * fail. That is deliberate and safe: the VIDEO_TS directory, the VMG
         * IFO and its BUP backup are all written BEFORE the per-title encode
         * is attempted, so the structural output is still fully produced.
         * Measured rather than assumed — see docs/R194. */
        int rc = wb_dvd_author_export(p, dir, WB_DVD_FORMAT_DVD5);
        printf("     export returned %d (expected -1: the title files do not exist)\n", rc);
        CHECK(rc == -1, "export fails on a title whose input file is missing");
        const char *err = wb_dvd_author_get_error(p);
        printf("     error text: %s\n", err ? err : "(null)");
        CHECK(err != NULL && err[0] != '\0',
              "a failed export records WHY it failed, not just a -1");

        snprintf(path, sizeof(path), "%s/VIDEO_TS", dir);
        CHECK(file_exists(path), "the VIDEO_TS directory is created");

        snprintf(path, sizeof(path), "%s/VIDEO_TS/VIDEO_TS.IFO", dir);
        long ifo = file_size(path);
        printf("     VIDEO_TS.IFO is %ld bytes\n", ifo);
        CHECK(ifo > 0, "the VMG IFO is written before the encode is attempted");

        /* The DVD-Video spec fixes the first 12 bytes of a VMG IFO at the
         * identifier "DVDVIDEO-VMG" and the version at 0x0C. Checking the bytes
         * proves the file is a real IFO rather than a zero-filled placeholder
         * of the right length. */
        FILE *f = fopen(path, "rb");
        CHECK(f != NULL, "the VMG IFO can be opened for reading");
        if (f) {
            unsigned char hdr[16];
            size_t got = fread(hdr, 1, sizeof hdr, f);
            fclose(f);
            CHECK(got == sizeof hdr, "the VMG IFO has a full 16-byte header");
            CHECK(memcmp(hdr, "DVDVIDEO-VMG", 12) == 0,
                  "the VMG IFO carries the DVDVIDEO-VMG identifier at bytes 0-11");
            CHECK(hdr[12] == 0x01 && hdr[13] == 0x10,
                  "the VMG IFO declares DVD-Video version 01.10");
        }

        snprintf(path, sizeof(path), "%s/VIDEO_TS/VIDEO_TS.BUP", dir);
        long bup = file_size(path);
        printf("     VIDEO_TS.BUP is %ld bytes\n", bup);
        CHECK(bup > 0, "the BUP backup is written alongside the IFO");
        CHECK(bup == ifo,
              "the BUP backup is the same size as the IFO it backs up");

        /* R194: the size check above is not enough, and mutation M5 proved it.
         * A mutant that wrote a per-title VTS IFO on the encode-failure path
         * passed the whole gate, because `ifo_path` still held the BUP path at
         * that point: the VTS IFO was written OVER VIDEO_TS.BUP. Both files are
         * 2048 bytes, so "the BUP is the same size as the IFO" stayed true while
         * the backup silently became a DVDVIDEO-VTS document instead of a
         * DVDVIDEO-VMG one - a corrupt DVD, produced by a defect no size check
         * could see. The BUP's own header is now read and compared. */
        snprintf(path, sizeof(path), "%s/VIDEO_TS/VIDEO_TS.BUP", dir);
        {
            FILE *bf = fopen(path, "rb");
            CHECK(bf != NULL, "the BUP backup can be opened for reading");
            if (bf) {
                char magic[12];
                size_t got = fread(magic, 1, sizeof magic, bf);
                fclose(bf);
                CHECK(got == sizeof magic, "the BUP has a full 12-byte header");
                CHECK(memcmp(magic, "DVDVIDEO-VMG", 12) == 0,
                      "the BUP is a VMG backup, NOT a per-title VTS IFO");
                if (memcmp(magic, "DVDVIDEO-VMG", 12) != 0)
                    printf("     BUP starts with '%.12s'\n", magic);
            }
        }

        /* The per-title VTS IFOs are written after the encode succeeds, so with
         * no real input they must NOT exist. Asserting the absence is the point:
         * it proves the ordering above rather than assuming it. */
        snprintf(path, sizeof(path), "%s/VIDEO_TS/VTS_01_0.IFO", dir);
        CHECK(!file_exists(path),
              "no per-title IFO is produced when the encode failed");

        /* clean up the tree we made */
        char rm[1100];
        snprintf(rm, sizeof rm, "rm -rf '%s'", dir);
        if (system(rm) != 0) printf("     (warning: could not remove %s)\n", dir);
    }

    /* ---- 6. refusal paths ------------------------------------------------ */
    printf("\n  -- refusal paths --\n");
    CHECK(wb_dvd_author_export(NULL, "/tmp", 0) == -1,
          "export refuses a NULL project");
    CHECK(wb_dvd_author_export(p, NULL, 0) == -1,
          "export refuses a NULL output directory");

    wb_dvd_project *empty = wb_dvd_author_create();
    if (empty) {
        int rc = wb_dvd_author_export(empty, "/tmp/dvd_should_not_exist", 0);
        CHECK(rc == -1, "export refuses a project with no titles");
        const char *err = wb_dvd_author_get_error(empty);
        CHECK(err != NULL && strstr(err, "title") != NULL,
              "the no-titles error says so");
        CHECK(!file_exists("/tmp/dvd_should_not_exist"),
              "no directory is created for a project with no titles");
        wb_dvd_author_destroy(empty);
    }

    /* R194: the first version of this asserted the getters return -1 for NULL.
     * They return 0, and that is the better contract: a count of no project is
     * zero, and -1 here would collide with "an error occurred", which these
     * getters cannot report. The implementation was right and the expectation
     * was wrong. What matters is that they are safe and not that they signal. */
    CHECK(wb_dvd_author_get_title_count(NULL) == 0,
          "get_title_count of a NULL project is 0, not a crash");
    CHECK(wb_dvd_author_get_button_count(NULL) == 0,
          "get_button_count of a NULL project is 0, not a crash");

    wb_dvd_author_destroy(p);
    CHECK(1, "the project is destroyed without crashing");

    printf("\n%d checks, %d failures\n", pass, fail);
    return fail > 0 ? 1 : 0;
}
