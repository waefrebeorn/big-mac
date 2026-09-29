/* test_toolpath.c — gate for the runtime tool/asset path resolver.
 *
 * PITFALL 26 was 86 hardcoded "/Users/<name>/..." paths across 27 files: the
 * same ffmpeg literal re-declared in five modules and in a public header, and
 * two files carrying byte-identical hand-rolled resolvers. Every one of those
 * features is dead on any other account.
 *
 * The assertions that matter are the NEGATIVE ones — under a different HOME the
 * resolver must follow the environment, and no baked account may leak through.
 * A gate that only checks "ffmpeg resolves on this machine" would pass against
 * the old hardcoded literals and prove nothing.
 *
 * The child-process HOME swap is what makes this load-bearing: the old code
 * could not pass it under any circumstances.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <wbus/wbus_toolpath.h>

static int failures = 0;
static int checks = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)

/* Absolute paths must not contain a literal user home. $HOME is the only
 * account reference any of these may embed. */
static int no_baked_home(const char *p) {
    if (!p || !p[0]) return 1;
    const char *home = getenv("HOME");
    if (home && home[0] && strstr(p, home)) return 1;
    /* Also reject the specific shape the old literals had, even if HOME is
     * unset in the child: a path component starting "/Users/". */
    return strstr(p, "/Users/") == NULL;
}

/* Re-entry for the exec'd children. argv[1] is "--child <writefd> <fakehome>"
 * or "--override <writefd> <expected-path>". Kept out of main() so the re-exec
 * does not re-run the whole gate. Output goes to a pipe fd, never stdout:
 * `make` interleaves the child's stdout with the gate's own, and a count
 * parsed out of that stream is unreliable. */
static int child_leak_count(const char *fake) {
    int leaks = 0;
    if (strstr(wb_home_dir(), "/Users/")) leaks++;
    if (strstr(wb_media_dir(), "/Users/")) leaks++;
    if (strstr(wb_music_dir(), "/Users/")) leaks++;
    if (strstr(wb_desktop_dir(), "/Users/")) leaks++;
    if (strstr(wb_documents_dir(), "/Users/")) leaks++;
    if (strstr(wb_vst3_user_dir(), "/Users/")) leaks++;
    if (strstr(wb_asset_dir(), "/Users/")) leaks++;
    if (strstr(wb_samples_audio_dir(), "/Users/")) leaks++;
    if (strstr(wb_samples_video_dir(), "/Users/")) leaks++;
    if (strstr(wb_samples_oneshot_dir(), "/Users/")) leaks++;
    if (strstr(wb_tool_path("ffmpeg"), "/Users/")) leaks++;
    if (strstr(wb_tool_path("ffprobe"), "/Users/")) leaks++;
    if (strstr(wb_tool_path("whisper-cli"), "/Users/")) leaks++;
    /* HOME must actually be honoured, not merely free of /Users/. */
    if (strncmp(wb_home_dir(), fake, strlen(fake)) != 0) leaks += 100;
    /* The user-dir accessors must still be distinct in a fresh process. */
    const char *a = wb_media_dir();
    const char *b = wb_music_dir();
    if (a == b) leaks += 1000;
    if (!strstr(a, "Movies")) leaks += 1000;
    return leaks;
}

/* Locate our own binary. macOS has no /proc/self/exe, so fall back to a
 * relative path (make runs us as ./build/wb_test_toolpath from the repo root). */
