#!/usr/bin/env python3
"""Extractor for the TYPE-4 accessory/prop nodes of a P_*A2 entry0 mesh.

Redaction posture: reads disc-derived payload and emits geometry, so it writes only
into a proprietary/ path.

The e0 is ONE walker command stream of N nodes (there are no separate "prop blocks":
the type-1 body/ponytail nodes are tools/mesh/extract_char_mesh.py's domain). This tool
handles the remaining node type:

TYPE-4 node state layout (cast-wide, 150/150 nodes byte-exact against
the walker's size formula `0x4c + (nv + ntri + nquad) << 3`):

    +0x00  u32   type code (4)          +0x04..+0x0c  0
    +0x10  u32   nv (vertex count)
    +0x14  u16   ntri     +0x16  u16    nquad
    +0x1c  SVECTOR[6]                   (inferred: bounding hull / anchors)
    +0x4c  SVECTOR[nv]                  vertices
    then   (ntri+nquad) x 8-B records   {u8 idx[4]; u8 R,G,B; u8 code}
                                        (repeated idx => triangle)

For FRIE these are the 16 nodes 26..41 = the root-26 attack rig (spawned props:
brush/effect shapes — hidden at rest, animated procedurally).
Placement uses the SAME disc-pose world matrices as the body extractor, so the
OBJs land in the character's world space.

Usage:
    extract_char_props.py E0_BIN [--obj OUTDIR] [--prefix P] [--scale S]
"""

import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from walk_cmd_stream import Mesh
from extract_char_mesh import world_matrices


def parse_type4(d, s):
	"""Parse one type-4 node state; returns (verts, faces=(idx, rgb))."""
	nv = struct.unpack_from("<I", d, s + 0x10)[0]
	ntri, nquad = struct.unpack_from("<2H", d, s + 0x14)
	vo = s + 0x4c
	verts = [struct.unpack_from("<3h", d, vo + 8 * k) for k in range(nv)]
	ro = vo + 8 * nv
	faces = []
	for i in range(ntri + nquad):
		r = ro + 8 * i
		faces.append((tuple(d[r:r + 4]), tuple(d[r + 4:r + 7])))
	return verts, faces


def uniq(idx):
	out = []
	for i in idx:
		if i not in out:
			out.append(i)
	return out if len(out) >= 3 else None


def apply(w, v):
	x, y, z = v
	return tuple(w[r][0] * x + w[r][1] * y + w[r][2] * z + w[r][3] for r in range(3))


def main():
	ap = argparse.ArgumentParser(description="Extract type-4 accessory/prop nodes from a P_*A2 e0.")
	ap.add_argument("e0", help="P_<CODE>A2 entry0 bin")
	ap.add_argument("--obj", metavar="OUTDIR", help="write one OBJ per type-4 node into OUTDIR")
	ap.add_argument("--prefix", default="prop", help="output file prefix")
	ap.add_argument("--scale", type=float, default=1.0, help="uniform scale on output verts")
	args = ap.parse_args()

	d = open(args.e0, "rb").read()
	m = Mesh(d)
	rows = m.walk()
	world = world_matrices(m, rows)
	if args.obj:
		os.makedirs(args.obj, exist_ok=True)

	n = 0
	for node, t, s, gsz in rows:
		if t != 4:
			continue
		verts, faces = parse_type4(d, s)
		n += 1
		print("node %2d @%#06x: %d verts, %d faces, colours %s"
			% (node, s, len(verts), len(faces),
				sorted({"%02x%02x%02x" % f[1] for f in faces})))
		if not args.obj:
			continue
		path = os.path.join(args.obj, "%s_node%02d.obj" % (args.prefix, node))
		w = world[node]
		with open(path, "w") as f:
			f.write("# type-4 accessory node %d (disc rest pose)\n" % node)
			for v in verts:
				x, y, z = apply(w, v)
				f.write("v %g %g %g\n" % (x * args.scale, y * args.scale, z * args.scale))
			cur = None
			for idx, rgb in faces:
				u = uniq(idx)
				if not u:
					continue
				if rgb != cur:
					f.write("usemtl rgb_%02x%02x%02x\n" % rgb)
					cur = rgb
				f.write("f " + " ".join(str(i + 1) for i in u) + "\n")
	print("\n%d type-4 nodes" % n)
	if args.obj:
		print("wrote OBJs to %s" % args.obj)


if __name__ == "__main__":
	sys.exit(main())
