#!/usr/bin/env python3
"""DFS_ asset extractor — TIM -> PNG, VAB -> WAV. PROPRIETARY / LOCAL ONLY.

This tool emits the original game's copyrighted asset *content*, so it must only
ever write into the git-ignored `proprietary/` (see .claude/docs/README.md). The
payload-free describer is `tools/formats/dfs_describe.py`.

Container + sub-resource format: .claude/docs/formats/Containers.md §"`DFS_` container".

  DFS_ : "DFS_" + u32 count + count*(u32 offset,u32 size) + payload
  sub-resources by leading bytes:
    10 00 00 00  TIM   PS1 image      -> PNG
    "SEDT"       SEDT  audio table    -> contains "pBAV" VAB bank(s) -> WAV per VAG
    "DBI_"       name index           -> .names.txt (names only)
    other        sprite/anim bank     -> scanned for embedded TIMs; else raw .bin

Usage:
    dfs_unpack.py <disc-dump-dir> [-o <out-dir>] [--limit N]
    dfs_unpack.py <one.DFS>       [-o <out-dir>] [--palette-from IMG=PAL ...]

--palette-from IMG=PAL also writes image entry IMG coloured by entry PAL's palette
rows (`IMG_palPAL_pNN.png`): a page the game draws with another entry's palette,
such as G_COMM's kyotu00 with kyotu12's (.claude/docs/mechanics/FrontEnd.md
"Prompt icons and beat markers").
"""

import argparse
import glob
import os
import struct
import sys
import wave

import numpy as np
from PIL import Image

U16 = lambda b, o: struct.unpack_from("<H", b, o)[0]
U32 = lambda b, o: struct.unpack_from("<I", b, o)[0]

# ── TIM ───────────────────────────────────────────────────────────────────────

def _rgb555(arr: np.ndarray) -> np.ndarray:
	"""u16 array (STP<<15 | B<<10 | G<<5 | R) -> RGBA8 (...,4).

	5-bit channel -> 8-bit by bit replication: `(v<<3)|(v>>2)` (so 0->0, 31->255).
	STP/alpha follows the PS1+jpsxdec convention:
	  raw == 0x0000          -> alpha 0   (the canonical transparent pixel)
	  nonzero & STP set      -> alpha 254 (semi-transparent / blend flag)
	  else                   -> alpha 255 (opaque, incl. opaque black 0x8000)
	"""
	def rep(c):
		c = c.astype(np.uint16)
		return ((c << 3) | (c >> 2)).astype(np.uint8)
	r = rep(arr & 0x1F)
	g = rep((arr >> 5) & 0x1F)
	b = rep((arr >> 10) & 0x1F)
	stp = (arr >> 15) & 1
	rgb_nonzero = (arr & 0x7FFF) != 0
	a = np.full(arr.shape, 255, np.uint8)
	a[rgb_nonzero & (stp == 1)] = 254
	a[~rgb_nonzero & (stp == 0)] = 0
	return np.stack([r, g, b, a], axis=-1)


def decode_tim_all(b: bytes):
	"""Decode a TIM blob to a list of (clut_index, PIL.Image).

	Paletted TIMs (4/8bpp) yield one image per CLUT row — the same source pixels
	re-coloured by each palette (matches jpsxdec's `[res]_p<NN>` rip). Direct
	(16/24bpp) TIMs yield a single image at index 0. Returns [] on parse failure.
	"""
	try:
		return _decode_tim_all(b)
	except Exception:
		return []


def decode_tim(b: bytes):
	"""Back-compat: first decoded image (CLUT 0), or None."""
	imgs = decode_tim_all(b)
	return imgs[0][1] if imgs else None


def tim_clut(b: bytes):
	"""A TIM's CLUT as (rows, colours, 4) RGBA8, or None (no CLUT, or not a TIM). A
	palette-only TIM (no image) has one too."""
	if len(b) < 20 or U32(b, 0) != 0x10 or not (U32(b, 4) & 0x8):
		return None
	cw, ch = U16(b, 16), U16(b, 18)
	cdata = np.frombuffer(b, "<u2", count=cw * ch, offset=20)
	return _rgb555(cdata).reshape(ch, cw, 4)


def decode_tim_with(b: bytes, pals: np.ndarray):
	"""A paletted TIM's pixels coloured by `pals` (rows of colours, as tim_clut
	gives): a list of (row, PIL.Image); [] for a direct TIM or a parse failure."""
	try:
		return _decode_tim_all(b, pals)
	except Exception:
		return []


