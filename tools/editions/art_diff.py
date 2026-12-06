#!/usr/bin/env python3
"""Decode the art that differs between two editions' discs and render each changed image side by side.

Usage: art_diff.py PAL_TREE OTHER_TREE OUT_DIR FILE...

FILE is a disc path (`DFS1/M_LOGO.BPE`, `DFS1/TITLE.DFS`, ...): a DFS_ archive, or a BPE_ one (decoded with
tools/formats/bpe_decode.py). Every entry whose bytes differ is decoded when it is a TIM, and written under
OUT_DIR/<file stem>/:

  pal_NNN.png, other_NNN.png      the image in the palette row shown (paletted TIMs: the row with the most distinct
                                  colours in the changed pixels), 16 bpp as is
  pal_NNN_pRR.png, ...            every palette row of a paletted TIM (at most 16)
  compare_NNN.png                 PAL | OTHER | a mask (red: pixel index differs; blue: only one image has the pixel)
  match_NNN.png                   the PAL image (any entry of the file) and vertical offset that best match OTHER's entry,
                                  side by side aligned (OTHER moved by the offset) | |difference| (transparent texels as
                                  the black screen they show); the pairing and its mean difference are in summary.txt
  summary.txt                     one line per entry: same / differs, the formats and sizes, the changed pixels

TIM pixel modes are the standard ones (flags & 3: 0 4 bpp, 1 8 bpp, 2 16 bpp, 3 24 bpp; flags & 8 a CLUT block).
This tool writes the game's art: OUT_DIR must be under the git-ignored proprietary/ (it refuses otherwise).
"""
import os
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'formats'))
from bpe_decode import gage_expand  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))


def load_archive(path):
	b = open(path, 'rb').read()
	if b[:4] == b'BPE_':
		b = gage_expand(b)
	if b[:4] != b'DFS_':
		raise ValueError('%s: not a DFS_ archive' % path)
	n = struct.unpack_from('<I', b, 4)[0]
	return [b[o:o + s] for o, s in (struct.unpack_from('<II', b, 8 + 8 * i) for i in range(n))]


def rgb555(w):
	r = (w & 31) << 3
	g = ((w >> 5) & 31) << 3
	bl = ((w >> 10) & 31) << 3
	a = np.where(w == 0, 0, 255)   # 0x0000 is the transparent colour
	return np.stack([r | r >> 5, g | g >> 5, bl | bl >> 5, a], axis=-1).astype(np.uint8)


def decode_tim(e):
	"""(index array or None, list of RGBA palettes or None, RGBA image for direct colour, description)."""
	if e[:4] != b'\x10\x00\x00\x00':
		return None
	flags = struct.unpack_from('<I', e, 4)[0]
	mode, o, pals = flags & 3, 8, None
	if flags & 8:
		csize = struct.unpack_from('<I', e, o)[0]
		cw, ch = struct.unpack_from('<HH', e, o + 8)
		cl = np.frombuffer(e, '<u2', cw * ch, o + 12).reshape(ch, cw)
		pals = [rgb555(row) for row in cl]
		o += csize
	iw, ih = struct.unpack_from('<HH', e, o + 8)
	px = np.frombuffer(e, '<u2', iw * ih, o + 12).reshape(ih, iw)
	if mode == 0:
		idx = np.stack([(px >> s) & 15 for s in (0, 4, 8, 12)], axis=-1).reshape(ih, iw * 4)
		return idx, pals, None, '4bpp %dx%d, %d palettes' % (iw * 4, ih, len(pals or []))
	if mode == 1:
		idx = np.stack([px & 255, px >> 8], axis=-1).reshape(ih, iw * 2)
		return idx, pals, None, '8bpp %dx%d, %d palettes' % (iw * 2, ih, len(pals or []))
	if mode == 2:
		return None, None, rgb555(px), '16bpp %dx%d' % (iw, ih)
	raw = np.frombuffer(e, 'u1', iw * 2 * ih, o + 12).reshape(ih, iw * 2)
	w3 = iw * 2 // 3
	rgb = raw[:, :w3 * 3].reshape(ih, w3, 3)
	return None, None, np.concatenate([rgb, np.full((ih, w3, 1), 255, np.uint8)], axis=-1), '24bpp %dx%d' % (w3, ih)


