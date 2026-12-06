#!/usr/bin/env python3
"""Walker-driven extractor for the FRIE character mesh (P_FRIEA2 entry0).

Extraction is driven off the engine's own draw path, decoded byte-exact in
tools/mesh/walk_cmd_stream.py:

  - The mesh is a 42-NODE POSED SKELETON (entry0[0] = 0x2a = node count), not 7
    loose cels. The directory @0x00..0x2a4 is N x 16-B records (tools/mesh/parse_node_dir.py);
    the walker command/transform stream starts at 0x2a4 and the walker consumes it
    DFS, one block per node (26 type-1 geometry bones 0..25 + 16 type-4 bones).
  - Each type-1 block lays geometry arrays at node+0xf0 by the layout-builder strides
    (fcn.800296f4): verts first (count @hdr+0x74, SVECTOR stride 8), then the typed
    primitive arrays at fixed strides. There is no marker scan: the vertex
    pointer/count come straight from the header.
  - Right after each block sits a 0x28-B TRS transform (the walker copies it to
    node[0..0x28], fcn.80029a74 @0x80029b24):
        +0x00  SVECTOR rot   : 3x s16 euler (+ pad). FRIE bones rotate about Y only
                               (vy in {0, +-2048=180, +-4096, +-8192}); the L/R mirror.
        +0x08  VECTOR  scale : 3x s32, /4096 (1.0 default; n35=4628, n36=3625).
        +0x14  VECTOR  trans : 3x s32. trans.x is always 0 for FRIE.
        +0x20  s32 extra[2]  : extra[0] is the bone's third world-translation axis
                               (trans.x stays 0); sign-flips across mirror pairs that
                               share trans (n4/n6, n5/n7). The world translation is
                               (trans[1], trans[2], extra[0]), checked against the
                               engine's RAM world matrices; same packing as root_s5.
    Each node is posed by concatenating its local TRS down the parent chain.

PRIMITIVE RECORDS (byte-exact against the RAM 24-B quad). The record's
+flag field (b0, b1=subtype) is at the END of the record, not a leading delimiter:
  slot 0x94  GT3 textured tri  (stride 20): idx u8[3]@0 . col u16[3]@4 . uv u8[6]@0xc . flag@0x12
  slot 0x96  GT4 textured quad (stride 24): idx u8[4]@0 . col u16[4]@4 . uv u8[8]@0xc . flag@0x14
`col` = per-vertex index into the baked gouraud shade table (see .claude/docs/decomp/Functions.md). idx
is node-local (max idx == node vert count - 1 for every type-1 node).

VERTEX POOL (draw-consumer fcn.8002d66c): a node's face
indices are NOT purely node-local. Indices >= vert_cnt resolve through the node's
own on-disc seam tables (the +0x84/+0x88 arrays):
each drawn node EXPORTS transformed verts to a context-global vertex array
({dst_global:16, src_local:16} entries), then IMPORTS neighbour verts from it into
local slots >= vert_cnt ({dst_local:16, src_global:16}). Global slots encode
node*0x100 + local. Head imports come from the PARENT (node12 imports from node11),
not from the first child. Every overflow index of all 26 type-1 nodes
is covered by an import entry.

Notes and limits:
  - The ~12-stride slots 0x98 (696 recs) / 0x9a (250 recs) are gouraud (G3/G4):
    per-vertex shade only, NO texture (the bulk of the torso/baggy-pants faces, nodes
    11..25). Emitted as faces without uv; with --shade they get their real base colour
    (`flat_<rgb>` material from the col-indexed normal record; see build_normals).
  - Composite slots 0x9c (x24, tri + 2 colour tables) / 0x9e (x32, quad + 2 colour
    tables) ARE textured: uv@0x10 / uv@0x14. The disc uv equals the engine's RAM
    prim-pool packet uv (additive desc offset 0), paired idx[k]<->uv[k] in disc order.
    The pool reorders position+uv together for the GPU quad winding, so the
    per-vertex binding is preserved.
  - The leaf-node residual seam (n5/n7/n14/n17/n20/n25 overflow self+child by <=10).
  - The 16 type-4 nodes (prefix 0x4c) are transform/prop bones; their geometry layout
    is not known. Node26 (the prop-rig root) is type-4, so its sub-skeleton is PLACED
    (root_s5) but not rendered.
  - THREE INDEPENDENT ROOTS (parent=-1): node0 body, node21 ponytail, node26 prop
    rig. Each sub-skeleton is positioned by its static top-s5 placement seeded by
    the loader (root_s5), not chained off a body bone. node21's
    ponytail (type-1 nodes 21..25) renders at its placed location.
  - This is the static REST pose (default TRS); tools/mesh/extract_char_anim.py feeds
    the e1 clip frames into the node matrices.

Usage:
    extract_char_mesh.py [E0_BIN] [--obj OUT.obj] [--extra]
"""

import argparse
import math
import os
import shutil
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from walk_cmd_stream import Mesh
from read_pool_clut import Ram, SLOTS as POOL_SLOTS, DEFAULT_BASES, DEFAULT_RAM

# Primitive slot record layouts (disc data and the
# layout-builder disasm (fcn.800296f4). Maps slot offset -> (stride, corners,
# idx_off, uv_off|None):
#   0x94 GT3  textured tri  : pad@0 (≡0) · idx u8[3]@1 · col u16[3]@4 · uv u8[6]@0xc · flag@0x12
#   0x96 GT4  textured quad : idx u8[4]@0 · col u16[4]@4 · uv u8[8]@0xc  · flag@0x14
#   0x9c GT3+ textured tri  : pad@0 (≡0) · idx u8[3]@1 · col u16[3]@4 · col2 u16[3]@0xa · uv u8[6]@0x10 · flag@0x16
#   0x9e GT4+ textured quad : idx u8[4]@0 · col u16[4]@4 · col2 u16[4]@0xc · uv u8[8]@0x14 · flag@0x1c
#   0x98 G3   gouraud tri   : pad@0 (≡0) · idx u8[3]@1 · col u16[3]@4 · flag@0xa   (NO uv)
#   0x9a G4   gouraud quad  : idx u8[4]@0 · col u16[4]@4                            (NO uv)
# TRI prims (0x94/0x9c/0x98) reserve a 4-byte index field but use only 3, with a
# LEADING pad byte at +0 (always 0) — idx starts at +1. QUADs (0x96/0x9e/0x9a) fill
# all 4 idx bytes and start at +0. The pad is not a vertex: 0x94/0x9c/0x98
# byte0 ≡ 0 across all records, 0x96/0x9e/0x9a byte0 varies. 0x9c is a tri with two
# per-vertex colour tables (like 0x9e is a quad with two), NOT a quad.
# The 0x98/0x9a gouraud prims are the BULK of the torso/baggy-pants faces (nodes 11–25);
# they carry per-vertex shade only, no texture, so they emit faces without uv.
SLOTS = {
	0x94: (20, 3, 1, 0xc),
	0x96: (24, 4, 0, 0xc),
	0x9c: (24, 3, 1, 0x10),
	0x9e: (32, 4, 0, 0x14),
	0x98: (12, 3, 1, None),
	0x9a: (12, 4, 0, None),
}

# Flag u16 offset per textured slot. The flag's b1 IS
# the per-prim MATERIAL INDEX (matidx, `model_rec[0xe] & 0x1f`) --
# and it equals the CLUT/palette row of the character's atlas TIM (A1 res 4).
# FRIE disc flag-b1 == RAM prim-pool CLUT row on all 489 textured
# prims (0 mismatches), and every character's used matidx set fits inside its
# res-4 palette count (14/14 cast), so per-face palettes come from the disc
# alone; the frozen RAM dump is not needed for texturing.
FLAG_OFF = {0x94: 0x12, 0x96: 0x14, 0x9c: 0x16, 0x9e: 0x1c, 0x90: 0x0e, 0x92: 0x0e}



