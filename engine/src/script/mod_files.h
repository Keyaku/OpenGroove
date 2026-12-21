/* mod_files.h — the mods' files (.claude/docs/engine/CONTENT.md "Mods").
 *
 * A mod is a directory under <config>/mods/ ($BUST_MODS overrides the place) holding a mod.bdat:
 *
 *   [mod]
 *   name = "Brighter HEAT"
 *   version = 1
 *   order = 10          # optional: a higher order loads later and wins over a lower one (default 0, then by directory)
 *   enabled = false     # optional: the mod is skipped
 *
 * or that directory as one <name>.zip there (its files at the archive's top or under one top directory; unpacked once under
 * <data>/mods/<name>/, pack/zip.h), and files at the engine scripts' paths: data/stages/heat.bdat, data/menus/extra.bdat, stages/video_wall.lua ... A mod's
 * file replaces the engine's whole (no merging); of several mods the one loaded last wins. */
#ifndef BUST_SCRIPT_MOD_FILES_H
#define BUST_SCRIPT_MOD_FILES_H

#include "../format/texture.h"
#include "../util/bust_a_groove.h"

enum { BUST_MODS_MAX = 16 };

/* What a mod says of itself and of the works in it (mod.bdat: [mod] version, author, license, url, and the table
 * [credits: what who license], a row per work: a model, a song, a texture set ...). Printed with the mod at the start. */
enum { BUST_MOD_CREDITS = 24 };
typedef struct { char what[64], who[96], license[48]; } bust_mod_credit;
typedef struct {
	char version[24], author[96], license[48], url[160];
	bust_mod_credit credit[BUST_MOD_CREDITS];
	int credit_count;
} bust_mod_info;

/* The enabled mods, read once: their count and directories, the one that wins first. */
int bust_modfiles_count(void);
char const *bust_modfiles_dir(int i);
char const *bust_modfiles_name(int i);
bust_mod_info const *bust_modfiles_info(int i);
/* Whether a mod's file at `rel` (relative to the mod) changes how nothing plays: a texture (textures/), a translation
 * (lang/, data/text.bdat), mod.bdat, a readme or a licence at the top. Everything else (data, scripts, models, sounds,
 * charts) may. A mod of such files alone is fair: RetroAchievements still count with it (RETROACHIEVEMENTS.md "The app"). */
bool bust_modfiles_rel_fair(char const *rel);
bool bust_modfiles_fair(int i);
/* How many enabled mods are not fair. */
int bust_modfiles_unfair(void);
/* The author of the winning mod that has the file `rel`; "" when no mod has it or it names none. */
char const *bust_modfiles_author_of(char const *rel);
/* The mods' place: $BUST_MODS, else <config>/mods. */
char const *bust_modfiles_root(void);
/* Unpacks the archive `zip` as the directory `dir` (what was there removed first). False with the reason in err. */
bool bust_modfiles_unpack(char const *zip, char const *dir, char *err, size_t err_size);
/* Forgets the list (the next call reads the mods again; tests). */
void bust_modfiles_reset(void);

/* A mod's replacement for texture `index` of the archive at `archive_path`: textures/<archive path>/<index, 3 digits>.png
 * (and .pal.png for an indexed one: pack/texture_png.h, the pack's own layout) in the winning mod that has it, of the
 * original's size (another size is reported and not used). bust_modfiles_install makes the archives use it. */
bool bust_modfiles_texture(char const *archive_path, u32 index, bust_texture const *orig, bust_texture *out);
void bust_modfiles_install(void);

/* The engine file at `rel` (relative to the engine scripts): the winning mod's copy when one has it, else the engine's own
 * under bust_content_engine_scripts(). */
void bust_engine_file(char const *rel, char *out, size_t n);

#endif
