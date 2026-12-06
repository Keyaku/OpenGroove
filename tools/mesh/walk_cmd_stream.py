#!/usr/bin/env python3
"""Walk the P_FRIEA2 entry0 walker command/transform stream to map cel -> bone.

The stream starts right after the 42-node directory (file off 0x2a4 = entry0 + 4 +
N*16); the engine fixup fcn.800299ac returns that pointer as the walker's initial
`state`. The walker fcn.80029a74 consumes it in DFS order over the bone tree
(sibling at node+0xe4 then child at node+0xe8), and every node also copies a 0x28-B
transform matrix from the stream into node[0..0x28].

Per-node consumption (from fcn.80029a74 dispatch + fcn.800296f4 layout-builder):
  type 0 : 4 (dispatch) + 0x28 matrix                       — pure transform node
  type 1 : layout_size_main(state) + 0x28                   — geometry node
  type 2 : 8 (dispatch) + 0x28 matrix                       — cel-by-index ref
  type 3 : 0xc  + *(state+8)<<3 + 0x28
  type 4 : 0x4c + (*(s+0x10)+lh(s+0x14)+lh(s+0x16))<<3 + 0x28

layout_size_main (type 1, fcn.800296f4): data starts at state+0xf0; arrays appended:
  +0x74 u32 x8 ; [var recs: count=*0x7c+*0x80, each (rec[+4]<<3)+8] ;
  +0x84 u32 x4 ; +0x88 u32 x4 ;
  then s16 counts: 0x8c x8, 0x8e x8, 0x90 x16, 0x92 x16, 0x94 x20(tri), 0x96 x24(quad),
  0x98 x12, 0x9a x12, 0x9c x24, 0x9e x32, 0xa0 x16, 0xa2 x20, 0xa4 x20, 0xa6 x24,
  0xa8 x16, 0xaa x20, 0xac x8, 0xae x8, 0xb0 x8, 0xb2 x8, 0xb4 x12, 0xb6 x16,
  0xb8 x8, 0xba x8.
end = that running pointer; size = end - state.
"""
import struct
import sys


class Mesh:
	def __init__(self, data):
		self.d = data
		self.n = struct.unpack_from('<I', data, 0)[0]
		self.recs = [struct.unpack_from('<4i', data, 4 + i * 16) for i in range(self.n)]

	def u32(self, o):
		return struct.unpack_from('<I', self.d, o)[0]

	def lh(self, o):
		return struct.unpack_from('<h', self.d, o)[0]

	def layout_main(self, s):
		"""type-1 block end pointer (absolute file offset)."""
		a1 = s + 0xf0
		a1 += self.u32(s + 0x74) << 3
		bound = self.u32(s + 0x7c) + self.u32(s + 0x80)
		for _ in range(bound):
			a1 += (self.u32(a1 + 4) << 3) + 8
		a1 += self.u32(s + 0x84) << 2
		a1 += self.u32(s + 0x88) << 2
		strides = [(0x8c, 8), (0x8e, 8), (0x90, 16), (0x92, 16), (0x94, 20), (0x96, 24),
			(0x98, 12), (0x9a, 12), (0x9c, 24), (0x9e, 32), (0xa0, 16), (0xa2, 20),
			(0xa4, 20), (0xa6, 24), (0xa8, 16), (0xaa, 20), (0xac, 8), (0xae, 8),
			(0xb0, 8), (0xb2, 8), (0xb4, 12), (0xb6, 16), (0xb8, 8), (0xba, 8)]
		for off, mul in strides:
			a1 += self.lh(s + off) * mul
		return a1

	def consume(self, s):
		"""Return (type, geom_size_without_matrix, next_state)."""
		t = self.u32(s)
		if t == 1:
			end = self.layout_main(s)
		elif t == 0:
			end = s + 4
		elif t == 2:
			end = s + 8
		elif t == 3:
			end = s + 0xc + (self.u32(s + 8) << 3)
		elif t == 4:
			end = s + 0x4c + ((self.u32(s + 0x10) + self.lh(s + 0x14) + self.lh(s + 0x16)) << 3)
		else:
			raise ValueError('bad type %d at %#x' % (t, s))
		return t, end - s, end + 0x28

	def walk(self):
		"""DFS like fcn.80029a74; returns list of (node, type, state_off, geom_size)."""
		out = []
		# loader calls walker per root (rec[3] chain from 0)
		roots = []
		i = 0
		seen = set()
		while i >= 0 and i not in seen:
			seen.add(i); roots.append(i); i = self.recs[i][3]
		state = [4 + self.n * 16]  # 0x2a4

		def rec(node):
			if node < 0:
				return
			s = state[0]
			t, gsz, nxt = self.consume(s)
			out.append((node, t, s, gsz))
			state[0] = nxt
			rec(self.recs[node][1])  # next sibling (+0xe4)
			rec(self.recs[node][2])  # first child (+0xe8)

		for r in roots:
			rec(r)
		return out


def main():
	m = Mesh(open(sys.argv[1], 'rb').read())
	rows = m.walk()
	geom = 0
	for node, t, s, gsz in rows:
		tag = ''
		if t == 1:
			tag = '  GEOM tri=%d quad=%d v=%d' % (m.lh(s + 0x94), m.lh(s + 0x96), m.u32(s + 0x74))
			geom += 1
		print('node %2d  type %d  @%#06x  size %#x%s' % (node, t, s, gsz, tag))
	print('--- %d nodes walked, %d type-1 geometry nodes; stream end %#x / file %#x' %
		(len(rows), geom, rows[-1][2] + rows[-1][3] + 0x28, len(m.d)))


if __name__ == '__main__':
	main()