# ── The flat slots (.claude/docs/formats/Meshes.md "Primitive records") ─────
#
# 8- and 16-byte records: flat F3 / F4 lit by ONE shade index for every corner
# (0x8c / 0x8e), flat textured FT3 / FT4 likewise (0x90 / 0x92, uv at 8 / 6 and the flag at 0xe, the quad's uv array
# reversed onto idx), and flat faces with a literal rgb at +4 (0xac / 0xae; 0xb8 / 0xba add a blend byte at +7).
# (slot, corners, idx_off, uv_off, literal, mode_off)
FLAT_SLOTS = ((0x8c, 3, 1, None, False, None), (0x8e, 4, 0, None, False, None), (0xac, 3, 1, None, True, None),
	(0xae, 4, 0, None, True, None), (0x90, 3, 1, 0x08, False, None), (0x92, 4, 0, 0x06, False, None),
	(0xb8, 3, 1, None, True, 7), (0xba, 4, 0, None, True, 7))


def flat_faces(lay):
	"""(slot, prim, idx, uv-or-None, col-or-None, rgb-or-None, abr, flag-or-None) per flat face of one node, in the engine's
	slot order.

	`col` repeats the face's single shade index on every corner; literal faces give `rgb` (bytes) instead and `abr` is
	their blend (-1 opaque); the textured ones carry their material `flag`."""
	d = lay.m.d
	for off, corners, idx_off, uv_off, literal, mode_off in FLAT_SLOTS:
		base, n, stride = lay.slots[off]
		for i in range(n):
			r = base + i * stride
			idx = tuple(d[r + idx_off:r + idx_off + corners])
			if literal:
				mode = d[r + mode_off] if mode_off is not None else 0
				yield off, i, idx, None, None, tuple(d[r + 4:r + 7]), (mode - 1 if mode else -1), None
				continue
			c = struct.unpack_from("<H", d, r + 4)[0]
			uv = flag = None
			if uv_off is not None:
				uv = [(d[r + uv_off + 2 * k], d[r + uv_off + 2 * k + 1]) for k in range(corners)]
				if corners == 4:
					uv = uv[::-1]
				flag = struct.unpack_from("<H", d, r + 0xe)[0]
			yield off, i, idx, uv, (c,) * corners, None, -1, flag


def node_faces(lay):
	"""Every face of one node: the SLOTS faces, then the flat ones, as (slot, prim, idx, uv, col, rgb)."""
	for off, (stride, corners, idx_off, uv_off) in SLOTS.items():
		for i, (idx, uv, col) in enumerate(lay.faces(off, corners, idx_off, uv_off)):
			yield off, i, idx, uv, col, None
	for off, i, idx, uv, col, rgb, _abr, _flag in flat_faces(lay):
		yield off, i, idx, uv, col, rgb


def rgb_word(rgb):
	"""(r, g, b) bytes -> the packed libgpu word the shade records carry."""
	return rgb[0] | (rgb[1] << 8) | (rgb[2] << 16)

def build_prim_rows_disc(m, lays):
	"""(node, slot, prim_index) -> palette row, straight from the disc flag b1."""
	out = {}
	for node, L in lays.items():
		for off, fo in FLAG_OFF.items():
			base, n, st = L.slots[off]
			for i in range(n):
				out[(node, off, i)] = m.d[base + i * st + fo + 1] & 0x1f
	return out


# ── Gouraud shade table ───────────────────────────────────────
#
# Each type-1 node's geometry block carries, right after its vertex array, a run
# of variable-length "normal records" (the layout-builder's +0x7c/+0x80 var recs;
# Layout walks them to find where the typed primitive arrays begin). Each record is
#     u32 colour@0 . u32 count@4 . SVECTOR normal[count]      (8-B entries, x,y,z,pad)
# The per-record `colour` is a libgpu-style packed RGB (byte0=R, byte1=G, byte2=B);
# FRIE's body uses just 8 distinct ones (tan skin, camo blue, green camo baggy pants, a
# few greys). CONCATENATING every record's normals across all type-1 nodes in walk
# order yields a GLOBAL table of exactly 1321 entries -- and the per-corner `col`
# u16 in every primitive (max 1320) indexes straight into it. So `col` is NOT a
# colour; it is a normal index, and the surface's flat/gouraud base colour is the
# colour header of whichever record that normal lives in. This is what the engine
# feeds the GTE light pass to produce per-vertex shade (the +0xb400 path);
# a static export writes the normal as a `vn` and the record colour as the
# vertex's base colour, letting the renderer light it (or, for the untextured
# gouraud slots 0x98/0x9a, stand in as the surface colour directly).
def build_normals(m, rows):
	"""Global normal/shade table: list of (nx, ny, nz, colour_u32), `col`-indexed."""
	glob = []
	for node, t, s, g in rows:
		if t != 1:
			continue
		a1 = s + 0xf0 + (m.u32(s + 0x74) << 3)
		for _ in range(m.u32(s + 0x7c) + m.u32(s + 0x80)):
			colour, cnt = m.u32(a1), m.u32(a1 + 4)
			for k in range(cnt):
				nx, ny, nz, _ = struct.unpack_from("<4h", m.d, a1 + 8 + 8 * k)
				glob.append((nx, ny, nz, colour))
			a1 += (cnt << 3) + 8
	return glob


def unpack_rgb(c):
	"""libgpu packed RGB u32 -> (r, g, b) floats in 0..1 (byte0=R, byte1=G, byte2=B)."""
	return (c & 0xff) / 255.0, ((c >> 8) & 0xff) / 255.0, ((c >> 16) & 0xff) / 255.0


def node_color(node):
	"""A distinct, evenly-spread RGB per node index for visual triage (--ids)."""
	import colorsys
	return colorsys.hsv_to_rgb((node * 0.61803398875) % 1.0, 0.6, 0.95)


def mat_ident():
	return [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]]


def mat_mul(a, b):
	return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


def local_trs(rot, scale, trans):
	"""Build a 4x4 from the full 3-axis euler rotation, per-axis scale, translation.

	Rotation order ported byte-exact from the engine's RotMatrix (fcn.8001dfac):
	sine LUT @0x80051cc8 (sin = tbl[a & 0xfff], cos =
	tbl[(a & 0xfff) + 0x400]), composition M = Rz(vz) . Ry(vy) . Rx(vx) -- X
	applied first, then Y, then Z (identified from the store pattern: m[0][0] =
	cy*cz, m[2][0] = -sy with no x term, m[2][1] = cy*sx, m[2][2] = cy*cx).
	PSX angle unit: 4096 == 360 deg. Order applied: T * R * S -- the standard
	libgte RotMatrix/ScaleMatrix/TransMatrix build (R*S scales R's columns).
	Most dancers' rest bones are Y-euler only; KITY/PINK/ROBO carry 4 non-Y rest
	bones each, so the rotation must keep all three axes.
	"""
	ax, ay, az = ((a & 0xfff) / 4096.0 * 2 * math.pi for a in rot)
	cx, sx = math.cos(ax), math.sin(ax)
	cy, sy = math.cos(ay), math.sin(ay)
	cz, sz = math.cos(az), math.sin(az)
	R = [
		[cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx],
		[sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx],
		[-sy, cy * sx, cy * cx],
	]
	kx, ky, kz = (s / 4096.0 for s in scale)
	m = [
		[R[0][0] * kx, R[0][1] * ky, R[0][2] * kz, trans[0]],
		[R[1][0] * kx, R[1][1] * ky, R[1][2] * kz, trans[1]],
		[R[2][0] * kx, R[2][1] * ky, R[2][2] * kz, trans[2]],
		[0.0, 0.0, 0.0, 1.0],
	]
	return m


