#!/usr/bin/env python3
# usage (from the repo root): tools/overlay/fe_compare.py GPUDUMP FRAME ENGINE_POLYDUMP [--dy N] [--all]
#
# A front-end screen of the real game against the engine's: the real frame's textured rectangles (sprites, and quads whose
# corners make an axis-aligned rectangle) from a pcsx-redux GPU dump (tools/overlay/ot_packets.py --gpudump), the engine's
# from a BUST_POLY_DUMP of the same screen (its 512-wide console coordinates; a wider frame's left margin taken off). Each
# real rectangle is matched to an engine one of the same size within 2 px of its corner after shifting it by --dy (the
# engine draws 240-line art at the 256-line frame's +8: the default); prints the matched count and the unmatched on
# both sides, by position. Flat fills and lines are left out (the noise and the panels' fills are listed with --all).
import subprocess, sys

def real_rects(dump, frame):
	out = subprocess.run([sys.executable, 'tools/overlay/ot_packets.py', '--gpudump', dump, str(frame)], capture_output=True, text=True).stdout
	rects = []
	for line in out.splitlines():
		t = line.split()
		if len(t) > 1 and t[1] == 'S':   # 00000000 S x y w h uv u v clut cx cy rgb ...
			x, y, w, h = map(int, t[2:6]); u, v = int(t[7]), int(t[8])
			rects.append(dict(x=x, y=y, w=w, h=h, u=u, v=v, src=line.strip()[9:80]))
		elif len(t) > 1 and t[1] in ('FT4', 'GT4'):
			try:
				xy = eval(line[line.index('xy') + 3:line.index('] uv') + 1])
				uv = eval(line[line.index('uv') + 3:line.index('] clut') + 1])
			except ValueError:
				continue
			xs = sorted(set(p[0] for p in xy)); ys = sorted(set(p[1] for p in xy))
			if len(xs) == 2 and len(ys) == 2:
				rects.append(dict(x=xs[0], y=ys[0], w=xs[1] - xs[0], h=ys[1] - ys[0], u=min(p[0] for p in uv), v=min(p[1] for p in uv), src=line.strip()[9:80]))
	return rects

def engine_rects(path):
	rects = []
	for line in open(path):
		t = line.split()
		if not t or t[0] != 'P': continue
		n = int(t[4])
		if n != 4: continue
		pts = [(float(t[5 + i * 5]), float(t[6 + i * 5])) for i in range(n)]
		uv = [(float(t[7 + i * 5]), float(t[8 + i * 5])) for i in range(n)]
		xs = sorted(set(round(p[0], 1) for p in pts)); ys = sorted(set(round(p[1], 1) for p in pts))
		if len(xs) != 2 or len(ys) != 2: continue
		rects.append(dict(x=xs[0], y=ys[0], w=xs[1] - xs[0], h=ys[1] - ys[0], u=min(p[0] for p in uv), v=min(p[1] for p in uv), tex=int(t[1]), src=' '.join(t[1:4])))
	return rects

def main(argv):
	dump, frame, eng = argv[1], int(argv[2]), argv[3]
	dy = int(argv[argv.index('--dy') + 1]) if '--dy' in argv else 8
	show_all = '--all' in argv
	R, E = real_rects(dump, frame), engine_rects(eng)
	# the engine's frame may be wider than 512: its left margin is the centred 512's offset
	ox = 0
	if E:
		import collections
		best = (0, 0)
		for cand in (0, 85.5, 85, 86, 171, 199, 228):
			n = sum(1 for r in R for e in E if abs(e['x'] - cand - r['x']) <= 2 and abs(e['y'] - (r['y'] + dy)) <= 2 and abs(e['w'] - r['w']) <= 2 and abs(e['h'] - r['h']) <= 2)
			if n > best[0]: best = (n, cand)
		ox = best[1]
	used = set(); unmatched = []
	for r in R:
		hit = None
		for k, e in enumerate(E):
			if k in used: continue
			if abs(e['x'] - ox - r['x']) <= 2 and abs(e['y'] - (r['y'] + dy)) <= 2 and abs(e['w'] - r['w']) <= 2 and abs(e['h'] - r['h']) <= 2:
				hit = k; break
		if hit is None: unmatched.append(r)
		else: used.add(hit)
	print('real rectangles %d, engine %d, matched %d (engine x offset %s, dy %d)' % (len(R), len(E), len(used), ox, dy))
	print('-- real, not in the engine:')
	for r in sorted(unmatched, key=lambda r: (r['y'], r['x'])):
		if show_all or r['w'] < 400: print('  (%d, %d) %d x %d uv (%d, %d)   %s' % (r['x'], r['y'], r['w'], r['h'], r['u'], r['v'], r['src']))
	print('-- engine, not in the real frame (y less dy):')
	for k, e in sorted(enumerate(E), key=lambda ke: (ke[1]['y'], ke[1]['x'])):
		if k in used: continue
		if show_all or e['w'] < 400: print('  (%.1f, %.1f) %.1f x %.1f uv (%.0f, %.0f)   tex %s' % (e['x'] - ox, e['y'] - dy, e['w'], e['h'], e['u'], e['v'], e['src']))
	return 0

if __name__ == '__main__':
	raise SystemExit(main(sys.argv))