def _decode_tim_all(b: bytes, pals_override=None):
	if U32(b, 0) != 0x10:
		return []
	flags = U32(b, 4)
	# The PSX TIM's flags word: bit 3 (0x8) says a CLUT block is present,
	# bit 0 (0x1) says the image data is 16-bit per pixel (otherwise
	# 4-bit). The disc's TIMs are 0x08 (a CLUT, 4bpp) and 0x09 (a CLUT,
	# 16bpp); under this reading every one of them is well-formed.
	pmode = 2 if (flags & 0x1) else 0
	has_clut = bool(flags & 0x8)
	o = 8
	clut = None
	if has_clut:
		clut_size = U32(b, o)
		cw, ch = U16(b, o + 8), U16(b, o + 10)
		cdata = np.frombuffer(b, "<u2", count=cw * ch, offset=o + 12)
		clut = _rgb555(cdata).reshape(ch, cw, 4)   # ch palettes of cw colours
		o += clut_size
	iw, ih = U16(b, o + 8), U16(b, o + 10)   # iw is in 16-bit words
	pix_off = o + 12
	if iw == 0 or ih == 0 or iw > 1024 or ih > 1024:
		return []
	if pix_off + iw * 2 * ih > len(b):
		return []
	if pmode == 0:    # 4bpp
		words = np.frombuffer(b, "<u2", count=iw * ih, offset=pix_off)
		idx = np.empty((ih, iw * 4), np.uint16)
		idx[:, 0::4] = (words & 0x000F).reshape(ih, iw)
		idx[:, 1::4] = ((words >> 4) & 0x000F).reshape(ih, iw)
		idx[:, 2::4] = ((words >> 8) & 0x000F).reshape(ih, iw)
		idx[:, 3::4] = ((words >> 12) & 0x000F).reshape(ih, iw)
		pals = pals_override if pals_override is not None else clut if clut is not None else _gray(16)[None]
		return [(c, _palette_image(pals[c], idx)) for c in range(len(pals))]
	elif pmode == 1:  # 8bpp
		raw = np.frombuffer(b, "<u1", count=iw * 2 * ih, offset=pix_off)
		idx = raw.reshape(ih, iw * 2).astype(np.uint16)
		pals = pals_override if pals_override is not None else clut if clut is not None else _gray(256)[None]
		return [(c, _palette_image(pals[c], idx)) for c in range(len(pals))]
	elif pmode == 2:  # 16bpp direct
		if pals_override is not None:
			return []
		words = np.frombuffer(b, "<u2", count=iw * ih, offset=pix_off)
		rgba = _rgb555(words).reshape(ih, iw, 4)
		return [(0, Image.fromarray(rgba, "RGBA"))]
	elif pmode == 3:  # 24bpp direct
		raw = np.frombuffer(b, "<u1", count=iw * 2 * ih, offset=pix_off)
		px = (iw * 2) // 3
		rgb = raw[: ih * px * 3].reshape(ih, px, 3)
		a = np.full(rgb.shape[:2] + (1,), 255, np.uint8)
		rgba = np.concatenate([rgb, a], axis=-1)
		return [(0, Image.fromarray(rgba.astype(np.uint8), "RGBA"))]
	return []


def _palette_image(pal: np.ndarray, idx: np.ndarray) -> "Image.Image":
	return Image.fromarray(pal[idx].astype(np.uint8), "RGBA")