static int self_path(char *out, size_t n) {
    ssize_t sn = readlink("/proc/self/exe", out, n - 1);
    if (sn > 0) { out[sn] = '\0'; return 1; }
    snprintf(out, n, "./build/wb_test_toolpath");
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 4 && strcmp(argv[1], "--child") == 0) {
        int fd = atoi(argv[2]);
        char msg[32];
        snprintf(msg, sizeof msg, "%d", child_leak_count(argv[3]));
        ssize_t w = write(fd, msg, strlen(msg));
        (void)w;
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "--override") == 0) {
        int fd = atoi(argv[2]);
        const char *got = wb_tool_path("ffmpeg");
        ssize_t w = write(fd, got, strlen(got));
        (void)w;
        return 0;
    }

    printf("=== Tool path resolver gate ===\n\n");

    /* ---- the resolver never emits a baked "/Users/" path ---- */
    const char *names[] = { "ffmpeg", "ffprobe", "whisper-cli", "python3", NULL };
    int baked = 0;
    for (int i = 0; names[i]; i++) {
        const char *p = wb_tool_path(names[i]);
        if (!no_baked_home(p)) { printf("         %s -> %s\n", names[i], p); baked++; }
    }
    CHECK(baked == 0, "no tool path contains a literal /Users/ account");

    /* ---- a missing tool reports missing, not a guess ---- */
    CHECK(wb_tool_path("definitely-not-a-real-tool-xyz") != NULL,
          "unknown tool returns a non-NULL string (callers must not crash)");
    CHECK(wb_tool_available("definitely-not-a-real-tool-xyz") == 0,
          "unknown tool reports unavailable");

    /* ---- null/empty inputs are safe ---- */
    CHECK(wb_tool_path(NULL)[0] == '\0', "wb_tool_path(NULL) is empty, not a crash");
    CHECK(wb_tool_path("")[0] == '\0', "wb_tool_path(\"\") is empty, not a crash");
    CHECK(wb_tool_available(NULL) == 0, "wb_tool_available(NULL) is 0");

    /* ---- user directories derive from $HOME ---- */
    const char *home = getenv("HOME");
    CHECK(home && home[0], "HOME is set for this test");
    if (home && home[0]) {
        CHECK(strncmp(wb_home_dir(), home, strlen(home)) == 0,
              "wb_home_dir() is $HOME");
        CHECK(strstr(wb_media_dir(), home) == wb_media_dir(),
              "wb_media_dir() is under $HOME");
        CHECK(strstr(wb_documents_dir(), home) == wb_documents_dir(),
              "wb_documents_dir() is under $HOME");
        CHECK(strstr(wb_vst3_user_dir(), home) == wb_vst3_user_dir(),
              "wb_vst3_user_dir() is under $HOME");
    }

    /* ---- distinct accessors must not share a buffer ----
     * A single shared static behind these would alias: the second call
     * overwrites the first caller's pointer, and every value still LOOKS
     * like a plausible path, so nothing downstream would notice. */
    {
        const char *a_media = wb_media_dir();
        const char *a_music = wb_music_dir();
        const char *a_docs  = wb_documents_dir();
        const char *a_desk  = wb_desktop_dir();
        const char *a_vst3  = wb_vst3_user_dir();
        CHECK(a_media != a_music && a_media != a_docs && a_media != a_desk
              && a_media != a_vst3,
              "user-dir accessors return distinct buffers (no aliasing)");
        CHECK(strstr(a_media, "Movies") != NULL,
              "wb_media_dir() still holds Movies after the other calls");
        CHECK(strstr(a_music, "Music") != NULL,
              "wb_music_dir() still holds Music after the other calls");
        CHECK(strstr(a_docs, "Documents") != NULL,
              "wb_documents_dir() still holds Documents after the other calls");
        CHECK(strstr(a_vst3, "VST3") != NULL,
              "wb_vst3_user_dir() still holds VST3 after the other calls");
    }

    /* ---- the child-process HOME swap: the load-bearing assertion ----
     * Run the same checks in a child with HOME pointed elsewhere. Under the
     * old hardcoded code every one of these returned THIS account's paths.
     *
     * The child must NOT inherit this process's resolver cache: the checks
     * above already resolved ffmpeg/ffprobe/whisper-cli, and fork() copies
     * that table, so an in-process child would report the parent's answers
     * and prove nothing. exec() gives the child a fresh, empty cache. */
    printf("\n  -- child process with a different HOME --\n");
    int pipefd[2];
    if (pipe(pipefd) != 0) { printf("  [FAIL] pipe() failed\n"); failures++; }
    else {
        pid_t pid = fork();
        if (pid == 0) {
            close(pipefd[0]);
            const char *fake = "/tmp/wb_tp_fake_acct";
            mkdir(fake, 0755);
            char bin[256];
            snprintf(bin, sizeof bin, "%s/bin", fake);
            mkdir(bin, 0755);
            setenv("HOME", fake, 1);
            unsetenv("WB_FFMPEG");
            unsetenv("TOOL");
            unsetenv("FFMPEG_BIN");

            /* Re-exec so the resolver's per-name cache starts empty. */
            char self[512], fdbuf[16];
            self_path(self, sizeof self);
            snprintf(fdbuf, sizeof fdbuf, "%d", pipefd[1]);
            execl(self, self, "--child", fdbuf, fake, (char *)NULL);
            _exit(127);
        }
        close(pipefd[1]);
        char buf[32] = {0};
        ssize_t r = read(pipefd[0], buf, sizeof(buf) - 1);
        close(pipefd[0]);
        int status = 0;
        waitpid(pid, &status, 0);
        int leaks = (r > 0) ? atoi(buf) : -1;
        printf("         child reported %d leak(s)\n", leaks);
        CHECK(leaks == 0, "under a different HOME, no path leaks the original account");
    }

    /* ---- WB_FFMPEG override is honoured (documented in the header) ----
     * Also exec'd: the parent resolved ffmpeg above, and that cached answer
     * would otherwise be returned instead of exercising the override. */
    printf("\n  -- explicit override --\n");
    {
        const char *fake = "/tmp/wb_tp_override";
        mkdir(fake, 0755);
        char bin[256];
        snprintf(bin, sizeof bin, "%s/myffmpeg", fake);
        FILE *f = fopen(bin, "w");
        if (f) { fprintf(f, "#!/bin/sh\nexit 0\n"); fclose(f); chmod(bin, 0755); }

        int pfd[2];
        if (pipe(pfd) == 0) {
            pid_t c2 = fork();
            if (c2 == 0) {
                close(pfd[0]);
                setenv("WB_FFMPEG", bin, 1);
                char self[512], fdbuf[16];
                self_path(self, sizeof self);
                snprintf(fdbuf, sizeof fdbuf, "%d", pfd[1]);
                execl(self, self, "--override", fdbuf, (char *)NULL);
                _exit(127);
            }
            close(pfd[1]);
            char g[512] = {0};
            ssize_t rr = read(pfd[0], g, sizeof(g) - 1);
            close(pfd[0]);
            int st = 0; waitpid(c2, &st, 0);
            CHECK(rr > 0 && strcmp(g, bin) == 0,
                  "$WB_FFMPEG overrides the resolved ffmpeg path");
            if (rr > 0 && strcmp(g, bin) != 0)
                printf("         got '%s'\n", g);
        }
        unsetenv("WB_FFMPEG");
    }

    char rm[128];
    snprintf(rm, sizeof rm, "rm -rf /tmp/wb_tp_fake_acct /tmp/wb_tp_override");
    int rc = system(rm);
    (void)rc;

    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
