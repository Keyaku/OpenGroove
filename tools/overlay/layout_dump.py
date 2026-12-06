#!/usr/bin/env python3
"""Run a menu overlay's draw functions on a RAM dump of the real game, PAL or NTSC-U, and print the sprites they build:
the layout as the original draws it, in that edition's own screen coordinates.  Structure only: positions and sizes.

usage: layout_dump.py [--run LO[-HI],...] EDITION OVERLAY RAM.bin FUNC...      (from the repo root)

EDITION is pal or ntsc-u; OVERLAY is SELECT, SELECT2P or ADVER; FUNC are the PAL addresses of the overlay's draw functions
(an NTSC-U run translates them, the libgpu packet setters and the libgte math through the maps tools/editions/exe_map.py writes under
proprietary/re/ntsc/, .claude/docs/engine/REGIONS.md).  The dumps come from tools/trace/select_intro_probe.lua (PROBE_MODE_ADDR /
PROBE_SHIFT for NTSC-U).  Each SPRT: x, y, u, v, w, h, clut; LINE / TILE / polygon packets by their first corner.

EXE calls are stubbed (return 0) except the libgte math and what --run names: PAL function addresses, a range LO-HI of
functions (HI excluded) or one function, run as code.  OVERLAY EXE draws EXE code alone (the HUD: --run
0x80022958-0x80029fb0,0x80035678 EXE EXE ram.bin 0x800230e0).
"""
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
sys.path.insert(0, os.path.join(ROOT, 'tools', 'stage'))
import emu_floor as E  # noqa: E402

MAPS = os.path.join(ROOT, 'proprietary', 're', 'ntsc')
BASES = {'pal': 0x8009cca8, 'ntsc-u': 0x8009cc50}
MATH = ((0x8001dfac, 0x8001e0c0), (0x8004a700, 0x8004a900), (0x8004b140, 0x8004b800), (0x8004bbb0, 0x8004bd00),
	(0x8004c5b0, 0x8004c740))


def fn_map(path):
	m = {}
	for line in open(path):
		if line.startswith('#'):
			continue
		c = line.split('\t')
		if c[0] != '-' and c[1] != '-':
			m[int(c[0], 16)] = int(c[1], 16)
	return m


def fn_sizes(path):
	"""PAL start -> (other start, PAL size, other size)."""
	m = {}
	for line in open(path):
		if line.startswith('#'):
			continue
		c = line.split('\t')
		if c[0] != '-' and c[1] != '-':
			m[int(c[0], 16)] = (int(c[1], 16), int(c[2], 16), int(c[3], 16))
	return m


def run_ranges(spec, ed):
	"""[(lo, hi)] in the edition's addresses."""
	sz = fn_sizes(os.path.join(MAPS, 'map', 'functions.tsv'))
	out = []
	for part in spec.split(','):
		lo, _, hi = part.partition('-')
		lo = int(lo, 16)
		if hi:
			hi = int(hi, 16)
			out.append((lo, hi) if ed == 'pal' else (sz[lo][0], sz[hi][0]))
		else:
			out.append((lo, lo + sz[lo][1]) if ed == 'pal' else (sz[lo][0], sz[lo][0] + sz[lo][2]))
	return out


def s16(v):
	return v - 65536 if v >= 32768 else v


def main(argv):
	if len(argv) < 5:
		print(__doc__.strip(), file=sys.stderr)
		return 2
	runs = []
	if argv[1] == '--run':
		runs, argv = argv[2], argv[:1] + argv[3:]
	ed, ovl, ram_path = argv[1:4]
	funcs = [int(a, 16) for a in argv[4:]]
	runs = run_ranges(runs, ed) if runs else []
	exe = fn_map(os.path.join(MAPS, 'map', 'functions.tsv')) if ed != 'pal' else None
	om = fn_map(os.path.join(MAPS, 'map_' + ovl, 'functions.tsv')) if ed != 'pal' and ovl != 'EXE' else exe
	tr = (lambda a: exe.get(a, a)) if exe else (lambda a: a)
	setpoly = {tr(pc): v for pc, v in E.SETPOLY.items()}
	math = [(tr(lo), tr(hi)) for lo, hi in MATH]
	base = BASES[ed]
	pool = tr(0x80056d9c) if exe else 0x80056d9c
	if exe:   # the packet pointer is data: through the globals map
		for line in open(os.path.join(MAPS, 'map', 'globals.tsv')):
			c = line.split('\t')
			if c[0] == '0x80056d9c':
				pool = int(c[1], 16)
	ram = open(ram_path, 'rb').read()
	ram += bytes(max(0, 0x200000 - len(ram)))
	for f in funcs:
		entry = om.get(f, f) if om else f
		mem = E.Mem()
		mem.load_image(0x80000000, ram)
		mem.w(pool, 0x800c0000, 4)
		cpu = E.RealCpu(mem)
		cpu.pc, cpu.r[29], cpu.r[31] = entry, E.STACK_TOP, E.RETURN_SENTINEL
		prims, n = [], 0
		while cpu.pc != E.RETURN_SENTINEL and n < 3_000_000:
			if cpu.pc in setpoly:
				ln, code = setpoly[cpu.pc]
				prims.append((cpu.r[4], code))
				mem.wb(cpu.r[4] + 3, ln)
				mem.wb(cpu.r[4] + 7, code)
				cpu.pc = cpu.r[31]
				continue
			if 0x80010000 <= cpu.pc < base and not any(lo <= cpu.pc < hi for lo, hi in math + runs):
				cpu.r[2] = 0
				cpu.pc = cpu.r[31]
				continue
			cpu.step()
			n += 1
		print('%s %s %#x (entry %#x): %d packets' % (ed, ovl, f, entry, len(prims)))
		for a, c in prims:
			x, y = s16(mem.r(a + 8, 2)), s16(mem.r(a + 10, 2))
			if c & 0xfc == 0x64:
				print('  SPRT %4d %4d  uv %3d %3d  wh %3d %3d  clut %#06x' % (x, y, mem.rb(a + 12), mem.rb(a + 13),
					mem.r(a + 16, 2), mem.r(a + 18, 2), mem.r(a + 14, 2)))
			elif c & 0xfc == 0x60:
				print('  TILE %4d %4d  wh %3d %3d' % (x, y, mem.r(a + 12, 2), mem.r(a + 14, 2)))
			else:
				print('  prim %#04x %4d %4d' % (c, x, y))
	return 0


if __name__ == '__main__':
	raise SystemExit(main(sys.argv))
