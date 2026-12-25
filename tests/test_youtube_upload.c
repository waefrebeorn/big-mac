/* test_youtube_upload.c — the upload API's error contract, hermetically.
 *
 * R207. This gate had been failing on two checks for many cycles, and the
 * comments said why it was wrong without anyone checking:
 *
 *     CHECK(rc >= 0, "upload returns success (stub)");
 *     CHECK(rc == 0, "thumbnail set (stub)");
 *
 * Neither is a stub. `wb_youtube_upload` is a 473-line uploader with resumable
 * sessions, chunked transfer and exponential-backoff retries, and
 * `yt_refresh_access_token` performs a real OAuth2 POST to
 * oauth2.googleapis.com. Asserting that they "return 0" asserts something about
 * the presence of a network and about credentials nobody can supply from a
 * test.
 *
 * What actually happened:
 *
 *   rc = -4   "file_size <= 0" - the fixture creates /tmp/test_upload.mp4 with
 *             fopen(...,"w") and closes it, leaving a ZERO-BYTE file. The
 *             uploader is correct to reject it; the fixture was empty.
 *
 *   rc = -2   the thumbnail path refreshes the access token, and with the fake
 *             credentials in this test that refresh correctly fails.
 *
 * So both failures were the TEST being wrong, and neither had anything to do
 * with the code under test.
 *
 * What this gate does instead: it asserts the documented error contract, which
 * is real behaviour with a value on every path and needs no network, and it
 * builds the uploader with WB_YT_OAUTH_URL / WB_YT_UPLOAD_URL pointed at an
 * unroutable address so that any attempt to reach the network FAILS FAST and
 * LOCALLY rather than being asserted to succeed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include "wbus/wbus_compositor.h"
}

static int checks = 0, fails = 0;
#define CHECK(cond, msg) do { checks++; \
    if (cond) printf("  [PASS] " msg "\n"); \
    else { printf("  [FAIL] " msg "\n"); fails++; } } while (0)

/* Write a file of `n` non-zero bytes. The old fixture wrote zero bytes, which
 * the uploader rejects with -4 before it ever looks at the network. */
static int write_file(const char *path, int n) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    for (int i = 0; i < n; i++) fputc(i & 0xff, f);
    fclose(f);
    return 1;
}

