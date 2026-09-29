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

GATES="test_ytpmv_beatmap test_ytpmv_join test_ytpmv_audio test_compositor_encode \
test_samplelib test_toolpath test_video test_video_tools test_video_node \
test_compositor test_ytpmv_composite test_ytpmv_renderer test_ytp_combo \
test_captions test_transcript test_export_e2e test_agent test_cgiexport \
test_voice_polish test_ofx"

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
