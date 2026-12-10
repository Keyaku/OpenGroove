/* slot_screen.c — the SAVES screen (the options list's SAVES row; .claude/docs/engine/MENUS.md "The list component"). */
#include "slot_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../game/frontend.h"
#include "../game/roster.h"
#include "../script/content.h"
#include "../script/layout.h"
#include "../script/page.h"
#include "completion.h"
#include "hud.h"
#include "translate.h"

/* The actions on a chosen slot, in the order listed (those that do not apply are left out). */
/* an empty slot's NEW GAME and COPY CURRENT HERE; a used one's LOAD, COPY CURRENT HERE (asking), RENAME, ERASE */
enum { ACT_LOAD, ACT_NEW, ACT_COPY, ACT_RENAME, ACT_ERASE, ACT_CANCEL, ACT_COUNT };
static char const *const act_label[ACT_COUNT] = { "slots.load", "slots.new_game", "slots.copy_current_here", "slots.rename", "slots.erase", "slots.cancel" };

void bust_slot_screen_refresh(bust_slot_screen *const sc)
{
	if (!sc) {
		return;
	}
	for (int i = 0; i < BUST_SLOT_COUNT; i++) {
		sc->pct[i] = sc->slots && sc->slots->slots[i].used ? bust_completion_percent(&sc->slots->slots[i].progress) : -1;
	}
}

void bust_slot_screen_open(bust_slot_screen *const sc, bust_slots *const slots)
{
	if (!sc) {
		return;
	}
	memset(sc, 0, sizeof(*sc));
	sc->slots = slots;
	sc->cursor = 0;
	sc->erase_slot = -1;
	sc->mode = BUST_SLOT_PICK;
	sc->open = true;
	/* The cursor starts on the slot in use, if there is one. */
	if (slots && slots->current >= 0) {
		sc->cursor = slots->current;
	}
	bust_slot_screen_refresh(sc);
}

void bust_slot_screen_open_restore(bust_slot_screen *const sc, bust_slots *const slots, bool const close)
{
	int const i = bust_slots_conflict(slots);
	if (!sc || i < 0) {
		return;
	}
	bust_slot_screen_open(sc, slots);
	sc->mode = BUST_SLOT_RESTORE; sc->erase_slot = i; sc->cursor = i; sc->sub = 0;
	sc->restore_close = close;
}

bool bust_slot_screen_typing(bust_slot_screen const *const sc) { return sc && sc->open && sc->mode == BUST_SLOT_RENAME; }

bool bust_slot_screen_asking(bust_slot_screen const *const sc)
{
	return sc && sc->open && ((sc->mode == BUST_SLOT_RENAME && sc->ask) || sc->mode == BUST_SLOT_ERASE || sc->mode == BUST_SLOT_COPY
		|| sc->mode == BUST_SLOT_RESTORE);
}

int bust_slot_screen_choice(bust_slot_screen const *const sc)
{
	if (!sc || !sc->open) {
		return -1;
	}
	return sc->cursor;
}

static bool used(bust_slot_screen const *const sc, int i) { return sc->slots && i >= 0 && i < BUST_SLOT_COUNT && sc->slots->slots[i].used; }
static bool is_current(bust_slot_screen const *const sc, int i) { return sc->slots && sc->slots->current == i; }

/* Whether action `a` applies to slot `i`. */
static bool applies(bust_slot_screen const *const sc, int a, int i)
{
	switch (a) {
	case ACT_LOAD: return used(sc, i) && !is_current(sc, i);
	case ACT_NEW: return !used(sc, i);
	case ACT_COPY: return sc->slots && sc->slots->current >= 0 && !is_current(sc, i) && used(sc, sc->slots->current);
	case ACT_ERASE: case ACT_RENAME: return used(sc, i);
	default: return true;
	}
}

/* The actions listed for the chosen slot. */
static int actions(bust_slot_screen const *sc, int out[ACT_COUNT])
{
	int n = 0;
	for (int a = 0; a < ACT_COUNT; a++) {
		if (applies(sc, a, sc->erase_slot)) {
			out[n++] = a;
		}
	}
	return n;
}

int bust_slot_screen_rows(bust_slot_screen const *sc, char rows[][48], int max, int *cursor, char *title, int const title_size)
{
	return bust_slot_screen_rows_v(sc, rows, NULL, max, cursor, title, title_size);
}

