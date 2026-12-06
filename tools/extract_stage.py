#!/usr/bin/env python3
"""One-shot stage extractor for Bust a Groove (EU) — the front door.

Mirrors tools/extract_character.py for the STAGEE tree: given a stage (or character)
code, unpack ST_<CODE>.DFS, locate the walker/mesh entry (the same node/walker
container as the character entry0 — found by walking each .bin candidate to a
byte-exact end), and run tools/stage/extract_stage_mesh.py to produce a glTF
.glb + per-TIM colour-correct baked atlas PNGs (+ audio WAVs).

There are 12 stage DFS for 14 dancers: the doubles reuse their counterpart's
stage (PET -> SYOW's ST_SYOW, SHOP -> HAM's ST_HAM).
Locale scope: STAGEE (English) only.

Usage:
    extract_stage.py FRIE            # one stage
    extract_stage.py --all           # all 12 stages
"""

import argparse
import glob
import hashlib
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "formats"))
from disc_image import resolve_disc  # noqa: E402

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(TOOLS)
DISC = os.path.join(ROOT, "proprietary/disc/pal")
EXTRACTED = os.path.join(ROOT, "proprietary/extracted")

STAGES = ("FRIE", "GAS", "HAM", "HEAT", "HIRO", "KAPO", "KERY", "KITY",
	"PINK", "ROBO", "STRI", "SYOW")
# dancers without an own stage -> the stage they play on
ALIASES = {"PET": "SYOW", "SHOP": "HAM"}


def run(argv):
	print("+ " + " ".join(argv))
	subprocess.run(argv, check=True)


def unpack(dfs, outdir):
	if os.path.isdir(outdir) and os.listdir(outdir):
		print("already unpacked: %s" % outdir)
		return
	run([sys.executable, os.path.join(TOOLS, "formats", "dfs_unpack.py"), dfs, "-o", outdir])


def dedup_log(lines):
	"""Append dedup decisions to the single run log logs/audio_dedup.log."""
	ldir = os.path.join(ROOT, "logs")
	os.makedirs(ldir, exist_ok=True)
	with open(os.path.join(ldir, "audio_dedup.log"), "a") as f:
		f.write("\n".join(lines) + "\n")


def build_shared_audio_index():
	"""Cluster every stage WAV across all 12 stage DFS into same-take groups
	(audio_dedup.cluster: exact hash + near-duplicate PCM correlation).

	Returns (byhash, shared): byhash maps sha1-of-file -> representative path;
	shared maps representative -> _shared filename for clusters spanning MORE
	THAN ONE stage (the announcer/crowd bank). Unpacks any missing stage first
	so the index is complete even on a single-stage run."""
	sys.path.insert(0, os.path.join(TOOLS, "formats"))
	import audio_dedup
	paths = []
	for c in STAGES:
		d = os.path.join(EXTRACTED, "STAGEE", "ST_%s" % c)
		unpack(os.path.join(DISC, "STAGEE", "ST_%s.DFS" % c), d)
		paths += sorted(glob.glob(os.path.join(d, "[0-9]*.wav")))
	reps = audio_dedup.cluster(paths)
	stage_of = lambda p: os.path.basename(os.path.dirname(p))[3:]
	span = {}
	for p, r in reps.items():
		span.setdefault(r, set()).add(stage_of(p))
	shared = {r: audio_dedup.shared_name(r) for r, stages in span.items() if len(stages) > 1}
	byhash = {}
	for p, r in reps.items():
		byhash[hashlib.sha1(open(p, "rb").read()).hexdigest()] = r
	return byhash, shared


def find_mesh_entry(exdir):
	"""The walker/mesh entry: the .bin whose command stream walks byte-exact to EOF."""
	sys.path.insert(0, os.path.join(TOOLS, "mesh"))
	from walk_cmd_stream import Mesh
	for p in sorted(glob.glob(os.path.join(exdir, "*.bin"))):
		try:
			m = Mesh(open(p, "rb").read())
			if not (0 < m.n < 0x100):
				continue
			rows = m.walk()
			end = rows[-1][2] + rows[-1][3] + 0x28
			if abs(end - len(m.d)) <= 16:
				return p
		except Exception:
			continue
	return None


def find_anim_entry(exdir, mesh_path):
	"""A crowd/prop animation bin: an extra entry in the character e1 clip-stream
	format (ST_HAM e14). Header check: hdrlen 0x1c, 19 node groups,
	identity id list."""
	for p in sorted(glob.glob(os.path.join(exdir, "*.bin"))):
		if p == mesh_path:
			continue
		d = open(p, "rb").read(0x24)
		if (len(d) >= 0x24 and d[4:8] == b"\x1c\x00\x00\x00" and d[0xb] == 19
				and d[0xc:0xc + 19] == bytes(range(19))):
			return p
	return None


