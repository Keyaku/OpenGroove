#!/usr/bin/env python3
"""vram_to_png.py: the displayed 512 x 240 frame of a PS1 VRAM dump (1024 x 512, 16-bit 1:5:5:5 BGR) as a PNG.

    vram_to_png.py vram.bin ram.bin out.png    the display buffer chosen by the frame index 0x80067500 in the RAM dump
    vram_to_png.py vram.bin Y out.png          the buffer at y = Y (0 or 256)

The game draws into one buffer while the other is shown; the shown one is the buffer the frame index does NOT draw to
(.claude/docs/decomp/b_8001be08.md "Frame index 0x80067500"). Pure standard library (zlib PNG writer)."""
import struct
import sys
import zlib


def png(path, w, h, rows):
	raw = b''.join(b'\0' + r for r in rows)
	def chunk(t, d):
		return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
	with open(path, 'wb') as f:
		f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
			+ chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def main():
	if len(sys.argv) != 4:
		sys.exit(__doc__)
	vram = open(sys.argv[1], 'rb').read()
	if len(vram) < 1024 * 512 * 2:
		sys.exit('short VRAM dump')
	try:
		y0 = int(sys.argv[2])
	except ValueError:
		ram = open(sys.argv[2], 'rb').read()
		index = struct.unpack_from('<I', ram, 0x67500)[0]
		y0 = 256 if index == 0 else 0   # the buffer being shown: the other one
	rows = []
	for y in range(240):
		r = bytearray()
		for x in range(512):
			c = struct.unpack_from('<H', vram, ((y0 + y) * 1024 + x) * 2)[0]
			r += bytes(((c & 31) << 3 | (c & 31) >> 2, ((c >> 5) & 31) << 3 | ((c >> 5) & 31) >> 2, ((c >> 10) & 31) << 3 | ((c >> 10) & 31) >> 2))
		rows.append(bytes(r))
	png(sys.argv[3], 512, 240, rows)


if __name__ == '__main__':
	main()
