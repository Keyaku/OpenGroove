#!/usr/bin/env python3
"""Scores candidate fonts against the disc's lettering (.claude/docs/engine/FONTS.md).

Each disc sample is a word whose text is known (the label table's words, the EXE's dancer names, the EXE fonts' glyphs set
as a word, the credits' glyphs, optionally the song titles from a local names.bdat); it is cut from the sheets
engine/build/labeldump wrote, binarised and trimmed. Each candidate renders the same text, with the letter spacing fitted
over a small range, and is scaled to the sample's box; the score is the ink's intersection over union minus half the
aspect error |log(aspect ratio)|. Prints the best candidates per lettering group and the disc-against-disc pairs that
tell which groups are one face. Numbers only: no image is written.

  engine/build/labeldump <disc> proprietary/re/labels 16 DFS1/MODESEL.DFS DFS1/SELECT_E.BPE DFS1/OPTION.DFS \
      DFS1/G_COMM_E.DFS DFS1/ASCIFONT.DFS DFS1/ENDING.BPE PLAYER1E/P_HEATA1.DFS PLAYER1E/P_FRIEA1.DFS PLAYER1E/P_KAPOA1.DFS
  .venv/bin/python tools/text/font_match.py --content <content dir> --fonts <dir of .ttf/.otf> [--titles <names.bdat>]

<content dir> is an extracted content root (its language-e/frontend.bdat has the EXE fonts' and the credits' glyph tables).
Variable fonts are set to their heaviest instance (and widest, where they have a width axis).
"""
import argparse, glob, math, os, re, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "formats"))
import bdat  # noqa: E402

SCALE = 3   # labeldump's
CODES = ["HEAT", "STRI", "FRIE", "HAM", "KERY", "SYOW", "PINK", "KITY", "HIRO", "GAS", "KAPO", "ROBO", "PET", "SHOP"]
NAMES = 0x80054d98      # u32[14] pointers to the dancers' names (PAL)
NAME_ART = 0x80054ed8   # 5 bytes a dancer: the name sprite's u, v, texture entry - 3, palette row, width (PAL)
FACE_ROW = [0, 1, 4, 12]   # the EXE fonts' palette bases (the face table's third word)
# the song titles' windows on OPTION.DFS entry 9 by stage code (the content's `tests` through `test_xa`)
TITLE_WIN = {"STRI": (64, 96, 62, 12), "KERY": (128, 96, 106, 12), "GAS": (0, 151, 180, 12), "KITY": (0, 202, 144, 12),
             "KAPO": (120, 175, 118, 12), "ROBO": (0, 123, 232, 14), "HIRO": (0, 108, 198, 15)}


class Disc:
    def __init__(self, sheets, exe_path, content):
        self.sheets = sheets
        self.exe = open(exe_path, "rb").read()
        fl = bdat.read(os.path.join(content, "language-e", "frontend.bdat"))
        glyphs = [[] for _ in fl["fonts"]["rows"]]
        for font, u, v, w in fl["font_glyphs"]["rows"]:
            glyphs[font].append([u, v, w])
        self.faces = [(cell, fu, fv, glyphs[k]) for k, (cell, fu, fv, _row) in enumerate(fl["fonts"]["rows"])]
        self.credit_glyphs = [list(r) for r in fl["credit_glyphs"]["rows"]]

    def off(self, va):
        return va - 0x80010000 + 0x800

    def u32(self, va):
        return int.from_bytes(self.exe[self.off(va):self.off(va) + 4], "little")

    def name(self, i):
        p = self.off(self.u32(NAMES + 4 * i))
        return self.exe[p:self.exe.index(b"\0", p)].decode("ascii")

    def sheet(self, prefix, row):
        path = os.path.join(self.sheets, "%s_r%d.png" % (prefix, row))
        if not os.path.exists(path):
            sys.exit("%s is missing: run labeldump (see the usage)" % path)
        return Image.open(path).convert("L")

    def window(self, prefix, row, u, v, w, h):
        return trim(self.sheet(prefix, row).crop((u * SCALE, v * SCALE, (u + w) * SCALE, (v + h) * SCALE)))

    def name_sprite(self, i):
        b = self.exe[self.off(NAME_ART) + 5 * i:self.off(NAME_ART) + 5 * i + 5]
        hits = glob.glob(os.path.join(self.sheets, "PLAYER1E_P_%s*A1_DFS_%03d_r%d.png" % (CODES[i], 3 + b[2], b[3])))
        if not hits:
            return None
        im = Image.open(hits[0]).convert("L")
        return trim(im.crop((b[0] * SCALE, b[1] * SCALE, (b[0] + b[4]) * SCALE, (b[1] + 17) * SCALE)))

    def exe_font(self, font, text):
        """A word set in EXE font `font` as text_put_string lays it out (advance 1 + width, 9 for a blank)."""
        cell, fu, fv, gl = self.faces[font]
        sh = self.sheet("DFS1_ASCIFONT_DFS_000", FACE_ROW[font])
        out = Image.new("L", (len(text) * 40 * SCALE, cell * SCALE), 0)
        x = 0
        for ch in text:
            u, v, w = gl[ord(ch) - 0x20]
            if ch == " " or u == 255 or w == 0:
                x += 9 * SCALE
                continue
            out.paste(sh.crop(((u + fu) * SCALE, (v + fv) * SCALE, (u + fu + w) * SCALE, (v + fv + cell) * SCALE)), (x, 0))
            x += (w + 1) * SCALE
        a = np.asarray(sh, dtype=np.int16)[fv * SCALE:(fv + 60) * SCALE, fu * SCALE:(fu + 180) * SCALE]
        m = np.abs(np.asarray(out, dtype=np.int16) - np.bincount(a.ravel()).argmax()) > 24
        m[:, x:] = False
        return trim_mask(m)

    def credits(self, text):
        sh = self.sheet("DFS1_ENDING_BPE_003", 0)
        out = Image.new("L", (len(text) * 12 * SCALE, 10 * SCALE), 0)
        x = 0
        for ch in text:
            u, v, w, h = self.credit_glyphs[ord(ch) - 0x20]
            if w:
                out.paste(sh.crop((u * SCALE, v * SCALE, (u + w) * SCALE, (v + h) * SCALE)), (x, 0))
            x += (10 + (1 if ch in "MW" else 0)) * SCALE
        return trim(out)


