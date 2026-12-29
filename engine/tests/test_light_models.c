/* test_light_models.c — the LIGHTING row's models (.claude/docs/engine/SHADERS.md "Light models"): ORIGINAL, SOFT, OFF.
 *
 * The arithmetic without a disc: SOFT (bust_light_ncd_soft) is the original's NCDS facing a light and facing away, and
 * keeps a quarter of the light on a corner side-on to it, where the original has none; a normal longer than 1.0 and a
 * light that takes colour away are lit as the original lights them; both models' colour sums in 32 bits
 * (bust_light_narrow) are the 64-bit ones. With a disc tree: a battle frame
 * rendered under each model by the software renderer: SOFT is brighter than ORIGINAL, OFF changes more than SOFT, and each model's frame is the same on a second render. */
#include "../src/app/battle_setup.h"
#include "../src/game/chart.h"
#include "../src/game/roster.h"
#include "../src/model/light.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { FW = 512, FH = 256, MODELS = 3 };
static u32 frame[MODELS][FW * FH];

int main(int const argc, char **const argv)
{
	{
		/* one white light down +z at full strength, no back colour, a mid-grey corner */
		bust_light l;
		memset(&l, 0, sizeof l);
		for (int j = 0; j < 3; j++) {
			l.lcm[j][0] = 0x1000;
		}
		s16 const llm[3][3] = { { 0, 0, 0x1000 }, { 0, 0, 0 }, { 0, 0, 0 } };
		u8 const base[3] = { 128, 128, 128 };
		u8 o[3], s[3];
		bust_light_ncd_sqr(llm, &l, 0, 0, 0x1000, 0, base, o);
		bust_light_ncd_soft(llm, &l, 0, 0, 0x1000, 0, base, s);
		CHECK(o[0] == 128 && s[0] == o[0], "facing the light: SOFT is the original's (%d, %d)", s[0], o[0]);
		bust_light_ncd_sqr(llm, &l, 0, 0, -0x1000, 0, base, o);
		bust_light_ncd_soft(llm, &l, 0, 0, -0x1000, 0, base, s);
		CHECK(o[0] == 0 && s[0] == 0, "facing away: both dark (%d, %d)", s[0], o[0]);
		bust_light_ncd_sqr(llm, &l, 0x1000, 0, 0, 0, base, o);
		bust_light_ncd_soft(llm, &l, 0x1000, 0, 0, 0, base, s);
		CHECK(o[0] == 0 && s[0] == 32, "side-on: the original has none, SOFT a quarter (%d, %d)", o[0], s[0]);
		bust_light_ncd_sqr(llm, &l, 0, 0, 0x800, 0, base, o);
		bust_light_ncd_soft(llm, &l, 0, 0, 0x800, 0, base, s);
		CHECK(o[0] == 64 && s[0] == 72, "at 60 degrees: a half, and SOFT nine sixteenths (%d, %d)", o[0], s[0]);
		bust_light_ncd_soft(llm, &l, 0, 0, 0x800, 1, base, s);
		CHECK(s[0] == 40, "a squaring record squares SOFT's term as the original's (%d)", s[0]);
		/* a shiny record (a normal longer than 1.0, three squarings, a dark base): the highlight is the original's, and
		 * over the normal's whole turn SOFT is never under the original (a light of positive colour) */
		u8 const dark[3] = { 0x33, 0x33, 0x33 };
		bust_light_ncd_sqr(llm, &l, 0, 0, 7372, 3, dark, o);
		bust_light_ncd_soft(llm, &l, 0, 0, 7372, 3, dark, s);
		CHECK(o[0] == 255 && s[0] == o[0], "a long normal facing the light: SOFT keeps the highlight (%d, %d)", s[0], o[0]);
		int under = 0;
		for (int z = -7372; z <= 7372; z += 4) {
			for (int q = 0; q <= 3; q += 3) {
				bust_light_ncd_sqr(llm, &l, 0, 0, z, q, dark, o);
				bust_light_ncd_soft(llm, &l, 0, 0, z, q, dark, s);
				if (s[0] < o[0]) {
					under++;
				}
			}
		}
		CHECK(!under, "SOFT is never under the original (%d terms)", under);
		/* a light that takes colour away (a negative colour entry) beside one that adds: its term stays the original's, so
		 * no channel is under the original's whichever way the corner faces */
		bust_light dk;
		memset(&dk, 0, sizeof dk);
		dk.bk[0] = dk.bk[1] = dk.bk[2] = 0x90;
		for (int j = 0; j < 3; j++) {
			dk.lcm[j][0] = 0xc00; dk.lcm[j][1] = -0x1000;
		}
		s16 const two[3][3] = { { 0, 0, 0x1000 }, { 0, 0, -0x1000 }, { 0, 0, 0 } };
		bust_light_ncd_sqr(two, &dk, 0x1000, 0, 0, 0, base, o);
		bust_light_ncd_soft(two, &dk, 0x1000, 0, 0, 0, base, s);
		CHECK(o[0] == 72 && s[0] == 96, "side-on to a light and its dark opposite: the light alone wraps (%d, %d)", o[0], s[0]);
		under = 0;
		for (int z = -0x1000; z <= 0x1000; z += 4) {
			bust_light_ncd_sqr(two, &dk, 0, 0, z, 0, base, o);
			bust_light_ncd_soft(two, &dk, 0, 0, z, 0, base, s);
			if (s[0] < o[0]) {
				under++;
			}
		}
		CHECK(!under, "with a dark light SOFT is never under the original (%d terms)", under);
	}
	{   /* a light whose channels' sums stay within 32 bits: the narrow sums are the wide ones, under both models */
		u32 seed = 2024;
		int passed = 0, bad = 0;
		for (int t = 0; t < 4000; t++) {
			bust_light l;
			memset(&l, 0, sizeof l);
			s16 llm[3][3];
			for (int i = 0; i < 3; i++) {
				for (int j = 0; j < 3; j++) {
					seed = seed * 1664525u + 1013904223u;
					l.lcm[i][j] = (s16)(t % 4 == 3 ? (s32)((seed >> 8) % 65536u) - 32768 : (s32)((seed >> 8) % 16385u) - 8192);
					seed = seed * 1664525u + 1013904223u;
					llm[i][j] = (s16)((s32)((seed >> 8) % 8193u) - 4096);
				}
				seed = seed * 1664525u + 1013904223u;
				l.bk[i] = (u8)(seed >> 8);
			}
			if (!bust_light_narrow(&l)) {
				continue;
			}
			passed++;
			for (int k = 0; k < 40; k++) {
				s32 n[3];
				for (int c = 0; c < 3; c++) {
					seed = seed * 1664525u + 1013904223u;
					n[c] = (s32)((seed >> 8) % 16385u) - 8192;   /* past 1.0 too: the shiny records' normals */
				}
				seed = seed * 1664525u + 1013904223u;
				u32 const rgb = (seed >> 8) & 0xffffffu;
				int const sqr = k % 4;
				if (bust_light_sqr_rgb(llm, &l, n[0], n[1], n[2], sqr, rgb, true) != bust_light_sqr_rgb(llm, &l, n[0], n[1], n[2], sqr, rgb, false)
					|| bust_light_soft_rgb(llm, &l, n[0], n[1], n[2], sqr, rgb, true) != bust_light_soft_rgb(llm, &l, n[0], n[1], n[2], sqr, rgb, false)) {
					bad++;
				}
			}
		}
		CHECK(passed > 2000 && passed < 4000, "lights whose sums stay within 32 bits, and others (%d of 4000)", passed);
		CHECK(bad == 0, "%d colours whose 32-bit sums are not the 64-bit ones", bad);
	}
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree: the arithmetic alone\n%s\n", failures ? "FAILURES" : "OK"); return failures ? 1 : 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	bust_renderer *const r = bust_gfx_create(FW, FH);
	static bust_battle_state b;
	static bust_battle_setup s;
	static bust_scene scn;
	bust_battle_start(&b, as, 7, bust_roster_id("FRIE"), 1, bust_chart_stage_of("FRIE"));
	bust_scene_init(&scn);
	bust_setup_init(&s, as, r, &scn);
	if (!bust_setup_load_round(&s, &b)) {
		printf("no round; skipped\nOK\n"); return 0;
	}
	b.autoplay = 1;
	for (int t = 1; t <= 900; t++) {
		bust_battle_tick(&b);
		bust_setup_pose_dancers(&s, &b);
		bust_setup_step_camera(&s, 1);
	}
	/* the settings' order: ORIGINAL, SOFT (scene.light_model 0, 1), then OFF (light_enabled) */
	static char const *const name[MODELS] = { "ORIGINAL", "SOFT", "OFF" };
	f64 mean[MODELS];
	for (int pass = 0; pass < 2; pass++) {
		for (int m = 0; m < MODELS; m++) {
			scn.light_enabled = m != 2;
			scn.light_model = m == 2 ? 0 : m;
			bust_gfx_begin(r, 0);
			bust_scene_render(&scn, r);
			bust_gfx_end(r);
			u32 const *const px = bust_gfx_pixels(r);
			if (pass) {
				CHECK(!memcmp(px, frame[m], sizeof frame[m]), "%s: the same frame on a second render", name[m]); continue;
			}
			memcpy(frame[m], px, sizeof frame[m]);
			u64 sum = 0;
			for (int i = 0; i < FW * FH; i++) {
				sum += (px[i] >> 16 & 0xff) + (px[i] >> 8 & 0xff) + (px[i] & 0xff);
			}
			mean[m] = (f64)sum / (3.0 * FW * FH);
		}
	}
	int diff[MODELS] = { 0 }, darker = 0;
	for (int m = 1; m < MODELS; m++) {
		for (int i = 0; i < FW * FH; i++) {
			diff[m] += (frame[m][i] & 0xffffff) != (frame[0][i] & 0xffffff);
		}
	}
	for (int i = 0; i < FW * FH; i++) {
		for (int sh = 0; sh <= 16; sh += 8) {
			if ((int)(frame[1][i] >> sh & 0xff) < (int)(frame[0][i] >> sh & 0xff) - 8) {
				darker++; break;
			}
		}
	}
	printf("test: the light models on a FRIE battle frame: mean brightness ORIGINAL %.2f SOFT %.2f OFF %.2f; pixels changed SOFT %d OFF %d of %d\n",
		mean[0], mean[1], mean[2], diff[1], diff[2], FW * FH);
	CHECK(diff[1] > 2000 && mean[1] > mean[0], "SOFT lights more than ORIGINAL (%d pixels, %.2f against %.2f)", diff[1], mean[1], mean[0]);
	CHECK(diff[2] > diff[1], "OFF changes more than SOFT (%d pixels)", diff[2]);
	printf("  SOFT darker than ORIGINAL by more than 8 on a channel: %d pixels\n", darker);
	CHECK(darker <= FW * FH / 1000, "SOFT is not darker than ORIGINAL (%d pixels)", darker);
	bust_setup_free(&s);
	bust_gfx_destroy(r);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
