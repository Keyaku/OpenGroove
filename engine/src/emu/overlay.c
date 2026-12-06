/* overlay.c — see overlay.h. */
#include "overlay.h"

#include <stdio.h>
#include <string.h>

#define STACK_TOP 0x801ffc00u
#define RETURN_SENTINEL 0xdeadbeecu

/* the libgpu SetPoly, SetSprt and SetTile helpers in the EXE: (pc, length in words at +3, code at +7) */
static struct { u32 pc; u8 len, code; } const SETPOLY[] = {
	{ 0x8004fbc0u, 4, 0x20 }, { 0x8004fbe0u, 7, 0x24 }, { 0x8004fc00u, 6, 0x30 }, { 0x8004fc20u, 9, 0x34 },
	{ 0x8004fc40u, 5, 0x28 }, { 0x8004fc60u, 9, 0x2c }, { 0x8004fc80u, 8, 0x38 }, { 0x8004fca0u, 12, 0x3c },
	{ 0x8004fcc0u, 4, 0x64 }, { 0x8004fce0u, 3, 0x60 }, { 0x8004fd00u, 3, 0x40 },
};

/* the packet size (tag included) of a GPU code without its flag bits */
static int prim_bytes(u8 const code)
{
	switch (code & 0xfc) {
	case 0x20: return 0x14;
	case 0x24: return 0x20;
	case 0x28: return 0x18;
	case 0x2c: return 0x28;
	case 0x30: return 0x1c;
	case 0x34: return 0x28;
	case 0x38: return 0x24;
	case 0x3c: return 0x34;
	case 0x40: return 0x10;
	case 0x60: return 0x10;
	case 0x64: return 0x14;
	default: return 0;
	}
}

bool bust_ovl_load(bust_mips *const m, u8 const *const exe, size_t const exe_size, u8 const *const dbi, size_t const dbi_size, u32 const load_base,
	u32 *const code_size)
{
	if (!exe || exe_size < 0x800 || !dbi || dbi_size < 0x10 || memcmp(dbi, "DBI_", 4) != 0) {
		return false;
	}
	bust_mips_load(m, BUST_OVL_EXE_BASE, exe + 0x800, exe_size - 0x800);
	bust_mips_load(m, load_base, dbi + 0x10, dbi_size - 0x10);
	if (code_size) {
		*code_size = (u32)(dbi_size - 0x10);
	}
	return true;
}

char const *bust_ovl_call(bust_mips *const m, bust_ovl_run const *const run, u32 const entry, u32 const a0)
{
	m->pc = entry;
	m->r[4] = a0;
	m->r[29] = STACK_TOP;
	m->r[31] = RETURN_SENTINEL;
	u32 n = 0;
	while (m->pc != RETURN_SENTINEL) {
		if (m->pc >= run->code_lo && m->pc < run->code_hi) {   /* the overlay's own code: the common case, run until it leaves */
			bool ok;
			n += bust_mips_run(m, run->code_lo, run->code_hi, run->max_instructions - n + 1, &ok);
			if (!ok) {
				return m->fault;
			}
			if (n > run->max_instructions) {
				snprintf(m->fault, sizeof m->fault, "instruction budget exceeded (entry 0x%08x, pc 0x%08x)", entry, m->pc);
				return m->fault;
			}
			continue;
		}
		bool native = false;
		for (int i = 0; i < run->native_count && !native; i++) {
			native = m->pc >= run->native[i][0] && m->pc < run->native[i][1];
		}
		if (native) {
			if (!bust_mips_step(m)) {
				return m->fault;
			}
			if (++n > run->max_instructions) {
				snprintf(m->fault, sizeof m->fault, "instruction budget exceeded"); return m->fault;
			}
			continue;
		}
		u32 const stub_hi = run->stub_hi ? run->stub_hi : run->code_lo;
		if (run->on_exe_call && m->pc >= BUST_OVL_EXE_BASE && m->pc < stub_hi) {
			run->on_exe_call(run->user, m);
		}
		bool stubbed = false;
		for (size_t i = 0; i < sizeof SETPOLY / sizeof SETPOLY[0]; i++) {
			if (m->pc == bust_ra(SETPOLY[i].pc)) {
				if (run->on_setpoly) {
					run->on_setpoly(run->user, m->r[4], SETPOLY[i].code);
				}
				bust_mips_wb(m, m->r[4] + 3, SETPOLY[i].len);
				bust_mips_wb(m, m->r[4] + 7, SETPOLY[i].code);
				m->pc = m->r[31];
				stubbed = true;
				break;
			}
		}
		if (stubbed) {
			continue;
		}
		if (m->pc >= BUST_OVL_EXE_BASE && m->pc < stub_hi) {   /* another EXE helper: stubbed, v0 = 0 */
			m->r[2] = run->stub_value ? run->stub_value(run->user, m->pc) : 0;
			m->pc = m->r[31];
			continue;
		}
		if (m->pc < run->code_lo || m->pc >= run->code_hi) {
			snprintf(m->fault, sizeof m->fault, "pc left overlay: 0x%08x", m->pc);
			return m->fault;
		}
		if (!bust_mips_step(m)) {
			return m->fault;
		}
		if (++n > run->max_instructions) {
			snprintf(m->fault, sizeof m->fault, "instruction budget exceeded (entry 0x%08x, pc 0x%08x)", entry, m->pc);
			return m->fault;
		}
	}
	return NULL;
}

int bust_ovl_prims(bust_mips const *const m, u32 const base, bust_ovl_prim *const out, int const max)
{
	int n = 0;
	for (u32 p = base; n < max; ) {
		u8 const code = bust_mips_rb(m, p + 7);
		int const size = prim_bytes(code);
		if (!size || bust_mips_rb(m, p + 3) * 4 + 4 != size) {
			break;
		}
		out[n].addr = p;
		out[n].code = code;
		out[n].size = (u8)size;
		n++;
		p += (u32)size;
	}
	return n;
}
