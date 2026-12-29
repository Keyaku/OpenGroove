/* test_panorama.c — the overlays' horizon band against SYOW's own frame pass.
 *
 * The oracle: ST_SYOW's per-frame function (0x801e3ad0) run by tools/stage/emu_floor.run_sky on the frozen battle RAM
 * (camera R = diag(4096, -4096, -4096), T = (0, 752, 4000), frame counter 796, the GTE's H 384) builds its packets with an A
 * half at (-154, -50), a B half at (256, -50), x axis (410, 0) and y axis (0, 256); the first circling sprite spans
 * (86, 149)..(124, 173), the backdrop G4 (-154, -50)..(256, 206). No disc needed. The content is the stage scripts' (scripts/stages/horizon/).
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/app/projection.h"
#include "../src/model/panorama.h"
#include "../src/script/stage_script.h"
#include "../src/util/math.h"
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static void proj_fn(s32 const c[3], f32 *const sx, f32 *const sy, void *const user)
{
	bust_projection const *p = (bust_projection const *)user;
	mat4 const id = mat_identity();
	bust_projected pr;
	p->project(p, &id, v3((f32)c[0], (f32)c[1], (f32)c[2]), &pr, p->user);
	*sx = pr.x;
	*sy = pr.y;
}

/* The stage's panorama (data/stages); a few kept at once. */
static bust_pano_def const *def(char const *const code)
{
	static bust_pano_def d[8];
	static int next;
	bust_pano_def *const o = &d[next++ & 7];
	if (!bust_pano_def_for(code, o)) {
		printf("FAIL: %s has no panorama\n", code), failures++;
	}
	return o;
}

static char const *g_disc;

/* v >> 12 as the scripts' asr gives it: the floor */
static s32 floor12(s32 const v) { return v >= 0 ? v >> 12 : -((-v + 4095) >> 12); }

/* n quads' corners, texels, texture and row alike */
static bool same_quads(bust_pano_quad const *const a, bust_pano_quad const *const b, int const n)
{
	for (int k = 0; k < n; k++) {
		if (memcmp(a[k].bx, b[k].bx, sizeof a[k].bx) || memcmp(a[k].by, b[k].by, sizeof a[k].by) || memcmp(a[k].u, b[k].u, sizeof a[k].u) ||
			memcmp(a[k].v, b[k].v, sizeof a[k].v) || a[k].tex != b[k].tex || a[k].clut_row != b[k].clut_row) {
			return false;
		}
	}
	return true;
}

/* The content script of stage `code` (its data/stages entry), half `odd` of band `layer` at frame counter `tick`. */
static int content(char const *const code, char const *const module, int layer, int const odd, u32 const tick, bust_pano_quad *const q)
{
	static char loaded[64];
	char key[64];
	snprintf(key, sizeof key, "%s %s", code, module);
	if (strcmp(key, loaded)) {
		if (!stage_script_load(g_disc, code, module)) {
			return -1;
		}
		bust_stage_script_bind_code(code);
		stage_script_do("if T.M.init then T.M.init(T.self, {}) end return 0", 0);
		snprintf(loaded, sizeof loaded, "%s", key);
	}
	lua_State *const L = bust_script_state(bust_content_runtime());
	int top = lua_gettop(L), n = -1;
	char src[160];
	snprintf(src, sizeof src, "return T.M.content(T.self, { tick = %u, tier = 0 }, %d, %d)", tick, layer, odd);
	if (luaL_loadstring(L, src) == LUA_OK && lua_pcall(L, 0, 1, 0) == LUA_OK) {
		n = bust_stage_pano_quads(L, -1, q, BUST_PANO_MAX_QUADS);
	} else {
		printf("  lua: %s\n", lua_tostring(L, -1));
	}
	lua_settop(L, top);
	return n;
}

