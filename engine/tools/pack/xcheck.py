#!/usr/bin/env python3
"""Cross-checks the pack library's codecs against zlib, PIL and ffmpeg.

usage: xcheck.py            (from the repo root, with the repo's .venv)

Builds tools/pack/xcheck.c, then in BOTH directions: my DEFLATE encoder read by
Python's zlib and my inflate reading zlib's levels 0/1/6/9; my PNG writer read
by PIL and PIL's PNGs read by my reader; my FLAC writer read by ffmpeg and my
reader reading ffmpeg's FLAC (level 8, which uses LPC). Everything must be
bit-exact. Needs cc, ffmpeg, Pillow and numpy; writes to a temporary directory.
"""
import os
import random
import subprocess
import sys
import tempfile
import zlib

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))


def main():
	tmp = tempfile.mkdtemp()
	x = os.path.join(tmp, "xcheck")
	subprocess.run(["cc", "-std=c11", "-O2", "-I", os.path.join(ROOT, "src"), "-o", x,
		os.path.join(HERE, "xcheck.c")] + [os.path.join(ROOT, "src", "pack", f) for f in
		("crc32.c", "deflate.c", "inflate.c", "png.c", "flac.c")] + [os.path.join(ROOT, "src", "util", "bust_a_groove.c"),
		"-lm"], check=True)

	def run(*a):
		return subprocess.run([x] + [str(v) for v in a], capture_output=True, text=True)

	def rd(p):
		return open(os.path.join(tmp, p), "rb").read()

	def wr(p, d):
		open(os.path.join(tmp, p), "wb").write(d)

	bad = 0
	random.seed(7)
	sets = {"empty": b"", "one": b"a", "zeros": bytes(100000), "text": b"The quick brown fox. " * 4000,
		"random": bytes(random.getrandbits(8) for _ in range(60000)),
		"gradient": bytes((i * 3 + j) & 255 for j in range(256) for i in range(256)) * 3}
	for name, d in sets.items():
		wr("in", d)
		run("zlib", os.path.join(tmp, "in"), os.path.join(tmp, "o.z"))
		try:
			ok = zlib.decompress(rd("o.z")) == d
		except Exception:
			ok = False
		for lvl in (0, 1, 6, 9):
			wr("p.z", zlib.compress(d, lvl))
			r = run("unzlib", os.path.join(tmp, "p.z"), os.path.join(tmp, "p.out"), len(d) + 16)
			ok = ok and r.returncode == 0 and rd("p.out") == d
		print("deflate %-9s %s" % (name, "ok" if ok else "FAIL"))
		bad += not ok

	for name, (w, h, c) in {"gray": (61, 47, 1), "rgb": (33, 70, 3), "rgba": (128, 96, 4)}.items():
		a = np.zeros((h, w, c), dtype=np.uint8)
		for yy in range(h):
			for xx in range(w):
				for k in range(c):
					a[yy, xx, k] = (xx * 3 + yy * (k + 1) + (random.getrandbits(3) if (xx + yy) % 7 == 0 else 0)) & 255
		wr("img", a.tobytes())
		run("pngenc", os.path.join(tmp, "img"), os.path.join(tmp, "m.png"), w, h, c)
		mode = {1: "L", 3: "RGB", 4: "RGBA"}[c]
		b = np.asarray(Image.open(os.path.join(tmp, "m.png")).convert(mode)).reshape(h, w, c)
		ok = bool((a == b).all())
		Image.fromarray(a.squeeze() if c == 1 else a, mode).save(os.path.join(tmp, "p.png"), optimize=True)
		r = run("pngdec", os.path.join(tmp, "p.png"), os.path.join(tmp, "p.raw"))
		ok = ok and r.returncode == 0 and rd("p.raw") == a.tobytes()
		print("png %-5s %s" % (name, "ok" if ok else "FAIL"))
		bad += not ok

	# Palette-shaped images (the shape that once broke the length-limit repair),
	# through PNG, read by PIL.
	def palette_image(seed, rows, cols):
		state = [seed]

		def nxt():
			state[0] = (state[0] * 1664525 + 1013904223) & 0xffffffff
			return state[0] >> 24
		out = bytearray()
		for _ in range(rows):
			ncol = cols[nxt() % len(cols)]
			row = bytearray(256 * 4)
			for i in range(ncol):
				c = (nxt() | (nxt() << 8)) & 0xffff
				r5, g5, b5, rgb, stp = c & 31, (c >> 5) & 31, (c >> 10) & 31, c & 0x7fff, (c >> 15) & 1
				a = 0 if (rgb == 0 and stp == 0) else (254 if stp else 255)
				row[i * 4:i * 4 + 4] = bytes([(r5 << 3) | (r5 >> 2), (g5 << 3) | (g5 >> 2), (b5 << 3) | (b5 >> 2), a])
			out += row
		return bytes(out)

	pal_bad = 0
	for seed in range(1, 60):
		for rows in (1, 9):
			for cols in ((16,), (16, 256), (4, 16, 200), (250,)):
				d = palette_image(seed, rows, cols)
				wr("pal.raw", d)
				run("pngenc", os.path.join(tmp, "pal.raw"), os.path.join(tmp, "pal.png"), 256, rows, 4)
				try:
					im = Image.open(os.path.join(tmp, "pal.png"))
					im.load()
					ok = im.convert("RGBA").tobytes() == d
				except Exception:
					ok = False
				pal_bad += not ok
	print("png palette-shaped: %d failures of %d" % (pal_bad, 59 * 2 * 4))
	bad += pal_bad

	def synth(n, ch, kind):
		t = np.arange(n)
		if kind == "tone":
			l = 8000 * np.sin(t * 0.05) + 300 * np.sin(t * 0.9)
			r = l * 0.6 + 400 * np.sin(t * 0.031)
		elif kind == "noise":
			l = np.random.RandomState(1).randint(-20000, 20000, n)
			r = np.random.RandomState(2).randint(-20000, 20000, n)
		elif kind == "silence":
			l = np.zeros(n)
			r = np.zeros(n)
		elif kind == "extreme":
			l = np.where(t % 2 == 0, 32767, -32768)
			r = np.where(t % 3 == 0, -32768, 32767)
		else:
			l = np.cumsum(np.random.RandomState(5).randint(-300, 300, n)).clip(-30000, 30000)
			r = l + np.random.RandomState(6).randint(-50, 50, n)
		l = np.clip(l, -32768, 32767).astype(np.int16)
		r = np.clip(r, -32768, 32767).astype(np.int16)
		return np.stack([l, r], axis=1) if ch == 2 else l.reshape(-1, 1)

	cases = 0
	for kind in ("tone", "noise", "silence", "extreme", "walk"):
		for ch in (1, 2):
			for n in (1, 100, 4096, 4097, 20000):
				a = synth(n, ch, kind)
				wr("a.raw", a.tobytes())
				cases += 1
				run("flacenc", os.path.join(tmp, "a.raw"), os.path.join(tmp, "m.flac"), ch, 37800)
				subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", os.path.join(tmp, "m.flac"),
					"-f", "s16le", os.path.join(tmp, "ff.raw")], capture_output=True)
				ok = rd("ff.raw") == a.tobytes()
				r = run("flacdec", os.path.join(tmp, "m.flac"), os.path.join(tmp, "mine.raw"))
				ok = ok and r.returncode == 0 and rd("mine.raw") == a.tobytes()
				if n >= 64:
					subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "s16le", "-ar", "37800",
						"-ac", str(ch), "-i", os.path.join(tmp, "a.raw"), "-c:a", "flac", "-compression_level", "8",
						os.path.join(tmp, "ref.flac")], check=True)
					r = run("flacdec", os.path.join(tmp, "ref.flac"), os.path.join(tmp, "ref.raw"))
					ok = ok and r.returncode == 0 and rd("ref.raw") == a.tobytes()
				if not ok:
					print("flac FAIL", kind, ch, n)
					bad += 1
	print("flac: %d cases" % cases)
	print("ALL BIT-EXACT" if bad == 0 else "%d PROBLEM(S)" % bad)
	sys.exit(1 if bad else 0)


main()
