#!/usr/bin/env python3
"""R187: audit the gates for R186's shape - count asserted, value never read.

R186's M2 defect kept the file COUNT at 2 and changed only the coordinates
(0.020-0.280s -> 0.020-0.520s). A gate asserting only on counts cannot see it.

The question is whether any existing gate has that shape. Two earlier attempts
at this audit were wrong and are worth recording:

  1. A keyword scan for st_size/rows/bytes. It reported "0 found" - and was
     blind. R186's own gate asserts `na > 0` and `nb >= 2`, plain variable
     names with no keyword to match. Control A (a purpose-built count-only
     gate) was ALSO not flagged, because the guard only matched fopen(..."w")
     and the control used fopen(..."wb").
  2. Fixing that made control A pass, but control B still failed - and the
     reason was the same class of error: the audit's vocabulary did not match
     how gates in this repo actually talk.

So this version does not match keywords. It asks a structural question that
holds regardless of naming:

    does the gate WRITE an artifact, and does it ever READ a value back out
    of that artifact before asserting on it?

Concretely: a gate is only vulnerable to the R186 shape if it
  (a) opens a file for writing, and
  (b) has NO call that parses or loads that file's contents
      (fopen for reading, sscanf/strtod/atof on a line, wb_wav_read_*, etc.)

A gate that reads its own output back is checking coordinates by construction.
"""
import re, os, glob, sys

R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

# Ways a gate gets a VALUE out of something it produced.
READS_VALUE = re.compile(
    r'(fopen\s*\([^,]+,\s*"r"'          # reopen for reading
    r'|sscanf\s*\('                    # parse a line
    r'|\bstrtod\s*\(|\bstrtof\s*\(|\batof\s*\('
    r'|wb_wav_read_\w+\s*\('           # decode a WAV it wrote
    r'|wb_wav_read_pcm16\s*\('
    r'|json_\w+\s*\(|wb_\w*_load\s*\('
    r'|verify_\w+\s*\(|check_\w+\s*\('
    r')'
)
# Ways a gate CLAIMS something about an artifact it produced: an assertion
# whose message is about the file, or an assertion on a variable that only
# exists because of the file.
ASSERTS_ON_ARTIFACT = re.compile(
    r'(CHECK\s*\([^;]*?\b(?:rows|row_count|files|files_written|st_size|bytes|'
    r'written|index|artifact|output)\b'
    r'|\b(?:n_files|n_written|n_rows|files_written|rows)\b'
    r')'
)

# Ways a gate produces an artifact.
WRITES_ARTIFACT = re.compile(r'fopen\s*\([^,]+,\s*"w[b+]?"')

def audit(paths):
    out = []
    for g in paths:
        s = open(g, encoding="utf-8", errors="replace").read()
        if not WRITES_ARTIFACT.search(s):
            continue
        # Writing a file is not the same as CHECKING it. A gate that writes a
        # synthesized WAV as INPUT to the function under test is not verifying
        # that WAV - it verifies the grid or the schedule built from it, in
        # memory. The R186 shape needs the gate to CLAIM something about the
        # artifact, which means asserting on something derived from it.
        if not ASSERTS_ON_ARTIFACT.search(s):
            continue
        if not READS_VALUE.search(s):
            out.append(os.path.basename(g))
    return out

def all_gates():
    return sorted(glob.glob(f"{R}/tools/test_*.c")) + sorted(glob.glob(f"{R}/tests/test_*.c"))

def main():
    gates = all_gates()
    writing = [g for g in gates if WRITES_ARTIFACT.search(open(g, errors="replace").read())]
    print(f"=== 0. audit over {len(gates)} gates ===")
    print(f"  {len(writing)} of them write an artifact")
    flagged = audit(gates)
    print(f"  flagged (writes an artifact, never reads a value back): {len(flagged)}")
    for h in flagged: print("     ", h)

    # ---- control A: purpose-built count-only gate, must be FLAGGED ----
    print("\n=== A. purpose-built count-only gate (must be FLAGGED) ===")
    fake = "/tmp/r187_countonly.c"
    open(fake, "w").write(
        '#include <stdio.h>\n#include <sys/stat.h>\n'
        'static int checks, failures;\n'
        '#define CHECK(c,m) do{checks++;if(c)printf("  [PASS] %s\\n",m);'
        'else{printf("  [FAIL] %s\\n",m);failures++;}}while(0)\n'
        'int main(void){\n'
        '    FILE *f = fopen("/tmp/r187_out.bin","wb");\n'
        '    for (int i=0;i<3;i++) fwrite("xxxx",1,4,f);\n'
        '    fclose(f);\n'
        '    struct stat st;\n'
        '    CHECK(stat("/tmp/r187_out.bin",&st)==0, "the artifact exists");\n'
        '    CHECK(st.st_size > 0, "the artifact is not empty");\n'
        '    CHECK(st.st_size == 12, "the artifact is the expected SIZE");\n'
        '    return failures ? 1 : 0;\n}\n')
    ctrl_a = audit([fake])
    print(f"  flagged: {ctrl_a if ctrl_a else 'NOTHING - audit is blind'}")
    os.remove(fake)
    a_ok = len(ctrl_a) == 1

    # ---- control B: R186's real gate with its reads removed, must be FLAGGED ----
    print("\n=== B. R186's real gate with every read removed (must be FLAGGED) ===")
    G186 = f"{R}/tools/test_sample_slice.c"
    orig = open(G186).read()
    # remove the fopen-for-read of the index, the sscanf parses, and the
    # popen("... wc -l") count reads
    b = orig
    i = b.find('        FILE *ix = fopen("/tmp/r186_sb_index.csv", "r");')
    j = b.find('    /* ---- the report must not claim more than it wrote ---- */')
    if i >= 0 and j > i:
        b = b[:i] + "    }\n\n" + b[j:]
    b = b.replace("sscanf(line,", "unused_parse(")
    b = re.sub(r'popen\(cmd, "r"\)', 'popen_disabled(cmd, "r")', b)
    b = b.replace('if (p) { if (fscanf(p, "%d", &c) != 1) c = 0; pclose(p); }',
                  ';')
    b = b.replace('if (p) { if (fscanf(p, "%ld", &c) != 1) c = 0; pclose(p); }',
                  ';')
    still_reads = len(READS_VALUE.findall(b))
    open(G186, "w").write(b)
    try:
        ctrl_b = audit([G186])
        print(f"  read-patterns remaining after surgery: {still_reads}")
        print(f"  flagged: {ctrl_b if ctrl_b else 'NOTHING - audit is blind'}")
    finally:
        open(G186, "w").write(orig)
    b_ok = len(ctrl_b) == 1 and still_reads == 0

    # ---- control C: R186's real gate UNTOUCHED, must NOT be flagged ----
    print("\n=== C. R186's real gate, untouched (must NOT be flagged) ===")
    ctrl_c = audit([G186])
    print(f"  flagged: {ctrl_c if ctrl_c else 'correctly not flagged'}")
    c_ok = len(ctrl_c) == 0

    restored = open(G186).read() == orig
    print(f"\nsource restored: {'yes' if restored else 'NO - STOP'}")
    print(f"  A detects a purpose-built count-only gate   {a_ok}")
    print(f"  B detects R186 with its reads removed       {b_ok}")
    print(f"  C does not flag R186 as committed           {c_ok}")
    ok = a_ok and b_ok and c_ok and restored
    print(f"\n{'AUDIT IS LOAD-BEARING' if ok else 'AUDIT IS NOT LOAD-BEARING'}")
    return 0

if __name__ == "__main__":
    sys.exit(main())