/* A list's quads as the engine reads them: whole and fractional corners, values out of a field's range, fields left out. */
static void test_quads(void)
{
	printf("test: a list's quads\n");
	lua_State *const L = bust_script_state(bust_content_runtime());
	int const top = lua_gettop(L);
	bust_pano_quad q[4];
	int n = -1;
	if (luaL_dostring(L, "return { { bx = { 1, 2, 3, 4 }, by = { 5, 6, 7, 8 }, u = { 9, 10, 11, 300 }, v = { 13, 14, 15, 16 }, tex = 2, row = 3, dy = -4 },"
		" { bx = { 2.75, 3.75, 2.75, 3.75 }, by = { 1.0, 2, 3, 4 } }, { bx = { -1.25, 7.0, -1.25, 7 }, u = { 1 } }, { tex = 1 } }") == LUA_OK) {
		n = bust_stage_pano_quads(L, -1, q, 4);
	}
	lua_settop(L, top);
	CHECK(n == 4, "%d quads read of 4", n);
	if (n != 4) {
		return;
	}
	CHECK(q[0].bx[0] == 1 && q[0].bx[1] == 2 && q[0].bx[2] == 3 && q[0].bx[3] == 4 && q[0].bx_frac == 0.0f, "whole corners");
	CHECK(q[0].by[0] == 5 && q[0].by[3] == 8 && q[0].u[0] == 9 && q[0].u[3] == 44 && q[0].v[1] == 14 && q[0].v[3] == 16, "by, u (a byte), v");
	CHECK(q[0].tex == 2 && q[0].clut_row == 3 && q[0].screen_dy == -4, "tex, row, dy");
	CHECK(q[1].bx[0] == 2 && q[1].bx[1] == 3 && q[1].bx[2] == 2 && q[1].bx[3] == 3 && q[1].bx_frac == 0.75f, "fractional corners: the floor and the first's fraction");
	CHECK(q[1].by[0] == 1 && q[1].by[1] == 2 && q[1].u[0] == 0 && q[1].v[3] == 0, "a float with a whole value; fields left out are 0");
	CHECK(q[2].bx[0] == -2 && q[2].bx[1] == 7 && q[2].bx[2] == -2 && q[2].bx[3] == 7 && q[2].bx_frac == 0.75f, "a negative fraction floors down");
	CHECK(q[2].u[0] == 1 && q[2].u[1] == 0 && q[2].by[0] == 0, "a short field");
	CHECK(q[3].bx[0] == 0 && q[3].bx_frac == 0.0f && q[3].tex == 1, "no corners at all");
}

