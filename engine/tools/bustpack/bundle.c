/* bundle.c — `bustpack bundle`: a release download and the player's pack made into one ready-to-play package for that
 * system (.claude/docs/engine/DISTRIBUTION.md "Prepared packages").
 *
 *   bustpack bundle --release FILE (--disc IMAGE | --pack FILE) --out FILE [--quick] [--stub FILE]
 *                   [--keystore FILE --ks-alias NAME [--ks-pass SPEC] [--key-pass SPEC]]
 *
 * The system is the release file's: a Linux .tar.gz or a Windows .zip becomes the installer tools/setup with the release's
 * tree and the pack after it (a .run or a .exe); a macOS .zip gets the pack in OpenGroove.app/Contents/Resources/, an iOS
 * .ipa in the app's bundle, an Android .apk among its assets (stored, aligned), each read once at the first start and
 * installed where the plain build reads its data (app/bundled_pack.h). The archives' own entries are copied byte for byte;
 * an APK is signed again with apksigner from the Android SDK's build-tools and the key given. */
#include "bundle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../../src/app/disc_pack.h"
#include "../../src/app/disc_setup.h"
#include "../../src/app/icons.h"
#include "../../src/app/paths.h"
#include "../../src/format/assets.h"
#include "../../src/format/discimg.h"
#include "../../src/game/region.h"
#include "../../src/pack/crc32.h"
#include "../../src/pack/inflate.h"
#include "../../src/pack/png.h"

enum {
	ALIGN_STORED = 4096,   /* an APK's stored asset, page-aligned so the system can map it */
	DOS_DATE = 0x21,       /* every entry dated 1980-01-01: the package's bytes depend on its inputs alone */
};

/* ── a zip archive's directory ──────────────────────────────────────────────── */

typedef struct {
	char *name;
	u32 method, crc, csize, usize, mode, local;
} zentry;

typedef struct {
	FILE *f;
	u64 file_size;
	zentry *e;
	int count;
	u8 *cd;          /* the central directory as read */
	u32 cd_size, cd_off;
	u64 entries_end; /* where the entries' bytes end: the directory, or an APK's signing block before it */
} zsrc;

static bool zsrc_open(char const *const path, zsrc *z)
{
	memset(z, 0, sizeof *z);
	z->f = fopen(path, "rb");
	if (!z->f) {
		return false;
	}
	fseeko(z->f, 0, SEEK_END);
	z->file_size = (u64)ftello(z->f);
	/* the end record, after at most a 64 KiB comment */
	u64 const span = z->file_size < 65557 ? z->file_size : 65557;
	u8 *const tail = bust_alloc((size_t)span);
	fseeko(z->f, (off_t)(z->file_size - span), SEEK_SET);
	if (fread(tail, 1, (size_t)span, z->f) != span) {
		bust_free(tail); return false;
	}
	long eocd = -1;
	for (long i = (long)span - 22; i >= 0; i--) {
		if (rd32(tail + i) == 0x06054b50u) {
			eocd = i; break;
		}
	}
	if (eocd < 0) {
		bust_free(tail); return false;
	}
	u32 const count = rd16(tail + eocd + 10);
	z->cd_size = rd32(tail + eocd + 12);
	z->cd_off = rd32(tail + eocd + 16);
	bust_free(tail);
	if ((u64)z->cd_off + z->cd_size > z->file_size) {
		return false;
	}
	z->cd = bust_alloc(z->cd_size ? z->cd_size : 1);
	fseeko(z->f, z->cd_off, SEEK_SET);
	if (fread(z->cd, 1, z->cd_size, z->f) != z->cd_size) {
		return false;
	}
	z->e = bust_calloc(count ? count : 1, sizeof *z->e);
	size_t at = 0;
	for (u32 i = 0; i < count; i++) {
		if (at + 46 > z->cd_size || rd32(z->cd + at) != 0x02014b50u) {
			return false;
		}
		u8 const *const h = z->cd + at;
		u32 const nlen = rd16(h + 28), xlen = rd16(h + 30), clen = rd16(h + 32);
		zentry *e = &z->e[z->count++];
		e->name = bust_alloc(nlen + 1);
		memcpy(e->name, h + 46, nlen);
		e->name[nlen] = 0;
		e->method = rd16(h + 10);
		e->crc = rd32(h + 16);
		e->csize = rd32(h + 20);
		e->usize = rd32(h + 24);
		e->mode = rd32(h + 38) >> 16;
		e->local = rd32(h + 42);
		at += 46 + nlen + xlen + clen;
	}
	z->entries_end = z->cd_off;
	/* an APK's signing block sits between the entries and the directory: "APK Sig Block 42" ends it, its size (not
	 * counting the size field before it) just ahead of the magic */
	if (z->cd_off >= 32) {
		u8 b[24];
		fseeko(z->f, z->cd_off - 24, SEEK_SET);
		if (fread(b, 1, 24, z->f) == 24 && !memcmp(b + 8, "APK Sig Block 42", 16)) {
			u64 const size = (u64)rd32(b) | (u64)rd32(b + 4) << 32;
			if (size + 8 <= z->cd_off) {
				z->entries_end = z->cd_off - size - 8;
			}
		}
	}
	return true;
}

