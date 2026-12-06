/* api.h — the engine's API tables for the scripts (bust.<table>: .claude/docs/engine/CONTENT.md "The API"), declared once in
 * script/api_list.h and registered by the hosts that implement them (script/effect.c, script/stage_script.c,
 * script/objects.c) into the content runtime as it loads. */
#ifndef BUST_SCRIPT_API_H
#define BUST_SCRIPT_API_H

#include <stdbool.h>
#include <stdio.h>

typedef struct lua_State lua_State;
typedef int (*bust_api_cfn)(lua_State *L);
void bust_effect_api_install(lua_State *L);
void bust_stage_api_install(lua_State *L);

/* The functions as script/api_list.h declares them: the table ("bust.math", ...), the name, the arguments, what it
 * does. */
typedef struct {
	char const *table, *name, *args, *doc;
} bust_api_fn;

int bust_api_count(void);
bust_api_fn const *bust_api_at(int i);
bool bust_api_has(char const *table, char const *name);
/* Whether `table` ("bust.math", ...) is one of the API's tables. */
bool bust_api_table(char const *table);
/* One line a function: table.name(arguments), a tab, what it does (`--dump-api`). */
void bust_api_dump(FILE *f);

/* A host's functions: bust[table][name] = fn, the global `bust` and its tables made as needed. */
typedef struct {
	char const *table, *name;   /* table without the "bust." */
	bust_api_cfn fn;
} bust_api_reg;
void bust_api_register(lua_State *L, bust_api_reg const *regs, int n);
/* Whether bust[table][name] is a function now (a host's registration still in place: the content may make `bust` anew). */
bool bust_api_installed(lua_State *L, char const *table, char const *name);

/* The registration list of one owner's functions (FX, STG, OBJ, DRAW, UI or SET), for its host:
 *   static const bust_api_reg REGS[] = { BUST_API_REGS(FX) };   (with BUST_API_LIST in scope) */
#define BUST_API_REG_IF_FX_FX(t, n, f) { #t, #n, f_##f },
#define BUST_API_REG_IF_STG_STG(t, n, f) { #t, #n, f_##f },
#define BUST_API_REG_IF_OBJ_OBJ(t, n, f) { #t, #n, f_##f },
#define BUST_API_REG_IF_DRAW_DRAW(t, n, f) { #t, #n, f_##f },
#define BUST_API_REG_IF_UI_UI(t, n, f) { #t, #n, f_##f },
#define BUST_API_REG_IF_SET_SET(t, n, f) { #t, #n, f_##f },
#define BUST_API_REG_IF_FX_STG(t, n, f)
#define BUST_API_REG_IF_FX_OBJ(t, n, f)
#define BUST_API_REG_IF_FX_DRAW(t, n, f)
#define BUST_API_REG_IF_STG_FX(t, n, f)
#define BUST_API_REG_IF_STG_OBJ(t, n, f)
#define BUST_API_REG_IF_STG_DRAW(t, n, f)
#define BUST_API_REG_IF_OBJ_FX(t, n, f)
#define BUST_API_REG_IF_OBJ_STG(t, n, f)
#define BUST_API_REG_IF_OBJ_DRAW(t, n, f)
#define BUST_API_REG_IF_DRAW_FX(t, n, f)
#define BUST_API_REG_IF_DRAW_STG(t, n, f)
#define BUST_API_REG_IF_DRAW_OBJ(t, n, f)

#define BUST_API_REG_IF_FX_UI(t, n, f)
#define BUST_API_REG_IF_UI_FX(t, n, f)
#define BUST_API_REG_IF_STG_UI(t, n, f)
#define BUST_API_REG_IF_UI_STG(t, n, f)
#define BUST_API_REG_IF_OBJ_UI(t, n, f)
#define BUST_API_REG_IF_UI_OBJ(t, n, f)
#define BUST_API_REG_IF_DRAW_UI(t, n, f)
#define BUST_API_REG_IF_UI_DRAW(t, n, f)
#define BUST_API_REG_IF_FX_SET(t, n, f)
#define BUST_API_REG_IF_SET_FX(t, n, f)
#define BUST_API_REG_IF_STG_SET(t, n, f)
#define BUST_API_REG_IF_SET_STG(t, n, f)
#define BUST_API_REG_IF_OBJ_SET(t, n, f)
#define BUST_API_REG_IF_SET_OBJ(t, n, f)
#define BUST_API_REG_IF_DRAW_SET(t, n, f)
#define BUST_API_REG_IF_SET_DRAW(t, n, f)
#define BUST_API_REG_IF_UI_SET(t, n, f)
#define BUST_API_REG_IF_SET_UI(t, n, f)

#endif
