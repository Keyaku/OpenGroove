/* test_objects.c — the retained objects (script/objects.h, .claude/docs/engine/CONTENT.md "Retained objects") against the same
 * shapes drawn directly: the billboards' size rules, depth rules and turn, the lines, the smoothing between ticks (the
 * blend, a gap too long, a record placed anew, the turn the short way round), a rig's frame and a set following it, a nil
 * set's calls doing nothing; the effects' sets (bust.draw): their billboards and ripples against the quads bust.billboard,
 * bust.rot_billboard and the shimmer drew, a copy's own records, the free. No game data. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"

#include "../src/app/scene.h"
#include "../src/gfx/gfx.h"
#include "../src/script/objects.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static lua_State *L;
static bust_scene sc;
static bust_battle_setup st;
static bust_battle_state bs;
static bust_renderer *R;
static mat4 view;
static u32 ref[512 * 256];

static void lua(char const *const src)
{
	if (luaL_dostring(L, src) != LUA_OK) {
		printf("FAIL: lua: %s\n", lua_tostring(L, -1)); failures++; lua_pop(L, 1);
	}
}

/* a hook's call at `tick` (0 the instance), or a draw `sub` past it */
static void at(u32 const tick, f32 const sub, bool const draw)
{
	bs.clock.tick = tick;
	bust_obj_ctx const c = { &st, &bs, draw ? R : NULL, draw ? &view : NULL, sub, 0 };
	bust_objects_bind(&c);
}

/* the sets drawn at `tick` + `sub`, the frame kept in ref */
static void draw_sets(u32 const tick, f32 const sub)
{
	at(tick, sub, true);
	bust_gfx_begin(R, 0);
	bust_objects_draw(0, BUST_OBJ_BEFORE);
	bust_gfx_end(R);
	memcpy(ref, bust_gfx_pixels(R), sizeof ref);
}

static void poly_begin(void) { bust_gfx_begin(R, 0); }

static bool poly_same(char const *const what)
{
	bust_gfx_end(R);
	u32 const *const px = bust_gfx_pixels(R);
	int diff = 0, lit = 0;
	for (int i = 0; i < 512 * 256; i++) {
		diff += (px[i] & 0xffffff) != (ref[i] & 0xffffff); lit += (ref[i] & 0xffffff) != 0;
	}
	if (diff || !lit) {
		printf("  %s: %d pixels differ, %d lit\n", what, diff, lit);
	}
	return !diff && lit;
}

static void flat_poly(int const n, f64 const *const x, f64 const *const y, u8 const rgb[4][3], s32 const d)
{
	f32 fx[4], fy[4];
	f32 const uv[4] = { 0 };
	for (int j = 0; j < n; j++) {
		fx[j] = (f32)x[j]; fy[j] = (f32)y[j];
	}
	s32 const depth[4] = { d, d, d, d };
	bust_scene_screen_poly(&sc, R, n, fx, fy, uv, uv, rgb, depth, -1, 0, 0, BUST_BLEND_OPAQUE);
}

static void grey(u8 rgb[4][3], u8 r, u8 const g, u8 const b)
{
	for (int j = 0; j < 4; j++) {
		rgb[j][0] = r; rgb[j][1] = g; rgb[j][2] = b;
	}
}

/* a billboard's rectangle as the scripts drew it: half sizes dx, dy round the point's projection */
static void rect_at(vec3 const p, f64 dx, f64 const dy, u8 const rgb[4][3], s32 const d)
{
	bust_projected pr;
	bust_scene_project(&sc, &view, p, &pr);
	f64 const x[4] = { pr.x - dx, pr.x + dx, pr.x + dx, pr.x - dx }, y[4] = { pr.y - dy, pr.y - dy, pr.y + dy, pr.y + dy };
	flat_poly(4, x, y, rgb, d < 0 ? pr.depth : d);
}

/* objects.c nearer_bins: a slot `bins` below the otz in the ordering table, the faces' own 0x60 slots below theirs */
static s32 nearer(s32 const depth, int const bins)
{
	s32 const d = depth - (bins - 0x60) / 3;
	return d > 0 ? d : 0;
}
static s32 depth_of(vec3 const p) { bust_projected pr; bust_scene_project(&sc, &view, p, &pr); return pr.depth; }
/* the effects' projection in the tests: a camera on the z axis 4000 back */
static bool fx_project(void *const user, s32 const w[3], s32 *const sx, s32 *const sy, s32 *const otz)
{
	(void)user;
	s32 const z = w[2] + 4000;
	if (z <= 0) {
		return false;
	}
	*sx = 256 + w[0] * 384 / z; *sy = 128 - w[1] * 384 / z; *otz = z / 4;
	return true;
}

