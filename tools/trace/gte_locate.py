#!/usr/bin/env python3
"""Decode the GTE light matrices from gte_dump.lua's output and find where in the RAM dump the same 3x3 s16 matrices live.
usage: gte_locate.py <dump dir> [frame]"""
import struct, sys


def s16(v, hi=False):
	v = (v >> 16) & 0xffff if hi else v & 0xffff
	return v - 65536 if v >= 32768 else v


def sgn32(v):
	return v - (1 << 32) if v >= 1 << 31 else v


def load_gte(path):
	d = {}
	for line in open(path):
		k, v = line.split()
		d[k] = int(v, 16)
	return d


def mat(c, a):
	return [s16(c['C%d' % a]), s16(c['C%d' % a], True), s16(c['C%d' % (a + 1)]), s16(c['C%d' % (a + 1)], True), s16(c['C%d' % (a + 2)]),
		s16(c['C%d' % (a + 2)], True), s16(c['C%d' % (a + 3)]), s16(c['C%d' % (a + 3)], True), s16(c['C%d' % (a + 4)])]


def find(ram, vals, label):
	pat = struct.pack('<9h', *vals)
	hits, i = [], ram.find(pat)
	while i >= 0 and len(hits) < 12:
		hits.append(0x80000000 + i)
		i = ram.find(pat, i + 1)
	print(label, vals, '->', [hex(h) for h in hits] if hits else 'not found')
	return hits


def main():
	d = sys.argv[1]
	fr = sys.argv[2] if len(sys.argv) > 2 else '3800'
	g = load_gte('%s/gte_%s.txt' % (d, fr))
	ram = open('%s/ram_%s.bin' % (d, fr), 'rb').read()
	print('mode_index', struct.unpack_from('<I', ram, 0x674ec)[0], 'stage', ram[0x80097a78 & 0x1fffff] if False else '')
	llm, lcm = mat(g, 8), mat(g, 16)
	print('BK', [sgn32(g['C13']), sgn32(g['C14']), sgn32(g['C15'])], 'FC', [sgn32(g['C21']), sgn32(g['C22']), sgn32(g['C23'])])
	find(ram, llm, 'LLM')
	find(ram, lcm, 'LCM')
	for k in ('D0', 'D1', 'D6', 'D8'):
		print(k, '%08x' % g[k])


if __name__ == '__main__':
	main()
