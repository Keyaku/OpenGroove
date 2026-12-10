/* paths.h — where the game keeps its files.
 *
 * The XDG base directories, followed as the spec says:
 *
 *   $XDG_CONFIG_HOME  the settings and the saves   (default ~/.config)
 *   $XDG_DATA_HOME    anything the game stores      (default ~/.local/share)
 *   $XDG_STATE_HOME   anything the game remembers   (default ~/.local/state)
 *
 * The application's name is `bust_a_groove`, and each of those directories
 * gets a subdirectory of it, so the game's files sit together:
 *
 *   $XDG_CONFIG_HOME/bust_a_groove/
 *       settings.txt   the PC settings, shared by the save slots
 *       slot0.bin …    the save slots
 *       slot0.bin.keys each slot's own input bindings
 *
 * A path that the environment does not give falls back to the spec's
 * default, and the directory is created if it is missing.
 */
#ifndef BUST_APP_PATHS_H
#define BUST_APP_PATHS_H

#include "../util/bust_a_groove.h"

/* The application's name, as the XDG directories use it. */
#define BUST_APP_NAME "bust_a_groove"

/* The directory holding the program, with a trailing slash and '/' separators:
 * SDL's base path (right however the program was started: from PATH, a
 * Windows path, a macOS bundle), else ARGV0 up to its last '/', else "./".
 * Cached after the first call. */
char const *bust_exe_dir(char const *argv0);
/* The engine's own directories beside the program (argv0's): its committed scripts (content.h
 * bust_content_set_engine_scripts; $BUST_ENGINE_SCRIPTS still wins) and the open fonts (font_text.h). The game and
 * bustpack both call it, so a pack holds the same content wherever it is made from. */
void bust_engine_dirs_init(char const *argv0);

/* The configuration directory, with a trailing slash. The caller should not
 * free it; the value is cached. */
char const *bust_config_dir(void);

/* The data directory, with a trailing slash. */
char const *bust_data_dir(void);

/* The state directory, with a trailing slash. */
char const *bust_state_dir(void);

/* The cache directory, with a trailing slash: what the engine can make again when it is gone (the compiled shader
 * effects, gfx/vk_fx.h), which the system or the player may empty at any time. $XDG_CACHE_HOME first on every system;
 * else ~/.cache (Linux, the BSDs), ~/Library/Caches (macOS; on iOS the app's container's), %LOCALAPPDATA% (Windows:
 * the machine's own profile, not the roaming one). Android sets XDG_CACHE_HOME to the app's cache directory
 * (platform/android.c), which its "Clear cache" empties; a Flatpak's is ~/.var/app/<id>/cache. */
char const *bust_cache_dir(void);

/* A path inside the configuration directory: `bust_config_path("settings.txt")`
 * gives "<config>/settings.txt". The caller should not free it. */
char const *bust_config_path(char const *name);

/* Creates a directory and its parents. Returns false on failure. */
bool bust_make_dirs(char const *path);
/* `n` bytes written to `path` (its directories made first when `make_parents`); true when every byte reached the file. */
bool bust_write_file(char const *path, void const *data, size_t n, bool make_parents);

/* PATH made absolute against the working directory (unchanged when it already is); written to OUT. */
void bust_absolute_path(char const *path, char *out, size_t n);

/* The game's default settings file. */
char const *bust_default_settings_path(void);

#endif
