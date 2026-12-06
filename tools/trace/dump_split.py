#!/usr/bin/env python3
"""dump_split.py: cut a battle_dump.lua capture into another region list's layout.

A capture is dump.bin (per battle frame: a 16-byte header, then the regions of dump.txt in order) and dump.txt. Every
wanted region must lie inside one captured region of the same base (abs, p1, p2, q1, q2, stage, smat, sscl), repeats
included; the output holds the same header and the wanted regions, so a replay test written for that BD_REGIONS reads it.

	dump_split.py DIR "REGIONS" OUT.bin        (REGIONS as BD_REGIONS: "0x801e0210:0x70,p2+36f4:c,...")
	dump_split.py DIR --scan                   (per frame: both dancers' clip +0x43f0 and fx kind +0x4730 changes)
"""
import re
import struct
import sys


def parse(spec):
	out = []
	for s in spec.split(','):
		m = re.match(r'^(.*?)@([0-9a-fA-F]+)\*(\d+)$', s)
		body, stride, count = (m.group(1), int(m.group(2), 16), int(m.group(3))) if m else (s, 0, 1)
		m = re.match(r'^([a-z]+\d?)\+([0-9a-fA-F]+):([0-9a-fA-F]+)$', body)
		if m:
			base, off, ln = m.group(1), int(m.group(2), 16), int(m.group(3), 16)
		else:
			m = re.match(r'^0x([0-9a-fA-F]+):0x([0-9a-fA-F]+)$', body)
			base, off, ln = 'abs', int(m.group(1), 16), int(m.group(2), 16)
		out.append((base, off, ln, stride, count))
	return out


def layout(dirname):
	regs = parse(','.join(l.strip() for l in open(dirname + '/dump.txt') if l.strip()))
	pieces, pos = [], 16
	for base, off, ln, stride, count in regs:
		for k in range(count):
			pieces.append((base, off + k * stride, ln, pos))
			pos += ln
	return pieces, pos


def locate(pieces, base, addr, ln):
	for b, off, plen, pos in pieces:
		if b == base and off <= addr and addr + ln <= off + plen:
			return pos + addr - off
	sys.exit('not captured: %s+%x:%x' % (base, addr, ln))


def main():
	d = sys.argv[1]
	pieces, blk = layout(d)
	data = open(d + '/dump.bin', 'rb').read()
	n = len(data) // blk
	if sys.argv[2] == '--scan':
		clip = [locate(pieces, p, 0x43f0, 4) for p in ('p1', 'p2')]
		kind = [locate(pieces, p, 0x4730, 4) for p in ('p1', 'p2')]
		last = None
		for i in range(n):
			b = data[i * blk:(i + 1) * blk]
			v = tuple(struct.unpack_from('<i', b, o)[0] for o in clip + kind)
			if v != last:
				print(struct.unpack_from('<I', b, 0)[0], 'clips %d %d fx %d %d' % v)
				last = v
		return
	want = []
	for base, off, ln, stride, count in parse(sys.argv[2]):
		for k in range(count):
			want.append((locate(pieces, base, off + k * stride, ln), ln))
	with open(sys.argv[3], 'wb') as f:
		for i in range(n):
			b = data[i * blk:(i + 1) * blk]
			f.write(b[:16])
			for pos, ln in want:
				f.write(b[pos:pos + ln])
	print('%d frames' % n)


main()
