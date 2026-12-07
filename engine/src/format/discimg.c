/* discimg.c — the ISO 9660 file system of a PlayStation disc image. See discimg.h and .claude/docs/formats/DiscImage.md. */
#include "discimg.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "../app/paths.h"
#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

enum {
	RAW_SECTOR = 2352,
	USER_SECTOR = 2048,
	PVD_LBA = 16,
	SUBMODE_FORM2 = 0x20,
	MAX_DEPTH = 8,
};

struct bust_discimg {
	FILE *f;
	int sector_size;   /* 2352 or 2048 */
	int data_offset;   /* the user data's offset in a sector: 24 (Mode 2), 16 (Mode 1) or 0 (cooked) */
	u32 sectors;
	u32 root_lba, root_size;
};

static void set_err(char *err, size_t n, char const *const msg, char const *const arg)
{
	if (err && n) {
		snprintf(err, n, "%s%s%s", msg, arg ? ": " : "", arg ? arg : "");
	}
}

static bool ends_with(char const *s, char const *const ext)
{
	size_t const a = strlen(s), b = strlen(ext);
	if (a < b) {
		return false;
	}
	for (size_t i = 0; i < b; i++) {
		if (tolower((unsigned char)s[a - b + i]) != tolower((unsigned char)ext[i])) {
			return false;
		}
	}
	return true;
}

/* The cue sheet's first FILE and the first TRACK's mode; the .bin's path is relative to the sheet's directory. */
static bool parse_cue(char const *const cue, char *bin, size_t const bin_size, int *sector_size, int *data_offset, char *err,
	size_t err_size)
{
	FILE *const f = fopen(cue, "r");
	if (!f) {
		set_err(err, err_size, "cannot open the cue sheet", cue); return false;
	}
	char line[1024], file[700] = "";
	bool have_track = false;
	while (fgets(line, sizeof line, f)) {
		char const *s = line;
		while (*s == ' ' || *s == '\t') {
			s++;
		}
		if (!strncmp(s, "FILE", 4) && !file[0]) {
			char const *const q1 = strchr(s, '"'), *const q2 = q1 ? strchr(q1 + 1, '"') : NULL;
			if (q1 && q2) {
				size_t n = (size_t)(q2 - q1 - 1);
				if (n >= sizeof file) {
					n = sizeof file - 1;
				}
				memcpy(file, q1 + 1, n);
				file[n] = 0;
			} else if (sscanf(s + 4, " %699s", file) != 1) {
				file[0] = 0;
			}
		} else if (!strncmp(s, "TRACK", 5) && !have_track) {
			have_track = true;
			if (strstr(s, "MODE2/2352")) {
				*sector_size = RAW_SECTOR; *data_offset = 24;
			} else if (strstr(s, "MODE1/2352")) {
				*sector_size = RAW_SECTOR; *data_offset = 16;
			} else if (strstr(s, "MODE1/2048") || strstr(s, "MODE2/2048")) {
				*sector_size = USER_SECTOR; *data_offset = 0;
			} else {
				fclose(f); set_err(err, err_size, "the first track is not a data track", s); return false;
			}
		}
	}
	fclose(f);
	if (!file[0] || !have_track) {
		set_err(err, err_size, "no FILE / TRACK in the cue sheet", cue); return false;
	}
	char const *const slash = strrchr(cue, '/');
	if (file[0] == '/' || !slash) {
		snprintf(bin, bin_size, "%s", file);
	} else {
		snprintf(bin, bin_size, "%.*s/%s", (int)(slash - cue), cue, file);
	}
	return true;
}

static bool read_sector(bust_discimg *const d, u32 const lba, u8 *const out)
{
	if (lba >= d->sectors) {
		return false;
	}
	if (fseek(d->f, (long)lba * d->sector_size, SEEK_SET) != 0) {
		return false;
	}
	return fread(out, 1, (size_t)d->sector_size, d->f) == (size_t)d->sector_size;
}

static u8 const *user_data(bust_discimg const *const d, u8 const *const sector) { return sector + d->data_offset; }

FILE *bust_discimg_fopen(char const *const path)
{
#if defined(__unix__) || defined(__APPLE__)
	if (!strncmp(path, "fd:", 3)) {   /* an open descriptor, kept by its owner: a copy of it is read */
		int const fd = atoi(path + 3), own = fd >= 0 ? dup(fd) : -1;
		FILE *const f = own >= 0 ? fdopen(own, "rb") : NULL;
		if (f) {
			rewind(f);
		} else if (own >= 0) {
			close(own);
		}
		return f;
	}
#endif
	return fopen(path, "rb");
}

