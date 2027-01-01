/* mod_files.c — see mod_files.h. */
#include "mod_files.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>
#include <sys/stat.h>

#include "../app/paths.h"
#include "../format/assets.h"
#include "../pack/texture_png.h"
#include "../pack/zip.h"
#include "bdat.h"
#include "content.h"

typedef struct {
	char dir[1024];
	char name[64];
	long order;
	bool fair;   /* its files are texts and textures alone (bust_modfiles_rel_fair) */
	bust_mod_info info;
} mod;

static mod *g_mod;   /* g_count of them */
static int g_count = -1;

bool bust_modfiles_rel_fair(char const *const rel)
{
	if (!rel || !*rel) {
		return true;
	}
	if (!strncmp(rel, "textures/", 9) || !strncmp(rel, "lang/", 5) || !strcmp(rel, "data/text.bdat") || !strcmp(rel, "mod.bdat")) {
		return true;
	}
	if (!strchr(rel, '/')) {   /* what a package says of itself beside mod.bdat: a readme, a licence */
		size_t const n = strlen(rel);
		return !strncmp(rel, "LICENSE", 7) || !strncmp(rel, "README", 6) || (n > 3 && !strcmp(rel + n - 3, ".md"))
			|| (n > 4 && !strcmp(rel + n - 4, ".txt"));
	}
	return false;
}

/* Whether every file under dir/rel is fair; a tree deeper than 12 or that cannot be read is not. */
static bool tree_fair(char const *const dir, char const *const rel, int const depth)
{
	char path[1400];
	snprintf(path, sizeof path, "%s%s%s", dir, rel[0] ? "/" : "", rel);
	DIR *const d = opendir(path);
	if (!d || depth > 12) {
		if (d) {
			closedir(d);
		}
		return false;
	}
	bool fair = true;
	for (struct dirent const *e = readdir(d); e && fair; e = readdir(d)) {
		if (e->d_name[0] == '.') {
			continue;
		}
		char sub[512], full[1400];
		if (snprintf(sub, sizeof sub, "%s%s%s", rel, rel[0] ? "/" : "", e->d_name) >= (int)sizeof sub) {
			fair = false; break;
		}
		snprintf(full, sizeof full, "%s/%s", dir, sub);
		struct stat st;
		if (stat(full, &st) != 0) {
			fair = false;
		} else if (S_ISDIR(st.st_mode)) {
			fair = tree_fair(dir, sub, depth + 1);
		} else {
			fair = bust_modfiles_rel_fair(sub);
		}
	}
	closedir(d);
	return fair;
}

static bool exists(char const *path)
{
	struct stat st;
	return stat(path, &st) == 0;
}

/* Later in the list wins: by order, then by directory name. */
static int by_load(void const *const a, void const *const b)
{
	mod const *const x = a, *const y = b;
	if (x->order != y->order) {
		return x->order < y->order ? -1 : 1;
	}
	return strcmp(x->dir, y->dir);
}

/* a zip entry written under the directory `user` */
static bool put_file(void *const user, char const *const name, u8 const *const data, size_t const n)
{
	char path[2048];
	snprintf(path, sizeof path, "%.1200s/%.700s", (char const *)user, name);
	return bust_write_file(path, data, n, true);
}

/* Removes the directory `dir` and everything under it (an unpacked archive's, before it is unpacked again). */
static void remove_tree(char const *const dir)
{
	DIR *const d = opendir(dir);
	if (!d) {
		return;
	}
	struct dirent *e;
	while ((e = readdir(d)) != NULL) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) {
			continue;
		}
		char path[2048];
		snprintf(path, sizeof path, "%.1700s/%.255s", dir, e->d_name);
		struct stat st;
#ifdef _WIN32
		bool const is_dir = stat(path, &st) == 0 && (st.st_mode & S_IFMT) == S_IFDIR;
#else
		bool const is_dir = lstat(path, &st) == 0 && S_ISDIR(st.st_mode);   /* a link is removed, never followed */
#endif
		if (is_dir) {
			remove_tree(path);
		} else {
			remove(path);
		}
	}
	closedir(d);
	remove(dir);
}

/* A mod delivered as <name>.zip: unpacked once under <data>/mods/<name>/ (again when the archive's size or time changes,
 * by the stamp file beside it), which is then the mod's directory. False when it does not unpack. */
