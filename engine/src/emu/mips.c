/* mips.c — see mips.h. */
#include "mips.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static s32 s32of(u32 const v) { return (s32)v; }
static s32 s16of(u32 v) { return (s32)(s16)(u16)v; }
static s32 gte_clamp(s64 v, s64 const lo, s64 const hi) { return (s32)(v < lo ? lo : v > hi ? hi : v); }

/* the battle's screen constants (SetGeomOffset 0x80034a6c, SetGeomScreen 0x800348a8, the GTE init at 0x8004a58c) */
enum {
	GTE_OFX = 256,
	GTE_OFY = 128,
	GTE_H = 384,
};

bool bust_mips_init(bust_mips *const m, bust_gte_model const gte)
{
	memset(m, 0, sizeof *m);
	m->gte = gte;
	if (gte == BUST_GTE_REAL) {
		m->cc[24] = (u32)GTE_OFX << 16;
		m->cc[25] = (u32)GTE_OFY << 16;
		m->cc[26] = GTE_H;
		m->cc[27] = (u32)-4194;   /* DQA */
		m->cc[28] = 0x01400000;   /* DQB */
		m->cc[29] = 0x155;        /* ZSF3 */
		m->cc[30] = 0x100;        /* ZSF4 */
	}
	return true;
}

void bust_mips_free(bust_mips *const m)
{
	for (u32 i = 0; i < (1u << BUST_MIPS_DIR_BITS); i++) {
		if (!m->dir[i]) {
			continue;
		}
		for (u32 k = 0; k < (1u << (32 - BUST_MIPS_DIR_BITS - BUST_MIPS_PAGE_BITS)); k++) {
			free(m->dir[i][k]);
		}
		free(m->dir[i]);
	}
	free(m->tags);
	memset(m, 0, sizeof *m);
}

#define PAGE_MASK ((1u << BUST_MIPS_PAGE_BITS) - 1)
#define MID_COUNT (1u << (32 - BUST_MIPS_DIR_BITS - BUST_MIPS_PAGE_BITS))

static u8 *page(bust_mips const *const m, u32 const a)
{
	u8 **const mid = m->dir[a >> (32 - BUST_MIPS_DIR_BITS)];
	return mid ? mid[(a >> BUST_MIPS_PAGE_BITS) & (MID_COUNT - 1)] : NULL;
}

u8 bust_mips_rb(bust_mips const *const m, u32 const a)
{
	u8 const *p = page(m, a);
	return p ? p[a & PAGE_MASK] : 0;
}

/* The page holding `a`, made when it is not there yet; NULL without memory. */
static u8 *page_made(bust_mips *const m, u32 const a)
{
	u8 ***const mid = &m->dir[a >> (32 - BUST_MIPS_DIR_BITS)];
	if (!*mid) {
		*mid = calloc(MID_COUNT, sizeof **mid);
		if (!*mid) {
			return NULL;
		}
	}
	u8 **p = &(*mid)[(a >> BUST_MIPS_PAGE_BITS) & (MID_COUNT - 1)];
	if (!*p) {
		*p = calloc(1, 1u << BUST_MIPS_PAGE_BITS);
	}
	return *p;
}

void bust_mips_wb(bust_mips *const m, u32 const a, u8 v)
{
	u8 *p = page_made(m, a);
	if (p) {
		p[a & PAGE_MASK] = v;
	}
}

/* The reads and writes of the instructions: a value inside one page takes one lookup. */
static inline u32 mem_r(bust_mips const *const m, u32 const a, u32 const n)
{
	u32 v = 0;
	if ((a & PAGE_MASK) + n <= (1u << BUST_MIPS_PAGE_BITS)) {
		u8 const *p = page(m, a);
		if (!p) {
			return 0;
		}
		p += a & PAGE_MASK;
		for (u32 i = 0; i < n; i++) {
			v |= (u32)p[i] << (8 * i);
		}
		return v;
	}
	for (u32 i = 0; i < n; i++) {
		v |= (u32)bust_mips_rb(m, a + i) << (8 * i);
	}
	return v;
}

