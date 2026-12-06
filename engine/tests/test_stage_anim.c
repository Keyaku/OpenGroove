/* test_stage_anim.c — the stages' VRAM animation is their behaviours (.claude/docs/decomp/overlay_stages.md "Stage palette
 * cycling"): no disc stage has extracted CLUT cyclers or texel moves, and the schedule player leaves a stage without any
 * alone (its textures unchanged over the frames). */
#include "../src/gfx/gfx.h"
#include "../src/model/stage_anim.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static u64 fnv(u64 h, void const *const p, size_t const n)
{
	u8 const *const b = (u8 const *)p;
	for (size_t i = 0; i < n; i++) {
		h = (h ^ b[i]) * 1099511628211uLL;
	}
	return h;
}

int main(int const argc, char **const argv)
{
	bust_assets *const a = argc > 1 && argv[1][0] ? bust_assets_open(argv[1]) : NULL;
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n");
		if (a) {
			bust_assets_close(a);
		}
		return 0;
	}
	printf("test: no disc stage has extracted schedules\n");
	for (int id = 0; id < 12; id++) {
		char const *code = bust_stage_code(id);
		bust_clut_cycler const *cyc = NULL;
		bust_texel_move const *tm = NULL;
		int const nc = bust_stage_anim_for(code, &cyc), nt = bust_stage_texel_for(code, &tm);
		CHECK(code[0] && nc == 0 && nt == 0, "stage %d (%s): %d cyclers, %d texel moves", id, code, nc, nt);
	}
	printf("test: the player leaves such a stage alone\n");
	bust_archive *const ar = bust_assets_archive(a, "STAGEE/ST_HAM.DFS");
	if (ar) {
		bust_renderer *const r = bust_gfx_create(512, 240);
		bust_stage st;
		CHECK(bust_stage_load(&st, ar), "HAM loads");
		for (int i = 0; i < st.tim_count; i++) {
			bust_texture t;
			if (bust_archive_texture(st.archive, st.tims[i].res_index, &t)) {
				st.tim_texture[i] = bust_gfx_upload_texture(r, &t);
			}
		}
		bust_stage_anim an;
		CHECK(bust_stage_anim_init(&an, "HAM", &st) && an.count == 0 && an.texel_count == 0, "no cyclers, no texel moves");
		u64 before = 1469598103934665603uLL, after = before;
		for (int i = 0; i < st.tim_count; i++) {
			bust_texture const *const t = st.tim_texture[i] ? bust_gfx_texture(r, st.tim_texture[i]) : NULL;
			if (t && t->clut) {
				before = fnv(before, t->clut, (size_t)t->clut_count * 512);
			}
		}
		for (int f = 0; f < 300; f++) {
			bust_stage_anim_frame(&an, &st, r, f, f > 100 ? 2 : 0);
		}
		for (int i = 0; i < st.tim_count; i++) {
			bust_texture const *const t = st.tim_texture[i] ? bust_gfx_texture(r, st.tim_texture[i]) : NULL;
			if (t && t->clut) {
				after = fnv(after, t->clut, (size_t)t->clut_count * 512);
			}
		}
		CHECK(before == after, "the palettes unchanged over 300 frames");
		bust_stage_anim_free(&an);
		bust_stage_free(&st);
		bust_gfx_destroy(r);
	}
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
