/* test_tutorial.c — the Tutorial's director over a whole Tutorial round, headless.
 *
 * The human's side plays itself (the debug autoplay, the prompted paths), the lessons are answered as a player would: the
 * confirm, the dodge button, the attack button. The pages must come in the script's order, the first part must loop past
 * the song's end, the gauge must stand at level 2 for its lesson, the opponent's attack must be dodged and the human's
 * must land, and the second part must run to the round's end.
 */
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/font_text.h"
#include "../src/app/translate.h"
#include "../src/app/tutorial.h"
#include "../src/app/tutorial_draw.h"
#include "../src/format/lang.h"
#include "../src/format/music.h"
#include "../src/game/chart.h"
#include "../src/game/frontend.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* Answers the lesson that is up, a pass at a time; returns the pages it showed (their bits) and what it asked. */
typedef struct {
	int order[32], count;
	u32 tick[32];
	int level_at_gauge, hud_at[BUST_TUT_PAGE_COUNT];
	bool duel;
	u32 solo_end_tick;
	int cpu_hit, human_hit, cpu_attacks, human_attacks;
	int min_level_floor, releases, unsafe_attacks;
} trace;

static void answer(bust_tutorial *const t, bust_battle_state *const b, trace *const tr)
{
	int guard = 0, shown = BUST_TUT_PAGE_NONE;
	for (; t->frozen && guard < 2000; guard++) {
		if (t->page != shown && t->page != BUST_TUT_PAGE_NONE) {
			shown = t->page;
			if (tr->count < 32) {
				tr->order[tr->count] = shown; tr->tick[tr->count++] = b->clock.tick;
			}
			tr->hud_at[shown] = b->tut_hud;
			if (shown == BUST_TUT_PAGE_GAUGE) {
				tr->level_at_gauge = b->ctx.ps[b->human].level;
			}
		}
		u32 pressed = 0;
		bool confirm = false;
		if (t->fade_dir == 0 && t->fade == BUST_TUT_FADE) {
			if (t->need == BUST_TUT_NEED_CONFIRM) {
				confirm = true;
			} else {
				pressed = bust_tutorial_face_pad(bust_tutorial_face(b, t->need == BUST_TUT_NEED_DODGE ? BUST_CODE_STEAL : BUST_CODE_ATTACK));
				CHECK(pressed != 0, "page %d: no face button for its press", t->page);
			}
		}
		bust_tut_event const ev = bust_tutorial_frame(t, b, 1, pressed, confirm);
		if (ev == BUST_TUT_EV_RELEASE) {
			tr->releases++;
		}
		if (ev == BUST_TUT_EV_DUEL) {
			tr->solo_end_tick = b->clock.tick;
			bust_battle_tutorial_duel(b);
			bust_tutorial_duel(t, b);
			tr->duel = true;
		}
	}
	CHECK(!t->frozen, "a lesson never went away (page %d)", t->page);
}

