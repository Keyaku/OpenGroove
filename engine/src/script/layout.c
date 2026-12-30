/* layout.c — see layout.h. */
#include "layout.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../app/ui_tree.h"
#include "../format/lang.h"
#include "../game/region.h"
#include "../gfx/gfx.h"
#include "bdat.h"
#include "content.h"
#include "menu.h"

enum { SLOTS = 1024 };   /* a power of two, well over the names the screens read */

typedef struct {
	char name[48];
	s16 v[BUST_LAY_MAX];
	u8 n, anchor;
	bool found;
} slot;

/* The cache: a name's bucket holds its slot's number + 1 (0: empty); the slots come in blocks of SLAB as names are first
 * read (a screen's names are a fraction of the buckets), kept through a reset. */
enum { SLAB = 16 };
static u16 g_bucket[SLOTS];
static slot *g_slab[SLOTS / SLAB];
static int g_slots;
static int g_stamp = -1;   /* the edition, the content generation and the language the cache was filled under */

void bust_lay_reset(void)
{
	memset(g_bucket, 0, sizeof g_bucket);
	g_slots = 0;
	g_stamp = -1;
}

/* The next slot, zeroed; NULL without memory. */
static slot *slot_new(void)
{
	if (g_slots >= SLOTS) {
		return NULL;
	}
	slot **const slab = &g_slab[g_slots / SLAB];
	if (!*slab) {
		*slab = bust_alloc(SLAB * sizeof(slot));
	}
	if (!*slab) {
		return NULL;
	}
	slot *const s = &(*slab)[g_slots % SLAB];
	memset(s, 0, sizeof *s);
	g_slots++;
	return s;
}

static int stamp_now(void)
{
	return ((bust_content_generation() & 0xfffff) << 8) | ((int)bust_region_get() << 4) | bust_lang();
}

static u32 hash(char const *s)
{
	u32 h = 2166136261u;
	for (; *s; s++) {
		h = (h ^ (u8)*s) * 16777619u;
	}
	return h;
}

static int anchor_of(char const *w)
{
	int a = 0;
	for (; *w; w++) {
		switch (*w) {
		case 'c': break;
		case 'l': a |= BUST_LAY_X_L; break;
		case 'r': a |= BUST_LAY_X_R; break;
		case 't': a |= BUST_LAY_Y_T; break;
		case 'b': a |= BUST_LAY_Y_B; break;
		default: return -1;
		}
	}
	return a;
}

/* `key` (or its edition's `key@REGION`) of section `sec` in one file, into s; false when the file lacks both */
static bool read_file(char const *const file, char const *const sec, char const *const key, slot *const s)
{
	bdat const *const f = bust_data_file(file);
	if (!f) {
		return false;
	}
	char k[64];
	snprintf(k, sizeof k, "%s@%s", key, bust_region_name(bust_region_get()));
	/* the section may be split in several (each [screen] block of the file): the first that has the key */
	int si = -1;
	char const *use = NULL;
	for (int at = bdat_section_next(f, -1, sec); at >= 0; at = bdat_section_next(f, at, sec)) {
		if (use) {
			break;
		}
		if (bdat_has(f, at, k)) {
			si = at; use = k;
		}
	}
	for (int at = bdat_section_next(f, -1, sec); at >= 0; at = bdat_section_next(f, at, sec)) {
		if (use) {
			break;
		}
		if (bdat_has(f, at, key)) {
			si = at; use = key;
		}
	}
	if (!use) {
		return false;
	}
	int const count = bdat_count(f, si, use);
	s->n = 0;
	s->anchor = 0;
	for (int i = 0; i < count && s->n < BUST_LAY_MAX; i++) {
		char t[32];
		if (!bdat_text_at(f, si, use, i, t, sizeof t)) {
			break;
		}
		char *end;
		long const v = strtol(t, &end, 0);
		if (*end) {
			int const a = i == 0 ? anchor_of(t) : -1;
			if (a < 0) {
				bust_errorf("layout: %s [%s] %s: \"%s\" is not a number\n", file, sec, use, t); break;
			}
			s->anchor = (u8)a;
			continue;
		}
		s->v[s->n++] = (s16)v;
	}
	return true;
}

static slot *lookup(char const *const name, bool const quiet)
{
	int const now = stamp_now();
	if (now != g_stamp) {
		bust_lay_reset(); g_stamp = now;
	}
	u32 h = hash(name) & (SLOTS - 1);
	for (int probe = 0; probe < SLOTS; probe++, h = (h + 1) & (SLOTS - 1)) {
		if (g_bucket[h]) {
			slot *const old = &g_slab[(g_bucket[h] - 1) / SLAB][(g_bucket[h] - 1) % SLAB];
			if (!strcmp(old->name, name)) {
				return old;
			}
			continue;
		}
		slot *const s = slot_new();
		if (!s) {
			return NULL;
		}
		g_bucket[h] = (u16)g_slots;
		snprintf(s->name, sizeof s->name, "%s", name);
		char sec[48];
		char const *const dot = strchr(name, '.');
		if (!dot || dot - name >= (long)sizeof sec) {
			return s;
		}
		memcpy(sec, name, (size_t)(dot - name));
		sec[dot - name] = 0;
		/* the art set's own file, then the international one */
		s->found = (bust_art_ja() && read_file("layout/ja", sec, dot + 1, s)) || read_file("layout/intl", sec, dot + 1, s);
		if (!s->found && !quiet) {
			bust_warnf("layout: no %s in scripts/data/layout\n", name);
		}
		return s;
	}
	return NULL;
}

