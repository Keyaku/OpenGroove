#!/usr/bin/env python3
"""Apply decomp/symbols/*.tsv and type renames to raw Ghidra pseudocode.

usage: [OVERLAY=ADVER] decomp_clean.py RAWDIR OUTDIR [SYMBOLS.tsv ...]

Reads RAWDIR/<addr>.c, writes OUTDIR/<addr>.c with Ghidra's undefined/uint
types mapped to the u8..s32 names of decomp/psx.h, FUN_xxxxxxxx / DAT_xxxxxxxx
replaced by the symbol table's names (g_<addr> when unnamed), and warning
comments dropped.  Output is derived from the binary: keep it under proprietary/.
"""
import glob
import os
import re
import sys

TYPES = [
	(r'\bundefined8\b', 'u64'), (r'\bundefined4\b', 'u32'), (r'\bundefined2\b', 'u16'),
	(r'\bundefined1\b', 'u8'), (r'\bundefined\b', 'u8'), (r'\buint\b', 'u32'),
	(r'\bushort\b', 'u16'), (r'\bbyte\b', 'u8'), (r'\bulonglong\b', 'u64'),
	(r'\blonglong\b', 's64'), (r'\bint\b', 's32'), (r'\bshort\b', 's16'),
	(r'\bchar\b', 's8'),
]


def load_symbols(paths):
	sym = {}
	for p in paths:
		if not os.path.exists(p):
			continue
		for line in open(p):
			if line.startswith('#') or not line.strip():
				continue
			f = line.rstrip('\n').split('\t')
			if len(f) >= 2:
				key = f[0].lower()
				if '@' in key:  # overlay-local row `<OVERLAY>@0xaddr`: only loaded when OVERLAY=<name> is set
					ov, key = key.split('@', 1)
					if os.environ.get('OVERLAY', '').lower() != ov:
						continue
				sym[key.replace('0x', '')] = f[1]
	return sym


def clean(text, sym):
	text = re.sub(r'/\* WARNING:.*?\*/\s*', '', text, flags=re.S)
	text = re.sub(r'\n\s*/\* WARNING: .*?\*/', '', text, flags=re.S)

	def fun(m):
		a = m.group(1).lower()
		return sym.get(a, 'fn_' + a)

	def dat(m):
		a = m.group(2).lower()
		if m.group(1) == 'LAB':
			return 'L_' + a
		return sym.get(a, 'g_' + a)

	text = re.sub(r'\bFUN_([0-9a-fA-F]{8})\b', fun, text)
	# overlays (psx_blob_to_elf.py): calls into the EXE come out as func_0x<addr>, overlay entries as f_<addr>
	text = re.sub(r'\bfunc_0x([0-9a-fA-F]{8})\b', fun, text)
	text = re.sub(r'\bf_([0-9a-fA-F]{8})\b', lambda m: sym.get(m.group(1).lower(), 'ov_' + m.group(1).lower()), text)
	text = re.sub(r'\b(_?(?:DAT|PTR_DAT|UNK|PTR_FUN|LAB|SUB))_([0-9a-fA-F]{8})\b', dat, text)
	for pat, rep in TYPES:
		text = re.sub(pat, rep, text)
	return text


def main():
	raw, out = sys.argv[1], sys.argv[2]
	os.makedirs(out, exist_ok=True)
	sym = load_symbols(sys.argv[3:] or sorted(glob.glob('decomp/symbols/*.tsv')))
	n = 0
	for f in sorted(glob.glob(raw + '/*.c')):
		t = clean(open(f).read(), sym)
		open(os.path.join(out, os.path.basename(f)), 'w').write(t)
		n += 1
	print('cleaned', n, 'files,', len(sym), 'symbols')


main()