static void run(bust_assets *const a, int const p1, int const p2, u32 const seed, bool const secret)
{
	bust_battle_state b;
	bust_tutorial t;
	trace tr;
	memset(&tr, 0, sizeof tr);
	tr.level_at_gauge = -1;
	tr.min_level_floor = 1;
	bust_battle_start_tutorial(&b, a, seed, p1, p2);
	if (!b.rules || b.stage < 0) {
		printf("SKIP: no rules or stage for dancer %d\n", p1);
		bust_battle_free(&b);
		return;
	}
	bust_tutorial_start(&t, &b, seed);
	b.autoplay = BUST_AUTO_LOW;
	CHECK(b.tutorial == BUST_TUT_SOLO && b.clock.loop > 0 && b.clock.loop % 4 == 0, "the first part's clock does not loop (%u)", b.clock.loop);
	CHECK(b.tut_hud == BUST_TUT_HUD_BAR, "the first part's HUD is %d", b.tut_hud);
	u32 const song_end = bust_beat_time(&b.clock, b.clock.beats);
	int ticks = 0;
	u16 prev[2] = { 0, 0 };
	bool looped = false;
	while (b.phase != BUST_PHASE_DONE && ticks < 120000) {
		bust_battle_tick(&b);
		bust_tutorial_tick(&t, &b);
		ticks++;
		if (bust_battle_in_finale(&b)) {   /* a win good enough for Fever Time: its song is the app's, skipped here */
			bust_battle_skip_finale(&b);
		}
		if (b.tutorial == BUST_TUT_SOLO) {
			CHECK(b.phase == BUST_PHASE_PLAY, "the first part left the play phase at tick %u", b.clock.tick);
			CHECK(BUST_BG_TURN(b.ctx.gate) == 0, "a turn in the first part at tick %u", b.clock.tick);
			CHECK(b.hud_count[1 - b.human] == 0, "the opponent has prompts in the first part");
			if (b.clock.tick > song_end + 200) {
				looped = true;
			}
			if (b.tut_gauge_floor > 0 && b.ctx.gauge[b.human] < b.tut_gauge_floor) {
				tr.min_level_floor = 0;
			}
			if (b.tut_level_pin) {
				CHECK(b.ctx.ps[b.human].level == 0, "level %d before the first Freeze", b.ctx.ps[b.human].level + 1);
			}
			/* the autoplay's weaker path may never freeze: after two loops of the song, the stronger one */
			if (b.clock.tick > 2 * song_end) {
				b.autoplay = BUST_AUTO_GOOD;
			}
			if (b.clock.tick > 8 * song_end) {
				CHECK(false, "the first part never ended (step %d, %d pages)", t.step, tr.count);
				break;
			}
		} else {
			for (int p = 0; p < 2; p++) {
				u16 const fl = b.ctx.ps[p].flags;
				if ((fl & BUST_PF_WINDUP) && !(prev[p] & BUST_PF_WINDUP)) {
					(p == b.human ? &tr.human_hit : &tr.cpu_hit)[0]++;
				}
				/* the bars before a turn are the chart's own again once the lesson is over: nothing begun in a free
				 * section's last beats */
				if (!b.tut_free && BUST_BG_TURN(b.ctx.gate) == 0 && b.stream.level == 0 && b.stream.countdown + 3 < 8
					&& (((fl & BUST_PF_ATTACK_QUEUED) && !(prev[p] & BUST_PF_ATTACK_QUEUED)) || ((fl & BUST_PF_SPECIAL_DONE) && !(prev[p] & BUST_PF_SPECIAL_DONE)))) {
					tr.unsafe_attacks++;
				}
				if ((fl & BUST_PF_ATTACK_QUEUED) && !(prev[p] & BUST_PF_ATTACK_QUEUED)) {
					(p == b.human ? &tr.human_attacks : &tr.cpu_attacks)[0]++;
				}
				prev[p] = fl;
			}
		}
		if (t.frozen) {
			u32 const stood = b.clock.tick;
			answer(&t, &b, &tr);
			CHECK(tr.duel || b.clock.tick == stood, "the clock moved under a lesson");
			if (tr.duel && b.clock.tick < stood) {
				b.autoplay = secret ? BUST_AUTO_BEST : BUST_AUTO_LOW;   /* BEST dances the solos' hidden route */
				prev[0] = prev[1] = 0;
			}
		}
	}
	printf("tutorial %s with %s: %d ticks, %d pages:", bust_roster_codes[p1], bust_roster_codes[p2], ticks, tr.count);
	for (int i = 0; i < tr.count; i++) {
		printf(" %d@%u", tr.order[i], tr.tick[i]);
	}
	printf("\n");
	static int const want[] = {
		BUST_TUT_PAGE_HUD, BUST_TUT_PAGE_FREEZE, BUST_TUT_PAGE_GAUGE, BUST_TUT_PAGE_SECOND, BUST_TUT_PAGE_ATTACKS, BUST_TUT_PAGE_ENEMY,
		BUST_TUT_PAGE_RESET, BUST_TUT_PAGE_DODGE, BUST_TUT_PAGE_ATTACK, BUST_TUT_PAGE_SOLO, BUST_TUT_PAGE_FINAL, BUST_TUT_PAGE_SECRET,
	};
	/* the hidden route's pages: only on the run that dances it, each of the two (a long solo's, a short solo's) once at
	 * most, after the eleven of every run */
	int const base = (int)(sizeof want / sizeof want[0]) - 1, extra = tr.count - base;
	CHECK(secret ? extra >= 1 && extra <= 2 : extra == 0, "%d pages shown after the %d of every run", extra, base);
	for (int i = 0; i < tr.count && i < base; i++) {
		CHECK(tr.order[i] == want[i], "page %d is %d, not %d", i, tr.order[i], want[i]);
	}
	for (int i = base; i < tr.count; i++) {
		CHECK(tr.order[i] == BUST_TUT_PAGE_SECRET || tr.order[i] == BUST_TUT_PAGE_SECRET_SHORT, "page %d is %d, no hidden route's page", i, tr.order[i]);
		CHECK(i == base || tr.order[i] != tr.order[base], "the hidden route's page %d twice", tr.order[i]);
	}
	CHECK(tr.unsafe_attacks == 0, "%d attacks or Freezes begun with fewer than 5 beats left before a turn", tr.unsafe_attacks);
	CHECK(tr.level_at_gauge == 1, "the gauge's lesson at level %d, not 2", tr.level_at_gauge + 1);
	CHECK(tr.min_level_floor >= 1, "the gauge fell under level 2 between the first Freeze and the second row's lesson (%d)", tr.min_level_floor);
	CHECK(tr.releases == 6 + extra, "%d lessons let the round go", tr.releases);
	CHECK(tr.hud_at[BUST_TUT_PAGE_HUD] == BUST_TUT_HUD_BAR, "the HUD at the first lesson: %d", tr.hud_at[BUST_TUT_PAGE_HUD]);
	CHECK(tr.hud_at[BUST_TUT_PAGE_GAUGE] == (BUST_TUT_HUD_BAR | BUST_TUT_HUD_GAUGE), "the HUD at the gauge's lesson: %d", tr.hud_at[BUST_TUT_PAGE_GAUGE]);
	CHECK(tr.hud_at[BUST_TUT_PAGE_ENEMY] == (BUST_TUT_HUD_BAR | BUST_TUT_HUD_ALL), "the HUD at the opponent's lesson: %d", tr.hud_at[BUST_TUT_PAGE_ENEMY]);
	CHECK(tr.hud_at[BUST_TUT_PAGE_DODGE] == BUST_TUT_HUD_ALL, "the second part's HUD: %d", tr.hud_at[BUST_TUT_PAGE_DODGE]);
	CHECK(tr.duel, "the second part never began");
	CHECK(tr.cpu_attacks >= 1, "the opponent never attacked");
	CHECK(tr.human_attacks >= 1, "the human's attack was not taken");
	CHECK(tr.human_hit == 0, "the human was caught %d times: the dodge failed", tr.human_hit);
	CHECK(tr.cpu_hit >= 1, "the opponent dodged the human's attack");
	CHECK(b.phase == BUST_PHASE_DONE, "the round did not end (phase %d after %d ticks)", (int)b.phase, ticks);
	CHECK(b.tutorial == BUST_TUT_DUEL && !b.tut_free, "the round ended in part %d, the turns %s", b.tutorial, b.tut_free ? "held" : "free");
	(void)looped;
	bust_battle_free(&b);
}

