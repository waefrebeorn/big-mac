#!/bin/sh
# Set up and verify the Big Mac .WET applet on macOS.
#
#   ./macos/scripts/setup-macos.sh
#   WET_DIR=/path/to/WET ./macos/scripts/setup-macos.sh
#
# Expects: git, clang, make.  WET is cloned to $WET_DIR (default
# ~/code-vault/WET) if absent; its submodules are fetched; the two Wua macOS
# portability hunks are applied if not already present; then the applet and
# the WET Wua suites are built and run.
set -eu

HERE=$(cd "$(dirname "$0")/../.." && pwd)   # big-mac root
WET_DIR=${WET_DIR:-"$HOME/code-vault/WET"}
PATCH1="$HERE/macos/patches/0001-wb_lv_bc-c11.patch"
PATCH2="$HERE/macos/patches/0002-wb_lv_host-posix.patch"

if [ ! -d "$WET_DIR/.git" ]; then
    echo "== cloning WET into $WET_DIR"
    git clone https://github.com/waefrebeorn/WET.git "$WET_DIR"
fi

echo "== submodules (WET 9ab138f fixed the stray mono-src-engine gitlink)"
git -C "$WET_DIR" submodule update --init --recursive

WUA_DIR="$WET_DIR/externals/wua"
if [ ! -d "$WUA_DIR/src" ]; then
    echo "error: externals/wua missing under $WET_DIR" >&2
    exit 1
fi

# WET's gitlink pins b0c8bf7, whose stdlib still calls _popen/_fstat.  d910dc3
# is a macOS-buildable Wua revision; move the submodule to it (working tree only).
WUA_COMMIT=${WUA_COMMIT:-d910dc3}
if git -C "$WUA_DIR" rev-parse --git-dir >/dev/null 2>&1; then
    current=$(git -C "$WUA_DIR" rev-parse HEAD 2>/dev/null || echo "")
    if [ "$current" != "$WUA_COMMIT" ]; then
        echo "== Wua at ${current:-none}, checking out $WUA_COMMIT"
        git -C "$WUA_DIR" fetch -q origin || true
        if git -C "$WUA_DIR" cat-file -e "$WUA_COMMIT^{commit}" 2>/dev/null; then
            git -C "$WUA_DIR" checkout -q "$WUA_COMMIT"
        else
            git -C "$WUA_DIR" fetch -q origin "$WUA_COMMIT" &&
                git -C "$WUA_DIR" checkout -q FETCH_HEAD
        fi
    fi
fi

if grep -q "C11 requires a statement after a label" "$WUA_DIR/src/wb_lv_bc.c"; then
    echo "== Wua C11 patch already applied"
else
    echo "== applying Wua C11 patch"
    git -C "$WUA_DIR" apply "$PATCH1"
fi

if grep -q 'include <direct.h>' "$WUA_DIR/src/wb_lv_host.c"; then
    echo "== applying Wua POSIX patch"
    git -C "$WUA_DIR" apply "$PATCH2"
else
    echo "== wb_lv_host.c has no <direct.h> in this revision; skipping 0002"
fi

echo "== building and running the applet"
make -C "$HERE/applets/bigmac" WET_DIR="$WET_DIR" test

echo "== WET Wua binding suite"
make -C "$WET_DIR" build/test_wet_wua LDLIBS="-lm" >/dev/null
( cd "$WET_DIR" && ./build/test_wet_wua | tail -1 )

echo "== WET fixture suite (real .wet file, clicked, pixels asserted)"
make -C "$WET_DIR" build/test_wet_fixture LDLIBS="-lm" >/dev/null
( cd "$WET_DIR" && ./build/test_wet_fixture | tail -1 )

echo "== ok"