#!/usr/bin/env python3
"""Two UI records (`bust_a_groove --ui-dump`) compared node by node, matched by their keys.

	tools/dev/ui_diff.py A.json B.json [--within N] [--ink] [--only FIELDS]
	tools/dev/ui_diff.py --self-test

Lists the nodes only in A, only in B, and for the others what changed: the box (moved, resized), the font, the palette, the
words, the size rules, the centred and cut flags, with --ink the drawn pixels' box. A move is told against its parent's: a
subtree that moved as one is one line, on its top node, and a node that moved further says by how much ("within its
parent"). --within N leaves box changes of N units or less out; --only takes a comma list of the fields above (box,
font, pal, text, size, flags, ink). The nodes go in A's reading order (a walk from the root). Exit status: 0 the same, 1
different, 2 a file that is no record.

A key is a node's path of names from the root (.claude/docs/engine/MENUS.md "The UI record"); a node added before
siblings of its name shifts their places ([k]), so they show as changed.
"""
import argparse
import json
import sys

FIELDS = ('box', 'font', 'pal', 'text', 'size', 'flags', 'ink')


def load(path):
	with open(path, encoding='utf-8') as f:
		d = json.load(f)
	if not isinstance(d, dict) or 'nodes' not in d or 'root' not in d:
		raise ValueError(f'{path}: not a UI record')
	return d


def walk(d):
	"""The nodes' ids in reading order: the root, then each node's children before its next sibling."""
	nodes = d['nodes']
	out, stack = [], [d['root']]
	while stack:
		i = stack.pop()
		out.append(i)
		stack.extend(reversed(nodes[i].get('children', [])))
	return out


def by_key(d):
	keys = {}
	for n in d['nodes']:
		if n['key'] in keys:
			print(f'warning: key {n["key"]} twice', file=sys.stderr)
		keys[n['key']] = n
	return keys


def changes(a, b, within, fields, carried=(0, 0)):
	"""What changed from node a to node b, as (field, text) pairs; the box's move apart as 'move' (dx, dy), less `carried`
	(its parent's move)."""
	out = []
	ab, bb = a['box'], b['box']
	dx, dy = bb[0] - ab[0] - carried[0], bb[1] - ab[1] - carried[1]
	dw, dh = (bb[2] - bb[0]) - (ab[2] - ab[0]), (bb[3] - bb[1]) - (ab[3] - ab[1])
	if 'box' in fields:
		if max(abs(dx), abs(dy)) > within:
			out.append(('move', (dx, dy)))
		if max(abs(dw), abs(dh)) > within:
			out.append(('box', f'resized {dw:+d}, {dh:+d} ({ab[2] - ab[0]}x{ab[3] - ab[1]} -> {bb[2] - bb[0]}x{bb[3] - bb[1]})'))
	for f in ('font', 'pal', 'text'):
		if f in fields and a.get(f) != b.get(f):
			out.append((f, f'{f} {a.get(f)!r} -> {b.get(f)!r}'))
	if 'size' in fields and a.get('size') != b.get('size'):
		out.append(('size', f'size {a.get("size")} -> {b.get("size")}'))
	if 'flags' in fields:
		for flag in ('centred', 'cut'):
			if bool(a.get(flag)) != bool(b.get(flag)):
				out.append(('flags', f'{flag} {bool(a.get(flag))} -> {bool(b.get(flag))}'))
	if 'ink' in fields and a.get('ink') != b.get('ink'):
		out.append(('ink', f'ink {a.get("ink")} -> {b.get("ink")}'))
	return out


def diff(da, db, within=0, fields=FIELDS):
	"""Lines describing B against A, and whether they differ."""
	ka, kb = by_key(da), by_key(db)
	na = da['nodes']
	lines, moved = [], {}   # each matched node's whole move
	for i in walk(da):
		n = na[i]
		key = n['key']
		if key not in kb:
			lines.append(f'- {key}' + (f' "{n["text"]}"' if n.get('text') else ''))
			continue
		b = kb[key]
		moved[key] = (b['box'][0] - n['box'][0], b['box'][1] - n['box'][1])
		parent = na[n['parent']]['key'] if n['parent'] >= 0 else None
		carried = moved.get(parent, (0, 0))
		ch = changes(n, b, within, fields, carried)
		if ch:
			further = ' within its parent' if carried != (0, 0) else ''
			text = [f'moved {v[0]:+d}, {v[1]:+d}{further}' if f == 'move' else v for f, v in ch]
			lines.append(f'~ {key}: ' + '; '.join(text))
	for i in walk(db):
		n = db['nodes'][i]
		if n['key'] not in ka:
			lines.append(f'+ {n["key"]} {n["box"]}' + (f' "{n["text"]}"' if n.get('text') else ''))
	return lines, bool(lines)


