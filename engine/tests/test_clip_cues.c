/* test_clip_cues.c — the dancers' clip sound events (anim_tick 0x80031b74, app/battle_setup.c): a battle on the disc plays
 * them through the cue player, not while the pause hides the dancers; the stage and dancer rules are content. */
#include "../src/app/battle_setup.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static int plays;
static void count(void *const user, int const slot, s16 const *const pcm, u32 const frames, u32 const rate, int const volume)
{
	(void)user; (void)slot; (void)pcm; (void)frames; (void)rate; (void)volume;
	plays++;
}

/* The type-2 events in the clips of a dancer's animation. */
static int sound_events(bust_anim const *const an)
{
	int n = 0;
	for (int c = 0; an && c < an->clip_count; c++) {
		for (int e = 0; e < an->clips[c].nevents; e++) {
			if (an->clips[c].events[e].type == 2) {
				n++;
			}
		}
	}
	return n;
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	bust_content const *const c = bust_content_get();
	CHECK(bust_content_stage_def(c, 1)->cue_remap_count == 14 && bust_content_stage_def(c, 0)->cue_remap_count == 0, "STRI's cue replacements (%d)", bust_content_stage_def(c, 1)->cue_remap_count);
	bust_char_def const *const ham = bust_content_character("HAM"), *const shop = bust_content_character("SHOP");
	CHECK(ham && ham->cue_chance_count == 1 && ham->cue_chance[0][0] == 0x1302 && ham->cue_chance[0][1] == 4, "HAM's one-in-four cue");
	CHECK(shop && shop->cue_dview_off_count == 1 && shop->cue_dview_off[0] == 0x1d03, "SHOP's Dance View cue");

	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	bust_scene_init(&sc);
	static bust_battle_state b;
	bust_battle_start(&b, a, 7, 0, 1, 0);
	static bust_battle_setup st;
	bust_setup_init(&st, a, r, &sc);
	CHECK(bust_setup_load_round(&st, &b) && st.sfx, "the round loads");
	if (st.sfx) {
		bust_sfx_set_player(st.sfx, count, NULL);
		printf("  sound events in the clips: %d and %d\n", sound_events(b.anim[0]), sound_events(b.anim[1]));
		for (int t = 0; t < 6000 && b.phase != BUST_PHASE_DONE; t++) {
			bust_battle_tick(&b);
			if (t & 1) {
				bust_setup_pose_dancers(&st, &b);
			}
		}
		printf("  cues played in the round: %d\n", plays);
		CHECK(plays > 0, "the clips' sound events play");
		int const before = plays;
		sc.dancers_hidden = true;
		for (int t = 0; t < 400; t++) {
			bust_battle_tick(&b);
			if (t & 1) {
				bust_setup_pose_dancers(&st, &b);
			}
		}
		CHECK(plays == before, "none while the pause hides the dancers (%d)", plays - before);
	}
	bust_setup_free(&st);
	bust_gfx_destroy(r);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
