#!/usr/bin/env python3
"""Pose the FRIE mesh with GROUND-TRUTH world matrices read from frozen battle RAM.

The pose-pass disasm shows each WorkCel already holds its composed
world matrix, loaded into the GTE per node by the render walker fcn.8002dc08:
    b150 SetRotMatrix(node+0x6c)   -> node+0x6c = world R (3x3 s16, row-major)
    b1e0 SetTransMatrix(node+0x6c+0x14) -> node+0x80 = world T (3x s32)
    b180 SetLightMatrix(node+0x4c)  -> node+0x4c = light/normal matrix
The leaf xform (0x8004acc0/ace8) runs MVMVA sf=1 (>>12), so for each vertex:
    world_v = (R . v) >> 12 + T
World-up is Y (T index 1): joint Y-span (~1048) >> X (741), Z (694).

This skips local_trs / euler composition entirely: it transcribes the engine's own
per-node matrices. The captured frame is an ANIMATED pose (verts are bind-local; only
the matrices animate), so this is the exact in-game pose for that frame for nodes
0..20.

Nodes 21..41 (ponytail + type-4 props) have ZERO matrices in the capture -- the
neutral-frame render walker only recurses from root0 (node0 body), so the other two
independent roots (node21 ponytail, node26 prop rig) are never posed. The ponytail
(type-1 nodes 21..25) is taken from the DISC rest pose, mapped into this
same RAM world space via the global VIEW:

    RAM_world(node) = VIEW x model_accum(node)        [node+0x6c = VIEW x node+0x2c]

model_accum is the pure disc TRS accumulation extract_char_mesh.world_matrices builds
(root_s5 placement + per-bone locals). VIEW is the global left-multiply; it
is recovered from node0, which has BOTH the ground-truth RAM matrix and the disc
model_accum:  VIEW = RAM[0] x model_accum(0)^-1. Applying that VIEW to the ponytail's
disc model_accum drops it into the body's coordinate frame. NB the ponytail is the
disc REST pose (no RAM ground truth for it exists in this frame), so it does not carry
the body's per-frame animation -- it is a faithful PLACEMENT, not an animated capture.

Usage:
    pose_from_ram.py [--player {1,2}] [--obj OUT.obj]
"""
import argparse, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from walk_cmd_stream import Mesh
from extract_char_mesh import Layout, SLOTS, mat_mul, xform, world_matrices

RAM = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "proprietary/re/SCES01313_battle_ram.bin")
E0 = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "proprietary/extracted/PLAYER2/P_FRIEA2/000.2a000000.bin")
WORKCEL = {1: 0x80134b68, 2: 0x801aec98}  # array base per player
SP = 0x100
PONYTAIL = range(21, 26)  # type-1 sub-skeleton under independent root node21


def ram_world(ram, base, node):
    """Engine world matrix for one node as a 4x4 (R already /4096, T in column 3)."""
    b = (base + node * SP) & 0x1fffff
    R = [struct.unpack_from("<h", ram, b + 0x6c + 2 * i)[0] for i in range(9)]
    T = [struct.unpack_from("<i", ram, b + 0x80 + 4 * i)[0] for i in range(3)]
    return [
        [R[0] / 4096.0, R[1] / 4096.0, R[2] / 4096.0, T[0]],
        [R[3] / 4096.0, R[4] / 4096.0, R[5] / 4096.0, T[1]],
        [R[6] / 4096.0, R[7] / 4096.0, R[8] / 4096.0, T[2]],
        [0.0, 0.0, 0.0, 1.0],
    ]


def affine_inv(M):
    """Inverse of a 4x4 affine (bottom row 0,0,0,1): R^-1, then -R^-1 t."""
    R = [row[:3] for row in M[:3]]
    t = [M[i][3] for i in range(3)]
    det = (R[0][0] * (R[1][1] * R[2][2] - R[1][2] * R[2][1])
         - R[0][1] * (R[1][0] * R[2][2] - R[1][2] * R[2][0])
         + R[0][2] * (R[1][0] * R[2][1] - R[1][1] * R[2][0]))
    c = [[(R[(i + 1) % 3][(j + 1) % 3] * R[(i + 2) % 3][(j + 2) % 3]
         - R[(i + 1) % 3][(j + 2) % 3] * R[(i + 2) % 3][(j + 1) % 3]) / det
          for i in range(3)] for j in range(3)]  # adjugate/det == R^-1 (transposed cofactors)
    inv = [[c[i][0], c[i][1], c[i][2], -(c[i][0] * t[0] + c[i][1] * t[1] + c[i][2] * t[2])]
           for i in range(3)]
    inv.append([0.0, 0.0, 0.0, 1.0])
    return inv


