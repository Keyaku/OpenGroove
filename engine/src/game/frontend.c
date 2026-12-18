/* frontend.c — the title, the main menu and the character select. */
#include "frontend.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../format/lang.h"
#include "../format/xa.h"
#include "../script/content.h"
#include "../script/menu.h"
#include "../util/math.h"
#include "matcher.h"
#include "records.h"
#include "roster.h"

/* The selects' orders (data/select_order.bdat [select]: the 1P select's slots, the versus grid's cells, the versus
 * picker's stages), by code: the listed codes the content has, in the list's order, then the dancers / stages it does not
 * list in id order (a custom dancer or stage, or everything when the file is missing). Rebuilt when the content loads. */
static struct { int gen; int slots[BUST_ROSTER_MAX], nslots; int cells[BUST_ROSTER_MAX], ncells; int stages[BUST_STAGES_MAX], nstages; } g_order = { .gen = -1 };

static int build_order(char const *key, bool stage, int *out, int max)
{
	/* the engine's debug stage is offered only where the content has none of the disc's */
	bool disc = false;
	for (int id = 0; stage && id < BUST_CONTENT_STAGES; id++) {
		disc |= bust_stage_code(id)[0] != 0;
	}
	bdat const *const f = bust_data_file("select_order");
	int const sec = f ? bdat_section(f, "select") : -1;
	int const total = stage ? bust_content_stage_count() : bust_roster_count();
	bool used[(int)BUST_ROSTER_MAX > (int)BUST_STAGES_MAX ? BUST_ROSTER_MAX : BUST_STAGES_MAX] = { false };
	char code[8];
	int n = 0;
	int i = 0;
	while (sec >= 0 && n < max && bdat_text_at(f, sec, key, i, code, sizeof code)) {
		int id = -1;
		if (stage) {
			for (int k = 0; k < total; k++) {
				if (!strcmp(bust_stage_code(k), code)) {
					id = k; break;
				}
			}
		} else {
			id = bust_roster_id(code);
		}
		if (id < 0 || id >= total || used[id]) {
			i++;
			continue;
		}
		used[id] = true;
		out[n++] = id;
		i++;
	}
	for (int id = 0; id < total; id++) {
		if (n >= max) {
			break;
		}
		if (!used[id] && (stage ? bust_stage_code(id)[0] != 0 && !(disc && id == bust_debug_stage_id()) : bust_roster_has(id))) {
			out[n++] = id;
		}
	}
	return n;
}

static void orders(void)
{
	if (g_order.gen == bust_content_generation()) {
		return;
	}
	g_order.gen = bust_content_generation();
	g_order.nslots = build_order("slots", false, g_order.slots, BUST_ROSTER_MAX);
	g_order.ncells = build_order("versus_cells", false, g_order.cells, BUST_ROSTER_MAX);
	g_order.nstages = build_order("versus_stages", true, g_order.stages, BUST_STAGES_MAX);
}

/* The place of a dancer's or stage's code in the file's list as written (the disc art's index: the pictures are in that
 * order); -1 when the list does not name it. */
static int art_index(char const *const key, char const *const code)
{
	bdat const *const f = bust_data_file("select_order");
	int const sec = f ? bdat_section(f, "select") : -1;
	char c[8];
	for (int i = 0; sec >= 0 && bdat_text_at(f, sec, key, i, c, sizeof c); i++) {
		if (!strcmp(c, code)) {
			return i;
		}
	}
	return -1;
}

int bust_fe_slot_art(int const slot) { return slot >= 0 && slot < bust_fe_slot_count() ? art_index("slots", bust_roster_codes[g_order.slots[slot]]) : -1; }
int bust_fe_vs_cell_art(int const cell) { return cell >= 0 && cell < bust_fe_vs_cell_count() ? art_index("versus_cells", bust_roster_codes[g_order.cells[cell]]) : -1; }
int bust_fe_vs_stage_art(int const index) { return index >= 0 && index < bust_fe_vs_stage_count() ? art_index("versus_stages", bust_stage_code(g_order.stages[index])) : -1; }

int bust_fe_slot_count(void) { orders(); return g_order.nslots; }
int bust_fe_vs_cell_count(void) { orders(); return g_order.ncells; }

enum { CONFIRM = BUST_PAD_START | BUST_PAD_CROSS };

static bool g_title_fade_out;
void bust_fe_set_title_fade_out(bool const on) { g_title_fade_out = on; }

void bust_fe_init(bust_frontend *const f, bust_records const *const records, bool const two_pads)
{
	memset(f, 0, sizeof(*f));
	f->screen = BUST_FE_TITLE;
	f->blink_on = true;   /* 0x801a45a2 starts at 1 */
	f->records = records;
	f->two_pads = two_pads;
	f->kind = BUST_KIND_LADDER;
	f->point = -1;
	f->v_stage_tap = -1;
}

/* Back to the title (the menu's time-out): its fade-in and blink start again. */
static void enter_title(bust_frontend *const f)
{
	f->screen = BUST_FE_TITLE;
	f->ticks = 0;
	f->fade = 0;
	f->blink_on = true;
	f->blink_t = 0;
	f->title_leaving = false;
}

int bust_fe_slot_dancer(int const slot)
{
	return slot >= 0 && slot < bust_fe_slot_count() ? g_order.slots[slot] : 0;
}

bool bust_fe_slot_open(bust_frontend const *const f, int const slot)
{
	if (slot < 0 || slot >= bust_fe_slot_count()) {
		return false;
	}
	bust_records const *const r = f->records;
	int const dancer = bust_fe_slot_dancer(slot);
	if (f->kind == BUST_KIND_DANCE_VIEW) {
		return r && r->cleared[dancer] != 0;
	}
	return bust_records_dancer_open(r, dancer);   /* its needs_clear / needs_unlock */
}

bool bust_fe_slot_cleared(bust_frontend const *const f, int const slot)
{
	return f->records && slot >= 0 && slot < bust_fe_slot_count() && f->records->cleared[bust_fe_slot_dancer(slot)] != 0;
}

int bust_fe_vs_cell_dancer(int const cell) { return cell >= 0 && cell < bust_fe_vs_cell_count() ? g_order.cells[cell] : 0; }
/* SELECT2P's per-cell words 0x800a3450: two cells are one dancer for the costume rule when their dancers are the same or
 * form a `versus_same` pair of select_order.bdat. */
static bool vs_same_dancer(int const a, int const b)
{
	if (a == b) {
		return true;
	}
	bdat const *const f = bust_data_file("select_order");
	int const sec = f ? bdat_section(f, "select") : -1;
	char c0[8], c1[8];
	for (int i = 0; sec >= 0 && bdat_text_at(f, sec, "versus_same", i, c0, sizeof c0)
		&& bdat_text_at(f, sec, "versus_same", i + 1, c1, sizeof c1); i += 2) {
		int const x = bust_roster_id(c0), y = bust_roster_id(c1);
		if ((a == x && b == y) || (a == y && b == x)) {
			return true;
		}
	}
	return false;
}

int bust_fe_vs_stage_count(void) { orders(); return g_order.nstages; }
int bust_fe_vs_stage_id(int const index) { return index >= 0 && index < bust_fe_vs_stage_count() ? g_order.stages[index] : 0; }

/* A cell is open when its dancer is (the lock mask 0x1f3e | clear_a | clear_b << 6 | unlock5 << 7 | unlock3 << 13,
 * 0x800a34ee, follows the dancers' needs_clear / needs_unlock). */
bool bust_fe_vs_cell_open(bust_frontend const *const f, int const cell)
{
	if (cell < 0 || cell >= bust_fe_vs_cell_count()) {
		return false;
	}
	return bust_records_dancer_open(f->records, bust_fe_vs_cell_dancer(cell));
}

/* A stage is open when the picker offers it (data/stages versus: the original never offers ROBO's, SELECT2P's mask
 * 0x800a34f0 being 0x3ff | record flag << 10; the port offers it once its dancer is open) and its needs_clear is met (KAPO's needs the first clear); the custom slots after the disc's
 * are open. */
bool bust_fe_vs_stage_open(bust_frontend const *const f, int const index)
{
	if (index < 0 || index >= bust_fe_vs_stage_count()) {
		return false;
	}
	bust_stage_def const *const sd = bust_content_stage(bust_fe_vs_stage_id(index));
	if (sd && !sd->versus) {
		/* the port's: a stage the original's picker never offers is open with its own dancer */
		return bust_records_dancer_open(f->records, bust_stage_dancer(bust_fe_vs_stage_id(index)));
	}
	return bust_records_clear_met(f->records, sd ? sd->needs_clear : -1);
}

