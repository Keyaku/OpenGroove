/* packs.c — see packs.h. */
#include "packs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>
#include <sys/stat.h>

#include "../game/region.h"
#include "../pack/pack.h"
#include "../script/content.h"
#include "../script/mod_files.h"
#include "paths.h"
#ifdef __ANDROID__
#include <unistd.h>

#include "../platform/android.h"
#endif

#define SAF "saf:"
#define GAME_PACK "game.pack"   /* the fixed name of a prepared package's pack (app/bundled_pack.h) */   /* a pack of the folder the player chose on Android, by its name there */

enum {
	NAMES_MAX = 256,           /* names looked at in one folder */
	PACK_MIN = 32,             /* a pack's header */
};

/* The packs this engine's version makes of the discs it knows, by fingerprint: `bustpack info PACK` prints a row. A
 * content version's rows go when the version does (a pack of another version is not ORIGINAL: it is made again). */
static struct { u32 fingerprint; u8 region; s16 version; } const known[] = {
	{ 0, 255, -1 },   /* no pack: keeps the table from being empty */
#include "known_packs.inc"
};

char const *bust_packs_dir(void)
{
	static char dir[1100];
	char const *const e = getenv("BUST_PACKS_DIR");
	if (e && *e) {
		snprintf(dir, sizeof dir, "%s%s", e, e[strlen(e) - 1] == '/' ? "" : "/");
	} else {
		snprintf(dir, sizeof dir, "%spacks/", bust_data_dir());
	}
	return dir;
}

static bool absolute(char const *const p)
{
#ifdef _WIN32
	return p[0] && p[1] == ':' && (p[2] == '/' || p[2] == '\\');
#elif BUST_MACHINE_DEVICE_PATHS   /* a device's name, then its root: ms0:/ */
	char const *const colon = strchr(p, ':');
	return colon && colon > p && colon[1] == '/' && !memchr(p, '/', (size_t)(colon - p));
#else
	return p[0] == '/';
#endif
}

int bust_packs_dirs(char dirs[BUST_PACK_DIRS][1100])
{
	int n = 0;
	snprintf(dirs[n++], sizeof dirs[0], "%s", bust_packs_dir());
	char const *e = getenv("BUST_PACKS_EXTRA");
#ifdef _WIN32
	char const sep = ';';
#else
	char const sep = ':';
#endif
	while (e && *e && n < BUST_PACK_DIRS) {
		char const *const end = strchr(e, sep);
		size_t const len = end ? (size_t)(end - e) : strlen(e);
		if (len > 0 && len < sizeof dirs[0] - 2) {
			char *const d = dirs[n];
			memcpy(d, e, len);
			d[len] = 0;
			if (d[len - 1] != '/') {
				d[len] = '/'; d[len + 1] = 0;
			}
			bool twice = false;
			for (int i = 0; i < n; i++) {
				twice = twice || !strcmp(dirs[i], d);
			}
			if (absolute(d) && !twice) {
				n++;
			}
		}
		e = end ? end + 1 : NULL;
	}
	return n;
}

/* The folder the player chose on a desktop: BUST_PACKS_FOLDER, else the line <data dir>/packs_folder holds. */
static char g_folder[1100];
static bool g_folder_read;

static void folder_file(char *const out, size_t const n) { snprintf(out, n, "%spacks_folder", bust_data_dir()); }

char const *bust_packs_folder(void)
{
	char const *const e = getenv("BUST_PACKS_FOLDER");
	if (e) {
		return absolute(e) ? e : "";
	}
	if (!g_folder_read) {
		char file[1200];
		folder_file(file, sizeof file);
		g_folder_read = true;
		g_folder[0] = 0;
		FILE *const f = fopen(file, "r");
		if (f) {
			if (fgets(g_folder, (int)sizeof g_folder - 1, f)) {
				g_folder[strcspn(g_folder, "\r\n")] = 0;
			}
			fclose(f);
		}
		if (!absolute(g_folder)) {
			g_folder[0] = 0;
		}
	}
	return g_folder;
}