def posed_worlds(m, rows, lays, player=2, ram_path=RAM):
    """Ground-truth world matrices per node from frozen RAM + ponytail via VIEW.

    Returns (worlds, posed): `worlds[node]` is a 4x4, `posed` the set of nodes that
    actually carry a matrix (body 0..20 from RAM, ponytail 21..25 from the
    disc rest pose mapped through VIEW = RAM[0] x model_accum(0)^-1). Shared by both
    pose_from_ram's own export and extract_char_mesh --pose ram."""
    ram = open(ram_path, "rb").read()
    base = WORKCEL[player]
    worlds = {node: ram_world(ram, base, node) for node in lays}
    posed = {node for node, W in worlds.items()
             if any(W[i][j] for i in range(3) for j in range(4))}
    disc = world_matrices(m, rows)
    view = mat_mul(worlds[0], affine_inv(disc[0]))
    for node in PONYTAIL:
        if node in lays and node not in posed:
            worlds[node] = mat_mul(view, disc[node])
            posed.add(node)
    return worlds, posed


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--player", type=int, default=2, choices=(1, 2))
    ap.add_argument("--obj")
    ap.add_argument("--e0", default=E0)
    ap.add_argument("--ram", default=RAM)
    args = ap.parse_args()

    m = Mesh(open(args.e0, "rb").read())
    rows = m.walk()
    lays = {node: Layout(m, s) for node, t, s, g in rows if t == 1}

    worlds, posed = posed_worlds(m, rows, lays, args.player, args.ram)
    print("posed nodes:", sorted(posed), "(21-25 = ponytail, disc rest via VIEW)")

    out_v, vmap = [], {}
    for node, lay in lays.items():
        if node not in posed:
            continue
        W = worlds[node]
        for k, v in enumerate(lay.verts()):
            vmap[(node, k)] = len(out_v) + 1
            out_v.append(xform(W, v))

    def pool_vert(node, i):
        # self ++ neighbour (first_child for interior, parent for leaf); see
        # extract_char_mesh.pool_vert. vmap.get returns None for an unposed
        # neighbour, so such seam faces are dropped.
        lay = lays[node]
        if i < lay.vert_cnt:
            return vmap.get((node, i))
        rec = m.recs[node]
        nb = rec[2] if rec[2] in lays else rec[0]
        if nb in lays and i - lay.vert_cnt < lays[nb].vert_cnt:
            return vmap.get((nb, i - lay.vert_cnt))
        return None

    out_vt, out_f = [], []
    for node in posed:
        lay = lays[node]
        for off, (stride, corners, idx_off, uv_off) in SLOTS.items():
            for idx, uv, col in lay.faces(off, corners, idx_off, uv_off):
                gv = [pool_vert(node, i) for i in idx]
                if None in gv:
                    continue
                if uv:
                    vt0 = len(out_vt)
                    for u, v in uv:
                        out_vt.append((u / 256.0, 1.0 - v / 256.0))
                    out_f.append(" ".join("%d/%d" % (gv[k], vt0 + k + 1) for k in range(corners)))
                else:
                    out_f.append(" ".join("%d" % gv[k] for k in range(corners)))

    print("totals: %d verts, %d faces" % (len(out_v), len(out_f)))
    if args.obj:
        with open(args.obj, "w") as f:
            f.write("# FRIE mesh posed with ground-truth RAM world matrices\n")
            for x, y, z in out_v:
                f.write("v %.3f %.3f %.3f\n" % (x, y, z))
            for u, v in out_vt:
                f.write("vt %.5f %.5f\n" % (u, v))
            for line in out_f:
                f.write("f %s\n" % line)
        print("wrote", args.obj)


if __name__ == "__main__":
    sys.exit(main())
