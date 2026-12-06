/* ui_record.c — see ui_record.h. */
#include "ui_record.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static struct { bust_ui_node *buf; int max, *count; } g_rec;
static char g_role[24];
static bool g_centred;
static unsigned g_size;
static int g_clip[2], g_clip_x[2];
unsigned bust_ui_hide;

void bust_ui_set_clip(int const y0, int const y1)
{
	g_clip[0] = y0;
	g_clip[1] = y1;
}

void bust_ui_set_clip_x(int const x0, int const x1)
{
	g_clip_x[0] = x0;
	g_clip_x[1] = x1;
}

void bust_ui_record(bust_ui_node *const buf, int const max, int *const count)
{
	g_rec.buf = buf;
	g_rec.max = max;
	g_rec.count = count;
	if (count) {
		*count = 0;
	}
	g_role[0] = 0;
	g_centred = false;
	g_size = 0;
}

bool bust_ui_recording(void) { return g_rec.buf != NULL; }

void bust_ui_set_role(char const *const widget, char const *const role, bool const centred, unsigned const size)
{
	g_size = size;
	/* "<widget>.<role>", or the widget alone: put together by hand, a style sets it several times a row */
	char const *const w = widget ? widget : role && role[0] ? "row" : "";
	size_t n = strlen(w);
	n = n < sizeof g_role ? n : sizeof g_role - 1;
	memcpy(g_role, w, n);
	if (role && role[0] && n + 1 < sizeof g_role) {
		size_t const m = strlen(role), room = sizeof g_role - n - 2;
		g_role[n++] = '.';
		memcpy(g_role + n, role, m < room ? m : room);
		n += m < room ? m : room;
	}
	g_role[n] = 0;
	g_centred = centred;
}

/* A piece of the last node: of its kind, role and row, and a plate's on its lines starting within it, a mark's side by side
 * with it (an arrowhead's columns, a track's pieces; a thumb over its track is a mark of its own). */
static bool extends_last(bust_ui_kind const kind, char const *const role, int const row, int const x0, int const y0, int const x1, int const y1)
{
	if ((kind != BUST_UI_PLATE && kind != BUST_UI_MARK) || *g_rec.count == 0) {
		return false;
	}
	bust_ui_node const *const p = &g_rec.buf[*g_rec.count - 1];
	if (p->kind != kind || p->row != row || strcmp(p->role, role)) {
		return false;
	}
	if (kind == BUST_UI_PLATE) {
		return p->y0 == y0 && p->y1 == y1 && x0 >= p->x0 && x0 <= p->x1;
	}
	bool const across = (x0 == p->x1 || x1 == p->x0) && y0 < p->y1 && y1 > p->y0;
	bool const down = (y0 == p->y1 || y1 == p->y0) && x0 < p->x1 && x1 > p->x0;
	return across || down;
}

static bool add(bust_ui_kind const kind, char const *role, int const row, int const x0, int const y0, int const x1, int const y1, int const font, int const pal,
	char const *const text, unsigned flags, unsigned size)
{
	bool const shown = !(bust_ui_hide & (1u << kind));
	if (!g_rec.buf) {
		return shown;
	}
	if (!role) {
		role = g_role;
		flags |= kind == BUST_UI_PLATE && g_centred ? BUST_UI_CENTRED : 0u;
		size = kind == BUST_UI_PLATE || kind == BUST_UI_MARK ? g_size : size;
	}
	if (kind == BUST_UI_TEXT) {
		size = BUST_UI_SIZE(BUST_UI_CONTENT, BUST_UI_FIXED);
	} else if (kind == BUST_UI_ICON) {
		size = BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED);
	}
	int top = y0, bottom = y1;
	if (g_clip[1] > g_clip[0] && kind != BUST_UI_TARGET && (y0 < g_clip[0] || y1 > g_clip[1])) {
		top = y0 < g_clip[0] ? g_clip[0] : y0;
		bottom = y1 > g_clip[1] ? g_clip[1] : y1;
		bottom = bottom < top ? top : bottom;
		flags |= BUST_UI_CUT;
	}
	int left = x0, right = x1;
	if (g_clip_x[1] > g_clip_x[0] && kind != BUST_UI_TARGET && (x0 < g_clip_x[0] || x1 > g_clip_x[1])) {
		left = x0 < g_clip_x[0] ? g_clip_x[0] : x0;
		right = x1 > g_clip_x[1] ? g_clip_x[1] : x1;
		right = right < left ? left : right;
		flags |= BUST_UI_CUT;
	}
	if (extends_last(kind, role, row, left, top, right, bottom)) {
		bust_ui_node *const p = &g_rec.buf[*g_rec.count - 1];
		p->x0 = (s16)(left < p->x0 ? left : p->x0);
		p->y0 = (s16)(top < p->y0 ? top : p->y0);
		p->x1 = (s16)(right > p->x1 ? right : p->x1);
		p->y1 = (s16)(bottom > p->y1 ? bottom : p->y1);
		return shown;
	}
	if (*g_rec.count >= g_rec.max) {
		return shown;
	}
	bust_ui_node *const n = &g_rec.buf[(*g_rec.count)++];
	*n = (bust_ui_node){ .x0 = (s16)left, .y0 = (s16)top, .x1 = (s16)right, .y1 = (s16)bottom, .row = (s16)row, .font = (s16)font, .pal = (s16)pal, .parent = -1,
		.child = -1, .next = -1, .kind = (u8)kind, .flags = (u8)flags, .size = (u8)size };
	snprintf(n->role, sizeof n->role, "%s", role);
	if (text) {
		snprintf(n->text, sizeof n->text, "%s", text);
	}
	return shown;
}

