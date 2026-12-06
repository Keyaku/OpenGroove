#!/usr/bin/env python3
"""vk_effect.py — builds a shader effect for the Vulkan back end (.claude/docs/engine/SHADERS.md "Under Vulkan").

An effect is GLSL inside a Lua file; OpenGL compiles it when the effect is chosen, Vulkan takes SPIR-V and the engine has
no shader compiler. This writes <id>.spv beside each <id>.lua: the effect's stages compiled with glslc (the Vulkan SDK's
or shaderc's), each with the hash of its GLSL (carriage returns left out), and the parameters' ids in order. The engine refuses a file whose ids or
hashes are not the Lua file's (run this again after changing an effect).

	tools/vk_effect.py                      every engine/scripts/shaders/*.lua
	tools/vk_effect.py <mod>/shaders/x.lua  that one

The file, little-endian 32-bit words: 'BGFX', the format's version (VERSION), the parameters' count, the stages' count; 32 bytes a parameter id; per
stage its kind (0 shade, 1 post, 2 screen), its GLSL's FNV-1a hash, its SPIR-V's word count and the words.
"""
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
VK = os.path.join(HERE, '..', 'src', 'gfx', 'vk')
STAGES = (('shade', 'scene.frag'), ('post', 'fx_post.glsl'), ('screen', 'fx_screen.glsl'))
MAX_PARAMS = 8
VERSION = 2   # counts the changes of what the scene's vertex shaders hand a shade stage (src/app/shaders.c reads the same)


def tokens(src):
	"""The Lua file's names, strings and symbols (comments dropped), enough to find `key = "string"` and the tables."""
	out, i, n = [], 0, len(src)

	def long_open(j):   # the level of a long bracket opening at j, or -1
		if src[j] != '[':
			return -1
		k = j + 1
		while k < n and src[k] == '=':
			k += 1
		return k - j - 1 if k < n and src[k] == '[' else -1

	def long_read(j, level):   # the text of a long bracket whose opening is at j, and the index past its close
		start = j + level + 2
		close = ']' + '=' * level + ']'
		end = src.find(close, start)
		if end < 0:
			raise SystemExit('an unclosed long string')
		text = src[start:end]
		if text.startswith('\r\n'):
			text = text[2:]
		elif text.startswith('\n'):
			text = text[1:]
		return text, end + len(close)

	while i < n:
		c = src[i]
		if c.isspace():
			i += 1
		elif src.startswith('--', i):
			lv = long_open(i + 2) if i + 2 < n else -1
			if lv >= 0:
				_, i = long_read(i + 2, lv)
			else:
				e = src.find('\n', i)
				i = n if e < 0 else e
		elif c == '[' and long_open(i) >= 0:
			text, i = long_read(i, long_open(i))
			out.append(('str', text))
		elif c in '"\'':
			j, buf = i + 1, []
			esc = {'n': '\n', 't': '\t', 'r': '\r', '\\': '\\', '"': '"', "'": "'", '\n': '\n'}
			while j < n and src[j] != c:
				if src[j] == '\\' and j + 1 < n:
					buf.append(esc.get(src[j + 1], src[j + 1]))
					j += 2
				else:
					buf.append(src[j])
					j += 1
			out.append(('str', ''.join(buf)))
			i = j + 1
		elif c.isalpha() or c == '_':
			j = i
			while j < n and (src[j].isalnum() or src[j] == '_'):
				j += 1
			out.append(('name', src[i:j]))
			i = j
		else:
			out.append(('sym', c))
			i += 1
	return out


def read_effect(path):
	"""The stages' GLSL and the parameters' ids of an effect's Lua file."""
	with open(path, encoding='utf-8', newline='') as f:
		toks = tokens(f.read())
	stages, params, depth, params_depth = {}, [], 0, -1
	for k, (kind, val) in enumerate(toks):
		if kind == 'sym' and val == '{':
			depth += 1
		elif kind == 'sym' and val == '}':
			if depth == params_depth:
				params_depth = -1
			depth -= 1
		if kind != 'name' or k + 2 >= len(toks) or toks[k + 1] != ('sym', '='):
			continue
		nxt = toks[k + 2]
		if val == 'params' and depth == 1 and nxt == ('sym', '{'):
			params_depth = depth + 1
		elif val == 'id' and params_depth >= 0 and depth == params_depth + 1 and nxt[0] == 'str':
			params.append(nxt[1])
		elif depth == 1 and nxt[0] == 'str':
			for name, _ in STAGES:
				if val == name:
					stages[name] = nxt[1]
				elif val == name + '_file':
					with open(os.path.join(os.path.dirname(path), nxt[1]), encoding='utf-8', newline='') as f:
						stages[name] = f.read()
	return stages, params


def fnv(text):
	h = 0x811c9dc5
	for b in text.encode('utf-8'):
		if b != 13:   # carriage returns left out: a checkout's line endings do not make the build stale
			h = ((h ^ b) * 0x01000193) & 0xffffffff
	return h


def compile_stage(template, code, params):
	with open(os.path.join(VK, template), encoding='utf-8') as f:
		src = f.read()
	defs = ''.join('#define fx_%s pc.fx_p[%d]\n' % (p, k) for k, p in enumerate(params))
	if '//@FX@' not in src:
		raise SystemExit(template + ' has no marker')
	src = src.replace('//@FX@', defs + '#line 1\n' + code, 1)
	src = src.replace('#version 450\n', '#version 450\n#define FX 1\n', 1)
	with tempfile.TemporaryDirectory() as tmp:
		out = os.path.join(tmp, 'o.spv')
		r = subprocess.run(['glslc', '--target-env=vulkan1.3', '-O', '-fshader-stage=frag', '-o', out, '-'], input=src.encode('utf-8'),
			capture_output=True)
		if r.returncode:
			raise SystemExit(r.stderr.decode('utf-8', 'replace'))
		with open(out, 'rb') as f:
			return f.read()


def build(path):
	stages, params = read_effect(path)
	if not stages:
		raise SystemExit(path + ': no shade, post or screen stage found')
	if len(params) > MAX_PARAMS:
		raise SystemExit(path + ': more than %d parameters' % MAX_PARAMS)
	parts = []
	for kind, (name, template) in enumerate(STAGES):
		if name not in stages:
			continue
		spv = compile_stage(template, stages[name], params)
		parts.append(struct.pack('<III', kind, fnv(stages[name]), len(spv) // 4) + spv)
	blob = struct.pack('<4sIII', b'BGFX', VERSION, len(params), len(parts))
	for p in params:
		blob += p.encode('utf-8')[:31].ljust(32, b'\0')
	out = os.path.splitext(path)[0] + '.spv'
	with open(out, 'wb') as f:
		f.write(blob + b''.join(parts))
	print('wrote %s (%s; %d parameters; %d bytes)' % (out, ', '.join(n for n, _ in STAGES if n in stages), len(params), len(blob) + sum(len(p) for p in parts)))


def main():
	paths = sys.argv[1:]
	if not paths:
		d = os.path.join(HERE, '..', 'scripts', 'shaders')
		paths = sorted(os.path.join(d, f) for f in os.listdir(d) if f.endswith('.lua'))
	for p in paths:
		build(p)


if __name__ == '__main__':
	main()