def xform(m, v):
	x, y, z = v
	return (
		m[0][0] * x + m[0][1] * y + m[0][2] * z + m[0][3],
		m[1][0] * x + m[1][1] * y + m[1][2] * z + m[1][3],
		m[2][0] * x + m[2][1] * y + m[2][2] * z + m[2][3],
	)


class Layout:
	"""Lay out one type-1 node's geometry block exactly as fcn.800296f4 does."""

	STRIDES = [(0x8c, 8), (0x8e, 8), (0x90, 16), (0x92, 16), (0x94, 20), (0x96, 24),
		(0x98, 12), (0x9a, 12), (0x9c, 24), (0x9e, 32), (0xa0, 16), (0xa2, 20),
		(0xa4, 20), (0xa6, 24), (0xa8, 16), (0xaa, 20), (0xac, 8), (0xae, 8),
		(0xb0, 8), (0xb2, 8), (0xb4, 12), (0xb6, 16), (0xb8, 8), (0xba, 8)]

	def __init__(self, m, s):
		self.m, self.s = m, s
		self.slots = {}
		a1 = s + 0xf0
		self.vert_off = a1
		self.vert_cnt = m.u32(s + 0x74)
		a1 += self.vert_cnt << 3
		for _ in range(m.u32(s + 0x7c) + m.u32(s + 0x80)):
			a1 += (m.u32(a1 + 4) << 3) + 8
		# Seam export/import tables (draw-consumer fcn.8002d66c).
		# After transforming its own verts, a node EXPORTS some of them into a
		# context-global shared vertex array, then IMPORTS neighbour verts from it
		# into its local buffer at slots >= vert_cnt — this is the cross-node
		# face-index resolution (node12's head imports from node11, its parent, not from node13).
		#   export u32: dst_global = w>>16, src_local  = w & 0xffff
		#   import u32: dst_local  = w>>16, src_global = w & 0xffff
		# Global slots encode node*0x100 + local (the WorkCel stride), but the tables are resolved
		# in draw (walk) order only, as the engine does.
		ecnt, icnt = m.u32(s + 0x84), m.u32(s + 0x88)
		self.exports = [struct.unpack_from("<I", m.d, a1 + 4 * i)[0] for i in range(ecnt)]
		a1 += ecnt << 2
		self.imports = [struct.unpack_from("<I", m.d, a1 + 4 * i)[0] for i in range(icnt)]
		a1 += icnt << 2
		for off, mul in self.STRIDES:
			n = m.lh(s + off)
			self.slots[off] = (a1, n, mul)
			a1 += n * mul
		self.end = a1

	def verts(self):
		d, o = self.m.d, self.vert_off
		return [struct.unpack_from("<3h", d, o + 8 * k) for k in range(self.vert_cnt)]

	def faces(self, off, corners, idx_off, uv_off):
		"""Yield (idx tuple, uv list-or-None, col tuple) for a primitive slot.

		`col` is the per-corner `u16[corners]` array at record+4 (parallel to idx):
		each entry is a GLOBAL index into the concatenated normal/shade table
		(build_normals). The indexed entry supplies both the per-vertex normal and,
		via its record's header, the surface's base RGB colour."""
		d = self.m.d
		base, n, stride = self.slots[off]
		for i in range(n):
			r = base + i * stride
			idx = tuple(d[r + idx_off:r + idx_off + corners])
			col = struct.unpack_from("<%dH" % corners, d, r + 4)
			uv = None
			if uv_off is not None:
				uv = [(d[r + uv_off + 2 * k], d[r + uv_off + 2 * k + 1]) for k in range(corners)]
			# QUAD slots store their per-corner attribute arrays (col/col2/uv) in
			# REVERSED corner order relative to idx (cast-wide audit:
			# shared-vertex consensus vs the tri slots — col 1578/8, 4829/11, 435/6
			# and uv 989/79 in favour of reversed, all 14 dancers; the FRIE lip
			# quads show it). Tri slots pair directly.
			if corners == 4:
				col = col[::-1]
				if uv is not None:
					uv = uv[::-1]
			yield idx, uv, col


# The model->world downscale + per-root placement, recovered from the loader's
# one-time seed loop fcn.80039b74 @0x80039d24-0x80039e68 (see
# .claude/docs/decomp/Functions.md). The entry0 has THREE independent roots (parent=-1: node0
# body, node21 ponytail, node26 prop rig). Each root's TOP s5 (the matrix the
# producer multiplies above the root) is NOT a body-bone bind and NOT the live
# camera -- it is a STATIC placement the loader seeds:
#     ctx+0x14[k] <- template @0x800544c8 = identity R, T=0
#     then T[i] = (rootnode+0x18, +0x1c, +0x20)[i] * scale[i] >> 12
# where the work-struct fields +0x18/+0x1c/+0x20 are the disc TRS's
# (trans[1], trans[2], extra[0]) and scale <- default @0x800594ec = 1536 (0.375).
# So a root's world placement is identity-rotated with translation
#     (trans[1], trans[2], extra[0]) * 0.375
# -- a DIFFERENT axis remap from the within-skeleton child convention below, and
# the only place the 0.375 model->world factor enters. This positions the three
# sub-skeletons relative to one another with no live capture needed.
S5_SCALE = 1536 / 4096.0  # 0.375, the loader scale default @0x800594ec


def root_s5(rot, scale, trans, extra):
	"""Top-s5 placement matrix for a root node (loader seed).

	Identity-R placement with the loader's translation remap; any root-local
	rotation/scale is composed on top (all identity for FRIE, kept for generality
	-- the loader zeroes the root's trans after lifting it into s5, so the local
	carries rotation/scale only)."""
	s5 = mat_ident()
	s5[0][3] = trans[1] * S5_SCALE
	s5[1][3] = trans[2] * S5_SCALE
	s5[2][3] = extra[0] * S5_SCALE
	return mat_mul(s5, local_trs(rot, scale, (0, 0, 0)))


def world_matrices(m, rows, root_scale=1.0):
	"""Compute each node's world matrix by concatenating local TRS down parents.

	The three roots (parent=-1) are seeded from the loader's static s5 placement
	(root_s5); every other node concatenates its local TRS onto its parent.
	root_scale scales the roots' rotation too: a stage is drawn that way (the
	loader's 0.375 on the root's matrix, engine/src/model/model.h BUST_S5_SCALE,
	checked against the battle RAM's FRIE stage roots); a dancer's posed root
	replaces its rest local, so the character exports keep 1."""
	world = {}
	for node, t, s, g in rows:
		mo = s + g
		rot = struct.unpack_from("<3h", m.d, mo)
		scale = struct.unpack_from("<3i", m.d, mo + 0x08)
		trans = struct.unpack_from("<3i", m.d, mo + 0x14)
		extra = struct.unpack_from("<2i", m.d, mo + 0x20)
		parent = m.recs[node][0]
		if parent < 0:
			# Independent root: place its whole sub-skeleton via the loader s5 seed.
			world[node] = root_s5(rot, tuple(c * root_scale for c in scale), trans, extra)
			continue
		# World translation = (trans[1], trans[2], extra[0]), checked
		# against the frozen-RAM ground-truth world matrices: composing each node as
		# RAM[parent] x local(rot, this packing) reproduces the engine's RAM world
		# translation for all 20 child nodes to mean 3.3 / max 10 units (positions are
		# ~3800 in magnitude). This is the SAME packing root_s5 uses -- root and child
		# conventions match.
		t_world = (trans[1], trans[2], extra[0])
		loc = local_trs(rot, scale, t_world)
		world[node] = mat_mul(world[parent], loc) if parent in world else loc
	return world


