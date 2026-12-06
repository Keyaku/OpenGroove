/* test_hud_text.c — the intro's banner by tick (bust_battle_intro_banner), the text HUD's banners without the sheet and the
 * label table's words for the screens that had them in C. No disc. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/hud.h"
#include "../src/app/practice_screen.h"
#include "../src/app/template.h"
#include "../src/app/translate.h"
#include "../src/format/lang.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The count of framebuffer pixels that differ from the clear colour in rows y0..y1. */
static int lit(bust_renderer *const r, int const y0, int const y1)
{
	u32 const *const fb = bust_gfx_pixels(r);
	int w = bust_gfx_width(r), n = 0;
	for (int y = y0; y < y1; y++) {
		for (int x = 0; x < w; x++) {
			n += (fb[y * w + x] & 0xffffffu) != 0;
		}
	}
	return n;
}

int main(void)
{
	printf("test: the text HUD's banners and the label table's words\n");
	static bust_battle_state b;
	memset(&b, 0, sizeof b);
	b.phase = BUST_PHASE_PLAY;
	b.clock.beats = 16; b.clock.total_ticks = 16 * 50; b.clock.start_tick = 1000;   /* bt[0] 1000, bt[1] 1050: pre 950 */
	s32 const pre = bust_battle_intro_pre(&b);
	CHECK(pre == 950, "pre %d", pre);
	s32 const b0 = pre - bust_battle_intro_ticks(0x1db), b1 = pre - bust_battle_intro_ticks(0xeb);

	b.clock.tick = (u32)b0;
	CHECK(bust_battle_intro_banner(&b, true) == BUST_INTRO_BANNER_NONE, "nothing before the ready clip");
	b.intro[0] = b.intro[1] = 3;
	CHECK(bust_battle_intro_banner(&b, true) == BUST_INTRO_BANNER_STAGE, "a ladder round: STAGE");
	b.free_play = true;
	CHECK(bust_battle_intro_banner(&b, true) == BUST_INTRO_BANNER_SINGLE, "Free Play: SINGLE STAGE");
	if (b0 >= pre - 0x1db) {
		CHECK(bust_battle_intro_banner(&b, false) == BUST_INTRO_BANNER_READY, "Free Play without the word: READY");
	}
	b.free_play = false;
	b.versus = true;
	if (b0 >= pre - 0x1db) {
		CHECK(bust_battle_intro_banner(&b, true) == BUST_INTRO_BANNER_READY, "versus: READY in STAGE's window");
	}
	b.versus = false;
	b.clock.tick = (u32)b1;
	CHECK(bust_battle_intro_banner(&b, true) == BUST_INTRO_BANNER_READY, "READY after STAGE");
	b.clock.tick = (u32)(pre + 4);
	CHECK(bust_battle_intro_banner(&b, true) == BUST_INTRO_BANNER_READY, "READY to pre + 4");
	b.clock.tick = (u32)(pre + 5);
	CHECK(bust_battle_intro_banner(&b, true) == BUST_INTRO_BANNER_GO, "GO! from pre + 5");
	b.clock.tick = 999;
	CHECK(bust_battle_intro_banner(&b, true) == BUST_INTRO_BANNER_GO, "GO! to the tick before the first beat");
	b.clock.tick = 1000;
	CHECK(bust_battle_intro_banner(&b, true) == BUST_INTRO_BANNER_NONE, "nothing from the first beat");
	b.clock.tick = 999; b.phase = BUST_PHASE_RESULT;
	CHECK(bust_battle_intro_banner(&b, true) == BUST_INTRO_BANNER_NONE, "nothing outside the play");

	/* the label table (the repository's scripts) */
	char const *const scripts = getenv("BUST_TEST_SCRIPTS") ? getenv("BUST_TEST_SCRIPTS") : "scripts";
	bust_content_set_engine_scripts(scripts);
	static char const *const ids[][2] = { { "hud.ready", "READY" }, { "hud.go", "GO!" }, { "hud.draw", "DRAW" },
		{ "hud.game_over", "GAME OVER" }, { "hud.stage", "STAGE" }, { "hud.single_stage", "SINGLE STAGE" },
		{ "loading.now", "NOW LOADING..." }, { "loading.stage", "STAGE" }, { "practice.select", "SELECT START LEVEL" } };
	for (size_t i = 0; i < sizeof ids / sizeof ids[0]; i++) {
		CHECK(!strcmp(bust_label(ids[i][0]), ids[i][1]), "%s is %s", ids[i][0], bust_label(ids[i][0]));
	}
	CHECK(!strcmp(bust_label_or("no.such", "WORD"), "WORD"), "a label the table lacks: the given word");
	bust_practice_screen ps;
	bust_practice_screen_init(&ps, NULL);
	CHECK(!strcmp(ps.practice, "PRACTICE") && !strcmp(ps.msg[1], "DANCIN!") && !strcmp(ps.quit, "QUIT") && ps.practice_x == 176,
		"practice without the EXE: the table's words, the default places (%s, %s, %s)", ps.practice, ps.msg[1], ps.quit);

	/* the disc's words in another language (scripts/lang/f.txt), the accent codes left out of the built-in font's width */
	bust_lang_set(1);
	CHECK(bust_tr_load(scripts) > 0, "the French file loads");
	CHECK(!strcmp(bust_label("hud.ready"), "PRE^T") && !strcmp(bust_label("hud.go"), "PARTI!") && !strcmp(bust_label("hud.draw"), "E}GALITE}"),
		"French banners (%s, %s, %s)", bust_label("hud.ready"), bust_label("hud.go"), bust_label("hud.draw"));
	CHECK(!strcmp(bust_label("menu.one_player"), "PARTIE 1J") && !strcmp(bust_label("practice.title"), "EXERCICE"), "French menu and practice words");
	CHECK(bust_tpl_text_width(bust_label("hud.draw"), 2) == 7 * 12, "the accent codes take no width");
	CHECK(!strcmp(bust_label_disc("loading.stage", "X"), "STAGE"), "the loading page's word is not translated");
	bust_tr_free();
	bust_lang_set(0);

	/* the text HUD draws each banner in its band (y 0x80 - 12 or 0x6c - 12, 16 px high at scale 2) */
	bust_renderer *const r = bust_gfx_create(512, 256);
	CHECK(r != NULL, "a renderer");
	if (r) {
		bust_hud_set_art(NULL);
		struct { char const *what; int phase, tick, versus, cd, score1, y, want; } c[] = {
			{ "STAGE 1", BUST_PHASE_PLAY, b0, 0, 0, 0, 0x80 - 12, 1 }, { "READY", BUST_PHASE_PLAY, b1, 0, 0, 0, 0x80 - 12, 1 },
			{ "GO!", BUST_PHASE_PLAY, pre + 5, 0, 0, 0, 0x80 - 12, 1 }, { "no banner in the play", BUST_PHASE_PLAY, 1000, 0, 0, 0, 0x80 - 12, 0 },
			{ "DRAW", BUST_PHASE_RESULT, 2000, 1, 0, 0, 0x80 - 12, 1 }, { "no DRAW when a player leads", BUST_PHASE_RESULT, 2000, 1, 0, 5, 0x80 - 12, 0 },
			{ "GAME OVER", BUST_PHASE_RESULT, 2000, 0, 2, 5, 0x6c - 12, 1 },
		};
		for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
			b.phase = c[i].phase; b.clock.tick = (u32)c[i].tick; b.versus = c[i].versus; b.cd_state = (u8)c[i].cd;
			b.ctx.score[0] = 0; b.ctx.score[1] = c[i].score1;
			b.ctx.moveset[0] = b.ctx.moveset[1] = -1;
			b.rules = false;
			bust_gfx_begin(r, 0);
			bust_hud_draw(r, &b, NULL);
			bust_gfx_end(r);
			CHECK(lit(r, 0, 256) == 0, "%s: nothing without rules", c[i].what);
			b.rules = true;
			bust_gfx_begin(r, 0);
			bust_hud_draw(r, &b, NULL);
			bust_gfx_end(r);
			int const n = lit(r, c[i].y, c[i].y + 16);
			CHECK((n > 0) == (c[i].want != 0), "%s: %d pixels in its band", c[i].what, n);
		}
		bust_gfx_destroy(r);
	}
	printf(failures ? "FAILED (%d)\n" : "ok\n", failures);
	return failures != 0;
}
