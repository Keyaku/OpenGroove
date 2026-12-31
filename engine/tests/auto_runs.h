/* auto_runs.h — the game itself run on an automation script under OpenGL and under Vulkan side by side (off screen,
 * muted, BUST_STRICT_DATA), each with a settings file of its own in the test's scratch configuration; for the tests that
 * check a flow the player's way (test_settings_sweep.c, test_shader_benchmark.c). A run passes when the game exits 0 (the
 * script's failures make it exit 1) and its output has the line that marks the script's end. */
#ifndef BUST_TESTS_AUTO_RUNS_H
#define BUST_TESTS_AUTO_RUNS_H

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>

typedef struct {
	char const *name;       /* the test's, for its lines and its scratch directories */
	char const *script;     /* scripts/auto/<script>.lua */
	char const *settings;   /* lines after the renderer's in each run's settings file ("" none) */
	int timeout_s;          /* each run's limit */
	char const *done;       /* a line of the output that marks the script's end */
	char const *echo;       /* a further output line kept in the test's log (NULL none); auto: and renderer: always are */
} auto_runs;

/* 0 when both runs pass; argv[1] the disc tree (none: skipped, 0). `env` is what each game's environment has besides
 * ("NAME=value ..."), where BUST_AUTO_DIR names the run's directory for a script's files; `check` (NULL none) looks at a
 * finished run's directory and returns how many things it found wrong. */
static int auto_runs_checked(auto_runs const *const t, char const *const env, int (*const check)(char const *dir, char const *run), int const argc,
	char **const argv)
{
	char exe[1200];
	struct stat st;
	snprintf(exe, sizeof exe, "%s/SCES_013.13", argc > 1 ? argv[1] : "");
	if (argc < 2 || stat(exe, &st) != 0) {
		printf("test_%s: no disc tree given: skipped\n", t->name);
		return 0;
	}
	char const *const cfg = getenv("XDG_CONFIG_HOME");
	char const *const base = cfg && *cfg ? cfg : "/tmp";
	enum { RUNS = 2 };
	static struct { int renderer; char const *name; } const runs[RUNS] = { { 2, "OpenGL" }, { 3, "Vulkan" } };
	/* both runs side by side, each game's output and exit status in its directory */
	char cmd[24576] = "", dir[RUNS][1024];
	int failed = 0;
	for (int k = 0; k < RUNS; k++) {
		char path[2200];
		snprintf(dir[k], sizeof dir[k], "%s/%s-%d", base, t->name, runs[k].renderer);
		mkdir(dir[k], 0700);
		snprintf(path, sizeof path, "%s/settings.txt", dir[k]);
		FILE *const f = fopen(path, "w");
		if (!f) {
			printf("FAIL: %s: the settings file %s cannot be written\n", runs[k].name, path);
			return 1;
		}
		/* renderer_mobile: a run that plays a phone (BUST_MOBILE_SIM) reads that one */
		fprintf(f, "renderer %d\nrenderer_mobile %d\n%s", runs[k].renderer, runs[k].renderer, t->settings);
		fclose(f);
		size_t const n = strlen(cmd);
		/* the driver's shader cache in the run's own directory: empty at each run, so a program linked on the thread
		 * that draws shows as a long pass every time, not only on a machine that never ran the game */
		snprintf(cmd + n, sizeof cmd - n, "( SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy BUST_STRICT_DATA=1 BUST_AUTO_DIR='%s' %s MESA_SHADER_CACHE_DIR='%s/driver-cache' "
			"timeout %d ./build/bust_a_groove --disc '%s' --settings '%s' --auto scripts/auto/%s.lua > '%s/out.txt' 2>&1; echo $? > '%s/rc.txt' ) & ",
			dir[k], env, dir[k], t->timeout_s, argv[1], path, t->script, dir[k], dir[k]);
	}
	snprintf(cmd + strlen(cmd), sizeof cmd - strlen(cmd), "wait");
	if (system(cmd) == -1) {
		printf("FAIL: the games cannot be run\n");
		return 1;
	}
	for (int k = 0; k < RUNS; k++) {
		char out[2200], line[1024];
		int rc = -1;
		snprintf(out, sizeof out, "%s/rc.txt", dir[k]);
		FILE *const r = fopen(out, "r");
		if (r) {
			if (fscanf(r, "%d", &rc) != 1) {
				rc = -1;
			}
			fclose(r);
		}
		/* the script's lines and the renderer's, for the log */
		printf("== %s (exit %d)\n", runs[k].name, rc);
		snprintf(out, sizeof out, "%s/out.txt", dir[k]);
		FILE *const o = fopen(out, "r");
		bool ended = false;
		while (o && fgets(line, sizeof line, o)) {
			if (strstr(line, "auto:") || strstr(line, "renderer:") || (t->echo && strstr(line, t->echo))) {
				fputs(line, stdout);
			}
			ended = ended || strstr(line, t->done) != NULL;
		}
		if (o) {
			fclose(o);
		}
		if (rc != 0 || !ended) {
			printf("FAIL: %s: %s\n", runs[k].name, !ended ? "the script did not finish" : "a step failed (above)");
			failed++;
		} else if (check && check(dir[k], runs[k].name)) {
			failed++;
		}
	}
	printf(failed ? "test_%s: FAILED\n" : "test_%s: ok\n", t->name);
	return failed ? 1 : 0;
}

static inline int auto_runs_main(auto_runs const *const t, int const argc, char **const argv) { return auto_runs_checked(t, "", NULL, argc, argv); }

#endif