# ── Texturing: node→CLUT-row→TIM palette wiring ────────────────────────────────
#
# The dancer is drawn with libgpu POLY_GT3/GT4 packets whose per-poly CLUT + TPAGE
# are baked once into the persistent per-node prim pool (node+0xf8) at load time
# (tools/mesh/read_pool_clut.py). For the FRIE BODY (player 1), every textured prim resolves
# to a single 256×256 4bpp texture page (tpage x704) with EIGHT palette rows
# loaded contiguously at VRAM cy 0..7. That page + its 8 palettes is exactly the
# P_FRIEA1 TIM resource 4 (CLUT ch=8, image 64 words × 256 = 256×256 texels),
# which tools/formats/dfs_unpack.py emits as `004_p<cy>.png` (one RGBA PNG per palette
# row). So the mapping is direct, no VRAM-coord matching needed:
#     palette row = (pool clut >> 6)         # the absolute CLUT VRAM y, 0..7
#     texture     = P_FRIEA1 res 4, 256×256  # uv u8 0..255 index it 1:1
# uv normalisation is uv/256 (already correct for a 256-wide page; v flipped).
# This is player-1 / FRIE-body specific by design (same footing as pose_from_ram):
#   - P2 is the SAME texels with a runtime +0x400 CLUT offset (cy 16..23) + a
#     +256px TPAGE shift; those palette rows do NOT exist in the static TIM, so P2
#     cannot be textured from these PNGs (the recolour is runtime-only).
#   - The disc-only matidx→CLUT table is BSS / runtime-built (no static source), so
#     the per-prim CLUT is read from the frozen RAM pool, like the pose.
# TEX_RES is the FRIE body's TIM resource; another dancer's layout may differ. The gouraud slots 0x98/0x9a
# carry no texture (per-vertex shade only); they group under an untextured material.
TEX_RES = 4  # P_FRIEA1 DFS resource index holding the FRIE body atlas + 8 palettes
DEFAULT_TEX_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
	"proprietary/extracted/PLAYER1E/P_FRIEA1")
TEX_SLOTS = (0x94, 0x96, 0x9c, 0x9e, 0x90, 0x92)  # textured prims (carry a CLUT); rest = untex


def build_prim_cluts(ram, base, lays):
	"""Map (node, slot_off, prim_index) -> CLUT u16 from the RAM prim pool.

	Walks each drawing node's node+0xf8 pool exactly as tools/mesh/read_pool_clut.py does
	(all slots, in frame-fn call order, so the running offset stays aligned even
	across empty/untextured slots), recording the CLUT for the textured slots.
	The disc face index within a slot equals the pool prim index within that slot
	(slot counts are byte-identical disc↔RAM), so these keys line up
	directly with extract_char_mesh's own (node, slot, i) faces."""
	cmap = {}
	for node in lays:
		wc = base + node * 0x100
		geom = ram.u32(wc + 0xdc)
		pool = ram.u32(wc + 0xf8)
		if not geom or not pool:
			continue
		off = 0
		for co, _pk, stride, clut_off, _tpg_off in POOL_SLOTS:
			cnt = ram.u16(geom + co) or 0
			for i in range(cnt):
				if clut_off is not None:
					cmap[(node, co, i)] = ram.u16(pool + off + clut_off)
				off += stride
	return cmap


def face_material(node, off, i, cmap, col, normals):
	"""Material name for one face.

	Textured prim with a resolved CLUT -> `pal<row>` (its texture page palette).
	Otherwise, when --shade is on, `flat_<rrggbb>` carrying the surface's base RGB
	(the colour header of the normal record `col[0]` lives in) so untextured gouraud
	faces render in their real colour in any OBJ/MTL viewer. Failing both -> `untex`."""
	if off in TEX_SLOTS and cmap is not None:
		row = cmap.get((node, off, i))
		if row is not None:
			return "pal%d" % row
	if normals is not None and col and col[0] < len(normals):
		return "flat_%06x" % (normals[col[0]][3] & 0xffffff)
	return "untex"


def bake_atlas(jobs, tex_dir, out_png, shaded_png):
	"""Composite the model's in-game texture into standalone per-model PNGs.

	The static TIM atlas ships 8 palette variants (one per CLUT row) because the
	GPU picks the palette per polygon; no single PNG shows the model "as in-game".
	This rasterises every textured face's UV polygon into a 256x256 RGBA atlas,
	sampling the palette PNG of the face's OWN CLUT row -> `out_png` is THE atlas
	as the model uses it. `shaded_png` additionally bakes the PS1 texel modulation
	(final = texel * vertex_rgb / 128, gouraud-interpolated): most corners carry
	the neutral 0x7f7f7f, but e.g. FRIE tints 522 corners 0x446bba, so those
	texels genuinely render blue-tinted in-game.

	COMPOSITE slots (0x9c/0x9e) are a PAIR of GPU polys: a gouraud SKIN poly
	(col@4, e.g. FRIE tan 0x446bba) with a textured DECAL poly drawn over it
	(col2 = neutral modulation). Transparency is PRESERVED in the PNGs -- the
	underlay is the POLYGON's colour, not the texture's, so it rides on the
	material (`*_over_<rgb>` Kd, see write_mtl) and the viewer composites
	decal-over-poly. Do NOT bake the underlay into texels (it would wrongly
	cover the whole UV region and lose the decal semantics).

	jobs: [(pal_row, uv[(u,v)...], corner_rgb modulation)].
	Returns (covered_texels, conflicts) -- a conflict is a texel claimed by two
	different palette rows (first claim wins; none expected for FRIE)."""
	from PIL import Image
	W = 256
	pals = {}
	out = Image.new("RGBA", (W, W), (0, 0, 0, 0))
	shd = Image.new("RGBA", (W, W), (0, 0, 0, 0))
	po, ps = out.load(), shd.load()
	owner = {}
	conflicts = 0
	for row, uvs, cols in jobs:
		if row not in pals:
			p = os.path.join(tex_dir, "%03d_p%02d.png" % (TEX_RES, row))
			im = Image.open(p).convert("RGBA")
			pals[row] = (im.load(), im.width, im.height)
		src, sw, sh = pals[row]
		# PS1 quad corner order is a strip (v0,v1,v2)+(v1,v3,v2); tris pass through.
		tris = [(0, 1, 2)] if len(uvs) == 3 else [(0, 1, 2), (1, 3, 2)]
		for tri in tris:
			(x0, y0), (x1, y1), (x2, y2) = (uvs[k] for k in tri)
			c0, c1, c2 = (cols[k] for k in tri)
			den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2)
			if den == 0:
				continue
			xmin, xmax = max(0, min(x0, x1, x2)), min(W - 1, max(x0, x1, x2))
			ymin, ymax = max(0, min(y0, y1, y2)), min(W - 1, max(y0, y1, y2))
			for y in range(ymin, ymax + 1):
				for x in range(xmin, xmax + 1):
					w0 = ((y1 - y2) * (x - x2) + (x2 - x1) * (y - y2)) / den
					w1 = ((y2 - y0) * (x - x2) + (x0 - x2) * (y - y2)) / den
					w2 = 1.0 - w0 - w1
					if w0 < -1e-6 or w1 < -1e-6 or w2 < -1e-6:
						continue
					prev = owner.get((x, y))
					if prev is not None and prev != row:
						conflicts += 1
						continue
					owner[(x, y)] = row
					# sub-page TIMs are narrower than the 256 UV page; the far quad
					# corner may be one texel past the edge (u0+width) — clamp
					r, g, b, a = src[min(x, sw - 1), min(y, sh - 1)]
					po[x, y] = (r, g, b, a)
					mr = w0 * c0[0] + w1 * c1[0] + w2 * c2[0]
					mg = w0 * c0[1] + w1 * c1[1] + w2 * c2[1]
					mb = w0 * c0[2] + w1 * c1[2] + w2 * c2[2]
					ps[x, y] = (min(255, int(r * mr / 128.0 + 0.5)),
						min(255, int(g * mg / 128.0 + 0.5)),
						min(255, int(b * mb / 128.0 + 0.5)), a)
	# Gap fill: the centre-inside rasterisation test misses texels that sit in the
	# crack between adjacent UV triangles (~67 on the FRIE body), leaving pinhole
	# transparency inside solid regions (visible artifacts on e.g. the orange top).
	# Fill ONLY texels sandwiched between covered ones (a covered neighbour whose
	# mirrored texel on the opposite side is also covered), reconstructing from
	# the SOURCE palette PNG at that exact coordinate. Do NOT pad outward past
	# the island edge: the source atlas packs UV islands tightly, so an outward
	# ring samples the NEIGHBOURING island's art in this island's palette (seen
	# as green camo lines creeping onto FRIE). Candidate rows come only from the
	# adjacent covered texels (cross-palette cracks take whichever side's row is
	# opaque there); the neighbour's shade ratio carries into the shaded PNG.
	filled = 0
	for _pass in range(2):
		cand = {}
		for (x, y), row in owner.items():
			for dx in (-1, 0, 1):
				for dy in (-1, 0, 1):
					if not (dx or dy):
						continue
					nx, ny = x + dx, y + dy
					if 0 <= nx < W and 0 <= ny < W and (nx, ny) not in owner:
						cand.setdefault((nx, ny), []).append((x, y, row))
		grew = {}
		for (nx, ny), nbs in cand.items():
			if not any((2 * nx - x, 2 * ny - y) in owner for x, y, _ in nbs):
				continue  # island edge, not a crack -> stays transparent
			for x, y, rw in nbs:
				pw, sw, sh = pals[rw]
				r, g, b, a = pw[min(nx, sw - 1), min(ny, sh - 1)]
				if not a:
					continue
				por, pog, pob, _ = po[x, y]
				psr, psg, psb, _ = ps[x, y]
				grew[(nx, ny)] = rw
				po[nx, ny] = (r, g, b, a)
				ps[nx, ny] = (min(255, int(r * psr / por + 0.5)) if por else r,
					min(255, int(g * psg / pog + 0.5)) if pog else g,
					min(255, int(b * psb / pob + 0.5)) if pob else b, a)
				break
		owner.update(grew)
		filled += len(grew)
		if not grew:
			break
	# 1px edge-replication ring: copy each island-edge texel's OWN final value
	# outward (colour+alpha). Protects boundary sampling/filtering without ever
	# introducing a neighbouring island's art (unlike source-sampled padding).
	rep = {}
	for (x, y) in owner:
		for dx in (-1, 0, 1):
			for dy in (-1, 0, 1):
				nx, ny = x + dx, y + dy
				if ((dx or dy) and 0 <= nx < W and 0 <= ny < W
						and (nx, ny) not in owner and (nx, ny) not in rep):
					rep[(nx, ny)] = (x, y)
	for (nx, ny), (x, y) in rep.items():
		po[nx, ny] = po[x, y]
		ps[nx, ny] = ps[x, y]
	out.save(out_png)
	shd.save(shaded_png)
	return len(owner), conflicts, filled


