#!/usr/bin/env python3
"""Which of the 1P select's sprites take which animation word: runs SELECT.DBI's per-frame draw functions on a RAM dump of
the idle select (tools/trace/select_intro_probe.lua writes one), once as dumped and once per seeded word, and prints how far
each sprite moved.  Structure only: positions, no art.

usage: select_offsets.py [--2p] <ram.bin>      (from the repo root)

--menu: ADVER.DBI's main menu (a dump from select_intro_probe.lua PROBE_MODE=10): its draw functions 0x8009f1f8 (header),
0x8009f8a4 (the rows), 0x8009eff4 (the noise) and its words (0x801a44c8 / ca the header's origin, 44ce the rows' y, 44d0 / d2
the shake, 44d4 / d6 the sway).
--2p: SELECT2P (the versus select) on a dump from tools/trace/select2p_probe.lua: its draw functions 0x8009f83c (header),
0x800a0178 (the cells), 0x800a0674 (the frames), 0x800a0bd8, 0x800a0f60 and its words (0x800a3488 the header's x, 348c / 3492 /
3494 the group origins, 3498 + 4 c the cells' x, 34d0 / 34d2 the shake, 34ea the sway).

The words: 0x801ca80c / 0e the shake (x, y), 0x801ca840 / 42 / 44 the sway, 0x801ca81c..26 the view origins.  The draw
functions are the ones the intro's last sub-state `0x8009e4a0` calls: 0x800a003c (header), 0x800a4450, 0x800a36a0,
0x800a1dd8 (the name list), 0x800a0864.
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import overlay_draw_emu as O  # noqa: E402
E = O.E

FUNCS = [0x800a003c, 0x800a4450, 0x800a36a0, 0x800a1dd8, 0x800a0864]
WORDS = {'origin_x': (0x801ca818, 9), 'origin_y': (0x801ca81a, -8 + 9), 'w846': (0x801ca846, 17), 'w848': (0x801ca848, 17), 'w84a': (0x801ca84a, 17),
	'w84c': (0x801ca84c, 17), 'w84e': (0x801ca84e, 17), 'w852': (0x801ca852, 17), 'w854': (0x801ca854, 17), 'w856': (0x801ca856, 17), 'shake_x': (0x801ca80c, 100), 'shake_y': (0x801ca80e, 50), 'sway0': (0x801ca840, 7), 'sway1': (0x801ca842, 11),
	'sway2': (0x801ca844, 13), 'list0_x': (0x801ca81c, 3), 'list0_y': (0x801ca81e, 33 + 5), 'list1_x': (0x801ca820, 326 + 3),
	'list1_y': (0x801ca822, 33 + 5), 'centre_x': (0x801ca824, 184 + 3), 'centre_y': (0x801ca826, 33 + 5)}


def sprites(ram, func, seed=None):
	mem = E.Mem()
	mem.load_image(0x80000000, ram)
	if seed: mem.w(seed[0], seed[1] & 0xffff, 2)
	mem.w(0x80056d9c, 0x800c0000, 4)
	prims, _ = O.run(mem, func)
	out = []
	for a, c in prims:
		if c == 0x64:
			out.append((O.s16(mem.r(a + 8, 2)), O.s16(mem.r(a + 10, 2)), mem.r(a + 16, 2), mem.r(a + 18, 2), mem.r(a + 14, 2)))
		elif c == 0x40:
			out.append((O.s16(mem.r(a + 8, 2)), O.s16(mem.r(a + 10, 2)), 'line', O.s16(mem.r(a + 12, 2)), O.s16(mem.r(a + 14, 2))))
		elif c == 0x2c:
			out.append((O.s16(mem.r(a + 8, 2)), O.s16(mem.r(a + 10, 2)), 'quad', tuple((O.s16(mem.r(a + 8 + 8 * i, 2)), O.s16(mem.r(a + 10 + 8 * i, 2))) for i in range(4)),
				tuple((mem.rb(a + 12 + 8 * i), mem.rb(a + 13 + 8 * i)) for i in range(4)), mem.r(a + 14, 2)))
		else:
			out.append((0, 0, 'prim', c))
	return out


FUNCS_2P = [0x8009f83c, 0x800a0178, 0x800a0674, 0x800a0bd8, 0x800a0f60]
WORDS_2P = {'header_x': (0x800a3488, 7), 'w348a': (0x800a348a, 7), 'g348c': (0x800a348c, 22 + 3), 'w348e': (0x800a348e, 7),
	'w3490': (0x800a3490, 7), 'g3492': (0x800a3492, 135 + 3), 'g3494': (0x800a3494, 355 + 3), 'w3496': (0x800a3496, 7),
	'cell0_x': (0x800a3498, 26 + 3), 'cell0_y': (0x800a349a, 7), 'shake_x': (0x800a34d0, 100), 'shake_y': (0x800a34d2, 50),
	'sway': (0x800a34ea, 11)}


FUNCS_MENU = [0x8009f1f8, 0x8009f8a4, 0x8009eff4]
WORDS_MENU = {'hdr_x': (0x801a44c8, 7), 'hdr_y': (0x801a44ca, -8 + 7), 'w44cc': (0x801a44cc, 7), 'rows_y': (0x801a44ce, 208 + 7),
	'shake_x': (0x801a44d0, 100), 'shake_y': (0x801a44d2, 50), 'sway_x': (0x801a44d4, 11), 'sway_y': (0x801a44d6, 13)}


def main(argv):
	global FUNCS, WORDS
	args = argv[1:]
	ovl = 'SELECT'
	if args and args[0] == '--2p':
		ovl, FUNCS, WORDS, args = 'SELECT2P', FUNCS_2P, WORDS_2P, args[1:]
	elif args and args[0] == '--menu':
		ovl, FUNCS, WORDS, args = 'ADVER', FUNCS_MENU, WORDS_MENU, args[1:]
	ram = open(args[0], 'rb').read()
	ram += bytes(max(0, 0x200000 - len(ram)))
	O.ovl = open(os.path.join(O.ROOT, 'proprietary/re/overlays/%s.bin' % ovl), 'rb').read()
	for f in FUNCS:
		base = sprites(ram, f)
		print('%#x: %d packets' % (f, len(base)))
		for i, b in enumerate(base): print('   ', i, b)
		for name, (addr, val) in WORDS.items():
			s = sprites(ram, f, (addr, val))
			moved = {}
			for i, (a, b) in enumerate(zip(base, s)):
				if a != b:
					moved.setdefault((b[0] - a[0], b[1] - a[1]), []).append(i)
			if len(s) != len(base): moved[('count', len(base), len(s))] = []
			if moved: print('   %-8s' % name, '; '.join('%s: %s' % (k, v if len(v) < 12 else '%d sprites' % len(v)) for k, v in moved.items()))
	return 0


if __name__ == '__main__':
	raise SystemExit(main(sys.argv))