def render(t, row):
	idx, pals, direct, _ = t
	if direct is not None:
		return direct
	pal = pals[row] if pals else np.stack([np.repeat(np.linspace(0, 255, 256).astype(np.uint8), 1)] * 3 + [np.full(256, 255, np.uint8)], -1)
	return pal[np.minimum(idx, len(pal) - 1)]


def best_row(t, mask):
	idx, pals, direct, _ = t
	if direct is not None or not pals:
		return 0
	best, score = 0, -1
	for r, pal in enumerate(pals[:16]):
		px = pal[idx[mask]] if mask is not None and mask.any() else pal[idx.ravel()]
		vis = px[px[:, 3] > 0] if len(px) else px
		s = len(np.unique(vis.reshape(-1, 4), axis=0)) if len(vis) else 0
		if s > score:
			best, score = r, s
	return best


def compare(a, b, ta, tb):
	h, w = max(a.shape[0], b.shape[0]), max(a.shape[1], b.shape[1])
	pad = lambda im: np.pad(im, ((0, h - im.shape[0]), (0, w - im.shape[1]), (0, 0)))
	pa, pb = pad(a), pad(b)
	mask = np.zeros((h, w, 4), np.uint8)
	mask[..., 3] = 255
	if ta[0] is not None and tb[0] is not None:   # paletted: compare indices
		ia = np.full((h, w), -1); ib = np.full((h, w), -2)
		ia[:ta[0].shape[0], :ta[0].shape[1]] = ta[0]
		ib[:tb[0].shape[0], :tb[0].shape[1]] = tb[0]
		diff = ia != ib
	else:
		diff = np.any(pa != pb, axis=-1)
	only = np.zeros((h, w), bool)
	only[a.shape[0]:, :] |= True
	only[:, a.shape[1]:] |= True
	only[b.shape[0]:, :] ^= True
	only[:, b.shape[1]:] ^= True
	only &= ~((np.arange(h)[:, None] >= min(a.shape[0], b.shape[0])) & (np.arange(h)[:, None] >= max(a.shape[0], b.shape[0])))
	mask[diff] = (255, 0, 0, 255)
	mask[(np.arange(h)[:, None] >= min(a.shape[0], b.shape[0])) | (np.arange(w)[None, :] >= min(a.shape[1], b.shape[1]))] = (0, 80, 255, 255)
	gap = np.zeros((h, 8, 4), np.uint8)
	gap[..., 3] = 255
	img = Image.fromarray(np.concatenate([pa, gap, pb, gap, mask], axis=1), 'RGBA')
	bg = Image.new('RGBA', (img.width, img.height + 12), (40, 40, 40, 255))
	bg.alpha_composite(img, (0, 12))
	d = ImageDraw.Draw(bg)
	d.text((2, 0), 'PAL', fill=(255, 255, 255, 255))
	d.text((w + 10, 0), 'NTSC', fill=(255, 255, 255, 255))
	d.text((2 * w + 18, 0), 'changed', fill=(255, 255, 255, 255))
	return bg, int(diff[:min(a.shape[0], b.shape[0]), :min(a.shape[1], b.shape[1])].sum())


def screen_rgb(t):
	"""RGB as on screen: a transparent texel shows the cleared (black) screen."""
	im = render(t, best_row(t, None)).astype(int)
	im[im[..., 3] == 0, :3] = 0
	return im[..., :3]


def best_match(pals, b, span=24):
	"""(mean |difference|, PAL entry, dy): OTHER image b placed dy lines down over each PAL image."""
	best = None
	for i, a in pals.items():
		for dy in range(-span, span + 1):
			y0, y1 = max(0, dy), min(a.shape[0], b.shape[0] + dy)
			w = min(a.shape[1], b.shape[1])
			if y1 - y0 < min(a.shape[0], b.shape[0]) // 2 or w < 8:
				continue
			d = float(np.abs(a[y0:y1, :w] - b[y0 - dy:y1 - dy, :w]).mean())
			if best is None or d < best[0]:
				best = (d, i, dy)
	return best


