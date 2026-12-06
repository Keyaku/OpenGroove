/* ui_tree.c — see ui_tree.h. */
#include "ui_tree.h"

#include <string.h>

void bust_ui_tree_begin(bust_ui_tree *const t, bust_ui_box *const buf, int const max)
{
	*t = (bust_ui_tree){ .box = buf, .max = max, .open = -1 };
}

int bust_ui_open(bust_ui_tree *const t, bust_ui_box const cfg)
{
	if (t->lost || t->count >= t->max) {
		t->full = true;
		t->lost++;   /* opened past the end: its close only counts back */
		return -1;
	}
	int const i = t->count++;
	bust_ui_box *const b = &t->box[i];
	*b = cfg;
	b->parent = (s16)t->open;
	b->child = b->next = b->last = -1;
	if (t->open >= 0) {
		bust_ui_box *const p = &t->box[t->open];
		if (p->last >= 0) {
			t->box[p->last].next = (s16)i;
		} else {
			p->child = (s16)i;
		}
		p->last = (s16)i;
	}
	t->open = i;
	return i;
}

void bust_ui_close(bust_ui_tree *const t)
{
	if (t->lost) {
		t->lost--;
	} else if (t->open >= 0) {
		t->open = t->box[t->open].parent;
	}
}

int bust_ui_leaf(bust_ui_tree *const t, bust_ui_box const cfg)
{
	int const i = bust_ui_open(t, cfg);
	bust_ui_close(t);
	return i;
}

/* ── Measure ──────────────────────────────────────────────────────────────── */

static bool row(bust_ui_box const *const b) { return b->dir == BUST_UI_ROW; }
static int max_of(int const a, int const b) { return a > b ? a : b; }

/* Box i's size from its children (each measured before it: they come after it). `wide` holds each set's widest. */
static void measure(bust_ui_box *const box, int const i, s16 const *const wide)
{
	bust_ui_box *const b = &box[i];
	int along = 0, across = 0, k = 0;
	for (int c = b->child; c >= 0; c = box[c].next) {
		bust_ui_box const *const o = &box[c];
		if (o->floating) {
			continue;
		}
		along += row(b) ? o->w : o->h;
		across = max_of(across, row(b) ? o->h : o->w);
		k++;
	}
	along += k > 1 ? (k - 1) * b->gap : 0;
	int const cw = (row(b) ? along : across) + b->pad[0] + b->pad[1], ch = (row(b) ? across : along) + b->pad[2] + b->pad[3];
	unsigned const rw = BUST_UI_WIDTH(b->size), rh = BUST_UI_HEIGHT(b->size);
	int w = rw == BUST_UI_FIXED ? b->min_w : max_of(cw, b->min_w);
	if (rw == BUST_UI_SHARED && b->share && wide) {
		w = max_of(w, wide[b->share]);
	}
	b->w = (s16)w;
	b->h = (s16)(rh == BUST_UI_FIXED ? b->min_h : max_of(ch, b->min_h));
}

/* ── Arrange ──────────────────────────────────────────────────────────────── */

static int place(int const align, int const room, int const content)
{
	switch (align) {
	case BUST_UI_CENTRE: return (room - content) / 2;
	case BUST_UI_CENTRE_UP: return (room - content + 1) / 2;
	case BUST_UI_MIDDLE: return room / 2 - content / 2;
	case BUST_UI_END: return room - content;
	default: return 0;
	}
}

static s16 *along_of(bust_ui_box *const parent, bust_ui_box *const o) { return row(parent) ? &o->w : &o->h; }
static bool fills_along(bust_ui_box const *const parent, bust_ui_box const *const o)
{
	return (row(parent) ? BUST_UI_WIDTH(o->size) : BUST_UI_HEIGHT(o->size)) == BUST_UI_FILL;
}
static int least_along(bust_ui_box const *const parent, bust_ui_box const *const o) { return row(parent) ? o->min_w : o->min_h; }

/* Gives `spare` to b's children that fill along its direction. More room evens them out from the narrowest: all those at the
 * narrowest size grow to the next size, and so on; less takes from the widest down to their min. What cannot be evened out
 * goes a unit to each of the first. Returns what is left (none unless nothing fills or all are at their min). */
