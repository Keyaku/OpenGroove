#!/usr/bin/env python3
"""Propose another build's address for PAL addresses the region map lacks (an aid for decomp/map_<edition>/anchors.tsv).

Usage: find_counterpart.py PAL_EXE OTHER_EXE MAP_DIR ADDR...

Per PAL address:
  code   (inside a PAL function of MAP_DIR/functions.tsv): the paired function, then the instruction aligned to it
         inside the pair (normalised words, as exe_map.py compares them);
  data   (inside the EXE image, outside the code): the 64 bytes from the address searched in the other EXE, words that
         look like pointers masked; every hit is printed, with the length of the match around it;
  BSS    (past the image): the nearest paired globals below and above (MAP_DIR/globals.tsv) and the delta they agree on.
Each proposal is a lead: check it against the code that uses the address before writing it into anchors.tsv.
Prints addresses only.
"""
import bisect
import difflib
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from exe_map import norm  # noqa: E402

LOAD = 0x80010000


def image(path):
	d = open(path, 'rb').read()
	size = struct.unpack_from('<I', d, 0x1c)[0]
	return d[0x800:0x800 + size]


def rows(path):
	for line in open(path):
		if line.startswith('#') or not line.strip():
			continue
		yield line.rstrip('\n').split('\t')


def words(b, a, n):
	o = a - LOAD
	return list(struct.unpack_from('<%dI' % n, b, o))


def masked(b):
	out = bytearray(b)
	for i in range(0, len(b) - 3, 4):
		w = struct.unpack_from('<I', b, i)[0]
		if 0x80010000 <= w < 0x80200000:
			out[i:i + 4] = b'\0\0\0\x80'
	return bytes(out)


def code(a, fns, P, O):
	for pal, oth, psz, osz, st, *_ in fns:
		lo, n = int(pal, 16), int(psz, 16)
		if not (lo <= a < lo + n):
			continue
		if oth == '-':
			return 'code: unpaired PAL function %s; its words found at %s' % (pal, search_fn(lo, n, a, P, O))
		olo, on = int(oth, 16), int(osz, 16)
		pw = [norm(w) for w in words(P, lo, n // 4)]
		ow = [norm(w) for w in words(O, olo, on // 4)]
		i = (a - lo) // 4
		for t, i1, i2, j1, j2 in difflib.SequenceMatcher(None, pw, ow, autojunk=False).get_opcodes():
			if i1 <= i < i2 and t == 'equal':
				return 'code: %s -> %s (function %s -> %s, %s, aligned)' % (hex(a), hex(olo + 4 * (j1 + i - i1) + (a & 3)), pal, oth, st)
		return 'code: function %s -> %s (%s); the instruction is in an unaligned run' % (pal, oth, st)
	return None


def search_fn(lo, n, a, P, O):
	"""The unpaired function's normalised words searched across the other image's code; the address the hit puts `a` at."""
	k = min(n // 4, 24)
	pw = [norm(w) for w in words(P, lo, k)]
	on = len(O) // 4
	ow = [norm(w) for w in struct.unpack_from('<%dI' % on, O, 0)]
	hits = []
	for j in range(on - k):
		if ow[j] == pw[0] and ow[j:j + k] == pw:
			hits.append(hex(LOAD + 4 * j + (a - lo)))
	return ', '.join(hits[:6]) or 'nowhere (%d words)' % k


def data(a, P, O):
	o = a - LOAD
	if o < 0 or o + 16 > len(P):
		return None
	key = masked(P[o:o + 64])
	MO = masked(O)
	hits, k = [], MO.find(key[:16])
	while k >= 0 and len(hits) < 8:
		n = 16
		while n < len(key) and k + n < len(MO) and MO[k + n] == key[n]:
			n += 1
		hits.append('%s (%d of 64 bytes)' % (hex(LOAD + k), n))
		k = MO.find(key[:16], k + 1)
	return 'data: ' + (', '.join(hits) if hits else 'no 16-byte match')


def bss(a, glob):
	keys = [g[0] for g in glob]
	i = bisect.bisect_left(keys, a)
	near = [glob[j] for j in (i - 2, i - 1, i, i + 1) if 0 <= j < len(glob)]
	return 'globals near: ' + ', '.join('%s->%s (%+d, %d votes)' % (hex(p), hex(q), q - p, v) for p, q, v in near)


def main():
	pal, oth, d = sys.argv[1:4]
	P, O = image(pal), image(oth)
	fns = list(rows(os.path.join(d, 'functions.tsv')))
	glob = sorted((int(c[0], 16), int(c[1], 16), int(c[3])) for c in rows(os.path.join(d, 'globals.tsv')))
	for s in sys.argv[4:]:
		a = int(s, 16)
		r = code(a, fns, P, O) if a < 0x80051270 else None
		if r is None and a - LOAD < len(P):
			r = data(a, P, O)
		print(hex(a), r or '', '|', bss(a, glob))


if __name__ == '__main__':
	main()
