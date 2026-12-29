/* test_script_prof.c — the scripts' profile (script/script_prof.h): calls and allocations counted per module and hook,
 * nothing counted while it is off, the costliest first in the report. */
#include <stdio.h>
#include <string.h>

#include "lua.h"

#include "../src/script/script.h"
#include "../src/script/script_prof.h"
#include "testutil.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(void)
{
	bust_script *s = bust_script_create(NULL, 0);
	CHECK(s != NULL, "a Lua state");
	if (!s) {
		return 1;
	}
	bust_prof_mark m = bust_script_prof_begin();
	bust_script_prof_end(&m, "stages.off", "draw");
	bust_script_prof_set(true);
	for (int i = 0; i < 3; i++) {
		m = bust_script_prof_begin();
		CHECK(bust_script_run_string(s, "local t = {} for i = 1, 100 do t[i] = { i } end", "=alloc"), "the allocating chunk runs");
		bust_script_prof_end(&m, "stages.alloc", "draw");
	}
	m = bust_script_prof_begin();
	bust_script_prof_end(&m, "stages.none", "tick");
	char t[2048];
	bust_script_prof_report(t, sizeof t);
	printf("%s\n", t);
	CHECK(!strstr(t, "stages.off"), "a call made while off is not counted");
	char const *line = strstr(t, "stages.alloc");
	unsigned long long calls = 0, bytes = 0, worst_us = 0, worst_bytes = 0;
	double ms = 0, per = 0;
	char hook[16] = "";
	CHECK(line && sscanf(line, "stages.alloc %15s %llu %lf %lf %llu %llu %llu", hook, &calls, &ms, &per, &worst_us, &bytes, &worst_bytes) == 7,
		"the allocating call's line");
	CHECK(!strcmp(hook, "draw") && calls == 3, "three calls of draw (%s, %llu)", hook, calls);
	CHECK(bytes >= 100 * 16, "a hundred tables allocated a call (%llu bytes)", bytes);
	CHECK((double)worst_us >= per - 1.0 && worst_bytes >= bytes, "the longest call and the largest are no less than the mean (%llu us, %llu bytes)",
		worst_us, worst_bytes);
	CHECK(strstr(t, "stages.none") && strstr(t, "stages.alloc") < strstr(t, "stages.none"), "the costliest first");
	bust_script_prof_reset();
	bust_script_prof_report(t, sizeof t);
	CHECK(!strstr(t, "stages.alloc"), "a reset empties the table");
	bust_script_destroy(s);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