static void zsrc_close(zsrc *z)
{
	for (int i = 0; i < z->count; i++) {
		bust_free(z->e[i].name);
	}
	bust_free(z->e);
	bust_free(z->cd);
	if (z->f) {
		fclose(z->f);
	}
	memset(z, 0, sizeof *z);
}

/* An entry's bytes, inflated when deflated; NULL on a read failure or a method other than stored and deflate. */
static u8 *zsrc_read(zsrc *z, zentry const *e)
{
	u8 lh[30];
	if (fseeko(z->f, e->local, SEEK_SET) != 0 || fread(lh, 1, 30, z->f) != 30 || rd32(lh) != 0x04034b50u) {
		return NULL;
	}
	fseeko(z->f, e->local + 30 + rd16(lh + 26) + rd16(lh + 28), SEEK_SET);
	u8 *c = bust_alloc(e->csize ? e->csize : 1);
	if (fread(c, 1, e->csize, z->f) != e->csize) {
		bust_free(c); return NULL;
	}
	if (e->method == 0) {
		return c;
	}
	u8 *u = e->method == 8 ? bust_alloc(e->usize ? e->usize : 1) : NULL;
	size_t got = 0;
	if (!u || !bust_inflate(c, e->csize, u, e->usize, &got, NULL) || got != e->usize || bust_crc32(0, u, got) != e->crc) {
		bust_free(u);
		u = NULL;
	}
	bust_free(c);
	return u;
}

/* ── writing a zip archive, entries stored ──────────────────────────────────── */

typedef struct {
	FILE *f;
	u8 *cd;
	size_t cd_n, cd_cap;
	u32 count;
	bool ok;
} zout;

static void put16(u8 *const p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8 *const p, u32 v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }

static void cd_append(zout *z, void const *const p, size_t n)
{
	if (z->cd_n + n > z->cd_cap) {
		size_t const cap = (z->cd_n + n) * 2 + 4096;
		u8 *const grown = bust_realloc(z->cd, cap);
		if (!grown) {
			fprintf(stderr, "bustpack: out of memory\n"); z->ok = false; return;
		}
		z->cd = grown;
		z->cd_cap = cap;
	}
	memcpy(z->cd + z->cd_n, p, n);
	z->cd_n += n;
}

/* Copies [from, from + n) of `in` to the archive, adding the bytes' CRC to *crc when given. */
static bool copy_bytes(FILE *in, u64 from, u64 n, FILE *const out, u32 *crc)
{
	static u8 buf[1 << 20];
	if (fseeko(in, (off_t)from, SEEK_SET) != 0) {
		return false;
	}
	while (n) {
		size_t const k = n < sizeof buf ? (size_t)n : sizeof buf;
		if (fread(buf, 1, k, in) != k || fwrite(buf, 1, k, out) != k) {
			return false;
		}
		if (crc) {
			*crc = bust_crc32(*crc, buf, k);
		}
		n -= k;
	}
	return true;
}

/* A stored entry from `n` bytes of `in` at `from` (or from `data` when `in` is NULL), its data at a multiple of `align`
 * from the file's start, `mode` its Unix permissions (0: none recorded). */
