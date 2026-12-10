#!/usr/bin/env python3
"""settings_matrix.py DISC [--jobs N] [--validation] [--keep] [--limit N] [--only NAME]: the settings in combination (make test-matrix).

Every value of every OPTIONS > SYSTEM row (the game's own list, `bust_a_groove --list-settings`), with the scene and the
screen shader as two more rows, in an all-pairs set: every value of each row meets every value of every other row in
at least one configuration. To that, every combination of the graphics type, the renderer and the scene shader, the
rest as a fresh file has them. Each configuration is the game itself, off screen and muted, in scratch directories,
run twice with scripts/auto/settings_matrix.lua: set from the main menu by the console's `system` lines and a round
played, then booted again from the settings file that run saved and a round played. A crash, a hang (no end within the
time-out), a failed expect (the menu or the round not reached), a DATA PROBLEM line or, with --validation, a Vulkan
validation message fails it. Each run's load time, slowest pass in the menu, slowest and median pass in play, the passes
over 33 ms and the peak anonymous memory (RssAnon sampled every 0.2 s: the heap and buffers, the libraries' pages left
out; the graphics driver's heap is in it) are reported, the worst first; a peak over 100 MB is flagged (CLAUDE.md's
budget). The logs are kept in build/test-matrix/
for the configurations that failed (all of them with --keep). --limit N runs the first N configurations alone (a trial), --only NAME one (pairs-27).
Exit 1 on any failure.
"""
import itertools
import os
import random
import shutil
import subprocess
import sys
import threading
import time

ENGINE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = os.path.join(ENGINE, 'build', 'bust_a_groove')
SCRIPT = os.path.join(ENGINE, 'scripts', 'auto', 'settings_matrix.lua')
OUT = os.path.join(ENGINE, 'build', 'test-matrix')
TIMEOUT_S = 240
MEMORY_MB = 100

# the shader rows: what each value writes into shaders.txt
SHADERS = {
	'scene_shader': {'off': '', 'cel': 'effect cel\n', 'cel_plain': 'effect cel\nparam cel ink 0\nparam cel stage 0\n'},
	'screen_shader': {'off': '', 'crt': 'screen crt\n'},
}


def system_rows():
	"""The SYSTEM rows and their values, as the console's `system` names them; and what was left out, and why."""
	out = subprocess.run([GAME, '--list-settings'], capture_output=True, text=True, check=True).stdout
	rows, left = {}, []
	for line in out.splitlines():
		words = line.split()
		if not words:
			continue
		name, values = words[0], [v for v in words[1:] if v not in ('next', 'prev', '-')]
		if len(values) < 2:
			left.append('%s (%s)' % (name, 'no value to choose' if not values else 'one value: ' + values[0]))
			continue
		rows[name] = values
	return rows, left


def all_pairs(dims, seed=1):
	"""A greedy all-pairs set over dims (name: values), the same every run."""
	names = list(dims)
	sizes = [len(dims[n]) for n in names]
	uncovered = set()
	for i, j in itertools.combinations(range(len(names)), 2):
		for a in range(sizes[i]):
			for b in range(sizes[j]):
				uncovered.add((i, a, j, b))
	rnd = random.Random(seed)
	tests = []

	def gain(cand, k, v):
		return sum(1 for m, w in enumerate(cand) if w is not None and m != k
			and ((min(k, m), v if k < m else w, max(k, m), w if k < m else v) in uncovered))

	while uncovered:
		first = min(uncovered)
		best, best_n = None, -1
		for _ in range(24):
			cand = [None] * len(names)
			cand[first[0]], cand[first[2]] = first[1], first[3]
			order = [k for k in range(len(names)) if cand[k] is None]
			rnd.shuffle(order)
			for k in order:
				scores = [gain(cand, k, v) for v in range(sizes[k])]
				top = max(scores)
				cand[k] = rnd.choice([v for v, s in enumerate(scores) if s == top])
			n = sum(1 for i, j in itertools.combinations(range(len(names)), 2) if (i, cand[i], j, cand[j]) in uncovered)
			if n > best_n:
				best, best_n = cand, n
		for i, j in itertools.combinations(range(len(names)), 2):
			uncovered.discard((i, best[i], j, best[j]))
		tests.append({names[k]: dims[names[k]][v] for k, v in enumerate(best)})
	return tests


def configurations(rows):
	dims = dict(rows)
	for name, values in SHADERS.items():
		dims[name] = list(values)
	pairs = all_pairs(dims)
	exhaustive = []
	for g, r, sc in itertools.product(rows.get('graphics_type', ['custom']), rows.get('renderer', ['opengl']), SHADERS['scene_shader']):
		exhaustive.append({'graphics_type': g, 'renderer': r, 'scene_shader': sc, 'screen_shader': 'off'})
	return [('pairs-%02d' % i, c) for i, c in enumerate(pairs)] + [('full-%02d' % i, c) for i, c in enumerate(exhaustive)]


