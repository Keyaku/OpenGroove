/* bdat_lua.h — a .bdat section as a Lua table (.claude/docs/engine/CONTENT.md "Hand-written data"): the parameters a behaviour script reads
 * as self.params, and the traits the content loader reads.
 *
 * A key = values section becomes a table: `key = v` a scalar, `key = v w ...` a list, `key[] = ...` appends to the list
 * `key` (one value appended as itself, several as a list), `a.b = ...` nests (`a.b[] = ...` too). A table section
 * ([name: col ...]) becomes a list of { col = value } tables. Integers are integers, `true` / `false` booleans, other words
 * and "quoted strings" strings, and a word starting with `@` a disc descriptor (script/disc_params.h) written as one token:
 *
 *   @imm(ADDR[,shr=N][,neg][,wide])   @node(ADDR) (= @imm(ADDR,shr=8))   @shamt(ADDR)
 *   @u8(ADDR,N[,GROUP[,KEEP]]) (s8 u16 s16 u32 s32 the same)            @seq(FIRST,STEP,N,TO) (each a number, a
 *   descriptor or `-` for none)
 */
#ifndef BUST_SCRIPT_BDAT_LUA_H
#define BUST_SCRIPT_BDAT_LUA_H

#include "bdat.h"

struct lua_State;

/* Pushes section `sec` of `f` as a table; false (nothing pushed) with "<file>:<line>: message" in err on a bad value. */
bool bdat_push_section(struct lua_State *L, bdat const *f, int sec, char *err, size_t err_size);
/* Sets the values of key = values section `sec` into the table at `idx` (as bdat_push_section builds them). */
bool bdat_set_section(struct lua_State *L, int idx, bdat const *f, int sec, char *err, size_t err_size);

#endif