bust_discimg *bust_discimg_open(char const *image, char *err, size_t err_size)
{
	if (!image) {
		return NULL;
	}
	char bin[1024];
	int sector_size = 0, data_offset = 0;
	if (ends_with(image, ".cue")) {
		if (!parse_cue(image, bin, sizeof bin, &sector_size, &data_offset, err, err_size)) {
			return NULL;
		}
	} else {
		snprintf(bin, sizeof bin, "%s", image);
	}
	FILE *const f = bust_discimg_fopen(bin);
	if (!f) {
		set_err(err, err_size, "cannot open the image", bin); return NULL;
	}
	fseek(f, 0, SEEK_END);
	long const size = ftell(f);
	rewind(f);
	if (!sector_size) {
		/* no cue sheet: a raw sector opens with the 12-byte sync pattern, its mode in byte 15 */
		static u8 const sync[12] = { 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0 };
		u8 head[16];
		if (size % RAW_SECTOR == 0 && fread(head, 1, 16, f) == 16 && !memcmp(head, sync, 12)) {
			sector_size = RAW_SECTOR;
			data_offset = head[15] == 1 ? 16 : 24;
		} else if (size % USER_SECTOR == 0) {
			sector_size = USER_SECTOR;
			data_offset = 0;
		} else {
			fclose(f);
			set_err(err, err_size, "neither 2352- nor 2048-byte sectors", bin);
			return NULL;
		}
	}
	bust_discimg *const d = bust_calloc(1, sizeof(*d));
	if (!d) {
		fclose(f); return NULL;
	}
	d->f = f;
	d->sector_size = sector_size;
	d->data_offset = data_offset;
	d->sectors = (u32)(size / sector_size);
	u8 s[RAW_SECTOR];
	u8 const *const pvd = read_sector(d, PVD_LBA, s) ? user_data(d, s) : NULL;
	if (!pvd || pvd[0] != 1 || memcmp(pvd + 1, "CD001", 5) != 0) {
		set_err(err, err_size, "no ISO 9660 primary volume descriptor at sector 16", bin);
		bust_discimg_close(d);
		return NULL;
	}
	/* the root directory's record, 34 bytes at offset 156: its extent at +2, its size at +10 (both-endian, LE half) */
	d->root_lba = rd32(pvd + 156 + 2);
	d->root_size = rd32(pvd + 156 + 10);
	return d;
}

void bust_discimg_close(bust_discimg *const d)
{
	if (!d) {
		return;
	}
	if (d->f) {
		fclose(d->f);
	}
	bust_free(d);
}

bool bust_discimg_is_raw(bust_discimg const *const d) { return d && d->sector_size == RAW_SECTOR; }

/* The padding file: every language's trees are kept (the PAL disc carries E, F, G, I and S). */
static bool skipped_name(char const *const name)
{
	static char const *const skip[] = { "DUMMY.BIN" };
	for (size_t i = 0; i < sizeof skip / sizeof skip[0]; i++) {
		if (!strcmp(name, skip[i])) {
			return true;
		}
	}
	return false;
}

/* A raw image's file is Form 2 when any of its sectors' submode (byte 18) says so. */
static bool file_is_form2(bust_discimg *const d, u32 const lba, u32 const count)
{
	if (d->sector_size != RAW_SECTOR || d->data_offset != 24) {
		return false;
	}
	u8 s[RAW_SECTOR];
	for (u32 i = 0; i < count; i++) {
		if (read_sector(d, lba + i, s) && (s[18] & SUBMODE_FORM2)) {
			return true;
		}
	}
	return false;
}

typedef struct {
	bust_discimg *d;
	FILE *log;
	bust_discimg_file_fn cb;
	void *user;
	bust_discimg_stats *st;
} walk_ctx;

static bool write_file(walk_ctx *const w, u32 const lba, u32 const size, char const *const out_path, char const *const rel)
{
	bust_discimg *const d = w->d;
	u32 const count = (size + USER_SECTOR - 1) / USER_SECTOR;
	/* a cooked image cannot tell Form 2 apart; the XA and STR directories are where the disc keeps it */
	bool const cooked_form2 = d->sector_size == USER_SECTOR && (!strncmp(rel, "XA/", 3) || !strncmp(rel, "STR/", 4));
	if (cooked_form2) {
		w->st->skipped_xa++;
		fprintf(w->log, "discimg: %s holds Mode 2 Form 2 sectors, which a cooked (2048-byte) image has cut short: "
			"extract it from the .bin / .cue\n", rel);
		return true;
	}
	bool const raw = file_is_form2(d, lba, count);
	FILE *const o = fopen(out_path, "wb");
	if (!o) {
		fprintf(w->log, "discimg: cannot write %s\n", out_path); return false;
	}
	u8 s[RAW_SECTOR];
	u32 left = size;
	for (u32 i = 0; i < count; i++) {
		if (!read_sector(d, lba + i, s)) {
			fclose(o); fprintf(w->log, "discimg: %s runs past the image\n", rel); return false;
		}
		size_t const n = raw ? RAW_SECTOR : (left < USER_SECTOR ? left : USER_SECTOR);
		u8 const *const src = raw ? s : user_data(d, s);
		if (fwrite(src, 1, n, o) != n) {
			fclose(o); fprintf(w->log, "discimg: cannot write %s\n", out_path); return false;
		}
		w->st->bytes += n;
		left -= left < USER_SECTOR ? left : USER_SECTOR;
	}
	fclose(o);
	w->st->files++;
	if (w->cb) {
		w->cb(w->user, rel);
	}
	return true;
}

