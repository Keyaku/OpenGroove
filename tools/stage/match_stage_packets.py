#!/usr/bin/env python3
"""Match the engine's stage polygons against the real game's GPU packets, by screen position.

usage: match_stage_packets.py RAM.bin POLYS.txt STAGE_REF.txt

RAM.bin     a 2 MB RAM dump of a battle (pcsx-redux, tools/trace/battle_vram_probe.lua; the frozen battle RAM)
POLYS.txt   the engine's polygons of the same view: BUST_POLY_DUMP=POLYS.txt bust_a_groove --battle ... --cam ... --shot X.png --shot-frame N
STAGE_REF.txt  tools/ref/mesh_ref.py's stage dump (for the slot of each face)

The real packets are read from the stage nodes' packet pools (with OT=<ordering table address> only those linked into that
ordering table, i.e. drawn that frame) (node + 0xf8 of the stage context's node array, *0x80097a2c + 0xc). For each
textured real packet the engine polygon with the same screen corners is found and, per corner, its uv and colour compared: the
`shift` column is the corner rotation that makes the engine's uvs match (0 = right). Prints numbers only.
"""
import struct, sys
from collections import Counter
ram, dump = sys.argv[1], sys.argv[2]
r = open(ram,'rb').read()
u32 = lambda a: struct.unpack_from('<I', r, a & 0x1fffff)[0]
ctx = u32(0x80097a2c); nodes = u32(ctx + 0xc)
pools = sorted(u32(nodes + n * 0x100 + 0xf8) for n in range(29) if 0x80000000 <= u32(nodes + n * 0x100 + 0xf8) < 0x80200000)
def s16(x): return x - 0x10000 if x & 0x8000 else x
import os
real = []
seen = set()
inot = None
if os.environ.get('OT'):
	# only the packets linked into the frame's ordering table (OT=0x8006b528 or 0x80071528, 0x1000 entries): a pool keeps
	# the last values of its culled faces, so pool entries are not all drawn
	inot = set(); a = int(os.environ['OT'], 16) + 4 * 0xfff
	while len(inot) < 200000:
		w = u32(a); nxt = w & 0xffffff
		if w >> 24: inot.add(a)
		if nxt in (0, 0xffffff) or (0x80000000 | nxt) in inot: break
		a = 0x80000000 | nxt
for pool in pools:
	a = pool; k = 0
	while k < 800:
		if a in seen: break
		seen.add(a)
		tag = u32(a); ln = tag >> 24
		if ln == 0 or ln > 16: break
		code = r[(a + 7) & 0x1fffff]
		if code & 0xe4 == 0x24 and (inot is None or a in inot):
			w = [u32(a + 4 + 4 * i) for i in range(ln)]
			gour = code & 0x10; q = 4 if code & 8 else 3; st = 3 if gour else 2
			if ln == (1 + q * st if not gour else q * 3):
				xy = [(s16(w[1 + st * i] & 0xffff), s16(w[1 + st * i] >> 16)) for i in range(q)]
				uv = [(w[2 + st * i] & 0xff, (w[2 + st * i] >> 8) & 0xff) for i in range(q)]
				clut = w[2] >> 16; tp = w[2 + st] >> 16
				rgb = [w[st * i] & 0xffffff if gour else w[0] & 0xffffff for i in range(q)]
				real.append((xy, uv, clut, tp, code, rgb))
		a += 4 * (ln + 1); k += 1
tex2tim = {}
eng = []
for line in open(dump):
	p = line.split()
	if p[0] == 'T': tex2tim[int(p[2])] = int(p[1]); continue
	tex, row, bl, nv = int(p[1]), int(p[2]), int(p[3]), int(p[4])
	q = p[5:5 + 5 * nv]
	eng.append(([(float(q[5*i]), float(q[5*i+1])) for i in range(nv)], [(float(q[5*i+2]), float(q[5*i+3])) for i in range(nv)], tex2tim.get(tex, 'x%d' % tex), row, bl, [int(q[5*i+4], 16) for i in range(nv)]))
print('real stage packets', len(real), 'engine polys', len(eng))
# index engine by rounded centroid
from collections import defaultdict
idx = defaultdict(list)
for e in eng:
	cx = sum(x for x, y in e[0]) / len(e[0]); cy = sum(y for x, y in e[0]) / len(e[0])
	idx[(round(cx / 4), round(cy / 4))].append(e)
