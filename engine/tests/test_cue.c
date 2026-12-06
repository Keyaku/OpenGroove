/* test_cue.c — every battle sound goes through bust_cue_play, with the
 * original's cue ids and slots (decomp e_8002f628_sound.c, c_80022958_fx.c,
 * .claude/docs/mechanics/Cues.md).
 *
 * A reaction is queued by the rules and released on the third beat of the
 * bar (reaction_dispatch, 0x8002613c: `beat_counter % 4 == 2`) to voice slot
 * 0x17; a heat combo is cue 0xf at once; the miss is cue 0x15.
 */
#include "../src/app/battle.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { MAX_CUES = 256 };
static bust_cue cues[MAX_CUES];
static int beat_at[MAX_CUES];
static int ncues;
static bust_battle_state const *watch;

static void sink(void *const user, bust_cue const *const c)
{
	(void)user;
	if (ncues < MAX_CUES) {
		cues[ncues] = *c;
		beat_at[ncues] = watch ? watch->ctx.beat_counter : -1;
		ncues++;
	}
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	bust_exe exe;
	if (!a || !bust_exe_open(&exe, a)) {
		printf("no SCES_013.13; skipped\nOK\n"); return 0;
	}
	bust_cue_set_sink(sink, NULL);

	bust_battle_state b;
	bust_battle_start(&b, a, 7, 2, 1, 2);
	watch = &b;

	/* A queued reaction waits for the third beat of a bar, then goes to slot 0x17. */
	for (int i = 0; i < 700; i++) {
		bust_battle_tick(&b);   /* past the chart's lead-in */
	}
	ncues = 0;
	b.ctx.ev[b.ctx.ev_count].type = BUST_EV_REACTION;
	b.ctx.ev[b.ctx.ev_count].player = 0;
	b.ctx.ev[b.ctx.ev_count].arg = 0x21;
	b.ctx.ev_count++;
	int fired = -1;
	for (int i = 0; i < 600; i++) {
		if (fired >= 0) {
			break;
		}
		bust_battle_tick(&b);
		for (int k = 0; k < ncues; k++) {
			if (cues[k].voice_slot == BUST_CUE_REACTION_SLOT && cues[k].sfx_id == 0x21) {
				fired = k;
			}
		}
	}
	CHECK(fired >= 0, "the reaction is released");
	if (fired >= 0) {
		CHECK(beat_at[fired] % 4 == 2, "released on the third beat of the bar (beat %d)", beat_at[fired]);
		CHECK(cues[fired].volume == BUST_CUE_VOLUME_DEFAULT && cues[fired].tick_offset == 0, "default volume, now");
	}
	CHECK(b.reaction_pending == 0xffff && b.ctx.ev_count == 0, "the queue and the event list are drained");

	/* A heat combo is cue 0xf in any free slot. */
	ncues = 0;
	b.ctx.ev[0].type = BUST_EV_HEAT;
	b.ctx.ev[0].player = 0;
	b.ctx.ev[0].arg = 0;
	b.ctx.ev_count = 1;
	bust_battle_tick(&b);
	bool heat = false;
	for (int k = 0; k < ncues; k++) {
		if (cues[k].sfx_id == BUST_CUE_HEAT && cues[k].voice_slot == BUST_CUE_ANY_SLOT) {
			heat = true;
		}
	}
	CHECK(heat, "a heat event plays cue 0xf");

	/* The special-move voice is HIRO's alone (move set 8): one of cues 0x1707..0x170c. */
	for (int who = 0; who < 2; who++) {
		ncues = 0;
		b.ctx.moveset[0] = who ? 8 : 2;
		b.ctx.ev[0].type = BUST_EV_SPECIAL_VOICE;
		b.ctx.ev[0].player = 0;
		b.ctx.ev[0].arg = 0;
		b.ctx.ev_count = 1;
		bust_battle_tick(&b);
		int voice = -1;
		for (int k = 0; k < ncues; k++) {
			if (cues[k].sfx_id >= 0x1707 && cues[k].sfx_id <= 0x170c) {
				voice = cues[k].sfx_id;
			}
		}
		CHECK(who ? voice >= 0 : voice < 0, "special voice for move set %d: %#x", who ? 8 : 2, voice);
	}
	b.ctx.moveset[0] = 2;

	/* A combo event starts the dancer's spark burst (fx_start), which draws sprites and ends by itself. */
	b.ctx.ev[0].type = BUST_EV_COMBO_EXPR;
	b.ctx.ev[0].player = 0;
	b.ctx.ev[0].arg = 8;
	b.ctx.ev_count = 1;
	bust_battle_tick(&b);
	CHECK(bust_fx_active(&b.fx[0]) && !bust_fx_active(&b.fx[1]), "the event starts player 0's burst");
	int seen = 0;
	for (int i = 0; i < 40; i++) {
		bust_battle_tick(&b);
		if (b.fx_sprite_count[0] > 0) {
			seen = 1;
		}
	}
	CHECK(seen, "the burst has sprites to draw");
	for (int i = 0; i < 3000 && bust_fx_active(&b.fx[0]); i++) {
		bust_battle_tick(&b);
	}
	CHECK(!bust_fx_active(&b.fx[0]), "the burst ends");

	/* A round with a human who plays and one who does not: a battle has no score or miss cue (the miss cue 0x15 is the
	 * practice handler's); a missed armed move queues the reaction 0x15 one time in three (0x80020890). */
	for (int press = 0; press < 2; press++) {
		bust_battle_start(&b, a, 7, 2, 1, 2);
		watch = &b;
		ncues = 0;
		u32 last_gate = 0, bar_ticks = 0;
		for (int t = 0; t < 40000 && b.phase != BUST_PHASE_DONE; t++) {
			u32 held = 0;
			if (press && bar_ticks) {
				u32 const since = b.clock.tick - last_gate;
				if (since + 6 >= bar_ticks && since + 4 < bar_ticks) {
					held = BUST_PAD_CIRCLE;
				}
			}
			bust_battle_set_pad(&b, held);
			bust_battle_tick(&b);
			if (b.ctx.gate & BUST_BG_CONFIRM) {
				if (last_gate) {
					bar_ticks = b.clock.tick - last_gate;
				}
				last_gate = b.clock.tick;
			}
		}
		int miss = 0, other_slot = 0;
		for (int k = 0; k < ncues; k++) {
			if (cues[k].sfx_id == BUST_CUE_MISS && cues[k].voice_slot != BUST_CUE_REACTION_SLOT) {
				miss++;
			}
			if (cues[k].voice_slot != BUST_CUE_ANY_SLOT && cues[k].voice_slot != BUST_CUE_REACTION_SLOT) {
				other_slot++;
			}
		}
		printf("  human %s: %d cues, %d miss\n", press ? "plays" : "idles", ncues, miss);
		CHECK(other_slot == 0, "only the free-slot and reaction-slot cues occur");
		CHECK(miss == 0, "no miss cue in a battle (%d)", miss);
	}
	bust_battle_free(&b);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