int bust_slot_screen_rows_v(bust_slot_screen const *sc, char rows[][48], char values[][16], int max, int *cursor, char *title, int const title_size)
{
	int n = 0;
	char name[32];
	if (sc->mode == BUST_SLOT_PICK) {
		snprintf(title, (size_t)title_size, "%s", bust_text("slots.saves"));
		for (int i = 0; i < BUST_SLOT_COUNT && n < max; i++, n++) {
			bust_slots_slot_name(sc->slots, i, name, sizeof name);
			snprintf(rows[n], 48, "%s", name);   /* the slot in use: the list's mark (bust_slot_screen_current_row), no "* " (it put the row out of line) */
			if (!values) {
				continue;
			}
			if (!used(sc, i)) {
				snprintf(values[n], 16, "%.15s", bust_text("slots.empty"));
			} else if (sc->pct[i] < 0) {
				snprintf(values[n], 16, "??%%");
			} else {
				snprintf(values[n], 16, "%d%%", sc->pct[i]);
			}
		}
		*cursor = sc->cursor;   /* BACK is the bottom bar's, no row */
		return n;
	}
	bust_slots_slot_name(sc->slots, sc->erase_slot, name, sizeof name);
	if (sc->mode == BUST_SLOT_ACTION) {
		snprintf(title, (size_t)title_size, "%s", bust_text("slots.saves"));   /* no slot name in the title band */
		int a[ACT_COUNT], k = actions(sc, a);
		for (int i = 0; i < k && n < max; i++, n++) {
			snprintf(rows[n], 48, "%s", bust_text(act_label[a[i]]));
		}
		*cursor = sc->sub;
	} else if (sc->mode == BUST_SLOT_RENAME && sc->ask) {   /* RENAME's screen asking: the question, then NO and YES */
		snprintf(title, (size_t)title_size, "%s", bust_text("slots.rename"));
		if (max >= 3) {
			if (sc->ask == 1) {
				snprintf(rows[0], 48, "%s", bust_text("slots.rename_leave"));
			} else {
				snprintf(rows[0], 48, "%s %.*s?", bust_text("slots.rename_to"), BUST_SLOT_NAME_MAX, sc->edit[0] ? sc->edit : name);
			}
			snprintf(rows[1], 48, "%s", bust_text("list.no")); snprintf(rows[2], 48, "%s", bust_text("list.yes")); n = 3;
		}
		*cursor = 1 + sc->sub;
	} else if (sc->mode == BUST_SLOT_RENAME) {
		snprintf(title, (size_t)title_size, "%s", bust_text("slots.rename"));
		size_t const len = strlen(sc->edit);
		if (max >= 1) {
			/* no cursor mark (the menus' font has no "_"): the pad changes the last character; an empty name shows the
			 * default it gives */
			snprintf(rows[0], 48, "%s", len ? sc->edit : name);
			if (values) {
				snprintf(values[0], 16, "%d/%d", (int)len, BUST_SLOT_NAME_MAX);
			}
			n = 1;
		}
		*cursor = 0;
	} else {   /* a slot's action asking, on the actions' screen: the question, then NO and YES */
		snprintf(title, (size_t)title_size, "%s", bust_text("slots.saves"));
		if (max >= 3) {
			char const *const q = sc->mode == BUST_SLOT_ERASE ? "slots.erase" : sc->mode == BUST_SLOT_RESTORE ? "slots.use_autosave" : "slots.copy_over";
			snprintf(rows[0], 48, "%s %.20s?", bust_text(q), name);
			snprintf(rows[1], 48, "%s", bust_text("list.no")); snprintf(rows[2], 48, "%s", bust_text("list.yes")); n = 3;
		}
		*cursor = 1 + sc->sub;
	}
	if (values) {
		for (int i = 0; i < n; i++) {
			if (sc->mode != BUST_SLOT_RENAME || sc->ask) {   /* the name entry wrote its own */
				values[i][0] = 0;
			}
		}
	}
	return n;
}

int bust_slot_screen_icons_slot(bust_slot_screen const *sc)
{
	if (!sc || !sc->open) {
		return -1;
	}
	int i = sc->mode == BUST_SLOT_PICK ? sc->cursor : sc->mode == BUST_SLOT_ACTION ? sc->erase_slot : -1;   /* RENAME's bar: its text */
	return used(sc, i) ? i : -1;
}