static void enter_versus(bust_frontend *const f)
{
	f->screen = BUST_FE_VERSUS;
	f->ticks = 0;
	f->v_cursor[0] = 1;   /* the first open cells */
	f->v_cursor[1] = 2;
	f->v_page = 0;
	for (int p = 0, c = 0; p < 2 && !bust_fe_vs_cell_open(f, f->v_cursor[p]); p++) {   /* a roster whose cells 1 / 2 are not open */
		while (c < bust_fe_vs_cell_count() && !bust_fe_vs_cell_open(f, c)) {
			c++;
		}
		f->v_cursor[p] = c < bust_fe_vs_cell_count() ? c++ : 0;
	}
	f->v_phase[0] = f->v_phase[1] = 0;
	f->v_costume[0] = f->v_costume[1] = 0;
	f->v_stage = 0;
	f->v_pulse_t[0] = f->v_pulse_t[1] = f->v_pulse_a[0] = f->v_pulse_a[1] = 0;
	f->v_stage_pulse_t = f->v_stage_pulse_a = 0;
	f->v_picker = -1;
	f->v_leave[0] = f->v_leave[1] = false;
	f->v_leave_order[0] = f->v_leave_order[1] = -1;
	f->v_exit_held = false;
	f->v_exit_hold = 0;
	f->v_stage_tap = -1;
	bust_vs_intro_init(&f->vs_intro, ++f->sel_seed);
}

void bust_fe_open_versus(bust_frontend *const f) { enter_versus(f); }

void bust_fe_vs_point(bust_frontend *const f, int const port, int const cell)
{
	int const p = port & 1;
	if (f->screen == BUST_FE_VERSUS && bust_vs_intro_done(&f->vs_intro) && f->v_phase[p] == 0 && !f->v_leave[p] && bust_fe_vs_cell_open(f, cell)) {
		f->v_cursor[p] = cell;
		f->v_page = cell / 14;
	}
}

void bust_fe_vs_stage_point(bust_frontend *const f, int const port, int const stage)
{
	int const p = port & 1;
	if (f->screen == BUST_FE_VERSUS && f->v_phase[p] == 1 && bust_fe_vs_stage_open(f, stage)) {
		f->v_stage = stage;
	}
}

static bust_fe_menu_source g_menu_source;
static void *g_menu_user;

void bust_fe_set_menu_source(bust_fe_menu_source const fn, void *const user)
{
	g_menu_source = fn;
	g_menu_user = user;
}

static bust_fe_menu_ctx menu_ctx(bust_frontend const *const f)
{
	bust_fe_menu_ctx ctx = { f->two_pads, false };
	if (f->records) {
		for (int i = 0; i < bust_roster_count(); i++) {
			ctx.any_cleared |= f->records->cleared[i] != 0;
		}
	}
	return ctx;
}

/* Whether the cursor rests on a row: an offered one, and the 2 player row when it is not (the port's: choosing it says what
 * it needs, frontend.h versus_locked). */
static bool row_landable(bust_fe_row const *const row) { return row->enabled || row->action == BUST_FE_ACT_VERSUS; }

/* The first offered row at or after `from` (wrapping), or `from` when none is. */
static int next_enabled(bust_frontend const *const f, int const from, int const dir)
{
	for (int n = 0; n < f->menu_count; n++) {
		int i = ((from + dir * n) % f->menu_count + f->menu_count) % f->menu_count;
		if (row_landable(&f->menu_row[i])) {
			return i;
		}
	}
	return from;
}

/* Shows the list `name` (its rows from the menu script) with the cursor on its first offered row. */
static void load_list(bust_frontend *const f, char const *const name)
{
	bust_fe_menu_ctx const ctx = menu_ctx(f);
	snprintf(f->menu_name, sizeof f->menu_name, "%s", name);
	f->menu_title[0] = 0;
	int n = g_menu_source ? g_menu_source(g_menu_user, name, &ctx, f->menu_row, BUST_FE_MENU_MAX, f->menu_title) : 0;
	f->menu_count = n < 0 ? 0 : n;
	f->menu_cursor = f->menu_count ? next_enabled(f, 0, 1) : 0;
	memset(&f->rep, 0, sizeof f->rep);
}

void bust_fe_set_two_pads(bust_frontend *const f, bool const on)
{
	if (!f || f->two_pads == on) {
		return;
	}
	f->two_pads = on;
	if (f->screen != BUST_FE_MENU || f->menu_count <= 0) {
		return;
	}
	/* the list shown again with the new condition; the cursor stays on its row while that row is offered */
	int const cur = f->menu_cursor;
	char name[BUST_FE_NAME_MAX];
	snprintf(name, sizeof name, "%s", f->menu_name);
	load_list(f, name);
	if (cur >= 0 && cur < f->menu_count && row_landable(&f->menu_row[cur])) {
		f->menu_cursor = cur;
	} else if (f->menu_count) {
		f->menu_cursor = next_enabled(f, cur < f->menu_count ? cur : 0, 1);
	}
}

bool bust_fe_menu_has_rows(bust_frontend const *const f, char const *const name)
{
	bust_fe_row rows[BUST_FE_MENU_MAX];
	char title[BUST_FE_LABEL_MAX];
	bust_fe_menu_ctx const ctx = menu_ctx(f);
	int n = g_menu_source ? g_menu_source(g_menu_user, name, &ctx, rows, BUST_FE_MENU_MAX, title) : 0;
	for (int i = 0; i < n; i++) {
		if (rows[i].enabled) {
			return true;
		}
	}
	return false;
}

static void enter_menu(bust_frontend *const f)
{
	f->screen = BUST_FE_MENU;
	f->ticks = 0;
	f->menu_depth = 0;
	f->menu_pending = BUST_FE_ACT_NONE;
	bust_menu_intro_init(&f->menu_intro, ++f->sel_seed);
	load_list(f, "main");
}

void bust_fe_open_menu(bust_frontend *const f) { enter_menu(f); }

/* A list opened from a list replaces the rows in place (no leave, no fade); BACK returns with the parent's cursor. */
static void push_list(bust_frontend *const f, char const *const name)
{
	if (f->menu_depth < BUST_FE_MENU_DEPTH) {
		snprintf(f->menu_stack[f->menu_depth].name, BUST_FE_NAME_MAX, "%s", f->menu_name);
		f->menu_stack[f->menu_depth].cursor = f->menu_cursor;
		f->menu_depth++;
	}
	load_list(f, name);
	f->menu_switched = true;
}

static void pop_list(bust_frontend *const f)
{
	if (f->menu_depth <= 0) {
		return;
	}
	f->menu_depth--;
	load_list(f, f->menu_stack[f->menu_depth].name);
	int const c = f->menu_stack[f->menu_depth].cursor;
	if (c >= 0 && c < f->menu_count && row_landable(&f->menu_row[c])) {
		f->menu_cursor = c;
	}
	f->menu_switched = true;
	f->back_cue = true;
}

bust_fe_row const *bust_fe_script_row(bust_frontend const *const f)
{
	return f->script_row >= 0 && f->script_row < f->menu_count ? &f->menu_row[f->script_row] : NULL;
}

/* A row's action: the screens leave the original's way first, the lists switch in place, the option pages, the slots and the
 * PC settings are the caller's (they draw over the menu, which stays as it is). */
static bust_fe_event menu_act(bust_frontend *const f, int const action, char const *const target, int const row)
{
	switch (action) {
	case BUST_FE_ACT_LADDER: case BUST_FE_ACT_VERSUS: case BUST_FE_ACT_PRACTICE: case BUST_FE_ACT_DANCE_VIEW:
		if (!bust_fe_slot_count()) {
			f->no_dancers = true; return BUST_FE_NONE;
		}   /* content without dancers: the app's notice */
		f->menu_pending = (u8)action;
		bust_menu_confirm(&f->menu_intro);   /* 0x8009e52c: sound 0x100, then the leave */
		f->sel_confirmed_now = true;
		return BUST_FE_NONE;
	case BUST_FE_ACT_MENU:
		if (target && target[0]) {
			push_list(f, target);
		}
		return BUST_FE_NONE;
	case BUST_FE_ACT_BACK: pop_list(f); return BUST_FE_NONE;
	case BUST_FE_ACT_SOUND: case BUST_FE_ACT_GAME:   /* the pages by their own names */
		snprintf(f->page, sizeof f->page, "%s", action == BUST_FE_ACT_SOUND ? "sound" : "game");
		f->sel_confirmed_now = true;
		return BUST_FE_OPEN_PAGE;
	case BUST_FE_ACT_SAVES: f->sel_confirmed_now = true; return BUST_FE_OPEN_SAVES;
	case BUST_FE_ACT_MANUAL: f->sel_confirmed_now = true; return BUST_FE_OPEN_MANUAL;
	case BUST_FE_ACT_NETWORK: f->sel_confirmed_now = true; return BUST_FE_OPEN_NETWORK;
	case BUST_FE_ACT_PC_SETTINGS: f->sel_confirmed_now = true; return BUST_FE_OPEN_PC_SETTINGS;
	case BUST_FE_ACT_CONTROLS: f->sel_confirmed_now = true; return BUST_FE_OPEN_CONTROLS;
	case BUST_FE_ACT_SCRIPT: f->script_row = row; return BUST_FE_RUN_SCRIPT;
	case BUST_FE_ACT_PAGE:
		if (!target || !target[0]) {
			return BUST_FE_NONE;
		}
		snprintf(f->page, sizeof f->page, "%s", target);
		f->sel_confirmed_now = true;
		return BUST_FE_OPEN_PAGE;
	default: return BUST_FE_NONE;
	}
}