def write_mtl(path, mtl_dir, pal_rows, flat_mtls, tex_dir, atlas_png=None, over_mtls=()):
	"""Write the .mtl: textured palette materials + flat base-colour materials.

	pal<row>  -> map_Kd to the copied `<TEX_RES>_p<row>.png` palette PNG.
	flat_<rgb> (flat_mtls: name -> (r,g,b)) -> a Kd flat colour (gouraud surfaces).
	atlas_png (--bake-tex) -> a single `atlas` material bound to the baked PNG.
	over_mtls -> composite `<tex>_over_<rgb>` materials: same texture map plus the
	gouraud underlay colour as Kd (the decal is drawn over a coloured poly in-game;
	renders/_makeblend.py mixes texture over Kd by alpha in the .blend)."""
	def over_kd(name):
		c = int(name.rsplit("_", 1)[1], 16)
		return (c & 0xff) / 255.0, ((c >> 8) & 0xff) / 255.0, ((c >> 16) & 0xff) / 255.0
	with open(path, "w") as f:
		if atlas_png:
			f.write("newmtl atlas\nmap_Kd %s\n\n" % os.path.basename(atlas_png))
		for name in over_mtls:
			base = name.split("_over_")[0]
			png = (os.path.basename(atlas_png) if base == "atlas"
				else "%03d_p%02d.png" % (TEX_RES, int(base[3:])))
			f.write("newmtl %s\nKd %.4f %.4f %.4f\nmap_Kd %s\n\n"
				% ((name,) + over_kd(name) + (png,)))
		f.write("# FRIE body materials -- pal<row> = P_FRIEA1 res %d CLUT rows; "
			"flat_* = baked gouraud base colours\n" % TEX_RES)
		for row in sorted(pal_rows):
			png = "%03d_p%02d.png" % (TEX_RES, row)
			src = os.path.join(tex_dir, png)
			if os.path.exists(src):
				shutil.copyfile(src, os.path.join(mtl_dir, png))
			f.write("newmtl pal%d\nmap_Kd %s\n\n" % (row, png))
		for name in sorted(flat_mtls):
			r, g, b = flat_mtls[name]
			f.write("newmtl %s\nKd %.4f %.4f %.4f\n\n" % (name, r, g, b))
		# Faces with no CLUT and no shade info: neutral grey.
		f.write("newmtl untex\nKd 0.7 0.7 0.7\n")


