#!/usr/bin/env python3
"""Reads the song titles off the disc's art into a local names mod (.claude/docs/engine/CONTENT.md "Names").

The disc holds the song titles only as pictures: the SOUND page's BGM TEST labels, OPTION.DFS entries 9..13. This tool cuts
each track's label sprites from the sheets engine/build/labeldump writes, reads them with tesseract and writes a mod whose
data/names.bdat gives each stage's title as text ([songs: code title]). The windows come from the extracted content's
language-<l>/frontend.bdat (`[option_tests]`, `test_xa`). The output is game data: it goes to a git-ignored directory (default
proprietary/mods/disc-names); link or copy it into <config>/mods/ for the engine.

  engine/build/labeldump <disc> proprietary/re/labels 10 DFS1/OPTION.DFS
  .venv/bin/python tools/text/song_titles_ocr.py --content <content dir> [--sheets proprietary/re/labels] [--lang e] [--out DIR]

How a label is read:
1. The sprite is cut at 1x and trimmed to its ink (grey >= 120: the letters' fill and inner shading, not the outline).
2. It is split into pieces at runs of 3 or more empty columns: certain word gaps (the letters' own gaps are 0..2).
3. The whole sprite and each piece are read under 5 thresholds x 5 scales x 2 page modes (a single line, a raw line; a single
   character for a piece narrower than 8 px); a whole-sprite reading is cut into the pieces by its letters' boxes. '|'
   reads as 'I'. Each reading votes for its letters (spaces removed) with a weight:
   its letters' mean confidence times how well its letter count fits the piece's width. The piece's letters are the
   heaviest. A second choice also penalises a reading whose letter is much wider or narrower in the art than that letter
   usually is across all the titles (a wide capital read as a narrow letter).
4. The spaces inside a piece: a lower-case letter followed by a capital starts a word; a run of capitals followed by lower
   case is split where the gap is wide (rows' smallest gap >= 4 px), before the lower case or before the run's last capital;
   any other space needs most of the readings with the piece's letters to put it there.
Ambiguous boundaries (a case change without a wide gap) are listed for a person to check. A title the readings do not
agree on is still written; the per-piece vote counts are printed.
"""
import argparse, collections, math, os, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from PIL import Image, ImageFilter, ImageOps

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "formats"))
import bdat  # noqa: E402

SCALE = 3          # labeldump's
INK = 120          # the fill and the inner shading; the outline is darker
WORD_GAP = 3       # empty columns that always separate words
WIDE_ROW_GAP = 4   # a row-wise gap this wide between two letters is a space
THRESHOLDS = (100, 140, 180, 200, 230)
SCALES = (3, 4, 5, 6, 8)
TESS_ENV = dict(os.environ, OMP_THREAD_LIMIT="1")   # one thread a call: the calls already run in parallel
WIDTH_SLACK = 1.5    # a letter's fill may be this many times wider or narrower than its usual width at no cost
WIDTH_PENALTY = 2.0  # beyond that, its reading's weight drops by exp(-WIDTH_PENALTY * log excess)
ALLOWED = re.compile(r"[^A-Za-z0-9!?&-]")


def parse_tests(frontend):
    """The tracks' sprites [[ (x, y, w, h, u0, v0, u1, v1, mat, row, tmat), ... ], ...] and test_xa."""
    f = bdat.read(frontend)
    if "option_tests" not in f or "options" not in f:
        sys.exit("%s: no [option_tests] / [options]" % frontend)
    tracks = [[] for _ in range(12)]
    for row in f["option_tests"]["rows"]:
        tracks[row[0]].append(tuple(row[1:]))
    return tracks, f["options"]["keys"]["test_xa"]


def stage_codes(content):
    codes = {}
    for line in open(os.path.join(content, "stages", "stages.bdat"), encoding="utf-8"):
        f = line.split("#")[0].split()
        if len(f) == 2 and f[0].isdigit():
            codes[int(f[0])] = f[1]
    return codes


