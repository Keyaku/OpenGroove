/* disc_pack.c — the game's pack built from the player's own disc (.claude/docs/engine/DISTRIBUTION.md): what bustpack's pack
 * command runs, and a port's import in the app. */
#include "disc_pack.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>
#include <sys/stat.h>

#include "../extract/extract.h"
#include "../format/assets.h"
#include "../format/discimg.h"
#include "../format/music.h"
#include "../game/region.h"
#include "../pack/cdsector.h"
#include "../pack/crc32.h"
#include "../pack/deflate.h"
#include "../pack/flac.h"
#include "../pack/movie.h"
#include "../pack/pack.h"
#include "../pack/texture_png.h"
#include "../script/content.h"
#include "../util/pool.h"
#include "audio_export.h"
#include "paths.h"

/* every language's trees (the PAL disc: E F G I S; the engine maps the English names to the chosen language: format/lang.h) */
char const *const bust_disc_dfs_dirs[] = { "DFS1", "PLAYER1E", "PLAYER1F", "PLAYER1G", "PLAYER1I", "PLAYER1S", "PLAYER2",
	"PLAYER3E", "PLAYER3F", "PLAYER3G", "PLAYER3I", "PLAYER3S", "PLAYER4", "STAGEE", "STAGEF", "STAGEG", "STAGEI", "STAGES" };
/* STR: the movies' raw sectors, stored (the MDEC bitstream is the compression). XA: each song's raw sectors
 * (add_songs), deflated, played by the same decoder as the disc's; bit-exact by construction */
char const *const bust_disc_file_dirs[] = { "BIN1", "STR", "XA" };
/* the boot file: one of the editions' (src/game/region.h) */
char const *const bust_disc_root_files[] = { "SCES_013.13", "SCUS_942.63", "SLPS_012.32" };

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
int const bust_disc_dfs_dir_count = COUNT(bust_disc_dfs_dirs);
int const bust_disc_file_dir_count = COUNT(bust_disc_file_dirs);
int const bust_disc_root_file_count = COUNT(bust_disc_root_files);

static int cmp_str(void const *a, void const *const b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* The names in a directory with a suffix (or all regular names), sorted. */
char **bust_disc_list_dir(char const *path, char const *const suffix, int *const count)
{
	DIR *d = opendir(path);
	*count = 0;
	if (!d) {
		return NULL;
	}
	char **names = NULL;
	int n = 0, cap = 0;
	bool failed = false;
	struct dirent const *e;
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.') {
			continue;
		}
		size_t len = strlen(e->d_name);
		if (suffix && (len < strlen(suffix) || strcmp(e->d_name + len - strlen(suffix), suffix))) {
			continue;
		}
		if (n == cap) {
			int const grown = cap ? cap * 2 : 64;
			char **const more = realloc(names, (size_t)grown * sizeof(char *));
			if (!more) {
				failed = true; break;
			}
			names = more;
			cap = grown;
		}
		char *const c = malloc(len + 1);   /* strdup is POSIX, not C11 */
		if (!c) {
			failed = true; break;
		}
		memcpy(c, e->d_name, len + 1);
		names[n++] = c;
	}
	closedir(d);
	if (failed) {
		for (int i = 0; i < n; i++) {
			free(names[i]);
		}
		free(names);
		return NULL;
	}
	if (n) {
		qsort(names, (size_t)n, sizeof(char *), cmp_str);
	}
	*count = n;
	return names;
}

void bust_disc_free_names(char **const names, int n)
{
	for (int i = 0; i < n; i++) {
		free(names[i]);
	}
	free(names);
}

/* ── pack ──────────────────────────────────────────────────────────────────── */

typedef struct {
	bust_pack_writer *w;
	int archives, textures, sounds, clips, raws, files, songs;
	bool fail;
	bust_disc_progress progress;
	bool quick;                    /* BUST_DISC_PACK_QUICK */
	void *user;
	int total;
} pack_ctx;

