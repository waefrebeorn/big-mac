# macOS bundle — Big Mac as a .WET applet

What you need to build and run the Big Mac applet on macOS 11.7.9 (this iMac),
where upstream WET and Wua do not build as-is.

Contents
- patches/0001-wb_lv_bc-c11.patch — the C11 label fix.
- patches/0002-wb_lv_host-posix.patch — errno/<direct.h> guard, applied only
  when the Wua revision still has <direct.h>.
- scripts/setup-macos.sh — clones WET, fetches submodules, applies the patch,
  builds and runs the applet and the two WET Wua suites.

Verified here, 2026-12-24
- WET main at 9ab138f (submodule fix); a fresh clone plus
  `git submodule update --init --recursive` checks out externals/wua at b0c8bf7.
- Wua at d910dc3 with the patches applied. The script moves the submodule off
  WET's pinned b0c8bf7, whose stdlib still calls _popen/_fstat.
- applets/bigmac: 12/12 — loads from disk, lays out, renders to the framebuffer,
  and Play/Stop clicks through the real pointer path rewrite the status label.
- WET test_wet_wua: 106 checks, 0 failures.
- WET test_wet_fixture: 13 pass, 0 fail.

The submodule issue, and what it actually was
- WET tracked mono-src-engine as a gitlink added by d1c8c23 "wet: pending work",
  with no .gitmodules entry.
- The commit it pointed to (0f53e9e) does not exist in the repository, there was
  no clone, no URL, and no such repo under waefrebeorn on GitHub. It was a
  stray pointer, not an unpulled submodule.
- `git submodule update --init --recursive` aborted on it before it ever reached
  externals/wua, which is why Wua looked "not pulled".
- Fixed in WET 9ab138f by removing the gitlink. Verified with a fresh clone,
  not the dirty working tree.

Remaining known issues
- The two Wua hunks are not upstream yet; the script applies them. They are
  macOS/C11 fixes (a label followed by a declaration is invalid C11; wb_lv_host.c
  included <direct.h> and used errno without <errno.h>).
- WET's pure-C `make test` target still does not link on macOS: its link line
  omits wet_wua.c while wet_app.c calls wet_wua_run. That is a WET Makefile
  bug. The suites this bundle runs (test_wet_wua, test_wet_fixture) build and pass.

Usage
  ./macos/scripts/setup-macos.sh
  WET_DIR=/path/to/WET ./macos/scripts/setup-macos.sh

The applet's engine seam is still a printed transport command, not a call into
wbus; audio wiring is the next step and is deliberately labelled as such.