#!/usr/bin/env python3
"""Map the PAL EXE's functions and globals onto another build of the same game.

Usage: exe_map.py PAL OTHER OUT_DIR [SYMBOL_PREFIX]

SYMBOL_PREFIX selects the decomp/symbols rows that name this image (none for
the EXE, `SELECT@` etc. for an overlay); their names are written next to the
PAL addresses.

PAL / OTHER: a PS-X EXE, or FILE@0xBASE for the first DBI_ blob in FILE
(a BIN1 mode overlay, a stage or slot DFS) installed at BASE; the payload is
written next to the outputs (OUT_DIR is meant to be under proprietary/).

Function starts come from radare2 (`aaa; aflj`, cached as OUT_DIR/{pal,other}.afl.json),
plus in-range jal targets (and `addiu sp, sp, -n` prologues in a blob).
Each function's instruction words are normalised (jump targets and the
immediates of lui / addiu / addi / ori / loads / stores masked, so relocated
addresses compare equal) and matched:

  identical   same bytes at both addresses
  relocated   same normalised words (only addresses differ); a register-relative
              immediate that differs by a non-relocation amount (`y + 0x55` ->
              `y + 0x4d`) makes the function `changed` instead
  changed     paired by order between matched neighbours, words differ
  pal-only / other-only

Absolute addresses built by lui + (addiu|ori|load|store) pairs are paired
positionally inside every identical / relocated function, and inside the runs
of equal normalised words of a changed one; each PAL address
takes the OTHER address most functions agree on (globals.tsv, with votes).

Writes OUT_DIR/functions.tsv and OUT_DIR/globals.tsv; for an EXE also
OUT_DIR/data.tsv, the data from 0x80051270 on aligned word by word. Emits addresses and
counts only, no binary content.
"""
import json
import os
import struct
import subprocess
import sys
from collections import Counter, defaultdict

LOAD = 0x80010000
DATA_FROM = 0x80051270
MASK_IMM = {0x08, 0x09, 0x0d} | set(range(0x20, 0x2f)) | {0x32, 0x3a}
MEM_OPS = set(range(0x20, 0x2f)) | {0x32, 0x3a}