/* The lessons' texts in every language of the port: each sentence translated, no text cut, every page's boxes above the
 * press line (the frame's last 21 lines), every press line inside the 512-wide frame. */
static void test_texts(char const *const scripts)
{
	for (int choice = 0; choice < BUST_LANG_CHOICES; choice++) {
		bust_lang_choose(choice);
		bust_tr_reload(scripts);
		if (choice == BUST_LANG_JAPANESE && !bust_font_text_available(BUST_TF_JAPANESE)) {
			continue;   /* its face was not fetched: nothing to measure with */
		}
		for (int p = 0; p < BUST_TUT_PAGE_COUNT; p++) {
			bool cut = false;
			int const bottom = bust_tutorial_page_bottom(p, &cut);
			CHECK(bottom > 0 && bottom <= 232, "%c: page %d ends at line %d", bust_lang_text_letter(), p, bottom);
			CHECK(!cut, "%c: page %d has a text cut", bust_lang_text_letter(), p);
			for (int k = 0; bust_tutorial_text(p, k); k++) {
				CHECK(choice == 0 || bust_tutorial_translated(p, k), "%c: page %d box %d is not translated", bust_lang_text_letter(), p, k);
			}
		}
		for (int n = 0; n < 4; n++) {
			CHECK(bust_tutorial_press_width(n) > 0 && bust_tutorial_press_width(n) <= 480, "%c: press line %d is %d wide", bust_lang_text_letter(), n, bust_tutorial_press_width(n));
			CHECK(choice == 0 || bust_tutorial_translated(-1, n), "%c: press line %d is not translated", bust_lang_text_letter(), n);
		}
	}
	bust_lang_choose(0);
	bust_tr_reload(scripts);
}

