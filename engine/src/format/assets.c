#include "assets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../game/region.h"
#include "../pack/flac.h"
#include "../pack/movie.h"
#include "../pack/pack.h"
#include "../pack/texture_png.h"
#include "lang.h"

enum { MAX_CACHED = 64 };

typedef struct {
	char path[256];
	blob b;
	bool used;
} cache_entry;

enum { MAX_ARCHIVES = 192 };

struct bust_archive {
	bust_assets *owner;
	char path[160];
	/* From a disc tree: the file and its legacy container. */
	blob file;
	dfs_archive dfs;
	bool on_disc;
	/* From a pack: the index, and the raw entries as they are loaded. */
	u32 count;
	u8 *kind;
	u32 *size;
	u8 **raw;
	u32 *tim_flags;   /* a pack's TEXTURE entries: the TIM's flags and VRAM rectangle (index fields 4..8) */
	u16 (*tim_rect)[4];
	u8 *tim_have;
	u8 *logged;       /* BUST_PACK_LOG on a disc tree: the entries handed out so far (tree_fetched) */
	int keeps;        /* holders of pointers into its entries (bust_archive_keep): a release leaves it open while any remain */
};

struct bust_assets {
	char root[512];
	cache_entry cache[MAX_CACHED];
	int cache_next;
	bust_pack *pack;                   /* NULL when reading a disc tree */
	bust_archive *archives[MAX_ARCHIVES];
	int archive_count;
	bool exact;                        /* bust_assets_set_exact */
};

void bust_assets_set_exact(bust_assets *a, bool exact)
{
	if (a) {
		a->exact = exact;
	}
}

/* A plain file from the pack: its entry `file/<path>`, or `cds/<path>` (a file of raw CD sectors, pack/movie.h)
 * unpacked. */
static u8 *pack_file(bust_assets const *a, char const *rel_path, size_t *const size_out)
{
	char name[300];
	snprintf(name, sizeof(name), "file/%s", rel_path);
	size_t n = 0;
	u8 *d = bust_pack_get(a->pack, name, &n);
	if (!d) {
		snprintf(name, sizeof(name), "cds/%s", rel_path);
		u8 *cds = bust_pack_get(a->pack, name, &n);
		if (!cds) {
			return NULL;
		}
		d = bust_movie_unpack(cds, n, a->exact, &n);
		bust_free(cds);
		if (!d) {
			return NULL;
		}
	}
	if (size_out) {
		*size_out = n;
	}
	return d;
}

u8 *bust_assets_read_movie(bust_assets *const a, char const *rel_path, size_t *const size_out, bool *const entry)
{
	*entry = false;
	if (!a || !rel_path) {
		return NULL;
	}
	if (!a->root[0] && a->pack) {
		char loc[300], name[300];
		snprintf(name, sizeof(name), "cds/%s", bust_lang_path(loc, sizeof loc, rel_path));
		u8 *d = bust_pack_get(a->pack, name, size_out);
		if (d) {
			*entry = true; return d;
		}
	}
	return bust_assets_read(a, rel_path, size_out);
}

/* A tree's file as a source of reads, for one reader. */
static size_t file_read_at(void *const user, u64 const offset, void *const buf, size_t const n)
{
	FILE *const f = user;
	return fseek(f, (long)offset, SEEK_SET) == 0 ? fread(buf, 1, n, f) : 0;
}

static void file_close(void *const user) { fclose((FILE *)user); }

/* A pack's stored entry as a source of reads. */
typedef struct { bust_pack const *pack; u64 base; } pack_part;

static size_t part_read_at(void *const user, u64 const offset, void *const buf, size_t const n)
{
	pack_part const *const p = user;
	return bust_pack_read_at(p->pack, p->base + offset, buf, n);
}