static void zout_add(zout *z, char const *const name, FILE *in, u64 from, u8 const *data, u64 n, u32 mode, u32 const align)
{
	if (!z->ok) {
		return;
	}
	if (n > 0xffffffffuLL) {
		fprintf(stderr, "bustpack: %s is over 4 GiB\n", name); z->ok = false; return;
	}
	u64 const at = (u64)ftello(z->f);
	if (at > 0xffffffffuLL) {
		fprintf(stderr, "bustpack: the archive is over 4 GiB\n"); z->ok = false; return;
	}
	size_t const nlen = strlen(name);
	u32 pad = 0;
	if (align > 1) {
		pad = (u32)((align - (at + 30 + nlen) % align) % align);
	}
	u8 lh[30] = { 0 };
	put32(lh, 0x04034b50u);
	put16(lh + 4, 10);
	put16(lh + 12, DOS_DATE);
	put32(lh + 18, (u32)n);
	put32(lh + 22, (u32)n);
	put16(lh + 26, (u32)nlen);
	put16(lh + 28, pad);
	static u8 const zeros[ALIGN_STORED];
	if (fwrite(lh, 1, 30, z->f) != 30 || fwrite(name, 1, nlen, z->f) != nlen || fwrite(zeros, 1, pad, z->f) != pad) {
		z->ok = false; return;
	}
	u32 crc = 0;
	if (in) {
		z->ok = copy_bytes(in, from, n, z->f, &crc);
	} else {
		z->ok = fwrite(data, 1, (size_t)n, z->f) == n;
		crc = bust_crc32(0, data, (size_t)n);
	}
	if (!z->ok) {
		return;
	}
	u64 const end = (u64)ftello(z->f);
	u8 c[4];
	put32(c, crc);
	fseeko(z->f, (off_t)(at + 14), SEEK_SET);
	z->ok = fwrite(c, 1, 4, z->f) == 4;
	fseeko(z->f, (off_t)end, SEEK_SET);
	u8 ch[46] = { 0 };
	put32(ch, 0x02014b50u);
	put16(ch + 4, mode ? (3u << 8) | 20 : 20);   /* made by Unix when it carries a mode */
	put16(ch + 6, 10);
	put16(ch + 14, DOS_DATE);
	put32(ch + 16, crc);
	put32(ch + 20, (u32)n);
	put32(ch + 24, (u32)n);
	put16(ch + 28, (u32)nlen);
	put32(ch + 38, mode ? (0100000u | mode) << 16 : 0);
	put32(ch + 42, (u32)at);
	cd_append(z, ch, 46);
	cd_append(z, name, nlen);
	z->count++;
}

static void zout_add_file(zout *z, char const *const name, char const *const path, u32 mode, u32 const align)
{
	FILE *in = fopen(path, "rb");
	if (!in) {
		fprintf(stderr, "bustpack: cannot read %s\n", path); z->ok = false; return;
	}
	fseeko(in, 0, SEEK_END);
	u64 const n = (u64)ftello(in);
	zout_add(z, name, in, 0, NULL, n, mode, align);
	fclose(in);
}

static bool zout_finish(zout *z)
{
	u64 const at = (u64)ftello(z->f);
	u8 end[22] = { 0 };
	put32(end, 0x06054b50u);
	put16(end + 8, z->count);
	put16(end + 10, z->count);
	put32(end + 12, (u32)z->cd_n);
	put32(end + 16, (u32)at);
	if (z->ok && (z->count > 0xffff || at > 0xffffffffuLL)) {
		fprintf(stderr, "bustpack: the archive needs ZIP64\n"); z->ok = false;
	}
	if (z->ok) {
		z->ok = fwrite(z->cd, 1, z->cd_n, z->f) == z->cd_n && fwrite(end, 1, 22, z->f) == 22;
	}
	if (fclose(z->f) != 0) {
		z->ok = false;
	}
	bust_free(z->cd);
	return z->ok;
}

/* An archive written as a copy of `src`'s entries, byte for byte at the same offsets, followed by new ones. */
static bool zout_from(zout *z, char const *const path, zsrc *const src)
{
	memset(z, 0, sizeof *z);
	z->ok = true;
	z->f = fopen(path, "wb");
	if (!z->f) {
		fprintf(stderr, "bustpack: cannot write %s\n", path); return false;
	}
	if (!copy_bytes(src->f, 0, src->entries_end, z->f, NULL)) {
		fclose(z->f); return false;
	}
	cd_append(z, src->cd, src->cd_size);
	z->count = (u32)src->count;
	return true;
}

/* ── a .tar.gz ──────────────────────────────────────────────────────────────── */

