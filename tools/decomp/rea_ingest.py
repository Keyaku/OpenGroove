#!/usr/bin/env python3
"""Split a saved REA batch_decompile result into one raw .c file per function.

usage: rea_ingest.py RESULT.json OUTDIR

Writes OUTDIR/<addr>.c with Ghidra's pseudocode, unedited. The output is
derived from the game binary: keep OUTDIR under git-ignored proprietary/.
"""
import json
import sys


def main():
	src, out = sys.argv[1], sys.argv[2]
	items = json.load(open(src))['normalized_result']['items']
	ok = 0
	for it in items:
		if it.get('status') != 'ok' or not it.get('pseudocode'):
			print('skip', it.get('address'), it.get('status'))
			continue
		name = it['address'].replace('0x', '')
		open('%s/%s.c' % (out, name), 'w').write(it['pseudocode'])
		ok += 1
	print('wrote', ok, 'of', len(items))


main()