bool bust_slot_screen_bar_text(bust_slot_screen const *const sc, char *const out, int const size)
{
	if (!sc || !sc->open || sc->mode != BUST_SLOT_RENAME || size <= 0) {
		return false;
	}
	int const i = sc->erase_slot;
	char name[32];
	bust_slots_slot_name(sc->slots, i, name, sizeof name);
	if (!used(sc, i)) {
		snprintf(out, (size_t)size, "%s\n%s", name, bust_text("slots.empty"));
	} else if (sc->pct[i] < 0) {
		snprintf(out, (size_t)size, "%s\n??%%", name);
	} else {
		snprintf(out, (size_t)size, "%s\n%d%%", name, sc->pct[i]);
	}
	return true;
}

bool bust_slot_screen_point(bust_slot_screen *sc, int row)
{
	if (!sc) {
		return false;
	}
	if (sc->mode == BUST_SLOT_RENAME && !sc->ask) {   /* a grid cell or a button (bust_fe_draw_name_entry's hits) */
		int const cells = BUST_SLOT_GRID_ROWS * BUST_SLOT_GRID_COLS;
		if (row >= 0 && row < cells) {
			sc->gy = row / BUST_SLOT_GRID_COLS; sc->gx = row % BUST_SLOT_GRID_COLS;
		} else if (row >= cells && row < cells + 3) {
			sc->gy = BUST_SLOT_GRID_ROWS; sc->gx = row - cells;
		} else if (row == cells + 3) {   /* the name: the system's keyboard, nothing to confirm */
			sc->keyboard = true;
			return false;
		} else {
			return false;
		}
		return true;
	}
	char rows[BUST_SLOT_COUNT + 2][48], title[64];
	int cursor = 0, n = bust_slot_screen_rows(sc, rows, BUST_SLOT_COUNT + 2, &cursor, title, sizeof title);
	if (row < 0 || row >= n) {
		return false;
	}
	if (sc->mode == BUST_SLOT_PICK) {
		sc->cursor = row;
	} else if (bust_slot_screen_asking(sc)) {
		if (row < 1) {
			return false;   /* the question's line */
		}
		sc->sub = row - 1;
	} else {
		sc->sub = row;
	}
	return true;
}

void bust_slot_screen_draw_art(bust_slot_screen *sc, bust_renderer *const r, bust_fe_art const *const art, u32 const ticks)
{
	if (!sc) {
		return;
	}
	sc->drawn_art = false;
	if (!sc->open) {
		return;
	}
	if (sc->mode == BUST_SLOT_RENAME && !sc->ask) {
		static char const *const buttons[3] = { "slots.rename_space", "slots.rename_backspace", "slots.rename_finish" };
		char const *const bt[3] = { bust_text(buttons[0]), bust_text(buttons[1]), bust_text(buttons[2]) };
		sc->drawn_art = bust_fe_draw_name_entry(art, r, ticks, bust_text("slots.rename"), sc->edit, BUST_SLOT_NAME_MAX, sc->place,
			bust_slot_grid, BUST_SLOT_GRID_ROWS, BUST_SLOT_GRID_COLS, bt, sc->gx, sc->gy);
		return;
	}
	char rows[BUST_SLOT_COUNT + 1][48], values[BUST_SLOT_COUNT + 1][16], title[64];
	int cursor = 0, n = bust_slot_screen_rows_v(sc, rows, values, BUST_SLOT_COUNT + 1, &cursor, title, (int)sizeof title);
	bust_fe_list_row list[BUST_SLOT_COUNT + 1];
	static bust_fe_widget const line = { .kind = BUST_FE_WIDGET_LINE }, answer = { .kind = BUST_FE_WIDGET_ANSWER };
	bool const asking = bust_slot_screen_asking(sc);
	for (int i = 0; i < n; i++) {
		list[i] = (bust_fe_list_row){ rows[i], values[i][0] ? values[i] : NULL, true, false, sc->mode == BUST_SLOT_PICK && is_current(sc, i),
			asking ? (i == 0 ? &line : &answer) : NULL, false };
	}
	sc->drawn_art = bust_fe_draw_list(art, r, ticks, title, list, n, cursor);
}

