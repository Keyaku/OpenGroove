#!/usr/bin/env python3
"""pack_unused.py: the entries of a pack that no run fetched.

    BUST_PACK_LOG=LOG engine/build/bust_a_groove --pack GAME.bustpak ...     (each run appends the names it fetched)
    BUST_PACK_LOG=LOG make test DISC=TREE                                    (runs on a disc tree count too: the archives' entries)
    tools/dev/pack_unused.py GAME.bustpak LOG [LOG ...] [--names] [--depth N]

Lists the pack (engine/build/bustpack list), takes out every name a log holds, and prints what is left by directory
and extension: the count and the raw size (--depth 2 by tree alone). --names prints each entry. An entry is unused only as far as the runs went:
every screen, mode, stage, dancer and language has to be covered before a group is called dead.
"""
import argparse
import collections
import os
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
BUSTPACK = os.path.join(HERE, "..", "..", "engine", "build", "bustpack")


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("pack")
	ap.add_argument("logs", nargs="+")
	ap.add_argument("--names", action="store_true")
	ap.add_argument("--depth", type=int, default=0, help="group by the first N parts of the path (0: by the whole directory)")
	a = ap.parse_intermixed_args()
	entries = {}
	for line in subprocess.check_output([BUSTPACK, "list", a.pack], text=True).splitlines():
		f = line.split(None, 2)
		if len(f) == 3 and f[1].isdigit():
			entries[f[2]] = int(f[1])
	used = set()
	for log in a.logs:
		used.update(l.rstrip("\n") for l in open(log))
	def stem(name):   # a tree's log names an archive's entry without its extension: arc/TREE/FILE/012
		head, _, last = name.rpartition("/")
		return head + "/" + last.split(".", 1)[0]
	left = {n: s for n, s in entries.items() if n not in used and stem(n) not in used}
	groups = collections.defaultdict(lambda: [0, 0])
	for name, size in left.items():
		parts = name.split("/")
		ext = parts[-1].rsplit(".", 1)[-1] if "." in parts[-1] else "-"
		g = groups[("/".join(parts[:a.depth] if a.depth else parts[:-1]), ext)]
		g[0] += 1
		g[1] += size
	total = sum(entries.values())
	print("%d of %d entries fetched; not fetched: %d entries, %.1f MB of %.1f MB raw" % (
		len(entries) - len(left), len(entries), len(left), sum(left.values()) / 1e6, total / 1e6))
	for (d, ext), (n, size) in sorted(groups.items(), key=lambda kv: -kv[1][1]):
		print("%9.2f MB %5d  %s/*.%s" % (size / 1e6, n, d, ext))
	if a.names:
		for name in sorted(left):
			print(name)


if __name__ == "__main__":
	main()
