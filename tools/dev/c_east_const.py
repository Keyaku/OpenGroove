#!/usr/bin/env python3
"""Moves every `const` that stands left of its type to its right (`const char *p` -> `char const *p`), changing nothing else.

c_east_const.py [--check] FILE...   rewrites the files; --check only lists those it would change (exit 1)."""
import re
import sys

TOK = re.compile(r'''(?P<ws>(?:[ \t\r\n]|\\\n)+)|(?P<com>/\*.*?\*/|//[^\n]*)|(?P<str>(?:u8|[LuU])?"(?:\\.|[^"\\\n])*"|[LuU]?'(?:\\.|[^'\\\n])*')|(?P<id>[A-Za-z_]\w*)|(?P<num>\.?\d(?:[eEpP][+-]|[\w.])*)|(?P<p>.)''', re.S)
BUILTIN = {'unsigned', 'signed', 'long', 'short', 'int', 'char', 'double', 'float', 'void', 'bool', '_Bool'}
STORAGE = {'static', 'extern', 'inline', 'typedef', 'register', '_Thread_local', 'volatile', 'const', 'return', 'sizeof', 'else', 'do', 'restrict'}


def convert(s):
	t = [[m.lastgroup, m.group()] for m in TOK.finditer(s)]
	i = 0
	while i < len(t):
		if t[i] != ['id', 'const']:
			i += 1
			continue
		p = i - 1
		while p >= 0 and t[p][0] in ('ws', 'com'):
			p -= 1
		if p >= 0 and (t[p][1] in ('*', ']') or t[p][1] in (')', '}') and '\n' not in ''.join(x[1] for x in t[p + 1:i])
				or (t[p][0] == 'id' and t[p][1] not in STORAGE and '\n' not in ''.join(x[1] for x in t[p + 1:i]))) and not (p > 0 and t[p - 1][1] == '#'):
			i += 1   # right of something already
			continue

		def nxt(k):
			k += 1
			while k < len(t) and t[k][0] in ('ws', 'com'):
				k += 1
			return k
		a = e = nxt(i)
		if t[a][1] in ('static', 'extern', 'volatile'):
			a = e = nxt(a)
		if t[a][1] in ('struct', 'union', 'enum'):
			e = nxt(a)
			b = nxt(e) if t[e][0] == 'id' else e
			if t[b][1] == '{':
				d = 0
				e = b
				while True:
					d += (t[e][1] == '{') - (t[e][1] == '}')
					if d == 0:
						break
					e += 1
		elif t[a][1] in BUILTIN:
			while t[nxt(e)][1] in BUILTIN:
				e = nxt(e)
		elif t[a][1] in ('__typeof__', 'typeof'):
			e, d = nxt(a), 0
			while True:
				d += (t[e][1] == '(') - (t[e][1] == ')')
				if d == 0:
					break
				e += 1
		elif t[a][0] != 'id':
			i += 1
			continue
		t.insert(e + 1, ['id', 'const'])
		t.insert(e + 1, ['ws', ' '])
		del t[i]
		e -= 1
		if t[i][0] == 'ws':
			del t[i]
			e -= 1
		if not any(x[1] == '{' for x in t[i:e + 1]):
			i = e + 3   # past the const as it stands now; a struct's members are looked at too
	return ''.join(x[1] for x in t)


def main():
	check, bad = '--check' in sys.argv, 0
	for p in [a for a in sys.argv[1:] if not a.startswith('--')]:
		s = open(p, encoding='utf-8', newline='').read()
		r = convert(s)
		toks = lambda x: sorted(m.group() for m in TOK.finditer(x) if m.lastgroup not in ('ws',))
		if toks(s) != toks(r):
			print('%s: the tokens differ, left alone' % p)
			bad = 1
			continue
		if r != s:
			if check:
				print('%s: const left of a type' % p)
				bad = 1
			else:
				open(p, 'w', encoding='utf-8', newline='').write(r)
	sys.exit(bad)


main()