bool bust_packs_folder_set(char const *const path)
{
	char file[1200];
	folder_file(file, sizeof file);
	g_folder_read = true;
	snprintf(g_folder, sizeof g_folder, "%s", path && absolute(path) ? path : "");
	if (!g_folder[0]) {
		remove(file);
		return true;
	}
	FILE *const f = bust_make_dirs(bust_data_dir()) ? fopen(file, "w") : NULL;
	if (!f) {
		return false;
	}
	bool const ok = fprintf(f, "%s\n", g_folder) > 0;
	return fclose(f) == 0 && ok;
}

void bust_pack_path_for(int region, char *const out, size_t n)
{
	snprintf(out, n, "%s%s.bustpak", bust_packs_dir(), bust_region_exe_name((bust_region)region));
}

/* A file's status; a descriptor's own name ("/proc/self/fd/N") through the descriptor, which needs no leave on the path. */
static int stat_of(char const *const path, struct stat *const st)
{
#ifndef _WIN32
	int fd = -1;
	char tail = 0;
	if (sscanf(path, "/proc/self/fd/%d%c", &fd, &tail) == 1 && fd >= 0) {
		return fstat(fd, st);
	}
#endif
	return stat(path, st);
}

bool bust_pack_info_read(char const *const path, bust_pack_info *const out)
{
	memset(out, 0, sizeof *out);
	snprintf(out->path, sizeof out->path, "%s", path);
	out->region = BUST_REGION_COUNT;
	out->content_version = -1;
	bust_pack *const p = bust_pack_open(path);
	if (!p) {
		return false;
	}
	for (int r = 0; r < BUST_REGION_COUNT; r++) {
		char name[64];
		snprintf(name, sizeof name, "file/%s", bust_region_exe_name((bust_region)r));
		if (bust_pack_find(p, name) >= 0) {
			out->region = r; break;
		}
	}
	out->content_version = bust_content_pack_version(p);
	out->current = out->content_version == bust_content_version();
	out->fingerprint = bust_pack_fingerprint(p);
	/* a mod in it: entries under mod/<name>/, judged by their names as a mod's files are */
	bool mod = false, fair = true;
	for (u32 i = 0; i < bust_pack_count(p); i++) {
		char const *const name = bust_pack_name(p, i);
		if (name && !strncmp(name, "mod/", 4)) {
			char const *const rel = strchr(name + 4, '/');
			mod = true;
			fair = fair && rel && bust_modfiles_rel_fair(rel + 1);
		}
	}
	out->fair = mod && fair;
	if (out->region >= BUST_REGION_COUNT) {
		out->origin = mod ? BUST_PACK_MOD : BUST_PACK_UNKNOWN;
	} else if (mod) {
		out->origin = BUST_PACK_MODDED;
	} else {
		out->origin = BUST_PACK_UNKNOWN;
		for (size_t i = 0; i < sizeof known / sizeof known[0]; i++) {
			if (known[i].fingerprint == out->fingerprint && known[i].region == out->region && known[i].version == out->content_version) {
				out->origin = BUST_PACK_ORIGINAL;
			}
		}
	}
	bust_pack_close(p);
	struct stat st;
	if (stat_of(path, &st) == 0) {
		out->size = (u64)st.st_size;
	}
	return true;
}

/* A name in a packs' folder that may be a pack: a regular file of a pack's suffix, itself and not a link to elsewhere. */
static bool candidate(char const *const dir, char const *const name, char *const path, size_t const n)
{
	size_t const len = strlen(name);
	bool const suffix = (len > 8 && !strcmp(name + len - 8, ".bustpak")) || (len > 4 && !strcmp(name + len - 4, ".obb")) || !strcmp(name, GAME_PACK);
	if (!suffix || name[0] == '.' || strchr(name, '/') || strchr(name, '\\') || snprintf(path, n, "%s%s", dir, name) >= (int)n) {
		return false;
	}
	struct stat st;
#ifdef _WIN32
	int const got = stat(path, &st);
#else
	int const got = lstat(path, &st);   /* the name itself: a link is not followed out of the folder */
#endif
	if (got != 0) {
		return false;
	}
	return S_ISREG(st.st_mode) && st.st_size >= PACK_MIN;
}

