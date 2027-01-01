/* pack.c — see pack.h. */
/* 64-bit file offsets: fseeko/ftello need these before any system header. Not on 32-bit Android before 7.0 (API 24),
 * whose C library has no 64-bit fseeko, nor on the PSP, whose off_t is 32 bits: a pack there is read with 32-bit offsets
 * (up to 2 GB; the game's is ~200 MB). */
#if defined(__PSP__) || defined(__ANDROID__) && !defined(__LP64__) && defined(__ANDROID_API__) && __ANDROID_API__ < 24
#define BUST_PACK_OFF32 1
#endif
#ifndef _WIN32
#if !defined(_FILE_OFFSET_BITS) && !defined(BUST_PACK_OFF32)
#define _FILE_OFFSET_BITS 64
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif
#include "pack.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../util/pool.h"
#include "crc32.h"
#include "deflate.h"
#include "inflate.h"
#if defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <unistd.h>
#endif
#include "../util/slow_io.h"

enum {
	HEADER_SIZE = 32,
	FLAG_TABLE_DEFLATED = 1,   /* the header's flags: the table of contents is stored deflated */
	TABLE_MAX = 64 << 20,      /* a table larger than this is not a pack's */
};
#define MAGIC "BUSTPAK1"

/* An entry's place and sizes as held: a pack has 8,000 entries, and a machine whose files stop at 2 GB (BUST_PACK_OFF32) is
 * one that counts its memory. */
#ifdef BUST_PACK_OFF32
typedef u32 pack_len;
#else
typedef u64 pack_len;
#endif

typedef struct {
	char *name;
	pack_len offset, packed, raw;
	u32 crc;
	u8 kind, codec;
} entry;

/* A 64-bit seek/tell: `long` is 32 bits on Windows. */
static int seek64(FILE *const f, u64 const off, int const whence)
{
#ifdef _WIN32
	return _fseeki64(f, (__int64)off, whence);
#elif defined(BUST_PACK_OFF32)
	if (off > 0x7fffffffu) {
		return -1;
	}
	return fseeko(f, (off_t)off, whence);
#else
	return fseeko(f, (off_t)off, whence);
#endif
}

static s64 tell64(FILE *const f)
{
#ifdef _WIN32
	return (s64)_ftelli64(f);
#else
	return (s64)ftello(f);
#endif
}

/* ── the reader ────────────────────────────────────────────────────────────── */

enum { PREFETCH_MAX = 4096 };

struct bust_pack {
	bust_io io;
	entry *e;
	char *names;   /* the entries' names, one after the other in one block */
	u32 count;
	u32 toc_crc;   /* the header's: the table's checksum */
	/* the entries read ahead (bust_pack_prefetch), each handed out once by bust_pack_get; under `pre_lock` */
	atomic_flag pre_lock;
	struct { int index; u8 *data; size_t size; } pre[PREFETCH_MAX];
	int pre_count;
	/* BUST_PACK_LOG: the entries fetched so far and the file their names go to; under `log_lock` */
	u8 *used;
	char const *log;
	atomic_flag log_lock;
};

/* BUST_PACK_LOG=FILE: each entry's name appended to FILE the first time it is fetched (bust_pack_get, a stream's
 * bust_pack_stored_range), for finding the entries nothing reads (tools/dev/pack_unused.py). */
static void fetched(bust_pack const *const p, int const i)
{
	bust_pack *const mp = (bust_pack *)p;
	if (!mp->used) {
		return;
	}
	bust_flag_lock(&mp->log_lock);
	if (!mp->used[i]) {
		mp->used[i] = 1;
		FILE *const f = fopen(mp->log, "a");
		if (f) {
			fprintf(f, "%s\n", mp->e[i].name);
			fclose(f);
		}
	}
	atomic_flag_clear(&mp->log_lock);
}

static u64 rd64(u8 const *const p) { return (u64)rd32(p) | ((u64)rd32(p + 4) << 32); }
static void wr64(u8 *const p, u64 const v) { wr32(p, (u32)v); wr32(p + 4, (u32)(v >> 32)); }

/* The default source: a stdio file. Reads come from two threads (the main one and the round loader's): POSIX reads at an
 * offset (pread, no shared position); elsewhere the seek and the read are one step under a lock. */
typedef struct { FILE *f; char path[512]; atomic_flag lock; } file_io;

