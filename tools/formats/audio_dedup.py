#!/usr/bin/env python3
"""Near-duplicate WAV detection for the extracted SEDT/VAB banks.

The discs store the same recording ADPCM-encoded SEPARATELY in several banks
(e.g. a character's name announcer in bank 006 AND 007) and across DFS files
(the announcer's "versus" in every character's bank 007). Re-encodes are not
byte-identical (block filter choices differ), so exact hashing misses them:
decoded PCM correlates ~0.99 at lag 0. This module clusters WAVs by exact
hash first, then merges clusters whose decoded PCM matches perceptually
(same rate, similar trimmed length, correlation > CORR_MIN over a small lag
scan).

Used by tools/extract_character.py / tools/extract_stage.py for the _shared/audio dedup.
"""

import hashlib
import wave

import numpy as np

# Friendly names for the _shared/audio clips, keyed by sha1[:10] of the cluster
# representative (labeled by ear). `announcer_*` = announcer voice lines
# (stage-intro lines + versus); `sfx_*` = generic sound effects used by several
# characters' moves -- these get per-character symlink aliases so each dancer's
# audio dir still lists every sound its animations use.
SHARED_LABELS = {
	"08a553db1e": "announcer_old_school_70s_groove",  # possibly unused in-game
	"18106afb50": "announcer_its_disco_fever",
	"2b174760a0": "sfx_footstep_a",
	"3bad8ebf18": "announcer_versus_a",   # 0.78s take (FRIE/KAPO/SHOP/SYOW)
	"41dd51a1db": "sfx_boing_a",
	"485d2069c9": "announcer_that_track_was_hot",
	"4ac6bb2107": "announcer_techno_time",  # "Te-te-te-techno time"
	"4bb6969041": "announcer_groove_on_hip_hop",
	"4d488d2a30": "announcer_adult_time",
	"6813b5e60a": "sfx_boing_b",
	"79d388fa7e": "announcer_versus_b",   # 0.59s take (the other 10 dancers)
	"9dc18ca78a": "announcer_time_to_give_up_the_vote",
	"a1dbac61bf": "sfx_boing_c",
	"a2f350d808": "sfx_footstep_heels",
	"c1945781b4": "announcer_shake_the_house_down",
	"c52e5ff326": "announcer_lets_try_to_look_cute",
	"c7225ac9fd": "announcer_get_on_down_get_nasty",  # 12375 Hz (lower quality on disc)
	"cc6d7bae7c": "announcer_sexy_moves",             # 12375 Hz (lower quality on disc)
	"d2e72a93d6": "sfx_squish",
	"d48be64520": "sfx_footstep_sneakers",
	"ead73b352f": "announcer_picking_on_up",
	"ec0db716ca": "sfx_kiss",
}


def shared_name(rep_path):
	"""_shared/audio filename for a cluster representative file."""
	h = hashlib.sha1(open(rep_path, "rb").read()).hexdigest()[:10]
	return SHARED_LABELS.get(h, "sfx_%s" % h) + ".wav"


CORR_MIN = 0.97      # min PCM correlation to call two encodes the same take
LAG = 32             # +/- sample lags scanned for encoder alignment drift
LEN_RATIO_MAX = 1.15  # max trimmed-length ratio (trailing-silence tolerance)
TRIM_DB = 400        # |sample| threshold for leading/trailing silence trim


def load(path):
	"""(rate, int16 pcm) of a mono 16-bit WAV."""
	with wave.open(path, "rb") as w:
		return w.getframerate(), np.frombuffer(w.readframes(w.getnframes()), np.int16)


def _trim(pcm):
	nz = np.nonzero(np.abs(pcm.astype(np.int32)) > TRIM_DB)[0]
	return pcm[nz[0]:nz[-1] + 1] if nz.size else pcm


def same_take(a, b):
	"""True if (rate, pcm) a and b are the same recording (possibly re-encoded)."""
	if a[0] != b[0]:
		return False
	pa, pb = _trim(a[1]).astype(float), _trim(b[1]).astype(float)
	if min(len(pa), len(pb)) < 256:
		return False
	if max(len(pa), len(pb)) / min(len(pa), len(pb)) > LEN_RATIO_MAX:
		return False
	n = min(len(pa), len(pb))
	best = -1.0
	for lag in range(-LAG, LAG + 1):
		x = pa[max(0, lag):n + min(0, lag)]
		y = pb[max(0, -lag):n - max(0, lag)]
		if len(x) < 256:
			continue
		sx, sy = x.std(), y.std()
		if sx == 0 or sy == 0:
			continue
		c = float(np.mean((x - x.mean()) * (y - y.mean())) / (sx * sy))
		best = max(best, c)
	return best >= CORR_MIN


def cluster(paths):
	"""Cluster WAV files into same-take groups.

	Returns {path: representative_path}; the representative is the first path
	(sorted order) of its cluster. Exact-hash duplicates merge for free; near
	duplicates are only compared within (rate, trimmed-length +/-15%) buckets.
	"""
	paths = sorted(paths)
	byhash = {}
	for p in paths:
		h = hashlib.sha1(open(p, "rb").read()).hexdigest()
		byhash.setdefault(h, []).append(p)
	reps = sorted(byhash.values())          # one entry per distinct byte content
	feats = []
	for group in reps:
		rate, pcm = load(group[0])
		feats.append((rate, _trim(pcm), group))
	parent = list(range(len(feats)))

	def find(i):
		while parent[i] != i:
			parent[i] = parent[parent[i]]
			i = parent[i]
		return i

	for i in range(len(feats)):
		for j in range(i + 1, len(feats)):
			if find(i) == find(j):
				continue
			ri, rj = feats[i], feats[j]
			if ri[0] != rj[0]:
				continue
			li, lj = len(ri[1]), len(rj[1])
			if not li or not lj or max(li, lj) / min(li, lj) > LEN_RATIO_MAX:
				continue
			if same_take((ri[0], ri[1]), (rj[0], rj[1])):
				parent[find(j)] = find(i)
	out = {}
	croot = {}
	for k, (rate, _pcm, group) in enumerate(feats):
		r = find(k)
		croot.setdefault(r, group[0])
		for p in group:
			out[p] = croot[r]
	# representative = lexicographically first path in the whole cluster
	best = {}
	for p, r in out.items():
		if r not in best or p < best[r]:
			best[r] = p
	return {p: best[r] for p, r in out.items()}