def cut_sprite(sheets, prim):
    """The sprite at 1x, greyscale, trimmed to its ink."""
    x, y, w, h, u0, v0, u1, v1, mat, row, tmat = prim
    path = os.path.join(sheets, "DFS1_OPTION_DFS_%03d_r%d.png" % (tmat + 1, row))
    if not os.path.exists(path):
        sys.exit("%s is missing: run labeldump on DFS1/OPTION.DFS" % path)
    lo, hi = min(u0, u1), max(u0, u1)
    im = Image.open(path).convert("L").crop((lo * SCALE, v0 * SCALE, hi * SCALE, v1 * SCALE))
    im = im.resize((hi - lo, v1 - v0), Image.NEAREST)
    cols = ink_columns(im)
    xs = [x for x, on in enumerate(cols) if on]
    return im.crop((xs[0], 0, xs[-1] + 1, im.height)) if xs else im


def ink_columns(im):
    px = im.load()
    return [any(px[x, y] >= INK for y in range(im.height)) for x in range(im.width)]


def pieces(im):
    """The image split at runs of WORD_GAP or more empty columns: [(x0, x1), ...]."""
    cols, out, x = ink_columns(im), [], 0
    start = None
    while x < len(cols):
        if cols[x]:
            if start is None:
                start = x
            x += 1
            continue
        run = x
        while x < len(cols) and not cols[x]:
            x += 1
        if start is not None and (x - run >= WORD_GAP or x == len(cols)):
            out.append((start, run))
            start = None
    if start is not None:
        out.append((start, len(cols)))
    return out


def tesseract(im, thr, scale, psm, tmp):
    """One reading: [(char, x0, x1, confidence), ...] in the image's 1x columns, spaces as (' ', -1, -1, 0)."""
    j = im.point(lambda v: 0 if v > thr else 255)
    j = j.resize((j.width * scale, j.height * scale), Image.NEAREST).filter(ImageFilter.GaussianBlur(scale / 3))
    pad = 10 * scale
    j = ImageOps.expand(j, pad, fill=255)
    path = os.path.join(tmp, "%d_%d_%d_%d.png" % (id(im), thr, scale, psm))
    j.save(path)
    hocr = subprocess.run(["tesseract", path, "-", "--psm", str(psm), "-c", "hocr_char_boxes=1", "hocr"],
                          capture_output=True, text=True, env=TESS_ENV).stdout
    out = []
    for word in hocr.split("class='ocrx_word'")[1:]:
        if out:
            out.append((" ", -1, -1, 0.0))
        for m in re.finditer(r"x_bboxes (\d+) \d+ (\d+) \d+; x_conf ([\d.]+)'>([^<]*)<", word):
            c = m.group(4).replace("&amp;", "&").replace("&#39;", "'").replace("&quot;", '"')
            c = ALLOWED.sub("", c.replace("|", "I"))
            for ch in c:
                out.append((ch, (int(m.group(1)) - pad) / scale, (int(m.group(2)) - pad) / scale, float(m.group(3))))
    while out and out[-1][0] == " ":
        out.pop()
    return out


def row_gap(im, a, b):
    """The smallest gap over the rows between letter a's ink and letter b's (their reading boxes, split at the middle)."""
    px = im.load()
    mid = int(round((a[2] + b[1]) / 2))
    lo, hi = max(0, int(a[1])), min(im.width, int(b[2]) + 1)
    best = None
    for y in range(im.height):
        left = [x for x in range(lo, mid) if px[x, y] >= INK]
        right = [x for x in range(mid, hi) if px[x, y] >= INK]
        if left and right:
            d = min(right) - max(left) - 1
            best = d if best is None else min(best, d)
    return best if best is not None else 99


class Piece:
    """A run of letters between word gaps: its readings, then the chosen letters, their boxes and the spaces."""
    def __init__(self, im, x0, x1):
        self.im, self.x0, self.x1, self.readings = im, x0, x1, []
        self.best, self.boxes, self.same, self.vote = "", [], [], []


def letters_of(r):
    return "".join(c for c, _, _, _ in r if c != " ")


