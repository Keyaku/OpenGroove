/* test_early_cues.c — the clip sounds sent early (app/early_cues.h): the same round with a lead of 0 and of 12 ticks has the
 * same sounds, each at most 12 ticks earlier and never later, and goes the same way otherwise. */
#include "../src/app/battle_setup.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { PLAYS = 4096, TICKS = 6000, LEAD = 12 };
typedef struct { u32 tick, frames, rate; bool used; } play;
typedef struct { play p[PLAYS]; int n; u32 rng; bust_player_state ps[2]; } record;

static record *rec;
static bust_battle_state const *battle;

static void note(void *const user, int const slot, s16 const *const pcm, u32 const frames, u32 const rate, int const volume)
{
	(void)user; (void)slot; (void)pcm; (void)volume;
	if (rec->n < PLAYS) {
		rec->p[rec->n++] = (play){ battle->clock.tick, frames, rate, false };
	}
}

/* `off_at`: the tick the output changes back (the lead 0 from there on); 0 never. */
static void run(bust_assets *const a, bust_renderer *const r, int const lead, u32 const off_at, record *const out)
{
	static bust_scene sc;
	static bust_battle_state b;
	static bust_battle_setup st;
	memset(out, 0, sizeof *out);
	memset(&st, 0, sizeof st);
	memset(&b, 0, sizeof b);
	rec = out;
	battle = &b;
	bust_scene_init(&sc);
	bust_battle_start(&b, a, 7, 0, 1, 0);
	bust_setup_init(&st, a, r, &sc);
	CHECK(bust_setup_load_round(&st, &b) && st.sfx, "the round loads");
	if (st.sfx) {
		bust_sfx_set_player(st.sfx, note, NULL);
		for (int t = 0; t < TICKS && b.phase != BUST_PHASE_DONE; t++) {
			st.sound_lead = off_at && b.clock.tick >= off_at ? 0 : lead;
			bust_battle_tick(&b);
			bust_setup_pose_dancers(&st, &b);
		}
	}
	out->rng = b.ctx.rng.state;
	memcpy(out->ps, b.ctx.ps, sizeof out->ps);
	bust_setup_free(&st);
}

/* Each of `base`'s sounds in `early` at most LEAD ticks before; how many came the whole lead early. */
static int match(record const *const base, record *const early, char const *const what)
{
	int full = 0, lost = 0;
	for (int i = 0; i < base->n; i++) {
		play const *const w = &base->p[i];
		int k = 0;
		while (k < early->n && (early->p[k].used || early->p[k].frames != w->frames || early->p[k].rate != w->rate
			|| early->p[k].tick > w->tick + 1u || early->p[k].tick + LEAD + 1u < w->tick)) {
			k++;
		}
		if (k == early->n) {
			lost++;
			continue;
		}
		early->p[k].used = true;
		full += early->p[k].tick + LEAD <= w->tick + 1u;
	}
	printf("  %s: %d sounds, %d with the lead, %d the whole lead early, %d without a match\n", what, base->n, early->n, full, lost);
	CHECK(lost == 0, "%s: %d sounds lost or late", what, lost);
	CHECK(early->n >= base->n && early->n - base->n <= base->n / 20 + 1, "%s: %d sounds for %d", what, early->n, base->n);
	return full;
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
	bust_renderer *const r = bust_gfx_create(512, 256);
	static record base, early, half;
	run(a, r, 0, 0, &base);
	run(a, r, LEAD, 0, &early);
	run(a, r, LEAD, 2000, &half);
	CHECK(base.n > 20, "the round has sounds (%d)", base.n);
	CHECK(match(&base, &early, "lead") > base.n / 4, "a good part of them the whole lead early");
	match(&base, &half, "lead until tick 2000");
	int late = 0;
	for (int i = 0; i < half.n; i++) {
		late += half.p[i].tick > 2400;
	}
	int base_late = 0;
	for (int i = 0; i < base.n; i++) {
		base_late += base.p[i].tick > 2400;
	}
	CHECK(late == base_late, "after the output changed back the sounds are the plain ones (%d, %d)", late, base_late);
	CHECK(base.rng == early.rng && !memcmp(base.ps, early.ps, sizeof base.ps), "the round is the same one");
	bust_gfx_destroy(r);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
