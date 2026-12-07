/* hit.c — see hit.h. */
#include "hit.h"

#include <string.h>

#include "ui_record.h"

enum { HIT_MAX = 64 };

typedef struct { u8 kind; bool bar; s16 index; s16 x0, y0, x1, y1; } hit;   /* bar: bust_hit_add_bar's */
static hit g_set[2][HIT_MAX];
static int g_count[2], g_draw;
static bool g_hidden;
static bool g_under_prompt;
static int g_drag;
static int g_clip0, g_clip1;   /* bust_hit_set_clip_y */

static int g_wheel;

void bust_hit_begin(void)
{
	g_draw ^= 1;
	g_count[g_draw] = 0;
	g_drag = 0;   /* a drag no list took this frame is dropped */
	g_wheel = 0;  /* and the wheel's notches */
	g_clip0 = g_clip1 = 0;
}

void bust_hit_set_clip_y(int const y0, int const y1)
{
	g_clip0 = y0;
	g_clip1 = y1;
}

void bust_hit_drop(void) { g_count[g_draw] = 0; }

void bust_hit_add(bust_hit_kind const kind, int const index, int const x0, int const y0, int const x1, int const y1)
{
	int const top = g_clip1 > g_clip0 && y0 < g_clip0 ? g_clip0 : y0, bottom = g_clip1 > g_clip0 && y1 > g_clip1 ? g_clip1 : y1;
	if (g_count[g_draw] >= HIT_MAX || bottom <= top) {
		return;
	}
	g_set[g_draw][g_count[g_draw]++] = (hit){ (u8)kind, false, (s16)index, (s16)x0, (s16)top, (s16)x1, (s16)bottom };
	static char const *const role[] = { "hit.none", "hit.menu", "hit.select", "hit.versus", "hit.list", "hit.option", "hit.pause", "hit.pad",
		"hit.choice", "hit.dview", "hit.slider", "hit.stage", "hit.swipe", "hit.scroll", "hit.tab", "hit.costume" };
	_Static_assert(BUST_ARRAY_LEN(role) == BUST_HIT_COSTUME + 1, "a role a hit kind");
	bust_ui_add(BUST_UI_TARGET, (unsigned)kind < BUST_ARRAY_LEN(role) ? role[kind] : "hit", -1, x0, top, x1, bottom, (int)kind, index, NULL);
}

void bust_hit_add_bar(int const bits, int const x0, int const y0, int const x1, int const y1)
{
	int const n = g_count[g_draw];
	bust_hit_add(BUST_HIT_PAD, bits, x0, y0, x1, y1);
	if (g_count[g_draw] == n + 1) {
		g_set[g_draw][n].bar = true;
	}
}

int bust_hit_mark(void) { return g_count[g_draw]; }

void bust_hit_insert(int const mark, bust_hit_kind const kind, int const index, int const x0, int const y0, int const x1, int const y1)
{
	int const n = g_count[g_draw];
	bust_hit_add(kind, index, x0, y0, x1, y1);
	if (g_count[g_draw] == n + 1 && mark >= 0 && mark < n) {
		hit const h = g_set[g_draw][n];
		memmove(&g_set[g_draw][mark + 1], &g_set[g_draw][mark], (size_t)(n - mark) * sizeof h);
		g_set[g_draw][mark] = h;
	}
}

bool bust_hit_find(int const x, int const y, bust_hit_kind *const kind, int *const index)
{
	int const done = g_draw ^ 1;
	for (int i = g_count[done] - 1; i >= 0; i--) {
		hit const *const h = &g_set[done][i];
		if (g_under_prompt && h->kind != BUST_HIT_PAUSE && !h->bar) {
			continue;   /* a prompt is modal: the screen under it takes no pointer (the bottom bar is the prompt's too) */
		}
		if (x >= h->x0 && x < h->x1 && y >= h->y0 && y < h->y1) {
			*kind = (bust_hit_kind)h->kind; *index = h->index; return true;
		}
	}
	return false;
}

void bust_hit_set_cursor_hidden(bool const hidden) { g_hidden = hidden; }
bool bust_hit_cursor_hidden(void) { return g_hidden; }
static bool g_pointer_owns;
void bust_hit_set_pointer_owns(bool const owns) { g_pointer_owns = owns; }
bool bust_hit_pointer_owns(void) { return g_pointer_owns; }

void bust_hit_set_under_prompt(bool const on) { g_under_prompt = on; }
bool bust_hit_under_prompt(void) { return g_under_prompt; }
void bust_hit_add_drag(int const dy)
{
	if (!g_under_prompt) {
		g_drag += dy;
	}
}
int bust_hit_take_drag(void) { int const d = g_drag; g_drag = 0; return d; }

void bust_hit_add_wheel(int const notches)
{
	if (!g_under_prompt) {
		g_wheel += notches;
	}
}
int bust_hit_take_wheel(void) { int const w = g_wheel; g_wheel = 0; return w; }

bool bust_hit_points(bust_hit_kind const kind, bool const down, bool const click)
{
	if (kind != BUST_HIT_SELECT && kind != BUST_HIT_VERSUS) {
		return true;
	}
	return click || !down;
}

int bust_hit_take_rows(int const pitch, int *const part)
{
	int rows = bust_hit_take_wheel();
	*part -= bust_hit_take_drag();
	if (pitch <= 0) {
		return rows;
	}
	rows += *part / pitch;
	*part %= pitch;
	return rows;
}
