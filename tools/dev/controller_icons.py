#!/usr/bin/env python3
"""The engine's controller icons (.claude/docs/engine/CONTROLLERS.md): picks the buttons the engine draws out of Kenney's Input
Prompts pack (CC0, www.kenney.nl), writes them as 8-bit RGBA PNGs (the engine's reader takes no palettes) under
engine/scripts/assets/icons/, cuts each face button's bare symbol out of its icon for the battle prompts, and writes the
manifest engine/scripts/assets/icons/icons.bdat from the LAYOUTS table below. The icons are CC0 and committed; the
trademarks they depict are their owners' (engine/scripts/assets/icons/LICENSE.txt).

A pack icon is one colour (white, or the button's colour) with its symbol cut out (clear). The symbol is the clear area
the border cannot reach through clear pixels: filled with the icon's colour, with a dark outline so it reads over a stage.

usage: tools/dev/controller_icons.py [--zip PACK.zip | --dir UNPACKED] [--out DIR]
       (no --zip / --dir: downloads the pack from kenney.nl into a temporary directory)"""
import argparse
import hashlib
import io
import json
import os
import sys
import tempfile
import urllib.request
import zipfile

from PIL import Image

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
OUT = os.path.join(ROOT, 'engine/scripts/assets/icons')
PAGE = 'https://kenney.nl/assets/input-prompts'
UA = 'Mozilla/5.0 (X11; Linux x86_64) controller-icons-fetch'

# The buttons the engine names (app/pad_icons.h BUST_BTN_*), in its order. The four faces are by position.
BUTTONS = ['bottom', 'right', 'left', 'top', 'start', 'select', 'l1', 'r1', 'l2', 'r2', 'up', 'down', 'dleft', 'dright']
FACES = BUTTONS[:4]

PS = 'PlayStation Series/Default/'
XB = 'Xbox Series/Default/'
WII = 'Nintendo Wii/Default/'
WIIU = 'Nintendo WiiU/Default/'
SW = 'Nintendo Switch/Default/'
SW2 = 'Nintendo Switch 2/Default/'
ST = 'Steam Controller/Default/'


def dpad(prefix):
	return {'up': prefix + '_up.png', 'down': prefix + '_down.png', 'dleft': prefix + '_left.png', 'dright': prefix + '_right.png'}


def ps(face, start, select, start_t, select_t):
	b = {
		'bottom': (PS + 'playstation_button_%scross.png' % face, 'CROSS', 'X'),
		'right': (PS + 'playstation_button_%scircle.png' % face, 'CIRCLE', 'O'),
		'left': (PS + 'playstation_button_%ssquare.png' % face, 'SQUARE', 'SQ'),
		'top': (PS + 'playstation_button_%striangle.png' % face, 'TRIANGLE', 'TR'),
		'start': (PS + start, start_t, start_t),
		'select': (PS + select, select_t, select_t),
		'l1': (PS + 'playstation_trigger_l1.png', 'L1', 'L1'),
		'r1': (PS + 'playstation_trigger_r1.png', 'R1', 'R1'),
		'l2': (PS + 'playstation_trigger_l2.png', 'L2', 'L2'),
		'r2': (PS + 'playstation_trigger_r2.png', 'R2', 'R2'),
	}
	return b, dpad(PS + 'playstation_dpad')


def abxy(base, face, south, east, west, north):
	"""A lettered pad: `south` .. `north` the letters at the bottom, right, left and top."""
	return {
		'bottom': (base + face % south.lower(), south, south),
		'right': (base + face % east.lower(), east, east),
		'left': (base + face % west.lower(), west, west),
		'top': (base + face % north.lower(), north, north),
	}


def xbox(start, select, start_t, select_t):
	b = abxy(XB, 'xbox_button_color_%s.png', 'A', 'B', 'X', 'Y')
	b.update({
		'start': (XB + start, start_t, start_t), 'select': (XB + select, select_t, select_t),
		'l1': (XB + 'xbox_lb.png', 'LB', 'LB'), 'r1': (XB + 'xbox_rb.png', 'RB', 'RB'),
		'l2': (XB + 'xbox_lt.png', 'LT', 'LT'), 'r2': (XB + 'xbox_rt.png', 'RT', 'RT'),
	})
	return b, dpad(XB + 'xbox_dpad')


