#!/bin/sh
# Syntax-check every reconstructed source, as both editions: decomp/check.sh
# (PAL SCES_013.13 by default; -DBUST_NTSC_U selects the NTSC-U SCUS_942.63 blocks, decomp/README.md "Editions").
cd "$(dirname "$0")/.." || exit 1
rc=0
for edition in "" "-DBUST_NTSC_U"; do
	for f in decomp/*.c; do
		cc -std=c11 -fsyntax-only -Wall -Wno-unused-function -Wno-unused-variable $edition -Idecomp "$f" || rc=1
	done
done
exit $rc
