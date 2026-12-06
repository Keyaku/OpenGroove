/* bdat.c — see bdat.h. */
#include "bdat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	u32 start, len;   /* in the buffer (a string's quotes excluded) */
	bool is_int, quoted;
	s64 value;
} token;

typedef struct {
	u32 line;
	u32 first, count;   /* tokens: a key line's key is its first */
} item;

typedef struct {
	u32 name;           /* a token */
	u32 col_first, cols;
	u32 item_first, items;
} section;

struct bdat {
	char *buf;
	char name[128];
	token *tok;
	u32 ntok, ctok;
	item *it;
	u32 nit, cit;
	section *sec;
	u32 nsec, csec;
};

#define GROW(arr, n, cap) do { if ((n) == (cap)) { u32 nc = (cap) ? (cap) * 2 : 64; void *p_ = realloc((arr), (size_t)nc * sizeof *(arr)); if (!p_) { return false; } (arr) = p_; (cap) = nc; } } while (0)

static bool push_tok(bdat *const f, u32 const start, u32 const len)
{
	GROW(f->tok, f->ntok, f->ctok);
	token *const t = &f->tok[f->ntok++];
	t->start = start;
	t->len = len;
	t->is_int = false;
	t->quoted = false;
	t->value = 0;
	if (len) {
		char const *const s = f->buf + start;
		char tmp[32];
		if (len < sizeof tmp) {
			memcpy(tmp, s, len);
			tmp[len] = 0;
			char *end = NULL;
			bool const neg = tmp[0] == '-';
			char const *d = neg ? tmp + 1 : tmp;
			if (*d >= '0' && *d <= '9') {
				unsigned long long v = strtoull(d, &end, 0);
				if (end && *end == 0) {
					t->is_int = true; t->value = neg ? -(s64)v : (s64)v;
				}
			}
		}
	}
	return true;
}

static bool tokenise(bdat *const f, u32 a, u32 const b, u32 line, char *const err, size_t const err_size)
{
	(void)line;
	u32 i = a;
	while (i < b) {
		char c = f->buf[i];
		if (c == ' ' || c == '\t' || c == '\r') {
			i++; continue;
		}
		if (c == '#') {
			break;
		}
		if (c == '"') {
			u32 const s = ++i;
			while (i < b && f->buf[i] != '"') {
				i++;
			}
			if (i >= b) {
				snprintf(err, err_size, "%s:%u: an unclosed string", f->name, line); return false;
			}
			if (!push_tok(f, s, i - s)) {
				return false;
			}
			f->tok[f->ntok - 1].is_int = false;
			f->tok[f->ntok - 1].quoted = true;
			i++;
			continue;
		}
		u32 const s = i;
		while (i < b && f->buf[i] != ' ' && f->buf[i] != '\t' && f->buf[i] != '\r' && f->buf[i] != '#' && f->buf[i] != '"') {
			i++;
		}
		if (!push_tok(f, s, i - s)) {
			return false;
		}
	}
	return true;
}