s16 const *bust_lay(char const *const name, int *const n)
{
	slot const *const s = lookup(name, false);
	if (n) {
		*n = s && s->found ? s->n : 0;
	}
	return s && s->found ? s->v : NULL;
}

s16 const *bust_layv(char const *const name)
{
	static s16 const zero[BUST_LAY_MAX];
	s16 const *const v = bust_lay(name, NULL);
	return v ? v : zero;
}

s16 const *bust_layvf(char const *const fmt, ...)
{
	char name[48];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(name, sizeof name, fmt, ap);
	va_end(ap);
	return bust_layv(name);
}

int bust_lay_i(char const *const name, int const i)
{
	int n;
	s16 const *const v = bust_lay(name, &n);
	return v && i >= 0 && i < n ? v[i] : 0;
}

s16 const *bust_lay_quiet(char const *const name, int *const n)
{
	slot const *const s = lookup(name, true);
	if (n) {
		*n = s && s->found ? s->n : 0;
	}
	return s && s->found ? s->v : NULL;
}

int bust_lay_anchor(char const *const name)
{
	slot const *const s = lookup(name, false);
	return s && s->found ? s->anchor : 0;
}

s16 const *bust_layf(int *const n, char const *const fmt, ...)
{
	char name[48];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(name, sizeof name, fmt, ap);
	va_end(ap);
	return bust_lay(name, n);
}

bust_lay_frame bust_lay_frame_make(int const w, int const top, int const bottom)
{
	/* the frame from line 0: the composition centred in it (in the row's flow), and floating at its left and right edges;
	 * the view (top to bottom) floating in it, with the composition at its top and its bottom */
	enum { FRAME_BOXES = 7 };
	bust_ui_box box[FRAME_BOXES];
	bust_ui_tree t;
	bust_ui_tree_begin(&t, box, FRAME_BOXES);
	bust_ui_box const comp = { .size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED), .min_w = 512, .min_h = BUST_GFX_HEIGHT, .role = "frame.composition" };
	bust_ui_box side = comp, edge = comp;
	side.floating = edge.floating = BUST_UI_ON_PARENT;
	int mid = -1, left = -1, right = -1, upper = -1, lower = -1;
	BUST_UI_BOX(&t, { .dir = BUST_UI_ROW, .align_x = BUST_UI_CENTRE, .role = "frame" }) {
		mid = bust_ui_leaf(&t, comp);
		side.anchor = BUST_UI_ANCHOR(0, 0);
		left = bust_ui_leaf(&t, side);
		side.anchor = BUST_UI_ANCHOR(2, 0);
		right = bust_ui_leaf(&t, side);
		BUST_UI_BOX(&t, { .size = BUST_UI_SIZE(BUST_UI_FILL, BUST_UI_FIXED), .min_h = (s16)(bottom - top), .floating = BUST_UI_ON_PARENT, .fy = (s16)top, .role = "frame.view" }) {
			edge.anchor = BUST_UI_ANCHOR(0, 0);
			upper = bust_ui_leaf(&t, edge);
			edge.anchor = BUST_UI_ANCHOR(0, 2);
			lower = bust_ui_leaf(&t, edge);
		}
	}
	bust_ui_tree_run(&t, 0, 0, w, BUST_GFX_HEIGHT);
	return (bust_lay_frame){ w, top, bottom, { box[mid].x, box[left].x, box[right].x }, { box[mid].y, box[upper].y, box[lower].y } };
}

bust_lay_frame bust_lay_frame_of(struct bust_renderer *const r)
{
	return bust_lay_frame_make(bust_gfx_width(r), bust_gfx_view_top(r), bust_gfx_view_bottom(r));
}

int bust_lay_ax(int const anchor, int const x, bust_lay_frame const *const f)
{
	return x + f->x[anchor & BUST_LAY_X_L ? 1 : anchor & BUST_LAY_X_R ? 2 : 0];
}

int bust_lay_ay(int const anchor, int const y, bust_lay_frame const *const f)
{
	return y + f->y[anchor & BUST_LAY_Y_T ? 1 : anchor & BUST_LAY_Y_B ? 2 : 0];
}

int bust_lay_x(char const *const name, int const i, bust_lay_frame const *const f)
{
	return bust_lay_ax(bust_lay_anchor(name), bust_lay_i(name, i), f);
}

int bust_lay_y(char const *const name, int const i, bust_lay_frame const *const f)
{
	return bust_lay_ay(bust_lay_anchor(name), bust_lay_i(name, i), f);
}
