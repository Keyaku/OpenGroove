#!/usr/bin/env python3
"""Fit the tick a chart was authored for against its song: the duration of one tick that best lines the chart's beat grid
up with the music's onsets over the whole song.

Usage: xa_tick_fit.py WAV M N [LO_MS HI_MS [STEP_MS]]

WAV is the song (the engine writes one: `bust_a_groove --disc TREE --music K --music-wav FILE`, song K = stage K's
vocal chart); M and N are the chart's span and beat count (`hw[1]`, `hw[2]` of the stream, .claude/docs/decomp/ntsc.md). The
beat grid is `phase + i * (M / N) * tick`: for every tick in [LO_MS, HI_MS) (default 19.8 .. 20.2 ms) the phase that
puts the most onset strength on the grid is found and scored. A wrong tick drifts the grid off the beat as the song goes
on (0.5 % is more than a beat over a 110 s song), so the score peaks sharply at the tick the chart was made for.

The onset strength is the positive spectral flux (1024-sample Hann frames, 128-sample hop) with its local mean removed.
Prints numbers only (.claude/docs/mechanics/Timing.md "The tick rate").
"""
import sys
import wave

import numpy as np


def onset_envelope(path):
	w = wave.open(path)
	sr, ch = w.getframerate(), w.getnchannels()
	x = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').astype(np.float32).reshape(-1, ch).mean(axis=1)
	hop, win = 128, 1024
	nf = (len(x) - win) // hop
	idx = np.arange(win)[None, :] + hop * np.arange(nf)[:, None]
	spec = np.log1p(np.abs(np.fft.rfft(x[idx] * np.hanning(win), axis=1)))
	flux = np.maximum(np.diff(spec, axis=0), 0).sum(axis=1)
	flux = np.maximum(flux - np.convolve(flux, np.ones(64) / 64, mode='same'), 0)
	t = (np.arange(len(flux)) + 1) * hop / sr + win / 2 / sr
	return t, flux


def score(t, env, period, beats, phase_step=0.004):
	best = -1.0
	for ph in np.arange(0, period, phase_step):
		ts = ph + period * np.arange(beats)
		ts = ts[ts < t[-1]]
		best = max(best, float(np.interp(ts, t, env).mean()))
	return best


def main():
	if len(sys.argv) < 4:
		print(__doc__.strip(), file=sys.stderr)
		return 2
	path, m, n = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
	lo = float(sys.argv[4]) if len(sys.argv) > 4 else 19.8
	hi = float(sys.argv[5]) if len(sys.argv) > 5 else 20.2
	step = float(sys.argv[6]) if len(sys.argv) > 6 else 0.0005
	t, env = onset_envelope(path)
	taus = np.arange(lo, hi, step) / 1000.0
	beats = int(t[-1] / (m / n * taus[0])) - 2
	sc = np.array([score(t, env, m / n * tau, beats) for tau in taus])
	i = int(sc.argmax())
	print('M %d N %d: tick %.4f ms (%.4f Hz), score %.1f (median over the range %.1f)'
		% (m, n, taus[i] * 1000, 1 / taus[i], sc[i], float(np.median(sc))))
	return 0


if __name__ == '__main__':
	sys.exit(main())
