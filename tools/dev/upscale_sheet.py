#!/usr/bin/env python3
"""upscale_sheet.py: TEXTURE UPSCALING's result on the game's own textures, outside a round.

    BUST_TEX_DUMP=DIR engine/build/bust_a_groove DISC --stage N ...     (writes DIR/NNN_*.btx and DIR/NNN.rows)
    tools/dev/upscale_sheet.py DIR OUT.png [--method M] [--scale S] [--zoom Z] [--rect NNN:X,Y,W,H] [--stats]

Each texture of DIR (or the one rectangle of --rect) drawn twice, side by side, Z screen pixels a texel: as it is, and
through engine/build/upscaledump's plane with the scene shader's filter (engine/src/gfx/vk/scene.frag up_adaptive)
worked out here; every 4 x 4 cell in the lowest palette row it was drawn with. --stats prints each texture's share of
detail texels instead of drawing. The pictures hold the disc's art: write them under proprietary/ only.
"""
import argparse
import glob
import os
import struct
import subprocess
import tempfile

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, "..", "..", "engine", "build", "upscaledump")
ADAPTIVE = 0
BLEND_NONE, BLEND_ALL = 1, 2


def load(path):
	d = open(path, "rb").read()
	if d[:4] != b"BTX1":
		raise SystemExit(path + ": not a texture dump")
	w, h, rows, kind = struct.unpack("<4I", d[4:20])
	index = np.frombuffer(d, np.uint8, w * h, 20).reshape(h, w)
	clut = np.frombuffer(d, "<u2", rows * 256, 20 + w * h).reshape(rows, 256)
	return index, clut, kind


def rows_path(path):
	return os.path.join(os.path.dirname(path), os.path.basename(path)[:3] + ".rows")


