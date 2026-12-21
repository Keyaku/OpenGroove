/* test_cheevos_map.c — the console's memory the achievements read (src/app/cheevos_map.h), without a disc.
 *
 * The map writes each value at the original's address of the running edition (NTSC-U's globals sit 0x58 under PAL's)
 * and declares nothing else. A round's bytes change on the even ticks only (the console's game frame is two vblanks):
 * the gate has the bar's bit on a fourth beat and the late window's before a confirm arms, the first onset comes a game
 * frame late, a CPU side's move shows from a confirm frame's second vblank, and the stream's end keeps the confirm for
 * two game frames with the PlayerStates of before the combos' drop on the first. Then a set of the test's own conditions
 * on those addresses, judged by the client frame by frame. tests/test_play_oracle.c checks the same bytes against the
 * real game's. Last, the game's page of that set (src/app/cheevos_page.h): its rows in each state of the login.
 */
#include <stdio.h>
#include <string.h>

#include "../src/app/cheevos_map.h"
#include "../src/app/cheevos_page.h"
#include "../src/game/region.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

static bust_cheevos *ra;

/* The canned server: a login, and a set of three achievements on NTSC-U's addresses (RetroAchievements' numbering: the
 * console's address without its segment). 301: the ladder's cursor steps by one in the ladder's scene. 302: the gate
 * byte is 0x91 on two frames in versus. 303: player 1's flags byte is 0x24 on four frames. */
static void sent(void *ctx, u32 const id, bust_cheevos_request const *const req)
{
	(void)ctx;
	char const *const q = req->post ? req->post : req->url;
	char const *body = "{\"Success\":true}";
	if (strstr(q, "r=login2")) {
		body = "{\"Success\":true,\"User\":\"Player\",\"AvatarUrl\":\"http://server/UserPic/Player.png\",\"Token\":\"TOKEN123\",\"Score\":0,\"SoftcoreScore\":0,\"Messages\":0}";
	} else if (strstr(q, "r=achievementsets")) {
		body = "{\"Success\":true,\"GameId\":4242,\"Title\":\"Sample\",\"ConsoleId\":12,\"ImageIconUrl\":\"http://server/Images/1.png\","
			"\"RichPresenceGameId\":4242,\"RichPresencePatch\":\"\",\"Sets\":[{\"AchievementSetId\":1,\"GameId\":4242,\"Title\":null,"
			"\"Type\":\"core\",\"ImageIconUrl\":\"http://server/Images/1.png\",\"Achievements\":["
			"{\"ID\":301,\"Title\":\"A step\",\"Description\":\"\",\"Flags\":3,\"Points\":1,\"MemAddr\":\"0xH061560=1_B:d0xH06870b_0xH06870b=1\","
			"\"Author\":\"A\",\"BadgeName\":\"00001\",\"Created\":1367266583,\"Modified\":1376929305},"
			"{\"ID\":302,\"Title\":\"A bar\",\"Description\":\"\",\"Flags\":3,\"Points\":1,\"MemAddr\":\"0xH061560=2_0xH068704=145.2.\","
			"\"Author\":\"A\",\"BadgeName\":\"00002\",\"Created\":1367266583,\"Modified\":1376929305},"
			"{\"ID\":303,\"Title\":\"Flags\",\"Description\":\"\",\"Flags\":3,\"Points\":1,\"MemAddr\":\"0xH06875e=36.4.\","
			"\"Author\":\"A\",\"BadgeName\":\"00003\",\"Created\":1367266583,\"Modified\":1376929305},"
			"{\"ID\":304,\"Title\":\"Elsewhere\",\"Description\":\"\",\"Flags\":3,\"Points\":1,\"MemAddr\":\"0xH06875c=1\","
			"\"Author\":\"A\",\"BadgeName\":\"00004\",\"Created\":1367266583,\"Modified\":1376929305}"
			"],\"Leaderboards\":[]}]}";
	}
	bust_cheevos_answer(ra, id, 200, body, strlen(body));
}

