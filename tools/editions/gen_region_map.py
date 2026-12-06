#!/usr/bin/env python3
"""Generate engine/src/game/region_map.c: the PAL -> NTSC-U address ranges the engine translates through.

Usage: gen_region_map.py MAP_DIR PAL_EXE NTSC_EXE OUT.c [PREFIX MODE_OVERLAY_BASE]

PREFIX names the tables (default ntsc: bust_region_ntsc_exe, ...; ja for the Japanese edition) and MODE_OVERLAY_BASE is
where that edition installs the BIN1 overlays (default 0x8009cc50, NTSC-U; 0x80098758 for the Japanese edition).

MAP_DIR is exe_map.py's output for the EXE; MAP_DIR_<OVERLAY> its output for each BIN1 mode overlay
(.claude/docs/decomp/ntsc.md, decomp/README.md "Editions"). A range is {pal_lo, pal_hi, ntsc_lo}: [pal_lo, pal_hi) maps to
ntsc_lo + (a - pal_lo). Sources, in order of trust:

  1. identical / relocated functions, whole;
  2. a changed function's entry, and the runs of equal normalised words inside it (code only);
  3. the aligned data blocks (data.tsv: equal, and replace blocks of the same length), and the same alignment of
     the read-only data before the first function (strings);
  4. the globals paired in the code (globals.tsv): each one a 4-byte range, and the gap between two consecutive
     globals with the same delta filled with that delta (the statics keep their order).

A mode overlay's table also maps its BSS: from the PAL image end, shifted with the image end (the `zero` size is the
same in both builds). decomp/map_<PREFIX>/anchors.tsv, when present, overrides all of these for the spans it lists. Writes
addresses only.
"""
import difflib
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from exe_map import norm  # noqa: E402

OVERLAYS = ('ADVER', 'ENDING', 'SELECT', 'SELECT2P', 'VIEW')
PAL_OVL, NTSC_OVL = 0x8009cca8, 0x8009cc50
CODE_END = 0x80051270
GAP = 0x2000


def rows(path):
	for line in open(path):
		if line.startswith('#') or not line.strip():
			continue
		yield line.rstrip('\n').split('\t')


