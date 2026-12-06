#!/usr/bin/env python3
"""Static MIPS emulation of a stage overlay's setup fn to recover the floor prim grid.

The stage DBI_ overlay (entry0 of ST_<CODE>.DFS, load base 0x801e181c) builds the
floor as a double-buffered grid of POLY_FT4 prims at scene-setup time; the tile
pattern is hardcoded per-stage MIPS logic.
This module interprets that code directly (integer MIPS I subset, EXE calls
stubbed) and reads the built prim buffer back, giving each stage's floor tile map
disc-only. Bit-exact against the FRIE battle RAM's live buffer.

Library use: `emulate_floor(exe_bytes, overlay_bytes, stage_id)` -> FloorGrid.
CLI: emu_floor.py <ST_x.DFS path> <stage_id> [EXE path] (prints the tile map).
"""
import os
import struct
import sys
from dataclasses import dataclass

EXE_BASE = 0x80010000
EXE_FILE_OFF = 0x800
OVL_BASE = 0x801e182c  # header-stripped code (file +0x10 of the DBI_ entry)
SETUP_TBL = 0x8005901c  # per-stage setup entry points (12 slots, by stage id)
FRAME_TBL = 0x80056dd0  # per-stage per-frame draw entry points
BUF_ADDR = 0x800c0000  # fake floor prim buffer passed as a0
STACK_TOP = 0x801ffc00
RETURN_SENTINEL = 0xdeadbeec
DESC_TBL = 0x80058fec  # 12 ptrs by stage id -> that stage's TIM descriptor array
# (0x30-stride records in DFS TIM order: {uv-origin@+0xe, clut@+0x14, tpage@+0x16})

# libgpu SetPoly*/SetSprt/SetTile helpers in the EXE: pc -> (len words @+3, code @+7)
SETPOLY = {
	0x8004fbc0: (4, 0x20), 0x8004fbe0: (7, 0x24), 0x8004fc00: (6, 0x30),
	0x8004fc20: (9, 0x34), 0x8004fc40: (5, 0x28), 0x8004fc60: (9, 0x2c),
	0x8004fc80: (8, 0x38), 0x8004fca0: (12, 0x3c), 0x8004fcc0: (4, 0x64),
	0x8004fce0: (3, 0x60), 0x8004fd00: (3, 0x40),
}
# GPU prim code (sans flag bits) -> packet byte size incl. tag
PRIM_BYTES = {
	0x20: 0x14, 0x24: 0x20, 0x28: 0x18, 0x2c: 0x28,
	0x30: 0x1c, 0x34: 0x28, 0x38: 0x24, 0x3c: 0x34,
	0x40: 0x10, 0x60: 0x10, 0x64: 0x14,
}
TEXTURED = {0x24, 0x2c, 0x34, 0x3c, 0x64}



# The GTE projection distance in a battle: the camera director's gte_h (SetGeomScreen at 0x800348a8, 384 for the battle
# cameras). The real floor packets (HIRO 92 / 92, FRIE
# 224 / 224 tiles) and HIRO's screen cells are projected at 384. Override with EMU_GTE_H for a camera of another H.
GTE_H = int(os.environ.get('EMU_GTE_H', '384'))

class Mem:
	"""Sparse byte memory over loaded images; unmapped reads = 0."""

	def __init__(self):
		self.b = {}

	def load_image(self, base: int, data: bytes):
		for i, byte in enumerate(data):
			self.b[(base + i) & 0xffffffff] = byte

	def rb(self, a):
		return self.b.get(a & 0xffffffff, 0)

	def wb(self, a, v):
		self.b[a & 0xffffffff] = v & 0xff

	def r(self, a, n):
		return sum(self.rb(a + i) << (8 * i) for i in range(n))

	def w(self, a, v, n):
		for i in range(n):
			self.wb(a + i, (v >> (8 * i)) & 0xff)


def _s16(v):
	return v - 0x10000 if v & 0x8000 else v


def _s32(v):
	v &= 0xffffffff
	return v - 0x100000000 if v & 0x80000000 else v


def _s8(v):
	return v - 0x100 if v & 0x80 else v