def trim_mask(m):
    ys, xs = np.nonzero(m)
    return m[ys.min():ys.max() + 1, xs.min():xs.max() + 1] if len(ys) else m


def trim(img):
    a = np.asarray(img, dtype=np.int16)
    bg = np.bincount(np.concatenate([a[0], a[-1], a[:, 0], a[:, -1]]).astype(np.int64)).argmax()
    return trim_mask(np.abs(a - bg) > 24)


def load_font(path):
    f = ImageFont.truetype(path, 120)
    try:
        axes = f.get_variation_axes()
        f.set_variation_by_axes([a["maximum"] for a in axes])
    except Exception:
        pass
    return f


def render(font, text, track):
    im = Image.new("L", (len(text) * 200 + 400, 260), 0)
    d = ImageDraw.Draw(im)
    x = 0
    for ch in text:
        d.text((x + 20, 40), ch, font=font, fill=255)
        x += font.getlength(ch) + track * 120
    return trim_mask(np.asarray(im) > 127)


def iou(a, b):
    bb = np.asarray(Image.fromarray(b.astype(np.uint8) * 255).resize((a.shape[1], a.shape[0]), Image.BILINEAR)) > 127
    return (a & bb).sum() / max(1, (a | bb).sum())


def aspect(a, b):
    return math.log((b.shape[1] / b.shape[0]) / (a.shape[1] / a.shape[0]))


