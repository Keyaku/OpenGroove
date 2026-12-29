/* test_attack.c — the dancers' attack effects (game/attack.[ch]): HEAT's fireball from its overlay (.claude/docs/decomp/overlay_dancers.md).
 *
 * The module alone: the start takes a free record and plays 0x1005, the phases follow the timer (grow T/4, hold T/4 + T/8,
 * fade T/16, rise T/8, fall 200 a tick), the landing makes one ring and 24 flames, and everything ends. Then on the disc:
 * HEAT's attack clip (63) starts it through its type-0x10 event and the draw gives quads from the effect texture. */
#include <math.h>
#include <stdlib.h>

#include "../src/app/battle_setup.h"
#include "../src/game/attack.h"
#include "../src/script/content.h"
#include "../src/script/effect.h"
#include "../src/script/host.h"
#include "../src/script/stage_script.h"
#include "testutil.h"

#include "lauxlib.h"
#include "lua.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* A camera on the z axis 4000 units back: the screen point and otz of a world point. */
static bool project(void *const user, s32 const w[3], s32 *const sx, s32 *const sy, s32 *const otz)
{
	(void)user;
	s32 const z = w[2] + 4000;
	if (z <= 0) {
		return false;
	}
	*sx = 256 + w[0] * 384 / z;
	*sy = 128 - w[1] * 384 / z;
	*otz = z / 4;
	return true;
}

/* A scripted effect's state (scripts/effects/<name>.lua): a Lua expression over `self`. */
#define FX(a, expr) ((s32)bust_effect_eval((a), (expr), 0))
#define COUNT_ON(list) "(function() local n = 0 for _, e in ipairs(self." list ") do if e.on then n = n + 1 end end return n end)()"
static int sparks(bust_attack const *a) { return FX(a, COUNT_ON("spark")); }
static int rings(bust_attack const *a) { return FX(a, COUNT_ON("ring")); }

/* Runs `code` with the two instances' states as its arguments (`a`, `b`; b NULL: one) and returns its result's truth. */
static bool states(void const *const a, void const *const b, char const *const code)
{
	lua_State *const L = bust_host_state();
	int const top = lua_gettop(L);
	bool ok = false;
	if (luaL_loadstring(L, code) == LUA_OK) {
		int n = 0;
		if (bust_host_push_entry(L, a)) {
			lua_rawgeti(L, -1, 2); lua_remove(L, -2); n++;
		}
		if (b && bust_host_push_entry(L, b)) {
			lua_rawgeti(L, -1, 2); lua_remove(L, -2); n++;
		}
		if (lua_pcall(L, n, 1, 0) == LUA_OK) {
			ok = lua_toboolean(L, -1);
		} else {
			printf("  lua: %s\n", lua_tostring(L, -1));
		}
	} else {
		printf("  lua: %s\n", lua_tostring(L, -1));
	}
	lua_settop(L, top);
	return ok;
}

/* b's state is a's, table for table: equal values, every table of b's its own, and the tables joined in b as in a */
#define SAME_STATE \
	"local a, b = ... local map, back = {}, {} " \
	"local function iso(x, y) " \
	"  if type(x) ~= 'table' then return rawequal(x, y) end " \
	"  if type(y) ~= 'table' or rawequal(x, y) then return false end " \
	"  if map[x] ~= nil then return map[x] == y end " \
	"  if back[y] ~= nil then return false end " \
	"  map[x], back[y] = y, x " \
	"  if getmetatable(x) ~= getmetatable(y) then return false end " \
	"  local n = 0 " \
	"  for k, v in next, x do " \
	"    if type(k) ~= 'table' then n = n + 1 if not iso(v, rawget(y, k)) then return false end end " \
	"  end " \
	"  for k in next, y do if type(k) ~= 'table' then n = n - 1 end end " \
	"  return n == 0 " \
	"end " \
	"return iso(a, b)"

/* The copy of an instance over its copy before (script/host.c bust_host_copy): the state's every shape, and the tables
 * the copy keeps. */
static void check_copy_over(bust_attack *const a, bust_rng const *const rng)
{
	bust_attack c = *a;
	bust_effect_copy(&c, a);
	CHECK(states(a, &c, SAME_STATE), "a first copy has the effect's state");
	CHECK(states(&c, NULL, "local s = ... KEPT = { s, s.spark, s.spark[1], s.ball[1] } return true"), "the copy's tables noted");
	bust_rng r2 = *rng;
	bust_attack_frame(&c, 2, &r2, false, NULL, NULL);
	CHECK(!states(a, &c, SAME_STATE), "the copy's frame parts it from the effect");
	/* every shape a state takes: a table met twice, a state holding itself, new and gone keys, a table for a number and
	 * a number for a table, a metatable, a table as a key, a module's own table */
	CHECK(states(a, NULL, "local s = ... SHARED = { 1, 2, 3 } META = { __index = function() return 7 end } "
		"s.twice = s.spark[3] s.me = s s.new = { 1, 2, { x = 1 } } s.ring[1] = 5 s.count = { n = 2 } "
		"setmetatable(s.ball[1], META) s.by_table = { [{ 7 }] = 5 } s.shared = SHARED s.other = SHARED return true"), "the effect's state changed");
	/* and what a copy's own frame may leave in it: a key the effect lacks, one table at two places, a module's table */
	CHECK(states(&c, NULL, "local s = ... s.junk = 1 s.spark[200] = { on = true } s.spark[2] = s.spark[1] s.ring = SHARED "
		"s.new = SHARED OTHER = { 9 } s.count = OTHER setmetatable(s.spark[4], META) return true"), "the copy's state changed");
	bust_effect_copy(&c, a);
	CHECK(states(a, &c, SAME_STATE), "the copy over the copy has the effect's state");
	CHECK(states(&c, NULL, "local s = ... return s == KEPT[1] and s.spark == KEPT[2] and s.ball[1] == KEPT[4]"), "the copy keeps its tables");
	CHECK(states(&c, NULL, "local s = ... return s.spark[1] ~= s.spark[2] and s.twice == s.spark[3] and s.me == s and s.shared == s.other"), "the joins are the effect's");
	CHECK(states(&c, NULL, "local s = ... return #SHARED == 3 and SHARED[1] == 1 and SHARED[3] == 3 and s.shared ~= SHARED and s.new ~= SHARED "
		"and s.ring ~= SHARED and s.shared[2] == 2 and s.ball[1].nothing == 7 and getmetatable(s.spark[4]) == nil "
		"and OTHER[1] == 9 and OTHER.n == nil and s.count ~= OTHER and s.count.n == 2"), "a module's table is neither the copy's nor written");
	CHECK(states(a, &c, "local a, b = ... local ka, kb, n = next(a.by_table), next(b.by_table), 0 for _ in next, b.by_table do n = n + 1 end "
		"return n == 1 and ka ~= kb and kb[1] == 7 and b.by_table[kb] == 5"), "a table as a key is copied");
	/* nothing changed: the same again, and the tables stay */
	CHECK(states(&c, NULL, "local s = ... KEPT = { s, s.new, s.new[3], s.count, s.by_table, s.shared } return true"), "noted again");
	bust_effect_copy(&c, a);
	CHECK(states(a, &c, SAME_STATE), "a copy of the same state");
	CHECK(states(&c, NULL, "local s = ... return s == KEPT[1] and s.new == KEPT[2] and s.new[3] == KEPT[3] and s.count == KEPT[4] and s.shared == KEPT[6]"),
		"and the same tables");
	CHECK(states(a, NULL, "local s = ... s.twice, s.me, s.new, s.count, s.by_table, s.shared, s.other = nil s.ring[1] = { on = false } "
		"setmetatable(s.ball[1], nil) SHARED, OTHER, META, KEPT = nil return true"), "the effect's state put back");
	bust_effect_copy(&c, a);
	CHECK(states(a, &c, SAME_STATE), "the copy follows the keys taken away");
	bust_effect_free(&c);
}