static size_t file_read_at(void *const user, u64 const offset, void *const buf, size_t const n)
{
	file_io *const fi = (file_io *)user;
	size_t got = 0;
#if defined(__unix__) || defined(__APPLE__)
	while (got < n) {
		ssize_t const r = pread(fileno(fi->f), (u8 *)buf + got, n - got, (off_t)(offset + got));
		if (r <= 0) {
			break;
		}
		got += (size_t)r;
	}
#else
	bust_flag_lock(&fi->lock);
	if (seek64(fi->f, offset, SEEK_SET) == 0) {
		got = fread(buf, 1, n, fi->f);
	}
	atomic_flag_clear(&fi->lock);
#endif
	bust_slow_io(fi->path, offset, got);   /* BUST_SLOW_IO: the simulated slow drive */
	return got;
}

static void file_close(void *const user)
{
	file_io *const fi = (file_io *)user;
	if (fi->f) {
		fclose(fi->f);
	}
	bust_free(fi);
}

/* A descriptor's own name ("/proc/self/fd/N") is read through a copy of the descriptor: opening the name opens the file
 * behind it anew, which the system refuses for a file handed over by its document picker. */
static FILE *open_for_reading(char const *const path)
{
#if defined(__unix__) || defined(__APPLE__)
	int fd = -1;
	char tail = 0;
	if (sscanf(path, "/proc/self/fd/%d%c", &fd, &tail) == 1 && fd >= 0) {
		int const copy = dup(fd);
		FILE *const f = copy < 0 ? NULL : fdopen(copy, "rb");
		if (!f && copy >= 0) {
			close(copy);
		}
		return f;
	}
#endif
	return fopen(path, "rb");
}

bust_pack *bust_pack_open(char const *const path)
{
	FILE *const f = open_for_reading(path);
	if (!f) {
		return NULL;
	}
	s64 size = -1;
	if (seek64(f, 0, SEEK_END) == 0) {
		size = tell64(f);
	}
	if (seek64(f, 0, SEEK_SET) != 0) {
		size = -1;
	}
	file_io *const fi = bust_calloc(1, sizeof(*fi));
	if (!fi || size < 0) {
		if (f) {
			fclose(f);
		}
		bust_free(fi); return NULL;
	}
	fi->f = f;
	snprintf(fi->path, sizeof fi->path, "%s", path);
	atomic_flag_clear(&fi->lock);
	bust_io const io = { fi, file_read_at, file_close, (u64)size };
	return bust_pack_open_io(&io);
}

/* The entries from the table's bytes; false on a damaged table (what it read stays in `p` for bust_pack_close). */
static bool pack_toc_read(bust_pack *const p, u8 const *const toc, size_t const toc_size)
{
	/* The entry count is at the start of the table. */
	if (toc_size < 4) {
		return false;
	}
	/* an entry is its name and 34 bytes: the names with their ends fit in the table's length less 33 an entry */
	u32 const count = rd32(toc);
	if ((u64)count * 34 > toc_size - 4) {
		return false;
	}
	p->e = bust_calloc(count ? count : 1, sizeof(entry));
	p->names = bust_alloc(toc_size - (size_t)count * 33);
	if (!p->e || !p->names) {
		return false;
	}
	p->count = count;
	char *name = p->names;
	size_t pos = 4;
	for (u32 i = 0; i < p->count; i++) {
		if (pos + 2 > toc_size) {
			return false;
		}
		u32 const nl = rd16(toc + pos);
		pos += 2;
		if (pos + nl + 4 + 24 + 4 > toc_size) {
			return false;
		}
		p->e[i].name = name;
		memcpy(name, toc + pos, nl);
		name[nl] = 0;
		name += nl + 1;
		pos += nl;
		p->e[i].kind = toc[pos]; p->e[i].codec = toc[pos + 1];
		pos += 4;
		u64 const place[3] = { rd64(toc + pos), rd64(toc + pos + 8), rd64(toc + pos + 16) };
		p->e[i].offset = (pack_len)place[0]; p->e[i].packed = (pack_len)place[1]; p->e[i].raw = (pack_len)place[2];
		if (p->e[i].offset != place[0] || p->e[i].packed != place[1] || p->e[i].raw != place[2]) {
			return false;   /* past what this machine reads */
		}
		pos += 24;
		p->e[i].crc = rd32(toc + pos);
		pos += 4;
	}
	return true;
}

