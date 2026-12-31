/* translate.c — the port's own text in the disc's language. */
#include "translate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../format/lang.h"
#include "../script/page.h"

#define SLOTS 4096u   /* a power of two; the port has a few hundred strings */

typedef struct { char *key; char *text; } slot;   /* text NULL: a string seen without a translation */

static slot *g_tab;
static bool g_record;
/* The sentences (lang/<letter>_text.txt: the help box, the disc window), kept as written: mixed case, UTF-8 accents. */
static slot *g_sent;

static u32 hash(char const *s)
{
	u32 h = 2166136261u;
	for (; *s; s++) {
		h = (h ^ (u8)*s) * 16777619u;
	}
	return h;
}

static slot *find_in(slot *const tab, char const *const key, bool const insert)
{
	if (!tab) {
		return NULL;
	}
	u32 i = hash(key) & (SLOTS - 1);
	for (u32 n = 0; n < SLOTS; n++, i = (i + 1) & (SLOTS - 1)) {
		slot *const s = &tab[i];
		if (!s->key) {
			return insert ? s : NULL;
		}
		if (!strcmp(s->key, key)) {
			return s;
		}
	}
	return NULL;
}

static slot *find(char const *const key, bool const insert)
{
	if (!g_tab) {
		return NULL;
	}
	u32 i = hash(key) & (SLOTS - 1);
	for (u32 n = 0; n < SLOTS; n++, i = (i + 1) & (SLOTS - 1)) {
		slot *const s = &g_tab[i];
		if (!s->key) {
			return insert ? s : NULL;
		}
		if (!strcmp(s->key, key)) {
			return s;
		}
	}
	return NULL;
}

static char *dup(char const *s, size_t const n)
{
	char *p = bust_alloc(n + 1);
	if (p) {
		memcpy(p, s, n); p[n] = 0;
	}
	return p;
}

/* A translator's text to the font's: UTF-8 accented letters become the upper-case letter with the font's accent code after
 * it (acute `}`, diaeresis `~`, grave `` ` ``, and circumflex `^`, tilde `{`, cedilla `|`: the overlay glyphs of
 * the disc's menu font, font 2, read from its sheet); sharp s is SS; the Spanish inverted marks are dropped; ASCII is
 * upper-cased but a printf conversion (`%d`, `%s`, `%5.1f`: the caller formats with the text), which stays as written.
 * The disc's own codes pass through. */
static char const *const latin1[32] = {   /* U+00C0..U+00DF; U+00E0..U+00FF are these lower-cased */
	"A`", "A}", "A^", "A{", "A~", "A", "AE", "C|", "E`", "E}", "E^", "E~", "I`", "I}", "I^", "I~",
	"D", "N{", "O`", "O}", "O^", "O{", "O~", "", "O", "U`", "U}", "U^", "U~", "Y", "P", "SS",
};

static void normalise(char *const dst, size_t const n, char const *const src)
{
	size_t o = 0;
	for (u8 const *p = (u8 const *)src; *p && o + 3 < n;) {
		if (*p == '%' && p[1]) {   /* a conversion: its flags, width and precision, then its letter, as written */
			dst[o++] = (char)*p++;
			while (*p && strchr("-+ #0123456789.", *p) && o + 3 < n) {
				dst[o++] = (char)*p++;
			}
			if (*p && *p < 0x80 && o + 3 < n) {
				dst[o++] = (char)*p++;
			}
			continue;
		}
		if (*p < 0x80) {
			dst[o++] = (*p >= 'a' && *p <= 'z') ? (char)(*p - 32) : (char)*p; p++; continue;
		}
		if ((p[0] == 0xc2 || p[0] == 0xc3) && (p[1] & 0xc0) == 0x80) {
			u32 cp = ((u32)(p[0] & 3) << 6) | (p[1] & 0x3f);
			p += 2;
			if (cp == 0xff) {
				dst[o++] = 'Y'; continue;
			}
			if (cp >= 0xe0 && cp != 0xf7) {
				cp -= 0x20;   /* lower case: its upper */
			}
			if (cp >= 0xc0 && cp <= 0xdf) {
				for (char const *s = latin1[cp - 0xc0]; *s; s++) {
					dst[o++] = *s;
				}
			}
			continue;   /* the inverted marks and anything else outside Latin-1's letters: dropped */
		}
		p++;   /* another multi-byte character: skipped, its continuation bytes with it */
		while ((*p & 0xc0) == 0x80) {
			p++;
		}
	}
	dst[o] = 0;
}

static void ensure(void)
{
	if (!g_tab) {
		g_tab = bust_calloc(SLOTS, sizeof(slot));
	}
}

static void free_tab(slot *t);

/* lang/<letter>_text.txt into the sentence table, each text as written */
static int load_sentences(char const *const scripts_dir)
{
	char path[1100];
	snprintf(path, sizeof path, "%s/lang/%c_text.txt", scripts_dir, bust_lang_text_letter() | 0x20);
	FILE *const f = fopen(path, "r");
	if (!f) {
		return 0;
	}
	if (!g_sent) {
		g_sent = calloc(SLOTS, sizeof(slot));
	}
	int count = 0;
	char line[1024];
	while (g_sent && fgets(line, sizeof line, f)) {
		size_t const n = strcspn(line, "\r\n");
		line[n] = 0;
		if (!n || line[0] == '#') {
			continue;
		}
		char *const eq = strchr(line, '=');
		if (!eq || eq == line || !eq[1]) {
			continue;
		}
		*eq = 0;
		slot *const e = find_in(g_sent, line, true);
		if (!e) {
			break;
		}
		if (!e->key) {
			e->key = dup(line, strlen(line));
		}
		bust_free(e->text);
		e->text = dup(eq + 1, strlen(eq + 1));
		count++;
	}
	fclose(f);
	return count;
}

