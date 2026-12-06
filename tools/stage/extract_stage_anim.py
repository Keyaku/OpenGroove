#!/usr/bin/env python3
"""Extract a stage's crowd/prop e1 animation into a skinned+animated glTF .glb.

Some stages carry an extra DFS bin in the character e1 clip-stream format that
animates a hierarchical sub-skeleton of the STAGE mesh (ST_HAM e14 =
3 clips driving the 11-node crowd puppet, stage-mesh root-0 subtree).
This exports that puppet subtree as its own skinned .glb with the clips as glTF
animations — the same codec/quaternion path as tools/mesh/extract_char_anim.py,
but with the STAGE face/material semantics (flag u16 = TIM index + CLUT row,
RING-order quads, per-(TIM,row) baked atlases).

The clip-group -> node map is the stage analogue of the character overlay maps:
written by the stage overlay's setup fn into overlay BSS (HAM: 30-byte table @
0x801e41d0, recovered by emulating the setup with tools/stage/emu_floor.py).

Usage:
    extract_stage_anim.py MESH.bin ANIM.bin --code HAM --tex-dir DIR \
        --dfs ST_HAM.DFS --gltf OUT.glb [--scale N] [--fps N] [--root N]
"""
import argparse
import json
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "mesh"))

from walk_cmd_stream import Mesh
from extract_char_mesh import (Layout, world_matrices, xform, build_normals,
	unpack_rgb, local_trs, root_s5)
from extract_char_anim import (walk_clips, parse_clip, clip_pose, euler_quat,
	mat_quat, affine_inv, GlbBuf)
from extract_stage_mesh import (STAGE_SLOTS, stage_faces, bake_tim_atlas,
	dfs_tim_table)

# Per-stage clip-group -> stage-node maps (index = stage mesh node, value =
# clip node-group id 0..18, None = not clip-animated). Extracted by emulating
# the stage overlay setup fn (emu_floor.run_setup) and reading the 30-byte map
# table it writes into overlay BSS — HAM's @0x801e41d0 is byte-identical to the
# SHOP character map (the crowd puppet is a dog rig).
CROWD_MAPS = {
	"HAM": [0, 1, 2, 3, 8, 9, 10, 11, 12, 13, 16],
}


def subtree(m, root):
	keep, stack = set(), [root]
	while stack:
		n = stack.pop()
		keep.add(n)
		stack += [k for k in range(m.n) if m.recs[k][0] == n]
	return keep


