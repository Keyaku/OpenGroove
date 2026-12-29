#!/usr/bin/env python3
"""Compare two builds (or two packs) by the pictures of the same autoplayed rounds.

Each side is an engine binary and the game data it reads (a pack, or a disc tree). For every stage, each side plays the
same round (--battle --single --autoplay best, the stage's own dancer against player 1) under a scratch settings file,
muted and off-screen, and engine/scripts/auto/ab_shots.lua shoots it at fixed battle ticks inside the debug freeze. A
round is the same simulation on every run, but a few pixels of a picture still depend on the run's draw history; each
side therefore plays every round RUNS times, the pixels that differ between a side's own runs are its noise, and only the
pixels that differ between the sides outside both sides' noise count. Each run's BUST_TRACE gives the round it played, and
the report says where a run's round parts from B's first run's (a build whose catch-up after a stall skips ticks plays
another round on a loaded machine: fewer --jobs then).

	tools/dev/ab_compare.py --a OLD_BIN:OLD.bustpak[:OLD_SCRIPTS] --b NEW_BIN:NEW.bustpak --out DIR [--stages HEAT,FRIE,...]
		[--ticks 250,750,...] [--preset 0|3 ...] [--runs 2] [--jobs 6] [--retries 2] [--speed N|max] [--speed-a ..] [--speed-b ..]

A side is BIN:DATA[:SCRIPTS], DATA a .bustpak or a disc tree, SCRIPTS the engine's scripts directory that side reads
(BUST_ENGINE_SCRIPTS; without it both sides read this tree's engine/scripts, so a change to a script needs it). --preset takes the graphics presets to run (0 the PS1 look, 3
ENHANCED; both by default). The report (also DIR/report.txt): per stage, preset and tick, the noise of each side, the
pixels A and B differ by outside it, the largest channel difference and the largest regions (x0, y0, x1, y1, pixels).
--speed runs both sides' rounds at the console's speed between the shots (back at 1 before each; a build without the
console's speed takes none: --speed-a / --speed-b set one side's); one binary on both sides at two speeds checks that the
speed plays the same round. Ticks a side did not reach (a round that ended) are listed as missing. Needs numpy, Pillow and scipy. Exits 1 when a
run failed, 0 otherwise: the differences are for reading, not a verdict.
"""
import argparse
import concurrent.futures as cf
import os
import re
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image
from scipy import ndimage

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ENGINE = os.path.join(ROOT, "engine")
SCRIPT = os.path.join(ENGINE, "scripts", "auto", "ab_shots.lua")
STAGES = "HEAT FRIE STRI HAM KERY SYOW HIRO PINK GAS KITY KAPO ROBO".split()


def side(arg):
	binary, _, rest = arg.partition(":")
	data, _, scripts = rest.partition(":")
	if not (binary and data):
		raise argparse.ArgumentTypeError("a side is BIN:DATA[:SCRIPTS]")
	return os.path.abspath(binary), os.path.abspath(data), os.path.abspath(scripts) if scripts else ""


