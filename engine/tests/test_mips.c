/* test_mips.c — the MIPS I interpreter the extractor runs the overlays on (src/emu/mips.h), on hand-assembled code: the
 * integer core, the branch delay slot, the unaligned word loads and stores, the multiply and divide units, $zero kept 0,
 * the sparse memory, and a fault on an instruction it cannot run. No disc needed.
 */
#include <stdio.h>
#include <string.h>

#include "../src/emu/mips.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { BASE = 0x80010000u, T0 = 8, T1 = 9, T2 = 10, T3 = 11, S0 = 16, RA = 31 };

static u32 itype(u32 const op, u32 const rs, u32 const rt, u32 const imm) { return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff); }
static u32 rtype(u32 const rs, u32 const rt, u32 const rd, u32 const sa, u32 const fn) { return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn; }

/* Loads the words at BASE and runs them until pc leaves them; false when an instruction faults. */
static bool run_code(bust_mips *const m, u32 const *const code, int const n)
{
	u8 bytes[256];
	for (int i = 0; i < n; i++) {
		wr32(bytes + 4 * i, code[i]);
	}
	bust_mips_load(m, BASE, bytes, (size_t)n * 4);
	m->pc = BASE;
	bool ok = true;
	bust_mips_run(m, BASE, BASE + (u32)n * 4, 1000, &ok);
	return ok;
}

static void check_alu(void)
{
	bust_mips m;
	CHECK(bust_mips_init(&m, BUST_GTE_TAG), "init");
	u32 const code[] = {
		itype(0x0f, 0, T0, 0x1234),             /* lui   t0, 0x1234 */
		itype(0x0d, T0, T0, 0x5678),            /* ori   t0, t0, 0x5678 */
		itype(0x09, 0, T1, 0xffff),             /* addiu t1, zero, -1 */
		rtype(0, T1, T2, 4, 0x02),              /* srl   t2, t1, 4 */
		rtype(0, T1, T3, 4, 0x03),              /* sra   t3, t1, 4 */
		itype(0x09, 0, 0, 5),                   /* addiu zero, zero, 5: $zero stays 0 */
		rtype(T1, 0, S0, 0, 0x2a),              /* slt   s0, t1, zero: -1 < 0 */
		rtype(T1, 0, 12, 0, 0x2b),              /* sltu  t4, t1, zero: 0xffffffff < 0 is false */
		rtype(T0, T1, 13, 0, 0x27),             /* nor   t5, t0, t1 */
	};
	CHECK(run_code(&m, code, BUST_ARRAY_LEN(code)), "the code runs (%s)", m.fault);
	CHECK(m.r[T0] == 0x12345678u, "lui + ori (%08x)", m.r[T0]);
	CHECK(m.r[T1] == 0xffffffffu, "addiu sign-extends (%08x)", m.r[T1]);
	CHECK(m.r[T2] == 0x0fffffffu && m.r[T3] == 0xffffffffu, "srl and sra (%08x %08x)", m.r[T2], m.r[T3]);
	CHECK(m.r[0] == 0, "$zero stays 0");
	CHECK(m.r[S0] == 1 && m.r[12] == 0, "slt signed, sltu unsigned");
	CHECK(m.r[13] == 0, "nor");
	bust_mips_free(&m);
}

static void check_muldiv(void)
{
	bust_mips m;
	bust_mips_init(&m, BUST_GTE_TAG);
	m.r[T0] = (u32)-7; m.r[T1] = 2; m.r[T2] = 0x80000000u; m.r[T3] = (u32)-1;
	u32 const code[] = {
		rtype(T0, T1, 0, 0, 0x1a),              /* div   t0, t1: -7 / 2 */
		rtype(0, 0, S0, 0, 0x12),               /* mflo  s0 */
		rtype(0, 0, 17, 0, 0x10),               /* mfhi  s1 */
		rtype(T2, T3, 0, 0, 0x1a),              /* div   INT_MIN / -1: the quotient wraps, no trap */
		rtype(0, 0, 18, 0, 0x12),               /* mflo  s2 */
		rtype(T0, T1, 0, 0, 0x18),              /* mult  -7 * 2 */
		rtype(0, 0, 19, 0, 0x12),               /* mflo  s3 */
		rtype(0, 0, 20, 0, 0x10),               /* mfhi  s4 */
		rtype(T3, T3, 0, 0, 0x19),              /* multu 0xffffffff * 0xffffffff */
		rtype(0, 0, 21, 0, 0x10),               /* mfhi  s5 */
	};
	CHECK(run_code(&m, code, BUST_ARRAY_LEN(code)), "the code runs (%s)", m.fault);
	CHECK(m.r[S0] == (u32)-3 && m.r[17] == (u32)-1, "div truncates toward zero, the remainder takes the dividend's sign (%d %d)", (s32)m.r[S0], (s32)m.r[17]);
	CHECK(m.r[18] == 0x80000000u, "INT_MIN / -1 (%08x)", m.r[18]);
	CHECK(m.r[19] == (u32)-14 && m.r[20] == 0xffffffffu, "mult's 64-bit product (%08x %08x)", m.r[20], m.r[19]);
	CHECK(m.r[21] == 0xfffffffeu, "multu's high word (%08x)", m.r[21]);
	bust_mips_free(&m);
}