bust_fe_event bust_fe_perform(bust_frontend *const f, int const action, char const *const target)
{
	if (f->screen != BUST_FE_MENU || action == BUST_FE_ACT_SCRIPT) {
		return BUST_FE_NONE;
	}
	return menu_act(f, action, target, -1);
}

int bust_fe_sel_rows(bust_frontend const *f, int rows[BUST_ROSTER_MAX])
{
	int n = 0;
	for (int i = 0; i < bust_fe_slot_count(); i++) {
		if (i < BUST_FE_SEL_SHOWN || bust_fe_slot_open(f, i)) {
			rows[n++] = i;
		}
	}
	return n;
}

int bust_fe_sel_row_of(bust_frontend const *const f, int const slot)
{
	int rows[BUST_ROSTER_MAX], n = bust_fe_sel_rows(f, rows);
	for (int i = 0; i < n; i++) {
		if (rows[i] == slot) {
			return i;
		}
	}
	return -1;
}

int bust_fe_sel_shown(bust_frontend const *const f)
{
	int const all = BUST_FE_SEL_SHOWN;
	return f->sel_shown > 0 && f->sel_shown < all ? f->sel_shown : all;
}

void bust_fe_set_sel_shown(bust_frontend *const f, int const rows)
{
	if (rows == f->sel_shown) {
		return;
	}
	f->sel_shown = rows;
	f->sel_cursor_row = -1;   /* the view goes to the cursor at the next tick */
}

/* The list scrolls 7 px a tick to its view: the wheel moves the view a row a notch, the cursor where it is; a cursor that
 * moves (the keys, the pad, a pointer on a shown row) brings the view to it, so pointing never scrolls. */
static void sel_scroll_step(bust_frontend *const f)
{
	int rows[BUST_ROSTER_MAX], n = bust_fe_sel_rows(f, rows);
	int const shown = bust_fe_sel_shown(f);
	int const row = bust_fe_sel_row_of(f, bust_fe_second_pick(f) ? f->fp_slot : f->slot);
	int top = f->sel_top + f->sel_wheel;
	f->sel_wheel = 0;
	if (row != f->sel_cursor_row) {
		if (row >= 0 && row < top) {
			top = row;
		}
		if (row >= top + shown) {
			top = row - shown + 1;
		}
		f->sel_cursor_row = row;
	}
	if (top > n - shown) {
		top = n - shown;
	}
	if (top < 0) {
		top = 0;
	}
	f->sel_top = top;
	int want = top * BUST_FE_SEL_PITCH;
	if (top > 0 && top == n - shown) {
		want -= f->sel_end_gap;   /* the list's end on the bar's top */
	}
	int const d = want - f->sel_scroll;
	f->sel_scroll += d > 7 ? 7 : d < -7 ? -7 : d;
}

static void enter_select(bust_frontend *const f, bust_scene_kind const kind)
{
	f->screen = BUST_FE_SELECT;
	f->ticks = 0;
	f->kind = kind;
	f->costume_b = false;
	f->fp_phase = 0;
	f->free_play = false;   /* every way into the select is in Story Mode, but back from Free Play (bust_fe_open_free_play) */
	f->tutorial = false;
	f->tut_steps = f->tut_total = f->tut_wait = 0;
	bust_sel_intro_init(&f->sel_intro, ++f->sel_seed);
	/* The first open slot. */
	f->slot = 0;
	for (int i = 0; i < bust_fe_slot_count(); i++) {
		if (bust_fe_slot_open(f, i)) {
			f->slot = i; break;
		}
	}
	f->sel_scroll = 0;
	f->sel_top = 0;
	f->sel_cursor_row = -1;
	f->sel_wheel = 0;
	f->sel_swipe[0] = f->sel_swipe[1] = 0;
	bust_sel_slide_init(&f->sel_slide[0], f->slot);
	bust_sel_slide_init(&f->sel_slide[1], f->slot);
	f->sel_slide_dir[0] = f->sel_slide_dir[1] = 0;
}

/* Back from a Free Play round (its EXIT STAGE, its pause's QUIT): the select in Free Play again, its own dancer's pick */
void bust_fe_open_free_play(bust_frontend *const f)
{
	enter_select(f, BUST_KIND_LADDER);
	f->free_play = true;
}

/* Back from the Dance View (its dialog's QUIT): its own select */
void bust_fe_open_dance_view(bust_frontend *const f)
{
	enter_select(f, BUST_KIND_DANCE_VIEW);
}

int bust_fe_tutorial_slots(int slots[BUST_ROSTER_MAX])
{
	int n = 0;
	for (int i = 0; i < bust_fe_slot_count(); i++) {
		int const d = bust_fe_slot_dancer(i), st = bust_dancer_stage(d);
		if (st >= 0 && bust_stage_dancer(st) == d) {
			slots[n++] = i;
		}
	}
	return n;
}

/* The roulette's wait before step `i` of `total` (counted from its start): 2 ticks, growing with the square of the way to 10. */
static int roulette_wait(int const i, int const total) { return 2 + (total > 0 ? 8 * i * i / (total * total) : 0); }

int bust_fe_roulette_ticks(int const steps)
{
	int t = 0;
	for (int i = 0; i < steps; i++) {
		t += roulette_wait(i, steps);
	}
	return t;
}

/* The Tutorial's opponent, drawn at the own dancer's confirm among the main dancers but the own one, and the roulette that
 * ends on it: between two and three seconds of steps from a slot that lands there. */
static void roulette_start(bust_frontend *const f)
{
	int slots[BUST_ROSTER_MAX], n = bust_fe_tutorial_slots(slots);
	u32 seed = (f->sel_seed * 2654435761u) ^ (f->ticks * 40503u) ^ (u32)f->slot;
	seed ^= seed >> 15;
	int pick = n > 0 ? (int)(seed % (u32)n) : 0;
	if (n > 1 && bust_fe_slot_dancer(slots[pick]) == f->chosen) {
		pick = (pick + 1 + (int)((seed >> 8) % (u32)(n - 1))) % n;
	}
	f->fp_phase = 2;
	if (n <= 0) {   /* no such dancer in the content: the own one */
		f->fp_slot = f->slot; f->fp_opponent = f->chosen; f->tut_steps = f->tut_total = 0; f->tut_wait = 0;
		return;
	}
	f->fp_opponent = bust_fe_slot_dancer(slots[pick]);
	f->tut_total = 2 * n + (int)((seed >> 16) % (u32)n);   /* 24..35 steps of the twelve: 1.9 to 2.9 s */
	f->tut_steps = f->tut_total;
	f->fp_slot = slots[((pick - f->tut_total) % n + n) % n];
	f->tut_wait = roulette_wait(0, f->tut_total);
}

/* One tick of the roulette; true once it has stopped on the opponent (at its last step, or at the confirm that stops it:
 * the dancer is the one drawn at the start, never the one shown at the press). */
static bool roulette_step(bust_frontend *const f, bool const stop)
{
	int slots[BUST_ROSTER_MAX], n = bust_fe_tutorial_slots(slots);
	if (stop || f->tut_steps <= 0 || n <= 0) {
		f->tut_steps = 0;
	} else if (--f->tut_wait <= 0) {
		int at = 0;
		for (int i = 0; i < n; i++) {
			if (slots[i] == f->fp_slot) {
				at = i;
			}
		}
		f->fp_slot = slots[(at + 1) % n];
		f->tut_steps--;
		f->tut_wait = roulette_wait(f->tut_total - f->tut_steps, f->tut_total);
	}
	if (f->tut_steps > 0) {
		return false;
	}
	for (int i = 0; i < bust_fe_slot_count(); i++) {
		if (bust_fe_slot_dancer(i) == f->fp_opponent) {
			f->fp_slot = i;
		}
	}
	return true;
}