bool bust_assets_movie_io(bust_assets *const a, char const *rel_path, bust_io *const io)
{
	if (!a || !rel_path) {
		return false;
	}
	char loc[300];
	rel_path = bust_lang_path(loc, sizeof loc, rel_path);
	if (a->root[0]) {
		char full[1024];
		snprintf(full, sizeof(full), "%s/%s", a->root, rel_path);
		FILE *const f = fopen(full, "rb");
		long const size = f && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
		if (size > 0) {
			*io = (bust_io){ f, file_read_at, file_close, (u64)size };
			return true;
		}
		if (f) {
			fclose(f);
		}
	}
	if (!a->pack) {
		return false;
	}
	char name[300];
	snprintf(name, sizeof(name), "cds/%s", rel_path);
	u64 off = 0, size = 0;
	pack_part *const p = bust_pack_stored_range(a->pack, name, &off, &size) ? bust_alloc(sizeof *p) : NULL;
	if (!p) {
		return false;
	}
	*p = (pack_part){ a->pack, off };
	bust_pack_read_ahead(a->pack, off, size);
	*io = (bust_io){ p, part_read_at, bust_free, size };
	return true;
}

char const *bust_assets_root(bust_assets const *const a) { return a ? a->root : ""; }

bust_assets *bust_assets_open(char const *const disc_root)
{
	if (!disc_root) {
		return NULL;
	}
	bust_assets *const a = bust_calloc(1, sizeof(*a));
	if (!a) {
		return NULL;
	}
	snprintf(a->root, sizeof(a->root), "%s", disc_root);
	size_t n = strlen(a->root);
	while (n > 1 && a->root[n - 1] == '/') {
		a->root[--n] = 0;
	}
	bust_region_detect(a);   /* the edition: which boot file the disc has (game/region.h) */
	return a;
}

bust_assets *bust_assets_open_both(char const *const disc_root, char const *const pack_path)
{
	bust_assets *const a = bust_assets_open(disc_root);
	if (!a) {
		return NULL;
	}
	a->pack = pack_path ? bust_pack_open(pack_path) : NULL;
	bust_region_detect(a);
	return a;
}

bust_assets *bust_assets_open_pack(struct bust_pack *pack)
{
	if (!pack) {
		return NULL;
	}
	bust_assets *const a = bust_calloc(1, sizeof(*a));
	if (!a) {
		bust_pack_close(pack); return NULL;
	}
	a->pack = pack;
	bust_region_detect(a);
	return a;
}

bust_assets *bust_assets_open_pack_file(char const *const pack_path)
{
	return bust_assets_open_pack(bust_pack_open(pack_path));
}

struct bust_pack *bust_assets_pack(bust_assets *const a) { return a ? a->pack : NULL; }

static void archive_free(bust_archive *ar);

void bust_assets_close(bust_assets *const a)
{
	if (!a) {
		return;
	}
	for (int i = 0; i < a->archive_count; i++) {
		archive_free(a->archives[i]);
	}
	for (int i = 0; i < MAX_CACHED; i++) {
		if (a->cache[i].used) {
			blob_free(&a->cache[i].b);
		}
	}
	if (a->pack) {
		bust_pack_close(a->pack);
	}
	bust_free(a);
}

void bust_assets_drop_files(bust_assets *const a)
{
	for (int i = 0; a && i < MAX_CACHED; i++) {
		if (a->cache[i].used) {
			blob_free(&a->cache[i].b);
			a->cache[i].used = false;
		}
	}
}

u8 *bust_assets_read(bust_assets *const a, char const *rel_path, size_t *const size_out)
{
	if (!a || !rel_path) {
		return NULL;
	}
	char loc[300];
	rel_path = bust_lang_path(loc, sizeof loc, rel_path);
	blob b;
	if (a->root[0]) {
		char full[1024];
		snprintf(full, sizeof(full), "%s/%s", a->root, rel_path);
		if (blob_read_file(&b, full)) {
			if (size_out) {
				*size_out = b.size;
			}
			return b.data;
		}
	}
	if (a->pack) {
		return pack_file(a, rel_path, size_out);
	}
	return NULL;
}

void bust_assets_prefetch(bust_assets *a, char const *rel_path)
{
	if (!a || !rel_path) {
		return;
	}
	char loc[300];
	rel_path = bust_lang_path(loc, sizeof loc, rel_path);
	if (a->root[0]) {
		char full[1024];
		snprintf(full, sizeof(full), "%s/%s", a->root, rel_path);
		blob b;
		if (blob_read_file(&b, full)) {
			blob_free(&b); return;
		}
	}
	if (a->pack) {
		char name[300];
		snprintf(name, sizeof(name), "arc/%s/", rel_path);
		bust_pack_prefetch(a->pack, name);
		snprintf(name, sizeof(name), "file/%s", rel_path);
		bust_pack_prefetch(a->pack, name);
		snprintf(name, sizeof(name), "cds/%s", rel_path);
		bust_pack_prefetch(a->pack, name);
	}
}