static bool add(pack_ctx *const c, char const *const name, int const kind, u8 const *data, size_t n, bool const deflate)
{
	if (!bust_pack_writer_add(c->w, name, kind, data, n, deflate)) {
		bust_errorf("pack: cannot add %s\n", name);
		c->fail = true;
		return false;
	}
	return true;
}

static void song_cb(void *const user, char const *const name, s16 const *pcm, u32 frames, u32 rate)
{
	pack_ctx *const c = (pack_ctx *)user;
	size_t fl = 0;
	u8 *flac = bust_flac_encode(pcm, frames, 2, rate, &fl);
	if (!flac) {
		bust_errorf("pack: %s does not encode\n", name); c->fail = true; return;
	}
	char path[200];
	snprintf(path, sizeof(path), "audio/music/%s.flac", name);
	add(c, path, BUST_PACK_FLAC, flac, fl, false);
	bust_free(flac);
	c->songs++;
}

/* The steps' shares of a pack's time, in thousandths, for the small pack and the quick one (measured on a desktop; a
 * machine with other cores moves them a little). */
static int const step_share[2][BUST_DISC_STEP_COUNT] = { { 120, 210, 650, 20 }, { 280, 120, 570, 30 } };

/* The progress: `done` of `total` of a step. */
static void at_step(pack_ctx *const c, bust_disc_step const step, int const done, int total)
{
	if (!c->progress) {
		return;
	}
	int const *const share = step_share[c->quick ? 1 : 0];
	int v = 0;
	for (int i = 0; i < (int)step; i++) {
		v += share[i];
	}
	if (total > 0) {
		v += share[step] * (done > total ? total : done) / total;
	}
	c->progress(c->user, step, v, 1000);
}

/* An archive's entries for the pack, made apart from the writer so that several archives are made at once
 * (pack_archives): a job reads its own archive and counts into its own totals. */
typedef struct { char name[400]; int kind; u8 const *data; size_t n; bool deflate, owned; } arc_item;

typedef struct {
	char rel[300];
	bust_archive *ar;
	arc_item *items;
	int count, cap;
	int textures, sounds, clips, raws;
	bool fail;
} arc_job;

typedef enum { ITEM_BORROW, ITEM_TAKE, ITEM_COPY } item_mode;   /* the data: the archive's own, a bust_alloc buffer given, copied */

static void emit(arc_job *const j, char const *const name, int kind, u8 const *data, size_t n, bool const deflate, item_mode const mode)
{
	if (j->count == j->cap) {
		int const cap = j->cap ? j->cap * 2 : 32;
		arc_item *const it = bust_realloc(j->items, (size_t)cap * sizeof *it);
		if (!it) {
			j->fail = true;
			if (mode == ITEM_TAKE) {
				bust_free((void *)data);
			}
			return;
		}
		j->items = it;
		j->cap = cap;
	}
	arc_item *const it = &j->items[j->count];
	snprintf(it->name, sizeof it->name, "%s", name);
	it->kind = kind;
	it->n = n;
	it->deflate = deflate;
	it->owned = mode != ITEM_BORROW;
	it->data = data;
	if (mode == ITEM_COPY) {
		u8 *const copy = bust_alloc(n ? n : 1);
		if (!copy) {
			j->fail = true; return;
		}
		memcpy(copy, data, n);
		it->data = copy;
	}
	j->count++;
}