void bust_slot_screen_draw(bust_slot_screen *sc, bust_renderer *const r)
{
	if (!sc || !sc->open) {
		return;
	}
	if (sc->drawn_art) {
		sc->drawn_art = false; return;
	}
	int const w = bust_gfx_width(r), top = bust_gfx_view_top(r), h = bust_gfx_view_bottom(r) - top;
	bust_gfx_draw_rect(r, 0, top, w, h, 0x00101010u);
	char rows[BUST_SLOT_COUNT + 1][48], values[BUST_SLOT_COUNT + 1][16], title[64];
	int cursor = 0, n = bust_slot_screen_rows_v(sc, rows, values, BUST_SLOT_COUNT + 1, &cursor, title, (int)sizeof title);
	s16 const *const ln = bust_layv("plain_list.line"), *const fr = bust_layv("plain_list.slots");
	int line = ln[0], x = w / fr[0], y = top + h / fr[1];
	bust_hud_text(r, x, y, title, 0x00ffff00u);
	y += line * 2;
	for (int i = 0; i < n; i++, y += line) {
		bool const sel = i == cursor;
		if (sel) {
			bust_hud_text(r, x + ln[1], y, ">", 0x00ffffffu);
		}
		bust_hud_text(r, x, y, rows[i], sel ? 0x00ffffffu : 0x00808080u);
		if (sc->mode == BUST_SLOT_PICK && is_current(sc, i)) {
			bust_hud_text(r, x - 2 * ln[1], y, "*", 0x00ffd040u);
		}
		if (values[i][0]) {
			bust_hud_text(r, w - x - 6 * (int)strlen(values[i]), y, values[i], sel ? 0x00ffffffu : 0x00808080u);
		}
	}
	if (sc->mode == BUST_SLOT_RENAME && !sc->ask) {   /* the grid as text, the cursor's character in brackets */
		for (int row = 0; row <= BUST_SLOT_GRID_ROWS; row++, y += line) {
			char t[64];
			int n2 = 0;
			for (int col = 0; col < (row < BUST_SLOT_GRID_ROWS ? BUST_SLOT_GRID_COLS : 3); col++) {
				bool const on = row == sc->gy && col == sc->gx;
				char const *const cell = row < BUST_SLOT_GRID_ROWS ? NULL : bust_text(col == 0 ? "slots.rename_space" : col == 1 ? "slots.rename_backspace" : "slots.rename_finish");
				n2 += snprintf(t + n2, sizeof t - (size_t)n2, on ? "[%s]" : " %s ", cell ? cell : (char[2]){ bust_slot_grid[row][col], 0 });
				if (n2 >= (int)sizeof t) {
					break;
				}
			}
			bust_hud_text(r, x, y, t, 0x00c0c0c0u);
		}
	}
	bust_hud_text(r, x, y + line, bust_text("slots.cross_choose_circle_back"), 0x00606060u);
}

/* A new game in slot `i`: the slot is emptied and taken. */
static void start_new(bust_slot_screen *const sc, int const i)
{
	bust_slots_delete(sc->slots, i);
	bust_slots_select(sc->slots, i);
	bust_slot *const slot = bust_slots_current(sc->slots);
	if (slot) {
		slot->used = true;
	}
}

/* The current save copied over slot `i`, which becomes the one in use. */
static void copy_current(bust_slot_screen *const sc, int const i)
{
	bust_slot const *const cur = bust_slots_current(sc->slots);
	if (!cur || i < 0 || i >= BUST_SLOT_COUNT) {
		return;
	}
	sc->slots->slots[i] = *cur;
	sc->slots->slots[i].used = true;
	bust_slots_select(sc->slots, i);
}

static bool input(bust_slot_screen *sc, u32 buttons);

/* Slot `i` is the one in use now: back to the slots, the cursor on it. */
static void slot_taken(bust_slot_screen *const sc, int const i)
{
	sc->mode = BUST_SLOT_PICK;
	sc->cursor = i;
	sc->sub = 0;
	sc->taken = true;
}

char const *const bust_slot_grid[BUST_SLOT_GRID_ROWS] = { "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ0123", "456789-.!?" };

static void rename_begin(bust_slot_screen *const sc)
{
	bust_slot const *const sl = &sc->slots->slots[sc->erase_slot];
	snprintf(sc->edit, sizeof sc->edit, "%s", sl->name);
	sc->mode = BUST_SLOT_RENAME;
	int n = (int)strlen(sc->edit);
	sc->place = n;   /* after the name (a full name: past the last place) */
	sc->gx = sc->gy = 0;
	sc->ask = 0;
}