def _gray(n: int) -> np.ndarray:
	v = (np.arange(n) * 255 // (n - 1)).astype(np.uint8)
	return np.stack([v, v, v, np.full(n, 255, np.uint8)], axis=-1)

# ── VAB / VAG (SPU-ADPCM) ──────────────────────────────────────────────────────

_F = [(0.0, 0.0), (60 / 64, 0.0), (115 / 64, -52 / 64),
      (98 / 64, -55 / 64), (122 / 64, -60 / 64)]


def decode_vag(data: bytes) -> np.ndarray:
	"""SPU-ADPCM (16-byte blocks) -> int16 PCM samples."""
	out = []
	h1 = h2 = 0.0
	for p in range(0, len(data) - 15, 16):
		shift = data[p] & 0x0F
		filt = (data[p] >> 4) & 0x07
		flag = data[p + 1]
		if flag == 7:   # end marker
			break
		f0, f1 = _F[filt] if filt < 5 else (0.0, 0.0)
		for i in range(2, 16):
			byte = data[p + i]
			for nib in (byte & 0x0F, byte >> 4):
				s = nib << 12
				if s & 0x8000:
					s -= 0x10000
				sample = (s >> shift) + h1 * f0 + h2 * f1
				sample = max(-32768.0, min(32767.0, sample))
				out.append(int(sample))
				h2 = h1
				h1 = sample
	return np.asarray(out, np.int16)


def vab_body_size(b: bytes, base: int) -> int:
	"""Total waveform-body size (sum of the VAG size table) for the VAB at `base`."""
	nprog = U16(b, base + 0x12)
	vagtab = base + 32 + 128 * 16 + 16 * 32 * nprog
	return sum(U16(b, vagtab + 2 * i) * 8 for i in range(256))


def extract_vab(b: bytes, base: int, out_prefix: str, body: int = -1) -> int:
	"""Decode every VAG in the VAB header at `base`; write <prefix>_vNN.wav.

	VABs on this disc are split VH/VB: the header (pBAV) and the waveform body
	live in separate SEDT sub-resources. `body` is the VB offset; -1 falls back
	to "right after the header" (only valid when VH and VB are contiguous).
	Returns the number of WAVs written.
	"""
	if b[base:base + 4] != b"pBAV":
		return 0
	nvag = U16(b, base + 0x16)
	# VH = header(32) + program(128*16) + tone(16*32*nprog) + vag-size table(256 u16)
	nprog = U16(b, base + 0x12)
	vagtab = base + 32 + 128 * 16 + 16 * 32 * nprog
	sizes = [U16(b, vagtab + 2 * i) * 8 for i in range(256)]
	pos = body if body >= 0 else vagtab + 512
	written = 0
	centers = _vag_center_notes(b, base, nprog, nvag)
	for i in range(1, nvag + 1):   # entry 0 is a dummy/zero by convention
		sz = sizes[i]
		if sz <= 0 or pos + sz > len(b):
			break
		pcm = decode_vag(b[pos:pos + sz])
		pos += sz
		if pcm.size:
			rate = _vag_rate(centers.get(i, 72))   # 72 -> 22050 fallback
			_write_wav(f"{out_prefix}_v{i:02d}.wav", pcm, rate)
			written += 1
	return written


def _vag_center_notes(b: bytes, base: int, nprog: int, nvag: int) -> dict:
	"""Map vag index (1-based) -> center note, from the VAB tone table."""
	tone_base = base + 32 + 128 * 16
	out = {}
	for slot in range(nprog * 16):
		a = tone_base + 32 * slot
		if a + 32 > len(b):
			break
		vag = struct.unpack_from("<h", b, a + 22)[0]
		if 1 <= vag <= nvag:
			out.setdefault(vag, b[a + 4])   # first tone wins; +5 = fine (currently 0)
	return out


def _vag_rate(center: int, fine: int = 0) -> int:
	"""VAG center note -> playback rate. base-60 = 44100 Hz (libspu)."""
	return round(44100 * 2 ** ((60 - center) / 12 - fine / (12 * 128)))


def _write_wav(path: str, pcm: np.ndarray, rate: int = 22050) -> None:
	with wave.open(path, "wb") as w:
		w.setnchannels(1)
		w.setsampwidth(2)
		w.setframerate(rate)
		w.writeframes(pcm.tobytes())

# ── DFS walk ───────────────────────────────────────────────────────────────────

def walk_dfs(path: str, out_dir: str, palette_from=()) -> dict:
	b = open(path, "rb").read()
	# Namespace by parent dir too — localized trees (PLAYER1E/F/G/I/S, STAGEE/F/…)
	# reuse filenames, so a bare stem would collide and overwrite.
	parent = os.path.basename(os.path.dirname(os.path.abspath(path)))
	stem = os.path.splitext(os.path.basename(path))[0]
	dst = os.path.join(out_dir, parent, stem)
	os.makedirs(dst, exist_ok=True)
	count = U32(b, 4)
	tally = {"tim": 0, "wav": 0, "names": 0, "embedded_tim": 0, "raw": 0}
	for i in range(count):
		off = U32(b, 8 + 8 * i)
		size = U32(b, 8 + 8 * i + 4)
		sig = bytes(b[off:off + 4])
		base = f"{dst}/{i:03d}"
		if sig == b"\x10\x00\x00\x00":
			imgs = decode_tim_all(b[off:off + size])
			for clut_idx, img in imgs:
				img.save(f"{base}_p{clut_idx:02d}.png")
			if imgs:
				tally["tim"] += 1
		elif sig == b"SEDT":
			# Split VH/VB: pBAV subs are headers only; the waveform bodies are
			# separate signature-less subs. Pair the k-th header with the k-th
			# body sub whose length matches its VAG size-table sum.
			scount = U32(b, off + 4)
			subs = []
			for s in range(scount):
				so = off + U32(b, off + 8 + 4 * s)
				se = off + (U32(b, off + 8 + 4 * (s + 1)) if s + 1 < scount else size)
				subs.append((s, so, se - so))
			headers = [(s, so) for s, so, ln in subs if b[so:so + 4] == b"pBAV"]
			bodies = [(so, ln) for s, so, ln in subs if b[so:so + 4] != b"pBAV"]
			for s, so in headers:
				want = vab_body_size(b, so)
				body = -1
				for k, (bo, ln) in enumerate(bodies):
					if ln == want:
						body = bo
						bodies.pop(k)
						break
				tally["wav"] += extract_vab(b, so, f"{base}_s{s:02d}", body)
		elif sig == b"DBI_":
			_dump_names(b[off:off + size], f"{base}.names.txt")
			tally["names"] += 1
		else:
			# Unknown sprite/anim bank: rip any embedded TIMs, else dump raw.
			emb = _scan_embedded_tims(b, off, size, base)
			if emb:
				tally["embedded_tim"] += emb
			else:
				open(f"{base}.{sig.hex()}.bin", "wb").write(b[off:off + size])
				tally["raw"] += 1
	for img, pal in palette_from:
		if max(img, pal) >= count:
			print(f"{path}: no entry {max(img, pal)}", file=sys.stderr)
			continue
		entry = lambda i: b[U32(b, 8 + 8 * i):U32(b, 8 + 8 * i) + U32(b, 8 + 8 * i + 4)]
		pals = tim_clut(entry(pal))
		imgs = decode_tim_with(entry(img), pals) if pals is not None else []
		for row, im in imgs:
			im.save(f"{dst}/{img:03d}_pal{pal:03d}_p{row:02d}.png")
		if not imgs:
			print(f"{path}: entry {img} with entry {pal}'s palette: nothing decoded", file=sys.stderr)
	return tally


def _scan_embedded_tims(b: bytes, off: int, size: int, base: str) -> int:
	"""Find 10 00 00 00 TIM headers inside an unknown blob and extract them."""
	n = 0
	end = off + size
	p = off
	while p < end - 8:
		if b[p:p + 4] == b"\x10\x00\x00\x00" and (U32(b, p + 4) & ~0xF) in (0, 8, 0xFFFFFFF0 & 8):
			imgs = decode_tim_all(b[p:end])
			if imgs and imgs[0][1].width and imgs[0][1].height:
				for clut_idx, img in imgs:
					img.save(f"{base}_emb{n:02d}_p{clut_idx:02d}.png")
				n += 1
		p += 4
	return n


def _dump_names(b: bytes, path: str) -> None:
	# DBI_ name table: NUL-terminated ASCII, 4-byte aligned, from 0x10.
	names = []
	p = 0x10
	while p < len(b):
		e = b.find(b"\x00", p)
		if e < 0:
			break
		s = b[p:e].decode("ascii", "replace")
		if s:
			names.append(s)
		p = (e + 4) & ~3
	open(path, "w").write("\n".join(names))


def main() -> int:
	ap = argparse.ArgumentParser()
	ap.add_argument("src", help="disc-dump dir or a single .DFS")
	ap.add_argument("-o", "--out", default=os.path.join(os.path.dirname(__file__), "..", "extracted"))
	ap.add_argument("--limit", type=int, default=0, help="process at most N DFS files")
	ap.add_argument("--palette-from", action="append", default=[], metavar="IMG=PAL",
		help="also write image entry IMG coloured by entry PAL's palette rows (repeatable)")
	args = ap.parse_args()
	try:
		palette_from = [tuple(int(x, 0) for x in pf.split("=")) for pf in args.palette_from]
	except ValueError:
		print("--palette-from takes IMG=PAL, two entry numbers", file=sys.stderr)
		return 2
	out = os.path.abspath(args.out)
	if "proprietary" not in out.split(os.sep):
		print("refusing: output must be under proprietary/", file=sys.stderr)
		return 2
	if os.path.isfile(args.src):
		files = [args.src]
	else:
		files = sorted(glob.glob(os.path.join(args.src, "**", "*.DFS"), recursive=True))
	if args.limit:
		files = files[: args.limit]
	total = {}
	for f in files:
		t = walk_dfs(f, out, palette_from)
		for k, v in t.items():
			total[k] = total.get(k, 0) + v
	print(f"{len(files)} DFS -> {out}")
	print("totals:", total)
	return 0


if __name__ == "__main__":
	sys.exit(main())