static bool parse(bdat *const f, size_t const n, char *const err, size_t const err_size)
{
	u32 line = 0;
	for (size_t p = 0; p < n;) {
		size_t e = p;
		while (e < n && f->buf[e] != '\n') {
			e++;
		}
		line++;
		u32 a = (u32)p, b = (u32)e;
		while (a < b && (f->buf[a] == ' ' || f->buf[a] == '\t' || f->buf[a] == '\r')) {
			a++;
		}
		if (a < b && f->buf[a] == '[') {
			u32 close = a;
			while (close < b && f->buf[close] != ']') {
				close++;
			}
			if (close >= b) {
				snprintf(err, err_size, "%s:%u: a section without its ]", f->name, line); return false;
			}
			u32 colon = a + 1;
			while (colon < close && f->buf[colon] != ':') {
				colon++;
			}
			GROW(f->sec, f->nsec, f->csec);
			section *const s = &f->sec[f->nsec++];
			memset(s, 0, sizeof *s);
			u32 const t0 = f->ntok;
			if (!tokenise(f, a + 1, colon, line, err, err_size)) {
				return false;
			}
			if (f->ntok != t0 + 1) {
				snprintf(err, err_size, "%s:%u: a section's name is one word", f->name, line); return false;
			}
			s->name = t0;
			s->col_first = f->ntok;
			if (colon < close && !tokenise(f, colon + 1, close, line, err, err_size)) {
				return false;
			}
			s->cols = f->ntok - s->col_first;
			if (colon < close && !s->cols) {
				snprintf(err, err_size, "%s:%u: a table without its columns", f->name, line); return false;
			}
			s->item_first = f->nit;
		} else {
			u32 const t0 = f->ntok;
			/* a key line: "key = values"; the '=' is a token of its own or stuck to the key */
			u32 eq = a;
			while (eq < b && f->buf[eq] != '=' && f->buf[eq] != '#' && f->buf[eq] != '"') {
				eq++;
			}
			bool const kv = eq < b && f->buf[eq] == '=';
			if (kv) {
				if (!tokenise(f, a, eq, line, err, err_size)) {
					return false;
				}
				if (f->ntok != t0 + 1) {
					snprintf(err, err_size, "%s:%u: a key is one word", f->name, line); return false;
				}
				if (!tokenise(f, eq + 1, b, line, err, err_size)) {
					return false;
				}
			} else if (!tokenise(f, a, b, line, err, err_size)) {
				return false;
			}
			if (f->ntok > t0) {
				if (!f->nsec) {
					snprintf(err, err_size, "%s:%u: a line before any section", f->name, line); return false;
				}
				section *const s = &f->sec[f->nsec - 1];
				if (kv == (s->cols > 0)) {
					snprintf(err, err_size, s->cols ? "%s:%u: a table's row cannot be a key" : "%s:%u: a key = values line is required", f->name, line);
					return false;
				}
				if (s->cols && f->ntok - t0 != s->cols) {
					snprintf(err, err_size, "%s:%u: %u values for %u columns", f->name, line, f->ntok - t0, s->cols);
					return false;
				}
				GROW(f->it, f->nit, f->cit);
				f->it[f->nit++] = (item){ line, t0, f->ntok - t0 };
				s->items++;
			}
		}
		p = e + 1;
	}
	return true;
}

bdat *bdat_parse(char const *const text, size_t const n, char const *const name, char *const err, size_t const err_size)
{
	if (err_size) {
		err[0] = 0;
	}
	bdat *const f = calloc(1, sizeof *f);
	if (!f) {
		return NULL;
	}
	snprintf(f->name, sizeof f->name, "%s", name ? name : "?");
	f->buf = malloc(n + 1);
	if (!f->buf) {
		free(f); return NULL;
	}
	memcpy(f->buf, text, n);
	f->buf[n] = 0;
	if (!parse(f, n, err, err_size)) {
		if (err_size && !err[0]) {
			snprintf(err, err_size, "%s: out of memory", f->name);
		}
		bdat_free(f); return NULL;
	}
	return f;
}

bdat *bdat_load(char const *const path, char *const err, size_t const err_size)
{
	if (err_size) {
		err[0] = 0;
	}
	blob b;
	if (!blob_read_file(&b, path)) {
		return NULL;
	}
	bdat *const f = bdat_parse((char const *)b.data, b.size, path, err, err_size);
	blob_free(&b);
	return f;
}

void bdat_free(bdat *const f)
{
	if (!f) {
		return;
	}
	free(f->buf);
	free(f->tok);
	free(f->it);
	free(f->sec);
	free(f);
}

static bool tok_is(bdat const *const f, u32 const t, char const *const s)
{
	size_t n = strlen(s);
	return f->tok[t].len == n && !memcmp(f->buf + f->tok[t].start, s, n);
}

int bdat_section(bdat const *const f, char const *const name)
{
	for (u32 i = 0; f && i < f->nsec; i++) {
		if (tok_is(f, f->sec[i].name, name)) {
			return (int)i;
		}
	}
	return -1;
}

int bdat_section_next(bdat const *const f, int const after, char const *const name)
{
	for (u32 i = after < 0 ? 0 : (u32)after + 1; f && i < f->nsec; i++) {
		if (tok_is(f, f->sec[i].name, name)) {
			return (int)i;
		}
	}
	return -1;
}

int bdat_columns(bdat const *const f, int const sec) { return f && sec >= 0 && (u32)sec < f->nsec ? (int)f->sec[sec].cols : 0; }