static u8 *read_file(char const *const path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	if (!f) {
		return NULL;
	}
	fseeko(f, 0, SEEK_END);
	off_t const size = ftello(f);
	fseeko(f, 0, SEEK_SET);
	u8 *d = size >= 0 ? bust_alloc((size_t)size + 1) : NULL;
	if (d && fread(d, 1, (size_t)size, f) != (size_t)size) {
		bust_free(d); d = NULL;
	}
	fclose(f);
	if (d) {
		*n = (size_t)size;
	}
	return d;
}

/* The tar inside a gzip file, inflated whole (a release's tree is a few tens of MB). */
static u8 *gunzip(u8 const *g, size_t n, size_t *const out_n)
{
	if (n < 18 || g[0] != 0x1f || g[1] != 0x8b || g[2] != 8) {
		return NULL;
	}
	u8 const flg = g[3];
	size_t at = 10;
	if (flg & 4) {
		at += 2 + rd16(g + at);
	}
	if (flg & 8) {
		at += strnlen((char const *)g + at, n - at) + 1;
	}
	if (flg & 16) {
		at += strnlen((char const *)g + at, n - at) + 1;
	}
	if (flg & 2) {
		at += 2;
	}
	if (at >= n - 8) {
		return NULL;
	}
	u32 const size = rd32(g + n - 4);
	u8 *t = bust_alloc((size_t)size + 1);
	size_t got = 0;
	if (!bust_inflate(g + at, n - 8 - at, t, size, &got, NULL) || got != size || bust_crc32(0, t, got) != rd32(g + n - 8)) {
		bust_free(t);
		return NULL;
	}
	*out_n = got;
	return t;
}

static u64 octal(u8 const *const p, size_t const n)
{
	u64 v = 0;
	for (size_t i = 0; i < n && p[i] >= '0' && p[i] <= '7'; i++) {
		v = v * 8 + (u64)(p[i] - '0');
	}
	return v;
}

/* A release tree's file, its path with the archive's top directory dropped. */
typedef void (*tree_put)(void *user, char const *path, u8 const *data, u64 n, u32 mode);

/* The regular files of a tar (ustar, with GNU long names and pax paths). */
static bool tar_each(u8 const *t, size_t const n, tree_put const put, void *const user)
{
	char longname[1024] = "";
	for (size_t at = 0; at + 512 <= n;) {
		u8 const *const h = t + at;
		if (!h[0]) {
			break;
		}
		u64 const size = octal(h + 124, 12);
		char const type = (char)h[156];
		size_t const data = at + 512;
		if (data + size > n) {
			return false;
		}
		at = data + ((size + 511) & ~(u64)511);
		if (type == 'L') {
			snprintf(longname, sizeof longname, "%.*s", (int)size, (char const *)t + data); continue;
		}
		if (type == 'x') {   /* pax: "len path=value\n" records */
			for (size_t r = 0; r < size;) {
				char const *rec = (char const *)t + data + r;
				long const len = strtol(rec, NULL, 10);
				if (len <= 0) {
					break;
				}
				char const *kv = memchr(rec, ' ', (size_t)len);
				if (kv && !strncmp(kv + 1, "path=", 5)) {
					snprintf(longname, sizeof longname, "%.*s", (int)(rec + len - 1 - (kv + 6)), kv + 6);
				}
				r += (size_t)len;
			}
			continue;
		}
		char name[1024];
		if (longname[0]) {
			snprintf(name, sizeof name, "%s", longname);
		} else if (!memcmp(h + 257, "ustar", 5) && h[345]) {
			snprintf(name, sizeof name, "%.155s/%.100s", (char const *)h + 345, (char const *)h);
		} else {
			snprintf(name, sizeof name, "%.100s", (char const *)h);
		}
		longname[0] = 0;
		if (type != '0' && type != 0) {
			continue;   /* directories, links: the installer makes the directories it needs */
		}
		char const *slash = strchr(name, '/');
		if (!slash || !slash[1]) {
			continue;
		}
		put(user, slash + 1, t + data, size, (u32)octal(h + 100, 8) & 0777);
	}
	return true;
}

/* ── the commands ───────────────────────────────────────────────────────────── */

typedef enum { T_NONE, T_LINUX, T_WINDOWS, T_MACOS, T_ANDROID, T_IOS } target;

