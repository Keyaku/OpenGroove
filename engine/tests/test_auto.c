/* test_auto.c — the automation scripts' runner (script/auto.h) without a game: a script that runs to its end, one that
 * fails at its start and one that fails after a wait. A failure ends the run, counts, and its reason is in the log. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/script/auto.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

/* Whether a line logged since `from` holds `text`. */
static bool logged(u32 from, char const *const text)
{
	char line[BUST_LOG_LINE];
	int level;
	for (u32 n = from; n < bust_log_count(); n++) {
		if (bust_log_get(n, line, sizeof line, &level) && strstr(line, text)) {
			return true;
		}
	}
	return false;
}

/* Runs `script` for up to 20 loops; the loops it took to quit, or -1. */
static int run(char const *const script)
{
	char path[600];
	char const *const dir = getenv("XDG_RUNTIME_DIR");
	snprintf(path, sizeof path, "%s/bust_test_auto.lua", dir && *dir ? dir : "/tmp");
	FILE *const f = fopen(path, "w");
	CHECK(f != NULL, "%s is writable", path);
	if (!f) {
		return -1;
	}
	fputs(script, f);
	fclose(f);
	int took = -1;
	if (bust_auto_start(path)) {
		static bust_auto_view view;
		static bust_auto_input in;
		view.screen = "title";
		for (int i = 0; i < 20; i++) {
			if (took >= 0) {
				break;
			}
			bust_auto_step(&view, &in);
			if (in.quit) {
				took = i;
			}
		}
	}
	remove(path);
	return took;
}

int main(void)
{
	u32 from = bust_log_count();
	CHECK(run("log('hello') wait(2) log('bye')") > 0 && bust_auto_failures() == 0, "a script runs to its end (%d failures)", bust_auto_failures());
	CHECK(logged(from, "auto: hello") && logged(from, "auto: bye"), "its lines are in the log");

	from = bust_log_count();
	CHECK(run("error('the reason')") == 0 && bust_auto_failures() == 1, "an error ends the run and counts (%d)", bust_auto_failures());
	CHECK(logged(from, "the reason") && !logged(from, "(null)"), "its reason is in the log");

	from = bust_log_count();
	CHECK(run("wait(3) local t = nil; return t.x") > 0 && bust_auto_failures() == 1, "one after a wait (%d)", bust_auto_failures());
	CHECK(logged(from, "bust_test_auto.lua:1:") && !logged(from, "(null)"), "its line is in the log");

	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