bust_pack *bust_pack_open_io(bust_io const *const io)
{
	if (!io || !io->read_at) {
		return NULL;
	}
	bust_pack *const p = bust_calloc(1, sizeof(*p));
	if (p) {
		atomic_flag_clear(&p->pre_lock);
	}
	if (!p) {
		if (io->close) {
			io->close(io->user);
		}
		return NULL;
	}
	p->io = *io;
	u8 h[HEADER_SIZE];
	if (io->read_at(io->user, 0, h, HEADER_SIZE) != HEADER_SIZE || memcmp(h, MAGIC, 8) != 0 || rd32(h + 8) != 1) {
		bust_pack_close(p);
		return NULL;
	}
	u64 const toc_off = rd64(h + 16);
	u32 toc_size = rd32(h + 24), toc_crc = rd32(h + 28);
	if (toc_off + toc_size > io->size) {
		bust_pack_close(p); return NULL;
	}
	u8 *toc = bust_alloc(toc_size ? toc_size : 1);
	bool ok = toc && io->read_at(io->user, toc_off, toc, toc_size) == toc_size;
	if (ok && (rd32(h + 12) & FLAG_TABLE_DEFLATED)) {   /* its length, then its DEFLATE stream */
		u32 const raw = toc_size >= 4 ? rd32(toc) : 0;
		u8 *const table = raw && raw <= TABLE_MAX ? bust_alloc(raw) : NULL;
		size_t got = 0;
		ok = table && bust_inflate(toc + 4, toc_size - 4, table, raw, &got, NULL) && got == raw;
		bust_free(toc);
		toc = table;
		toc_size = raw;
	}
	ok = ok && bust_crc32(0, toc, toc_size) == toc_crc && pack_toc_read(p, toc, toc_size);
	bust_free(toc);
	if (!ok) {
		bust_pack_close(p);
		return NULL;
	}
	p->toc_crc = toc_crc;
	char const *const log = getenv("BUST_PACK_LOG");
	if (log && *log) {
		atomic_flag_clear(&p->log_lock);
		p->log = log;
		p->used = bust_calloc(p->count ? p->count : 1, 1);
	}
	return p;
}

void bust_pack_close(bust_pack *const p)
{
	if (!p) {
		return;
	}
	bust_pack_prefetch_drop(p);
	bust_free(p->used);
	bust_free(p->names);
	bust_free(p->e);
	if (p->io.close) {
		p->io.close(p->io.user);
	}
	bust_free(p);
}

u32 bust_pack_count(bust_pack const *const p) { return p ? p->count : 0; }
u32 bust_pack_fingerprint(bust_pack const *const p) { return p ? p->toc_crc : 0; }
char const *bust_pack_name(bust_pack const *const p, u32 i) { return p && i < p->count ? p->e[i].name : NULL; }
int bust_pack_kind_at(bust_pack const *const p, u32 i) { return p && i < p->count ? p->e[i].kind : 0; }
u64 bust_pack_size_at(bust_pack const *const p, u32 i) { return p && i < p->count ? p->e[i].raw : 0; }

int bust_pack_find(bust_pack const *const p, char const *const name)
{
	if (!p || !name) {
		return -1;
	}
	int lo = 0, hi = (int)p->count - 1;
	while (lo <= hi) {
		int const mid = lo + (hi - lo) / 2;
		int const c = strcmp(name, p->e[mid].name);
		if (c == 0) {
			return mid;
		}
		if (c < 0) {
			hi = mid - 1;
		} else {
			lo = mid + 1;
		}
	}
	return -1;
}

static u8 *read_entry(bust_pack const *p, int i, size_t *size);

u8 *bust_pack_get(bust_pack const *const p, char const *const name, size_t *const size)
{
	int i = bust_pack_find(p, name);
	if (i < 0) {
		return NULL;
	}
	fetched(p, i);
	bust_pack *const mp = (bust_pack *)p;   /* the read-ahead store is the reader's own state */
	u8 *got = NULL;
	bust_flag_lock(&mp->pre_lock);
	for (int k = 0; k < mp->pre_count; k++) {
		if (mp->pre[k].index == i) {
			got = mp->pre[k].data;
			if (size) {
				*size = mp->pre[k].size;
			}
			mp->pre[k] = mp->pre[--mp->pre_count];
			break;
		}
	}
	atomic_flag_clear(&mp->pre_lock);
	return got ? got : read_entry(p, i, size);
}

char *bust_pack_get_text(bust_pack const *const p, char const *const name, size_t *const size)
{
	size_t n = 0;
	u8 *const d = bust_pack_get(p, name, &n);
	if (!d) {
		return NULL;
	}
	char *const text = bust_realloc(d, n + 1);
	if (!text) {
		bust_free(d);
		return NULL;
	}
	text[n] = 0;
	if (size) {
		*size = n;
	}
	return text;
}