/* Keeps the edited name and goes back to the slot's actions. */
static void rename_end(bust_slot_screen *const sc, bool const keep)
{
	if (keep) {
		bust_slots_set_name(sc->slots, sc->erase_slot, sc->edit); sc->renamed = true;
	}
	sc->mode = BUST_SLOT_ACTION;
	int a[ACT_COUNT], k = actions(sc, a);
	sc->sub = 0;
	for (int i = 0; i < k; i++) {   /* the cursor back on RENAME */
		sc->sub = a[i] == ACT_RENAME ? i : sc->sub;
	}
}

/* Writes `c` at the place and moves on; false (nothing written) past the last place. A place past the name's end pads it
 * with spaces. */
static bool edit_put(bust_slot_screen *const sc, int const c)
{
	if (!c || sc->place >= BUST_SLOT_NAME_MAX) {
		return false;
	}
	int n = (int)strlen(sc->edit);
	while (n < sc->place) {
		sc->edit[n++] = ' ';
	}
	sc->edit[sc->place] = (char)c;
	if (sc->place >= n) {
		sc->edit[sc->place + 1] = 0;
	}
	sc->place++;
	return true;
}

/* Deletes the character before the place (the rest closes up). */
static bool edit_back(bust_slot_screen *const sc)
{
	int const n = (int)strlen(sc->edit);
	if (sc->place <= 0 || n == 0) {
		return false;
	}
	int const at = sc->place - 1 < n ? sc->place - 1 : n - 1;
	memmove(sc->edit + at, sc->edit + at + 1, (size_t)(n - at));
	sc->place = at;
	return true;
}

/* Triangle: a dancer's name from the content (the disc's own words), not the one shown, cut to what a name holds. */
static void edit_random(bust_slot_screen *const sc)
{
	int const n = bust_roster_count();
	for (int tries = 0; tries < 16 && n > 0; tries++) {
		bust_char_def const *const cd = bust_content_character_id(bust_rand(&sc->name_rng) % n);
		if (!cd || !cd->name[0]) {
			continue;
		}
		char t[BUST_SLOT_NAME_MAX + 1];
		int k = 0;
		for (char const *p = cd->name; *p; p++) {
			if (k >= BUST_SLOT_NAME_MAX) {
				break;
			}
			int const c = bust_slot_name_char((u8)*p);
			if (c) {
				t[k++] = (char)c;
			}
		}
		t[k] = 0;
		if (!k || !strcmp(t, sc->edit)) {
			continue;
		}
		memcpy(sc->edit, t, (size_t)k + 1);
		sc->place = k;
		return;
	}
}

bool bust_slot_screen_type(bust_slot_screen *const sc, char const *const text, bool const backspace, bool const enter, bool const escape)
{
	if (!bust_slot_screen_typing(sc)) {
		return false;
	}
	sc->cue = 0;
	sc->renamed = false;
	for (char const *p = text; p && *p; p++) {   /* a UTF-8 sequence's bytes are all dropped */
		if (bust_slot_name_char((u8)*p)) {
			sc->cue = edit_put(sc, bust_slot_name_char((u8)*p)) ? BUST_FE_SEL_CUE_MOVE : bust_fe_leave_cue();
		}
	}
	if (backspace && edit_back(sc)) {
		sc->cue = BUST_FE_SEL_CUE_MOVE;
	}
	if (enter || escape) {
		sc->ask = 0;
		rename_end(sc, enter);
		sc->cue = escape ? bust_fe_leave_cue() : BUST_FE_SEL_CUE_CONFIRM;
		bust_slot_screen_refresh(sc);
	}
	return true;
}

/* RENAME's pad (slot_screen.h): the grid, the place, the questions. Sets the cue: the move sound for a letter or a step, the
 * back sound for an error or a BACK, the confirm sound for a question's answer. */
