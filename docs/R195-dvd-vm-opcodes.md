# R195 — the DVD VM encoder, six wrong opcodes, and 422 lines with no gate

**Date:** 2026-09-30
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Gate:** `test_dvd_vm` 59 checks / 0 failures — the encoder's first gate ever
**Full suite:** 184 passed / 8 failed, the same 8 as R194. No regressions, and
`wb_suite.sh` discovers the new gate on its own (a generic `tests/%.c` rule
already covered it, so no Makefile rule was needed).
**Mutation:** 7/7 caught, tree verified byte-identical by sha256 before and after
```
  M1 JumpTT emits CMD 0 (NOP)          -> 58, 1
  M2 JumpVTS_TT emits CMD 2            -> 58, 1
  M3 the set-op is shifted again       -> 57, 2
  M4 set+link in group 2               -> 58, 1
  M5 compare in group 2, shifted op    -> 56, 3
  M6 conditional in group 3            -> 57, 2
  M7 the SPRM mask widened to 0x1F     -> 58, 1
```
M5 produces three failures rather than one because it breaks the group, the
compare-op placement and the round-trip loop at once, which is the correct
sensitivity for a mutant that changes three things.
**Predecessor:** R194 ended by naming this as the best remaining lead: "the one
place a wrong opcode would be invisible until a real DVD player refused the disc."

---

## What was there

`src/wb_dvd_author.c` contains a 422-line DVD-Video Virtual Machine instruction
encoder: 19 functions covering GPRM/SPRM access and every instruction group the
spec defines. **Nothing in the tree tested a single byte it produced.** No gate,
no assertion, no comparison against the published opcode table.

That absence is the reason the defects below survived. They are not subtle
arithmetic slips — each one emits a structurally valid 8-byte instruction that
means something other than its function name says. There is no crash, no
diagnostic, and no way to tell from the output that a DVD player's button will
do the wrong thing.

The expectations in the new gate come from two sources that agree:
`dvd.sourceforge.net/dvdinfo/vmi.html` (the opcode table) and
`en.wikibooks.org/wiki/Inside_DVD-Video/Interaction_Machine` (the format
layouts). I did not work from memory.

---

## The six defects

Every measurement below is the real encoder's output, captured before the fix.

### 1–2. The two Jump instructions emitted each other's opcodes

```
jump_tt 5         -> 30 00 05 00 ...   direct=1  cmd=0
jump_vts_tt 2,3   -> 30 02 02 03 ...   direct=1  cmd=2
```

In group 1 with the "direct" bit set, **CMD 0 is NOP, 1 is Exit, 2 is JumpTT and
3 is JumpVTS_TT.**

- `emit_jump_tt` wrote `out[1] = 0x00` → **"jump to title 5" encoded as a NOP.**
  The instruction stream is well formed, eight bytes, group 1, direct — a real
  player reads it and does nothing.
- `emit_jump_vts_tt` wrote `out[1] = 0x02` → JumpTT's opcode, so the two
  functions swapped identities.

This is the DVD-authoring feature the R190 note called "proper navigation":
titles and chapters were unreachable, and nothing said so.

### 3. Every GPRM arithmetic operation did the wrong thing

```
set_gprm mov   -> 62 ...   set-op 2  = SWAP
set_gprm add   -> 66 ...   set-op 6  = DIV
```

The encoder computed `0x60 | (op << 1)`. The spec puts the set-op in byte 0's
**low nibble, unshifted**, and uses **bit 4** for the immediate flag. The shift
doubled every operation:

| wanted | op | encoded | becomes |
|--------|---:|--------:|---------|
| mov    | 1  | 2       | swap    |
| add    | 3  | 6       | div     |
| sub    | 4  | 8       | rnd     |
| mul    | 5  | 10      | or      |
| div    | 6  | 12      | xor     |
| and    | 9  | 18 → low nibble 2 | swap |
| or     | 10 | 20 → low nibble 4 | sub  |
| xor    | 11 | 22 → low nibble 6 | div |