def fit(sample, font, text):
    """The best (score, iou, aspect error) over the letter spacing."""
    best = None
    for t in np.arange(-0.2, 0.21, 0.05):
        c = render(font, text, t)
        r = (iou(sample, c) - 0.5 * abs(aspect(sample, c)), iou(sample, c), abs(aspect(sample, c)))
        best = r if best is None or r > best else best
    return best


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--content", required=True)
    ap.add_argument("--fonts", required=True, help="a directory of candidate .ttf / .otf files")
    ap.add_argument("--sheets", default="proprietary/re/labels")
    ap.add_argument("--exe", default="proprietary/disc/pal/SCES_013.13")
    ap.add_argument("--titles", help="a names.bdat with [songs] (tools/text/song_titles_ocr.py) for the title group")
    a = ap.parse_args()
    d = Disc(a.sheets, a.exe, a.content)
    M = "DFS1_MODESEL_DFS_004"
    groups = {
        "label headers (solid)": [(d.window(M, 1, 0, 0, 245, 18), "STAGESELECT"), (d.window("DFS1_OPTION_DFS_004", 1, 0, 36, 126, 18), "SOUND"),
                                  (d.window(M, 1, 0, 54, 256, 18), "MEMORYCARD")],
        "menu rows (outlined)": [(d.window(M, 6, 0, 72, 204, 17), "PLAYERGAME"), (d.window(M, 6, 0, 89, 136, 17), "PRACTICE")],
        "select names (9 px)": [(d.window("DFS1_SELECT_E_BPE_004", 0, 0, 36, 66, 9), d.name(0)),
                                (d.window("DFS1_SELECT_E_BPE_004", 0, 148, 36, 90, 9), d.name(1)),
                                (d.window("DFS1_SELECT_E_BPE_004", 0, 0, 54, 102, 9), d.name(5))],
        "HUD banners": [(d.window("DFS1_G_COMM_E_DFS_003", 6, 0, 112, 96, 17), "READY"), (d.window("DFS1_G_COMM_E_DFS_003", 6, 96, 112, 88, 17), "DRAW")],
        "name sprites": [(d.name_sprite(i), d.name(i)) for i in (0, 2, 10)],
        "EXE font 0": [(d.exe_font(0, "Practice"), "Practice"), (d.exe_font(0, "LEVEL"), "LEVEL")],
        "EXE font 1": [(d.exe_font(1, "PRACTICE"), "PRACTICE"), (d.exe_font(1, "MISS"), "MISS")],
        "EXE font 2": [(d.exe_font(2, "GAMEOVER"), "GAMEOVER"), (d.exe_font(2, "RETRY"), "RETRY")],
        "EXE font 3": [(d.exe_font(3, "PUSHSTARTBUTTON"), "PUSHSTARTBUTTON"), (d.exe_font(3, "PRACTICE"), "PRACTICE")],
        "credits": [(d.credits("PRESENTEDBY"), "PRESENTEDBY"), (d.credits("DIRECTOR"), "DIRECTOR")],
    }
    if a.titles:
        t = dict(re.findall(r'^(\w+)\s+"([^"]+)"', open(a.titles, encoding="utf-8").read(), re.M))
        groups["song titles"] = [(d.window("DFS1_OPTION_DFS_009", 4, *TITLE_WIN[c]), t[c].replace(" ", "")) for c in TITLE_WIN if c in t]
    fonts = [(os.path.basename(p).rsplit(".", 1)[0], load_font(p)) for p in sorted(glob.glob(os.path.join(a.fonts, "*.[ot]tf")))]
    if not fonts:
        sys.exit("no fonts in %s" % a.fonts)
    for g, samples in groups.items():
        samples = [(s, txt) for s, txt in samples if s is not None]
        rows = []
        for name, f in fonts:
            r = [fit(s, f, txt) for s, txt in samples]
            rows.append((np.mean([x[0] for x in r]), np.mean([x[1] for x in r]), np.mean([x[2] for x in r]), name))
        rows.sort(reverse=True)
        print("%-22s %s" % (g, ", ".join("%s %.2f (iou %.2f, aspect %.2f)" % (n, s, i, e) for s, i, e, n in rows[:4])))
    banner_game = d.window("DFS1_G_COMM_E_DFS_003", 6, 0, 146, 96, 17)
    pairs = [
        ("header OPTION / row OPTIONS", d.window("DFS1_OPTION_DFS_004", 1, 0, 18, 144, 18), d.window(M, 6, 0, 184, 119, 17)),
        ("header GAME / banner GAME", d.window("DFS1_OPTION_DFS_004", 1, 144, 18, 108, 18), banner_game),
        ("banner GAME / EXE font 2", banner_game, d.exe_font(2, "GAME")),
        ("banner GAME / EXE font 3", banner_game, d.exe_font(3, "GAME")),
        ("EXE font 3 / EXE font 2", d.exe_font(3, "GAME"), d.exe_font(2, "GAME")),
        ("row PRACTICE / EXE font 1", d.window(M, 6, 0, 89, 136, 17), d.exe_font(1, "PRACTICE")),
        ("row PRACTICE / EXE font 3", d.window(M, 6, 0, 89, 136, 17), d.exe_font(3, "PRACTICE")),
        ("name sprite / 9-px name (HEAT)", d.name_sprite(0), d.window("DFS1_SELECT_E_BPE_004", 0, 0, 36, 66, 9)),
        ("name sprite / song title (KAPO)", d.name_sprite(10), d.window("DFS1_OPTION_DFS_009", 4, *TITLE_WIN["KAPO"])),
    ]
    print("\ndisc against disc (one face scores about 0.6..0.8, two faces about 0.35):")
    for n, x, y in pairs:
        if x is not None and y is not None:
            print("  %-34s iou %.2f  aspect %+.2f" % (n, iou(x, y), aspect(x, y)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