/* The first part with nobody playing: the beats run on past the song's end, a loop of whole bars after another, and the
 * round never leaves the play phase. */
static void test_endless(bust_assets *const a)
{
	bust_battle_state b;
	bust_tutorial t;
	bust_battle_start_tutorial(&b, a, 5, 2, 0);
	if (!b.rules || b.stage < 0) {
		bust_battle_free(&b);
		return;
	}
	bust_tutorial_start(&t, &b, 5);
	u32 const loop = b.clock.loop, span = bust_beat_loop_ticks(&b.clock), end = bust_beat_time(&b.clock, b.clock.beats);
	CHECK(loop > 0 && loop % 4 == 0 && span > 0, "no loop (%u beats, %u ticks)", loop, span);
	for (u32 k = 0; k < 2 * loop + 9; k++) {
		CHECK(bust_beat_time(&b.clock, loop + k) == bust_beat_time(&b.clock, k) + span, "beat %u + a loop is not a loop later", k);
	}
	int confirms = 0, last_gate_beat = 0;
	while (b.clock.tick < 2 * end + 400) {
		bust_battle_tick(&b);
		bust_tutorial_tick(&t, &b);
		if (t.frozen) {   /* the first lesson: answered */
			for (int k = 0; k < 200 && t.frozen; k++) {
				bust_tutorial_frame(&t, &b, 1, 0, t.fade_dir == 0);
			}
		}
		if (b.ctx.gate & BUST_BG_CONFIRM) {
			CHECK(b.ctx.beat_counter == last_gate_beat + 4, "confirm at beat %d after %d", b.ctx.beat_counter, last_gate_beat);
			last_gate_beat = b.ctx.beat_counter;
			confirms++;
		}
	}
	CHECK(b.phase == BUST_PHASE_PLAY && b.running, "the first part ended by itself (phase %d)", (int)b.phase);
	CHECK(confirms >= (int)(2 * loop / 4), "%d confirms over two loops of %u beats", confirms, loop);
	CHECK((u32)b.ctx.beat_counter > b.clock.beats, "the beats stopped at the song's end (%d of %u)", b.ctx.beat_counter, b.clock.beats);
	CHECK(b.ctx.ps[b.human].level == 0 && b.ctx.gauge[b.human] >= 0, "an idle player's gauge: %d, level %d", b.ctx.gauge[b.human], b.ctx.ps[b.human].level);
	CHECK(t.page == BUST_TUT_PAGE_NONE && !t.frozen, "a lesson without a Freeze (page %d)", t.page);
	bust_battle_free(&b);
}

/* The song's loop: a ramp played from PCM goes back from the loop's end to its start, sample exact but for the crossfade
 * before the end, and the position keeps counting. */