static void archive_job(void *const ctx, int const at)
{
	arc_job *const j = &((arc_job *)ctx)[at];
	bust_archive *ar = j->ar;
	char const *rel = j->rel;
	if (!ar) {
		return;
	}
	char name[400];
	size_t cap = 64 + (size_t)bust_archive_count(ar) * 32, len = 0;
	char *index = malloc(cap);
	len += (size_t)snprintf(index + len, cap - len, "BUSTARC 1\n");
	for (u32 i = 0; i < bust_archive_count(ar); i++) {
		bust_entry_kind kind = bust_archive_kind(ar, i);
		size_t rawsize = 0;
		if (kind == BUST_ENTRY_RAW) {
			u8 const *d = bust_archive_raw(ar, i, &rawsize);
			snprintf(name, sizeof(name), "arc/%s/%03u.raw", rel, i);
			if (d || rawsize == 0) {
				emit(j, name, BUST_PACK_DATA, d ? d : (u8 const *)"", rawsize, true, ITEM_BORROW);
			}
			j->raws++;
		} else if (kind == BUST_ENTRY_TEXTURE) {
			/* the disc's own TIM, deflated: the reader decodes it as it does a tree's (a texture read from a pack, an
			 * older pack's PNGs or a mod's, goes in as PNGs: there is no TIM to keep) */
			size_t tn = 0;
			u8 const *tim = bust_archive_from_tree(ar) ? bust_archive_raw(ar, i, &tn) : NULL;
			bust_texture t;
			bust_texture_pngs p;
			if (tim && tn) {
				snprintf(name, sizeof(name), "arc/%s/%03u.tim", rel, i);
				emit(j, name, BUST_PACK_DATA, tim, tn, true, ITEM_BORROW);
			} else if (!bust_archive_texture(ar, i, &t) || !bust_texture_encode(&t, &p)) {
				bust_errorf("pack: texture %s entry %u does not convert\n", rel, i);
				j->fail = true;
				continue;
			} else {
				snprintf(name, sizeof(name), "arc/%s/%03u.png", rel, i);
				emit(j, name, BUST_PACK_PNG, p.main_png, p.main_len, false, ITEM_TAKE);
				if (p.pal_png) {
					snprintf(name, sizeof(name), "arc/%s/%03u.pal.png", rel, i);
					emit(j, name, BUST_PACK_PNG, p.pal_png, p.pal_len, false, ITEM_TAKE);
				}
				bust_texture_free(&t);
			}
			j->textures++;
		} else {
			bust_sound_bank bank;
			if (!bust_archive_sounds(ar, i, &bank)) {
				bust_errorf("pack: sounds %s entry %u\n", rel, i); j->fail = true; continue;
			}
			size_t tcap = 64 + (size_t)bank.count * 64, tlen = 0;
			char *txt = malloc(tcap);
			txt[0] = 0;
			for (int k = 0; k < bank.count; k++) {
				if (bank.sounds[k].src && bank.sounds[k].src_kind == BUST_SOUND_VAG) {
					/* the disc's own SPU-ADPCM blocks: 16 bytes for 28 samples, a third of the samples' FLAC */
					snprintf(name, sizeof(name), "arc/%s/%03u.%d.vag", rel, i, k);
					emit(j, name, BUST_PACK_DATA, bank.sounds[k].src, bank.sounds[k].src_size, true, ITEM_COPY);
				} else {
					size_t fl = 0;
					s16 *own;
					s16 const *smp = bust_sound_samples(&bank.sounds[k], &own);
					u8 const *flac = smp ? bust_flac_encode(smp, bank.sounds[k].frames, 1, bank.sounds[k].rate, &fl) : NULL;
					bust_free(own);
					if (!flac) {
						bust_errorf("pack: clip %d of %s entry %u does not encode\n", k, rel, i); j->fail = true; continue;
					}
					snprintf(name, sizeof(name), "arc/%s/%03u.%d.flac", rel, i, k);
					emit(j, name, BUST_PACK_FLAC, flac, fl, false, ITEM_TAKE);
				}
				tlen += (size_t)snprintf(txt + tlen, tcap - tlen, "%s %u %d\n", bank.sounds[k].name, bank.sounds[k].rate, bank.sounds[k].loop_start);
				j->clips++;
			}
			/* The cue table follows the clips: "cue <id hex> <clip> <rate> <volume> <bank> <gain> <tone pan> <program pan>"
			 * (format/audio.h bust_sound_cue). */
			tcap += (size_t)bank.cue_count * 72;
			txt = realloc(txt, tcap);
			for (int k = 0; k < bank.cue_count; k++) {
				tlen += (size_t)snprintf(txt + tlen, tcap - tlen, "cue %x %d %u %d %d %d %d %d\n", bank.cues[k].cue,
					bank.cues[k].sound, bank.cues[k].rate, bank.cues[k].volume, bank.cues[k].bank, bank.cues[k].gain,
					bank.cues[k].pan_tone, bank.cues[k].pan_prog);
			}
			snprintf(name, sizeof(name), "arc/%s/%03u.snd", rel, i);
			emit(j, name, BUST_PACK_DATA, (u8 const *)txt, tlen, true, ITEM_COPY);
			free(txt);
			bust_sound_bank_free(&bank);
			j->sounds++;
		}
		if (len + 80 > cap) {
			cap *= 2; index = realloc(index, cap);
		}
		u32 tf = 0;
		u16 tr[4];
		/* a texture's TIM flags and VRAM rectangle, which the PNGs do not hold (the stage's UV origins and the panorama
		 * read them) */
		if (kind == BUST_ENTRY_TEXTURE && bust_archive_tim_place(ar, i, &tf, tr)) {
			len += (size_t)snprintf(index + len, cap - len, "%u tex %zu %u %u %u %u %u\n", i, rawsize, tf, tr[0], tr[1],
				tr[2], tr[3]);
		} else {
			len += (size_t)snprintf(index + len, cap - len, "%u %s %zu\n", i,
				kind == BUST_ENTRY_TEXTURE ? "tex" : kind == BUST_ENTRY_SOUNDS ? "snd" : "raw", rawsize);
		}
	}
	snprintf(name, sizeof(name), "arc/%s/index", rel);
	emit(j, name, BUST_PACK_DATA, (u8 const *)index, len, true, ITEM_COPY);
	free(index);
}

