/* packs_page.c — see packs_page.h. */
#include "packs_page.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <sys/stat.h>

#include "../game/region.h"
#include "../platform/sdl.h"
#include "packs.h"
#include "translate.h"

static bust_pack_info g_packs[BUST_PACKS_LISTED];
static int g_count;
static bust_packs_ask g_ask;
static char g_path[1024];
static char g_folder[64];
static bool g_imports = true, g_restarts = true, g_files_app, g_desktop = true, g_folders = true;

static bust_page_row *row_add(bust_page_row *const rows, int *const n, int const max, bust_page_row_kind const kind, char const *const label)
{
	static bust_page_row spare;
	bust_page_row *const r = *n < max ? &rows[(*n)++] : &spare;
	memset(r, 0, sizeof(*r));
	r->setting = -1;
	r->kind = (u8)kind;
	r->enabled = kind != BUST_PAGE_HEADER;
	snprintf(r->label, sizeof(r->label), "%.*s", (int)sizeof(r->label) - 1, label);
	return r;
}

/* A path's last part. */
static char const *file_of(char const *const path)
{
	char const *name = !strncmp(path, "saf:", 4) ? path + 4 : path;
	for (char const *q = path; *q; q++) {
		if ((*q == '/' || *q == '\\') && q[1]) {
			name = q + 1;
		}
	}
	return name;
}

/* A pack's row: its edition and content version, where its content comes from as the value. */
static void pack_row(bust_page_row *const rows, int *const n, int const max, int const i)
{
	bust_pack_info const *const p = &g_packs[i];
	char label[BUST_PAGE_TEXT];
	char const *const edition = p->region < BUST_REGION_COUNT ? bust_region_name((bust_region)p->region) : "MOD";
	if (p->content_version >= 0) {
		snprintf(label, sizeof label, "%s  V%d", edition, p->content_version);
	} else {
		snprintf(label, sizeof label, "%s", edition);
	}
	bust_page_row *const r = row_add(rows, n, max, BUST_PAGE_ACTION, label);
	snprintf(r->action, sizeof r->action, "gd_%d", i);
	snprintf(r->help, sizeof r->help, "gd_%d", i);
	snprintf(r->value, sizeof r->value, "%s", bust_pack_origin_name(p->origin));
	r->needed = p->current;
	r->marked = p->loaded;
	if (p->region >= BUST_REGION_COUNT) {
		r->enabled = false;
		r->lock = "A MOD ALONE IS NOT A DISC";
	} else if (!p->loaded) {
		snprintf(r->confirm[0], sizeof r->confirm[0], "PLAY THIS DISC?");
		snprintf(r->confirm[1], sizeof r->confirm[1], "%s", g_restarts ? "THE GAME STARTS AGAIN" : "THE GAME CLOSES: OPEN IT AGAIN");
	}
}

static bool modded(bust_pack_info const *const p) { return p->origin == BUST_PACK_MODDED || p->origin == BUST_PACK_MOD; }

/* The rows of the packs of one place, under `heading` when there is any (NULL none); `mods` -1 all, else the ones with
 * a mod (1) or without (0). The count listed. */
static int pack_rows(bust_page_row *const rows, int *const n, int const max, int const place, int const mods, char const *const heading)
{
	int listed = 0;
	for (int i = 0; i < g_count; i++) {
		if (g_packs[i].place != place || (mods >= 0 && modded(&g_packs[i]) != (mods != 0))) {
			continue;
		}
		if (!listed && heading) {
			row_add(rows, n, max, BUST_PAGE_HEADER, heading);
		}
		pack_row(rows, n, max, i);
		listed++;
	}
	return listed;
}

/* A line that tells and does nothing: dim, the cursor passes over it. */
static void note_row(bust_page_row *const rows, int *const n, int const max, char const *const text)
{
	bust_page_row *const r = row_add(rows, n, max, BUST_PAGE_ACTION, text);
	r->enabled = false;
}

/* PACKS FOLDER: the folder chosen (or the file manager's place), the row that forgets it, and its packs. */
static void folder_rows(bust_page_row *const rows, int *const count, int const max)
{
	row_add(rows, count, max, BUST_PAGE_HEADER, "PACKS FOLDER");
	bust_page_row *const folder = row_add(rows, count, max, BUST_PAGE_ACTION, "FOLDER");
	snprintf(folder->action, sizeof folder->action, "gd_folder");
	snprintf(folder->help, sizeof folder->help, "gd_folder");
	if (g_files_app) {
		snprintf(folder->value, sizeof folder->value, "FILES APP");
	} else {
		snprintf(folder->value, sizeof folder->value, "%.*s", (int)sizeof folder->value - 1, g_folder[0] ? g_folder : "NOT SET");
	}
	if (g_folder[0] && !g_files_app) {
		bust_page_row *const forget = row_add(rows, count, max, BUST_PAGE_ACTION, "FORGET THE FOLDER");
		snprintf(forget->action, sizeof forget->action, "gd_forget");
		snprintf(forget->confirm[0], sizeof forget->confirm[0], "FORGET THE FOLDER?");
		snprintf(forget->confirm[1], sizeof forget->confirm[1], "ITS PACKS STAY WHERE THEY ARE");
		int found = pack_rows(rows, count, max, BUST_PACK_PLACE_FOLDER, 0, "ORIGINAL");
		found += pack_rows(rows, count, max, BUST_PACK_PLACE_FOLDER, 1, "MODS");
		if (!found) {   /* every pack of it is a copy of an imported one, or its packs went since it was chosen */
			note_row(rows, count, max, bust_packs_folder_count() ? "ITS PACKS ARE IMPORTED ALREADY" : "NO PACK IN IT NOW");
		}
	}
}

