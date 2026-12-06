/* ios.c — the iOS start-up (.claude/docs/engine/IOS.md): the game data the player copies into the app's Documents (the Files app's
 * "On My iPhone" folder: UIFileSharingEnabled), the engine's own files in Library, the committed scripts from the bundle,
 * then the engine on the main thread (UIKit's: SDL's events and the GL context live there). */
#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#include "ios.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "../app/bundled_pack.h"
#include "../app/paths.h"

static bool is_dir(char const *const path)
{
	struct stat st;
	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* KEY=VALUE lines (# comments) into the environment, overriding: the only way to give an iOS app BUST_* variables. */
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

void bust_ios_setup(void)
{
	/* the music plays with the ring / silent switch on silent, as a game's sound does (SDL's default is "ambient") */
	SDL_SetHint(SDL_HINT_AUDIO_CATEGORY, "playback");
	SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");   /* wide until the settings say otherwise (main.c, ORIENTATION) */
	char const *const home = getenv("HOME");   /* the app's container */
	if (!home || !*home) {
		return;
	}
	char docs[1024], own[1024], buf[1200];
	snprintf(docs, sizeof docs, "%s/Documents", home);
	snprintf(own, sizeof own, "%s/Library/Application Support", home);
	bust_make_dirs(docs);
	bust_make_dirs(own);
	/* stdout and stderr go to the device's console only. A development build's are files the Files app shows; a
	 * release's log is the engine's own messages in the same log.txt (util/bust_a_groove.c, at most 1 MB a run). */
	snprintf(buf, sizeof buf, "%s/log.txt", docs);
#ifndef BUST_RELEASE
	if (freopen(buf, "w", stderr)) {
		setvbuf(stderr, NULL, _IONBF, 0);
	}
	snprintf(buf, sizeof buf, "%s/stdout.txt", docs);
	if (freopen(buf, "w", stdout)) {
		setvbuf(stdout, NULL, _IOLBF, 0);
	}
#else
	bust_log_to_file(buf);
#endif
	snprintf(buf, sizeof buf, "%s/config", own);
	setenv("XDG_CONFIG_HOME", buf, 0);
	snprintf(buf, sizeof buf, "%s/data", own);
	setenv("XDG_DATA_HOME", buf, 0);
	snprintf(buf, sizeof buf, "%s/state", own);
	setenv("XDG_STATE_HOME", buf, 0);
	snprintf(buf, sizeof buf, "%s/disc", docs);
	if (is_dir(buf)) {
		setenv("BUST_DISC", buf, 0);
	}
	/* a pack: game.pack, else the first *.bustpak or *.obb by name (what `bustpack pack` / `bustpack obb` write); a prepared
	 * package's own pack (app/bundled_pack.h) is copied to game.pack on its first start, so the plain app's updates keep it */
	snprintf(buf, sizeof buf, "%s/game.pack", docs);
	{
		char src[1200];
		if (bust_bundled_pack_find(src, sizeof src, NULL) && !bust_bundled_pack_copy(src, buf, NULL, NULL)) {
			fprintf(stderr, "ios: cannot copy the bundled pack to %s\n", buf);
		}
	}
	if (access(buf, R_OK) == 0) {
		setenv("BUST_PACK", buf, 0);
	} else {
		char best[256] = "";
		DIR *const d = opendir(docs);
		for (struct dirent const *e = d ? readdir(d) : NULL; e; e = readdir(d)) {
			size_t const n = strlen(e->d_name);
			bool const pack = (n > 8 && !strcmp(e->d_name + n - 8, ".bustpak")) || (n > 4 && !strcmp(e->d_name + n - 4, ".obb"));
			if (pack && e->d_name[0] != '.' && (!best[0] || strcmp(e->d_name, best) < 0)) {
				snprintf(best, sizeof best, "%s", e->d_name);
			}
		}
		if (d) {
			closedir(d);
		}
		if (best[0]) {
			snprintf(buf, sizeof buf, "%s/%s", docs, best); setenv("BUST_PACK", buf, 0);
		}
	}
	read_env((snprintf(buf, sizeof buf, "%s/env.txt", docs), buf));
	/* the content scripts extracted from the disc (CONTENT.md); the default is disc/../scripts, inside Documents */
	snprintf(buf, sizeof buf, "%s/scripts", own);
	setenv("BUST_SCRIPTS", buf, 0);
	/* engine/scripts, copied into the bundle by ios/build.sh: read in place */
	char const *const base = SDL_GetBasePath();
	if (base) {
		snprintf(buf, sizeof buf, "%sscripts", base);
		setenv("BUST_ENGINE_SCRIPTS", buf, 0);
	}
	if (chdir(docs) != 0) {
		fprintf(stderr, "cannot chdir to %s\n", docs);
	}
	fprintf(stderr, "ios: documents %s, disc %s, pack %s\n", docs,
		getenv("BUST_DISC") ? getenv("BUST_DISC") : "(none)", getenv("BUST_PACK") ? getenv("BUST_PACK") : "(none)");
}

/* SDL's UIApplicationMain calls this on the main thread. The engine's deepest frames fit 512 KiB (a desktop run under
 * `ulimit -s 512`, IOS.md); the main thread has 1 MiB. */
int SDL_main(int const argc, char *argv[])
{
	bust_ios_setup();
	return bust_engine_main(argc, argv);
}
#endif
#endif
