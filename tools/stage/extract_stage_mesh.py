#!/usr/bin/env python3
"""Disc-only stage mesh extractor for Bust a Groove (EU) — ST_<CODE>.DFS.

The stage geometry entry is the SAME node/walker container as the
character entry0 (`u32 node_count` + N×16-B directory + walker command stream), so
this tool reuses tools/mesh/walk_cmd_stream.Mesh + tools/mesh/extract_char_mesh's Layout/pose machinery.
Differences from the character body, all checked against the frozen FRIE battle
RAM (stage WorkCel array @0x800a5a94, 27 nodes; prim pools node+0xf8):

  * Structure: ~24 independent roots (flat prop list), all type-1; posed by the
    same loader-seed root_s5 placement + child TRS. Disc pose reproduces the RAM
    world matrices EXACTLY through the const VIEW @0x80061410 for every
    identity-R node (nodes with small R deviations in the dump are live-animated
    props — fans/crowd — whose rest pose is still the disc TRS).
  * Materials: the textured prim flag u16 is (b1 << 8) | b0 where
        b0 = TIM index (the stage DFS's TIM entries, in DFS order)
        b1 = CLUT row within that TIM
    On FRIE (RAM pool clut/tpage == the b0-th TIM's VRAM placement +
    row b1, 531/531 prims) and structurally on all 12 stages (every stage's
    used (b0,b1) set fits inside its TIM list / per-TIM CLUT row count).
  * Extra prim slots the character never used (packer strides pin the GPU type):
        0xa0 POLY_FT3 (16B): pad@0 · idx u8[3]@1 · rgb u8[3]+pad@4 · uv u8[6]@8  · flag u16@0xe
        0xa2 POLY_FT4 (20B): idx u8[4]@0        · rgb u8[3]+pad@4 · uv u8[8]@8  · flag u16@0x10
        0xa4 = 0x94 GT3 layout (20B), 0xa6 = 0x96 GT4 layout (24B) — different
        runtime lighting mode, same disc record.
    The FT slots carry a LITERAL flat rgb (0x7f7f7f = neutral) instead of
    shade-table indices; ROBO's whole stage is 0xa2.
  * QUAD corner order: idx u8[4] is RING order (diagonal test: 666/0 quads have
    the (0,2)/(1,3) diagonals longer), and the uv/col arrays pair with idx
    REVERSED, perm [3, 2, 1, 0], as on the characters. Matched by screen
    position, every stage GT4 of the real packets pairs its corners with the
    reversed arrays (HIRO frame 1000: 50/50, FRIE battle RAM: 189/189).

Output: glTF 2.0 .glb + per-TIM baked colour-correct atlas PNGs
(`<stem>_tim<k>{,_shaded}.png`), mirroring the character pipeline.

Usage:
    extract_stage_mesh.py ENTRY.bin --tex-dir DIR --gltf OUT.glb [--scale N]
"""

import argparse
import math
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "mesh"))

from walk_cmd_stream import Mesh
import extract_char_mesh as ecm
from extract_char_mesh import Layout, S5_SCALE, world_matrices, xform, build_normals, unpack_rgb

# off -> (stride, corners, idx_off, uv_off, col_kind, flag_off)
#   col_kind: 'idx'  = col u16[corners]@4 -> global shade-table indices (GT prims)
#             'rgb'  = literal rgb u8[3]@4, one per face (FT prims)
#             'idx2' = GT + a second col table (composite pair slots 0x9c/0x9e)
#             None   = untextured gouraud (col@4 idx, no uv/flag worth reading)
STAGE_SLOTS = {
	0x94: (20, 3, 1, 0x0c, "idx", 0x12),
	0x96: (24, 4, 0, 0x0c, "idx", 0x14),
	0x98: (12, 3, 1, None, "idx", None),
	0x9a: (12, 4, 0, None, "idx", None),
	0x9c: (24, 3, 1, 0x10, "idx2", 0x16),
	0x9e: (32, 4, 0, 0x14, "idx2", 0x1c),
	0xa0: (16, 3, 1, 0x08, "rgb", 0x0e),
	0xa2: (20, 4, 0, 0x08, "rgb", 0x10),
	0xa4: (20, 3, 1, 0x0c, "idx", 0x12),
	0xa6: (24, 4, 0, 0x0c, "idx", 0x14),
}

QUAD_PERM = (3, 2, 1, 0)  # uv/col array index for idx ring corner k (checked against the RAM)


