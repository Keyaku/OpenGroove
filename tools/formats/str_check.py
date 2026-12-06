#!/usr/bin/env python3
"""Compares the engine's STR frames with ffmpeg's decode of the same movie.

usage: str_check.py ENGINE_BINARY DISC_ROOT MOVIE [FRAME ...]

DISC_ROOT holds STR/<MOVIE>.STR as RAW 2352-byte sectors
(tools/formats/xa_raw_extract.py --subdir STR --prefix ""). For each frame the
engine dumps its picture (`--fmv MOVIE --headless --frames N --shot`) and ffmpeg
decodes the same frame with its own MDEC; the tool prints the PSNR and the mean
absolute difference. ffmpeg's IDCT and colour conversion are not the
console's, so the match is close (about 48 dB) and not exact. Needs ffmpeg and
Pillow (the repo's .venv); writes only to a temporary directory.
"""
import os
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image


def main():
	engine, disc, movie = sys.argv[1:4]
	frames = [int(a) for a in sys.argv[4:]] or [1, 150, 300]
	path = os.path.join(disc, "STR", movie + ".STR")
	worst = 1e9
	with tempfile.TemporaryDirectory() as tmp:
		for n in frames:
			eng = os.path.join(tmp, "eng_%d.png" % n)
			ref = os.path.join(tmp, "ref_%d.png" % n)
			subprocess.run([engine, "--disc", disc, "--fmv", movie, "--headless",
				"--frames", str(n), "--shot", eng], check=True, capture_output=True)
			subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", path,
				"-vf", "select=eq(n\\,%d)" % (n - 1), "-frames:v", "1", "-fps_mode", "vfr",
				"-pix_fmt", "rgb24", ref], check=True)
			a = np.asarray(Image.open(eng).convert("RGB")).astype(float)
			b = np.asarray(Image.open(ref).convert("RGB")).astype(float)
			d = a - b
			mse = (d ** 2).mean()
			psnr = 10 * np.log10(255.0 ** 2 / (mse + 1e-9))
			worst = min(worst, psnr)
			print("%s frame %d: PSNR %.1f dB, mean |diff| %.2f" % (movie, n, psnr, np.abs(d).mean()))
	sys.exit(0 if worst > 38.0 else 1)


main()
