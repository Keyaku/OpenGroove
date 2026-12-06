#!/usr/bin/env python3
"""The three background ("clear") colours of each stage overlay, read from the memory its setup fills.

usage: stage_clear_colours.py [STAGEE dir] [EXE path]   (defaults as stage_params.py)

Every stage overlay's per-frame function blends three colour words with `byte_blend` (EXE 0x8004ab30) by a progress value
that the score tier ramps (tier 1: 0..0x1000 blends colour 0 -> 1, tier 2: 0x1000..0x2000 blends 1 -> 2; FRIE:
decomp/overlay_stage_common.c). The call's argument addresses are found by decoding the lui/addiu pairs before the single
`jal byte_blend`; the colour words are read from the overlay image after the setup function has run (stage_params machinery).
Prints one line per stage: `id CODE c0 c1 c2` as 0x00BBGGRR words (the libgpu byte order, byte0 = R).
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(__file__))
import emu_floor as E  # noqa: E402
import stage_params as P  # noqa: E402

BYTE_BLEND = 0x8004ab30


def blend_arg_addresses(ov):
	"""Addresses loaded into a0 and a1 (and a2/a3 pointers) before the jal byte_blend in the overlay image."""
	n = len(ov) // 4
	words = struct.unpack('<%dI' % n, ov[:n * 4])
	target = 0x0c000000 | ((BYTE_BLEND >> 2) & 0x3ffffff)
	hits = [i for i, w in enumerate(words) if w == target]
	out = []
	for h in hits:
		regs = {}
		for i in range(max(0, h - 48), h):
			w = words[i]
			op, rs, rt, imm = w >> 26, (w >> 21) & 31, (w >> 16) & 31, w & 0xffff
			if op == 0x0f:                      # lui
				regs[rt] = imm << 16
			elif op == 0x09 and rs in regs and rt == rs:  # addiu rt, rt, imm
				v = imm - 0x10000 if imm & 0x8000 else imm
				regs[rt] = (regs[rt] + v) & 0xffffffff
		out.append({r: regs[r] for r in (4, 5) if r in regs})
	return out


def main():
	root = sys.argv[1] if len(sys.argv) > 1 else 'proprietary/re/overlays/stage/STAGEE'
	exe = open(sys.argv[2] if len(sys.argv) > 2 else 'proprietary/re/overlays/bin1/SCES_013.13', 'rb').read()
	for sid, code in enumerate(P.CODES):
		dfs = open(os.path.join(root, 'ST_%s.DFS' % code), 'rb').read()
		ov = E.overlay_from_dfs(dfs)
		mem, _ = P.setup_with_hook(exe, ov, sid)
		calls = blend_arg_addresses(ov)
		addrs = sorted({a for c in calls for a in c.values()})
		cols = ['%08x' % mem.r(a, 4) for a in addrs]
		print('%2d %-4s byte_blend calls %d, colour words at %s: %s' % (
			sid, code, len(calls), ' '.join('%#x' % a for a in addrs), ' '.join(cols)))


if __name__ == '__main__':
	main()