/* The archives `rel[0..n)` into the pack, in that order. The textures' PNGs and the clips are the work, so the archives
 * are made ARC_BATCH at a time on the machine's processors (each job its own archive, read from the tree beforehand),
 * and a batch's entries are then given to the writer in order: the pack is the one a single thread makes. Archives
 * that come from a pack are made one after another (a pack's reads are not shared out). */
enum { ARC_BATCH = 32 };

static void pack_archives(pack_ctx *c, bust_assets *a, char (*rel)[300], int n)
{
	bust_pool *const pool = bust_pool_create(0);
	arc_job *const jobs = bust_calloc(ARC_BATCH, sizeof *jobs);
	if (!jobs) {
		c->fail = true;
		if (pool) {
			bust_pool_destroy(pool);
		}
		return;
	}
	for (int first = 0; first < n; first += ARC_BATCH) {
		int const count = n - first < ARC_BATCH ? n - first : ARC_BATCH;
		bool tree = true;
		memset(jobs, 0, (size_t)ARC_BATCH * sizeof *jobs);
		for (int i = 0; i < count; i++) {
			snprintf(jobs[i].rel, sizeof jobs[i].rel, "%s", rel[first + i]);
			jobs[i].ar = bust_assets_archive(a, jobs[i].rel);
			if (!jobs[i].ar) {
				bust_errorf("pack: cannot pack %s\n", jobs[i].rel); c->fail = true;
			} else if (!bust_archive_from_tree(jobs[i].ar)) {
				tree = false;
			}
		}
		if (pool && tree) {
			bust_pool_run(pool, archive_job, jobs, count);
		} else {
			for (int i = 0; i < count; i++) {
				archive_job(jobs, i);
			}
		}
		for (int i = 0; i < count; i++) {
			arc_job *const j = &jobs[i];
			for (int k = 0; k < j->count; k++) {
				add(c, j->items[k].name, j->items[k].kind, j->items[k].data, j->items[k].n, j->items[k].deflate);
				if (j->items[k].owned) {
					bust_free((void *)j->items[k].data);
				}
			}
			bust_free(j->items);
			c->textures += j->textures; c->sounds += j->sounds; c->clips += j->clips; c->raws += j->raws;
			if (j->fail) {
				c->fail = true;
			}
			if (j->ar) {
				c->archives++;
			}
		}
		at_step(c, BUST_DISC_STEP_ARCHIVES, first + count, n);
		bust_assets_drop_archives(a);   /* the cache holds 192: the five languages' trees are more */
	}
	bust_free(jobs);
	if (pool) {
		bust_pool_destroy(pool);
	}
}