u8 const *bust_assets_file(bust_assets *a, char const *rel_path, size_t *const size_out)
{
	if (!a || !rel_path) {
		return NULL;
	}
	char loc[300];
	rel_path = bust_lang_path(loc, sizeof loc, rel_path);
	for (int i = 0; i < MAX_CACHED; i++) {
		if (a->cache[i].used && strcmp(a->cache[i].path, rel_path) == 0) {
			if (size_out) {
				*size_out = a->cache[i].b.size;
			}
			return a->cache[i].b.data;
		}
	}
	blob b;
	bool got = false;
	if (a->root[0]) {   /* the unpacked tree first */
		char full[1024];
		snprintf(full, sizeof(full), "%s/%s", a->root, rel_path);
		got = blob_read_file(&b, full);
	}
	if (!got && a->pack) {
		size_t n = 0;
		u8 *d = pack_file(a, rel_path, &n);
		if (!d) {
			return NULL;
		}
		b.data = d;
		b.size = n;
		got = true;
	}
	if (!got) {
		return NULL;
	}
	cache_entry *const e = &a->cache[a->cache_next % MAX_CACHED];
	a->cache_next++;
	if (e->used) {
		blob_free(&e->b);
	}
	snprintf(e->path, sizeof(e->path), "%s", rel_path);
	e->b = b;
	e->used = true;
	if (size_out) {
		*size_out = b.size;
	}
	return b.data;
}

/* The disc's character trees: PLAYER1E holds the textures, PLAYER2 the
 * mesh and the animation, PLAYER3E and PLAYER4 the costume B variants. */
static char const *char_tree(int const tree)
{
	switch (tree) {
	case 1: return "PLAYER1E";
	case 2: return "PLAYER2";
	case 3: return "PLAYER3E";
	case 4: return "PLAYER4";
	default: return "PLAYER2";
	}
}

/* Dancer codes use a padded form on disc: HEAT->HEAT, GAS->GAS_A, PET->PET_A.
 * The file name is P_<CODE><V><N>.DFS where V is the costume letter and N the
 * tree number (1 = textures, 2 = mesh/anim). */
static void char_code_padded(char *const out, size_t n, char const *const code)
{
	size_t const len = strlen(code);
	if (len == 4) {
		snprintf(out, n, "%s", code); return;
	}
	/* 3-letter codes are stored with an underscore before the variant:
	 * P_GAS_A2, P_PET_A2. */
	snprintf(out, n, "%s_A", code);
}

char const *bust_assets_char_path(bust_assets const *const a, char const *const code, char const variant,
	int const which, int const player)
{
	(void)a;
	static char path[256];
	char padded[8];
	char_code_padded(padded, sizeof(padded), code);
	/* codes with an underscore already carry their own variant letter */
	if (strlen(code) == 4) {
		snprintf(path, sizeof(path), "%s/P_%s%c%d.DFS", char_tree(player), code,
			variant, which);
	} else {
		snprintf(path, sizeof(path), "%s/P_%s_%c%d.DFS", char_tree(player), code,
			variant, which);
	}
	return path;
}

char const *bust_assets_stage_path(bust_assets const *const a, char const *const code)
{
	(void)a;
	static char path[256];
	snprintf(path, sizeof(path), "STAGEE/ST_%s.DFS", code);
	return path;
}

/* ── archives ──────────────────────────────────────────────────────────────── */

/* How an entry of a disc archive is read. The packer uses this same test, so a
 * pack and a disc agree on every entry's kind. */
static bust_entry_kind classify(u8 const *data, u32 size)
{
	if (!data || size < 8) {
		return BUST_ENTRY_RAW;
	}
	if (le32(data) == 0x10) {
		tim_info ti;
		if (tim_parse(data, size, &ti)) {
			return BUST_ENTRY_TEXTURE;
		}
	}
	sedt_archive sa;
	if (sedt_open(&sa, data, size)) {
		sedt_close(&sa); return BUST_ENTRY_SOUNDS;
	}
	return BUST_ENTRY_RAW;
}