int bdat_column(bdat const *const f, int const sec, char const *const name)
{
	for (int c = 0; c < bdat_columns(f, sec); c++) {
		if (tok_is(f, f->sec[sec].col_first + (u32)c, name)) {
			return c;
		}
	}
	return -1;
}

static item const *key_item(bdat const *const f, int const sec, char const *const key)
{
	if (!f || sec < 0 || (u32)sec >= f->nsec || f->sec[sec].cols) {
		return NULL;
	}
	section const *const s = &f->sec[sec];
	for (u32 i = 0; i < s->items; i++) {
		item const *const it = &f->it[s->item_first + i];
		if (tok_is(f, it->first, key)) {
			return it;
		}
	}
	return NULL;
}

bool bdat_has(bdat const *const f, int const sec, char const *const key) { return key_item(f, sec, key) != NULL; }

int bdat_ints(bdat const *f, int sec, char const *key, s64 *out, int max)
{
	item const *const it = key_item(f, sec, key);
	if (!it) {
		return -1;
	}
	int n = 0;
	for (u32 k = 1; k < it->count && n < max; k++) {
		token const *const t = &f->tok[it->first + k];
		if (!t->is_int) {
			return -1;
		}
		out[n++] = t->value;
	}
	return n;
}

s64 bdat_int(bdat const *const f, int const sec, char const *const key, s64 const fallback)
{
	s64 v;
	return bdat_ints(f, sec, key, &v, 1) == 1 ? v : fallback;
}

bool bdat_text(bdat const *const f, int const sec, char const *const key, char *const out, size_t const n)
{
	item const *const it = key_item(f, sec, key);
	if (!it || it->count < 2 || !n) {
		return false;
	}
	token const *const t = &f->tok[it->first + 1];
	size_t const len = t->len < n - 1 ? t->len : n - 1;
	memcpy(out, f->buf + t->start, len);
	out[len] = 0;
	return true;
}

bool bdat_text_at(bdat const *const f, int const sec, char const *const key, int const i, char *const out, size_t n)
{
	item const *const it = key_item(f, sec, key);
	if (!it || i < 0 || (u32)i + 1 >= it->count || !n) {
		return false;
	}
	token const *const t = &f->tok[it->first + 1 + (u32)i];
	size_t const len = t->len < n - 1 ? t->len : n - 1;
	memcpy(out, f->buf + t->start, len);
	out[len] = 0;
	return true;
}

int bdat_count(bdat const *const f, int const sec, char const *const key)
{
	item const *const it = key_item(f, sec, key);
	return it ? (int)it->count - 1 : -1;
}

int bdat_keys(bdat const *const f, int const sec)
{
	return f && sec >= 0 && (u32)sec < f->nsec && !f->sec[sec].cols ? (int)f->sec[sec].items : 0;
}

bool bdat_key_name(bdat const *const f, int const sec, int const i, char *const out, size_t n)
{
	if (i < 0 || i >= bdat_keys(f, sec) || !n) {
		return false;
	}
	token const *const t = &f->tok[f->it[f->sec[sec].item_first + (u32)i].first];
	size_t const len = t->len < n - 1 ? t->len : n - 1;
	memcpy(out, f->buf + t->start, len);
	out[len] = 0;
	return true;
}

int bdat_key_ints(bdat const *f, int sec, int i, s64 *out, int max)
{
	if (i < 0 || i >= bdat_keys(f, sec)) {
		return -1;
	}
	item const *const it = &f->it[f->sec[sec].item_first + (u32)i];
	int n = 0;
	for (u32 k = 1; k < it->count && n < max; k++) {
		token const *const t = &f->tok[it->first + k];
		if (!t->is_int) {
			return -1;
		}
		out[n++] = t->value;
	}
	return n;
}

int bdat_rows(bdat const *const f, int const sec) { return bdat_columns(f, sec) ? (int)f->sec[sec].items : 0; }

int bdat_row_ints(bdat const *f, int sec, int row, s64 *out, int max)
{
	if (row < 0 || row >= bdat_rows(f, sec)) {
		return -1;
	}
	item const *const it = &f->it[f->sec[sec].item_first + (u32)row];
	int n = 0;
	for (u32 k = 0; k < it->count && n < max; k++) {
		token const *const t = &f->tok[it->first + k];
		if (!t->is_int) {
			return -1;
		}
		out[n++] = t->value;
	}
	return n;
}

