#!/usr/bin/env python3
"""Extract character ANIMATIONS (DFS entry1) to a skinned+animated glTF 2.0 .glb.

The e1 clip stream (.claude/docs/formats/Animations.md "e1 clip stream") is decoded bit-exactly against the
engine's own runtime state (60/60 channels match the live integrator values in the frozen battle
RAM, both players):

  clip header (file offsets):
    +0x00 u32 blockSize
    +0x04 u32 hdrlen (0x1c -> records start at +4+hdrlen+4 = +0x24)
    +0x08 u16 keyframes            (raw frame count of the clip)
    +0x0a u8  rate                 (frames per stored keyframe; seek divides by it)
    +0x0b u8  ngroups              (always 19 for the 14 dancers)
    +0x0c u8  node_ids[ngroups]    (the on-disc channel->node-group map)
  records @ +0x24, each {u16 len}{s16 seed}{delta bytes}, next = rec + len:
    3 ROOT TRANSLATION channels first (drive the track-0 matrix T, value x 16),
    then ngroups x 3 EULER channels in node_ids order, axes (x, y, z).

  delta escapes (fcn.80015d2c; one delta per stored keyframe):
    euler channel: byte 0xF0..0xFF -> two-byte signed 12-bit delta
                   (((b<<8)|next) & 0xfff, sign-extended); else delta = b - 0x78
    root channel:  byte 0x80 -> two-byte delta (hi<<8)|lo; else s8

  apply: euler -> libgte RotMatrix (M = Rz*Ry*Rx, 4096 = 360 deg) REPLACES the
  node's rest rotation; translations stay the disc TRS packing. The clip's 19
  node-groups land on WorkCel nodes through a per-character 30-byte map written
  by the character's overlay init fn (P_<code>A1.DFS DBI entry, loaded at
  0x801da7e4; fn table @0x80057f1c in the EXE). The maps are
  frozen below (structure, not asset content).

Output: one .glb containing the skinned body mesh (baked colour-correct atlas +
flat gouraud materials, same pipeline as extract_char_mesh) and one glTF
animation per clip (84 for every dancer). Rotations and root translation:
the track-0 MATRIX @WorkCel+0x3fa4 {R = RotMatrix(group-0 euler),
T = the root channels x 16 ABSOLUTE in model units} REPLACES node0's rest local
(the battle RAM checks the x 16, tests/test_pose.c). --root-motion writes that translation.
Each animation's `extras` carries the clip header (frames, rate, phase, no_wrap,
hold, sync, events), which the engine's glTF dancers read.
"""
import argparse
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from walk_cmd_stream import Mesh
from extract_char_mesh import (SLOTS, TEX_RES, Layout, bake_atlas, build_normals, node_faces, rgb_word,
	build_prim_rows_disc, face_material, local_trs, mat_mul, root_s5,
	unpack_rgb, world_matrices, xform)

# Per-character clip-group -> WorkCel-node maps (index = WorkCel node, value =
# clip node-group id 0..18, None = not clip-animated). Taken from
# interpreting each character's overlay init fn (P_<code>A1.DFS DBI_ entry @
# 0x801da7e4, EXE fn table 0x80057f1c row0) -- the engine builds the identical
# 30-byte table at charstruct+0x36a0 at load time (validated vs the battle RAM).
_ID = list(range(19)) + [None] * 11  # identity: nodes 0..18 <- groups 0..18
NODE_GROUP_MAPS = {
	"HEAT": list(range(13)) + [None] + list(range(13, 19)) + [None] * 10,
	"STRI": list(range(13)) + [None, 13, 14, 15, None, 16, 17, 18] + [None] * 9,
	"FRIE": list(range(13)) + [None, None] + list(range(13, 19)) + [None] * 9,
	"GAS_": list(range(12)) + [None] + list(range(12, 19)) + [None] * 10,
	"KERY": [0, 1, 2, 3, None, 4, 5, 6, 7, 8, 9, 10, 11, 12, None, None, None,
		None, 13, 14, 15, 16, 17, 18] + [None] * 6,
	"HAM_": _ID[:],
	"SHOP": [0, 1, 2, 3, 8, 9, 10, 11, 12, 13, 16] + [None] * 19,
	"KITY": [0, 1, 2, 3] + [None] * 7 + list(range(4, 19)) + [None] * 4,
	"HIRO": _ID[:],
	"PINK": _ID[:],
	"KAPO": _ID[:],
	"ROBO": _ID[:],
	"PET_": list(range(14)) + [16] + [None] * 15,
	"SYOW": list(range(13)) + [None, None] + list(range(13, 19)) + [None] * 9,
}