int main(int const argc, char **const argv)
{
	g_disc = argc > 1 ? argv[1] : ".";
	{
		bust_assets *const ca = bust_assets_open(g_disc);
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	bust_projection p = bust_projection_overlay();
	s16 const rot[3][3] = { { 4096, 0, 0 }, { 0, -4096, 0 }, { 0, 0, -4096 } };
	s32 const trans[3] = { 0, 752, 4000 };
	bust_pano_band band;
	bust_pano_band_build(rot, trans, 4, BUST_PANO_FORM_DEFAULT, proj_fn, &p, &band);

	printf("test: the band at the RAM's camera\n");
	int a = -1;
	for (int k = 0; k < BUST_PANO_SLOTS; k++) {
		if (band.half[k].ox == -154.0f && band.half[k].oy == -50.0f) {
			a = k;
		}
	}
	CHECK(a >= 0, "no half at (-154, -50): half 0 at (%.0f, %.0f), axes (%.0f, %.0f) (%.0f, %.0f)", band.half[0].ox, band.half[0].oy,
		band.half[0].bx, band.half[0].by, band.half[0].cx, band.half[0].cy);
	if (a >= 0) {
		CHECK(((band.first + a) & 1) == 0, "the half at -154 is an A half");
		CHECK(a + 1 < BUST_PANO_SLOTS && band.half[a + 1].ox == 256.0f, "the B half at 256");
		CHECK(band.half[a].bx == 410.0f && band.half[a].by == 0.0f && band.half[a].cx == 0.0f && band.half[a].cy == 256.0f,
			"axes (%.0f, %.0f) (%.0f, %.0f)", band.half[a].bx, band.half[a].by, band.half[a].cx, band.half[a].cy);

		printf("test: SYOW's content at frame 796\n");
		bust_pano_quad q[BUST_PANO_MAX_QUADS];
		int n = content("SYOW", "stages.horizon.sign", 0, 0, 796, q);
		CHECK(n == 16, "A half: %d quads", n);
		f32 x0, y0, x3, y3;
		bust_pano_point(&band.half[a], q[1].bx[0], q[1].by[0], &x0, &y0);
		bust_pano_point(&band.half[a], q[1].bx[3], q[1].by[3], &x3, &y3);
		CHECK(x0 == 86 && y0 == 149 && x3 == 124 && y3 == 173, "circling sprite 0 (%.0f, %.0f)..(%.0f, %.0f)", x0, y0, x3, y3);
		bust_pano_point(&band.half[a], q[0].bx[3], q[0].by[3], &x3, &y3);
		CHECK(x3 == 256 && y3 == 206, "backdrop corner (%.0f, %.0f)", x3, y3);
		/* The last A quad (index 4 of the table): the oracle's (143, 140)..(256, 206). */
		bust_pano_point(&band.half[a], q[15].bx[0], q[15].by[0], &x0, &y0);
		bust_pano_point(&band.half[a], q[15].bx[3], q[15].by[3], &x3, &y3);
		CHECK(x0 == 143 && y0 == 140 && x3 == 256 && y3 == 206, "quad 4 (%.0f, %.0f)..(%.0f, %.0f)", x0, y0, x3, y3);
		n = content("SYOW", "stages.horizon.sign", 0, 1, 796, q);
		CHECK(n == 11, "B half: %d quads", n);
		bust_pano_point(&band.half[a + 1], q[1].bx[0], q[1].by[0], &x0, &y0);
		CHECK(x0 == 256 && y0 == 124, "B tile 0 at (%.0f, %.0f)", x0, y0);
	}
	printf("test: KITY's two bands (oracle: its frame emulated on the same RAM)\n");
	{
		bust_pano_quad q[BUST_PANO_MAX_QUADS];
		CHECK(def("KITY")->layers == 2 && def("KITY")->dist[1] == 3, "KITY has a 3x band");
		struct { int layer, odd, quad; f32 x0, y0, x3, y3; int u3, v3; } const want[] = {
			{ 0, 0, 0, -154, 24, -1, 206, 95, 235 },
			{ 0, 1, 3, 563, 74, 666, 206, 255, 131 },
			{ 1, 0, 0, -153, 64, 45, 96, 124, 32 },
			{ 1, 1, 0, 256, -47, 556, 26, 187, 73 },
			{ 1, 1, 3, 511, 26, 556, 208, 187, 255 },
		};
		for (unsigned w = 0; w < sizeof want / sizeof want[0]; w++) {
			bust_pano_band b;
			bust_pano_band_build(rot, trans, def("KITY")->dist[want[w].layer], BUST_PANO_FORM_DEFAULT, proj_fn, &p, &b);
			int h = -1;
			for (int k = 0; k < BUST_PANO_SLOTS; k++) {
				if (((b.first + k) & 1) == want[w].odd && b.half[k].ox > -400 && b.half[k].ox < 400) {
					h = k; break;
				}
			}
			int const n = content("KITY", "stages.horizon.two_bands", want[w].layer, want[w].odd, 0, q);
			CHECK(h >= 0 && want[w].quad < n, "KITY case %u: half %d, %d quads", w, h, n);
			if (h < 0 || want[w].quad >= n) {
				continue;
			}
			bust_pano_quad const *const e = &q[want[w].quad];
			f32 x0, y0, x3, y3;
			bust_pano_point(&b.half[h], e->bx[0], e->by[0], &x0, &y0);
			bust_pano_point(&b.half[h], e->bx[3], e->by[3], &x3, &y3);
			y0 += e->screen_dy; y3 += e->screen_dy;
			CHECK(x0 == want[w].x0 && y0 == want[w].y0 && x3 == want[w].x3 && y3 == want[w].y3 && e->u[3] == want[w].u3 && e->v[3] == want[w].v3,
				"KITY case %u: (%.0f, %.0f)..(%.0f, %.0f) uv3 (%d, %d)", w, x0, y0, x3, y3, e->u[3], e->v[3]);
		}
	}
	printf("test: ROBO's tall band (oracle: its frame emulated on the same RAM)\n");
	{
		bust_pano_quad q[BUST_PANO_MAX_QUADS];
		CHECK(def("ROBO")->layers == 1 && def("ROBO")->form[0].tall == 0xf0 && def("FRIE")->form[0].tall == 0xfa && def("KITY")->form[0].tall == 0, "ROBO: one band, tall 0xf0; FRIE 0xfa");
		bust_pano_band b;
		bust_pano_band_build(rot, trans, 4, (bust_pano_form){ 0xf0, 2, 0x1ff }, proj_fn, &p, &b);
		struct { int odd, quad; f32 x0, y0, x3, y3; int u3, v3; } const want[] = {
			{ 0, 0, 222, 143, 256, 222, 255, 255 },
			{ 0, 9, -92, 76, -66, 84, 54, 117 },
			{ 1, 0, 256, 142, 294, 222, 23, 255 },
			{ 1, 9, 260, 109, 294, 142, 23, 175 },
		};
		for (unsigned w = 0; w < sizeof want / sizeof want[0]; w++) {
			int h = -1;
			for (int k = 0; k < BUST_PANO_SLOTS; k++) {
				if (((b.first + k) & 1) == want[w].odd && b.half[k].ox > -300 && b.half[k].ox < 300) {
					h = k; break;
				}
			}
			int const n = content("ROBO", "stages.horizon.points", 0, want[w].odd, 0, q);
			CHECK(h >= 0 && n == 10, "ROBO case %u: half %d, %d quads", w, h, n);
			if (h < 0 || n != 10) {
				continue;
			}
			bust_pano_quad const *const e = &q[want[w].quad];
			f32 x0, y0, x3, y3;
			bust_pano_point(&b.half[h], e->bx[0], e->by[0], &x0, &y0);
			bust_pano_point(&b.half[h], e->bx[3], e->by[3], &x3, &y3);
			CHECK(x0 == want[w].x0 && y0 == want[w].y0 && x3 == want[w].x3 && y3 == want[w].y3 && e->u[3] == want[w].u3 && e->v[3] == want[w].v3,
				"ROBO case %u: (%.0f, %.0f)..(%.0f, %.0f) uv3 (%d, %d)", w, x0, y0, x3, y3, e->u[3], e->v[3]);
		}
	}
	printf("test: HEAT's content\n");
	{
		bust_pano_quad q[BUST_PANO_MAX_QUADS];
		CHECK(content("HEAT", "stages.horizon.blocks", 0, 0, 0, q) == 6 && q[0].tex == 0 && q[5].clut_row == 5, "HEAT A: 6 quads on TIM 4");
		CHECK(content("HEAT", "stages.horizon.blocks", 0, 1, 0, q) == 4 && q[3].v[2] == 0xb7, "HEAT B: 4 quads on TIM 5");
	}
	printf("test: FRIE's sky (oracle: its frame emulated on the same RAM, sway 0)\n");
	{
		bust_pano_quad q[BUST_PANO_MAX_QUADS];
		bust_pano_band b;
		bust_pano_band_build(rot, trans, 4, (bust_pano_form){ 0xfa, 2, 0x1ff }, proj_fn, &p, &b);
		struct { int odd, quad; f32 x0, y0, x3, y3; int u3, v3; } const want[] = {
			{ 0, 0, -103, 86, 25, 166, 79, 79 },
			{ 0, 1, -154, 128, 256, 212, 255, 167 },
			{ 0, 3, -52, 116, 51, 128, 63, 191 },
			{ 0, 6, -154, 296, 256, 212, 255, 167 },
			{ 1, 0, 256, 128, 666, 212, 255, 83 },
		};
		for (unsigned w = 0; w < sizeof want / sizeof want[0]; w++) {
			int h = -1;
			for (int k = 0; k < BUST_PANO_SLOTS; k++) {
				if (((b.first + k) & 1) == want[w].odd && b.half[k].ox > -300 && b.half[k].ox < 300) {
					h = k; break;
				}
			}
			int const n = content("FRIE", "stages.horizon.palm", 0, want[w].odd, 0, q);
			CHECK(h >= 0 && want[w].quad < n, "FRIE case %u: half %d, %d quads", w, h, n);
			if (h < 0 || want[w].quad >= n) {
				continue;
			}
			bust_pano_quad const *const e = &q[want[w].quad];
			f32 x0, y0, x3, y3;
			bust_pano_point(&b.half[h], e->bx[0], e->by[0], &x0, &y0);
			bust_pano_point(&b.half[h], e->bx[3], e->by[3], &x3, &y3);
			CHECK(x0 == want[w].x0 && y0 == want[w].y0 && x3 == want[w].x3 && y3 == want[w].y3 && e->u[3] == want[w].u3 && e->v[3] == want[w].v3,
				"FRIE case %u: (%.0f, %.0f)..(%.0f, %.0f) uv3 (%d, %d)", w, x0, y0, x3, y3, e->u[3], e->v[3]);
		}
		/* the half's list is kept between calls: under a sway the palm's top edge turns about (0x5c, 0xd2), its foot and
		 * the band's quads stay, and the sway's end puts the edge back */
		bust_pano_quad rest[BUST_PANO_MAX_QUADS];
		int const n0 = content("FRIE", "stages.horizon.palm", 0, 0, 0, rest);
		stage_script_do("T.self.sway = -0x100 return 0", 0);
		int const n1 = content("FRIE", "stages.horizon.palm", 0, 0, 0, q);
		s32 const c = bust_sin((-0x100 & 0xfff) + 0x400), sn = bust_sin(-0x100 & 0xfff);
		CHECK(n0 == 7 && n1 == 7, "FRIE A: %d and %d quads of 7", n0, n1);
		if (n0 == 7 && n1 == 7) {
			CHECK(q[0].bx[0] == floor12(c * -0x3c + sn * 0x50) + 0x5c && q[0].bx[1] == floor12(c * 0x14 + sn * 0x50) + 0x5c &&
				q[0].by[0] == floor12(sn * -0x3c + c * -0x50) + 0xd2 && q[0].by[1] == floor12(sn * 0x14 + c * -0x50) + 0xd2,
				"the swayed palm's top edge: (%d, %d) (%d, %d)", q[0].bx[0], q[0].by[0], q[0].bx[1], q[0].by[1]);
			CHECK(q[0].bx[0] != rest[0].bx[0] && q[0].bx[2] == rest[0].bx[2] && q[0].by[3] == rest[0].by[3], "the edge moved, the foot stays");
			CHECK(same_quads(&q[1], &rest[1], 6), "the band's quads are the same under a sway");
			stage_script_do("T.self.sway = 0 return 0", 0);
			CHECK(content("FRIE", "stages.horizon.palm", 0, 0, 0, q) == 7 && same_quads(q, rest, 7), "the sway's end: the rest list again");
		}
	}
	printf("test: HAM's bands\n");
	{
		bust_pano_quad q[BUST_PANO_MAX_QUADS];
		CHECK(content("HAM", "stages.horizon.skyline", 0, 0, 0, q) == 10 && content("HAM", "stages.horizon.skyline", 0, 1, 0, q) == 9, "HAM has 10 + 9 quads");
		CHECK(q[0].tex >= 0 && q[0].tex <= 2 && q[0].bx[1] == 95, "the last half's first quad: TIM slot %d", q[0].tex);
		bust_pano_band b;
		memset(&b, 0, sizeof b);
		b.gate = -0x800;
		CHECK(bust_pano_half_visible(def("HAM"), &b, 0) && !bust_pano_half_visible(def("HAM"), &(bust_pano_band){ .gate = -0x100 }, 0), "the yaw window culls a half");
		CHECK(bust_pano_half_visible(def("SYOW"), &b, 3), "other stages are never culled");
		bust_pano_def none;
		CHECK(!bust_pano_def_for("STRI", &none), "a stage without a panorama");
		CHECK(bust_pano_def_for("KAPO", &none) && none.by_index && none.ntex == 4, "KAPO's sky: four slots, content per half index");
	}
	test_quads();
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