static bool rename_input(bust_slot_screen *const sc, u32 const buttons)
{
	bool const cross = (buttons & BUST_PAD_CROSS) != 0, start = (buttons & BUST_PAD_START) != 0, back = (buttons & BUST_PAD_BACK) != 0;
	int const dy = (buttons & BUST_PAD_DOWN) ? 1 : (buttons & BUST_PAD_UP) ? -1 : 0, dx = (buttons & BUST_PAD_RIGHT) ? 1 : (buttons & BUST_PAD_LEFT) ? -1 : 0;
	if (sc->ask) {   /* NO / YES */
		if (dy || dx) {
			sc->sub ^= 1; sc->cue = BUST_FE_SEL_CUE_MOVE; return true;
		}
		if (back || ((cross || start) && sc->sub == 0)) {
			sc->ask = 0; sc->cue = bust_fe_leave_cue(); return true;
		}
		if (cross || start) {
			rename_end(sc, sc->ask == 2);
			sc->ask = 0;
			sc->cue = BUST_FE_SEL_CUE_CONFIRM;
			bust_slot_screen_refresh(sc);
			return true;
		}
		return false;
	}
	int const rows = BUST_SLOT_GRID_ROWS + 1;
	if (dy) {
		int const ny = (sc->gy + rows + dy) % rows;
		if (ny == BUST_SLOT_GRID_ROWS) {
			sc->gx = sc->gx * 3 / BUST_SLOT_GRID_COLS;   /* into the buttons' row */
		} else if (sc->gy == BUST_SLOT_GRID_ROWS) {
			sc->gx = sc->gx * BUST_SLOT_GRID_COLS / 3 + 1;
		}
		sc->gy = ny;
		sc->cue = BUST_FE_SEL_CUE_MOVE;
		return true;
	}
	if (dx) {
		int const cols = sc->gy == BUST_SLOT_GRID_ROWS ? 3 : BUST_SLOT_GRID_COLS;
		sc->gx = (sc->gx + cols + dx) % cols;
		sc->cue = BUST_FE_SEL_CUE_MOVE;
		return true;
	}
	if (buttons & (BUST_PAD_L1 | BUST_PAD_R1)) {   /* the place in the name */
		int const n = (int)strlen(sc->edit), last = n;   /* 0 .. after the name's end */
		int const np = sc->place + ((buttons & BUST_PAD_R1) ? 1 : -1);
		if (np < 0 || np > last) {
			sc->cue = bust_fe_leave_cue(); return true;
		}
		sc->place = np;
		sc->cue = BUST_FE_SEL_CUE_MOVE;
		return true;
	}
	if (buttons & BUST_PAD_SQUARE) {
		sc->cue = edit_back(sc) ? BUST_FE_SEL_CUE_MOVE : bust_fe_leave_cue(); return true;
	}
	if (buttons & BUST_PAD_TRIANGLE) {
		edit_random(sc); sc->cue = BUST_FE_SEL_CUE_MOVE; return true;
	}
	bool const on_erase = sc->gy == BUST_SLOT_GRID_ROWS && sc->gx == BUST_SLOT_GRID_BACKSPACE;
	bool const on_finish = sc->gy == BUST_SLOT_GRID_ROWS && sc->gx == BUST_SLOT_GRID_FINISH;
	if (back) {   /* BACK (the pad's, the bar's) asks LEAVE WITHOUT THE NEW NAME? */
		sc->ask = 1; sc->sub = 0;
		sc->cue = bust_fe_leave_cue();
		return true;
	}
	if (start) {   /* Start goes to FINISH; on FINISH it asks */
		if (on_finish) {
			sc->ask = 2; sc->sub = 0; sc->cue = BUST_FE_SEL_CUE_CONFIRM;
		} else {
			sc->gy = BUST_SLOT_GRID_ROWS; sc->gx = BUST_SLOT_GRID_FINISH; sc->cue = BUST_FE_SEL_CUE_MOVE;
		}
		return true;
	}
	if (cross) {
		if (on_erase) {   /* BACKSPACE: the character before the place, as Square */
			sc->cue = edit_back(sc) ? BUST_FE_SEL_CUE_MOVE : bust_fe_leave_cue(); return true;
		}
		if (on_finish) {
			sc->ask = 2; sc->sub = 0; sc->cue = BUST_FE_SEL_CUE_CONFIRM; return true;
		}
		int const c = sc->gy == BUST_SLOT_GRID_ROWS ? ' ' : bust_slot_grid[sc->gy][sc->gx];
		sc->cue = edit_put(sc, c) ? BUST_FE_SEL_CUE_MOVE : bust_fe_leave_cue();   /* the soft sound a letter, an error when full */
		return true;
	}
	return false;
}