int main(int const argc, char **const argv)
{
	/* the effects are the dancers' scripts (data/dancers attack_effect) */
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	printf("test: HEAT's fireball\n");
	bust_attack a;
	bust_attack_init(&a, 0, 0);
	bust_rng rng;
	bust_rng_seed(&rng, 1);
	s32 const own[3] = { -855, 765, 295 }, other[3] = { 713, 765, 295 };
	s32 const T = 160;
	CHECK(bust_attack_event(&a, NULL, 1, T, own, other, 132, false, NULL, NULL, &rng) == 0x1005, "the start plays 0x1005");
	CHECK(FX(&a, "self.ball[1].on") && FX(&a, "self.ball[1].pos[1]") == -855 && FX(&a, "self.ball[1].pos[2]") == 0 &&
		FX(&a, "self.ball[1].target[1]") == 713, "the start at the dancer's feet");
	int phase_at[7] = { 0 }, last = 0, frames = 0, landed_sparks = 0, landed_rings = 0;
	for (int f = 1; f < 400 && bust_attack_active(&a); f++) {
		bust_attack_frame(&a, 2, &rng, false, NULL, NULL);
		frames = f;
		if (FX(&a, "self.ball[1].on") && FX(&a, "self.ball[1].phase") != last) {
			last = FX(&a, "self.ball[1].phase");
			if (last < 7) {
				phase_at[last] = f;
			}
			if (last == 5) {
				landed_sparks = sparks(&a); landed_rings = rings(&a);
			}
		}
	}
	/* phase k is reached when the previous one's ticks run out (2 ticks a frame) */
	CHECK(phase_at[1] == T / 4 / 2 && phase_at[2] == phase_at[1] + (T / 4 + T / 8) / 2 && phase_at[3] == phase_at[2] + T / 16 / 2
		&& phase_at[4] == phase_at[3] + T / 8 / 2, "the phases at frames %d %d %d %d", phase_at[1], phase_at[2], phase_at[3], phase_at[4]);
	/* the fall: from (T / 8) * 400 above the target, 400 a frame */
	CHECK(phase_at[5] == phase_at[4] + (T / 8) * 400 / 400, "the landing at frame %d", phase_at[5]);
	CHECK(landed_rings == 1 && landed_sparks == 24, "the landing: %d ring(s), %d flames", landed_rings, landed_sparks);
	CHECK(!bust_attack_active(&a), "all over after %d frames", frames);

	/* the draw (the event takes the art, as the game's does: the effect's sets are written from it) */
	bust_attack_art art;
	memset(&art, 0, sizeof art);
	for (int k = 0; k < 14; k++) {
		art.uv[k][0] = (u8)(32 * (k % 8)); art.uv[k][1] = (u8)(k < 8 ? 0 : 120);
	}
	bust_attack_init(&a, 0, 0);
	bust_attack_event(&a, &art, 1, T, own, other, 132, false, NULL, NULL, &rng);
	bust_attack_quad q[BUST_ATTACK_QUADS];
	for (int f = 0; f < 4; f++) {
		bust_attack_frame(&a, 2, &rng, false, NULL, NULL);   /* the first frame draws it as spawned, size 1 */
	}
	int n = bust_attack_draw(&a, &art, project, project, NULL, q, BUST_ATTACK_QUADS);
	CHECK(n == 1 && q[0].y[2] == q[0].y[3] && q[0].y[0] < q[0].y[2] && q[0].u[1] == q[0].u[0] + 0x1f, "one fireball quad standing on its anchor");

	/* the run-ahead copy (drawing between ticks): its own state, stepped without touching the effect */
	{
		bust_attack next = a;
		bust_effect_copy(&next, &a);
#define BALL "(self.ball[1].left * 1000 + self.ball[1].frame * 7 + self.ball[1].w)"
		s32 const x0 = FX(&a, BALL);
		bust_rng r2 = rng;
		bust_attack_frame(&next, 2, &r2, false, NULL, NULL);
		CHECK(FX(&a, BALL) == x0, "the copy's frame leaves the effect as it was");
		CHECK(FX(&next, BALL) != x0 && bust_attack_active(&next), "the copy steps on its own");
#undef BALL
		bust_attack_quad qn[BUST_ATTACK_QUADS];
		CHECK(bust_attack_draw(&next, &art, project, project, NULL, qn, BUST_ATTACK_QUADS) == n, "the copy draws the next frame's quads");
		bust_effect_free(&next);
	}
	check_copy_over(&a, &rng);

	bust_char_def const *const heat = bust_content_character("HEAT");
	CHECK(heat && heat->attack_tex == 5 && heat->attack_origin[0] == 0 && heat->attack_origin[1] == 0, "HEAT's effect texture: entry 5 at a page origin");

	printf("test: HEAT's attack clip in a battle\n");
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	bust_scene_init(&sc);
	static bust_battle_state b;
	bust_battle_start(&b, as, 7, 0, 1, 2);
	static bust_battle_setup st;
	bust_setup_init(&st, as, r, &sc);
	CHECK(bust_setup_load_round(&st, &b) && st.attack_tex[0], "the round loads HEAT's effect texture");
	for (int t = 0; t < 50; t++) {
		bust_battle_tick(&b);
	}
	b.dancer[0].clip = 63;
	b.dancer[0].looping = false;
	b.dancer[0].start_tick = b.clock.tick;
	b.dancer[0].length = 200; b.dancer[0].direct = false;
	bool started = false;
	for (int t = 0; t < 40; t++) {
		if (started) {
			break;
		}
		bust_battle_tick(&b); bust_setup_pose_dancers(&st, &b); started = FX(&st.attack[0], "self.ball[1].on");
	}
	CHECK(started, "the clip's event starts the fireball");
	s32 const bt = FX(&st.attack[0], "self.ball[1].t");
	CHECK(bt > 150 && bt <= 200, "its timer is the clip's ticks left (%d)", bt);
	/* the fireball on screen: a frame with the effects against one without, once it is bright */
	for (int t = 0; t < 400 && FX(&st.attack[0], "self.ball[1].on") && FX(&st.attack[0], "self.ball[1].phase") < 1; t++) {
		bust_battle_tick(&b); bust_setup_pose_dancers(&st, &b);
	}
	bust_setup_step_camera(&st, 600);
	bust_setup_pose_dancers(&st, &b);
	static u32 plain[512 * 256];
	bust_gfx_begin(r, 0);
	bust_scene_render(&sc, r);
	bust_gfx_end(r);
	memcpy(plain, bust_gfx_pixels(r), sizeof plain);
	bust_gfx_begin(r, 0);
	bust_scene_render(&sc, r);
	bust_setup_draw_attacks(&st, r, &b);
	bust_gfx_end(r);
	u32 const *px = bust_gfx_pixels(r);
	int lit = 0;
	for (int i = 0; i < 512 * 256; i++) {
		lit += (px[i] & 0xffffff) != (plain[i] & 0xffffff);
	}
	printf("  pixels the fireball changes (phase %d): %d\n", FX(&st.attack[0], "self.ball[1].phase"), lit);
	CHECK(lit > 0, "the fireball draws");
	bust_setup_free(&st);

	printf("test: STRI's lightning\n");
	static bust_battle_state b2;
	bust_battle_start(&b2, as, 7, 1, 1, 2);
	static bust_battle_setup s2;
	static bust_scene sc2;
	bust_scene_init(&sc2);
	bust_setup_init(&s2, as, r, &sc2);
	CHECK(bust_setup_load_round(&s2, &b2) && s2.attack_tex[0], "the round loads STRI's effect texture");
	for (int t = 0; t < 50; t++) {
		bust_battle_tick(&b2); bust_setup_pose_dancers(&s2, &b2);
	}
	b2.dancer[0].clip = 63;
	b2.dancer[0].looping = false;
	b2.dancer[0].start_tick = b2.clock.tick;
	b2.dancer[0].length = 200; b2.dancer[0].direct = false;
	int beams = 0, bolts = 0, lit2 = 0;
	bool long_beam = false;
	for (int t = 0; t < 220; t++) {
		bust_battle_tick(&b2);
		bust_setup_pose_dancers(&s2, &b2);
		if (FX(&s2.attack[0], "(function() for _, b in ipairs(self.beam) do if b.state == 1 and b.age == 0 then local d = 0 "
			"for c = 1, 3 do d = d + (b.b[c] - b.a[c]) ^ 2 end if d > 500 * 500 then return true end end end return false end)()")) {
			long_beam = true;
		}
		{ static int last_next = 0; s32 const bn = FX(&s2.attack[0], "self.bolt_next - 1"); bolts += (bn - last_next + 40) % 40; last_next = bn; }
		s32 const beam_next = FX(&s2.attack[0], "self.beam_next - 1");
		if (beam_next != beams % 20) {
			beams = beam_next;
		}
		if (!lit2 && bust_attack_active(&s2.attack[0])) {
			bust_setup_step_camera(&s2, 600);
			bust_gfx_begin(r, 0);
			bust_scene_render(&sc2, r);
			bust_gfx_end(r);
			memcpy(plain, bust_gfx_pixels(r), sizeof plain);
			bust_gfx_begin(r, 0);
			bust_scene_render(&sc2, r);
			bust_setup_draw_attacks(&s2, r, &b2);
			bust_gfx_end(r);
			u32 const *const p2 = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				lit2 += (p2[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
		}
	}
	printf("  beams %d, sparks %d, pixels %d\n", beams, bolts, lit2);
	CHECK(beams == 10, "five events, two beams each (%d)", beams);
	CHECK(long_beam, "the beams run out of the hands (the nodes' offsets)");
	CHECK(bolts == 30, "three sparks at the opponent as each beam ends (%d)", bolts);
	CHECK(lit2 > 0, "the lightning draws");
	bust_setup_free(&s2);

	printf("test: FRIE's orb\n");
	static bust_battle_state b3;
	bust_battle_start(&b3, as, 7, 2, 1, 0);
	static bust_battle_setup s3;
	static bust_scene sc3;
	bust_scene_init(&sc3);
	bust_setup_init(&s3, as, r, &sc3);
	CHECK(bust_setup_load_round(&s3, &b3) && s3.attack_tex[0], "the round loads FRIE's effect texture");
	for (int t = 0; t < 50; t++) {
		bust_battle_tick(&b3); bust_setup_pose_dancers(&s3, &b3);
	}
	b3.dancer[0].clip = 63;
	b3.dancer[0].looping = false;
	b3.dancer[0].start_tick = b3.clock.tick;
	b3.dancer[0].length = 120; b3.dancer[0].direct = false;   /* both events (frames 45 and 95 of 318) before the battle's next command */
	bool summoned = false, thrown = false, arrived = false, ended = false;
	int lit3 = 0;
	bust_attack const *const o = &s3.attack[0];
	for (int t = 0; t < 700; t++) {
		if (ended) {
			break;
		}
		bust_battle_tick(&b3);
		bust_setup_pose_dancers(&s3, &b3);
		bool const on = FX(o, "self.on");
		int mode = FX(o, "self.mode");
		if (on && mode == 1) {
			summoned = true;
		}
		if (on && mode == 3) {
			thrown = true;
		}
		if (on && mode == 3 && FX(o, "self.t") == 0x400) {
			s32 const *const op = b3.dancer[1].pos;
			if (!arrived) {
				printf("  at (%d %d %d), the other + (0 300 300) = (%d %d %d)\n", FX(o, "self.pos[1]"), FX(o, "self.pos[2]"),
					FX(o, "self.pos[3]"), op[0], op[1] + 300, op[2] + 300);
			}
			arrived = true;
		}
		if (thrown && !on) {
			ended = true;
		}
		if (summoned && !lit3 && FX(o, "#self.draws")) {
			bust_setup_step_camera(&s3, 600);
			bust_gfx_begin(r, 0); bust_scene_render(&sc3, r); bust_gfx_end(r);
			memcpy(plain, bust_gfx_pixels(r), sizeof plain);
			bust_gfx_begin(r, 0); bust_scene_render(&sc3, r); bust_setup_draw_attacks(&s3, r, &b3); bust_gfx_end(r);
			u32 const *const p3 = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				lit3 += (p3[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
		}
	}
	s32 const abr_bits = FX(o, "self.abr_bits");
	printf("  pixels %d, ABR bits %d\n", lit3, abr_bits);
	CHECK(summoned && thrown && arrived && ended, "summoned %d, thrown %d, arrived %d, ended %d", summoned, thrown, arrived, ended);
	CHECK(abr_bits == 3, "the end's draws leave ABR 3 in the descriptor (%d)", abr_bits);
	CHECK(lit3 > 0, "the orb draws");
	bust_setup_free(&s3);

	printf("test: KERY's stars\n");
	static bust_battle_state b4;
	bust_battle_start(&b4, as, 7, 4, 1, 0);
	static bust_battle_setup s4;
	static bust_scene sc4;
	bust_scene_init(&sc4);
	bust_setup_init(&s4, as, r, &sc4);
	CHECK(bust_setup_load_round(&s4, &b4) && s4.attack_tex[0] && s4.attack_art[0].common, "the round loads the shared sheet for KERY");
	for (int t = 0; t < 50; t++) {
		bust_battle_tick(&b4); bust_setup_pose_dancers(&s4, &b4);
	}
	b4.dancer[0].clip = 63;
	b4.dancer[0].looping = false;
	b4.dancer[0].start_tick = b4.clock.tick;
	b4.dancer[0].length = 120; b4.dancer[0].direct = false;
	int max_count = 0, lit4 = 0;
	bool thrown4 = false, near_hand = false;
	for (int t = 0; t < 400; t++) {
		bust_battle_tick(&b4);
		bust_setup_pose_dancers(&s4, &b4);
		bust_attack const *const ka = &s4.attack[0];
		if (FX(ka, "self.count") > max_count) {
			max_count = FX(ka, "self.count");
		}
		if (FX(ka, "self.mode") == 1) {
			thrown4 = true;
		}
		if (FX(ka, "self.mode") == 0 && FX(ka, "self.on") && FX(ka, "self.count") >= 2) {
			vec3 h;
			int node = sc4.actors[0].hand_alt[19] ? sc4.actors[0].hand_alt[19] : 20;
			if (bust_scene_node_point(&sc4, 0, node, v3(0, 0, 0), &h)) {
				f32 const dx = (f32)FX(ka, "self.star[1].pos[1]") - h.x, dy = (f32)FX(ka, "self.star[1].pos[2]") - h.y, dz = (f32)FX(ka, "self.star[1].pos[3]") - h.z;
				if (dx * dx + dy * dy + dz * dz < 600.0f * 600.0f) {
					near_hand = true;
				}
			}
		}
		if (!lit4 && FX(ka, "self.on") && FX(ka, "self.count") >= 3) {
			bust_setup_step_camera(&s4, 600);
			bust_gfx_begin(r, 0); bust_scene_render(&sc4, r); bust_gfx_end(r);
			memcpy(plain, bust_gfx_pixels(r), sizeof plain);
			bust_gfx_begin(r, 0); bust_scene_render(&sc4, r); bust_setup_draw_attacks(&s4, r, &b4); bust_gfx_end(r);
			u32 const *const p4 = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				lit4 += (p4[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
		}
	}
	printf("  stars %d, arrived %d, pixels %d\n", max_count, FX(&s4.attack[0], "self.arrived"), lit4);
	CHECK(max_count == 6, "six stars (%d)", max_count);
	CHECK(near_hand, "the stars gather at the left hand");
	CHECK(thrown4 && FX(&s4.attack[0], "self.arrived") > 0 && !FX(&s4.attack[0], "self.on"), "thrown and landed");
	CHECK(lit4 > 0, "the stars draw");
	bust_setup_free(&s4);

	printf("test: PINK's cards\n");
	static bust_battle_state b5;
	bust_battle_start(&b5, as, 7, 6, 1, 0);
	static bust_battle_setup s5;
	static bust_scene sc5;
	bust_scene_init(&sc5);
	bust_setup_init(&s5, as, r, &sc5);
	CHECK(bust_setup_load_round(&s5, &b5) && s5.attack_tex[0], "the round loads PINK's effect texture");
	for (int t = 0; t < 50; t++) {
		bust_battle_tick(&b5); bust_setup_pose_dancers(&s5, &b5);
	}
	b5.dancer[0].clip = 63;
	b5.dancer[0].looping = false;
	b5.dancer[0].start_tick = b5.clock.tick;
	b5.dancer[0].length = 120; b5.dancer[0].direct = false;
	bool held = false, dealt = false, rested = false, gone = false;
	int lit5 = 0;
	for (int t = 0; t < 600; t++) {
		if (gone) {
			break;
		}
		bust_battle_tick(&b5);
		bust_setup_pose_dancers(&s5, &b5);
		bust_attack const *const pa = &s5.attack[0];
#define CARD(k, f) FX(pa, "self.hands[self.slot + 1].card[" #k "]." f)
		if (CARD(1, "active") && CARD(1, "mode") == 0) {
			held = true;
		}
		if (CARD(2, "active") && CARD(3, "active") && CARD(1, "mode") >= 2) {
			dealt = true;
		}
		if (CARD(1, "mode") == 3) {
			rested = true;
		}
		if (dealt && !FX(pa, "self.on")) {
			gone = true;
		}
#undef CARD
		if (rested && !lit5) {
			bust_setup_step_camera(&s5, 600);
			bust_gfx_begin(r, 0); bust_scene_render(&sc5, r); bust_gfx_end(r);
			memcpy(plain, bust_gfx_pixels(r), sizeof plain);
			bust_gfx_begin(r, 0); bust_scene_render(&sc5, r); bust_setup_draw_attacks(&s5, r, &b5); bust_gfx_end(r);
			u32 const *const p5 = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				lit5 += (p5[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
		}
	}
	printf("  pixels %d\n", lit5);
	CHECK(held && dealt && rested && gone, "held %d, dealt %d, rested %d, gone %d", held, dealt, rested, gone);
	CHECK(lit5 > 0, "the cards draw");
	bust_setup_free(&s5);

	printf("test: HIRO's flash\n");
	static bust_battle_state b6;
	bust_battle_start(&b6, as, 7, 8, 1, 0);
	static bust_battle_setup s6;
	static bust_scene sc6;
	bust_scene_init(&sc6);
	bust_setup_init(&s6, as, r, &sc6);
	CHECK(bust_setup_load_round(&s6, &b6) && s6.attack_tex[0], "the round loads HIRO's effect texture");
	for (int t = 0; t < 50; t++) {
		bust_battle_tick(&b6); bust_setup_pose_dancers(&s6, &b6);
	}
	b6.dancer[0].clip = 63;
	b6.dancer[0].looping = false;
	b6.dancer[0].start_tick = b6.clock.tick;
	b6.dancer[0].length = 120; b6.dancer[0].direct = false;
	int seen = 0, lit6 = 0;
	bool ended6 = false;
	for (int t = 0; t < 600; t++) {
		if (ended6) {
			break;
		}
		bust_battle_tick(&b6);
		bust_setup_pose_dancers(&s6, &b6);
		bust_attack const *const f = &s6.attack[0];
		bool const fon = FX(f, "self.flash[1].on");
		int const fphase = FX(f, "self.flash[1].phase");
		if (fon) {
			seen |= 1 << fphase;
		}
		if (seen & (1 << 4) && !fon) {
			ended6 = true;
		}
		if (fon && fphase == 3 && !lit6) {
			bust_setup_step_camera(&s6, 600);
			bust_gfx_begin(r, 0); bust_scene_render(&sc6, r); bust_gfx_end(r);
			memcpy(plain, bust_gfx_pixels(r), sizeof plain);
			bust_gfx_begin(r, 0); bust_scene_render(&sc6, r); bust_setup_draw_attacks(&s6, r, &b6); bust_gfx_end(r);
			u32 const *const p6 = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				lit6 += (p6[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
		}
	}
	printf("  phases seen %#x, photo pixels %d\n", seen, lit6);
	CHECK((seen & 0x1d) == 0x1d && ended6, "held, flown, the photo, its fall, ended (%#x)", seen);
	CHECK(lit6 > 2000, "the photo draws (%d)", lit6);
	bust_setup_free(&s6);

	/* Under the smooth types (ARCHITECTURE.md "The frame rate") the flash held at the hand stays on the drawn hand: the
	 * quad's centre less the hand's point on the screen, from a draw to the next, with the projection that keeps parts of
	 * a pixel. Drawn on every tick, then four times a tick between them. */
	printf("test: HIRO's flash at the hand under the smooth types\n");
	for (int mode = 0; mode < 2; mode++) {
		static bust_battle_state bq;
		bust_battle_start(&bq, as, 7, 8, 1, 0);
		static bust_battle_setup sq;
		static bust_scene scq;
		bust_scene_init(&scq);
		bust_setup_init(&sq, as, r, &scq);
		CHECK(bust_setup_load_round(&sq, &bq), "the HIRO round loads");
		bust_projection_destroy(&scq.projection);
		scq.projection = bust_projection_enhanced();
		scq.smooth_props = true;
		bq.render_smooth = true;
		for (int t = 0; t < 50; t++) {
			bust_battle_tick(&bq); bust_setup_pose_dancers(&sq, &bq);
		}
		bust_setup_step_camera(&sq, 600);
		bq.dancer[0].clip = 63;
		bq.dancer[0].looping = false;
		bq.dancer[0].start_tick = bq.clock.tick;
		bq.dancer[0].length = 120; bq.dancer[0].direct = false;
		int const per_tick = mode ? 4 : 1;
		int node = -1, draws = 0;
		bool have = false;
		f64 prev_x = 0, prev_y = 0, worst = 0, sum = 0, hand_move = 0, hx0 = 0, hy0 = 0;
		for (int t = 0; t < 200; t++) {
			bust_battle_tick(&bq);
			for (int k = 0; k < per_tick; k++) {
				bq.render_sub = mode ? ((f32)k + 0.5f) / (f32)per_tick : 0.0f;
				scq.draw_sub = bq.render_sub;
				bust_setup_pose_dancers(&sq, &bq);
				bust_attack const *f = &sq.attack[0];
				/* held at the hand in this frame and in the next (the frame it is let go it leaves for the camera) */
				if (!FX(f, "self.flash[1].on") || FX(f, "self.flash[1].phase") != 0 || !sq.attack_next_ok[0]
					|| FX(&sq.attack_next[0], "self.flash[1].phase") != 0) {
					have = false; continue;
				}
				if (node < 0) {   /* the hand's node: the one whose point 5000 down its y the flash stands on, read on a tick */
					if (mode) {
						bq.render_sub = 0.0f; scq.draw_sub = 0.0f; bust_setup_pose_dancers(&sq, &bq);
					}
					f32 const fx = (f32)FX(f, "self.flash[1].pos[1] // 4096"), fy = (f32)FX(f, "self.flash[1].pos[2] // 4096"),
						fz = (f32)FX(f, "self.flash[1].pos[3] // 4096");
					f32 best = 1e9f;
					for (int nd = 0; nd < scq.actors[0].mesh.node_count; nd++) {
						vec3 w;
						if (!bust_scene_node_point(&scq, 0, nd, v3(0.0f, -5000.0f, 0.0f), &w)) {
							continue;
						}
						f32 const d = fabsf(w.x - fx) + fabsf(w.y - fy) + fabsf(w.z - fz);
						if (d < best) {
							best = d; node = nd;
						}
					}
					if (!mode) {
						printf("  the hand is node %d (the flash %.1f units from its point)\n", node, (double)best);
					}
					CHECK(best < 40.0f, "the flash stands on a node's point (%.1f units)", (double)best);
					continue;
				}
				bust_gfx_begin(r, 0);
				bust_gfx_set_group(r, BUST_GROUP_EFFECTS);
				bust_setup_draw_attacks(&sq, r, &bq);
				bust_gfx_set_group(r, BUST_GROUP_NONE);
				bust_gfx_end(r);
				bust_gfx_measure m;
				vec3 w;
				bust_projected pr;
				/* the quad's corners stand around the point 1000 further down the node's y (photo.lua's FLASH) */
				if (!bust_gfx_measured(r, BUST_GROUP_EFFECTS, &m) || m.count != 4
					|| !bust_scene_node_point(&scq, 0, node, v3(0.0f, -6000.0f, 0.0f), &w)) {
					have = false; continue;
				}
				scq.projection.project(&scq.projection, &scq.cam.view, w, &pr, scq.projection.user);
				f64 const dx = m.sx / 4.0 - (f64)pr.x, dy = m.sy / 4.0 - (f64)pr.y;
				if (have) {
					f64 const step = sqrt((dx - prev_x) * (dx - prev_x) + (dy - prev_y) * (dy - prev_y));
					if (step > worst) {
						worst = step;
					}
					sum += step;
					hand_move += sqrt(((f64)pr.x - hx0) * ((f64)pr.x - hx0) + ((f64)pr.y - hy0) * ((f64)pr.y - hy0));
					draws++;
				}
				prev_x = dx; prev_y = dy; hx0 = pr.x; hy0 = pr.y;
				have = true;
			}
			bq.render_sub = 0.0f;
			scq.draw_sub = 0.0f;
		}
		printf("  %s: %d draws, the hand moves %.2f pixels a draw, the flash against it %.3f (worst %.2f)\n",
			mode ? "four draws a tick" : "a draw a tick", draws, draws ? hand_move / draws : 0.0, draws ? sum / draws : 0.0, worst);
		CHECK(draws > 40, "the held flash was drawn (%d draws)", draws);
		/* on the ticks the look ahead is the tick's own frame; between them the walk's two straight parts leave a fast
		 * swing's curve by under a pixel (kept on the game frame's place the flash stepped 5 pixels back and forth) */
		CHECK(worst < (mode ? 1.5 : 0.5) && sum / (draws ? draws : 1) < 0.2, "the flash stays on the drawn hand (%.3f a draw, worst %.2f pixels)",
			draws ? sum / draws : 0.0, worst);
		bust_setup_free(&sq);
	}

	printf("test: PET's rain\n");
	static bust_battle_state b7;
	bust_battle_start(&b7, as, 7, 12, 1, 0);
	static bust_battle_setup s7;
	static bust_scene sc7;
	bust_scene_init(&sc7);
	bust_setup_init(&s7, as, r, &sc7);
	CHECK(bust_setup_load_round(&s7, &b7) && s7.attack_tex[0], "the round loads PET's effect texture");
	for (int t = 0; t < 50; t++) {
		bust_battle_tick(&b7); bust_setup_pose_dancers(&s7, &b7);
	}
	b7.dancer[0].clip = 63;
	b7.dancer[0].looping = false;
	b7.dancer[0].start_tick = b7.clock.tick;
	b7.dancer[0].length = 120; b7.dancer[0].direct = false;
	int max_drops = 0, lit7 = 0;
	bool rained = false, over = false;
	for (int t = 0; t < 900; t++) {
		if (over) {
			break;
		}
		bust_battle_tick(&b7);
		bust_setup_pose_dancers(&s7, &b7);
		bust_attack const *const pa = &s7.attack[0];
		int act = 0;
		act = FX(pa, "(function() local n = 0 for _, r in ipairs(self.rain) do for _, d in ipairs(r.drop) do "
			"if d.active and r.elapsed >= r.t - 0x18 then n = n + 1 end end end return n end)()");
		if (act > max_drops) {
			max_drops = act;
		}
		if (FX(pa, "self.on")) {
			rained = true;
		}
		if (rained && !FX(pa, "self.on")) {
			over = true;
		}
		if (act >= 3 && !lit7) {
			bust_setup_step_camera(&s7, 600);
			bust_gfx_begin(r, 0); bust_scene_render(&sc7, r); bust_gfx_end(r);
			memcpy(plain, bust_gfx_pixels(r), sizeof plain);
			bust_gfx_begin(r, 0); bust_scene_render(&sc7, r); bust_setup_draw_attacks(&s7, r, &b7); bust_gfx_end(r);
			u32 const *const p7 = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				lit7 += (p7[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
		}
	}
	printf("  drops at once %d, pixels %d\n", max_drops, lit7);
	CHECK(rained && over && max_drops >= 3, "the rain fell and ended (%d at once)", max_drops);
	CHECK(lit7 > 0, "the drops draw");
	bust_setup_free(&s7);

	printf("test: SYOW's rain\n");
	static bust_battle_state b17;
	bust_battle_start(&b17, as, 7, 5, 1, 0);
	static bust_battle_setup s17;
	static bust_scene sc17;
	bust_scene_init(&sc17);
	bust_setup_init(&s17, as, r, &sc17);
	CHECK(bust_setup_load_round(&s17, &b17) && s17.attack_tex[0], "the round loads SYOW's effect texture");
	for (int t = 0; t < 50; t++) {
		bust_battle_tick(&b17); bust_setup_pose_dancers(&s17, &b17);
	}
	b17.dancer[0].clip = 63;
	b17.dancer[0].looping = false;
	b17.dancer[0].start_tick = b17.clock.tick;
	b17.dancer[0].length = 120; b17.dancer[0].direct = false;
	int smax_drops = 0, slit7 = 0;
	bool srained = false, syover = false;
	for (int t = 0; t < 900; t++) {
		if (syover) {
			break;
		}
		bust_battle_tick(&b17);
		bust_setup_pose_dancers(&s17, &b17);
		bust_attack const *const spa = &s17.attack[0];
		int act = 0;
		act = FX(spa, "(function() local n = 0 for _, r in ipairs(self.rain) do for _, d in ipairs(r.drop) do "
			"if d.active and r.elapsed >= r.t - 0x18 then n = n + 1 end end end return n end)()");
		if (act > smax_drops) {
			smax_drops = act;
		}
		if (FX(spa, "self.on")) {
			srained = true;
		}
		if (srained && !FX(spa, "self.on")) {
			syover = true;
		}
		if (act >= 3 && !slit7) {
			bust_setup_step_camera(&s17, 600);
			bust_gfx_begin(r, 0); bust_scene_render(&sc17, r); bust_gfx_end(r);
			memcpy(plain, bust_gfx_pixels(r), sizeof plain);
			bust_gfx_begin(r, 0); bust_scene_render(&sc17, r); bust_setup_draw_attacks(&s17, r, &b17); bust_gfx_end(r);
			u32 const *const sp7 = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				slit7 += (sp7[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
		}
	}
	printf("  drops at once %d, pixels %d\n", smax_drops, slit7);
	CHECK(srained && syover && smax_drops >= 3, "the rain fell and ended (%d at once)", smax_drops);
	CHECK(slit7 > 0, "the drops draw");
	bust_setup_free(&s17);

	printf("test: ROBO's shots, cage and sparks\n");
	static bust_battle_state b8;
	bust_battle_start(&b8, as, 7, 11, 1, 0);
	static bust_battle_setup setup8;
	static bust_scene sc8;
	bust_scene_init(&sc8);
	bust_setup_init(&setup8, as, r, &sc8);
	CHECK(bust_setup_load_round(&setup8, &b8) && setup8.attack_tex[0], "the round loads ROBO's effect texture");
	CHECK(setup8.attack_art[0].vec[0][0] == 0 && setup8.attack_art[0].vec[0][1] == 200 && setup8.attack_art[0].vec[0][2] == 320,
		"the shots start at the head node's (0, 200, 320), a VECTOR (%d %d %d)", setup8.attack_art[0].vec[0][0],
		setup8.attack_art[0].vec[0][1], setup8.attack_art[0].vec[0][2]);
	for (int t = 0; t < 50; t++) {
		bust_battle_tick(&b8); bust_setup_pose_dancers(&setup8, &b8);
	}
	b8.dancer[0].clip = 63;
	b8.dancer[0].looping = false;
	b8.dancer[0].start_tick = b8.clock.tick;
	b8.dancer[0].length = 160; b8.dancer[0].direct = false;
	int rseen[5] = { 0 }, lit8[4] = { 0 }, max_shots = 0;
	for (int t = 0; t < 900; t++) {
		b8.ctx.ps[1].flags |= 0x80;    /* the opponent winds up: the attack lands */
		b8.ctx.ps[1].countdown = 99;
		bust_battle_tick(&b8);
		bust_setup_pose_dancers(&setup8, &b8);
		bust_attack const *const ra = &setup8.attack[0];
		int const rphase = FX(ra, "self.phase"), rdrawn = FX(ra, "self.drawn"), rcount = FX(ra, "self.count"), rfirst = FX(ra, "self.first");
		if (FX(ra, "self.on") && rphase >= 1 && rphase <= 4) {
			rseen[rphase]++;
		}
		if (rcount - rfirst > max_shots) {
			max_shots = rcount - rfirst;
		}
		if (rdrawn >= 1 && rdrawn <= 3 && !lit8[rdrawn] && (rdrawn != 1 || rcount >= 4)) {
			bust_setup_step_camera(&setup8, 600);
			bust_gfx_begin(r, 0); bust_scene_render(&sc8, r); bust_gfx_end(r);
			memcpy(plain, bust_gfx_pixels(r), sizeof plain);
			bust_gfx_begin(r, 0); bust_scene_render(&sc8, r); bust_setup_draw_attacks(&setup8, r, &b8); bust_gfx_end(r);
			u32 const *const p8 = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				lit8[rdrawn] += (p8[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
		}
		if (rseen[4]) {
			break;
		}
	}
	printf("  ticks in phase 1..4: %d %d %d %d, shots at once %d, pixels %d %d %d\n", rseen[1], rseen[2], rseen[3], rseen[4], max_shots, lit8[1], lit8[2], lit8[3]);
	CHECK(rseen[1] && rseen[2] && rseen[3] && rseen[4] && max_shots >= 4, "the shots flew, the cage rose and the sparks ran out");
	CHECK(lit8[1] > 0 && lit8[2] > 0 && lit8[3] > 0, "the shots, the cage and a spark draw");
	b8.ctx.ps[1].flags &= (u16)~0x80;
	bust_setup_free(&setup8);

	printf("test: GAS's prop falls on the opponent\n");
	static bust_battle_state b9;
	bust_battle_start(&b9, as, 7, 9, 1, 0);
	static bust_battle_setup s9;
	static bust_scene sc9;
	bust_scene_init(&sc9);
	bust_setup_init(&s9, as, r, &sc9);
	CHECK(bust_setup_load_round(&s9, &b9) && s9.attack_tex[0], "the round loads GAS's effect texture");
	CHECK(sc9.actors[0].prop.node_count > 0, "GAS's prop mesh loads (%d nodes)", sc9.actors[0].prop.node_count);
	CHECK(s9.attack_art[0].tab[0] > 0 && s9.attack_art[0].tab[12] > 0, "the prop heights come from the overlay (%d .. %d)", s9.attack_art[0].tab[0], s9.attack_art[0].tab[12]);
	for (int t = 0; t < 50; t++) {
		bust_battle_tick(&b9); bust_setup_pose_dancers(&s9, &b9);
	}
	b9.dancer[0].clip = 63;
	b9.dancer[0].looping = false;
	b9.dancer[0].start_tick = b9.clock.tick;
	b9.dancer[0].length = 160; b9.dancer[0].direct = false;
	int prop_px = 0, ring_px = 0, bub_px = 0, fell = 0;
	bool landed = false, over9 = false, began = false, pinned = false;
	for (int t = 0; t < 900; t++) {
		if (over9) {
			break;
		}
		b9.ctx.ps[1].flags |= 0x80;
		b9.ctx.ps[1].countdown = t >= 400 ? 0 : 99;
		bust_battle_tick(&b9);
		bust_setup_pose_dancers(&s9, &b9);
		bust_attack const *g = &s9.attack[0];
		bool gon = FX(g, "self.on"), glanded = FX(g, "self.rec[1].landed");
		if (gon) {
			began = true;
		}
		if (began && !gon) {
			over9 = true;
		}
		if (sc9.actors[0].prop_on && !glanded) {
			fell++;
		}
		if (glanded && !landed) {
			pinned = b9.dancer[1].follow_radius == 0x7fffffff || pinned;
		}
		if (glanded) {
			landed = true;
			if (b9.dancer[1].follow_radius == 0x7fffffff) {
				pinned = true;
			}
		}
		int *slot = sc9.actors[0].prop_on && !glanded && !prop_px && FX(g, "self.rec[1].y") < FX(g, "self.rec[1].base") + 0x800 ? &prop_px
			: FX(g, "self.rec[1].drew_ring") && !ring_px ? &ring_px
			: FX(g, "self.rec[1].drew_bubbles") && FX(g, "self.rec[1].bub_count") >= 3 && !bub_px ? &bub_px : NULL;
		if (slot) {
			bust_setup_step_camera(&s9, 600);
			bool const keep = sc9.actors[0].prop_on;
			sc9.actors[0].prop_on = false;
			bust_gfx_begin(r, 0); bust_scene_render(&sc9, r); bust_gfx_end(r);
			memcpy(plain, bust_gfx_pixels(r), sizeof plain);
			sc9.actors[0].prop_on = keep;
			bust_gfx_begin(r, 0); bust_scene_render(&sc9, r);
			if (slot != &prop_px) {
				bust_setup_draw_attacks(&s9, r, &b9);
			}
			bust_gfx_end(r);
			u32 const *const p9 = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				*slot += (p9[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
			if (!*slot) {
				*slot = -1;
			}
		}
	}
	printf("  fell %d ticks, pixels: prop %d ring %d bubbles %d\n", fell, prop_px, ring_px, bub_px);
	CHECK(landed && over9 && fell > 0, "the prop fell, landed and the attack ended with the countdown");
	CHECK(prop_px > 0 && ring_px > 0 && bub_px > 0, "the prop, the ring and the bubbles draw");
	for (int t = 0; t < 4; t++) {
		bust_battle_tick(&b9); bust_setup_pose_dancers(&s9, &b9);
	}
	CHECK(!sc9.actors[0].prop_on, "the prop is gone after the attack");
	CHECK(pinned && b9.dancer[1].follow_radius == b9.dancer[1].follow_radius2, "the landed prop pinned the opponent, the end let it go");
	bust_setup_free(&s9);

	printf("test: KITY throws her prop and it comes back\n");
	static bust_battle_state b10;
	bust_battle_start(&b10, as, 7, 7, 1, 0);
	static bust_battle_setup s10;
	static bust_scene sc10;
	bust_scene_init(&sc10);
	bust_setup_init(&s10, as, r, &sc10);
	CHECK(bust_setup_load_round(&s10, &b10) && s10.attack_tex[0] && sc10.actors[0].prop.node_count > 0, "the round loads KITY's prop");
	for (int t = 0; t < 50; t++) {
		bust_battle_tick(&b10); bust_setup_pose_dancers(&s10, &b10);
	}
	b10.dancer[0].clip = 63;
	b10.dancer[0].looping = false;
	b10.dancer[0].start_tick = b10.clock.tick;
	b10.dancer[0].length = 200; b10.dancer[0].direct = false;
	u32 const kst = b10.clock.tick;
	int kprop = 0, kglow = 0;
	s32 near = 1 << 30, far0 = 0;
	bool kbegan = false, kover = false;
	for (int t = 0; t < 900; t++) {
		if (kover) {
			break;
		}
		if (!kbegan) {   /* the rules would cut the clip before its event: hold it */
			b10.dancer[0].clip = 63;
			b10.dancer[0].looping = false;
			b10.dancer[0].start_tick = kst;
			b10.dancer[0].length = 200; b10.dancer[0].direct = false;
		}
		bust_battle_tick(&b10);
		bust_setup_pose_dancers(&s10, &b10);
		bust_attack const *k = &s10.attack[0];
		bool const kon = FX(k, "self.on");
		s32 const kdx = FX(k, "self.target[1] - self.pos[1]");
		if (kon && !kbegan) {
			kbegan = true; far0 = abs(kdx);
		}
		if (kbegan && !kon) {
			kover = true;
		}
		if (kon) {
			s32 const d = abs(kdx);
			if (d < near) {
				near = d;
			}
		}
		if (FX(k, "self.drew") && FX(k, "self.phase") > 0x300 && !kprop) {
			bust_setup_step_camera(&s10, 600);
			bool const keep = sc10.actors[0].prop_on;
			sc10.actors[0].prop_on = false;
			bust_gfx_begin(r, 0); bust_scene_render(&sc10, r); bust_gfx_end(r);
			memcpy(plain, bust_gfx_pixels(r), sizeof plain);
			sc10.actors[0].prop_on = keep;
			bust_gfx_begin(r, 0); bust_scene_render(&sc10, r); bust_gfx_end(r);
			u32 const *pk = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				kprop += (pk[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
			memcpy(plain, pk, sizeof plain);
			bust_gfx_begin(r, 0); bust_scene_render(&sc10, r); bust_setup_draw_attacks(&s10, r, &b10); bust_gfx_end(r);
			pk = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				kglow += (pk[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
			if (!kprop) {
				kprop = -1;
			}
		}
	}
	printf("  x distance to the target: start %d, nearest %d; pixels: prop %d glow %d\n", (int)far0, (int)near, kprop, kglow);
	CHECK(kbegan && kover && near < far0 / 4, "the prop reached the opponent and the throw ended");
	CHECK(kprop > 0 && kglow > 0, "the prop and its glow draw");
	bust_setup_free(&s10);

	printf("test: the eye blink copies the eye cells over the face\n");
	{
		static bust_battle_state bb;
		bust_battle_start(&bb, as, 7, 3, 1, 0);
		static bust_battle_setup sb;
		static bust_scene scb;
		bust_scene_init(&scb);
		bust_setup_init(&sb, as, r, &scb);
		CHECK(bust_setup_load_round(&sb, &bb), "the HAM round loads");
		bust_char_def const *const cd = bust_content_character("HAM");
		CHECK(cd && cd->blink_count >= 3, "HAM's blink copies come from the overlay (%d)", cd ? cd->blink_count : 0);
		bust_texture const *at = bust_gfx_texture(r, scb.actors[0].texture);
		static u8 open_px[256 * 256];
		CHECK(at && at->index && at->w * at->h <= sizeof open_px, "the atlas is indexed");
		memcpy(open_px, at->index, at->w * at->h);
		int shut_diff = -1, open_diff = -1, frames_seen = 0;
		for (int t = 0; t < 6000; t++) {
			if (open_diff >= 0) {
				break;
			}
			bust_battle_tick(&bb);
			bust_setup_pose_dancers(&sb, &bb);
			at = bust_gfx_texture(r, scb.actors[0].texture);
			if (sb.blink_cell[0][0] == 2 && shut_diff < 0) {
				shut_diff = 0;
				for (u32 i = 0; i < at->w * at->h; i++) {
					shut_diff += at->index[i] != open_px[i];
				}
				frames_seen = 1;
			}
			if (frames_seen && sb.blink_state[0][0] == 0) {
				open_diff = 0;
				for (u32 i = 0; i < at->w * at->h; i++) {
					open_diff += at->index[i] != open_px[i];
				}
			}
		}
		printf("  texels changed shut %d, after %d\n", shut_diff, open_diff);
		CHECK(shut_diff > 0 && shut_diff <= 64 * 112 && open_diff == 0, "the shut eyes change the face and the open ones restore it");
		bust_setup_free(&sb);
	}

	printf("test: HIRO's palette row at the round's start\n");
	{
		static bust_battle_state bp;
		bust_battle_start(&bp, as, 7, 8, 1, 0);
		static bust_battle_setup sp;
		static bust_scene scp;
		bust_scene_init(&scp);
		bust_setup_init(&sp, as, r, &scp);
		CHECK(bust_setup_load_round(&sp, &bp), "the HIRO round loads");
		bust_char_def const *const cd = bust_content_character("HIRO");
		CHECK(cd && cd->palette_copy_count == 1 && cd->palette_copies[0][1] == 10 && cd->palette_copies[0][2] == 2, "HIRO copies row 10 over row 2");
		CHECK(cd && !cd->blink_b, "HIRO does not blink in costume B");
		bust_texture const *const at = bust_gfx_texture(r, scp.actors[0].texture);
		CHECK(at && at->clut_count > 10 && !memcmp(at->clut + 2 * 256, at->clut + 10 * 256, 16 * sizeof(u16)), "the atlas's row 2 is row 10");
		bust_setup_free(&sp);
	}

	printf("test: STRI's turning nodes\n");
	{
		static bust_battle_state bs;
		bust_battle_start(&bs, as, 7, 1, 1, 0);
		static bust_battle_setup ss;
		static bust_scene scs;
		bust_scene_init(&scs);
		bust_setup_init(&ss, as, r, &scs);
		CHECK(bust_setup_load_round(&ss, &bs), "the STRI round loads");
		bust_anim const *const an = &scs.actors[0].anim;
		int clip_on = -1, f_on = 0;
		for (int c = 0; c < an->clip_count && clip_on < 0; c++) {
			for (int e = 0; e < an->clips[c].nevents; e++) {
				if (an->clips[c].events[e].type == 1 && (an->clips[c].events[e].arg == 0x45a || an->clips[c].events[e].arg == 0x45c)) {
					clip_on = c; f_on = an->clips[c].events[e].frame; break;
				}
			}
		}
		printf("  clip %d turns a node from frame %d\n", clip_on, f_on);
		CHECK(clip_on >= 0, "a STRI clip turns a node");
		{
			/* the attack (code 110, clip 63): from frame 21 the gun hands (22 / 23) and the guns (26 / 27) replace the hands
			 * (16 / 20); the next clip's start puts the hands back, so the guns are out only while he attacks */
			bust_actor const *const sa = &scs.actors[0];
			for (int t = 0; t < 60; t++) {
				bust_battle_tick(&bs); bust_setup_pose_dancers(&ss, &bs);
			}
			bool const idle_ok = !sa->rig_hide[16] && !sa->rig_hide[20] && sa->rig_hide[26] && sa->rig_hide[27];
			u32 s0 = bs.clock.tick;
			for (int t = 0; t < 120; t++) {
				bs.dancer[0].clip = 63; bs.dancer[0].looping = false; bs.dancer[0].start_tick = s0; bs.dancer[0].length = 200; bs.dancer[0].direct = false; bust_battle_tick(&bs); bust_setup_pose_dancers(&ss, &bs);
			}
			bool const attack_ok = !sa->rig_hide[22] && !sa->rig_hide[23] && !sa->rig_hide[26] && !sa->rig_hide[27] && sa->rig_hide[16] && sa->rig_hide[20];
			s0 = bs.clock.tick;
			for (int t = 0; t < 20; t++) {
				bs.dancer[0].clip = 60; bs.dancer[0].looping = true; bs.dancer[0].start_tick = s0; bust_battle_tick(&bs); bust_setup_pose_dancers(&ss, &bs);
			}
			bool const after_ok = !sa->rig_hide[16] && !sa->rig_hide[20] && sa->rig_hide[26] && sa->rig_hide[27];
			CHECK(idle_ok && attack_ok && after_ok, "STRI's guns: holstered, in his hands in the attack, holstered after (%d %d %d)", idle_ok, attack_ok, after_ok);
		}
		for (int t = 0; t < 50; t++) {
			bust_battle_tick(&bs); bust_setup_pose_dancers(&ss, &bs);
		}
		u32 const start = bs.clock.tick;
		int turned = 0;
		s16 a0 = 0;
		bool have0 = false;
		for (int t = 0; t < 400; t++) {
			bs.dancer[0].clip = clip_on; bs.dancer[0].looping = false; bs.dancer[0].start_tick = start; bs.dancer[0].length = 200; bs.dancer[0].direct = false;
			bust_battle_tick(&bs);
			bust_setup_pose_dancers(&ss, &bs);
			bust_actor const *const sa = &scs.actors[0];
			for (int k = 0; k < 2; k++) {
				if (sa->spin_on[k]) {
					if (!have0) {
						a0 = sa->spin_angle[k]; have0 = true;
					} else if (sa->spin_angle[k] != a0) {
						turned++;
					}
				}
			}
		}
		printf("  frames turning %d\n", turned);
		CHECK(turned > 0, "the node turns");
		bust_setup_free(&ss);
	}

	printf("test: the companions\n");
	for (int who = 0; who < 2; who++) {
		int id = who == 0 ? 5 : 10;   /* SYOW's pet, KAPO's partner */
		static bust_battle_state bc;
		bust_battle_start(&bc, as, 7, id, 1, 0);
		static bust_battle_setup scene2;
		static bust_scene scc;
		bust_scene_init(&scc);
		bust_setup_init(&scene2, as, r, &scc);
		CHECK(bust_setup_load_round(&scene2, &bc), "the round loads");
		bust_actor const *c = &scc.companion[0];
		bust_char_def const *const cd = bust_content_character(scc.actors[0].code);
		CHECK(cd && cd->companion.on && c->mesh.node_count > 0, "%s's companion loads (%d nodes)", scc.actors[0].code, c->mesh.node_count);
		CHECK(!scc.companion[1].mesh.node_count || bust_content_character(scc.actors[1].code)->companion.on, "the other side has one only if its dancer does");
		for (int t = 0; t < 200; t++) {
			bust_battle_tick(&bc); bust_setup_pose_dancers(&scene2, &bc);
		}
		if (who == 0) {
			CHECK(scc.companion_hidden[0] && scc.actors[0].rig_hide[1], "SYOW starts carrying her pet");
			bust_anim const *const an = &scc.actors[0].anim;
			int rc = -1;
			for (int ci = 0; ci < an->clip_count && rc < 0; ci++) {
				for (int e = 0; e < an->clips[ci].nevents; e++) {
					if (an->clips[ci].events[e].type == 1 && an->clips[ci].events[e].arg == 0x5dc) {
						rc = ci; break;
					}
				}
			}
			printf("  SYOW's clip %d lets the pet go\n", rc);
			CHECK(rc >= 0, "a SYOW clip releases the pet");
			u32 const start = bc.clock.tick;
			f32 top = -1e9f;
			for (int t = 0; t < 400; t++) {
				if (scc.companion_hidden[0]) {
					bc.dancer[0].clip = rc; bc.dancer[0].looping = false; bc.dancer[0].start_tick = start; bc.dancer[0].length = 200; bc.dancer[0].direct = false;
				}
				bc.ctx.ps[0].combo = 10;
				bust_battle_tick(&bc);
				bust_setup_pose_dancers(&scene2, &bc);
				if (!scc.companion_hidden[0] && scc.companion_pos[0].y > top) {
					top = scc.companion_pos[0].y;
				}
			}
			printf("  released: highest y %.0f, now y %.0f\n", top, scc.companion_pos[0].y);
			CHECK(!scc.companion_hidden[0] && !scc.actors[0].rig_hide[1] && top > 200 && scc.companion_pos[0].y == -0x40, "the pet jumped down to its home height and SYOW's body is back");
		}
		bust_setup_step_camera(&scene2, 600);
		bust_actor const keep = scc.companion[0];
		bust_gfx_begin(r, 0); bust_scene_render(&scc, r); bust_gfx_end(r);
		memcpy(plain, bust_gfx_pixels(r), sizeof plain);
		scc.companion[0].mesh.node_count = 0;
		bust_gfx_begin(r, 0); bust_scene_render(&scc, r); bust_gfx_end(r);
		scc.companion[0].mesh.node_count = keep.mesh.node_count;
		u32 const *const pc = bust_gfx_pixels(r);
		int cpx = 0;
		for (int i = 0; i < 512 * 256; i++) {
			cpx += (pc[i] & 0xffffff) != (plain[i] & 0xffffff);
		}
		printf("  %s: companion at (%.0f %.0f %.0f) yaw %.0f, dancer at (%.0f %.0f %.0f), pixels %d\n", scc.actors[0].code,
			scc.companion_pos[0].x, scc.companion_pos[0].y, scc.companion_pos[0].z, scc.companion_yaw[0],
			scc.player_pos[0].x, scc.player_pos[0].y, scc.player_pos[0].z, cpx);
		CHECK(cpx > 0, "the companion draws");
		if (who == 1) {
			CHECK(fabsf(scc.companion_pos[0].x - (scc.player_pos[0].x - 0x200)) < 1.0f, "KAPO's partner stands 0x200 to the left");
		} else {
			CHECK(scc.companion_pos[0].x < -0x200 && scc.companion_pos[0].y == -0x40, "SYOW's pet stands left of her");
		}
		bust_setup_free(&scene2);
	}

	printf("test: the rig poses as the file's tree, and SYOW carries her pet\n");
	{
		int worst_id = -1;
		f32 worst = 0;
		for (int id = 0; id < 14; id++) {
			static bust_battle_state br;
			bust_battle_start(&br, as, 7, id, 1, 0);
			static bust_battle_setup srg;
			static bust_scene scr;
			bust_scene_init(&scr);
			bust_setup_init(&srg, as, r, &scr);
			if (!bust_setup_load_round(&srg, &br)) {
				CHECK(0, "round %d loads", id); continue;
			}
			bust_actor *const actor = &scr.actors[0];
			CHECK(actor->rig_on, "%s has a rig", actor->code);
			bust_actor_apply_pose(actor, 0, 3, 3, 0.0f, 0x1000);
			static mat4 rigp[BUST_MAX_NODES];
			static bool hid[BUST_MAX_NODES];
			memcpy(rigp, actor->pose, sizeof rigp);
			memcpy(hid, actor->rig_hide, sizeof hid);
			if (id == 5) {
				CHECK(hid[1] && hid[8] && !hid[21] && !hid[22] && !hid[23], "SYOW draws the chain 21.. in place of 1, 8");
				bust_actor_rig_command(actor, 0x10001);
				bust_actor_apply_pose(actor, 0, 3, 3, 0.0f, 0x1000);
				CHECK(!actor->rig_hide[1] && !actor->rig_hide[8] && actor->rig_hide[21], "released, SYOW's body chain is back");
				bust_actor_rig_reset(actor);
				continue;
			}
			actor->rig_on = false;
			actor->rot_valid = false;
			bust_actor_apply_pose(actor, 0, 3, 3, 0.0f, 0x1000);
			for (int node = 0; node < actor->mesh.node_count; node++) {
				if (hid[node]) {
					continue;
				}
				for (int i = 0; i < 3; i++) {
					for (int j = 0; j < 4; j++) {
						f32 const d = fabsf(actor->pose[node].m[i][j] - rigp[node].m[i][j]);
						if (d > worst) {
							worst = d; worst_id = id;
						}
					}
				}
			}
			bust_setup_free(&srg);
		}
		printf("  largest difference %.3f (dancer %d)\n", worst, worst_id);
		CHECK(worst < 0.01f, "the rig's pose is the old one for the drawn nodes");
	}

	printf("test: the dangling pieces (FRIE, KERY, KITY, SYOW)\n");
	for (int who = 0; who < 4; who++) {
		static int const ids[4] = { 2, 4, 7, 5 };
		int const id = ids[who];
		static bust_battle_state bd;
		bust_battle_start(&bd, as, 7, id, 1, 0);
		static bust_battle_setup sd;
		static bust_scene scd;
		bust_scene_init(&scd);
		bust_setup_init(&sd, as, r, &scd);
		CHECK(bust_setup_load_round(&sd, &bd), "the round loads");
		bust_actor *const actor = &scd.actors[0];
		bust_char_def const *const cd = bust_content_character(actor->code);
		CHECK(cd && cd->dangle.count >= 2, "%s has dangling pieces", actor->code);
		f32 max_ang = 0, min_tip = 1e9f;
		bool sane = true;
		for (int t = 0; t < 400; t++) {
			bust_battle_tick(&bd);
			bust_setup_pose_dancers(&sd, &bd);
			if (t < 50 || t % 10) {
				continue;
			}
			static mat4 dpose[BUST_MAX_NODES];
			memcpy(dpose, actor->pose, sizeof dpose);
			bool const pv = actor->place_valid;
			actor->place_valid = false;   /* the clip's own pose at the same frame */
			int clip, f0, f1, blend; f32 frac;
			bust_battle_dancer_pose(&bd, 0, &clip, &f0, &f1, &frac, &blend);
			actor->rot_valid = false;
			bust_actor_apply_pose(actor, actor->clip, f0, f1, frac, 0x1000);
			for (int k = 0; k < cd->dangle.count; k++) {
				int const piece_node = cd->dangle.piece[k].node;
				vec3 const ya = v3_norm(v3(dpose[piece_node].m[0][1], dpose[piece_node].m[1][1], dpose[piece_node].m[2][1]));
				vec3 const yb = v3_norm(v3(actor->pose[piece_node].m[0][1], actor->pose[piece_node].m[1][1], actor->pose[piece_node].m[2][1]));
				f32 c = v3_dot(ya, yb);
				if (c > 1) {
					c = 1;
				}
				f32 const ang = acosf(c) * 57.29578f;
				if (ang > max_ang) {
					max_ang = ang;
				}
				for (int i = 0; i < 3; i++) {
					if (isnan(dpose[piece_node].m[i][1])) {
						sane = false;
					}
					if (k == 0 && cd->dangle.kind != BUST_DANGLE_SPRING && actor->mesh.nodes[piece_node].parent >= 0) {   /* the first keeps its origin: its parent's matrix at its rest translation */
						bust_node const *const nd = &actor->mesh.nodes[piece_node];
						vec3 e = mat_transform_point(dpose[nd->parent], v3((f32)nd->trs.trans[1], (f32)nd->trs.trans[2], (f32)nd->trs.extra[0]));
						if (fabsf((&e.x)[i] - dpose[piece_node].m[i][3]) > 0.5f) {
							sane = false;
						}
					}
				}
				if (actor->dangle_tip[k][1] < min_tip) {
					min_tip = actor->dangle_tip[k][1];
				}
			}
			memcpy(actor->pose, dpose, sizeof dpose);
			actor->place_valid = pv;
		}
		printf("  %s: the pieces' axes up to %.1f degrees off the clip's, lowest tip y %.0f\n", actor->code, max_ang, min_tip);
		CHECK(sane && max_ang > 1.0f && max_ang < 179.0f && min_tip >= 0.0f, "the pieces swing about their own origins, above the floor");
		bust_setup_free(&sd);
	}

	printf("test: ROBO's cage closes on KAPO's partner too\n");
	{
		static bust_battle_state bk;
		bust_battle_start(&bk, as, 7, 11, 1, 10);   /* ROBO against KAPO */
		static bust_battle_setup sk;
		static bust_scene sck;
		bust_scene_init(&sck);
		bust_setup_init(&sk, as, r, &sck);
		CHECK(bust_setup_load_round(&sk, &bk) && sk.dancer_id[1] == 10 && sck.companion[1].mesh.node_count, "ROBO meets KAPO and his partner");
		for (int t = 0; t < 50; t++) {
			bust_battle_tick(&bk); bust_setup_pose_dancers(&sk, &bk);
		}
		bk.dancer[0].clip = 63; bk.dancer[0].looping = false; bk.dancer[0].start_tick = bk.clock.tick; bk.dancer[0].length = 160; bk.dancer[0].direct = false;
		bool caged2 = false;
		f32 gap = 0;
		for (int t = 0; t < 900; t++) {
			bk.ctx.ps[1].flags |= 0x80;
			bk.ctx.ps[1].countdown = 99;
			bust_battle_tick(&bk);
			bust_setup_pose_dancers(&sk, &bk);
			bust_attack const *const ra = &sk.attack[0];
			if (FX(ra, "self.on") && FX(ra, "self.phase") == 2 && FX(ra, "self.recs") == 2) {
				caged2 = true;
				gap = (f32)(FX(ra, "self.rec[1].opos[1]") - FX(ra, "self.rec[2].opos[1]"));
			}
			if (caged2 && FX(ra, "self.phase") >= 3) {
				break;
			}
		}
		printf("  two cages, %.0f apart in x\n", gap);
		CHECK(caged2 && fabsf(gap) > 400 && fabsf(gap) < 600, "the second cage stands round the partner, 0x200 aside");
		bust_setup_free(&sk);
	}

	printf("test: GAS's prop falls on KAPO's partner too\n");
	{
		static bust_battle_state bq;
		bust_battle_start(&bq, as, 7, 9, 1, 10);   /* GAS against KAPO */
		static bust_battle_setup sq;
		static bust_scene scq;
		bust_scene_init(&scq);
		bust_setup_init(&sq, as, r, &scq);
		CHECK(bust_setup_load_round(&sq, &bq) && sq.dancer_id[1] == 10, "GAS meets KAPO");
		for (int t = 0; t < 50; t++) {
			bust_battle_tick(&bq); bust_setup_pose_dancers(&sq, &bq);
		}
		bq.dancer[0].clip = 63; bq.dancer[0].looping = false; bq.dancer[0].start_tick = bq.clock.tick; bq.dancer[0].length = 160; bq.dancer[0].direct = false;
		bool both = false;
		for (int t = 0; t < 600; t++) {
			if (both) {
				break;
			}
			bq.ctx.ps[1].flags |= 0x80; bq.ctx.ps[1].countdown = 99;
			bust_battle_tick(&bq);
			bust_setup_pose_dancers(&sq, &bq);
			bust_attack const *const g = &sq.attack[0];
			both = FX(g, "self.recs") == 2 && FX(g, "self.rec[1].landed") && FX(g, "self.rec[2].landed") && scq.actors[0].prop2_on;
		}
		CHECK(both, "two props landed, one on the partner");
		bust_setup_free(&sq);
	}

	printf("test: ROBO's stage: the markers, the small dancer, the giant robot\n");
	{
		static bust_battle_state b11;
		bust_battle_start(&b11, as, 7, 0, 1, 11);   /* HEAT against ROBO on stage 11 */
		static bust_battle_setup s11;
		static bust_scene sc11;
		bust_scene_init(&sc11);
		bust_setup_init(&s11, as, r, &sc11);
		CHECK(bust_setup_load_round(&s11, &b11) && b11.markers_on, "the stage's markers are read");
		CHECK(b11.dancer[0].home[0] == -1462 && b11.dancer[0].home[1] == 1000 && b11.dancer[0].scale == 128 / 8, "the player homes at marker 0 at 1/8 scale");
		CHECK(b11.dancer[1].flag5 && b11.dancer[1].home[0] == 0 && b11.dancer[1].scale == 128 && b11.dancer[1].xform_t[1] == 0x1000, "the flagged ROBO stands at the origin, full size, raised");
		bool lowered = false;
		for (int t = 0; t < 600; t++) {
			if (lowered) {
				break;
			}
			bust_battle_tick(&b11); bust_setup_pose_dancers(&s11, &b11); lowered = b11.dancer[1].clip == 0x54 && b11.dancer[1].xform_t[1] == 0;
		}
		CHECK(lowered, "its ready move plays clip 0x54 and lowers it");
		CHECK(sc11.actors[0].scale == 16, "the small dancer is drawn at its battle scale");
		CHECK(bust_stage_script_eval(0, "self.on", 0) == 1, "the robots run on ROBO's stage");
		bool hidden0 = false;
		for (int k = 0; k < sc11.pose_op_count; k++) {
			hidden0 |= sc11.pose_ops[k].kind == BUST_POSE_HIDE && sc11.pose_ops[k].node == 0;
		}
		CHECK(hidden0, "a robot's node is hidden before it is spawned");
		/* 3000 game frames, the special dancer at the origin: bit 0 wanderers at tier 0, 1 the march at tier 1, 2 the wobblers
		 * and their bursts with a flash at tier 2 */
		s64 const bursts_seen = bust_stage_script_eval(0, "(function() local M = require('stages.walkers') local a0, kd, bursts = 0, { [0] = 0, 0, 0, 0, 0 }, 0 "
			"for f = 0, 2999 do M.step(self, f < 1000 and 0 or f < 2000 and 1 or 2, 2, f == 10 and bust.gate.beat or 0, { 0, 0, 0 }) "
			"for k = 0, 11 do local b = self.bot[k] if b.alive then if f == 900 then a0 = a0 + 1 end kd[b.kind < 5 and b.kind or 0] = kd[b.kind < 5 and b.kind or 0] + 1 end end "
			"if self.flash == 0x2000 - 0x100 then bursts = bursts + 1 end end "
			"return (a0 > 0 and kd[0] > 0 and 1 or 0) | (kd[1] > 0 and 2 or 0) | (kd[2] > 0 and kd[3] + kd[4] > 0 and bursts > 0 and 4 or 0) end)()", -1);
		CHECK(bursts_seen >= 0 && (bursts_seen & 1), "wanderers cross the stage at tier 0");
		CHECK(bursts_seen >= 0 && (bursts_seen & 2), "the march comes in at tier 1");
		CHECK(bursts_seen >= 0 && (bursts_seen & 4), "at tier 2 robots wobble in and burst with a flash");
		/* the next round on another stage: the ordinary homes and scale (no stage's markers carry over: both dancers would float at
		 * ROBO's marker height) */
		b11.phase = BUST_PHASE_DONE; b11.result = BUST_ROUND_NEXT;
		b11.ladder.cursor = 0;
		if (bust_battle_next_round(&b11) >= 0 && b11.stage != 11) {
			CHECK(!b11.markers_on && b11.dancer[0].scale == 128 && b11.dancer[0].home[1] == 0, "the next stage drops ROBO's markers (%d %d %d)",
				b11.markers_on, b11.dancer[0].scale, b11.dancer[0].home[1]);
		} else {
			CHECK(false, "a next round after ROBO's");
		}
		bust_setup_free(&s11);
	}

	printf("test: the giant's rule on ROBO's stage: versus, the Tutorial, the GIANT goof\n");
	{
		static bust_battle_state g;
		s32 const mk[2][3] = { { -1462, 1000, -1506 }, { 1462, 1000, -1506 } };
		/* versus without the special dancer: the original's, both on the buildings */
		bust_battle_start_versus(&g, as, 7, 0, 0, 0, 0, 11);
		bust_battle_set_markers(&g, mk);
		CHECK(!g.dancer[0].giant && !g.dancer[1].giant && !g.dancer[0].giant_slot && !g.dancer[1].giant_slot && g.dancer[0].scale == 16 && g.dancer[1].scale == 16,
			"versus without ROBO: nobody is the giant");
		/* the lead is not ROBO: the other's */
		bust_battle_start_versus(&g, as, 7, 0, 11, 0, 0, 11);
		bust_battle_set_markers(&g, mk);
		CHECK(!g.dancer[0].giant && g.dancer[1].giant && g.dancer[1].giant_slot && !g.dancer[1].flag5 && g.dancer[1].home[0] == 0 && g.dancer[1].scale == 128 &&
			g.dancer[1].xform_t[1] == 0x1000 && g.dancer[0].home[0] == -1462 && g.dancer[0].scale == 16, "versus: the other's ROBO is the giant");
		CHECK(bust_battle_dancer_div(&g, 0) == 8 && bust_battle_dancer_div(&g, 1) == 1, "the world's divisor is the small dancer's alone");
		/* both ROBO: the first to pick */
		bust_battle_start_versus(&g, as, 7, 11, 11, 0, 0, 11);
		bust_battle_set_markers(&g, mk);
		CHECK(g.dancer[0].giant && !g.dancer[1].giant && g.dancer[0].giant_slot && g.dancer[1].home[0] == 1462 && g.dancer[1].xform_t[1] == 1000, "versus, two ROBOs: side 0 leads without a pick");
		bust_battle_set_lead(&g, 1);
		CHECK(!g.dancer[0].giant && g.dancer[1].giant && g.dancer[0].home[0] == -1462 && g.dancer[0].scale == 16 && g.dancer[1].home[0] == 0, "versus, two ROBOs: the first to pick is the giant");
		/* another stage: versus has no special dancer, as the original */
		bust_battle_start_versus(&g, as, 7, 11, 0, 0, 0, 0);
		CHECK(!g.dancer[0].giant && g.dancer[0].xform_t[1] == g.dancer[0].home[1], "versus on another stage: ROBO is not raised");
		/* the GIANT goof: the lead's dancer whoever it is, on the ground */
		bust_mods goof;
		bust_mods_default(&goof);
		goof.giant = 1;
		bust_battle_set_mods(&goof);
		bust_battle_start_versus(&g, as, 7, 0, 11, 0, 0, 11);
		bust_battle_set_markers(&g, mk);
		CHECK(g.dancer[0].giant && !g.dancer[1].giant && g.dancer[0].home[0] == 0 && g.dancer[0].scale == 128 && g.dancer[0].xform_t[1] == 0 &&
			g.dancer[1].scale == 16 && g.dancer[1].xform_t[1] == 1000, "the goof: the lead's dancer is the giant, ROBO small on its building");
		bust_battle_start_free(&g, as, 7, 0, 11, 1);
		bust_battle_set_markers(&g, mk);
		CHECK(g.dancer[0].giant && g.dancer[0].giant_slot && !g.dancer[1].giant && g.dancer[1].flag5 && !g.dancer[1].giant_slot, "the goof against the CPU: the human's dancer is the giant");
		bust_battle_start_free(&g, as, 7, 11, 0, 1);
		CHECK(!g.dancer[0].giant, "the goof is a marker stage's alone");
		/* a Story round on ROBO's stage */
		bust_battle_start(&g, as, 7, 0, 1, 11);
		bust_battle_set_markers(&g, mk);
		CHECK(g.ctx.moveset[1] == 11 && g.dancer[0].giant && g.dancer[0].home[0] == 0 && g.dancer[0].scale == 128 && !g.dancer[1].giant &&
			g.dancer[1].home[0] == 1462 && g.dancer[1].scale == 16 && g.dancer[1].xform_t[1] == 1000,
			"the goof in Story: the human is the giant, ROBO small on the second building");
		bust_battle_set_mods(NULL);
		bust_battle_start_free(&g, as, 7, 11, 11, 1);
		bust_battle_set_markers(&g, mk);
		CHECK(!g.dancer[0].giant && g.dancer[1].giant && g.dancer[1].giant_slot, "against the CPU the giant is the CPU's ROBO, as the original");
		/* the Dance View: ROBO itself is the giant, on the ground at the origin */
		bust_battle_start(&g, as, 7, 11, 1, 11);
		bust_battle_set_dview(&g);
		bust_battle_set_markers(&g, mk);
		bust_battle_dview_place(&g);
		CHECK(g.dancer[0].giant && g.dancer[0].giant_slot && g.dancer[0].home[0] == 0 && g.dancer[0].home[1] == 0 && g.dancer[0].scale == 128 &&
			g.dancer[0].xform_t[1] == 0 && g.dancer[0].pos[1] == 0, "the Dance View: ROBO is the giant, standing on the ground (%d %d %d)",
			(int)g.dancer[0].home[0], (int)g.dancer[0].home[1], g.dancer[0].scale);
		/* the Tutorial: the human's ROBO, through both parts; the shadow, the director's special dancer and the lights' set follow */
		bust_battle_start_tutorial(&g, as, 7, 11, 0);
		static bust_battle_setup sg;
		static bust_scene scg;
		bust_scene_init(&scg);
		bust_setup_init(&sg, as, r, &scg);
		CHECK(bust_setup_load_round(&sg, &g) && g.markers_on, "the Tutorial's round on ROBO's stage loads");
		CHECK(g.dancer[0].giant && g.dancer[0].giant_slot && !g.dancer[0].flag5 && g.dancer[0].home[0] == 0 && g.dancer[0].scale == 128 && g.dancer[0].xform_t[1] == 0x1000 &&
			!g.dancer[1].giant && !g.dancer[1].giant_slot && g.dancer[1].home[0] == 1462 && g.dancer[1].scale == 16, "the Tutorial: the human's ROBO is the giant, the opponent on its building");
		CHECK(g.dancer[0].pos[1] == 0x1000, "the raised giant's place is up with it from the round's first picture (%d)", (int)g.dancer[0].pos[1]);
		CHECK(!scg.actors[0].no_shadow && scg.actors[1].no_shadow, "the giant casts the stage's shadow");
		for (int t = 0; t < 8; t++) {
			bust_battle_tick(&g); bust_setup_pose_dancers(&sg, &g); bust_setup_step_camera(&sg, 1);
		}
		CHECK(sg.cenv.dancer[0].giant_slot && sg.cenv.dancer[0].special && !sg.cenv.dancer[0].flag5 && !sg.cenv.dancer[1].giant_slot && sg.cenv.dancer[1].flag5,
			"the director's special dancer is side 0's, the CPU's flag side 1's");
		bust_battle_tutorial_duel(&g);
		CHECK(g.dancer[0].giant && !g.dancer[1].giant && g.dancer[0].pos[1] == 0x1000, "the Tutorial's second part keeps the giant, raised again");
		bust_setup_free(&sg);
		/* the goof with a companion: it stands by its giant at its full size, and the round runs */
		bust_battle_set_mods(&goof);
		bust_battle_start_free(&g, as, 7, 5, 11, 1);
		bust_scene_init(&scg);
		bust_setup_init(&sg, as, r, &scg);
		CHECK(bust_setup_load_round(&sg, &g) && g.markers_on && g.dancer[0].giant && !g.dancer[1].giant, "the goof's round with SYOW as the giant loads");
		CHECK(scg.companion[0].scale == bust_char_scale(scg.companion[0].code) && sg.comp_home[0][1] < 500 && sg.comp_home[0][0] < 0 && sg.comp_home[0][0] > -0x310,
			"the giant's companion stands by it at its full size (%d, %d %d)", scg.companion[0].scale, (int)sg.comp_home[0][0], (int)sg.comp_home[0][1]);
		for (int t = 0; t < 1200; t++) {
			bust_battle_tick(&g); bust_setup_pose_dancers(&sg, &g); bust_setup_step_camera(&sg, 1);
		}
		CHECK(g.dancer[0].scale == bust_char_scale("SYOW") && g.dancer[1].scale == 16 && g.dancer[1].xform_t[1] == 1000 && scg.actors[1].no_shadow && !scg.actors[0].no_shadow,
			"the small ROBO stays on its building, unraised, without the shadow");
		bust_battle_set_mods(NULL);
		bust_setup_free(&sg);
	}

	printf("test: HAM's hand billboards\n");
	{
		static bust_battle_state bh;
		bust_battle_start(&bh, as, 7, 3, 1, 0);
		static bust_battle_setup sh2;
		static bust_scene sch;
		bust_scene_init(&sch);
		bust_setup_init(&sh2, as, r, &sch);
		CHECK(bust_setup_load_round(&sh2, &bh), "the HAM round loads");
		bust_anim const *const an = &sch.actors[0].anim;
		int clip_on = -1, f_on = 0, f_off = -1;
		for (int c = 0; c < an->clip_count && clip_on < 0; c++) {
			for (int e = 0; e < an->clips[c].nevents; e++) {
				if (an->clips[c].events[e].type == 1 && (an->clips[c].events[e].arg == 0x515 || an->clips[c].events[e].arg == 0x517)) {
					clip_on = c; f_on = an->clips[c].events[e].frame;
					for (int e2 = e + 1; e2 < an->clips[c].nevents; e2++) {
						if (an->clips[c].events[e2].type == 1 && (an->clips[c].events[e2].arg == 0x514 || an->clips[c].events[e2].arg == 0x516)) {
							f_off = an->clips[c].events[e2].frame; break;
						}
					}
					break;
				}
			}
		}
		printf("  clip %d raises a hand billboard at frame %d (off at %d)\n", clip_on, f_on, f_off);
		CHECK(clip_on >= 0, "a HAM clip raises a hand billboard");
		for (int t = 0; t < 50; t++) {
			bust_battle_tick(&bh); bust_setup_pose_dancers(&sh2, &bh);
		}
		u32 const start = bh.clock.tick;
		int hpx = 0;
		bool was_on = false;
		for (int t = 0; t < 600; t++) {
			if (hpx) {
				break;
			}
			bh.dancer[0].clip = clip_on; bh.dancer[0].looping = false; bh.dancer[0].start_tick = start; bh.dancer[0].length = 120; bh.dancer[0].direct = false;
			bust_battle_tick(&bh);
			bust_setup_pose_dancers(&sh2, &bh);
			if (FX(&sh2.attack[0], "self.fx[1] or self.fx[2]")) {
				was_on = true;
				bust_setup_step_camera(&sh2, 600);
				bust_gfx_begin(r, 0); bust_scene_render(&sch, r); bust_gfx_end(r);
				memcpy(plain, bust_gfx_pixels(r), sizeof plain);
				bust_gfx_begin(r, 0); bust_scene_render(&sch, r); bust_setup_draw_attacks(&sh2, r, &bh); bust_gfx_end(r);
				u32 const *const pq = bust_gfx_pixels(r);
				for (int i = 0; i < 512 * 256; i++) {
					hpx += (pq[i] & 0xffffff) != (plain[i] & 0xffffff);
				}
				if (!hpx) {
					hpx = -1;
				}
			}
		}
		printf("  pixels %d\n", hpx);
		CHECK(was_on && hpx > 0, "the hand billboard shows");
		/* the clip left before its own off command: the next clip's start (0x514 / 0x516) puts the billboards away */
		{
			bool raised = false;
			for (int t = 0; t < 600; t++) {
				if (raised) {
					break;
				}
				bh.dancer[0].clip = clip_on; bh.dancer[0].looping = false; bh.dancer[0].start_tick = start + 600; bh.dancer[0].length = 120;
				bust_battle_tick(&bh);
				bust_setup_pose_dancers(&sh2, &bh);
				raised = FX(&sh2.attack[0], "self.fx[1] or self.fx[2]");
			}
			int const other_clip = clip_on ? 0 : 1;
			for (int t = 0; t < 4; t++) {
				bh.dancer[0].clip = other_clip; bh.dancer[0].looping = true; bh.dancer[0].start_tick = bh.clock.tick; bh.dancer[0].length = 120;
				bust_battle_tick(&bh);
				bust_setup_pose_dancers(&sh2, &bh);
			}
			CHECK(raised && !FX(&sh2.attack[0], "self.fx[1] or self.fx[2]"), "a clip cut short leaves no hand billboard up (%d)", raised);
		}
		bust_setup_free(&sh2);
	}

	printf("test: GAS's smoke\n");
	{
		static bust_battle_state bg;
		bust_battle_start(&bg, as, 7, 9, 1, 0);
		static bust_battle_setup sg;
		static bust_scene scg;
		bust_scene_init(&scg);
		bust_setup_init(&sg, as, r, &scg);
		CHECK(bust_setup_load_round(&sg, &bg), "the GAS round loads");
		CHECK(sg.attack_art[0].cells[8][2] > 0 && sg.attack_art[0].points[0][1] != 0, "the smoke's cells and offsets come from the overlay");
		bust_anim const *const an = &scg.actors[0].anim;
		int clip_on = -1, f_on = 0;
		for (int c = 0; c < an->clip_count && clip_on < 0; c++) {
			for (int e = 0; e < an->clips[c].nevents; e++) {
				if (an->clips[c].events[e].type == 1 && an->clips[c].events[e].arg == 0x76e) {
					clip_on = c; f_on = an->clips[c].events[e].frame; break;
				}
			}
		}
		printf("  clip %d starts the smoke at frame %d\n", clip_on, f_on);
		CHECK(clip_on >= 0, "a GAS clip starts the smoke");
		for (int t = 0; t < 50; t++) {
			bust_battle_tick(&bg); bust_setup_pose_dancers(&sg, &bg);
		}
		u32 const start = bg.clock.tick;
		int spx = 0, peak = 0;
		bool smoked = false, smoke_ended = false;
		for (int t = 0; t < 900; t++) {
			if (smoke_ended) {
				break;
			}
			bg.dancer[0].clip = clip_on; bg.dancer[0].looping = false; bg.dancer[0].start_tick = start; bg.dancer[0].length = 200; bg.dancer[0].direct = false;
			bust_battle_tick(&bg);
			bust_setup_pose_dancers(&sg, &bg);
			bust_attack const *const ga = &sg.attack[0];
			int const smoke = FX(ga, "self.smoke");
			if (smoke == 1) {
				smoked = true;
			}
			if (smoked && smoke != 1) {
				smoke_ended = true;
			}
			int live = 0;
			live = FX(ga, "(function() local n = 0 for g = 1, 4 do n = n + self.puff_count[g] - self.puff_first[g] end return n end)()");
			if (smoke == 1 && live > peak) {
				peak = live;
			}
			if (smoke == 1 && live >= 16 && !spx) {
				bust_setup_step_camera(&sg, 600);
				bust_gfx_begin(r, 0); bust_scene_render(&scg, r); bust_gfx_end(r);
				memcpy(plain, bust_gfx_pixels(r), sizeof plain);
				bust_gfx_begin(r, 0); bust_scene_render(&scg, r); bust_setup_draw_attacks(&sg, r, &bg); bust_gfx_end(r);
				u32 const *const pg = bust_gfx_pixels(r);
				for (int i = 0; i < 512 * 256; i++) {
					spx += (pg[i] & 0xffffff) != (plain[i] & 0xffffff);
				}
				if (!spx) {
					spx = -1;
				}
			}
		}
		printf("  puffs at once %d, pixels %d\n", peak, spx);
		CHECK(smoked && smoke_ended && peak >= 16, "the smoke puffed and stopped");
		CHECK(spx > 0, "the puffs draw");
		bust_setup_free(&sg);
	}

	printf("test: HAM's prop flattens the opponent\n");
	static bust_battle_state b11;
	bust_battle_start(&b11, as, 7, 3, 1, 0);
	static bust_battle_setup s11;
	static bust_scene sc11;
	bust_scene_init(&sc11);
	bust_setup_init(&s11, as, r, &sc11);
	CHECK(bust_setup_load_round(&s11, &b11) && s11.attack_tex[0] && sc11.actors[0].prop.node_count > 0, "the round loads HAM's prop");
	for (int t = 0; t < 50; t++) {
		bust_battle_tick(&b11); bust_setup_pose_dancers(&s11, &b11);
	}
	b11.dancer[0].clip = 63;
	b11.dancer[0].looping = false;
	b11.dancer[0].start_tick = b11.clock.tick;
	b11.dancer[0].length = 160; b11.dancer[0].direct = false;
	u32 const hst = b11.clock.tick;
	int modes = 0, hprop = 0, min_squash = 0x1000, min_z = 1 << 30;
	bool hbegan = false, hover = false;
	for (int t = 0; t < 1500; t++) {
		if (hover) {
			break;
		}
		bust_attack const *const h = &s11.attack[0];
		if (FX(h, "self.mode") < 2) {
			b11.dancer[0].clip = 63;
			b11.dancer[0].looping = false;
			b11.dancer[0].start_tick = hst;
			b11.dancer[0].length = 160; b11.dancer[0].direct = false;
		}
		b11.ctx.ps[1].flags |= 0x80;
		b11.ctx.ps[1].countdown = FX(h, "self.mode") >= 5 ? 0 : 99;
		bust_battle_tick(&b11);
		bust_setup_pose_dancers(&s11, &b11);
		if (FX(h, "self.on")) {
			hbegan = true;
		}
		if (hbegan && !FX(h, "self.on")) {
			hover = true;
		}
		modes |= 1 << FX(h, "self.mode");
		if (sc11.actors[1].deformed && sc11.actors[1].squash < min_squash) {
			min_squash = sc11.actors[1].squash;
		}
		if (sc11.actors[1].deformed && sc11.actors[1].scale_z < min_z) {
			min_z = sc11.actors[1].scale_z;
		}
		if (FX(h, "self.mode") == 4 && !hprop) {
			bust_setup_step_camera(&s11, 600);
			bool const keep = sc11.actors[0].prop_on;
			sc11.actors[0].prop_on = false;
			bust_gfx_begin(r, 0); bust_scene_render(&sc11, r); bust_gfx_end(r);
			memcpy(plain, bust_gfx_pixels(r), sizeof plain);
			sc11.actors[0].prop_on = keep;
			bust_gfx_begin(r, 0); bust_scene_render(&sc11, r); bust_gfx_end(r);
			u32 const *const ph = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				hprop += (ph[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
			if (!hprop) {
				hprop = -1;
			}
		}
	}
	printf("  modes 0x%x, squash min %d, z min %d -> %d (rest %d), prop pixels %d\n", modes, min_squash, min_z,
		sc11.actors[1].scale_z, b11.dancer[1].scale, hprop);
	CHECK((modes & 0x7e) == 0x7e && hover, "the prop went through its six modes and the attack ended");
	CHECK(min_squash == 0 && min_z == 0x18 && sc11.actors[1].scale_z == b11.dancer[1].scale, "the opponent was flattened, then thin, then grew back");
	CHECK(hprop > 0, "the prop draws on the opponent");
	bust_setup_free(&s11);

	printf("test: SHOP's prop flattens the opponent\n");
	static bust_battle_state b12;
	bust_battle_start(&b12, as, 7, 13, 1, 0);
	static bust_battle_setup s12;
	static bust_scene sc12;
	bust_scene_init(&sc12);
	bust_setup_init(&s12, as, r, &sc12);
	CHECK(bust_setup_load_round(&s12, &b12) && s12.attack_tex[0] && sc12.actors[0].prop.node_count > 0, "the round loads SHOP's prop");
	for (int t = 0; t < 50; t++) {
		bust_battle_tick(&b12); bust_setup_pose_dancers(&s12, &b12);
	}
	b12.dancer[0].clip = 63;
	b12.dancer[0].looping = false;
	b12.dancer[0].start_tick = b12.clock.tick;
	b12.dancer[0].length = 160; b12.dancer[0].direct = false;
	u32 const sst = b12.clock.tick;
	int smodes = 0, sprop = 0, smin_squash = 0x1000, smin_z = 1 << 30;
	bool sbegan = false, sover = false;
	for (int t = 0; t < 1500; t++) {
		if (sover) {
			break;
		}
		bust_attack const *const sh = &s12.attack[0];
		if (FX(sh, "self.mode") < 2) {
			b12.dancer[0].clip = 63;
			b12.dancer[0].looping = false;
			b12.dancer[0].start_tick = sst;
			b12.dancer[0].length = 160; b12.dancer[0].direct = false;
		}
		b12.ctx.ps[1].flags |= 0x80;
		b12.ctx.ps[1].countdown = FX(sh, "self.mode") >= 5 ? 0 : 99;
		bust_battle_tick(&b12);
		bust_setup_pose_dancers(&s12, &b12);
		if (FX(sh, "self.on")) {
			sbegan = true;
		}
		if (sbegan && !FX(sh, "self.on")) {
			sover = true;
		}
		smodes |= 1 << FX(sh, "self.mode");
		if (sc12.actors[1].deformed && sc12.actors[1].squash < smin_squash) {
			smin_squash = sc12.actors[1].squash;
		}
		if (sc12.actors[1].deformed && sc12.actors[1].scale_z < smin_z) {
			smin_z = sc12.actors[1].scale_z;
		}
		if (FX(sh, "self.mode") == 4 && !sprop) {
			bust_setup_step_camera(&s12, 600);
			bool const keep = sc12.actors[0].prop_on;
			sc12.actors[0].prop_on = false;
			bust_gfx_begin(r, 0); bust_scene_render(&sc12, r); bust_gfx_end(r);
			memcpy(plain, bust_gfx_pixels(r), sizeof plain);
			sc12.actors[0].prop_on = keep;
			bust_gfx_begin(r, 0); bust_scene_render(&sc12, r); bust_gfx_end(r);
			u32 const *const psh = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				sprop += (psh[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
			if (!sprop) {
				sprop = -1;
			}
		}
	}
	printf("  modes 0x%x, squash min %d, z min %d -> %d (rest %d), prop pixels %d\n", smodes, smin_squash, smin_z,
		sc12.actors[1].scale_z, b12.dancer[1].scale, sprop);
	CHECK((smodes & 0x7e) == 0x7e && sover, "the prop went through its six smodes and the attack ended");
	CHECK(smin_squash == 0 && smin_z == 0x18 && sc12.actors[1].scale_z == b12.dancer[1].scale, "the opponent was flattened, then thin, then grew back");
	CHECK(sprop > 0, "the prop draws on the opponent");
	bust_setup_free(&s12);

	printf("test: KAPO's shimmer over the opponent\n");
	static bust_battle_state b13;
	bust_battle_start(&b13, as, 7, 10, 1, 0);
	static bust_battle_setup s13;
	static bust_scene sc13;
	bust_scene_init(&sc13);
	bust_setup_init(&s13, as, r, &sc13);
	CHECK(bust_setup_load_round(&s13, &b13) && s13.attack_tex[0], "the round loads KAPO's effect");
	int gates = 0;
	for (int t = 0; t < 4000; t++) {
		if (gates >= 2) {
			break;
		}
		bust_battle_tick(&b13); bust_setup_pose_dancers(&s13, &b13); gates += (b13.ctx.gate & 2) != 0;
	}
	CHECK(gates == 2, "the battle reaches its confirm gates");
	b13.dancer[0].clip = 63;
	b13.dancer[0].looping = false;
	b13.dancer[0].start_tick = b13.clock.tick;
	b13.dancer[0].length = 160; b13.dancer[0].direct = false;
	int wdrew = 0, wpx = 0, wstate = 0;
	bool wbegan = false, wover = false;
	for (int t = 0; t < 900; t++) {
		if (wover) {
			break;
		}
		b13.ctx.ps[1].flags |= 0x80;   /* the state reads the opponent's flags (KAPO is player 1: player 2's) */
		bust_battle_tick(&b13);
		bust_setup_pose_dancers(&s13, &b13);
		bust_attack const *const wa = &s13.attack[0];   /* the shimmer is a script (scripts/effects/shimmer.lua): its state */
		bool const won = bust_effect_eval(wa, "self.waves[1].on", 0) != 0, wdr = bust_effect_eval(wa, "self.waves[1].drew", 0) != 0;
		if (won) {
			wbegan = true;
		}
		if (wbegan && !won) {
			wover = true;
		}
		wstate |= 1 << (int)bust_effect_eval(wa, "self.waves[1].state or 0", 0);
		if (wdr) {
			wdrew++;
		}
		if (wdr && !wpx) {
			bust_setup_step_camera(&s13, 600);
			for (int f = 0; f < 2; f++) {
				bust_gfx_begin(r, 0); bust_scene_render(&sc13, r); bust_gfx_end(r);
			}
			memcpy(plain, bust_gfx_pixels(r), sizeof plain);
			bust_gfx_begin(r, 0); bust_scene_render(&sc13, r); bust_setup_draw_attacks(&s13, r, &b13); bust_gfx_end(r);
			u32 const *const pw = bust_gfx_pixels(r);
			for (int i = 0; i < 512 * 256; i++) {
				wpx += (pw[i] & 0xffffff) != (plain[i] & 0xffffff);
			}
			if (!wpx) {
				wpx = -1;
			}
		}
	}
	printf("  states 0x%x, drawn %d ticks, pixels %d\n", wstate, wdrew, wpx);
	CHECK(wbegan && wover && (wstate & 4) && wdrew > 0, "the shimmer ran, saw the windup and ended");
	CHECK(wpx > 0, "the shimmer draws");
	bust_setup_free(&s13);
	bust_gfx_destroy(r);
	bust_assets_close(as);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