bool bdat_row_text(bdat const *const f, int const sec, int const row, int const col, char *const out, size_t const n)
{
	if (row < 0 || row >= bdat_rows(f, sec) || col < 0 || col >= bdat_columns(f, sec) || !n) {
		return false;
	}
	token const *const t = &f->tok[f->it[f->sec[sec].item_first + (u32)row].first + (u32)col];
	size_t const len = t->len < n - 1 ? t->len : n - 1;
	memcpy(out, f->buf + t->start, len);
	out[len] = 0;
	return true;
}

int bdat_row_line(bdat const *const f, int const sec, int const row)
{
	if (row < 0 || row >= bdat_rows(f, sec)) {
		return 0;
	}
	return (int)f->it[f->sec[sec].item_first + (u32)row].line;
}

int bdat_key_line(bdat const *const f, int const sec, char const *const key)
{
	item const *const it = key_item(f, sec, key);
	return it ? (int)it->line : 0;
}

void bdat_fail(bdat const *const f, int const line, char *const err, size_t const err_size, char const *const msg)
{
	if (!err_size || err[0]) {
		return;
	}
	if (line > 0) {
		snprintf(err, err_size, "%s:%d: %s", f ? f->name : "?", line, msg);
	} else {
		snprintf(err, err_size, "%s: %s", f ? f->name : "?", msg);
	}
}

int bdat_sections(bdat const *const f) { return f ? (int)f->nsec : 0; }

bool bdat_section_name(bdat const *const f, int const sec, char *const out, size_t const n)
{
	if (!f || sec < 0 || (u32)sec >= f->nsec || !n) {
		return false;
	}
	token const *const t = &f->tok[f->sec[sec].name];
	size_t const len = t->len < n - 1 ? t->len : n - 1;
	memcpy(out, f->buf + t->start, len);
	out[len] = 0;
	return true;
}

int bdat_key_count(bdat const *const f, int const sec, int const i)
{
	if (i < 0 || i >= bdat_keys(f, sec)) {
		return -1;
	}
	return (int)f->it[f->sec[sec].item_first + (u32)i].count - 1;
}

static int value_of(bdat const *const f, token const *const t, s64 *const num, char *const out, size_t const n)
{
	if (num) {
		*num = t->value;
	}
	if (out && n) {
		size_t const len = t->len < n - 1 ? t->len : n - 1;
		memcpy(out, f->buf + t->start, len);
		out[len] = 0;
	}
	return t->is_int ? BDAT_INT : t->quoted ? BDAT_STRING : BDAT_WORD;
}

int bdat_key_value(bdat const *const f, int const sec, int const i, int const j, s64 *const num, char *const out, size_t const n)
{
	int const c = bdat_key_count(f, sec, i);
	if (j < 0 || j >= c) {
		return BDAT_NONE;
	}
	return value_of(f, &f->tok[f->it[f->sec[sec].item_first + (u32)i].first + 1 + (u32)j], num, out, n);
}

int bdat_row_value(bdat const *const f, int const sec, int const row, int const col, s64 *const num, char *const out, size_t const n)
{
	if (row < 0 || row >= bdat_rows(f, sec) || col < 0 || col >= bdat_columns(f, sec)) {
		return BDAT_NONE;
	}
	return value_of(f, &f->tok[f->it[f->sec[sec].item_first + (u32)row].first + (u32)col], num, out, n);
}

int bdat_item_line(bdat const *const f, int const sec, int const i)
{
	if (!f || sec < 0 || (u32)sec >= f->nsec || i < 0 || (u32)i >= f->sec[sec].items) {
		return 0;
	}
	return (int)f->it[f->sec[sec].item_first + (u32)i].line;
}

bool bdat_column_name(bdat const *const f, int const sec, int const col, char *const out, size_t const n)
{
	if (col < 0 || col >= bdat_columns(f, sec) || !n) {
		return false;
	}
	token const *const t = &f->tok[f->sec[sec].col_first + (u32)col];
	size_t const len = t->len < n - 1 ? t->len : n - 1;
	memcpy(out, f->buf + t->start, len);
	out[len] = 0;
	return true;
}
