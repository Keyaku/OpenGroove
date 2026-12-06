/* custom_stage.h — custom stages defined in Lua (.claude/docs/engine/CONTENT.md "Custom stages").
 *
 * The definitions are Lua files returning a table by stage code: $BUST_CUSTOM_STAGES alone, else every enabled mod's
 * custom_stages.lua (the winning mod's entry kept for a code several define) and the committed scripts/custom_stages.lua
 * (empty: the disc's stages as they are); the engine's own packages (the debug stage, scripts/stages/debug/stage.lua) join
 * them unless a file defines their code. An entry
 *
 *   FRIE = { mesh = "mystage.glb", unit = 1000, music = "song.flac", camera = { ... }, stage = { chart = { ... }, lights = { ... } },
 *            behaviours = { { script = "stages.<name>", ... }, ... } }
 *
 * replaces that stage's mesh and textures with the .glb's (paths relative to the definitions' file; images embedded in the
 * .glb or named by a relative uri, PNG), keeping its camera, floor, lights, chart and music unless the entry gives them.
 * `music`: its own song (a 16-bit FLAC or PCM WAVE at any rate) instead of the stage's XA song, its beats from
 * its [chart] (`data`). `unit`: engine units per glTF
 * unit (1000 by default: the repo's .glb exports are 1/1000 of the engine's units). `data`, when given, is a .bdat file (relative to
 * the definitions) layered over the stage's generated stages/<code>.bdat as the engine's overrides are: its keys replace the
 * generated keys, its tables and repeated sections the generated ones (lights, floor, chart, sounds, ...;
 * .claude/docs/engine/CONTENT.md). `behaviours`, when given, replace the
 * stage's scripted behaviours (data/stages [behaviour] sections) with these; without it the stage's own run (they guard
 * on the nodes they need).
 */
#ifndef BUST_SCRIPT_CUSTOM_STAGE_H
#define BUST_SCRIPT_CUSTOM_STAGE_H

#include <stdbool.h>

#include "../util/bust_a_groove.h"

struct lua_State;

typedef struct {
	char mesh[1024];      /* the .glb's path, or "" (the disc's mesh kept) */
	char dir[1024];       /* the definitions' directory (for relative uris) */
	f32 unit;
	bool behaviours;      /* the entry gives its own behaviours */
	char music[1024];     /* its own song's path (FLAC or WAVE), or "" for the stage's */
	bool own;             /* no disc `base`: a stage of its own (.claude/docs/engine/STAGES.md), its data all its own */
	bool geometry;        /* its mesh is built by its `geometry` function (script/stage_geometry.h) */
	bool builtin;         /* one of the engine's own packages (the debug stage) */
	char animation[64];   /* the .glb's animation the set plays (by name; "" its first) */
	char select_image[1024];   /* its picture in the versus stage picker (PNG / JPEG), or "" (its name on a plate) */
} bust_custom_stage;

/* The engine's debug stage: always defined, the fallback of a round whose stage is missing or does not load. */
#define BUST_DEBUG_STAGE "DEBUG"

/* The directory a definition's paths are relative to (its file's; the engine's own packages', theirs). */
char const *bust_custom_stage_dir(char const *code);
/* The same, from the definitions held in L (the content load's state). */
char const *bust_custom_stage_dir_in(struct lua_State *L, char const *code);

/* The custom definition of stage `code`; false when it has none. */
bool bust_custom_stage_get(char const *code, bust_custom_stage *out);

/* The entry's own camera path encoded as the original's camera bin (the stage archive's: sections of { u32 size, u16 count,
 * u16 flags 0x4000 (| 0x8000 with a roll), records of s16 eye x y z, target x y z (, roll) }, a 0 word at the end; a section
 * of 14-byte records with an odd count repeats its last record so it stays 4-aligned), from
 *   camera = { { records = { { ex, ey, ez, tx, ty, tz [, roll] }, ... } }, ... }
 * in engine units; NULL without one. The bytes are the caller's (bust_free). */
u8 *bust_custom_stage_camera(char const *code, size_t *size);

/* A stage of its own's `images` (a list of PNG / JPEG paths relative to its definition): up to max into paths; the count. */
int bust_custom_stage_images(char const *code, char paths[][1024], int max);

/* Pushes the definitions table (read once into `L`'s registry). */
void bust_custom_stage_push_defs(struct lua_State *L);
/* The definitions file's directory (set once bust_custom_stage_push_defs has read them): a definition's paths are under it. */
char const *bust_custom_stage_defs_dir(void);

/* Pushes the entry's behaviours list for stage `code` (or nil). */
void bust_custom_stage_push_behaviours(struct lua_State *L, char const *code);

/* A stage of its own's sounds (`sounds = { { cue = 0x1a02, file = "clap.wav", volume = 100 }, ... }`, .claude/docs/engine/STAGES.md):
 * up to `max` cue ids, their files' paths (relative ones from the definition's directory) and volumes (0..127, default 100).
 * Returns the count. */
int bust_custom_stage_sounds(char const *code, u16 *cues, char paths[][1024], int *volumes, int max);

#endif