/* The songs' sectors from the disc tree's XA files, each song one stored entry of chunks (BUST_MUSIC_PACK_CHUNKS,
 * bust_music_song_entry), so the player reads a chunk at a time. */
static void add_songs(pack_ctx *c, char const *const disc)
{
	bust_music *m = bust_music_create(disc);
	int const songs = bust_edition_get()->xa_songs;   /* the edition's (bust_assets_open detected it): 40, the Japanese 32 */
	for (int song = 0; m && song < songs; song++) {
		at_step(c, BUST_DISC_STEP_SONGS, song, songs);
		u8 *d = NULL;
		u32 n = 0;
		bool raw = false;
		if (!bust_music_song_sectors(m, song, &d, &n, &raw)) {
			bust_errorf("pack: song %d has no sectors\n", song); c->fail = true; continue;
		}
		size_t total = 0;
		u8 *e = bust_music_song_entry(d, n, raw, !c->quick, &total);
		if (e) {
			char name[64];
			snprintf(name, sizeof name, BUST_MUSIC_PACK_CHUNKS, song);
			add(c, name, BUST_PACK_DATA, e, total, false);   /* stored: read in parts */
			c->files++;
		} else {
			bust_errorf("pack: song %d does not pack\n", song); c->fail = true;
		}
		bust_free(e);
		bust_free(d);
	}
	bust_music_destroy(m);
}

/* Adds every file under dir/rel as content/rel (deflated) and removes it, then the directories. */
/* STR: a movie's raw sectors without their sync, address and sums, in chunks of a second for a player that reads it as
 * it plays (pack/movie.h's chunked entry, stored: each chunk's sectors are deflated in it), its frames through their
 * coder unless the pack is made quickly. The coder is the work, so the movies are packed MOVIE_BATCH at a time on the
 * machine's processors (a batch's sectors are in memory together: 54 MB at most). A file that is not whole sectors is
 * stored as it is. */
enum { MOVIE_BATCH = 6 };

typedef struct { u8 *raw[MOVIE_BATCH], *out[MOVIE_BATCH]; size_t n[MOVIE_BATCH], out_n[MOVIE_BATCH]; bool quick; } movie_batch;

static void movie_job(void *const ctx, int i)
{
	movie_batch *const b = (movie_batch *)ctx;
	if (!b->raw[i] || !b->n[i] || b->n[i] % BUST_CD_SECTOR) {
		return;
	}
	u32 const sectors = (u32)(b->n[i] / BUST_CD_SECTOR);
	b->out[i] = bust_movie_pack_chunks(b->raw[i], sectors, BUST_MOVIE_CHUNK, !b->quick, &b->out_n[i]);
}

static void add_movies(pack_ctx *c, bust_assets *a, char **names, int n)
{
	bust_pool *const pool = bust_pool_create(0);
	for (int first = 0; first < n; first += MOVIE_BATCH) {
		int const count = n - first < MOVIE_BATCH ? n - first : MOVIE_BATCH;
		movie_batch b;
		memset(&b, 0, sizeof b);
		b.quick = c->quick;
		at_step(c, BUST_DISC_STEP_MOVIES, first, n);
		char rel[MOVIE_BATCH][300];
		for (int i = 0; i < count; i++) {
			snprintf(rel[i], sizeof(rel[i]), "STR/%s", names[first + i]);
			b.raw[i] = bust_assets_read(a, rel[i], &b.n[i]);
		}
		if (pool) {
			bust_pool_run(pool, movie_job, &b, count);
		} else {
			for (int i = 0; i < count; i++) {
				movie_job(&b, i);
			}
		}
		for (int i = 0; i < count; i++) {
			char pname[320];
			if (!b.raw[i]) {
				continue;
			}
			if (b.out[i]) {
				snprintf(pname, sizeof(pname), "cds/%.299s", rel[i]);
				add(c, pname, BUST_PACK_DATA, b.out[i], b.out_n[i], false);   /* stored: read in parts */
				c->files++;
			} else if (b.n[i] && b.n[i] % BUST_CD_SECTOR == 0) {
				c->fail = true;   /* no memory */
			} else {
				snprintf(pname, sizeof(pname), "file/%.299s", rel[i]);
				add(c, pname, BUST_PACK_DATA, b.raw[i], b.n[i], false);
				c->files++;
			}
			bust_free(b.out[i]);
			bust_free(b.raw[i]);
		}
	}
	if (pool) {
		bust_pool_destroy(pool);
	}
}

