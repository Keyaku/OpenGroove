#!/usr/bin/env python3
"""Check a faithful model of the GTE NCDS/NCDT arithmetic (psx-spx) against light_probe.lua's samples.
usage: light_model.py light.csv"""
import sys


def s16(v, hi=False):
	v = (v >> 16) & 0xffff if hi else v & 0xffff
	return v - 65536 if v >= 32768 else v


def parse(path):
	"""light_probe.lua's CSV: op, pc, frame, then the GTE data and control registers before the op and the data after."""
	out = []
	for line in open(path):
		head, rest = line.rstrip('\n').split(',', 3)[:3], line.rstrip('\n').split(',', 3)[3]
		vals = [int(x, 16) for x in ' '.join(rest.split(',')).split()]
		if len(vals) != 96:
			continue
		out.append(dict(op=head[0], pc=head[1], frame=int(head[2]), D=vals[0:32], C=vals[32:64], P=vals[64:96]))
	return out


def sgn32(v):
	return v - (1 << 32) if v >= 1 << 31 else v


def clamp(v, lo, hi):
	return lo if v < lo else hi if v > hi else v


def mat(C, a):
	return [[s16(C[a]), s16(C[a], True), s16(C[a + 1])], [s16(C[a + 1], True), s16(C[a + 2]), s16(C[a + 2], True)],
		[s16(C[a + 3]), s16(C[a + 3], True), s16(C[a + 4])]]


def ncd(C, v, rgbc, ir0, lm=1):
	"""One vertex through NCDS (sf = 1): returns (r, g, b) bytes and the intermediate IR."""
	llm, lcm = mat(C, 8), mat(C, 16)
	bk = [sgn32(C[13]), sgn32(C[14]), sgn32(C[15])]
	fc = [sgn32(C[21]), sgn32(C[22]), sgn32(C[23])]
	lo = 0 if lm else -0x8000
	ir = [clamp((llm[i][0] * v[0] + llm[i][1] * v[1] + llm[i][2] * v[2]) >> 12, lo, 0x7fff) for i in range(3)]
	mac = [(bk[i] * 0x1000 + lcm[i][0] * ir[0] + lcm[i][1] * ir[1] + lcm[i][2] * ir[2]) >> 12 for i in range(3)]
	ir = [clamp(m, lo, 0x7fff) for m in mac]
	col = [rgbc & 255, (rgbc >> 8) & 255, (rgbc >> 16) & 255]
	mac = [(col[i] * ir[i]) << 4 for i in range(3)]
	# depth cue: mac + (fc - mac) * ir0, the (fc - mac) term through IR saturation
	out = []
	for i in range(3):
		t = clamp((fc[i] * 0x1000 - mac[i]) >> 12, -0x8000, 0x7fff)
		m = (mac[i] + t * ir0) >> 12
		out.append(clamp(m >> 4, 0, 255))
	return out, ir


def main():
	rows = parse(sys.argv[1])
	ok = bad = 0
	for r in rows:
		D, C, P = r['D'], r['C'], r['P']
		rgbc = D[6]
		verts = [(s16(D[0]), s16(D[0], True), s16(D[1])), (s16(D[2]), s16(D[2], True), s16(D[3])), (s16(D[4]), s16(D[4], True), s16(D[5]))]
		n = 1 if r['op'] == 'NCDS' else 3
		if r['op'] == 'NCDS':
			exp = [ncd(C, verts[0], rgbc, s16(D[8]))[0]]
			got = [[P[22] & 255, (P[22] >> 8) & 255, (P[22] >> 16) & 255]]
		else:
			exp = [ncd(C, verts[i], rgbc, s16(D[8]))[0] for i in range(3)]
			got = [[P[20 + i] & 255, (P[20 + i] >> 8) & 255, (P[20 + i] >> 16) & 255] for i in range(3)]
		if exp == got:
			ok += 1
		else:
			bad += 1
			if bad <= 4:
				print('MISMATCH', r['op'], r['frame'], 'verts', verts, 'rgbc %08x ir0 %d' % (rgbc, s16(D[8])), 'expected', exp, 'got', got)
	print('model matches', ok, 'of', ok + bad)


if __name__ == '__main__':
	main()
