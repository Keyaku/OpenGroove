#!/usr/bin/env python3
"""Extract the code payload of a BIN1/*.DBI mode overlay (the format overlay_install 0x8001e768 reads).

usage: dbi_overlay.py FILE.DBI out.bin

Header (little-endian u32): +0 "DBI_", +4 copy size (payload bytes), +8 zero size (bytes cleared after the
payload), +0xc payload.  The loader (mode 31, 0x80030b84) installs the payload at 0x8009cca8.
Writes only to the path the caller names (use proprietary/re/overlays/, git-ignored); never commit it.
"""
import struct
import sys

LOAD = 0x8009cca8


def main():
	d = open(sys.argv[1], 'rb').read()
	if d[:4] != b'DBI_':
		sys.exit('not a DBI_ file')
	copy, zero = struct.unpack_from('<II', d, 4)
	body = d[0xc:0xc + copy]
	open(sys.argv[2], 'wb').write(body)
	print('copy %#x zero %#x load %#x end %#x bss_end %#x' % (copy, zero, LOAD, LOAD + copy, LOAD + copy + zero))


main()
