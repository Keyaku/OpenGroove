#!/usr/bin/env python3
"""Translate the PAL reconstruction (decomp/) into a copy at another edition's addresses (for reading against that
edition's binary; decomp/ itself holds both editions in PAL's address space, decomp/README.md "Editions").

Usage: port_decomp.py MAP_DIR PAL_EXE NTSC_EXE OUT_DIR

MAP_DIR holds exe_map.py's output for the EXE (functions.tsv, globals.tsv,
data.tsv). Every 0x80xxxxxx literal in decomp/*.c and decomp/*.h (code and
comments) is rewritten to the NTSC address:

  0. below 0x80010000 or from 0x80200000 on: a constant, unchanged; from 0x801da000
     (slot and stage overlays): -0x78;
  1. a function start (functions.tsv, any status but pal-only);
  2. an address inside an identical / relocated function (same offset);
  3. an exact global (globals.tsv);
  4. an address inside an aligned data block (data.tsv, equal or same-length replace);
  5. an address inside a changed function that falls in an aligned run of its
     normalised words (written `0x...` + `/*~*/`, inferred);
  6. otherwise, when the nearest known globals below and above (within 0x1000) agree
     on one delta, that delta (`/*~*/`, inferred).

Inside a comment the tags are written `(~)` and `(PAL?)`. Identifiers named for an
address (`fn_8003cb14`, `g_800615cc`) are renamed by the same rules, without a tag.

Anything else is left at its PAL value and tagged `/*PAL?*/`; the counts per rule
are printed. The mode-overlay files use their overlay's map (MAP_DIR_<NAME>, see
OVERLAY_SECTIONS) for the overlay image, the image end's shift for its BSS (inferred), and
the EXE map for the rest; overlay_stage_common.c needs only rule 0.

Existing OUT_DIR/*.c files are NOT overwritten; pass a fresh OUT_DIR (decomp/README.md "Editions").
"""
import bisect
import os
import re
import sys
from collections import Counter

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
# slot (0x801da7f0 / 0x801da7e4) and stage (0x801e1828) overlays load 0x78 lower on NTSC:
# every in-overlay jal of the stage and slot DBIs agrees (.claude/docs/decomp/ntsc.md)
OVL_LO, OVL_DELTA = 0x801da000, -0x78
IDENT = re.compile(r'\b(fn|g)_(80[0-9a-f]{6})\b')
LIT = re.compile(r'0x80[0-9a-fA-F]{6}(?![0-9a-fA-F])([uUlL]*)')


def rows(path):
	for line in open(path):
		if line.startswith('#') or not line.strip():
			continue
		yield line.rstrip('\n').split('\t')


