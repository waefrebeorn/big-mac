#!/bin/bash
# bm_desktop.sh — turnkey desktop driver for the Big Mac DAW on macOS 11.
# Requires: Accessibility checkbox enabled for the app that runs this (Terminal/
# iTerm) OR for Big Mac DAW.app, in System Preferences -> Security & Privacy ->
# Accessibility. Once granted, this fully drives the DAW: launch, screenshot,
# click, type, and close. No ScreenCaptureKit (macOS 12.3+) needed.
#
# Usage:
#   bm_desktop.sh launch            # open the DAW .app
#   bm_desktop.sh shot [path.png]   # screencapture the main screen
#   bm_desktop.sh click X Y         # CGEvent click at coords
#   bm_desktop.sh type "text"       # CGEvent type
#   bm_desktop.sh key "a"           # CGEvent keystroke (or combo like "return")
#   bm_desktop.sh close             # quit the DAW
set -u
# Resolve from the environment, not one account's home (PITFALL 26). The repo
# root is this script's own parent, so the .app is found wherever it was built.
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APP="${WB_DAW_APP:-$REPO/build/wb_daw.app}"
CLICK="${WB_CLICLICK:-$(command -v cliclick || true)}"
if [ -z "$CLICK" ]; then
  for c in "$HOME/homebrew/bin/cliclick" /opt/homebrew/bin/cliclick /usr/local/bin/cliclick; do
    [ -x "$c" ] && CLICK="$c" && break
  done
fi
CMD="${1:-help}"; shift 2>/dev/null || true

case "$CMD" in
  launch)  open -a "$APP"; sleep 3; echo "launched" ;;
  shot)    OUT="${1:-/tmp/bm_desktop.png}"; screencapture -x "$OUT"; ls -la "$OUT" ;;
  click)   [ -n "$CLICK" ] || { echo "cliclick not found" >&2; exit 1; }; "$CLICK" c:"$1,$2" ;;
  type)    [ -n "$CLICK" ] || { echo "cliclick not found" >&2; exit 1; }; "$CLICK" t:"$1" ;;
  key)     [ -n "$CLICK" ] || { echo "cliclick not found" >&2; exit 1; }; "$CLICK" k:"$1" ;;
  close)   osascript -e 'tell application "Big Mac DAW" to quit' 2>/dev/null || pkill -f wb_daw; echo "closed" ;;
  *) echo "usage: bm_desktop.sh {launch|shot|click X Y|type T|key K|close}" ;;
esac