def nintendo(base, prefix, zl='zl', zr='zr'):
	# the Wii Remote's own B (wii_button_b) is its square trigger: the Classic Controller's round b is the others' shape
	b = abxy(SW, 'switch_button_%s.png', 'B', 'A', 'Y', 'X')
	b.update({
		'start': (base + prefix + '_button_plus.png', 'PLUS', '+'), 'select': (base + prefix + '_button_minus.png', 'MINUS', '-'),
		'l1': (base + prefix + '_button_l.png', 'L', 'L'), 'r1': (base + prefix + '_button_r.png', 'R', 'R'),
		'l2': (base + prefix + '_button_%s.png' % zl, 'ZL', 'ZL'), 'r2': (base + prefix + '_button_%s.png' % zr, 'ZR', 'ZR'),
	})
	return b, dpad(base + prefix + '_dpad')


def steam(face, start, select, start_t, select_t, l1, r1, l2, r2):
	b = abxy(ST, face, 'A', 'B', 'X', 'Y')
	b.update({
		'start': (ST + start, start_t, start_t), 'select': (ST + select, select_t, select_t),
		'l1': (ST + l1, 'L1', 'L1'), 'r1': (ST + r1, 'R1', 'R1'), 'l2': (ST + l2, 'L2', 'L2'), 'r2': (ST + r2, 'R2', 'R2'),
	})
	return b, dpad(ST + 'steam_dpad')


BRANDS = [('playstation', 'PLAYSTATION'), ('xbox', 'XBOX'), ('nintendo', 'NINTENDO'), ('steam', 'STEAM')]

# key, brand, name, buttons, d-pad (which pads are which layout: engine/scripts/assets/icons/pads.bdat). Layouts whose
# icons are the same are one (the DualShock 3 and 4 share their faces but not Start / Select: two layouts, shared files).
LAYOUTS = [
	('dualshock3', 'playstation', 'DUALSHOCK 3', *ps('color_', 'playstation3_button_start.png', 'playstation3_button_select.png', 'START', 'SELECT')),
	('dualshock4', 'playstation', 'DUALSHOCK 4', *ps('color_', 'playstation4_button_options.png', 'playstation4_button_share.png', 'OPTIONS', 'SHARE')),
	('dualsense', 'playstation', 'DUALSENSE', *ps('', 'playstation5_button_options.png', 'playstation5_button_create.png', 'OPTIONS', 'CREATE')),
	('xbox360', 'xbox', 'XBOX 360', *xbox('xbox_button_start_icon.png', 'xbox_button_back_icon.png', 'START', 'BACK')),
	('xboxone', 'xbox', 'XBOX ONE / SERIES', *xbox('xbox_button_menu.png', 'xbox_button_view.png', 'MENU', 'VIEW')),
	('wii', 'nintendo', 'WII CLASSIC', *nintendo(WII, 'wii')),
	('wiiu', 'nintendo', 'WII U PRO', *nintendo(WIIU, 'wiiu')),
	('switch', 'nintendo', 'SWITCH', *nintendo(SW, 'switch')),
	('switch2', 'nintendo', 'SWITCH 2', *nintendo(SW2, 'switch')),
	('steam', 'steam', 'STEAM CONTROLLER', *steam('steam_button_color_%s.png', 'steam_button_start_icon.png',
		'steam_button_back_icon.png', 'START', 'BACK', 'steam_lb.png', 'steam_rb.png', 'steam_lt.png', 'steam_rt.png')),
	('steam2', 'steam', 'STEAM CONTROLLER (2026)', *steam('steam_button_%s.png', 'controller_button_options.png',
		'controller_button_view.png', 'MENU', 'VIEW', 'controller_button_l1.png', 'controller_button_r1.png',
		'controller_button_l2.png', 'controller_button_r2.png')),
]
DPAD_TEXT = {'up': 'UP', 'down': 'DOWN', 'dleft': 'LEFT', 'dright': 'RIGHT'}
DIRS = {'PlayStation Series': 'playstation', 'Xbox Series': 'xbox', 'Nintendo Wii': 'wii', 'Nintendo WiiU': 'wiiu',
	'Nintendo Switch': 'switch', 'Nintendo Switch 2': 'switch2', 'Steam Controller': 'steam'}