static bool unlocked(u32 const id)
{
	bust_cheevos_event e;
	bool found = false;
	while (bust_cheevos_next_event(ra, &e)) {
		found = found || (e.kind == BUST_CHEEVOS_EV_UNLOCK && e.id == id);
	}
	return found;
}

static u8 peek8(u32 const a)
{
	u8 v = 0xEE;
	return bust_cheevos_peek(ra, a, &v, 1) == 1 ? v : 0xEE;
}

/* A battle with a beat every 24 ticks from tick 100, 64 beats. */
static void battle(bust_battle_state *const b)
{
	memset(b, 0, sizeof *b);
	b->phase = BUST_PHASE_PLAY;
	b->clock.start_tick = 100;
	b->clock.beats = 64;
	b->clock.total_ticks = 64 * 24;
	b->clock.threshold = 4;
	b->ctx.pad_scan_frames = 10;
}

/* The page's rows from the client as the set's test left it: 301 to 303 earned, 304 on memory nobody serves. */
static void page(void)
{
	static bust_page_row rows[BUST_PAGE_ROWS];
	char title[40];
	int n = bust_cheevos_page_rows_of(ra, BUST_CHEEVOS_APP_READY, rows, BUST_PAGE_ROWS, title, (int)sizeof(title));
	CHECK(!strcmp(title, "RETROACHIEVEMENTS") && n == 7, "the page: %s, %d rows", title, n);
	CHECK(rows[0].kind == BUST_PAGE_HEADER && !strcmp(rows[0].label, "LOGGED IN AS PLAYER"), "the login's heading: %s", rows[0].label);
	CHECK(rows[1].kind == BUST_PAGE_HEADER && !strcmp(rows[1].label, "3 / 4 EARNED"), "the count's heading: %s", rows[1].label);
	bust_page_row const *step = NULL, *off = NULL;
	int marked = 0;
	for (int i = 2; i < 6; i++) {
		step = !strcmp(rows[i].action, "ra_301") ? &rows[i] : step;
		off = !strcmp(rows[i].action, "ra_304") ? &rows[i] : off;
		marked += rows[i].marked;
	}
	CHECK(step && step->kind == BUST_PAGE_ACTION && !strcmp(step->label, "A STEP") && !strcmp(step->help, "ra_301") && step->marked && step->enabled
		&& !step->lock, "an earned achievement's row: in capitals, marked");
	CHECK(marked == 3, "three rows marked: %d", marked);
	CHECK(off && !off->marked && !off->enabled && off->lock, "the one the engine cannot judge: dimmed, with why");
	CHECK(!strcmp(rows[6].label, "LOG OUT") && !strcmp(rows[6].action, "ra_logout") && rows[6].confirm[0][0] && rows[6].enabled, "LOG OUT, behind a question");
	bust_cheevos_page_note("A MOD IS INSTALLED");
	n = bust_cheevos_page_rows_of(ra, BUST_CHEEVOS_APP_READY, rows, BUST_PAGE_ROWS, title, (int)sizeof(title));
	CHECK(n == 8 && rows[2].kind == BUST_PAGE_HEADER && !strcmp(rows[2].label, "NO UNLOCKS: A MOD IS INSTALLED"), "what stands in the way of a fair run, under the count: %s", rows[2].label);
	bust_cheevos_page_note(NULL);
	n = bust_cheevos_page_rows_of(ra, BUST_CHEEVOS_APP_READY, rows, 4, title, (int)sizeof(title));
	CHECK(n == 4 && !strcmp(rows[3].action, "ra_logout"), "a list cut short keeps LOG OUT: %d rows, last %s", n, rows[3].action);
	n = bust_cheevos_page_rows_of(ra, BUST_CHEEVOS_APP_NO_SET, rows, BUST_PAGE_ROWS, title, (int)sizeof(title));
	CHECK(n == 3 && !strcmp(rows[1].label, "THIS DISC HAS NO ACHIEVEMENTS") && !strcmp(rows[2].action, "ra_logout"), "a disc without a set: %d rows", n);
	static bust_cheevos_app_state const out[] = { BUST_CHEEVOS_APP_OFF, BUST_CHEEVOS_APP_LOGIN_FAILED, BUST_CHEEVOS_APP_LOGGED_OUT };
	for (int i = 0; i < 3; i++) {
		n = bust_cheevos_page_rows_of(i ? ra : NULL, out[i], rows, BUST_PAGE_ROWS, title, (int)sizeof(title));
		CHECK(n == 4 && rows[0].kind == BUST_PAGE_HEADER && rows[0].label[0] && !strcmp(rows[1].action, "ra_user") && !strcmp(rows[2].action, "ra_pass")
			&& !strcmp(rows[3].action, "ra_login"), "state %d without a login: a heading and the login's rows (%d rows)", (int)out[i], n);
	}
	n = bust_cheevos_page_rows_of(ra, BUST_CHEEVOS_APP_LOGGING_IN, rows, BUST_PAGE_ROWS, title, (int)sizeof(title));
	CHECK(n == 1 && rows[0].kind == BUST_PAGE_HEADER, "logging in: one heading (%d rows)", n);
	/* the bound page of a game without RetroAchievements: the login's fields, typed */
	n = bust_cheevos_page_rows(rows, BUST_PAGE_ROWS, title, (int)sizeof(title));
	CHECK(n == 4 && !strcmp(rows[0].label, "NOT LOGGED IN") && !strcmp(rows[1].label, "USER") && !strcmp(rows[2].label, "PASSWORD") && rows[1].field == 1 && rows[2].field == 1 && !rows[1].value[0]
		&& !rows[2].value[0] && !rows[3].enabled,
		"nothing bound: NOT LOGGED IN, empty fields, LOG IN dimmed");
	char user[64], pass[128];
	CHECK(!bust_cheevos_page_typing() && !bust_cheevos_page_type("x", false, false, false), "nothing is typed before a field is confirmed");
	bust_cheevos_page_run("ra_user");
	bust_cheevos_page_type("Some One1", false, false, false);
	bust_cheevos_page_rows(rows, BUST_PAGE_ROWS, title, (int)sizeof(title));
	CHECK(bust_cheevos_page_typing() == 1 && !strcmp(rows[1].value, "SomeOne1") && rows[1].field == 2, "a name: no space, shown as typed, its field typed into: %s", rows[1].value);
	bust_cheevos_page_type("", true, true, false);
	CHECK(bust_cheevos_page_typing() == 2, "Backspace, then Enter goes on to the password");
	bust_cheevos_page_type("p w\xc3\xa9", false, false, false);
	bust_cheevos_page_rows(rows, BUST_PAGE_ROWS, title, (int)sizeof(title));
	CHECK(!strcmp(rows[1].value, "SomeOne") && rows[1].field == 1 && !strcmp(rows[2].value, "*****") && rows[2].field == 2 && rows[3].enabled,
		"the password as stars, LOG IN offered: %s", rows[2].value);
	bust_cheevos_page_type("", true, false, false);
	bust_cheevos_page_type("", false, true, false);
	CHECK(!bust_cheevos_page_typing() && !bust_cheevos_page_take_login(user, pass), "Enter ends the typing; no login before LOG IN");
	bust_cheevos_page_run("ra_login");
	CHECK(bust_cheevos_page_take_login(user, pass) && !strcmp(user, "SomeOne") && !strcmp(pass, "p w"), "LOG IN hands the name and the password as typed (a whole character taken back)");
	CHECK(!bust_cheevos_page_take_login(user, pass), "once");
	bust_cheevos_page_rows(rows, BUST_PAGE_ROWS, title, (int)sizeof(title));
	CHECK(!rows[2].value[0] && !rows[3].enabled, "the page's password is gone with it");
	bust_cheevos_page_run("ra_pass");
	bust_cheevos_page_type("zz", false, false, true);
	bust_cheevos_page_leave();
	bust_cheevos_page_rows(rows, BUST_PAGE_ROWS, title, (int)sizeof(title));
	CHECK(!bust_cheevos_page_typing() && !rows[2].value[0], "the page left: the typing ended, the password forgotten");
	/* the system's dialog in the fields' place: a field's row asks for it, its answer fills both and logs in */
	bust_cheevos_page_set_system_dialog(true);
	bust_cheevos_page_run("ra_pass");
	CHECK(!bust_cheevos_page_typing() && bust_cheevos_page_take_dialog(user) && !bust_cheevos_page_take_dialog(user),
		"with a dialog of the system's a field's row asks for it, once");
	bust_cheevos_page_set_login("Other Name", "");
	CHECK(!bust_cheevos_page_take_login(user, pass), "an answer without a password logs nothing in");
	bust_cheevos_page_set_login("Other Name", "s3cr#t");
	bust_cheevos_page_rows(rows, BUST_PAGE_ROWS, title, (int)sizeof(title));
	CHECK(!strcmp(rows[1].value, "OtherName") && !strcmp(rows[2].value, "******"), "the answer fills the fields (%s)", rows[1].value);
	CHECK(bust_cheevos_page_take_login(user, pass) && !strcmp(user, "OtherName") && !strcmp(pass, "s3cr#t"), "and logs in with it");
	bust_cheevos_page_set_system_dialog(false);
	bust_cheevos_page_leave();
	char text[64];
	CHECK(!bust_cheevos_page_help("ra_301", text, (int)sizeof(text)) && !bust_cheevos_page_run("back") && bust_cheevos_page_run("ra_301"),
		"nothing bound: no help, the page's actions taken and harmless");
}