static int share_out(bust_ui_box *const box, bust_ui_box *const b, int spare)
{
	while (spare != 0) {
		bool const grow = spare > 0;
		int edge = 0, next = 0, step = 0x7fff, count = 0;
		bool have_next = false;
		for (int c = b->child; c >= 0; c = box[c].next) {   /* the narrowest (growing) or widest (shrinking) size */
			bust_ui_box *const o = &box[c];
			int const s = *along_of(b, o);
			if (o->floating || !fills_along(b, o) || (!grow && s <= least_along(b, o))) {
				continue;
			}
			if (!count || (grow ? s < edge : s > edge)) {
				edge = s;
			}
			count = 1;
		}
		if (!count) {
			break;
		}
		count = 0;
		for (int c = b->child; c >= 0; c = box[c].next) {   /* how many are there, the size after it, each's floor */
			bust_ui_box *const o = &box[c];
			int const s = *along_of(b, o);
			if (o->floating || !fills_along(b, o) || (!grow && s <= least_along(b, o))) {
				continue;
			}
			if (s == edge) {
				count++;
				if (!grow && s - least_along(b, o) < step) {
					step = s - least_along(b, o);
				}
			} else if (!have_next || (grow ? s < next : s > next)) {
				next = s;
				have_next = true;
			}
		}
		if (have_next) {
			int const gap = grow ? next - edge : edge - next;
			step = gap < step ? gap : step;
		}
		int const want = grow ? spare : -spare;
		int each = step, extra = 0;
		if (step >= 0x7fff || (long)step * count > want) {
			each = want / count;
			extra = want % count;
		}
		for (int c = b->child; c >= 0; c = box[c].next) {
			bust_ui_box *const o = &box[c];
			s16 *const s = along_of(b, o);
			if (o->floating || !fills_along(b, o) || *s != edge || (!grow && *s <= least_along(b, o))) {
				continue;
			}
			int const d = each + (extra > 0);
			extra -= extra > 0;
			*s = (s16)(*s + (grow ? d : -d));
			spare += grow ? -d : d;
		}
	}
	return spare;
}

static void arrange(bust_ui_box *const box, int const i)
{
	bust_ui_box *const b = &box[i];
	int const iw = b->w - b->pad[0] - b->pad[1], ih = b->h - b->pad[2] - b->pad[3];
	int const room = row(b) ? iw : ih, across = row(b) ? ih : iw;
	int used = 0, k = 0, fill = 0;
	for (int c = b->child; c >= 0; c = box[c].next) {
		bust_ui_box *const o = &box[c];
		if (o->floating) {
			continue;
		}
		used += *along_of(b, o);
		fill += fills_along(b, o);
		k++;
	}
	used += k > 1 ? (k - 1) * b->gap : 0;
	int const left = fill ? share_out(box, b, room - used) : room - used;
	int at = (row(b) ? b->x + b->pad[0] : b->y + b->pad[2]) - b->scroll + place(row(b) ? b->align_x : b->align_y, room, room - left);
	int const base = row(b) ? b->y + b->pad[2] : b->x + b->pad[0];
	for (int c = b->child; c >= 0; c = box[c].next) {
		bust_ui_box *const o = &box[c];
		if (o->floating) {
			bust_ui_box const *const p = o->floating == BUST_UI_ON_ROOT ? &box[0] : b;
			if (BUST_UI_WIDTH(o->size) == BUST_UI_FILL) {
				o->w = p->w;
			}
			if (BUST_UI_HEIGHT(o->size) == BUST_UI_FILL) {
				o->h = p->h;
			}
			int const ax = o->anchor % 3, ay = o->anchor / 3;
			o->x = (s16)(p->x + (ax == 1 ? p->w / 2 - o->w / 2 : ax == 2 ? p->w - o->w : 0) + o->fx + o->dx);
			o->y = (s16)(p->y + (ay == 1 ? p->h / 2 - o->h / 2 : ay == 2 ? p->h - o->h : 0) + o->fy + o->dy);
			continue;
		}
		if ((row(b) ? BUST_UI_HEIGHT(o->size) : BUST_UI_WIDTH(o->size)) == BUST_UI_FILL) {
			*(row(b) ? &o->h : &o->w) = (s16)across;
		}
		int const cross = base + place(row(b) ? b->align_y : b->align_x, across, row(b) ? o->h : o->w);
		o->x = (s16)((row(b) ? at : cross) + o->dx);
		o->y = (s16)((row(b) ? cross : at) + o->dy);
		at += *along_of(b, o) + b->gap;
	}
}

bool bust_ui_tree_run(bust_ui_tree *const t, int const x, int const y, int const w, int const h)
{
	if (t->full || t->count == 0) {
		return false;
	}
	bust_ui_box *const box = t->box;
	bool shared = false;
	for (int i = t->count - 1; i >= 0; i--) {
		measure(box, i, NULL);
		shared = shared || (box[i].share && BUST_UI_WIDTH(box[i].size) == BUST_UI_SHARED);
	}
	if (shared) {   /* each set as wide as its widest, then the boxes holding them again */
		s16 wide[256];
		memset(wide, 0, sizeof wide);
		for (int i = 0; i < t->count; i++) {
			if (box[i].share && BUST_UI_WIDTH(box[i].size) == BUST_UI_SHARED && box[i].w > wide[box[i].share]) {
				wide[box[i].share] = box[i].w;
			}
		}
		for (int i = t->count - 1; i >= 0; i--) {
			measure(box, i, wide);
		}
	}
	box[0].x = (s16)(x + box[0].dx);
	box[0].y = (s16)(y + box[0].dy);
	box[0].w = (s16)w;
	box[0].h = (s16)h;
	for (int i = 0; i < t->count; i++) {   /* a parent before its children */
		arrange(box, i);
	}
	return true;
}