void bust_fe_costume_toggle(bust_frontend *const f)
{
	if (f->screen != BUST_FE_SELECT || !bust_sel_intro_done(&f->sel_intro) || f->sel_intro.leaving || f->sel_intro.confirm
		|| f->fp_phase != 0) {
		return;
	}
	f->costume_b = !f->costume_b;
}

/* Moves a side's dancer (0 player 1's, 1 Free Play's opponent) by `dir`, skipping closed slots (wraps). */
static void move_side(bust_frontend *const f, int const side, int const dir)
{
	int *const cur = side ? &f->fp_slot : &f->slot;
	f->sel_slide_dir[side] = (u8)(dir < 0);
	for (int n = 0; n < bust_fe_slot_count(); n++) {
		*cur = (*cur + dir + bust_fe_slot_count()) % bust_fe_slot_count();
		if (bust_fe_slot_open(f, *cur)) {
			return;
		}
	}
}

/* Moves the select's cursor by `dir`. */
static void move_slot(bust_frontend *const f, int const dir) { move_side(f, bust_fe_second_pick(f), dir); }

/* The swipes on the select's sides (the port's): on player 1's side to the left is down the list and to the right up, on the
 * second side, mirrored, the other way round. The portraits slide the way the finger went: a slide of direction 0 goes to the
 * right on player 1's side (sel_slide.h) and to the left on the second, whatever the list's move. Each moves its own side's dancer, the opponent's only while it is picked (no
 * picture is there before). Player 1's dancer swiped during that pick is the one confirmed. */
static void sel_swipes(bust_frontend *const f, int const swipe[2])
{
	bool const pick = f->free_play && f->fp_phase == 1;
	if (swipe[0]) {
		move_side(f, 0, swipe[0]);
		f->sel_slide_dir[0] = (u8)(swipe[0] > 0);
		if (pick) {
			f->chosen = bust_fe_slot_dancer(f->slot);
		}
	}
	if (swipe[1] && pick) {
		move_side(f, 1, -swipe[1]);
		f->sel_slide_dir[1] = (u8)(swipe[1] < 0);
	}
}

/* The select's cursor (`0x800a18e4`): an edge moves at once; a held direction moves after 20 ticks, then every 10. */
static void sel_dir(bust_frontend *const f, u32 const fired, u32 const bit, int const dir)
{
	if (fired & bit) {
		move_slot(f, dir);
	}
}

static u32 fe_pressed2;   /* player 2's presses for this tick (the versus select) */
static bust_fe_event vs_step(bust_frontend *f, u32 p1, u32 p2);

static bust_fe_event fe_step(bust_frontend *const f, u32 const pressed)
{
	f->ticks++;
	switch (f->screen) {
	case BUST_FE_TITLE:
		if (f->title_leaving) {   /* the port's fade-out: no input, no idle count; the menu when it is black */
			f->fade -= BUST_FE_FADE_OUT_STEP;
			if (f->fade <= 0) {
				f->fade = 0; f->title_leaving = false; enter_menu(f);
			}
			break;
		}
		/* 0x800ad0f0: once the fade is done (the previous tick's flag 0x801a45a8) the blink counter 0x801a45a0 runs and every
		 * 0x1a ticks flips 0x801a45a2, which starts at 1 (PUSH START shown); then the fade (0x800ad2bc) */
		if (f->fade >= BUST_FE_FADE_FULL) {
			f->blink_t++;
			if (f->blink_t >= BUST_FE_BLINK_TICKS) {
				f->blink_t = 0; f->blink_on = !f->blink_on;
			}
		}
		if (f->fade < BUST_FE_FADE_FULL) {
			f->fade += BUST_FE_FADE_STEP;
			if (f->fade > BUST_FE_FADE_FULL) {
				f->fade = BUST_FE_FADE_FULL;
			}
		}
		if (pressed & CONFIRM) {
			if (g_title_fade_out) {
				f->title_leaving = true; f->title_confirm_now = true;
			} else {
				enter_menu(f);
			}
			break;
		}
		if (f->ticks > BUST_FE_IDLE_TICKS) {
			/* The original shows a demo battle, then the logos, then this
			 * screen again; the port restarts the title. */
			f->demo_due = true;
			f->ticks = 0;
			f->fade = 0;
		}
		break;
	case BUST_FE_MENU: {
		/* the intro (state 0) reads no input */
		bool const intro = !bust_menu_intro_done(&f->menu_intro);
		bust_menu_intro_step(&f->menu_intro, 1);
		if (intro) {
			break;
		}
		/* the cursor (state 1 sub-state 0): an edge moves it, a held direction after 20 ticks, then every 10 */
		int step = 0;
		u32 const fired = bust_dir_repeat_step(&f->rep, pressed, f->held);
		if (fired & BUST_PAD_UP) {
			step = -1;
		}
		if (fired & BUST_PAD_DOWN) {
			step = 1;
		}
		if (bust_menu_leaving(&f->menu_intro)) {
			/* the leave (the confirm's sound, the rows, the header, the picture tube, the music's fade), then the screen */
			if (f->menu_intro.fade_now) {
				f->music_fade_request = 0x50;
			}
			if (!bust_menu_left(&f->menu_intro, BUST_MENU_LEAVE_TICKS)) {
				break;
			}
			if (f->menu_timed_out) {
				f->menu_timed_out = false; enter_title(f); break;
			}
			switch (f->menu_pending) {
			case BUST_FE_ACT_LADDER: enter_select(f, BUST_KIND_LADDER); break;
			case BUST_FE_ACT_VERSUS: enter_versus(f); break;
			case BUST_FE_ACT_PRACTICE: enter_select(f, BUST_KIND_PRACTICE); break;
			case BUST_FE_ACT_DANCE_VIEW: enter_select(f, BUST_KIND_DANCE_VIEW); break;
			default: break;
			}
			f->menu_pending = BUST_FE_ACT_NONE;
			break;
		}
		/* the port's: Circle goes back to the parent list */
		if ((pressed & BUST_PAD_BACK) && f->menu_depth > 0) {
			pop_list(f); break;
		}
		if (f->menu_count <= 0) {
			break;   /* no rows (no menu script) */
		}
		if (step) {
			f->menu_cursor = next_enabled(f, f->menu_cursor + step, step);
		} else if ((pressed & CONFIRM) && f->menu_row[f->menu_cursor].enabled) {
			bust_fe_row const *const row = &f->menu_row[f->menu_cursor];
			return menu_act(f, row->action, row->target, f->menu_cursor);
		} else if ((pressed & CONFIRM) && f->menu_row[f->menu_cursor].action == BUST_FE_ACT_VERSUS) {
			f->versus_locked = true;
			f->back_cue = true;
		}
		break;
	}
	case BUST_FE_VERSUS: {
		bust_fe_event const ev = vs_step(f, pressed, fe_pressed2);
		/* 0x800a0bd8 (the stage group's draw, after the frame's phases): while a port picks, the stage frame's pulse holds
		 * 8 ticks, then its angle runs 0x40 a tick to 0x800 and both restart */
		if (f->screen == BUST_FE_VERSUS && f->v_picker >= 0 && f->vs_intro.draw_sub >= 3 && f->vs_intro.draw_sub <= BUST_VS_EXIT_LAST) {
			f->v_stage_pulse_t++;
			if (f->v_stage_pulse_t > 7) {
				f->v_stage_pulse_a += 0x40;
				if (f->v_stage_pulse_a > 0x7ff) {
					f->v_stage_pulse_a = 0; f->v_stage_pulse_t = 0;
				}
			}
		}
		return ev;
	}
	case BUST_FE_SELECT: {
		/* The intro (state 0) reads no input; the choosing state starts the frame after it ends. */
		bool const intro = !bust_sel_intro_done(&f->sel_intro);
		bust_sel_intro_step(&f->sel_intro, 1);
		sel_scroll_step(f);
		int const swipe[2] = { f->sel_swipe[0], f->sel_swipe[1] };
		f->sel_swipe[0] = f->sel_swipe[1] = 0;   /* one made during the intro or the leave is dropped */
		if (intro) {
			break;
		}
		if (f->sel_intro.leaving) {
			/* leaving without a choice: the fade, then the title (the song ended) or the menu (Start with Select, the port's Circle) */
			if (bust_sel_left(&f->sel_intro)) {
				bool const t = f->left_to_title; f->left_to_title = false;
				if (t) {
					enter_title(f);
				} else {
					enter_menu(f);
				}
			}
			break;
		}
		if (f->sel_intro.confirm) {
			/* Confirmed (phase 0x801ca86d = 1): no input; the curtain closes, the shake, the voice wait, the exit, then the run
			 * starts. The sounds are the select's own (0x100 confirm, 0x101 move, 0x102 when the curtain shuts). */
			int const was = f->sel_intro.confirm;
			f->sel_cue = bust_sel_confirm_step(&f->sel_intro, 1);
			if (was < BUST_SEL_CF_COLUMNS && f->sel_intro.confirm >= BUST_SEL_CF_COLUMNS) {
				f->music_fade_request = 0x50;
			}
			if (!bust_sel_confirm_done(&f->sel_intro)) {
				break;
			}
			switch (f->kind) {
			case BUST_KIND_PRACTICE: return f->tutorial ? BUST_FE_START_TUTORIAL : BUST_FE_START_PRACTICE;
			case BUST_KIND_LADDER:
				if (f->free_play) {
					return BUST_FE_START_FREE_PLAY;
				}
				return BUST_FE_START_LADDER;
			case BUST_KIND_DANCE_VIEW: return BUST_FE_START_DANCE_VIEW;
			default: return BUST_FE_START_LADDER;
			}
		}
		/* the port's Free Play opens the second side's curtain while it is chosen */
		if (f->kind == BUST_KIND_LADDER) {
			bust_sel_side_open(&f->sel_intro, f->free_play);
		}
		if (f->kind == BUST_KIND_PRACTICE) {   /* the port's Tutorial, likewise */
			bust_sel_side_open(&f->sel_intro, f->tutorial);
		}
		bust_sel_confirm_step(&f->sel_intro, 1);   /* the curtains move every frame (0x800a4450) */
		if (f->kind == BUST_KIND_LADDER && f->fp_phase == 0 && (pressed & (BUST_PAD_L1 | BUST_PAD_R1))) {
			f->free_play = !f->free_play;
		}
		if (f->kind == BUST_KIND_PRACTICE && f->fp_phase == 0 && (pressed & (BUST_PAD_L1 | BUST_PAD_R1))) {
			f->tutorial = !f->tutorial;
		}
		if (f->tutorial && f->fp_phase == 2) {
			/* the roulette: no input but the confirm that stops it; stopped, the select's confirm */
			if (roulette_step(f, (pressed & CONFIRM) != 0)) {
				bust_sel_confirm(&f->sel_intro);
				f->sel_confirmed_now = true;
			}
			break;
		}
		u32 const fired = bust_dir_repeat_step(&f->rep, pressed, f->held);
		sel_swipes(f, swipe);
		if (f->free_play && f->fp_phase == 1) {
			/* the opponent's pick: Circle goes back to the own dancer's */
			sel_dir(f, fired, BUST_PAD_UP, -1);
			sel_dir(f, fired, BUST_PAD_DOWN, 1);
			if (pressed & BUST_PAD_BACK) {
				f->fp_phase = 0; f->back_cue = true; break;
			}
			if ((pressed & CONFIRM) && bust_fe_slot_open(f, f->fp_slot)) {
				f->fp_opponent = bust_fe_slot_dancer(f->fp_slot);
				bust_sel_confirm(&f->sel_intro);
				f->sel_confirmed_now = true;
			}
			break;
		}
		sel_dir(f, fired, BUST_PAD_UP, -1);
		sel_dir(f, fired, BUST_PAD_DOWN, 1);
		/* Circle is the port's: the original has no back button here (only Start with Select held, to the title, and the
		 * song's end, to the menu); it leaves the way the original's exits do, faded. */
		if (pressed & BUST_PAD_BACK) {
			bust_sel_leave(&f->sel_intro); f->sel_left_cue = true; break;
		}
		/* 0x8009d314: Start with Select held (or pressed) leaves to the menu, the music fading over 0x50 */
		if ((pressed & BUST_PAD_START) && ((pressed | f->held) & BUST_PAD_SELECT)) {
			bust_sel_leave(&f->sel_intro);
			f->music_fade_request = 0x50;
			break;
		}
		if ((pressed & CONFIRM) && bust_fe_slot_open(f, f->slot)) {
			/* the original's costume B: SELECT held at the own dancer's confirm; with the port's costume button it takes the
			 * other costume than the button's (not at Free Play's opponent pick, which would change the own dancer's) */
			if (f->fp_phase == 0 && ((pressed | f->held) & BUST_PAD_SELECT)) {
				f->costume_b = !f->costume_b;
			}
			f->chosen = bust_fe_slot_dancer(f->slot);
			f->sel_confirmed_now = true;
			if (f->kind == BUST_KIND_LADDER && f->free_play) {
				f->fp_phase = 1; f->fp_slot = f->slot;
			}   /* only the sound */
			else if (f->kind == BUST_KIND_PRACTICE && f->tutorial) {
				roulette_start(f);
			} else {
				bust_sel_confirm(&f->sel_intro);
			}
		}
		break;
	}
	}
	return BUST_FE_NONE;
}

