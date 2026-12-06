#!/usr/bin/env python3
"""One-shot character extractor for Bust a Groove (EU) — the front door.

Given a character code, this orchestrates the individual tools to produce
everything that can currently be extracted for that dancer:

  1. Unpack the DFS containers (tools/formats/dfs_unpack.py, skipped if already unpacked):
       variant A:  PLAYER1E/P_<CODE>A1.DFS -> TIM textures (one PNG per CLUT row)
                                              + SEDT audio banks (VAB -> .wav)
                   PLAYER2/P_<CODE>A2.DFS  -> mesh (entry0) + animation (entry1)
       variant B:  PLAYER3E/P_<CODE>B3.DFS + PLAYER4/P_<CODE>B4.DFS
     The costume-B data lives in the PLAYER3E/PLAYER4 trees; the B-suffixed
     DFS inside PLAYER1E/PLAYER2 are (near-)identical to A and are NOT the
     alternate costume.
     Texture PNGs are colour-corrected per palette row by dfs_unpack's TIM
     decoder; audio WAVs get the tone-table pitch fix (.claude/docs/formats/Audio.md).
  2. Extract + pose + texture the body mesh (tools/mesh/extract_char_mesh.py --tex
     --bake-tex --shade --upright --body --pose disc): glTF .glb + the
     finalized COLOUR-CORRECT atlas PNGs into --out. Per-face palettes come
     from the on-disc flag-b1 matidx and the pose is the disc
     rest pose with the full RotMatrix euler port -- the whole
     pipeline is DISC-ONLY, no RAM dump is consulted. The frozen-RAM tools
     (tools/mesh/pose_from_ram.py, tools/mesh/read_pool_clut.py, --pose ram /
     --clut-ram) are offline validation oracles only.
  3. Copy the audio WAVs into --out/audio (skip with --no-audio). The raw
     STREAMABLE texture PNGs (one per CLUT row) are NOT copied by default;
     pass --raw-tex if you also want the originals in --out/textures.
  4. Optional: --obj writes the legacy OBJ/MTL, --blend builds an alpha-correct
     .blend via flatpak Blender.

Locale: defaults to English (E) -- the PLAYER1E/PLAYER3E directories. Other variants
(F/G/I/S) exist on this EU disc, but are not within scope for this RE effort;
the --locale flag is here for future expansion only.

Usage:
    extract_character.py FRIE                 # .glb + audio, default out dir
    extract_character.py HEAT --variant B     # alternate costume
    extract_character.py KITY --no-audio      # skip audio
    extract_character.py --all                # extract all 14 dancers
    extract_character.py --all --variant both # all dancers, both costumes
Character codes (4 chars, '_'-padded): FRIE GAS_ HAM_ HEAT HIRO KAPO KERY
KITY PET_ PINK ROBO SHOP STRI SYOW (short forms like GAS/PET accepted).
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

CODES = ("FRIE", "GAS_", "HAM_", "HEAT", "HIRO", "KAPO", "KERY", "KITY",
	"PET_", "PINK", "ROBO", "SHOP", "STRI", "SYOW")

# Language variants on the PLAYER1 directory. The EU disc ships only English
# (PLAYER1E); F/G/I/S exist on other region discs. The --locale flag is here
# for future expansion — defaults to E.
LOCALES = ("E", "F", "G", "I", "S")


def run(argv):
	print("+ " + " ".join(argv))
	subprocess.run(argv, check=True)


def unpack(dfs, outdir):
	"""tools/formats/dfs_unpack.py into outdir unless it already holds extracted entries."""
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


def build_shared_audio_index(locale):
	"""Cluster every character WAV across all 14 variant-A banks into same-take
	groups (audio_dedup.cluster: exact hash + near-duplicate PCM correlation —
	the discs re-encode the same recording per SEDT bank, so byte hashes miss
	most duplicates, e.g. every character's name clip in banks 006 AND 007).

	Returns (rep, shared): rep maps hash-of-file -> representative path of its
	cluster; shared maps representative path -> _shared filename for clusters
	spanning MORE THAN ONE character ("versus", shared move SFX). Character-name
	announcer clips cluster within one character only and stay per-character."""
	sys.path.insert(0, os.path.join(TOOLS, "formats"))
	import audio_dedup
	tree = "PLAYER1%s" % locale
	paths = []
	for code in CODES:
		name = "P_%sA1" % code
		d = os.path.join(EXTRACTED, tree, name)
		unpack(os.path.join(DISC, tree, name + ".DFS"), d)
		paths += sorted(glob.glob(os.path.join(d, "[0-9]*.wav")))
	reps = audio_dedup.cluster(paths)
	char_of = lambda p: os.path.basename(os.path.dirname(p))[2:6]
	span = {}
	for p, r in reps.items():
		span.setdefault(r, set()).add(char_of(p))
	shared = {r: audio_dedup.shared_name(r) for r, cs in span.items() if len(cs) > 1}
	byhash = {}
	for p, r in reps.items():
		byhash[hashlib.sha1(open(p, "rb").read()).hexdigest()] = r
	return byhash, shared


def extract_one(code, variant, locale, args, shared_idx):
	"""Extract one character (mesh + textures + optional audio + optional .blend)."""
	code = code.upper().ljust(4, "_")[:4]
	if code not in CODES:
		raise SystemExit("unknown character %r (known: %s)" % (code, " ".join(CODES)))
	# Variant → disc tree mapping: the costume-B data lives in
	# the PLAYER3<locale>/PLAYER4 trees, NOT in the B-suffixed DFS of PLAYER1/2.
	# P_xxxB1/B2 are texture- and mesh-identical to A1/A2 (only a small HUD
	# sprite, res 2, differs); the real variant-B atlas palettes are in
	# P_xxx?3 and the variant-B mesh (geometry can differ, e.g. HEAT) in
	# P_xxx?4. Within each tree the A/B filename suffix is interchangeable.
	texn, meshn = ("1", "2") if variant == "A" else ("3", "4")
	texdir_disc = "PLAYER%s%s" % (texn, locale)  # texture trees are localized
	meshdir_disc = "PLAYER%s" % meshn
	name1, name2 = "P_%s%s%s" % (code, variant, texn), "P_%s%s%s" % (code, variant, meshn)
	out = args.out or os.path.join(ROOT, "proprietary/re", code.strip("_"), "char")
	os.makedirs(out, exist_ok=True)

	# 1. unpack containers (textures/audio tree + mesh tree per the variant map)
	d1 = os.path.join(EXTRACTED, texdir_disc, name1)
	d2 = os.path.join(EXTRACTED, meshdir_disc, name2)
	unpack(os.path.join(DISC, texdir_disc, name1 + ".DFS"), d1)
	unpack(os.path.join(DISC, meshdir_disc, name2 + ".DFS"), d2)

	# 2. mesh -- glTF .glb is the default; OBJ/MTL is opt-in (--obj).
	e0s = glob.glob(os.path.join(d2, "000.*.bin"))
	if not e0s:
		sys.exit("no entry0 in %s" % d2)
	stem = os.path.join(out, "%s_body_%s" % (code.strip("_").lower(), variant.lower()))
	glb = stem + ".glb"
	obj = stem + ".obj"
	cmd = [sys.executable, os.path.join(TOOLS, "mesh", "extract_char_mesh.py"),
		e0s[0], "--tex", "--bake-tex", "--shade", "--upright", "--body",
		"--tex-dir", d1, "--scale", str(args.scale), "--gltf", glb]
	if args.obj:
		cmd += ["--obj", obj, "--ids"]
	# Fully disc-only pipeline: the disc rest pose (full RotMatrix euler port)
	# for every character. No RAM dump is consulted anywhere;
	# tools/mesh/pose_from_ram.py is an offline validation oracle only
	# (extract_char_mesh.py --pose ram).
	cmd += ["--pose", "disc"]
	run(cmd)

	# 2b. optional: skinned + animated .glb with all 84 dance clips (--anims).
	# The e1 clip stream is fully disc-only (codec + per-character node map,
	# .claude/docs/formats/Animations.md "e1 clip stream").
	if args.anims:
		anim_glb = os.path.join(out, "%s_anims_%s.glb"
			% (code.strip("_").lower(), variant.lower()))
		run([sys.executable, os.path.join(TOOLS, "mesh", "extract_char_anim.py"),
			e0s[0], "--code", code, "--tex-dir", d1,
			"--scale", str(args.scale), "--gltf", anim_glb])

	# 3. textures + audio, copied next to the mesh so the export is self-contained
	if args.raw_tex:
		tdir = os.path.join(out, "textures")
		os.makedirs(tdir, exist_ok=True)
		n = 0
		for p in sorted(glob.glob(os.path.join(d1, "*.png"))):
			shutil.copy2(p, tdir)
			n += 1
		print("raw textures: %d streamable PNGs -> %s" % (n, tdir))
	if not args.no_audio:
		# Character-specific WAVs -> <CODE>/char/audio/. Two dedup layers (both
		# same-take clustering, NOT just byte equality — the discs re-encode the
		# same recording per SEDT bank):
		#  * clusters spanning >1 character ("versus", shared move SFX)
		#    -> proprietary/re/_shared/audio/, copied once;
		#  * in-character duplicates (e.g. the name announcer in banks 006 AND
		#    007) -> only the cluster representative is copied.
		# Decisions are appended to logs/audio_dedup.log.
		byhash, shared = shared_idx
		adir = os.path.join(out, "audio")
		sdir = os.path.join(ROOT, "proprietary/re", "_shared", "audio")
		os.makedirs(adir, exist_ok=True)
		n = ns = nd = 0
		log = []
		tag = "CHAR %s %s" % (code.strip("_"), variant)
		for p in sorted(glob.glob(os.path.join(d1, "*.wav"))):
			base = os.path.basename(p)
			h = hashlib.sha1(open(p, "rb").read()).hexdigest()
			rep = byhash.get(h)
			sfx = shared.get(rep)
			if sfx:
				os.makedirs(sdir, exist_ok=True)
				dst = os.path.join(sdir, sfx)
				if not os.path.exists(dst):
					shutil.copy2(p, dst)
				# Generic SFX (footsteps/boings/...) get a symlink alias under the
				# original bank slot name, so each dancer's audio dir still lists
				# every sound its animations use. Announcer lines don't.
				if sfx.startswith("sfx_"):
					alias = os.path.join(adir, base)
					if os.path.lexists(alias):
						os.remove(alias)
					os.symlink(os.path.relpath(dst, adir), alias)
					log.append("%s: %s = alias -> _shared/audio/%s" % (tag, base, sfx))
				else:
					log.append("%s: %s -> _shared/audio/%s" % (tag, base, sfx))
				ns += 1
			elif rep and base != os.path.basename(rep):
				log.append("%s: %s = %s (same take, not copied)"
					% (tag, base, os.path.basename(rep)))
				nd += 1
			else:
				shutil.copy2(p, adir)
				n += 1
		if log:
			dedup_log(log)
		print("audio: %d WAVs -> %s; %d shared -> _shared/audio; %d same-take dups skipped"
			% (n, adir, ns, nd))

	# 4. optional alpha-correct .blend (Blender's glTF import doesn't wire alpha).
	# With --anims too, the animated .glb gets its own .blend (actions survive).
	if args.blend:
		stems = [os.path.splitext(os.path.basename(glb))[0]]
		if args.anims:
			stems.append("%s_anims_%s" % (code.strip("_").lower(), variant.lower()))
		mb = os.path.join(TOOLS, "mesh", "make_blend.py")
		for stem_name in stems:
			try:
				run([sys.executable, mb, out, stem_name])
			except subprocess.CalledProcessError:
				print("WARNING: make_blend failed for %s; the .glb is fine for Godot." % stem_name)
			except SystemExit as e:
				print("WARNING: %s" % e)

	print("done: %s" % out)


def main():
	global DISC
	ap = argparse.ArgumentParser(description="Extract a dancer: mesh + textures + audio.")
	ap.add_argument("code", nargs="?", help="character code, e.g. FRIE, HEAT, GAS (auto '_'-padded). "
		"Optional if --all is given.")
	ap.add_argument("--all", action="store_true",
		help="extract all 14 dancers (pair with --variant A/B/both).")
	ap.add_argument("--variant", default="A", choices=("A", "B", "both"),
		help="costume variant DFS (default A; 'both' extracts A and B).")
	ap.add_argument("--locale", default="E", choices=LOCALES,
		help="language variant for the PLAYER1/PLAYER3 texture trees (default E=English; "
		     "F/G/I/S for future expansion -- not on this EU disc).")
	ap.add_argument("--out", help="output dir (default proprietary/re/<CODE>/char/)")
	ap.add_argument("--no-audio", action="store_true", help="skip copying audio WAVs")
	ap.add_argument("--disc", help="disc tree, or a .cue / .bin / .iso image (tools/formats/disc_image.py extracts it once); "
		"default: %(default)s", default=DISC)
	ap.add_argument("--raw-tex", action="store_true",
		help="ALSO copy the original streamable per-CLUT-row texture PNGs into "
		     "--out/textures (default: only the finalized colour-corrected atlas ships)")
	ap.add_argument("--anims", action="store_true",
		help="ALSO write <code>_anims_<v>.glb: a skinned body mesh with one glTF "
		     "animation per dance clip (84 per dancer; disc-only e1 decode). Rotation channels are engine-exact; the ponytail/"
		     "prop roots are procedural-idle in-game and stay at rest here.")
	ap.add_argument("--obj", action="store_true",
		help="ALSO write the legacy OBJ/MTL export (default is glTF .glb only).")
	ap.add_argument("--blend", action="store_true",
		help="ALSO build an alpha-correct .blend via flatpak Blender headless "
		     "(imports the .glb and wires Image.Alpha -> BSDF.Alpha). Off by default.")
	ap.add_argument("--scale", type=float, default=0.001,
		help="uniform scale factor for the mesh (default 0.001 = 1000x smaller, "
		     "~43 Blender units tall — fits inside Blender's default camera clip "
		     "range; use 0.0001 for a ~4 m metre-scale model).")
	args = ap.parse_args()
	DISC = resolve_disc(args.disc)

	if args.all:
		codes = CODES
	else:
		if not args.code:
			ap.error("code is required unless --all is given")
		codes = (args.code,)

	variants = ("A", "B") if args.variant == "both" else (args.variant,)

	shared_idx = ({}, {}) if args.no_audio else build_shared_audio_index(args.locale)
	for code in codes:
		for v in variants:
			print("\n=== %s v%s ===" % (code.strip("_"), v))
			extract_one(code, v, args.locale, args, shared_idx)
	return 0


if __name__ == "__main__":
	sys.exit(main())