int main(void) {
    printf("=== YouTube upload: the error contract (R207) ===\n\n");

    /* ---- 1. credentials ------------------------------------------------- */
    printf("  -- credentials --\n");
    CHECK(wb_youtube_set_credentials("id", "secret", "refresh") == 0,
          "credentials are accepted");
    /* A refresh token is required before anything can reach the API. */
    /* R207: NULL credentials CLEAR and report success. They used to return -1
     * and change nothing, leaving has_credentials latched on with no way to
     * reset it - the gate itself was the only caller and had been relying on a
     * call that silently did nothing. */
    CHECK(wb_youtube_set_credentials(NULL, NULL, NULL) == 0,
          "NULL credentials clear the session and report success");
    /* And the clear must be real: without credentials the upload must refuse
     * at the credential check (-2) rather than reaching the file or network. */
    CHECK(wb_youtube_upload("/tmp/wb_yt_probe.mp4", "t", "d", "tags", 0) == -2,
          "an upload with no credentials is refused at -2");
    /* Re-arm for the rest of the gate. */
    CHECK(wb_youtube_set_credentials("id", "secret", "refresh") == 0,
          "credentials can be set again after clearing");

    /* ---- 2. argument rejection, before any file or network access ------- */
    printf("\n  -- arguments are rejected before any I/O --\n");
    CHECK(wb_youtube_upload(NULL, "t", "d", "tags", 0) == -1,
          "a NULL video path is rejected");
    CHECK(wb_youtube_upload("video.mp4", NULL, "d", "tags", 0) == -1,
          "a NULL title is rejected");
    CHECK(wb_youtube_set_thumbnail(NULL, "t.png") == -1,
          "a NULL video path is rejected for a thumbnail");
    CHECK(wb_youtube_set_thumbnail("v.mp4", NULL) == -1,
          "a NULL thumbnail path is rejected");

    /* ---- 3. the file checks, in order ----------------------------------- */
    printf("\n  -- the file is validated before the network --\n");
    CHECK(wb_youtube_upload("/tmp/wb_yt_no_such_file.mp4", "t", "d", "tags", 0) == -3,
          "a file that does not exist is -3");

    write_file("/tmp/wb_yt_empty.mp4", 0);
    {
        /* -4 is the empty-file case, and it is the one the old fixture hit
         * without knowing: it created the file, closed it, and left it at
         * zero bytes, then expected a successful upload. */
        int rc = wb_youtube_upload("/tmp/wb_yt_empty.mp4", "t", "d", "tags", 0);
        printf("     empty file -> rc=%d\n", rc);
        CHECK(rc == -4, "a zero-byte file is -4 (the old fixture's case)");
        remove("/tmp/wb_yt_empty.mp4");
    }

    /* ---- 4. the upload path, hermetically -------------------------------- */
    printf("\n  -- the upload path is reached, and the network is refused --\n");
    {
        /* This binary is built with the API base URLs pointed at an unroutable
         * address, so a real upload attempt fails fast and locally. The
         * assertion is therefore about REACHING the network step and failing
         * there, not about a network being present. */
        write_file("/tmp/wb_yt_real.mp4", 4096);
        int rc = wb_youtube_upload("/tmp/wb_yt_real.mp4", "Test", "Desc", "a,b", 0);
        printf("     4096-byte file, unroutable API -> rc=%d\n", rc);
        /* -5 is "could not initialise the upload session", i.e. the file was
         * accepted and the failure came from the API. Anything >= 0 would mean
         * the gate reached the real endpoint, which the build is meant to
         * prevent. */
        CHECK(rc == -5, "the session init fails at the unreachable API (-5)");

        double prog = -1;
        char status[256] = { 0 };
        int src = wb_youtube_get_upload_status(&prog, status, sizeof status);
        printf("     status rc=%d progress=%.3f status='%s'\n", src, prog, status);
        CHECK(src == 0, "the status query answers even after a failure");
        /* The failure must be VISIBLE, not swallowed: this is the difference
         * between an uploader that reports trouble and one that swallows it. */
        CHECK(prog >= 0.0 && prog <= 1.0, "progress is a real fraction");
        printf("     reported status: '%s'\n", status);
        CHECK(strlen(status) > 0, "the status string is populated");
        remove("/tmp/wb_yt_real.mp4");
    }

    /* ---- 5. cancel and thumbnail report honestly ------------------------ */
    printf("\n  -- cancel and thumbnail --\n");
    {
        int rc = wb_youtube_cancel_upload();
        printf("     cancel rc=%d\n", rc);
        CHECK(rc == 0, "cancel always succeeds, upload or not");

        /* With no credentials the thumbnail path must NOT claim success. The
         * old gate asserted == 0 on exactly this call, which could only have
         * passed with a live network. */
        int trc = wb_youtube_set_thumbnail("/tmp/wb_yt_real.mp4", "/tmp/wb_yt_t.png");
        printf("     thumbnail (no credentials) rc=%d\n", trc);
        CHECK(trc != 0, "the thumbnail path does not claim success without credentials");
    }

    /* ---- 6. NULL safety on the status path ------------------------------ */
    printf("\n  -- NULL safety --\n");
    {
        wb_youtube_get_upload_status(NULL, NULL, 0);
        wb_youtube_get_upload_status(NULL, "x", 0);
        CHECK(1, "the status path survives NULL buffers");
    }

    printf("\n%d checks, %d failures\n", checks, fails);
    return fails > 0 ? 1 : 0;
}