/* One port's cursor on the 2 x 7 grid: Left/Right +-1, Up/Down +-7 (mod 14); a closed cell leaves it. */
/* One cursor step from cell c on the versus grid */
static int vs_cell_step(int c, u32 const pressed)
{
	int const cells = bust_fe_vs_cell_count(), pages = (cells + 13) / 14;
	if (pages <= 1) {
		if (pressed & BUST_PAD_LEFT) {
			return (c / 7) * 7 + (c % 7 + 6) % 7;
		}
		if (pressed & BUST_PAD_RIGHT) {
			return (c / 7) * 7 + (c % 7 + 1) % 7;
		}
		if (pressed & (BUST_PAD_UP | BUST_PAD_DOWN)) {
			return (c + 7) % 14;
		}
		return c;
	}
	/* the port's, for a roster past the grid's 14 cells: pages of 2 x 7; Left / Right run on through the pages' rows
	 * (the row's ends wrap from the last page to the first), Up / Down change the row on the page */
	int const page = c / 14, row = (c % 14) / 7, col = c % 7;
	int np = page, nc = col, nr = row;
	if (pressed & BUST_PAD_LEFT) {
		if (--nc < 0) {
			nc = 6; np = (page + pages - 1) % pages;
		}
	} else if (pressed & BUST_PAD_RIGHT) {
		if (++nc > 6) {
			nc = 0; np = (page + 1) % pages;
		}
	} else if (pressed & (BUST_PAD_UP | BUST_PAD_DOWN)) {
		nr ^= 1;
	}
	return np * 14 + nr * 7 + nc;
}

/* Left / Right step on past the locked cells to the next open one in the row (SELECT2P 0x800a284c / 0x800a28e0: the
 * step repeats while the cell's bit in 0x800a34ee is clear); Up / Down move only onto an open cell */
static void vs_move(bust_frontend *const f, int port, u32 const pressed)
{
	int const c = f->v_cursor[port], cells = bust_fe_vs_cell_count();
	int n = vs_cell_step(c, pressed);
	if (pressed & (BUST_PAD_LEFT | BUST_PAD_RIGHT)) {
		for (int k = 0; k < cells; k++) {
			if (n == c || !(!bust_fe_vs_cell_open(f, n))) {
				break;
			}
			n = vs_cell_step(n, pressed);
		}
	}
	if (bust_fe_vs_cell_open(f, n)) {
		f->v_cursor[port] = n; f->v_page = n / 14;
	}
}

u32 bust_fe_vs_stage_frame_rgb(bust_frontend const *const f)
{
	if (f->v_picker < 0) {
		return 0x0000ffu;
	}
	bool const picked = f->v_phase[f->v_picker] == 2;
	u32 const v = (u32)(0xff - (picked ? 0 : (bust_sin(f->v_stage_pulse_a) * 0x7f >> 12)));
	return f->v_picker == 0 ? (v << 16) | (v << 8) : v << 16;
}

int bust_fe_vs_cursor_shade(bust_frontend const *const f, int port)
{
	bool const locked = f->v_phase[port & 1] != 0;
	return 0xff - (locked ? 0 : (bust_sin(f->v_pulse_a[port & 1]) * 0x7f >> 12));
}

/* The versus select left for the menu: the 0x50 fade, with the port's sound (BUST_FE_CUE_SELECT_EXIT). */
static bust_fe_event vs_go(bust_frontend *const f)
{
	f->v_exit_hold = 0;
	bust_vs_leave(&f->vs_intro);
	f->music_fade_request = 0x50;
	f->sel_left_cue = true;
	return BUST_FE_NONE;
}