bool bust_ui_add(bust_ui_kind const kind, char const *const role, int const row, int const x0, int const y0, int const x1, int const y1, int const font,
	int const pal, char const *const text)
{
	return add(kind, role, row, x0, y0, x1, y1, font, pal, text, 0, kind == BUST_UI_MARK ? BUST_UI_SIZE(BUST_UI_FIXED, BUST_UI_FIXED) : 0u);
}

bool bust_ui_plate(char const *const role, int const row, int const x0, int const y0, int const x1, int const y1, bool const centred, unsigned const size)
{
	return add(BUST_UI_PLATE, role, row, x0, y0, x1, y1, 0, 0, NULL, centred ? BUST_UI_CENTRED : 0u, size);
}

static char const *const g_size_names[BUST_UI_SIZES] = { "", "fixed", "content", "shared", "fill" };
char const *bust_ui_size_name(unsigned const size) { return size < BUST_UI_SIZES ? g_size_names[size] : ""; }
unsigned bust_ui_size_of(char const *const name)
{
	for (unsigned k = 1; name && k < BUST_UI_SIZES; k++) {
		if (!strcmp(name, g_size_names[k])) {
			return k;
		}
	}
	return BUST_UI_UNSET;
}

/* ── The tree ─────────────────────────────────────────────────────────────── */

static int area(bust_ui_node const *const n) { return (n->x1 - n->x0) * (n->y1 - n->y0); }
static bool holds(bust_ui_node const *const p, int const x, int const y) { return x >= p->x0 && x < p->x1 && y >= p->y0 && y < p->y1; }

/* A group at the end of the nodes (its box empty until members grow it); -1 without room. */
static int new_group(bust_ui_node *const nodes, int *const count, int const max, char const *const role, int const row)
{
	if (*count >= max) {
		return -1;
	}
	bust_ui_node *const g = &nodes[*count];
	*g = (bust_ui_node){ .x0 = INT16_MAX, .y0 = INT16_MAX, .x1 = INT16_MIN, .y1 = INT16_MIN, .row = (s16)row, .parent = -1, .child = -1, .next = -1,
		.kind = BUST_UI_GROUP, .size = (u8)BUST_UI_SIZE(BUST_UI_CONTENT, BUST_UI_CONTENT) };
	snprintf(g->role, sizeof g->role, "%s", role);
	return (*count)++;
}

static void grow(bust_ui_node *const g, bust_ui_node const *const n)
{
	if (n->x1 <= n->x0 || n->y1 <= n->y0) {
		return;   /* cut to nothing */
	}
	g->x0 = n->x0 < g->x0 ? n->x0 : g->x0;
	g->y0 = n->y0 < g->y0 ? n->y0 : g->y0;
	g->x1 = n->x1 > g->x1 ? n->x1 : g->x1;
	g->y1 = n->y1 > g->y1 ? n->y1 : g->y1;
}

/* Whether group g is node n's: its row's, or outside the rows its part's (the role's first `len` characters). */
static bool group_is(bust_ui_node const *const g, bust_ui_node const *const n, int const len)
{
	if (g->kind != BUST_UI_GROUP) {
		return false;
	}
	if (n->row >= 0) {
		return g->row == n->row && !strcmp(g->role, "row");
	}
	return g->row < 0 && !strncmp(g->role, n->role, (size_t)len) && !g->role[len];
}