static void test_music_loop(void)
{
	enum { RATE = 37800, FRAMES = RATE * 3, START = 9450, END = 28350, FADE = 378 };
	bust_music *const m = bust_music_create("");
	s16 *const pcm = bust_alloc((size_t)FRAMES * 4);
	if (!m || !pcm) {
		printf("SKIP: no music player\n");
		return;
	}
	for (int i = 0; i < FRAMES; i++) {
		pcm[2 * i] = (s16)(i % 30000); pcm[2 * i + 1] = (s16)(-(i % 30000));
	}
	CHECK(bust_music_play_pcm(m, pcm, FRAMES, RATE), "the ramp does not play");
	bust_music_set_loop(m, (double)START / RATE, (double)END / RATE, (double)FADE / RATE);
	static s16 out[4096 * 2];
	int at = 0, bad = 0, faded = 0;
	for (int n = 0; n < 60; n++) {
		u32 const got = bust_music_read(m, out, 1000);
		CHECK(got == 1000, "read %u of 1000 at frame %d", got, at);
		for (u32 i = 0; i < got; i++, at++) {
			int const song = at < END ? at : START + (at - START) % (END - START);
			int const to_end = END - 1 - song;
			if (at >= END - FADE && to_end < FADE) {
				faded++;   /* inside the crossfade: between the tail's and the head's samples */
				int const tail = song % 30000, head = (song - (END - START)) % 30000;
				bad += !(out[2 * i] >= (head < tail ? head : tail) - 1 && out[2 * i] <= (head > tail ? head : tail) + 1);
			} else {
				bad += out[2 * i] != (s16)(song % 30000) || out[2 * i + 1] != (s16)(-(song % 30000));
			}
		}
	}
	CHECK(bad == 0, "%d of %d frames off the looped ramp", bad, at);
	CHECK(faded >= FADE, "the crossfade covered %d frames", faded);
	CHECK(!bust_music_finished(m), "a looped song reports its end");
	double const pos = bust_music_position(m);
	CHECK(pos > 1.58 && pos < 1.60, "the position after 60000 frames: %.3f s", pos);
	bust_music_destroy(m);
}

/* The loop on a song of the disc, as the first part sets it (from the first beat's onset, the clock's loop long): past the
 * loop's end the player gives the very frames that follow the first beat (the decoder taken up again where it was), and
 * the crossfade before it has no step larger than the song's own. */
