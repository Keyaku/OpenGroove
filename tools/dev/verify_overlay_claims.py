#!/usr/bin/env python3
"""Re-read the numeric claims of .claude/docs/decomp/overlays.md, overlay_*.md and mechanics/FrontEnd.md from the disc.

usage: verify_overlay_claims.py [DIR]   (DIR holds the unpacked tree:
       DIR/bin1/BIN1/*.DBI, DIR/bin1/SCES_013.13, DIR/stage/STAGEE/ST_*.DFS; default proprietary/re/overlays)

Extract them with:  7z x -oDIR/bin1 "<iso>" 'BIN1/*' 'SCES_013.13'   and   7z x -oDIR/stage "<iso>" 'STAGEE/*'
Exits 1 and prints every claim that does not hold.  Reads game data, prints only numbers and booleans.
"""
import os
import struct
import sys

LOAD = 0x8009cca8
STAGE_BASE = 0x801e1828
NAMES = ['GAME', 'VIEW', 'SELECT', 'SELECT2P', 'ENDING', 'ADVER']
HEADERS = {  # index: (copy, zero)
	'GAME': (0x1, 0x13a547), 'VIEW': (0x3285, 0x13a8c3), 'SELECT': (0x8bdd, 0x124fec),
	'SELECT2P': (0x67dd, 0x125023), 'ENDING': (0x2276, 0xf4252), 'ADVER': (0x135dd, 0xf4324),
}
STAGES = ['HEAT', 'STRI', 'FRIE', 'HAM', 'KERY', 'SYOW', 'PINK', 'KITY', 'HIRO', 'GAS', 'KAPO', 'ROBO']
MODE_OVERLAY = {1: 'ADVER', 2: 'ADVER', 3: 'ADVER', 4: 'ADVER', 5: 'ADVER', 6: 'ADVER', 9: 'ADVER', 10: 'ADVER',
	11: 'SELECT', 12: 'SELECT', 15: 'SELECT2P', 16: 'SELECT2P', 19: 'ADVER', 20: 'ADVER',
	25: 'ENDING', 26: 'ENDING', 27: 'ADVER', 28: 'ADVER'}
bad = []


def check(cond, msg):
	if not cond:
		bad.append(msg)


def main():
	root = sys.argv[1] if len(sys.argv) > 1 else 'proprietary/re/overlays'
	exe = open(os.path.join(root, 'bin1/SCES_013.13'), 'rb').read()

	def ram(a, n):
		o = a - 0x80010000 + 0x800
		return exe[o:o + n]

	def u32(a):
		return struct.unpack('<I', ram(a, 4))[0]

	img = {}
	for n in NAMES:
		d = open(os.path.join(root, 'bin1/BIN1/%s.DBI' % n), 'rb').read()
		check(d[:4] == b'DBI_', n + ' magic')
		copy, zero = struct.unpack_from('<II', d, 4)
		check((copy, zero) == HEADERS[n], '%s header %#x %#x' % (n, copy, zero))
		check(copy == len(d) - 12, n + ' copy == filesize - 12')
		img[n] = d[12:12 + copy]
	# VIEW BSS ends where the slot overlay starts
	check(LOAD + HEADERS['VIEW'][0] + HEADERS['VIEW'][1] == 0x801da7f0, 'VIEW bss end')
	# loader: name table of six pointers at 0x80055960
	for i, nm in enumerate(NAMES):
		p = u32(0x80055960 + 4 * i)
		s = ram(p, 20).split(b'\0')[0].decode()
		check(s == 'bin1\\%s.dbi' % nm.lower(), 'name table %d: %s' % (i, s))
	# mode table prologues
	for mode, nm in MODE_OVERLAY.items():
		a = u32(0x80051c48 + 4 * mode)
		o = a - LOAD
		check(0 <= o < len(img[nm]), 'mode %d address %#x outside %s' % (mode, a, nm))
		w = struct.unpack_from('<I', img[nm], o)[0]
		check((w & 0xffff8000) == 0x27bd8000, 'mode %d %s first word %#x is not addiu sp,sp,-N' % (mode, nm, w))
	# stage overlays
	for sid, code in enumerate(STAGES):
		d = open(os.path.join(root, 'stage/STAGEE/ST_%s.DFS' % code), 'rb').read()
		off, size = struct.unpack_from('<II', d, 8)
		e = d[off:off + size]
		copy, zero, tag = struct.unpack_from('<III', e, 4)
		check(tag == 0x26 + sid, '%s tag %#x' % (code, tag))
		for tbl in (0x8005901c, 0x80056dd0):
			a = u32(tbl + 4 * sid)
			check(STAGE_BASE <= a < STAGE_BASE + copy, '%s entry %#x outside its overlay' % (code, a))
	# 1P roster / 2P tables
	sel = img['SELECT']
	check(list(sel[0x800a5628 - LOAD:0x800a5628 - LOAD + 14]) == [0, 2, 1, 3, 4, 5, 8, 6, 9, 7, 10, 11, 12, 13], 'SELECT slot table')
	s2 = img['SELECT2P']
	t = lambda a, n: list(s2[a - LOAD:a - LOAD + n])
	check(t(0x800a32a4, 14) == [0, 2, 1, 3, 4, 5, 7, 9, 6, 8, 10, 11, 12, 13], 'SELECT2P id->pos')
	check(t(0x800a3304, 14) == [10, 0, 2, 1, 3, 4, 11, 12, 5, 8, 6, 9, 7, 13], 'SELECT2P cell->dancer')
	check(t(0x800a3314, 12) == [0, 2, 1, 3, 4, 5, 8, 6, 9, 7, 10, 11], 'SELECT2P pos->stage')
	# ending movie table
	adv = img['ADVER']
	want = ['HEAT', 'STRI', 'FRIE', 'HAM', 'KELY', 'SOTY', 'PINK', 'KITY', 'HIRO', 'GAS', 'CAPO']
	for i, w in enumerate(want):
		p, f = struct.unpack_from('<II', adv, 0x800ae2bc - LOAD + 8 * i)
		o = p - LOAD
		s = adv[o:adv.index(b'\0', o)].decode()
		check(s == '\\STR\\%s_END.STR;1' % w, 'ending movie %d: %s' % (i, s))
	# option screen constants
	rc = lambda a, n: struct.unpack_from('<%dI' % n, adv, a - LOAD)
	check(list(rc(0x800af078, 6)) == [2, 2, 0x80, 0xc, 0x1001, 0x25], 'sound row counts')
	check(list(rc(0x800af0e8, 2)) == [3, 2], 'game row counts')
	for m in bad:
		print('FAIL', m)
	print('%d problem(s)' % len(bad) if bad else 'all overlay claims hold')
	sys.exit(1 if bad else 0)


main()
