/* test_paths.c — where the game keeps its files (app/paths.h): the XDG directories followed from the environment (read at the
 * first call, then cached), the application's subdirectory with a trailing slash, bust_make_dirs on nested and existing paths,
 * absolute paths. The environment is set to a scratch tree before anything is asked. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>
#ifndef _WIN32
#include <sys/wait.h>
#endif
#include <unistd.h>

#include "../src/app/paths.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static bool is_dir(char const *const p)
{
	struct stat st;
	return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

int main(void)
{
	printf("test: the game's directories\n");
	char root[96], cfg[128], data[128], state[128], want[600];
	snprintf(root, sizeof root, "/tmp/bust_paths_test_%d", (int)getpid());
	snprintf(cfg, sizeof cfg, "%s/cfg", root);
	snprintf(data, sizeof data, "%s/data dir", root);   /* a space is no trouble */
	snprintf(state, sizeof state, "%s/state", root);
	setenv("XDG_CONFIG_HOME", cfg, 1);
	setenv("XDG_DATA_HOME", data, 1);
	setenv("XDG_STATE_HOME", state, 1);

	snprintf(want, sizeof want, "%s/" BUST_APP_NAME "/", cfg);
	CHECK(!strcmp(bust_config_dir(), want), "config dir %s (want %s)", bust_config_dir(), want);
	snprintf(want, sizeof want, "%s/" BUST_APP_NAME "/", data);
	CHECK(!strcmp(bust_data_dir(), want), "data dir %s", bust_data_dir());
	snprintf(want, sizeof want, "%s/" BUST_APP_NAME "/", state);
	CHECK(!strcmp(bust_state_dir(), want), "state dir %s", bust_state_dir());
	{   /* the cache: XDG_CACHE_HOME first; without it the system's own place under the home (a child: the value is cached) */
#ifndef _WIN32
		pid_t const child = fork();
		if (child == 0) {
			char want_cache[600], home[160];
			snprintf(home, sizeof home, "%s/home", root);
			unsetenv("XDG_CACHE_HOME");
			setenv("HOME", home, 1);
#if defined(__APPLE__)
			snprintf(want_cache, sizeof want_cache, "%s/Library/Caches/" BUST_APP_NAME "/", home);
#else
			snprintf(want_cache, sizeof want_cache, "%s/.cache/" BUST_APP_NAME "/", home);
#endif
			_exit(strcmp(bust_cache_dir(), want_cache) == 0 ? 0 : 1);
		}
		int status = -1;
		CHECK(child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
			"without XDG_CACHE_HOME: the home's own cache directory");
#endif
		char cache[128];
		snprintf(cache, sizeof cache, "%s/cache", root);
		setenv("XDG_CACHE_HOME", cache, 1);
		snprintf(want, sizeof want, "%s/" BUST_APP_NAME "/", cache);
		CHECK(!strcmp(bust_cache_dir(), want), "cache dir %s (want %s): XDG_CACHE_HOME first", bust_cache_dir(), want);
	}
	CHECK(bust_config_dir()[strlen(bust_config_dir()) - 1] == '/', "a trailing slash");
	/* cached: a later change of the environment does not move them */
	setenv("XDG_CONFIG_HOME", "/elsewhere", 1);
	CHECK(!strncmp(bust_config_dir(), cfg, strlen(cfg)), "the directory is cached after the first call");

	snprintf(want, sizeof want, "%s/" BUST_APP_NAME "/settings.txt", cfg);
	CHECK(!strcmp(bust_config_path("settings.txt"), want), "config path %s", bust_config_path("settings.txt"));
	CHECK(!strcmp(bust_config_path(NULL), bust_config_dir()), "a NULL name is the directory");
	CHECK(!strcmp(bust_default_settings_path(), want), "the default settings file %s", bust_default_settings_path());

	/* making directories: nested, twice, with and without a trailing slash */
	CHECK(!is_dir(bust_config_dir()), "nothing exists yet");
	CHECK(bust_make_dirs(bust_config_dir()) && is_dir(bust_config_dir()), "the config directory and its parents are made");
	CHECK(bust_make_dirs(bust_config_dir()), "making it again is not an error");
	char deep[300];
	snprintf(deep, sizeof deep, "%s/a/b/c/", root);
	CHECK(bust_make_dirs(deep) && is_dir(deep), "a nested path");
	snprintf(deep, sizeof deep, "%s/x/y", root);
	CHECK(bust_make_dirs(deep) && is_dir(deep), "no trailing slash");
	CHECK(!bust_make_dirs(NULL) && !bust_make_dirs(""), "NULL and empty fail");
	/* a path under a file cannot be made */
	char file[300];
	snprintf(file, sizeof file, "%s/afile", root);
	FILE *const f = fopen(file, "w");
	if (f) {
		fclose(f);
	}
	snprintf(deep, sizeof deep, "%s/afile/sub", root);
	CHECK(!bust_make_dirs(deep), "a directory under a plain file fails");

	/* absolute paths */
	char out[600], cwd[400];
	CHECK(getcwd(cwd, sizeof cwd) != NULL, "cwd");
	bust_absolute_path("/already/absolute", out, sizeof out);
	CHECK(!strcmp(out, "/already/absolute"), "an absolute path is unchanged (%s)", out);
	bust_absolute_path("rel/path", out, sizeof out);
	snprintf(want, sizeof want, "%s/rel/path", cwd);
	CHECK(!strcmp(out, want), "a relative path joins the working directory (%s)", out);
	bust_absolute_path("rel", out, 8);
	CHECK(strlen(out) < 8, "a small buffer is respected (%zu)", strlen(out));

	/* clean up */
	snprintf(want, sizeof want, "rm -rf '%s'", root);
	if (system(want)) {
		/* a failed clean-up leaves a temporary directory; it is not a failure of the checks */
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
