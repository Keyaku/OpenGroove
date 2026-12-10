/* shader_test.c — see shader_test.h. */
#include "shader_test.h"

#include <stdio.h>
#include <string.h>

#include "../script/layout.h"
#include "../script/page.h"
#include "hud.h"
#include "option_page.h"
#include "translate.h"

/* The rows: while it measures, the step's line and the progress (its percentage the value, the bar beside it); at the end
 * the two rates, the verdict and OK. Lines are plain rows, which wrap to a second line where a heading would lose words. */
enum { ROW_WITH, ROW_WITHOUT, ROW_VERDICT, ROW_OK, RESULT_ROWS };
enum { FAILED_OK = 1 };

static bool ended(bust_shader_test const *const t) { return t->stage == BUST_STEST_DONE || t->stage == BUST_STEST_FAILED; }

void bust_shader_test_open(bust_shader_test *const t)
{
	memset(t, 0, sizeof *t);
	t->open = true;
	t->stage = BUST_STEST_LOADING;
}

void bust_shader_test_close(bust_shader_test *const t) { t->open = false; }

void bust_shader_test_progress(bust_shader_test *const t, int const stage, int const permille)
{
	t->stage = stage;
	t->permille = permille < 0 ? 0 : permille > 1000 ? 1000 : permille;
}

void bust_shader_test_result(bust_shader_test *const t, int const fps_with, int const fps_without, bool const slow)
{
	t->stage = BUST_STEST_DONE;
	t->permille = 1000;
	t->fps_with = fps_with;
	t->fps_without = fps_without;
	t->slow = slow;
}

void bust_shader_test_fail(bust_shader_test *const t) { t->stage = BUST_STEST_FAILED; }

bool bust_shader_test_input(bust_shader_test *const t, u32 const buttons)
{
	if (!t->open) {
		return false;
	}
	t->cue = 0;
	bool const back = (buttons & (BUST_PAD_BACK | BUST_PAD_TRIANGLE)) != 0;
	if (!ended(t)) {
		if (back && !t->stop) {
			t->stop = true;
			t->cue = bust_fe_leave_cue();
		}
		return true;   /* nothing else reaches the page under it meanwhile */
	}
	if (back || (buttons & (BUST_PAD_CROSS | BUST_PAD_START))) {
		bust_shader_test_close(t);
		t->cue = back ? bust_fe_leave_cue() : BUST_FE_SEL_CUE_CONFIRM;
	}
	return true;
}

bool bust_shader_test_point(bust_shader_test const *const t, int const row)
{
	return t->open && ((t->stage == BUST_STEST_DONE && row == ROW_OK) || (t->stage == BUST_STEST_FAILED && row == FAILED_OK));
}

/* The rows both drawings show (the disc's art, else the plain text), and the cursor's (-1 none). The texts live in static
 * buffers, kept until the next call. */
static int rows_of(bust_shader_test const *const t, bust_fe_list_row *const rows, int *const cursor)
{
	static char const *const steps[] = { "shader_test.loading", "shader_test.without", "shader_test.compiling", "shader_test.with" };
	static char with[32], without[32], percent[16];
	static bust_fe_widget bar;
	int n = 0;
	*cursor = -1;
	if (t->stage == BUST_STEST_DONE) {
		/* the number written here, the unit alone translated: a translator's text is never a format */
		char const *const unit = bust_tr_text("shader_test.fps");
		snprintf(with, sizeof with, "%d %s", t->fps_with, unit);
		snprintf(without, sizeof without, "%d %s", t->fps_without, unit);
		rows[n++] = (bust_fe_list_row){ bust_text("shader_test.with_label"), with, true, false, false, NULL, false };
		rows[n++] = (bust_fe_list_row){ bust_text("shader_test.without_label"), without, true, false, false, NULL, false };
		rows[n++] = (bust_fe_list_row){ bust_text(t->slow ? "shader_test.slow" : "shader_test.fine"), NULL, true, false, false, NULL, false };
		*cursor = n;
		rows[n++] = (bust_fe_list_row){ bust_text("shader_test.ok"), NULL, true, false, false, NULL, false };
	} else if (t->stage == BUST_STEST_FAILED) {
		rows[n++] = (bust_fe_list_row){ bust_text("shader_test.failed"), NULL, true, false, false, NULL, false };
		*cursor = n;
		rows[n++] = (bust_fe_list_row){ bust_text("shader_test.ok"), NULL, true, false, false, NULL, false };
	} else {
		bar = (bust_fe_widget){ .kind = BUST_FE_WIDGET_SLIDER, .permille = t->permille };
		snprintf(percent, sizeof percent, "%d%%", t->permille / 10);
		int const s = t->stage >= 0 && t->stage < BUST_ARRAY_LEN(steps) ? t->stage : 0;
		rows[n++] = (bust_fe_list_row){ bust_text(steps[s]), NULL, true, false, false, NULL, false };
		rows[n++] = (bust_fe_list_row){ bust_text("shader_test.progress"), percent, true, false, false, &bar, false };
	}
	return n;
}

void bust_shader_test_draw_art(bust_shader_test *const t, bust_renderer *const r, bust_fe_art const *const art, u32 const ticks)
{
	if (!t->open) {
		return;
	}
	bust_fe_list_row rows[RESULT_ROWS];
	int cursor;
	int const n = rows_of(t, rows, &cursor);
	bust_fe_set_bar_busy(!ended(t));   /* while it measures only BACK acts: CONFIRM off */
	t->drawn_art = bust_fe_draw_list(art, r, ticks, bust_text("shader_test.title"), rows, n, cursor);
	bust_fe_set_bar_busy(false);
}

void bust_shader_test_draw(bust_shader_test *const t, bust_renderer *const r)
{
	if (!t->open) {
		return;
	}
	if (t->drawn_art) {
		t->drawn_art = false;
		return;
	}
	/* no disc art: the settings pages' plain look (option_page.c bust_option_page_draw) */
	int const w = bust_gfx_width(r), top = bust_gfx_view_top(r), h = bust_gfx_view_bottom(r) - top;
	bust_gfx_draw_rect(r, 0, top, w, h, 0x00101010u);
	bust_option_page_layout_t l;
	bust_option_page_layout(w, h, &l);
	l.title_y += top; l.rows_y += top; l.footer_y += top;
	bust_fe_list_row rows[RESULT_ROWS];
	int cursor;
	int const n = rows_of(t, rows, &cursor), mark = bust_lay_i("settings.mark", 0);
	bust_hud_text(r, l.x, l.title_y, bust_text("shader_test.title"), 0x00ffff00u);
	int y = l.rows_y;
	for (int i = 0; i < n; i++, y += l.row_pitch) {
		u32 const colour = i == cursor ? 0x00ffffffu : 0x00808080u;
		if (i == cursor) {
			bust_hud_text(r, l.x - mark, y, ">", colour);
		}
		bust_hud_text(r, l.x, y, rows[i].label, colour);
		if (rows[i].value) {
			bust_hud_text(r, l.value_x, l.stacked ? y + l.line : y, rows[i].value, colour);
		}
	}
	bust_hud_text(r, l.x, l.footer_y, bust_text("settings.circle_back"), 0x00606060u);
}