static bool unzip_mod(char const *const zip, char const *const file, char *const dir, size_t const n)
{
	struct stat st;
	if (stat(zip, &st) != 0) {
		return false;
	}
	char stem[128], stamp[1200], want[96], have[96] = "";
	snprintf(stem, sizeof stem, "%.100s", file);
	stem[strlen(stem) - 4] = 0;
	snprintf(dir, n, "%.800smods/%s", bust_data_dir(), stem);
	snprintf(stamp, sizeof stamp, "%.1000s.stamp", dir);
	snprintf(want, sizeof want, "%lld %lld\n", (long long)st.st_size, (long long)st.st_mtime);
	FILE *f = fopen(stamp, "r");
	if (f) {
		if (!fgets(have, sizeof have, f)) {
			have[0] = 0;
		}
		fclose(f);
	}
	if (!strcmp(have, want) && exists(dir)) {
		return true;
	}
	char err[400] = "", top[256];
	remove(stamp);
	remove_tree(dir);   /* a file the new archive no longer has must not stay */
	int const files = bust_zip_read(zip, put_file, dir, top, sizeof top, err, sizeof err);
	if (files < 0) {
		bust_errorf("mods: %s\n", err); return false;
	}
	f = fopen(stamp, "w");
	if (f) {
		fputs(want, f); fclose(f);
	}
	bust_infof("mods: %s unpacked (%d files) to %s\n", zip, files, dir);
	return true;
}

char const *bust_modfiles_root(void)
{
	static char root[1024];
	char const *const env = getenv("BUST_MODS");
	if (env && *env) {
		snprintf(root, sizeof root, "%s", env);
	} else {
		snprintf(root, sizeof root, "%smods", bust_config_dir());
	}
	return root;
}

bool bust_modfiles_unpack(char const *const zip, char const *const dir, char *const err, size_t const err_size)
{
	char top[256], d[1300];
	snprintf(d, sizeof d, "%.1200s", dir);
	remove_tree(d);
	return bust_zip_read(zip, put_file, d, top, sizeof top, err, err_size) >= 0;
}

static void scan(void)
{
	g_count = 0;
	char root[1024];
	snprintf(root, sizeof root, "%s", bust_modfiles_root());
	DIR *const d = opendir(root);
	if (!d) {
		return;
	}
	struct dirent *e;
	while ((e = readdir(d)) != NULL && g_count < BUST_MODS_MAX) {
		if (e->d_name[0] == '.') {
			continue;
		}
		mod m;
		memset(&m, 0, sizeof m);
		snprintf(m.dir, sizeof m.dir, "%.900s/%.100s", root, e->d_name);
		size_t const nl = strlen(e->d_name);
		if (nl > 4 && nl <= 100 && !strcmp(e->d_name + nl - 4, ".zip")) {
			char zip[1024];
			snprintf(zip, sizeof zip, "%s", m.dir);
			if (!unzip_mod(zip, e->d_name, m.dir, sizeof m.dir)) {
				continue;
			}
		}
		char path[1200], err[300] = "";
		snprintf(path, sizeof path, "%s/mod.bdat", m.dir);
		bdat *f = bdat_load(path, err, sizeof err);
		if (!f) {
			if (err[0]) {
				bust_errorf("mods: %s\n", err);
			}
			continue;
		}
		int const sec = bdat_section(f, "mod");
		char on[8] = "true";
		bdat_text(f, sec, "enabled", on, sizeof on);
		if (!bdat_text(f, sec, "name", m.name, sizeof m.name)) {
			snprintf(m.name, sizeof m.name, "%.60s", e->d_name);
		}
		m.order = (long)bdat_int(f, sec, "order", 0);
		bdat_text(f, sec, "version", m.info.version, sizeof m.info.version);
		bdat_text(f, sec, "author", m.info.author, sizeof m.info.author);
		bdat_text(f, sec, "license", m.info.license, sizeof m.info.license);
		bdat_text(f, sec, "url", m.info.url, sizeof m.info.url);
		/* [credits: what who licence]: the works the mod is made of and their authors */
		int const cs = bdat_section(f, "credits");
		for (int r = 0; cs >= 0 && r < bdat_rows(f, cs) && m.info.credit_count < BUST_MOD_CREDITS; r++) {
			bust_mod_credit *const c = &m.info.credit[m.info.credit_count];
			if (!bdat_row_text(f, cs, r, 0, c->what, sizeof c->what) || !bdat_row_text(f, cs, r, 1, c->who, sizeof c->who)) {
				continue;
			}
			bdat_row_text(f, cs, r, 2, c->license, sizeof c->license);
			m.info.credit_count++;
		}
		bdat_free(f);
		if (!strcmp(on, "false")) {
			continue;
		}
		mod *const more = bust_realloc(g_mod, (size_t)(g_count + 1) * sizeof *more);
		if (!more) {
			break;
		}
		g_mod = more;
		g_mod[g_count++] = m;
	}
	closedir(d);
	if (!g_count) {
		return;
	}
	qsort(g_mod, (size_t)g_count, sizeof g_mod[0], by_load);
	/* the one that wins first */
	for (int i = 0; i < g_count / 2; i++) {
		mod const t = g_mod[i]; g_mod[i] = g_mod[g_count - 1 - i]; g_mod[g_count - 1 - i] = t;
	}
	for (int i = 0; i < g_count; i++) {
		g_mod[i].fair = tree_fair(g_mod[i].dir, "", 0);
		bust_mod_info const *const in = &g_mod[i].info;
		bust_infof("mods: %s%s%s%s%s (%s)\n", g_mod[i].name, in->author[0] ? " by " : "", in->author, in->license[0] ? ", " : "", in->license, g_mod[i].dir);
		for (int k = 0; k < in->credit_count; k++) {
			bust_infof("mods:   %s: %s%s%s\n", in->credit[k].what, in->credit[k].who, in->credit[k].license[0] ? ", " : "", in->credit[k].license);
		}
	}
}