static bool same_file(char const *const a, char const *const b)
{
	if (!strcmp(a, b)) {
		return true;
	}
#ifdef _WIN32
	return false;
#else
	struct stat sa, sb;
	return stat_of(a, &sa) == 0 && stat_of(b, &sb) == 0 && sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
#endif
}

static char g_loaded[1024];

void bust_packs_set_loaded(char const *const path) { snprintf(g_loaded, sizeof g_loaded, "%s", path ? path : ""); }

/* Whether two packs hold the same content: one edition, one content version, one table of contents, one size. */
static bool same_content(bust_pack_info const *const a, bust_pack_info const *const b)
{
	return a->fingerprint == b->fingerprint && a->size == b->size && a->region == b->region && a->content_version == b->content_version;
}

/* A pack read at `path` appended to out as `shown` (its path in the list), unless a listed one is the same file or holds
 * the same content: then the listed one stays, and is the loaded one when either is. The new count. */
static int take_pack(char const *const path, char const *const shown, int const place, bust_pack_info *const out, int count)
{
	for (int i = 0; i < count; i++) {
		if (strncmp(out[i].path, SAF, strlen(SAF)) != 0 && same_file(out[i].path, path)) {
			return count;
		}
	}
	bust_pack_info info;
	if (!bust_pack_info_read(path, &info)) {
		return count;
	}
	info.loaded = g_loaded[0] && same_file(g_loaded, path);
	info.place = (u8)place;
	for (int i = 0; i < count; i++) {
		if (same_content(&out[i], &info)) {
			out[i].loaded = out[i].loaded || info.loaded;
			return count;
		}
	}
	snprintf(info.path, sizeof info.path, "%s", shown);
	out[count] = info;
	return count + 1;
}

/* One name of a folder: appended to out when it is a pack not listed yet; the new count. */
static int take_name(char const *const dir, char const *const name, int const place, bust_pack_info *const out, int const count)
{
	char path[1024];
	return candidate(dir, name, path, sizeof path) ? take_pack(path, path, place, out, count) : count;
}

/* The packs of one folder appended to out (count so far `count`); the new count. A folder the system lets the program
 * open files in but not list (some Android devices' OBB folder) is asked for the names of BUST_PACKS_NAMES (':' between). */
static int scan_dir(char const *const dir, int const place, bust_pack_info *const out, int count, int const max)
{
	struct stat st;
	if (!absolute(dir) || stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
		return count;
	}
	DIR *const d = opendir(dir);
	if (!d) {
		char const *names = getenv("BUST_PACKS_NAMES");
		while (names && *names && count < max) {
			char name[256];
			size_t const len = strcspn(names, ":");
			if (len > 0 && len < sizeof name) {
				memcpy(name, names, len); name[len] = 0;
				count = take_name(dir, name, place, out, count);
			}
			names += len + (names[len] == ':');
		}
		return count;
	}
	int seen = 0;
	for (struct dirent const *e = readdir(d); e && count < max && seen < NAMES_MAX; e = readdir(d)) {
		seen++;
		count = take_name(dir, e->d_name, place, out, count);
	}
	closedir(d);
	return count;
}

static bool before(bust_pack_info const *const a, bust_pack_info const *const b)
{
	if (a->place != b->place) {
		return a->place < b->place;
	}
	if (a->region != b->region) {
		return a->region < b->region;
	}
	if (a->current != b->current) {
		return a->current;
	}
	return strcmp(a->path, b->path) < 0;
}

static void sort(bust_pack_info *const out, int const count)
{
	for (int i = 1; i < count; i++) {
		for (int j = i; j > 0 && before(&out[j], &out[j - 1]); j--) {
			bust_pack_info const t = out[j]; out[j] = out[j - 1]; out[j - 1] = t;
		}
	}
}

int bust_packs_scan(bust_pack_info *const out, int const max)
{
	int const count = scan_dir(bust_packs_dir(), BUST_PACK_PLACE_OWN, out, 0, max);
	sort(out, count);
	return count;
}

/* The chosen folder's packs appended to out: a desktop's by its path, Android's by name, each read through a descriptor
 * the system opens (no path in shared storage is the app's to read). */
