/* paths.c — where the game keeps its files. */
#include "paths.h"
#include "font_text.h"
#include "../script/content.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>
#include <sys/types.h>

#include <SDL3/SDL_filesystem.h>
#ifdef _WIN32
#include <direct.h>
#define bust_mkdir(p) _mkdir(p)
#define bust_getcwd(b, n) _getcwd((b), (int)(n))
#ifndef S_ISDIR
#define S_ISDIR(m) (((m) & _S_IFMT) == _S_IFDIR)
#endif
#else
#include <unistd.h>
#define bust_mkdir(p) mkdir((p), 0755)
#define bust_getcwd(b, n) getcwd((b), (n))
#endif

char const *bust_exe_dir(char const *const argv0)
{
	static char cache[1024];
	if (cache[0]) {
		return cache;
	}
	char const *const base = SDL_GetBasePath();
	if (base && *base) {
		snprintf(cache, sizeof cache, "%s", base);
		for (char *p = cache; *p; p++) {
			if (*p == '\\') {
				*p = '/';
			}
		}
		return cache;
	}
	char const *const slash = argv0 ? strrchr(argv0, '/') : NULL;
	if (slash) {
		snprintf(cache, sizeof cache, "%.*s/", (int)(slash - argv0) > 1000 ? 1000 : (int)(slash - argv0), argv0);
	} else {
		snprintf(cache, sizeof cache, "./");
	}
	return cache;
}

/* The XDG environment variable, or the spec's default when it is unset or
 * empty. */
static char const *xdg_dir(char const *const var, char const *const fallback)
{
	char const *const v = getenv(var);
	if (v && *v) {
		return v;
	}
	return fallback;
}

/* The home directory, for the spec's defaults. */
static char const *home_dir(void)
{
	char const *h = getenv("HOME");
#ifdef _WIN32
	if (!h || !*h) {
		h = getenv("USERPROFILE");
	}
#endif
	return (h && *h) ? h : ".";
}

/* Builds a base directory: the XDG one, the application's subdirectory, and
 * a trailing slash. The result is cached, so the caller should not free
 * it. */
static char const *base_dir(char const *const var, char const *const fallback, char *const cache,
	size_t const cache_size)
{
	if (cache[0]) {
		return cache;
	}
	char const *const root = xdg_dir(var, fallback);
	/* The root and the name are both bounded, so the result fits. */
	int n = snprintf(cache, cache_size, "%s/%s/", root, BUST_APP_NAME);
	if (n < 0 || (size_t)n >= cache_size) {
		cache[0] = 0;
		return cache;
	}
	return cache;
}

char const *bust_config_dir(void)
{
	static char cache[1024];
	static char fallback[1024];
	if (!fallback[0]) {
		snprintf(fallback, sizeof(fallback), "%s/.config", home_dir());
#ifdef _WIN32
		/* Windows has no XDG; %APPDATA% is the per-user config root. */
		char const *const a = getenv("APPDATA");
		if (a && *a) {
			snprintf(fallback, sizeof(fallback), "%s", a);
		}
#endif
	}
	return base_dir("XDG_CONFIG_HOME", fallback, cache, sizeof(cache));
}

char const *bust_data_dir(void)
{
	static char cache[1024];
	/* The default is ~/.local/share, and it needs the home directory
	 * built in. */
	static char fallback[1024];
	if (!fallback[0]) {
		snprintf(fallback, sizeof(fallback), "%s/.local/share", home_dir());
	}
	return base_dir("XDG_DATA_HOME", fallback, cache, sizeof(cache));
}

char const *bust_state_dir(void)
{
	static char cache[1024];
	static char fallback[1024];
	if (!fallback[0]) {
		snprintf(fallback, sizeof(fallback), "%s/.local/state", home_dir());
	}
	return base_dir("XDG_STATE_HOME", fallback, cache, sizeof(cache));
}

char const *bust_cache_dir(void)
{
	static char cache[1024];
	static char fallback[1024];
	if (!fallback[0]) {
#if defined(_WIN32)
		/* the machine's own profile (Local), not the one that roams with the user (%APPDATA%) */
		char const *const l = getenv("LOCALAPPDATA");
		if (l && *l) {
			snprintf(fallback, sizeof fallback, "%s", l);
		} else {
			snprintf(fallback, sizeof fallback, "%s/AppData/Local", home_dir());
		}
#elif defined(__APPLE__)
		snprintf(fallback, sizeof fallback, "%s/Library/Caches", home_dir());   /* macOS; iOS: the app's container */
#else
		snprintf(fallback, sizeof fallback, "%s/.cache", home_dir());
#endif
	}
	return base_dir("XDG_CACHE_HOME", fallback, cache, sizeof(cache));
}