char const *bust_tr_sentence(char const *const s)
{
	slot const *const e = s && *s ? find_in(g_sent, s, false) : NULL;
	return e && e->text ? e->text : s;
}

char const *bust_tr_id(char const *const id, char const *const english)
{
	slot const *const e = id && *id ? find_in(g_sent, id, false) : NULL;
	return e && e->text ? e->text : english;
}

int bust_tr_load(char const *const scripts_dir)
{
	if (bust_lang_text_letter() == 'E' || !scripts_dir) {
		return 0;
	}
	load_sentences(scripts_dir);
	char path[1100];
	snprintf(path, sizeof path, "%s/lang/%c.txt", scripts_dir, bust_lang_text_letter() | 0x20);
	FILE *const f = fopen(path, "r");
	if (!f) {
		return 0;
	}
	ensure();
	int count = 0;
	char line[512];
	while (g_tab && fgets(line, sizeof line, f)) {
		size_t const n = strcspn(line, "\r\n");
		line[n] = 0;
		if (!n || line[0] == '#') {
			continue;
		}
		char *const eq = strchr(line, '=');
		if (!eq || eq == line || !eq[1]) {
			continue;   /* no text: untranslated */
		}
		slot *const s = find((*eq = 0, line), true);
		if (!s) {
			break;
		}
		if (!s->key) {
			s->key = dup(line, strlen(line));
		}
		bust_free(s->text);
		char text[512];
		if (bust_lang_text_letter() == 'J') {
			snprintf(text, sizeof text, "%s", eq + 1);   /* Japanese: as written (DotGothic16 draws it) */
		} else {
			normalise(text, sizeof text, eq + 1);
		}
		s->text = text[0] ? dup(text, strlen(text)) : NULL;
		count++;
	}
	fclose(f);
	return count;
}

char const *bust_tr(char const *const s)
{
	if (!s || !*s) {
		return s;
	}
	if (!g_tab) {
		if (!g_record) {
			return s;
		}
		ensure();
	}
	slot const *const e = find(s, false);
	if (e) {
		return e->text ? e->text : s;
	}
	if (g_record) {
		size_t letters = 0;
		for (char const *p = s; p[0] && p[1]; p++) {
			if (p[0] >= 'A' && p[0] <= 'Z' && p[1] >= 'A' && p[1] <= 'Z') {
				letters++;
			}
		}
		slot *const n = letters ? find(s, true) : NULL;
		if (n && !n->key) {
			n->key = dup(s, strlen(s));
		}
	}
	return s;
}

char const *bust_tr_plain(char const *const s)
{
	static char buf[4][96];
	static int next;
	char const *const t = bust_tr(s);
	if (!t || t == s || (unsigned char)t[0] >= 0x80) {   /* English, or Japanese's UTF-8 */
		return t;
	}
	char *const out = buf[next++ & 3];
	size_t n = 0;
	for (char const *p = t; *p && n + 1 < sizeof buf[0]; p++) {
		if ((*p == '}' || *p == '~' || *p == '`') && n > 0) {
			continue;   /* an accent's code, after its letter */
		}
		out[n++] = *p;
	}
	out[n] = 0;
	return out;
}

void bust_tr_record(bool const on) { g_record = on; }

bool bust_tr_dump(char const *const path)
{
	FILE *const f = fopen(path, "w");
	if (!f) {
		return false;
	}
	fprintf(f, "# Strings the port asked for with no translation: KEY=TEXT (fill in the text after the =).\n");
	for (u32 i = 0; g_tab && i < SLOTS; i++) {
		if (g_tab[i].key && !g_tab[i].text) {
			fprintf(f, "%s=\n", g_tab[i].key);
		}
	}
	return fclose(f) == 0;
}

static void free_tab(slot *const t)
{
	for (u32 i = 0; t && i < SLOTS; i++) {
		bust_free(t[i].key); bust_free(t[i].text);
	}
	bust_free(t);
}

/* The tables the last language changes replaced, the newest first: a text they handed out may still be held for the change
 * that replaces it, so a table goes two changes after its own, or at bust_tr_free. */
enum { RETIRED_MAX = 2 };
static slot *g_retired[RETIRED_MAX];

int bust_tr_reload(char const *const scripts_dir)
{
	if (g_tab) {
		free_tab(g_retired[RETIRED_MAX - 1]);
		memmove(g_retired + 1, g_retired, (RETIRED_MAX - 1) * sizeof *g_retired);
		g_retired[0] = g_tab;
	}
	g_tab = NULL;
	free_tab(g_sent);   /* the sentences are copied where they are drawn */
	g_sent = NULL;
	return bust_tr_load(scripts_dir);
}

void bust_tr_free(void)
{
	free_tab(g_tab);
	g_tab = NULL;
	free_tab(g_sent);
	g_sent = NULL;
	for (int i = 0; i < RETIRED_MAX; i++) {
		free_tab(g_retired[i]);
		g_retired[i] = NULL;
	}
}

char const *bust_tr_text(char const *const id) { return bust_tr(bust_text(id)); }
