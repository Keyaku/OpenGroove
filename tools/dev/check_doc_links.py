#!/usr/bin/env python3
"""Checks that the references to the docs resolve, in the docs and in the sources.

A reference is any path to a markdown file in a tracked text file (markdown, C, Lua, Python, shell, CMake, Makefile, YAML). It
resolves when a file exists at that path relative to the referring file, the repository root, `.claude/docs/`, `.claude/docs/engine/` or `docs/manual/`, or
when the name (with its last directories) matches exactly one tracked document. A path followed by a quoted heading
(`.claude/docs/engine/MENUS.md "SAVES"`) also needs a heading, or a bold lead-in at the start of a line or bullet, that contains the
quoted words.

  .venv/bin/python tools/dev/check_doc_links.py [ROOT]

Exit status 1 when a reference is broken. Files under proprietary/, third_party/, build/ and dist/ are not read.
"""
import os
import re
import subprocess
import sys

REF = re.compile(r"(?<![\w/.-])((?:\.\./|\./)*[A-Za-z0-9_][A-Za-z0-9_./-]*\.md)\b(?:\s*(?:§\s*)?\"([^\"\n]{2,80})\")?")
TEXT = (".md", ".c", ".h", ".m", ".lua", ".py", ".sh", ".txt", ".yml", ".yaml", ".cmake", ".bdat", "Makefile")
SKIP = ("proprietary/", "third_party/", "build/", "dist/")
EXTERNAL = ("OFL.md", "LICENSE.md", "README.md", "notes.md", "CLAUDE.local.md")   # untracked or outside the docs


def tracked(root):
    out = subprocess.run(["git", "-C", root, "ls-files"], capture_output=True, text=True).stdout.split("\n")
    return [p for p in out if p and not p.startswith(SKIP) and "/third_party/" not in p]


def headings(path, cache):
    if path not in cache:
        try:
            lines = open(path, encoding="utf-8").read().split("\n")
        except OSError:
            lines = []
        heads = [l.lstrip("#").strip() for l in lines if l.startswith("#")]
        heads += [m.group(1) for l in lines for m in [re.match(r"^\s*(?:[-*]\s+)?\*\*(.+?)\*\*", l)] if m]   # bold lead-ins
        cache[path] = [re.sub(r"[`*_]", "", h).lower() for h in heads]
    return cache[path]


def resolve(root, docs, ref, here):
    ref = ref.lstrip("./") if ref.startswith("./") else ref
    for base in (os.path.dirname(here), root, os.path.join(root, ".claude", "docs"), os.path.join(root, ".claude", "docs", "engine"), os.path.join(root, "docs", "manual")):
        p = os.path.normpath(os.path.join(base, ref))
        if os.path.isfile(p):
            return p
    tail = ref.split("../")[-1]
    hits = [d for d in docs if d == tail or d.endswith("/" + tail)]
    return os.path.join(root, hits[0]) if len(hits) == 1 else None


def main():
    here = os.path.dirname(os.path.realpath(__file__))
    root = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else subprocess.run(
        ["git", "-C", here, "rev-parse", "--show-toplevel"], capture_output=True, text=True).stdout.strip()
    files = tracked(root)
    docs = [p for p in files if p.endswith(".md")]
    cache, bad, checked = {}, [], 0
    for rel in files:
        if not rel.endswith(TEXT):
            continue
        path = os.path.join(root, rel)
        try:
            text = open(path, encoding="utf-8").read()
        except (OSError, UnicodeDecodeError):
            continue
        for m in REF.finditer(text):
            ref, section = m.group(1), m.group(2)
            if ref in EXTERNAL or ref.startswith("http"):
                continue
            checked += 1
            line = text.count("\n", 0, m.start()) + 1
            target = resolve(root, docs, ref, path)
            if not target:
                bad.append("%s:%d: %s" % (rel, line, ref))
                continue
            if section:
                want = re.sub(r"[`*_]", "", section).lower()
                if not any(want in h for h in headings(target, cache)):
                    bad.append('%s:%d: %s "%s" (no such heading)' % (rel, line, ref, section))
    print("%d references checked" % checked)
    for b in bad:
        print("  BROKEN  " + b)
    print("ALL OK" if not bad else "%d broken" % len(bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