char const *bust_config_path(char const *const name)
{
	static char cache[1200];
	snprintf(cache, sizeof(cache), "%s%s", bust_config_dir(), name ? name : "");
	return cache;
}

bool bust_make_dirs(char const *const path)
{
	if (!path || !*path) {
		return false;
	}
	/* Create each parent in turn. The path ends with a slash, so the
	 * last component is the directory itself. */
	char buf[1200];
	snprintf(buf, sizeof(buf), "%s", path);
	size_t n = strlen(buf);
	while (n > 1 && (buf[n - 1] == '/' || buf[n - 1] == '\\')) {
		buf[--n] = 0;
	}
	for (char *p = buf + 1; *p; p++) {
		if (*p != '/' && *p != '\\') {
			continue;
		}
		*p = 0;
		/* An existing directory is not an error. */
		bust_mkdir(buf);
		*p = '/';
	}
	bust_mkdir(buf);
	struct stat st;
	return stat(buf, &st) == 0 && S_ISDIR(st.st_mode);
}

bool bust_write_file(char const *const path, void const *const data, size_t const n, bool const make_parents)
{
	if (!path || (!data && n)) {
		return false;
	}
	if (make_parents) {
		char dir[1200];
		snprintf(dir, sizeof dir, "%s", path);
		char *const slash = strrchr(dir, '/');
		if (slash && slash != dir) {
			*slash = 0;
			if (!bust_make_dirs(dir)) {
				return false;
			}
		}
	}
	FILE *const f = fopen(path, "wb");
	if (!f) {
		return false;
	}
	bool ok = fwrite(data, 1, n, f) == n;
	if (fclose(f) != 0) {
		ok = false;
	}
	return ok;
}

void bust_absolute_path(char const *const path, char *const out, size_t const n)
{
	bool const abs = path[0] == '/' || path[0] == '\\' || (path[0] && path[1] == ':');
	char cwd[1024];
	if (abs || !bust_getcwd(cwd, sizeof cwd)) {
		snprintf(out, n, "%s", path); return;
	}
	snprintf(out, n, "%s/%s", cwd, path[0] == '.' && (path[1] == '/' || path[1] == '\\') ? path + 2 : path);
}

char const *bust_default_settings_path(void)
{
	static char cache[1200];
	snprintf(cache, sizeof(cache), "%ssettings.txt", bust_config_dir());
	return cache;
}

void bust_engine_dirs_init(char const *const argv0)
{
	/* beside the program: bin/../scripts (the build tree's engine/build/.., the archives, the Flatpak's /app), or a macOS
	 * bundle's Contents/MacOS/../Resources/scripts; else the tree the binary was built from (a binary copied out of it) */
	char const *const exe = bust_exe_dir(argv0);
	static char const *const script_dirs[] = { "../scripts", "../Resources/scripts" };
	static char const *const font_dirs[] = { "fonts", "../Resources/fonts" };
	char sd[1100], fd[1100];
	int found = -1;
	for (int i = 0; i < 2 && found < 0; i++) {
		char probe[1200];
		snprintf(sd, sizeof sd, "%s%s", exe, script_dirs[i]);
		snprintf(probe, sizeof probe, "%s/data/menus/main.bdat", sd);
		FILE *const pf = fopen(probe, "r");
		if (pf) {
			fclose(pf); found = i;
		}
	}
	if (found < 0) {
		snprintf(sd, sizeof sd, "%s%s", exe, script_dirs[0]);
#ifdef BUST_ENGINE_SCRIPTS_SOURCE
		snprintf(sd, sizeof sd, "%s", BUST_ENGINE_SCRIPTS_SOURCE);
#endif
	}
	bust_content_set_engine_scripts(sd);
	/* the open fonts fetched at build time sit beside the program (tools/fetch_fonts.sh: build/fonts) */
	snprintf(fd, sizeof fd, "%s%s", exe, font_dirs[found == 1 ? 1 : 0]);
	bust_font_text_set_dir(fd);
}