bust_entry_kind bust_entry_classify(u8 const *data, u32 size) { return classify(data, size); }

static void archive_free(bust_archive *ar)
{
	if (!ar) {
		return;
	}
	if (ar->on_disc) {
		dfs_close(&ar->dfs);
		blob_free(&ar->file);
	} else {
		if (ar->raw) {
			for (u32 i = 0; i < ar->count; i++) {
				bust_free(ar->raw[i]);
			}
		}
		bust_free(ar->raw);
		bust_free(ar->kind);
		bust_free(ar->size);
		bust_free(ar->tim_flags);
		bust_free(ar->tim_rect);
		bust_free(ar->tim_have);
	}
	bust_free(ar->logged);
	bust_free(ar);
}

/* The pack's index of an archive: a text file, one line per entry. */
static bool archive_from_pack(bust_archive *ar, bust_pack const *p)
{
	char name[300];
	snprintf(name, sizeof(name), "arc/%s/index", ar->path);
	char *const text = bust_pack_get_text(p, name, NULL);
	if (!text) {
		return false;
	}
	char *save = NULL;
	char const *line = bust_strtok(text, "\n", &save);
	if (!line || strcmp(line, "BUSTARC 1") != 0) {
		bust_free(text); return false;
	}
	u32 cap = 16;
	ar->kind = bust_calloc(cap, 1);
	ar->size = bust_calloc(cap, sizeof(u32));
	ar->tim_flags = bust_calloc(cap, sizeof(u32));
	ar->tim_rect = (u16 (*)[4])bust_calloc(cap, sizeof(*ar->tim_rect));
	ar->tim_have = bust_calloc(cap, 1);
	while ((line = bust_strtok(NULL, "\n", &save)) != NULL) {
		/* "<index> <kind> <raw size>[ <tim flags> <x> <y> <w> <h>]" (the TIM fields: textures) */
		unsigned idx, size, tf = 0, r[4] = { 0, 0, 0, 0 }; char kind[8];
		int const got = sscanf(line, "%u %7s %u %u %u %u %u %u", &idx, kind, &size, &tf, &r[0], &r[1], &r[2], &r[3]);
		if (got < 3 || idx != ar->count) {
			bust_free(text); return false;
		}
		if (ar->count == cap) {
			cap *= 2;
			ar->kind = bust_realloc(ar->kind, cap);
			ar->size = bust_realloc(ar->size, cap * sizeof(u32));
			ar->tim_flags = bust_realloc(ar->tim_flags, cap * sizeof(u32));
			ar->tim_rect = (u16 (*)[4])bust_realloc(ar->tim_rect, cap * sizeof(*ar->tim_rect));
			ar->tim_have = bust_realloc(ar->tim_have, cap);
		}
		ar->kind[ar->count] = !strcmp(kind, "tex") ? BUST_ENTRY_TEXTURE : !strcmp(kind, "snd") ? BUST_ENTRY_SOUNDS : BUST_ENTRY_RAW;
		ar->size[ar->count] = size;
		ar->tim_have[ar->count] = got == 8;
		ar->tim_flags[ar->count] = tf;
		for (int k = 0; k < 4; k++) {
			ar->tim_rect[ar->count][k] = (u16)r[k];
		}
		ar->count++;
	}
	bust_free(text);
	ar->raw = bust_calloc(ar->count ? ar->count : 1, sizeof(u8 *));
	return ar->raw != NULL;
}

void bust_assets_drop_archives(bust_assets *const a)
{
	if (!a) {
		return;
	}
	for (int i = 0; i < a->archive_count; i++) {
		archive_free(a->archives[i]);
	}
	a->archive_count = 0;
}

bool bust_archive_from_tree(bust_archive const *ar) { return ar && ar->on_disc; }

int bust_assets_mark(bust_assets const *const a) { return a ? a->archive_count : 0; }

void bust_assets_release_since(bust_assets *a, int const mark)
{
	if (!a || mark < 0) {
		return;
	}
	int n = mark;
	for (int i = mark; i < a->archive_count; i++) {
		if (a->archives[i]->keeps > 0) {
			a->archives[n++] = a->archives[i];   /* still kept: stays open and cached */
		} else {
			archive_free(a->archives[i]);
		}
	}
	if (n < a->archive_count) {
		a->archive_count = n;
	}
}

