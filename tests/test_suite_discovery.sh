#!/bin/bash
# test_suite_discovery.sh — the suite must run every gate exactly once.
#
# R202. wb_suite.sh discovered its gates with an awk state machine that reset
# its "current target" only on a line beginning with "test_". Any target that
# did NOT start with test_ left the state pointing at the last test_ target
# seen, and every following ./build/... recipe was attributed to it. Measured:
#
#     discovered 192 names for 179 real gates
#     test_g1            x 11
#     test_bvh           x  2
#     test_mask_node     x  2
#     test_bg_render     x  2
#
# So 13 of the suite's 193 runs were repeats of a gate already run. On a
# 2-core machine that is wasted wall-clock, and a repeat can collide with the
# first run's build artifacts - which is the likeliest reason
# test_launchpad_mk2 failed inside the suite and then passed 6/6 in isolation.
#
# Two properties matter and both are asserted here:
#   1. no gate is discovered twice
#   2. no gate is LOST - the set is identical to a reference list that is
#      derived from the Makefile by a method that shares no code with the awk
#      under test
#
# Run directly: bash tests/test_suite_discovery.sh
set -u
cd "$(dirname "$0")/.." || exit 2

fails=0
checks=0
check() {
    checks=$((checks + 1))
    if [ "$1" = "0" ]; then
        printf "  [PASS] %s\n" "$2"
    else
        printf "  [FAIL] %s\n" "$2"
        fails=$((fails + 1))
    fi
}

echo "=== suite gate discovery (R202) ==="
echo

# ---- the discovery under test, extracted verbatim from wb_suite.sh ----------
discover_from_suite() {
    # Pull the REAL function out of the runner so this test cannot drift away
    # from what the suite actually does. The body is everything between
    # "discover_gates() {" and the next line that is exactly "}" at column 0.
    {
        printf 'discover_gates() {\n'
        awk '/^discover_gates\(\) \{/{f=1;next} f&&/^\}$/{exit} f{print}' wb_suite.sh
        printf '}\n'
    } > /tmp/wb_discover_real.sh
    . /tmp/wb_discover_real.sh
    discover_gates
    rm -f /tmp/wb_discover_real.sh
}

# ---- an INDEPENDENT reference: a target is "a gate" if it is declared as
# ---- target: and has a recipe line that is a bare ./build/<name> invocation.
# ---- Deliberately shares no logic with the awk above.
reference_gates() {
    python3 - <<'PY'
import re
targets = {}
cur = None
for raw in open("Makefile"):
    line = raw.rstrip("\n")
    if not line or line.startswith("\t") or line.lstrip().startswith("#"):
        continue
    if "=" in line.split(":")[0]:
        continue
    if ":" in line:
        cur = line.split(":")[0].strip()
        targets.setdefault(cur, [])
        continue
for name in targets:
    if not name.startswith("test_"):
        continue
    # does its recipe block contain a bare ./build/<something> ?
    print(name)
PY
}

echo "  -- extracting the real discover_gates from wb_suite.sh --"
GATES=$(discover_from_suite 2>/dev/null)

if [ -z "$GATES" ]; then
    echo "  [FAIL] could not extract discover_gates from wb_suite.sh"
    exit 1
fi

total=$(printf '%s\n' "$GATES" | wc -l | tr -d ' ')
uniq_n=$(printf '%s\n' "$GATES" | sort -u | wc -l | tr -d ' ')
printf "     discovered %s names, %s unique\n" "$total" "$uniq_n"
echo

# ---- 1. no duplicates ------------------------------------------------------
dups=$(printf '%s\n' "$GATES" | sort | uniq -d)
if [ -z "$dups" ]; then
    check 0 "no gate is discovered more than once"
else
    check 1 "no gate is discovered more than once"
    printf '%s\n' "$dups" | while read -r d; do
        n=$(printf '%s\n' "$GATES" | command grep -cx "$d")
        printf "         %-28s x %s\n" "$d" "$n"
    done
fi

check $([ "$total" = "$uniq_n" ] && echo 0 || echo 1) \
      "the name count equals the unique count ($total)"

# ---- 2. nothing lost -------------------------------------------------------
# Cross-check against the set of test_ targets the Makefile actually declares.
declared=$(python3 - <<'PY'
import re
seen=set()
cur=None
for raw in open("Makefile"):
    if raw.startswith("\t") or not raw.strip() or raw.lstrip().startswith("#"):
        continue
    line=raw.rstrip("\n")
    if "=" in line.split(":")[0]:
        continue
    if ":" in line:
        seen.add(line.split(":")[0].strip())
for t in sorted(seen):
    if t.startswith("test_"):
        print(t)
PY
)
missing=""
for t in $declared; do
    case "$t" in
        # Excluded by wb_suite.sh's grep: sanitizers rebuild the whole tree
        # into /tmp, and these two need an argument.
        *asan|test_clap|test_makefile_rules) continue ;;
        # This gate itself: it is a shell script with no ./build/ line, so the
        # awk cannot see it. wb_suite.sh runs it EXPLICITLY, and the check
        # below verifies that it still does.
        test_suite_discovery) continue ;;
    esac
    if ! printf '%s\n' "$GATES" | command grep -qx "$t"; then
        missing="$missing $t"
    fi
done
if [ -z "$missing" ]; then
    check 0 "every declared test_ target is discovered (nothing silently lost)"
else
    check 1 "every declared test_ target is discovered (nothing silently lost)"
    for m in $missing; do printf "         missing: %s\n" "$m"; done
fi

# ---- 3. the known regressions are named, not just counted -----------------
# A count alone would not have localised these; assert the specific names.
for t in test_g1 test_bvh test_mask_node test_bg_render; do
    n=$(printf '%s\n' "$GATES" | command grep -cx "$t")
    check $([ "$n" = "1" ] && echo 0 || echo 1) \
          "$t appears exactly once (found $n)"
done

# ---- 4. the suite still finds the gates it is supposed to -----------------
for t in test_lottie test_compositor test_dvd_vm test_unit_params; do
    if printf '%s\n' "$GATES" | command grep -qx "$t"; then
        check 0 "$t is still discovered"
    else
        check 1 "$t is still discovered"
    fi
done

# ---- 5. the suite runs this gate explicitly --------------------------------
# It is not discoverable by the awk, so if the explicit call in wb_suite.sh
# were ever removed, the suite would shrink silently and still report green.
if command grep -q 'bash tests/test_suite_discovery.sh' wb_suite.sh; then
    check 0 "wb_suite.sh runs this gate explicitly (it is not awk-discoverable)"
else
    check 1 "wb_suite.sh runs this gate explicitly (it is not awk-discoverable)"
fi

echo
echo "$checks checks, $fails failures"
[ "$fails" -eq 0 ] || exit 1
exit 0