def stage_faces(m, lay, off):
	"""Yield (idx, uv, col, rgb, flag) per prim of one slot.

	idx = vertex indices in strip order; uv/col permuted onto idx corners; rgb is
	the FT slots' literal face colour (else None); flag the raw u16 (else None)."""
	stride, corners, idx_off, uv_off, kind, flag_off = STAGE_SLOTS[off]
	d = m.d
	base, n, st = lay.slots[off]
	assert st == stride
	for i in range(n):
		r = base + i * stride
		idx = tuple(d[r + idx_off:r + idx_off + corners])
		uv = col = rgb = flag = None
		if kind in ("idx", "idx2"):
			col = struct.unpack_from("<%dH" % corners, d, r + 4)
		elif kind == "rgb":
			rgb = (d[r + 4], d[r + 5], d[r + 6])
		if uv_off is not None:
			uv = [(d[r + uv_off + 2 * k], d[r + uv_off + 2 * k + 1]) for k in range(corners)]
		if flag_off is not None:
			flag = struct.unpack_from("<H", d, r + flag_off)[0]
		if corners == 4:
			if uv is not None:
				uv = [uv[p] for p in QUAD_PERM]
			if col is not None:
				col = tuple(col[p] for p in QUAD_PERM)
		yield idx, uv, col, rgb, flag