bool bust_pack_stored_range(bust_pack const *const p, char const *const name, u64 *const offset, u64 *size)
{
	int i = p ? bust_pack_find(p, name) : -1;
	if (i < 0 || p->e[i].codec != 0 || p->e[i].packed != p->e[i].raw || (u64)p->e[i].offset + p->e[i].raw > p->io.size) {
		return false;
	}
	fetched(p, i);
	*offset = p->e[i].offset;
	*size = p->e[i].raw;
	return true;
}

size_t bust_pack_read_at(bust_pack const *const p, u64 const offset, void *const buf, size_t const n)
{
	return p ? p->io.read_at(p->io.user, offset, buf, n) : 0;
}

void bust_pack_read_ahead(bust_pack const *p, u64 const offset, u64 n)
{
#if defined(__linux__)
	if (p && n && p->io.read_at == &file_read_at) {
		posix_fadvise(fileno(((file_io *)p->io.user)->f), (off_t)offset, (off_t)n, POSIX_FADV_WILLNEED);
	}
#else
	(void)p; (void)offset; (void)n;
#endif
}

int bust_pack_prefetch(bust_pack const *p, char const *const prefix)
{
	if (!p || !prefix) {
		return 0;
	}
	bust_pack *const mp = (bust_pack *)p;
	size_t const pl = strlen(prefix);
	int n = 0;
	for (u32 i = 0; i < p->count; i++) {
		if (strncmp(p->e[i].name, prefix, pl) != 0) {
			continue;
		}
		bool have = false;
		bust_flag_lock(&mp->pre_lock);
		for (int k = 0; k < mp->pre_count && !have; k++) {
			have = mp->pre[k].index == (int)i;
		}
		bool room = mp->pre_count < PREFETCH_MAX;
		atomic_flag_clear(&mp->pre_lock);
		if (have || !room) {
			continue;
		}
		size_t sz = 0;
		u8 *d = read_entry(p, (int)i, &sz);
		if (!d) {
			continue;
		}
		bust_flag_lock(&mp->pre_lock);
		if (mp->pre_count < PREFETCH_MAX) {
			mp->pre[mp->pre_count].index = (int)i; mp->pre[mp->pre_count].data = d; mp->pre[mp->pre_count].size = sz; mp->pre_count++; d = NULL;
		}
		atomic_flag_clear(&mp->pre_lock);
		bust_free(d);
		n++;
	}
	return n;
}

void bust_pack_prefetch_drop(bust_pack const *const p)
{
	if (!p) {
		return;
	}
	bust_pack *const mp = (bust_pack *)p;
	bust_flag_lock(&mp->pre_lock);
	for (int k = 0; k < mp->pre_count; k++) {
		bust_free(mp->pre[k].data);
	}
	mp->pre_count = 0;
	atomic_flag_clear(&mp->pre_lock);
}

static u8 *read_entry(bust_pack const *p, int i, size_t *size)
{
	entry const *e = &p->e[i];
	u8 *packed = bust_alloc(e->packed ? (size_t)e->packed : 1);
	if (!packed) {
		return NULL;
	}
	if ((u64)e->offset + e->packed > p->io.size || p->io.read_at(p->io.user, e->offset, packed, (size_t)e->packed) != (size_t)e->packed) {
		bust_free(packed);
		return NULL;
	}
	u8 *raw = packed;
	if (e->codec == 1) {
		raw = bust_alloc(e->raw ? (size_t)e->raw : 1);
		size_t got = 0;
		if (!raw || !bust_inflate(packed, (size_t)e->packed, raw, (size_t)e->raw, &got, NULL) || got != (size_t)e->raw) {
			bust_free(raw);
			bust_free(packed);
			return NULL;
		}
		bust_free(packed);
	} else if (e->codec != 0 || e->packed != e->raw) {
		bust_free(packed);
		return NULL;
	}
	if (bust_crc32(0, raw, (size_t)e->raw) != e->crc) {
		bust_free(raw); return NULL;
	}
	if (size) {
		*size = (size_t)e->raw;
	}
	return raw;
}

/* ── the writer ────────────────────────────────────────────────────────────── */

/* An entry given to the writer and not yet in the file: its own copy of the data, and what a batch's job makes of it. */
typedef struct {
	char *name;
	u8 *data, *packed;
	size_t size, plen;
	u32 crc;
	u8 kind, codec;
	bool deflate;
} pending;