def build_crowd_glb(out_path, m, rows, lays, keep, clips, gmap, tex_dir,
		tim_tbl, scale, fps):
	tim_res, tim_uv0 = tim_tbl[0], tim_tbl[1]
	world = world_matrices(m, rows)
	shade_tab = build_normals(m, rows)

	# every subtree node becomes a glTF node (type-0 = transform-only bones,
	# e.g. HAM puppet nodes 1/4/5/6 — animated parents without geometry); only
	# type-1 nodes with a layout carry geometry and become skin joints.
	tree_nodes = sorted(keep)
	joint_index = {}
	for node, t, s, g in rows:
		if t == 1 and node in keep and node in lays:
			joint_index[node] = len(joint_index)

	# seam import resolution (stage meshes rarely use it, but it is free)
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

	local_pos = {}  # (node, local) -> model-space rest position
	for node in joint_index:
		W = world[node]
		for k, v in enumerate(lays[node].verts()):
			local_pos[(node, k)] = xform(W, v)

	def rec_rgb(k):
		c = shade_tab[k][3] if k < len(shade_tab) else 0x7f7f7f
		return (c & 0xff, (c >> 8) & 0xff, (c >> 16) & 0xff)

	# faces -> per-material corner streams (stage semantics: flag = TIM+row,
	# RING quads already permuted by stage_faces; hand-rolled GLB = NO v flip)
	prims = {}
	flat_rgb = {}
	bake_jobs = {}  # (tim, row) -> bake_atlas jobs
	for node in sorted(joint_index):
		lay = lays[node]
		for off in STAGE_SLOTS:
			for idx, uv, col, rgb, flag in stage_faces(m, lay, off):
				srcs = [src_of(node, i) for i in idx]
				if any(s_ is None or s_ not in local_pos for s_ in srcs):
					continue
				if uv is not None and flag is not None:
					tim, row = flag & 0x1f, (flag >> 8) & 0xff
					if tim >= len(tim_res):
						tim, row = 0, 0
					u0, v0 = tim_uv0[tim]
					if u0 or v0:
						uv = [(u - u0, v - v0) for u, v in uv]
					mtl = "t%dp%d" % (tim, row)
					crgb = ([rgb] * len(idx) if rgb is not None
						else [rec_rgb(k) for k in col])
					buv, brgb = list(uv), crgb
					if len(idx) == 4:  # bake_atlas splits quads as a STRIP
						buv = [uv[j] for j in (0, 1, 3, 2)]
						brgb = [crgb[j] for j in (0, 1, 3, 2)]
					bake_jobs.setdefault((tim, row), []).append((row, buv, brgb))
					nuv = [(u / 256.0, v / 256.0) for u, v in uv]
				else:
					if col and col[0] < len(shade_tab):
						mtl = "flat_%06x" % (shade_tab[col[0]][3] & 0xffffff)
						flat_rgb.setdefault(mtl, unpack_rgb(shade_tab[col[0]][3]))
					else:
						mtl = "untex"
					nuv = None
				p = prims.setdefault(mtl, {"pos": [], "uv": [], "joint": [], "idx": []})
				base = len(p["pos"])
				for k in range(len(idx)):
					sn, sl = srcs[k]
					p["pos"].append(local_pos[(sn, sl)])
					p["uv"].append(nuv[k] if nuv else (0.0, 0.0))
					p["joint"].append(joint_index[sn])
				tris = [(0, 1, 2)] if len(idx) == 3 else [(0, 1, 2), (0, 2, 3)]
				for a, b, c in tris:
					p["idx"] += [base + a, base + b, base + c]

	stem = os.path.splitext(out_path)[0]
	mtl_pngs = {}
	for (tim, row), jobs in sorted(bake_jobs.items()):
		out_png = "%s_t%dp%d.png" % (stem, tim, row)
		shd_png = "%s_t%dp%d_shaded.png" % (stem, tim, row)
		bake_tim_atlas(jobs, tex_dir, tim_res[tim], out_png, shd_png)
		mtl_pngs["t%dp%d" % (tim, row)] = shd_png

	# node tree: glTF node per subtree node, disc rest TRS (char-path port)
	gltf_nodes, node_gltf = [], {}
	for node in tree_nodes:
		mo = None
		for n_, t_, s_, g_ in rows:
			if n_ == node:
				mo = s_ + g_
		rot = struct.unpack_from("<3h", m.d, mo)
		trans = struct.unpack_from("<3i", m.d, mo + 0x14)
		extra = struct.unpack_from("<2i", m.d, mo + 0x20)
		if m.recs[node][0] < 0:
			L = root_s5(rot, (4096, 4096, 4096), trans, extra)
		else:
			L = local_trs(rot, (4096, 4096, 4096),
				(trans[1], trans[2], extra[0]))
		node_gltf[node] = len(gltf_nodes)
		gltf_nodes.append({"name": "node%d" % node,
			"translation": [L[0][3], L[1][3], L[2][3]],
			"rotation": list(mat_quat(L))})
	for node, gi in node_gltf.items():
		parent = m.recs[node][0]
		if parent in node_gltf:
			gltf_nodes[node_gltf[parent]].setdefault("children", []).append(gi)
	root_gis = [gi for node, gi in node_gltf.items()
		if m.recs[node][0] not in node_gltf]

	buf = GlbBuf()
	ibm_rows = []
	for node in sorted(joint_index, key=lambda n: joint_index[n]):
		I = affine_inv(world[node])
		ibm_rows.append(tuple(I[r][c] for c in range(4) for r in range(4)))
	ibm_acc = buf.acc("<16f", 5126, "MAT4", ibm_rows)

	images, textures, materials, mat_index = [], [], [], {}

	def material_for(mtl):
		if mtl in mat_index:
			return mat_index[mtl]
		mdef = {"name": mtl, "pbrMetallicRoughness":
			{"metallicFactor": 0.0, "roughnessFactor": 1.0}, "doubleSided": True}
		png = mtl_pngs.get(mtl)
		if png and os.path.exists(png):
			with open(png, "rb") as f:
				images.append({"bufferView": buf._view(f.read()),
					"mimeType": "image/png"})
			textures.append({"source": len(images) - 1, "sampler": 0})
			mdef["pbrMetallicRoughness"]["baseColorTexture"] = {
				"index": len(textures) - 1}
			mdef["alphaMode"] = "MASK"
			mdef["alphaCutoff"] = 0.5
		elif mtl.startswith("flat_"):
			r, g, b = flat_rgb.get(mtl, (0.7, 0.7, 0.7))
			mdef["pbrMetallicRoughness"]["baseColorFactor"] = [r, g, b, 1.0]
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
		animations.append({"name": "crowd%02d" % ci,
			"samplers": samplers, "channels": channels})

	scene_root = {"name": "root", "children": root_gis[:],
		"scale": [scale, scale, scale]}
	gltf_nodes.append(scene_root)
	scene_root_i = len(gltf_nodes) - 1
	gltf_nodes.append({"name": "crowd", "mesh": 0, "skin": 0})
	gltf_nodes[scene_root_i]["children"].append(len(gltf_nodes) - 1)

	gltf = {
		"asset": {"version": "2.0", "generator": "OpenGroove extract_stage_anim"},
		"scene": 0,
		"scenes": [{"nodes": [scene_root_i]}],
		"nodes": gltf_nodes,
		"meshes": [{"primitives": gltf_prims, "name": "crowd"}],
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
	return len(gltf_prims), len(animations), len(joint_index)


def main():
	ap = argparse.ArgumentParser(description="Extract a stage crowd/prop e1 "
		"animation bin into a skinned+animated glTF .glb.")
	ap.add_argument("e0", help="the stage DFS's walker/mesh entry")
	ap.add_argument("anim", help="the stage's e1-format animation bin (e.g. ST_HAM e14)")
	ap.add_argument("--code", required=True, help="stage code for the group map (e.g. HAM)")
	ap.add_argument("--tex-dir", required=True,
		help="dfs_unpack'd stage dir holding the per-CLUT-row TIM PNGs")
	ap.add_argument("--dfs", required=True, help="the ST_<CODE>.DFS itself")
	ap.add_argument("--gltf", required=True, metavar="OUT.glb")
	ap.add_argument("--root", type=int, default=0,
		help="stage mesh root node of the animated subtree (default 0)")
	ap.add_argument("--scale", type=float, default=1.0)
	ap.add_argument("--fps", type=float, default=60.0)
	args = ap.parse_args()

	gmap = CROWD_MAPS.get(args.code.upper())
	if gmap is None:
		sys.exit("no crowd group map for stage %r (known: %s)"
			% (args.code, " ".join(sorted(CROWD_MAPS))))

	m = Mesh(open(args.e0, "rb").read())
	rows = m.walk()
	lays = {node: Layout(m, s) for node, t, s, g in rows if t == 1}
	keep = subtree(m, args.root)

	buf = open(args.anim, "rb").read()
	clips = [parse_clip(buf, b) for b in walk_clips(buf)]
	tim_tbl = dfs_tim_table(open(args.dfs, "rb").read())

	nprims, nanims, njoints = build_crowd_glb(args.gltf, m, rows, lays, keep,
		clips, gmap, args.tex_dir, tim_tbl, args.scale, args.fps)
	print("crowd: %d joints, %d primitives, %d animations (kf %s) -> %s"
		% (njoints, nprims, nanims,
		"/".join(str(c["kf"]) for c in clips), args.gltf))
	return 0


if __name__ == "__main__":
	sys.exit(main())
