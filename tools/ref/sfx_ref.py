#!/usr/bin/env python3
"""Reference dump of the SEDT sound banks, from the project's own extractor.

Imports tools/formats/dfs_unpack.py and runs its VAB path (the SEDT sub pairing of
walk_dfs, then extract_vab) with the WAV writer captured, so what is dumped is exactly
what the extractor would write: frame count, sample rate (tone-table fix), PCM.
Output goes to proprietary/re/ref/sfx/<name>.txt (+ <name>.pcm, the concatenated
little-endian s16 of every sound in order). Asset-derived: never commit.

Line format: `<archive> <entry> <header-sub> v<NN> <frames> <rate> <loop> <fnv1a64> <first16> <last16>`
`loop` is not an extractor concept (the WAVs carry none); it is derived here from the
VAG block flags (bit 2 sets the loop start, flag 3 repeats), -1 = plays once.
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "formats"))
import dfs_unpack as du  # noqa: E402

# The asset tree lives in the main checkout (git-ignored); override with --disc / --out.
PROP = os.environ.get("BAG_PROPRIETARY", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "proprietary"))


def fnv1a64(b: bytes) -> int:
	h = 0xcbf29ce484222325
	for c in b:
		h = ((h ^ c) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
	return h


def loop_of(data: bytes) -> int:
	"""Loop start (sample index) from the block flags, as the SPU reads them; -1 if none."""
	start, repeat, n = -1, False, 0
	for p in range(0, len(data) - 15, 16):
		flag = data[p + 1]
		if flag == 7:
			break
		if flag & 4:
			start = n
		if flag == 3:
			repeat = True
		n += 28
	return (start if start >= 0 else 0) if repeat else -1


def dump_entry(b: bytes, off: int, size: int):
	"""Yield (header_sub, vag, pcm, rate, loop) for one SEDT entry, in extractor order."""
	scount = du.U32(b, off + 4)
	subs = []
	for s in range(scount):
		so = off + du.U32(b, off + 8 + 4 * s)
		se = off + (du.U32(b, off + 8 + 4 * (s + 1)) if s + 1 < scount else size)
		subs.append((s, so, se - so))
	headers = [(s, so) for s, so, ln in subs if b[so:so + 4] == b"pBAV"]
	bodies = [(so, ln) for s, so, ln in subs if b[so:so + 4] != b"pBAV"]
	for s, so in headers:
		want = du.vab_body_size(b, so)
		body = -1
		for k, (bo, ln) in enumerate(bodies):
			if ln == want:
				body = bo
				bodies.pop(k)
				break
		captured = []
		orig = du._write_wav
		du._write_wav = lambda path, pcm, rate=22050: captured.append((path, pcm, rate))
		try:
			du.extract_vab(b, so, "x", body)
		finally:
			du._write_wav = orig
		# the raw VAG bytes again, only for the loop flags
		nprog = du.U16(b, so + 0x12)
		vagtab = so + 32 + 128 * 16 + 16 * 32 * nprog
		sizes = [du.U16(b, vagtab + 2 * i) * 8 for i in range(256)]
		pos = body if body >= 0 else vagtab + 512
		raw = {}
		for i in range(1, du.U16(b, so + 0x16) + 1):
			sz = sizes[i]
			if sz <= 0 or pos + sz > len(b):
				break
			raw[i] = b[pos:pos + sz]
			pos += sz
		for path, pcm, rate in captured:
			vag = int(path.rsplit("_v", 1)[1].split(".")[0])
			yield s, vag, pcm, rate, loop_of(raw[vag])


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("name")
	ap.add_argument("dfs", nargs="+", help="DFS paths relative to the disc dir")
	ap.add_argument("--disc", default=os.path.join(PROP, "disc"))
	ap.add_argument("--out", default=os.path.join(PROP, "re", "ref", "sfx"))
	a = ap.parse_args()
	os.makedirs(a.out, exist_ok=True)
	lines, blob = [], bytearray()
	for rel in a.dfs:
		b = open(os.path.join(a.disc, rel), "rb").read()
		for i in range(du.U32(b, 4)):
			off, size = du.U32(b, 8 + 8 * i), du.U32(b, 12 + 8 * i)
			if b[off:off + 4] != b"SEDT":
				continue
			for s, vag, pcm, rate, loop in dump_entry(b, off, size):
				raw = pcm.astype("<i2").tobytes()
				blob += raw
				f = lambda xs: ",".join(str(int(x)) for x in xs)
				lines.append(f"{rel} {i} {s} v{vag:02d} {len(pcm)} {rate} {loop} {fnv1a64(raw):016x} {f(pcm[:16])} {f(pcm[-16:])}")
	open(os.path.join(a.out, a.name + ".txt"), "w").write("\n".join(lines) + "\n")
	open(os.path.join(a.out, a.name + ".pcm"), "wb").write(bytes(blob))
	print(len(lines), "sounds ->", a.out)


if __name__ == "__main__":
	main()