/* The entries wait in batches (PENDING_BYTES of data or PENDING_MAX entries): a batch is compressed and summed on the
 * machine's processors (util/pool.h), then written in the order given, so the file is the one a single thread writes. */
#define PENDING_BYTES ((size_t)32 << 20)
enum { PENDING_MAX = 1024 };

struct bust_pack_writer {
	FILE *f;
	entry *e;
	u32 count, cap;
	u64 pos;
	bool fail;
	pending *q;
	u32 q_count;
	size_t q_bytes;
	bust_pool *pool;
};

bust_pack_writer *bust_pack_writer_create(char const *const path)
{
	FILE *const f = fopen(path, "w+b");
	if (!f) {
		return NULL;
	}
	u8 h[HEADER_SIZE];
	memset(h, 0, sizeof(h));
	if (fwrite(h, 1, HEADER_SIZE, f) != HEADER_SIZE) {
		fclose(f); return NULL;
	}
	bust_pack_writer *const w = bust_calloc(1, sizeof(*w));
	if (!w) {
		fclose(f); return NULL;
	}
	w->f = f;
	w->pos = HEADER_SIZE;
	return w;
}

static void pad8(bust_pack_writer *const w)
{
	static u8 const zero[8] = { 0 };
	size_t const pad = (size_t)((8 - (w->pos & 7)) & 7);
	if (pad && fwrite(zero, 1, pad, w->f) != pad) {
		w->fail = true;
	}
	w->pos += pad;
}

static void pending_job(void *const ctx, int i)
{
	pending *p = &((bust_pack_writer *)ctx)->q[i];
	p->plen = p->size;
	p->codec = 0;
	if (p->deflate && p->size) {
		size_t dl = 0;
		p->packed = bust_deflate(p->data, p->size, &dl);
		/* Deflated only when it is smaller. */
		if (p->packed && dl < p->size) {
			p->plen = dl; p->codec = 1;
		}
	}
	p->crc = bust_crc32(0, p->data, p->size);
}

/* The waiting entries into the file, in their order. */
static void writer_flush(bust_pack_writer *const w)
{
	if (!w->q_count) {
		return;
	}
	if (w->pool) {
		bust_pool_run(w->pool, pending_job, w, (int)w->q_count);
	} else {
		for (u32 i = 0; i < w->q_count; i++) {
			pending_job(w, (int)i);
		}
	}
	for (u32 k = 0; k < w->q_count; k++) {
		pending *const p = &w->q[k];
		u8 const *const payload = p->codec ? p->packed : p->data;
		size_t const plen = p->plen, size = p->size;
		bool room = true;
		if (w->count == w->cap) {
			u32 const cap = w->cap ? w->cap * 2 : 256;
			entry *const n = bust_realloc(w->e, (size_t)cap * sizeof(entry));
			if (n) {
				w->e = n; w->cap = cap;
			} else {
				room = false;
			}
		}
		if (!room || w->fail) {
			w->fail = true; bust_free(p->name); bust_free(p->data); bust_free(p->packed); continue;
		}
		entry *const e = &w->e[w->count];
		e->name = p->name;
		e->kind = p->kind; e->codec = p->codec;
		e->packed = plen; e->raw = size;
		e->crc = p->crc;
		/* An entry identical to an earlier one shares its bytes: the same checksum,
		 * size and codec, and then the bytes themselves (read back to be sure). */
		bool shared = false;
		if (plen) {
			u8 *check = NULL;
			for (u32 i = 0; !shared && i < w->count; i++) {
				entry const *const o = &w->e[i];
				if (o->crc != e->crc || o->raw != size || o->packed != plen || o->codec != p->codec) {
					continue;
				}
				if (!check) {
					check = bust_alloc(plen);
					if (!check) {
						break;
					}
				}
				if (fflush(w->f) != 0 || seek64(w->f, o->offset, SEEK_SET) != 0) {
					break;   /* also the read/write switch */
				}
				size_t const got = fread(check, 1, plen, w->f);
				if (got == plen && !memcmp(check, payload, plen)) {
					e->offset = o->offset; shared = true;
				}
			}
			if (check && seek64(w->f, w->pos, SEEK_SET) != 0) {
				w->fail = true;
			}
			bust_free(check);
		}
		if (!shared) {
			pad8(w);
			e->offset = w->pos;
			if (plen && fwrite(payload, 1, plen, w->f) != plen) {
				w->fail = true;
			}
			w->pos += plen;
		}
		bust_free(p->data);
		bust_free(p->packed);
		w->count++;
	}
	w->q_count = 0;
	w->q_bytes = 0;
}

