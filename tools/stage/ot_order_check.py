#!/usr/bin/env python3
# usage (from the repo root): tools/stage/ot_order_check.py RAM POLYDUMP [lifo]: the stage faces drawing order, the real
# ordering table (walked from the pending-OT word 0x80067508, a packet bucket the tag index) against the engine sort (a
# BUST_POLY_DUMP of the same camera: --cam from the RAM eye and target, --preset original); faces matched by their corners;
# prints how many overlapping pairs are drawn in the other order (.claude/docs/Rendering.md "The OT bucket and its ties")
import struct, sys, json
sys.path.insert(0, 'tools/overlay'); import ot_packets as O
ram = open(sys.argv[1], 'rb').read()
u32 = lambda a: struct.unpack_from('<I', ram, a & 0x1fffff)[0]
best = None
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
    if best is None or len(out) > len(best): best = out
real = [p for p in best if 'xy' in p]
def key_pts(pts): return tuple(sorted((int(round(x)), int(round(y))) for x, y in pts))
rmap = {}
for i, p in enumerate(real): rmap.setdefault(key_pts(p['xy']), []).append((i, p['bin']))
eng = []
for l in open(sys.argv[2]):
    t = l.split()
    if t[0] != 'P': continue
    n = int(t[4]); pts = [(float(t[5 + i * 5]), float(t[6 + i * 5])) for i in range(n)]
    rest = t[5 + n * 5:]
    eng.append(dict(seq=len(eng), pts=pts, tag=int(rest[2]), culled=int(rest[1]), key=int(rest[-1]), d0=int(rest[0])))
st = [e for e in eng if 0 <= e['tag'] < 100 and not e['culled']]
# the engine's frame is 683 wide (origin 85.5): try offsets
bestm = (0, 0)
for ox in (0, 85, 86, 171, 199):
    m = sum(1 for e in st if key_pts([(x - ox, y) for x, y in e['pts']]) in rmap)
    if m > bestm[0]: bestm = (m, ox)
ox = bestm[1]
pairs = []
for e in st:
    k = key_pts([(x - ox, y) for x, y in e['pts']])
    if k in rmap: e['real'] = rmap[k][0]; pairs.append(e)
print('stage faces', len(st), 'matched', len(pairs), 'offset', ox)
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
