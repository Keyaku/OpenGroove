/* mod_check.h — reading a mod before it is used (.claude/docs/engine/CONTENT.md "Checking a mod").
 *
 * A mod's skeleton is the set of paths the engine reads in it (mod_files.h): mod.bdat, custom_stages.lua, completion.lua,
 * data/ (roster.bdat, dancers/, stages/, menus/, names.bdat ...), stages/ and effects/ (Lua modules), textures/, assets/.
 * The check walks a mod's directory, says what each file is, and follows what the mod's own files name: a roster's dancers
 * to their files, a dancer's model, a stage definition's data, mesh, music, images, sounds and behaviour modules. Each
 * finding is a line with a weight (bust_a_groove.h BUST_LOG_*): an error is something a round would fail on or leave out,
 * a warning something the engine has a stand-in for.
 */
#ifndef BUST_SCRIPT_MOD_CHECK_H
#define BUST_SCRIPT_MOD_CHECK_H

#include "../util/bust_a_groove.h"

typedef struct {
	char name[64];
	int files;                   /* every file in the mod */
	int stages, dancers;         /* stage definitions; roster rows and dancer files */
	int data, scripts, textures; /* .bdat files; Lua modules; texture replacements */
	int other;                   /* files at no path the engine reads and named by nothing (carried, not used) */
	int errors, warnings;
} bust_mod_report;

typedef void (*bust_mod_say)(void *user, int level, char const *line);

#if BUST_MACHINE_MOD_TOOLS
/* Checks the mod in the directory `dir`, a line a finding to `say` (may be NULL). `engine_scripts` (may be NULL) is where
 * a module the mod names but does not bring is looked for. False when it is not a mod (no readable mod.bdat). */
bool bust_mod_check(char const *dir, char const *engine_scripts, bust_mod_report *out, bust_mod_say say, void *user);

/* A dancer's model read as the engine reads it: its rig (joints, faces), its animations, and for each of the 84 clip slots
 * whether an animation fills it (by its name, or by the row of `clips`, the dancer file's [clips: slot animation] with
 * `clip_rows` rows of slot and animation text; NULL none) or a stand-in plays. Lines to `say`; `filled` (may be NULL) gets
 * the slots an animation of their own fills. False when the file does not make a dancer. */
bool bust_model_check(char const *glb, char const (*clips)[2][32], int clip_rows, bust_mod_say say, void *user, int *filled);

/* Writes the mod in `dir` as the archive `zip` (its files at the archive's top, deflated; dot files left out). Returns the
 * files written, or -1 with the reason in err. */
int bust_mod_pack(char const *dir, char const *zip, char *err, size_t err_size);

/* Installs a mod from `path` (a directory with a mod.bdat, or a .zip of one) into the mods' place `mods_dir`: the archive
 * copied there as it is, a directory packed into <its name>.zip. `name` gets the installed file's name. False with the
 * reason in err; an archive that is not a mod is not copied. */
bool bust_mod_install(char const *path, char const *mods_dir, char *name, size_t name_size, char *err, size_t err_size);
#else
/* A build without the tools (util/machine.h): every one fails, and the link holds none of their code. */
static inline bool bust_mod_check(char const *dir, char const *engine_scripts, bust_mod_report *out, bust_mod_say say, void *user)
{
	(void)dir; (void)engine_scripts; (void)say; (void)user;
	if (out) {
		*out = (bust_mod_report){ 0 };
	}
	return false;
}
static inline bool bust_model_check(char const *glb, char const (*clips)[2][32], int clip_rows, bust_mod_say say, void *user, int *filled)
{
	(void)glb; (void)clips; (void)clip_rows; (void)say; (void)user; (void)filled;
	return false;
}
static inline int bust_mod_pack(char const *dir, char const *zip, char *err, size_t err_size)
{
	(void)dir; (void)zip;
	if (err && err_size) {
		err[0] = 0;
	}
	return -1;
}
static inline bool bust_mod_install(char const *path, char const *mods_dir, char *name, size_t name_size, char *err, size_t err_size)
{
	(void)path; (void)mods_dir; (void)name; (void)name_size;
	if (err && err_size) {
		err[0] = 0;
	}
	return false;
}
#endif

#endif
