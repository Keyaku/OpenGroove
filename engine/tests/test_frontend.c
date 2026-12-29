/* test_frontend.c — the front end's rules (.claude/docs/mechanics/FrontEnd.md). */
#include <stdio.h>
#include <string.h>

#include "../src/format/lang.h"
#include "../src/game/frontend.h"
#include "../src/game/matcher.h"
#include "../src/game/repeat.h"
#include "../src/script/content.h"
#include "../src/script/menu.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* A press; on the select it waits out the intro first (the intro reads no input). */
static void press(bust_frontend *const f, u32 b)
{
	while (f->screen == BUST_FE_SELECT && !bust_sel_intro_done(&f->sel_intro)) {
		bust_fe_tick(f, 0);
	}
	while (f->screen == BUST_FE_MENU && !bust_menu_intro_done(&f->menu_intro)) {
		bust_fe_tick(f, 0);
	}
	bust_fe_tick(f, b);
	while (f->screen == BUST_FE_MENU && bust_menu_leaving(&f->menu_intro)) {
		bust_fe_tick(f, 0);   /* the menu's leave */
	}
}

/* Confirm the menu's cursor item and run its leave (the confirm's sound, the animation, the music's fade): the event it ends
 * with, and the number of ticks it took. */
static bust_fe_event menu_choose(bust_frontend *const f, int *ticks)
{
	while (!bust_menu_intro_done(&f->menu_intro)) {
		bust_fe_tick(f, 0);
	}
	bust_fe_event ev = bust_fe_tick(f, BUST_PAD_START);
	int t = 1;
	while (ev == BUST_FE_NONE && f->screen == BUST_FE_MENU && t < 400) {
		ev = bust_fe_tick(f, BUST_PAD_DOWN); t++;
	}
	if (ticks) {
		*ticks = t;
	}
	return ev;
}