def load(spec, out, tag):
	"""(base, words, path r2 should analyse, r2 map address)"""
	if '@' in spec:
		path, base = spec.rsplit('@', 1)
		base = int(base, 16)
		data = open(path, 'rb').read()
		i = data.find(b'DBI_')
		copy = struct.unpack_from('<I', data, i + 4)[0]
		body = data[i + 0xc:i + 0xc + copy]
		body += b'\0' * (-len(body) % 4)
		raw = os.path.join(out, tag + '.bin')
		open(raw, 'wb').write(body)
		return base, list(struct.unpack('<%dI' % (len(body) // 4), body)), raw, base
	data = open(spec, 'rb').read()
	text_addr, text_size = struct.unpack_from('<II', data, 0x18)
	body = data[0x800:0x800 + text_size]
	return text_addr, list(struct.unpack('<%dI' % (len(body) // 4), body)), spec, None


def functions(path, cache, base=None):
	if not os.path.exists(cache):
		cmd = ['r2', '-q', '-a', 'mips', '-b', '32', '-e', 'cfg.bigendian=false']
		if base is not None:
			cmd += ['-m', hex(base)]
		out = subprocess.run(cmd + ['-c', 'aaa; aflj', path], capture_output=True, text=True, check=True).stdout
		open(cache, 'w').write(out)
	fns = sorted({f['addr'] for f in json.load(open(cache))})
	return fns


def jal_starts(fns, base, words, blob):
	"""r2's starts in range, plus every in-range jal target (r2 misses some in raw blobs);
	in a blob also every `addiu sp, sp, -n` (entry points reached only through tables)."""
	end = base + 4 * len(words)
	s = {a for a in fns if base <= a < end}
	if blob:
		for i, w in enumerate(words):
			if w >> 16 == 0x27bd and w & 0x8000:
				s.add(base + 4 * i)
	for w in words:
		if w >> 26 == 3:
			t = 0x80000000 | ((w & 0x3ffffff) << 2)
			if base <= t < end:
				s.add(t)
	return sorted(s)


def norm(w):
	"""Mask what relocation changes: jump targets, lui of a KSEG0 address, and the low
	half of an address (addiu / ori / load / store off a non-zero, non-sp base).
	Constants (rs = zero) and lui of anything else are kept, so a retuned constant
	shows as a change."""
	op = w >> 26
	rs = (w >> 21) & 31
	if op in (2, 3):
		return op << 26
	if op == 0x0f:
		return w & 0xffff0000 if 0x8000 <= (w & 0xffff) < 0x8020 else w
	if op in MASK_IMM and rs not in (0, 29):
		return w & 0xffff0000
	return w


def lui_regs(ws):
	"""Per instruction, the registers holding a KSEG0 lui value (straight-line tracking)."""
	hi, out = set(), []
	for w in ws:
		out.append(frozenset(hi))
		op, rs, rt = w >> 26, (w >> 21) & 31, (w >> 16) & 31
		if op == 0x0f:
			(hi.add if 0x8000 <= (w & 0xffff) < 0x8020 else hi.discard)(rt)
			continue
		if op in (1, 2, 3, 4, 5, 6, 7) or (op in MEM_OPS and op >= 0x28):
			continue
		dst = rt if op else (w >> 11) & 31
		if op in (0x09, 0x0d) and rs in hi and dst == rs:
			continue
		hi.discard(dst)
	return out


def hidden_constants(a, b, deltas):
	"""Same-shape words whose register-relative immediate differs by a non-relocation amount."""
	ha, hb = lui_regs(a), lui_regs(b)
	for i, (x, y) in enumerate(zip(a, b)):
		if x == y or x >> 16 != y >> 16:
			continue
		op, rs = x >> 26, (x >> 21) & 31
		if op not in MASK_IMM or rs in (0, 29) or rs in ha[i] or rs in hb[i]:
			continue
		sx, sy = x & 0xffff, y & 0xffff
		sx, sy = (sx - 0x10000 if sx & 0x8000 else sx), (sy - 0x10000 if sy & 0x8000 else sy)
		if op == 0x0d:
			sx, sy = x & 0xffff, y & 0xffff
		if sy - sx not in deltas:
			return True
	return False


def bodies(base, words, starts):
	end = base + 4 * len(words)
	out = {}
	for i, a in enumerate(starts):
		b = starts[i + 1] if i + 1 < len(starts) else end
		lo, hi = (a - base) // 4, (b - base) // 4
		out[a] = words[lo:hi]
	return out


def abs_refs(ws):
	"""Absolute addresses in instruction order: (index, address)."""
	hi = {}
	refs = []
	for i, w in enumerate(ws):
		op = w >> 26
		rs, rt, imm = (w >> 21) & 31, (w >> 16) & 31, w & 0xffff
		simm = imm - 0x10000 if imm & 0x8000 else imm
		if op == 0x0f:
			hi[rt] = imm << 16
			continue
		if op in (0x09, 0x0d) or op in MEM_OPS:
			if rs in hi:
				a = (hi[rs] + (imm if op == 0x0d else simm)) & 0xffffffff
				if 0x80000000 <= a < 0x80200000:
					refs.append((i, a))
		if op == 3:
			refs.append((i, 0x80000000 | ((w & 0x3ffffff) << 2)))
		if op not in MEM_OPS and op not in (2, 3, 1, 4, 5, 6, 7) and op != 0x2b:
			# any other write to a tracked register drops it
			dst = rt if op else (w >> 11) & 31
			if op in (0x09, 0x0d) and dst == rs:
				continue
			hi.pop(dst, None)
	return refs


def symbols(prefix):
	d = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'decomp', 'symbols')
	names, funcs = {}, set()
	for f in sorted(os.listdir(d)):
		if not f.endswith('.tsv'):
			continue
		for line in open(os.path.join(d, f)):
			if line.startswith('#') or not line.strip():
				continue
			cols = line.rstrip('\n').split('\t')
			a = cols[0]
			if prefix:
				if not a.startswith(prefix):
					continue
				a = a[len(prefix):]
			elif '@' in a:
				continue
			try:
				a = int(a, 16)
			except ValueError:
				continue
			names.setdefault(a, cols[1])
			if len(cols) > 2 and cols[2] == 'f':
				funcs.add(a)
	return names, funcs


def main():
	pal_path, oth_path, out = sys.argv[1:4]
	names, _ = symbols(sys.argv[4] if len(sys.argv) > 4 else '')
	os.makedirs(out, exist_ok=True)
	pb, pw, pr, pm = load(pal_path, out, 'pal')
	ob, ow, orr, om = load(oth_path, out, 'other')
	pf = functions(pr, os.path.join(out, 'pal.afl.json'), pm)
	of = functions(orr, os.path.join(out, 'other.afl.json'), om)
	pf = jal_starts(pf, pb, pw, pm is not None)
	of = jal_starts(of, ob, ow, om is not None)
	P, O = bodies(pb, pw, pf), bodies(ob, ow, of)
	pn = {a: tuple(map(norm, ws)) for a, ws in P.items()}
	on = {a: tuple(map(norm, ws)) for a, ws in O.items()}
	pc = Counter(pn.values())
	oc = Counter(on.values())
	oidx = {v: a for a, v in on.items() if oc[v] == 1}
	match = {}
	for a, v in pn.items():
		if pc[v] == 1 and v in oidx:
			match[a] = oidx[v]
	# order-preserving fill: unmatched runs between two anchors with equal length pair up
	pal_sorted, oth_sorted = pf, of
	oth_pos = {a: i for i, a in enumerate(oth_sorted)}
	anchors = sorted((pa, oa) for pa, oa in match.items())
	# drop anchors that break the order
	mono, last = [], -1
	for pa, oa in anchors:
		if oth_pos[oa] > last:
			mono.append((pa, oa))
			last = oth_pos[oa]
	match = dict(mono)
	pal_pos = {a: i for i, a in enumerate(pal_sorted)}
	bounds = [(-1, -1)] + [(pal_pos[p], oth_pos[o]) for p, o in mono] + [(len(pal_sorted), len(oth_sorted))]
	changed = set()
	for (p0, o0), (p1, o1) in zip(bounds, bounds[1:]):
		ps, os_ = pal_sorted[p0 + 1:p1], oth_sorted[o0 + 1:o1]
		if ps and len(ps) == len(os_):
			for a, b in zip(ps, os_):
				match[a] = b
				changed.add(a)
		elif ps and os_:
			# greedy by best similarity of normalised words
			used = set()
			for a in ps:
				best, score = None, 0.5
				for b in os_:
					if b in used:
						continue
					x, y = pn[a], on[b]
					s = sum(1 for i, j in zip(x, y) if i == j) / max(len(x), len(y), 1)
					if s > score:
						best, score = b, s
				if best is not None:
					match[a] = best
					used.add(best)
					changed.add(a)
	rows = []
	for a in pal_sorted:
		if a in match:
			b = match[a]
			if P[a] == O[b]:
				st = 'identical'
			elif pn[a] == on[b]:
				st = 'relocated'
			else:
				st = 'changed'
			rows.append((a, b, len(P[a]) * 4, len(O[b]) * 4, st))
		else:
			rows.append((a, None, len(P[a]) * 4, 0, 'pal-only'))
	# a register-relative immediate (addiu / ori / load / store off a non-lui base) that
	# differs by something other than a relocation delta is a retuned constant (e.g. `y + 0x55`)
	reloc = Counter()
	for a, b, _, _, st in rows:
		if st in ('identical', 'relocated'):
			for (_, x), (_, y) in zip(abs_refs(P[a]), abs_refs(O[b])):
				reloc[y - x] += 1
	deltas = {d for d, n in reloc.items() if n >= 2}
	for k, (a, b, s1, s2, st) in enumerate(rows):
		if st == 'relocated' and hidden_constants(P[a], O[b], deltas):
			rows[k] = (a, b, s1, s2, 'changed')
	matched_o = set(match.values())
	for b in oth_sorted:
		if b not in matched_o:
			rows.append((None, b, 0, len(O[b]) * 4, 'other-only'))
	with open(os.path.join(out, 'functions.tsv'), 'w') as f:
		f.write('# pal\tother\tpal_size\tother_size\tstatus\tname\n')
		for a, b, s1, s2, st in rows:
			f.write('%s\t%s\t0x%x\t0x%x\t%s\t%s\n' % (hex(a) if a else '-', hex(b) if b else '-', s1, s2, st, names.get(a, '')))
	import difflib
	votes = defaultdict(Counter)
	for a, b, _, _, st in rows:
		if st in ('identical', 'relocated'):
			ra, rb = abs_refs(P[a]), abs_refs(O[b])
			if [i for i, _ in ra] == [i for i, _ in rb]:
				for (_, x), (_, y) in zip(ra, rb):
					votes[x][y] += 1
		elif st == 'changed' and (pm is not None or a < DATA_FROM):
			# pair the references inside the runs of equal normalised words
			rb = dict(abs_refs(O[b]))
			sm = difflib.SequenceMatcher(None, pn[a], on[b], autojunk=False)
			eq = [(i1, i2, j1) for t, i1, i2, j1, _ in sm.get_opcodes() if t == 'equal']
			for i, x in abs_refs(P[a]):
				for i1, i2, j1 in eq:
					if i1 <= i < i2 and j1 + i - i1 in rb:
						votes[x][rb[j1 + i - i1]] += 1
	with open(os.path.join(out, 'globals.tsv'), 'w') as f:
		f.write('# pal\tother\tdelta\tvotes\talternatives\tname\n')
		for x in sorted(votes):
			(y, n), *rest = votes[x].most_common()
			alt = ','.join('%s:%d' % (hex(z), m) for z, m in rest)
			f.write('%s\t%s\t%+d\t%d\t%s\t%s\n' % (hex(x), hex(y), y - x, n, alt, names.get(x, '')))
	if pm is None:
		# the EXE's code ends at 0x80051270 (docs/decomp ranges); r2 also "finds" functions in the data after it
		# the first paired row from the data start on (an older build may not pair 0x80051270 itself)
		start = next(r for r in rows if r[0] >= DATA_FROM and r[1] is not None)
		data_blocks(pb, pw, ob, ow, start[0], start[1], os.path.join(out, 'data.tsv'))
	st = Counter(r[4] for r in rows)
	print(dict(st))


def data_blocks(pb, pw, ob, ow, pal_from, oth_from, path):
	"""Align the data after the last identical / relocated function (pointer-like words compare equal)."""
	import difflib

	def n(w):
		return 0x80000000 if 0x80010000 <= w < 0x80200000 else w
	i0, j0 = (pal_from - pb) // 4, (oth_from - ob) // 4
	P, O = pw[i0:], ow[j0:]
	sm = difflib.SequenceMatcher(None, [n(x) for x in P], [n(x) for x in O], autojunk=False)
	with open(path, 'w') as f:
		f.write('# tag\tpal_start\tpal_end\tother_start\tother_end\tdelta\n')
		for tag, a1, a2, b1, b2 in sm.get_opcodes():
			pa, po = pb + 4 * (i0 + a1), ob + 4 * (j0 + b1)
			f.write('%s\t%s\t%s\t%s\t%s\t%+d\n' % (tag, hex(pa), hex(pb + 4 * (i0 + a2)), hex(po),
				hex(ob + 4 * (j0 + b2)), po - pa))


if __name__ == '__main__':
	main()
