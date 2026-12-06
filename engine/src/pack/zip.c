/* zip.c — see zip.h. */
#include "zip.h"

#include <stdio.h>
#include <string.h>

#include "crc32.h"
#include "deflate.h"
#include "inflate.h"

#define EOCD_SIG 0x06054b50u
#define CDIR_SIG 0x02014b50u
#define LOCAL_SIG 0x04034b50u
#define ENTRY_MAX (256u << 20)
#define TOTAL_MAX (1024ull << 20)
enum { NAME_MAX_LEN = 700 };

static int fail(char *const err, size_t n, char const *const zip, char const *const what, char const *name)
{
	snprintf(err, n, "%s: %s%s%s", zip, what, name ? ": " : "", name ? name : "");
	return -1;
}

/* a relative name of plain parts: nothing that could leave the directory it is unpacked under */
static bool safe_name(char const *s)
{
	if (!*s || *s == '/' || strchr(s, '\\') || strchr(s, ':')) {
		return false;
	}
	for (char const *p = s; *p; ) {
		char const *const e = strchr(p, '/');
		size_t const len = e ? (size_t)(e - p) : strlen(p);
		if ((len == 2 && p[0] == '.' && p[1] == '.') || (len == 1 && p[0] == '.')) {
			return false;
		}
		if (!len && e) {
			return false;
		}
		for (size_t k = 0; k < len; k++) {
			if ((u8)p[k] < 0x20) {
				return false;
			}
		}
		p = e ? e + 1 : p + len;
	}
	return true;
}

/* The archive's entries from its bytes; the count written, or what fail() returns. */
static int zip_read_work(blob const *const z, char const *const zip, bust_zip_put const put, void *const user, char *const top, size_t const top_size, char *const err, size_t const err_size)
{
	/* the end record: the last one in the file's final 64 KiB + 22 bytes */
	size_t eocd = 0;
	bool found = false;
	for (size_t back = 22; back <= z->size && back <= 22 + 0xffff; back++) {
		if (rd32(z->data + z->size - back) == EOCD_SIG) {
			eocd = z->size - back; found = true; break;
		}
	}
	if (!found) {
		return fail(err, err_size, zip, "not a zip archive", NULL);
	}
	u32 const count = rd16(z->data + eocd + 10), dir_size = rd32(z->data + eocd + 12), dir_at = rd32(z->data + eocd + 16);
	if (count == 0xffff || dir_at == 0xffffffffu || (u64)dir_at + dir_size > eocd) {
		return fail(err, err_size, zip, "a ZIP64 or damaged directory", NULL);
	}

	/* first pass: every name is safe; the one top directory they share, if any */
	char common[NAME_MAX_LEN + 1] = "";
	bool shared = true;
	u64 total = 0;
	size_t at = dir_at;
	for (u32 k = 0; k < count; k++) {
		if (at + 46 > eocd || rd32(z->data + at) != CDIR_SIG) {
			return fail(err, err_size, zip, "a damaged directory", NULL);
		}
		u32 const nl = rd16(z->data + at + 28), xl = rd16(z->data + at + 30), cl = rd16(z->data + at + 32), usize = rd32(z->data + at + 24);
		char name[NAME_MAX_LEN + 1];
		if (nl > NAME_MAX_LEN || at + 46 + nl > eocd) {
			return fail(err, err_size, zip, "a name too long", NULL);
		}
		memcpy(name, z->data + at + 46, nl);
		name[nl] = 0;
		if (strlen(name) != nl) {
			return fail(err, err_size, zip, "a name with a zero byte", NULL);
		}
		bool const is_dir = nl && name[nl - 1] == '/';
		if (is_dir) {
			name[nl - 1] = 0;
		}
		if (!safe_name(name)) {
			return fail(err, err_size, zip, "an entry outside the archive's directory", name);
		}
		if (!is_dir) {
			if (usize <= ENTRY_MAX) {
				total += usize;
			}
			if (usize > ENTRY_MAX || total > TOTAL_MAX) {
				return fail(err, err_size, zip, "too large", name);
			}
			char const *slash = strchr(name, '/');
			if (!slash) {
				shared = false;
			} else if (!common[0]) {
				snprintf(common, sizeof common, "%.*s", (int)(slash - name), name);
			} else if (strlen(common) != (size_t)(slash - name) || strncmp(common, name, (size_t)(slash - name))) {
				shared = false;
			}
		}
		at += 46 + nl + xl + cl;
	}
	if (!shared) {
		common[0] = 0;
	}
	size_t const skip = common[0] ? strlen(common) + 1 : 0;
	if (top && top_size) {
		snprintf(top, top_size, "%s", common);
	}

	int written = 0;
	at = dir_at;
	for (u32 k = 0; k < count; k++) {
		u32 const flags = rd16(z->data + at + 8), method = rd16(z->data + at + 10), crc = rd32(z->data + at + 16), csize = rd32(z->data + at + 20),
			usize = rd32(z->data + at + 24), nl = rd16(z->data + at + 28), xl = rd16(z->data + at + 30), cl = rd16(z->data + at + 32), local = rd32(z->data + at + 42);
		char name[NAME_MAX_LEN + 1];
		memcpy(name, z->data + at + 46, nl);
		name[nl] = 0;
		at += 46 + nl + xl + cl;
		if (nl && name[nl - 1] == '/') {
			continue;
		}
		if (flags & 1) {
			return fail(err, err_size, zip, "an encrypted entry", name);
		}
		if ((u64)local + 30 > z->size || rd32(z->data + local) != LOCAL_SIG) {
			return fail(err, err_size, zip, "a damaged entry", name);
		}
		u64 const data = (u64)local + 30 + rd16(z->data + local + 26) + rd16(z->data + local + 28);
		if (data + csize > z->size) {
			return fail(err, err_size, zip, "a damaged entry", name);
		}
		u8 *buf = bust_alloc(usize ? usize : 1);
		if (!buf) {
			return fail(err, err_size, zip, "out of memory", name);
		}
		size_t got = 0;
		bool ok = false;
		if (method == 0) {
			ok = csize == usize;
			if (ok) {
				memcpy(buf, z->data + data, usize); got = usize;
			}
		} else if (method == 8) {
			ok = bust_inflate(z->data + data, csize, buf, usize, &got, NULL);
		} else {
			bust_free(buf); return fail(err, err_size, zip, "a compression method the engine does not read", name);
		}
		if (!ok || got != usize || bust_crc32(0, buf, usize) != crc) {
			bust_free(buf); return fail(err, err_size, zip, "a damaged entry", name);
		}
		bool const wrote = put(user, name + skip, buf, usize);
		bust_free(buf);
		if (!wrote) {
			return fail(err, err_size, zip, "cannot write", name + skip);
		}
		written++;
	}
	return written;
}