static inline void mem_w(bust_mips *const m, u32 const a, u32 const v, u32 const n)
{
	if ((a & PAGE_MASK) + n <= (1u << BUST_MIPS_PAGE_BITS)) {
		u8 *p = page(m, a);
		if (!p) {
			p = page_made(m, a);
			if (!p) {
				return;
			}
		}
		p += a & PAGE_MASK;
		for (u32 i = 0; i < n; i++) {
			p[i] = (u8)(v >> (8 * i));
		}
		return;
	}
	for (u32 i = 0; i < n; i++) {
		bust_mips_wb(m, a + i, (u8)(v >> (8 * i)));
	}
}

u32 bust_mips_r(bust_mips const *const m, u32 const a, int n) { return mem_r(m, a, (u32)n); }

void bust_mips_w(bust_mips *const m, u32 const a, u32 const v, int n) { mem_w(m, a, v, (u32)n); }

void bust_mips_load(bust_mips *const m, u32 base, u8 const *data, size_t size)
{
	while (size) {
		u32 const off = base & PAGE_MASK;
		size_t n = (1u << BUST_MIPS_PAGE_BITS) - off;
		if (n > size) {
			n = size;
		}
		u8 *const p = page_made(m, base);
		if (p) {
			memcpy(p + off, data, n);
		}
		base += (u32)n; data += n; size -= n;
	}
}

void bust_mips_vertex(bust_mips const *const m, int const base_reg, s16 out[3])
{
	u32 const xy = m->c2[base_reg], z = m->c2[base_reg + 1];
	out[0] = (s16)(xy & 0xffff);
	out[1] = (s16)(xy >> 16);
	out[2] = (s16)(z & 0xffff);
}

/* ---- the tagging GTE -------------------------------------------------------------------------------------------- */

static u32 sxy_tag(bust_mips *const m, int k)
{
	if (!m->pending_set[k]) {
		return 0x00800080u;
	}
	if (m->tag_count == m->tag_cap) {
		int const cap = m->tag_cap ? m->tag_cap * 2 : 256;
		s16 (*t)[3] = (s16 (*)[3])realloc(m->tags, (size_t)cap * sizeof *t);
		if (!t) {
			return 0x00800080u;
		}
		m->tags = t;
		m->tag_cap = cap;
	}
	int const tid = m->tag_count++;
	memcpy(m->tags[tid], m->pending[k], sizeof m->tags[tid]);
	return (u32)(0x40 + (tid & 0x7f)) | ((u32)(0x40 + ((tid >> 7) & 0x7f)) << 16);
}

bool bust_mips_detag(bust_mips const *const m, u32 const w, s16 out[3])
{
	u32 const lo = w & 0xffff, hi = (w >> 16) & 0xffff;
	if (lo < 0x40 || lo >= 0xc0 || hi < 0x40 || hi >= 0xc0) {
		return false;
	}
	int const tid = (int)((lo - 0x40) | ((hi - 0x40) << 7));
	if (tid >= m->tag_count) {
		return false;
	}
	memcpy(out, m->tags[tid], 3 * sizeof(s16));
	return true;
}

static void tag_exec(bust_mips *const m, u32 const op)
{
	u32 const fn = op & 63;
	if (fn == 0x30) {   /* RTPT */
		for (int k = 0; k < 3; k++) {
			bust_mips_vertex(m, 2 * k, m->pending[k]); m->pending_set[k] = true;
		}
	} else if (fn == 0x01) {   /* RTPS: the FIFO shifts */
		memcpy(m->pending[0], m->pending[1], sizeof m->pending[0]); m->pending_set[0] = m->pending_set[1];
		memcpy(m->pending[1], m->pending[2], sizeof m->pending[1]); m->pending_set[1] = m->pending_set[2];
		bust_mips_vertex(m, 0, m->pending[2]); m->pending_set[2] = true;
	}
}