static bust_fe_event vs_step(bust_frontend *const f, u32 const p1, u32 const p2)
{
	u32 in[2] = { p1, p2 };
	int const tapped = f->v_stage_tap;
	f->v_stage_tap = -1;
	/* The intro (state 0) reads no input; the frames' pulse runs from its sub-state 2, where 0x800a0674 is first called. */
	bool const intro = !bust_vs_intro_done(&f->vs_intro);
	f->sel_cue = bust_vs_intro_step(&f->vs_intro, 1);
	for (int port = 0; port < 2 && f->vs_intro.draw_sub >= 2 && f->vs_intro.draw_sub <= BUST_VS_EXIT_LAST; port++) {
		/* 0x800a0674: hold 8 ticks, then the angle runs 0x40 a tick to 0x800 and both restart */
		if (++f->v_pulse_t[port] >= 8) {
			f->v_pulse_a[port] += 0x40;
			if (f->v_pulse_a[port] >= 0x800) {
				f->v_pulse_a[port] = 0; f->v_pulse_t[port] = 0;
			}
		}
	}
	if (bust_vs_exiting(&f->vs_intro)) {
		/* the confirmed state: the exit plays, the music fades from the end of its shake, then the battle */
		if (f->vs_intro.fade_now) {
			f->music_fade_request = 0x50;
		}
		return bust_vs_exit_done(&f->vs_intro) ? BUST_FE_START_VERSUS : BUST_FE_NONE;
	}
	if (intro) {
		return BUST_FE_NONE;
	}
	if (f->vs_intro.leaving) {
		if (bust_vs_left(&f->vs_intro)) {
			bool const t = f->left_to_title; f->left_to_title = false;
			if (t) {
				enter_title(f);
			} else {
				enter_menu(f);
			}
		}
		return BUST_FE_NONE;
	}
	/* the way out held: the pointer on the bar's EXIT, or player 1's own BACK */
	f->v_exit_hold = f->v_exit_held || (f->held & BUST_PAD_BACK) ? f->v_exit_hold + 1 : 0;
	if (f->v_exit_hold >= BUST_VS_EXIT_HOLD) {
		return vs_go(f);
	}
	/* 0x800a1bd4: each port's phase handler, then each port's confirm / back (0x800a2258). Phase 0 chooses a dancer; the
	 * first to lock goes to phase 1 and picks the stage (0x800a3515 = the picker + 1), the second goes straight to 2; the
	 * picker's confirm on an open stage is its 2. Circle (the port's back) steps back: an unlocked picker hands the stage to a locked partner. */
	/* a player with their leave tag up reads BACK alone (below) */
	bool const both_leave = f->v_leave[0] && f->v_leave[1];
	for (int port = 0; port < 2; port++) {
		if (f->v_leave[port]) {
			in[port] &= both_leave || f->v_leave_alone ? BUST_PAD_BACK | BUST_PAD_START | BUST_PAD_CROSS : BUST_PAD_BACK;
		}
	}
	for (int port = 0; port < 2; port++) {
		if (f->v_leave[port]) {
			continue;
		}
		if (f->v_phase[port] == 0) {
			int const was = f->v_cursor[port];
			vs_move(f, port, in[port]);
			if (f->v_cursor[port] != was) {
				f->sel_cue = BUST_FE_SEL_CUE_MOVE;
			}
		} else if (f->v_phase[port] == 1) {
			int const was = f->v_stage;
			int const ns = bust_fe_vs_stage_count();
			if (port == 0 && bust_fe_vs_stage_open(f, tapped)) {
				f->v_stage = tapped;
			}
			if (in[port] & BUST_PAD_LEFT) {
				do {
					f->v_stage = (f->v_stage + ns - 1) % ns;
				} while (!bust_fe_vs_stage_open(f, f->v_stage));
			}
			if (in[port] & BUST_PAD_RIGHT) {
				do {
					f->v_stage = (f->v_stage + 1) % ns;
				} while (!bust_fe_vs_stage_open(f, f->v_stage));
			}
			if (f->v_stage != was) {
				f->sel_cue = BUST_FE_SEL_CUE_MOVE;
			}
		}
	}
	/* 0x8009d298: Start on either pad with that pad's Select held or pressed leaves to the menu (phase 2, a 0x50 fade); the
	 * port's: player 1's pad only, player 1 being the master */
	if ((p1 & BUST_PAD_START) && ((p1 | f->held) & BUST_PAD_SELECT)) {
		return vs_go(f);
	}
	/* both tags up: either player's confirm leaves (faded, as the original's leave) */
	if (both_leave && ((in[0] | in[1]) & (BUST_PAD_START | BUST_PAD_CROSS))) {
		return vs_go(f);
	}
	/* a network select: one tag is enough, its player's confirm leaves */
	for (int port = 0; port < 2 && f->v_leave_alone; port++) {
		if (f->v_leave[port] && (in[port] & (BUST_PAD_START | BUST_PAD_CROSS))) {
			return vs_go(f);
		}
	}
	for (int port = 0; port < 2; port++) {
		int const other = port ^ 1;
		if (f->v_leave[port]) {
			if (in[port] & BUST_PAD_BACK) {   /* the tag comes down; a second tag drawn after it moves up */
				f->v_leave[port] = false;
				if (f->v_leave_order[0] == port) {
					f->v_leave_order[0] = f->v_leave_order[1];
				}
				f->v_leave_order[1] = -1;
				f->back_cue = true;
			}
			continue;
		}
		if ((in[port] & BUST_PAD_BACK) && f->v_phase[port] == 0) {   /* the tag goes up */
			f->v_leave[port] = true;
			f->v_leave_order[f->v_leave_order[0] < 0 ? 0 : 1] = port;
			f->back_cue = true;
			continue;
		}
		if ((in[port] & (BUST_PAD_START | BUST_PAD_CROSS)) && (f->v_phase[port] != 0 || bust_fe_vs_cell_open(f, f->v_cursor[port]))) {
			if (f->v_phase[port] == 0) {
				f->sel_cue = BUST_FE_SEL_CUE_CONFIRM;
				f->v_pulse_a[port] = 0;
				if (f->v_phase[other] < 1) {
					f->v_phase[port] = 1; f->v_picker = port;
				} else {
					f->v_phase[port] = 2;
				}
				/* 0x800a237c..0x800a2490: SELECT at the lock asks for costume B; then, the partner locked on the same dancer
				 * (0x800a3450's words equal), the partner's costume flipped. Otherwise the costume stays as it was. */
				if ((in[port] | (port ? f->held2 : f->held)) & BUST_PAD_SELECT) {
					f->v_costume[port] = 1;
				}
				if (f->v_phase[other] > 0 && vs_same_dancer(bust_fe_vs_cell_dancer(f->v_cursor[port]), bust_fe_vs_cell_dancer(f->v_cursor[other]))) {
					f->v_costume[port] = f->v_costume[other] ^ 1;
				}
			} else if (f->v_phase[port] == 1) {
				if (bust_fe_vs_stage_open(f, f->v_stage)) {
					f->v_phase[port] = 2; f->sel_cue = BUST_FE_SEL_CUE_CONFIRM;
				}
			}
		} else if (in[port] & BUST_PAD_BACK) {
			if (f->v_phase[port] == 1) {
				f->back_cue = true;
				f->v_phase[port] = 0;
				if (f->v_phase[other] == 2) {
					f->v_phase[other] = 1; f->v_picker = other;
				}
			} else if (f->v_phase[port] == 2) {
				f->back_cue = true;
				f->v_phase[port] = f->v_phase[other] == 1 ? 0 : 1;   /* the second to lock unlocks; the picker un-picks the stage */
			}
		}
	}
	if (f->v_phase[0] == 0 && f->v_phase[1] == 0) {
		f->v_picker = -1;
	}
	if (f->v_phase[0] == 2 && f->v_phase[1] == 2) {
		f->v_dancer[0] = bust_fe_vs_cell_dancer(f->v_cursor[0]);
		f->v_dancer[1] = bust_fe_vs_cell_dancer(f->v_cursor[1]);
		f->v_stage_id = bust_fe_vs_stage_id(f->v_stage);
		f->v_exit_hold = 0;
		bust_vs_exit_start(&f->vs_intro);
	}
	return BUST_FE_NONE;
}

bust_fe_event bust_fe_tick2(bust_frontend *const f, u32 const pressed, u32 const pressed2)
{
	fe_pressed2 = pressed2;
	return bust_fe_tick(f, pressed);
}

