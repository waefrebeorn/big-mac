#!/bin/bash
# wb_suite.sh — run every gate and report honestly.
#
# Why this exists instead of a one-liner: the first version scraped
# `tail -1` for a "N checks, M failures" line. Several binaries print more
# than one such line (wb_selftest prints three: 749, 749, 824), so `tail -1`
# reports whichever summary happened to be last rather than the final total.
# That briefly showed "2 failures" on a run that was 824 checks, 0 failures,
# exit 0 — a false alarm caused by the reporter, not the code.
#
# The rule here: the EXIT CODE is the verdict, and a FAIL count is only ever
# derived from lines that literally begin with [FAIL]. Nothing is inferred
# from a number that may belong to a different subtotal.

cd "$(dirname "$0")" || exit 1

# R188: this list used to be HARDCODED - 24 names, hand-edited each cycle.
# The Makefile defines 180 test targets, 176 of which run their binary with no
# arguments at all, so "24 gates, 0 failures" was reporting a hand-maintained
# subset while 150+ runnable gates were never executed. Gates added late
# (test_mesh, test_sample_slice, test_makefile_rules) were missed for exactly
# that reason, and test_mesh turned out to contain a FAILING ASSERTION.
#
# The list is now DISCOVERED from the Makefile: every target that runs its own
# binary bare. Excluded are the two that need an argument (test_clap,
# test_makefile_rules) and the sanitizer targets, which rebuild the whole tree
# into /tmp and are not part of a routine run.
#
# A gate can no longer be added without being run, nor run without being added.
discover_gates() {
    awk '
        /^test_/          { tgt = $0; sub(/:.*/, "", tgt); run = 0 }
        /^\t/ && /^test_/ { }
        tgt ~ /^test_/ && /\.\/build\// {
            rest = $0
            sub(/.*\.\/build\//, "", rest)
            if (rest ~ /^[^ \t]*[ \t]*$/) run = 1
        }
        /^$/              { if (run && tgt != "") print tgt; run = 0 }
        END               { if (run && tgt != "") print tgt }
    ' Makefile | command grep -v -E 'asan$|test_clap$|test_makefile_rules$'
}

GATES=$(discover_gates)
pass=0
fail=0
failed_gates=""

echo "building..."
build_out=$(make 2>&1)
build_rc=$?
if [ $build_rc -ne 0 ]; then
    echo "BUILD FAILED (exit $build_rc)"
    printf '%s\n' "$build_out" | command grep -E 'error:' | head -10
    exit 1
fi
echo "build ok"
echo

for t in $GATES; do
    out=$(make "$t" 2>&1)
    rc=$?
    if [ $rc -eq 0 ]; then
        # Report the LARGEST check count seen, not the last line: subtotals
        # are printed by nested harnesses and the last one is not the total.
        n=$(printf '%s\n' "$out" | command grep -oE '[0-9]+ checks' | \
            command grep -oE '^[0-9]+' | sort -n | tail -1)
        printf "  %-26s OK   %s\n" "$t" "${n:-ok}"
        pass=$((pass + 1))
    else
        printf "  %-26s FAIL\n" "$t"
        printf '%s\n' "$out" | command grep -E '^\s*\[FAIL\]' | head -3 | sed 's/^/        /'
        fail=$((fail + 1))
        failed_gates="$failed_gates $t"
    fi
done

echo
sel_out=$(./build/wb_selftest 2>&1)
sel_rc=$?
sel_fails=$(printf '%s\n' "$sel_out" | command grep -c '^\s*\[FAIL\]')
sel_total=$(printf '%s\n' "$sel_out" | command grep -c '^\s*\[PASS\]')
if [ $sel_rc -eq 0 ] && [ "$sel_fails" -eq 0 ]; then
    printf "  %-26s OK   %s checks\n" "wb_selftest" "$sel_total"
    pass=$((pass + 1))
else
    printf "  %-26s FAIL  exit=%s failed_lines=%s\n" "wb_selftest" "$sel_rc" "$sel_fails"
    printf '%s\n' "$sel_out" | command grep -E '^\s*\[FAIL\]' | head -3 | sed 's/^/        /'
    fail=$((fail + 1))
    failed_gates="$failed_gates wb_selftest"
fi

echo
echo "$pass passed, $fail failed"
if [ $fail -ne 0 ]; then
    echo "failed:$failed_gates"
    exit 1
fi
exit 0
