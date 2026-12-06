#!/usr/bin/env python3
"""Puts every if / else / for / while / do body in braces on lines of its own, changing nothing else of a C file's layout.

c_braces.py [--check] FILE...   rewrites the files; --check only lists those it would change (exit 1).
A function with a preprocessor line inside a statement is left as it is and reported. Macro bodies are not touched.
The result's tokens are the source's with braces added: anything else is an error and the file is left alone."""
import re
import sys

TOK = re.compile(r'''(?P<ws>[ \t\r\n]+)|(?P<com>/\*.*?\*/|//[^\n]*)|(?P<str>(?:u8|[LuU])?"(?:\\.|[^"\\\n])*"|[LuU]?'(?:\\.|[^'\\\n])*')|(?P<id>[A-Za-z_]\w*)|(?P<num>\.?\d(?:[eEpP][+-]|[\w.])*)|(?P<p>.)''', re.S)
PP = re.compile(r'[ \t]*#(?:[^\n\\/]|\\\n|\\.|/\*.*?\*/|/(?!\*))*', re.S)
CONTROL = {'if', 'for', 'while', 'do', 'switch'}


class Skip(Exception):
	pass


def tokenize(s):
	out, i, bol = [], 0, True
	while i < len(s):
		if bol:
			m = PP.match(s, i)
			if m:
				out.append(('pp', m.group(), i))
				i = m.end()
				bol = False
				continue
		m = TOK.match(s, i)
		k = m.lastgroup
		out.append((k, m.group(), i))
		i = m.end()
		if k == 'ws':
			bol = '\n' in m.group() if not bol else True
			if bol:   # the directive's own indentation stays with it
				tail = m.group().rsplit('\n', 1)[-1]
				if tail and re.match(r'#', s[i:i + 1] or ''):
					out[-1] = (k, m.group()[:len(m.group()) - len(tail)], out[-1][2])
					i -= len(tail)
		elif k != 'com':
			bol = False
	return out


def code(toks):
	return [t[1] for t in toks if t[0] not in ('ws', 'com')]


