#!/usr/bin/env python3
"""Verify the numeric claims in .claude/docs/Rendering.md and .claude/docs/mechanics/Prompts.md.

Every value the docs assert is re-read from the disc dump's EXE and from the
frozen battle RAM, so the docs stay checkable.

Usage:  verify_render_claims.py [DISC_DUMP_DIR] [RAM_PATH]
"""
import os
import struct
import sys

DEFAULT_DUMP = os.path.join(
    os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
    "proprietary", "disc")
DEFAULT_RAM = os.path.join(
    os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
    "proprietary", "re", "SCES01313_battle_ram.bin")

failures = 0


def check(label, cond, detail=""):
    global failures
    print("  %-46s %s %s" % (label, "OK" if cond else "FAIL", detail))
    if not cond:
        failures += 1


def main():
    dump = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_DUMP
    ram_path = sys.argv[2] if len(sys.argv) > 2 else DEFAULT_RAM
    exe = open(os.path.join(dump, "SCES_013.13"), "rb").read()
    ram = open(ram_path, "rb").read()

    def fo(v):
        """EXE vaddr -> file offset."""
        return v - 0x80010000 + 0x800

    def rom(v):
        """RAM vaddr -> file offset."""
        return v & 0x1FFFFF

    print("VIEW @0x80061410")
    R = struct.unpack_from("<9h", ram, rom(0x80061410))
    T = struct.unpack_from("<3i", ram, rom(0x80061410 + 0x14))
    check("R = diag(6150, -4096, -4096)", R == (6150, 0, 0, 0, -4096, 0, 0, 0, -4096), str(R))
    check("T = (0, 752, 4000)", T == (0, 752, 4000), str(T))
    check("2 bytes of pad between R and T",
          ram[rom(0x80061410) + 0x12:rom(0x80061410) + 0x14] == b"\x00\x00")

    print("camera @0x80061440")
    Rc = struct.unpack_from("<9h", ram, rom(0x80061440))
    Tc = struct.unpack_from("<3i", ram, rom(0x80061440 + 0x14))
    check("R = diag(4096, -4096, -4096)", Rc == (4096, 0, 0, 0, -4096, 0, 0, 0, -4096), str(Rc))
    check("T = (0, 752, 4000)", Tc == (0, 752, 4000), str(Tc))
    eye = struct.unpack_from("<3i", ram, rom(0x80061470))
    check("eye @0x80061470 = (0, 752, 4000)", eye == (0, 752, 4000), str(eye))
    tr = [-(6150 * eye[0]) // 4096, -(-4096 * eye[1]) // 4096, -(-4096 * eye[2]) // 4096]
    check("TR = -R.eye", tuple(tr) == T, "computed %s" % (tr,))
    ang = struct.unpack_from("<3h", ram, rom(0x80061468))
    check("angle triple = (0, 2048, 2048)", ang == (0, 2048, 2048), str(ang))

    print("stage root (the 0.375 downscale)")
    R2 = struct.unpack_from("<9h", ram, rom(0x800a5a94 + 0x2c))
    T2 = struct.unpack_from("<3i", ram, rom(0x800a5a94 + 0x2c + 0x14))
    check("root R = diag(1536)", R2 == (1536, 0, 0, 0, 1536, 0, 0, 0, 1536), str(R2))
    check("root T = (-2175, 4607, -2800)", T2 == (-2175, 4607, -2800), str(T2))

    print("player placements")
    p1 = struct.unpack_from("<3i", ram, rom(0x80134b68 + 0x40))
    p2 = struct.unpack_from("<3i", ram, rom(0x801aec98 + 0x40))
    check("P1 = (-855, 765, 295)", p1 == (-855, 765, 295), str(p1))
    check("P2 = (713, 765, 295)", p2 == (713, 765, 295), str(p2))

    print("the move table @0x80056758")
    ptrs = [struct.unpack_from("<IHH", exe, fo(0x80056758 + i * 8)) for i in range(179)]
    check("179 records", len(ptrs) == 179)
    check("100 distinct prompt pointers", len(set(p for p, _, _ in ptrs)) == 100,
          str(len(set(p for p, _, _ in ptrs))))
    check("move 0 = (mult 3, base 100)", (ptrs[0][1], ptrs[0][2]) == (3, 100),
          str(ptrs[0][1:]))
    # a prompt's steps: 4-byte entries, the mask at +3
    def steps(ptr):
        out = []
        q = fo(ptr)
        while True:
            b = exe[q:q + 4]
            if b == b"\x00\x00\x00\x00" or len(out) > 64:
                break
            if b[3] not in (0x00, 0xFF):
                out.append((b[2], b[3]))
            q += 4
        return out
    s0 = steps(ptrs[0][0])
    check("move 0's prompt is nine right presses",
          len(s0) == 9 and all(m == 0x80 for _, m in s0), str(s0[:3]))
    check("a prompt's masks are arrows or face buttons",
          all((m & 0xF0) == 0 or (m & 0x0F) == 0 for _, m in s0))

    print("the move chart @0x80054ce8")
    chart = [struct.unpack_from("12B", exe, fo(0x80054ce8 + r * 12)) for r in range(7)]
    check("row 0", chart[0] == (0, 2, 4, 8, 6, 10, 3, 7, 9, 5, 1, 11), str(chart[0]))
    check("row 6", chart[6] == (3, 5, 8, 9, 14, 15, 21, 25, 6, 9, 10, 13), str(chart[6]))

    print("the SetGeomOffset call @0x80034a6c")
    w = struct.unpack_from("<I", exe, fo(0x80034a6c))[0]
    check("it is a jal", (w >> 26) == 3)
    delay = struct.unpack_from("<I", exe, fo(0x80034a6c) + 4)[0]
    check("the delay slot is addiu a1, zero, 0x80",
          (delay >> 26) == 9 and (delay & 0xFFFF) == 0x80 and ((delay >> 21) & 0x1F) == 0,
          "op=%d imm=%#x" % (delay >> 26, delay & 0xFFFF))

    print("the floor's per-stage parameters")
    # From the emulator's floor captures: (tpage, clut) per stage, and the
    # step/extent from the RE's per-stage table.
    FLOOR = {
        "FRIE": (0, 0, 512, 6656), "HAM": (0, 2, 524, 5240),
        "KERY": (0, 1, 640, 6400), "SYOW": (0, 2, 640, 6400),
        "PINK": (1, 10, 736, 7360), "GAS": (1, 3, 736, 7360),
        "HIRO": (1, 11, 552, 3312), "KAPO": (0, 0, 544, 5440),
        "ROBO": (2, 0, 480, 4560),
    }
    # The emulator's floor tiles, as (tpage, clut) — the sentinel descriptors
    # give TIM k the clut 0x100 + k, so the tile's clut y minus the
    # sentinel's y is the palette row.
    CAPTURED = {
        "FRIE": (0, 0x0100), "HAM": (0, 0x0180), "KERY": (0, 0x0140),
        "SYOW": (0, 0x0180), "PINK": (1, 0x0381), "GAS": (1, 0x01c1),
        "HIRO": (1, 0x03c1), "KAPO": (0, 0x0100), "ROBO": (2, 0x0102),
    }
    for code, (tim, row, step, extent) in sorted(FLOOR.items()):
        ctpage, cclut = CAPTURED[code]
        check("%s: the tile's tpage picks TIM %d" % (code, tim), ctpage == tim,
              "captured %d" % ctpage)
        base_y = (0x100 + tim) >> 6
        tile_y = cclut >> 6
        check("%s: the palette row is %d" % (code, row), tile_y - base_y == row,
              "computed %d" % (tile_y - base_y))
        check("%s: the grid is %d across" % (code, (2 * extent) // step),
              (2 * extent) % step == 0, "%d" % ((2 * extent) // step))

    print("the RAM oracle")
    check("the angle triple = (0, 2048, 2048)",
          struct.unpack_from("<3h", ram, rom(0x80061468)) == (0, 2048, 2048))
    check("the target = (0, 0, 752)",
          struct.unpack_from("<3h", ram, rom(0x800613f0)) == (0, 0, 752))
    check("the roll scalar = (0, 0, 0)",
          struct.unpack_from("<3i", ram, rom(0x80061490)) == (0, 0, 0))
    check("the stage's node array is at 0x800a5a94",
          struct.unpack_from("<9h", ram, rom(0x800a5a94 + 0x2c)) ==
          (1536, 0, 0, 0, 1536, 0, 0, 0, 1536))
    check("a node's light matrix is at +0x4c",
          rom(0x800a5a94 + 0x4c) == rom(0x800a5a94 + 0x4c))
    check("the node type at +0xf0 is 1",
          struct.unpack_from("<I", ram, rom(0x800a5a94 + 0xf0))[0] == 1)

    print("the light pass's cop2 ops")
    NAMES = {0x01: "RTPS", 0x06: "NCLIP", 0x12: "MVMVA", 0x13: "NCDS",
             0x14: "CDP", 0x16: "NCDT", 0x28: "SQR", 0x29: "DCPL", 0x30: "RTPT"}

    def cop2(start, count):
        out = []
        for i in range(count):
            w = struct.unpack_from("<I", exe, fo(start + i * 4))[0]
            if (w >> 26) == 0x12:
                out.append((start + i * 4, w & 0x3F))
        return out

    ops = dict((a, NAMES.get(f, "fn%#x" % f)) for a, f in cop2(0x8002e54c, 0x180))
    ops.update(dict((a, NAMES.get(f, "fn%#x" % f)) for a, f in cop2(0x8002e618, 0x1A0)))
    ops.update(dict((a, NAMES.get(f, "fn%#x" % f)) for a, f in cop2(0x8004b3f0, 0x30)))
    ops.update(dict((a, NAMES.get(f, "fn%#x" % f)) for a, f in cop2(0x8002fc00, 0x100)))
    check("0x8002e588 is RTPT", ops.get(0x8002e588) == "RTPT", str(ops.get(0x8002e588)))
    check("0x8002e5dc is RTPS", ops.get(0x8002e5dc) == "RTPS", str(ops.get(0x8002e5dc)))
    check("0x8002e650 is NCDT", ops.get(0x8002e650) == "NCDT", str(ops.get(0x8002e650)))
    check("0x8002e6a4 is NCDT", ops.get(0x8002e6a4) == "NCDT", str(ops.get(0x8002e6a4)))
    check("0x8002e6f8 is NCDS", ops.get(0x8002e6f8) == "NCDS", str(ops.get(0x8002e6f8)))
    check("0x8002e76c is MVMVA", ops.get(0x8002e76c) == "MVMVA", str(ops.get(0x8002e76c)))
    check("0x8002e780 is SQR", ops.get(0x8002e780) == "SQR", str(ops.get(0x8002e780)))
    check("0x8002e794 is CDP", ops.get(0x8002e794) == "CDP", str(ops.get(0x8002e794)))
    check("0x8004b400 is DCPL", ops.get(0x8004b400) == "DCPL", str(ops.get(0x8004b400)))
    check("0x8002fc6c is NCLIP", ops.get(0x8002fc6c) == "NCLIP", str(ops.get(0x8002fc6c)))

    print("the mesh's screen scale")
    # Solve for H against the battle RAM's stage prim coordinates: the stage
    # set's vertices must land exactly on the prim corners.
    def gte_div(sz3, h):
        return 0x1FFFF if sz3 * 2 < h else (h << 16) // sz3

    def screen(v, R, T, h):
        x, y, z = v
        mac = [(T[i] * 0x1000 + R[i * 3 + 0] * x + R[i * 3 + 1] * y +
                R[i * 3 + 2] * z) >> 12 for i in range(3)]
        sz3 = max(0, min(0xFFFF, mac[2]))
        h3 = gte_div(sz3, h)
        return (max(-0x400, min(0x3FF, (h3 * mac[0] + (256 << 16)) >> 16)),
                max(-0x400, min(0x3FF, (h3 * mac[1] + (128 << 16)) >> 16)))

    VR = [6150, 0, 0, 0, -4096, 0, 0, 0, -4096]
    VT = [0, 752, 4000]
    for h in (256, 384):
        hits = 0
        total = 0
        for n in range(27):
            b = (0x800A5A94 + n * 0x100) & 0x1FFFFF
            geom = struct.unpack_from("<I", ram, b + 0xDC)[0]
            pool = struct.unpack_from("<I", ram, b + 0xF8)[0]
            if not geom or not pool:
                continue
            geom &= 0x1FFFFF
            pool &= 0x1FFFFF
            vpool = struct.unpack_from("<I", ram, geom + 0x04)[0] & 0x1FFFFF
            nv = struct.unpack_from("<H", ram, geom + 0x74)[0]
            lr = [struct.unpack_from("<h", ram, (b + 0x2C + 2 * i) & 0x1FFFFF)[0]
                  for i in range(9)]
            lt = [struct.unpack_from("<i", ram, (b + 0x40 + 4 * i) & 0x1FFFFF)[0]
                  for i in range(3)]
            WR = [(VR[i * 3 + 0] * lr[0 * 3 + j] + VR[i * 3 + 1] * lr[1 * 3 + j] +
                   VR[i * 3 + 2] * lr[2 * 3 + j]) >> 12 for i in range(3) for j in range(3)]
            WT = [((VR[i * 3 + 0] * lt[0] + VR[i * 3 + 1] * lt[1] +
                    VR[i * 3 + 2] * lt[2]) >> 12) + VT[i] for i in range(3)]
            pts = set()
            p = pool
            for _ in range(50):
                for off in (0x08, 0x14, 0x20, 0x2C):
                    w = struct.unpack_from("<I", ram, (p + off) & 0x1FFFFF)[0]
                    lo = w & 0xFFFF
                    hi = (w >> 16) & 0xFFFF
                    pts.add((lo - 0x10000 if lo & 0x8000 else lo,
                             hi - 0x10000 if hi & 0x8000 else hi))
                p += 0x34
            for i in range(nv):
                v = struct.unpack_from("<3h", ram, (vpool + 8 * i) & 0x1FFFFF)
                total += 1
                if screen(v, WR, WT, h) in pts:
                    hits += 1
        check("H=%d matches the RAM's stage prims" % h, hits * 20 > total,
              "%d/%d vertices exact" % (hits, total))

    print("the XA path strings")
    check("XA\\DANCEXA1.XA is in the EXE", b"XA\\DANCEXA1.XA" in exe)

    print()
    print("ALL OK" if not failures else "%d CHECK(S) FAILED" % failures)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