def extract_one(code, args, shared_idx):
	code = code.upper().strip("_")
	code = ALIASES.get(code, code)
	if code not in STAGES:
		raise SystemExit("unknown stage %r (known: %s)" % (code, " ".join(STAGES)))
	name = "ST_%s" % code
	exdir = os.path.join(EXTRACTED, "STAGEE", name)
	unpack(os.path.join(DISC, "STAGEE", name + ".DFS"), exdir)

	e0 = find_mesh_entry(exdir)
	if not e0:
		sys.exit("no walkable mesh entry in %s" % exdir)
	out = args.out or os.path.join(ROOT, "proprietary/re", code, "stage")
	os.makedirs(out, exist_ok=True)
	glb = os.path.join(out, "%s_stage.glb" % code.lower())
	run([sys.executable, os.path.join(TOOLS, "stage", "extract_stage_mesh.py"),
		e0, "--tex-dir", exdir, "--gltf", glb, "--scale", str(args.scale),
		"--dfs", os.path.join(DISC, "STAGEE", name + ".DFS"),
		"--floor", code, "--exe", os.path.join(DISC, "SCES_013.13"),
		"--sky", os.path.join(ROOT, "proprietary/re/SCES01313_battle_ram.bin")])

	ea = find_anim_entry(exdir, e0)
	if ea:
		# stage crowd/prop e1 animation -> skinned+animated glb
		run([sys.executable, os.path.join(TOOLS, "stage", "extract_stage_anim.py"),
			e0, ea, "--code", code, "--tex-dir", exdir,
			"--dfs", os.path.join(DISC, "STAGEE", name + ".DFS"),
			"--gltf", os.path.join(out, "%s_crowd.glb" % code.lower()),
			"--scale", str(args.scale)])

	if not args.no_audio:
		# Stage-specific WAVs -> <CODE>/stage/audio/; same-take clusters spanning
		# several stages (announcer/crowd) -> proprietary/re/_shared/audio/,
		# copied once. Decisions are appended to logs/audio_dedup.log.
		byhash, shared = shared_idx
		adir = os.path.join(out, "audio")
		sdir = os.path.join(ROOT, "proprietary/re", "_shared", "audio")
		os.makedirs(adir, exist_ok=True)
		n = ns = nd = 0
		log = []
		for p in sorted(glob.glob(os.path.join(exdir, "*.wav"))):
			base = os.path.basename(p)
			h = hashlib.sha1(open(p, "rb").read()).hexdigest()
			rep = byhash.get(h)
			sfx = shared.get(rep)
			if sfx:
				os.makedirs(sdir, exist_ok=True)
				dst = os.path.join(sdir, sfx)
				if not os.path.exists(dst):
					shutil.copy2(p, dst)
				log.append("STAGE %s: %s -> _shared/audio/%s" % (code, base, sfx))
				ns += 1
			elif rep and base != os.path.basename(rep):
				log.append("STAGE %s: %s = %s (same take, not copied)"
					% (code, base, os.path.basename(rep)))
				nd += 1
			else:
				shutil.copy2(p, adir)
				n += 1
		if log:
			dedup_log(log)
		print("audio: %d stage WAVs -> %s; %d shared -> _shared/audio; %d same-take dups skipped"
			% (n, adir, ns, nd))
	print("done: %s" % out)


def main():
	global DISC
	ap = argparse.ArgumentParser(description="Extract a stage: mesh + textures + audio.")
	ap.add_argument("code", nargs="?", help="stage/character code, e.g. FRIE, ROBO "
		"(PET->SYOW, SHOP->HAM). Optional with --all.")
	ap.add_argument("--all", action="store_true", help="extract all 12 stages")
	ap.add_argument("--out", help="output dir (default proprietary/re/<CODE>/stage/)")
	ap.add_argument("--no-audio", action="store_true", help="skip copying audio WAVs")
	ap.add_argument("--disc", help="disc tree, or a .cue / .bin / .iso image (tools/formats/disc_image.py extracts it once); "
		"default: %(default)s", default=DISC)
	ap.add_argument("--scale", type=float, default=0.01,
		help="uniform mesh scale (default 0.01, matching extract_character.py)")
	args = ap.parse_args()
	DISC = resolve_disc(args.disc)

	codes = STAGES if args.all else (args.code,)
	if not args.all and not args.code:
		ap.error("code is required unless --all is given")
	shared_idx = ({}, {}) if args.no_audio else build_shared_audio_index()
	for code in codes:
		print("\n=== %s ===" % code)
		extract_one(code, args, shared_idx)
	return 0


if __name__ == "__main__":
	sys.exit(main())