static void test_song_loop(bust_assets *const a, char const *const disc)
{
	enum { RATE = 37800, BEFORE = 4000, AFTER = 60000, FADE = 2268 };
	bust_music *const m = bust_music_create_assets_disc(a, disc);
	int const stage = 2, ch = bust_chart_alt_music_channel(stage, false);
	bust_beat_clock c;
	bust_beat_start_stage(&c, stage);
	bust_beat_set_loop(&c, true);
	double const t0 = (double)bust_beat_time(&c, 0) / BUST_TICKS_PER_SECOND, t1 = t0 + (double)bust_beat_loop_ticks(&c) / BUST_TICKS_PER_SECOND;
	u64 const f0 = (u64)(t0 * RATE + 0.5), f1 = (u64)(t1 * RATE + 0.5);
	s16 *const ref = bust_alloc((size_t)(BEFORE + AFTER) * 4), *const got = bust_alloc((size_t)(BEFORE + AFTER) * 4);
	static s16 scratch[4096 * 2];
	if (!m || !ref || !got || ch < 0 || !bust_music_play(m, ch)) {
		printf("SKIP: the stage's song does not play\n");
		return;
	}
	CHECK(f0 > BEFORE && f1 > f0 + AFTER, "the loop is frames %llu to %llu", (unsigned long long)f0, (unsigned long long)f1);
	/* the song's own frames round the first beat */
	for (u64 at = 0; at < f0 - BEFORE;) {
		u64 const want = f0 - BEFORE - at;
		at += bust_music_read(m, scratch, (u32)(want > 4096 ? 4096 : want));
	}
	CHECK(bust_music_read(m, ref, BEFORE + AFTER) == BEFORE + AFTER, "the song is too short for the test");
	/* again with the loop: up to BEFORE frames before its end, then across it */
	CHECK(bust_music_play(m, ch), "the song plays again");
	bust_music_set_loop(m, t0, t1, (double)FADE / RATE);
	for (u64 at = 0; at < f1 - BEFORE;) {
		u64 const want = f1 - BEFORE - at;
		u32 const n = bust_music_read(m, scratch, (u32)(want > 4096 ? 4096 : want));
		CHECK(n > 0, "the song ended before its loop (frame %llu of %llu)", (unsigned long long)at, (unsigned long long)f1);
		if (!n) {
			return;
		}
		at += n;
	}
	CHECK(bust_music_read(m, got, BEFORE + AFTER) == BEFORE + AFTER, "the song stops at its loop");
	int differ = 0;
	for (int i = BEFORE; i < BEFORE + AFTER; i++) {
		differ += got[2 * i] != ref[2 * i] || got[2 * i + 1] != ref[2 * i + 1];
	}
	CHECK(differ == 0, "%d of %d frames after the loop are not the song's from its first beat", differ, AFTER);
	/* the crossfade ends on the frames before the first beat: its last frame is the song's there, and no step in it is
	 * larger than the largest of the song's own steps around it */
	int step_song = 0, step_fade = 0;
	for (int i = 1; i < BEFORE + AFTER; i++) {
		int const d = abs(ref[2 * i] - ref[2 * i - 2]);
		step_song = d > step_song ? d : step_song;
	}
	for (int i = BEFORE - FADE; i <= BEFORE; i++) {
		int const d = abs(got[2 * i] - got[2 * i - 2]);
		step_fade = d > step_fade ? d : step_fade;
	}
	CHECK(abs(got[2 * (BEFORE - 1)] - ref[2 * (BEFORE - 1)]) <= 64, "the crossfade's last frame is %d, the song's before its first beat %d", got[2 * (BEFORE - 1)], ref[2 * (BEFORE - 1)]);
	CHECK(step_fade <= step_song * 3 / 2 + 64, "a step of %d in the crossfade (the song's largest: %d)", step_fade, step_song);
	printf("song loop: frames %llu..%llu, largest step %d in the crossfade, %d in the song\n", (unsigned long long)f0, (unsigned long long)f1, step_fade, step_song);
	bust_free(ref);
	bust_free(got);
	bust_music_destroy(m);
}

/* The roulette: the opponent is drawn at the confirm, never the own dancer, and the wheel stops on it by itself within
 * three seconds, or at once at a confirm, which does not choose. */
