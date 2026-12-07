/* test_dance_view.c — the Dance View's menu logic (app/dance_view.h): rows, values, presets, the route, the free camera, the idle's place. Needs the content scripts (the tables); the idle's place needs the disc tree (a round's data). */
#include <stdio.h>
#include <string.h>

#include "../src/app/dance_view.h"
#include "../src/app/view_tables.h"
#include "../src/game/matcher.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static bust_battle_state b;
static bust_battle_setup s;
static bust_scene sc;
static bust_dance_view v;

/* A press: one frame down, one up. */
static void press(u32 const k) { bust_dview_tick(&v, k, &b, &s); bust_dview_tick(&v, 0, &b, &s); }

int main(int const argc, char **const argv)
{
	{
		/* the frontend's tables are content scripts (CONTENT.md) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	s.scene = &sc;
	/* a round left through its pause, or a Tutorial with its camera held: neither reaches the Dance View */
	sc.dancers_hidden = true;
	s.cam_owned = true;
	bust_dview_start(&v, &b, &s);
	printf("test: the round before\n");
	CHECK(!sc.dancers_hidden, "the pause's hidden dancers show again");
	CHECK(!s.cam_owned, "the camera is the director's again");
	printf("test: the clock\n");
	{
		/* a tick of the game's clock is a vblank and a game frame two: the menu steps on the even ticks alone, and a button
		 * held only on the odd tick between two still reaches the next one */
		bust_dance_view c = v;
		bust_battle_state cb = b;
		u32 const t0 = cb.clock.tick & ~1u;
		cb.clock.tick = t0;
		c.row = 3;
		bust_dview_step(&c, BUST_PAD_DOWN, &cb, &s);
		CHECK(cb.clock.tick == t0 + 1 && c.row == 4, "a tick moves the clock by one; the even tick reads the pad (tick +%u, row %d)", cb.clock.tick - t0, c.row);
		bust_dview_step(&c, BUST_PAD_DOWN, &cb, &s);
		CHECK(cb.clock.tick == t0 + 2 && c.row == 4, "the odd tick steps no menu (row %d)", c.row);
		bust_dview_step(&c, 0, &cb, &s);
		bust_dview_step(&c, BUST_PAD_UP, &cb, &s);   /* a tap on the odd tick */
		bust_dview_step(&c, 0, &cb, &s);
		CHECK(c.row == 3, "a tap between two game frames reaches the next (row %d)", c.row);
	}
	printf("test: the tables\n");
	CHECK(!strcmp(bust_view_move_name[0], "NEUTRAL") && bust_view_move_id[65] == 161 && bust_view_move_beats[29] == 8, "the move table");
	CHECK(!strcmp(bust_view_s_route, "ROUTE") && bust_view_x_label == 364, "the labels");
	printf("test: the menu\n");
	CHECK(v.active && v.menu && v.row == 0 && v.speed == 30 && v.dist == 0xdac && v.slot[0] == -1, "the initial state");
	press(BUST_PAD_RIGHT);
	CHECK(v.slot[0] == 0, "Right picks the first move (%d)", v.slot[0]);
	press(BUST_PAD_LEFT); press(BUST_PAD_LEFT);
	CHECK(v.slot[0] == 0x41, "Left wraps below empty to the last move (%d)", v.slot[0]);
	press(BUST_PAD_UP);
	CHECK(v.row == 0x12, "Up wraps to the camera-move row (%d)", v.row);
	press(BUST_PAD_DOWN);
	CHECK(v.row == 0, "Down wraps to the first row");
	v.row = 15;
	press(BUST_PAD_RIGHT);
	CHECK(v.preset == 1 && v.slot[0] == 1 && v.slot[1] == 2 && v.slot[2] == 4 && v.slot[3] == 7 && v.slot[7] == 29, "preset 1 fills the base entries (%d %d %d)", v.slot[0], v.slot[1], v.slot[2]);
	press(BUST_PAD_RIGHT);
	CHECK(v.preset == 2 && v.slot[0] == 1 && v.slot[1] == 3, "preset 2 shifts the later steps by one (%d %d)", v.slot[0], v.slot[1]);
	press(BUST_PAD_LEFT); press(BUST_PAD_LEFT);
	CHECK(v.preset == 0 && v.slot[0] == -1 && v.slot[14] == -1, "preset 0 clears the route");
	v.row = 16;
	for (int i = 0; i < 30; i++) {
		press(BUST_PAD_RIGHT);
	}
	CHECK(v.speed == 0x3c, "speed rises to 60 (%d)", v.speed);
	press(BUST_PAD_RIGHT);
	CHECK(v.speed == 4, "and wraps to 4");
	printf("test: auto repeat\n");
	v.row = 0; v.slot[0] = 0;
	for (int i = 0; i < 20; i++) {
		bust_dview_tick(&v, BUST_PAD_RIGHT, &b, &s);
	}
	CHECK(v.slot[0] > 5, "a held Right repeats after the delay (%d)", v.slot[0]);
	bust_dview_tick(&v, 0, &b, &s);
	printf("test: the route\n");
	for (int i = 0; i < BUST_DVIEW_SLOTS; i++) {
		v.slot[i] = -1;
	}
	v.slot[2] = 29; v.slot[5] = 1;
	v.cur = 0;
	b.dancer[0].finished = true;
	bust_dview_tick(&v, 0, &b, &s);
	CHECK(v.cur == 2 && b.dancer[0].anim == bust_view_move_id[29], "the next filled step plays (step %d anim %d)", v.cur, b.dancer[0].anim);
	CHECK(b.dancer[0].length == 8u * (u32)v.speed * 5 / 6 || b.dancer[0].length == 1, "its length is beats * speed * 5 / 6 ticks (%u)", b.dancer[0].length);
	printf("test: the free camera\n");
	press(BUST_PAD_TRIANGLE);
	CHECK(!v.menu, "Triangle hides the menu");
	press(BUST_PAD_TRIANGLE);
	v.row = 0x12;
	press(BUST_PAD_CROSS);
	CHECK(v.free_cam, "Cross on the last row takes the free camera");
	int const y0 = v.yaw;
	bust_dview_tick(&v, BUST_PAD_RIGHT, &b, &s);
	CHECK(v.yaw == y0 + 24, "Right turns it 12 a tick (%d)", v.yaw - y0);
	bust_dview_tick(&v, BUST_PAD_LEFT | BUST_PAD_RIGHT, &b, &s);
	CHECK(v.yaw == y0 + 24, "opposite directions cancel");
	for (int i = 0; i < 60; i++) {
		bust_dview_tick(&v, BUST_PAD_DOWN, &b, &s);
	}
	CHECK(v.pitch == 0x380, "pitch stops at 0x380 (%d)", v.pitch);
	for (int i = 0; i < 100; i++) {
		bust_dview_tick(&v, BUST_DVIEW_R1, &b, &s);
	}
	CHECK(v.dist == 6000, "R1 backs off to 6000 (%d)", v.dist);
	for (int i = 0; i < 100; i++) {
		bust_dview_tick(&v, BUST_DVIEW_R2, &b, &s);
	}
	CHECK(v.dist == 2000, "R2 closes to 2000 (%d)", v.dist);
	bust_dview_tick(&v, 0, &b, &s);
	press(BUST_PAD_CROSS);
	CHECK(!v.free_cam, "Cross returns to the menu");
	CHECK(bust_dview_tick(&v, BUST_PAD_START, &b, &s) && !v.active, "Start leaves");
	printf("test: the idle's place\n");
	if (argc < 2 || !argv[1][0]) {
		printf("  no disc tree; skipped (the round's data)\n");
	} else {
		/* FRIE's idle on her stage for a minute: its root ends a little off its start, so a dancer rebased where she stands
		 * walks off (54 units in a minute); the Dance View rebases its idle at home, at every DANCER WANDERING, and only the
		 * idle's own sway is left */
		bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
		bust_renderer *const r = bust_gfx_create(512, 256);
		static bust_scene rsc;
		static bust_battle_setup rs;
		static bust_battle_state rb;
		bust_scene_init(&rsc);
		bust_setup_init(&rs, a, r, &rsc);
		s32 off[4] = { 0, 0, 0, 0 };
		for (int k = 0; k < 4; k++) {
			bool const pin = k > 0;   /* 0: a move rebased where the dancer stands; 1..3: the idle at each DANCER WANDERING */
			bust_battle_free(&rb);
			bust_battle_start(&rb, a, 7, 0, 1, 0);
			bust_battle_set_dview(&rb);
			if (!bust_setup_load_round(&rs, &rb)) {
				CHECK(false, "FRIE's round loads");
				break;
			}
			bust_battle_dview_place(&rb);
			rb.roam = pin ? k - 1 : 0;
			bust_battle_dview_move(&rb, 0, 0x6a, 0, pin);
			for (int t = 0; t < 3000; t++) {
				bust_battle_dview_step(&rb, 1);
				if (rb.dancer[0].finished) {
					bust_battle_dview_move(&rb, 0, 0x6a, 0, pin);
				}
				if (t >= 2500) {
					s32 const dx = rb.dancer[0].pos[0] - rb.dancer[0].home[0], dz = rb.dancer[0].pos[2] - rb.dancer[0].home[2];
					s32 const d = (dx < 0 ? -dx : dx) + (dz < 0 ? -dz : dz);
					off[k] = d > off[k] ? d : off[k];
				}
			}
		}
		printf("  furthest from home in the last 500 ticks: unpinned %d; ORIGINAL %d, LESS %d, MINIMAL %d\n", (int)off[0], (int)off[1], (int)off[2], (int)off[3]);
		CHECK(off[0] > 30, "unpinned, the idle walks off (%d)", (int)off[0]);
		CHECK(off[1] <= 8 && off[2] <= 8 && off[3] <= 8, "the Dance View's idle stays on its spot (%d, %d, %d)", (int)off[1], (int)off[2], (int)off[3]);
		bust_battle_free(&rb);
		bust_gfx_destroy(r);
	}
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
