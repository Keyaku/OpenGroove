/* host.h — the scripts' one host: every behaviour instance, a stage's and an effect's, kept in one registry, made, copied
 * and called through one path, each call given one ctx shape (.claude/docs/engine/CONTENT.md "The Lua runtime"). The kinds
 * differ only in their events (script/stage_script.h, script/effect.h) and in the ctx fields they add. */
#ifndef BUST_SCRIPT_HOST_H
#define BUST_SCRIPT_HOST_H

#include "../app/battle_setup.h"
#include "../util/bust_a_groove.h"

typedef struct lua_State lua_State;

/* The kinds: each keeps its own ctx table (one shape, the kind's fields added), so a call never rebuilds the other's. */
enum { BUST_HOST_STAGE, BUST_HOST_EFFECT, BUST_HOST_KINDS };

/* An instance's key: an effect's attack record, or a stage instance's slot (0 ..) in its round's order. */
enum { BUST_HOST_STAGE_SLOTS = 64 };
void const *bust_host_stage_key(int slot);

/* The round every call's ctx reads its battle's fields from (bust_battle_setup, its battle); NULL outside one. */
void bust_host_round(bust_battle_setup *s, bust_battle_state *b);
/* The round `s` ends (its setup freed): no call's ctx reads it any more. */
void bust_host_round_end(bust_battle_setup const *s);

/* How a call is made: the kind, the score tier its ctx shows (negative: the round's scene's), its own ctx fields (the ctx on the stack's top), its retained
 * sets bound around the call (on, then off), for both the caller's `user`. */
typedef struct {
	int kind;
	int tier;
	void (*fields)(lua_State *L, void *user);
	void (*bind)(void *user, bool on);
	void *user;
} bust_host_how;

/* The content runtime's Lua state (NULL before the content loads). */
lua_State *bust_host_state(void);

/* A whole collection of that state, for a moment where its time does not show (a round's load, once the round's instances
 * are made). The generational collector's next whole pass is due when the heap has doubled since the last one: after
 * this, in a round whose hooks make next to nothing (RESOURCES.md mechanism 7), none falls in play. */
void bust_host_collect(void);

/* A round's instances were freed (stage_script.h bust_stage_scripts_out, effect.h bust_effect_free): what they held and
 * their modules' code (scripts/stages, scripts/effects) are collected and the memory left free goes back to the heap
 * (script.h bust_script_trim), so the state holds one round at the most, and none under the menus and the movies. */
void bust_host_round_out(void);

/* The instances alive (a test's measure: none outside a round). */
int bust_host_instances(void);

/* Makes instance `key` from module `script`: self = { params = the value at stack index `params` (0: none) }, the entry
 * kept until bust_host_free; the caller adds its kind's self fields and calls init(self, ctx). False (and no instance) when
 * the module does not load. */
bool bust_host_make(void const *key, char const *script, int params);
void bust_host_free(void const *key);
/* `dst` becomes a copy of `src`: the same module and a deep copy of its state (tables copied, anything else shared).
 * A `dst` that was a copy already keeps the table it made for each of the source's tables and has it made equal to it
 * again (table_copy.h); a table the copy did not make itself (a module's, one its own frame put there) is never
 * written. */
bool bust_host_copy(void const *dst, void const *src);
/* Pushes the instance's entry { module, self, name }; false (nothing pushed) without one. */
bool bust_host_push_entry(lua_State *L, void const *key);
/* Whether the instance's module has `fn`. */
bool bust_host_has(void const *key, char const *fn);

/* Calls module.<fn>(self, ctx, ...) with the `nargs` values on the stack's top; leaves `nres` results, or none (the
 * arguments gone) when the instance or the function is missing or the call fails (reported under the module's name). */
bool bust_host_call(void const *key, char const *fn, int nargs, int nres, bust_host_how const *how);

/* The kind's ctx table filled for a call: the round's fields (tier, tick, gate, beat, dt, turn, section, section_name,
 * section_beat, scores, human, camera, practice, small, dancers, codes, costumes, ids), then the kind's own. Left on the
 * stack. */
void bust_host_push_ctx(lua_State *L, bust_host_how const *how);

/* ctx helpers for the kinds' fields: t[k] = v; t[k] a table of n array slots, the one already there or a new one, left on
 * the stack. */
void bust_host_set_i(lua_State *L, char const *k, s64 v);
void bust_host_sub(lua_State *L, char const *k, int n);

#endif
