#!/usr/bin/env python3
"""Check decomp/symbols/*.tsv for consistency.

Reports (a) addresses carrying more than one distinct name and (b) names
used for more than one address.  Exits 1 if any remain.

Usage: python3 tools/decomp/symbols_check.py [symbols_dir]
"""
import glob
import os
import sys
from collections import defaultdict


def main():
	root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "decomp", "symbols")
	if len(sys.argv) > 1:
		root = sys.argv[1]
	by_addr = defaultdict(list)
	by_name = defaultdict(list)
	for path in sorted(glob.glob(os.path.join(root, "*.tsv"))):
		tag = os.path.basename(path)
		with open(path) as fh:
			for ln, line in enumerate(fh, 1):
				if not line.strip() or line.startswith("#"):
					continue
				cols = line.rstrip("\n").split("\t")
				if len(cols) < 2:
					continue
				addr, name = cols[0].lower(), cols[1]
				by_addr[addr].append((name, "%s:%d" % (tag, ln)))
				by_name[name].append((addr, "%s:%d" % (tag, ln)))
	bad = 0
	for addr, rows in sorted(by_addr.items()):
		if len({n for n, _ in rows}) > 1:
			bad += 1
			print("ADDR %s: %s" % (addr, ", ".join("%s (%s)" % r for r in rows)))
	for name, rows in sorted(by_name.items()):
		if len({a for a, _ in rows}) > 1:
			bad += 1
			print("NAME %s: %s" % (name, ", ".join("%s (%s)" % r for r in rows)))
	print("%d problem(s)" % bad)
	return 1 if bad else 0


if __name__ == "__main__":
	sys.exit(main())
