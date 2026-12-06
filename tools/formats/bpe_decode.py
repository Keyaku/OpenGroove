#!/usr/bin/env python3
"""Decode the disc's BPE_ files (stock Philip Gage byte-pair encoding).

BPE_ layout:  "BPE_" + u32(BE total_file_size) + Gage stream @ 0x08.
Decompresses to a normal DFS_ archive (e.g. ENDING.BPE -> DFS_ of 18 TIMs).

Emits asset content: write only into the git-ignored proprietary/.
Usage: bpe_decode.py FILE.BPE [out.dfs]
"""
import sys
import struct


def gage_expand(buf, pos=8):
	out = bytearray()
	n = len(buf)

	def g():
		nonlocal pos
		v = buf[pos] if pos < n else -1
		pos += 1
		return v

	while pos < n:
		count = g()
		if count < 0:
			break
		left = list(range(256))
		right = [0] * 256
		c = 0
		while True:
			if count > 127:
				c += count - 127
				count = 0
			if c >= 256:
				break
			i = 0
			while i <= count and c < 256:
				left[c] = g()
				if c != left[c]:
					right[c] = g()
				c += 1
				i += 1
			if c >= 256:
				break
			count = g()
		size = 256 * g()
		size += g()
		st = []
		while True:
			if st:
				ch = st.pop()
			else:
				if size <= 0:
					break
				size -= 1
				ch = g()
			if ch < 0:
				break
			if ch == left[ch]:
				out.append(ch & 0xFF)
			else:
				st.append(right[ch])
				st.append(left[ch])
	return bytes(out)


def main(argv):
	if len(argv) < 2:
		print(__doc__)
		return 1
	data = open(argv[1], "rb").read()
	if data[:4] != b"BPE_":
		print("not a BPE_ file:", data[:4])
		return 1
	total = struct.unpack(">I", data[4:8])[0]
	out = gage_expand(data, 8)
	print(f"hdr total={total} file={len(data)} -> {len(out)} bytes, magic={out[:4]!r}")
	dst = argv[2] if len(argv) > 2 else argv[1] + ".dfs"
	open(dst, "wb").write(out)
	print("wrote", dst)
	return 0


if __name__ == "__main__":
	raise SystemExit(main(sys.argv))