void bust_archive_keep(bust_archive *ar)
{
	if (ar) {
		ar->keeps++;
	}
}

void bust_archive_unkeep(bust_archive *ar)
{
	if (ar && ar->keeps > 0) {
		ar->keeps--;
	}
}

bust_archive *bust_assets_archive(bust_assets *a, char const *rel_path)
{
	if (!a || !rel_path) {
		return NULL;
	}
	char loc[300];
	rel_path = bust_lang_path(loc, sizeof loc, rel_path);
	for (int i = 0; i < a->archive_count; i++) {
		if (!strcmp(a->archives[i]->path, rel_path)) {
			return a->archives[i];
		}
	}
	if (a->archive_count == MAX_ARCHIVES) {
		bust_log("assets: more than %d archives open; %s not opened\n", MAX_ARCHIVES, rel_path); return NULL;
	}
	bust_archive *ar = bust_calloc(1, sizeof(*ar));
	if (!ar) {
		return NULL;
	}
	ar->owner = a;
	snprintf(ar->path, sizeof(ar->path), "%s", rel_path);
	bool ok = false;
	if (a->root[0]) {   /* the unpacked tree first, the pack when the file is not there */
		char full[1024];
		snprintf(full, sizeof(full), "%s/%s", a->root, rel_path);
		ar->on_disc = true;
		ok = blob_read_file(&ar->file, full);
		if (ok && ar->file.size > 8 && !memcmp(ar->file.data, "BPE_", 4)) {
			/* A .BPE wraps a DFS_ archive in a byte-pair stream (ENDING, M_LOGO, SELECT_*, ST_SEL). */
			size_t n = 0;
			u8 *dec = bpe_decode(ar->file.data, ar->file.size, &n);
			blob_free(&ar->file);
			ar->file.data = dec;
			ar->file.size = dec ? n : 0;
			ok = dec != NULL;
		}
		ok = ok && dfs_open(&ar->dfs, ar->file.data, ar->file.size);
		if (ok) {
			ar->count = ar->dfs.count;
		} else if (ar->file.data) {
			blob_free(&ar->file);
		}
		if (!ok) {
			ar->on_disc = false;
		}
	}
	if (!ok && a->pack) {
		memset(&ar->file, 0, sizeof(ar->file));
		ok = archive_from_pack(ar, a->pack);
	}
	if (!ok) {
		if (!ar->on_disc) {
			archive_free(ar);
		} else {
			bust_free(ar);
		}
		return NULL;
	}
	a->archives[a->archive_count++] = ar;
	return ar;
}

u32 bust_archive_count(bust_archive const *ar) { return ar ? ar->count : 0; }

bust_entry_kind bust_archive_kind(bust_archive const *ar, u32 index)
{
	if (!ar || index >= ar->count) {
		return BUST_ENTRY_RAW;
	}
	if (!ar->on_disc) {
		return (bust_entry_kind)ar->kind[index];
	}
	u32 sz = 0;
	u8 const *d = dfs_entry_data((dfs_archive *)&ar->dfs, index, &sz);
	return classify(d, sz);
}

/* BUST_PACK_LOG on a disc tree: an entry's name as a pack holds it, less its extension, appended to the log the first
 * time this archive hands the entry out, so a run on a tree counts as one on a pack does (tools/dev/pack_unused.py; the
 * pack's own log is pack.c's). A texture's placement alone (bust_archive_tim_place) is no fetch: a pack answers it from
 * its index. */
static void tree_fetched(bust_archive *const ar, u32 const index)
{
	char const *const log = getenv("BUST_PACK_LOG");
	if (!log || !*log) {
		return;
	}
	if (!ar->logged) {
		ar->logged = bust_calloc(ar->count ? ar->count : 1, 1);
	}
	if (!ar->logged || ar->logged[index]) {
		return;
	}
	ar->logged[index] = 1;
	FILE *const f = fopen(log, "a");
	if (f) {
		fprintf(f, "arc/%s/%03u\n", ar->path, index);
		fclose(f);
	}
}

