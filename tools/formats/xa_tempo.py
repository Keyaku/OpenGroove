#!/usr/bin/env python3
"""A song's tempo and the time of its first beat, from its onsets: what a menu blinks to (the menu song's beat).

Usage: xa_tempo.py WAV [LO_BPM HI_BPM]

WAV is the song (the engine writes one: `bust_a_groove --disc TREE --music K --music-wav FILE`). The onset strength is
xa_tick_fit.py's. The tempo is the autocorrelation's peak over the beat periods of [LO_BPM, HI_BPM] (default 70 .. 190),
refined to the period and phase whose grid, over the whole song, puts the most onset strength on its beats. Prints
`bpm phase_s score` (numbers only); the phase is the first beat's time in [0, period).
"""
import sys

import numpy as np

from xa_tick_fit import onset_envelope


def grid_score(t, env, period, phase):
	ts = phase + period * np.arange(int((t[-1] - phase) / period) + 1)
	return np.interp(ts, t, env).mean()


def main():
	path = sys.argv[1]
	lo, hi = (float(sys.argv[2]), float(sys.argv[3])) if len(sys.argv) > 3 else (70.0, 190.0)
	t, env = onset_envelope(path)
	dt = t[1] - t[0]
	e = env - env.mean()
	ac = np.correlate(e, e, mode='full')[len(e) - 1:]
	lags = np.arange(int(60.0 / hi / dt), int(60.0 / lo / dt) + 1)
	period = lags[np.argmax(ac[lags])] * dt
	best = (-1.0, period, 0.0)
	for p in np.linspace(period * 0.99, period * 1.01, 201):
		for ph in np.arange(0, p, 0.002):
			s = grid_score(t, env, p, ph)
			if s > best[0]:
				best = (s, p, ph)
	s, p, ph = best
	print(f"{60.0 / p:.3f} {ph:.4f} {s:.3f}")


if __name__ == '__main__':
	main()
