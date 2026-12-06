/* test_collapse.c — an attack that lands plays the collapse and its sound (.claude/docs/mechanics/Cues.md, cues 0x09 / 0x0a).
 *
 * The attacked player's confirm plays attack_anim[attacker] (score_move_result): FRIE's 202, the two-part move whose first
 * half is clip 75, with its sound event (type 2) 0x09 at clip frame 16. The cue goes through play_clip_cues to a bank. */
#include "../src/app/battle_setup.h"
#include "../src/format/sfx.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

typedef struct { int plays; u32 frames, rate; } rec;
static rec played[0x10000 >> 8];
static u16 last_cue;

static void record(void *const user, int const slot, s16 const *const pcm, u32 const frames, u32 const rate, int const volume)
{
	(void)user; (void)slot; (void)pcm; (void)volume;
	rec *const r = &played[0];
	r->plays++; r->frames = frames; r->rate = rate;
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	(void)last_cue;
	bust_renderer *const r = bust_gfx_create(512, 256);
	/* the attacker's record 0x80054fcc: FRIE 202 (clips 75 / 76), KERY 201 (73 / 74), PINK 200 (71 / 72) */
	/* player 1 attacked (the human), then player 2 (the CPU: cpu_player_update's windup path) */
	static struct { int victim, attacker, clip; } const cases[] = { { 0, 2, 75 }, { 0, 4, 73 }, { 0, 6, 71 }, { 1, 0, 75 } };
	for (int ci = 0; ci < 4; ci++) {
		int const v = cases[ci].victim;
		static bust_scene sc;
		bust_scene_init(&sc);
		static bust_battle_state b;
		bust_battle_start(&b, as, 7, 0, 1, 2);   /* HEAT against FRIE on FRIE's stage */
		static bust_battle_setup st;
		bust_setup_init(&st, as, r, &sc);
		CHECK(bust_setup_load_round(&st, &b) && st.sfx, "the round loads, with its cue player");
		/* the collapse's sample is in the announcer's bank (JOCYUS_E sound 3) */
		bust_sound_cue const *c9 = NULL;
		for (int i = 0; i < st.announcer.cue_count; i++) {
			if (st.announcer.cues[i].cue == 0x09) {
				c9 = &st.announcer.cues[i];
			}
		}
		CHECK(c9 && c9->sound == 3, "cue 0x09 is the announcer bank's sound 3 (%d)", c9 ? c9->sound : -1);
		bust_sfx_set_player(st.sfx, record, NULL);
		int hit_clip = -1, hit_tick = -1, heard_tick = -1;
		for (int t = 0; t < 4000; t++) {
			if (heard_tick >= 0) {
				break;
			}
			/* the attack lands on player 1 at every confirm until its clip starts (attack_promote's result) */
			if (hit_clip < 0) {
				b.ctx.ps[v].flags |= BUST_PF_STEAL_PENDING;
				b.ctx.ps[v].attack_param = (s16)cases[ci].attacker;
			}
			int plays = played[0].plays;
			bust_battle_tick(&b);
			bust_setup_pose_dancers(&st, &b);
			if (hit_clip < 0 && b.dancer[v].clip >= 71 && b.dancer[v].clip <= 76) {
				hit_clip = b.dancer[v].clip; hit_tick = (int)b.clock.tick; plays = played[0].plays;
			}
			if (hit_clip >= 0 && played[0].plays > plays && c9 && played[0].frames == st.announcer.sounds[c9->sound].frames) {
				heard_tick = (int)b.clock.tick;
			}
		}
		printf("  victim %d, attacker %d: clip %d from tick %d, the collapse heard at tick %d (clip %d)\n", v, cases[ci].attacker, hit_clip,
			hit_tick, heard_tick, sc.actors[v].ev_clip);
		CHECK(hit_clip == cases[ci].clip, "the attacked player plays clip %d (%d)", cases[ci].clip, hit_clip);
		CHECK(heard_tick > hit_tick && sc.actors[v].ev_clip == cases[ci].clip, "its sound event plays cue 0x09 during the clip");
		bust_setup_free(&st);
	}
	bust_gfx_destroy(r);
	printf(failures ? "FAILED\n" : "OK\n");
	return failures ? 1 : 0;
}
