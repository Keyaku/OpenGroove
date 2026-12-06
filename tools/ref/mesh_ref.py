#!/usr/bin/env python3
"""Reference face lists for the engine's mesh differential test (engine/tests/test_ref_mesh.c).

Dumps, per character (costume A) and per stage, the faces the validated extractors build:
the node rest world matrices, then per face its slot, the resolved world-space corner
positions (rest pose, after the seam export/import resolution), the per-corner UVs as the
extractor finally uses them (after the quad permutation; stages minus the TIM's tpage-relative
UV origin), the texture and CLUT row, the blend mode and the colour source.

Everything is computed by the extractors' own functions: walk_cmd_stream.Mesh,
extract_char_mesh.{Layout, world_matrices, SLOTS, build_prim_rows_disc, xform},
extract_stage_mesh.{STAGE_SLOTS, stage_faces, dfs_tim_table}. Two pieces live inline in the
extractors' main() and are restated here line for line: the seam resolution (glob_slot / seam /
pool_vert, identical in both extractors) and the stage material rule (tim / row / mode, the
out-of-range fallback, the tim_uv0 subtraction).

Frame: the battle RAM's (--python-root-scale turns it off). The loader's root placement scales the
root's rotation by the same 0.375 it applies to the translation: every FRIE stage root's node+0x6c
matrix is VIEW x 1536/4096 (RAM 2306 = 6150 x 0.375, -1536 = -4096 x 0.375), and the children's RAM
translations are reproduced only when the root's 0.375 scales their offsets (node 20: RAM T (2738,
-2943, 9718) = VIEW x (root19 T + 0.375 x local T)); the engine's build_root_s5 is that form.
extract_char_mesh.root_s5 scales the translation only, so every vertex under a root is placed
1/0.375 too far from the root's placed origin. The reference wraps root_s5 as root_s5(...) x
Scale(0.375), i.e. scales each root's subtree by 0.375 about the root's placed origin, for the
characters and the stages alike; nothing else of the extractors changes.

Line format (whitespace separated; the C test parses it):
  A <name> <kind char|stage>
  T <k> <res> <u0> <v0>                                   stage TIM list (DFS index order)
  N <node> <type> <state_off> <parent> <m00 m01 m02 m03 m10 .. m23>   rest world matrix rows 0..2
  F <node> <slot> <prim> <part> <nv> <tex> <row> <abr> <ckind> <c0 c1 c2 c3> <x y z>x4 <u v>x4
    part : 0 = the face; 1 = a composite slot's gouraud underlay (0x9c / 0x9e; characters and stages)
    tex  : -1 untextured; character = the atlas TIM's DFS index; stage = the TIM list index
    abr  : -1 opaque, else the GPU ABR (blend mode - 1)
    ckind: 1 = shade-table indices c0..c3; 2 = literal rgb c0 c1 c2 (FT slots)
  unused corners are written as 0.

Writes <out>/<name>.txt (default proprietary/re/ref/mesh/; asset-derived, never commit it).
Run with the repo venv: .venv/bin/python tools/ref/mesh_ref.py
"""

import argparse
import glob
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "mesh"))
sys.path.insert(0, os.path.join(HERE, "..", "stage"))

from walk_cmd_stream import Mesh  # noqa: E402
import extract_char_mesh as ecm  # noqa: E402
import extract_stage_mesh as esm  # noqa: E402

CHARS = ["HEAT", "STRI", "FRIE", "GAS_", "KERY", "HAM_", "SHOP", "KITY", "HIRO", "PINK", "KAPO", "ROBO", "PET_", "SYOW"]
STAGES = ["HEAT", "STRI", "FRIE", "HAM", "KERY", "SYOW", "PINK", "KITY", "HIRO", "GAS", "KAPO", "ROBO"]
CHAR_ATLAS_RES = ecm.TEX_RES  # P_<X>A1 resource 4: the body atlas the flag-b1 rows index


def find_root():
	d = HERE
	while d != os.path.dirname(d):
		if os.path.isdir(os.path.join(d, "proprietary", "disc")):
			return d
		d = os.path.dirname(d)
	sys.exit("no proprietary/disc/pal above %s" % HERE)


