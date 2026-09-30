/* test_dvd_vm.c — the DVD-Video Virtual Machine instruction encoder.
 *
 * R195. This encoder is 422 lines of GPRM/SPRM opcodes and until now had NO
 * gate at all. Nothing in the tree checked a single byte it produced.
 *
 * Every expectation below is taken from the published DVD-Video VM instruction
 * set (dvd.sourceforge.net/dvdinfo/vmi.html, cross-checked against
 * en.wikibooks.org/wiki/Inside_DVD-Video/Interaction_Machine). The two sources
 * agree on the facts used here:
 *
 *   - every instruction is exactly 8 bytes
 *   - the top three bits of byte 0 are the instruction group
 *       0 misc, 1 link/jump/call, 2 set SPRM, 3 set GPRM,
 *       4 set+cmp+link, 5 cmp+set+link, 6 cmp+set+link(always), 7 unused
 *   - in group 1, bit 4 of byte 0 selects "direct" (Jump/Call) versus Link
 *   - byte 1's low nibble is the CMD within the group
 *   - byte 0's low nibble is the set-op (group 3) or the SetSystem code (group 2)
 *   - bit 4 of byte 0 in group 3 is the immediate flag
 *   - 16-bit literals are big-endian
 *   - register byte: 0x00-0x0F GPRM, 0x10-0x7F invalid, 0x80-0x97 SPRM
 *   - set-ops: 0 none, 1 mov, 2 swap, 3 add, 4 sub, 5 mul, 6 div, 7 mod,
 *              8 rnd, 9 and, 10 or, 11 xor
 *   - cmp-ops: 0 none, 1 BC, 2 EQ, 3 NE, 4 GE, 5 GT, 6 LE, 7 LT
 *
 * The bugs this found are in the comments at each fix site in
 * src/wb_dvd_author.c. All six produced well-formed 8-byte instructions that
 * meant something other than what the function name promised, which is exactly
 * the class of defect no output-only test can see.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include "wbus/wbus_compositor.h"
}

static int pass = 0, fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("  [PASS] %s\n", msg); pass++; } \
    else      { printf("  [FAIL] %s\n", msg); fail++; } \
} while (0)

static void hex(const uint8_t *b, char *out, int cap) {
    int n = snprintf(out, cap, "%02X %02X %02X %02X %02X %02X %02X %02X",
                     b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
    (void)n;
}

static int group_of(const uint8_t *b) { return b[0] >> 5; }
static int cmd_of(const uint8_t *b)   { return b[1] & 0x0F; }
static int setop_of(const uint8_t *b) { return b[0] & 0x0F; }
static int imm_of(const uint8_t *b)   { return (b[0] >> 4) & 1; }

int main(void) {
    printf("=== DVD-Video VM instruction encoder (R195) ===\n\n");
    uint8_t b[8];
    char s[64];

    /* ---- 0. the structural invariants every instruction must satisfy ----- */
    printf("  -- structural invariants --\n");
    wb_dvd_vm_emit_nop(b);
    int all_zero = 1;
    for (int i = 0; i < 8; i++) if (b[i]) all_zero = 0;
    CHECK(all_zero, "NOP encodes as eight zero bytes");
    CHECK(group_of(b) == 0, "NOP is in group 0");

    /* ---- 1. group 0: misc / control transfer within a sequence ------------ */
    printf("\n  -- group 0: misc --\n");
    wb_dvd_vm_emit_goto(b, 0x0102);
    hex(b, s, sizeof s);
    printf("     goto 0x0102      -> %s  group=%d cmd=%d\n", s, group_of(b), cmd_of(b));
    CHECK(group_of(b) == 0, "Goto is group 0");
    CHECK(cmd_of(b) == 1, "Goto is CMD 1");
    CHECK(b[2] == 0x01 && b[3] == 0x02, "Goto writes its line number big-endian");

    wb_dvd_vm_emit_break(b);
    hex(b, s, sizeof s);
    printf("     break            -> %s  group=%d cmd=%d\n", s, group_of(b), cmd_of(b));
    CHECK(group_of(b) == 0, "Break is group 0");
    CHECK(cmd_of(b) == 2, "Break is CMD 2");

    /* ---- 2. group 1: Link / Jump / Call ---------------------------------- */
    printf("\n  -- group 1: link, jump, call --\n");
    wb_dvd_vm_emit_link_pgcn(b, 7);
    hex(b, s, sizeof s);
    printf("     link_pgcn 7      -> %s  direct=%d cmd=%d\n",
           s, (b[0] >> 4) & 1, cmd_of(b));
    CHECK(group_of(b) == 1, "LinkPGCN is group 1");
    CHECK(((b[0] >> 4) & 1) == 0, "a Link is not a direct Jump/Call");
    CHECK(cmd_of(b) == 1, "LinkPGCN is CMD 1");

    wb_dvd_vm_emit_link_pttn(b, 3);
    hex(b, s, sizeof s);
    printf("     link_pttn 3      -> %s  direct=%d cmd=%d\n",
           s, (b[0] >> 4) & 1, cmd_of(b));
    CHECK(cmd_of(b) == 4, "LinkPTTN is CMD 4");
    CHECK(b[3] == 3, "LinkPTTN writes its part number");

    /* R195 BUG: this encoded CMD 0, which is NOP. "Jump to title" was a no-op
     * instruction that no player would act on. */
    wb_dvd_vm_emit_jump_tt(b, 5);
    hex(b, s, sizeof s);
    printf("     jump_tt 5        -> %s  direct=%d cmd=%d\n",
           s, (b[0] >> 4) & 1, cmd_of(b));
    CHECK(group_of(b) == 1, "JumpTT is group 1");
    CHECK(((b[0] >> 4) & 1) == 1, "JumpTT is a DIRECT instruction");
    CHECK(cmd_of(b) == 2, "JumpTT is CMD 2, not NOP");
    CHECK(b[2] == 5, "JumpTT writes its title number");

    /* R195 BUG: this encoded CMD 2 (JumpTT), i.e. it was JumpTT's opcode, so
     * the two functions emitted each other's instruction. */
    wb_dvd_vm_emit_jump_vts_tt(b, 2, 3);
    hex(b, s, sizeof s);
    printf("     jump_vts_tt 2,3  -> %s  direct=%d cmd=%d\n",
           s, (b[0] >> 4) & 1, cmd_of(b));
    CHECK(cmd_of(b) == 3, "JumpVTS_TT is CMD 3");
    CHECK(b[2] == 2 && b[3] == 3, "JumpVTS_TT writes vts then title");

    wb_dvd_vm_emit_call_ss(b, 4);
    hex(b, s, sizeof s);
    printf("     call_ss 4        -> %s  direct=%d cmd=%d\n",
           s, (b[0] >> 4) & 1, cmd_of(b));
    CHECK(cmd_of(b) == 8, "CallSS is CMD 8");

    /* ---- 3. group 2: SetSystem ------------------------------------------ */
    printf("\n  -- group 2: SetSystem --\n");
    wb_dvd_vm_emit_set_sprm(b, 3, 0x1234);
    hex(b, s, sizeof s);
    printf("     set_sprm 3       -> %s  group=%d setop=%d\n", s, group_of(b), setop_of(b));
    CHECK(group_of(b) == 2, "SetSystem is group 2");
    CHECK(setop_of(b) == 0, "SetSystem by register uses set-op code 0");
    CHECK(b[2] == 0x12 && b[3] == 0x34, "SetSystem writes its value big-endian");

    /* R195: emit_set_angle was implemented but declared in no header, so angle
     * selection was unreachable from outside the translation unit. */
    wb_dvd_vm_emit_set_angle(b, 2);
    hex(b, s, sizeof s);
    printf("     set_angle 2      -> %s  group=%d\n", s, group_of(b));
    CHECK(group_of(b) == 2, "angle selection goes through SetSystem");
    CHECK(b[3] == 2, "set_angle writes the angle number");

    /* ---- 4. group 3: SetGPRM -------------------------------------------- */
    printf("\n  -- group 3: SetGPRM (R195: op was shifted, doubling every op) --\n");
    struct { int op; int want; const char *name; } ops[] = {
        {1, 1, "mov"}, {2, 2, "swap"}, {3, 3, "add"}, {4, 4, "sub"},
        {5, 5, "mul"}, {6, 6, "div"}, {7, 7, "mod"}, {9, 9, "and"},
        {10, 10, "or"}, {11, 11, "xor"},
    };
    int op_ok = 1;
    for (unsigned i = 0; i < sizeof(ops)/sizeof(ops[0]); i++) {
        wb_dvd_vm_emit_set_gprm(b, 2, ops[i].op, 0 /*VM_SRC_IMM*/, 0x00FF);
        if (group_of(b) != 3 || setop_of(b) != ops[i].want || !imm_of(b)) {
            printf("       %-4s wanted set-op %2d, got %2d (byte0 %02X)\n",
                   ops[i].name, ops[i].want, setop_of(b), b[0]);
            op_ok = 0;
        }
    }
    CHECK(op_ok, "every set-op lands in byte0's low nibble, unshifted");
    CHECK(imm_of(b) == 1, "an immediate source sets byte0 bit 4");

    wb_dvd_vm_emit_set_gprm(b, 2, 1 /*mov*/, 0, 0x00FF);
    hex(b, s, sizeof s);
    printf("     set_gprm mov imm -> %s  setop=%d imm=%d\n", s, setop_of(b), imm_of(b));
    CHECK(b[0] == 0x71, "mov from an immediate is exactly 0x71");
    CHECK(b[2] == 0x00 && b[3] == 0xFF, "the literal is big-endian in bytes 2-3");

    wb_dvd_vm_emit_set_gprm(b, 2, 1 /*mov*/, 1 /*VM_SRC_REG*/, 5);
    hex(b, s, sizeof s);
    printf("     set_gprm mov reg -> %s  setop=%d imm=%d\n", s, setop_of(b), imm_of(b));
    CHECK(imm_of(b) == 0, "a register source leaves byte0 bit 4 clear");
    CHECK(b[2] == 0x05, "a register source is a raw register byte");

    /* ---- 5. groups 4, 5, 6: combined instructions ----------------------- */
    printf("\n  -- groups 4/5/6: combined (R195: all three used the wrong group) --\n");
    wb_dvd_vm_emit_set_link(b, 2, 1, 0, 0x0005, 0x09, 1);
    hex(b, s, sizeof s);
    printf("     set_link         -> %s  group=%d\n", s, group_of(b));
    CHECK(group_of(b) == 4, "set+cmp+link is group 4, not SetSystem");
    CHECK(b[4] == 0x20, "the link sub-instruction is group 1 in byte 4");
    CHECK(b[5] == 0x09, "the link code sits in byte 5");

    wb_dvd_vm_emit_compare(b, 2, 2 /*EQ*/, 0, 0x0010);
    hex(b, s, sizeof s);
    printf("     compare EQ       -> %s  group=%d cmp=%d\n", s, group_of(b), (b[1] >> 4) & 7);
    CHECK(group_of(b) == 5, "compare+set+link is group 5");
    CHECK(((b[1] >> 4) & 7) == 2, "EQ is compare-op 2");
    CHECK((b[1] & 0x0F) == 2, "the compared register is byte1's low nibble");

    wb_dvd_vm_emit_conditional(b, 2, 2 /*EQ*/, 0, 0x0010, 1, NULL);
    hex(b, s, sizeof s);
    printf("     conditional      -> %s  group=%d cmp=%d\n", s, group_of(b), (b[1] >> 4) & 7);
    CHECK(group_of(b) == 6, "conditional set+link is group 6");
    CHECK(((b[1] >> 4) & 7) == 2, "the conditional carries its compare op");
    CHECK(b[4] == 0x20, "group 6 always links, so a link is present");

    /* every compare op must round-trip through byte 1 bits 6-4 */
    int cmp_ok = 1;
    for (int c = 0; c <= 7; c++) {
        wb_dvd_vm_emit_compare(b, 0, c, 0, 0x0000);
        if (((b[1] >> 4) & 7) != c) { cmp_ok = 0; printf("       cmp %d -> %d\n", c, (b[1]>>4)&7); }
    }
    CHECK(cmp_ok, "all eight compare ops round-trip unshifted");

    /* ---- 6. the register file ------------------------------------------- */
    printf("\n  -- register byte encoding --\n");
    wb_dvd_vm_emit_set_gprm(b, 0, 1, 1 /*VM_SRC_REG*/, 0);
    CHECK(b[2] == 0x00, "GPRM 0 encodes as 0x00");
    wb_dvd_vm_emit_set_gprm(b, 0, 1, 1, 15);
    CHECK(b[2] == 0x0F, "GPRM 15 encodes as 0x0F");
    /* R195: SPRMs were masked with 0x1F, letting 24-31 encode into the 0x98-0xFF
     * range the spec defines as invalid. */
    wb_dvd_vm_emit_set_gprm(b, 0, 1, 2 /*VM_SRC_SPRM*/, 23);
    CHECK(b[2] == 0x97, "SPRM 23 encodes as 0x97, the last valid SPRM");
    wb_dvd_vm_emit_set_gprm(b, 0, 1, 2, 31);
    CHECK(b[2] <= 0x97, "an out-of-range SPRM cannot encode into the invalid range");
    wb_dvd_vm_emit_set_gprm(b, 0, 1, 1, 31);
    CHECK(b[2] <= 0x0F, "an out-of-range GPRM cannot encode past 0x0F");

    /* ---- 7. the register file itself ------------------------------------ */
    printf("\n  -- GPRM / SPRM accessors --\n");
    wb_dvd_vm vm;
    wb_dvd_vm_init(&vm);
    CHECK(wb_dvd_vm_get_gprm(&vm, 0) == 0, "GPRMs start at zero");
    CHECK(wb_dvd_vm_get_sprm(&vm, 3) == 1, "the angle SPRM defaults to angle 1");
    CHECK(wb_dvd_vm_get_sprm(&vm, 1) == 15, "the audio stream SPRM defaults to 'none'");
    CHECK(wb_dvd_vm_get_sprm(&vm, 2) == 62, "the subpicture SPRM defaults to 'none'");
    CHECK(wb_dvd_vm_get_sprm(&vm, 13) == 15, "the parental level defaults to 'none'");

    wb_dvd_vm_set_gprm(&vm, 5, 0xBEEF);
    CHECK(wb_dvd_vm_get_gprm(&vm, 5) == 0xBEEF, "a GPRM round-trips");
    wb_dvd_vm_set_sprm(&vm, 3, 4);
    CHECK(wb_dvd_vm_get_sprm(&vm, 3) == 4, "a SPRM round-trips");

    wb_dvd_vm_set_gprm(&vm, 16, 0x1234);        /* out of range: must be ignored */
    CHECK(wb_dvd_vm_get_gprm(&vm, 15) == 0, "writing GPRM 16 does not wrap to GPRM 0");
    wb_dvd_vm_set_gprm(&vm, -1, 0x1234);
    CHECK(wb_dvd_vm_get_gprm(&vm, 0) == 0, "writing GPRM -1 is refused");
    CHECK(wb_dvd_vm_get_gprm(&vm, 99) == 0, "reading an out-of-range GPRM returns 0");
    CHECK(wb_dvd_vm_get_sprm(&vm, 99) == 0, "reading an out-of-range SPRM returns 0");

    /* NULL must be safe everywhere */
    wb_dvd_vm_set_gprm(NULL, 0, 1);
    wb_dvd_vm_set_sprm(NULL, 0, 1);
    CHECK(wb_dvd_vm_get_gprm(NULL, 0) == 0, "a NULL vm is safe to read");
    CHECK(wb_dvd_vm_get_sprm(NULL, 0) == 0, "a NULL vm is safe to read (SPRM)");
    wb_dvd_vm_init(NULL);
    CHECK(1, "init of a NULL vm does not crash");

    printf("\n%d checks, %d failures\n", pass, fail);
    return fail > 0 ? 1 : 0;
}
