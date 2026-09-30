#!/usr/bin/env python3
"""R203 mutation: is the agent-dispatcher gate load-bearing?

test_mv and test_export_mv were failing for many cycles. They turned out to be
R071 debug programs:

    FILE *scr = fopen("/tmp/mv_script.txt", "r");
    if (!scr) { printf("no script\n"); return 1; }

No CHECK() macro anywhere, no assertions, and a dependency on a /tmp file that
does not exist. They had been counted as two permanently-failing gates while
wb_agent_command() - a ~1000-line dispatcher behind 119 commands, and the only
thing they touched - went untested.

tests/test_agent_script.c replaces them: it writes its own script, runs it
through wb_agent_run(), and asserts on the session that comes out.

Each mutant below breaks one piece of the path. The gate must reject all.

  M1  the dispatcher ignores the command entirely (no marker is recorded)
  M2  a command's numeric argument is dropped (position becomes 0)
  M3  an unknown command is accepted silently, so a typo does nothing and the
      run still reports success
  M4  a failing line does not affect wb_agent_run's return value
  M5  the run aborts at the first failing line instead of continuing
  M6  wb_agent_run's NULL argument checks are removed

NOT a mutant, and deliberately so: the g_agent_edit process-global leak is a
KNOWN DEFECT, not a regression to be caught. The gate asserts it is present
(check 10) so that it stays visible, and if it is ever fixed that check will
fail - which is the signal to delete both it and this note.

Reported honestly: a mutant producing byte-identical output would be equivalent
and is reported as such, not counted.
"""
import os
import re
import subprocess
import sys

REPO = "/Users/waefrebeorn/Documents/big-mac"
SRC  = os.path.join(REPO, "src/wb_agent.c")

def run_gate():
    b = subprocess.run(["make", "-s", "test_agent_script"],
                       cwd=REPO, capture_output=True, text=True, timeout=900)
    return b.returncode, b.stdout + b.stderr

def summary(out):
    ms = re.findall(r"(\d+) checks?, (\d+) failures?", out)
    if not ms: return None
    return (int(ms[-1][0]), int(ms[-1][1]))

MARKER_CALL = ('        int rc = wb_session_add_marker(s, pos * WB_SAMPLE_RATE,\n'
               '                                       label ? label : "mark", 0);')

MUTANTS = [
    ("M1 the dispatcher ignores the command entirely",
     MARKER_CALL,
     "        int rc = 0;   /* MUTANT: no marker added */"),

    ("M2 a command's numeric argument is dropped",
     "        double pos = atof(tok(&p));\n        char *label = tok(&p);",
     "        double pos = 0.0;   /* MUTANT: position dropped */\n"
     "        char *label = tok(&p);"),

    ("M3 an unknown command is accepted silently",
     "    fprintf(stderr, \"wb_agent: unknown command '%s'\\n\", cmd);\n    return -1;",
     "    /* MUTANT: unknown command accepted, run reports success */\n    return 0;"),

    ("M4 a failing line does not affect the return value",
     "        if (wb_agent_command(s, e, line) != 0) rc = -1;",
     "        wb_agent_command(s, e, line);   /* MUTANT: rc never set */"),

    ("M5 the run aborts at the first failing line",
     "        if (wb_agent_command(s, e, line) != 0) rc = -1;",
     "        if (wb_agent_command(s, e, line) != 0) { rc = -1; break; }   /* MUTANT */"),

    ("M6 wb_agent_run's NULL argument checks are removed",
     "    if (!in || !s || !e) return -1;",
     "    /* MUTANT: no argument check */"),
]

def main():
    rc, out = run_gate()
    base = summary(out)
    print(f"control (unmutated): rc={rc} {base}")
    if rc != 0 or base is None or base[1] != 0:
        print("CONTROL IS NOT CLEAN - fix the gate before trusting any mutant")
        return 2

    with open(SRC, "rb") as fh:
        orig = fh.read()
    text = orig.decode("utf-8", "replace")

    missing = [n for n, old, _ in MUTANTS if old not in text]
    if missing:
        print(f"\n{len(missing)} ANCHOR(S) MISSING - refusing to run:")
        for n in missing:
            print(f"  {n}")
        return 2
    print(f"  all {len(MUTANTS)} anchors present")

    results = []
    try:
        for name, old, new in MUTANTS:
            with open(SRC, "w") as fh:
                fh.write(text.replace(old, new, 1))
            try:
                rc, out = run_gate()
                s_ = summary(out)
                kind = "caught" if rc != 0 else "missed"
                results.append((name, kind, s_))
                print(f"  {kind.upper():8} {name}  -> gate {s_}")
            finally:
                with open(SRC, "wb") as fh:
                    fh.write(orig)
                subprocess.run(["make", "-s", "-B", "test_agent_script"],
                               cwd=REPO, capture_output=True, timeout=900)
    finally:
        with open(SRC, "wb") as fh:
            fh.write(orig)
        subprocess.run(["make", "-s", "-B", "test_agent_script"],
                       cwd=REPO, capture_output=True, timeout=900)
        print("\n  tree restored from snapshot")

    caught = [r for r in results if r[1] == "caught"]
    missed = [r for r in results if r[1] != "caught"]
    print(f"\n{len(caught)}/{len(results)} caught")
    for name, kind, s_ in missed:
        print(f"  NOT a catch: {name} ({kind})")
    return 0 if not missed else 1

if __name__ == "__main__":
    sys.exit(main())