static void check_memory(void)
{
	bust_mips m;
	bust_mips_init(&m, BUST_GTE_TAG);
	CHECK(bust_mips_r(&m, 0x1f800123u, 4) == 0, "unwritten memory reads 0");
	bust_mips_w(&m, 0x80100000u, 0x11223344u, 4);
	bust_mips_w(&m, 0x80100004u, 0x55667788u, 4);
	m.r[S0] = 0x80100000u;
	m.r[T0] = 0;
	m.r[T3] = 0xaabbccddu;
	u32 const code[] = {
		itype(0x22, S0, T0, 5),                 /* lwl t0, 5(s0) */
		itype(0x26, S0, T0, 2),                 /* lwr t0, 2(s0): the word at 2..5 */
		itype(0x20, S0, T1, 3),                 /* lb  t1, 3(s0): 0x11 */
		itype(0x24, S0, T2, 7),                 /* lbu t2, 7(s0): 0x55 */
		itype(0x2a, S0, T3, 0x0d),              /* swl t3, 13(s0) */
		itype(0x2e, S0, T3, 0x0a),              /* swr t3, 10(s0): the word at 10..13 */
	};
	CHECK(run_code(&m, code, BUST_ARRAY_LEN(code)), "the code runs (%s)", m.fault);
	CHECK(m.r[T0] == 0x77881122u, "lwl + lwr read an unaligned word (%08x)", m.r[T0]);
	CHECK(m.r[T1] == 0x11 && m.r[T2] == 0x55, "lb and lbu");
	CHECK(bust_mips_r(&m, 0x8010000au, 2) == 0xccddu && bust_mips_r(&m, 0x8010000cu, 2) == 0xaabbu, "swl + swr write an unaligned word");
	/* the sparse memory: far-apart pages, and a value across a page's end */
	bust_mips_w(&m, 0x00000ffeu, 0xdeadbeefu, 4);
	CHECK(bust_mips_r(&m, 0x00000ffeu, 4) == 0xdeadbeefu && bust_mips_rb(&m, 0x1000u) == 0xad, "a word across a page's end");
	bust_mips_free(&m);
}

static void check_branches(void)
{
	bust_mips m;
	bust_mips_init(&m, BUST_GTE_TAG);
	/* a loop counting t0 down from 3 while t1 counts the passes, its delay slot run each time; then jal / jr */
	u32 const code[] = {
		itype(0x09, 0, T0, 3),                  /*  0: addiu t0, zero, 3 */
		itype(0x09, T0, T0, 0xffff),            /*  4: addiu t0, t0, -1 */
		itype(0x05, T0, 0, 0xfffe),             /*  8: bne   t0, zero, 4 */
		itype(0x09, T1, T1, 1),                 /*  c: addiu t1, t1, 1 (delay slot) */
		(0x03u << 26) | ((BASE + 0x20) >> 2 & 0x3ffffff),   /* 10: jal 0x20 */
		itype(0x09, 0, T2, 7),                  /* 14: addiu t2, zero, 7 (delay slot) */
		itype(0x04, 0, 0, 4),                   /* 18: beq zero, zero, 0x2c: past the end */
		0,                                      /* 1c: nop (delay slot) */
		rtype(RA, 0, 0, 0, 0x08),               /* 20: jr ra */
		itype(0x09, T3, T3, 1),                 /* 24: addiu t3, t3, 1 (delay slot) */
		0,                                      /* 28: nop, skipped */
	};
	CHECK(run_code(&m, code, BUST_ARRAY_LEN(code)), "the code runs (%s)", m.fault);
	CHECK(m.r[T0] == 0 && m.r[T1] == 3, "the loop ran 3 times with its delay slot (%u %u)", m.r[T0], m.r[T1]);
	CHECK(m.r[T2] == 7 && m.r[T3] == 1 && m.r[RA] == BASE + 0x18, "jal's slot, its return address, jr's slot (%08x)", m.r[RA]);
	CHECK(m.pc == BASE + 0x2c, "the branch leaves past the code (%08x)", m.pc);
	bust_mips_free(&m);
}

static void check_fault(void)
{
	bust_mips m;
	bust_mips_init(&m, BUST_GTE_TAG);
	u32 const code[] = { rtype(0, 0, 0, 0, 0x3f) };   /* special fn 0x3f: not an R3000 instruction */
	CHECK(!run_code(&m, code, 1) && m.fault[0] && m.pc == BASE, "an unknown instruction faults and pc stays (%s)", m.fault);
	bust_mips_free(&m);
}

int main(void)
{
	check_alu();
	check_muldiv();
	check_memory();
	check_branches();
	check_fault();
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