bool bust_pack_writer_add(bust_pack_writer *const w, char const *const name, int const kind, u8 const *const data, size_t const size, bool const deflate)
{
	if (!w || w->fail || !name || strlen(name) > 65535) {
		return false;
	}
	for (u32 i = 0; i < w->count; i++) {
		if (!strcmp(w->e[i].name, name)) {
			return false;
		}
	}
	for (u32 i = 0; i < w->q_count; i++) {
		if (!strcmp(w->q[i].name, name)) {
			return false;
		}
	}
	if (!w->q) {
		w->q = bust_calloc(PENDING_MAX, sizeof *w->q);
	}
	if (!w->pool) {
		w->pool = bust_pool_create(0);
	}
	if (!w->q) {
		return false;
	}
	pending *const p = &w->q[w->q_count];
	memset(p, 0, sizeof *p);
	p->name = bust_alloc(strlen(name) + 1);
	p->data = bust_alloc(size ? size : 1);
	if (!p->name || !p->data) {
		bust_free(p->name); bust_free(p->data); return false;
	}
	strcpy(p->name, name);
	if (size) {
		memcpy(p->data, data, size);
	}
	p->size = size;
	p->kind = (u8)kind;
	p->deflate = deflate;
	w->q_count++;
	w->q_bytes += size;
	if (w->q_count == PENDING_MAX || w->q_bytes >= PENDING_BYTES) {
		writer_flush(w);
	}
	return !w->fail;
}

static int entry_cmp(void const *const a, void const *const b) { return strcmp(((entry const *)a)->name, ((entry const *)b)->name); }

bool bust_pack_writer_finish(bust_pack_writer *const w)
{
	if (!w) {
		return false;
	}
	writer_flush(w);
	if (w->pool) {
		bust_pool_destroy(w->pool);
	}
	bust_free(w->q);
	bool ok = !w->fail;
	if (ok) {
		if (w->count) {
			qsort(w->e, w->count, sizeof(entry), entry_cmp);
		}
		pad8(w);
		u64 const toc_off = w->pos;
		size_t toc_size = 4;
		for (u32 i = 0; i < w->count; i++) {
			toc_size += 2 + strlen(w->e[i].name) + 4 + 24 + 4;
		}
		u8 *const toc = bust_alloc(toc_size);
		if (!toc) {
			ok = false;
		} else {
			wr32(toc, w->count);
			size_t pos = 4;
			for (u32 i = 0; i < w->count; i++) {
				size_t const nl = strlen(w->e[i].name);
				wr16(toc + pos, (u16)nl); pos += 2;
				memcpy(toc + pos, w->e[i].name, nl); pos += nl;
				toc[pos] = w->e[i].kind; toc[pos + 1] = w->e[i].codec; toc[pos + 2] = 0; toc[pos + 3] = 0; pos += 4;
				wr64(toc + pos, w->e[i].offset); wr64(toc + pos + 8, w->e[i].packed); wr64(toc + pos + 16, w->e[i].raw);
				pos += 24;
				wr32(toc + pos, w->e[i].crc); pos += 4;
			}
			/* the table deflated (its names and its zeros are a seventh of their bytes), after its length */
			size_t zl = 0;
			u8 *const z = bust_deflate(toc, toc_size, &zl);
			u8 len[4];
			wr32(len, (u32)toc_size);
			ok = z && fwrite(len, 1, 4, w->f) == 4 && fwrite(z, 1, zl, w->f) == zl;
			bust_free(z);
			u8 h[HEADER_SIZE];
			memset(h, 0, sizeof(h));
			memcpy(h, MAGIC, 8);
			wr32(h + 8, 1); wr32(h + 12, FLAG_TABLE_DEFLATED);
			wr64(h + 16, toc_off); wr32(h + 24, (u32)(4 + zl)); wr32(h + 28, bust_crc32(0, toc, toc_size));
			bust_free(toc);
			if (ok) {
				ok = seek64(w->f, 0, SEEK_SET) == 0 && fwrite(h, 1, HEADER_SIZE, w->f) == HEADER_SIZE;
			}
		}
	}
	if (fclose(w->f) != 0) {
		ok = false;
	}
	for (u32 i = 0; i < w->count; i++) {
		bust_free(w->e[i].name);
	}
	bust_free(w->e);
	bust_free(w);
	return ok;
}