def stage_mesh_entry(db):
	"""The stage DFS's walker/mesh entry: the non-TIM entry that opens with a node count and
	node 0's parent -1 (the extracted `NNN.<count>000000.bin`)."""
	u32 = lambda o: struct.unpack_from("<I", db, o)[0]
	for i in range(u32(4)):
		eo, sz = u32(8 + 8 * i), u32(12 + 8 * i)
		if sz < 8 or db[eo:eo + 4] == b"\x10\x00\x00\x00":
			continue
		n = u32(eo)
		if 0 < n <= 127 and u32(eo + 4) == 0xffffffff and 4 + 16 * n <= sz:
			return db[eo:eo + sz]
	return None


def seam_resolver(m, rows, lays):
	"""extract_char_mesh.main / extract_stage_mesh.main's seam resolution, verbatim."""
	glob_slot, seam = {}, {}
	for node, t, s, g in rows:
		if node not in lays:
			continue
		for w in lays[node].exports:
			glob_slot[w >> 16] = (node, w & 0xffff)
		for w in lays[node].imports:
			seam[(node, w >> 16)] = glob_slot.get(w & 0xffff)

	def pool_vert(node, i):
		if i < lays[node].vert_cnt:
			return (node, i)
		src = seam.get((node, i))
		if src is None or src[1] >= lays[src[0]].vert_cnt:
			return None  # the extractors' vmap holds own verts only: such a face is dropped
		return src
	return pool_vert


def pad4(seq, fill=0):
	seq = list(seq)
	return seq + [fill] * (4 - len(seq))


def face_line(node, slot, prim, part, pos, uv, tex, row, abr, ckind, cols):
	nv = len(pos)
	p = [c for xyz in pad4(pos, (0.0, 0.0, 0.0)) for c in xyz]
	t = [c for uvk in pad4(uv if uv else [], (0, 0)) for c in uvk]
	return "F %d %#x %d %d %d %d %d %d %d %s %s %s" % (
		node, slot, prim, part, nv, tex, row, abr, ckind,
		" ".join("%d" % c for c in pad4(cols)),
		" ".join("%.3f" % c for c in p),
		" ".join("%d" % c for c in t))


def node_lines(m, rows, world):
	out = []
	for node, t, s, g in rows:
		W = world[node]
		out.append("N %d %d %d %d %s" % (node, t, s, m.recs[node][0],
			" ".join("%.6f" % W[i][j] for i in range(3) for j in range(4))))
	return out


