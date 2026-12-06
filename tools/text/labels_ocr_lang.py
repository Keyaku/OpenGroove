#!/usr/bin/env python3
"""Reads the other languages' label art by OCR and prints the EXE's per-language strings (.claude/docs/engine/LANGUAGES.md "The other
languages"): the source of the disc's own words in engine/scripts/lang/<f|g|i|s>.txt.

Per language: the main menu's header words and rows (MODESEL.DFS entry 4 + language, the windows of frontend_draw.c's
menu_head_words / menu_row), the HUD banners (G_COMM_<L>.DFS entry 3, the windows of the EXE's tables 0x80054e30..0x80054f58),
18-px bands of the select's and the option pages' sheets, then the practice / pause / title strings and the MISS triple.
Each window prints its most frequent readings; a human picks the word. The sheets come from engine/build/labeldump
(tools/text/labels_ocr.py) with the G_COMM_<L>.DFS and SELECT_<L>.BPE archives added. Run from the repository root:

  .venv/bin/python tools/text/labels_ocr_lang.py 1 2 3 4      (0 E, 1 F, 2 G, 3 I, 4 S; about 5 minutes a language)
"""
import os
import struct
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from labels_ocr import readings
exe = open('proprietary/disc/pal/SCES_013.13', 'rb').read()
def u8(a): return exe[a - 0x80010000 + 0x800]
def u32(a): return struct.unpack_from('<I', exe, a - 0x80010000 + 0x800)[0]
def cstr(a):
    o = a - 0x80010000 + 0x800
    return exe[o:exe.index(b'\0', o)].decode('latin-1')
HEAD = [[(128,36,112,18),(124,0,122,18)],[(0,0,188,23),(0,59,112,18)],[(0,113,236,18)],[(0,0,190,18),(0,36,180,23)],[(0,0,124,18),(128,0,126,18)]]
ROWS = [
 [[(208,72,14,17),(0,72,204,17)],[(224,72,22,17),(0,72,204,17)],[(0,89,136,17)],[(0,184,137,17)],[(0,106,178,17)]],
 [[(0,100,102,17),(104,100,34,17)],[(0,100,102,17),(144,100,42,17)],[(0,117,130,17)],[(0,151,120,17)],[(0,134,190,17)]],
 [[(0,131,130,17)],[(136,131,22,17),(16,131,114,17)],[(0,148,144,17)],[(0,165,122,17)],[(0,182,240,18)]],
 [[(0,113,144,17),(144,113,16,17),(0,130,176,17)],[(0,113,144,17),(168,113,22,17),(0,130,158,17),(192,113,12,17)],[(0,147,216,17)],[(0,181,130,17)],[(0,164,168,17)]],
 [[(0,113,164,17)],[(0,130,204,17)],[(0,147,138,22)],[(0,186,121,22),(160,169,34,17)],[(0,169,158,17)]],
]
NAMES = ['1P GAME','2P GAME','PRACTICE','OPTIONS','DANCE VIEW']
def show(tag, arc, entry, win):
    got = readings('proprietary/re/labels', arc, entry, *win)
    print('  %-22s %-18s %s' % (tag, win, ' | '.join('%s x%d' % g for g in got[:5])))
for lang in map(int, sys.argv[1:]):
    L = 'EFGIS'[lang]
    print('==', L)
    for i, w in enumerate(HEAD[lang]): show('head%d' % i, 'DFS1/MODESEL.DFS', 4 + lang, w)
    for n, parts in zip(NAMES, ROWS[lang]):
        for w in parts: show(n, 'DFS1/MODESEL.DFS', 4 + lang, w)
    g = 'DFS1/G_COMM_%s.DFS' % L
    hud = {
     'draw': tuple(u8(0x80054e30 + k*8 + lang) for k in range(4)),
     'wins': tuple(u8(0x80054f20 + k*8 + lang) for k in range(4)),
     'game_over': (0, 0x92, u8(0x80054e50 + lang), 0x11),
     'you_lose': (u8(0x80054e58+lang), u8(0x80054e60+lang), u8(0x80054e68+lang), 0x11),
     'ready': (0, u8(0x80054e70+lang), u8(0x80054e78+lang), u8(0x80054e80+lang)),
     'go': (u8(0x80054e88+lang), u8(0x80054e90+lang), u8(0x80054e98+lang), 0x11),
     'continue': (u8(0x80054ea0+lang), u8(0x80054ea8+lang), u8(0x80054eb0+lang), 0x11),
     'stage': tuple(u8(0x80054f40 + k*8 + lang) for k in range(4)),
    }
    for k, w in hud.items(): show('hud.' + k, g, 3, w)
    for v in range(0, 72, 18):
        show('select band v%d' % v, 'DFS1/SELECT_%s.BPE' % L, 4, (0, v, 256, 18))
    for v in range(0, 108, 18):
        show('option band v%d' % v, 'DFS1/OPTION.DFS', 4 + lang, (0, v, 256, 18))
    strs = {'practice.title':0x8005567c,'practice.select':0x80055690,'practice.result':0x800556a8,'practice.dance_score':0x800556bc,
      'practice.dance_rate':0x800556d0,'practice.finish':0x800556e4,'practice.total':0x800556f8,'pause.retry':0x800555d4,'pause.quit':0x800555ac,
      'pause.3':0x80055598,'practice.level':0x800555e8,'practice.points':0x800555fc,'practice.rest':0x80055610,'practice.level_up':0x80055628,
      'practice.max_level':0x80055648,'practice.great':0x80055668,'title.push_start':0x80055810,'title.demo':0x800555c0}
    for k, a in strs.items(): print('  exe %-22s %s' % (k, cstr(u32(a + 4*lang))))
    print('  exe miss               %s' % [cstr(u32(0x80054fe8 + 12*lang + 4*i)) for i in range(3)])