# ── Clip names ───────────────────────────────────────────────────────────────
#
# The engine selects clips through a MOVE-ID space translated by EXE byte tables
# (wrapper fcn.80030160): ids 0..35 -> u8[0x80055884] (+ 15 transition-variant
# pairs @0x800558a8), solo ids 50-52/60-62/70-72 -> u8[0x800558e4], state ids
# 100+ -> u8[0x800558f0 + id-100]. Attribution: the Dance View
# overlay's 66-entry menu->move-id table @0x8009fe00 (ram_sstate2) pairs 1:1
# with the VIEW.DBI English names (menu order = reversed VIEW index order);
# solo grouping settled by clip length (51-53 = 4-bar, 54-56 = 8-bar ~2x,
# 57-59 = 16-bar ~4x, cast-checked). Letters are alphabetical in move-id order:
# A..Z, ZZ, ZZZ = ids 1..28; id 0 = the Dance View NEUTRAL pose (clip 0).
# Solo ids: decade = class (5x=A, 6x=B, 7x=C), units = bar length (0/1/2 =
# 4/8/16). Clip 60 (the battle idle) is officially WAIT; 62 = INDIVIDUAL;
# 65 = DODGE. The 15 _alt clips are the transition
# variants played when the current clip is the row's from0/from1 (0x800558a8).
def _clip_names():
	names = {}
	t1 = [0, 1, 2, 3, 4, 5, 7, 8, 9, 11, 13, 14, 15, 17, 19, 21, 22, 23, 25,
		27, 29, 31, 32, 33, 35, 37, 39, 41, 43, 44, 45, 46, 47, 48, 49, 50]
	alts = {5: 6, 9: 10, 11: 12, 15: 16, 17: 18, 19: 20, 23: 24, 25: 26,
		27: 28, 29: 30, 33: 34, 35: 36, 37: 38, 39: 40, 41: 42}
	letters = ["NEUTRAL"] + [chr(65 + i) for i in range(26)] + ["ZZ", "ZZZ"]
	for mid in range(29):                      # command moves (letter moves)
		names[t1[mid]] = letters[mid]
	for mid in range(29, 36):                  # type-8 finisher band
		names[t1[mid]] = "FINISH%d" % (mid - 28)
	for base, alt in alts.items():
		names[alt] = names[base] + "_alt"
	solo = {50: 51, 51: 54, 52: 57, 60: 52, 61: 55, 62: 58, 70: 53, 71: 56, 72: 59}
	for mid, clip in solo.items():             # units = bar length, decade = class
		names[clip] = "SOLO_%d_%s" % ({0: 4, 1: 8, 2: 16}[mid % 10],
			"ABC"[mid // 10 - 5])
	names.update({60: "WAIT", 61: "WALK", 62: "INDIVIDUAL",
		63: "ATTACK1", 64: "ATTACK2", 65: "DODGE",
		66: "HIT1", 67: "HIT2", 68: "HIT3", 69: "CAUGHT", 70: "TIRED",
		71: "DOWN1", 72: "DOWN1b", 73: "DOWN2", 74: "DOWN2b",
		75: "DOWN3", 76: "DOWN3b",
		77: "WIN1", 78: "WIN2", 79: "WIN3",
		80: "LOSE1", 81: "LOSE2", 82: "FEVER1", 83: "FEVER2"})
	return names

CLIP_NAMES = _clip_names()


# ── e1 clip codec ──────────────────────────────────────────────────────────────

def _decode_deltas(data, is_root):
	"""Decode one channel's escape-coded delta bytes (fcn.80015d2c port)."""
	deltas, i = [], 0
	n = len(data)
	while i < n:
		b = data[i]; i += 1
		if is_root:
			if b == 0x80:
				if i + 2 > n:
					break
				d = (data[i] << 8) | data[i + 1]
				i += 2
				if d >= 0x8000:
					d -= 0x10000
			else:
				d = b - 256 if b > 127 else b
		else:
			if (b & 0xf0) == 0xf0:
				if i + 1 > n:
					break
				d = ((b << 8) | data[i]) & 0xfff
				i += 1
				if d >= 0x800:
					d -= 0x1000
			else:
				d = b - 0x78
		deltas.append(d)
	return deltas


def parse_clip(buf, base):
	"""Parse one clip; returns header fields + 60 integrated channel curves."""
	block_size, hdrlen = struct.unpack_from("<II", buf, base)
	kf, = struct.unpack_from("<H", buf, base + 8)
	rate = buf[base + 0xa]
	ngroups = buf[base + 0xb]
	node_ids = list(buf[base + 0xc:base + 0xc + ngroups])
	off = base + 4 + hdrlen + 4
	chans = []
	for c in range(3 + ngroups * 3):
		ln, seed = struct.unpack_from("<Hh", buf, off)
		vals = [seed]
		for d in _decode_deltas(buf[off + 4:off + ln], c < 3):
			vals.append(vals[-1] + d)
		chans.append(vals)
		off += ln
	# the clip header (engine/src/model/model.c bust_anim_load): at base + 4 + hdrlen a u32 offset to it, relative to
	# that word: u16 phase, u16 nsync, u8 no_wrap, u8 hold, u16 sync[nsync - 1], then {type, frame, arg} records up to
	# type 0
	hp = base + 4 + hdrlen
	hdr = hp + struct.unpack_from("<I", buf, hp)[0]
	header = {}
	if hdr + 6 <= len(buf):
		phase, nsync = struct.unpack_from("<HH", buf, hdr)
		header = {"phase": phase, "no_wrap": buf[hdr + 4], "hold": buf[hdr + 5],
			"sync": list(struct.unpack_from("<%dH" % max(nsync - 1, 0), buf, hdr + 6)), "events": []}
		ev = hdr + 4 + 2 * nsync
		while ev + 6 <= len(buf) and len(header["events"]) < 32:
			t, fr, arg = struct.unpack_from("<3H", buf, ev)
			if t == 0:
				break
			header["events"].append([t, fr, arg])
			ev += 6
	return {"blockSize": block_size, "kf": kf, "rate": max(rate, 1),
		"ngroups": ngroups, "node_ids": node_ids, "chans": chans, "header": header}


def walk_clips(buf):
	"""Clip base offsets: walk {u32 blockSize} blocks + the {0}{4} trailer/align
	(the engine's own fcn.800159e4 walk)."""
	bases, off = [], 0
	while off + 8 <= len(buf):
		bs, = struct.unpack_from("<I", buf, off)
		if bs == 0:
			off += 0x10                     # trailer {u32 0}{u32 4}{8 pad}
			off = (off + 3) & ~3
			if off + 8 > len(buf) or struct.unpack_from("<I", buf, off)[0] == 0:
				break
			continue
		bases.append(off)
		off += bs + 4
	return bases


def clip_pose(clip, k):
	"""(root_T(x,y,z), {group_id: euler(x,y,z)}) at stored keyframe k (clamped)."""
	ch = clip["chans"]
	def at(c):
		v = ch[c]
		return v[min(k, len(v) - 1)]
	root = (at(0), at(1), at(2))
	eulers = {}
	for g, nid in enumerate(clip["node_ids"]):
		eulers[nid] = (at(3 + g * 3), at(3 + g * 3 + 1), at(3 + g * 3 + 2))
	return root, eulers


def euler_quat(rot):
	"""PSX euler (x,y,z; 4096 = 360 deg) -> glTF quaternion (x,y,z,w), same
	RotMatrix composition M = Rz(vz)*Ry(vy)*Rx(vx) as local_trs."""
	hx, hy, hz = ((a & 0xfff) / 4096.0 * math.pi for a in rot)
	cx, sx = math.cos(hx), math.sin(hx)
	cy, sy = math.cos(hy), math.sin(hy)
	cz, sz = math.cos(hz), math.sin(hz)
	# q = qz * qy * qx (right-to-left application order = Rx first)
	qx = (sx, 0.0, 0.0, cx)
	qy = (0.0, sy, 0.0, cy)
	qz = (0.0, 0.0, sz, cz)
	def qmul(a, b):
		ax, ay, az, aw = a
		bx, by, bz, bw = b
		return (aw * bx + ax * bw + ay * bz - az * by,
			aw * by - ax * bz + ay * bw + az * bx,
			aw * bz + ax * by - ay * bx + az * bw,
			aw * bw - ax * bx - ay * by - az * bz)
	return qmul(qmul(qz, qy), qx)


def mat_quat(M):
	"""Rotation quaternion (x,y,z,w) from a (possibly scaled) 3x3 in a 4x4."""
	R = []
	for i in range(3):
		n = math.sqrt(sum(M[i][j] ** 2 for j in range(3))) or 1.0
		R.append([M[i][j] / n for j in range(3)])
	tr = R[0][0] + R[1][1] + R[2][2]
	if tr > 0:
		s = math.sqrt(tr + 1.0) * 2
		return ((R[2][1] - R[1][2]) / s, (R[0][2] - R[2][0]) / s,
			(R[1][0] - R[0][1]) / s, 0.25 * s)
	i = max(range(3), key=lambda k: R[k][k])
	j, k = (i + 1) % 3, (i + 2) % 3
	s = math.sqrt(max(1.0 + R[i][i] - R[j][j] - R[k][k], 0.0)) * 2 or 1.0
	q = [0.0, 0.0, 0.0, (R[k][j] - R[j][k]) / s]
	q[i] = 0.25 * s
	q[j] = (R[j][i] + R[i][j]) / s
	q[k] = (R[k][i] + R[i][k]) / s
	return tuple(q)


def affine_inv(M):
	R = [row[:3] for row in M[:3]]
	t = [M[i][3] for i in range(3)]
	det = (R[0][0] * (R[1][1] * R[2][2] - R[1][2] * R[2][1])
		- R[0][1] * (R[1][0] * R[2][2] - R[1][2] * R[2][0])
		+ R[0][2] * (R[1][0] * R[2][1] - R[1][1] * R[2][0]))
	c = [[(R[(i + 1) % 3][(j + 1) % 3] * R[(i + 2) % 3][(j + 2) % 3]
		- R[(i + 1) % 3][(j + 2) % 3] * R[(i + 2) % 3][(j + 1) % 3]) / det
		for i in range(3)] for j in range(3)]
	inv = [[c[i][0], c[i][1], c[i][2],
		-(c[i][0] * t[0] + c[i][1] * t[1] + c[i][2] * t[2])] for i in range(3)]
	inv.append([0.0, 0.0, 0.0, 1.0])
	return inv


# ── glb assembly ────────────────────────────────────────────────────────────────

class GlbBuf:
	def __init__(self):
		self.data = bytearray()
		self.views = []
		self.accessors = []

	def _view(self, blob, target=None):
		while len(self.data) % 4:
			self.data.append(0)
		off = len(self.data)
		self.data += blob
		v = {"buffer": 0, "byteOffset": off, "byteLength": len(blob)}
		if target:
			v["target"] = target
		self.views.append(v)
		return len(self.views) - 1

	def acc(self, fmt, comp, typ, rows, target=None, minmax=False):
		blob = b"".join(struct.pack(fmt, *r) for r in rows)
		a = {"bufferView": self._view(blob, target), "componentType": comp,
			"count": len(rows), "type": typ}
		if minmax and rows:
			n = len(rows[0])
			a["min"] = [min(r[i] for r in rows) for i in range(n)]
			a["max"] = [max(r[i] for r in rows) for i in range(n)]
		self.accessors.append(a)
		return len(self.accessors) - 1


def build_glb(out_path, m, rows, lays, clips, gmap, tex_dir, scale, fps,
		root_motion, body_only):
	import json

	# geometry: rest-pose model space, verts deduped per (node, local); faces
	# grouped by material with baked-atlas texturing (same decisions as
	# extract_char_mesh --tex --bake-tex --shade).
	world = world_matrices(m, rows)
	cmap = build_prim_rows_disc(m, lays)
	shade_tab = build_normals(m, rows)

	keep = set(lays)
	if body_only:
		def root_of(n):
			while m.recs[n][0] >= 0:
				n = m.recs[n][0]
			return n
		keep = {n for n in lays if root_of(n) == 0}

	# seam import resolution (engine's export/import tables)
	glob_slot, seam = {}, {}
	for node, t, s, g in rows:
		if node not in lays:
			continue
		for w in lays[node].exports:
			glob_slot[w >> 16] = (node, w & 0xffff)
		for w in lays[node].imports:
			seam[(node, w >> 16)] = glob_slot.get(w & 0xffff)

	def src_of(node, i):
		if i < lays[node].vert_cnt:
			return (node, i)
		return seam.get((node, i))

	local_pos = {}   # (node, local) -> model-space rest position
	for node in keep:
		W = world[node]
		for k, v in enumerate(lays[node].verts()):
			local_pos[(node, k)] = xform(W, v)

	# gather faces -> corner streams per material
	prims = {}       # mtl -> {"pos": [], "uv": [], "joint": [], "idx": []}
	flat_rgb = {}
	bake_jobs = []
	joint_index = {}  # node -> joint slot
	for node, t, s, g in rows:
		if t == 1 and node in keep:
			joint_index[node] = len(joint_index)

	def emit(mtl, corners_data):
		p = prims.setdefault(mtl, {"pos": [], "uv": [], "joint": [], "idx": []})
		base = len(p["pos"])
		for pos, uv, jn in corners_data:
			p["pos"].append(pos)
			p["uv"].append(uv or (0.0, 0.0))
			p["joint"].append(jn)
		n = len(corners_data)
		# the disc's record order is clockwise seen from the front in glTF's frame; glTF's front is counter-clockwise
		# (1229 of FRIE's 1278 triangles face inward in record order)
		tris = [(0, 2, 1)] if n == 3 else [(0, 2, 1), (0, 3, 2)]
		for a, b, c in tris:
			p["idx"] += [base + a, base + b, base + c]

	for node in sorted(keep):
		lay = lays[node]
		if True:
			for off, i, idx, uv, col, rgb in node_faces(lay):
				corners = len(idx)
				srcs = [src_of(node, i_) for i_ in idx]
				if any(s_ is None or s_ not in local_pos for s_ in srcs):
					continue
				if rgb is not None:
					# a literal-colour flat face (.claude/docs/formats/Meshes.md "Primitive records")
					mtl = "flat_%06x" % rgb_word(rgb)
					flat_rgb.setdefault(mtl, unpack_rgb(rgb_word(rgb)))
					col = None
				else:
					mtl = face_material(node, off, i, cmap, col, shade_tab)
				if uv and mtl.startswith("pal"):
					def rec_rgb(k):
						c = shade_tab[k][3] if k < len(shade_tab) else 0x7f7f7f
						return (c & 0xff, (c >> 8) & 0xff, (c >> 16) & 0xff)
					if off in (0x9c, 0x9e):
						b_, _n, st_ = lay.slots[off]
						col2 = struct.unpack_from("<%dH" % corners, m.d,
							b_ + i * st_ + (0xa if off == 0x9c else 0xc))
						if corners == 4:
							col2 = col2[::-1]
						crgb = [rec_rgb(k) for k in col2]
					else:
						crgb = [rec_rgb(k) for k in col]
					bake_jobs.append((int(mtl[3:]), list(uv), crgb))
					mtl = "atlas"
				if (off in (0x9c, 0x9e) and (mtl == "atlas" or mtl.startswith("pal"))
						and col[0] < len(shade_tab)):
					mtl += "_over_%06x" % (shade_tab[col[0]][3] & 0xffffff)
				if mtl.startswith("flat_") and mtl not in flat_rgb and col is not None:
					flat_rgb[mtl] = unpack_rgb(shade_tab[col[0]][3])
				cd = []
				for k in range(corners):
					sn, sl = srcs[k]
					# glTF UV origin is TOP-left (v down) — the raw TIM v maps
					# straight through, NO OBJ-style 1-v flip (the static path's
					# flip is undone by trimesh at export; hand-rolled GLBs must
					# not flip).
					u = (uv[k][0] / 256.0, uv[k][1] / 256.0) if uv else None
					cd.append((local_pos[(sn, sl)], u, joint_index[sn]))
				emit(mtl, cd)

	stem = os.path.splitext(out_path)[0]
	atlas_png = None
	if bake_jobs:
		atlas_png = stem + "_atlas_shaded.png"
		bake_atlas(bake_jobs, tex_dir, stem + "_atlas.png", atlas_png)

	# node tree: glTF node per type-1 bone (+ a scene root carrying --scale)
	gltf_nodes = []
	node_gltf = {}
	for node in sorted(joint_index, key=lambda n: joint_index[n]):
		mo = None
		for n_, t_, s_, g_ in rows:
			if n_ == node:
				mo = s_ + g_
		rot = struct.unpack_from("<3h", m.d, mo)
		trans = struct.unpack_from("<3i", m.d, mo + 0x14)
		extra = struct.unpack_from("<2i", m.d, mo + 0x20)
		parent = m.recs[node][0]
		if parent < 0:
			L = root_s5(rot, (4096, 4096, 4096), trans, extra)
		else:
			L = local_trs(rot, (4096, 4096, 4096),
				(trans[1], trans[2], extra[0]))
		gn = {"name": "node%d" % node,
			"translation": [L[0][3], L[1][3], L[2][3]],
			"rotation": list(mat_quat(L))}
		node_gltf[node] = len(gltf_nodes)
		gltf_nodes.append(gn)
	for node, gi in node_gltf.items():
		parent = m.recs[node][0]
		if parent in node_gltf:
			gltf_nodes[node_gltf[parent]].setdefault("children", []).append(gi)
	root_gis = [gi for node, gi in node_gltf.items() if m.recs[node][0] not in node_gltf]

	buf = GlbBuf()
	# skin: inverse bind matrices (column-major mat4)
	ibm_rows = []
	for node in sorted(joint_index, key=lambda n: joint_index[n]):
		I = affine_inv(world[node])
		ibm_rows.append(tuple(I[r][c_] for c_ in range(4) for r in range(4)))
	ibm_acc = buf.acc("<16f", 5126, "MAT4", ibm_rows)

	# materials + primitives
	from PIL import Image
	images, textures, materials, mat_index = [], [], [], {}
	tex_blob_views = {}

	def png_view(path):
		if path not in tex_blob_views:
			with open(path, "rb") as f:
				tex_blob_views[path] = buf._view(f.read())
		return tex_blob_views[path]

	def material_for(mtl):
		if mtl in mat_index:
			return mat_index[mtl]
		mdef = {"name": mtl, "pbrMetallicRoughness":
			{"metallicFactor": 0.0, "roughnessFactor": 1.0}}   # one-sided: the original culls every body face
		if mtl == "atlas" or "_over_" in mtl or mtl.startswith("pal"):
			png = atlas_png if (mtl == "atlas" or "_over_" in mtl) else \
				os.path.join(tex_dir, "%03d_p%02d.png" % (TEX_RES, int(mtl[3:])))
			if png and os.path.exists(png) and "_over_" in mtl:
				# the face's flat colour shows through the texture's clear texels (the PS1 draws the shade under the
				# texture); glTF has no such layer, and MASK cut those texels (the face would be see-through),
				# so the texture is baked over the colour into an opaque image of its own
				c = int(mtl.rsplit("_", 1)[1], 16)
				under = Image.new("RGBA", Image.open(png).size, (c & 0xff, (c >> 8) & 0xff, (c >> 16) & 0xff, 255))
				over = Image.open(png).convert("RGBA")
				baked = os.path.splitext(png)[0] + "_over_%06x.png" % c
				Image.alpha_composite(under, over).save(baked)
				png = baked
			if png and os.path.exists(png):
				images.append({"bufferView": png_view(png), "mimeType": "image/png"})
				textures.append({"source": len(images) - 1,
					"sampler": 0})
				mdef["pbrMetallicRoughness"]["baseColorTexture"] = {
					"index": len(textures) - 1}
				mdef["alphaMode"] = "MASK"
				mdef["alphaCutoff"] = 0.5
			if "_over_" in mtl:   # baked opaque above: no cut, no tint
				mdef.pop("alphaMode", None)
				mdef.pop("alphaCutoff", None)
		elif mtl.startswith("flat_"):
			r, g, b = flat_rgb.get(mtl, (0.7, 0.7, 0.7))
			mdef["pbrMetallicRoughness"]["baseColorFactor"] = [r, g, b, 1.0]
		else:
			mdef["pbrMetallicRoughness"]["baseColorFactor"] = [0.7, 0.7, 0.7, 1.0]
		materials.append(mdef)
		mat_index[mtl] = len(materials) - 1
		return mat_index[mtl]

	gltf_prims = []
	for mtl, p in sorted(prims.items()):
		pos_acc = buf.acc("<3f", 5126, "VEC3", p["pos"], 34962, minmax=True)
		uv_acc = buf.acc("<2f", 5126, "VEC2", p["uv"], 34962)
		j_acc = buf.acc("<4H", 5123, "VEC4", [(j, 0, 0, 0) for j in p["joint"]], 34962)
		w_acc = buf.acc("<4f", 5126, "VEC4", [(1.0, 0, 0, 0)] * len(p["joint"]), 34962)
		i_acc = buf.acc("<I", 5125, "SCALAR", [(i,) for i in p["idx"]], 34963)
		gltf_prims.append({"attributes": {"POSITION": pos_acc, "TEXCOORD_0": uv_acc,
			"JOINTS_0": j_acc, "WEIGHTS_0": w_acc},
			"indices": i_acc, "material": material_for(mtl)})

	# animations: one per clip; rotation channel per mapped joint
	animations = []
	for ci, clip in enumerate(clips):
		nkf = max(len(c) for c in clip["chans"])
		times = [(i * clip["rate"] / fps,) for i in range(nkf)]
		samplers, channels = [], []
		t_acc = buf.acc("<f", 5126, "SCALAR", times, minmax=True)
		for node, gi in node_gltf.items():
			gid = gmap[node] if node < len(gmap) else None
			if gid is None:
				continue
			quats = []
			for k in range(nkf):
				_root, eul = clip_pose(clip, k)
				quats.append(euler_quat(eul[gid]))
			q_acc = buf.acc("<4f", 5126, "VEC4", quats)
			samplers.append({"input": t_acc, "interpolation": "LINEAR",
				"output": q_acc})
			channels.append({"sampler": len(samplers) - 1,
				"target": {"node": gi, "path": "rotation"}})
		if root_motion and 0 in node_gltf:
			tr = []
			for k in range(nkf):
				r, _ = clip_pose(clip, k)
				# node 0's translation is the root channels x 16, absolute in model units (engine/src/app/scene.c
				# BUST_ROOT_TO_MODEL, checked against the battle RAM by tests/test_pose.c), so the posed body is the engine's
				tr.append(tuple(r[a] * 16.0 for a in range(3)))
			tr_acc = buf.acc("<3f", 5126, "VEC3", tr)
			samplers.append({"input": t_acc, "interpolation": "LINEAR",
				"output": tr_acc})
			channels.append({"sampler": len(samplers) - 1,
				"target": {"node": node_gltf[0], "path": "translation"}})
		idx = clip.get("idx", ci)
		nm = CLIP_NAMES.get(idx)
		# the clip header for the engine's glTF dancers (.claude/docs/engine/CONTENT.md "glTF dancers"): the clip's own frame count
		# (the loop length), frames per stored keyframe, and the header's flags, sync points and event records
		extras = {"frames": clip["kf"], "rate": clip["rate"]}
		extras.update(clip.get("header", {}))
		animations.append({"name": "clip%02d%s" % (idx, "_" + nm if nm else ""),
			"samplers": samplers, "channels": channels, "extras": extras})

	scene_root = {"name": "root", "children": [gi for gi in root_gis],
		"scale": [scale, scale, scale]}
	mesh_node = {"name": "body", "mesh": 0, "skin": 0}
	gltf_nodes.append(scene_root)
	scene_root_i = len(gltf_nodes) - 1
	gltf_nodes.append(mesh_node)
	gltf_nodes[scene_root_i]["children"] = gltf_nodes[scene_root_i]["children"] + [len(gltf_nodes) - 1]

	gltf = {
		"asset": {"version": "2.0", "generator": "OpenGroove extract_char_anim"},
		"scene": 0,
		"scenes": [{"nodes": [scene_root_i]}],
		"nodes": gltf_nodes,
		"meshes": [{"primitives": gltf_prims, "name": "body"}],
		"skins": [{"inverseBindMatrices": ibm_acc,
			"joints": [node_gltf[n] for n in sorted(joint_index, key=lambda n: joint_index[n])],
			"skeleton": scene_root_i}],
		"samplers": [{"magFilter": 9728, "minFilter": 9728,
			"wrapS": 10497, "wrapT": 10497}],
		"animations": animations,
		"materials": materials,
		"bufferViews": buf.views,
		"accessors": buf.accessors,
		"buffers": [{"byteLength": len(buf.data)}],
	}
	if images:
		gltf["images"] = images
		gltf["textures"] = textures

	js = json.dumps(gltf, separators=(",", ":")).encode()
	js += b" " * (-len(js) % 4)
	bin_ = bytes(buf.data) + b"\x00" * (-len(buf.data) % 4)
	glb = (struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(js) + 8 + len(bin_))
		+ struct.pack("<I4s", len(js), b"JSON") + js
		+ struct.pack("<I4s", len(bin_), b"BIN\x00") + bin_)
	with open(out_path, "wb") as f:
		f.write(glb)
	return len(gltf_prims), len(animations)


def main():
	ap = argparse.ArgumentParser(description="Extract character animations (e1) "
		"into a skinned+animated glTF .glb.")
	ap.add_argument("e0", help="P_<code>A2/000.*.bin (entry0 mesh)")
	ap.add_argument("--e1", help="entry1 clip file (default: 001.*.bin next to e0)")
	ap.add_argument("--code", help="4-char dancer code for the node map "
		"(default: derived from the e0 path, e.g. P_FRIEA2 -> FRIE)")
	ap.add_argument("--gltf", required=True, metavar="OUT.glb")
	ap.add_argument("--scale", type=float, default=1.0)
	ap.add_argument("--fps", type=float, default=30.0,
		help="clip frames per second used to time keyframes (kf dt = rate/fps); 30 = the original's natural "
		"speed, 0.6 frames per 50 Hz tick (DancerCtrl rate 0x9999999); a move fitted to the beat runs at "
		"clip frames / its tick span")
	ap.add_argument("--clips", help="clip subset, e.g. '60' or '0-5,60'")
	ap.add_argument("--root-motion", action="store_true",
		help="add the 3 root-translation channels as a node0 translation track: the channels x 16, absolute in "
		"model units, as the engine poses node 0 (scene.c BUST_ROOT_TO_MODEL)")
	ap.add_argument("--body", action="store_true", default=True,
		help="body sub-skeleton only (default; ponytail/prop roots are "
		"procedural-idle driven, not clip-driven)")
	ap.add_argument("--all-nodes", dest="body", action="store_false")
	ap.add_argument("--tex-dir", default=None)
	args = ap.parse_args()

	d2 = os.path.dirname(os.path.abspath(args.e0))
	if args.code is None:
		name = os.path.basename(d2)          # P_FRIEA2
		args.code = name[2:6]
	if args.e1 is None:
		import glob as _g
		c = _g.glob(os.path.join(d2, "001.*.bin"))
		if not c:
			ap.error("no entry1 (001.*.bin) beside e0; pass --e1")
		args.e1 = c[0]
	if args.tex_dir is None:
		name = os.path.basename(d2)
		texn = "3" if name.endswith("4") else "1"
		args.tex_dir = os.path.join(os.path.dirname(os.path.dirname(d2)),
			"PLAYER%sE" % texn, name[:-1] + texn)

	gmap = NODE_GROUP_MAPS.get(args.code)
	if gmap is None:
		ap.error("no node-group map for code %r" % args.code)

	m = Mesh(open(args.e0, "rb").read())
	rows = m.walk()
	lays = {node: Layout(m, s) for node, t, s, g in rows if t == 1}

	buf = open(args.e1, "rb").read()
	bases = walk_clips(buf)
	clips = [parse_clip(buf, b) for b in bases]
	for i, c in enumerate(clips):
		c["idx"] = i
	if args.clips:
		want = set()
		for part in args.clips.split(","):
			if "-" in part:
				a, b = part.split("-")
				want.update(range(int(a), int(b) + 1))
			else:
				want.add(int(part))
		clips = [c for i, c in enumerate(clips) if i in want]
	print("%s: %d clips (kf %d..%d), %d type-1 nodes, map animates %d" %
		(args.code, len(clips), min(c["kf"] for c in clips),
		max(c["kf"] for c in clips), len(lays),
		sum(1 for g in gmap if g is not None)))

	nprims, nanims = build_glb(args.gltf, m, rows, lays, clips, gmap,
		args.tex_dir, args.scale, args.fps, args.root_motion, args.body)
	print("wrote %s (%d primitives, %d animations)" % (args.gltf, nprims, nanims))
	return 0


if __name__ == "__main__":
	sys.exit(main())
