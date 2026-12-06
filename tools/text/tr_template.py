#!/usr/bin/env python3
"""The port's translatable strings: every upper-case string literal of the files that build its lists, dialogs and menus
(engine/src/app/options.c, slot_screen.c, option_page.c, engine/src/game/pause.c, engine/scripts/menus/*.lua),
written as `KEY=` lines (engine/scripts/lang/template.txt). Copy it to f.txt / g.txt / i.txt / s.txt and fill the text in
(.claude/docs/engine/LANGUAGES.md); existing entries of an output file are kept.

usage: tools/text/tr_template.py [OUT]   (default engine/scripts/lang/template.txt)"""
import glob
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
FILES = [f'engine/src/app/{n}' for n in ('options.c', 'slot_screen.c', 'option_page.c')] + ['engine/src/game/pause.c']
FILES += sorted(os.path.relpath(p, ROOT) for p in glob.glob(os.path.join(ROOT, 'engine/scripts/menus/*.lua')))
LIT = re.compile(r'"([A-Z][A-Z0-9 ()/:.,+&%?!\'-]*[A-Z0-9)?!.])"|"([A-Z])"')


def main():
	out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'engine/scripts/lang/template.txt')
	keys = {}
	for f in FILES:
		for line in open(os.path.join(ROOT, f), encoding='utf-8'):
			if line.lstrip().startswith(('--', '//', '*', '/*')):
				continue
			for m in LIT.finditer(line):
				k = m.group(1) or m.group(2)
				if len(k) > 1 and re.search(r'[A-Z]{2}', k):
					keys.setdefault(k, None)
	old = {}
	if os.path.exists(out):
		for line in open(out, encoding='utf-8'):
			if '=' in line and not line.startswith('#'):
				k, v = line.rstrip('\n').split('=', 1)
				old[k] = v
	with open(out, 'w', encoding='utf-8') as fh:
		fh.write('# KEY=TEXT, the key the English text; write the text as usual (UTF-8, any case, accents): the engine converts it to the font\'s codes.\n')
		for k in sorted(set(keys) | set(old)):
			fh.write(f'{k}={old.get(k, "")}\n')
	print(f'{len(keys)} strings -> {out}')


if __name__ == '__main__':
	main()