static u32 tag_read(bust_mips *const m, int const reg)
{
	if (reg >= 12 && reg <= 14) {
		return sxy_tag(m, reg - 12);
	}
	if (reg >= 17 && reg <= 19) {
		return 0x800;
	}
	if (reg == 8) {
		return 0x80;
	}
	if (reg == 24) {
		return 1;
	}
	return m->c2[reg];
}

/* ---- the real GTE geometry core --------------------------------------------------------------------------------- */

static void rmat(bust_mips const *const m, int const base, s32 M[3][3])
{
	u32 const *const c = m->cc + base;
	M[0][0] = s16of(c[0]); M[0][1] = s16of(c[0] >> 16); M[0][2] = s16of(c[1]);
	M[1][0] = s16of(c[1] >> 16); M[1][1] = s16of(c[2]); M[1][2] = s16of(c[2] >> 16);
	M[2][0] = s16of(c[3]); M[2][1] = s16of(c[3] >> 16); M[2][2] = s16of(c[4]);
}

static void ir3(bust_mips const *const m, s32 ir[3])
{
	for (int i = 0; i < 3; i++) {
		ir[i] = s16of(m->c2[9 + i]);
	}
}

static void set_mac_ir(bust_mips *const m, s64 const mac[3], int const lm)
{
	for (int i = 0; i < 3; i++) {
		m->c2[25 + i] = (u32)mac[i];
		m->c2[9 + i] = (u32)gte_clamp(mac[i], lm ? 0 : -0x8000, 0x7fff);
	}
}

static void real_write(bust_mips *const m, int const reg, u32 const v)
{
	if (reg == 15) {   /* SXYP pushes the FIFO */
		m->c2[12] = m->c2[13];
		m->c2[13] = m->c2[14];
		m->c2[14] = v;
	} else if (reg == 30) {   /* LZCS -> LZCR */
		m->c2[30] = v;
		u32 bits = (v & 0x80000000u) ? ~v : v;
		int n = 0;
		while (bits) {
			n++; bits >>= 1;
		}
		m->c2[31] = (u32)(32 - n);
	} else {
		m->c2[reg] = v;
	}
}

static void rtps(bust_mips *const m, s16 const v[3])
{
	s32 R[3][3];
	rmat(m, 0, R);
	s64 tr[3] = { s32of(m->cc[5]), s32of(m->cc[6]), s32of(m->cc[7]) }, mac[3];
	for (int i = 0; i < 3; i++) {
		mac[i] = (tr[i] * 0x1000 + (s64)R[i][0] * v[0] + (s64)R[i][1] * v[1] + (s64)R[i][2] * v[2]) >> 12;
	}
	set_mac_ir(m, mac, 0);
	s32 const sz3 = gte_clamp(mac[2], 0, 0xffff);
	m->c2[16] = m->c2[17]; m->c2[17] = m->c2[18]; m->c2[18] = m->c2[19];
	m->c2[19] = (u32)sz3;
	s64 const h = m->cc[26] & 0xffff;
	s64 div = sz3 > h / 2 ? ((h * 0x20000 / sz3) + 1) / 2 : 0x1ffff;
	if (div > 0x1ffff) {
		div = 0x1ffff;
	}
	s32 ir[3];
	ir3(m, ir);
	s32 const sx = gte_clamp(((s64)s32of(m->cc[24]) + ir[0] * div) >> 16, -0x400, 0x3ff);
	s32 const sy = gte_clamp(((s64)s32of(m->cc[25]) + ir[1] * div) >> 16, -0x400, 0x3ff);
	real_write(m, 15, ((u32)sx & 0xffff) | (((u32)sy & 0xffff) << 16));
	s64 const mac0 = div * s16of(m->cc[27]) + s32of(m->cc[28]);
	m->c2[24] = (u32)mac0;
	m->c2[8] = (u32)gte_clamp(mac0 >> 12, 0, 0x1000);
}

