#!/usr/bin/env python3
"""R189: is the TTS fix load-bearing?

test_tts had 6 failures. Two independent defects, both found by measurement
rather than by reading the code:

  D1 the engine never started. setenv("DYLD_LIBRARY_PATH", ...) followed by
     system() does not reach the child: dyld resolves DYLD_* at image load and
     the shell system() spawns re-execs the target, so the variables are not in
     the child's initial environment. Symptom: "dyld: Library not loaded:
     @rpath/libespeak-ng.1.dylib", SIGABRT, exit 134, six failing checks.
     Fix: posix_spawn with the environment passed explicitly in envp.

  D2 the rate flags were the wrong shape. Piper's flags are SPACE-separated and
     UNDERSCORED ("--length_scale 2.0"). The code used "--length-scale=%.3f".
     Piper accepts the wrong form and silently ignores it: measured, all three
     of 1.0/0.5/2.0 produced byte-identical 2.4059 s output, so the caller got
     correct-looking audio at the wrong speed and no error.

Mutants, in src/wb_tts.c:
  M1 revert to setenv()+system()          -> the six failures return
  M2 revert the flags to --length-scale=  -> the rate check fails
  M3 a gate-only control: run the test against a deliberately broken source to
     prove the test can fail at all.
"""
import subprocess, sys, os, re

R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = f"{R}/src/wb_tts.c"
ORIG = open(SRC).read()

def clean():
    for p in [f"{R}/build/wb_test_tts", f"{R}/build/tools/test_tts.o",
              f"{R}/build/src/wb_tts.o"]:
        if os.path.exists(p): os.remove(p)

def gate():
    r = subprocess.run(["make", "test_tts"], cwd=R,
                       capture_output=True, text=True, timeout=900)
    out = r.stdout + r.stderr
    m = re.search(r"(\d+) checks, (\d+) failures", out)
    fails = [l.strip() for l in out.split("\n") if "[FAIL]" in l]
    return (m.group(0) if m else "<no summary>"), r.returncode, fails

def run(label, old, new, expect_fail):
    if old not in ORIG:
        print(f"  [SKIP] {label}: anchor missing")
        return None
    open(SRC, "w").write(ORIG.replace(old, new, 1))
    try:
        clean()
        summ, rc, fails = gate()
        failed = rc != 0
        ok = (failed == expect_fail)
        print(f"  {label:36} {summ:20} {'FAILS' if failed else 'passes':7} "
              f"({'MUST' if expect_fail else 'MUST NOT'} fail)  {'[PASS]' if ok else '[FAIL]'}")
        for l in fails[:2]: print(f"        {l[:86]}")
        return ok
    finally:
        open(SRC, "w").write(ORIG)

def main():
    print("=== 0. baseline on CORRECT source (must PASS) ===")
    clean()
    summ, rc, fails = gate()
    print(f"  {summ}  exit={rc}")
    if rc != 0:
        print("  *** baseline not clean - stop ***")
        for l in fails[:4]: print("     ", l)
        return 2

    print("\n=== 1. M1: revert to setenv() + system() (must FAIL) ===")
    m1_old = """    pid_t pid = 0;
    rc = posix_spawn(&pid, bin, &fa, NULL, argv, envp);"""
    m1_new = """    /* MUTANT M1: the pre-R189 shape */
    setenv("DYLD_LIBRARY_PATH", libdir, 1);
    setenv("ESPEAK_DATA_PATH", datadir, 1);
    posix_spawn_file_actions_destroy(&fa);
    close(in); close(devnull);
    {
        char sh[2048];
        snprintf(sh, sizeof sh,
                 "cat '%s' | '%s' --model '%s' --output_file '%s' "
                 "--length_scale %s --noise_scale 0 --noise_w 0 >/dev/null 2>&1",
                 textfile, bin, model, wav_path, lenval);
        int sr2 = system(sh);
        remove(textfile);
        return (sr2 == 0) ? 0 : -1;
    }"""
    m1 = run("M1_setenv_plus_system", m1_old, m1_new, expect_fail=True)

    print("\n=== 2. M2: the hyphen/equals flag form (must FAIL) ===")
    m2_old = '''                     (char *)"--length_scale", lenval,'''
    m2_new = '''                     (char *)"--length-scale=2.0",'''
    m2 = run("M2_hyphen_equals_flag", m2_old, m2_new, expect_fail=True)

    print("\n=== 3. M3: rate forced to a constant, ignoring t->rate (must FAIL) ===")
    m3_old = '''    snprintf(lenval, sizeof(lenval), "%.3f",
             (t->rate > 0.01f) ? 1.0f / t->rate : 1.0f);'''
    m3_new = '''    snprintf(lenval, sizeof(lenval), "%.3f", 1.0f);  /* MUTANT M3 */'''
    m3 = run("M3_rate_ignored", m3_old, m3_new, expect_fail=True)

    print("\n--- summary ---")
    for k, v in [("M1 engine never starts", m1),
                 ("M2 wrong flag form", m2),
                 ("M3 rate ignored", m3)]:
        print(f"  {'[PASS]' if v else '[FAIL]'} {k:26} {'caught' if v else 'SURVIVED'}")
    print(f"\nsrc restored: {'yes' if open(SRC).read()==ORIG else 'NO - STOP'}")
    ok = all([m1, m2, m3])
    print(f"\n{'FIX IS LOAD-BEARING' if ok else 'PARTIALLY LOAD-BEARING'}")
    return 0

if __name__ == "__main__":
    sys.exit(main())