/* The mouse's pointing (the port's): the cursor goes to an enabled row, an open slot or cell, where the pad could move it. */
static void apply_point(bust_frontend *const f)
{
	int p = f->point;
	f->point = -1;
	if (p < 0) {
		return;
	}
	if (f->screen == BUST_FE_MENU) {
		if (p < f->menu_count && row_landable(&f->menu_row[p])) {
			f->menu_cursor = p;
		}
	} else if (f->screen == BUST_FE_SELECT) {
		if (!bust_sel_intro_done(&f->sel_intro) || f->sel_intro.leaving || f->sel_intro.confirm || !bust_fe_slot_open(f, p) || f->fp_phase == 2) {
			return;
		}
		/* the slide's direction as a pad move would give it: towards the row pointed at */
		if (f->free_play && f->fp_phase == 1) {
			f->point_moved = f->fp_slot != p; f->sel_slide_dir[1] = (u8)(p < f->fp_slot); f->fp_slot = p;
		} else {
			f->point_moved = f->slot != p; f->sel_slide_dir[0] = (u8)(p < f->slot); f->slot = p;
		}
	} else if (f->screen == BUST_FE_VERSUS) {
		if (bust_vs_intro_done(&f->vs_intro) && f->v_phase[0] == 0 && !f->v_leave[0] && bust_fe_vs_cell_open(f, p)) {
			f->point_moved = f->v_cursor[0] != p;
			f->v_cursor[0] = p;
		}
	}
}

void bust_fe_drawn_select(bust_frontend const *const f, bust_sel_intro *const intro, bust_sel_slide slide[2])
{
	*intro = f->sel_intro;
	slide[0] = f->sel_slide[0];
	slide[1] = f->sel_slide[1];
	f32 const w = f->draw_sub;
	if (!f->sel_prev_ok || !(w > 0.0f && w < 1.0f)) {
		return;
	}
	for (int i = 0; i < 2; i++) {
		intro->curtain[i] = (s16)lroundf((f32)f->sel_prev_curtain[i] + (f32)(f->sel_intro.curtain[i] - f->sel_prev_curtain[i]) * w);
	}
	for (int i = 0; i < 3; i++) {
		intro->sway[i] = (s16)lroundf((f32)f->sel_prev_sway[i] + (f32)(f->sel_intro.sway[i] - f->sel_prev_sway[i]) * w);
	}
	for (int p = 0; p < 2; p++) {   /* the TV switch within one of its phases (its angle only grows there) */
		if (f->sel_prev_tv_mode[p] == f->sel_intro.tv_draw_mode[p] && f->sel_intro.tv_draw_angle[p] >= f->sel_prev_tv_angle[p]) {
			intro->tv_draw_angle[p] = (s16)lroundf((f32)f->sel_prev_tv_angle[p] + (f32)(f->sel_intro.tv_draw_angle[p] - f->sel_prev_tv_angle[p]) * w);
		}
	}
	for (int p = 0; p < 2; p++) {
		bust_sel_slide const *const a = &f->sel_prev_slide[p], *const b = &f->sel_slide[p];
		if (a->phase == b->phase && a->phase != BUST_SLIDE_IDLE && a->shown == b->shown && a->dir == b->dir && b->angle >= a->angle) {
			slide[p].angle = (u16)lroundf((f32)a->angle + (f32)(b->angle - a->angle) * w);
		}
	}
	/* the columns, the list and the band within one step of the intro or the confirm (their slides are the original's
	 * eased curves: the confirm's columns leave at their fastest, a wide frame's further, 27 units a tick on a 683 one) */
	bust_sel_intro const *const a = &f->sel_prev_intro, *const b = &f->sel_intro;
	if (a->draw_sub == b->draw_sub && a->draw_confirm == b->draw_confirm && a->confirm == b->confirm) {
		for (int i = 0; i < 2; i++) {
			intro->list_x[i] = (s16)lroundf((f32)a->list_x[i] + (f32)(b->list_x[i] - a->list_x[i]) * w);
			intro->list_y[i] = (s16)lroundf((f32)a->list_y[i] + (f32)(b->list_y[i] - a->list_y[i]) * w);
		}
		intro->centre_x = (s16)lroundf((f32)a->centre_x + (f32)(b->centre_x - a->centre_x) * w);
		intro->centre_y = (s16)lroundf((f32)a->centre_y + (f32)(b->centre_y - a->centre_y) * w);
		intro->band_w = (s16)lroundf((f32)a->band_w + (f32)(b->band_w - a->band_w) * w);
	}
}

static s16 mix16(s16 const a, s16 const b, f32 const w) { return (s16)lroundf((f32)a + (f32)(b - a) * w); }

void bust_fe_drawn_menu(bust_frontend const *const f, bust_menu_intro *const out)
{
	*out = f->menu_intro;
	bust_menu_intro const *const a = &f->menu_prev, *const b = &f->menu_intro;
	f32 const w = f->draw_sub;
	if (!(w > 0.0f && w < 1.0f) || f->screen != BUST_FE_MENU || a->draw_sub != b->draw_sub) {
		return;
	}
	out->header_x = mix16(a->header_x, b->header_x, w);
	out->rows_y = mix16(a->rows_y, b->rows_y, w);
	out->sway_x = mix16(a->sway_x, b->sway_x, w);
	out->sway_y = mix16(a->sway_y, b->sway_y, w);
	out->fade = mix16(a->fade, b->fade, w);
	out->tube = mix16(a->tube, b->tube, w);
}

void bust_fe_drawn_vs(bust_frontend const *const f, bust_vs_intro *const out)
{
	*out = f->vs_intro;
	bust_vs_intro const *const a = &f->vs_prev, *const b = &f->vs_intro;
	f32 const w = f->draw_sub;
	if (!(w > 0.0f && w < 1.0f) || f->screen != BUST_FE_VERSUS || a->draw_sub != b->draw_sub) {
		return;
	}
	out->header_x = mix16(a->header_x, b->header_x, w);
	out->names_l_x = mix16(a->names_l_x, b->names_l_x, w);
	out->names_r_x = mix16(a->names_r_x, b->names_r_x, w);
	out->stage_y = mix16(a->stage_y, b->stage_y, w);
	for (int c = 0; c < BUST_VS_CELLS; c++) {
		out->cell_x[c] = mix16(a->cell_x[c], b->cell_x[c], w);
	}
	out->sway = mix16(a->sway, b->sway, w);
	out->fade = mix16(a->fade, b->fade, w);
	out->bright = mix16(a->bright, b->bright, w);
	out->tube = mix16(a->tube, b->tube, w);
	out->leave_fade = mix16(a->leave_fade, b->leave_fade, w);
}

bool bust_fe_moving(bust_frontend const *const f)
{
	if (f->screen == BUST_FE_MENU) {
		return memcmp(&f->menu_prev, &f->menu_intro, sizeof f->menu_prev) != 0 && !bust_menu_intro_done(&f->menu_intro);
	}
	if (f->screen == BUST_FE_VERSUS) {
		return f->vs_prev.header_x != f->vs_intro.header_x || f->vs_prev.stage_y != f->vs_intro.stage_y ||
			f->vs_prev.names_l_x != f->vs_intro.names_l_x || f->vs_prev.names_r_x != f->vs_intro.names_r_x ||
			memcmp(f->vs_prev.cell_x, f->vs_intro.cell_x, sizeof f->vs_prev.cell_x) || f->vs_prev.tube != f->vs_intro.tube ||
			f->vs_prev.leave_fade != f->vs_intro.leave_fade;
	}
	if (f->screen != BUST_FE_SELECT || !f->sel_prev_ok) {
		return false;
	}
	if (f->sel_slide[0].phase != BUST_SLIDE_IDLE || f->sel_slide[1].phase != BUST_SLIDE_IDLE) {
		return true;
	}
	for (int p = 0; p < 2; p++) {
		if (f->sel_prev_tv_angle[p] != f->sel_intro.tv_draw_angle[p] || f->sel_prev_tv_mode[p] != f->sel_intro.tv_draw_mode[p]) {
			return true;
		}
	}
	bust_sel_intro const *const a = &f->sel_prev_intro, *const b = &f->sel_intro;
	if (memcmp(a->list_x, b->list_x, sizeof a->list_x) || memcmp(a->list_y, b->list_y, sizeof a->list_y) || a->centre_x != b->centre_x
		|| a->centre_y != b->centre_y || a->band_w != b->band_w) {
		return true;
	}
	return memcmp(f->sel_prev_curtain, f->sel_intro.curtain, sizeof f->sel_prev_curtain) ||
		memcmp(f->sel_prev_sway, f->sel_intro.sway, sizeof f->sel_prev_sway);
}

