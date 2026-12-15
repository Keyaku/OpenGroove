#!/usr/bin/env python3
# usage (from the repo root): tools/stage/ot_order_check.py RAM POLYDUMP [lifo]: the stage's drawing order, the real
# ordering table (walked from the pending-OT words 0x80067508, a packet bucket the tag index) against the engine sort (a
# BUST_POLY_DUMP of the same camera: --cam from the RAM eye and target, --preset original); the stage's faces and its
# scripts' sprites matched by their corners, in the one of the two tables that matches more (a dump at a vsync holds the
# frame shown and the frame being built, the camera in RAM the latter's); prints how many overlapping pairs are drawn in
# the other order, and the sprites' slots against the faces' (.claude/docs/Rendering.md "The OT bucket and its ties")
import struct, sys, json
sys.path.insert(0, 'tools/overlay'); import ot_packets as O
ram = open(sys.argv[1], 'rb').read()
u32 = lambda a: struct.unpack_from('<I', ram, a & 0x1fffff)[0]
tables = []
for k in range(2):
    start = u32(0x80067508 + 4 * k); base = start - 0x3ffc; a = start; seen = 0; out = []; b = None
    while True:
        if base <= a < base + 0x4000: b = (a - base) // 4
        tag = u32(a); n = tag >> 24
        if n:
            for p in O.decode(a, [u32(a + 4 + 4 * i) for i in range(n)]): p['bin'] = b; out.append(p)
        nx = tag & 0xffffff; seen += 1
        if nx == 0xffffff or seen > 400000: break
        a = 0x80000000 | nx
    tables.append(out)
def key_pts(pts): return tuple(sorted((int(round(x)), int(round(y))) for x, y in pts))
eng = []; group = ''
for l in open(sys.argv[2]):
    t = l.split()
    if t[0] == 'G': group = t[1]
    if t[0] != 'P': continue
    n = int(t[4]); pts = [(float(t[5 + i * 5]), float(t[6 + i * 5])) for i in range(n)]
    rest = t[5 + n * 5:]
    eng.append(dict(seq=len(eng), pts=pts, tag=int(rest[2]), culled=int(rest[1]), key=int(rest[-1]), d0=int(rest[0]), tex=int(t[1]),
        sprite=group == 'stage' and int(rest[2]) < 0 and int(t[1]) != 0))
st = [e for e in eng if (0 <= e['tag'] < 100 or e['sprite']) and not e['culled']]
# the engine's frame is 683 wide (origin 85.5): try offsets
bestm = (0, 0, 0)
for ti, out in enumerate(tables):
    rmap = {}
    for i, p in enumerate(p for p in out if 'xy' in p): rmap.setdefault(key_pts(p['xy']), []).append((i, p['bin']))
    for ox in (0, 85, 86, 171, 199):
        m = sum(1 for e in st if key_pts([(x - ox, y) for x, y in e['pts']]) in rmap)
        if m > bestm[0]: bestm = (m, ox, ti)
ox = bestm[1]
rmap = {}
for i, p in enumerate(p for p in tables[bestm[2]] if 'xy' in p): rmap.setdefault(key_pts(p['xy']), []).append((i, p['bin']))
pairs = []
for e in st:
    k = key_pts([(x - ox, y) for x, y in e['pts']])
    if k in rmap: e['real'] = rmap[k][0]; pairs.append(e)
print('stage faces and sprites', len(st), 'matched', len(pairs), 'offset', ox, 'table', bestm[2])
slot = lambda e: e['key'] if e['key'] >= 0 else e['d0'] * 3
faces = sorted(slot(e) - e['real'][1] for e in pairs if not e['sprite'])
if faces:
    base = faces[len(faces) // 2]
    print('faces: the engine key less the real bin', faces[0], '..', faces[-1], 'median', base)
    for e in pairs:
        if e['sprite']: print('sprite texture', e['tex'], 'at', key_pts(e['pts'])[0], 'real bin', e['real'][1], 'engine slot', slot(e), 'against the faces', slot(e) - e['real'][1] - base)
# engine order: far first (sort key descending), ties in submission order
LIFO = len(sys.argv) > 3
order = sorted(pairs, key=lambda e: (-(e['key'] if e['key'] >= 0 else e['d0']*3), -e['seq'] if LIFO else e['seq']))
pos = {id(e): i for i, e in enumerate(order)}
def bb(pts): xs = [x for x, y in pts]; ys = [y for x, y in pts]; return min(xs), max(xs), min(ys), max(ys)
inv = tot = ties_wrong = 0
for i in range(len(pairs)):
    a = pairs[i]; ba = bb(a['pts'])
    for j in range(i + 1, len(pairs)):
        b = pairs[j]; bb2 = bb(b['pts'])
        if ba[0] >= bb2[1] or bb2[0] >= ba[1] or ba[2] >= bb2[3] or bb2[2] >= ba[3]: continue   # no overlap
        tot += 1
        if (a['real'][0] < b['real'][0]) != (pos[id(a)] < pos[id(b)]):
            inv += 1
            ka = a['key']; kb = b['key']
            if ka == kb: ties_wrong += 1
print('overlapping pairs', tot, 'drawn in the other order', inv, '(of them tied in the engine', ties_wrong, ')')