static void add_content_dir(pack_ctx *c, char const *const dir, char const *rel, int *const count)
{
	char path[1200];
	snprintf(path, sizeof path, "%s%s%s", dir, rel[0] ? "/" : "", rel);
	int n = 0;
	char **names = bust_disc_list_dir(path, NULL, &n);   /* sorted: the pack's bytes do not follow the file system's order */
	for (int i = 0; i < n; i++) {
		char sub[600], full[1300];
		snprintf(sub, sizeof sub, "%s%s%s", rel, rel[0] ? "/" : "", names[i]);
		snprintf(full, sizeof full, "%s/%s", dir, sub);
		struct stat st;
		if (stat(full, &st) != 0) {
			continue;
		}
		if (S_ISDIR(st.st_mode)) {
			add_content_dir(c, dir, sub, count); remove(full); continue;
		}
		blob b;
		if (!blob_read_file(&b, full)) {
			continue;
		}
		char name[700];
		snprintf(name, sizeof name, "content/%s", sub);
		add(c, name, BUST_PACK_DATA, b.data, b.size, true);
		blob_free(&b);
		remove(full);
		(*count)++;
	}
	bust_disc_free_names(names, n);
}

int bust_disc_pack(char const *const disc, char const *const out, unsigned const flags, bust_disc_progress const progress, void *const user)
{
	bool const flac_music = (flags & BUST_DISC_PACK_FLAC) != 0;
	bust_assets *a = bust_assets_open(disc);
	if (!a) {
		bust_errorf("pack: cannot open %s\n", disc); return 1;
	}
	bust_pack_writer *const w = bust_pack_writer_create(out);
	if (!w) {
		bust_errorf("pack: cannot write %s\n", out); return 1;
	}
	pack_ctx c;
	memset(&c, 0, sizeof(c));
	c.w = w;
	c.progress = progress;
	c.user = user;
	c.quick = (flags & BUST_DISC_PACK_QUICK) != 0;
	{   /* the archives: every .DFS and .BPE (a .BPE wraps a DFS) of the archive directories, in that order */
		char (*rel)[300] = NULL;
		int total = 0, cap = 0;
		for (int d = 0; d < COUNT(bust_disc_dfs_dirs); d++) {
			char path[600];
			snprintf(path, sizeof(path), "%s/%s", disc, bust_disc_dfs_dirs[d]);
			static char const *const exts[2] = { ".DFS", ".BPE" };
			for (int x = 0; x < 2; x++) {
				int n;
				char **const names = bust_disc_list_dir(path, exts[x], &n);
				for (int i = 0; i < n; i++) {
					if (total == cap) {
						cap = cap ? cap * 2 : 512;
						char (*grown)[300] = (char (*)[300])bust_realloc(rel, (size_t)cap * sizeof *rel);
						if (!grown) {
							c.fail = true; break;
						}
						rel = grown;
					}
					snprintf(rel[total++], sizeof *rel, "%s/%.200s", bust_disc_dfs_dirs[d], names[i]);
				}
				bust_disc_free_names(names, n);
			}
		}
		c.total = total;
		pack_archives(&c, a, rel, total);
		bust_free(rel);
	}
	for (int d = 0; d < COUNT(bust_disc_file_dirs); d++) {
		char path[600];
		snprintf(path, sizeof(path), "%s/%s", disc, bust_disc_file_dirs[d]);
		int n;
		char **const names = bust_disc_list_dir(path, NULL, &n);
		/* XA: each song's own sectors (BUST_MUSIC_PACK_ENTRY), not the whole files: the player keeps only those, and a
		 * whole file (43-58 MB) inflated at a song's start would be the engine's largest allocation */
		if (!strcmp(bust_disc_file_dirs[d], "XA")) {
			if (n) {
				add_songs(&c, disc);
			}
			bust_disc_free_names(names, n); continue;
		}
		if (!strcmp(bust_disc_file_dirs[d], "STR")) {
			add_movies(&c, a, names, n); bust_disc_free_names(names, n); continue;
		}
		for (int i = 0; i < n; i++) {
			char rel[300], pname[320];
			snprintf(rel, sizeof(rel), "%s/%s", bust_disc_file_dirs[d], names[i]);
			size_t sz = 0;
			u8 const *data = bust_assets_file(a, rel, &sz);
			if (!data) {
				continue;
			}
			snprintf(pname, sizeof(pname), "file/%s", rel);
			add(&c, pname, BUST_PACK_DATA, data, sz, true);
			c.files++;
		}
		bust_disc_free_names(names, n);
	}
	int root_found = 0;
	for (int f = 0; f < COUNT(bust_disc_root_files); f++) {
		size_t sz = 0;
		u8 const *data = bust_assets_file(a, bust_disc_root_files[f], &sz);
		if (!data) {
			continue;
		}
		root_found++;
		char pname[200];
		snprintf(pname, sizeof(pname), "file/%s", bust_disc_root_files[f]);
		add(&c, pname, BUST_PACK_DATA, data, sz, true);
		c.files++;
	}
	if (!root_found) {
		bust_errorf("pack: no boot file (SCES_013.13, SCUS_942.63 or SLPS_012.32)\n");
	}
	if (flac_music) {
		int const tracks = bust_audio_for_each_xa_track(disc, song_cb, &c);
		if (tracks < 0) {
			bust_errorf("pack: no RAW XA files in %s/XA: no FLAC songs\n", disc);
		}
	}
	/* the content scripts, generated from the disc now so that the engine never needs the disc (CONTENT.md) */
	at_step(&c, BUST_DISC_STEP_CONTENT, 0, 2);
	char cdir[1100];
	snprintf(cdir, sizeof cdir, "%s.content", out);
	int ncontent = 0;
	if (bust_content_extract(a, cdir)) {
		add_content_dir(&c, cdir, "", &ncontent);
	} else {
		bust_errorf("pack: the content scripts do not extract\n"); c.fail = true;
	}
	remove(cdir);
	bust_infof("pack: packed %d content scripts\n", ncontent);
	at_step(&c, BUST_DISC_STEP_CONTENT, 1, 2);
	bool const ok = bust_pack_writer_finish(w);
	bust_assets_close(a);
	at_step(&c, BUST_DISC_STEP_CONTENT, 2, 2);
	bust_infof("pack: packed %d archives (%d textures, %d sound banks of %d clips, %d raw entries), %d files, %d songs\n",
		c.archives, c.textures, c.sounds, c.clips, c.raws, c.files, c.songs);
	return (ok && !c.fail) ? 0 : 1;
}