/* Node i's group: its row's, else its role's part before the dot, else the root; made when it is the first. The last group
 * found is tried first: the nodes come a widget at a time. */
static int group_of(bust_ui_node *const nodes, int *const count, int const max, int const root, int *const list, int *const last, int const i)
{
	bust_ui_node const *const n = &nodes[i];
	char const *const dot = strchr(n->role, '.');
	int const len = dot ? (int)(dot - n->role) : 0;
	bool const row = n->row >= 0;
	if (!row && !len) {
		return root;
	}
	if (*last != root && *last != *list && group_is(&nodes[*last], n, len)) {
		return *last;
	}
	for (int k = root + 1; k < *count; k++) {
		if (k != *list && group_is(&nodes[k], n, len)) {
			return *last = k;
		}
	}
	if (row && *list < 0) {
		*list = new_group(nodes, count, max, "list", -1);
		if (*list < 0) {
			return -1;
		}
		nodes[*list].parent = (s16)root;
	}
	char part[24];
	snprintf(part, sizeof part, "%.*s", len, n->role);
	int const g = new_group(nodes, count, max, row ? "row" : part, row ? n->row : -1);
	if (g >= 0) {
		nodes[g].parent = (s16)(row ? *list : root);
		*last = g;
	}
	return g;
}

/* Siblings in reading order: by parent, then down by their middles; then each parent's lines (a node whose middle is under
 * the lowest bottom of its line so far opens the next), and across each line. */
static bust_ui_node const *g_sorted;
static s16 const *g_line;
static int by_middle(void const *const pa, void const *const pb)
{
	int const a = *(s16 const *)pa, b = *(s16 const *)pb;
	bust_ui_node const *const p = &g_sorted[a], *const q = &g_sorted[b];
	int const pm = p->y0 + p->y1, qm = q->y0 + q->y1;
	return p->parent != q->parent ? p->parent - q->parent : pm != qm ? pm - qm : p->x0 != q->x0 ? p->x0 - q->x0 : a - b;
}
static int by_line(void const *const pa, void const *const pb)
{
	int const a = *(s16 const *)pa, b = *(s16 const *)pb;
	return g_line[a] != g_line[b] ? g_line[a] - g_line[b] : g_sorted[a].x0 != g_sorted[b].x0 ? g_sorted[a].x0 - g_sorted[b].x0 : a - b;
}

