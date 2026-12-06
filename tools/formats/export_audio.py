#!/usr/bin/env python3
"""Exports the disc's audio as WAV files with the engine's decoders.

usage: export_audio.py ENGINE DISC OUTDIR

DISC is a disc tree holding RAW XA sectors in XA/ and RAW STR sectors in STR/
(tools/formats/xa_raw_extract.py writes both). OUTDIR gets:

    music/songNN.wav        the 40 songs of the song table (XA file i/8, channel i%8)
    music/manifest.txt      every channel's length and the tracks found in it
    movies/NAME.wav         the soundtrack of each STR movie

All stereo 16-bit; the music and the movies are 37,800 Hz. This writes asset
content: OUTDIR belongs under the git-ignored proprietary/ (the repo's shared
audio directory is proprietary/re/_shared/audio). Needs only the engine binary.
"""
import glob
import os
import subprocess
import sys


def main():
	engine, disc, out = sys.argv[1:4]
	os.makedirs(os.path.join(out, "movies"), exist_ok=True)
	r = subprocess.run([engine, "--disc", disc, "--xa-export", out])
	if r.returncode:
		sys.exit("the XA export failed")
	for path in sorted(glob.glob(os.path.join(disc, "STR", "*.STR"))):
		name = os.path.basename(path)[:-4]
		subprocess.run([engine, "--disc", disc, "--fmv", name, "--audio-wav",
			os.path.join(out, "movies", name + ".wav")], check=True)


main()
