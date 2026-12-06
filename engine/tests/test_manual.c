/* test_manual.c — the in-game manual (app/manual_screen.h): its content reads from data/manual.bdat, every page fits the
 * frame in every language of the port with every text translated, and the booklet's pages turn as a booklet's do.
 */
#include <string.h>

#include "../src/app/font_text.h"
#include "../src/app/manual_screen.h"
#include "../src/app/pad_icons.h"
#include "../src/app/translate.h"
#include "../src/format/lang.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 && argv[1][0] ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nok\n");
		return 0;
	}
	char const *const scripts = getenv("BUST_TEST_SCRIPTS") ? getenv("BUST_TEST_SCRIPTS") : "scripts";
	int const tabs = bust_manual_tabs();
	CHECK(tabs == 5, "%d sections", tabs);
	int pages = 0;
	for (int t = 0; t < tabs; t++) {
		CHECK(bust_manual_pages(t) >= 1 && bust_manual_pages(t) <= 12, "section %d has %d pages", t, bust_manual_pages(t));
		pages += bust_manual_pages(t);
	}
	printf("manual: %d sections, %d pages, %d lines a page\n", tabs, pages, bust_manual_page_room());

	/* every page in every language: a title first, its blocks inside the page's lines (the dancers' notes beside their
	 * cards), every sentence and every dancer's notes translated */
	static char const *const dancers[] = { "HEAT", "FRIE", "STRI", "HAM", "KERY", "SYOW", "HIRO", "PINK", "GAS", "KITY", "KAPO", "ROBO" };
	enum { DANCERS = sizeof dancers / sizeof *dancers };
	static char english[DANCERS][1024];
	for (int choice = 0; choice < BUST_LANG_CHOICES; choice++) {
		bust_lang_choose(choice);
		bust_tr_reload(scripts);
		if (choice == BUST_LANG_JAPANESE && !bust_font_text_available(BUST_TF_JAPANESE)) {
			continue;
		}
		for (int d = 0; d < DANCERS; d++) {
			char notes[1024];
			bool const have = bust_manual_dancer_notes(dancers[d], notes, sizeof notes) && notes[0];
			CHECK(have, "%c: no notes for %s", bust_lang_text_letter(), dancers[d]);
			if (have && choice == 0) {
				snprintf(english[d], sizeof english[d], "%s", notes);
			} else if (have) {
				CHECK(strcmp(notes, english[d]) != 0, "%c: %s's notes are not translated", bust_lang_text_letter(), dancers[d]);
			}
		}
		for (int t = 0; t < tabs; t++) {
			for (int p = 0; p < bust_manual_pages(t); p++) {
				int const h = bust_manual_page_height(t, p);
				CHECK(h > 0 && h <= bust_manual_page_room(), "%c: section %d page %d takes %d lines of %d", bust_lang_text_letter(), t, p + 1, h, bust_manual_page_room());
				char const *kind, *text, *id;
				CHECK(bust_manual_block(t, p, 0, &kind, &text, &id) && !strcmp(kind, "title"), "section %d page %d does not open on a title", t, p + 1);
				for (int i = 0; bust_manual_block(t, p, i, &kind, &text, &id); i++) {
					if (!text[0] || choice == 0) {
						continue;
					}
					if (!strcmp(kind, "title")) {
						CHECK(bust_tr(text) != text, "%c: the title \"%s\" is not translated", bust_lang_text_letter(), text);
					} else {
						CHECK(bust_tr_id(id, text) != text, "%c: not translated: \"%.40s...\"", bust_lang_text_letter(), text);
					}
				}
			}
		}
	}
	bust_lang_choose(0);
	bust_tr_reload(scripts);

	/* every button a page names is drawn in every icon set: the console's own, the same on a touch screen, the keyboard's,
	 * every pad layout's, as pictures and as text; here without the disc's prompt page, where the arrows are caps too */
	{
		static char const *const names[] = { "up", "down", "left", "right", "circle", "cross", "triangle", "square", "start", "select", "l1", "r1", "confirm",
			"back", "attack", "dodge" };
		bust_icons_scheme sets[64];
		int n = 0;
		sets[n++] = (bust_icons_scheme){ BUST_ICONS_ORIGINAL, -1, false, false };
		sets[n++] = (bust_icons_scheme){ BUST_ICONS_ORIGINAL, -1, false, true };
		sets[n++] = (bust_icons_scheme){ BUST_ICONS_KEYBOARD, -1, false, false };
		for (int b = 0; b < bust_padicons_brands(); b++) {
			for (int k = 0; k < bust_padicons_layouts(b) && n + 2 <= 64; k++) {
				sets[n++] = (bust_icons_scheme){ BUST_ICONS_PAD, bust_padicons_layout_at(b, k), false, false };
				sets[n++] = (bust_icons_scheme){ BUST_ICONS_PAD, bust_padicons_layout_at(b, k), true, false };
			}
		}
		bust_fe_set_icon(BUST_FE_ICON_BACK, "", BUST_BTN_RIGHT);
		bust_fe_set_icon(BUST_FE_ICON_CONFIRM, "", BUST_BTN_BOTTOM);
		bust_fe_set_icon(BUST_FE_ICON_APPLY, "", BUST_BTN_START);
		bust_fe_set_icon(BUST_FE_ICON_HELP, "", BUST_BTN_SELECT);
		bust_fe_set_icon(BUST_FE_ICON_L1, "", BUST_BTN_L1);
		bust_fe_set_icon(BUST_FE_ICON_R1, "", BUST_BTN_R1);
		for (int i = 0; i < n; i++) {
			bust_padicons_set_scheme(&sets[i]);
			for (size_t b = 0; b < sizeof names / sizeof names[0]; b++) {
				int const w = bust_manual_button_width(NULL, names[b]);
				CHECK(w > 0 && w <= 48, "icon set %d (kind %d, layout %d%s%s): the %s button is %d wide", i, (int)sets[i].kind, sets[i].layout,
					sets[i].text ? ", text" : "", sets[i].touch ? ", touch" : "", names[b], w);
			}
		}
		CHECK(bust_manual_button_width(NULL, "nope") == 0, "a name that is no button has a width");
		printf("manual: %d icon sets draw every button\n", n);
	}

	/* the booklet: Right through every page of every section to the last, Left back to the first; the shoulders and a
	 * tab's tap open a section at its first page; BACK closes */
	bust_manual m;
	CHECK(bust_manual_open(&m) && m.open && m.tab == 0 && m.page == 0, "it opens on its first page");
	int turned = 0;
	while (bust_manual_input(&m, BUST_PAD_RIGHT) && m.cue && turned < 100) {
		CHECK(m.slide == BUST_MANUAL_SLIDE && m.slide_dir == 1, "a turn to the right slides in from the right");
		bust_manual_tick(&m, BUST_MANUAL_SLIDE);
		CHECK(m.slide == 0, "the slide ends");
		turned++;
	}
	CHECK(turned == pages - 1, "Right turned %d pages of %d", turned, pages);
	CHECK(m.tab == tabs - 1 && m.page == bust_manual_pages(tabs - 1) - 1, "the last page is section %d page %d", m.tab, m.page + 1);
	bust_manual_input(&m, BUST_PAD_RIGHT);
	CHECK(m.cue == 0 && m.tab == tabs - 1, "Right on the last page does nothing");
	turned = 0;
	while (bust_manual_input(&m, BUST_PAD_LEFT) && m.cue && turned < 100) {
		CHECK(m.slide_dir == -1, "a turn to the left slides in from the left");
		turned++;
	}
	CHECK(turned == pages - 1 && m.tab == 0 && m.page == 0, "Left back to the first page (%d turns, section %d page %d)", turned, m.tab, m.page + 1);
	bust_manual_input(&m, BUST_PAD_R1);
	CHECK(m.tab == 1 && m.page == 0 && m.cue, "R1: the next section's first page");
	bust_manual_input(&m, BUST_PAD_RIGHT);
	bust_manual_input(&m, BUST_PAD_L1);
	CHECK(m.tab == 0 && m.page == 0, "L1: the section before, at its first page");
	bust_manual_input(&m, BUST_PAD_L1);
	CHECK(m.tab == tabs - 1 && m.page == 0, "L1 on the first section wraps to the last");
	CHECK(bust_manual_tab(&m, 2) && m.tab == 2 && m.page == 0, "a tab's tap opens its section");
	CHECK(!bust_manual_tab(&m, 2), "the open tab's tap does nothing");
	CHECK(!bust_manual_tab(&m, 9), "a tab that is not there does nothing");
	CHECK(bust_manual_input(&m, BUST_PAD_BACK) && !m.open && m.cue == BUST_FE_CUE_BACK, "BACK closes it with the back sound");
	CHECK(!bust_manual_input(&m, BUST_PAD_RIGHT), "closed, it takes nothing");
	bust_manual_reset();
	bust_assets_close(a);
	if (failures) {
		printf("%d failure(s)\n", failures);
		return 1;
	}
	printf("ok\n");
	return 0;
}