class Cpu:
	"""MIPS I integer interpreter with a tagging GTE stub (no cop0, no lwl/lwr).

	cop2 model: data-reg writes are tracked; on RTPS/RTPT, each swc2 of an SXY
	reg emits a unique tag word (both halfwords in 0x40..0xbf, so the overlay's
	screen-bound culling always passes) and records the world-space vertex that
	was loaded into the corresponding V0/V1/V2 slot. Prims built from those
	"screen" coords then carry recoverable world geometry. SZ reads give 0x800
	(passes the (sz>>2)-0x60 < 0x1000 depth cull); everything else reads 0.
	"""

	def __init__(self, mem: Mem):
		self.m = mem
		self.r = [0] * 32
		self.hi = self.lo = 0
		self.pc = 0
		self.c2 = [0] * 32  # cop2 data regs
		self.pending = [None, None, None]  # V0/V1/V2 snapshot at RTPS/RTPT exec
		self.tags = []  # tag id -> (x, y, z) world vertex

	def _vertex(self, base_reg):
		xy, z = self.c2[base_reg], self.c2[base_reg + 1]
		return (_s16(xy & 0xffff), _s16(xy >> 16), _s16(z & 0xffff))

	def _gte_exec(self, opw):
		fn = opw & 63
		if fn == 0x30:  # RTPT: SXY0/1/2 <- V0/V1/V2
			self.pending = [self._vertex(0), self._vertex(2), self._vertex(4)]
		elif fn == 0x01:  # RTPS: SXY2 <- V0 (SXY0/1 shift down the FIFO)
			self.pending = [self.pending[1], self.pending[2], self._vertex(0)]

	def _c2_write(self, reg, v):
		self.c2[reg] = v

	def _ctc2(self, reg, v):
		pass

	def _cfc2(self, reg):
		return 0

	def _sxy_tag(self, reg):
		v = self.pending[reg - 12]
		if v is None:
			return 0x00800080
		tid = len(self.tags)
		self.tags.append(v)
		return (0x40 + (tid & 0x7f)) | ((0x40 + ((tid >> 7) & 0x7f)) << 16)

	def _c2_read(self, reg):
		if reg in (12, 13, 14):
			return self._sxy_tag(reg)
		if reg in (17, 18, 19):  # SZ1..3
			return 0x800
		if reg == 8:  # IR0 (fog factor)
			return 0x80
		if reg == 24:  # MAC0 (NCLIP result): keep faces front-facing
			return 1
		return self.c2[reg]

	def exec_one(self, pc):
		"""Execute the instruction at pc; return branch target or None."""
		m, r = self.m, self.r
		w = m.r(pc, 4)
		op = w >> 26
		rs, rt, rd = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
		sh, fn = (w >> 6) & 31, w & 63
		imm, simm = w & 0xffff, _s16(w & 0xffff)
		br = None
		if op == 0:
			if fn == 0x00: r[rd] = (r[rt] << sh) & 0xffffffff
			elif fn == 0x02: r[rd] = r[rt] >> sh
			elif fn == 0x03: r[rd] = (_s32(r[rt]) >> sh) & 0xffffffff
			elif fn == 0x04: r[rd] = (r[rt] << (r[rs] & 31)) & 0xffffffff
			elif fn == 0x06: r[rd] = r[rt] >> (r[rs] & 31)
			elif fn == 0x07: r[rd] = (_s32(r[rt]) >> (r[rs] & 31)) & 0xffffffff
			elif fn == 0x08: br = r[rs]
			elif fn == 0x09: r[rd] = pc + 8; br = r[rs]
			elif fn == 0x10: r[rd] = self.hi
			elif fn == 0x11: self.hi = r[rs]
			elif fn == 0x12: r[rd] = self.lo
			elif fn == 0x13: self.lo = r[rs]
			elif fn in (0x18, 0x19):
				a, b = (r[rs], r[rt]) if fn == 0x19 else (_s32(r[rs]), _s32(r[rt]))
				p = a * b
				self.lo, self.hi = p & 0xffffffff, (p >> 32) & 0xffffffff
			elif fn == 0x1a:
				a, b = _s32(r[rs]), _s32(r[rt])
				if b:
					q = abs(a) // abs(b)
					if (a < 0) != (b < 0):
						q = -q
					self.lo, self.hi = q & 0xffffffff, (a - q * b) & 0xffffffff
			elif fn == 0x1b:
				if r[rt]:
					self.lo, self.hi = r[rs] // r[rt], r[rs] % r[rt]
			elif fn in (0x20, 0x21): r[rd] = (r[rs] + r[rt]) & 0xffffffff
			elif fn in (0x22, 0x23): r[rd] = (r[rs] - r[rt]) & 0xffffffff
			elif fn == 0x24: r[rd] = r[rs] & r[rt]
			elif fn == 0x25: r[rd] = r[rs] | r[rt]
			elif fn == 0x26: r[rd] = r[rs] ^ r[rt]
			elif fn == 0x27: r[rd] = ~(r[rs] | r[rt]) & 0xffffffff
			elif fn == 0x2a: r[rd] = 1 if _s32(r[rs]) < _s32(r[rt]) else 0
			elif fn == 0x2b: r[rd] = 1 if r[rs] < r[rt] else 0
			else: raise NotImplementedError(f"special fn {fn:#x} @ {pc:#x}")
		elif op == 1:  # bltz(al)/bgez(al)
			cond = _s32(r[rs]) < 0 if (rt & 1) == 0 else _s32(r[rs]) >= 0
			if rt & 16:
				r[31] = pc + 8
			if cond:
				br = pc + 4 + (simm << 2)
		elif op == 2: br = (pc & 0xf0000000) | ((w & 0x3ffffff) << 2)
		elif op == 3:
			r[31] = pc + 8
			br = (pc & 0xf0000000) | ((w & 0x3ffffff) << 2)
		elif op == 4: br = pc + 4 + (simm << 2) if r[rs] == r[rt] else None
		elif op == 5: br = pc + 4 + (simm << 2) if r[rs] != r[rt] else None
		elif op == 6: br = pc + 4 + (simm << 2) if _s32(r[rs]) <= 0 else None
		elif op == 7: br = pc + 4 + (simm << 2) if _s32(r[rs]) > 0 else None
		elif op in (8, 9): r[rt] = (r[rs] + simm) & 0xffffffff
		elif op == 0x0a: r[rt] = 1 if _s32(r[rs]) < simm else 0
		elif op == 0x0b: r[rt] = 1 if r[rs] < (simm & 0xffffffff) else 0
		elif op == 0x0c: r[rt] = r[rs] & imm
		elif op == 0x0d: r[rt] = r[rs] | imm
		elif op == 0x0e: r[rt] = r[rs] ^ imm
		elif op == 0x0f: r[rt] = (imm << 16) & 0xffffffff
		elif op == 0x20: r[rt] = _s8(m.rb(r[rs] + simm)) & 0xffffffff
		elif op == 0x21: r[rt] = _s16(m.r(r[rs] + simm, 2)) & 0xffffffff
		elif op == 0x23: r[rt] = m.r(r[rs] + simm, 4)
		elif op == 0x24: r[rt] = m.rb(r[rs] + simm)
		elif op == 0x25: r[rt] = m.r(r[rs] + simm, 2)
		elif op == 0x28: m.wb(r[rs] + simm, r[rt])
		elif op == 0x29: m.w(r[rs] + simm, r[rt], 2)
		elif op == 0x2b: m.w(r[rs] + simm, r[rt], 4)
		elif op == 0x22:  # lwl (little-endian)
			a = (r[rs] + simm) & 0xffffffff
			n = a & 3
			w0 = m.r(a & ~3, 4)
			r[rt] = (r[rt] & (0xffffffff >> (8 * (n + 1)) if n < 3 else 0)
				) | ((w0 << (8 * (3 - n))) & 0xffffffff)
		elif op == 0x26:  # lwr
			a = (r[rs] + simm) & 0xffffffff
			n = a & 3
			w0 = m.r(a & ~3, 4)
			keep = (0xffffffff << (8 * (4 - n))) & 0xffffffff if n else 0
			r[rt] = (r[rt] & keep) | (w0 >> (8 * n))
		elif op == 0x2a:  # swl
			a = (r[rs] + simm) & 0xffffffff
			n = a & 3
			b = a & ~3
			w0 = m.r(b, 4)
			keep = (0xffffffff << (8 * (n + 1))) & 0xffffffff if n < 3 else 0
			m.w(b, (w0 & keep) | (r[rt] >> (8 * (3 - n))), 4)
		elif op == 0x2e:  # swr
			a = (r[rs] + simm) & 0xffffffff
			n = a & 3
			b = a & ~3
			w0 = m.r(b, 4)
			keep = 0xffffffff >> (8 * (4 - n)) if n else 0
			m.w(b, (w0 & keep) | ((r[rt] << (8 * n)) & 0xffffffff), 4)
		elif op == 0x12:  # cop2
			sub = (w >> 21) & 31
			if sub == 0x00: r[rt] = self._c2_read(rd)  # mfc2
			elif sub == 0x02: r[rt] = self._cfc2(rd)  # cfc2
			elif sub == 0x04: self._c2_write(rd, r[rt])  # mtc2
			elif sub == 0x06: self._ctc2(rd, r[rt])  # ctc2
			else: self._gte_exec(w & 0x1ffffff)  # GTE command
		elif op == 0x32: self._c2_write(rt, m.r(r[rs] + simm, 4))  # lwc2
		elif op == 0x3a: m.w(r[rs] + simm, self._c2_read(rt), 4)  # swc2
		else:
			raise NotImplementedError(f"op {op:#x} @ {pc:#x} word {w:#010x}")
		r[0] = 0
		return br

	def step(self):
		br = self.exec_one(self.pc)
		if br is None:
			self.pc += 4
		else:
			self.exec_one(self.pc + 4)  # delay slot (never a branch in this code)
			self.r[0] = 0
			self.pc = br & 0xffffffff


