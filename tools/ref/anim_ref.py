#!/usr/bin/env python3
"""Dump the validated Python extractor's clip decode and clip posing as a
plain-text reference for the engine's differential test (engine/tests/
test_ref_anim.c).

Everything is computed with tools/mesh/extract_char_anim.py and
tools/mesh/extract_char_mesh.py's own functions (walk_clips, parse_clip,
clip_pose, NODE_GROUP_MAPS, local_trs, root_s5); nothing is re-derived here.

The pose rule (tools/mesh/extract_char_anim.py header):
  node 0      local = {R = RotMatrix(group-0 euler), T = root/2}, ABSOLUTE,
              replacing node 0's rest local (the track-0 matrix);
  other roots local = root_s5(rest TRS) (the loader's static placement);
  other nodes local = local_trs(clip euler or rest euler, disc scale,
              (trans[1], trans[2], extra[0])): a mapped node's clip euler
              REPLACES its rest rotation, the translation stays the disc TRS;
  world = world[parent] * local, in walk order.

The output is asset-derived: it is written under proprietary/ only.

Format (one record per line, whitespace separated):
  char <CODE> nodes <n> clips <n> scale_non4096 <n>
  clip <i> kf <kf> rate <rate> ngroups <g> blocksize <bs> ids <id...>
  ch <c> <count> <v0> <v1> ...
  pose <clip> <k> root <x> <y> <z>
  n <node> <gid|-1> L <12 floats, row-major 3x4> W <12 floats>
"""
import argparse
import glob
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(REPO, "tools", "mesh"))
from walk_cmd_stream import Mesh
from extract_char_mesh import local_trs, mat_mul, root_s5
from extract_char_anim import NODE_GROUP_MAPS, clip_pose, parse_clip, walk_clips

DEFAULT_CODES = ["FRIE", "HEAT", "KITY", "ROBO", "PINK", "GAS_", "STRI", "KERY",
	"HAM_", "SHOP", "HIRO", "KAPO", "PET_", "SYOW"]


def main_checkout():
	"""The checkout that holds proprietary/ (a worktree does not)."""
	if os.path.isdir(os.path.join(REPO, "proprietary")):
		return REPO
	try:
		common = subprocess.check_output(["git", "-C", REPO, "rev-parse",
			"--path-format=absolute", "--git-common-dir"], text=True).strip()
		return os.path.dirname(common)
	except (OSError, subprocess.CalledProcessError):
		return REPO


def node_trs(m, s, g):
	mo = s + g
	rot = struct.unpack_from("<3h", m.d, mo)
	scale = struct.unpack_from("<3i", m.d, mo + 0x08)
	trans = struct.unpack_from("<3i", m.d, mo + 0x14)
	extra = struct.unpack_from("<2i", m.d, mo + 0x20)
	return rot, scale, trans, extra


def posed(m, rows, gmap, clip, k):
	"""Per-node (gid, local, world) for stored keyframe k of `clip`."""
	root, eul = clip_pose(clip, k)
	out, world = {}, {}
	for node, t, s, g in rows:
		rot, scale, trans, extra = node_trs(m, s, g)
		parent = m.recs[node][0]
		gid = gmap[node] if node < len(gmap) else None
		if node == 0:
			L = local_trs(eul[gmap[0]], (4096, 4096, 4096),
				(root[0] / 2.0, root[1] / 2.0, root[2] / 2.0))
		elif parent < 0:
			L = root_s5(rot, scale, trans, extra)
			gid = None
		else:
			r = eul[gid] if gid is not None else rot
			L = local_trs(r, scale, (trans[1], trans[2], extra[0]))
		W = mat_mul(world[parent], L) if parent in world else L
		world[node] = W
		out[node] = (gid, L, W)
	return root, out


def fmt_m(M):
	return " ".join("%.6f" % M[i][j] for i in range(3) for j in range(4))


def dump(code, extracted, out_dir):
	d2 = os.path.join(extracted, "PLAYER2", "P_%sA2" % code)
	e0 = glob.glob(os.path.join(d2, "000.*.bin"))
	e1 = glob.glob(os.path.join(d2, "001.*.bin"))
	if not e0 or not e1:
		print("%s: no entry0/entry1 under %s" % (code, d2))
		return False
	m = Mesh(open(e0[0], "rb").read())
	rows = m.walk()
	buf = open(e1[0], "rb").read()
	clips = [parse_clip(buf, b) for b in walk_clips(buf)]
	gmap = NODE_GROUP_MAPS[code]
	odd_scale = sum(1 for node, t, s, g in rows
		if node_trs(m, s, g)[1] != (4096, 4096, 4096))
	lines = ["char %s nodes %d clips %d scale_non4096 %d" % (code.rstrip("_"),
		len(rows), len(clips), odd_scale)]
	for ci, c in enumerate(clips):
		lines.append("clip %d kf %d rate %d ngroups %d blocksize %d ids %s" % (ci,
			c["kf"], c["rate"], c["ngroups"], c["blockSize"],
			" ".join(str(i) for i in c["node_ids"])))
		for j, v in enumerate(c["chans"]):
			lines.append("ch %d %d %s" % (j, len(v), " ".join(str(x) for x in v)))
	for ci, c in enumerate(clips):
		nkf = max(len(v) for v in c["chans"])
		for k in sorted({0, nkf // 3, (2 * nkf) // 3, nkf - 1}):
			root, nodes = posed(m, rows, gmap, c, k)
			lines.append("pose %d %d root %d %d %d" % (ci, k, *root))
			for node, t, s, g in rows:
				gid, L, W = nodes[node]
				lines.append("n %d %d L %s W %s" % (node,
					-1 if gid is None else gid, fmt_m(L), fmt_m(W)))
	os.makedirs(out_dir, exist_ok=True)
	path = os.path.join(out_dir, "%s.txt" % code.rstrip("_"))
	with open(path, "w") as f:
		f.write("\n".join(lines) + "\n")
	ids_ident = all(c["node_ids"] == list(range(c["ngroups"])) for c in clips)
	print("%s: %d nodes, %d clips, node_ids identity %s, non-4096 scales %d -> %s"
		% (code, len(rows), len(clips), ids_ident, odd_scale, path))
	return True


def main():
	ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
	ap.add_argument("codes", nargs="*", default=DEFAULT_CODES,
		help="dancer codes, 3-letter codes padded with _ (GAS_)")
	base = main_checkout()
	ap.add_argument("--extracted", default=os.path.join(base, "proprietary", "extracted"))
	ap.add_argument("--out", default=os.path.join(base, "proprietary", "re", "ref", "anim"))
	args = ap.parse_args()
	ok = True
	for code in args.codes:
		ok &= dump(code, args.extracted, args.out)
	return 0 if ok else 1


if __name__ == "__main__":
	sys.exit(main())