def exe_words(path):
	import struct
	data = open(path, 'rb').read()
	return struct.unpack('<%dI' % ((len(data) - 0x800) // 4), data[0x800:])


class Map:
	def __init__(self, d, pal_exe, ntsc_exe):
		self.func = {}
		self.body = []
		self.changed = []
		self.pw, self.ow = exe_words(pal_exe), exe_words(ntsc_exe)
		self.pbase = self.obase = 0x80010000
		self.code_end = 0x80051270  # r2's "functions" in the EXE data are not code
		for c in rows(os.path.join(d, 'functions.tsv')):
			if c[0] == '-' or c[1] == '-':
				continue
			a, b = int(c[0], 16), int(c[1], 16)
			self.func[a] = b
			if c[4] in ('identical', 'relocated'):
				self.body.append((a, a + int(c[2], 16), b))
			elif c[4] == 'changed' and a < self.code_end:
				self.changed.append((a, a + int(c[2], 16), b, b + int(c[3], 16)))
		self.body.sort()
		self.changed.sort()
		self.glob = {int(c[0], 16): int(c[1], 16) for c in rows(os.path.join(d, 'globals.tsv'))}
		self.gkeys = sorted(self.glob)
		self.data = []
		for c in (rows(os.path.join(d, 'data.tsv')) if os.path.exists(os.path.join(d, 'data.tsv')) else ()):
			p0, p1, o0, o1 = (int(x, 16) for x in c[1:5])
			if c[0] == 'equal' or (c[0] == 'replace' and p1 - p0 == o1 - o0):
				self.data.append((p0, p1, o0))
		self.data.sort()
		self.stats = Counter()

	def tr(self, a):
		return self.tr_image(a)

	def tr_image(self, a):
		if a < 0x80010000 or a >= 0x80200000:
			self.stats['constant'] += 1
			return a, ''
		if a >= OVL_LO:
			self.stats['slot/stage overlay'] += 1
			return a + OVL_DELTA, ''
		if a in self.func:
			self.stats['function'] += 1
			return self.func[a], ''
		i = bisect.bisect_right(self.body, (a, 0xffffffff, 0)) - 1
		if i >= 0 and self.body[i][0] <= a < self.body[i][1]:
			self.stats['in-function'] += 1
			return self.body[i][2] + a - self.body[i][0], ''
		if a in self.glob:
			self.stats['global'] += 1
			return self.glob[a], ''
		i = bisect.bisect_right(self.data, (a, 0xffffffff, 0)) - 1
		if i >= 0 and self.data[i][0] <= a < self.data[i][1]:
			self.stats['data'] += 1
			return self.data[i][2] + a - self.data[i][0], ''
		i = bisect.bisect_right(self.changed, (a, 0xffffffff, 0, 0)) - 1
		if i >= 0 and self.changed[i][0] <= a < self.changed[i][1]:
			b = self.align(self.changed[i], a)
			if b is not None:
				self.stats['in-changed-function'] += 1
				return b, '/*~*/'
		j = bisect.bisect_left(self.gkeys, a)
		if 0 < j < len(self.gkeys):
			lo, hi = self.gkeys[j - 1], self.gkeys[j]
			if a - lo <= 0x1000 and hi - a <= 0x1000 and self.glob[lo] - lo == self.glob[hi] - hi:
				self.stats['neighbours'] += 1
				return a + self.glob[lo] - lo, '/*~*/'
		self.stats['unresolved'] += 1
		return None, '/*PAL?*/'


	def align(self, fn, a):
		import difflib
		from exe_map import norm
		p0, p1, o0, o1 = fn
		P = [norm(w) for w in self.pw[(p0 - self.pbase) // 4:(p1 - self.pbase) // 4]]
		O = [norm(w) for w in self.ow[(o0 - self.obase) // 4:(o1 - self.obase) // 4]]
		k = (a - p0) // 4
		for tag, i1, i2, j1, j2 in difflib.SequenceMatcher(None, P, O, autojunk=False).get_opcodes():
			if tag == 'equal' and i1 <= k < i2:
				return o0 + 4 * (j1 + k - i1) + (a & 3)
		return None


class OverlayMap(Map):
	"""A mode overlay (BIN1\\<NAME>.DBI): its own map for the image, the BSS shifted with the
	image end (same `zero` size in both builds), the EXE map for everything else."""

	PAL_BASE, NTSC_BASE = 0x8009cca8, 0x8009cc50

	def __init__(self, d, name, exe):
		import struct
		self.exe = exe
		self.func, self.body, self.changed = {}, [], []
		self.pbase, self.obase = self.PAL_BASE, self.NTSC_BASE
		self.pw = self.blob(os.path.join(d, 'pal.bin'))
		self.ow = self.blob(os.path.join(d, 'other.bin'))
		self.pal_end = self.pbase + 4 * len(self.pw)
		self.ntsc_end = self.obase + 4 * len(self.ow)
		hdr = lambda f: struct.unpack_from('<II', open(f, 'rb').read(), 4)
		self.copy_p, self.zero = hdr(os.path.join(ROOT, 'proprietary', 'disc', 'BIN1', name + '.DBI'))
		self.copy_o, _ = hdr(os.path.join(ROOT, 'proprietary', 'ntsc', 'disc', 'BIN1', name + '.DBI'))
		self.code_end = self.pal_end
		for c in rows(os.path.join(d, 'functions.tsv')):
			if c[0] == '-' or c[1] == '-':
				continue
			a, b = int(c[0], 16), int(c[1], 16)
			self.func[a] = b
			if c[4] in ('identical', 'relocated'):
				self.body.append((a, a + int(c[2], 16), b))
			elif c[4] == 'changed':
				self.changed.append((a, a + int(c[2], 16), b, b + int(c[3], 16)))
		self.body.sort()
		self.changed.sort()
		self.glob = {int(c[0], 16): int(c[1], 16) for c in rows(os.path.join(d, 'globals.tsv'))}
		self.gkeys = sorted(self.glob)
		self.data = []
		self.stats = exe.stats

	@staticmethod
	def blob(path):
		import struct
		b = open(path, 'rb').read()
		return struct.unpack('<%dI' % (len(b) // 4), b)

	def tr(self, a):
		pal_img_end = self.pbase + self.copy_p
		if self.pbase <= a < pal_img_end:
			return self.tr_image(a)
		if pal_img_end <= a <= pal_img_end + self.zero:
			self.stats['overlay bss'] += 1
			return a - pal_img_end + self.obase + self.copy_o, '/*~*/'
		return self.exe.tr(a)


def comment_spans(text):
	"""(start, end) of every /* */ and // comment (string literals are skipped)."""
	spans, i, n = [], 0, len(text)
	while i < n:
		c = text[i]
		if c == '"' or c == "'":
			j = i + 1
			while j < n and text[j] != c:
				j += 2 if text[j] == '\\' else 1
			i = j + 1
		elif text.startswith('/*', i):
			j = text.find('*/', i + 2)
			j = n if j < 0 else j + 2
			spans.append((i, j))
			i = j
		elif text.startswith('//', i):
			j = text.find('\n', i)
			j = n if j < 0 else j
			spans.append((i, j))
			i = j
		else:
			i += 1
	return spans


def port(text, m, sections=None):
	"""sections: [(first line, Map)] - the map for the lines from there on (default m)."""
	spans = comment_spans(text)
	line_starts = [0] + [i + 1 for i, ch in enumerate(text) if ch == '\n']
	sect = sorted(sections or [])

	def map_at(pos):
		line = bisect.bisect_right(line_starts, pos)
		cur = m
		for first, mm in sect:
			if line >= first:
				cur = mm
		return cur
	starts = [a for a, _ in spans]

	def in_comment(pos):
		k = bisect.bisect_right(starts, pos) - 1
		return k >= 0 and spans[k][0] <= pos < spans[k][1]

	def sub(mo):
		a = int(mo.group(0)[:10], 16)
		suffix = mo.group(1)
		b, tag = map_at(mo.start()).tr(a)
		if tag and in_comment(mo.start()):
			tag = {'/*~*/': '(~)', '/*PAL?*/': '(PAL?)'}[tag]
		if b is None:
			return mo.group(0) + tag
		return '0x%08x%s%s' % (b, suffix, tag)
	def sub_ident(mo):
		b, _ = map_at(mo.start()).tr(int(mo.group(2), 16))
		return mo.group(0) if b is None else '%s_%08x' % (mo.group(1), b)
	return IDENT.sub(sub_ident, LIT.sub(sub, text))


# Mode-overlay files: (first line in decomp/<file>, overlay) - the map those lines use.
# The overlay maps are MAP_DIR_<NAME> (exe_map.py over BIN1\\<NAME>.DBI@0x8009cca8 / @0x8009cc50).
OVERLAY_SECTIONS = {
	'overlay_adver_flow.c': [(1, 'ADVER')],
	'overlay_ending_view.c': [(1, 'ENDING'), (55, 'VIEW')],
	'overlay_select_flow.c': [(1, 'SELECT'), (132, 'SELECT2P')],
}


def main():
	sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
	m = Map(*sys.argv[1:4])
	if len(sys.argv) < 5:
		print(__doc__.strip(), file=sys.stderr)
		return 2
	out = sys.argv[4]
	src = os.path.join(ROOT, 'decomp')
	os.makedirs(out, exist_ok=True)
	for f in sorted(os.listdir(src)):
		if not f.endswith(('.c', '.h')):
			continue
		dst = os.path.join(out, f)
		text = open(os.path.join(src, f)).read()
		if f in OVERLAY_SECTIONS:
			sections = [(line, OverlayMap(sys.argv[1] + '_' + name, name, m))
				for line, name in OVERLAY_SECTIONS[f]]
			text = port(text, m, sections)
		else:
			text = port(text, m)
		if os.path.exists(dst):
			print('kept', dst)
			continue
		open(dst, 'w').write(text)
	print(dict(m.stats))


if __name__ == '__main__':
	main()