def match_image(a, b, dy):
	h = max(a.shape[0], b.shape[0] + max(dy, 0))
	w = max(a.shape[1], b.shape[1])
	pa = np.zeros((h, w, 3), np.uint8)
	pb = np.zeros((h, w, 3), np.uint8)
	pa[:a.shape[0], :a.shape[1]] = a
	y0 = max(dy, 0)
	pb[y0:y0 + b.shape[0] - max(-dy, 0), :b.shape[1]] = b[max(-dy, 0):]
	diff = np.abs(pa.astype(int) - pb.astype(int)).astype(np.uint8)
	gap = np.zeros((h, 8, 3), np.uint8)
	return Image.fromarray(np.concatenate([pa, gap, pb, gap, diff], axis=1), 'RGB')


def main():
	if len(sys.argv) < 5:
		print(__doc__.strip(), file=sys.stderr)
		return 2
	pal_tree, oth_tree, out = sys.argv[1:4]
	if not os.path.abspath(out).startswith(os.path.join(ROOT, 'proprietary') + os.sep):
		print('art_diff: OUT_DIR must be under %s/proprietary (this writes the game\'s art)' % ROOT, file=sys.stderr)
		return 2
	for f in sys.argv[4:]:
		A, B = load_archive(os.path.join(pal_tree, f)), load_archive(os.path.join(oth_tree, f))
		d = os.path.join(out, os.path.splitext(os.path.basename(f))[0])
		os.makedirs(d, exist_ok=True)
		lines = ['%s: %d entries PAL, %d NTSC' % (f, len(A), len(B))]
		pal_rgb = {}
		for i, x in enumerate(A):
			t = decode_tim(x)
			if t:
				pal_rgb[i] = screen_rgb(t)
		for i in range(max(len(A), len(B))):
			x, y = (A[i] if i < len(A) else None), (B[i] if i < len(B) else None)
			if x == y:
				lines.append('%3d same' % i)
				continue
			tx, ty = (decode_tim(x) if x else None), (decode_tim(y) if y else None)
			if not tx or not ty:
				lines.append('%3d differs, not a TIM on both (%d / %d bytes)' % (i, len(x or b''), len(y or b'')))
				continue
			for tag, t in (('pal', tx), ('ntsc', ty)):
				if t[1]:
					for r in range(min(16, len(t[1]))):
						Image.fromarray(render(t, r), 'RGBA').save(os.path.join(d, '%s_%03d_p%02d.png' % (tag, i, r)))
			m = None
			if tx[0] is not None and ty[0] is not None and tx[0].shape == ty[0].shape:
				m = tx[0] != ty[0]
			ra, rb = best_row(tx, m), best_row(ty, m)
			a, b = render(tx, ra), render(ty, rb)
			Image.fromarray(a, 'RGBA').save(os.path.join(d, 'pal_%03d.png' % i))
			Image.fromarray(b, 'RGBA').save(os.path.join(d, 'ntsc_%03d.png' % i))
			img, n = compare(a, b, tx, ty)
			img.save(os.path.join(d, 'compare_%03d.png' % i))
			lines.append('%3d differs: PAL %s (row %d) / NTSC %s (row %d); %d pixels changed in the common area'
				% (i, tx[3], ra, ty[3], rb, n))
			bm = best_match(pal_rgb, screen_rgb(ty))
			if bm:
				match_image(pal_rgb[bm[1]], screen_rgb(ty), bm[2]).save(os.path.join(d, 'match_%03d.png' % i))
				lines.append('    best match: PAL entry %d with NTSC %d lines down, mean difference %.1f / 255' % (bm[1], bm[2], bm[0]))
		open(os.path.join(d, 'summary.txt'), 'w').write('\n'.join(lines) + '\n')
		print('\n'.join(l for l in lines if 'same' not in l))
	return 0


if __name__ == '__main__':
	sys.exit(main())
