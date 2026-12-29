/* main.c — the PSP's start-up (.claude/docs/engine/PSP.md): the program's folder on the memory stick holds everything (the
 * engine's scripts and fonts, the packs, the settings and saves), then the engine's main (util/machine.h
 * bust_engine_main) on the main thread. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pspmoduleinfo.h>
#include <psppower.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "app/paths.h"
#include "gfx/ff.h"
#include "util/bust_a_groove.h"

/* The engine's deepest frames fit 512 KiB (IOS.md); the SDK's default for the main thread is 256. */
PSP_MAIN_THREAD_STACK_SIZE_KB(1024);

/* KEY=VALUE lines (# comments) into the environment, overriding: the only way to give a PSP program BUST_* variables. */
static void read_env(char const *const path)
{
	FILE *const ef = fopen(path, "r");
	if (!ef) {
		return;
	}
	char line[512];
	while (fgets(line, sizeof line, ef)) {
		line[strcspn(line, "\r\n")] = 0;
		char *const eq = strchr(line, '=');
		if (line[0] && line[0] != '#' && eq && eq != line) {
			*eq = 0; setenv(line, eq + 1, 1);
		}
	}
	fclose(ef);
}

/* Points XDG_*, BUST_PACKS_DIR / BUST_PACKS_EXTRA, BUST_SCRIPTS, BUST_ENGINE_SCRIPTS and BUST_FONTS at the program's own
 * folder (a PSP has no user folders: everything lives beside EBOOT.PBP) and reads env.txt there. */
static void setup(void)
{
	char const *const base = SDL_GetBasePath();   /* EBOOT.PBP's folder, with its slash */
	if (!base || !*base) {
		return;
	}
	static char const *const dirs[][2] = {
		{ "XDG_CONFIG_HOME", "config" }, { "XDG_DATA_HOME", "data" }, { "XDG_STATE_HOME", "state" }, { "XDG_CACHE_HOME", "cache" },
		{ "BUST_PACKS_DIR", "packs" }, { "BUST_SCRIPTS", "data/scripts" }, { "BUST_ENGINE_SCRIPTS", "scripts" }, { "BUST_FONTS", "fonts" },
	};
	char buf[1200];
	for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
		snprintf(buf, sizeof buf, "%s%s", base, dirs[i][1]);
		setenv(dirs[i][0], buf, 0);
	}
	snprintf(buf, sizeof buf, "%spacks", base);
	bust_make_dirs(buf);
	/* no pack yet: an empty disc directory, so the engine starts without its content (CONTENT.md "Fallbacks") */
	snprintf(buf, sizeof buf, "%sdata/nodata", base);
	bust_make_dirs(buf);
	setenv("BUST_NODATA", buf, 0);
	/* a pack copied beside the program is found as one in packs/ is (app/packs.h) */
	snprintf(buf, sizeof buf, "%s", base);
	buf[strlen(buf) - 1] = 0;
	setenv("BUST_PACKS_EXTRA", buf, 0);
#ifdef BUST_RELEASE
	snprintf(buf, sizeof buf, "%slog.txt", base);
	bust_log_to_file(buf);
#endif
	snprintf(buf, sizeof buf, "%senv.txt", base);
	read_env(buf);
}

/* The processor's clock (util/machine.h), MHz. A PSP starts a program at 222, its bus at 111, and a program asks the
 * system for another, up to 333; a system set to hold a clock (a custom firmware's) keeps it. The lowest clocks a round
 * holds 60 and 30 pictures a second at, the meshes transformed by the chip (gfx/mesh_chip.h), and the clock a movie
 * plays at: every frame of every movie is shown from 155 up, and 190, the lowest of the system's clock
 * sources, keeps the fifth of a frame's time to spare that the rounds' clocks keep (PSP.md "Measured", the clock a round
 * needs, a movie's clock). */
enum { CLOCK_30 = 133, CLOCK_60 = 222, CLOCK_MOVIE = 190, CLOCK_HIGHEST = 333 };

int bust_machine_clock_for(int const rate)
{
	if (rate > 0 && rate <= 30) {
		return CLOCK_30;
	}
	return CLOCK_60;
}

int bust_machine_clock_movie(void) { return CLOCK_MOVIE; }

/* The processor asked to run at `mhz`, its bus at half of it, from the lowest of the system's four clock sources that
 * reaches it; the answer is the clock the system then tells. */
int bust_machine_set_clock(int const mhz)
{
	static int const source[] = { 190, 222, 266, 333 };
	int pll = CLOCK_HIGHEST;
	for (int i = (int)(sizeof source / sizeof source[0]) - 1; i >= 0; i--) {
		if (source[i] >= mhz) {
			pll = source[i];
		}
	}
	int const cpu = mhz < pll ? mhz : pll;
	scePowerSetClockFrequency(pll, cpu, cpu / 2);
	return (int)(scePowerGetCpuClockFrequencyFloat() + 0.5f);
}

int main(int const argc, char *argv[])
{
	setup();
	/* BUST_ARGS (env.txt): the engine's command line, split at its spaces; a PSP program is started without one */
	static char line[512];
	static char *args[32];
	char const *const given = getenv("BUST_ARGS");
	if (!given || !*given) {
		return bust_engine_main(argc, argv);
	}
	int n = 0;
	args[n++] = argc > 0 ? argv[0] : line + sizeof line - 1;
	snprintf(line, sizeof line - 1, "%s", given);
	char *rest = NULL;
	for (char *w = strtok_r(line, " ", &rest); w && n < (int)(sizeof args / sizeof args[0]) - 1; w = strtok_r(NULL, " ", &rest)) {
		args[n++] = w;
	}
	args[n] = NULL;
	return bust_engine_main(n, args);
}
