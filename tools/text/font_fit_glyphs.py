#!/usr/bin/env python3
"""font_fit_glyphs.py — writes the metrics file for a hand-edited menu font sheet.

The sheet (engine/src/app/art_font.h, `fonts/font.png`) is three rows of letters: A..M, N..Z, 0..9. After a hand edit the
letters' columns move; this measures each letter's box (pixels with alpha >= 128, the engine's own threshold) and writes
the `glyph` lines, taking the header (height, overlap, space, png_row, palettes) from a reference metrics file. The PNG is
only read, never written.

    python tools/text/font_fit_glyphs.py SHEET.png REFERENCE.txt OUT.txt

The engine prefers `fonts/font-custom.png` + `fonts/font-custom.txt` over `fonts/font.*` (content extraction rewrites the
latter). Exit status 1 when a row does not hold the expected number of letters.
"""
import sys
from PIL import Image

ROWS = ["ABCDEFGHIJKLM", "NOPQRSTUVWXYZ", "0123456789"]


def bands(opaque, w, h):
    out, start = [], None
    for y in range(h):
        on = any(opaque(x, y) for x in range(w))
        if on and start is None:
            start = y
        if not on and start is not None:
            out.append((start, y - 1))
            start = None
    if start is not None:
        out.append((start, h - 1))
    return out


def runs(opaque, w, y0, y1):
    out, start = [], None
    for x in range(w):
        on = any(opaque(x, y) for y in range(y0, y1 + 1))
        if on and start is None:
            start = x
        if not on and start is not None:
            out.append((start, x - 1))
            start = None
    if start is not None:
        out.append((start, w - 1))
    return out


def main(argv):
    if len(argv) != 4:
        print(__doc__)
        return 2
    sheet, ref, out = argv[1:]
    im = Image.open(sheet).convert("RGBA")
    w, h = im.size
    px = im.load()

    def opaque(x, y):
        return px[x, y][3] >= 128

    header = [l for l in open(ref).read().split("\n") if not l.startswith("glyph ")]
    while header and not header[-1].strip():
        header.pop()
    height = next(int(l.split()[1]) for l in header if l.startswith("height "))
    bs = bands(opaque, w, h)
    if len(bs) != len(ROWS):
        print(f"expected {len(ROWS)} rows of letters, found {len(bs)}: {bs}", file=sys.stderr)
        return 1
    lines = []
    for (y0, y1), letters in zip(bs, ROWS):
        rs = runs(opaque, w, y0, y1)
        if len(rs) != len(letters):
            print(f"row at y {y0}: expected {len(letters)} letters, found {len(rs)}", file=sys.stderr)
            return 1
        if y1 - y0 + 1 != height:
            print(f"row at y {y0}: {y1 - y0 + 1} rows high, the font's height is {height}", file=sys.stderr)
            return 1
        for ch, (x0, x1) in zip(letters, rs):
            lines.append(f"glyph {ch} {x0} {y0} {x1 - x0 + 1} {height}")
    # the reference's order: digits, then A..Z
    lines.sort(key=lambda l: (not l.split()[1].isdigit(), l.split()[1]))
    with open(out, "w") as f:
        f.write("\n".join(header) + "\n")
        f.write("# glyph <char> <x> <y> <width> <height>: the letter's cell in the PNG (tools/text/font_fit_glyphs.py)\n")
        f.write("\n".join(lines) + "\n")
    print(f"wrote {out}: {len(lines)} glyphs")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