int bust_ui_link(bust_ui_node *const nodes, int *const count, int const max)
{
	int const n0 = *count;
	/* scratch: each recorded node's group, each plate's next plate of its group, each group's first plate, the order, the
	 * lines */
	s16 *const scratch = malloc(((size_t)n0 * 2 + (size_t)(max - n0) + 2 * (size_t)max) * sizeof *scratch);
	int root = new_group(nodes, count, max, "page", -1);
	if (!scratch || root < 0) {
		free(scratch);
		*count = n0;
		return -1;
	}
	s16 *const group = scratch, *const chain = scratch + n0, *const head = scratch + 2 * n0, *const order = head + (max - n0), *const line = order + max;
	int list = -1, last = root;
	for (int i = 0; i < max - n0; i++) {
		head[i] = -1;
	}
	for (int i = 0; i < n0; i++) {
		nodes[i].child = nodes[i].next = -1;
		if (nodes[i].kind == BUST_UI_TARGET) {
			continue;
		}
		int const g = group_of(nodes, count, max, root, &list, &last, i);
		if (g < 0) {
			free(scratch);
			*count = n0;
			return -1;
		}
		group[i] = (s16)g;
		grow(&nodes[g], &nodes[i]);
		if (nodes[i].kind == BUST_UI_PLATE) {
			chain[i] = head[g - n0];
			head[g - n0] = (s16)i;
		}
	}
	for (int g = *count - 1; g > root; g--) {   /* the rows into the list, the list and the parts into the root */
		grow(&nodes[nodes[g].parent], &nodes[g]);
	}
	for (int g = root; g < *count; g++) {
		if (nodes[g].x1 < nodes[g].x0) {
			nodes[g].x0 = nodes[g].y0 = nodes[g].x1 = nodes[g].y1 = 0;
		}
	}
	/* a target's group: the smallest part or row its centre falls in, else the list, else the root */
	for (int i = 0; i < n0; i++) {
		if (nodes[i].kind != BUST_UI_TARGET) {
			continue;
		}
		int const cx = (nodes[i].x0 + nodes[i].x1) / 2, cy = (nodes[i].y0 + nodes[i].y1) / 2;
		int best = list >= 0 && holds(&nodes[list], cx, cy) ? list : root;
		for (int g = root + 1; g < *count; g++) {
			if (g != list && holds(&nodes[g], cx, cy) && (best == root || best == list || area(&nodes[g]) < area(&nodes[best]))) {
				best = g;
			}
		}
		group[i] = (s16)best;
	}
	/* the parent: the smallest plate of the group holding the centre (a plate: a larger one; a target: one as wide as it, 8
	 * either side, not one it spans with the row), else the group */
	enum { TARGET_SLACK = 16 };
	for (int i = 0; i < n0; i++) {
		bust_ui_node *const n = &nodes[i];
		int const cx = (n->x0 + n->x1) / 2, cy = (n->y0 + n->y1) / 2, own = n->kind == BUST_UI_PLATE ? area(n) : -1;
		int best = -1;
		for (int p = head[group[i] - n0]; p >= 0; p = chain[p]) {
			bust_ui_node const *const q = &nodes[p];
			bool const fits = n->kind != BUST_UI_TARGET || n->x1 - n->x0 <= q->x1 - q->x0 + TARGET_SLACK;
			if (p != i && fits && area(q) > own && holds(q, cx, cy) && (best < 0 || area(q) < area(&nodes[best]))) {
				best = p;
			}
		}
		n->parent = (s16)(best >= 0 ? best : group[i]);
	}
	/* the children in reading order: every node but the root sorted, then each put first under its parent, last to first */
	int k = 0;
	for (int i = 0; i < *count; i++) {
		if (i != root) {
			order[k++] = (s16)i;
		}
	}
	g_sorted = nodes;
	g_line = line;
	qsort(order, (size_t)k, sizeof *order, by_middle);
	for (int j = 0, run = 0; j <= k; j++) {
		if (j < k && j > run && nodes[order[j]].parent == nodes[order[run]].parent) {
			continue;
		}
		if (j > run) {   /* order[run..j) one parent's: its lines, then across each */
			int bottom = nodes[order[run]].y1, at = 0;
			for (int q = run; q < j; q++) {
				bust_ui_node const *const o = &nodes[order[q]];
				if (o->y0 + o->y1 >= 2 * bottom) {
					bottom = o->y1;
					at++;
				}
				bottom = o->y1 > bottom ? o->y1 : bottom;
				line[order[q]] = (s16)at;
			}
			qsort(order + run, (size_t)(j - run), sizeof *order, by_line);
		}
		run = j;
	}
	for (int j = k - 1; j >= 0; j--) {
		bust_ui_node *const n = &nodes[order[j]], *const p = &nodes[n->parent];
		n->next = p->child;
		p->child = order[j];
	}
	free(scratch);
	return root;
}

int bust_ui_next(bust_ui_node const *const nodes, int const under, int i)
{
	if (nodes[i].child >= 0) {
		return nodes[i].child;
	}
	for (; i != under && i >= 0; i = nodes[i].parent) {
		if (nodes[i].next >= 0) {
			return nodes[i].next;
		}
	}
	return -1;
}

int bust_ui_find(bust_ui_node const *const nodes, int const under, int const after, int const kind, char const *const role)
{
	if (under < 0) {
		return -1;
	}
	size_t const len = role ? strlen(role) : 0;
	bool const prefix = len && role[len - 1] == '.';
	for (int i = bust_ui_next(nodes, under, after >= 0 ? after : under); i >= 0; i = bust_ui_next(nodes, under, i)) {
		bust_ui_node const *const n = &nodes[i];
		if ((kind < 0 || n->kind == kind) && (!role || (prefix ? !strncmp(n->role, role, len) : !strcmp(n->role, role)))) {
			return i;
		}
	}
	return -1;
}

int bust_ui_row(bust_ui_node const *const nodes, int const root, int const row)
{
	for (int l = root >= 0 ? nodes[root].child : -1; l >= 0; l = nodes[l].next) {
		if (nodes[l].kind != BUST_UI_GROUP || strcmp(nodes[l].role, "list")) {
			continue;
		}
		for (int r = nodes[l].child; r >= 0; r = nodes[r].next) {
			if (nodes[r].kind == BUST_UI_GROUP && nodes[r].row == row) {
				return r;
			}
		}
	}
	return -1;
}

static void json_string(FILE *const f, char const *const s)
{
	fputc('"', f);
	for (char const *c = s; *c; c++) {
		if (*c == '"' || *c == '\\') {
			fputc('\\', f);
		}
		fputc((unsigned char)*c >= 0x20 ? *c : '?', f);
	}
	fputc('"', f);
}