static bool walk(walk_ctx *w, u32 const lba, u32 const size, char const *out_dir, char const *const rel_dir, int const depth)
{
	if (depth > MAX_DEPTH) {
		return true;
	}
	bust_discimg *const d = w->d;
	u8 s[RAW_SECTOR];
	u32 const count = (size + USER_SECTOR - 1) / USER_SECTOR;
	for (u32 i = 0; i < count; i++) {
		if (!read_sector(d, lba + i, s)) {
			fprintf(w->log, "discimg: a directory runs past the image\n"); return false;
		}
		u8 const *const u = user_data(d, s);
		/* records do not cross a sector; a zero length ends the sector's records */
		for (u32 off = 0; off < USER_SECTOR;) {
			u32 const len = u[off];
			if (len == 0 || off + len > USER_SECTOR) {
				break;
			}
			u8 const *const r = u + off;
			off += len;
			u32 name_len = r[32];
			if (name_len == 1 && (r[33] == 0 || r[33] == 1)) {
				continue;   /* "." and ".." */
			}
			char name[256];
			if (name_len >= sizeof name) {
				name_len = sizeof name - 1;
			}
			memcpy(name, r + 33, name_len);
			name[name_len] = 0;
			char *const semi = strchr(name, ';');
			if (semi) {
				*semi = 0;
			}
			size_t const nl = strlen(name);
			if (nl && name[nl - 1] == '.') {
				name[nl - 1] = 0;   /* "NAME." of a file with no extension */
			}
			if (skipped_name(name)) {
				w->st->skipped_locale++; continue;
			}
			u32 const ext = rd32(r + 2), ext_size = rd32(r + 10);
			bool const dir = (r[25] & 2) != 0;
			char out_path[1024], rel[512];
			snprintf(out_path, sizeof out_path, "%s/%s", out_dir, name);
			snprintf(rel, sizeof rel, "%s%s%s", rel_dir, rel_dir[0] ? "/" : "", name);
			if (dir) {
				if (!bust_make_dirs(out_path)) {
					fprintf(w->log, "discimg: cannot make %s\n", out_path); return false;
				}
				if (!walk(w, ext, ext_size, out_path, rel, depth + 1)) {
					return false;
				}
			} else if (!write_file(w, ext, ext_size, out_path, rel)) {
				return false;
			}
		}
	}
	return true;
}

/* A regular file of the root directory by its exact ISO 9660 name (the ";1" left out): its extent and size. */
static bool find_root_file(bust_discimg *const d, char const *const name, u32 *const ext, u32 *const size)
{
	if (!d || !name) {
		return false;
	}
	u8 s[RAW_SECTOR];
	u32 const count = (d->root_size + USER_SECTOR - 1) / USER_SECTOR;
	for (u32 i = 0; i < count; i++) {
		if (!read_sector(d, d->root_lba + i, s)) {
			return false;
		}
		u8 const *const u = user_data(d, s);
		for (u32 off = 0; off < USER_SECTOR;) {
			u32 const len = u[off];
			if (len == 0 || off + len > USER_SECTOR) {
				break;
			}
			u8 const *const r = u + off;
			off += len;
			char rec[256];
			u32 const nl = r[32];   /* a u8: within rec */
			memcpy(rec, r + 33, nl);
			rec[nl] = 0;
			char *const semi = strchr(rec, ';');
			if (semi) {
				*semi = 0;
			}
			if (!(r[25] & 2) && !strcmp(rec, name)) {
				*ext = rd32(r + 2);
				*size = rd32(r + 10);
				return true;
			}
		}
	}
	return false;
}

bool bust_discimg_has_root_file(bust_discimg *d, char const *const name)
{
	u32 ext, size;
	return find_root_file(d, name, &ext, &size);
}

u32 bust_discimg_read_root_file(bust_discimg *const d, char const *const name, u8 *const buf, u32 const cap)
{
	u32 ext, size;
	if (!buf || !find_root_file(d, name, &ext, &size)) {
		return 0;
	}
	u32 got = 0;
	u8 s[RAW_SECTOR];
	for (u32 lba = ext; got < size && got < cap; lba++) {
		if (!read_sector(d, lba, s)) {
			return 0;
		}
		u32 n = size - got < USER_SECTOR ? size - got : USER_SECTOR;
		n = n < cap - got ? n : cap - got;
		memcpy(buf + got, user_data(d, s), n);
		got += n;
	}
	return got;
}

bool bust_discimg_extract(bust_discimg *d, char const *out_dir, FILE *log, bust_discimg_file_fn const cb, void *const user,
	bust_discimg_stats *stats)
{
	bust_discimg_stats local;
	if (!stats) {
		stats = &local;
	}
	memset(stats, 0, sizeof(*stats));
	if (!d || !out_dir) {
		return false;
	}
	if (!log) {
		log = stderr;
	}
	if (!bust_make_dirs(out_dir)) {
		fprintf(log, "discimg: cannot make %s\n", out_dir); return false;
	}
	walk_ctx w = { d, log, cb, user, stats };
	return walk(&w, d->root_lba, d->root_size, out_dir, "", 0);
}