int bust_modfiles_count(void)
{
	if (g_count < 0) {
		scan();
	}
	return g_count;
}

bool bust_modfiles_fair(int i) { return i >= 0 && i < bust_modfiles_count() && g_mod[i].fair; }

int bust_modfiles_unfair(void)
{
	int n = 0;
	for (int i = 0; i < bust_modfiles_count(); i++) {
		n += !g_mod[i].fair;
	}
	return n;
}

char const *bust_modfiles_dir(int i) { return i >= 0 && i < bust_modfiles_count() ? g_mod[i].dir : NULL; }
char const *bust_modfiles_name(int i) { return i >= 0 && i < bust_modfiles_count() ? g_mod[i].name : NULL; }
bust_mod_info const *bust_modfiles_info(int i) { return i >= 0 && i < bust_modfiles_count() ? &g_mod[i].info : NULL; }
char const *bust_modfiles_author_of(char const *const rel)
{
	for (int i = 0; i < bust_modfiles_count(); i++) {
		char path[1300];
		snprintf(path, sizeof path, "%.1000s/%.200s", g_mod[i].dir, rel);
		if (exists(path)) {
			return g_mod[i].info.author;
		}
	}
	return "";
}

void bust_modfiles_reset(void) { g_count = -1; }

void bust_engine_file(char const *const rel, char *const out, size_t const n)
{
	for (int i = 0; i < bust_modfiles_count(); i++) {
		snprintf(out, n, "%s/%s", g_mod[i].dir, rel);
		if (exists(out)) {
			return;
		}
	}
	snprintf(out, n, "%s/%s", bust_content_engine_scripts(), rel);
}

/* A whole file into a new buffer (bust_free), or NULL. */
static u8 *read_all(char const *path, size_t *const n)
{
	blob b;
	if (!blob_read_file(&b, path)) {
		return NULL;
	}
	u8 *const d = bust_alloc(b.size ? b.size : 1);
	if (d) {
		memcpy(d, b.data, b.size);
	}
	*n = b.size;
	blob_free(&b);
	return d;
}

bool bust_modfiles_texture(char const *const archive_path, u32 const index, bust_texture const *const orig, bust_texture *const out)
{
	for (int i = 0; i < bust_modfiles_count(); i++) {
		char path[1300], pal[1310];
		snprintf(path, sizeof path, "%.900s/textures/%.200s/%03u.png", g_mod[i].dir, archive_path, index);
		if (!exists(path)) {
			continue;
		}
		snprintf(pal, sizeof pal, "%.900s/textures/%.200s/%03u.pal.png", g_mod[i].dir, archive_path, index);
		size_t mn = 0, pn = 0;
		u8 *m = read_all(path, &mn), *p = exists(pal) ? read_all(pal, &pn) : NULL;
		memset(out, 0, sizeof *out);
		bool ok = m && bust_texture_decode(m, mn, p, pn, out);
		bust_free(m);
		bust_free(p);
		if (ok && (out->w != orig->w || out->h != orig->h)) {
			bust_warnf("mods: %s is %ux%u, the original %ux%u: not used\n", path, out->w, out->h, orig->w, orig->h);
			bust_texture_free(out);
			ok = false;
		}
		if (!ok) {
			bust_errorf("mods: %s does not decode\n", path); continue;
		}
		return true;
	}
	return false;
}

void bust_modfiles_install(void)
{
	bust_assets_set_texture_hook(bust_modfiles_count() > 0 ? &bust_modfiles_texture : NULL);
}
