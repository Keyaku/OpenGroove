#!/usr/bin/env python3
"""The main menu's idle layout, by running ADVER.DBI's own draw functions in the MIPS emulator (tools/stage/emu_floor.py machinery).

usage: adver_menu_layout.py   (reads proprietary/re/overlays/ADVER.bin and the battle RAM for the EXE's data)

Seeds the animation scalars the menu init stores (0x801a44c8 = 0x200, +2 = -8, +6 = -0x18), runs the intro state function
(0x8009de44) until the state byte reads idle, then runs the draw (0x8009efcc) for each cursor value and prints the SPRT
packets (x, y, uv, w, h, clut) and the selection-frame lines.  Structure only: rectangles, no art.  Material descriptors
are prefilled with sentinels (clut 0x100 + k, tpage k) so a sprite's clut tells the material k and the palette row.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from overlay_draw_emu import make, run, dump, s16  # noqa: E402


def main():
	mem = make(0x8009d6f4, state=0)
	mem.w(0x801a44c8, 0x200, 2); mem.w(0x801a44ca, 0xfff8, 2); mem.w(0x801a44ce, 0xffe8, 2)
	mem.w(0x801a44e0, 0x200, 2); mem.w(0x801a44e6, 0x10, 2)
	for _ in range(200):
		mem.w(0x80056d9c, 0x800c0000, 4)
		run(mem, 0x8009de44)
		if mem.rb(0x801a44da) == 1:
			break
	for cur in range(5):
		mem.w(0x801a44fc, cur, 2)
		mem.w(0x80056d9c, 0x800c0000, 4)
		prims, n = run(mem, 0x8009e494)
		print('cursor', cur)
		dump(mem, prims)
		for a, c in prims:
			if c == 0x40:
				print('LINE rgb', [mem.rb(a + 4 + i) for i in range(3)], [(s16(mem.r(a + 8 + 4 * i, 2)), s16(mem.r(a + 10 + 4 * i, 2))) for i in range(2)])


if __name__ == '__main__':
	main()