def rss_anon_kb(pid):
	"""The process's anonymous resident memory (its heap and buffers; the libraries' pages left out), KB; 0 when gone."""
	try:
		with open('/proc/%d/status' % pid) as f:
			for line in f:
				if line.startswith('RssAnon:'):
					return int(line.split()[1])
	except OSError:
		pass
	return 0


def run_game(env, args, log_path):
	"""The game run to its end or the time-out: its exit status (negative: the signal; None: timed out) and its peak
	anonymous memory (KB, sampled every 0.2 s)."""
	with open(log_path, 'w') as log:
		proc = subprocess.Popen([GAME] + args, stdout=log, stderr=subprocess.STDOUT, env=env, cwd=ENGINE)
		peak = [0]
		done = threading.Event()

		def sample():
			while not done.wait(0.2):
				peak[0] = max(peak[0], rss_anon_kb(proc.pid))

		sampler = threading.Thread(target=sample)
		sampler.start()
		timer = threading.Timer(TIMEOUT_S, proc.kill)
		timer.start()
		_, status, _ = os.wait4(proc.pid, 0)
		timed_out = not timer.is_alive()
		timer.cancel()
		done.set()
		sampler.join()
		proc.returncode = os.waitstatus_to_exitcode(status)
	return (None if timed_out else proc.returncode), peak[0]


def parse(log_path):
	text = open(log_path, errors='replace').read()
	got = {}
	for line in text.splitlines():
		if 'matrix: menu_ms=' in line:   # the result line (the script's other "matrix:" lines are its slow passes)
			for kv in line.split('matrix: ', 1)[1].split():
				k, _, v = kv.partition('=')
				got[k] = float(v)
	got['slow'] = [l.split('matrix: ', 1)[1] for l in text.splitlines() if 'matrix: slow pass' in l]
	got['fails'] = [l.split('auto: ', 1)[1] for l in text.splitlines() if 'auto: FAIL' in l or ('auto: ' in l and 'error' in l.lower())]
	got['data'] = sum(1 for l in text.splitlines() if 'DATA PROBLEM' in l)
	got['vuids'] = text.count('VUID')
	got['renderer'] = next((l.split('renderer: ', 1)[1][:40] for l in reversed(text.splitlines()) if l.startswith('renderer: ')), '?')
	return got


def run_config(name, cfg, disc, validation):
	d = os.path.join(OUT, name)
	shutil.rmtree(d, ignore_errors=True)
	for sub in ('cfg/bust_a_groove', 'data', 'cache', 'rt', 's'):
		os.makedirs(os.path.join(d, sub))
	os.chmod(os.path.join(d, 'rt'), 0o700)
	shaders = SHADERS['scene_shader'][cfg.get('scene_shader', 'off')] + SHADERS['screen_shader'][cfg.get('screen_shader', 'off')]
	with open(os.path.join(d, 'cfg/bust_a_groove/shaders.txt'), 'w') as f:
		f.write(shaders)
	order = sorted((k for k in cfg if k not in SHADERS), key=lambda k: (k != 'graphics_type', k))
	lines = ';'.join('system %s %s' % (k, cfg[k]) for k in order)
	env = dict(os.environ, XDG_CONFIG_HOME=os.path.join(d, 'cfg'), XDG_DATA_HOME=os.path.join(d, 'data'),
		XDG_CACHE_HOME=os.path.join(d, 'cache'), XDG_RUNTIME_DIR=os.path.join(d, 'rt'), SDL_VIDEODRIVER='offscreen',
		SDL_AUDIODRIVER='dummy', BUST_STRICT_DATA='1', MATRIX_LINES=lines)
	if validation:
		env['VK_INSTANCE_LAYERS'] = 'VK_LAYER_KHRONOS_validation'
	args = ['--disc', disc, '--settings', os.path.join(d, 's', 'settings.txt'), '--auto', SCRIPT]
	result = {'name': name, 'cfg': cfg, 'dir': d, 'runs': []}
	for phase in ('set', 'boot'):
		env['MATRIX_BOOT'] = '1' if phase == 'boot' else '0'
		log = os.path.join(d, phase + '.log')
		t0 = time.time()
		rc, rss = run_game(env, args, log)
		got = parse(log)
		got.update(phase=phase, rc=rc, rss_mb=rss / 1024.0, wall=time.time() - t0, log=log)
		why = []
		if rc is None:
			why.append('no end in %d s' % TIMEOUT_S)
		elif rc < 0:
			why.append('killed by signal %d (a crash)' % -rc)
		elif rc != 0:
			why.append('exit %d' % rc)
		why += got['fails']
		if got['data']:
			why.append('%d DATA PROBLEM lines' % got['data'])
		if validation and got['vuids']:
			why.append('%d Vulkan validation messages' % got['vuids'])
		got['why'] = why
		result['runs'].append(got)
		if why:
			break   # the boot run needs the first one's settings file
	return result