int main(int const argc, char **const argv)
{
	{
		/* the menu's rows are a data file (engine/scripts/data/menus/main.bdat) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	printf("test: the front end\n");
	bust_records rec;
	bust_records_init(&rec);

	/* The slot table is the overlay's. */
	static int const want[14] = { 0, 2, 1, 3, 4, 5, 8, 6, 9, 7, 10, 11, 12, 13 };
	for (int i = 0; i < 14; i++) {
		CHECK(bust_fe_slot_dancer(i) == want[i], "slot %d", i);
	}

	/* The title: fade-in, blink, then Start goes to the menu. */
	bust_frontend f;
	bust_fe_init(&f, &rec, false);
	CHECK(f.screen == BUST_FE_TITLE, "starts on the title");
	CHECK(bust_fe_song(&f) == -1, "the title plays no song");
	for (int i = 0; i < 32; i++) {
		bust_fe_tick(&f, 0);
	}
	CHECK(f.fade == BUST_FE_FADE_FULL, "fade reaches 0x400 after 32 ticks (%d)", f.fade);
	{
		/* PUSH START BUTTON (the real game, 0x801a45a2): shown from the fade's end, hidden on tick 58, shown again on 84; on
		 * NTSC-U, whose overlay compares with 0x20 in place of 0x1a, on 64 and 96 */
		int const off = BUST_BY_REGION(58, 64), on = BUST_BY_REGION(84, 96);
		bust_frontend t = f;
		int vis[100] = { 0 };
		for (int i = 33; i < 100; i++) {
			bust_fe_tick(&t, 0);
			vis[i] = t.blink_on;
		}
		CHECK(vis[33] && vis[off - 1] && !vis[off] && !vis[on - 1] && vis[on], "the blink (%d %d %d %d %d)", vis[33], vis[off - 1], vis[off], vis[on - 1], vis[on]);
	}
	for (int i = 0; i < BUST_FE_BLINK_TICKS; i++) {
		bust_fe_tick(&f, 0);
	}
	{
		/* the port's fade-out: Start runs the fade down over 16 ticks, then the menu */
		bust_frontend o = f;
		bust_fe_set_title_fade_out(true);
		bust_fe_tick(&o, BUST_PAD_START);
		CHECK(o.cue == BUST_FE_CUE_CONFIRM && o.cue_bank == BUST_FE_BANK_MENU, "the confirm sounds at the press (%#x)", o.cue);
		int n = 0, late = 0;
		while (o.screen == BUST_FE_TITLE && n < 100) {
			bust_fe_tick(&o, BUST_PAD_START);
			if (o.cue == BUST_FE_CUE_CONFIRM) {
				late++;
			}
			n++;
		}
		CHECK(!late, "no confirm at the fade's end (%d)", late);
		bust_fe_set_title_fade_out(false);
		CHECK(o.screen == BUST_FE_MENU && n == 16 && o.fade == 0, "the fade-out: the menu after 16 ticks (%d)", n);
	}
	press(&f, BUST_PAD_START);
	CHECK(f.screen == BUST_FE_MENU, "Start leaves the title");
	/* the five rows of the script, the unavailable ones dimmed (the original draws all five), and EXTRA (the port's: its list
	 * offers CHEATS) */
	CHECK(f.menu_count == 6 && f.menu_row[0].art == BUST_FE_ITEM_LADDER && f.menu_row[1].art == BUST_FE_ITEM_VERSUS && !f.menu_row[1].enabled
		&& f.menu_row[2].enabled && f.menu_row[3].art == BUST_FE_ITEM_OPTION && f.menu_row[3].action == BUST_FE_ACT_MENU
		&& !f.menu_row[4].enabled, "the script's rows for one pad and no cleared run (%d)", f.menu_count);
	CHECK(bust_fe_menu_has_rows(&f, "extra") && f.menu_row[5].action == BUST_FE_ACT_MENU && !strcmp(f.menu_row[5].target, "extra"),
		"EXTRA is listed: its list offers rows");
	{
		bust_fe_row rows[BUST_FE_MENU_MAX];
		char title[BUST_FE_LABEL_MAX];
		bust_fe_menu_ctx const all = { true, true };
		int n = bust_script_menu_rows(NULL, "main", &all, rows, BUST_FE_MENU_MAX, title);
		CHECK(n == 6 && rows[1].enabled && rows[4].enabled && rows[4].action == BUST_FE_ACT_DANCE_VIEW, "two pads and a cleared run: six offered rows");
		CHECK(rows[5].action != BUST_FE_ACT_BACK, "the main menu has no BACK row");
		n = bust_script_menu_rows(NULL, "extra", &all, rows, BUST_FE_MENU_MAX, title);
		int const ra = n == 6;   /* RETROACHIEVEMENTS, in a build that has it */
#if defined(BUST_CHEEVOS)
		CHECK(ra && rows[4].action == BUST_FE_ACT_PAGE && !strcmp(rows[4].target, "retroachievements"), "RETROACHIEVEMENTS is EXTRA's fifth row (%d)", n);
#else
		CHECK(!ra, "a build without RetroAchievements has no row for it (%d)", n);
#endif
		CHECK(n == 5 + ra && rows[0].action == BUST_FE_ACT_MANUAL && rows[1].action == BUST_FE_ACT_NETWORK
			&& rows[2].action == BUST_FE_ACT_PAGE && !strcmp(rows[2].target, "cheats")
			&& rows[3].action == BUST_FE_ACT_PAGE && !strcmp(rows[3].target, "shaders")
			&& rows[4 + ra].action == BUST_FE_ACT_PAGE && !strcmp(rows[4 + ra].target, "debug"),
			"the extra list: MANUAL (the booklet), NETWORK (netplay), then CHEATS, SHADERS, RETROACHIEVEMENTS and DEBUG (pages), no BACK row: the bottom bar's (%d)", n);
		/* a machine of one graphics set takes no shader effect: no SHADERS row there */
		bust_menu_set_shaders(false);
		n = bust_script_menu_rows(NULL, "extra", &all, rows, BUST_FE_MENU_MAX, title);
		bool shaders = false;
		for (int i = 0; i < n; i++) {
			shaders |= rows[i].action == BUST_FE_ACT_PAGE && !strcmp(rows[i].target, "shaders");
		}
		CHECK(n == 4 + ra && !shaders && rows[2].action == BUST_FE_ACT_PAGE && !strcmp(rows[2].target, "cheats"), "no SHADERS row without a renderer for them (%d)", n);
		bust_menu_set_shaders(true);
		n = bust_script_menu_rows(NULL, "options", &all, rows, BUST_FE_MENU_MAX, title);
		CHECK(n == 5 && rows[0].action == BUST_FE_ACT_PAGE && !strcmp(rows[0].target, "sound") && rows[1].action == BUST_FE_ACT_PAGE && !strcmp(rows[1].target, "game") && rows[2].action == BUST_FE_ACT_SAVES && !strcmp(rows[2].label, "SAVES")
			&& rows[3].action == BUST_FE_ACT_CONTROLS && rows[4].action == BUST_FE_ACT_PC_SETTINGS
			&& !strcmp(title, "OPTIONS"), "the options list (%d)", n);
		CHECK(bust_script_menu_rows(NULL, "nothing", &all, rows, BUST_FE_MENU_MAX, title) < 0, "no such list");
	}
	CHECK(bust_fe_song(&f) == 0x1e, "the menu plays channel 0x1e");
	bust_lang_set(3);   /* the language's own menu song, 0x1e + 2 * language (songs 30 .. 39) */
	CHECK(bust_fe_song(&f) == 0x24, "the Italian menu plays song 0x24 (%d)", bust_fe_song(&f));
	bust_lang_set(0);

	/* The menu: no versus without two pads, no dance view before a clear: the cursor skips them. */
	press(&f, BUST_PAD_UP);
	CHECK(f.menu_cursor == 5, "Up wraps to EXTRA (%d)", f.menu_cursor);
	press(&f, BUST_PAD_UP);
	CHECK(f.menu_cursor == 3, "then over the dance view to the options (%d)", f.menu_cursor);
	press(&f, BUST_PAD_UP);
	CHECK(f.menu_cursor == 2, "and skips versus on the way up (%d)", f.menu_cursor);
	press(&f, BUST_PAD_DOWN);
	{
		/* the options open in place: no leave, the list's rows at once, its confirm cue; BACK and Triangle return */
		while (!bust_menu_intro_done(&f.menu_intro)) {
			bust_fe_tick(&f, 0);
		}
		bust_fe_event ev = bust_fe_tick(&f, BUST_PAD_START);
		CHECK(ev == BUST_FE_NONE && f.screen == BUST_FE_MENU && !bust_menu_leaving(&f.menu_intro) && !strcmp(f.menu_name, "options")
			&& f.menu_depth == 1 && f.menu_cursor == 0 && f.cue == BUST_FE_SEL_CUE_CONFIRM, "the options list opens in place (%s)", f.menu_name);
		bust_frontend o = f;
		press(&o, BUST_PAD_DOWN);
		press(&o, BUST_PAD_DOWN);
		CHECK(bust_fe_tick(&o, BUST_PAD_START) == BUST_FE_OPEN_SAVES, "SAVES opens the save slots");
		press(&o, BUST_PAD_DOWN);
		CHECK(bust_fe_tick(&o, BUST_PAD_START) == BUST_FE_OPEN_CONTROLS && !strcmp(o.menu_name, "options"), "CONTROLS is a row; the list stays");
		press(&o, BUST_PAD_DOWN);
		CHECK(bust_fe_tick(&o, BUST_PAD_START) == BUST_FE_OPEN_PC_SETTINGS && !strcmp(o.menu_name, "options"), "SYSTEM is a row; the list stays");
		CHECK(bust_fe_tick(&o, BUST_PAD_UP) == BUST_FE_NONE && bust_fe_tick(&o, BUST_PAD_UP) == BUST_FE_NONE &&
			bust_fe_tick(&o, BUST_PAD_UP) == BUST_FE_NONE && o.menu_cursor == 1 &&
			bust_fe_tick(&o, BUST_PAD_START) == BUST_FE_OPEN_PAGE && !strcmp(o.page, "game"), "GAME opens its page (menus/game.bdat)");
		press(&o, BUST_PAD_BACK);
		CHECK(!strcmp(o.menu_name, "main") && o.menu_depth == 0 && o.menu_cursor == 3 && !bust_menu_leaving(&o.menu_intro), "Triangle returns to the main menu on OPTION");
		bust_frontend b = f;
		press(&b, BUST_PAD_BACK);
		CHECK(!strcmp(b.menu_name, "main") && b.menu_cursor == 3 && b.cue == BUST_FE_CUE_BACK, "BACK (the bar's button) returns with the back sound");
		CHECK(bust_fe_perform(&b, BUST_FE_ACT_MENU, "options") == BUST_FE_NONE && !strcmp(b.menu_name, "options"), "a script's answer opens a list");
	}
	f = (bust_frontend){ 0 };
	bust_fe_init(&f, &rec, false);
	press(&f, BUST_PAD_START);
	while (!bust_menu_intro_done(&f.menu_intro)) {
		bust_fe_tick(&f, 0);
	}

	/* Cursor moves play 0x1f, confirms 0x24. */
	{
		bust_frontend g;
		bust_fe_init(&g, &rec, false);
		bust_fe_tick(&g, BUST_PAD_START);
		CHECK(g.cue == BUST_FE_CUE_CONFIRM, "leaving the title confirms");
		while (!bust_menu_intro_done(&g.menu_intro)) {
			bust_fe_tick(&g, 0);
		}
		bust_fe_tick(&g, BUST_PAD_DOWN);
		CHECK(g.cue == BUST_FE_SEL_CUE_MOVE && g.cue_bank == BUST_FE_BANK_SELECT, "the menu cursor moves with its bank's 0x101");
		bust_fe_tick(&g, 0);
		CHECK(g.cue == 0, "idle is silent");
	}

	/* The 1P select: closed slots are skipped. */
	press(&f, BUST_PAD_CROSS);
	CHECK(f.screen == BUST_FE_SELECT && f.kind == BUST_KIND_LADDER, "ladder select");
	CHECK(f.slot == 0, "first slot");
	bust_fe_tick(&f, BUST_PAD_DOWN);
	CHECK(f.slot == 0 && !bust_sel_intro_done(&f.sel_intro), "the intro ignores the pad");
	int intro_ticks = 1;
	while (!bust_sel_intro_done(&f.sel_intro) && intro_ticks < 200) {
		bust_fe_tick(&f, 0); intro_ticks++;
	}
	CHECK(intro_ticks == 78, "the intro ends on its 78th tick, as on the real game (%d)", intro_ticks);
	/* Drawn between ticks (frontend.h draw_sub): a sliding portrait is drawn between its last tick's angle and this one's,
	 * and on the ticks as it is */
	{
		static bust_frontend d;
		d = f;
		bust_fe_tick(&d, BUST_PAD_DOWN);
		bust_fe_tick(&d, 0);
		bust_fe_tick(&d, 0);
		bust_sel_intro di;
		bust_sel_slide ds[2];
		d.draw_sub = 0.5f;
		bust_fe_drawn_select(&d, &di, ds);
		int const a0 = d.sel_prev_slide[0].angle, a1 = d.sel_slide[0].angle;
		CHECK(d.sel_slide[0].phase != BUST_SLIDE_IDLE && a1 > a0 && ds[0].angle > a0 && ds[0].angle < a1 && bust_fe_moving(&d),
			"half-way between ticks the slide is half-way (%d .. %d: %d)", a0, a1, ds[0].angle);
		d.draw_sub = 0.0f;
		bust_fe_drawn_select(&d, &di, ds);
		CHECK(ds[0].angle == a1, "on the tick the slide is the tick's (%d)", ds[0].angle);
	}
	/* The wheel scrolls the list past ten rows, the cursor stays; a moved cursor brings the view back. */
	{
		bust_frontend w = f;
		bust_records all;
		memset(&all, 0, sizeof all);
		all.clear_a = all.clear_b = all.unlock5 = all.unlock3 = 1;
		w.records = &all;
		w.sel_wheel = 3;
		for (int t = 0; t < 40; t++) {
			bust_fe_tick(&w, 0);
		}
		CHECK(w.sel_top == 3 && w.slot == 0 && w.sel_scroll == 3 * BUST_FE_SEL_PITCH, "three notches: the view 3 rows down, the cursor on row 0 (top %d, scroll %d)", w.sel_top, w.sel_scroll);
		bust_fe_tick(&w, BUST_PAD_DOWN);
		for (int t = 0; t < 40; t++) {
			bust_fe_tick(&w, 0);
		}
		CHECK(w.slot == 1 && w.sel_top == 1, "Down moves the cursor to row 1 and the view to it (top %d)", w.sel_top);
		/* the touch screen's bar: eight rows shown; Up from row 0 goes to the last, the view's eighth */
		bust_fe_set_sel_shown(&w, 8);
		CHECK(bust_fe_sel_shown(&w) == 8, "eight rows shown (%d)", bust_fe_sel_shown(&w));
		bust_fe_tick(&w, BUST_PAD_UP); bust_fe_tick(&w, 0); bust_fe_tick(&w, BUST_PAD_UP);
		for (int t = 0; t < 40; t++) {
			bust_fe_tick(&w, 0);
		}
		CHECK(w.slot == 13 && w.sel_top == 6, "the last of 14 rows is the view's eighth (slot %d, top %d)", w.slot, w.sel_top);
		/* the bar gone, the ten rows again; back under it, the cursor's row comes into the view without a move */
		bust_fe_set_sel_shown(&w, 0);
		for (int t = 0; t < 40; t++) {
			bust_fe_tick(&w, 0);
		}
		CHECK(w.sel_top == 4, "ten rows again: the view's top is 4 (%d)", w.sel_top);
		bust_fe_set_sel_shown(&w, 8);
		for (int t = 0; t < 40; t++) {
			bust_fe_tick(&w, 0);
		}
		CHECK(w.slot == 13 && w.sel_top == 6, "the cursor's row is brought back above the bar (top %d)", w.sel_top);
	}
	/* A swipe on a side moves its own dancer: player 1's always, the opponent's only while Free Play picks it. */
	{
		bust_frontend s = f;
		s.sel_swipe[0] = 1;
		bust_fe_tick(&s, 0);
		CHECK(s.slot == 1 && s.cue == BUST_FE_SEL_CUE_MOVE, "a swipe on the left: the next dancer, with the move's sound (%d)", s.slot);
		/* the slide goes with the finger: to the left out of the panel and in from its right, where the pad's Down goes to
		 * the right; a swipe to the right the other way */
		for (int dir = -1; dir <= 1; dir += 2) {
			bust_frontend m = f;
			int x, width, out_x = 0, in_x = 0;
			m.sel_swipe[0] = dir;
			for (int t = 0; t < 40; t++) {
				bust_fe_tick(&m, 0);
				bust_sel_slide_place(&m.sel_slide[0], 20, 75, 185, &x, &width);
				if (m.sel_slide[0].phase == BUST_SLIDE_OUT) {
					out_x = x;
				} else if (m.sel_slide[0].phase == BUST_SLIDE_IN && !in_x) {
					in_x = x;
				}
			}
			CHECK(dir > 0 ? out_x < 20 && in_x > 20 : out_x > 20 && in_x < 20, "swipe %d: out to x %d, in from %d", dir, out_x, in_x);
		}
		{
			bust_frontend m = f;
			bust_fe_tick(&m, BUST_PAD_DOWN);
			CHECK(m.slot == 1 && m.sel_slide_dir[0] == 0, "the pad's Down keeps the original's slide");
		}
		bust_fe_tick(&s, 0);
		CHECK(s.slot == 1, "once");
		s.sel_swipe[1] = 1;
		bust_fe_tick(&s, 0);
		CHECK(s.slot == 1 && s.fp_slot == f.fp_slot, "nothing on the right in Story Mode");
		bust_fe_tick(&s, BUST_PAD_L1);
		bust_fe_tick(&s, 0);
		bust_fe_tick(&s, BUST_PAD_CROSS);
		CHECK(s.free_play && s.fp_phase == 1 && s.fp_slot == 1, "Free Play's opponent pick");
		s.sel_swipe[1] = -1;
		bust_fe_tick(&s, 0);
		CHECK(s.fp_slot == 2 && s.slot == 1 && s.sel_slide_dir[1] == 1, "to the right on the second side: the opponent's next, its slide to the right (%d, %d, %d)",
			s.fp_slot, s.slot, s.sel_slide_dir[1]);
		for (int k = 0; k < 2; k++) {
			s.sel_swipe[1] = 1;
			bust_fe_tick(&s, 0);
		}
		CHECK(s.fp_slot == 0 && s.slot == 1 && s.sel_slide_dir[1] == 0, "to the left: the one before, its slide to the left (%d, %d, %d)",
			s.fp_slot, s.slot, s.sel_slide_dir[1]);
		s.sel_swipe[0] = 1;
		bust_fe_tick(&s, 0);
		CHECK(s.slot == 2 && s.fp_slot == 0 && s.chosen == bust_fe_slot_dancer(2), "the left still player 1's, and it is the one chosen (%d)", s.slot);
	}
	/* Holding Down (0x800a18e4): one step on the press, the next after 20 ticks held, then every 10. */
	{
		bust_frontend h = f;
		press(&h, 0);
		bust_fe_set_held(&h, BUST_PAD_DOWN);
		bust_fe_tick(&h, BUST_PAD_DOWN);
		int moves[4] = { 0 }, n = 0, last = h.slot;
		for (int t = 1; t <= BUST_REPEAT_FIRST + 2 * BUST_REPEAT_NEXT; t++) {
			if (n >= 4) {
				break;
			}
			bust_fe_tick(&h, 0);
			if (h.slot != last) {
				moves[n++] = t; last = h.slot;
			}
		}
		CHECK(n >= 3 && moves[0] == BUST_REPEAT_FIRST && moves[1] == BUST_REPEAT_FIRST + BUST_REPEAT_NEXT && moves[2] == BUST_REPEAT_FIRST + 2 * BUST_REPEAT_NEXT, "the hold repeats at FIRST, + NEXT, + 2 NEXT ticks (%d %d %d)", moves[0], moves[1], moves[2]);
	}
	for (int i = 0; i < 9; i++) {
		press(&f, BUST_PAD_DOWN);
	}
	CHECK(f.slot == 9, "slot 9 after nine Downs");
	press(&f, BUST_PAD_DOWN);
	CHECK(f.slot == 0, "slots 10..13 are locked: the cursor wraps to 0 (%d)", f.slot);
	rec.clear_a = 1;
	for (int i = 0; i < 10; i++) {
		press(&f, BUST_PAD_DOWN);
	}
	CHECK(f.slot == 10, "slot 10 opens with the first clear (%d)", f.slot);
	press(&f, BUST_PAD_UP);
	press(&f, BUST_PAD_UP);
	CHECK(f.slot == 8, "Up goes back (%d)", f.slot);
	press(&f, BUST_PAD_SQUARE);
	CHECK(!f.costume_b, "Square does not toggle the costume (the pad's costume is SELECT held at the confirm)");
	bust_fe_costume_toggle(&f);
	CHECK(f.costume_b, "the costume button (a click or a tap) asks for costume B");
	press(&f, 0);
	{
		/* Triangle (the port's) and the song's end (the original's) leave through the 32-tick fade (0x801ca838 += 0x20) */
		bust_frontend back = f;
		press(&back, BUST_PAD_BACK);
		CHECK(back.screen == BUST_FE_SELECT && back.sel_intro.leaving, "Triangle starts the fade");
		int t = 0;
		while (back.screen == BUST_FE_SELECT && t < 100) {
			bust_fe_tick(&back, BUST_PAD_DOWN); t++;
		}
		CHECK(back.screen == BUST_FE_MENU && t == 32 && back.slot == f.slot, "the menu after the fade (%d ticks), the pad ignored", t);
		bust_frontend song = f;
		bust_fe_select_song_ended(&song);
		t = 0;
		while (song.screen == BUST_FE_SELECT && t < 100) {
			bust_fe_tick(&song, 0); t++;
		}
		CHECK(song.screen == BUST_FE_TITLE && t == 32, "the song's end leaves to the title, next mode 5 (%d ticks)", t);
		/* Start with Select held (SELECT 0x8009d314 phase 2): the fade with the music's 0x50, then the menu (next mode 9) */
		bust_frontend ss = f;
		bust_fe_set_held(&ss, BUST_PAD_SELECT);
		press(&ss, BUST_PAD_START);
		CHECK(ss.sel_intro.leaving && ss.music_fade_request == 0x50, "Start with Select leaves, fading the music");
		bust_fe_set_held(&ss, 0);
		t = 0;
		while (ss.screen == BUST_FE_SELECT && t < 100) {
			bust_fe_tick(&ss, 0); t++;
		}
		CHECK(ss.screen == BUST_FE_MENU && t <= 33, "Start with Select: the menu (%d ticks)", t);
		/* Cross with Select held confirms in costume B (the original's Select at the confirm) */
		bust_frontend cb = f;
		cb.costume_b = false;
		CHECK(!bust_fe_costume_shown(&cb), "the toggle on A: A shown");
		bust_fe_set_held(&cb, BUST_PAD_SELECT);
		CHECK(bust_fe_costume_shown(&cb) && !cb.costume_b, "Select held: B shown, the toggle untouched");
		bust_fe_set_held(&cb, 0);
		CHECK(!bust_fe_costume_shown(&cb), "Select let go: A again");
		bust_fe_set_held(&cb, BUST_PAD_SELECT);
		press(&cb, BUST_PAD_CROSS);
		CHECK(cb.costume_b && cb.sel_intro.confirm, "Cross with Select held: costume B (%d, confirm %d)", cb.costume_b, cb.sel_intro.confirm);
	}
	/* The confirm (the real game, .claude/docs/decomp/overlay_select.md "The choosing state and the confirm"): the curtain shuts 28
	 * ticks after the confirm tick, the shake runs 15 more, the voice wait ends 50 ticks after the curtain shut, the exit
	 * (columns, header, the picture tube) and the music's fade follow; the next mode comes on the 160th tick after the
	 * confirm (frame 281 of the trace for a confirm at frame 121). */
	{
		/* the port's Free Play: L1 / R1 switch it; the first confirm only sounds and opens the opponent's pick, which moves
		 * its own cursor; Triangle goes back; the second confirm runs the select's curtain and ends in START_FREE_PLAY */
		bust_frontend m = f;
		bust_fe_tick(&m, BUST_PAD_R1);
		CHECK(m.free_play && m.cue == BUST_FE_SEL_CUE_MOVE, "R1 switches to Free Play with a sound");
		bust_fe_tick(&m, BUST_PAD_START);
		CHECK(m.fp_phase == 1 && m.cue == BUST_FE_SEL_CUE_CONFIRM && !m.sel_intro.confirm && bust_fe_dancer(&m) == 9,
			"the first confirm keeps dancer 9, sounds, no curtain");
		bust_fe_tick(&m, BUST_PAD_L1);
		CHECK(m.free_play, "the shoulders do nothing in the opponent's pick");
		bust_fe_tick(&m, BUST_PAD_DOWN);
		CHECK(m.slot == 8 && m.fp_slot == 9, "the opponent's cursor moves, the own stays (%d %d)", m.slot, m.fp_slot);
		bust_frontend back = m;
		bust_fe_tick(&back, BUST_PAD_BACK);
		CHECK(back.fp_phase == 0 && back.screen == BUST_FE_SELECT && !back.sel_intro.leaving, "Triangle goes back to the own pick");
		bust_fe_tick(&m, BUST_PAD_START);
		bust_fe_event e2 = BUST_FE_NONE;
		for (int t = 0; t < 400; t++) {
			if (e2 != BUST_FE_NONE) {
				break;
			}
			e2 = bust_fe_tick(&m, 0);
		}
		CHECK(e2 == BUST_FE_START_FREE_PLAY && bust_fe_dancer(&m) == 9 && m.fp_opponent == bust_fe_slot_dancer(9),
			"Free Play starts dancer 9 against slot 9's (%d, %d)", e2, m.fp_opponent);
		bust_frontend s2 = f;
		bust_fe_tick(&s2, BUST_PAD_L1);
		bust_fe_tick(&s2, BUST_PAD_L1);
		CHECK(!s2.free_play, "L1 twice is Story Mode again");
		bust_frontend s3 = m;
		bust_fe_open_free_play(&s3);
		CHECK(s3.screen == BUST_FE_SELECT && s3.free_play && s3.fp_phase == 0, "back from a Free Play round: Free Play again, at the own dancer's pick");
	}
	{
		bust_frontend m = f;
		bust_fe_tick(&m, BUST_PAD_UP);
		CHECK(m.cue == BUST_FE_SEL_CUE_MOVE && m.cue_bank == BUST_FE_BANK_SELECT, "a cursor move plays the select's 0x101 (%#x, bank %d)", m.cue, m.cue_bank);
	}
	CHECK(bust_fe_tick(&f, BUST_PAD_START) == BUST_FE_NONE && f.cue == BUST_FE_SEL_CUE_CONFIRM && f.cue_bank == BUST_FE_BANK_SELECT,
		"the confirm begins the curtain with the select's 0x100 (%#x)", f.cue);
	int ticks = 0, shut_at = -1, slam_at = -1;
	bust_fe_event ev = BUST_FE_NONE;
	while (ev == BUST_FE_NONE && ticks < 400) {
		ev = bust_fe_tick(&f, BUST_PAD_DOWN);
		ticks++;
		if (shut_at < 0 && f.sel_intro.curtain[0] == 0xdf) {
			shut_at = ticks;
		}
		if (f.cue == BUST_FE_SEL_CUE_SLAM && f.cue_bank == BUST_FE_BANK_SELECT) {
			CHECK(slam_at < 0, "one slam"); slam_at = ticks;
		}
	}
	CHECK(slam_at == 28, "the slam 0x102 sounds as the curtain shuts (%d)", slam_at);
	CHECK(f.slot == 8, "the pad is ignored once confirmed");
	CHECK(shut_at == 28, "the curtain shuts on the 28th tick (%d)", shut_at);
	CHECK(ticks == 160 && ev == BUST_FE_START_LADDER && bust_fe_dancer(&f) == 9,
		"the run starts on the 160th tick (%d) with slot 8 = dancer 9 (%d)", ticks, bust_fe_dancer(&f));

	/* The menu grows: versus with two pads, the dance view after a clear. */
	rec.cleared[3] = 1;
	bust_fe_init(&f, &rec, true);
	press(&f, BUST_PAD_START);
	CHECK(f.menu_count == 6 && f.menu_row[1].enabled && f.menu_row[4].enabled && f.menu_row[4].art == BUST_FE_ITEM_DANCE_VIEW,
		"six offered rows with two pads and a clear (%d)", f.menu_count);
	f.menu_cursor = 4;
	press(&f, BUST_PAD_START);
	CHECK(f.screen == BUST_FE_SELECT && f.kind == BUST_KIND_DANCE_VIEW, "dance view select");
	CHECK(bust_fe_slot_dancer(f.slot) == 3, "only the cleared dancer is open (%d)", bust_fe_slot_dancer(f.slot));
	press(&f, BUST_PAD_DOWN);
	CHECK(bust_fe_slot_dancer(f.slot) == 3, "the cursor stays on it");

	/* The versus select's cursor frames pulse (SELECT2P 0x800a0674, checked against the real game's frames): 255 for 8 ticks,
	 * a dip to 128 at the 23rd, 255 again at the 39th (the angle wraps); a locked port stays at 255. */
	{
		bust_records r3;
		bust_records_init(&r3);
		bust_frontend v;
		bust_fe_init(&v, &r3, true);
		bust_fe_open_versus(&v);
		/* the intro: the pad is ignored, the pulse starts with its sub-state 2 */
		int waited = 0;
		while (!bust_vs_intro_done(&v.vs_intro) && waited < 400) {
			if (v.vs_intro.sub < 2) {
				CHECK(v.v_pulse_t[0] == 0, "no pulse before the cells");
			}
			bust_fe_tick2(&v, BUST_PAD_RIGHT, 0);
			waited++;
		}
		CHECK(v.v_cursor[0] == 1 && waited == 105, "the intro (%d ticks: 32 + 18 + 31 + 4 + 20) ignores the pad", waited);
		v.v_pulse_t[0] = v.v_pulse_a[0] = 0;
		int shade[41];
		for (int t = 1; t <= 40; t++) {
			bust_fe_tick2(&v, 0, 0); shade[t] = bust_fe_vs_cursor_shade(&v, 0);
		}
		CHECK(shade[7] == 255 && shade[23] == 128 && shade[38] < 255 && shade[39] == 255, "the pulse (%d %d %d %d)", shade[7], shade[23], shade[38], shade[39]);
		for (int t = 0; t < 20; t++) {
			bust_fe_tick2(&v, 0, 0);
		}
		bust_fe_tick2(&v, 0, BUST_PAD_START);
		bust_fe_tick2(&v, 0, 0);
		CHECK(bust_fe_vs_cursor_shade(&v, 1) == 255 && bust_fe_vs_cursor_shade(&v, 0) < 255, "a locked port's frame is steady (%d, %d)",
			bust_fe_vs_cursor_shade(&v, 1), bust_fe_vs_cursor_shade(&v, 0));
	}

	/* The versus select: two cursors on the 2 x 7 grid, locks, then P1 picks the stage. */
	{
		bust_records r2;
		bust_records_init(&r2);
		bust_frontend g;
		bust_fe_init(&g, &r2, true);
		bust_fe_tick(&g, BUST_PAD_START);
		while (!bust_menu_intro_done(&g.menu_intro)) {
			bust_fe_tick(&g, 0);
		}
		g.menu_cursor = 1;
		CHECK(g.menu_row[1].action == BUST_FE_ACT_VERSUS && g.menu_row[1].enabled, "versus is the second row, offered with two pads");
		bust_fe_set_two_pads(&g, false);
		CHECK(g.menu_row[1].action == BUST_FE_ACT_VERSUS && !g.menu_row[1].enabled && g.menu_cursor == 1, "one input: versus not offered, the cursor still on it (%d)", g.menu_cursor);
		/* the port's: the row not offered can be chosen, and says what it needs (the app's notice) instead of opening */
		CHECK(bust_fe_tick(&g, BUST_PAD_CROSS) == BUST_FE_NONE && g.screen == BUST_FE_MENU && g.versus_locked, "choosing it asks for the notice and opens nothing");
		g.versus_locked = false;
		bust_fe_tick(&g, BUST_PAD_DOWN);
		bust_fe_tick(&g, BUST_PAD_UP);
		CHECK(g.menu_cursor == 1, "the cursor comes back onto it (%d)", g.menu_cursor);
		bust_fe_set_two_pads(&g, true);
		CHECK(g.menu_row[1].enabled, "a second input: versus offered again");
		g.menu_cursor = 1;
		menu_choose(&g, NULL);
		CHECK(g.screen == BUST_FE_VERSUS, "the versus select opens");
		while (!bust_vs_intro_done(&g.vs_intro)) {
			bust_fe_tick2(&g, 0, 0);
		}
		/* The grid cells are the overlay's: row 0 10,0,2,1,3,4,11 / row 1 12,5,8,6,9,7,13. */
		CHECK(bust_fe_vs_cell_dancer(0) == 10 && bust_fe_vs_cell_dancer(6) == 11 && bust_fe_vs_cell_dancer(7) == 12 && bust_fe_vs_cell_dancer(13) == 13, "grid cells");
		CHECK(!bust_fe_vs_cell_open(&g, 0) && bust_fe_vs_cell_open(&g, 1) && !bust_fe_vs_cell_open(&g, 6) && !bust_fe_vs_cell_open(&g, 13), "secret cells are locked without records");
		{
			/* the port's: the stage the original's picker never offers (ROBO's, the list's last) opens with its dancer */
			bust_frontend o = g;
			bust_records all;
			memset(&all, 0, sizeof all);
			all.clear_a = all.clear_b = all.unlock5 = all.unlock3 = 1;
			int const last = bust_fe_vs_stage_count() - 1;
			CHECK(bust_fe_vs_stage_id(last) == 11 && !bust_fe_vs_stage_open(&o, last) && bust_fe_vs_stage_open(&o, 0), "ROBO's stage is not offered while its dancer is locked");
			all.clear_b = 0;
			o.records = &all;
			CHECK(!bust_fe_vs_stage_open(&o, last) && bust_fe_vs_stage_open(&o, last - 1), "the first clear opens KAPO's stage, not ROBO's");
			all.clear_b = 1;
			CHECK(bust_fe_vs_stage_open(&o, last), "offered once its dancer is open");
		}
		{
			/* EXIT held by the pointer leaves after 2 s, whatever is chosen; let go before that it does not */
			bust_frontend h = g;
			h.v_exit_held = true;
			for (int t = 0; t < BUST_VS_EXIT_HOLD - 1; t++) {
				bust_fe_tick2(&h, 0, 0);
			}
			CHECK(!h.vs_intro.leaving && h.v_exit_hold == BUST_VS_EXIT_HOLD - 1, "held a tick short: still there (%d)", h.v_exit_hold);
			bust_frontend let = h;
			let.v_exit_held = false;
			bust_fe_tick2(&let, 0, 0);
			CHECK(!let.vs_intro.leaving && let.v_exit_hold == 0, "let go: the hold starts over");
			h.v_phase[0] = 2;
			bust_fe_tick2(&h, 0, 0);
			CHECK(h.vs_intro.leaving && h.v_exit_hold == 0, "held whole: it leaves, player 1 locked too");
		}
		{
			/* player 1's own BACK held does the same, without the pointer; player 2's does not */
			bust_frontend h = g;
			bust_fe_set_held(&h, BUST_PAD_BACK);
			bust_fe_tick2(&h, BUST_PAD_BACK, 0);   /* the press: its tag up */
			for (int t = 1; t < BUST_VS_EXIT_HOLD - 1; t++) {
				bust_fe_tick2(&h, 0, 0);
			}
			CHECK(!h.vs_intro.leaving && h.v_leave[0] && h.v_exit_hold == BUST_VS_EXIT_HOLD - 1, "P1's BACK held a tick short: still there (%d)", h.v_exit_hold);
			bust_fe_tick2(&h, 0, 0);
			CHECK(h.vs_intro.leaving, "P1's BACK held whole: it leaves");
			bust_frontend h2 = g;
			bust_fe_set_held2(&h2, BUST_PAD_BACK);
			for (int t = 0; t < BUST_VS_EXIT_HOLD + 5; t++) {
				bust_fe_tick2(&h2, 0, 0);
			}
			CHECK(!h2.vs_intro.leaving && h2.v_exit_hold == 0, "P2's BACK held: nothing");
			/* a network select: the caller counts this device's own player's hold (v_exit_held), whatever side it plays */
			bust_frontend h3 = g;
			h3.v_leave_alone = true;
			for (int t = 0; t < BUST_VS_EXIT_HOLD; t++) {
				h3.v_exit_held = true;
				bust_fe_tick2(&h3, 0, t == 0 ? BUST_PAD_BACK : 0);
			}
			CHECK(h3.vs_intro.leaving, "a network select: player 2's own hold leaves");
		}
		{
			/* a network select: one tag and its player's confirm leave; on one device they do not */
			bust_frontend n = g;
			n.v_leave_alone = true;
			bust_fe_tick2(&n, 0, BUST_PAD_BACK);
			CHECK(n.v_leave[1] && !n.vs_intro.leaving, "a network select: P2's BACK puts its tag up");
			bust_fe_tick2(&n, BUST_PAD_CROSS, 0);
			CHECK(!n.vs_intro.leaving, "the other player's confirm does not leave");
			bust_fe_tick2(&n, 0, BUST_PAD_CROSS);
			CHECK(n.vs_intro.leaving, "P2's own confirm under its tag leaves");
			bust_frontend o = g;
			bust_fe_tick2(&o, 0, BUST_PAD_BACK);
			bust_fe_tick2(&o, 0, BUST_PAD_CROSS);
			CHECK(!o.vs_intro.leaving, "on one device one tag leaves nothing");
		}
		{
			/* leaving (the port's tags): BACK puts a player's tag up (their cursor then reads BACK
			 * alone), BACK again takes it down; with both up either player's confirm leaves, 32 ticks of fade */
			bust_frontend b = g;
			bust_fe_tick2(&b, 0, BUST_PAD_BACK);
			CHECK(b.v_leave[1] && !b.v_leave[0] && b.v_leave_order[0] == 1 && b.cue == BUST_FE_CUE_BACK, "P2's BACK: P2's tag, the back sound");
			int const c1 = b.v_cursor[1];
			bust_fe_tick2(&b, BUST_PAD_START, BUST_PAD_RIGHT | BUST_PAD_START);
			CHECK(b.v_cursor[1] == c1 && b.v_phase[1] == 0 && b.screen == BUST_FE_VERSUS && !b.vs_intro.leaving, "a tagged player neither moves nor confirms, one tag leaves nothing");
			CHECK(b.v_phase[0] == 1, "the other player chooses as before");
			bust_fe_tick2(&b, BUST_PAD_BACK, 0);
			CHECK(b.v_phase[0] == 0 && !b.v_leave[0], "P1's BACK unlocks first");
			bust_fe_tick2(&b, BUST_PAD_BACK, 0);
			CHECK(b.v_leave[0] && b.v_leave_order[1] == 0, "then puts P1's tag up, second");
			bust_frontend u = b;
			bust_fe_tick2(&u, 0, BUST_PAD_BACK);
			CHECK(!u.v_leave[1] && u.v_leave_order[0] == 0 && u.v_leave_order[1] == -1, "P2's BACK again: its tag down, P1's first");
			bust_fe_tick2(&b, 0, BUST_PAD_CROSS);
			CHECK(b.vs_intro.leaving && b.cue == BUST_FE_CUE_SELECT_EXIT, "both tags: P2's confirm leaves, the select's exit sound");
			int t = 0;
			while (b.screen == BUST_FE_VERSUS && t < 100) {
				bust_fe_tick2(&b, 0, 0); t++;
			}
			CHECK(b.screen == BUST_FE_MENU && t == 32 && b.v_phase[0] == 0, "and fades to the menu (%d ticks)", t);
			bust_frontend e = g;
			bust_fe_select_song_ended(&e);
			t = 0;
			while (e.screen == BUST_FE_VERSUS && t < 100) {
				bust_fe_tick2(&e, 0, 0); t++;
			}
			CHECK(e.screen == BUST_FE_TITLE && t == 32, "its song's end leaves to the title (%d ticks)", t);
			/* Start with Select (SELECT2P 0x8009d298, either pad there): player 1's pad only, the port's */
			bust_frontend sv = g;
			bust_fe_set_held2(&sv, BUST_PAD_SELECT);
			bust_fe_tick2(&sv, 0, BUST_PAD_START);
			CHECK(!sv.vs_intro.leaving, "P2's Start with Select does not leave");
			sv = g;
			bust_fe_set_held(&sv, BUST_PAD_SELECT);
			bust_fe_tick2(&sv, BUST_PAD_START, 0);
			CHECK(sv.vs_intro.leaving && sv.music_fade_request == 0x50 && sv.v_phase[0] == 0, "P1's Start with Select leaves, nothing locked");
			bust_fe_set_held(&sv, 0);
			t = 0;
			while (sv.screen == BUST_FE_VERSUS && t < 100) {
				bust_fe_tick2(&sv, 0, 0); t++;
			}
			CHECK(sv.screen == BUST_FE_MENU, "P1's Start with Select: the menu");
		}
		bust_fe_tick2(&g, BUST_PAD_RIGHT, BUST_PAD_DOWN);
		CHECK(g.v_cursor[0] == 2 && g.v_cursor[1] == 9, "P1 moves right, P2 down by 7 (%d, %d)", g.v_cursor[0], g.v_cursor[1]);
		bust_fe_tick2(&g, BUST_PAD_LEFT, 0);
		bust_fe_tick2(&g, BUST_PAD_LEFT, 0);
		CHECK(g.v_cursor[0] == 5, "Left steps past the locked cells, wrapping in the row (cells 0 and 6 are closed: 1 -> 5; SELECT2P 0x800a284c) (%d)", g.v_cursor[0]);
		bust_fe_tick2(&g, BUST_PAD_RIGHT, 0);
		CHECK(g.v_cursor[0] == 1, "Right steps past them the other way (5 -> 1, 0x800a28e0) (%d)", g.v_cursor[0]);
		{
			/* SELECT2P 0x800a237c..0x800a2490: SELECT at the lock gives B; the second to lock on the same dancer takes the
			 * first's costume flipped */
			bust_frontend c = g;
			c.v_cursor[1] = c.v_cursor[0];
			bust_fe_tick2(&c, BUST_PAD_CROSS | BUST_PAD_SELECT, 0);
			bust_fe_tick2(&c, 0, BUST_PAD_START);
			CHECK(c.v_costume[0] == 1 && c.v_costume[1] == 0, "same dancer: P1 B by SELECT, P2 the other (%d %d)", c.v_costume[0], c.v_costume[1]);
			bust_frontend d = g;
			bust_fe_tick2(&d, BUST_PAD_START, BUST_PAD_CROSS | BUST_PAD_SELECT);
			CHECK(d.v_costume[0] == 0 && d.v_costume[1] == 1, "different dancers: SELECT alone decides (%d %d)", d.v_costume[0], d.v_costume[1]);
		}
		/* SELECT2P 0x800a2258: the first to lock picks the stage (phase 1), the second is ready at once (phase 2); port 0 is
		 * handled first in a tick */
		bust_fe_tick2(&g, BUST_PAD_START, BUST_PAD_START);
		CHECK(g.v_phase[0] == 1 && g.v_phase[1] == 2 && g.v_picker == 0, "P1 locks first and picks, P2 is ready (%d %d)", g.v_phase[0], g.v_phase[1]);
		{
			/* SELECT2P 0x800a0bd8 on the real game's RAM (P1 the picker from frame 261): the stage frame's red = green at
			 * frames 269, 271, ..., 301, i.e. ticks 9, 11, ..., 41 counting the tick that made the picker as 1 */
			static int const fade_want[17] = { 231, 207, 185, 166, 150, 138, 131, 128, 131, 138, 150, 166, 185, 207, 231, 255, 255 };
			bust_frontend p = g;
			CHECK(bust_fe_vs_stage_frame_rgb(&p) == 0xffff00u, "the picker's first tick: steady yellow");
			for (int tick = 2, i = 0; tick <= 41; tick++) {
				bust_fe_tick2(&p, 0, 0);
				if (tick < 9 || (tick & 1) == 0) {
					continue;
				}
				u32 const rgb = bust_fe_vs_stage_frame_rgb(&p), v = (u32)fade_want[i++];
				CHECK(rgb == ((v << 16) | (v << 8)), "the stage frame at tick %d: %06x, want %02x%02x00", tick, rgb, v, v);
			}
			bust_frontend q = g;
			q.v_phase[0] = 2;
			CHECK(bust_fe_vs_stage_frame_rgb(&q) == 0xffff00u, "a picked stage's frame is steady");
			q.v_picker = -1;
			CHECK(bust_fe_vs_stage_frame_rgb(&q) == 0x0000ffu, "with no picker the frame is blue");
		}
		{
			/* Triangle: the picker unlocks and hands the stage to the ready partner; the partner backing out unlocks */
			bust_frontend h = g;
			bust_fe_tick2(&h, BUST_PAD_BACK, 0);
			CHECK(h.v_phase[0] == 0 && h.v_phase[1] == 1 && h.v_picker == 1, "the stage passes to P2 (%d %d, picker %d)", h.v_phase[0], h.v_phase[1], h.v_picker);
			bust_frontend k = g;
			bust_fe_tick2(&k, 0, BUST_PAD_BACK);
			CHECK(k.v_phase[0] == 1 && k.v_phase[1] == 0, "P2 unlocks (%d %d)", k.v_phase[0], k.v_phase[1]);
		}
		bust_fe_tick2(&g, BUST_PAD_RIGHT, 0);
		CHECK(g.v_stage == 1, "P1 picks the stage");
		bust_fe_event start_ev = bust_fe_tick2(&g, BUST_PAD_START, 0);
		CHECK(start_ev == BUST_FE_NONE && bust_vs_exiting(&g.vs_intro) && g.cue == BUST_FE_SEL_CUE_CONFIRM, "both ready: the exit begins");
		int exit_ticks = 0;
		while (start_ev == BUST_FE_NONE && exit_ticks < 300) {
			start_ev = bust_fe_tick2(&g, BUST_PAD_BACK, BUST_PAD_START); exit_ticks++;
		}
		CHECK(exit_ticks == 102, "the battle 102 ticks after the confirm, as on the real game (%d)", exit_ticks);
		CHECK(start_ev == BUST_FE_START_VERSUS && g.v_dancer[0] == 0 && g.v_dancer[1] == 8 && g.v_stage_id == 2, "start: dancers %d %d, stage %d", g.v_dancer[0], g.v_dancer[1], g.v_stage_id);
		CHECK(g.cue == 0, "the battle's start makes no menu sound (%d)", g.cue);
	}

	/* The title idles out. */
	bust_fe_init(&f, &rec, false);
	for (int i = 0; i < BUST_FE_IDLE_TICKS + 2; i++) {
		bust_fe_tick(&f, 0);
	}
	CHECK(f.demo_due && f.screen == BUST_FE_TITLE, "idle -> demo, back on the title");

	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
