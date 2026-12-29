/* A Lua table copied deep over the copy made of it before, on the interpreter's own structures. */
#ifndef BUST_TABLE_COPY_H
#define BUST_TABLE_COPY_H

#include <stdbool.h>

#include "lua.h"

/* Pushes the deep copy of the table at `src`: every table reached from it copied (a table as a key too, a metatable
 * shared), anything else shared; one table reached twice has one copy. `prev` and `next` are two tables of the caller's,
 * kept from one call to the next: `prev` maps each source table of the copy before to its copy (empty: no copy before),
 * and such a copy is kept and made equal to its source again, no table made; `next`, empty, becomes this copy's map. A
 * copy's tables are only ever tables this function made. `tables` (may be NULL) gets the copy's count of tables.
 * False, and nil pushed, when the tables nest deeper than the function follows or one is both read and written. */
bool bust_table_copy(lua_State *L, int src, int prev, int next, int *tables);

/* Empties the table at `map` (one of the two above), its room kept. */
void bust_table_wipe(lua_State *L, int map);

#endif
