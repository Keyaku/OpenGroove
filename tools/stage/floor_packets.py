#!/usr/bin/env python3
"""Print the textured-quad (POLY_FT4) GPU packets of a frame from a RAM dump, in draw order.

usage: floor_packets.py <ram dump> [--ot N] [--tpage-x X] [--all] [--quads]

The dump is the 2 MB main RAM from 0x80000000 (pcsx-redux). The engine double-buffers two ordering tables (0x8006b528 and
0x80071528, 4096 entries each), each a ClearOTagR array (ot[i] = &ot[i - 1]); each is walked from its head (the highest
entry, drawn first). A packet's tag word is (word count << 24) | next; a POLY_FT4 is 9 words:
code<<24|rgb, xy0, clut<<16|uv0, xy1, tpage<<16|uv1, xy2, uv2, xy3, uv3 (xy are s16 pairs).

The floor goes into the farthest OT entry (the head, index n - 1) as one textured quad per visible tile, so the default
is the head entry's FT4 packets. Output: a summary of (tpage, clut, rgb, uv window) groups, and with --quads every
packet's screen corners. Numbers only (no texture content).
"""
import argparse
import struct
from collections import Counter

RAM_BASE = 0x80000000


def s16(v):
	return v - 0x10000 if v & 0x8000 else v


# The engine's two ordering tables (one per draw buffer), 4096 entries each; ot[1] == &ot[0] identifies a cleared one.
OTS = ((0x8006b528, 4096), (0x80071528, 4096))


def find_ots(ram):
	"""The ordering tables present in the dump (base, entry count)."""
	return [(b, n) for b, n in OTS
		if struct.unpack_from('<I', ram, (b & 0x1fffff) + 4)[0] == b & 0xffffff]


def walk(ram, base, count):
	"""Walk one OT from its head; yields (ot index, packet address) for every packet (not the OT entries)."""
	lo, hi = base & 0x1fffff, (base & 0x1fffff) + count * 4
	a = hi - 4
	idx = count - 1
	seen = 0
	while seen < 200000:
		seen += 1
		if lo <= a < hi:
			idx = (a - lo) // 4
		else:
			yield idx, a
		nxt = struct.unpack_from('<I', ram, a)[0] & 0xffffff
		if nxt == 0xffffff or nxt >= len(ram):
			return
		a = nxt


def ft4(ram, a):
	w = struct.unpack_from('<10I', ram, a)
	if w[0] >> 24 != 9 or (w[1] >> 24) & 0xfc != 0x2c:
		return None
	return {
		'addr': RAM_BASE + a, 'code': w[1] >> 24, 'rgb': w[1] & 0xffffff,
		'xy': [(s16(w[k] & 0xffff), s16(w[k] >> 16)) for k in (2, 4, 6, 8)],
		'uv': [(w[k] & 0xff, (w[k] >> 8) & 0xff) for k in (3, 5, 7, 9)],
		'clut': w[3] >> 16, 'tpage': w[5] >> 16,
	}


def frame_quads(ram, ot_index=None, tpage_x=None):
	"""Per OT: the FT4 packets of the head entry (or of entry `ot_index`), optionally of one texture page x."""
	out = []
	for base, count in find_ots(ram):
		want = count - 1 if ot_index is None else ot_index
		qs = []
		for idx, a in walk(ram, base, count):
			if want >= 0 and idx != want:
				continue
			q = ft4(ram, a)
			if q is None:
				continue
			if tpage_x is not None and (q['tpage'] & 15) * 64 != tpage_x:
				continue
			q['ot'] = idx
			qs.append(q)
		out.append((base, count, qs))
	return out


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument('ram')
	ap.add_argument('--ot', type=int, help='OT entry index (default the head, n - 1); -1 = every entry')
	ap.add_argument('--tpage-x', type=int, help='only this texture page x (VRAM halfwords)')
	ap.add_argument('--quads', action='store_true', help='print every packet')
	a = ap.parse_args()
	ram = open(a.ram, 'rb').read()
	print('frame counter', struct.unpack_from('<I', ram, 0x77534)[0])
	for base, count, qs in frame_quads(ram, a.ot, a.tpage_x):
		print('OT %#x x %d: %d FT4' % (base, count, len(qs)))
		groups = Counter()
		for q in qs:
			u = [p[0] for p in q['uv']]
			v = [p[1] for p in q['uv']]
			groups[(q['tpage'], q['clut'], q['code'], q['rgb'], min(u), min(v), max(u), max(v))] += 1
		for (tp, cl, code, rgb, u0, v0, u1, v1), n in sorted(groups.items()):
			print('  tpage %#06x (x %d y %d abr %d)  clut (%d, %d)  code %#x  rgb %06x  uv (%d, %d)..(%d, %d): %d'
				% (tp, (tp & 15) * 64, (tp >> 4 & 1) * 256, tp >> 5 & 3, (cl & 63) * 16, cl >> 6, code, rgb,
					u0, v0, u1, v1, n))
		if a.quads:
			for q in qs:
				print('  %#010x ot %d clut %d uv %s xy %s' % (q['addr'], q['ot'], q['clut'] >> 6, q['uv'], q['xy']))


if __name__ == '__main__':
	main()