/* ── disc images ───────────────────────────────────────────────────────────── */

/* The files an image's extraction wrote, so the temporary tree can be removed exactly. */
struct bust_disc_tree {
	char root[1024];
	char **rel;
	int count, cap;
};
typedef bust_disc_tree tree_list;

static void tree_add(void *const user, char const *const rel)
{
	tree_list *const t = (tree_list *)user;
	if (t->count == t->cap) {
		int const cap = t->cap ? t->cap * 2 : 256;
		char **const n = realloc(t->rel, (size_t)cap * sizeof(char *));
		if (!n) {
			return;
		}
		t->rel = n;
		t->cap = cap;
	}
	size_t const len = strlen(rel) + 1;
	char *const c = malloc(len);
	if (!c) {
		return;
	}
	memcpy(c, rel, len);
	t->rel[t->count++] = c;
}

int bust_disc_identify(bust_discimg *const d)
{
	char cnf[2048];
	u32 const n = bust_discimg_read_root_file(d, "SYSTEM.CNF", (u8 *)cnf, sizeof cnf);
	bust_region const r = bust_region_from_system_cnf(cnf, n);
	if (r == BUST_REGION_COUNT || !bust_discimg_has_root_file(d, bust_region_exe_name(r))) {
		return -1;
	}
	return (int)r;
}

