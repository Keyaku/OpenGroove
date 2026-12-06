#!/usr/bin/env python3
"""
read_pool_clut.py — recover per-primitive CLUT/TPAGE from a character's
persistent prim pool (`node+0xf8`) in a frozen PS1 RAM dump.

WHY: the in-game dancer is drawn with textbook libgpu POLY_GT3/POLY_GT4
packets. uv/clut/tpage are baked ONCE into the per-node prim pool at
character-load time; the per-frame packers (0x8002e81c..0x8002f774) only
refresh screen-XY + rgb shade and re-link the OT. So the correct per-poly
CLUT is sitting in RAM in the pool, readable between frames (the pool
persists; only the transient OT packets at *(0x8007753c)-0x180 don't).

Layout (.claude/docs/decomp/Functions.md):
  workcel = base + node*0x100
    +0xdc  -> geometry struct (counts + index arrays)
    +0xf0  node type (==1 draws)
    +0xf8/+0xfc  two double-buffered prim-pool pointers
  geom struct count fields (u16) + the frame-fn call order give the pool
  layout: packets concatenated per slot, in call order, each slot
  contributing count * stride bytes.
  POLY_GT3/GT4 packet: u0,v0 @+0x0c ; clut @+0x0e ; ... ; tpage @+0x1a.

Run:  read_pool_clut.py [--ram PATH] [--nodes N]
"""
import argparse, os, struct

# (count_off, packer, stride, clut_off, tpage_off)  -- frame-fn call order
# (0x8002d66c). Strides are the packers' `addiu a1,a1,N` (authoritative pool
# layout; the walk uses ALL of them so it stays aligned even for empty slots).
#
# clut_off/tpage_off pin where the per-poly CLUT/TPAGE u16 sit in each packet.
# 0x94 POLY_GT3 / 0x96 POLY_GT4 = standard libgpu (uv0@+0x0c, clut@+0x0e,
# tpage@+0x1a). The wide composite packets 0x9c (0x40) / 0x9e (0x58) pack 2
# sub-tris with a non-standard layout; their single clut/tpage was pinned
# empirically by diffing P1 vs P2 pools (the u16 differing by exactly +0x400 =
# clut, +0x4 = tpage, consistent across 154/15 packets): 0x9c clut@+0x26
# tpage@+0x32 ; 0x9e clut@+0x32 tpage@+0x3e. The remaining textured slots
# (0x90/0x92/0xa0..0xaa) are 0 for FRIE so their offsets are unvalidated -> None.
SLOTS = [
    (0x8c, "e81c", 0x14, None, None),
    (0x98, "e8fc", 0x1c, None, None),
    (0x90, "ea10", 0x20, None, None),
    (0x94, "eaf4", 0x28, 0x0e, 0x1a),   # POLY_GT3
    (0x9c, "ec04", 0x40, 0x26, 0x32),   # composite GT3 pair (pinned by P1/P2 diff)
    (0x8e, "ed64", 0x18, None, None),
    (0x9a, "ee60", 0x24, None, None),
    (0x92, "ef9c", 0x28, None, None),
    (0x96, "f098", 0x34, 0x0e, 0x1a),   # POLY_GT4
    (0x9e, "f1d4", 0x58, 0x32, 0x3e),   # composite GT4 pair (pinned by P1/P2 diff)
    (0xa0, "f37c", 0x20, None, None),
    (0xa2, "f430", 0x28, None, None),
    (0xa4, "f50c", 0x3c, None, None),
    (0xa6, "f628", 0x4c, None, None),
    (0xa8, "f774", 0x34, None, None),
    (0xaa, "f878", 0x40, None, None),
    (0xac, "f99c", 0x14, None, None),
    (0xae, "fa50", 0x18, None, None),
    (0xb0, "fb20", 0x1c, None, None),
    (0xb2, "fc00", 0x20, None, None),
    (0xb4, "fcfc", 0x24, None, None),
    (0xb6, "fe10", 0x2c, None, None),
    (0xb8, "ff4c", 0x1c, None, None),
    (0xba, "0000", 0x20, None, None),   # the frame fn calls 0x80030000 for it (POLY_F4 at +8)
]

# WorkCel bases in the battle RAM dump.
DEFAULT_BASES = {"P1": 0x80134b68, "P2": 0x801aec98}
DEFAULT_RAM = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "proprietary/re/SCES01313_battle_ram.bin")


class Ram:
    def __init__(self, path):
        self.d = open(path, "rb").read()
        self.mask = len(self.d) - 1  # 0x1fffff for a 2 MB dump

    def u32(self, v):
        o = v & 0x1fffff
        return struct.unpack_from("<I", self.d, o)[0] if 0 <= o <= len(self.d) - 4 else None

    def u16(self, v):
        o = v & 0x1fffff
        return struct.unpack_from("<H", self.d, o)[0] if 0 <= o <= len(self.d) - 2 else None


def clut_xy(c):
    return ((c & 0x3f) << 4, c >> 6)          # VRAM x (16-px units), y


def tpage(t):
    return ((t & 0xf) * 64, ((t >> 4) & 1) * 256, (t >> 7) & 3, (t >> 5) & 3)  # x,y,tp,abr


def read_node(ram, base, node):
    wc = base + node * 0x100
    typ = ram.u32(wc + 0xf0)
    geom = ram.u32(wc + 0xdc)
    pool = ram.u32(wc + 0xf8)
    if typ != 1 or not geom or not pool:
        return typ, geom, pool, []
    prims = []
    off = 0
    for co, pk, stride, clut_off, tpg_off in SLOTS:
        cnt = ram.u16(geom + co) or 0
        for i in range(cnt):
            p = pool + off
            if clut_off is not None:
                clut = ram.u16(p + clut_off)
                tpg = ram.u16(p + tpg_off)
                prims.append((pk, i, clut, tpg))
            off += stride
    return typ, geom, pool, prims


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ram", default=DEFAULT_RAM)
    ap.add_argument("--nodes", type=int, default=42)
    args = ap.parse_args()
    ram = Ram(args.ram)

    for name, base in DEFAULT_BASES.items():
        print(f"==== {name}  workcel {base:#x} ====")
        char_cluts = set()
        for n in range(args.nodes):
            typ, geom, pool, prims = read_node(ram, base, n)
            if not prims:
                continue
            combos = sorted({(c, t) for _, _, c, t in prims})
            char_cluts.update(combos)
            summary = ", ".join(
                f"clut={c:#06x}(cx{clut_xy(c)[0]},cy{clut_xy(c)[1]})/tpg x{tpage(t)[0]}"
                for c, t in combos
            )
            print(f"  node{n:2} geom={geom:#x} prims={len(prims):3}  {summary}")
        print(f"  -> distinct (clut,tpage) for {name}: "
              + ", ".join(f"{c:#06x}/{t:#06x}" for c, t in sorted(char_cluts)))


if __name__ == "__main__":
    main()
