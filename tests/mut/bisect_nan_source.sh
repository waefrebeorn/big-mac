#!/bin/bash
# R208 bisection: which part of the render produces the non-finite samples?
#
# Measured facts so far:
#   - 44 non-finite samples out of 176400, in a render of 88200 stereo frames
#   - every one of them is at an EVEN index, i.e. the LEFT channel only
#   - they are isolated single samples, with a repeating ~676-sample spacing
#   - neighbours are clean (-0.026), so it is not a runaway
#   - the position MOVES between runs (first=172758 in one run, 174806 in the next)
#
# Rather than keep guessing at candidate sources, remove each in turn and count
# how many of 8 runs still show it. If a removal eliminates the NaN, that is
# the source; if it does not, that source is exonerated.
set -u
cd "$(dirname "$0")/../.." || exit 2
REPO=$(pwd)
F=tools/wb_selftest.c
cp "$F" /tmp/bisect_base.c

run_count() {
    make -s build/wb_selftest >/dev/null 2>&1 || { echo "BUILD-FAIL"; return; }
    local n=0
    for i in $(seq 1 8); do
        ./build/wb_selftest 2>&1 | command grep -q NAIVERBOSE && n=$((n + 1))
    done
    echo "$n"
}

printf "%-26s %s\n" "VARIANT" "NaN in N/8 runs"

# baseline
cp /tmp/bisect_base.c "$F"
printf "%-26s %s\n" "baseline" "$(run_count)"

probe() {
    local label="$1" old="$2" new="$3"
    python3 - "$F" "$old" "$new" <<'PY'
import sys
p, old, new = sys.argv[1], sys.argv[2], sys.argv[3]
s = open(p).read()
if old not in s:
    print("ANCHOR-MISS"); sys.exit(3)
open(p, "w").write(s.replace(old, new, 1))
PY
    if [ $? -ne 0 ]; then printf "%-26s %s\n" "$label" "ANCHOR-MISS"; return; fi
    printf "%-26s %s\n" "$label" "$(run_count)"
}

probe "no chorus (lead)"  '    strcpy(s->tracks[0].inserts[1].id, "chorus");'  '    /*PROBE*/'
probe "no fm (lead)"      '    strcpy(s->tracks[0].inserts[0].id, "fm");'      '    /*PROBE*/'
probe "no drum (drums)"   '    strcpy(s->tracks[1].inserts[0].id, "drum");'    '    /*PROBE*/'
probe "no eq (drums)"     '    strcpy(s->tracks[1].inserts[1].id, "eq");  /* EQ on drums */' '    /*PROBE*/'
probe "no lead track"     '    strcpy(s->tracks[0].inserts[0].id, "fm");'      '    /*PROBE*/
    s->tracks[0].mute = 1;'
probe "no drums track"    '    strcpy(s->tracks[1].inserts[0].id, "drum");'    '    /*PROBE*/
    s->tracks[1].mute = 1;'

cp /tmp/bisect_base.c "$F"
make -s build/wb_selftest >/dev/null 2>&1
echo
echo "restored"
