#!/usr/bin/env python3
"""Walk a frame's ordering table in a RAM dump of the real game and print its GPU packets in draw order: what the
original drew, exactly (tools/trace/fe_probe.lua writes the dumps and logs the pending-OT words each frame).

usage: ot_packets.py RAM.bin START [--json OUT]      (START: the OT's first tag address, the logged pending-OT word)
       ot_packets.py --gpudump FILE [FRAME]          (a pcsx-redux GPU dump, fe_probe.lua PROBE_GPU: every GP0 command of
                                                     vsync FRAME, default the first whole frame (1); the text pass included)

Each packet: its address, then
  S x y w h uv u v clut cx cy rgb r g b [semi] [raw]       sprites (0x64..0x7f; 8/16 fixed sizes as w h)
  FT4 / GT4 / FT3 / GT3 xy.. uv.. clut tpage rgb           textured polygons
  F4 / G4 / F3 / G3 xy.. rgb                               flat polygons
  TILE x y w h rgb, LINE x0 y0 x1 y1 rgb
  TPAGE x y abr tp dither (0xe1), AREA / OFFS / MASK (0xe3..0xe6), FILL (0x02)
A sprite's texture page is the last TPAGE before it (the draw mode), shown with each sprite as tp=(x, y, depth, abr).
"""
import json
import struct
import sys


def s16(v):
	return v - 0x10000 if v >= 0x8000 else v


def gpudump(argv):
	"""The GP0 commands of one frame of a PSXGPUDUMP file (packets {type << 24 | len, words}; type 2 a vsync)."""
	b = open(argv[2], 'rb').read()
	want = int(argv[3]) if len(argv) > 3 else 1
	o, frame, words = 16, 0, []
	while o + 4 <= len(b):
		h = struct.unpack_from('<I', b, o)[0]
		t, n = h >> 24, h & 0xffffff
		o += 4
		if t == 0 and frame == want:
			words.extend(struct.unpack_from('<%dI' % n, b, o))
		elif t == 2:
			frame += 1
			if frame > want: break
		o += 4 * n
	tpage = (0, 0, 0, 0)
	for p in decode(0, words):
		if p['k'] == 'TPAGE': tpage = (p['x'], p['y'], p['tp'], p['abr'])
		elif p['k'] == 'S': p['tpage'] = tpage
		print(fmt(p))
	return 0


def main(argv):
	if argv[1] == '--gpudump':
		return gpudump(argv)
	ram = open(argv[1], 'rb').read()
	start = int(argv[2], 16)
	jout = argv[argv.index('--json') + 1] if '--json' in argv else None

	def w(a):
		o = a & 0x1fffff
		return struct.unpack_from('<I', ram, o)[0]

	tpage = (0, 0, 0, 0)   # the draw mode's page: x, y, depth, abr
	a = start
	seen = 0
	out = []
	while True:
		tag = w(a)
		n = tag >> 24
		if n:
			words = [w(a + 4 + 4 * i) for i in range(n)]
			for p in decode(a, words):
				if p['k'] == 'TPAGE':
					tpage = (p['x'], p['y'], p['tp'], p['abr'])
				elif p['k'] == 'S':
					p['tpage'] = tpage
				out.append(p)
		nxt = tag & 0xffffff
		seen += 1
		if nxt == 0xffffff or seen > 200000:
			break
		a = 0x80000000 | nxt
	for p in out:
		print(fmt(p))
	if jout:
		json.dump(out, open(jout, 'w'))
	return 0


