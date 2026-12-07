#!/usr/bin/env python3
"""Which ordering-table slot a stage overlay links its particles at, read from real frames.

usage (from the repo root): tools/stage/ot_particle_bins.py STAGE RAM... (STAGE: heat, frie or syow; RAM: whole 2 MB RAM
dumps of battle frames, tools/trace/battle_dump.lua BD_RAMS, with the effect alive: BD_SCORE to reach the tier)

Each live particle record's world point goes through the scene's view (0x80061410: s16 3 x 3, s32 translation at +0x14)
to its otz (camera z >> 2) and its screen point (H 384); the screen offset is the one that puts the most particles on a
packet's centre. For every particle with a packet within 5 px, the otz less that packet's bucket (the frame's ordering
table walked from 0x80067508) is counted: a peak at 0x60 is the frame's own table at billboard_draw's otz - 0x60, one at
0x160 a table 0x100 slots back (.claude/docs/engine/CONTENT.md "bins"). Particle records (.claude/docs/decomp/overlay_stages.md):
HEAT the lit tiles' sparks (96 x 0x24 at 0x801e5844, +0 alive, s32 position x 4096 at +0xc), FRIE the wind (64 x 0x2c at
0x801e4ba0, +0 alive, s32 position x 4096 at +0xc; its tier-1 streaks are lines, matched by their first end), SYOW the sparks
(96 x 0x20 at 0x801e5034, s16 position at +0x10).
"""
import collections
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'overlay'))
import ot_packets as O  # noqa: E402


def u32(ram, a):
	return struct.unpack_from('<I', ram, a & 0x1fffff)[0]


def walk(ram):
	"""The frame's packets in the pending ordering table (the longer of the two), each with its bucket."""
	best = None
	for k in range(2):
		start = u32(ram, 0x80067508 + 4 * k)
		base, a, seen, out, b = start - 0x3ffc, start, 0, [], None
		while True:
			if base <= a < base + 0x4000:
				b = (a - base) // 4
			tag = u32(ram, a)
			n = tag >> 24
			if n:
				for p in O.decode(a, [u32(ram, a + 4 + 4 * i) for i in range(n)]):
					p['bin'] = b
					out.append(p)
			nx = tag & 0xffffff
			seen += 1
			if nx == 0xffffff or seen > 400000:
				break
			a = 0x80000000 | nx
		if best is None or len(out) > len(best):
			best = out
	return best


def centres(ram):
	"""(x, y, bucket) of every polygon's centre and every line's first end."""
	out = []
	for p in walk(ram):
		if p.get('bin') is None:
			continue
		if 'xy' in p:
			xy = p['xy']
			out.append((sum(x for x, _ in xy) / len(xy), sum(y for _, y in xy) / len(xy), p['bin']))
		elif p['k'] == 'LINE':
			out.append((p['x0'], p['y0'], p['bin']))
	return out


def particles(ram, stage):
	out = []
	if stage == 'syow':
		for i in range(96):
			a = 0x1e5034 + 0x20 * i
			if ram[a] or ram[a + 1]:
				out.append(struct.unpack_from('<3h', ram, a + 0x10))
	else:
		base, count, size = (0x1e5844, 96, 0x24) if stage == 'heat' else (0x1e4ba0, 64, 0x2c)
		for i in range(count):
			a = base + size * i
			if ram[a]:
				out.append(tuple(v >> 12 for v in struct.unpack_from('<3i', ram, a + 0xc)))
	return out


def projected(ram, stage):
	m = struct.unpack_from('<9h', ram, 0x61410)
	t = struct.unpack_from('<3i', ram, 0x61410 + 0x14)
	out = []
	for p in particles(ram, stage):
		c = [((m[3 * r] * p[0] + m[3 * r + 1] * p[1] + m[3 * r + 2] * p[2]) >> 12) + t[r] for r in range(3)]
		if c[2] > 0x180:
			out.append((c[2] >> 2, 384 * c[0] / c[2], 384 * c[1] / c[2]))
	return out


def main():
	if len(sys.argv) < 3 or sys.argv[1] not in ('heat', 'frie', 'syow'):
		sys.exit(__doc__)
	frames = []
	for f in sys.argv[2:]:
		ram = open(f, 'rb').read()
		frames.append((centres(ram), projected(ram, sys.argv[1])))
	print('particles in front of the eye:', sum(len(p) for _, p in frames))
	best = (0, 0, 0)
	for ox in range(0, 700, 4):
		for oy in range(0, 300, 4):
			hit = sum(1 for cs, pts in frames for _, sx, sy in pts[:40]
				if any(abs(cx - sx - ox) < 4 and abs(cy - sy - oy) < 4 for cx, cy, _ in cs))
			if hit > best[0]:
				best = (hit, ox, oy)
	_, ox, oy = best
	print('screen offset', ox, oy)
	diffs = collections.Counter()
	for cs, pts in frames:
		for otz, sx, sy in pts:
			near = [(abs(cx - sx - ox) + abs(cy - sy - oy), b) for cx, cy, b in cs if abs(cx - sx - ox) < 5 and abs(cy - sy - oy) < 5]
			if near:
				diffs[(otz - min(near)[1]) // 8 * 8] += 1
	print('otz less the bucket of the packet on the particle (steps of 8), most common first:')
	for d, n in diffs.most_common(8):
		print('  0x%03x..0x%03x: %d' % (d, d + 7, n) if d >= 0 else '  %d: %d' % (d, n))


if __name__ == '__main__':
	main()