class File:
	def __init__(self, s):
		self.s = s
		self.t = tokenize(s)
		self.report = []

	def tabs(self, pos):
		"""The leading tabs of the line pos is on."""
		b = self.s.rfind('\n', 0, pos) + 1
		n = b
		while n < len(self.s) and self.s[n] == '\t':
			n += 1
		return n - b

	def gap(self, i):
		while i < len(self.t) and self.t[i][0] in ('ws', 'com', 'pp'):
			i += 1
		return i

	def inner(self, i):
		"""The next code token inside a statement: no directive may come before it."""
		j = self.gap(i)
		if any(self.t[k][0] == 'pp' for k in range(i, j)):
			raise Skip('a directive inside a statement')
		return j

	def close(self, i):
		"""The index after the bracket that closes the one at i."""
		d = 0
		while True:
			k, v, _ = self.t[i]
			if k == 'p':
				if v in '([{':
					d += 1
				elif v in ')]}':
					d -= 1
					if d == 0:
						return i + 1
			i += 1

	# a statement: dict with kind, a (first token), b (after the last), and its parts
	def stmt(self, i):
		k, v, _ = self.t[i]
		if v == '{':
			return self.block(i)
		if k == 'id' and v in ('if', 'for', 'while', 'switch'):
			h = self.close(self.inner(i + 1))
			body = self.stmt(self.inner(h))
			r = dict(kind='ctl', word=v, a=i, h=h, body=body, b=body['b'], els=None)
			if v == 'if':
				j = self.gap(body['b'])
				if j < len(self.t) and self.t[j][1] == 'else':
					self.inner(body['b'])
					e = self.stmt(self.inner(j + 1))
					r.update(els=e, ekw=j, b=e['b'])
			return r
		if v == 'do' and k == 'id':
			body = self.stmt(self.inner(i + 1))
			w = self.inner(body['b'])
			assert self.t[w][1] == 'while'
			e = self.inner(self.close(self.inner(w + 1)))
			assert self.t[e][1] == ';'
			return dict(kind='do', a=i, h=i + 1, body=body, w=w, b=e + 1)
		if k == 'id' and v in ('case', 'default'):
			j = i
			q = 0
			while True:
				j += 1
				if self.t[j][1] in '([' and self.t[j][0] == 'p':
					j = self.close(j)
				if self.t[j][1] == '?':
					q += 1
				if self.t[j][1] == ':':
					if not q:
						return dict(kind='label', a=i, b=j + 1)
					q -= 1
		if k == 'id':
			j = self.gap(i + 1)
			if self.t[j][1] == ':' and v not in ('default',):
				return dict(kind='label', a=i, b=j + 1)
		# a simple statement or a declaration, to its ';' (or a macro loop's block)
		j, eq, last = i, False, None
		while True:
			k, v, _ = self.t[j]
			if k == 'pp':
				if last == ')' and not eq:   # an X-macro's line, without a semicolon
					while self.t[j - 1][0] in ('ws', 'com', 'pp'):
						j -= 1
					return dict(kind='simple', a=i, b=j)
				raise Skip('a directive inside a statement')
			if k == 'p' and v == ';':
				return dict(kind='simple', a=i, b=j + 1)
			if k == 'p' and v == '{' and last == ')' and not eq:
				body = self.block(j)
				return dict(kind='ctl', word='macro', a=i, h=j, body=body, b=body['b'], els=None)
			if k == 'p' and v == '}':
				raise Skip('a statement without its end')
			if k == 'p' and v in '([{':
				j = self.close(j)
				last = self.t[j - 1][1]
				continue
			if v == '=' or v == 'return':
				eq = True
			if k not in ('ws', 'com'):
				last = v
			j += 1

	def block(self, i):
		items, j = [], i + 1
		while True:
			g = j
			j = self.gap(j)
			if self.t[j][1] == '}' and self.t[j][0] == 'p':
				return dict(kind='block', a=i, b=j + 1, items=items, tail=(g, j))
			st = self.stmt(j)
			items.append(((g, j), st))
			j = st['b']

	def text(self, a, b):
		return ''.join(t[1] for t in self.t[a:b])

	def raw(self, a, b, delta):
		"""The tokens' text, the lines after the first moved by delta tabs (strings have no newlines; directives stay)."""
		out = []
		for k, v, _ in self.t[a:b]:
			if k == 'pp' or delta == 0 or '\n' not in v:
				out.append(v)
				continue
			parts = v.split('\n')
			for n in range(1, len(parts)):
				p = parts[n]
				lastws = k == 'ws' and n < len(parts) - 1
				if lastws:
					continue
				if delta > 0:
					parts[n] = '\t' * delta + p
				else:
					c = len(p) - len(p.lstrip('\t'))
					parts[n] = p[min(c, -delta):]
			out.append('\n'.join(parts))
		return ''.join(out)

	def has_ctl(self, s):
		if s['kind'] in ('ctl', 'do'):
			return True
		return s['kind'] == 'block' and any(self.has_ctl(x) for _, x in s['items'])

	def lines(self, a, b):
		return '\n' in self.text(a, b)

	def emit(self, s, ind, trail=''):
		"""The statement's text from its first token, its first line at ind tabs. trail: the comment that followed it."""
		d = ind - self.tabs(self.t[s['a']][2])
		if s['kind'] in ('simple', 'label'):
			return self.raw(s['a'], s['b'], d) + trail
		if s['kind'] == 'block':
			return self.emit_block(s, ind, self.has_ctl(s)) + trail
		if s['kind'] == 'do':
			return 'do' + self.emit_body(s['h'], s['body'], ind, '') + ' ' + self.raw(s['w'], s['b'], d) + trail
		head = self.raw(s['a'], s['h'], d)
		if s['word'] == 'macro':
			return head + self.emit_block(s['body'], ind, True) + trail
		if s['els'] is None:
			t_in = trail if s['body']['kind'] != 'block' else ''
			return head + self.emit_body(s['h'], s['body'], ind, t_in) + ('' if t_in else trail)
		out = head
		between = self.text(s['body']['b'], s['ekw'])
		com = between.strip()
		out += self.emit_body(s['h'], s['body'], ind, ('   ' + com) if com and s['body']['kind'] != 'block' else '')
		if com and s['body']['kind'] == 'block':   # a comment of its own between } and else
			out += self.raw(s['body']['b'], s['ekw'], d) + 'else'
		else:
			out += ' else'
		e = s['els']
		if e['kind'] == 'ctl' and e['word'] == 'if':
			g = self.text(s['ekw'] + 1, e['a'])
			if g.strip():
				raise Skip('a comment between else and if')
			return out + ' ' + self.emit_at(e, ind, trail)
		t_in = trail if e['kind'] != 'block' else ''
		return out + self.emit_body(s['ekw'] + 1, e, ind, t_in) + ('' if t_in else trail)

	def emit_at(self, s, ind, trail):
		return self.emit(s, ind, trail)

	def emit_body(self, h, body, ind, trail):
		"""A control statement's body: ' {', its lines, '}'. h: the index after the header."""
		g = self.text(h, body['a'])
		com = g.strip()
		if body['kind'] == 'block':
			pre = ('   ' + com + '\n' + '\t' * ind if com else ' ')
			return pre + self.emit_block(body, ind, True)
		lead = ''
		if com:
			first = g.split('\n', 1)[0].strip()
			if first and g.lstrip(' \t').startswith(first) and com == first:
				lead = '   ' + com   # on the header's line
			else:
				rest = self.raw(h, body['a'], ind + 1 - self.tabs(self.t[body['a']][2]))
				return ' {' + rest.rstrip(' \t') + '\t' * (ind + 1) + self.emit(body, ind + 1, trail) + '\n' + '\t' * ind + '}'
		if body['kind'] == 'simple' and self.text(body['a'], body['b']) == ';':
			self.report.append('an empty body at offset %d' % self.t[body['a']][2])
			return ' {' + lead + '\n' + '\t' * (ind + 1) + ';' + trail + '\n' + '\t' * ind + '}'
		return ' {' + lead + '\n' + '\t' * (ind + 1) + self.emit(body, ind + 1, trail) + '\n' + '\t' * ind + '}'

	def emit_block(self, s, ind, opened):
		"""A block at ind; opened: its braces on lines of their own even when the source has it on one."""
		one = not self.lines(s['a'], s['b'])
		if one and not opened:
			return self.raw(s['a'], s['b'], 0)
		if not s['items'] and one:
			return self.raw(s['a'], s['b'], 0)
		out = '{'
		d = ind - self.tabs(self.t[s['a']][2])
		close_tabs = self.tabs(self.t[s['b'] - 1][2])
		if self.lines(*s['tail']) or any(self.lines(*g) for g, _ in s['items']):
			d = ind - close_tabs if self.lines(*s['tail']) else d
		cur = ind + 1
		case_line = False
		n = len(s['items'])
		taken = 0   # tokens of the next gap already written (a trailing comment)
		for q, ((ga, gb), st) in enumerate(s['items']):
			ga = max(ga, taken)
			g = self.raw(ga, gb, d)
			prev = s['items'][q - 1][1] if q else None
			if self.lines(ga, gb):
				last = g.rsplit('\n', 1)[-1]
				if last.strip() == '':
					cur = len(last) - len(last.lstrip('\t'))
					case_line = False
				out += g
			else:
				com = g.strip()
				# the case line with a control statement in it opens out from the label on
				run_ctl = False
				if prev is None or prev['kind'] == 'label':
					for r in range(q, n):
						if r > q and self.lines(*s['items'][r][0]):
							break
						run_ctl |= self.has_ctl(s['items'][r][1])
				force = prev is None or self.has_ctl(st) or (prev is not None and self.has_ctl(prev)) or run_ctl
				if st['kind'] == 'label' and prev is not None and prev['kind'] == 'label':
					force = False
				if prev is not None and st['kind'] == 'block' and prev['kind'] == 'label':
					force = False
				if force:
					if prev is not None and case_line:
						cur += 1
						case_line = False
					out += ('   ' + com if com else '') + '\n' + '\t' * cur
				else:
					out += g
			if st['kind'] == 'label':
				case_line = True
			trail = ''
			na, nb = s['items'][q + 1][0] if q + 1 < n else s['tail']
			if self.has_ctl(st) and st['kind'] != 'block':
				# the comment on the statement's line
				k = na
				while k < nb and (self.t[k][0] == 'com' or (self.t[k][0] == 'ws' and '\n' not in self.t[k][1])):
					k += 1
				end = k >= nb or self.t[k][0] == 'ws'
				if end and any(self.t[x][0] == 'com' for x in range(na, k)) and (k < nb or nb == s['tail'][1]):
					lastb = st
					while lastb['kind'] in ('ctl', 'do'):
						lastb = lastb['els'] if lastb.get('els') else lastb['body']
					same = self.s.count('\n', self.t[st['a']][2], self.t[st['b'] - 1][2]) == 0
					shift = cur + 1 - self.tabs(self.t[st['a']][2]) if same else 0
					trail = self.raw(na, k, shift if '\n' in self.text(na, k) else 0)
					taken = k
			out += self.emit(st, cur, trail)
		ga, gb = max(s['tail'][0], taken), s['tail'][1]
		g = self.raw(ga, gb, d)
		if self.lines(ga, gb):
			out += g.rstrip('\t') + ('\t' * ind if g.rstrip('\t').endswith('\n') else g[len(g.rstrip('\t')):])
		else:
			out += ('   ' + g.strip() if g.strip() else '') + '\n' + '\t' * ind
		return out + '}'

	def run(self):
		out, i, d, last = [], 0, 0, None
		while i < len(self.t):
			k, v, pos = self.t[i]
			if k == 'p' and v == '{' and d == 0 and last == ')':
				try:
					b = self.block(i)
					if self.has_ctl(b) and not self.lines(b['a'], b['b']) and out and out[-1] == ' ':
						out[-1] = '\n'   # a one-line function opened out
					out.append(self.emit_block(b, 0, self.has_ctl(b)))
					i = b['b']
					last = '}'
					continue
				except Skip as e:
					self.report.append('line %d: function left alone: %s' % (self.s.count('\n', 0, pos) + 1, e))
					n = 0
					while True:
						if self.t[i][0] == 'p' and self.t[i][1] == '{':
							n += 1
						if self.t[i][0] == 'p' and self.t[i][1] == '}':
							n -= 1
						out.append(self.t[i][1])
						i += 1
						if n == 0:
							break
					last = '}'
					continue
			if k == 'p' and v in '({[':
				d += 1
			elif k == 'p' and v in ')}]':
				d -= 1
			if k not in ('ws', 'com', 'pp'):
				last = v
			out.append(v)
			i += 1
		return ''.join(out)


def main():
	check = '--check' in sys.argv
	bad = 0
	for p in [a for a in sys.argv[1:] if not a.startswith('--')]:
		s = open(p, encoding='utf-8', newline='').read()
		f = File(s)
		try:
			r = f.run()
		except Exception as e:
			print('%s: ERROR %s: %s' % (p, type(e).__name__, e))
			bad = 1
			continue
		strip = lambda x: [t for t in code(tokenize(x)) if t not in '{}']
		coms = lambda x: sorted(re.sub(r'\s+', ' ', t[1]) for t in tokenize(x) if t[0] == 'com')
		if strip(s) != strip(r) or coms(s) != coms(r):
			print('%s: ERROR the tokens differ' % p)
			bad = 1
			continue
		for m in f.report:
			print('%s: %s' % (p, m))
		if r != s:
			if check:
				print('%s: bodies without braces on their own lines' % p)
				bad = 1
			else:
				open(p, 'w', encoding='utf-8', newline='').write(r)
	sys.exit(bad)


main()