bool bust_slot_screen_input(bust_slot_screen *const sc, u32 const buttons)
{
	if (!sc) {
		return false;
	}
	sc->cue = 0;
	sc->left = false;
	sc->renamed = false;
	sc->taken = false;
	if (sc->open && sc->mode == BUST_SLOT_RENAME) {
		return rename_input(sc, buttons);   /* its own sounds */
	}
	bool const used = input(sc, buttons);
	if (used) {
		bust_slot_screen_refresh(sc);
	}
	if (used) {
		sc->cue = (buttons & (BUST_PAD_DOWN | BUST_PAD_UP | BUST_PAD_LEFT | BUST_PAD_RIGHT)) ? BUST_FE_SEL_CUE_MOVE : BUST_FE_SEL_CUE_CONFIRM;
	}
	if (sc->left || (used && (buttons & BUST_PAD_BACK))) {
		sc->cue = bust_fe_leave_cue();   /* every BACK: the back sound */
	}
	return used;
}

static bool input(bust_slot_screen *const sc, u32 const buttons)
{
	if (!sc->open) {
		return false;
	}
	bool const ok = (buttons & (BUST_PAD_CROSS | BUST_PAD_START)) != 0, back = (buttons & BUST_PAD_BACK) != 0;
	int const dir = (buttons & BUST_PAD_DOWN) ? 1 : (buttons & BUST_PAD_UP) ? -1 : 0;
	if (sc->mode == BUST_SLOT_PICK) {
		int const n = BUST_SLOT_COUNT;   /* the slots (BACK is the bottom bar's) */
		if (dir) {
			sc->cursor = (sc->cursor + n + dir) % n;
		} else if (back || (ok && sc->cursor == BUST_SLOT_COUNT)) {
			sc->open = false; sc->left = true;
		} else if (ok) {
			sc->erase_slot = sc->cursor; sc->mode = BUST_SLOT_ACTION; sc->sub = 0;
		}
		return dir || ok || back;
	}
	if (sc->mode == BUST_SLOT_ACTION) {
		int a[ACT_COUNT], k = actions(sc, a);
		if (dir) {
			sc->sub = (sc->sub + k + dir) % k;
		} else if (back) {
			sc->mode = BUST_SLOT_PICK;
		} else if (ok) {
			int const i = sc->erase_slot;
			switch (a[sc->sub]) {
			case ACT_LOAD: bust_slots_select(sc->slots, i); sc->open = false; break;
			case ACT_NEW: start_new(sc, i); slot_taken(sc, i); break;   /* an empty slot: nothing to lose */
			case ACT_COPY:
				if (used(sc, i)) {
					sc->mode = BUST_SLOT_COPY; sc->sub = 0;   /* over a used slot: asks */
				} else {
					copy_current(sc, i); slot_taken(sc, i);
				}
				break;
			case ACT_ERASE: sc->mode = BUST_SLOT_ERASE; sc->sub = 0; break;
			case ACT_RENAME: rename_begin(sc); break;
			default: sc->mode = BUST_SLOT_PICK; break;
			}
		}
		return dir || ok || back;
	}
	/* the confirmations: NO (first) or YES, side by side */
	if (dir || (buttons & (BUST_PAD_LEFT | BUST_PAD_RIGHT))) {
		sc->sub ^= 1;
	} else if (sc->mode == BUST_SLOT_RESTORE && (back || ok)) {
		bust_slots_resolve(sc->slots, sc->erase_slot, ok && sc->sub == 1);   /* BACK and NO keep the slot */
		int const next = bust_slots_conflict(sc->slots);
		if (next >= 0) {
			sc->erase_slot = next; sc->cursor = next; sc->sub = 0;
		} else if (sc->restore_close) {
			sc->open = false;
		} else {
			sc->mode = BUST_SLOT_PICK;
		}
		bust_slot_screen_refresh(sc);
	} else if (back || (ok && sc->sub == 0)) {
		sc->mode = BUST_SLOT_ACTION, sc->sub = 0;
	} else if (ok) {
		int const i = sc->erase_slot;
		if (sc->mode == BUST_SLOT_ERASE) {
			bust_slots_delete(sc->slots, i); sc->mode = BUST_SLOT_PICK;
		} else {
			copy_current(sc, i); slot_taken(sc, i);
		}
	}
	return dir || ok || back || (buttons & (BUST_PAD_LEFT | BUST_PAD_RIGHT));
}