def run_one(job):
	(name, binary, data, scripts, speed), stage, preset, k, ticks, out, timeout = job
	shots = os.path.join(out, f"{name}{k}", f"p{preset}", stage)
	os.makedirs(shots, exist_ok=True)
	with tempfile.TemporaryDirectory(prefix="ab_") as tmp:
		cfg = os.path.join(tmp, "c", "bust_a_groove")
		os.makedirs(cfg)
		settings = os.path.join(cfg, "settings.txt")
		with open(settings, "w") as f:
			f.write(f"preset {preset}\nvsync 0\nrender_hz 0\nshow_logos 0\nshow_intro 0\n")
		env = dict(os.environ, SDL_AUDIODRIVER="dummy", SDL_VIDEODRIVER="offscreen", XDG_CONFIG_HOME=os.path.join(tmp, "c"),
			XDG_DATA_HOME=os.path.join(tmp, "d"), XDG_STATE_HOME=os.path.join(tmp, "d"), XDG_RUNTIME_DIR=tmp,
			BUST_STRICT_DATA="1", BUST_AB_DIR=shots, BUST_AB_TICKS=",".join(map(str, ticks)), BUST_TRACE=os.path.join(tmp, "trace.tsv"))
		if speed and speed != "1":
			env["BUST_AB_SPEED"] = speed
		if scripts:
			env["BUST_ENGINE_SCRIPTS"] = scripts
		data_arg = ["--pack", data] if data.endswith(".bustpak") else ["--disc", data]
		cmd = [binary, *data_arg, "--settings", settings, "--battle", "--single", "--stage", stage, "--autoplay", "best",
			"--auto", SCRIPT]
		try:
			p = subprocess.run(cmd, cwd=ENGINE, env=env, capture_output=True, text=True, timeout=timeout)
			log, rc = p.stdout + p.stderr, p.returncode
		except subprocess.TimeoutExpired as e:
			log, rc = (e.stdout or b"").decode(errors="replace") + "\ntimeout", -1
		rounds = round_of(os.path.join(tmp, "trace.tsv"))
	with open(shots + ".log", "w") as f:
		f.write(log)
	stood = {}
	m = re.search(r"ab: (.*)", log)
	if m:
		for pair in m.group(1).split(","):
			w = pair.split()
			if len(w) == 2:
				stood[int(w[0])] = int(w[1])
	ok = rc == 0 and "FAIL" not in log and "DATA PROBLEM" not in log
	return name, stage, preset, k, ok, stood, rounds


def round_of(path):
	"""The round as played: per battle tick, the dancers' commands and places and the score (BUST_TRACE's first line at
	the tick; drawn values left out)."""
	out = {}
	if not os.path.exists(path):
		return out
	with open(path, errors="replace") as f:
		for line in f:
			d = dict(kv.split("=", 1) for kv in line.rstrip("\n").split("\t") if "=" in kv)
			if d.get("screen") == "battle" and "tick" in d:
				out.setdefault(int(d["tick"]), (d.get("p0"), d.get("p1"), d.get("score")))
	return out


def parted(r, ref):
	"""The first tick both traced where round r differs from ref, None when it never does."""
	for t in sorted(set(r) & set(ref)):
		if r[t] != ref[t]:
			return t
	return None


def load(path):
	if not os.path.exists(path):
		return None
	return np.asarray(Image.open(path).convert("RGB"), dtype=np.int16)


def regions(mask, n=5):
	lab, _ = ndimage.label(ndimage.binary_dilation(mask, iterations=4))
	out = []
	for s in ndimage.find_objects(lab):
		px = int(mask[s].sum())
		if px:
			out.append((px, s[1].start, s[0].start, s[1].stop, s[0].stop))
	out.sort(reverse=True)
	return [f"{x0},{y0},{x1},{y1}:{px}" for px, x0, y0, x1, y1 in out[:n]]


