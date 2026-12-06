/* test_run.c — a whole run, headless: round after round on the ladder.
 *
 * Each round the setup must load the stage, the opponent and the costume the
 * ladder chose (the ladder's table is read from the EXE: the oracle is the
 * EXE's own opponent rows and file-name tables, not the code under test), a
 * mirror match must put the opponent in costume B (the PLAYER3E / PLAYER4
 * trees, selector `id | 0x10`), the run must end at cursor 12 with the
 * clear recorded and the hook fired once, and a lost round must end the
 * run with scene kind 5 and no record.
 */
#include "../src/app/battle_setup.h"
#include "../src/app/run.h"
#include "../src/game/roster.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static int hooks;
static bust_run_result last_result;
static void hook(void *const user, bust_run_result const *r)
{
	(void)user;
	hooks++;
	last_result = *r;
}

/* Decides the round as the original's comparison would for a human who
 * is ahead (or behind): the same path the song's end takes. */
static void decide(bust_battle_state *const b, bool const win)
{
	b->ctx.score[0] = win ? 1000000 : 0;
	b->ctx.score[1] = win ? 0 : 1000000;
	b->ctx.ps[0].flags &= ~(u16)BUST_PF_AHEAD;
	b->ctx.ps[1].flags &= ~(u16)BUST_PF_AHEAD;
	b->phase = BUST_PHASE_SONG_END;
	for (int p = 0; p < 2; p++) {
		b->dancer[p].finished = false;
		b->dancer[p].looping = false;
		b->dancer[p].start_tick = b->clock.tick;
		b->dancer[p].length = 1;
	}
	for (int i = 0; i < 3000 && b->phase != BUST_PHASE_DONE; i++) {
		bust_battle_tick(b);   /* the result phase takes 60 ticks and the clips */
	}
}

static bool has(char const *const s, char const *const sub) { return strstr(s, sub) != NULL; }

