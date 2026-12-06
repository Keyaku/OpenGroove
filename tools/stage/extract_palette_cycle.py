#!/usr/bin/env python3
"""Recover a stage's palette-cycling / texel-animation schedule (structure only).

Mechanism: the stage overlay's
per-frame fn animates VRAM with libgpu MoveImage (EXE `0x8004d198`,
`MoveImage(RECT *src, int dst_x, int dst_y)`) in two flavours:

- CLUT cycling: 16x1 copies of a source CLUT row (often from a CLUT-only bank
  TIM) onto a fixed "live" row that the stage prims' flag-b1 matidx references.
- texel animation: small image-rect copies inside/between TIM image areas
  (sprite-frame swaps, e.g. STRI's animated sign, HAM's window lights).

This tool statically emulates setup + N frame passes per stage (emu_floor Cpu,
stub-all-EXE regime) with the full TIM descriptor structs prefilled from the
DFS TIM headers (clut rect @+0x20, image rect @+0x28 — the loader-written
fields the cyclers read) and the vsync tick `0x80077540` = 2 (live-RAM value;
drives the countdown-timer cyclers, e.g. SYOW), advancing FRAME_CTR per frame.
Every MoveImage is logged and classified against the DFS TIM rects.

Output is pure structure (frame numbers, TIM indices, CLUT rows, VRAM rects)
— no asset content. Default prints a table; --json writes the schedule.

Usage: python tools/stage/extract_palette_cycle.py CODE [--frames N] [--json OUT]
       python tools/stage/extract_palette_cycle.py --all
"""
import argparse
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import emu_floor as ef

MOVEIMAGE = 0x8004d198  # libgpu MoveImage(RECT *src, int x, int y)
TICK = 0x80077540       # per-frame vsync delta (2 at 30 fps in the battle RAM)
SCORE_TIER = 0x8006876c  # score-tier byte: 0 / 1 (>=15000) / 2 (>=45000 pts)
SCORE_TIER_PREV = 0x80097a28  # prev-frame copy, written by the EXE frame caller
STAGE_IDS = {"HEAT": 0, "STRI": 1, "FRIE": 2, "HAM": 3, "KERY": 4, "SYOW": 5,
	"PINK": 6, "KITY": 7, "HIRO": 8, "GAS": 9, "KAPO": 10, "ROBO": 11}


def tim_rects(dfs):
	"""Per TIM in DFS order: dict with clut/image VRAM rects (halfword units)."""
	out = []
	n = struct.unpack_from("<I", dfs, 4)[0]
	for i in range(n):
		eo = struct.unpack_from("<I", dfs, 8 + 8 * i)[0]
		if dfs[eo:eo + 4] != b"\x10\x00\x00\x00":
			continue
		flags = struct.unpack_from("<I", dfs, eo + 4)[0]
		o = eo + 8
		cx = cy = cw = ch = 0
		if flags & 8:
			cl, cx, cy, cw, ch = struct.unpack_from("<IHHHH", dfs, o)
			o += cl
		_, px, py, pw, ph = struct.unpack_from("<IHHHH", dfs, o)
		out.append({"res": i, "clut": (cx, cy, cw, ch), "img": (px, py, pw, ph)})
	return out