static int scan_folder(bust_pack_info *const out, int count, int const max)
{
#ifdef __ANDROID__
	static char names[BUST_PACKS_LISTED][256];
	int const listed = bust_android_packs_folder_list(names, BUST_PACKS_LISTED);
	for (int i = 0; i < listed && count < max; i++) {
		int const fd = bust_android_packs_folder_open(names[i]);
		if (fd < 0) {
			continue;
		}
		char path[64], shown[300];
		snprintf(path, sizeof path, "/proc/self/fd/%d", fd);
		snprintf(shown, sizeof shown, SAF "%s", names[i]);
		count = take_pack(path, shown, BUST_PACK_PLACE_FOLDER, out, count);
		close(fd);
	}
#else
	char const *const folder = bust_packs_folder();
	if (folder[0]) {
		char dir[1100];
		snprintf(dir, sizeof dir, "%s%s", folder, folder[strlen(folder) - 1] == '/' ? "" : "/");
		count = scan_dir(dir, BUST_PACK_PLACE_FOLDER, out, count, max);
	}
#endif
	return count;
}

int bust_packs_folder_count(void)
{
	bust_pack_info packs[BUST_PACKS_LISTED];
	return scan_folder(packs, 0, BUST_PACKS_LISTED);
}

int bust_packs_scan_all(bust_pack_info *const out, int const max)
{
	char dirs[BUST_PACK_DIRS][1100];
	int const n = bust_packs_dirs(dirs);
	int count = 0;
	for (int i = 0; i < n; i++) {
		count = scan_dir(dirs[i], BUST_PACK_PLACE_OWN, out, count, max);
	}
	count = scan_folder(out, count, max);
	sort(out, count);
	return count;
}

bool bust_packs_pick(char *const out, size_t const n)
{
	bust_pack_info packs[BUST_PACKS_LISTED];
	int const count = bust_packs_scan_all(packs, BUST_PACKS_LISTED);
	int best = -1;
	for (int i = 0; i < count; i++) {
		if (packs[i].region < BUST_REGION_COUNT && (best < 0 || (packs[i].current && !packs[best].current))) {
			best = i;
		}
	}
	if (best < 0) {
		return false;
	}
	snprintf(out, n, "%s", packs[best].path);
	return true;
}

bool bust_packs_remember(char const *const path)
{
	char last[1200];
	snprintf(last, sizeof last, "%slast_disc", bust_data_dir());
	FILE *const lf = bust_make_dirs(bust_data_dir()) ? fopen(last, "w") : NULL;
	if (!lf) {
		return false;
	}
	bool const ok = fprintf(lf, "%s\n", path) > 0;
	return fclose(lf) == 0 && ok;
}

bool bust_pack_path_is(char const *const path)
{
	size_t const len = strlen(path);
	size_t const fixed = strlen(GAME_PACK);
	bool const game_pack = len >= fixed && !strcmp(path + len - fixed, GAME_PACK) && (len == fixed || path[len - fixed - 1] == '/' || path[len - fixed - 1] == '\\');
	return !strncmp(path, SAF, strlen(SAF)) || game_pack || (len > 8 && !strcmp(path + len - 8, ".bustpak")) || (len > 4 && !strcmp(path + len - 4, ".obb"));
}

bool bust_pack_path_open(char const *const path, char *const out, size_t const n)
{
	if (strncmp(path, SAF, strlen(SAF)) != 0) {
		snprintf(out, n, "%s", path);
		return true;
	}
#ifdef __ANDROID__
	int const fd = bust_android_packs_folder_open(path + strlen(SAF));
	if (fd < 0) {
		return false;
	}
	snprintf(out, n, "/proc/self/fd/%d", fd);   /* the descriptor stays open: the pack is read through it for the whole run */
	return true;
#else
	(void)out; (void)n;
	return false;
#endif
}

char const *bust_pack_origin_name(int const origin)
{
	return origin == BUST_PACK_ORIGINAL ? "ORIGINAL" : origin == BUST_PACK_MODDED ? "MODDED" : origin == BUST_PACK_MOD ? "MOD" : "UNKNOWN";
}