/* One run. `win_rounds` rounds are won (12 for a clear); the next is lost. */
static int play_run(bust_assets *a, bust_renderer *r, bust_scene *scene, int const human, int const difficulty,
	int const win_rounds, bust_records *rec, int *const mirror_rounds)
{
	bust_battle_state b;
	bust_run run;
	bust_battle_setup setup;
	bust_battle_start(&b, a, 7, human, difficulty, -1);
	bust_run_start(&run, human, difficulty, rec);
	bust_run_set_hook(&run, hook, NULL);
	bust_setup_init(&setup, a, r, scene);
	hooks = 0;
	*mirror_rounds = 0;
	int rounds = 0;
	for (;;) {
		int const cursor = b.ladder.cursor;
		int const want_opp = (int)(s8)b.data.ladder[b.ladder.row][cursor];
		CHECK(b.stage == want_opp, "round %d: the battle is on the EXE ladder's opponent %d (got %d)", cursor + 1, want_opp, b.stage);
		CHECK(bust_setup_load_round(&setup, &b), "round %d loads", cursor + 1);
		rounds++;
		/* The stage, the dancers and the costume the ladder chose. */
		int const mine = bust_dancer_mirror_id(human);
		bool const mirror = mine == want_opp;
		if (mirror) {
			(*mirror_rounds)++;
		}
		CHECK(setup.stage_id == want_opp && scene->stage == &setup.stage && setup.stage_loaded, "round %d: stage %d loaded", cursor + 1, want_opp);
		CHECK(setup.dancer_id[0] == human && setup.dancer_id[1] == want_opp, "round %d: dancers %d vs %d", cursor + 1,
			setup.dancer_id[0], setup.dancer_id[1]);
		CHECK(setup.costume[0] == 0 && setup.costume[1] == (mirror ? 1 : 0), "round %d: costumes %d %d (mirror %d)", cursor + 1,
			setup.costume[0], setup.costume[1], mirror);
		CHECK(has(setup.mesh_path[0], mirror ? "PLAYER2/" : "PLAYER2/") && has(setup.mesh_path[0], bust_roster_codes[human]),
			"round %d: player 0 mesh %s", cursor + 1, setup.mesh_path[0]);
		CHECK(has(setup.mesh_path[1], mirror ? "PLAYER4/" : "PLAYER2/") && has(setup.mesh_path[1], bust_roster_codes[want_opp]),
			"round %d: player 1 mesh %s", cursor + 1, setup.mesh_path[1]);
		CHECK(has(setup.texture_path[1], mirror ? "PLAYER3E/" : "PLAYER1E/"), "round %d: player 1 texture %s", cursor + 1, setup.texture_path[1]);
		CHECK(setup.mesh_path[1][strlen(setup.mesh_path[1]) - 6] == 'B', "player 1 uses the B column");
		CHECK(scene->actor_count == 2 && scene->actors[0].mesh.node_count > 0 && scene->actors[1].mesh.node_count > 0,
			"round %d: both dancers are loaded", cursor + 1);
		CHECK(scene->actors[0].texture != 0 && scene->actors[1].texture != 0, "round %d: both bodies have a texture", cursor + 1);
		CHECK(!strcmp(scene->actors[1].code, bust_roster_codes[want_opp]), "round %d: actor 1 is %s", cursor + 1, scene->actors[1].code);
		CHECK(b.phase == BUST_PHASE_PLAY && b.ctx.score[0] == 0 && b.ctx.score[1] == 0, "round %d starts clean", cursor + 1);
		CHECK(b.ctx.ai_counter == b.ladder.ai_level && b.ladder.ai_level_saved == b.ladder.ai_level, "round %d: the counter is carried", cursor + 1);
		bust_setup_pose_dancers(&setup, &b);
		bust_setup_step_camera(&setup, 5);

		bool const win = rounds <= win_rounds;
		decide(&b, win);
		bust_run_step const st = bust_run_update(&run, &b);
		if (!win) {
			CHECK(st == BUST_RUN_STEP_ENDED && run.result.state == BUST_RUN_LOST && run.result.scene_kind == 5, "a lost round ends the run (scene 5)");
			break;
		}
		if (rounds == 12) {
			CHECK(st == BUST_RUN_STEP_ENDED && run.result.state == BUST_RUN_CLEARED && run.result.scene_kind == 0x1b,
				"the twelfth win clears the run (scene 0x1b)");
			break;
		}
		CHECK(st == BUST_RUN_STEP_NEXT_ROUND && b.phase == BUST_PHASE_PLAY && b.ladder.cursor == rounds, "round %d won: on to round %d", rounds, rounds + 1);
		CHECK(b.round_index == (u32)rounds, "the round counter");
		if (rounds > 13) {
			break;
		}
	}
	printf("  human %d, difficulty %d: %d rounds, %d costume-B rounds, ended %s, scene 0x%x\n", human, difficulty, rounds,
		*mirror_rounds, run.result.state == BUST_RUN_CLEARED ? "cleared" : "lost", run.result.scene_kind);
	CHECK(hooks == 1, "the hook fires once at the end (%d)", hooks);
	CHECK(bust_run_update(&run, &b) == BUST_RUN_STEP_ENDED && hooks == 1, "an ended run stays ended and silent");
	bust_setup_free(&setup);
	bust_battle_free(&b);
	return rounds;
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *a = bust_assets_open(argv[1]);
	bust_exe exe;
	size_t sz;
	if (!a || !bust_exe_open(&exe, a) || !bust_assets_file(a, "PLAYER4/P_KERYA4.DFS", &sz)) {
		printf("the disc tree lacks the executable or the PLAYER trees; skipped\nOK\n");
		return 0;
	}
	bust_renderer *r = bust_gfx_create(512, 240);
	bust_scene scene;
	bust_scene_init(&scene);

	/* A clear: twelve rounds, the human is KERY (4), a mirror match once. */
	bust_records rec;
	bust_records_init(&rec);
	int mirrors = 0;
	int rounds = play_run(a, r, &scene, 4, 1, 12, &rec, &mirrors);
	CHECK(rounds == 12, "twelve rounds were played (%d)", rounds);
	CHECK(mirrors == 1, "the ladder row holds the human's dancer once: one costume-B round (%d)", mirrors);
	CHECK(last_result.state == BUST_RUN_CLEARED && last_result.rounds_won == 12 && last_result.dancer == 4 && last_result.difficulty == 1,
		"the result: state %d rounds %d", last_result.state, last_result.rounds_won);
	CHECK(last_result.newly_cleared && last_result.total_score >= 12 * 1000000, "first clear, total %d", (int)last_result.total_score);
	CHECK(rec.cleared[4] == 1 && rec.clear_a == 1 && rec.clear_b == 0 && !rec.unlock5 && !rec.unlock3,
		"the record: KERY cleared, flag a (difficulty 1)");

	/* Cleared again, on easy: the dancer stays cleared and no flag moves. */
	play_run(a, r, &scene, 4, 0, 12, &rec, &mirrors);
	CHECK(rec.cleared[4] == 1 && rec.clear_a == 1 && rec.clear_b == 0 && !last_result.newly_cleared, "a second clear on easy changes no flag");

	/* A run lost in the third round: scene kind 5, nothing recorded. */
	bust_records lost;
	bust_records_init(&lost);
	rounds = play_run(a, r, &scene, 9, 2, 2, &lost, &mirrors);
	CHECK(rounds == 3 && last_result.state == BUST_RUN_LOST && last_result.rounds_won == 2 && last_result.scene_kind == 5,
		"lost in round %d: state %d, %d won", rounds, last_result.state, last_result.rounds_won);
	CHECK(!bust_records_all_cleared(&lost) && lost.cleared[9] == 0 && lost.clear_a == 0, "a lost run records nothing");

	/* The secret dancer plays as 5 for the mirror rule: opponent 5 wears costume B against dancer 12 (PET). */
	bust_records_init(&lost);
	play_run(a, r, &scene, 12, 1, 12, &lost, &mirrors);
	CHECK(mirrors == 1 && lost.cleared[12] == 1, "dancer 12 mirrors opponent 5 once and clears as 12 (%d)", mirrors);

	/* The human's costume chosen after the first opponent is picked (the select's confirm): a mirror opponent wears the other
	 * costume from round one, whichever the human took. */
	for (int cb = 0; cb < 2; cb++) {
		bust_battle_state b;
		bust_battle_setup setup;
		bust_battle_start(&b, a, 7, 4, 1, bust_dancer_mirror_id(4));
		bust_battle_set_human_costume(&b, cb != 0);
		bust_setup_init(&setup, a, r, &scene);
		CHECK(bust_setup_load_round(&setup, &b), "the mirror round loads (human costume %c)", cb ? 'B' : 'A');
		CHECK(setup.costume[0] == cb && setup.costume[1] == 1 - cb, "human costume %c: costumes %d %d, the opponent's the other",
			cb ? 'B' : 'A', setup.costume[0], setup.costume[1]);
		bust_setup_free(&setup);
		bust_battle_free(&b);
	}

	/* A marker stage's homes (ROBO's, set by its loader) do not carry into the next round of the same battle: the run's next
	 * round stands the dancers at its own stage's homes, as a fresh battle on that round does. */
	{
		bust_battle_state b, fresh;
		bust_run run;
		bust_records rr;
		bust_records_init(&rr);
		bust_battle_start(&b, a, 7, 4, 1, -1);
		bust_run_start(&run, 4, 1, &rr);
		s32 const high[2][3] = { { -600, -900, 0 }, { 600, -900, 0 } };
		bust_battle_set_markers(&b, high);
		decide(&b, true);
		CHECK(bust_run_update(&run, &b) == BUST_RUN_STEP_NEXT_ROUND, "the round is won: the next one starts");
		bust_battle_start(&fresh, a, 7, 4, 1, b.stage);
		CHECK(!b.markers_on, "the markers are the marker stage's round's alone");
		for (int p = 0; p < 2; p++) {
			CHECK(b.dancer[p].home[1] == fresh.dancer[p].home[1] && b.dancer[p].pos[1] == fresh.dancer[p].pos[1],
				"the next round's player %d at its stage's height (home y %d, fresh %d)", p, (int)b.dancer[p].home[1], (int)fresh.dancer[p].home[1]);
		}
		bust_battle_free(&b);
		bust_battle_free(&fresh);
	}

	/* A retry (Start in the continue countdown): the same round starts again, the AI level is forgotten,
	 * nothing is scored and the run goes on. */
	{
		bust_battle_state b;
		bust_run run;
		bust_battle_setup setup;
		bust_records rr;
		bust_records_init(&rr);
		bust_battle_start(&b, a, 7, 4, 1, -1);
		bust_run_start(&run, 4, 1, &rr);
		bust_setup_init(&setup, a, r, &scene);
		bust_setup_load_round(&setup, &b);
		int const stage = b.stage;
		b.ladder.ai_level = 0x30;
		b.ctx.score[0] = 0;
		b.ctx.score[1] = 1000000;
		b.ctx.ps[0].flags &= ~(u16)BUST_PF_AHEAD;
		b.phase = BUST_PHASE_SONG_END;
		for (int p = 0; p < 2; p++) {
			b.dancer[p].finished = false; b.dancer[p].looping = false; b.dancer[p].start_tick = b.clock.tick; b.dancer[p].length = 1;
		}
		u32 prev = 0;
		for (int i = 0; i < 4000 && b.phase != BUST_PHASE_DONE; i++) {
			u32 const held = (b.cd_state == 1 && prev == 0) ? BUST_PAD_START : 0;
			prev = held;
			bust_battle_set_pad(&b, held);
			bust_battle_tick(&b);
		}
		CHECK(b.phase == BUST_PHASE_DONE && b.result == BUST_ROUND_RETRY, "Start in the countdown ends the round as a retry (%d)", b.result);
		bust_run_step const st = bust_run_update(&run, &b);
		CHECK(st == BUST_RUN_STEP_NEXT_ROUND && run.result.state == BUST_RUN_ACTIVE, "a retry goes on");
		CHECK(b.phase == BUST_PHASE_PLAY && b.stage == stage && b.ladder.cursor == 0 && b.ctx.score[0] == 0 && b.ctx.score[1] == 0,
			"the same opponent, a clean round");
		CHECK(run.result.total_score == 0 && run.result.rounds_won == 0, "a retry scores nothing");
		bust_setup_free(&setup);
		bust_battle_free(&b);
	}

	/* Costume B against the mirror opponent of the first round: the opponent wears A (the first opponent is picked before
	 * the select's costume reaches the ladder) */
	{
		static bust_battle_state b;
		int const human = 2, stage = bust_dancer_stage(human);
		bust_battle_start(&b, a, 7, human, 1, stage);
		CHECK(b.ladder.moveset[1] == human && b.ladder.alt_costume[1] == 1, "the mirror opponent wears B against A");
		bust_battle_set_human_costume(&b, true);
		CHECK(b.ladder.alt_costume[0] == 1 && b.ladder.alt_costume[1] == 0, "against costume B it wears A (%d %d)", b.ladder.alt_costume[0], b.ladder.alt_costume[1]);
		bust_battle_free(&b);
	}

	bust_scene_free(&scene);
	bust_gfx_destroy(r);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