def main():
	ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
	ap.add_argument("--a", type=side, required=True)
	ap.add_argument("--b", type=side, required=True)
	ap.add_argument("--out", required=True)
	ap.add_argument("--stages", default=",".join(STAGES))
	ap.add_argument("--ticks", default=",".join(str(t) for t in range(250, 6000, 500)))
	ap.add_argument("--preset", type=int, nargs="+", default=[0, 3])
	ap.add_argument("--runs", type=int, default=2)
	ap.add_argument("--jobs", type=int, default=6)
	ap.add_argument("--timeout", type=int, default=600)
	ap.add_argument("--speed", default=None)
	ap.add_argument("--speed-a", default=None)
	ap.add_argument("--speed-b", default=None)
	ap.add_argument("--retries", type=int, default=2, help="a run whose round parts from B's first is played again alone")
	o = ap.parse_args()
	out = os.path.abspath(o.out)
	ticks = sorted({int(t) for t in o.ticks.split(",") if t})
	stages = [s for s in o.stages.split(",") if s]
	sides = (("a", *o.a, o.speed_a or o.speed), ("b", *o.b, o.speed_b or o.speed))
	jobs = [(sd, st, pr, k, ticks, out, o.timeout) for st in stages for pr in o.preset for k in range(o.runs) for sd in sides]
	results, rounds, failed = {}, {}, []
	with cf.ThreadPoolExecutor(o.jobs) as ex:
		for name, st, pr, k, ok, stood, rnd in ex.map(run_one, jobs):
			results[(name, st, pr, k)] = stood
			rounds[(name, st, pr, k)] = rnd
			if not ok:
				failed.append(f"{name}{k} p{pr} {st}")
			print(f"ran {name}{k} p{pr} {st}: {'ok' if ok else 'FAILED'}, {len(stood)} shots", file=sys.stderr, flush=True)
	# a round that parts from B's first (a stall the build's catch-up skipped ticks over) is played again, one run at a time
	for attempt in range(o.retries):
		again = [j for j in jobs if (j[0][0], j[1], j[2], j[3]) != ("b", j[1], j[2], 0)
			and parted(rounds.get((j[0][0], j[1], j[2], j[3]), {}), rounds.get(("b", j[1], j[2], 0), {})) is not None]
		for j in again:
			name, st, pr, k, ok, stood, rnd = run_one(j)
			results[(name, st, pr, k)], rounds[(name, st, pr, k)] = stood, rnd
			print(f"ran again {name}{k} p{pr} {st}: round {'same' if parted(rnd, rounds.get(('b', st, pr, 0), {})) is None else 'parts'}",
				file=sys.stderr, flush=True)

	lines = [f"A {o.a[0]} on {o.a[1]}, speed {sides[0][4] or 1}", f"B {o.b[0]} on {o.b[1]}, speed {sides[1][4] or 1}",
		f"runs per side {o.runs}", ""]
	lines.append("stage preset: the round each run played against B's first run (a run that parts plays another round from that tick: its")
	lines.append("pictures after it differ for that reason alone)")
	lines.append("stage preset tick: noise A, noise B | A/B outside the noise: pixels, max, regions (x0,y0,x1,y1:px)")
	for st in stages:
		for pr in o.preset:
			ref = rounds.get(("b", st, pr, 0), {})
			marks = []
			for name in ("a", "b"):
				for k in range(o.runs):
					if (name, k) == ("b", 0):
						continue
					t = parted(rounds.get((name, st, pr, k), {}), ref)
					marks.append(f"{name.upper()}{k} {'same' if t is None else f'parts at tick {t}'}")
			lines.append(f"{st} p{pr} rounds: " + ", ".join(marks))
			for t in ticks:
				pics = {}
				for name in ("a", "b"):
					pics[name] = []
					for k in range(o.runs):
						if results.get((name, st, pr, k), {}).get(t) == t:
							pics[name].append(load(os.path.join(out, f"{name}{k}", f"p{pr}", st, f"{t}.png")))
					pics[name] = [p for p in pics[name] if p is not None]
				if not pics["a"] or not pics["b"]:
					if pics["a"] or pics["b"]:
						lines.append(f"{st} p{pr} {t}: missing on {'A' if not pics['a'] else 'B'}")
					continue
				shape = pics["a"][0].shape
				if any(p.shape != shape for p in pics["a"] + pics["b"]):
					lines.append(f"{st} p{pr} {t}: sizes differ {[p.shape[:2] for p in pics['a'] + pics['b']]}")
					continue
				noise = {}
				for name in ("a", "b"):
					m = np.zeros(shape[:2], bool)
					for p in pics[name][1:]:
						m |= np.abs(p - pics[name][0]).max(axis=2) > 0
					noise[name] = m
				d = np.abs(pics["a"][0] - pics["b"][0]).max(axis=2)
				real = (d > 0) & ~noise["a"] & ~noise["b"]
				n = int(real.sum())
				lines.append(f"{st} p{pr} {t}: {int(noise['a'].sum())}, {int(noise['b'].sum())} | {n}"
					+ (f", max {int(d[real].max())}, {' '.join(regions(real))}" if n else ""))
	if failed:
		lines += ["", "failed runs (logs beside their shots): " + "; ".join(failed)]
	text = "\n".join(lines) + "\n"
	os.makedirs(out, exist_ok=True)
	with open(os.path.join(out, "report.txt"), "w") as f:
		f.write(text)
	print(text)
	return 1 if failed else 0


if __name__ == "__main__":
	sys.exit(main())