def read_sprite(im, pool, tmp):
    """The sprite's pieces, each with every reading of it, and the sprite's letter advance (columns a letter)."""
    spans = pieces(im)
    line_jobs = [pool.submit(tesseract, im, t, s, p, tmp) for t in THRESHOLDS for s in SCALES for p in (7, 13)]
    piece_jobs = []
    for x0, x1 in spans:
        sub = im.crop((x0, 0, x1, im.height))
        modes = (10,) if x1 - x0 < 8 else (7, 13)
        piece_jobs.append([(x0, pool.submit(tesseract, sub, t, s, p, tmp)) for t in THRESHOLDS for s in SCALES for p in modes])
    out = [Piece(im, x0, x1) for x0, x1 in spans]
    counts = []
    for job in line_jobs:   # a whole-sprite reading cut into the pieces by its letters' centres
        r = job.result()
        if letters_of(r):
            counts.append(len(letters_of(r)))
        cut = [[] for _ in spans]
        for c, a, b, q in r:
            if c == " ":
                for part in cut:
                    if part and part[-1][0] != " ":
                        part.append((" ", -1, -1, 0.0))
                continue
            mid = (a + b) / 2
            k = min(range(len(spans)), key=lambda i: 0 if spans[i][0] <= mid < spans[i][1] else
                    min(abs(mid - spans[i][0]), abs(mid - spans[i][1])))
            cut[k].append((c, a, b, q))
        for k, part in enumerate(cut):
            out[k].readings.append(part)
    for k, jobs in enumerate(piece_jobs):
        for x0, job in jobs:
            out[k].readings.append([(c, a + x0, b + x0, q) if c != " " else (c, a, b, q) for c, a, b, q in job.result()])
    counts.sort()
    advance = im.width / counts[len(counts) // 2] if counts else 8.0
    return out, advance


def choose_letters(piece, advance, widths=None):
    """The piece's letters: the reading with the heaviest weight, summed over the readings that agree. A reading weighs its
    letters' mean confidence times how well its letter count fits the piece's width at the sprite's letter advance, and,
    given `widths` (letter_widths), times a penalty for each letter whose fill is far wider or narrower than that letter's
    usual width (a wide capital read as a narrow letter)."""
    readings = [r for r in piece.readings if letters_of(r)]
    if not readings:
        return
    expect = (piece.x1 - piece.x0) / advance
    spread = max(1.0, 0.25 * expect)
    letters = collections.Counter()
    for r in readings:
        conf = [q for c, _, _, q in r if c != " "]
        n = len(letters_of(r))
        w = sum(conf) / len(conf) / 100 * math.exp(-0.5 * ((n - expect) / spread) ** 2)
        if widths:
            boxes = [(c, a, b) for c, a, b, _ in r if c != " "]
            for i, (c, _, _) in enumerate(boxes):
                g = glyph(piece, i, boxes)
                if g and c in widths:
                    off = abs(math.log(g[0] / widths[c]))
                    w *= math.exp(-WIDTH_PENALTY * max(0.0, off - math.log(WIDTH_SLACK)))
        letters[letters_of(r)] += w
    piece.best = letters.most_common(1)[0][0]
    piece.same = [r for r in readings if letters_of(r) == piece.best]
    piece.boxes = [(c, a, b) for c, a, b, _ in piece.same[0] if c != " "]
    piece.vote = [(k, round(v, 1)) for k, v in letters.most_common(3)]


def glyph(piece, i, boxes):
    """Letter i's fill pixels (grey >= 200) inside its box, trimmed: (width, height, set of (x, y))."""
    a, b = boxes[i][1], boxes[i][2]
    lo, hi = max(piece.x0, int(math.floor(a))), min(piece.x1, int(math.ceil(b)) + 1)
    px = piece.im.load()
    pts = [(x, y) for x in range(lo, hi) for y in range(piece.im.height) if px[x, y] >= 200]
    if not pts:
        return None
    x0, y0 = min(p[0] for p in pts), min(p[1] for p in pts)
    w, h = max(p[0] for p in pts) - x0 + 1, max(p[1] for p in pts) - y0 + 1
    return w, h, frozenset((x - x0, y - y0) for x, y in pts)


def letter_widths(all_pieces):
    """The median fill width of each letter over the chosen readings (letters seen 3 times or more)."""
    seen = collections.defaultdict(list)
    for p in all_pieces:
        for i, ch in enumerate(p.best):
            g = glyph(p, i, p.boxes) if i < len(p.boxes) else None
            if g:
                seen[ch].append(g[0])
    return {ch: sorted(ws)[len(ws) // 2] for ch, ws in seen.items() if len(ws) >= 3}


def place_spaces(piece):
    """The piece's text with its spaces, and the boundaries left to a person (see the module's notes)."""
    best, boxes, im = piece.best, piece.boxes, piece.im
    votes = collections.Counter()   # space votes per boundary (after letter i), from the readings that agree
    for r in piece.same:
        i = -1
        for c, _, _, _ in r:
            if c == " ":
                if 0 <= i:
                    votes[i] += 1
            else:
                i += 1
    spaces, doubt = set(), []
    for i in range(len(best) - 1):
        if votes[i] * 2 > len(piece.same):
            spaces.add(i)
        if best[i].islower() and best[i + 1].isupper():
            spaces.add(i)
    i = 0
    while i < len(best):   # a run of capitals followed by lower case
        j = i
        while j < len(best) and best[j].isupper():
            j += 1
        if j - i >= 2 and j < len(best) and best[j].islower():
            before_lower = row_gap(im, boxes[j - 1], boxes[j])
            before_last = row_gap(im, boxes[j - 2], boxes[j - 1])
            spaces.discard(j - 1)
            spaces.discard(j - 2)
            if before_lower >= WIDE_ROW_GAP and before_lower >= before_last:
                spaces.add(j - 1)
            elif before_last >= WIDE_ROW_GAP:
                spaces.add(j - 2)
            else:
                doubt.append(best[i:j] + "|" + best[j:])
        i = max(j, i + 1)
    return "".join(ch + (" " if k in spaces else "") for k, ch in enumerate(best)), doubt


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--content", required=True, help="an extracted content root")
    ap.add_argument("--sheets", default="proprietary/re/labels")
    ap.add_argument("--lang", default="e")
    ap.add_argument("--out", default="proprietary/mods/disc-names")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    a = ap.parse_args()
    tracks, xa = parse_tests(os.path.join(a.content, "language-" + a.lang, "frontend.bdat"))
    codes = stage_codes(a.content)
    titles = []   # (track, code, [pieces])
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(a.jobs) as pool:
        for t, sprites in enumerate(tracks):
            stage = xa[t] if t < len(xa) else -1
            code = codes.get(stage)
            if not code or not sprites:
                print("track %2d: %s" % (t, "no stage" if not code else "no label art"))
                continue
            ps = []
            for prim in sprites:
                sprite_pieces, advance = read_sprite(cut_sprite(a.sheets, prim), pool, tmp)
                for p in sprite_pieces:
                    p.advance = advance
                    choose_letters(p, advance)
                ps += sprite_pieces
            titles.append((t, code, ps))
    every = [p for _, _, ps in titles for p in ps]
    widths = letter_widths(every)   # a second choice with the letters' usual widths
    for p in every:
        choose_letters(p, p.advance, widths)
    rows = []
    for t, code, ps in titles:
        words, notes = [], []
        for p in ps:
            if not p.best:
                continue
            text, doubt = place_spaces(p)
            words.append(text)
            notes.append(" ".join("%s:%s" % kv for kv in p.vote))
            notes += ["check " + d for d in doubt]
        title = " ".join(words)
        print("track %2d %-5s %s   [%s]" % (t, code, title, "; ".join(notes)))
        if title:
            rows.append((code, title))
    os.makedirs(os.path.join(a.out, "data"), exist_ok=True)
    with open(os.path.join(a.out, "mod.bdat"), "w", encoding="utf-8") as f:
        f.write("# Written by tools/text/song_titles_ocr.py: game data, never commit.\n[mod]\nname = disc-names\n")
    with open(os.path.join(a.out, "data", "names.bdat"), "w", encoding="utf-8") as f:
        f.write("# The song titles read off the disc's BGM TEST labels by tools/text/song_titles_ocr.py: game data, never commit.\n\n")
        f.write("[songs: code title]\n")
        for code, title in rows:
            f.write('%-5s "%s"\n' % (code, title.replace('"', "'")))
    print("%d of %d titles written to %s" % (len(rows), len(tracks), os.path.join(a.out, "data", "names.bdat")))
    return 0


if __name__ == "__main__":
    sys.exit(main())