def trace_moves(exe, dfs, stage_id, nframes, tier2_at=None):
	"""Emulate setup + nframes frame passes; return raw MoveImage log.

	tier2_at: if set, drive the score-tier byte 0x8006876c to 2 from that
	frame on (with the EXE caller's prev-copy to 0x80097a28 each frame) —
	fires the event-gated cyclers (KAPO transition-to-2, KERY tier-2 counter).
	"""
	overlay = ef.overlay_from_dfs(dfs)
	mem = ef.Mem()
	mem.load_image(ef.EXE_BASE, exe[ef.EXE_FILE_OFF:])
	mem.load_image(ef.OVL_BASE, overlay)
	desc = mem.r(ef.DESC_TBL + stage_id * 4, 4)
	for k, t in enumerate(tim_rects(dfs)):
		cx, cy, cw, ch = t["clut"]
		px, py, pw, ph = t["img"]
		d = desc + 0x30 * k
		mem.w(d + 0x14, (cy << 6) | (cx >> 4), 2)
		mem.w(d + 0x16, (px // 64) | ((py // 256) << 4), 2)
		for off, v in ((0x20, cx), (0x22, cy), (0x24, cw), (0x26, ch),
				(0x28, px), (0x2a, py), (0x2c, pw), (0x2e, ph)):
			mem.w(d + off, v, 2)
	cpu = ef.Cpu(mem)
	moves = []

	def run_one(entry, a0, fr):
		cpu.pc = entry
		cpu.r[4] = a0
		cpu.r[29] = ef.STACK_TOP
		cpu.r[31] = ef.RETURN_SENTINEL
		n = 0
		while cpu.pc != ef.RETURN_SENTINEL:
			if cpu.pc in ef.SETPOLY:
				ln, cd = ef.SETPOLY[cpu.pc]
				mem.wb(cpu.r[4] + 3, ln)
				mem.wb(cpu.r[4] + 7, cd)
				cpu.pc = cpu.r[31]
				continue
			if cpu.pc == MOVEIMAGE:
				r = cpu.r[4]
				sx, sy, w, h = struct.unpack("<4h", bytes(mem.rb(r + j) for j in range(8)))
				moves.append((fr, sx, sy, w, h,
					ef._s16(cpu.r[5] & 0xffff), ef._s16(cpu.r[6] & 0xffff)))
				cpu.r[2] = 0
				cpu.pc = cpu.r[31]
				continue
			if ef.EXE_BASE <= cpu.pc < ef.OVL_BASE:
				cpu.r[2] = 0
				cpu.pc = cpu.r[31]
				continue
			if not ef.OVL_BASE <= cpu.pc < ef.OVL_BASE + len(overlay):
				return "pc left overlay %#x" % cpu.pc
			cpu.step()
			n += 1
			if n > 20_000_000:
				return "budget"
		return None

	fault = run_one(mem.r(ef.SETUP_TBL + stage_id * 4, 4), ef.BUF_ADDR, -1)
	if fault:
		print("  setup fault: %s" % fault, file=sys.stderr)
	frame_entry = mem.r(ef.FRAME_TBL + stage_id * 4, 4)
	ssp = mem.r(0x80097a2c, 4)
	mem.w(TICK, 2, 4)
	for fr in range(nframes):
		mem.w(ef.FRAME_CTR, fr, 4)
		if tier2_at is not None:
			mem.wb(SCORE_TIER, 2 if fr >= tier2_at else 0)
		fault = run_one(frame_entry, ssp, fr)
		if fault and fr < 2:
			print("  frame%d fault: %s" % (fr, fault), file=sys.stderr)
		mem.wb(SCORE_TIER_PREV, mem.rb(SCORE_TIER))
	return moves


def classify(moves, tims):
	"""Tag each move as clut (src+dst resolve to CLUT rows) or texel (image rects)."""
	clut_at, img_of = {}, []
	for k, t in enumerate(tims):
		cx, cy, cw, ch = t["clut"]
		for r in range(ch):
			clut_at[(cx, cy + r)] = (k, r)
		img_of.append(t["img"])

	def in_img(x, y):
		for k, (px, py, pw, ph) in enumerate(img_of):
			if pw and px <= x < px + pw and py <= y < py + ph:
				return (k, x - px, y - py)
		return None

	out = []
	for fr, sx, sy, w, h, dx, dy in moves:
		s, d = clut_at.get((sx, sy)), clut_at.get((dx, dy))
		if s and d and w == 16 and h >= 1:
			out.append({"frame": fr, "kind": "clut", "rows": h,
				"src_tim": s[0], "src_row": s[1], "dst_tim": d[0], "dst_row": d[1]})
		else:
			si, di = in_img(sx, sy), in_img(dx, dy)
			out.append({"frame": fr, "kind": "texel",
				"src": [sx, sy, w, h], "dst": [dx, dy],
				"src_tim": si and si[0], "src_off": si and si[1:],
				"dst_tim": di and di[0], "dst_off": di and di[1:]})
	return out


def report(code, sched):
	from collections import defaultdict
	print("== %s: %d MoveImage calls" % (code, len(sched)))
	per = defaultdict(list)
	for e in sched:
		if e.get("trigger"):
			if e["kind"] == "clut":
				print("  EVENT %s: live t%d row %d <- t%d r%d, +%df after trigger"
					% (e["trigger"], e["dst_tim"], e["dst_row"], e["src_tim"],
						e["src_row"], e["frames_after_trigger"]))
			else:
				print("  EVENT %s: texel dst t%s @%s <- t%s %s, +%df after trigger"
					% (e["trigger"], e["dst_tim"], tuple(e["dst"]), e["src_tim"],
						tuple(e["src"]), e["frames_after_trigger"]))
			continue
		if e["kind"] == "clut":
			per[("clut", e["dst_tim"], e["dst_row"])].append((e["frame"], e["src_tim"], e["src_row"]))
		else:
			per[("texel", e["dst_tim"], tuple(e["dst"]))].append((e["frame"], e["src_tim"], tuple(e["src"])))
	for key in sorted(per, key=str):
		lst = per[key]
		frames = [f for f, _, _ in lst]
		period = frames[1] - frames[0] if len(frames) > 1 else None
		if key[0] == "clut":
			srcs = ["t%s r%s" % (t, r) for _, t, r in lst[:16]]
			nrows = max(e.get("rows", 1) for e in sched if e["kind"] == "clut"
				and (e["dst_tim"], e["dst_row"]) == key[1:])
			if nrows > 1:
				srcs = ["%s (%d rows)" % (s, nrows) for s in srcs]
			print("  clut: live t%d row %d <- %d moves (first@f%d, step %s): %s%s"
				% (key[1], key[2], len(lst), frames[0], period, ", ".join(srcs),
					" ..." if len(lst) > 16 else ""))
		else:
			srcs = ["(%d,%d %dx%d)" % s for _, _, s in lst[:8]]
			print("  texel: dst t%s @%s <- %d moves (first@f%d, step %s): %s%s"
				% (key[1], key[2], len(lst), frames[0], period, ", ".join(srcs),
					" ..." if len(lst) > 8 else ""))


def main():
	ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
	ap.add_argument("code", nargs="?", help="stage code (HEAT..ROBO)")
	ap.add_argument("--all", action="store_true")
	ap.add_argument("--frames", type=int, default=600)
	ap.add_argument("--tier2-at", type=int, default=1,
		help="frame at which the event pass drives the score-tier byte to 2")
	ap.add_argument("--json", help="write schedule JSON (per stage dict)")
	ap.add_argument("--disc", default="proprietary/disc/pal")
	args = ap.parse_args()
	exe = open(os.path.join(args.disc, "SCES_013.13"), "rb").read()
	codes = sorted(STAGE_IDS) if args.all else [args.code.upper()]
	result = {}
	for code in codes:
		dfs = open(os.path.join(args.disc, "STAGEE", "ST_%s.DFS" % code), "rb").read()
		tims = tim_rects(dfs)
		moves = trace_moves(exe, dfs, STAGE_IDS[code], args.frames)
		sched = classify(moves, tims)
		# second pass with the score-tier event driven: moves whose shape is
		# absent from the baseline are event-gated (KAPO/KERY)
		seen = {json.dumps({k: v for k, v in e.items() if k != "frame"}, sort_keys=True)
			for e in sched}
		ev = classify(trace_moves(exe, dfs, STAGE_IDS[code], args.frames,
			tier2_at=args.tier2_at), tims)
		for e in ev:
			sig = json.dumps({k: v for k, v in e.items() if k != "frame"}, sort_keys=True)
			if sig not in seen:
				e["trigger"] = "score_tier2"
				e["frames_after_trigger"] = e.pop("frame") - args.tier2_at
				sched.append(e)
		report(code, sched)
		result[code] = sched
	if args.json:
		with open(args.json, "w") as f:
			json.dump(result, f, indent=1)
		print("wrote %s" % args.json)


if __name__ == "__main__":
	main()