def download(dest):
	"""The pack's zip from kenney.nl (its page hands out a signed link)."""
	import http.cookiejar
	jar = http.cookiejar.CookieJar()
	op = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(jar))
	op.addheaders = [('User-Agent', UA), ('Referer', PAGE)]
	page = op.open(PAGE).read().decode('utf-8', 'replace')
	key = 'data-download-id=\''
	i = page.find(key)
	if i < 0:
		sys.exit('controller_icons: no download id on ' + PAGE + ' (download the pack by hand and pass --zip)')
	did = page[i + len(key):page.index('\'', i + len(key))]
	url = json.loads(op.open('https://kenney.nl/download-link/' + did).read())['url']
	data = op.open(url).read()
	path = os.path.join(dest, 'input-prompts.zip')
	with open(path, 'wb') as f:
		f.write(data)
	return path


def rgba(im):
	im = im.convert('RGBA')
	# the engine draws a texel or not (alpha 0 is clear): the antialiased edge is kept as alpha for a later blend
	return im


def main_colour(im):
	counts = {}
	for r, g, b, a in im.get_flattened_data():
		if a >= 250:
			counts[(r, g, b)] = counts.get((r, g, b), 0) + 1
	return max(counts, key=counts.get) if counts else (255, 255, 255)


def symbol(im):
	"""The clear area enclosed by the button, in the button's colour, with a dark outline; cropped."""
	w, h = im.size
	alpha = [im.getpixel((x, y))[3] for y in range(h) for x in range(w)]
	clear = [a < 128 for a in alpha]
	outside = [False] * (w * h)
	stack = [i for i in range(w * h) if (i % w in (0, w - 1) or i // w in (0, h - 1)) and clear[i]]
	for i in stack:
		outside[i] = True
	while stack:
		i = stack.pop()
		x, y = i % w, i // w
		for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
			if 0 <= nx < w and 0 <= ny < h:
				j = ny * w + nx
				if clear[j] and not outside[j]:
					outside[j] = True
					stack.append(j)
	hole = [clear[i] and not outside[i] for i in range(w * h)]
	if not any(hole):
		return None
	col = main_colour(im)
	ring = 3   # the outline, in the 64-px icon's pixels
	out = Image.new('RGBA', (w, h), (0, 0, 0, 0))
	px = out.load()
	for i in range(w * h):
		if not hole[i]:
			continue
		x, y = i % w, i // w
		for dy in range(-ring, ring + 1):
			for dx in range(-ring, ring + 1):
				if dx * dx + dy * dy <= ring * ring + 1:
					nx, ny = x + dx, y + dy
					if 0 <= nx < w and 0 <= ny < h and px[nx, ny][3] == 0:
						px[nx, ny] = (16, 16, 16, 255)
	for i in range(w * h):
		if hole[i]:
			px[i % w, i // w] = col + (255,)
	return out.crop(out.getbbox())


def png_bytes(im):
	b = io.BytesIO()
	im.save(b, 'PNG', optimize=True)
	return b.getvalue()


def main():
	ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
	ap.add_argument('--zip')
	ap.add_argument('--dir')
	ap.add_argument('--out', default=OUT)
	args = ap.parse_args()
	tmp = None
	if args.dir:
		src = args.dir
	else:
		tmp = tempfile.mkdtemp(prefix='kenney_')
		z = args.zip or download(tmp)
		with zipfile.ZipFile(z) as zf:
			zf.extractall(tmp)
		src = tmp
	lic = open(os.path.join(src, 'License.txt'), encoding='utf-8', errors='replace').read()
	version = lic.split('(', 1)[1].split(')', 1)[0] if '(' in lic else '?'
	os.makedirs(args.out, exist_ok=True)
	written = {}   # content hash -> the relative path written

	def put(data, rel):
		hsh = hashlib.sha1(data).hexdigest()
		if hsh in written:
			return written[hsh]
		path = os.path.join(args.out, rel)
		os.makedirs(os.path.dirname(path), exist_ok=True)
		with open(path, 'wb') as f:
			f.write(data)
		written[hsh] = rel
		return rel

	# one clear margin cropped off every icon: the widest every icon has, so the buttons keep their sizes to each other and
	# the engine's icon height is the buttons' (the pack's 64-px canvas leaves about 8 px round a face button)
	files = set()
	for key, brand, name, buttons, pad in LAYOUTS:
		files.update(v[0] for v in buttons.values())
		files.update(pad.values())
	margin = 64
	for f in files:
		im = rgba(Image.open(os.path.join(src, f)))
		x0, y0, x1, y1 = im.getchannel('A').point(lambda a: 255 if a >= 128 else 0).getbbox()
		margin = min(margin, x0, y0, im.width - x1, im.height - y1)

	def icon(rel_src):
		folder, name = rel_src.split('/Default/')
		im = rgba(Image.open(os.path.join(src, rel_src)))
		im = im.crop((margin, margin, im.width - margin, im.height - margin))
		return im, put(png_bytes(im), DIRS[folder] + '/' + name)

	lines = [
		'# The controller icons (app/pad_icons.h, .claude/docs/engine/CONTROLLERS.md), written by tools/dev/controller_icons.py from',
		'# Kenney\'s Input Prompts %s (CC0, www.kenney.nl; LICENSE.txt). Regenerate rather than edit; a mod\'s copy wins.' % version,
		'# [brand]: a choice of the CONTROLLER ICONS row. [layout]: a brand\'s pad (which pads are which: pads.bdat); a',
		'# button\'s line is `file "NAME" "SHORT"` (the text when the icon is not drawn, and the short one',
		'# where room is tight); `sym_<face>` is the face\'s bare symbol for the battle prompts. Files relative to this one.',
		'',
	]
	for key, name in BRANDS:
		lines += ['[brand]', 'key = ' + key, 'name = "%s"' % name, '']
	for key, brand, name, buttons, pad in LAYOUTS:
		lines += ['[layout]', 'key = ' + key, 'brand = ' + brand, 'name = "%s"' % name]
		for b in BUTTONS:
			if b in buttons:
				f, text, short = buttons[b]
			else:
				f, text, short = pad[b], DPAD_TEXT[b], DPAD_TEXT[b]
			im, rel = icon(f)
			lines.append('%s = %s "%s" "%s"' % (b, rel, text, short))
			if b in FACES:
				sym = symbol(im)
				if sym is not None:
					base = os.path.splitext(rel)[0]
					lines.append('sym_%s = %s' % (b, put(png_bytes(sym), base + '_symbol.png')))
		lines.append('')
	with open(os.path.join(args.out, 'icons.bdat'), 'w', encoding='utf-8') as f:
		f.write('\n'.join(lines))
	with open(os.path.join(args.out, 'LICENSE.txt'), 'w', encoding='utf-8') as f:
		f.write('The PNG files under this directory are from Kenney\'s "Input Prompts" (%s), www.kenney.nl,\n' % version)
		f.write('released under Creative Commons Zero (CC0 1.0): http://creativecommons.org/publicdomain/zero/1.0/\n')
		f.write('The *_symbol.png files are cut from them by tools/dev/controller_icons.py.\n\n')
		f.write('The button shapes and names they depict are trademarks of their owners (Sony Interactive Entertainment,\n')
		f.write('Microsoft, Nintendo, Valve). They are used only to tell the player which button to press; this project is not\n')
		f.write('affiliated with or endorsed by them.\n')
	print('%d files, %d layouts, %d px cropped round each icon -> %s' % (len(written), len(LAYOUTS), margin, args.out))


if __name__ == '__main__':
	main()