static bool ends_with(char const *s, char const *const suffix)
{
	size_t n = strlen(s), k = strlen(suffix);
	return n >= k && !strcmp(s + n - k, suffix);
}

static char const *base_name(char const *const p)
{
	char const *s = strrchr(p, '/');
	return s ? s + 1 : p;
}

/* The release's version from its file name: OpenGroove-<version>-<system>.<ext>. */
static void release_version(char const *release, char *const out, size_t const n)
{
	char const *b = base_name(release);
	snprintf(out, n, "%s", "unknown");
	if (strncmp(b, "OpenGroove-", 11)) {
		return;
	}
	b += 11;
	static char const *const systems[] = { "-linux-", "-windows-", "-macos-", "-android", "-ios" };
	for (int i = 0; i < 5; i++) {
		char const *s = strstr(b, systems[i]);
		if (s) {
			snprintf(out, n, "%.*s", (int)(s - b), b); return;
		}
	}
}

typedef struct {
	zout *z;
	bool program;   /* the game's program was among the files */
	char const *program_name;
} tree_ctx;

static void put_tree_file(void *const user, char const *const path, u8 const *const data, u64 const n, u32 mode)
{
	tree_ctx *c = user;
	char name[1100];
	snprintf(name, sizeof name, "app/%s", path);
	zout_add(c->z, name, NULL, 0, data, n, mode, 0);
	if (!strcmp(path, c->program_name)) {
		c->program = true;
	}
}

/* The Linux menu icon: the logo from the pack, 256 px, as icons.h draws the others. */
static u8 *menu_icon(char const *pack, size_t *const n)
{
	bust_assets *a = bust_assets_open_pack_file(pack);
	bust_icon_image logo = { 0 }, icon = { 0 };
	bool const have = a && bust_icon_logo_image(a, &logo);
	u8 *png = NULL;
	if (bust_icon_render(have ? &logo : NULL, 256, 0.9f, true, !have, &icon)) {
		png = bust_png_encode(icon.rgba, (u32)icon.w, (u32)icon.h, 4, n);
	}
	bust_icon_free(&logo);
	bust_icon_free(&icon);
	if (a) {
		bust_assets_close(a);
	}
	return png;
}

/* The installer for Linux or Windows: the stub, then setup.txt, the release's tree, the pack and the icon. */
static int make_installer(target t, char const *release, char const *pack, bust_pack_info const *const info, char const *stub, char const *const out)
{
	char version[64];
	release_version(release, version, sizeof version);
	char const *program = t == T_WINDOWS ? "bin/bust_a_groove.exe" : "bin/bust_a_groove";
	zout z = { 0 };
	z.ok = true;
	z.f = fopen(out, "wb");
	if (!z.f) {
		fprintf(stderr, "bustpack: cannot write %s\n", out); return 1;
	}
	FILE *const sf = fopen(stub, "rb");
	if (!sf) {
		fprintf(stderr, "bustpack: no installer program at %s (`make setup` builds it)\n", stub); fclose(z.f); remove(out); return 1;
	}
	fseeko(sf, 0, SEEK_END);
	z.ok = copy_bytes(sf, 0, (u64)ftello(sf), z.f, NULL);
	fclose(sf);
	char setup[512], pack_name[128];
	snprintf(pack_name, sizeof pack_name, "%s.bustpak", bust_region_exe_name((bust_region)info->region));
	snprintf(setup, sizeof setup, "version=%s\nedition=%s\npack=%s\nprogram=%s\n", version, bust_region_name((bust_region)info->region), pack_name, program);
	zout_add(&z, "setup.txt", NULL, 0, (u8 const *)setup, strlen(setup), 0644, 0);
	tree_ctx c = { &z, false, program };
	bool read = false;
	if (t == T_LINUX) {
		size_t gn = 0, tn = 0;
		u8 *g = read_file(release, &gn), *tar = g ? gunzip(g, gn, &tn) : NULL;
		read = tar && tar_each(tar, tn, put_tree_file, &c);
		bust_free(g);
		bust_free(tar);
	} else {
		zsrc src;
		read = zsrc_open(release, &src);
		for (int i = 0; read && i < src.count && z.ok; i++) {
			zentry const *e = &src.e[i];
			char const *slash = strchr(e->name, '/');
			if (!slash || !slash[1] || ends_with(e->name, "/")) {
				continue;
			}
			u8 *d = zsrc_read(&src, e);
			if (!d) {
				fprintf(stderr, "bustpack: cannot read %s from %s\n", e->name, release); read = false; break;
			}
			put_tree_file(&c, slash + 1, d, e->usize, e->mode ? e->mode & 0777 : 0644);
			bust_free(d);
		}
		zsrc_close(&src);
	}
	if (!read || !c.program) {
		fprintf(stderr, "bustpack: %s is not a release archive with %s\n", release, program);
		fclose(z.f);
		remove(out);
		return 1;
	}
	char entry[160];
	snprintf(entry, sizeof entry, "pack/%s", pack_name);
	zout_add_file(&z, entry, pack, 0644, 0);
	if (t == T_LINUX) {
		size_t in = 0;
		u8 *icon = menu_icon(pack, &in);
		if (icon) {
			zout_add(&z, "icon.png", NULL, 0, icon, in, 0644, 0);
		}
		bust_free(icon);
	}
	if (!zout_finish(&z)) {
		fprintf(stderr, "bustpack: cannot write %s\n", out); remove(out); return 1;
	}
	chmod(out, 0755);
	return 0;
}