static void real_exec(bust_mips *const m, u32 const op)
{
	u32 const fn = op & 63;
	int const sf = (op >> 19) & 1, lm = (op >> 10) & 1;
	s16 v[3];
	if (fn == 0x01) {
		bust_mips_vertex(m, 0, v);
		rtps(m, v);
	} else if (fn == 0x30) {
		for (int k = 0; k < 3; k++) {
			bust_mips_vertex(m, 2 * k, v); rtps(m, v);
		}
	} else if (fn == 0x12) {   /* MVMVA */
		int const mx = (op >> 17) & 3, vsel = (op >> 15) & 3, cv = (op >> 13) & 3;
		static int const mbase[4] = { 0, 8, 16, 0 };
		s32 M[3][3], vv[3];
		rmat(m, mbase[mx], M);
		if (vsel == 3) {
			ir3(m, vv);
		} else {
			bust_mips_vertex(m, 2 * vsel, v);
			for (int i = 0; i < 3; i++) {
				vv[i] = v[i];
			}
		}
		s64 t[3] = { 0, 0, 0 }, mac[3];
		if (cv == 0) {
			for (int i = 0; i < 3; i++) {
				t[i] = s32of(m->cc[5 + i]);
			}
		} else if (cv == 1) {
			for (int i = 0; i < 3; i++) {
				t[i] = s32of(m->cc[13 + i]);
			}
		}
		for (int i = 0; i < 3; i++) {
			mac[i] = (t[i] * 0x1000 + (s64)M[i][0] * vv[0] + (s64)M[i][1] * vv[1] + (s64)M[i][2] * vv[2]) >> (12 * sf);
		}
		set_mac_ir(m, mac, lm);
	} else if (fn == 0x06) {   /* NCLIP */
		s64 x[3], y[3];
		for (int i = 0; i < 3; i++) {
			x[i] = s16of(m->c2[12 + i]); y[i] = s16of(m->c2[12 + i] >> 16);
		}
		s64 const m0 = x[0] * y[1] + x[1] * y[2] + x[2] * y[0] - x[0] * y[2] - x[1] * y[0] - x[2] * y[1];
		m->c2[24] = (u32)m0;
	} else if (fn == 0x2d || fn == 0x2e) {   /* AVSZ3 / AVSZ4 */
		s64 const zsf = s16of(m->cc[fn == 0x2d ? 29 : 30]);
		s64 const szs = (s64)m->c2[17] + m->c2[18] + m->c2[19] + (fn == 0x2e ? m->c2[16] : 0);
		s64 const mac0 = zsf * szs;
		m->c2[24] = (u32)mac0;
		m->c2[7] = (u32)gte_clamp(mac0 >> 12, 0, 0xffff);
	} else if (fn == 0x28) {   /* SQR */
		s32 ir[3];
		ir3(m, ir);
		s64 mac[3];
		for (int i = 0; i < 3; i++) {
			mac[i] = ((s64)ir[i] * ir[i]) >> (12 * sf);
		}
		set_mac_ir(m, mac, 1);
	} else if (fn == 0x3d || fn == 0x3e) {   /* GPF / GPL */
		s64 const ir0 = s16of(m->c2[8]);
		s32 ir[3];
		ir3(m, ir);
		s64 mac[3];
		for (int i = 0; i < 3; i++) {
			s64 const base = fn == 0x3e ? (s64)s32of(m->c2[25 + i]) << (12 * sf) : 0;
			mac[i] = (base + ir0 * ir[i]) >> (12 * sf);
		}
		set_mac_ir(m, mac, lm);
	} else if (fn == 0x0c) {   /* OP: the cross product with the rotation's diagonal */
		s32 R[3][3], ir[3];
		rmat(m, 0, R);
		ir3(m, ir);
		s64 d[3] = { R[0][0], R[1][1], R[2][2] }, mac[3];
		mac[0] = (d[1] * ir[2] - d[2] * ir[1]) >> (12 * sf);
		mac[1] = (d[2] * ir[0] - d[0] * ir[2]) >> (12 * sf);
		mac[2] = (d[0] * ir[1] - d[1] * ir[0]) >> (12 * sf);
		set_mac_ir(m, mac, lm);
	}
	/* lighting and interpolation (NCx, DPCx, INTPL): nothing; only the geometry is read back */
}

