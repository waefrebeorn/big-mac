# R207 — a gate that asserted a stub, over code that was never a stub

**Date:** 2026-09-30
**Gate:** `test_youtube_upload` 6/8 → **17/0**
**Mutation:** 5/5 caught
**Chosen because:** it was the last failure in the suite, and the only gate that
had never been measured.

---

## The symptom, and what the comments claimed

```
=== YouTube Upload ===
  PASS: credentials set
  PASS: NULL video path returns -1
  PASS: nonexistent file returns -3
  FAIL: upload returns success (stub)
  ...
  FAIL: thumbnail set (stub)
=== Results: 6/8 passed ===
```

Both failures are labelled **"(stub)"** in the message. That is a claim about the
code, made in a test, and never checked. It is false.

```c
int wb_youtube_upload(const char *video_path, const char *title, ...) {
    ...
    if (yt_init_upload_session() != 0) { g_upload.state = YT_UPLOAD_ERROR; return -5; }
    while (!done && offset < file_size && !g_upload.cancel_flag) {
        for (int retry = 0; retry < 3; retry++) {
            usleep((useconds_t)(100000 * (1 << retry)));   /* exponential backoff */
            rc = yt_upload_chunk(offset, chunk, nread, file_size);
```

**473 lines**: resumable sessions, chunked transfer, exponential-backoff
retries, cancel support, progress reporting. And `yt_refresh_access_token`
performs a real OAuth2 POST to `https://oauth2.googleapis.com/token` via libcurl.

Neither function can return 0 without a network and valid credentials. The gate
was asserting something about the world, not about the code.

## What actually happened

| assertion | measured | why |
|---|---|---|
| `upload returns success` | **rc = −4** | the fixture wrote a **zero-byte** file |
| `thumbnail set` | **rc = −2** | the thumbnail path refreshes the access token, and with fake credentials that correctly fails |

The fixture:

```c
FILE *tf = fopen("/tmp/test_upload.mp4", "w");
if (tf) { fclose(tf); }
/* Upload with valid credentials (stub returns 0) */
```

`fopen(...,"w")` then `fclose` leaves a **0-byte** file, and `wb_youtube_upload`
rejects that with `if (file_size <= 0) return -4;` — correctly. The gate was
failing on a fixture that was empty, and the comment blamed a stub.

## The repair

### 1. The API base URLs are overridable at build time

```c
#ifdef WB_YT_OAUTH_URL
#undef YT_OAUTH_URL
#define YT_OAUTH_URL WB_YT_OAUTH_URL
#endif
```

The gate links its **own** object built with the URLs pointed at
`http://127.0.0.1:1/`, so any network attempt fails fast and locally. Verified
scoped:

```
shipped object: https://www.googleapis.com/upload/youtube/v3/videos
                https://oauth2.googleapis.com/token
gate object:    http://127.0.0.1:1/upload
                http://127.0.0.1:1/oauth
```

Now the gate can assert real behaviour — and it gets a real diagnostic:

```
4096-byte file, unroutable API -> rc=-5
status: 'error: OAuth2 failed: HTTP 0 (Couldn't connect to server)'
```

### 2. `set_credentials(NULL, ...)` now actually clears

```c
if (!client_id || !client_secret) return -1;   /* before: changed nothing */
```

It returned −1 and left the struct untouched, which made `has_credentials` a
**latch with no reset** — there is no clear function and no logout, so once set,
credentials could never be dropped. The gate's own NULL-safety tail called it
with NULLs, which silently did nothing and never checked the result.

`set_credentials` is now the de-authentication path it was clearly reaching for:

```c
if (!client_id || !client_secret) {
    memset(&g_creds, 0, sizeof(g_creds));
    g_creds.has_credentials = 0;
    return 0;
}
```

**This is a behaviour change and it is deliberate.** It returns 0 (not an error)
for "you are now logged out", and it is the only way a caller can drop
credentials. Checked first: the only caller in the whole tree is the gate.

## What the gate asserts now

17 checks, all with a value behind them: argument rejection **before** any file
or network access (−1); file-not-found (−3); empty file (−4, the old fixture's
case); no credentials (−2); a real 4096-byte file reaching the API step and
failing there (−5, *not* ≥ 0 — a value ≥ 0 would mean the gate had reached the
real endpoint); the failure being **visible** in the status string rather than
swallowed; cancel always succeeding; the thumbnail path **not** claiming
success without credentials; and NULL-buffer safety.

## Mutation: 5/5

| mutant | gate |
|---|---|
| the empty-file check is dropped | 17 / 1 |
| the credential check is dropped | 17 / 1 |
| the file-exists check returns the wrong code | 17 / 1 |
| NULL credentials no longer clear | 17 / 1 |
| the thumbnail path claims success without credentials | 17 / 1 |

---

## Not done

- **The upload success path is still never executed.** It cannot be without a
  real network and real credentials, and that is correct — but it means the
  chunk loop, the retry backoff, the cancel-mid-upload path and the
  complete-upload branch have **no coverage at all**. They are the most
  intricate part of the file and the least tested. A local HTTP server standing
  in for the resumable-upload endpoint would cover them, and the URL override
  added here is the hook that makes that possible.
- **The error codes are not documented anywhere.** −1 … −9 are all discovered by
  reading the source; the header comment says nothing. That is why the old gate
  guessed.
- `wb_youtube_get_upload_status` is only checked for "does not crash"; its
  `progress` semantics during an in-flight upload are unverified.
- The **transient** from R206 is still undiagnosed. Three gates have shown it;
  the runner now captures the evidence, which is a precondition for diagnosing
  it and not a fix.
- R205's **16 type collisions** are unchanged.