static void test_roulette(void)
{
	for (u32 seed = 1; seed <= 40; seed++) {
		bust_frontend f;
		bust_records rec;
		bust_records_init(&rec);
		bust_fe_init(&f, &rec, false);
		f.sel_seed = seed;
		/* the title, the main menu's PRACTICE row, the select */
		bust_fe_tick(&f, BUST_PAD_START);
		int guard = 0;
		for (; (f.screen != BUST_FE_MENU || !bust_menu_intro_done(&f.menu_intro)) && guard < 2000; guard++) {
			bust_fe_tick(&f, 0);
		}
		for (int i = 0; i < f.menu_count; i++) {
			if (f.menu_row[i].action == BUST_FE_ACT_PRACTICE) {
				f.menu_cursor = i;
			}
		}
		bust_fe_tick(&f, BUST_PAD_CROSS);
		for (; (f.screen != BUST_FE_SELECT || !bust_sel_intro_done(&f.sel_intro)) && guard < 4000; guard++) {
			bust_fe_tick(&f, 0);
		}
		CHECK(f.screen == BUST_FE_SELECT && f.kind == BUST_KIND_PRACTICE, "practice's select did not open (screen %d)", (int)f.screen);
		if (f.screen != BUST_FE_SELECT) {
			return;
		}
		CHECK(!f.tutorial, "the select opens in the Tutorial");
		bust_fe_tick(&f, BUST_PAD_R1);
		CHECK(f.tutorial, "R1 does not switch to the Tutorial");
		for (u32 k = 0; k < seed % 5; k++) {
			bust_fe_tick(&f, BUST_PAD_DOWN);
		}
		int const own = bust_fe_slot_dancer(f.slot);
		bust_fe_tick(&f, BUST_PAD_CROSS);
		CHECK(f.fp_phase == 2 && bust_fe_roulette(&f), "the confirm does not start the roulette (phase %d)", f.fp_phase);
		int const opp = f.fp_opponent;
		CHECK(opp != own, "the opponent is the own dancer (%d)", opp);
		int slots[BUST_ROSTER_MAX], n = bust_fe_tutorial_slots(slots);
		bool main_dancer = false;
		for (int i = 0; i < n; i++) {
			main_dancer |= bust_fe_slot_dancer(slots[i]) == opp;
		}
		CHECK(n == 12 && main_dancer, "the opponent %d is not one of the %d main dancers", opp, n);
		CHECK(bust_fe_roulette_ticks(f.tut_total) >= 95 && bust_fe_roulette_ticks(f.tut_total) <= 150, "the roulette takes %d ticks", bust_fe_roulette_ticks(f.tut_total));
		int spin = 0, changes = 0, last = f.fp_slot;
		bust_fe_event ev = BUST_FE_NONE;
		bool const stop = seed % 2 == 0;
		while (ev == BUST_FE_NONE && spin < 2000) {
			u32 const press = stop && spin == 20 && bust_fe_roulette(&f) ? BUST_PAD_CROSS : 0;
			int const before = f.fp_slot;
			ev = bust_fe_tick(&f, press);
			if (press) {
				CHECK(!bust_fe_roulette(&f) && bust_fe_slot_dancer(f.fp_slot) == opp, "the stop chose slot %d's dancer (shown %d), not the drawn one", f.fp_slot, before);
			}
			if (f.fp_slot != last) {
				changes++; last = f.fp_slot;
			}
			if (bust_fe_roulette(&f)) {
				CHECK(f.slot >= 0 && bust_fe_slot_dancer(f.slot) == own, "the own dancer changed under the roulette");
			}
			spin++;
		}
		CHECK(ev == BUST_FE_START_TUTORIAL, "the select ended with event %d", (int)ev);
		CHECK(f.fp_opponent == opp && bust_fe_slot_dancer(f.fp_slot) == opp, "the roulette stopped on %d, not %d", bust_fe_slot_dancer(f.fp_slot), opp);
		CHECK(bust_fe_dancer(&f) == own, "the own dancer is %d, not %d", bust_fe_dancer(&f), own);
		CHECK(stop || changes >= 20, "the roulette showed %d dancers", changes);
	}
}

int main(int const argc, char **const argv)
{
	test_music_loop();
	if (argc < 2 || !argv[1][0]) {
		printf("SKIP: no disc tree\n%s\n", failures ? "FAILED" : "ok");
		return failures != 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	if (!a) {
		printf("SKIP: cannot open %s\n", argv[1]);
		return 0;
	}
	bust_content_ensure_default(a);
	/* the lessons' texts: every page has one, and every box ends inside the frame */
	for (int p = 0; p < BUST_TUT_PAGE_COUNT; p++) {
		CHECK(bust_tutorial_text(p, 0) != NULL, "page %d has no text", p);
	}
	test_texts("scripts");
	test_roulette();
	test_song_loop(a, argv[1]);
	test_endless(a);
	run(a, 2, 0, 7, false);
	run(a, 0, 5, 11, true);
	run(a, 9, 3, 23, false);
	bust_assets_close(a);
	if (failures) {
		printf("%d failure(s)\n", failures);
		return 1;
	}
	printf("ok\n");
	return 0;
}
