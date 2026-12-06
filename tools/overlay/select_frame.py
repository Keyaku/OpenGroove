#!/usr/bin/env python3
"""One whole frame of the 1P select: runs SELECT.DBI's per-frame function `0x8009d314` on a RAM dump of the real game
(tools/trace/select_intro_probe.lua PROBE_DUMPS=...) and prints the packets it builds, in creation order (the ordering
table is LIFO: draw them reversed), with the select's state words before and after.  EXE calls are stubbed (rand() = 0, no
sound, no pad), so the frame is the one that follows the dump with no input.  Structure only: positions, no art.

usage: select_frame.py [--ovl SELECT2P --entry 0x8009d298] <ram.bin> [...]      (from the repo root)

--ovl / --entry run another overlay's frame (SELECT2P's mode-16 update is 0x8009d298; tools/trace/select2p_probe.lua dumps it).

Sprites: S x y uv w h clut(x, y) rgb; quads: Q xy0..3 uv0..3 clut rgb; flat quads: F4 xy0..3 rgb; lines: L x0 y0 x1 y1 rgb.  clut (x, y) identifies the
texture (.claude/docs/decomp/overlay_select.md).
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import overlay_draw_emu as O  # noqa: E402
E = O.E

WORDS = [('state', 0x801ca828, 1), ('sub', 0x801ca82a, 2), ('818', 0x801ca818, 2), ('81e', 0x801ca81e, 2), ('822', 0x801ca822, 2),
	('824', 0x801ca824, 2), ('826', 0x801ca826, 2), ('80c', 0x801ca80c, 2), ('80e', 0x801ca80e, 2), ('84c', 0x801ca84c, 2),
	('850', 0x801ca850, 2), ('852', 0x801ca852, 2), ('82c', 0x801ca82c, 2), ('838', 0x801ca838, 2), ('85e', 0x801ca85e, 1),
	('866', 0x801ca866, 1), ('86d', 0x801ca86d, 1)]


WORDS_2P = [('state', 0x800a350e, 1), ('sub', 0x800a350f, 1), ('phase', 0x800a3508, 2), ('cells', 0x800a350a, 2), ('stage', 0x800a3511, 1)]


def words(mem):
	out = []
	for name, a, n in (WORDS_2P if ENTRY != 0x8009d314 else WORDS):
		v = mem.r(a, n) if n == 2 else mem.rb(a)
		if n == 2: v = O.s16(v)
		out.append('%s=%d' % (name, v))
	return ' '.join(out)


def clut(c):
	return '(%d,%d)' % ((c & 63) * 16, c >> 6)


def frame(path):
	ram = open(path, 'rb').read()
	ram += bytes(max(0, 0x200000 - len(ram)))
	mem = E.Mem()
	mem.load_image(0x80000000, ram)
	mem.w(0x80056d9c, 0x800c0000, 4)
	before = words(mem)
	prims, n = O.run(mem, ENTRY)
	print(path)
	print('  before', before)
	print('  after ', words(mem), '(%d instructions)' % n)
	for a, c in prims:
		rgb = (mem.rb(a + 4), mem.rb(a + 5), mem.rb(a + 6))
		if c == 0x64:
			print('  S %d %d uv %d %d wh %d %d clut %s rgb %s' % (O.s16(mem.r(a + 8, 2)), O.s16(mem.r(a + 10, 2)), mem.rb(a + 12), mem.rb(a + 13),
				mem.r(a + 16, 2), mem.r(a + 18, 2), clut(mem.r(a + 14, 2)), rgb))
		elif c == 0x2c:
			xy = [(O.s16(mem.r(a + 8 + 8 * i, 2)), O.s16(mem.r(a + 10 + 8 * i, 2))) for i in range(4)]
			uv = [(mem.rb(a + 12 + 8 * i), mem.rb(a + 13 + 8 * i)) for i in range(4)]
			print('  Q %s uv %s clut %s rgb %s' % (xy, uv, clut(mem.r(a + 14, 2)), rgb))
		elif c == 0x28:
			xy = [(O.s16(mem.r(a + 8 + 4 * i, 2)), O.s16(mem.r(a + 10 + 4 * i, 2))) for i in range(4)]
			print('  F4 %s rgb %s' % (xy, rgb))
		elif c == 0x40:
			print('  L %d %d %d %d rgb %s' % (O.s16(mem.r(a + 8, 2)), O.s16(mem.r(a + 10, 2)), O.s16(mem.r(a + 12, 2)), O.s16(mem.r(a + 14, 2)), rgb))
		else:
			print('  prim %#x' % c)


ENTRY = 0x8009d314


def main(argv):
	global ENTRY
	args, ovl = argv[1:], 'SELECT'
	while args and args[0].startswith('--'):
		if args[0] == '--ovl': ovl = args[1]
		elif args[0] == '--entry': ENTRY = int(args[1], 16)
		args = args[2:]
	O.ovl = open(os.path.join(O.ROOT, 'proprietary/re/overlays/%s.bin' % ovl), 'rb').read()
	for p in args: frame(p)
	return 0


if __name__ == '__main__':
	raise SystemExit(main(sys.argv))