static char const *const g_kinds[BUST_UI_KINDS] = { "text", "plate", "icon", "mark", "target", "group" };

/* Node i's name among its siblings: a group's role ("row3"), else kind:role, with its place among siblings of that name. */
static void name_of(bust_ui_node const *const nodes, int const i, char *const out, size_t const n)
{
	bust_ui_node const *const d = &nodes[i];
	if (d->kind == BUST_UI_GROUP) {
		if (d->row >= 0) {
			snprintf(out, n, "row%d", d->row);
		} else {
			snprintf(out, n, "%s", d->role);
		}
		return;
	}
	int at = 0, same = 0;
	for (int s = d->parent >= 0 ? nodes[d->parent].child : -1; s >= 0; s = nodes[s].next) {
		if (nodes[s].kind == d->kind && !strcmp(nodes[s].role, d->role)) {
			at = s == i ? same : at;
			same++;
		}
	}
	int const k = snprintf(out, n, "%s:%s", g_kinds[d->kind < BUST_UI_KINDS ? d->kind : 0], d->role);
	if (same > 1 && k > 0 && (size_t)k < n) {
		snprintf(out + k, n - (size_t)k, "[%d]", at);
	}
}

void bust_ui_key(bust_ui_node const *const nodes, int const i, char *const out, size_t const n)
{
	enum { DEEP = 16 };
	int path[DEEP], depth = 0;
	for (int k = i; k >= 0 && nodes[k].parent >= 0 && depth < DEEP; k = nodes[k].parent) {
		path[depth++] = k;
	}
	size_t at = 0;
	out[0] = 0;
	if (!depth) {
		snprintf(out, n, "%s", nodes[i].role);
	}
	while (depth-- > 0 && at < n) {
		char name[48];
		name_of(nodes, path[depth], name, sizeof name);
		int const k = snprintf(out + at, n - at, "%s%s", at ? "/" : "", name);
		at += k > 0 ? (size_t)k : 0;
	}
}

void bust_ui_write_json(FILE *const f, bust_ui_node const *const nodes, int const count, int const root, int const w, int const h, s16 const (*const ink)[4])
{
	fprintf(f, "{\"w\": %d, \"h\": %d, \"root\": %d, \"nodes\": [\n", w, h, root);
	for (int i = 0; i < count; i++) {
		bust_ui_node const *const n = &nodes[i];
		char key[256];
		bust_ui_key(nodes, i, key, sizeof key);
		fprintf(f, "  {\"id\": %d, \"kind\": \"%s\", \"role\": ", i, g_kinds[n->kind < BUST_UI_KINDS ? n->kind : 0]);
		json_string(f, n->role);
		fputs(", \"key\": ", f);
		json_string(f, key);
		fprintf(f, ", \"row\": %d, \"box\": [%d, %d, %d, %d], \"parent\": %d", n->row, n->x0, n->y0, n->x1, n->y1, n->parent);
		if (BUST_UI_WIDTH(n->size) || BUST_UI_HEIGHT(n->size)) {
			fprintf(f, ", \"size\": [\"%s\", \"%s\"]", bust_ui_size_name(BUST_UI_WIDTH(n->size)), bust_ui_size_name(BUST_UI_HEIGHT(n->size)));
		}
		if (n->child >= 0) {
			fputs(", \"children\": [", f);
			for (int c = n->child; c >= 0; c = nodes[c].next) {
				fprintf(f, c == n->child ? "%d" : ", %d", c);
			}
			fputc(']', f);
		}
		if (n->kind == BUST_UI_TEXT) {
			fprintf(f, ", \"font\": %d, \"pal\": %d, \"text\": ", n->font, n->pal);
			json_string(f, n->text);
		} else if (n->kind == BUST_UI_TARGET) {
			fprintf(f, ", \"hit\": %d, \"index\": %d", n->font, n->pal);
		}
		if (n->flags & BUST_UI_CENTRED) {
			fputs(", \"centred\": true", f);
		}
		if (n->flags & BUST_UI_CUT) {
			fputs(", \"cut\": true", f);
		}
		if (ink && ink[i][2] > ink[i][0]) {
			fprintf(f, ", \"ink\": [%d, %d, %d, %d]", ink[i][0], ink[i][1], ink[i][2], ink[i][3]);
		}
		fputs(i + 1 < count ? "},\n" : "}\n", f);
	}
	fputs("]}\n", f);
}