/* A macOS .zip, an .ipa or an .apk with the pack added at `entry`. */
static int add_to_archive(char const *const release, char const *pack, char const *const entry, u32 const align, char const *const out)
{
	zsrc src;
	if (!zsrc_open(release, &src)) {
		fprintf(stderr, "bustpack: %s is not a zip archive\n", release); return 1;
	}
	for (int i = 0; i < src.count; i++) {
		if (!strcmp(src.e[i].name, entry)) {
			fprintf(stderr, "bustpack: %s already holds %s\n", release, entry);
			zsrc_close(&src);
			return 1;
		}
	}
	zout z;
	if (!zout_from(&z, out, &src)) {
		zsrc_close(&src); return 1;
	}
	zsrc_close(&src);
	zout_add_file(&z, entry, pack, 0644, align);
	if (!zout_finish(&z)) {
		fprintf(stderr, "bustpack: cannot write %s\n", out); remove(out); return 1;
	}
	return 0;
}

/* Version names compared by their numbers ("37.0.0" after "9.0.0"). */
static int version_cmp(char const *a, char const *b)
{
	while (*a || *b) {
		long const x = strtol(a, (char **)&a, 10), y = strtol(b, (char **)&b, 10);
		if (x != y) {
			return x < y ? -1 : 1;
		}
		while (*a && (*a < '0' || *a > '9')) {
			a++;
		}
		while (*b && (*b < '0' || *b > '9')) {
			b++;
		}
	}
	return 0;
}

/* The newest build-tools' apksigner from the Android SDK. */
static bool find_apksigner(char *const out, size_t const n)
{
	char const *const roots[] = { getenv("ANDROID_HOME"), getenv("ANDROID_SDK_ROOT") };
	for (int r = 0; r < 2; r++) {
		if (!roots[r] || !*roots[r]) {
			continue;
		}
		char dir[1024];
		snprintf(dir, sizeof dir, "%s/build-tools", roots[r]);
		DIR *const d = opendir(dir);
		char best[256] = "";
		for (struct dirent const *e = d ? readdir(d) : NULL; e; e = readdir(d)) {
			if (e->d_name[0] != '.' && (!best[0] || version_cmp(e->d_name, best) > 0)) {
				snprintf(best, sizeof best, "%s", e->d_name);
			}
		}
		if (d) {
			closedir(d);
		}
		if (best[0]) {
			snprintf(out, n, "%s/%s/apksigner", dir, best);
			if (access(out, X_OK) == 0) {
				return true;
			}
		}
	}
	return false;
}

/* A shell word, single-quoted. */
static void shell_quote(char const *s, char *const out, size_t const n)
{
	size_t k = 0;
	if (k + 1 < n) {
		out[k++] = '\'';
	}
	while (*s && k + 5 < n) {
		if (*s == '\'') {
			memcpy(out + k, "'\\''", 4); k += 4;
		} else {
			out[k++] = *s;
		}
		s++;
	}
	if (k + 1 < n) {
		out[k++] = '\'';
	}
	out[k] = 0;
}

