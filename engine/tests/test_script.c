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

	/* the block pools: a round's worth of small blocks made, kept beside a few that stay, then let go and collected; the
	 * slabs left with free blocks alone go back to the heap, and the state runs on what stays and takes slabs again */
	size_t const rest = bust_script_pool_bytes(s);
	CHECK(bust_script_run_string(s, "round = {} for i = 1, 20000 do round[i] = { i, tostring(i), { x = i } } end kept = { round[1], round[20000] }", "=fill"),
		"a round's tables");
	size_t const full = bust_script_pool_bytes(s);
	CHECK(full >= rest + (1u << 20), "the pools grew by a megabyte or more (%zu to %zu)", rest, full);
	CHECK(bust_script_trim(s) == 0 && bust_script_pool_bytes(s) == full, "nothing goes while the tables are held");
	CHECK(bust_script_run_string(s, "round = nil collectgarbage() collectgarbage()", "=drop"), "the tables let go and collected");
	CHECK(bust_script_pool_bytes(s) == full, "a collection alone gives no slab back");
	int const gone = bust_script_trim(s);
	size_t const after = bust_script_pool_bytes(s);
	size_t const slab = full - after ? (full - after) / (size_t)(gone > 0 ? gone : 1) : 1;
	CHECK(gone > 0 && after + (size_t)gone * slab == full && full % slab == 0 && after % slab == 0, "the trim gives slabs back (%d of them, %zu bytes left)", gone, after);
	CHECK(after <= rest + (1u << 19), "all but the slabs something still lies in (%zu at rest, %zu now)", rest, after);
	CHECK(bust_script_run_string(s, "assert(kept[1][1] == 1 and kept[1][2] == '1' and kept[2][3].x == 20000 and x == 1)", "=kept"),
		"what stayed is whole");
	CHECK(bust_script_run_string(s, "round = {} for i = 1, 20000 do round[i] = { i, tostring(i), { x = i } } end assert(round[777][3].x == 777)", "=again"),
		"and the pools grow again");
	CHECK(bust_script_pool_bytes(s) >= after + (1u << 20), "from new slabs");
	CHECK(bust_script_run_string(s, "round = nil kept = nil collectgarbage() collectgarbage()", "=drop2"), "let go again");
	int const first = bust_script_trim(s), second = bust_script_trim(s);
	CHECK(first > 0 && second == 0, "a second trim after the first finds nothing more (%d, %d)", first, second);
	CHECK(bust_script_run_string(s, "t = {} for i = 1, 5000 do t[i] = { i } end assert(#t == 5000)", "=more"), "the state still runs");

	bust_script_destroy(s);
	(void)remove(path);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