static s64 rsin(s64 const a) { f64 const v = sin((f64)(a & 0xfff) * M_PI / 2048.0) * 4096.0; return v >= 0 ? (s64)floor(v + 0.5) : -(s64)floor(-v + 0.5); }

int main(void)
{
	bust_scene_init(&sc);
	st.scene = &sc;
	R = bust_gfx_create(512, 256);
	view = mat_identity();
	L = luaL_newstate();
	bust_objects_register(L);   /* bust.scene */
	u8 c[4][3];

	printf("test: billboards\n");
	bust_objects_reset();
	at(10, 0, false);
	lua("A = bust.scene.billboards(1, 0x60) bust.scene.billboard(A, 1, 30, -20, 1000, 0, 0, 8, 8, 128, 0, -1, 0, 'opaque') "
		"bust.scene.billboard_colour(A, 1, 200, 100, 50)");
	draw_sets(10, 0);
	grey(c, 200, 100, 50);
	poly_begin();
	rect_at(v3(30, -20, 1000), truncf((f32)(6553.0 / 250.0)), truncf((f32)(4096.0 / 250.0)), c, nearer(depth_of(v3(30, -20, 1000)), 0x60));
	CHECK(poly_same("float rule"), "half sizes w * scale * 0x20 / 5 / otz by h * scale * 4 / otz, at otz - 0x60: a face's depth");
	/* otz 250.5: 6500 / otz is 25 through f32, 26 over the otz truncated */
	bust_objects_reset();
	at(10, 0, false);
	lua("A = bust.scene.billboards(1, { otz = 'int' }) bust.scene.billboard(A, 1, 30, -20, 1002, 0, 0, 8, 8, 128, 0, -1, 0, 'opaque') "
		"bust.scene.billboard_size(A, 1, 6500, 4000) bust.scene.billboard_colour(A, 1, 200, 100, 50)");
	draw_sets(10, 0);
	poly_begin();
	rect_at(v3(30, -20, 1002), 6500 / 250, 4000 / 250, c, -1);
	CHECK(poly_same("int rule"), "otz = \"int\": over the otz truncated; no bins: the projected depth");
	bust_objects_reset();
	at(10, 0, false);
	lua("A = bust.scene.billboards(1, { otz = 'floor' }) bust.scene.billboard(A, 1, 30, -20, 1002, 0, 0, 8, 8, 128, 0, -1, 0, 'opaque') "
		"bust.scene.billboard_size(A, 1, 6500, 4000) bust.scene.billboard_colour(A, 1, 200, 100, 50)");
	draw_sets(10, 0);
	poly_begin();
	rect_at(v3(30, -20, 1002), truncf((f32)(6500.0 / 250.0)), truncf((f32)(4000.0 / 250.0)), c, -1);
	CHECK(poly_same("floor rule"), "otz = \"floor\": over the otz truncated, through f32");
	bust_objects_reset();
	at(10, 0, false);
	lua("A = bust.scene.billboards(1) bust.scene.billboard(A, 1, 30, -20, 1002, 0, 0, 8, 8, 128, 0, -1, 0, 'opaque') "
		"bust.scene.billboard_size(A, 1, 6500, 4000) bust.scene.billboard_colour(A, 1, 200, 100, 50)");
	draw_sets(10, 0);
	poly_begin();
	rect_at(v3(30, -20, 1002), truncf((f32)(6500.0 / (f64)bust_scene_view_otz(&view, v3(30, -20, 1002)))), truncf((f32)(4000.0 / 250.5)), c, -1);
	CHECK(poly_same("float rule, 25"), "over the otz itself: 6500 / 250.5 is 25");
	/* depth = "ot": 0x80035b50's bin less the billboard's own; bottom anchor: 2 ky / otz up */
	bust_objects_reset();
	at(10, 0, false);
	lua("A = bust.scene.billboards(1, { otz = 'int', depth = 'ot', anchor = 'bottom' }) "
		"bust.scene.billboard(A, 1, 0, 0, 1000, 0, 0, 8, 8, 128, 0, -1, 0, 'opaque') bust.scene.billboard_depth(A, 1, 3)");
	draw_sets(10, 0);
	grey(c, 0x80, 0x80, 0x80);
	poly_begin();
	{
		bust_projected pr;
		bust_scene_project(&sc, &view, v3(0, 0, 1000), &pr);
		f64 const dx = 6553 / 250, dy = 4096 / 250;
		f64 const x[4] = { pr.x - dx, pr.x + dx, pr.x + dx, pr.x - dx }, y[4] = { pr.y - 2 * dy, pr.y - 2 * dy, pr.y, pr.y };
		flat_poly(4, x, y, c, ((250 * 4 * 0x155) >> 12) - 3);   /* slot 250 - 0x60, the faces' base 0x60 back */
	}
	CHECK(poly_same("ot depth, bottom"), "depth = \"ot\" and anchor = \"bottom\"");

	printf("test: the smoothing\n");
	bust_objects_reset();
	at(10, 0, false);
	lua("A = bust.scene.billboards(3) for i = 1, 3 do bust.scene.billboard(A, i, 0, 40 * i - 80, 1000, 0, 0, 8, 8, 128, 0, -1, 0, 'opaque') end");
	at(12, 0, false);
	lua("bust.scene.billboard_at(A, 1, 100, -40, 1000) bust.scene.billboard(A, 3, -100, 40, 1000, 0, 0, 8, 8, 128, 0, -1, 0, 'opaque')");
	at(13, 0, false);
	lua("bust.scene.billboard_at(A, 2, 100, 0, 1000)");
	draw_sets(12, 0.5f);
	grey(c, 0x80, 0x80, 0x80);
	poly_begin();
	f64 const dx = truncf((f32)(6553.0 / 250.0)), dy = truncf((f32)(4096.0 / 250.0));
	rect_at(v3(25, -40, 1000), dx, dy, c, -1);   /* (12 - 12 + 0.5) / 2 of the way from 0 to 100 */
	rect_at(v3(100, 0, 1000), dx, dy, c, -1);    /* moved over a gap of 3 ticks: where it is */
	rect_at(v3(-100, 40, 1000), dx, dy, c, -1);  /* placed anew: where it is */
	CHECK(poly_same("smoothing"), "w = (tick - pt + sub) / gap, none for a gap of 3 or a record placed anew");
	draw_sets(12, 0);
	poly_begin();
	rect_at(v3(100, -40, 1000), dx, dy, c, -1);
	rect_at(v3(100, 0, 1000), dx, dy, c, -1);
	rect_at(v3(-100, 40, 1000), dx, dy, c, -1);
	CHECK(poly_same("on the tick"), "on the tick: where they are");

	printf("test: a moved quad\n");
	bust_objects_reset();
	at(10, 0, false);
	lua("Q = bust.scene.quads(1) bust.scene.quad(Q, 1, { -100, -100, 1000 }, { 100, -100, 1000 }, { -100, 100, 1000 }, { 100, 100, 1000 }, 0, 0, 0, 0, -1, 0, 0, 'opaque') "
		"bust.scene.quad_colours(Q, 1, 200, 40, 0, 200, 40, 0)");
	at(12, 0, false);
	lua("bust.scene.quad_at(Q, 1, { -20, -100, 1000 }, { 180, -100, 1000 }, { -20, 100, 1000 }, { 180, 100, 1000 }) bust.scene.quad_colours(Q, 1, 100, 80, 0, 100, 80, 0)");
	draw_sets(12, 0.5f);   /* a quarter of the way: (12 - 12 + 0.5) / 2 */
	bust_objects_reset();
	at(12, 0, false);
	lua("Q = bust.scene.quads(1) bust.scene.quad(Q, 1, { -80, -100, 1000 }, { 120, -100, 1000 }, { -80, 100, 1000 }, { 120, 100, 1000 }, 0, 0, 0, 0, -1, 0, 0, 'opaque') "
		"bust.scene.quad_colours(Q, 1, 175, 50, 0, 175, 50, 0)");
	at(12, 0, true);
	poly_begin();
	bust_objects_draw(0, BUST_OBJ_BEFORE);
	CHECK(poly_same("moved quad"), "quad_at: the corners and the colours between the move before and this one");
	lua("bust.scene.quad_at(Q, 1, { -80, -100, 1000 }, { 120, -100, 1000 }, { -80, 100, 1000 }, { 120, 100, 1000 })");   /* placed and moved on one tick: no gap */
	at(12, 0.5f, true);
	poly_begin();
	bust_objects_draw(0, BUST_OBJ_BEFORE);
	CHECK(poly_same("moved quad, no gap"), "a quad moved on the tick it was placed is drawn where it is");

	printf("test: turned billboards\n");
	for (int k = 0; k < 2; k++) {
		s64 const a0 = k ? 0xf00 : 0x100, a1 = k ? 0x100 : 0x300, want = k ? 0xf80 : 0x180;   /* a quarter of the way, the short way round */
		bust_objects_reset();
		at(10, 0, false);
		char src[400];
		snprintf(src, sizeof src, "A = bust.scene.billboards(1, { turn = 0x1000, error = false }) "
			"bust.scene.billboard(A, 1, 0, 0, 1000, 0, 0, 16, 8, 0x100, 0, -1, 0, 'opaque') bust.scene.billboard_turn(A, 1, %lld)", (long long)a0);
		lua(src);
		at(12, 0, false);
		snprintf(src, sizeof src, "bust.scene.billboard_at(A, 1, 0, 0, 1000, %lld)", (long long)a1);
		lua(src);
		draw_sets(12, 0.5f);
		s64 const cs = rsin(want + 0x400), sn = rsin(want), w = 16, h = 8, t = 250;
		s64 const x1 = (((cs * w - sn * h) * 0x100) >> 12) * 32 / 5 / t, y1 = (((sn * w + cs * h) * 0x100) >> 12) * 4 / t;
		s64 const x2 = (((-cs * w - sn * h) * 0x100) >> 12) * 32 / 5 / t, y2 = (((-sn * w + cs * h) * 0x100) >> 12) * 4 / t;
		bust_projected pr;
		bust_scene_project(&sc, &view, v3(0, 0, 1000), &pr);
		f64 const x[4] = { (f64)(pr.x -  (f32)x1), (f64)(pr.x -  (f32)x2), (f64)(pr.x +  (f32)x1), (f64)(pr.x +  (f32)x2) }, y[4] = { (f64)(pr.y -  (f32)y1), (f64)(pr.y -  (f32)y2), (f64)(pr.y +  (f32)y1), (f64)(pr.y +  (f32)y2) };
		poly_begin();
		flat_poly(4, x, y, c, pr.depth);
		CHECK(poly_same(k ? "turn across 0" : "turn"), "0x80036c08's corners at the turn between (%s)", k ? "the short way round" : "0x100 to 0x300");
	}

	printf("test: extents\n");
	bust_objects_reset();
	at(10, 0, false);
	lua("A = bust.scene.billboards(1, { otz = 'int', extent = { 1024, 5, 256 }, anchor = 'bottom', error = false }) "
		"bust.scene.billboard(A, 1, 0, 40, 4000, 0, 0, 8, 8, 128, 0, -1, 0, 'opaque') bust.scene.billboard_extent(A, 1, 300, 0x28)");
	at(12, 0, false);
	lua("bust.scene.billboard_at(A, 1, 0, 40, 4000, nil, 200, 500)");
	draw_sets(12, 0.5f);
	{
		/* a quarter of the way: 275 by 155, floored, then (a << 10) / 5 and b << 8 over the otz */
		bust_projected pr;
		bust_scene_project(&sc, &view, v3(0, 40, 4000), &pr);
		f64 const hx = (f64)(275 * 1024 / 5 / 1000), up = (f64)(2 * (155 * 256 / 1000));
		f64 const x[4] = { pr.x - hx, pr.x + hx, pr.x + hx, pr.x - hx }, y[4] = { pr.y - up, pr.y - up, pr.y, pr.y };
		poly_begin();
		flat_poly(4, x, y, c, pr.depth);
	}
	CHECK(poly_same("extents"), "the extents blended, floored, then by the set's rule");

	printf("test: lines\n");
	bust_objects_reset();
	at(10, 0, false);
	lua("A = bust.scene.lines(1, 0x60) bust.scene.line(A, 1, -100, -50, 1000, 120, 60, 1000, 'opaque', 250, 200, 0) "
		"B = bust.scene.lines(1, { style = 'taper', width = 0x1000 }) bust.scene.line(B, 1, 0, 30, 800, 50, 120, 1200, 'opaque', 0xc4, 0xc4, 0x20, 0, 0, 0)");
	draw_sets(10, 0);
	poly_begin();
	{
		bust_projected a, b;
		bust_scene_project(&sc, &view, v3(-100, -50, 1000), &a);
		bust_scene_project(&sc, &view, v3(120, 60, 1000), &b);
		f64 const ddx = (f64)b.x - a.x, ddy = (f64)b.y - a.y, len = sqrt(ddx * ddx + ddy * ddy), nx = -ddy / len * 0.5, ny = ddx / len * 0.5;
		f64 const x[4] = { a.x - nx, a.x + nx, b.x + nx, b.x - nx }, y[4] = { a.y - ny, a.y + ny, b.y + ny, b.y - ny };
		grey(c, 250, 200, 0);
		flat_poly(4, x, y, c, nearer(a.depth, 0x60));
		bust_scene_project(&sc, &view, v3(0, 30, 800), &a);
		bust_scene_project(&sc, &view, v3(50, 120, 1200), &b);
		f64 const w = 0x1000 / 200 + 1, tx[3] = { a.x - w, a.x + w, b.x }, ty[3] = { a.y, a.y, b.y };
		u8 const rc[4][3] = { { 0xc4, 0xc4, 0x20 }, { 0xc4, 0xc4, 0x20 }, { 0, 0, 0 }, { 0, 0, 0 } };
		flat_poly(3, tx, ty, rc, a.depth);
	}
	CHECK(poly_same("lines"), "a one-pixel line and a taper width / otz + 1 wide at its first end");

	/* a ray in whole units: the first end blended then truncated, the second the tick's offset from it, the nearer end's otz,
	 * the f32 chain */
	bust_objects_reset();
	at(10, 0, false);
	lua("A = bust.scene.lines(1, { bins = 0x60, whole = true, ray = true, visible = 'nearer', f32 = true }) "
		"bust.scene.line(A, 1, 10.7, 5.2, 1000, 20.7, 5.2, 1000, 'opaque', 0xc0, 0xc0, 0xc0)");
	at(12, 0, false);
	lua("bust.scene.line_at(A, 1, 110.9, -30.4, 1000, 60.9, 69.6, 400)");
	draw_sets(12, 0.5f);
	poly_begin();
	{
		vec3 const pa = v3(35, -3, 1000), pb = v3(35 - 50, -3 + 100, 1000 - 600);   /* trunc(35.75), trunc(-3.7) */
		bust_projected a, b;
		bust_scene_project(&sc, &view, pa, &a);
		bust_scene_project(&sc, &view, pb, &b);
		f32 const ddx = (f32)((f64)b.x - a.x), ddy = (f32)((f64)b.y - a.y);
		f32 const len = (f32)sqrt((f64)(f32)((f64)(f32)((f64)ddx * ddx) + (f64)(f32)((f64)ddy * ddy)));
		f64 const nx = (f32)((f64)(f32)((f64)-ddy / len) * 0.5), ny = (f32)((f64)(f32)((f64)ddx / len) * 0.5);
		f64 const x[4] = { a.x - nx, a.x + nx, b.x + nx, b.x - nx }, y[4] = { a.y - ny, a.y + ny, b.y + ny, b.y - ny };
		grey(c, 0xc0, 0xc0, 0xc0);
		flat_poly(4, x, y, c, nearer(a.depth, 0x60));
	}
	CHECK(poly_same("ray"), "a ray in whole units from the blended first end");

	printf("test: flares\n");
	bust_objects_reset();
	at(10, 0, false);
	lua("A = bust.scene.flares(1, { light = { 0, 0, 4096 } }) bust.scene.flare_point(A, 1, 30, 40, 1000)");
	draw_sets(10, 0);
	poly_begin();
	{
		/* the view's forward axis (0, 0, 1) on the light: dot 4096 x 4096, sqrt 4096, v = 4096 - 0xf00 */
		s64 const v = 4096 - 0xf00;
		u8 tile[4][3];
		grey(tile, (u8)(v / 2), (u8)(v / 2), (u8)(v / 2));
		f64 const tx[4] = { 0, 512, 512, 0 }, ty[4] = { 0, 0, 256, 256 };
		f32 fx[4], fy[4];
		f32 const uv0[4] = { 0 };
		for (int j = 0; j < 4; j++) {
			fx[j] = (f32)tx[j]; fy[j] = (f32)ty[j];
		}
		s32 const d10[4] = { 0x10, 0x10, 0x10, 0x10 };
		bust_scene_screen_poly(&sc, R, 4, fx, fy, uv0, uv0, tile, d10, -1, 0, 0, BUST_BLEND_ADDITIVE);
		bust_projected pr;
		bust_scene_project(&sc, &view, v3(30, 40, 1000), &pr);
		s64 const ry = 0x4000 / 250;
		f32 const rx = (f32)((f64)ry * (f64)1.6f), step = (f32)(2.0 * (f64)(f32)M_PI / 4096.0);
		f64 hx[6], hy[6];
		for (int k = 0; k < 6; k++) {
			f32 const a = (f32)((f64)(f32)(k * 0x2aa) * (f64)step);
			hx[k] = (f64)pr.x + (f64)(f32)cos((f64)a) * rx;
			hy[k] = (f64)pr.y + (f64)(f32)sin((f64)a) * (f64)ry;
		}
		u8 spark[4][3];
		grey(spark, (u8)(v / 4), (u8)(v / 4), (u8)(v / 4));
		static int const Q[2][4] = { { 0, 1, 4, 5 }, { 2, 3, 5, 4 } };
		s32 const dd[4] = { pr.depth, pr.depth, pr.depth, pr.depth };
		for (int q = 0; q < 2; q++) {
			for (int j = 0; j < 4; j++) {
				fx[j] = (f32)hx[Q[q][j]]; fy[j] = (f32)hy[Q[q][j]];
			}
			bust_scene_screen_poly(&sc, R, 4, fx, fy, uv0, uv0, spark, dd, -1, 0, 0, BUST_BLEND_ADDITIVE);
		}
	}
	CHECK(poly_same("flare"), "the tile at (sqrt - 0xf00) / 2 and a sparkle's hexagon 0x4000 / otz tall, x 1.6, at v / 4");
	bust_objects_reset();
	at(10, 0, false);
	lua("A = bust.scene.flares(1, { light = { 0, 0, -4096 } }) bust.scene.flare_point(A, 1, 30, 40, 1000)");
	draw_sets(10, 0);
	{
		int lit = 0;
		for (int i = 0; i < 512 * 256; i++) {
			lit += (ref[i] & 0xffffff) != 0;
		}
		CHECK(lit == 0, "none with the view turned from the light (%d lit)", lit);
	}

	printf("test: rigs\n");
	bust_objects_reset();
	st.stage_loaded = true;
	if (!bust_mesh_nodes_make(&st.stage.mesh, 1)) {
		return 1;
	}
	st.stage.mesh.nodes[0].world = mat_identity();
	st.stage.mesh.nodes[0].world.m[2][3] = 1000;
	at(10, 0, false);
	lua("G = bust.scene.rig(0) A = bust.scene.lines(1, { rig = G, style = 'taper', width = 0x1000 }) "
		"bust.scene.line(A, 1, 100, 0, 0, 200, 50, 0, 'opaque', 200, 200, 200) "
		"F = bust.scene.lines(1, { follow = G }) bust.scene.line(F, 1, -60, 20, 1000, 60, 20, 1000, 'opaque', 100, 100, 100) "
		"bust.scene.rig_yaw_scale(G, 0, 0x1000, 0, 0)");
	at(12, 0, false);
	lua("bust.scene.rig_yaw_scale(G, 0x400, 0x2000, 40, 0)");
	draw_sets(12, 0.5f);
	poly_begin();
	{
		/* a quarter of the way: yaw 0x100, scale 0x1400, dx 10 */
		vec3 const rest = v3(0, 0, 1000);
		mat4 const m = bust_yaw_scale(rest, 0x100, 0x1400, 10, 0), m1 = bust_yaw_scale(rest, 0x400, 0x2000, 40, 0);
		mat4 f = mat_mul(m, st.stage.mesh.nodes[0].world);
		for (int r = 0; r < 3; r++) {
			for (int k = 0; k < 3; k++) {
				f.m[r][k] = m.m[r][k];
			}
		}
		vec3 const pa = mat_transform_point(f, v3(100, 0, 0)), pb = mat_transform_point(f, v3(200, 50, 0));
		bust_projected a, b;
		bust_scene_project(&sc, &view, pa, &a);
		bust_scene_project(&sc, &view, pb, &b);
		f64 const w = (f64)(0x1000 / (s64)bust_scene_view_otz(&view, pa) + 1), tx[3] = { a.x - w, a.x + w, b.x }, ty[3] = { a.y, a.y, b.y };
		grey(c, 200, 200, 200);
		flat_poly(3, tx, ty, c, a.depth);
		/* following: moved by the rest point's truncated move, as drawn less on the tick */
		vec3 const o = mat_transform_point(m, rest), o1 = mat_transform_point(m1, rest);
		f64 const sx = truncf(o.x) - truncf(o1.x), sy = truncf(o.y) - truncf(o1.y), sz = truncf(o.z) - truncf(o1.z);
		vec3 const qa = v3((f32)(-60 + sx), (f32)(20 + sy), (f32)(1000 + sz)), qb = v3((f32)(60 + sx), (f32)(20 + sy), (f32)(1000 + sz));
		bust_scene_project(&sc, &view, qa, &a);
		bust_scene_project(&sc, &view, qb, &b);
		f64 const ddx = (f64)b.x - a.x, ddy = (f64)b.y - a.y, len = sqrt(ddx * ddx + ddy * ddy), nx = -ddy / len * 0.5, ny = ddx / len * 0.5;
		f64 const x[4] = { a.x - nx, a.x + nx, b.x + nx, b.x - nx }, y[4] = { a.y - ny, a.y + ny, b.y + ny, b.y - ny };
		grey(c, 100, 100, 100);
		flat_poly(4, x, y, c, a.depth);
	}
	CHECK(poly_same("rig"), "a set in the rig's frame and one following it, a quarter of the way between ticks");

	printf("test: the effects' sets\n");
	{
		static int owner_a, owner_b;
		bust_objects_register_draw(L);   /* bust.draw */
		bust_objects_bind_fx(&owner_a);
		lua("E1 = bust.draw.billboards(2) E2 = bust.draw.ripples(1, { near = 0xa0, rows = { 0, 0xdf, 2 }, width = { 0x10, 0x78 }, "
			"shift = { 0x100, 0xa0 }, lines = { 0x30, 400, 2, 3 }, right = 0x1ff }) E3 = bust.draw.billboards(1, { turned = true }) "
			"bust.draw.billboard(E1, 1, 100, 200, 1000, 0x10, 0x20, 16, 16, 300, 0x80, 3) bust.draw.billboard(E1, 2, -50, 0, 800, 0, 0, 8, 8, 200, 0x40, 1, true) "
			"bust.draw.ripple(E2, 1, 0, 0, 0, 0x123, 0x1000) bust.draw.billboard(E3, 1, 0, 100, 400, 0, 0, 0x40, 0x1a, 0x100, 0x60, 2, { abr = -1 }) "
			"bust.draw.billboard_turn(E3, 1, 0x200) E4 = bust.draw.billboards(1) bust.draw.billboard(E4, 1, 0, 0, 0, 0, 0, 8, 8, 128, 0x80, 0, { atlas = true, abr = -1 })");
		bust_objects_bind_fx(NULL);
		static bust_attack_quad q[BUST_ATTACK_QUADS];
		int const n = bust_objects_fx_draw(&owner_a, fx_project, fx_project, NULL, q, 0, BUST_ATTACK_QUADS);
		CHECK(n == 2 + 224 + 1 + 1, "two billboards, 112 strips and their lines, a turned billboard, one from the atlas (%d quads)", n);
		CHECK(q[n - 1].atlas && !q[n - 1].common && q[n - 1].abr == -1, "opts { atlas = true, abr = -1 }: the body atlas, opaque");
		/* the first billboard as bust.billboard draws it */
		s32 sx, sy, otz;
		fx_project(NULL, (s32 const[3]){ 100, 200, 1000 }, &sx, &sy, &otz);
		s32 const hw = ((16 * 300 * 0x20) / 5) / otz, hh = (16 * 300 * 4) / otz;
		CHECK(q[0].x[0] == sx - hw && q[0].x[1] == sx + hw && q[0].y[0] == sy - hh && q[0].y[2] == sy + hh && q[0].u[1] == 0x10 + 15
			&& q[0].v[2] == 0x20 + 15 && q[0].shade[0] == 0x80 && q[0].row == 3 && q[0].abr == 1 && q[0].otz == otz, "0x80035b50's quad");
		CHECK(q[1].common && q[1].shade[3] == 0x40, "opts true: the shared sheet");
		/* the ripple's first strip and line, and a strip past the middle */
		fx_project(NULL, (s32 const[3]){ 0, 0, 0 }, &sx, &sy, &otz);
		s32 const wd0 = 0x10, x0 = sx - (wd0 >> 1), dx0 = x0 + bust_sin(0x123) / 0x100;
		CHECK(q[2].frame && q[2].x[0] == dx0 && q[2].x[1] == dx0 + wd0 && q[2].fu[0] == x0 && q[2].y[2] == 2 && q[2].abr == -1 && q[2].otz == otz - 0xa0,
			"the first strip: the frame at its place, moved by sin >> 8");
		s32 const len0 = wd0 + bust_sin((0x123 * 2) & 0xfff) * 0x30 / 0x1000;
		CHECK(q[3].flat && q[3].x[0] == sx - len0 / 2 && q[3].x[1] == sx - len0 / 2 + len0 && q[3].y[2] == 1 && q[3].shade[0] == 0xff && q[3].abr == 3,
			"its line: grey ~row, ABR 3");
		int const k = 0x80 / 2;   /* row 0x80: tri 0xf0 - 0x80 */
		s32 const wd = (0x70 * 0x1000 / 0x1000) * 2 + 0x10, x = sx - (wd >> 1);
		s32 shift_x = x + bust_sin((0x123 + k * 0xa0) & 0xfff) / 0x100;
		if (shift_x < 0) {
			shift_x = 0;
		}
		if (shift_x > 0x1ff - wd) {
			shift_x = 0x1ff - wd;
		}
		CHECK(q[2 + 2 * k].x[0] == shift_x && q[2 + 2 * k].x[1] == shift_x + wd && q[2 + 2 * k].y[0] == 0x80, "a strip past the middle: 2 (0xf0 - row) + 16 wide");
		/* the turned billboard as bust.rot_billboard draws it */
		fx_project(NULL, (s32 const[3]){ 0, 100, 400 }, &sx, &sy, &otz);
		s32 const cos_a = bust_sin(0x200 + 0x400), sn = bust_sin(0x200);
		s32 const x3 = ((((cos_a * 0x40 - sn * 0x1a) * 0x100) >> 12) << 5) / 5 / otz, y4 = ((((sn * 0x40 + cos_a * 0x1a) * 0x100) >> 12) << 2) / otz;
		CHECK(q[n - 2].x[0] == sx - x3 && q[n - 2].y[0] == sy - y4 && q[n - 2].abr == -1, "0x80036c08's quad");
		/* the copy: its own records under the same handles */
		bust_objects_fx_copy(&owner_b, &owner_a);
		bust_objects_bind_fx(&owner_b);
		lua("bust.draw.billboard_at(E1, 1, 0, 0, 1000) bust.draw.ripple_off(E2, 1)");
		bust_objects_bind_fx(NULL);
		static bust_attack_quad qb[BUST_ATTACK_QUADS];
		CHECK(bust_objects_fx_draw(&owner_b, fx_project, fx_project, NULL, qb, 0, BUST_ATTACK_QUADS) == 4 && qb[0].x[0] != q[0].x[0], "the copy changed alone");
		CHECK(bust_objects_fx_draw(&owner_a, fx_project, fx_project, NULL, qb, 0, BUST_ATTACK_QUADS) == n && qb[0].x[0] == q[0].x[0], "the effect as it was");
		CHECK(bust_objects_fx_draw(&owner_a, fx_project, fx_project, NULL, qb, 0, 100) == 100, "the list full: no more");
		bust_objects_fx_copy(&owner_b, &owner_a);
		CHECK(bust_objects_fx_draw(&owner_b, fx_project, fx_project, NULL, qb, 0, BUST_ATTACK_QUADS) == n, "copied again over the copy's own");
		bust_objects_fx_free(&owner_a);
		bust_objects_fx_free(&owner_b);
		CHECK(bust_objects_fx_draw(&owner_a, fx_project, fx_project, NULL, qb, 0, BUST_ATTACK_QUADS) == 0, "freed with the effect");
		bust_objects_bind_fx(NULL);
		lua("N = bust.draw.billboards(1)");
		lua_getglobal(L, "N");
		CHECK(lua_isnil(L, -1), "no set outside an effect's call");
		lua_pop(L, 1);
	}

	printf("test: no set\n");
	at(10, 0, false);
	lua("bust.scene.billboard(nil, 1, 0, 0, 0, 0, 0, 8, 8, 128, 0, -1, 0, 'opaque') bust.scene.line_off(nil, 1) bust.scene.rig_yaw_scale(nil, 0, 0, 0, 0)");
	bust_objects_bind(&(bust_obj_ctx){ .inst = -1 });
	lua("N = bust.scene.billboards(4)");
	lua_getglobal(L, "N");
	CHECK(lua_isnil(L, -1), "no set outside an instance's call");
	lua_pop(L, 1);

	bust_objects_reset();
	lua_close(L);
	bust_gfx_destroy(R);
	bust_scene_free(&sc);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