static void gte_exec(bust_mips *const m, u32 const op)
{
	if (m->hook && m->hook(m, op, m->hook_user)) {
		return;
	}
	if (m->gte == BUST_GTE_REAL) {
		real_exec(m, op);
	} else {
		tag_exec(m, op);
	}
}

static u32 c2_read(bust_mips *const m, int const reg)
{
	if (m->gte == BUST_GTE_REAL) {
		return reg == 15 ? m->c2[14] : m->c2[reg];
	}
	return tag_read(m, reg);
}

static void c2_write(bust_mips *const m, int const reg, u32 const v)
{
	if (m->gte == BUST_GTE_REAL) {
		real_write(m, reg, v);
	} else {
		m->c2[reg] = v;
	}
}

/* ---- the integer core ------------------------------------------------------------------------------------------- */

static inline void store32(bust_mips *const m, u32 const a, u32 const v)
{
	if (m->on_store32) {
		m->on_store32(m->store_user, a, v);
	}
	mem_w(m, a, v, 4);
}

/* Runs the instruction at pc; *branch is the target when it branches. */
static inline bool exec_one(bust_mips *const m, u32 pc, bool *const branches, u32 *const branch)
{
	u32 *const r = m->r;
	u32 w;
	if ((pc >> BUST_MIPS_PAGE_BITS) + 1 != m->fetch_tag) {
		m->fetch_page = page(m, pc);
		m->fetch_tag = m->fetch_page ? (pc >> BUST_MIPS_PAGE_BITS) + 1 : 0;
	}
	if (m->fetch_page && !(pc & 3)) {
		u8 const *q = m->fetch_page + (pc & PAGE_MASK);
		w = (u32)q[0] | (u32)q[1] << 8 | (u32)q[2] << 16 | (u32)q[3] << 24;
	} else {
		w = mem_r(m, pc, 4);
	}
	u32 const op = w >> 26, rs = (w >> 21) & 31, rt = (w >> 16) & 31, rd = (w >> 11) & 31, sh = (w >> 6) & 31, fn = w & 63;
	u32 const imm = w & 0xffff;
	s32 const simm = (s32)(s16)imm;
	*branches = false;
#define BR(t) do { *branches = true; *branch = (t); } while (0)
	switch (op) {
	case 0:
		switch (fn) {
		case 0x00: r[rd] = r[rt] << sh; break;
		case 0x02: r[rd] = r[rt] >> sh; break;
		case 0x03: r[rd] = (u32)(s32of(r[rt]) >> sh); break;
		case 0x04: r[rd] = r[rt] << (r[rs] & 31); break;
		case 0x06: r[rd] = r[rt] >> (r[rs] & 31); break;
		case 0x07: r[rd] = (u32)(s32of(r[rt]) >> (r[rs] & 31)); break;
		case 0x08: BR(r[rs]); break;
		case 0x09: { u32 const t = r[rs]; r[rd] = pc + 8; BR(t); break; }
		case 0x10: r[rd] = m->hi; break;
		case 0x11: m->hi = r[rs]; break;
		case 0x12: r[rd] = m->lo; break;
		case 0x13: m->lo = r[rs]; break;
		case 0x18: { s64 const p = (s64)s32of(r[rs]) * s32of(r[rt]); m->lo = (u32)p; m->hi = (u32)((u64)p >> 32); break; }
		case 0x19: { u64 const p = (u64)r[rs] * r[rt]; m->lo = (u32)p; m->hi = (u32)(p >> 32); break; }
		case 0x1a: {
			s64 const a = s32of(r[rs]), b = s32of(r[rt]);
			if (b) {
				s64 q = (a < 0 ? -a : a) / (b < 0 ? -b : b);
				if ((a < 0) != (b < 0)) {
					q = -q;
				}
				m->lo = (u32)q; m->hi = (u32)(a - q * b);
			}
			break;
		}
		case 0x1b:
			if (r[rt]) {
				m->lo = r[rs] / r[rt]; m->hi = r[rs] % r[rt];
			}
			break;
		case 0x20: case 0x21: r[rd] = r[rs] + r[rt]; break;
		case 0x22: case 0x23: r[rd] = r[rs] - r[rt]; break;
		case 0x24: r[rd] = r[rs] & r[rt]; break;
		case 0x25: r[rd] = r[rs] | r[rt]; break;
		case 0x26: r[rd] = r[rs] ^ r[rt]; break;
		case 0x27: r[rd] = ~(r[rs] | r[rt]); break;
		case 0x2a: r[rd] = s32of(r[rs]) < s32of(r[rt]); break;
		case 0x2b: r[rd] = r[rs] < r[rt]; break;
		default: snprintf(m->fault, sizeof m->fault, "special fn 0x%x @ 0x%08x", fn, pc); return false;
		}
		break;
	case 1: {   /* bltz / bgez (and al) */
		bool const cond = (rt & 1) == 0 ? s32of(r[rs]) < 0 : s32of(r[rs]) >= 0;
		if (rt & 16) {
			r[31] = pc + 8;
		}
		if (cond) {
			BR(pc + 4 + ((u32)simm << 2));
		}
		break;
	}
	case 2: BR((pc & 0xf0000000u) | ((w & 0x3ffffff) << 2)); break;
	case 3: r[31] = pc + 8; BR((pc & 0xf0000000u) | ((w & 0x3ffffff) << 2)); break;
	case 4:
		if (r[rs] == r[rt]) {
			BR(pc + 4 + ((u32)simm << 2));
		}
		break;
	case 5:
		if (r[rs] != r[rt]) {
			BR(pc + 4 + ((u32)simm << 2));
		}
		break;
	case 6:
		if (s32of(r[rs]) <= 0) {
			BR(pc + 4 + ((u32)simm << 2));
		}
		break;
	case 7:
		if (s32of(r[rs]) > 0) {
			BR(pc + 4 + ((u32)simm << 2));
		}
		break;
	case 8: case 9: r[rt] = r[rs] + (u32)simm; break;
	case 0x0a: r[rt] = s32of(r[rs]) < simm; break;
	case 0x0b: r[rt] = r[rs] < (u32)simm; break;
	case 0x0c: r[rt] = r[rs] & imm; break;
	case 0x0d: r[rt] = r[rs] | imm; break;
	case 0x0e: r[rt] = r[rs] ^ imm; break;
	case 0x0f: r[rt] = imm << 16; break;
	case 0x20: r[rt] = (u32)(s32)(s8)mem_r(m, r[rs] + (u32)simm, 1); break;
	case 0x21: r[rt] = (u32)s16of(mem_r(m, r[rs] + (u32)simm, 2)); break;
	case 0x23: r[rt] = mem_r(m, r[rs] + (u32)simm, 4); break;
	case 0x24: r[rt] = mem_r(m, r[rs] + (u32)simm, 1); break;
	case 0x25: r[rt] = mem_r(m, r[rs] + (u32)simm, 2); break;
	case 0x28: mem_w(m, r[rs] + (u32)simm, r[rt], 1); break;
	case 0x29: mem_w(m, r[rs] + (u32)simm, r[rt], 2); break;
	case 0x2b: store32(m, r[rs] + (u32)simm, r[rt]); break;
	case 0x22: {   /* lwl (little-endian) */
		u32 const a = r[rs] + (u32)simm, n = a & 3, w0 = mem_r(m, a & ~3u, 4);
		u32 const keep = n < 3 ? 0xffffffffu >> (8 * (n + 1)) : 0;
		r[rt] = (r[rt] & keep) | (w0 << (8 * (3 - n)));
		break;
	}
	case 0x26: {   /* lwr */
		u32 a = r[rs] + (u32)simm, n = a & 3, w0 = mem_r(m, a & ~3u, 4);
		u32 const keep = n ? 0xffffffffu << (8 * (4 - n)) : 0;
		r[rt] = (r[rt] & keep) | (w0 >> (8 * n));
		break;
	}
	case 0x2a: {   /* swl */
		u32 a = r[rs] + (u32)simm, n = a & 3, b = a & ~3u, w0 = mem_r(m, b, 4);
		u32 const keep = n < 3 ? 0xffffffffu << (8 * (n + 1)) : 0;
		store32(m, b, (w0 & keep) | (r[rt] >> (8 * (3 - n))));
		break;
	}
	case 0x2e: {   /* swr */
		u32 a = r[rs] + (u32)simm, n = a & 3, b = a & ~3u, w0 = mem_r(m, b, 4);
		u32 const keep = n ? 0xffffffffu >> (8 * (4 - n)) : 0;
		store32(m, b, (w0 & keep) | (r[rt] << (8 * n)));
		break;
	}
	case 0x12: {   /* cop2 */
		u32 const sub = (w >> 21) & 31;
		if (sub == 0x00) {
			r[rt] = c2_read(m, (int)rd);
		} else if (sub == 0x02) {
			r[rt] = m->gte == BUST_GTE_REAL ? m->cc[rd] : 0;
		} else if (sub == 0x04) {
			c2_write(m, (int)rd, r[rt]);
		} else if (sub == 0x06) {
			if (m->gte == BUST_GTE_REAL) {
				m->cc[rd] = r[rt];
			}
		} else {
			gte_exec(m, w & 0x1ffffff);
		}
		break;
	}
	case 0x32: c2_write(m, (int)rt, mem_r(m, r[rs] + (u32)simm, 4)); break;   /* lwc2 */
	case 0x3a: store32(m, r[rs] + (u32)simm, c2_read(m, (int)rt)); break;    /* swc2 */
	default: snprintf(m->fault, sizeof m->fault, "op 0x%x @ 0x%08x word 0x%08x", op, pc, w); return false;
	}
#undef BR
	r[0] = 0;
	return true;
}

/* The one loop every instruction runs in, so the compiler builds exec_one into it: steps while pc is within `span` bytes
 * of `lo` and fewer than `max` are made. A step is an instruction, with its delay slot when it branches (never a branch
 * itself in this code); the slot is run whatever its address. */
static u32 run(bust_mips *const m, u32 const lo, u32 const span, u32 const max, bool *const ok)
{
	u32 n = 0, pc = m->pc, target = 0;
	bool slot = false;
	*ok = true;
	while (slot || (n < max && pc - lo < span)) {
		bool br;
		u32 t;
		if (!exec_one(m, pc, &br, &t)) {
			*ok = false; break;
		}
		if (slot) {
			slot = false; pc = target; n++;
		} else if (br) {
			slot = true; target = t; pc += 4;
		} else {
			pc += 4; n++;
		}
	}
	m->pc = slot ? pc - 4 : pc;
	return n;
}

bool bust_mips_step(bust_mips *const m)
{
	bool ok;
	run(m, m->pc, 4, 1, &ok);
	return ok;
}

u32 bust_mips_run(bust_mips *const m, u32 const lo, u32 const hi, u32 const max, bool *const ok) { return run(m, lo, hi - lo, max, ok); }
