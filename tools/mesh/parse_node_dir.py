#!/usr/bin/env python3
"""Parse the 42-node skeleton directory at the head of a P_FRIEA2 entry0 mesh.

On-disc layout (read from the EXE loader/fixup chain):
    @0x00            u32  node count N (= 0x2a = 42 for FRIE)
    @0x04..0x04+N*16 N  x 16-B records, each 4 x s32:
        [0] parent index        -> node+0xe0  (null if < 0)
        [1] next-sibling index   -> node+0xe4  (walker recursion link)
        [2] first-child index    -> node+0xe8  (walker recursion link)
        [3] root-link index      -> node+0xec  (loader top-level list; chains the roots)

The engine (fcn.800299ac) turns each index i into a RAM pointer base+(i<<8): every
node owns a 0x100-byte work area. Negative -> null. The walker (fcn.80029a74) DFS's
each root via the sibling/child links. This module is pure topology; geometry/type
assignment lives in the walker's command stream, not the directory.
"""
import struct
import sys


def parse(data):
	n = struct.unpack_from('<I', data, 0)[0]
	recs = []
	for i in range(n):
		o = 4 + i * 16
		parent, sib, child, root = struct.unpack_from('<4i', data, o)
		recs.append({'i': i, 'off': o, 'parent': parent, 'sib': sib, 'child': child, 'root': root})
	return n, recs


def roots(recs):
	"""Top-level nodes: the loader walks the rec[3] chain from node 0."""
	out = []
	i = 0
	seen = set()
	while i >= 0 and i not in seen:
		seen.add(i)
		out.append(i)
		i = recs[i]['root']
	return out


def print_tree(recs, node, depth=0, lines=None):
	if lines is None:
		lines = []
	r = recs[node]
	lines.append('%s[%d]' % ('  ' * depth, node))
	c = r['child']
	while c >= 0:
		print_tree(recs, c, depth + 1, lines)
		c = recs[c]['sib']
	return lines


def main():
	path = sys.argv[1]
	data = open(path, 'rb').read()
	n, recs = parse(data)
	print('node count: %d' % n)
	rs = roots(recs)
	print('roots (rec[3] chain): %s' % rs)
	for r in rs:
		print('--- root %d ---' % r)
		print('\n'.join(print_tree(recs, r)))
	# sanity: every non-root node's parent link agrees with the tree it sits in
	bad = 0
	for r in recs:
		if r['parent'] >= 0 and r['child'] >= 0:
			# children must point back via parent
			c = r['child']
			while c >= 0:
				if recs[c]['parent'] != r['i']:
					print('MISMATCH: node %d child %d parent=%d' % (r['i'], c, recs[c]['parent']))
					bad += 1
				c = recs[c]['sib']
	print('parent/child consistency: %s' % ('OK' if bad == 0 else '%d mismatches' % bad))


if __name__ == '__main__':
	main()