def self_test():
	def node(i, key, box, parent, children=(), **kw):
		return dict(id=i, key=key, box=box, parent=parent, children=list(children), **kw)
	a = {'root': 0, 'nodes': [
		node(0, 'page', [0, 0, 100, 100], -1, [1, 3]),
		node(1, 'list/row0', [10, 10, 90, 26], 0, [2]),
		node(2, 'list/row0/text:choices.name', [12, 12, 40, 23], 1, font=2, text='A'),
		node(3, 'bar', [0, 80, 100, 96], 0, [4]),
		node(4, 'bar/plate:bar.back', [60, 80, 96, 96], 3, size=['content', 'fixed']),
	]}
	b = json.loads(json.dumps(a))
	for i in (1, 2):   # the row moves down 8 with its text: one line
		b['nodes'][i]['box'][1] += 8
		b['nodes'][i]['box'][3] += 8
	b['nodes'][2]['font'] = 1
	b['nodes'][4]['box'][0] -= 4   # BACK 4 wider, its size rule now fill
	b['nodes'][4]['size'] = ['fill', 'fixed']
	b['nodes'].append(node(5, 'bar/text:bar.back', [70, 83, 90, 94], 3, text='BACK'))
	b['nodes'][3]['children'].append(5)
	lines, differ = diff(a, b)
	expect = [
		'~ list/row0: moved +0, +8',
		"~ list/row0/text:choices.name: font 2 -> 1",
		"~ bar/plate:bar.back: moved -4, +0; resized +4, +0 (36x16 -> 40x16); size ['content', 'fixed'] -> ['fill', 'fixed']",
		'+ bar/text:bar.back [70, 83, 90, 94] "BACK"',
	]
	ok = differ and lines == expect
	ok = ok and diff(a, a) == ([], False)
	ok = ok and diff(a, b, within=8, fields=('box',)) == ([expect[-1]], True)
	b['nodes'][2]['box'][0] += 2   # the text 2 further than its row: told against the row
	ok = ok and diff(a, b, fields=('box',))[0][1] == '~ list/row0/text:choices.name: moved +2, +0 within its parent; resized -2, +0 (28x11 -> 26x11)'
	if not ok:
		print('\n'.join(lines))
	print('OK' if ok else 'FAILED')
	return 0 if ok else 1


def main():
	ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
	ap.add_argument('a', nargs='?')
	ap.add_argument('b', nargs='?')
	ap.add_argument('--within', type=int, default=0, help='leave box changes of N units or less out')
	ap.add_argument('--ink', action='store_true', help='compare the drawn pixels\' boxes too')
	ap.add_argument('--only', help='a comma list of: ' + ', '.join(FIELDS))
	ap.add_argument('--self-test', action='store_true')
	args = ap.parse_args()
	if args.self_test:
		return self_test()
	if not args.a or not args.b:
		ap.error('two records, or --self-test')
	fields = tuple(args.only.split(',')) if args.only else tuple(f for f in FIELDS if f != 'ink' or args.ink)
	bad = [f for f in fields if f not in FIELDS]
	if bad:
		ap.error('unknown fields: ' + ', '.join(bad))
	try:
		da, db = load(args.a), load(args.b)
	except (OSError, ValueError) as e:
		print(e, file=sys.stderr)
		return 2
	lines, differ = diff(da, db, args.within, fields)
	for line in lines:
		print(line)
	na, nb = len(da['nodes']), len(db['nodes'])
	print(f'{len(lines)} differences ({na} nodes, {nb} nodes)' if differ else f'the same ({na} nodes)')
	return 1 if differ else 0


if __name__ == '__main__':
	sys.exit(main())