static int sign_apk(char const *const unsigned_apk, char const *const out, char const *keystore, char const *alias, char const *ks_pass, char const *key_pass)
{
	char signer[1100];
	if (!find_apksigner(signer, sizeof signer)) {
		fprintf(stderr, "bustpack: apksigner not found: set ANDROID_HOME to an Android SDK with build-tools\n");
		return 1;
	}
	char q[6][2300], cmd[16384];
	shell_quote(signer, q[0], sizeof q[0]);
	shell_quote(keystore, q[1], sizeof q[1]);
	shell_quote(alias, q[2], sizeof q[2]);
	shell_quote(unsigned_apk, q[3], sizeof q[3]);
	shell_quote(out, q[4], sizeof q[4]);
	int k = snprintf(cmd, sizeof cmd, "%s sign --v4-signing-enabled false --ks %s --ks-key-alias %s", q[0], q[1], q[2]);
	if (ks_pass) {
		shell_quote(ks_pass, q[5], sizeof q[5]); k += snprintf(cmd + k, sizeof cmd - (size_t)k, " --ks-pass %s", q[5]);
	}
	if (key_pass) {
		shell_quote(key_pass, q[5], sizeof q[5]); k += snprintf(cmd + k, sizeof cmd - (size_t)k, " --key-pass %s", q[5]);
	}
	snprintf(cmd + k, sizeof cmd - (size_t)k, " --out %s %s", q[4], q[3]);
	if (system(cmd) != 0) {
		fprintf(stderr, "bustpack: apksigner failed\n"); return 1;
	}
	return 0;
}

static target release_target(char const *const release)
{
	if (ends_with(release, ".tar.gz")) {
		return T_LINUX;
	}
	if (ends_with(release, ".apk")) {
		return T_ANDROID;
	}
	if (ends_with(release, ".ipa")) {
		return T_IOS;
	}
	if (!ends_with(release, ".zip")) {
		return T_NONE;
	}
	zsrc z;
	target t = T_NONE;
	if (zsrc_open(release, &z)) {
		for (int i = 0; i < z.count && t == T_NONE; i++) {
			if (strstr(z.e[i].name, "OpenGroove.app/Contents/")) {
				t = T_MACOS;
			} else if (ends_with(z.e[i].name, "/bin/bust_a_groove.exe")) {
				t = T_WINDOWS;
			}
		}
	}
	zsrc_close(&z);
	return t;
}

/* The top directory of a macOS release (the one holding OpenGroove.app), or the .app inside an .ipa's Payload/. */
static bool find_prefix(char const *release, char const *const marker, char *const out, size_t const n)
{
	zsrc z;
	if (!zsrc_open(release, &z)) {
		return false;
	}
	bool found = false;
	for (int i = 0; i < z.count && !found; i++) {
		char const *const m = strstr(z.e[i].name, marker);
		if (m) {
			snprintf(out, n, "%.*s", (int)(m - z.e[i].name + strlen(marker)), z.e[i].name); found = true;
		}
	}
	zsrc_close(&z);
	return found;
}

static void default_stub(char const *const argv0, target const t, char *out, size_t const n)
{
	char dir[1024];
	snprintf(dir, sizeof dir, "%s", argv0);
	char *s = strrchr(dir, '/');
	if (s) {
		s[1] = 0;
	} else {
		snprintf(dir, sizeof dir, "./");
	}
	snprintf(out, n, "%ssetup/opengroove-setup%s", dir, t == T_WINDOWS ? ".exe" : "");
}

