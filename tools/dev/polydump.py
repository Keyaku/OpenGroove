#!/usr/bin/env python3
"""Summarise a BUST_POLY_DUMP file by draw group (.claude/docs/engine/TESTING.md "Measuring a frame").

    tools/dev/polydump.py DUMP [DUMP ...] [--group NAME] [--json]

Per group (the `G <name>` lines the renderer writes as the group changes; the HUD after `H`, the overlays after `O`):
the polygons, the box (x0..x1, y0..y1 in the drawing space), the corners' mean and the textures with their palette rows.
Several dumps print one line per dump and group, so a sequence of shots reads as a track over time.
"""
import argparse
import collections
import json
import sys


def read(path):
    groups = collections.OrderedDict()
    cur = "none"
    for line in open(path):
        p = line.split()
        if not p:
            continue
        if p[0] == "G":
            cur = p[1]
            continue
        if p[0] == "H":
            cur = "hud"
            continue
        if p[0] == "O":
            cur = "overlay"
            continue
        if p[0] != "P":
            continue
        n = int(p[4])
        g = groups.setdefault(cur, {"polys": 0, "xs": [], "ys": [], "tex": collections.Counter()})
        g["polys"] += 1
        for i in range(n):
            g["xs"].append(float(p[5 + i * 5]))
            g["ys"].append(float(p[6 + i * 5]))
        g["tex"][(int(p[1]), int(p[2]))] += 1
    out = {}
    for name, g in groups.items():
        xs, ys = g["xs"], g["ys"]
        out[name] = {
            "polys": g["polys"],
            "x0": min(xs), "x1": max(xs), "y0": min(ys), "y1": max(ys),
            "cx": sum(xs) / len(xs), "cy": sum(ys) / len(ys),
            "tex": {f"{t}/{r}": c for (t, r), c in g["tex"].most_common(6)},
        }
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dumps", nargs="+")
    ap.add_argument("--group", action="append")
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args()
    allr = {}
    for d in a.dumps:
        r = read(d)
        if a.group:
            r = {k: v for k, v in r.items() if k in a.group}
        allr[d] = r
        if not a.json:
            for k, v in r.items():
                print(f"{d}\t{k}\t{v['polys']} polys\tx {v['x0']:.1f}..{v['x1']:.1f}\ty {v['y0']:.1f}..{v['y1']:.1f}"
                      f"\tc {v['cx']:.1f},{v['cy']:.1f}\ttex {' '.join(f'{t}x{c}' for t, c in v['tex'].items())}")
    if a.json:
        json.dump(allr, sys.stdout, indent=1)
        print()


if __name__ == "__main__":
    main()