u8 const *bust_archive_raw(bust_archive *ar, u32 index, size_t *const size)
{
	if (!ar || index >= ar->count) {
		return NULL;
	}
	if (ar->on_disc) {
		u32 sz = 0;
		u8 const *d = dfs_entry_data(&ar->dfs, index, &sz);
		if (size) {
			*size = sz;
		}
		tree_fetched(ar, index);
		return d;
	}
	if (ar->kind[index] != BUST_ENTRY_RAW) {
		return NULL;
	}
	if (!ar->raw[index]) {
		char name[300];
		snprintf(name, sizeof(name), "arc/%s/%03u.raw", ar->path, index);
		size_t n = 0;
		ar->raw[index] = bust_pack_get(ar->owner->pack, name, &n);
		if (!ar->raw[index] && ar->size[index] == 0) {
			ar->raw[index] = bust_alloc(1);
		}
	}
	if (size) {
		*size = ar->size[index];
	}
	return ar->raw[index];
}

bool bust_tim_place(u8 const *d, size_t n, u32 *const flags, u16 rect[4])
{
	if (!d || n < 8 || rd32(d) != 0x10) {
		return false;
	}
	u32 f = rd32(d + 4), o = 8;
	if (f & 8) {
		if (n < o + 4) {
			return false;
		}
		o += rd32(d + o);
	}
	if (n < (size_t)o + 12) {
		return false;
	}
	*flags = f;
	for (int k = 0; k < 4; k++) {
		rect[k] = rd16(d + o + 4 + 2 * k);
	}
	return true;
}

bool bust_archive_tim_place(bust_archive *ar, u32 index, u32 *const flags, u16 rect[4])
{
	if (!ar || index >= ar->count) {
		return false;
	}
	if (ar->on_disc) {
		u32 sz = 0;
		u8 const *d = dfs_entry_data(&ar->dfs, index, &sz);
		return bust_tim_place(d, sz, flags, rect);
	}
	if (ar->kind[index] == BUST_ENTRY_RAW) {
		size_t sz = 0;
		u8 const *d = bust_archive_raw(ar, index, &sz);
		return bust_tim_place(d, sz, flags, rect);
	}
	if (!ar->tim_have || !ar->tim_have[index]) {
		return false;
	}
	*flags = ar->tim_flags[index];
	for (int k = 0; k < 4; k++) {
		rect[k] = ar->tim_rect[index][k];
	}
	return true;
}

static bust_texture_hook g_texture_hook;

void bust_assets_set_texture_hook(bust_texture_hook const hook) { g_texture_hook = hook; }

static bool archive_texture(bust_archive *ar, u32 index, bust_texture *out);

bool bust_archive_texture(bust_archive *ar, u32 index, bust_texture *const out)
{
	if (!archive_texture(ar, index, out)) {
		return false;
	}
	bust_texture rep;
	if (g_texture_hook && g_texture_hook(ar->path, index, out, &rep)) {
		bust_texture_free(out);
		*out = rep;
	}
	return true;
}

static bool archive_texture(bust_archive *ar, u32 index, bust_texture *const out)
{
	memset(out, 0, sizeof(*out));
	if (!ar || index >= ar->count) {
		return false;
	}
	if (ar->on_disc) {
		u32 sz = 0;
		u8 const *d = dfs_entry_data(&ar->dfs, index, &sz);
		tree_fetched(ar, index);
		return d && bust_tim_decode(d, sz, out);
	}
	if (ar->kind[index] != BUST_ENTRY_TEXTURE) {
		return false;
	}
	char name[300];
	size_t mn = 0, pn = 0;
	/* the disc's own TIM (decoded as a tree's is); an older pack's PNGs otherwise */
	snprintf(name, sizeof(name), "arc/%s/%03u.tim", ar->path, index);
	if (bust_pack_find(ar->owner->pack, name) >= 0) {
		u8 *tim = bust_pack_get(ar->owner->pack, name, &mn);
		bool const ok = tim && bust_tim_decode(tim, mn, out);
		bust_free(tim);
		return ok;
	}
	snprintf(name, sizeof(name), "arc/%s/%03u.png", ar->path, index);
	u8 *m = bust_pack_get(ar->owner->pack, name, &mn);
	snprintf(name, sizeof(name), "arc/%s/%03u.pal.png", ar->path, index);
	u8 *pal = bust_pack_get(ar->owner->pack, name, &pn);   /* absent for a direct texture */
	bool ok = m && bust_texture_decode(m, mn, pal, pn, out);
	bust_free(m);
	bust_free(pal);
	return ok;
}