def _clamp(v, lo, hi):
	return lo if v < lo else hi if v > hi else v


class RealCpu(Cpu):
	"""Cpu with a real GTE geometry core (RTPS/RTPT/MVMVA/NCLIP/AVSZ/SQR/OP;
	lighting ops are no-ops — only screen XY/SZ results matter here). Control
	regs are set natively by the EXE's libgs helpers (ctc2); screen constants
	(H/OFX/OFY/ZSF) are pre-seeded from the EXE init at 0x8004a58c."""

	def __init__(self, mem: Mem):
		super().__init__(mem)
		self.cc = [0] * 32  # control regs
		self.sxy_depth = {}  # packed SXY word -> view-space z at RTPS time
		self._ctc2(24, (256 << 16) & 0xffffffff)  # OFX (SetGeomOffset @0x80034a6c)
		self._ctc2(25, (128 << 16) & 0xffffffff)  # OFY
		self._ctc2(26, GTE_H)    # H: the battle's SetGeomScreen(gte_h) (0x800348a8); see GTE_H
		self._ctc2(27, -4194 & 0xffffffff)  # DQA (init @0x8004a5b0)
		self._ctc2(28, 0x01400000)          # DQB
		self._ctc2(29, 0x155)    # ZSF3
		self._ctc2(30, 0x100)    # ZSF4

	def _ctc2(self, reg, v):
		self.cc[reg] = v & 0xffffffff

	def _cfc2(self, reg):
		return self.cc[reg]

	def _c2_write(self, reg, v):
		v &= 0xffffffff
		if reg == 15:  # SXYP: push fifo
			self.c2[12], self.c2[13] = self.c2[13], self.c2[14]
			self.c2[14] = v
		elif reg == 30:  # LZCS -> LZCR = leading zeros (or ones if negative)
			self.c2[30] = v
			bits = v if not v & 0x80000000 else (~v & 0xffffffff)
			self.c2[31] = 32 - bits.bit_length()
		else:
			self.c2[reg] = v

	def _c2_read(self, reg):
		if reg == 15:
			return self.c2[14]
		return self.c2[reg]

	def _rmat(self, base):
		"""3x3 s16 matrix packed in control regs base..base+4."""
		c = self.cc
		w = [c[base + i] for i in range(5)]
		h = lambda x, hi: _s16((x >> 16) if hi else (x & 0xffff))
		return [[h(w[0], 0), h(w[0], 1), h(w[1], 0)],
			[h(w[1], 1), h(w[2], 0), h(w[2], 1)],
			[h(w[3], 0), h(w[3], 1), h(w[4], 0)]]

	def _vec(self, k):  # V0/V1/V2 from data regs
		return list(self._vertex(k * 2))

	def _ir(self):
		return [_s16(self.c2[9] & 0xffff), _s16(self.c2[10] & 0xffff),
			_s16(self.c2[11] & 0xffff)]

	def _set_mac_ir(self, mac, lm):
		for i in range(3):
			self.c2[25 + i] = mac[i] & 0xffffffff
			self.c2[9 + i] = _clamp(mac[i], 0 if lm else -0x8000, 0x7fff) & 0xffffffff

	def _rtps(self, vx):
		c = self.cc
		R = self._rmat(0)
		tr = [_s32(c[5]), _s32(c[6]), _s32(c[7])]
		mac = [(tr[i] * 0x1000 + sum(R[i][j] * vx[j] for j in range(3))) >> 12
			for i in range(3)]
		self._set_mac_ir(mac, 0)
		sz3 = _clamp(mac[2], 0, 0xffff)
		self.c2[16], self.c2[17], self.c2[18] = self.c2[17], self.c2[18], self.c2[19]
		self.c2[19] = sz3
		h = c[26] & 0xffff
		div = ((h * 0x20000 // sz3) + 1) // 2 if sz3 > h // 2 else 0x1ffff
		div = min(div, 0x1ffff)
		ir = self._ir()
		sx = _clamp((_s32(c[24]) + ir[0] * div) >> 16, -0x400, 0x3ff)
		sy = _clamp((_s32(c[25]) + ir[1] * div) >> 16, -0x400, 0x3ff)
		packed = (sx & 0xffff) | ((sy & 0xffff) << 16)
		self.sxy_depth[packed] = mac[2]  # true view z, for world re-anchoring
		self._c2_write(15, packed)
		mac0 = div * _s16(c[27] & 0xffff) + _s32(c[28])
		self.c2[24] = mac0 & 0xffffffff
		self.c2[8] = _clamp(mac0 >> 12, 0, 0x1000)

	def _gte_exec(self, opw):
		fn = opw & 63
		sf = (opw >> 19) & 1
		lm = (opw >> 10) & 1
		if fn == 0x01:
			self._rtps(self._vec(0))
		elif fn == 0x30:
			for k in range(3):
				self._rtps(self._vec(k))
		elif fn == 0x12:  # MVMVA
			mx, vsel, cv = (opw >> 17) & 3, (opw >> 15) & 3, (opw >> 13) & 3
			M = self._rmat((0, 8, 16, 0)[mx])
			v = self._ir() if vsel == 3 else self._vec(vsel)
			t = ([_s32(self.cc[i]) for i in (5, 6, 7)] if cv == 0 else
				[_s32(self.cc[i]) for i in (13, 14, 15)] if cv == 1 else [0, 0, 0])
			mac = [(t[i] * 0x1000 + sum(M[i][j] * v[j] for j in range(3)))
				>> (12 * sf) for i in range(3)]
			self._set_mac_ir(mac, lm)
		elif fn == 0x06:  # NCLIP
			xy = [(_s16(self.c2[12 + i] & 0xffff), _s16(self.c2[12 + i] >> 16))
				for i in range(3)]
			m0 = (xy[0][0] * xy[1][1] + xy[1][0] * xy[2][1] + xy[2][0] * xy[0][1]
				- xy[0][0] * xy[2][1] - xy[1][0] * xy[0][1] - xy[2][0] * xy[1][1])
			self.c2[24] = m0 & 0xffffffff
		elif fn in (0x2d, 0x2e):  # AVSZ3/4
			zsf = _s16(self.cc[29 if fn == 0x2d else 30] & 0xffff)
			szs = self.c2[17] + self.c2[18] + self.c2[19]
			if fn == 0x2e:
				szs += self.c2[16]
			mac0 = zsf * szs
			self.c2[24] = mac0 & 0xffffffff
			self.c2[7] = _clamp(mac0 >> 12, 0, 0xffff)
		elif fn == 0x28:  # SQR
			ir = self._ir()
			self._set_mac_ir([(x * x) >> (12 * sf) for x in ir], 1)
		elif fn in (0x3d, 0x3e):  # GPF / GPL: MAC = [GPL: MAC<<sf12 +] IR0*IR
			ir0 = _s16(self.c2[8] & 0xffff)
			ir = self._ir()
			base = ([_s32(self.c2[25 + i]) << (12 * sf) for i in range(3)]
				if fn == 0x3e else [0, 0, 0])
			mac = [(base[i] + ir0 * ir[i]) >> (12 * sf) for i in range(3)]
			self._set_mac_ir(mac, lm)
		elif fn == 0x0c:  # OP (cross with R diag)
			R = self._rmat(0)
			d = [R[0][0], R[1][1], R[2][2]]
			ir = self._ir()
			mac = [(d[1] * ir[2] - d[2] * ir[1]) >> (12 * sf),
				(d[2] * ir[0] - d[0] * ir[2]) >> (12 * sf),
				(d[0] * ir[1] - d[1] * ir[0]) >> (12 * sf)]
			self._set_mac_ir(mac, lm)
		# lighting/interp ops (NCx, DPCx, INTPL, GPF/GPL): no-op — RGB-only


@dataclass
class FloorGrid:
	rows: int
	cols: int
	tiles: list  # rows x cols dicts {code,u,v,clut,tpage,ot}
	prims: list  # the raw prim run (both buffers)
	fault: str | None = None


def _run(cpu: Cpu, overlay_len: int, max_ins=20_000_000):
	mem = cpu.m
	cpu.r[29] = STACK_TOP
	cpu.r[31] = RETURN_SENTINEL
	ovl_end = OVL_BASE + overlay_len
	n = 0
	try:
		while cpu.pc != RETURN_SENTINEL:
			if cpu.pc in SETPOLY:  # libgpu prim init: len@+3, code@+7
				ln, code = SETPOLY[cpu.pc]
				mem.wb(cpu.r[4] + 3, ln)
				mem.wb(cpu.r[4] + 7, code)
				cpu.pc = cpu.r[31]
				continue
			if EXE_BASE <= cpu.pc < OVL_BASE:  # other EXE helper: stub, v0=0
				cpu.r[2] = 0
				cpu.pc = cpu.r[31]
				continue
			if not OVL_BASE <= cpu.pc < ovl_end:  # null/garbage fn ptr (BSS): stop
				return f"pc left overlay: {cpu.pc:#x}"
			cpu.step()
			n += 1
			if n > max_ins:
				return "instruction budget exceeded"
	except NotImplementedError as e:
		return str(e)
	return None


def run_setup(exe: bytes, overlay: bytes, stage_id: int):
	mem = Mem()
	mem.load_image(EXE_BASE, exe[EXE_FILE_OFF:])
	mem.load_image(OVL_BASE, overlay)
	desc = mem.r(DESC_TBL + stage_id * 4, 4)
	for k in range(16):  # sentinel TIM descriptors: clut = 0x100+k, tpage = k
		mem.w(desc + 0x30 * k + 0x14, 0x100 + k, 2)
		mem.w(desc + 0x30 * k + 0x16, k, 2)
	cpu = Cpu(mem)
	cpu.pc = mem.r(SETUP_TBL + stage_id * 4, 4)
	cpu.r[4] = BUF_ADDR
	fault = _run(cpu, len(overlay))
	return mem, cpu, fault


def run_frame(mem: Mem, cpu: Cpu, overlay_len: int, stage_id: int):
	"""Run the per-frame fn once on the setup state; vertex tags land in prims."""
	cpu.pc = mem.r(FRAME_TBL + stage_id * 4, 4)
	cpu.r[4] = mem.r(0x80097a2c, 4)  # a0 = stage struct ptr (0 in the bare image)
	return _run(cpu, overlay_len)


def dfs_tim_descriptors(dfs: bytes):
	"""Real {clut row0, tpage} per TIM in DFS order, as the engine's loader
	writes them into the stage's descriptor array."""
	descs = []
	n = struct.unpack_from("<I", dfs, 4)[0]
	for i in range(n):
		eo = struct.unpack_from("<I", dfs, 8 + 8 * i)[0]
		if dfs[eo:eo + 4] != b"\x10\x00\x00\x00":
			continue
		flags = struct.unpack_from("<I", dfs, eo + 4)[0]
		o = eo + 8
		clut = 0
		if flags & 8:
			cl, cx, cy = struct.unpack_from("<IHH", dfs, o)
			clut = (cy << 6) | (cx >> 4)
			o += cl
		_, px, py = struct.unpack_from("<IHH", dfs, o)
		descs.append((clut, (px // 64) | ((py // 256) << 4)))
	return descs


FRAME_CTR = 0x80077534  # global frame counter (drives the overlays' oscillators)


def run_sky(ram: bytes, overlay: bytes, stage_id: int, descs=None, max_ins=40_000_000,
		warmup=0):
	"""Setup + frame pass on the battle-RAM image with a real GTE: EXE helpers
	run natively, so sky prims get true screen XY (at the RAM camera pose).
	The overlay BSS is zeroed and rebuilt by running the stage's own setup fn,
	and its descriptor array is prefilled from `descs` (dfs_tim_descriptors),
	so this works for any stage on the (FRIE) battle RAM. Returns
	(mem, prim_addrs, fault); prim addrs are logged at SetPoly* time."""
	mem = Mem()
	mem.load_image(0x80000000, ram)
	mem.load_image(OVL_BASE, overlay)
	for a in range(OVL_BASE + len(overlay), 0x801ea000):  # overlay BSS
		mem.wb(a, 0)
	if descs:
		desc = mem.r(DESC_TBL + stage_id * 4, 4)
		for k, (clut, tpage) in enumerate(descs):
			mem.w(desc + 0x30 * k + 0x14, clut, 2)
			mem.w(desc + 0x30 * k + 0x16, tpage, 2)
	mem.wb(mem.r(0x80097a2c, 4), stage_id)  # stage struct id byte
	cpu = RealCpu(mem)
	addrs = []
	fault = None
	learned_breaks = {}  # sampled stuck pc -> jump target, reused across passes

	ovl_end = OVL_BASE + len(overlay)
	# EXE ranges the frame pass may run natively: pure math/GTE helpers
	# (normalize+sqrt, libgs matrix/RotTransPers*, atan2, RotMatrix). Anything
	# else engine-side is stubbed v0=0 — same regime that the floor pass proved.
	MATH_RANGES = ((0x8001dfac, 0x8001e0c0), (0x8004a700, 0x8004a900),
		(0x8004b140, 0x8004b800), (0x8004bbb0, 0x8004bd00),
		(0x8004c5b0, 0x8004c740))

	def _run_pass(entry, a0, native):
		# setup runs with the (proven) stub-all-EXE regime to build the overlay
		# BSS state; the frame pass runs EXE helpers natively for real GTE math.
		cpu.pc = entry
		cpu.r[4] = a0
		cpu.r[29] = STACK_TOP
		cpu.r[31] = RETURN_SENTINEL
		n = 0
		visits = {}
		lb_hits = {}
		try:
			while cpu.pc != RETURN_SENTINEL:
				if cpu.pc in SETPOLY:
					ln, code = SETPOLY[cpu.pc]
					addrs.append((cpu.r[4], code))
					mem.wb(cpu.r[4] + 3, ln)
					mem.wb(cpu.r[4] + 7, code)
					cpu.pc = cpu.r[31]
					continue
				if EXE_BASE <= cpu.pc < OVL_BASE:
					if not (native and any(lo <= cpu.pc < hi for lo, hi in MATH_RANGES)):
						cpu.r[2] = 0
						cpu.pc = cpu.r[31]
						continue
				elif not OVL_BASE <= cpu.pc < ovl_end:
					return f"pc left overlay: {cpu.pc:#x}"
				cpu.step()
				n += 1
				if learned_breaks and cpu.pc in learned_breaks:
					# a loop this run already proved stuck: allow a generous number
					# of legit iterations, then jump without re-paying the sampling
					# delay (KITY's billboard loop costs ~26M instructions otherwise)
					h = lb_hits.get(cpu.pc, 0) + 1
					lb_hits[cpu.pc] = h
					if h > 4096:
						cpu.pc = learned_breaks[cpu.pc]
						lb_hits[cpu.pc] = 0
						continue
				if n & 0xfff == 0 and OVL_BASE <= cpu.pc < ovl_end:
					# spin breaker: a state-machine loop whose exit depends on
					# loader-filled engine state never advances — jump past the
					# loop's highest pc so the rest still draws. Only overlay pcs
					# are sampled: a stubbed-EXE jal target (e.g. KITY's per-sprite
					# 0x80036030 calls) would otherwise soak up the samples and its
					# breaks would clear the counts before the loop pcs mature.
					v = visits.get(cpu.pc, 0) + 1
					visits[cpu.pc] = v
					if v > 64:
						top = max(p for p in visits if abs(p - cpu.pc) < 0x200)
						learned_breaks[cpu.pc] = top + 8
						visits.clear()
						cpu.pc = top + 8
						continue
				if n > max_ins:
					return "instruction budget exceeded"
		except NotImplementedError as e:
			return str(e)
		return None

	fault = _run_pass(mem.r(SETUP_TBL + stage_id * 4, 4), BUF_ADDR, False)
	addrs.clear()  # only the frame pass' prims carry meaningful XY
	if not fault or fault.startswith("pc left overlay"):
		frame_fn, a0 = mem.r(FRAME_TBL + stage_id * 4, 4), mem.r(0x80097a2c, 4)
		# Optional warmup: setup zeroes per-frame smoothers in overlay BSS
		# (e.g. FRIE's weather phase @+0x4b88, `cur += (target-cur)>>3` toward
		# a sine of the global frame counter). Replaying the last `warmup`
		# frames with the counter stepped to its live value converges them as
		# the live engine did. Off by default: on the canonical battle RAM all
		# such smoothers are inactive (FRIE weather mode 0), and the sky pass
		# is bit-exact without it.
		ctr = mem.r(FRAME_CTR, 4)
		for w in range(warmup, 0, -1):
			mem.w(FRAME_CTR, (ctr - w) & 0xffffffff, 4)
			f = _run_pass(frame_fn, a0, True)
			if f and not f.startswith("pc left overlay"):
				break
			addrs.clear()
		mem.w(FRAME_CTR, ctr, 4)
		fault = _run_pass(frame_fn, a0, True)
	return mem, addrs, fault, cpu


CAM_MTX = 0x80061440  # camera matrix block the overlays b150/b1e0 for the sky
OFX, OFY = 256, 128


def run_sky_pano(ram: bytes, overlay: bytes, stage_id: int, descs=None, steps=8):
	"""Capture the full sky panorama: run the frame pass at `steps` camera yaws
	(patching the RAM camera matrix), un-project every sky prim corner through
	the inverse camera, and return deduped strips as
	{key: (tim_clut_tpage, uv corners, [world dirs])}. World dirs are unit rays
	from the camera; the caller scales them onto a cylinder."""
	import math
	base = struct.unpack_from("<9h", ram, CAM_MTX & 0x1fffff)
	tr = struct.unpack_from("<3i", ram, (CAM_MTX & 0x1fffff) + 0x14)
	R0 = [base[0:3], base[3:6], base[6:9]]
	# camera world position C = -R^T*TR / 4096
	C = [-sum(R0[r][c] * tr[r] for r in range(3)) / 4096.0 for c in range(3)]

	def _snap(th):
		"""One frame pass at camera yaw th: (Rk, az_fwd, quads)."""
		cs, sn = math.cos(th), math.sin(th)
		Ry = [[cs, 0, sn], [0, 1, 0], [-sn, 0, cs]]
		Rk = [[sum(R0[r][i] * Ry[i][c] for i in range(3)) for c in range(3)]
			for r in range(3)]
		patched = bytearray(ram)
		off = CAM_MTX & 0x1fffff
		for r in range(3):
			for c in range(3):
				struct.pack_into("<h", patched, off + (r * 3 + c) * 2,
					_clamp(int(round(Rk[r][c])), -0x8000, 0x7fff))
		struct.pack_into("<3i", patched, off + 0x14, *(
			int(round(-sum(Rk[r][c] * C[c] for c in range(3)) / 4096.0))
			for r in range(3)))
		mem, addrs, fault, cpu = run_sky(bytes(patched), overlay, stage_id, descs)
		if fault:
			return None, None, fault
		quads = []
		for a, code in addrs:
			if code & 0xfc != 0x2c:
				continue
			uv = tuple(mem.rb(a + o) for o in (0xc, 0xd, 0x14, 0x15, 0x1c, 0x1d, 0x24, 0x25))
			clut, tpage = mem.r(a + 0xe, 2), mem.r(a + 0x16, 2)
			xy = []
			for o in (8, 0x10, 0x18, 0x20):
				w = mem.r(a + o, 4)
				xy.append((_s16(w & 0xffff), _s16(w >> 16)))
			quads.append((clut, tpage, uv, xy))
		az_fwd = math.atan2(Rk[2][0], Rk[2][2])  # world azimuth of view forward
		return Rk, az_fwd, quads

	# Band-scroll probe: stages like SYOW compose the backdrop as a screen-space
	# band with CONSTANT uv windows scrolled horizontally by yaw (px rate != the
	# perspective rate, so matrix un-projection misplaces it). Two nearby yaws:
	# if every (clut,uv)-matched quad shifts by the same nonzero dx, the band
	# azimuth is az_fwd + (sx-OFX)/S with S = -dx/d(az_fwd) — yaw-invariant, so
	# duplicates from different yaws coincide. uv-scrolled panoramas (FRIE, ROBO,
	# HAM, KITY) never match constant uv across yaws and keep the matrix model.
	dth = math.pi / 16
	Ra, aza, qa = _snap(0.0)
	if Ra is None:
		return {}, qa  # qa = the fault string
	Rb, azb, qb = _snap(dth)
	band_S = None
	if Rb is not None:
		ka = {(c, u): xy for c, t, u, xy in qa}
		kb = {(c, u): xy for c, t, u, xy in qb}
		dupa = {k for k in ka if sum(1 for c, t, u, _ in qa if (c, u) == k) > 1}
		dxs = {kb[k][0][0] - ka[k][0][0] for k in ka
			if k in kb and k not in dupa}
		daz = (azb - aza + math.pi) % (2 * math.pi) - math.pi
		if len(dxs) == 1 and abs(daz) > 1e-6:
			dx = dxs.pop()
			if dx:
				band_S = -dx / daz

	strips = {}
	for k in range(steps):
		th = 2 * math.pi * k / steps
		Rk, az_fwd, quads = (Ra, aza, qa) if k == 0 else _snap(th)
		if Rk is None:
			return {}, quads  # fault string
		for clut, tpage, uv, xy in quads:
			dirs = []
			for sx, sy in xy:
				dv = [(sx - OFX) / GTE_H, (sy - OFY) / GTE_H, 1.0]  # view-space ray
				dw = [sum(Rk[r][c] * dv[r] for r in range(3)) / 4096.0
					for c in range(3)]  # R^T * dv
				if band_S is not None:
					# band model: horizontal placement from the band azimuth,
					# vertical from the un-projected ray's elevation
					az = az_fwd + (sx - OFX) / band_S
					dh = math.hypot(dw[0], dw[2])
					dw = [dh * math.sin(az), dw[1], dh * math.cos(az)]
				n = math.sqrt(sum(x * x for x in dw)) or 1.0
				dirs.append(tuple(x / n for x in dw))
			# dedupe on uv window + quantized center direction
			cx = tuple(round(sum(d[i] for d in dirs) / 4 * 8) for i in range(3))
			strips.setdefault((uv, clut, tpage, cx), (clut, tpage, uv, dirs))
	return {"cam": C, "strips": list(strips.values()), "band_S": band_S}, None


def _detag(w, tags):
	lo, hi = w & 0xffff, (w >> 16) & 0xffff
	if 0x40 <= lo < 0xc0 and 0x40 <= hi < 0xc0:
		tid = (lo - 0x40) | ((hi - 0x40) << 7)
		if tid < len(tags):
			return tags[tid]
	return None


def read_prims(mem: Mem, base=BUF_ADDR) -> list:
	"""Walk consecutive GPU packets at base (tagged by the SetPoly stubs)."""
	prims = []
	p = base
	while True:
		code = mem.rb(p + 7) & 0xfc
		size = PRIM_BYTES.get(code)
		if size is None or mem.rb(p + 3) * 4 + 4 != size:
			break
		prim = {"addr": p, "code": mem.rb(p + 7), "size": size}
		if code in (0x2c, 0x3c):  # FT4/GT4: uv0/clut, uv1/tpage; FT4 spare @+0x1e
			uvo = 0x0c if code == 0x2c else 0x10
			prim.update(u=mem.rb(p + uvo), v=mem.rb(p + uvo + 1),
				clut=mem.r(p + uvo + 2, 2),
				tpage=mem.r(p + (0x16 if code == 0x2c else 0x1c), 2))
			if code == 0x2c:
				prim["ot"] = mem.r(p + 0x1e, 2)
		elif code in (0x24, 0x34):  # FT3/GT3
			uvo = 0x0c if code == 0x24 else 0x10
			prim.update(u=mem.rb(p + uvo), v=mem.rb(p + uvo + 1),
				clut=mem.r(p + uvo + 2, 2),
				tpage=mem.r(p + (0x14 if code == 0x24 else 0x1a), 2))
		prims.append(prim)
		p += size
	return prims


def read_grid(mem: Mem, fault=None, base=BUF_ADDR, tags=None) -> FloorGrid:
	prims = read_prims(mem, base)
	if tags:  # decode world-space quad corners from the frame pass's vertex tags
		for pr in prims:
			if pr["code"] & 0xfc != 0x2c:
				continue
			ws = [_detag(mem.r(pr["addr"] + o, 4), tags) for o in (8, 0x10, 0x18, 0x20)]
			if all(w is not None for w in ws):
				pr["world"] = ws
	n = len(prims)
	side = int(round((n / 2) ** 0.5)) if n else 0
	square = (side and 2 * side * side == n
		and all(pr["code"] & 0xfc == 0x2c for pr in prims))
	if square:  # double-buffered square FT4 grid: keep buffer 0
		rows = [prims[r * side:(r + 1) * side] for r in range(side)]
		return FloorGrid(side, side, rows, prims, fault)
	return FloorGrid(0, n, [], prims, fault)


def emulate_floor(exe: bytes, overlay: bytes, stage_id: int) -> FloorGrid:
	mem, cpu, fault = run_setup(exe, overlay, stage_id)
	f2 = run_frame(mem, cpu, len(overlay), stage_id)
	return read_grid(mem, fault or f2, tags=cpu.tags)


def overlay_from_dfs(dfs: bytes) -> bytes:
	off, size = struct.unpack_from("<II", dfs, 8)
	assert dfs[off:off + 4] == b"DBI_", "entry0 is not a DBI_ overlay"
	return dfs[off + 0x10:off + size]


STAGE_IDS = {
	"HEAT": 0, "STRI": 1, "FRIE": 2, "HAM": 3, "KERY": 4, "SYOW": 5,
	"PINK": 6, "KITY": 7, "HIRO": 8, "GAS": 9, "KAPO": 10, "ROBO": 11,
}


def main():
	dfs_path, stage_id = sys.argv[1], int(sys.argv[2])
	exe = open(sys.argv[3] if len(sys.argv) > 3 else
		"proprietary/disc/pal/SCES_013.13", "rb").read()
	grid = emulate_floor(exe, overlay_from_dfs(open(dfs_path, "rb").read()), stage_id)
	from collections import Counter
	kinds = Counter(f"{pr['code'] & 0xfc:#x}" for pr in grid.prims)
	print(f"grid {grid.rows}x{grid.cols}, prims {dict(kinds)}"
		+ (f"  FAULT: {grid.fault}" if grid.fault else ""))
	for row in grid.tiles:
		print("".join(f"{t['u'] // 64 + (t['v'] // 64) * 4:x}" for t in row))
	if grid.rows:
		t0 = grid.tiles[0][0]
		print("clut", t0["clut"], "tpage(TIM idx)", t0["tpage"])


if __name__ == "__main__":
	main()