**A bitwise AND executed as a swap.** Every arithmetic store in a DVD
program — score counters, question counters, the game-builder's branching
thresholds — operated on the wrong value. And because the immediate flag was
folded into the opcode nibble rather than bit 4, a literal source and a register
source were indistinguishable in byte 0.

### 4–6. Three functions used the wrong instruction group entirely

| function | emitted | group | correct group |
|---|---|---:|---:|
| `set_link` (set + cmp + link) | `42` | 2 (SetSystem) | 4 |
| `compare` (cmp + set + link) | `54` | 2 (SetSystem) | 5 |
| `conditional` (cmp + set, always link) | `64` | 3 (SetGPRM) | 6 |

All three also folded their compare/set op into byte 0's nibble with the same
`<< 1` shift, instead of putting the compare op in **byte 1, bits 6–4**.

`emit_conditional` is the worst of the three: it was emitting a plain
`SetGPRM`, so a conditional executed as an **unconditional** GPRM write and the
branch never happened.

### 7. The register byte could encode a register that does not exist

```c
if (src_type == VM_SRC_SPRM) return (uint8_t)(0x80 | (reg & 0x1F));
```

The spec defines 0x00–0x0F as GPRM, 0x10–0x7F as **invalid**, 0x80–0x97 as SPRM,
and 0x98–0xFF as **invalid**. Masking with `0x1F` lets SPRM indices 24–31 encode
into the range the spec defines as invalid. A player must reject the
instruction, and the rejection is not attributable to the line that produced it.

Now clamped to the real register file, so an out-of-range index saturates at
GPRM 15 / SPRM 23 rather than wrapping into the invalid range.

---

## An eighth defect: another undeclared function

`wb_dvd_vm_emit_set_angle()` was implemented and **declared in no header** — the
same defect R194 found twice in this file. Angle selection is a SetSystem write
to SPRM 3, and this was the only function that emitted it, so no caller could
reach it. Now declared.

The pattern is worth naming: **this file had three functions that existed,
worked, and were unreachable.** Two were found in R194, this one in R195. The
file's includes were six standard headers and no project header, which is why
nothing forced the declarations to be written down.

---

## The gate

`tests/test_dvd_vm.c`, 59 checks. It asserts the facts both sources agree on:
8-byte length, group in the top 3 bits of byte 0, bit 4 of byte 0 as the direct
flag, CMD in byte 1's low nibble, set-op in byte 0's low nibble, compare op in
byte 1 bits 6–4, big-endian literals, the register-byte layout, and the full
set-op and compare-op tables.

It goes through **all ten set-ops and all eight compare-ops individually** and
requires each to round-trip, because the bug was a systematic shift that a
spot check on one operation would have missed.

It also covers the register file: GPRM/SPRM defaults, round-trips, refusal of
out-of-range and negative indices, and NULL safety on every accessor.

### A Makefile note

The first attempt at the rule was rejected by **R184's own Makefile gate** for
duplicating a target — correctly. A generic `tests/%.c` pattern already covered
it; only a comment was needed. The gate earned its keep on its first new
consumer.

---

## Not done

- **The PGC command table still ignores `target_chapter` and the four nav
  links** (R194's finding). Declared, stored, never read. Real navigation would
  emit JUMP commands for chapter and directional links.
- **The "DVD Game Builder"** in the same file — easter eggs, branching
  thresholds, question sets — has no gate and was not examined this cycle.
- **SetGPRM's immediate encoding was re-derived from the spec tables, not
  validated against a real player or a reference implementation's output.** The
  group-3 layout (`0x60 | imm<<4 | set-op`) is confirmed by the opcode table and
  the wikibooks format description, but if a consumer of this code exists, a
  byte-level diff against a known-good authoring tool's IFO would be the
  conclusive check and has not been done.