def dfs_tim_table(db):
	"""TIM list from a stage DFS: (tim_res, tim_uv0, tim_page, tim_cluty, tim_clut).

	DFS-index order (CLUT-only palette-cycling banks keep their slot); tim_uv0 =
	each TIM's place in its texture page (a sub-page prop TIM's), which the overlay's
	packets (the floor, the sky) hold added and the mesh's faces do not;
	tim_page/tim_cluty/tim_clut locate it for tpage/CLUT resolution."""
	u32 = lambda o: struct.unpack_from("<I", db, o)[0]
	u16 = lambda o: struct.unpack_from("<H", db, o)[0]
	tim_res, tim_uv0, tim_page, tim_cluty, tim_clut = [], [], [], [], []
	for i in range(u32(4)):
		eo = u32(8 + 8 * i)
		if db[eo:eo + 4] != b"\x10\x00\x00\x00":
			continue
		flags = u32(eo + 4)
		cy, cbase = -1, -1
		o = eo + 8
		if flags & 8:
			cx, cy = u16(o + 4), u16(o + 6)
			cbase = (cy << 6) | (cx >> 4)  # full CLUT id of row 0
			o += u32(o)
		px, py = u16(o + 4), u16(o + 6)
		pmode = flags & 7
		tpw = 4 if pmode == 0 else 2 if pmode == 1 else 1  # texels per VRAM word
		tim_res.append(i)
		tim_uv0.append(((px & 0x3f) * tpw, py & 0xff))
		tim_page.append((px // 64) | ((py // 256) << 4))
		tim_cluty.append(cy)
		tim_clut.append(cbase)
	return tim_res, tim_uv0, tim_page, tim_cluty, tim_clut


def bake_tim_atlas(jobs, tex_dir, res, out_png, shaded_png):
	"""Bake one TIM's faces via extract_char_mesh.bake_atlas (row -> <res>_p<row>.png)."""
	old = ecm.TEX_RES
	ecm.TEX_RES = res
	try:
		return ecm.bake_atlas(jobs, tex_dir, out_png, shaded_png)
	finally:
		ecm.TEX_RES = old


def write_gltf(path, out_v, faces, mtl_imgs, flat_mtls):
	"""Minimal glb writer: faces = [(mtl, [global vidx], [uv or None])]."""
	import numpy as np
	import trimesh
	from trimesh.visual.material import PBRMaterial
	from trimesh.visual.texture import TextureVisuals
	from PIL import Image

	by_mtl = {}
	for mtl, vis, uvs in faces:
		by_mtl.setdefault(mtl, []).append((vis, uvs))
	meshes = []
	for mtl, fl in by_mtl.items():
		vert_list, uv_list, face_idx = [], [], []
		corner = 0
		for vis, uvs in fl:
			n = len(vis)
			base = corner
			for k in range(n):
				vert_list.append(out_v[vis[k] - 1])
				uv_list.append(list(uvs[k]) if uvs else [0.0, 0.0])
				corner += 1
			# idx corners are RING order; the disc's front is clockwise in glTF's frame, glTF's counter-clockwise, so the
			# triangles are (0,2,1)+(0,3,2) (FRIE's outer walls, seen from inside, face outward in
			# record order; the engine reads glTF's front back into record order, model/mesh_gltf.c)
			tris = [(0, 2, 1)] if n == 3 else [(0, 2, 1), (0, 3, 2)]
			for tc in tris:
				face_idx.append([base + tc[0], base + tc[1], base + tc[2]])
		verts = np.array(vert_list, dtype=float)
		farr = np.array(face_idx, dtype=int)
		img = mtl_imgs.get(mtl)
		if img is not None:
			# _abr materials are semi-transparent (PSX ABR in the name; glTF has
			# no additive/subtractive blending, BLEND is the closest carrier)
			alpha = ({"alphaMode": "BLEND"} if "_abr" in mtl
				else {"alphaMode": "MASK", "alphaCutoff": 0.5})
			mat = PBRMaterial(name=mtl, baseColorTexture=img,
				metallicFactor=0.0, roughnessFactor=1.0, doubleSided=False, **alpha)
			visual = TextureVisuals(image=img, material=mat,
				uv=np.array(uv_list, dtype=float))
		else:
			r, g, b = flat_mtls.get(mtl, (0.7, 0.7, 0.7))
			mat = PBRMaterial(name=mtl, baseColorFactor=(r, g, b, 1.0),
				metallicFactor=0.0, roughnessFactor=1.0, doubleSided=False)
			visual = TextureVisuals(image=None, material=mat)
		meshes.append(trimesh.Trimesh(vertices=verts, faces=farr,
			visual=visual, process=False))
	trimesh.Scene(meshes).export(path, file_type="glb")


def main():
	ap = argparse.ArgumentParser(description="Extract a stage mesh (disc-only) to glTF.")
	ap.add_argument("e0", help="the stage DFS's walker/mesh entry (NNN.<count>000000.bin)")
	ap.add_argument("--tex-dir", required=True,
		help="dfs_unpack'd stage dir holding the per-CLUT-row TIM PNGs (<res>_p<row>.png)")
	ap.add_argument("--gltf", required=True, metavar="OUT.glb")
	ap.add_argument("--dfs", help="the ST_<CODE>.DFS itself; enables exact TIM indexing "
		"(CLUT-only TIMs keep their slot) + the place of sub-page TIMs, for the overlay's packets")
	ap.add_argument("--scale", type=float, default=1.0)
	ap.add_argument("--no-bake", action="store_true",
		help="bind the raw per-row palette PNGs instead of baking per-TIM atlases")
	ap.add_argument("--floor", metavar="CODE",
		help="reconstruct the procedural floor by emulating the stage overlay "
		"(tools/stage/emu_floor.py); CODE = stage code for the id table. Needs --dfs.")
	ap.add_argument("--exe", help="path to SCES_013.13 (required by --floor)")
	ap.add_argument("--sky", metavar="RAM",
		help="reconstruct the procedural skybox: run the overlay frame pass on this "
		"battle RAM image at 8 camera yaws and un-project the sky strips onto a "
		"cylinder (needs --floor for the stage code / radius)")
	args = ap.parse_args()

	m = Mesh(open(args.e0, "rb").read())
	rows = m.walk()
	lays = {node: Layout(m, s) for node, t, s, g in rows if t == 1}
	# the roots' 0.375 on their rotation as on their translation, as the engine draws a stage
	world = world_matrices(m, rows, root_scale=S5_SCALE)
	shade_tab = build_normals(m, rows)

	# TIM order = the stage DFS's TIM entries in DFS order = the numeric order of
	# the unpacked `<res>_p<row>.png` resource indices (dfs_unpack keeps DFS index
	# order). flag b0 & 0x1f indexes this list; b0 >> 5 = blend mode (0 opaque,
	# m >= 1 semi-transparent with GPU ABR = m - 1); b1 is the CLUT row.
	# With --dfs the list is read from the DFS itself, so CLUT-only TIMs (0-dim
	# palette-cycling banks, e.g. HIRO e5) keep their index slot, and each TIM's
	# VRAM placement gives its origin in the texture page (u0, v0). A mesh face's UVs
	# are the TIM's own (prim_template_build 0x80028148 adds the origin to them); the
	# overlay's packets (floor, sky) address the page, so theirs are taken off it.
	if args.dfs:
		tim_res, tim_uv0, tim_page, tim_cluty, tim_clut = dfs_tim_table(
			open(args.dfs, "rb").read())
	else:
		import glob as _glob
		tim_res = sorted({int(os.path.basename(p)[:3])
			for p in _glob.glob(os.path.join(args.tex_dir, "[0-9][0-9][0-9]_p[0-9][0-9].png"))})
		tim_uv0 = [(0, 0)] * len(tim_res)
		tim_page = tim_cluty = tim_clut = []
	if not tim_res:
		sys.exit("no TIMs found (%s)" % (args.dfs or args.tex_dir))

	# World-posed verts, one per (node, local); seam import/export tables resolved
	# exactly like the character extractor (stages rarely use them, but Layout
	# already parses the +0x84/+0x88 tables so the resolution is free).
	# a type-2 node draws its type-1 source's geometry under its own matrix (the state's second word is the offset to the
	# source: STRI's walls, nodes 4k..4k+2 draw node 4k+3; engine/src/model/model.c bust_mesh_faces).
	draws = [(node, node) for node in lays]
	for node, t, s, g in rows:
		if t == 2:
			src = node + struct.unpack_from("<i", m.d, s + 4)[0]
			if src in lays:
				draws.append((node, src))
	out_v, vmap = [], {}
	for node, src in draws:
		W = world[node]
		for k, v in enumerate(lays[src].verts()):
			vmap[(node, k)] = len(out_v) + 1
			out_v.append(xform(W, v))
	glob_slot, seam = {}, {}
	for node, t, s, g in rows:
		if node not in lays:
			continue
		for w in lays[node].exports:
			glob_slot[w >> 16] = (node, w & 0xffff)
		for w in lays[node].imports:
			seam[(node, w >> 16)] = glob_slot.get(w & 0xffff)

	def pool_vert(node, i, geo=None):
		geo = node if geo is None else geo
		if i < lays[geo].vert_cnt:
			return vmap.get((node, i))
		src = seam.get((geo, i))
		return vmap.get(src) if src else None

	def rec_rgb(k):
		c = shade_tab[k][3] if k < len(shade_tab) else 0x7f7f7f
		return (c & 0xff, (c >> 8) & 0xff, (c >> 16) & 0xff)

	faces = []      # (mtl, [global vidx], [normalized uv] or None)
	flat_mtls = {}
	bake_jobs = {}  # tim k -> [(row, uv, corner rgb)]
	stats = {}
	mode_stats = {}
	dropped = 0
	for node, geo in draws:
		lay = lays[geo]
		def all_faces():
			for off_ in STAGE_SLOTS:
				for face in stage_faces(m, lay, off_):
					yield (off_,) + tuple(face)
			# the flat slots (.claude/docs/formats/Meshes.md "Primitive records"); their blend byte is not carried into the glTF
			for off_, _i, idx_, uv_, col_, rgb_, _abr, flag_ in ecm.flat_faces(lay):
				yield off_, idx_, uv_, col_, rgb_, flag_
		if True:
			for off, idx, uv, col, rgb, flag in all_faces():
				gv = [pool_vert(node, i, geo) for i in idx]
				if None in gv:
					dropped += 1
					continue
				stats[off] = stats.get(off, 0) + 1
				if uv is not None and flag is not None:
					tim, row = flag & 0x1f, (flag >> 8) & 0xff
					# b0 >> 5 = blend mode (prim builder fcn.80028148):
					# 0 = opaque; m >= 1 = SetSemiTrans(1) with
					# tpage ABR = m - 1 (0 avg, 1 additive, 2 subtractive, 3 B+F/4).
					mode = flag >> 5 & 7
					if mode:
						mode_stats[mode] = mode_stats.get(mode, 0) + 1
					if tim >= len(tim_res):
						print("WARN: flag %04x -> TIM %d out of range (%d TIMs)"
							% (flag, tim, len(tim_res)))
						tim, row = 0, 0
					# One material (and one baked atlas) per (TIM, CLUT row):
					# stages reuse the same texels under several rows (palette-
					# cycling animation, e.g. HIRO/KAPO/KERY lights), so a single
					# per-TIM atlas cannot hold them all -- per-row baking is
					# conflict-free by construction.
					mtl = "t%dp%d" % (tim, row)
					if mode:
						mtl += "_abr%d" % (mode - 1)
					if not args.no_bake:
						crgb = ([rgb] * len(idx) if rgb is not None
							else [rec_rgb(k) for k in col])
						# ecm.bake_atlas splits quads as a STRIP (0,1,2)+(1,3,2);
						# the corners are in ring order, so reorder ring->strip.
						buv, brgb = list(uv), crgb
						if len(idx) == 4:
							buv = [uv[j] for j in (0, 1, 3, 2)]
							brgb = [crgb[j] for j in (0, 1, 3, 2)]
						bake_jobs.setdefault((tim, row), []).append((row, buv, brgb))
					nuv = [(u / 256.0, 1.0 - v / 256.0) for u, v in uv]
					faces.append((mtl, gv, nuv))
				else:
					# untextured: a literal colour (the flat literal slots), else the shade table record's base colour
					if rgb is not None:
						mtl = "flat_%06x" % ecm.rgb_word(rgb)
						flat_mtls.setdefault(mtl, unpack_rgb(ecm.rgb_word(rgb)))
					elif col and col[0] < len(shade_tab):
						mtl = "flat_%06x" % (shade_tab[col[0]][3] & 0xffffff)
						flat_mtls.setdefault(mtl, unpack_rgb(shade_tab[col[0]][3]))
					else:
						mtl = "untex"
					faces.append((mtl, gv, None))

	if args.floor:
		# Procedural floor: the stage overlay builds it at runtime (no geometry on
		# disc) — emulate its setup + one frame pass to recover the tile quads
		# (world corners via GTE vertex tags, per-tile 64x64 UV window, TIM index
		# via sentinel descriptors).
		# CLUT row = 0: the engine's per-TIM descriptor points at the TIM's CLUT
		# block origin (FRIE RAM: clut 2173 = e2 row 0).
		import emu_floor
		ovl = emu_floor.overlay_from_dfs(open(args.dfs, "rb").read())
		grid = emu_floor.emulate_floor(open(args.exe, "rb").read(), ovl,
			emu_floor.STAGE_IDS[args.floor])
		nfloor = 0
		for pr in grid.prims:
			if "world" not in pr:
				continue
			tim = pr["tpage"]  # sentinel tpage = DFS TIM index
			# sentinel clut = 0x100+tim; the overlay adds row*64 for the CLUT row
			# (per-tile: HIRO's checkerboard alternates two rows of the same TIM)
			row = (pr["clut"] - 0x100 - tim) // 64
			if tim >= len(tim_res) or not 0 <= row < 64:
				print("WARN: floor TIM %d / clut %#x out of range" % (tim, pr["clut"]))
				continue
			gv = []
			for x, y, z in pr["world"]:  # prim XY order: TL TR BL BR (Z-order)
				out_v.append((x, y, z))
				gv.append(len(out_v))
			u, v = pr["u"], pr["v"]
			u0, v0 = tim_uv0[tim]
			zuv = [(u - u0, v - v0), (u + 63 - u0, v - v0),
				(u - u0, v + 63 - v0), (u + 63 - u0, v + 63 - v0)]
			mtl = "t%dp%d" % (tim, row)
			if not args.no_bake:
				bake_jobs.setdefault((tim, row), []).append(
					(row, zuv, [(0x80, 0x80, 0x80)] * 4))
			ring = [0, 1, 3, 2]  # Z-order -> ring, matching the mesh faces
			faces.append((mtl, [gv[j] for j in ring],
				[(zuv[j][0] / 256.0, 1.0 - zuv[j][1] / 256.0) for j in ring]))
			nfloor += 1
		print("floor: %d tile quads (of %d built prims)%s" % (nfloor, len(grid.prims),
			" FAULT: %s" % grid.fault if grid.fault else ""))

	if args.sky and args.floor:
		# Procedural skybox: the overlay draws the sky as screen-space panorama
		# strips scrolled by camera yaw. run_sky_pano re-runs the
		# frame pass at 8 yaws on the battle RAM with a real-GTE interpreter and
		# un-projects the strips; here they land on a cylinder around the stage.
		import emu_floor
		import math
		dfs_bytes = open(args.dfs, "rb").read()
		res, sfault = emu_floor.run_sky_pano(open(args.sky, "rb").read(),
			emu_floor.overlay_from_dfs(dfs_bytes),
			emu_floor.STAGE_IDS[args.floor],
			emu_floor.dfs_tim_descriptors(dfs_bytes))
		if sfault:
			print("sky: FAULT %s (skipped)" % sfault)
			res = {"strips": []}
		# radius: past the floor plane (or a default when the floor was empty)
		ext = max((abs(v[c]) for pr in (grid.prims if args.floor else [])
			if "world" in pr for v in pr["world"] for c in (0, 2)), default=6656)
		rad = ext * 3
		cam = res.get("cam", (0.0, 0.0, 0.0))
		nsky = 0
		for clut, tpage, uv, dirs in res["strips"]:
			# Resolve strip -> TIM by tpage, disambiguating same-page sub-TIMs
			# (e.g. KITY's three tpage-13 props) by CLUT base: rows step +64
			# (next VRAM line), so (clut - base) must be a small multiple of 64.
			cands = [t for t in range(len(tim_page)) if tim_page[t] == tpage]
			if not cands:
				print("WARN: sky tpage %d matches no TIM" % tpage)
				continue
			best = [t for t in cands if tim_clut[t] >= 0
				and (clut - tim_clut[t]) % 64 == 0 and 0 <= clut - tim_clut[t] < 64 * 64]
			tim = min(best, key=lambda t: clut - tim_clut[t]) if best else cands[0]
			row = max(0, (clut >> 6) - tim_cluty[tim]) if tim_cluty[tim] >= 0 else 0
			gv = []
			for d in dirs:
				t = rad / (math.hypot(d[0], d[2]) or 1e-6)
				out_v.append(tuple(cam[i] + d[i] * t for i in range(3)))
				gv.append(len(out_v))
			u0v0 = tim_uv0[tim]
			zuv = [(uv[i * 2] - u0v0[0], uv[i * 2 + 1] - u0v0[1]) for i in range(4)]
			mtl = "t%dp%d" % (tim, row)
			if not args.no_bake:
				bake_jobs.setdefault((tim, row), []).append(
					(row, zuv, [(0x80, 0x80, 0x80)] * 4))
			ring = [0, 1, 3, 2]
			faces.append((mtl, [gv[j] for j in ring],
				[(zuv[j][0] / 256.0, 1.0 - zuv[j][1] / 256.0) for j in ring]))
			nsky += 1
		print("sky: %d strips on r=%d cylinder" % (nsky, rad))

	if args.scale != 1.0:
		s = args.scale
		out_v = [(x * s, y * s, z * s) for x, y, z in out_v]

	print("stage: %d nodes, %d verts, %d faces (%d dropped), shade table %d"
		% (len(lays), len(out_v), len(faces), dropped, len(shade_tab)))
	for off in sorted(stats):
		print("  slot %#04x: %d faces" % (off, stats[off]))
	ABR_NAMES = ("0.5B+0.5F avg", "B+F additive", "B-F subtractive", "B+F/4")
	for mode in sorted(mode_stats):
		print("  blend mode %d (ABR %d = %s): %d faces semi-transparent"
			% (mode, mode - 1, ABR_NAMES[(mode - 1) & 3], mode_stats[mode]))

	from PIL import Image
	mtl_imgs = {}
	stem = os.path.splitext(args.gltf)[0]
	if not args.no_bake:
		for (tim, row), jobs in sorted(bake_jobs.items()):
			out_png = "%s_t%dp%d.png" % (stem, tim, row)
			shd_png = "%s_t%dp%d_shaded.png" % (stem, tim, row)
			texels, conflicts, filled = bake_tim_atlas(jobs, args.tex_dir,
				tim_res[tim], out_png, shd_png)
			print("  t%dp%d (res %d): %d faces, %d texels (%d filled, %d conflicts) -> %s"
				% (tim, row, tim_res[tim], len(jobs), texels, filled, conflicts,
					os.path.basename(shd_png)))
			mtl_imgs["t%dp%d" % (tim, row)] = Image.open(shd_png).convert("RGBA")
	else:
		for mtl, _gv, _uv in faces:
			if mtl.startswith("t") and mtl not in mtl_imgs and "p" in mtl:
				tim, row = (int(x) for x in mtl[1:].split("_")[0].split("p"))
				p = os.path.join(args.tex_dir, "%03d_p%02d.png" % (tim_res[tim], row))
				mtl_imgs[mtl] = Image.open(p).convert("RGBA") if os.path.exists(p) else None
	# blend-mode materials (_abr suffix) share the base (TIM, row) atlas
	for mtl, _gv, _uv in faces:
		if "_abr" in mtl and mtl not in mtl_imgs:
			mtl_imgs[mtl] = mtl_imgs.get(mtl.split("_")[0])

	write_gltf(args.gltf, out_v, faces, mtl_imgs, flat_mtls)
	print("wrote %s (glTF 2.0 binary)" % args.gltf)
	return 0


if __name__ == "__main__":
	sys.exit(main())