int bustpack_bundle(int const argc, char **const argv)
{
	char const *release = NULL, *disc = NULL, *pack = NULL, *out = NULL, *stub = NULL;
	char const *keystore = NULL, *alias = NULL, *ks_pass = NULL, *key_pass = NULL;
	bool quick = false;
	int i = 2;
	while (i < argc) {
		bool const more = i + 1 < argc;
		if (!strcmp(argv[i], "--release") && more) {
			release = argv[++i];
		} else if (!strcmp(argv[i], "--disc") && more) {
			disc = argv[++i];
		} else if (!strcmp(argv[i], "--pack") && more) {
			pack = argv[++i];
		} else if (!strcmp(argv[i], "--out") && more) {
			out = argv[++i];
		} else if (!strcmp(argv[i], "--stub") && more) {
			stub = argv[++i];
		} else if (!strcmp(argv[i], "--keystore") && more) {
			keystore = argv[++i];
		} else if (!strcmp(argv[i], "--ks-alias") && more) {
			alias = argv[++i];
		} else if (!strcmp(argv[i], "--ks-pass") && more) {
			ks_pass = argv[++i];
		} else if (!strcmp(argv[i], "--key-pass") && more) {
			key_pass = argv[++i];
		} else if (!strcmp(argv[i], "--quick")) {
			quick = true;
		} else {
			fprintf(stderr, "bustpack bundle: unknown argument %s\n", argv[i]); return 2;
		}
		i++;
	}
	if (!release || !out || (!disc == !pack)) {
		fprintf(stderr, "usage: bustpack bundle --release FILE (--disc IMAGE | --pack FILE) --out FILE [--quick] [--stub FILE]\n"
			"                      [--keystore FILE --ks-alias NAME [--ks-pass SPEC] [--key-pass SPEC]]   (Android)\n");
		return 2;
	}
	target const t = release_target(release);
	if (t == T_NONE) {
		fprintf(stderr, "bustpack: %s is not a release download (OpenGroove-*-linux-*.tar.gz, -windows-*.zip, -macos-*.zip, -android.apk, -ios.ipa)\n", release);
		return 2;
	}
	if (t == T_ANDROID && (!keystore || !alias)) {
		fprintf(stderr, "bustpack: an APK is signed again: give --keystore and --ks-alias (the release's own key keeps updates working)\n");
		return 2;
	}
	char stub_path[1200];
	if ((t == T_LINUX || t == T_WINDOWS) && !stub) {
		default_stub(argv[0], t, stub_path, sizeof stub_path); stub = stub_path;
	}

	/* the pack: given, or made beside the output and removed after */
	char made[1200] = "";
	if (disc) {
		snprintf(made, sizeof made, "%s.pack", out);
		bust_disc_tree *tree = NULL;
		char const *dir = bust_disc_resolve(disc, made, &tree);
		if (!dir) {
			return 1;
		}
		printf("packing %s\n", disc);
		int const r = bust_disc_pack(dir, made, quick ? BUST_DISC_PACK_QUICK : 0, NULL, NULL);
		bust_disc_tree_remove(tree);
		if (r != 0) {
			remove(made); return 1;
		}
		pack = made;
	}
	bust_pack_info info;
	if (!bust_pack_info_read(pack, &info) || info.region >= BUST_REGION_COUNT) {
		fprintf(stderr, "bustpack: %s is not a pack of a known edition\n", pack);
		if (made[0]) {
			remove(made);
		}
		return 1;
	}
	if (!info.current) {
		fprintf(stderr, "bustpack: warning: %s was made by another version of the engine\n", pack);
	}

	int r = 1;
	char prefix[600], entry[700], tmp[1200];
	switch (t) {
	case T_LINUX:
	case T_WINDOWS:
		r = make_installer(t, release, pack, &info, stub, out);
		break;
	case T_MACOS:
		if (!find_prefix(release, "OpenGroove.app/", prefix, sizeof prefix)) {
			fprintf(stderr, "bustpack: no OpenGroove.app in %s\n", release); break;
		}
		snprintf(entry, sizeof entry, "%sContents/Resources/game.bustpak", prefix);
		r = add_to_archive(release, pack, entry, 0, out);
		break;
	case T_IOS:
		if (!find_prefix(release, ".app/", prefix, sizeof prefix) || strncmp(prefix, "Payload/", 8)) {
			fprintf(stderr, "bustpack: no Payload/*.app in %s\n", release); break;
		}
		snprintf(entry, sizeof entry, "%sgame.bustpak", prefix);
		r = add_to_archive(release, pack, entry, 0, out);
		break;
	case T_ANDROID:
		snprintf(tmp, sizeof tmp, "%s.unsigned", out);
		r = add_to_archive(release, pack, "assets/game.bustpak", ALIGN_STORED, tmp);
		if (r == 0) {
			r = sign_apk(tmp, out, keystore, alias, ks_pass, key_pass);
		}
		remove(tmp);
		break;
	case T_NONE:
		break;
	}
	if (made[0]) {
		remove(made);
	}
	if (r == 0) {
		printf("wrote %s (%s, %s edition)\n", out, t == T_LINUX ? "Linux installer" : t == T_WINDOWS ? "Windows installer" : t == T_MACOS ? "macOS app" : t == T_IOS ? "iOS app" : "Android app",
			bust_region_name((bust_region)info.region));
	}
	return r;
}