def dump_char(m, name):
	rows = m.walk()
	lays = {node: ecm.Layout(m, s) for node, t, s, g in rows if t == 1}
	world = ecm.world_matrices(m, rows)
	cmap = ecm.build_prim_rows_disc(m, lays)
	pool_vert = seam_resolver(m, rows, lays)
	verts = {node: L.verts() for node, L in lays.items()}
	out = ["A %s char" % name] + node_lines(m, rows, world)
	for node in lays:
		lay = lays[node]
		for off, (stride, corners, idx_off, uv_off) in ecm.SLOTS.items():
			for i, (idx, uv, col) in enumerate(lay.faces(off, corners, idx_off, uv_off)):
				src = [pool_vert(node, k) for k in idx]
				if None in src:
					continue
				pos = [ecm.xform(world[sn], verts[sn][sl]) for sn, sl in src]
				if off in ecm.TEX_SLOTS:
					row = cmap[(node, off, i)]
					if off in (0x9c, 0x9e):
						# composite pair: the gouraud underlay (col) under the textured decal,
						# which the bake modulates by col2 (reversed for quads like col/uv)
						b_, _n, st_ = lay.slots[off]
						col2 = struct.unpack_from("<%dH" % corners, m.d,
							b_ + i * st_ + (0xa if off == 0x9c else 0xc))
						if corners == 4:
							col2 = col2[::-1]
						out.append(face_line(node, off, i, 1, pos, None, -1, 0, -1, 1, col))
						out.append(face_line(node, off, i, 0, pos, uv, CHAR_ATLAS_RES, row, -1, 1, col2))
					else:
						out.append(face_line(node, off, i, 0, pos, uv, CHAR_ATLAS_RES, row, -1, 1, col))
				else:
					out.append(face_line(node, off, i, 0, pos, None, -1, 0, -1, 1, col))
		# the gouraud textured slots without a second colour table (KAPO's eyes, ROBO's eyes): stride 20 / 24,
		# uv at +0xc, flag at +0x12 / +0x14
		for off, corners, idx_off, flag_off in ((0xa4, 3, 1, 0x12), (0xa6, 4, 0, 0x14)):
			if lay.slots.get(off, (0, 0, 0))[1] == 0:
				continue
			b_, _n, st_ = lay.slots[off]
			for i, (idx, uv, col) in enumerate(lay.faces(off, corners, idx_off, 0xc)):
				src = [pool_vert(node, k) for k in idx]
				if None in src:
					continue
				pos = [ecm.xform(world[sn], verts[sn][sl]) for sn, sl in src]
				flag = struct.unpack_from("<H", m.d, b_ + i * st_ + flag_off)[0]
				# a pair (as in the real pools: a G3 / G4 then an FT3 / FT4 at 0x808080): the gouraud underlay lit from
				# col, then the decal flat at 0x80
				out.append(face_line(node, off, i, 1, pos, None, -1, 0, -1, 1, col))
				out.append(face_line(node, off, i, 0, pos, uv, CHAR_ATLAS_RES, (flag >> 8) & 0x1f, -1, 2, [0x80, 0x80, 0x80]))
		# the flat textured slots with a literal colour (ROBO's head; rgb at +4, uv at +8, flag at +0xe / +0x10)
		for off, corners, idx_off, flag_off in ((0xa0, 3, 1, 0x0e), (0xa2, 4, 0, 0x10)):
			if lay.slots.get(off, (0, 0, 0))[1] == 0:
				continue
			b_, _n, st_ = lay.slots[off]
			for i, (idx, uv, col) in enumerate(lay.faces(off, corners, idx_off, 0x8)):
				src = [pool_vert(node, k) for k in idx]
				if None in src:
					continue
				pos = [ecm.xform(world[sn], verts[sn][sl]) for sn, sl in src]
				flag = struct.unpack_from("<H", m.d, b_ + i * st_ + flag_off)[0]
				rgb = list(m.d[b_ + i * st_ + 4:b_ + i * st_ + 7])
				out.append(face_line(node, off, i, 0, pos, uv, CHAR_ATLAS_RES, (flag >> 8) & 0x1f, -1, 2, rgb))
		for off, i, idx, uv, col, rgb, abr, flag in ecm.flat_faces(lay):
			src = [pool_vert(node, k) for k in idx]
			if None in src:
				continue
			pos = [ecm.xform(world[sn], verts[sn][sl]) for sn, sl in src]
			ckind, cols = (2, list(rgb)) if rgb is not None else (1, list(col))
			if uv is not None:
				out.append(face_line(node, off, i, 0, pos, uv, CHAR_ATLAS_RES, (flag >> 8) & 0x1f, -1, ckind, cols))
			else:
				out.append(face_line(node, off, i, 0, pos, None, -1, 0, abr, ckind, cols))
	return out


