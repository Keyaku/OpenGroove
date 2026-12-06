/* test_script.c — the Lua runtime: `require` from a root, the libraries that are and are not there, and errors that come
 * back as messages without ending the run. */
#include <stdio.h>
#include <string.h>

#include "lua.h"

#include "../src/script/script.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(void)
{
	char const *const dir = ".";
	char const *const path = "bust_test_mod.lua";
	FILE *const f = fopen(path, "w");
	CHECK(f != NULL, "write the module");
	if (f) {
		fputs("return { answer = 6 * 7 }\n", f); fclose(f);
	}

	char const *const roots[] = { dir, NULL };
	bust_script *const s = bust_script_create(roots, 2);
	CHECK(s != NULL, "the state");
	lua_State *const L = bust_script_state(s);
	CHECK(bust_script_require(s, "bust_test_mod"), "require a module from the root");
	lua_getfield(L, -1, "answer");
	CHECK(lua_tointeger(L, -1) == 42, "the module's value");
	lua_pop(L, 2);

	CHECK(bust_script_run_string(s, "assert(io == nil and os == nil and dofile == nil and loadfile == nil)", "=libs"),
		"no io, os, dofile or loadfile");
	CHECK(bust_script_run_string(s, "assert(package.loadlib == nil and #package.searchers == 2)", "=package"),
		"no native modules");
	CHECK(bust_script_run_string(s, "assert(math.floor(2.5) == 2 and string.format('%d', 3) == '3' and coroutine and utf8)",
		"=std"), "the standard libraries");

	CHECK(!bust_script_run_string(s, "error('boom')", "=bad"), "an error fails the call");
	CHECK(strstr(bust_script_error(s), "boom") != NULL, "the error's message: %s", bust_script_error(s));
	CHECK(!bust_script_require(s, "missing_module"), "a missing module fails");
	CHECK(bust_script_run_string(s, "x = 1", "=after"), "the state survives errors");

	bust_script_destroy(s);
	(void)remove(path);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