bool bust_archive_sounds(bust_archive *ar, u32 index, bust_sound_bank *const out)
{
	memset(out, 0, sizeof(*out));
	if (!ar || index >= ar->count) {
		return false;
	}
	if (ar->on_disc) {
		u32 sz = 0;
		u8 const *d = dfs_entry_data(&ar->dfs, index, &sz);
		tree_fetched(ar, index);
		return d && bust_sound_decode_sedt(out, d, sz);
	}
	if (ar->kind[index] != BUST_ENTRY_SOUNDS) {
		return false;
	}
	char name[300];
	snprintf(name, sizeof(name), "arc/%s/%03u.snd", ar->path, index);
	char *const text = bust_pack_get_text(ar->owner->pack, name, NULL);
	if (!text) {
		return false;
	}
	int count = 0;
	for (char const *c = text; *c; c++) {
		if (*c == '\n') {
			count++;
		}
	}
	out->sounds = bust_calloc((size_t)count ? (size_t)count : 1, sizeof(bust_sound));
	out->cues = bust_calloc((size_t)count ? (size_t)count : 1, sizeof(bust_sound_cue));
	char *save = NULL;
	char const *line = bust_strtok(text, "\n", &save);
	bool ok = out->sounds != NULL && out->cues != NULL;
	while (ok && line) {
		if (!strncmp(line, "cue ", 4)) {
			unsigned cue, rate; int sound, vol, bank, gain = BUST_SOUND_GAIN_FULL, pt = 64, pp = 64;
			int const got = sscanf(line + 4, "%x %d %u %d %d %d %d %d", &cue, &sound, &rate, &vol, &bank, &gain, &pt, &pp);
			if (got != 5 && got != 8) {
				ok = false; break;
			}   /* an older pack has no gain and pans: full, centred */
			bust_sound_cue *const q = &out->cues[out->cue_count++];
			q->cue = (u16)cue; q->sound = sound; q->rate = rate; q->volume = vol; q->bank = bank;
			q->gain = gain; q->pan_tone = (u8)pt; q->pan_prog = (u8)pp;
			line = bust_strtok(NULL, "\n", &save);
			continue;
		}
		unsigned rate; char clip[32]; int loop = -1;
		if (sscanf(line, "%31s %u %d", clip, &rate, &loop) < 2) {
			ok = false; break;
		}   /* the loop start is absent in older packs */
		bust_sound *s = &out->sounds[out->count];
		snprintf(s->name, sizeof(s->name), "%s", clip);
		s->rate = rate;
		s->loop_start = loop;
		/* the clip as the disc's SPU-ADPCM blocks, measured as the disc's are (audio.c) */
		snprintf(name, sizeof(name), "arc/%s/%03u.%d.vag", ar->path, index, out->count);
		size_t fn = 0;
		u8 *fd = bust_pack_get(ar->owner->pack, name, &fn);
		if (fd) {
			s32 vloop = -1;
			s->frames = vag_measure(fd, (u32)fn, &vloop);
			s->src = fd;
			s->src_size = (u32)fn;
			s->src_kind = BUST_SOUND_VAG;
			out->count++;
			line = bust_strtok(NULL, "\n", &save);
			continue;
		}
		/* else its FLAC (a pack made before the blocks were stored, a clip with no blocks) */
		snprintf(name, sizeof(name), "arc/%s/%03u.%d.flac", ar->path, index, out->count);
		fd = bust_pack_get(ar->owner->pack, name, &fn);
		bust_flac_audio fa;
		if (!fd || !bust_flac_decode(fd, fn, &fa) || fa.channels != 1) {
			bust_free(fd); ok = false; break;
		}
		/* the clip stays as its FLAC (decoded when played, audio.h bust_sound_samples) */
		s->frames = fa.frames;
		bust_free(fa.pcm);
		s->src = fd;
		s->src_size = (u32)fn;
		s->src_kind = BUST_SOUND_FLAC;
		out->count++;
		line = bust_strtok(NULL, "\n", &save);
	}
	bust_free(text);
	if (!ok) {
		bust_sound_bank_free(out); memset(out, 0, sizeof(*out));
	}
	return ok;
}