def decode(addr, words):
	res = []
	i = 0
	while i < len(words):
		c = words[i] >> 24
		rgb = (words[i] & 0xff, (words[i] >> 8) & 0xff, (words[i] >> 16) & 0xff)
		semi = bool(c & 2)
		raw = bool(c & 1)
		base = {'addr': addr, 'rgb': rgb, 'semi': semi, 'raw': raw}
		if 0x60 <= c <= 0x7f:
			size = (c >> 3) & 3
			xy = words[i + 1]
			x, y = s16(xy & 0xffff), s16(xy >> 16)
			if c & 4:
				uvc = words[i + 2]
				u, v, clut = uvc & 0xff, (uvc >> 8) & 0xff, uvc >> 16
				if size == 0:
					wh = words[i + 3]
					ww, hh = wh & 0xffff, wh >> 16
					i += 4
				else:
					ww = hh = {1: 1, 2: 8, 3: 16}[size]
					i += 3
				res.append(dict(base, k='S', x=x, y=y, w=ww, h=hh, u=u, v=v, cx=(clut & 63) * 16, cy=clut >> 6))
			else:
				if size == 0:
					wh = words[i + 2]
					ww, hh = wh & 0xffff, wh >> 16
					i += 3
				else:
					ww = hh = {1: 1, 2: 8, 3: 16}[size]
					i += 2
				res.append(dict(base, k='TILE', x=x, y=y, w=ww, h=hh))
		elif 0x20 <= c <= 0x3f:
			gour = bool(c & 0x10)
			quad = bool(c & 8)
			tex = bool(c & 4)
			nv = 4 if quad else 3
			j = i + 1
			xy, uv, cols = [], [], [rgb]
			clut = tpw = 0
			for vtx in range(nv):
				if gour and vtx:
					col = words[j]; j += 1
					cols.append((col & 0xff, (col >> 8) & 0xff, (col >> 16) & 0xff))
				p = words[j]; j += 1
				xy.append((s16(p & 0xffff), s16(p >> 16)))
				if tex:
					t = words[j]; j += 1
					uv.append((t & 0xff, (t >> 8) & 0xff))
					if vtx == 0: clut = t >> 16
					if vtx == 1: tpw = t >> 16
			i = j
			k = ('G' if gour else 'F') + ('T' if tex else '') + ('4' if quad else '3')
			d = dict(base, k=k, xy=xy, cols=cols)
			if tex:
				d.update(uv=uv, cx=(clut & 63) * 16, cy=clut >> 6, tpx=(tpw & 15) * 64, tpy=((tpw >> 4) & 1) * 256,
					abr=(tpw >> 5) & 3, tp=(tpw >> 7) & 3)
			res.append(d)
		elif 0x40 <= c <= 0x5f:
			if c & 8:   # polyline: until the 0x5xxx5xxx terminator
				j = i + 1
				pts = []
				while j < len(words) and (words[j] & 0xf000f000) != 0x50005000:
					if c & 0x10 and pts: j += 1
					p = words[j]; pts.append((s16(p & 0xffff), s16(p >> 16))); j += 1
				res.append(dict(base, k='PLINE', pts=pts))
				i = j + 1
			else:
				g = bool(c & 0x10)
				p0 = words[i + 1]
				p1 = words[i + 3] if g else words[i + 2]
				res.append(dict(base, k='LINE', x0=s16(p0 & 0xffff), y0=s16(p0 >> 16), x1=s16(p1 & 0xffff), y1=s16(p1 >> 16)))
				i += 4 if g else 3
		elif c == 0xe1:
			v = words[i]
			res.append(dict(addr=addr, k='TPAGE', x=(v & 15) * 64, y=((v >> 4) & 1) * 256, abr=(v >> 5) & 3, tp=(v >> 7) & 3,
				dither=(v >> 9) & 1))
			i += 1
		elif c == 0xe2:
			res.append(dict(addr=addr, k='TWIN', v=words[i] & 0xffffff)); i += 1
		elif c in (0xe3, 0xe4):
			v = words[i]
			res.append(dict(addr=addr, k='AREA0' if c == 0xe3 else 'AREA1', x=v & 0x3ff, y=(v >> 10) & 0x3ff)); i += 1
		elif c == 0xe5:
			v = words[i]
			x = v & 0x7ff; y = (v >> 11) & 0x7ff
			res.append(dict(addr=addr, k='OFFS', x=x - 0x800 if x & 0x400 else x, y=y - 0x800 if y & 0x400 else y)); i += 1
		elif c == 0xe6:
			res.append(dict(addr=addr, k='MASK', v=words[i] & 3)); i += 1
		elif c == 0x02:
			xy = words[i + 1]; wh = words[i + 2]
			res.append(dict(base, k='FILL', x=xy & 0xffff, y=xy >> 16, w=wh & 0xffff, h=wh >> 16)); i += 3
		elif c == 0x80:
			res.append(dict(addr=addr, k='VCOPY', w=words[i + 1:i + 4])); i += 4
		elif c == 0xa0:   # CPU -> VRAM: the data follows
			xy, wh = words[i + 1], words[i + 2]
			w_, h_ = wh & 0xffff, wh >> 16
			res.append(dict(addr=addr, k='UPLOAD', x=xy & 0xffff, y=xy >> 16, w=w_, h=h_))
			i += 3 + (w_ * h_ + 1) // 2
		elif c == 0xc0:
			i += 3
		elif c in (0x01, 0x1f):
			i += 1
		elif c == 0:
			i += 1
		else:
			res.append(dict(addr=addr, k='?%02x' % c, n=len(words) - i)); break
	return res


def fmt(p):
	k = p['k']
	a = '%08x ' % p['addr']
	flags = (' semi' if p.get('semi') else '') + (' raw' if p.get('raw') else '')
	if k == 'S':
		return a + 'S %d %d %d %d uv %d %d clut %d %d rgb %d %d %d tp=%s%s' % (p['x'], p['y'], p['w'], p['h'], p['u'], p['v'], p['cx'],
			p['cy'], *p['rgb'], p['tpage'], flags)
	if k == 'TILE':
		return a + 'TILE %d %d %d %d rgb %d %d %d%s' % (p['x'], p['y'], p['w'], p['h'], *p['rgb'], flags)
	if k in ('FT4', 'GT4', 'FT3', 'GT3'):
		return a + '%s xy %s uv %s clut %d %d tp (%d %d %d %d) rgb %s%s' % (k, p['xy'], p['uv'], p['cx'], p['cy'], p['tpx'], p['tpy'],
			p['tp'], p['abr'], p['cols'], flags)
	if k in ('F4', 'G4', 'F3', 'G3'):
		return a + '%s xy %s rgb %s%s' % (k, p['xy'], p['cols'], flags)
	if k == 'LINE':
		return a + 'LINE %d %d %d %d rgb %d %d %d%s' % (p['x0'], p['y0'], p['x1'], p['y1'], *p['rgb'], flags)
	if k == 'TPAGE':
		return a + 'TPAGE x %d y %d tp %d abr %d dither %d' % (p['x'], p['y'], p['tp'], p['abr'], p['dither'])
	return a + ' '.join('%s=%s' % (kk, vv) for kk, vv in p.items() if kk != 'addr')


if __name__ == '__main__':
	raise SystemExit(main(sys.argv))