def words(data):
	return struct.unpack('<%dI' % (len(data) // 4), data[:len(data) // 4 * 4])


def ranges_from(d, pw, pbase, ow, obase, code_end, data=True):
	out = []
	for c in rows(os.path.join(d, 'functions.tsv')):
		if c[0] == '-' or c[1] == '-':
			continue
		a, b, sa, sb = int(c[0], 16), int(c[1], 16), int(c[2], 16), int(c[3], 16)
		if c[4] in ('identical', 'relocated'):
			out.append((a, a + sa, b))
		elif c[4] == 'changed' and a < code_end:
			out.append((a, a + 4, b))   # a changed function's entry maps to its entry, aligned or not
			P = [norm(w) for w in pw[(a - pbase) // 4:(a - pbase + sa) // 4]]
			O = [norm(w) for w in ow[(b - obase) // 4:(b - obase + sb) // 4]]
			for t, i1, i2, j1, _ in difflib.SequenceMatcher(None, P, O, autojunk=False).get_opcodes():
				if t == 'equal':
					out.append((a + 4 * i1, a + 4 * i2, b + 4 * j1))
	if data and os.path.exists(os.path.join(d, 'data.tsv')):
		for c in rows(os.path.join(d, 'data.tsv')):
			p0, p1, o0, o1 = (int(x, 16) for x in c[1:5])
			if p1 > p0 and (c[0] == 'equal' or (c[0] == 'replace' and p1 - p0 == o1 - o0)):
				out.append((p0, p1, o0))
	return out


def rodata_ranges(pw, ow, pal_end, ntsc_end):
	"""Align the read-only data before the first function (strings, tables) word by word."""
	def n(w):
		return 0x80000000 if 0x80010000 <= w < 0x80200000 else w
	P, O = pw[:(pal_end - 0x80010000) // 4], ow[:(ntsc_end - 0x80010000) // 4]
	out = []
	sm = difflib.SequenceMatcher(None, [n(x) for x in P], [n(x) for x in O], autojunk=False)
	for t, i1, i2, j1, j2 in sm.get_opcodes():
		if t == 'equal' or (t == 'replace' and i2 - i1 == j2 - j1):
			out.append((0x80010000 + 4 * i1, 0x80010000 + 4 * i2, 0x80010000 + 4 * j1))
	return out


def globals_ranges(d, lo, hi, covered):
	g = sorted((int(c[0], 16), int(c[1], 16)) for c in rows(os.path.join(d, 'globals.tsv')))
	g = [(a, b) for a, b in g if lo <= a < hi and not covered(a)]
	out = []
	for i, (a, b) in enumerate(g):
		out.append((a, a + 1, b))
		if i + 1 < len(g):
			a2, b2 = g[i + 1]
			if b2 - a2 == b - a and a2 - a <= GAP:
				out.append((a, a2, b))
	return out


def merge(rs):
	rs = sorted(set(rs))
	out = []
	for lo, hi, n in rs:
		if out:
			plo, phi, pn = out[-1]
			if n - lo == pn - plo and lo <= phi:
				out[-1] = (plo, max(phi, hi), pn)
				continue
			if lo < phi:
				# overlapping with another delta: the earlier (more trusted, sorted first) wins the overlap
				if hi <= phi:
					continue
				n += phi - lo
				lo = phi
		out.append((lo, hi, n))
	return out


def carve(rs, anchors):
	"""The ranges with every anchor's PAL span cut out of them, then the anchors: a verified anchor beats any pairing."""
	out = []
	for lo, hi, n in rs:
		parts = [(lo, hi)]
		for alo, ahi, _ in anchors:
			nxt = []
			for a, b in parts:
				if ahi <= a or alo >= b:
					nxt.append((a, b))
					continue
				if a < alo:
					nxt.append((a, alo))
				if ahi < b:
					nxt.append((ahi, b))
			parts = nxt
		out += [(a, b, n + (a - lo)) for a, b in parts]
	return out + list(anchors)


def anchors_of(prefix):
	"""decomp/map_<PREFIX>/anchors.tsv (optional, tracked): `pal_lo  pal_hi  other_lo  basis`, tables placed by hand from
	their content."""
	path = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'decomp', 'map_' + prefix, 'anchors.tsv')
	if not os.path.exists(path):
		return []
	return [(int(c[0], 16), int(c[1], 16), int(c[2], 16)) for c in rows(path)]


def covered_fn(rs):
	import bisect
	rs = sorted(rs)
	los = [r[0] for r in rs]

	def f(a):
		i = bisect.bisect_right(los, a) - 1
		return i >= 0 and rs[i][0] <= a < rs[i][1]
	return f


def table(name, rs):
	s = 'const bust_region_range %s[] = {\n' % name
	for lo, hi, n in rs:
		s += '\t{ 0x%08xu, 0x%08xu, 0x%08xu },\n' % (lo, hi, n)
	return s + '};\nconst int %s_count = %d;\n\n' % (name, len(rs))


def main():
	d, pal_exe, ntsc_exe, out = sys.argv[1:5]
	prefix = sys.argv[5] if len(sys.argv) > 5 else 'ntsc'
	other_ovl = int(sys.argv[6], 16) if len(sys.argv) > 6 else NTSC_OVL
	pe, ne = open(pal_exe, 'rb').read(), open(ntsc_exe, 'rb').read()
	pw, ow = words(pe[0x800:]), words(ne[0x800:])
	exe = ranges_from(d, pw, 0x80010000, ow, 0x80010000, CODE_END)
	first = min(int(c[0], 16) for c in rows(os.path.join(d, 'functions.tsv')) if c[0] != '-')
	first_n = min(int(c[1], 16) for c in rows(os.path.join(d, 'functions.tsv')) if c[1] != '-')
	exe += rodata_ranges(pw, ow, first, first_n)
	cov = covered_fn(exe)
	exe += globals_ranges(d, 0x80000000, 0x801da000, cov)
	exe = merge(carve(exe, anchors_of(prefix)))
	src = ('/* %s - generated by tools/editions/gen_region_map.py from the PAL -> %s maps (decomp/map_%s/);\n'
		' * do not edit.  Addresses only. */\n#include "region.h"\n\n') % (os.path.basename(out), prefix, prefix)
	src += table('bust_region_%s_exe' % prefix, exe)
	for o in OVERLAYS:
		od = d + '_' + o
		pb, ob = open(os.path.join(od, 'pal.bin'), 'rb').read(), open(os.path.join(od, 'other.bin'), 'rb').read()
		pdbi = open(os.path.join(os.path.dirname(pal_exe), 'BIN1', o + '.DBI'), 'rb').read()
		ndbi = open(os.path.join(os.path.dirname(ntsc_exe), 'BIN1', o + '.DBI'), 'rb').read()
		pcopy, zero = struct.unpack_from('<II', pdbi, 4)
		ncopy = struct.unpack_from('<I', ndbi, 4)[0]
		rs = ranges_from(od, words(pb), PAL_OVL, words(ob), other_ovl, PAL_OVL + pcopy, data=False)
		cov = covered_fn(rs)
		rs += globals_ranges(od, PAL_OVL, PAL_OVL + pcopy, cov)
		rs.append((PAL_OVL + pcopy, PAL_OVL + pcopy + zero + 1, other_ovl + ncopy))
		if prefix != 'ntsc':   # the Japanese overlays are other code: align the whole payload too (code and data)
			from gen_ovl_map import ranges as payload_ranges
			pw = words(pdbi[0xc:0xc + pcopy] + b'\0' * (-pcopy % 4))
			ow = words(ndbi[0xc:0xc + ncopy] + b'\0' * (-ncopy % 4))
			rs += payload_ranges(pw, PAL_OVL, ow, other_ovl)
		ap = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'decomp', 'map_' + prefix, 'ovl_anchors.tsv')
		oa = [(int(c[2], 16), int(c[3], 16), int(c[4], 16)) for c in rows(ap) if c[0] == o] if os.path.exists(ap) else []
		src += table('bust_region_%s_%s' % (prefix, o.lower()), merge(carve(rs, oa)))
	open(out, 'w').write(src)
	print('exe ranges', len(exe))


if __name__ == '__main__':
	main()