def main():
	argv = sys.argv[1:]
	if not argv or argv[0].startswith('-'):
		print(__doc__)
		return 2
	disc, jobs, validation, keep = argv[0], 8, '--validation' in argv, '--keep' in argv
	if '--jobs' in argv:
		jobs = int(argv[argv.index('--jobs') + 1])
	rows, left = system_rows()
	configs = configurations(rows)
	if '--limit' in argv:
		configs = configs[:int(argv[argv.index('--limit') + 1])]
	if '--only' in argv:
		configs = [c for c in configs if c[0] == argv[argv.index('--only') + 1]]
	print('settings matrix: %d SYSTEM rows (%s), %d configurations (%d all-pairs, %d graphics type x renderer x scene shader), %d at a time'
		% (len(rows), ', '.join('%s %d' % (k, len(v)) for k, v in rows.items()), len(configs),
		sum(1 for n, _ in configs if n.startswith('pairs')), sum(1 for n, _ in configs if n.startswith('full')), jobs))
	if left:
		print('left out: ' + '; '.join(left))
	os.makedirs(OUT, exist_ok=True)
	t0 = time.time()
	results = []
	lock = threading.Lock()
	queue = list(configs)

	def worker():
		while True:
			with lock:
				if not queue:
					return
				name, cfg = queue.pop(0)
			try:
				r = run_config(name, cfg, disc, validation)
			except Exception as e:   # a configuration whose run or report broke fails: it is never dropped
				r = {'name': name, 'cfg': cfg, 'dir': os.path.join(OUT, name),
					'runs': [{'phase': 'set', 'why': ['the driver failed: %r' % e], 'rss_mb': 0, 'log': os.path.join(OUT, name)}]}
			with lock:
				results.append(r)
				bad = [w for run in r['runs'] for w in run['why']]
				print('%-8s %s%s' % (name, 'FAIL ' if bad else 'ok   ', '; '.join(bad)), flush=True)

	threads = [threading.Thread(target=worker) for _ in range(jobs)]
	for t in threads:
		t.start()
	for t in threads:
		t.join()

	failed = [r for r in results if any(run['why'] for run in r['runs'])]
	runs = [run for r in results for run in r['runs']]

	def worst(key, unit, n=5):
		rows_ = sorted(((run.get(key, 0), r['name'], run['phase'], r['cfg']) for r in results for run in r['runs']), key=lambda x: -x[0])[:n]
		print('the highest %s:' % key)
		for v, name, phase, cfg in rows_:
			print('  %8.1f %s  %s (%s): %s' % (v, unit, name, phase, ' '.join('%s=%s' % kv for kv in sorted(cfg.items()))))

	print()
	worst('load_ms', 'ms')
	worst('round_ms', 'ms')
	worst('median_ms', 'ms')
	worst('over33', 'passes')
	worst('menu_ms', 'ms')
	worst('rss_mb', 'MB')
	over = sorted({r['name'] for r in results for run in r['runs'] if run['rss_mb'] > MEMORY_MB})
	if over:
		print('over %d MB of peak anonymous memory (the budget): %s' % (MEMORY_MB, ', '.join(over)))
	print()
	for r in failed:
		print('FAIL %s: %s' % (r['name'], ' '.join('%s=%s' % kv for kv in sorted(r['cfg'].items()))))
		for run in r['runs']:
			if run['why']:
				print('  %s run: %s (log %s)' % (run['phase'], '; '.join(run['why']), run['log']))
	slow = [(r['name'], run['phase'], s) for r in results for run in r['runs'] for s in run.get('slow', [])]
	if slow:
		print('passes over 33 ms in play (where in the round):')
		for name, phase, s in slow:
			print('  %s (%s): %s' % (name, phase, s))
	if not keep:
		for r in results:
			if r not in failed:
				shutil.rmtree(r['dir'], ignore_errors=True)
	print('settings matrix: %d of %d configurations passed, %d runs, %.0f s' % (len(results) - len(failed), len(results), len(runs), time.time() - t0))
	if len(results) != len(configs):
		print('FAIL: %d configurations ran, %d were made' % (len(results), len(configs)))
		return 1
	return 1 if failed else 0


if __name__ == '__main__':
	sys.exit(main())
