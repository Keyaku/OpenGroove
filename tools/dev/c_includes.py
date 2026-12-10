#!/usr/bin/env python3
"""Orders each run of #include lines in five groups, each sorted and one blank line from the next: the unit's own header, the C
standard headers, other system headers, other libraries' (SDL3, Vulkan, glslang, Lua), the project's own; changing nothing else.

c_includes.py [--check] FILE...   rewrites the files; --check only lists those it would change (exit 1).

A run is consecutive #include and blank lines; an #if or any other line ends it, so a conditional block stays where it is
(placed by hand at the end of its group). Left as they are: a run right after a #define (the macro configures the headers
that follow it, as VK_NO_PROTOTYPES does) and a run with a comment line inside (reported).
"""
import os
import re
import sys

STD = set('assert complex ctype errno fenv float inttypes iso646 limits locale math setjmp signal stdalign stdarg stdatomic '
	'stdbool stddef stdint stdio stdlib stdnoreturn string tgmath threads time uchar wchar wctype'.split())
LIB_PREFIX = ('SDL3/', 'vulkan/', 'glslang/', 'lua', 'lauxlib', 'lualib', 'luaconf', 'GLES', 'GL/', 'EGL/', 'KHR/', 'Foundation/',
	'UIKit/', 'AVFoundation/', 'GameController/', 'Metal', 'QuartzCore/', 'CoreFoundation/', 'AudioToolbox/', 'jni.h')
INC = re.compile(r'^\s*#\s*(include|import)\s*([<"])([^>"]+)[>"]')


def group(path, own, quote, name):
	if quote == '"' and os.path.basename(name) == own:
		return 0
	base = name.split('/')[-1]
	if quote == '<' and '/' not in name and base.endswith('.h') and base[:-2] in STD:
		return 1
	if name.startswith(LIB_PREFIX) or os.path.basename(name).startswith(('lua', 'lauxlib', 'lualib')) or 'third_party/' in name:
		return 3
	if quote == '<':
		return 2
	return 4


def fix(path):
	src = open(path, encoding='utf-8').read().split('\n')
	stem, ext = os.path.splitext(os.path.basename(path))
	own = stem + '.h' if ext in ('.c', '.m') else None
	out, i, skipped = [], 0, []
	while i < len(src):
		if not INC.match(src[i]):
			out.append(src[i])
			i += 1
			continue
		j = i
		while j < len(src):
			if INC.match(src[j]) or src[j].strip() == '':
				j += 1
				continue
			if src[j].lstrip().startswith(('//', '/*')):   # a comment inside the run only when an include follows it
				k = j
				while k < len(src) and (src[k].strip() == '' or src[k].lstrip().startswith(('//', '/*', '*'))):
					k += 1
				if k < len(src) and INC.match(src[k]):
					j = k
					continue
			break
		while j > i and src[j - 1].strip() == '':
			j -= 1
		run = src[i:j]
		incs = [l for l in run if INC.match(l)]
		if i > 0 and src[i - 1].lstrip().startswith('#define'):
			out.extend(run)
			i = j
			continue
		if any(l.lstrip().startswith(('//', '/*', '*')) for l in run):
			skipped.append(i + 1)
			out.extend(run)
			i = j
			continue
		groups = [[] for _ in range(5)]
		for l in incs:
			m = INC.match(l)
			groups[group(path, own, m.group(2), m.group(3))].append(l)
		new = []
		for g in groups:
			if g:
				if new:
					new.append('')
				new.extend(sorted(dict.fromkeys(g), key=lambda l: INC.match(l).group(3).lower()))
		out.extend(new)
		i = j
	text = '\n'.join(out)
	changed = text != '\n'.join(src)
	return text, changed, skipped


def main():
	check = sys.argv[1] == '--check'
	files = sys.argv[2:] if check else sys.argv[1:]
	n = 0
	for f in files:
		text, changed, skipped = fix(f)
		for line in skipped:
			print(f"{f}:{line}: a run with a comment, left as it is")
		if changed:
			n += 1
			if check:
				print(f"{f}: out of order")
			else:
				open(f, 'w', encoding='utf-8').write(text)
	print(f"{n} file(s) {'out of order' if check else 'reordered'}")
	return 1 if check and n else 0


if __name__ == '__main__':
	sys.exit(main())
