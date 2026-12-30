/* script.h — the Lua 5.4 runtime the content and flow scripts run in (CONTENT.md).
 *
 * One state per run. Libraries: base, table, string, math, utf8, coroutine and package with `require` limited to the
 * script roots (no native modules, no io, no os). A script error is reported (file, line, traceback) and returned as a
 * failure; it never aborts the engine. */
#ifndef BUST_SCRIPT_SCRIPT_H
#define BUST_SCRIPT_SCRIPT_H

#include "../util/bust_a_groove.h"

enum { BUST_SCRIPT_MAX_ROOTS = 20 };   /* the mods' (script/mod_files.h) and the three content roots */

typedef struct lua_State lua_State;
typedef struct bust_script bust_script;

/* `roots` are searched in order by `require` ("<root>/?.lua", "<root>/?/init.lua"); NULL entries are skipped. */
bust_script *bust_script_create(char const *const *roots, int root_count);
void bust_script_destroy(bust_script *s);

/* The state's memory that holds free blocks alone goes back to the heap (script.c pool_trim): after a collection that
 * freed much (a round's instances). The count of the 64 KiB slabs given back. */
int bust_script_trim(bust_script *s);

/* The bytes of the heap the state's small blocks are carved from (its slabs), in use or free. */
size_t bust_script_pool_bytes(bust_script const *s);

/* Runs `require(module)` and leaves its value on the stack (one value). False on an error, with nothing pushed. */
bool bust_script_require(bust_script *s, char const *module);
/* Whether `module` is loaded or a file on the roots has it (without running it). */
bool bust_script_has_module(bust_script *s, char const *module);
/* Runs a chunk of source; false on an error. */
bool bust_script_run_string(bust_script *s, char const *source, char const *name);

/* The last error's text ("" if none). */
char const *bust_script_error(bust_script const *s);
lua_State *bust_script_state(bust_script *s);

/* The bytes the Lua states have allocated so far (growth only): a call's allocation is the difference around it. */
u64 bust_script_alloc_bytes(void);

#endif