def dump_stage(m, db, name):
	rows = m.walk()
	lays = {node: ecm.Layout(m, s) for node, t, s, g in rows if t == 1}
	world = ecm.world_matrices(m, rows)
	tim_res, tim_uv0, _page, _cy, _clut = esm.dfs_tim_table(db)
	pool_vert = seam_resolver(m, rows, lays)
	verts = {node: L.verts() for node, L in lays.items()}
	out = ["A %s stage" % name]
	for k, (res, (u0, v0)) in enumerate(zip(tim_res, tim_uv0)):
		out.append("T %d %d %d %d" % (k, res, u0, v0))
	out += node_lines(m, rows, world)
	for node, lay in lays.items():
		for off in esm.STAGE_SLOTS:
			for i, (idx, uv, col, rgb, flag) in enumerate(esm.stage_faces(m, lay, off)):
				src = [pool_vert(node, k) for k in idx]
				if None in src:
					continue
				pos = [ecm.xform(world[sn], verts[sn][sl]) for sn, sl in src]
				ckind, cols = (2, list(rgb)) if rgb is not None else (1, list(col))
				if uv is not None and flag is not None:
					tim, row = flag & 0x1f, (flag >> 8) & 0xff
					mode = flag >> 5 & 7
					if tim >= len(tim_res):
						tim, row = 0, 0
					u0, v0 = tim_uv0[tim]
					if u0 or v0:
						uv = [(u - u0, v - v0) for u, v in uv]
					if off in (0x9c, 0x9e) and ckind == 1:
						# composite pair on a stage too: the gouraud underlay (col), then the
						# textured decal modulated by col2 (reversed for quads like col/uv)
						b_, _n, st_ = lay.slots[off]
						corners = 3 if off == 0x9c else 4
						col2 = struct.unpack_from("<%dH" % corners, m.d, b_ + i * st_ + (0xa if off == 0x9c else 0xc))
						if corners == 4:
							col2 = col2[::-1]
						out.append(face_line(node, off, i, 1, pos, None, -1, 0, -1, 1, cols))
						cols = list(col2)
					elif off in (0xa4, 0xa6) and ckind == 1:
						# the 0xa4 / 0xa6 pair on a stage as on a dancer (SYOW's eyes):
						# the gouraud underlay lit from col, then the decal flat at 0x80
						out.append(face_line(node, off, i, 1, pos, None, -1, 0, -1, 1, cols))
						ckind, cols = 2, [0x80, 0x80, 0x80]
					out.append(face_line(node, off, i, 0, pos, uv, tim, row, mode - 1 if mode else -1, ckind, cols))
				else:
					out.append(face_line(node, off, i, 0, pos, None, -1, 0, -1, ckind, cols))
		for off, i, idx, uv, col, rgb, abr, flag in ecm.flat_faces(lay):
			src = [pool_vert(node, k) for k in idx]
			if None in src:
				continue
			pos = [ecm.xform(world[sn], verts[sn][sl]) for sn, sl in src]
			ckind, cols = (2, list(rgb)) if rgb is not None else (1, list(col))
			if uv is not None:
				tim, row, mode = flag & 0x1f, (flag >> 8) & 0xff, flag >> 5 & 7
				if tim >= len(tim_res):
					tim, row = 0, 0
				u0, v0 = tim_uv0[tim]
				if u0 or v0:
					uv = [(u - u0, v - v0) for u, v in uv]
				out.append(face_line(node, off, i, 0, pos, uv, tim, row, mode - 1 if mode else -1, ckind, cols))
			else:
				out.append(face_line(node, off, i, 0, pos, None, -1, 0, abr, ckind, cols))
	return out


def main():
	ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
	ap.add_argument("--root", default=None, help="repo root holding proprietary/ (default: found upward)")
	ap.add_argument("--out", default=None, help="output dir (default <root>/proprietary/re/ref/mesh)")
	ap.add_argument("--python-root-scale", action="store_true",
		help="keep extract_char_mesh.root_s5 as is (no 0.375 on the root rotation, which the battle RAM shows)")
	args = ap.parse_args()
	root = args.root or find_root()
	out_dir = args.out or os.path.join(root, "proprietary", "re", "ref", "mesh")
	os.makedirs(out_dir, exist_ok=True)

	root_s5 = ecm.root_s5
	if not args.python_root_scale:
		k = ecm.S5_SCALE
		scale = [[k, 0, 0, 0], [0, k, 0, 0], [0, 0, k, 0], [0, 0, 0, 1]]
		ecm.root_s5 = lambda rot, sc, tr, ex: ecm.mat_mul(root_s5(rot, sc, tr, ex), scale)
	try:
		for code in CHARS:
			hits = sorted(glob.glob(os.path.join(root, "proprietary", "extracted", "PLAYER2", "P_%sA2" % code, "000.*.bin")))
			if not hits:
				print("char %s: no entry0, skipped" % code)
				continue
			m = Mesh(open(hits[0], "rb").read())
			lines = dump_char(m, "char_" + code.rstrip("_"))
			path = os.path.join(out_dir, "char_%s.txt" % code.rstrip("_"))
			with open(path, "w") as f:
				f.write("\n".join(lines) + "\n")
			print("%s: %d faces" % (path, sum(1 for ln in lines if ln[0] == "F")))

		for code in STAGES:
			p = os.path.join(root, "proprietary", "disc", "pal", "STAGEE", "ST_%s.DFS" % code)
			if not os.path.exists(p):
				print("stage %s: no DFS, skipped" % code)
				continue
			db = open(p, "rb").read()
			e = stage_mesh_entry(db)
			if e is None:
				print("stage %s: no mesh entry, skipped" % code)
				continue
			lines = dump_stage(Mesh(e), db, "stage_" + code)
			path = os.path.join(out_dir, "stage_%s.txt" % code)
			with open(path, "w") as f:
				f.write("\n".join(lines) + "\n")
			print("%s: %d faces" % (path, sum(1 for ln in lines if ln[0] == "F")))
	finally:
		ecm.root_s5 = root_s5
	return 0


if __name__ == "__main__":
	sys.exit(main())
