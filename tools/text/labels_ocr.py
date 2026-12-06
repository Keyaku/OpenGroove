#!/usr/bin/env python3
"""Checks engine/scripts/data/labels.bdat against the disc's art by OCR (.claude/docs/engine/LANGUAGES.md).

For each label with a window, cuts that window from the sheets engine/tools/labeldump wrote (greyscale, 3x, one file per
CLUT row) and reads it with tesseract under a few thresholds; a label passes when a reading equals its text (spaces and
case aside). The sheets are game art: they stay under proprietary/. A name row's text is "-": the dancer's name, read
from the EXE's name table (0x80054d98, dancer-id order), so that no name is written in the repository.

  engine/build/labeldump <disc> proprietary/re/labels 10 DFS1/MODESEL.DFS DFS1/SELECT_E.BPE DFS1/ST_SEL.BPE DFS1/OPTION.DFS DFS1/G_COMM_E.DFS
  .venv/bin/python tools/text/labels_ocr.py [--sheets proprietary/re/labels] [--labels engine/scripts/data/labels.bdat]
                                       [--exe proprietary/disc/pal/SCES_013.13]
"""
import argparse, os, re, shlex, struct, subprocess, sys, tempfile
from PIL import Image, ImageOps

WHITELIST = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!?-. "


def norm(s):
    return re.sub(r"[^A-Z0-9!?-]", "", s.upper())


# the dancer codes in id order (the EXE's tables' order; the codes are the disc's file names)
CODES = ["HEAT", "STRI", "FRIE", "HAM", "KERY", "SYOW", "PINK", "KITY", "HIRO", "GAS", "KAPO", "ROBO", "PET", "SHOP"]
NAMES = 0x80054d98   # PAL's u32[14] pointers to the dancers' names


def exe_names(path):
    """The dancers' names by code, from the PS-X EXE (load 0x80010000, file offset vaddr - 0x80010000 + 0x800)."""
    if not os.path.exists(path):
        return {}
    d = open(path, "rb").read()
    off = lambda va: va - 0x80010000 + 0x800
    out = {}
    for i, code in enumerate(CODES):
        p = struct.unpack_from("<I", d, off(NAMES + 4 * i))[0]
        out[code] = d[off(p):d.index(b"\0", off(p))].decode("ascii", "replace")
    return out


def readings(sheets, archive, entry, u, v, w, h):
    flat = re.sub(r"[/.]", "_", archive)
    seen = {}
    with tempfile.TemporaryDirectory() as tmp:
        crop = os.path.join(tmp, "c.png")
        for row in range(10):
            path = os.path.join(sheets, "%s_%03d_r%d.png" % (flat, entry, row))
            if not os.path.exists(path):
                continue
            im = Image.open(path).convert("L").crop((u * 3, v * 3, (u + w) * 3, (v + h) * 3))
            for inv in (False, True):
                for thr in (0, 60, 120):
                    j = ImageOps.invert(im) if inv else im
                    if thr:
                        j = j.point(lambda x, t=thr: 255 if x > t else 0)
                    j = ImageOps.expand(j.resize((j.width * 2, j.height * 2)), 20, fill=j.getpixel((0, 0)))
                    j.save(crop)
                    for psm in ("7", "8"):
                        out = subprocess.run(["tesseract", crop, "-", "--psm", psm, "-c", "tessedit_char_whitelist=" + WHITELIST],
                                             capture_output=True, text=True).stdout.strip()
                        if out:
                            seen[norm(out)] = seen.get(norm(out), 0) + 1
    return sorted(seen.items(), key=lambda kv: -kv[1])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sheets", default="proprietary/re/labels")
    ap.add_argument("--labels", default="engine/scripts/data/labels.bdat")
    ap.add_argument("--exe", default="proprietary/disc/pal/SCES_013.13")
    a = ap.parse_args()
    names = exe_names(a.exe)
    ok = bad = skipped = 0
    for line in open(a.labels, encoding="utf-8"):
        line = line.split("#")[0].strip()
        if not line or line.startswith("["):
            continue
        f = shlex.split(line)
        if len(f) != 9:
            continue
        ident, archive, text = f[0], f[1], f[8]
        if text == "-" and ".name." in ident:
            text = names.get(ident.rsplit(".", 1)[1], "")
            if not text:
                skipped += 1
                continue
        if archive == "-":
            skipped += 1
            continue
        got = readings(a.sheets, archive, int(f[2]), *map(int, f[4:8]))
        if any(g == norm(text) for g, _ in got):
            ok += 1
            print("ok    %-26s %s" % (ident, text))
        else:
            bad += 1
            print("DIFF  %-26s %-14s read: %s" % (ident, text, ", ".join(g for g, _ in got[:4]) or "nothing"))
    print("%d read as written, %d differ, %d without an image" % (ok, bad, skipped))
    return 0


if __name__ == "__main__":
    sys.exit(main())
