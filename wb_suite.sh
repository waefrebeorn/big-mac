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
    # R202: tgt used to be reset ONLY on a line starting with "test_", so it
    # survived into every following target and kept attributing their
    # ./build/... recipes to the last test_ target seen. test_g1 was
    # discovered 11 times and test_bvh / test_mask_node / test_bg_render twice
    # each: 192 names for 179 real gates, so 13 of the suite's runs were
    # repeats of a gate already run. That is wasted wall-clock on a 2-core
    # machine, and a repeat can collide with the first run's build artifacts -
    # which is the likeliest explanation for test_launchpad_mk2 failing in the
    # suite and passing 6/6 in isolation.
    #
    # Any line that starts a target (no leading whitespace, contains a colon
    # before any '=') resets the state, so a recipe can only ever be attributed
    # to the target it actually belongs to.
    awk '
        /^[^\t#]/ && /^[^=]*:/ { tgt = $0; sub(/:.*/, "", tgt); run = 0 }
        tgt ~ /^test_/ && /\.\/build\// {
            rest = $0
            sub(/.*\.\/build\//, "", rest)
            if (rest ~ /^[^ \t]*[ \t]*$/) run = 1
        }
        /^$/              { if (run && tgt != "") print tgt; run = 0 }
        END               { if (run && tgt != "") print tgt }
    ' Makefile | command grep -v -E 'asan$|test_clap$|test_makefile_rules$' | awk '!seen[$0]++'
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
        # R206: a gate that fails WITHOUT a [FAIL] line has been unexplained
        # three times (test_launchpad_mk2 in R202, test_cloud in R204,
        # test_gltf in R205). The runner reported only the name, so the cause
        # was never recorded and had to be re-derived each time. The full
        # output - including make's own errors and anything the binary wrote to
        # stderr - goes to a per-gate log.
        printf '%s\n' "$out" > "/tmp/wbgate_$t.log"
        if ! printf '%s\n' "$out" | command grep -qE '^\s*\[FAIL\]'; then
            printf "        (no [FAIL] line - full output in /tmp/wbgate_%s.log)\n" "$t"
        fi
        fail=$((fail + 1))
        failed_gates="$failed_gates $t"
    fi
done

echo
# R202: the discovery gate is a shell script with no ./build/ invocation, so
# the awk above cannot find it. Run it here explicitly: a broken gate list
# would otherwise silently shrink what the whole suite covers, which is the
# one failure mode a suite cannot detect about itself.
disc_out=$(bash tests/test_suite_discovery.sh 2>&1)
disc_rc=$?
if [ $disc_rc -eq 0 ]; then
    disc_n=$(printf '%s\n' "$disc_out" | command grep -oE '[0-9]+ checks' | \
             command grep -oE '^[0-9]+' | tail -1)
    printf "  %-26s OK   %s checks\n" "test_suite_discovery" "${disc_n:-ok}"
    pass=$((pass + 1))
else
    printf "  %-26s FAIL\n" "test_suite_discovery"
    printf '%s\n' "$disc_out" | command grep -E '^\s*\[FAIL\]' | head -3 | sed 's/^/        /'
    fail=$((fail + 1))
    failed_gates="$failed_gates test_suite_discovery"
fi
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