res = Counter(); bad = []; nm = Counter(); nmx = []
for xy, uv, clut, tp, code, rgb in real:
	if not all(-50 < x < 560 and -50 < y < 290 for x, y in xy) or len(set(xy)) < 3: continue
	cx = sum(x for x, y in xy) / len(xy); cy = sum(y for x, y in xy) / len(xy)
	best = None; bd = 1e9
	for dx in (-1, 0, 1):
		for dy in (-1, 0, 1):
			for e in idx.get((round(cx / 4) + dx, round(cy / 4) + dy), []):
				if len(e[0]) != len(xy): continue
				d = max(min(abs(ex - x) + abs(ey - y) for ex, ey in e[0]) for x, y in xy)
				if d < bd: bd, best = d, e
	if best is None or bd > 3:
		res['no match'] += 1; nm[(hex(code), (clut & 0x3f) * 16, clut >> 6, (tp & 15) * 64, rgb[0])] += 1
		if len(nmx) < 6 and clut >> 6 == 38: nmx.append((xy, uv))
		continue
	# uv compare per corresponding vertex (nearest screen vertex)
	ok = True
	for (x, y), (u, v) in zip(xy, uv):
		j = min(range(len(best[0])), key=lambda j: abs(best[0][j][0] - x) + abs(best[0][j][1] - y))
		eu, ev = best[1][j]
		tpx = (tp & 15) * 64
		if abs((eu % 256) - u) > 1 or abs(ev - v) > 1: ok = False
	key = 'uv ok' if ok else 'uv BAD'
	res[key] += 1
	if not ok and len(bad) < 12: bad.append((xy, uv, hex(clut), (clut & 0x3f) * 16, clut >> 6, (tp & 15) * 64, '| eng', [(round(a), round(b)) for a, b in best[0]], best[1], 'tim', best[2], 'row', best[3]))
print(res)
for k, c in nm.most_common(12): print('  nomatch', k, c)
for x in nmx: print('  ', x)
for b in bad: print(b)

# rotation tally: for each matched quad, which shift r makes engine uv[(k+r)%n] match the real uv of engine vertex k
refslot = {}
T = {}
for line in open(sys.argv[3]):
	p = line.split()
	if p[0] == 'T': T[int(p[1])] = (int(p[3]), int(p[4]))
	if p[0] == 'F' and int(p[6]) >= 0:
		nv = int(p[5]); uvs = list(map(int, p[-8:]))[:2 * nv]; u0, v0 = T[int(p[6])]
		refslot[tuple(sorted(((uvs[2*i] + u0) & 255, (uvs[2*i+1] + v0) & 255) for i in range(nv)))] = p[2]
rot = Counter()
for xy, uv, clut, tp, code, rgb in real:
	if not all(-50 < x < 560 and -50 < y < 290 for x, y in xy) or len(set(xy)) < 3: continue
	cx = sum(x for x, y in xy) / len(xy); cy = sum(y for x, y in xy) / len(xy)
	best = None; bd = 1e9
	for dx in (-1, 0, 1):
		for dy in (-1, 0, 1):
			for e in idx.get((round(cx / 4) + dx, round(cy / 4) + dy), []):
				if len(e[0]) != len(xy): continue
				d = max(min(abs(ex - x) + abs(ey - y) for ex, ey in e[0]) for x, y in xy)
				if d < bd: bd, best = d, e
	if best is None or bd > 3: continue
	n = len(xy)
	want = []
	for (ex, ey) in best[0]:
		i = min(range(n), key=lambda i: abs(xy[i][0] - ex) + abs(xy[i][1] - ey)); want.append(uv[i])
	tim = best[2]; u0 = 0
	shifts = [r for r in range(n) if all(abs(best[1][(k + r) % n][0] - want[k][0]) <= 1 and abs(best[1][(k + r) % n][1] - want[k][1]) <= 1 for k in range(n))]
	shifts_rev = [r for r in range(n) if all(abs(best[1][(r - k) % n][0] - want[k][0]) <= 1 and abs(best[1][(r - k) % n][1] - want[k][1]) <= 1 for k in range(n))]
	slot = refslot.get(tuple(sorted(uv)), '?')
	wantc = []
	for (ex, ey) in best[0]:
		i = min(range(n), key=lambda i: abs(xy[i][0] - ex) + abs(xy[i][1] - ey)); wantc.append(rgb[i])
	# colour: the shift minimising the summed channel difference (lighting may scale it)
	def cd(a, b): return sum(abs(((a >> s) & 255) - ((b >> s) & 255)) for s in (0, 8, 16))
	ec = best[5]  # engine rgb as r g b hex (r high): real word is b g r (r low)
	ec = [((c >> 16) & 255) | (c & 0xff00) | ((c & 255) << 16) for c in ec]
	errs = [sum(cd(ec[(k + r) % n], wantc[k]) for k in range(n)) for r in range(n)]
	cs = min(range(n), key=lambda r: errs[r]) if len(set(wantc)) > 1 else '-'
	rot[(n, slot, 'shift', tuple(shifts), 'colshift', cs)] += 1
for k, c in sorted(rot.items(), key=lambda x: -x[1]): print(k, c)