def write_gltf(path, out_v, all_faces, out_vt, flat_mtls, over_mtls, atlas_png,
		tex_dir, pal_rows):
	"""Write a glTF 2.0 binary (.glb) using trimesh (pure Python, no Blender).

	Mirrors the OBJ/MTL material structure exactly: one trimesh per material,
	per-face-vertex UVs (duplicated at seams, matching the OBJ `v/vt` emit),
	quads triangulated as (0,1,2)+(0,2,3). Composite `*_over_<rgb>` materials
	use the same material scheme as write_mtl (texture + Kd underlay colour).
	"""
	import trimesh
	from trimesh.visual.material import PBRMaterial
	from trimesh.visual.texture import TextureVisuals
	from PIL import Image

	def load_png(p):
		return Image.open(p).convert("RGBA") if os.path.exists(p) else None

	def over_kd(name):
		c = int(name.rsplit("_", 1)[1], 16)
		return ((c & 0xff) / 255.0, ((c >> 8) & 0xff) / 255.0,
			((c >> 16) & 0xff) / 255.0, 1.0)

	tex_cache = {}
	def tex_for(png_name):
		if png_name not in tex_cache:
			p = (atlas_png if png_name == os.path.basename(atlas_png)
				else os.path.join(tex_dir, png_name))
			tex_cache[png_name] = load_png(p)
		return tex_cache[png_name]

	# Group faces by material (all_faces = (node, mtl, face_string) from main).
	# The OBJ face string is re-parsed to get indices + vt indices.
	# Format: "v/vt/vn" or "v/vt" or "v//vn" or "v".
	by_mtl = {}
	for _node, mtl, fs in all_faces:
		by_mtl.setdefault(mtl, []).append(fs)

	meshes = []
	for mtl, face_strings in by_mtl.items():
		if not face_strings:
			continue
		is_textured = (mtl == "atlas" or mtl.startswith("pal")
			or "_over_" in mtl)
		vert_list = []
		uv_list = []
		face_idx = []
		corner = 0
		for fs in face_strings:
			parts = fs.split()
			n = len(parts)
			# Parse v/vt/vn or v/vt or v//vn or v
			vis = []
			uvs = []
			for p in parts:
				comps = p.split("/")
				vi = int(comps[0]) - 1  # 0-based global vertex
				vis.append(vi)
				if len(comps) > 1 and comps[1]:
					ti = int(comps[1]) - 1  # 0-based texcoord
					uvs.append(out_vt[ti])
				else:
					uvs.append(None)
			positions = [out_v[i] for i in vis]
			# Triangulate quads as (0,1,2)+(0,2,3).
			if n == 3:
				tri_corners = [(0, 1, 2)]
			elif n == 4:
				tri_corners = [(0, 1, 2), (0, 2, 3)]
			else:
				continue
			base = corner
			for k in range(n):
				vert_list.append(positions[k])
				uv_list.append([uvs[k][0], uvs[k][1]] if uvs[k] else None)
				corner += 1
			for tc in tri_corners:
				face_idx.append([base + tc[0], base + tc[1], base + tc[2]])
		verts = np.array(vert_list, dtype=float)
		face_arr = np.array(face_idx, dtype=int)
		visual = None
		if is_textured:
			png_name = (os.path.basename(atlas_png) if (mtl == "atlas"
				or "_over_" in mtl)
				else "%03d_p%02d.png" % (TEX_RES, int(mtl[3:])))
			img = tex_for(png_name)
			if img is not None:
				uv_arr = (np.array([u if u else [0.0, 0.0] for u in uv_list],
					dtype=float) if any(uv_list) else None)
				mat = PBRMaterial(name=mtl,
					baseColorTexture=img,
					baseColorFactor=over_kd(mtl) if "_over_" in mtl else None,
					alphaMode="MASK", alphaCutoff=0.5,
					metallicFactor=0.0, roughnessFactor=1.0,
					doubleSided=True)
				visual = TextureVisuals(image=img, material=mat, uv=uv_arr)
		elif mtl.startswith("flat_"):
			r, g, b = flat_mtls.get(mtl, (0.7, 0.7, 0.7))
			mat = PBRMaterial(name=mtl, baseColorFactor=(r, g, b, 1.0),
				alphaMode=None, metallicFactor=0.0, roughnessFactor=1.0,
				doubleSided=True)
			visual = TextureVisuals(image=None, material=mat)
		else:  # untex
			mat = PBRMaterial(name=mtl, baseColorFactor=(0.7, 0.7, 0.7, 1.0),
				alphaMode=None, metallicFactor=0.0, roughnessFactor=1.0,
				doubleSided=True)
			visual = TextureVisuals(image=None, material=mat)
		tm = trimesh.Trimesh(vertices=verts, faces=face_arr,
			visual=visual, process=False)
		meshes.append(tm)
	scene = trimesh.Scene(meshes) if meshes else trimesh.Scene()
	scene.export(path, file_type="glb")