def texel_rows(path, index, rows):
	"""Each texel's palette row: the lowest its cell was drawn with (row 0 where never drawn)."""
	h, w = index.shape
	rp = rows_path(path)
	if not os.path.exists(rp):
		return np.zeros((h, w), np.int32), np.zeros((h, w), bool)
	m = np.fromfile(rp, "<u4").reshape((h + 3) // 4, (w + 3) // 4).astype(np.int64)
	low = np.zeros(m.shape, np.int32)
	nz = m != 0
	low[nz] = np.minimum(np.log2(m[nz] & -m[nz]).astype(np.int32), rows - 1)
	big = lambda a: np.repeat(np.repeat(a, 4, 0), 4, 1)[:h, :w]
	return big(low), big(nz)


def rgb(clut):
	c = clut.astype(np.int32)
	ch = [(c >> s) & 31 for s in (0, 5, 10)]
	return np.stack([v << 3 | v >> 2 for v in ch], -1).astype(np.float32)


def plane(path, method, scale):
	index, _, _ = load(path)
	rp = rows_path(path)
	with tempfile.TemporaryDirectory() as tmp:
		out = os.path.join(tmp, "plane")
		subprocess.run([TOOL, path, rp if os.path.exists(rp) else "-", str(method), str(scale), out], check=True, stdout=subprocess.DEVNULL)
		return np.fromfile(out, np.uint8).reshape(index.shape[0] * scale, index.shape[1] * scale)


def like(a, b, ea, eb):
	"""scene.frag up_like: 1 up to the scaler's own likeness (30), 0 from twice that, 0 across kinds of texel."""
	d = a - b
	y = 0.2627 * d[..., 0] + 0.6780 * d[..., 1] + 0.0593 * d[..., 2]
	dist = np.sqrt(y * y + ((d[..., 2] - y) * 0.5315) ** 2 + ((d[..., 0] - y) * 0.6782) ** 2)
	t = np.clip((dist - 30.0) / 30.0, 0.0, 1.0)
	same = ((ea == 0) == (eb == 0)) & (((ea & 0x8000) != 0) == ((eb & 0x8000) != 0))
	return np.where(same, 1.0 - t * t * (3.0 - 2.0 * t), 0.0), same


def draw(pl, clut, trow, s, zoom, rect, adaptive, bg=(255, 0, 255)):
	"""The rectangle (in texels) at `zoom` pixels a texel: the plane's new texels, blended as the filter blends them."""
	x0, y0, w, h = rect
	H, W = pl.shape[0] // s, pl.shape[1] // s
	pal = rgb(clut)
	py, px = np.mgrid[0:h * zoom, 0:w * zoom]
	u, v = x0 + (px + 0.5) / zoom, y0 + (py + 0.5) / zoom
	own = pl[np.floor(v * s).astype(int) % (H * s), np.floor(u * s).astype(int) % (W * s)]
	blend = own >> 4 if adaptive else np.full(own.shape, BLEND_NONE)
	i0 = own & 15 if adaptive else own
	row = trow[np.floor(v).astype(int) % H, np.floor(u).astype(int) % W]
	c0, e0 = pal[row, i0], clut[row, i0]
	out = c0.copy()
	if adaptive:
		bx, by = np.floor(u - 0.5).astype(int), np.floor(v - 0.5).astype(int)
		fx, fy = u - 0.5 - bx, v - 0.5 - by
		for k in range(4):
			ox, oy = k & 1, k >> 1
			near = ((fx >= 0.5) == bool(ox)) & ((fy >= 0.5) == bool(oy))
			tap = pl[((by + oy) % H) * s + s // 2, ((bx + ox) % W) * s + s // 2]
			n = tap & 15
			cn, en = pal[row, n], clut[row, n]
			lk, same = like(c0, cn, e0, en)
			wgt = np.where(ox, fx, 1 - fx) * np.where(oy, fy, 1 - fy) * np.where((blend == BLEND_ALL) | (tap >> 4 == BLEND_ALL), same, lk)
			wgt = np.where(near | (n == i0) | (blend == BLEND_NONE), 0.0, wgt)
			out += (cn - c0) * wgt[..., None]
	out = np.clip(out + 0.5, 0, 255).astype(np.uint8)
	out[e0 == 0] = bg
	return out


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("dir")
	ap.add_argument("out", nargs="?")
	ap.add_argument("--method", type=int, default=ADAPTIVE, help="upscale.h's number (0 ADAPTIVE, 1 EDGE, 2 SCALE, 3 MMPX)")
	ap.add_argument("--scale", type=int, default=4)
	ap.add_argument("--zoom", type=int, default=4, help="screen pixels a texel")
	ap.add_argument("--rect", help="NNN:X,Y,W,H, one texture's rectangle in texels")
	ap.add_argument("--stats", action="store_true")
	a = ap.parse_args()
	only, rect = None, None
	if a.rect:
		only, r = a.rect.split(":")
		rect = tuple(int(v) for v in r.split(","))
	tiles = []
	for path in sorted(glob.glob(os.path.join(a.dir, "*.btx"))):
		name = os.path.basename(path)
		if only and not name.startswith(only):
			continue
		index, clut, kind = load(path)
		if index.max() > 15 and a.method == ADAPTIVE:
			continue   # 8-bit art has no room for the blends: the engine leaves it unclassed
		pl = plane(path, a.method, a.scale)
		trow, drawn = texel_rows(path, index, clut.shape[0])
		if a.stats:
			det = (pl[a.scale // 2::a.scale, a.scale // 2::a.scale] >> 4) != 0
			cut = (pl & 15) != np.repeat(np.repeat(index, a.scale, 0), a.scale, 1)
			print("%s class %d: drawn %3.0f%%, detail %3.0f%%, new texels cut %4.1f%%" % (name, kind, 100 * drawn.mean(), 100 * det[drawn].mean() if drawn.any() else 0, 100 * cut.mean()))
			continue
		rc = rect or (0, 0, index.shape[1], index.shape[0])
		ident = np.repeat(np.repeat(index, a.scale, 0), a.scale, 1)
		was = draw(ident, clut, trow, a.scale, a.zoom, rc, False)
		now = draw(pl, clut, trow, a.scale, a.zoom, rc, a.method == ADAPTIVE)
		tiles.append(np.concatenate([was, np.zeros((was.shape[0], 4, 3), np.uint8), now], 1))
	if a.stats:
		return
	if not tiles or not a.out:
		raise SystemExit("nothing to draw (no texture matched, or no OUT.png)")
	wide = max(t.shape[1] for t in tiles)
	sheet = np.zeros((sum(t.shape[0] + 4 for t in tiles), wide, 3), np.uint8)
	y = 0
	for t in tiles:
		sheet[y:y + t.shape[0], :t.shape[1]] = t
		y += t.shape[0] + 4
	Image.fromarray(sheet).save(a.out)
	print("wrote %s (%d x %d)" % (a.out, sheet.shape[1], sheet.shape[0]))


if __name__ == "__main__":
	main()