bool bust_disc_extract(char const *const image, char const *const out, bust_disc_tree *const t)
{
	char err[512];
	bust_discimg *const d = bust_discimg_open(image, err, sizeof err);
	if (!d) {
		bust_errorf("pack: %s\n", err); return false;
	}
	if (bust_disc_identify(d) < 0) {
		bust_errorf("pack: %s is not the game's disc: its SYSTEM.CNF boots no edition's executable (%s, %s or %s) that the disc holds\n",
			image, bust_region_exe_name(BUST_REGION_PAL), bust_region_exe_name(BUST_REGION_NTSC_U), bust_region_exe_name(BUST_REGION_JA));
		bust_discimg_close(d);
		return false;
	}
	if (!bust_discimg_is_raw(d)) {
		bust_warnf("pack: %s is a cooked (2048-byte) image: the music and the movies' audio need the .bin / .cue\n", image);
	}
	bust_discimg_stats st;
	bool const ok = bust_discimg_extract(d, out, stderr, t ? &tree_add : NULL, t, &st);
	bust_discimg_close(d);
	bust_infof("pack: extracted %d files (%llu bytes) from %s into %s; left out: %d other-locale entries, %d Form 2 files\n",
		st.files, (unsigned long long)st.bytes, image, out, st.skipped_locale, st.skipped_xa);
	return ok;
}

/* Removes the files an extraction wrote, then their directories, deepest first; nothing else is touched. */
static void remove_tree(tree_list *const t)
{
	char path[1600];
	for (int i = 0; i < t->count; i++) {
		snprintf(path, sizeof path, "%s/%s", t->root, t->rel[i]);
		remove(path);
	}
	for (int pass = 0; pass < 8; pass++) {
		for (int i = 0; i < t->count; i++) {
			snprintf(path, sizeof path, "%s/%s", t->root, t->rel[i]);
			for (int up = 0; up <= pass; up++) {
				char *const slash = strrchr(path, '/');
				if (!slash) {
					break;
				}
				*slash = 0;
			}
			if (strlen(path) > strlen(t->root)) {
				remove(path);
			}
		}
	}
	remove(t->root);
	for (int i = 0; i < t->count; i++) {
		free(t->rel[i]);
	}
	free(t->rel);
	t->rel = NULL;
	t->count = t->cap = 0;
}

char const *bust_disc_resolve(char const *const disc, char const *const out, bust_disc_tree **const tp)
{
	*tp = NULL;
	struct stat st;
	if (stat(disc, &st) == 0 && S_ISDIR(st.st_mode)) {
		return disc;
	}
	tree_list *const t = calloc(1, sizeof *t);
	if (!t) {
		return NULL;
	}
	snprintf(t->root, sizeof t->root, "%s.tree", out);
	if (stat(t->root, &st) == 0) {
		bust_errorf("pack: %s exists: remove it or extract the image yourself\n", t->root);
		free(t);
		return NULL;
	}
	if (!bust_disc_extract(disc, t->root, t)) {
		remove_tree(t); free(t); return NULL;
	}
	*tp = t;
	return t->root;
}

void bust_disc_tree_remove(bust_disc_tree *const t)
{
	if (!t) {
		return;
	}
	if (t->root[0] && t->count) {
		remove_tree(t);
	}
	free(t);
}