def main():
	ap = argparse.ArgumentParser(description="Extract & pose the FRIE character mesh (walker-driven).")
	ap.add_argument("e0", nargs="?",
		default=os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
			"proprietary/extracted/PLAYER2/P_FRIEA2/000.2a000000.bin"),
		help="P_FRIEA2/000.2a000000.bin (entry0)")
	ap.add_argument("--obj", metavar="OUT.obj", help="write one posed OBJ (legacy)")
	ap.add_argument("--gltf", metavar="OUT.glb",
		help="write a glTF 2.0 binary (.glb) -- the modern self-contained export "
		     "(mesh + UV + material + texture + alpha in one file; native to Godot).")
	ap.add_argument("--scale", type=float, default=1.0,
		help="uniform scale factor applied to all vertices (default 1.0; use "
		     "0.01 for a 100x smaller model). Applied after upright/centring.")
	ap.add_argument("--tex", action="store_true",
		help="texture the export: read per-prim CLUT from the RAM pool, group faces "
		     "by palette row, write an .mtl + copy the P_FRIEA1 palette PNGs (P1/FRIE body)")
	ap.add_argument("--bake-tex", action="store_true",
		help="with --tex: composite the model's colour-correct textures into standalone "
		     "per-model PNGs -- <obj>_atlas.png (each UV region drawn from its OWN CLUT "
		     "row, i.e. the atlas as the model sees it) and <obj>_atlas_shaded.png (PLUS "
		     "the in-game texel modulation texel*rgb/128 baked in; the .mtl binds this "
		     "one). Replaces the 8 per-palette materials with a single `atlas` material.")
	ap.add_argument("--shade", action="store_true",
		help="reconstruct gouraud shading: emit a vn per corner from the global normal "
		     "table (col-indexed) and a base RGB vertex colour from each normal record's "
		     "header. Untextured (gouraud) faces get their real colour instead of grey.")
	ap.add_argument("--ids", action="store_true",
		help="vertex-ID triage: write <obj>.verts.csv (globalidx,node,local,fileoff,xyz), "
		     "split each bone into an `o node<N>` object, and colour verts per node (unless --shade).")
	ap.add_argument("--upright", action="store_true",
		help="negate +Y (PS1 +Y is down) so the model stands up, then recentre it on its "
		     "bounding-box midpoint instead of the engine's far-from-origin world coords.")
	ap.add_argument("--body", action="store_true",
		help="emit only the body sub-skeleton (root node 0's descendants). Excludes the "
		     "secondary appendage chain (FRIE root21 ponytail) and the type-4 prop rig "
		     "(root26) — both pose/animation-gated, so they pollute a neutral base model.")
	ap.add_argument("--nodes", metavar="SPEC",
		help="emit only these type-1 nodes, e.g. '0-20' or '21-25' or '0-20,8,12'. "
		     "Overrides --body. Use to isolate a region for inspection.")
	ap.add_argument("--cull-seams", type=float, metavar="FACTOR", default=None, nargs="?",
		const=3.0,
		help="drop CROSS-NODE seam faces (a corner indexing a neighbour bone) whose "
		     "longest edge exceeds FACTOR x that node's own median internal-face edge. "
		     "Stopgap for the seam mis-pairing (node12 head->node13 faces span 120-290u "
		     "vs ~42u internal) until the draw-consumer index resolution is RE'd. Only "
		     "touches bridge faces, scaled per node, so legit large body faces survive. "
		     "Default factor 3.0 when the flag is given bare; off otherwise.")
	ap.add_argument("--pose", choices=("disc", "ram"), default="disc",
		help="disc = static disc-only reconstruction (loader-seed s5, rest TRS, full "
		     "RotMatrix euler port Rz.Ry.Rx); ram = VALIDATION ORACLE ONLY: ground-truth "
		     "world matrices from the frozen FRIE RAM dump via pose_from_ram (animated "
		     "neutral frame, body 0..20 + ponytail via VIEW). Default disc.")
	ap.add_argument("--player", type=int, default=2, choices=(1, 2),
		help="player whose RAM WorkCel/CLUT to read (--pose ram / --tex). FRIE is the "
		     "player-2 instance in the canonical battle dump (player 1 is a different "
		     "dancer -> garbage pose); the CLUT row is folded to FRIE's 0..7 palettes "
		     "either way, so default 2.")
	ap.add_argument("--ram", default=DEFAULT_RAM, help="frozen RAM dump for --pose ram / --clut-ram")
	ap.add_argument("--clut-ram", action="store_true",
		help="read per-prim CLUTs from the RAM prim pool instead of the disc flag-b1 "
		     "matidx (FRIE-only validation path; disc is the default and needs no dump)")
	ap.add_argument("--tex-dir", default=None,
		help="dir holding the dfs_unpack'd A1 palette PNGs (default: derived from the "
		     "e0 path, PLAYER2/P_<X>A2 -> PLAYER1E/P_<X>A1)")
	args = ap.parse_args()
	if args.tex_dir is None:
		# PLAYER2/P_<CODE><V>2/000...bin -> PLAYER1E/P_<CODE><V>1
		# PLAYER4/P_<CODE><V>4/000...bin -> PLAYER3E/P_<CODE><V>3 (variant B trees)
		d2 = os.path.dirname(os.path.abspath(args.e0))
		name = os.path.basename(d2)
		texn = "3" if name.endswith("4") else "1"
		args.tex_dir = os.path.join(os.path.dirname(os.path.dirname(d2)),
			"PLAYER%sE" % texn, name[:-1] + texn)
		if not os.path.isdir(args.tex_dir):
			args.tex_dir = DEFAULT_TEX_DIR

	m = Mesh(open(args.e0, "rb").read())
	rows = m.walk()
	lays = {node: Layout(m, s) for node, t, s, g in rows if t == 1}

	if args.pose == "ram":
		from pose_from_ram import posed_worlds
		world, posed = posed_worlds(m, rows, lays, args.player, args.ram)
	else:
		world = world_matrices(m, rows)
		posed = set(lays)

	# Optional node subset. --nodes is an explicit spec; --body auto-selects root 0's
	# whole sub-tree (follow each node's parent chain to its parent=-1 root).
	keep = set(lays)
	if args.nodes:
		want = set()
		for part in args.nodes.split(","):
			if "-" in part:
				a, b = part.split("-")
				want.update(range(int(a), int(b) + 1))
			else:
				want.add(int(part))
		keep = {n for n in lays if n in want}
	elif args.body:
		def root_of(node):
			seen = set()
			while node >= 0 and node not in seen:
				seen.add(node)
				if m.recs[node][0] < 0:
					return node
				node = m.recs[node][0]
			return node
		keep = {n for n in lays if root_of(n) == 0}

	cmap = None
	if args.tex:
		if args.clut_ram:
			# legacy/validation path: fold the RAM pool CLUT VRAM rows to 0..7
			raw = build_prim_cluts(Ram(args.ram), DEFAULT_BASES["P%d" % args.player], lays)
			cmap = {k: (v >> 6) & 7 for k, v in raw.items()}
		else:
			cmap = build_prim_rows_disc(m, lays)

	shade_tab = build_normals(m, rows) if (args.shade or args.bake_tex) else None
	normals = shade_tab if args.shade else None
	if args.bake_tex and cmap is None:
		ap.error("--bake-tex requires --tex")

	# One world-posed vertex per (node, local index), de-duplicated so a child's
	# verts are shared between its own faces and its parent's joint-seam faces.
	out_v = []
	vmap = {}     # (node, local_idx) -> global obj vertex (1-based)
	vsrc = []     # parallel to out_v: (node, local_idx, fileoff) for the --ids sidecar
	for node, lay in lays.items():
		if node not in posed or node not in keep:
			continue
		W = world[node]
		for k, v in enumerate(lay.verts()):
			vmap[(node, k)] = len(out_v) + 1
			out_v.append(xform(W, v))
			vsrc.append((node, k, lay.vert_off + 8 * k))

	# Cross-node face-index resolution via the engine's OWN seam tables
	# (fcn.8002d66c): walk nodes in draw order; each node first EXPORTS
	# some of its transformed verts to a context-global vertex array, then IMPORTS
	# neighbour verts from it into its local buffer at slots >= vert_cnt. A face
	# index >= vert_cnt therefore names an imported vert whose true source is
	# whatever node last exported to that global slot — not necessarily the
	# first child or the parent (node12's head seam imports come
	# from node11, its parent). On FRIE every overflow index of all 26 type-1 nodes is
	# covered by an import entry, 0 unresolved.
	glob_slot = {}  # global vertex-array slot -> (node, local)
	seam = {}       # (node, local_slot >= vert_cnt) -> (src_node, src_local)
	for node, t, s, g in rows:
		if node not in lays:
			continue
		lay = lays[node]
		for w in lay.exports:
			glob_slot[w >> 16] = (node, w & 0xffff)
		for w in lay.imports:
			seam[(node, w >> 16)] = glob_slot.get(w & 0xffff)

	def pool_vert(node, i):
		"""Resolve a face index: own vert if < vert_cnt, else through the seam
		import table. Returns None (face dropped) only if the source vert is not
		emitted (e.g. its node is excluded by --nodes/--body or unposed)."""
		if i < lays[node].vert_cnt:
			return vmap.get((node, i))
		src = seam.get((node, i))
		return vmap.get(src) if src else None

	# Per-node median internal-face edge, for --cull-seams (seam faces are judged
	# against the size of the node's own non-seam faces, so legit large faces survive).
	import statistics
	node_med = {}
	if args.cull_seams is not None:
		for node in lays:
			if node not in posed or node not in keep:
				continue
			L = lays[node]
			internal = []
			for off, (stride, corners, idx_off, uv_off) in SLOTS.items():
				for idx, uv, col in L.faces(off, corners, idx_off, uv_off):
					if max(idx) < L.vert_cnt:
						gv = [pool_vert(node, i_) for i_ in idx]
						if None in gv:
							continue
						p = [out_v[g - 1] for g in gv]
						internal.append(max(math.dist(p[a], p[b])
							for a in range(len(p)) for b in range(a + 1, len(p))))
			node_med[node] = statistics.median(internal) if internal else 0.0

	use_materials = cmap is not None or normals is not None
	out_vt = []
	out_vn = []
	vcolor = {}      # global vertex (1-based) -> (r, g, b); first colour wins
	flat_mtls = {}   # flat_<rgb> material name -> (r, g, b) base colour
	all_faces = []   # (node, mtl, face_string)
	bake_jobs = []   # (pal_row, uv list, corner rgb) per textured face (--bake-tex)
	skipped_t4 = sum(1 for r in rows if r[1] == 4)
	culled = 0       # seam faces dropped by --cull-seams
	stats = {k: [0, 0] for k in list(SLOTS) + [f[0] for f in FLAT_SLOTS]}  # [emitted, overflow]
	for node in lays:
		if node not in posed or node not in keep:
			continue
		lay = lays[node]
		if True:
			for off, i, idx, uv, col, rgb in node_faces(lay):
				corners = len(idx)
				gv = [pool_vert(node, i_) for i_ in idx]
				if None in gv:
					stats[off][1] += 1
					continue
				if (args.cull_seams is not None and max(idx) >= lay.vert_cnt
						and node_med.get(node, 0)):
					p = [out_v[g - 1] for g in gv]
					me = max(math.dist(p[a], p[b]) for a in range(len(p))
						for b in range(a + 1, len(p)))
					if me > args.cull_seams * node_med[node]:
						culled += 1
						continue
				stats[off][0] += 1
				if rgb is not None:
					# a literal-colour flat face: its own flat material, no shade record (normals face up)
					mtl = "flat_%06x" % rgb_word(rgb)
					flat_mtls.setdefault(mtl, unpack_rgb(rgb_word(rgb)))
					col = None
				else:
					mtl = face_material(node, off, i, cmap, col, normals)
				if args.bake_tex and uv and mtl.startswith("pal"):
					# Composite slots are a poly PAIR: col@4 = the gouraud skin
					# UNDERLAY, col2 (@0xa tri / @0xc quad) = the textured decal's
					# modulation (neutral). Plain slots modulate by col@4, no underlay.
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
				if (off in (0x9c, 0x9e) and shade_tab is not None
						and (mtl == "atlas" or mtl.startswith("pal"))
						and col[0] < len(shade_tab)):
					# Composite prims are drawn as a PAIR in-game: a gouraud skin
					# poly (col@4) under the textured decal. The texture keeps its
					# transparency; the material carries the underlay colour as Kd
					# so viewers composite decal-over-poly (write_mtl + _makeblend).
					mtl += "_over_%06x" % (shade_tab[col[0]][3] & 0xffffff)
				if mtl.startswith("flat_") and mtl not in flat_mtls and col is not None:
					flat_mtls[mtl] = unpack_rgb(normals[col[0]][3])
				vt0, vn0 = len(out_vt), len(out_vn)
				if uv:
					for u, v in uv:
						out_vt.append((u / 256.0, 1.0 - v / 256.0))
				if normals is not None:
					for k in range(corners):
						nx, ny, nz, c = (normals[col[k]] if col is not None and col[k] < len(normals)
							else (0, 4096, 0, rgb_word(rgb) if rgb is not None else 0xcccccc))
						mag = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
						out_vn.append((nx / mag, ny / mag, nz / mag))
						vcolor.setdefault(gv[k], unpack_rgb(c))
				if args.ids and normals is None:
					for k in range(corners):
						vcolor.setdefault(gv[k], node_color(node))
				parts = []
				for k in range(corners):
					if uv and normals is not None:
						parts.append("%d/%d/%d" % (gv[k], vt0 + k + 1, vn0 + k + 1))
					elif uv:
						parts.append("%d/%d" % (gv[k], vt0 + k + 1))
					elif normals is not None:
						parts.append("%d//%d" % (gv[k], vn0 + k + 1))
					else:
						parts.append("%d" % gv[k])
				all_faces.append((node, mtl, " ".join(parts)))

	print("pose: %s   nodes: %d type-1 geometry (%d posed), %d type-4 (skipped)" %
		(args.pose, len(lays), len(posed & set(lays)), skipped_t4))
	for off in (0x94, 0x96, 0x9c, 0x9e, 0x98, 0x9a) + tuple(f[0] for f in FLAT_SLOTS if stats[f[0]] != [0, 0]):
		print("  slot %#04x: %d faces emitted, %d overflow-dropped" %
			(off, stats[off][0], stats[off][1]))
	if args.upright and out_v:
		# RAM world space is PS1 +Y-down: flip vertical so the model stands up
		# (negate Y on verts and normals to keep lighting consistent). The DISC
		# rest-pose model space is already +Y-up (the engine's VIEW matrix does the
		# Y flip at render time), so disc-pose exports must NOT be
		# negated.
		if args.pose == "ram":
			out_v = [(x, -y, z) for x, y, z in out_v]
			out_vn = [(nx, -ny, nz) for nx, ny, nz in out_vn]
		xs, ys, zs = zip(*out_v)
		cx, cy, cz = ((min(a) + max(a)) / 2 for a in (xs, ys, zs))
		out_v = [(x - cx, y - cy, z - cz) for x, y, z in out_v]
	if args.scale != 1.0 and out_v:
		s = args.scale
		out_v = [(x * s, y * s, z * s) for x, y, z in out_v]

	print("totals: %d verts, %d faces%s" %
		(len(out_v), len(all_faces), " (%d seam faces culled)" % culled if culled else ""))
	if use_materials:
		mtl_count = {}
		for _n, mtl, _fs in all_faces:
			mtl_count[mtl] = mtl_count.get(mtl, 0) + 1
		for mtl in sorted(mtl_count):
			print("  material %-10s: %d faces" % (mtl, mtl_count[mtl]))

	if not args.obj and not args.gltf:
		return 0

	# Material summary shared by OBJ and glTF paths.
	pal_rows = sorted({int(mtl[3:].split("_")[0])
		for _n, mtl, _fs in all_faces if mtl.startswith("pal")}) if use_materials else []
	over_mtls = sorted({mtl for _n, mtl, _fs in all_faces if "_over_" in mtl}) if use_materials else []
	atlas_png = None
	if use_materials and args.bake_tex and bake_jobs:
		stem = os.path.splitext(args.gltf or args.obj)[0]
		atlas_png = stem + "_atlas_shaded.png"
		texels, conflicts, filled = bake_atlas(bake_jobs, args.tex_dir,
			stem + "_atlas.png", atlas_png)
		print("baked atlas: %d faces, %d texels (%d gap-filled), %d palette conflicts -> %s (+ unshaded %s)"
			% (len(bake_jobs), texels, filled, conflicts,
			os.path.basename(atlas_png), os.path.basename(stem + "_atlas.png")))

	# glTF 2.0 (.glb) -- the modern default export.
	if args.gltf:
		write_gltf(args.gltf, out_v, all_faces, out_vt, flat_mtls, over_mtls,
			atlas_png, args.tex_dir, pal_rows)
		print("wrote %s (glTF 2.0 binary)" % args.gltf)

	if not args.obj:
		return 0

	obj_dir = os.path.dirname(os.path.abspath(args.obj))
	mtl_path = None
	if use_materials:
		mtl_path = os.path.splitext(args.obj)[0] + ".mtl"
		write_mtl(mtl_path, obj_dir, pal_rows, flat_mtls, args.tex_dir, atlas_png, over_mtls)

	with open(args.obj, "w") as f:
		f.write("# FRIE character mesh -- walker-driven, pose=%s%s%s\n" %
			(args.pose, " +tex" if cmap else "", " +shade" if normals is not None else ""))
		f.write("# %d verts %d faces\n" % (len(out_v), len(all_faces)))
		if mtl_path:
			f.write("mtllib %s\n" % os.path.basename(mtl_path))
		for gi, (x, y, z) in enumerate(out_v, 1):
			if gi in vcolor:
				r, g, b = vcolor[gi]
				f.write("v %.3f %.3f %.3f %.4f %.4f %.4f\n" % (x, y, z, r, g, b))
			else:
				f.write("v %.3f %.3f %.3f\n" % (x, y, z))
		for u, v in out_vt:
			f.write("vt %.5f %.5f\n" % (u, v))
		for nx, ny, nz in out_vn:
			f.write("vn %.4f %.4f %.4f\n" % (nx, ny, nz))
		if args.ids:
			# Split faces into one `o node<N>` object per bone so a flagged vert/region
			# maps to a bone: with "Split by Object" (default) Blender's OBJ importer
			# makes each one a selectable object named node<N> in the Outliner.
			by_node = {}
			for node, mtl, fs in all_faces:
				by_node.setdefault(node, []).append((mtl, fs))
			for node in sorted(by_node):
				f.write("o node%d\n" % node)
				last_mtl = None
				for mtl, fs in by_node[node]:
					if use_materials and mtl != last_mtl:
						f.write("usemtl %s\n" % mtl)
						last_mtl = mtl
					f.write("f %s\n" % fs)
		elif use_materials:
			by_mtl = {}
			for node, mtl, fs in all_faces:
				by_mtl.setdefault(mtl, []).append(fs)
			for mtl in sorted(by_mtl):
				f.write("usemtl %s\n" % mtl)
				for fs in by_mtl[mtl]:
					f.write("f %s\n" % fs)
		else:
			for _node, _mtl, fs in all_faces:
				f.write("f %s\n" % fs)
	print("wrote %s" % args.obj + (" + %s" % os.path.basename(mtl_path) if mtl_path else ""))

	if args.ids:
		csv_path = os.path.splitext(args.obj)[0] + ".verts.csv"
		with open(csv_path, "w") as f:
			f.write("globalidx,node,local,fileoff,x,y,z\n")
			for gi, (node, k, foff) in enumerate(vsrc, 1):
				x, y, z = out_v[gi - 1]
				f.write("%d,%d,%d,0x%x,%.3f,%.3f,%.3f\n" % (gi, node, k, foff, x, y, z))
		print("wrote %s (%d verts)" % (csv_path, len(vsrc)))
	return 0


if __name__ == "__main__":
	sys.exit(main())