int bust_zip_read(char const *const zip, bust_zip_put const put, void *const user, char *const top, size_t const top_size, char *const err, size_t const err_size)
{
	blob z;
	if (top && top_size) {
		top[0] = 0;
	}
	if (!blob_read_file(&z, zip)) {
		return fail(err, err_size, zip, "cannot be read", NULL);
	}
	int const written = zip_read_work(&z, zip, put, user, top, top_size, err, err_size);
	blob_free(&z);
	return written;
}

/* ── writing ──────────────────────────────────────────────────────────────── */

struct bust_zip_writer {
	FILE *f;
	u8 *dir;            /* the central directory so far */
	size_t dir_len, dir_cap;
	u32 at, count;
	bool failed;
};

bust_zip_writer *bust_zip_create(char const *const path)
{
	FILE *const f = fopen(path, "wb");
	if (!f) {
		return NULL;
	}
	bust_zip_writer *const z = bust_calloc(1, sizeof *z);
	if (!z) {
		fclose(f); return NULL;
	}
	z->f = f;
	return z;
}

bool bust_zip_add(bust_zip_writer *const z, char const *const name, u8 const *data, size_t n)
{
	size_t const nl = strlen(name);
	if (!z || z->failed || !safe_name(name) || nl > NAME_MAX_LEN || n > ENTRY_MAX || z->count >= 0xfffe) {
		if (z) {
			z->failed = true;
		}
		return false;
	}
	size_t cn = 0;
	u8 *c = n ? bust_deflate(data, n, &cn) : NULL;
	bool const deflated = c && cn < n;
	u8 const *const body = deflated ? c : data;
	size_t const bn = deflated ? cn : n;
	u32 const crc = bust_crc32(0, data, n);
	u8 h[30];
	wr32(h, LOCAL_SIG); wr16(h + 4, 20); wr16(h + 6, 0); wr16(h + 8, deflated ? 8 : 0); wr16(h + 10, 0); wr16(h + 12, 0x21);   /* 1980-01-01 */
	wr32(h + 14, crc); wr32(h + 18, (u32)bn); wr32(h + 22, (u32)n); wr16(h + 26, (u16)nl); wr16(h + 28, 0);
	if (fwrite(h, 1, 30, z->f) != 30 || fwrite(name, 1, nl, z->f) != nl || (bn && fwrite(body, 1, bn, z->f) != bn)) {
		z->failed = true;
	}
	bust_free(c);
	if (z->dir_len + 46 + nl > z->dir_cap) {
		z->dir_cap = (z->dir_cap + 46 + nl) * 2;
		z->dir = bust_realloc(z->dir, z->dir_cap);
		if (!z->dir) {
			z->failed = true; return false;
		}
	}
	u8 *const d = z->dir + z->dir_len;
	memset(d, 0, 46);
	wr32(d, CDIR_SIG); wr16(d + 4, 20); wr16(d + 6, 20); wr16(d + 10, deflated ? 8 : 0); wr16(d + 14, 0x21);
	wr32(d + 16, crc); wr32(d + 20, (u32)bn); wr32(d + 24, (u32)n); wr16(d + 28, (u16)nl); wr32(d + 42, z->at);
	memcpy(d + 46, name, nl);
	z->dir_len += 46 + nl;
	z->at += (u32)(30 + nl + bn);
	z->count++;
	return !z->failed;
}

bool bust_zip_finish(bust_zip_writer *const z)
{
	if (!z) {
		return false;
	}
	u8 end[22];
	memset(end, 0, sizeof end);
	wr32(end, EOCD_SIG); wr16(end + 8, (u16)z->count); wr16(end + 10, (u16)z->count); wr32(end + 12, (u32)z->dir_len); wr32(end + 16, z->at);
	if ((z->dir_len && fwrite(z->dir, 1, z->dir_len, z->f) != z->dir_len) || fwrite(end, 1, sizeof end, z->f) != sizeof end) {
		z->failed = true;
	}
	if (fclose(z->f) != 0) {
		z->failed = true;
	}
	bool const ok = !z->failed;
	bust_free(z->dir);
	bust_free(z);
	return ok;
}