int main(void)
{
#if !defined(BUST_CHEEVOS)
	printf("test_cheevos_map: built without RetroAchievements: skipped\nOK\n");
	return 0;
#else
	ra = bust_cheevos_open("v0.6.0", "Linux", sent, NULL);
	CHECK(ra != NULL, "the client opens");

	/* the addresses: PAL's own, NTSC-U's 0x58 under them; nothing beside them */
	bust_cheevos_game g = { .scene_kind = 1, .stage_id = 7, .loader_stage_id = 8, .alt_costume = { 1, 0 }, .difficulty = 2, .cursor = 5, .prompts = 1,
		.moveset = { 3, 9 } };
	bust_cheevos_round r;
	memset(&r, 0, sizeof r);
	r.gate = 0x91; r.beat_counter = 0x0123;
	r.ps[0] = (bust_cheevos_player){ 52, 0x0824, 2 };
	r.ps[1] = (bust_cheevos_player){ 7, 0x0080, 3 };
	bust_region_set(BUST_REGION_PAL);
	bust_cheevos_map_declare(ra);
	bust_cheevos_map_serve(ra, &g, &r);
	CHECK(peek8(0x800615b8u) == 1 && peek8(0x80068763u) == 5 && peek8(0x80068762u) == 2 && peek8(0x80068768u) == 1, "PAL: the scene kind, the cursor, the difficulty, the prompts");
	CHECK(peek8(0x8006875cu) == 0x91 && peek8(0x800687b0u) == 52 && peek8(0x800687b6u) == 0x24 && peek8(0x800687beu) == 2 && peek8(0x800687d2u) == 3, "PAL: the gate and the PlayerStates");
	bust_cheevos_close(ra);

	ra = bust_cheevos_open("v0.6.0", "Linux", sent, NULL);
	bust_region_set(BUST_REGION_NTSC_U);
	bust_cheevos_map_declare(ra);
	bust_cheevos_map_serve(ra, &g, &r);
	CHECK(peek8(0x80000000u) == 3, "the BIOS's word at 0");
	CHECK(peek8(0x80061560u) == 1 && peek8(0x80061561u) == 0, "NTSC-U: the scene kind");
	CHECK(peek8(0x800686fau) == 7 && peek8(0x80097a20u) == 8, "NTSC-U: the stage ids");
	CHECK(peek8(0x800686fcu) == 1 && peek8(0x800686fdu) == 0, "NTSC-U: the costumes");
	CHECK(peek8(0x8006870au) == 2 && peek8(0x8006870bu) == 5 && peek8(0x80068710u) == 1, "NTSC-U: the difficulty, the cursor, the prompts");
	CHECK(peek8(0x80068718u) == 3 && peek8(0x8006871cu) == 9, "NTSC-U: the move sets");
	CHECK(peek8(0x80068704u) == 0x91 && peek8(0x80068440u) == 0x23 && peek8(0x80068441u) == 0x01, "NTSC-U: the gate and the beat counter");
	CHECK(peek8(0x80068758u) == 52 && peek8(0x8006875eu) == 0x24 && peek8(0x8006875fu) == 0x08 && peek8(0x80068766u) == 2, "NTSC-U: player 1's state");
	CHECK(peek8(0x8006876cu) == 7 && peek8(0x80068772u) == 0x80 && peek8(0x8006877au) == 3, "NTSC-U: player 2's state");
	u8 one;
	CHECK(bust_cheevos_peek(ra, 0x80068705u, &one, 1) == 0, "the gate's upper bytes are not served");
	CHECK(bust_cheevos_peek(ra, 0x8006875cu, &one, 1) == 0, "player 1's combo is not served");
	CHECK(bust_cheevos_peek(ra, 0x80061562u, &one, 1) == 0 && bust_cheevos_peek(ra, 0x800615b8u, &one, 1) == 0, "nothing beside the scene kind, nothing at PAL's address");

	/* the round's bytes */
	static bust_battle_state b;
	battle(&b);
	bust_cheevos_round_begin(&r);
	b.human = 0;
	/* a beat on a fourth onset, in the window of the confirm it arms (onset 3 at 172, armed at 177) */
	b.clock.tick = 172; b.clock.phase = 4; b.ctx.gate = BUST_BG_BEAT;
	b.ctx.ps[0].flags = 0x0824; b.ctx.ps[0].last_move = 52; b.ctx.ps[0].energy = 2;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.gate == 0x91 && r.beat_counter == 4, "a fourth beat in the late window: gate %02x", r.gate);
	CHECK(r.ps[0].flags == 0x0824 && r.ps[0].last_move == 52 && r.ps[0].energy == 2, "player 1's state is taken");
	/* the odd tick: nothing moves, whatever the engine's state says by then */
	b.clock.tick = 173; b.ctx.gate = 0; b.ctx.ps[0].flags = 0x0800;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.gate == 0x91 && r.ps[0].flags == 0x0824, "the frame's second vblank holds the first's bytes");
	b.clock.tick = 174;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.gate == 0x80 && r.ps[0].flags == 0x0800, "the next frame: the beat's pulses off, the window still open: gate %02x", r.gate);
	/* the window's edges: 10 ticks before the instant the confirm arms, that instant included */
	b.clock.tick = 166; b.clock.phase = 3;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.gate == 0x00, "before the window: gate %02x", r.gate);
	b.clock.tick = 168;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.gate == 0x80, "the window opens 10 ticks before: gate %02x", r.gate);
	/* the confirm at 178 (the first even tick past 177): the threshold has moved on, the window is judged for the one that fired */
	b.clock.tick = 178; b.clock.phase = 4; b.clock.threshold = 8; b.ctx.gate = BUST_BG_CONFIRM | (1u << 2);
	b.ctx.ps[1].last_move = 9;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.gate == 0x06, "a confirm past its instant, in a turn: gate %02x", r.gate);
	CHECK(r.ps[1].last_move == 0, "the CPU's move is not there at the confirm frame's first vblank");
	b.clock.tick = 179;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.ps[1].last_move == 9, "and is at its second");
	/* an even instant: the confirm's own frame is still inside the window */
	battle(&b);
	b.clock.start_tick = 101;   /* onset 3 at 173, armed at 178 */
	b.clock.tick = 178; b.clock.phase = 4; b.clock.threshold = 8; b.ctx.gate = BUST_BG_CONFIRM;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.gate == 0x82, "a confirm on its instant: gate %02x", r.gate);

	/* the first onset (100): the console takes it a game frame late */
	battle(&b);
	bust_cheevos_round_begin(&r);
	b.clock.tick = 100; b.clock.phase = 1; b.ctx.gate = BUST_BG_BEAT;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.gate == 0x00 && r.beat_counter == 0, "the first onset's frame shows no beat yet: gate %02x counter %u", r.gate, r.beat_counter);
	b.clock.tick = 102; b.ctx.gate = 0;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.gate == 0x01 && r.beat_counter == 1, "the next one has it: gate %02x counter %u", r.gate, r.beat_counter);
	b.clock.tick = 104;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.gate == 0x00 && r.beat_counter == 1, "for one frame");

	/* the stream's end: the confirm and the end bits for two frames, the first with the states the confirm left */
	battle(&b);
	bust_cheevos_round_begin(&r);
	b.clock.tick = 1600; b.clock.phase = 64; b.clock.threshold = 64; b.ctx.gate = 0;
	bust_cheevos_round_tick(&r, &b);
	b.clock.tick = 1642; b.phase = BUST_PHASE_SONG_END; b.clock.threshold = 68;
	b.ps_at_end[0].flags = 0x0804; b.ps_at_end[0].last_move = 2;
	b.ctx.ps[0].flags = 0x0806; b.ctx.ps[0].last_move = 2;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.gate == 0x42 && r.ps[0].flags == 0x0804, "the end's first frame: gate %02x flags %04x", r.gate, r.ps[0].flags);
	b.clock.tick = 1644;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.gate == 0x42 && r.ps[0].flags == 0x0806, "its second: the combos dropped: gate %02x flags %04x", r.gate, r.ps[0].flags);
	b.clock.tick = 1646;
	bust_cheevos_round_tick(&r, &b);
	CHECK(r.gate == 0x40, "then the pulses are off: gate %02x", r.gate);

	/* a set judged on the served bytes */
	bust_cheevos_login_password(ra, "Player", "secret");
	bust_cheevos_load(ra, "0123456789abcdef0123456789abcdef");
	CHECK(bust_cheevos_loaded(ra), "the set loads");
	memset(&g, 0, sizeof g);
	memset(&r, 0, sizeof r);
	bust_cheevos_map_serve(ra, &g, &r);
	for (int i = 0; i < 4; i++) {
		bust_cheevos_frame(ra);
	}
	bust_cheevos_achievement list[8];
	int const n = bust_cheevos_achievements(ra, list, 8);
	int off = 0;
	for (int i = 0; i < n && i < 8; i++) {
		off += list[i].unsupported;
		CHECK(list[i].unsupported == (list[i].id == 304), "achievement %u is %s", (unsigned)list[i].id, list[i].unsupported ? "off" : "on");
	}
	CHECK(n == 4 && off == 1, "only the achievement on an address the map does not serve is off (%d of %d)", off, n);
	/* the cursor's step outside the ladder's scene counts for nothing */
	g.scene_kind = 0; g.cursor = 1;
	bust_cheevos_map_serve(ra, &g, NULL);
	bust_cheevos_frame(ra);
	CHECK(!unlocked(301), "a step under scene kind 0 unlocks nothing");
	g.scene_kind = 1;
	bust_cheevos_map_serve(ra, &g, NULL);
	bust_cheevos_frame(ra);
	bust_cheevos_frame(ra);
	CHECK(!unlocked(301), "nor does the kind coming back with the cursor at rest");
	g.cursor = 2;
	bust_cheevos_map_serve(ra, &g, NULL);
	bust_cheevos_frame(ra);
	CHECK(unlocked(301), "a step in the ladder's scene unlocks");
	/* a bar's frame is two vblanks: two hits */
	g.scene_kind = 2;
	r.gate = 0x91;
	bust_cheevos_map_serve(ra, &g, &r);
	bust_cheevos_frame(ra);
	CHECK(!unlocked(302), "one vblank of the bar's gate is one hit");
	bust_cheevos_frame(ra);
	CHECK(unlocked(302), "the frame's second vblank is the second");
	/* four vblanks of player 1's flags */
	r.ps[0].flags = 0x0824;
	bust_cheevos_map_serve(ra, &g, &r);
	for (int i = 0; i < 3; i++) {
		bust_cheevos_frame(ra);
	}
	CHECK(!unlocked(303), "three vblanks are not four");
	bust_cheevos_frame(ra);
	CHECK(unlocked(303), "four are");
	page();
	bust_cheevos_close(ra);
	bust_region_set(BUST_REGION_PAL);

	printf(failures ? "FAILURES\n" : "OK\n");
	return failures != 0;
#endif
}
