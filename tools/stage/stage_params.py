#!/usr/bin/env python3
"""Per-stage overlay parameters, recovered by running each stage overlay's setup fn (emu_floor machinery).

usage: stage_params.py [STAGEE dir] [EXE path]   (defaults: the unpacked ISO tree under proprietary/re/overlays/)

For each of the 12 stages (id order HEAT..ROBO) prints: the DBI header words (copy size, zero size, tag), the
overlay's setup / per-frame entry (EXE tables 0x8005901c / 0x80056dd0), the scene_lights_set (0x8002ad70)
arguments the setup passes (colour words, three 0x20-byte colour matrices, nine SVECTOR eulers), and the
floor grid shape.  Structure and numeric lighting parameters only; no art.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(__file__))
import emu_floor as E  # noqa: E402

LIGHTS = 0x8002ad70
CODES = [c for c, _ in sorted(E.STAGE_IDS.items(), key=lambda kv: kv[1])]


def setup_with_hook(exe, overlay, sid):
	mem = E.Mem()
	mem.load_image(E.EXE_BASE, exe[E.EXE_FILE_OFF:])
	mem.load_image(E.OVL_BASE, overlay)
	desc = mem.r(E.DESC_TBL + sid * 4, 4)
	for k in range(16):
		mem.w(desc + 0x30 * k + 0x14, 0x100 + k, 2)
		mem.w(desc + 0x30 * k + 0x16, k, 2)
	cpu = E.Cpu(mem)
	cpu.pc = mem.r(E.SETUP_TBL + sid * 4, 4)
	cpu.r[4] = E.BUF_ADDR
	cpu.r[29] = E.STACK_TOP
	cpu.r[31] = E.RETURN_SENTINEL
	lights = None
	n = 0
	end = E.OVL_BASE + len(overlay)
	while cpu.pc != E.RETURN_SENTINEL and n < 20_000_000:
		if cpu.pc == LIGHTS and lights is None:
			lights = (cpu.r[4], cpu.r[5], cpu.r[6])
		if cpu.pc in E.SETPOLY:
			ln, code = E.SETPOLY[cpu.pc]
			mem.wb(cpu.r[4] + 3, ln)
			mem.wb(cpu.r[4] + 7, code)
			cpu.pc = cpu.r[31]
			continue
		if E.EXE_BASE <= cpu.pc < E.OVL_BASE:
			cpu.r[2] = 0
			cpu.pc = cpu.r[31]
			continue
		if not E.OVL_BASE <= cpu.pc < end:
			break
		cpu.step()
		n += 1
	return mem, lights


def main():
	root = sys.argv[1] if len(sys.argv) > 1 else 'proprietary/re/overlays/stage/STAGEE'
	exe = open(sys.argv[2] if len(sys.argv) > 2 else 'proprietary/re/overlays/bin1/SCES_013.13', 'rb').read()
	for sid, code in enumerate(CODES):
		dfs = open(os.path.join(root, 'ST_%s.DFS' % code), 'rb').read()
		off, size = struct.unpack_from('<II', dfs, 8)
		e = dfs[off:off + size]
		copy, zero, tag = struct.unpack_from('<III', e, 4)
		ov = E.overlay_from_dfs(dfs)
		mem, lights = setup_with_hook(exe, ov, sid)
		setup = struct.unpack_from('<I', exe, E.SETUP_TBL - E.EXE_BASE + E.EXE_FILE_OFF + 4 * sid)[0]
		frame = struct.unpack_from('<I', exe, E.FRAME_TBL - E.EXE_BASE + E.EXE_FILE_OFF + 4 * sid)[0]
		print('stage %d %s: copy %#x zero %#x tag %#x setup %#x frame %#x' % (sid, code, copy, zero, tag, setup, frame))
		if lights:
			c, m, eu = lights
			print('  scene_lights_set colours %#x matrices %#x eulers %#x' % lights)
			print('  colours', ' '.join('%08x' % mem.r(c + 4 * i, 4) for i in range(3)))
			for i in range(3):
				print('  matrix%d' % i, ' '.join('%d' % E._s16(mem.r(m + 0x20 * i + 2 * j, 2)) for j in range(9)),
					'trans', ' '.join('%d' % E._s32(mem.r(m + 0x20 * i + 0x14 + 4 * j, 4)) for j in range(3)))
			for i in range(3):
				print('  euler%d' % i, ' '.join(' '.join('%d' % E._s16(mem.r(eu + 0x18 * i + 8 * k + 2 * j, 2)) for j in range(3)) + ' |' for k in range(3)))
		else:
			print('  scene_lights_set: not reached')
		g = E.emulate_floor(exe, ov, sid)
		print('  floor grid %dx%d prims %d%s' % (g.rows, g.cols, len(g.prims), ' FAULT ' + g.fault if g.fault else ''))


if __name__ == '__main__':
	main()
