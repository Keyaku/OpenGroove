#!/usr/bin/env python3
"""Per-stage census of the primitives each stage overlay's per-frame draw function emits (emu_floor.run_sky machinery,
run on the FRIE battle RAM so the camera is FRIE's).  Structure only: prim kind, VRAM tpage and CLUT per prim, counts.

usage: frame_prim_scan.py [STAGEE dir] [battle RAM]   (defaults: proprietary/re/overlays/stage/STAGEE, proprietary/re/SCES01313_battle_ram.bin)
"""
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
import emu_floor as E  # noqa: E402


def main():
	root = sys.argv[1] if len(sys.argv) > 1 else 'proprietary/re/overlays/stage/STAGEE'
	ram = open(sys.argv[2] if len(sys.argv) > 2 else 'proprietary/re/SCES01313_battle_ram.bin', 'rb').read()
	ram = ram + bytes(max(0, 0x200000 - len(ram)))
	for code, sid in sorted(E.STAGE_IDS.items(), key=lambda kv: kv[1]):
		dfs = open(os.path.join(root, 'ST_%s.DFS' % code), 'rb').read()
		mem, addrs, fault, _ = E.run_sky(ram, E.overlay_from_dfs(dfs), sid, E.dfs_tim_descriptors(dfs))
		cnt = collections.Counter()
		for a, c in addrs:
			cb = c & 0xfc
			if cb in (0x2c, 0x3c):
				uvo = 0x0c if cb == 0x2c else 0x10
				tp = mem.r(a + (0x16 if cb == 0x2c else 0x1c), 2)
				cnt[(hex(cb), 'tpage', tp & 0x1f, 'clut', mem.r(a + uvo + 2, 2))] += 1
			else:
				cnt[hex(cb)] += 1
		print(code, sid, len(addrs), 'prims', 'FAULT %s' % fault if fault else '')
		for k, v in sorted(cnt.items(), key=str):
			print('   ', k, v)


if __name__ == '__main__':
	main()