int bust_packs_page_rows(bust_page_row *const rows, int const max, char *const title, int const title_size)
{
	int n = 0;
	snprintf(title, (size_t)title_size, "GAME DATA");
	g_count = bust_packs_scan_all(g_packs, BUST_PACKS_LISTED);
	row_add(rows, &n, max, BUST_PAGE_HEADER, "IMPORTED PACKS");
	if (!pack_rows(rows, &n, max, BUST_PACK_PLACE_OWN, -1, NULL)) {
		note_row(rows, &n, max, "NONE YET");
	}
	if (g_folders) {
		folder_rows(rows, &n, max);
	}
	if (g_imports) {
		bust_page_row *const import = row_add(rows, &n, max, BUST_PAGE_ACTION, "IMPORT GAME DATA");
		snprintf(import->action, sizeof import->action, "gd_import");
		snprintf(import->help, sizeof import->help, "gd_import");
		import->gap = 8;
	}
	bust_page_row *const back = row_add(rows, &n, max, BUST_PAGE_ACTION, "BACK");
	snprintf(back->action, sizeof back->action, "back");
	back->gap = g_imports ? 0 : 8;
	return n;
}

bool bust_packs_page_run(char const *const action)
{
	if (strncmp(action, "gd_", 3) != 0) {
		return false;
	}
	if (!strcmp(action, "gd_import")) {
		g_ask = BUST_PACKS_ASK_IMPORT;
	} else if (!strcmp(action, "gd_folder")) {
		g_ask = g_files_app ? BUST_PACKS_ASK_NONE : BUST_PACKS_ASK_FOLDER;
	} else if (!strcmp(action, "gd_forget")) {
		g_ask = BUST_PACKS_ASK_FORGET;
	} else {
		int const i = atoi(action + 3);
		if (i >= 0 && i < g_count && g_packs[i].region < BUST_REGION_COUNT && !g_packs[i].loaded) {
			snprintf(g_path, sizeof g_path, "%s", g_packs[i].path);
			g_ask = BUST_PACKS_ASK_PLAY;
		}
	}
	return true;
}

bust_packs_ask bust_packs_page_take(char *const path, size_t const n)
{
	bust_packs_ask const ask = g_ask;
	g_ask = BUST_PACKS_ASK_NONE;
	if (ask == BUST_PACKS_ASK_PLAY && path) {
		snprintf(path, n, "%s", g_path);
	}
	return ask;
}

bool bust_packs_page_help(char const *const key, char *const text, int const size)
{
	if (!key || strncmp(key, "gd_", 3) != 0) {
		return false;
	}
	if (!strcmp(key, "gd_import")) {
		snprintf(text, (size_t)size, "%s", bust_tr_sentence(g_desktop ? "A disc image (.cue and .bin), a folder of the disc's files or a pack. The game starts again to ask for it."
			: "A disc image (.bin, or the .cue and .bin picked together) or a pack."));
		return true;
	}
	if (!strcmp(key, "gd_folder")) {
		if (g_files_app) {   /* no path a player can go to: the system's file manager shows the game's folder by its name */
			snprintf(text, (size_t)size, "%s", bust_tr_sentence("A pack put in the game's folder with the Files app is found here."));
		} else if (g_desktop) {
			snprintf(text, (size_t)size, "%s %s", bust_tr_sentence("A folder of yours whose packs are played from where they are. A pack put in the game's own folder is found too:"), bust_packs_dir());
		} else {
			snprintf(text, (size_t)size, "%s", bust_tr_sentence("A folder of yours whose packs are played from where they are."));
		}
		return true;
	}
	int const i = atoi(key + 3);
	if (i < 0 || i >= g_count || key[3] < '0' || key[3] > '9') {
		return false;
	}
	bust_pack_info const *const p = &g_packs[i];
	char const *const says = p->loaded ? "The disc being played."
		: p->origin == BUST_PACK_MOD ? "A mod alone, not a disc."
		: p->origin == BUST_PACK_MODDED ? p->fair ? "Its mod changes texts and textures only: achievements count."
			: "Its mod changes the game: no achievements."
		: !p->current ? "Made by another version of the game: import the disc again."
		: p->origin == BUST_PACK_ORIGINAL ? "The disc as this version packs it."
		: "Not a pack this version makes of a disc it knows.";
	snprintf(text, (size_t)size, "%s, %u MB. %s", file_of(p->path), (unsigned)((p->size + (1u << 19)) >> 20), bust_tr_sentence(says));
	return true;
}

u32 bust_packs_page_fold(u32 h)
{
	/* the folders' own change times, looked at once a second: a pack dropped in or taken out reads the page again */
	static time_t looked;
	static u32 stamp;
	time_t const now = time(NULL);
	if (now != looked) {
		char dirs[BUST_PACK_DIRS][1100];
		int const n = bust_packs_dirs(dirs);
		looked = now;
		stamp = 0;
		for (int i = 0; i <= n; i++) {   /* the last: the chosen folder (a desktop's) */
			char const *const dir = i < n ? dirs[i] : bust_packs_folder();
			struct stat st;
			long long const m = dir[0] && stat(dir, &st) == 0 ? (long long)st.st_mtime : -1;
			stamp = bust_fnv(stamp, &m, sizeof m);
			stamp = bust_fnv(stamp, dir, strlen(dir));
		}
	}
	h = bust_fnv(h, &stamp, sizeof stamp);
	return bust_fnv(h, g_folder, sizeof g_folder);
}

void bust_packs_page_set_system(bool const imports, bool const restarts, bool const files_app, bool const desktop, bool const folder)
{
	g_imports = imports; g_restarts = restarts; g_files_app = files_app; g_desktop = desktop; g_folders = folder;
}

void bust_packs_page_set_folder(char const *const name) { snprintf(g_folder, sizeof g_folder, "%s", name ? name : ""); }