bust_fe_event bust_fe_tick(bust_frontend *const f, u32 const pressed)
{
	bust_fe_screen const screen = f->screen;
	/* the select's moving values before this tick (drawn between ticks: bust_fe_drawn_select) */
	f->sel_prev_ok = screen == BUST_FE_SELECT;
	memcpy(f->sel_prev_curtain, f->sel_intro.curtain, sizeof f->sel_prev_curtain);
	memcpy(f->sel_prev_sway, f->sel_intro.sway, sizeof f->sel_prev_sway);
	for (int p = 0; p < 2; p++) {
		f->sel_prev_tv_angle[p] = f->sel_intro.tv_draw_angle[p]; f->sel_prev_tv_mode[p] = f->sel_intro.tv_draw_mode[p];
	}
	f->sel_prev_intro = f->sel_intro;
	f->sel_prev_slide[0] = f->sel_slide[0];
	f->sel_prev_slide[1] = f->sel_slide[1];
	f->menu_prev = f->menu_intro;
	f->vs_prev = f->vs_intro;
	f->point_moved = false;
	apply_point(f);   /* before the cursor is taken: the pointer's moves make no sound */
	int cursor = screen == BUST_FE_MENU ? f->menu_cursor : f->slot | f->fp_slot << 8 | f->free_play << 16 | f->tutorial << 17;
	if (screen == BUST_FE_VERSUS) {
		cursor = f->v_cursor[0];
	}
	bust_fe_event const ev = fe_step(f, pressed);
	fe_pressed2 = 0;
	if (screen == BUST_FE_SELECT && f->screen == BUST_FE_SELECT) {   /* after the input, as 0x800a36a0 runs after 0x800a18e4 */
		f->sel_slide[0].step = f->sel_slide[1].step = f->sel_quick ? BUST_SEL_SLIDE_STEP_QUICK : BUST_SEL_SLIDE_STEP;
		f->sel_intro.tv_quick = false;   /* the sides' TV switch keeps the original's pace (the quick one read as a flicker) */
		f->sel_intro.tv_hold = f->sel_quick;   /* and, with the quick portraits, comes back once they have rested a while */
		bust_sel_slide_step(&f->sel_slide[0], f->slot, f->sel_slide_dir[0]);
		if (f->fp_phase == 2) {
			bust_sel_slide_init(&f->sel_slide[1], f->fp_slot);   /* the roulette's dancers change at once, no slide */
		} else if (f->fp_phase == 1) {
			bust_sel_slide_step(&f->sel_slide[1], f->fp_slot, f->sel_slide_dir[1]);
		} else {
			bust_sel_slide_init(&f->sel_slide[1], f->slot);   /* the opponent's pick starts on the own dancer, unmoved */
		}
		if (bust_sel_side_mode(&f->sel_intro)) {
			for (int p = 0; p < 2; p++) {
				bust_sel_side_step(&f->sel_intro, p, f->sel_slide[p].phase == BUST_SLIDE_OUT, f->sel_slide[p].phase == BUST_SLIDE_IDLE, 1);
			}
		}
	}
	int after = f->screen == BUST_FE_MENU ? f->menu_cursor : f->slot | f->fp_slot << 8 | f->free_play << 16 | f->tutorial << 17;
	if (screen == BUST_FE_VERSUS && f->screen == BUST_FE_VERSUS && !f->sel_cue && f->v_cursor[0] != cursor) {
		f->sel_cue = BUST_FE_SEL_CUE_MOVE;
	}
	if (screen == BUST_FE_VERSUS) {
		after = cursor;
	}
	f->cue = 0;
	f->cue_bank = BUST_FE_BANK_MENU;
	f->cue_hover = false;
	bool const on_select = (screen == BUST_FE_SELECT && f->screen == BUST_FE_SELECT) || (screen == BUST_FE_VERSUS && f->screen == BUST_FE_VERSUS);
	if (f->sel_confirmed_now) {
		f->cue = BUST_FE_SEL_CUE_CONFIRM; f->cue_bank = BUST_FE_BANK_SELECT; f->sel_confirmed_now = false;
	} else if (f->back_cue) {
		f->cue = BUST_FE_CUE_BACK;
	} else if (on_select && f->sel_cue) {
		f->cue = f->sel_cue; f->cue_bank = BUST_FE_BANK_SELECT;
	} else if (f->sel_left_cue) {
		f->cue = BUST_FE_CUE_SELECT_EXIT; f->sel_left_cue = false;
	} else if (screen == BUST_FE_SELECT && f->screen != BUST_FE_SELECT && f->sel_intro.leaving) {
		f->cue = 0;   /* sounded when the leave began */
	} else if (screen == BUST_FE_VERSUS && f->screen != BUST_FE_VERSUS && f->vs_intro.leaving) {
		f->cue = 0;
	} else if ((screen == BUST_FE_SELECT || screen == BUST_FE_VERSUS) && ev != BUST_FE_NONE) {
		f->cue = 0;   /* the select's confirm sounded when it began (versus: at the second lock, before its exit) */
	} else if (on_select && cursor != after) {
		f->cue = BUST_FE_SEL_CUE_MOVE; f->cue_bank = BUST_FE_BANK_SELECT;
	} else if (on_select && f->point_moved) {
		f->cue = BUST_FE_SEL_CUE_MOVE; f->cue_bank = BUST_FE_BANK_SELECT; f->cue_hover = true;
	} else if (f->title_confirm_now) {
		f->cue = BUST_FE_CUE_CONFIRM;   /* at the press, before the fade-out */
	} else if (screen == BUST_FE_TITLE && f->screen != screen && g_title_fade_out) {
		f->cue = 0;   /* sounded when the fade began */
	} else if (f->menu_switched) {
		f->cue = BUST_FE_SEL_CUE_CONFIRM; f->cue_bank = BUST_FE_BANK_SELECT;
	}   /* a list opened in place */
	else if (screen == BUST_FE_MENU && (ev != BUST_FE_NONE || f->screen != screen)) {
		f->cue = 0;   /* the confirm sounded at the press (0x8009e52c) */
	} else if (screen == BUST_FE_MENU && cursor != after) {
		f->cue = BUST_FE_SEL_CUE_MOVE; f->cue_bank = BUST_FE_BANK_SELECT;
	} else if (ev != BUST_FE_NONE || f->screen != screen) {
		f->cue = BUST_FE_CUE_CONFIRM;
	} else if (cursor != after) {
		f->cue = BUST_FE_CUE_MOVE;
	}
	f->sel_cue = 0;
	f->title_confirm_now = false;
	f->menu_switched = false;
	f->back_cue = false;
	f->sel_left_cue = false;
	return ev;
}

int bust_fe_dancer(bust_frontend const *const f) { return f->chosen; }

void bust_fe_select_song_ended(bust_frontend *const f)
{
	/* the main menu (0x8009e494): its song's end in the idle state times out to the title, through the music's fade and
	 * the leave's last wait (no animation) */
	bust_menu_intro *const m = &f->menu_intro;
	if (f->screen == BUST_FE_MENU && bust_menu_intro_done(m) && !bust_menu_leaving(m)) {
		m->sub = BUST_MENU_LEAVE_WAIT;
		m->wait_ticks = 0;
		f->music_fade_request = 0x50;
		f->menu_timed_out = true;
	}
	bust_sel_intro *const s = &f->sel_intro;
	/* the selects' song ending: next mode 5, the title (the overlay's 0x800693c8 = 5 unless the phase is 2) */
	if (f->screen == BUST_FE_SELECT && bust_sel_intro_done(s) && !s->confirm && !s->leaving) {
		bust_sel_leave(s); f->left_to_title = true;
	}
	bust_vs_intro *const v = &f->vs_intro;
	if (f->screen == BUST_FE_VERSUS && bust_vs_intro_done(v) && !bust_vs_exiting(v) && !v->leaving) {
		bust_vs_leave(v); f->left_to_title = true;
	}
}

/* The main menu's and the ladder / versus selects' songs are the language's (the overlays' xa_cue_channel(0x1e + 2 *
 * language), (0x1f + 2 * language): songs 30 .. 39, ten different recordings, the same on PAL and NTSC-U); an edition
 * without the language tables, or a song table without the language's song, plays its own. */
static int lang_song(bust_edition const *const ed, int const song)
{
	int const s = song + (ed->lang_tables ? 2 * bust_lang() : 0);
	return s != song && bust_xa_song_of(s) ? s : song;
}

int bust_fe_song(bust_frontend const *const f)
{
	bust_edition const *const ed = bust_edition_get();
	switch (f->screen) {
	case BUST_FE_MENU: return lang_song(ed, ed->menu_song);
	case BUST_FE_VERSUS: return lang_song(ed, ed->select_song);
	case BUST_FE_SELECT: return f->kind == BUST_KIND_LADDER ? lang_song(ed, ed->select_song) : BUST_FE_SONG_OPTION;
	default: return -1;
	}
}
