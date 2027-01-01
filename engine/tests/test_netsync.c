/* test_netsync.c — a versus round played on two devices (game/netsync.h, app/battle.c net_rules).
 *
 * Two battles stand for the two devices, each playing its own side, joined by a link that delivers what each sends a set
 * number of ticks later. Each side plays the same moves as in a versus round on one device (a policy of the side's own
 * state: chains on its turn, attacks, steals, misses), so the round's outcome (both scores and gauges) must be that
 * round's on both devices, at every delay: a decision that comes late is still taken before the next beat, a later one
 * holds the clock. A state one device got wrong is put right by its owner's check.
 */
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/game/netsync.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { NO_SCRIPT = -2, STAGE = 2, DANCER0 = 2, DANCER1 = 5, SEED = 7 };

/* The side's move at its next confirm, from its own state: the policy both the one-device round and the two devices play. */
static s32 policy(bust_battle_state const *const b, int const p, u32 const pulse)
{
	bust_player_state const *const ps = &b->ctx.ps[p];
	u32 const turn = BUST_BG_TURN(b->ctx.gate);
	if (ps->flags & BUST_PF_STEAL_PENDING) {
		return pulse % 3 == 0 ? -1 : BUST_CODE_STEAL;
	}
	if (turn == (u32)p + 1) {
		if ((pulse + (u32)p) % 9 == 4) {
			return -1;
		}
		return (ps->flags & BUST_PF_CHAIN_ACTIVE) ? (s32)(s16)ps->chain_state + 1 : 60;
	}
	if (turn != 0) {
		return NO_SCRIPT;
	}
	if (ps->energy > 0 && (pulse + (u32)p) % 4 == 1) {
		return BUST_CODE_ATTACK;
	}
	if ((pulse + (u32)p) % 7 == 3) {
		return -1;
	}
	if ((pulse + (u32)p) % 11 == 5) {
		return NO_SCRIPT;   /* the pad's own scan: nothing pressed */
	}
	return b->hud_count[p] > 0 && b->hud[p][b->hud_count[p] - 1].code > 0 ? b->hud[p][b->hud_count[p] - 1].code : 1;
}

/* The confirm pulses a battle has seen (its tick ran with the gate's confirm; the gate is the play phase's only). */
typedef struct {
	u32 pulses;
	u32 last_tick;
} counter;

static void script_side(bust_battle_state *const b, int const p, counter const *const k)
{
	s32 const code = policy(b, p, k->pulses);
	b->ctx.script_on[p] = code != NO_SCRIPT;
	b->ctx.script_code[p] = code;
}

static void count(bust_battle_state const *const b, counter *const k)
{
	if ((b->ctx.gate & BUST_BG_CONFIRM) && b->clock.tick != k->last_tick) {
		k->pulses++;
	}
	k->last_tick = b->clock.tick;
}

typedef struct {
	s32 score[2];
	s32 gauge[2];
	u32 pulses;
	u32 ticks;
	u32 held_clip[2];   /* ticks each side's dancer sat on a move clip that had run its length (holding or wrapping) */
} outcome;

/* Side p's dancer on a move clip (timed, not the idle's loop) that has run its length: it holds or wraps until a command. */
static bool clip_spent(bust_battle_state const *const b, int const p)
{
	bust_battle_dancer const *const d = &b->dancer[p];
	return b->phase == BUST_PHASE_PLAY && !d->looping && !d->direct && d->pair_clip < 0 && b->clock.tick - d->start_tick >= d->length;
}

/* The round on one device, both sides by the policy. */
static outcome one_device(bust_assets *const a)
{
	static bust_battle_state b;
	bust_battle_start_versus(&b, a, SEED, DANCER0, DANCER1, 0, 0, STAGE);
	counter k = { 0, 0 };
	outcome o;
	memset(&o, 0, sizeof(o));
	while (b.phase != BUST_PHASE_DONE && o.ticks < 40000) {
		script_side(&b, 0, &k);
		script_side(&b, 1, &k);
		bust_battle_set_pad(&b, 0);
		bust_battle_set_pad2(&b, 0);
		bust_battle_tick(&b);
		count(&b, &k);
		o.ticks++;
		for (int p = 0; p < 2; p++) {
			o.held_clip[p] += clip_spent(&b, p);
		}
	}
	o.pulses = k.pulses;
	for (int p = 0; p < 2; p++) {
		o.score[p] = b.ctx.score[p];
		o.gauge[p] = b.ctx.gauge[p];
	}
	CHECK(b.phase == BUST_PHASE_DONE, "the one-device round ends");
	bust_battle_free(&b);
	return o;
}

/* The link: what each device sends, delivered `delay` (+ up to `jitter`) steps later, in order. PROGRESS: the host's
 * resolved tick for its spectator (the session's PROGRESS), as an item of the test's own. */
enum { LINK_ITEMS = 1 << 16, PROGRESS = 99, WATCH_START = 100 };
typedef struct {
	u32 due;
	bust_net_out item;
} in_flight;
typedef struct {
	in_flight q[LINK_ITEMS];
	int head, count;
	u32 last_due;
	u32 seed;
} link_dir;

static void link_send(link_dir *const l, u32 const now, u32 const delay, u32 const jitter, bust_net_out const *const o)
{
	if (l->count >= LINK_ITEMS) {
		printf("FAIL: the test's link is full\n");
		failures++;
		return;
	}
	l->seed = l->seed * 1103515245u + 12345u;
	u32 due = now + delay + (jitter ? (l->seed >> 16) % (jitter + 1) : 0);
	if (due < l->last_due) {
		due = l->last_due;   /* in order, as the session's channel delivers */
	}
	l->last_due = due;
	l->q[(l->head + l->count) % LINK_ITEMS] = (in_flight){ due, *o };
	l->count++;
}

static void link_deliver(link_dir *const l, u32 const now, bust_battle_state *const to)
{
	while (l->count > 0 && l->q[l->head].due <= now) {
		bust_net_out const *const o = &l->q[l->head].item;
		if (o->kind == BUST_NET_OUT_PAD) {
			bust_battle_net_pad(to, o->held);
		} else if (o->kind == BUST_NET_OUT_DECISION) {
			bust_battle_net_decision(to, &o->decision);
		} else if (o->kind == BUST_NET_OUT_CHECK) {
			bust_battle_net_check(to, &o->check);
		} else if (o->kind == BUST_NET_OUT_WATCH) {
			bust_battle_net_watch(to, &o->watch);
		} else if (o->kind == PROGRESS) {
			bust_battle_net_progress(to, o->tick);
		}
		l->head = (l->head + 1) % LINK_ITEMS;
		l->count--;
	}
}

typedef struct {
	outcome side[2];   /* the round as each device ends it */
	u32 stalls[2], stall_ticks[2], late_max[2], desyncs[2], lost[2];
	outcome watch;     /* the spectator's (the host's pulses, WATCH_START steps behind) */
	u32 watch_desyncs, watch_held;
	u32 pad_off[2];    /* the round's ticks whose local pad history did not move by one sample (two: the matcher's windows halved) */
	u32 shown_moved[2];   /* ticks that left a pulse pending yet moved the shown scores (the camera's lead swinging before the pulse is whole) */
	u32 shown_whole[2];   /* pulses whose shown scores moved, both sides at once */
} two_outcome;

/* The round on two devices; `corrupt` > 0: device 1's copy of side 0's score is wrong by that much after that many pulses. */
static two_outcome two_devices(bust_assets *const a, u32 const delay, u32 const jitter, u32 const corrupt_after, s32 const corrupt)
{
	static bust_battle_state d[3];
	static link_dir to[3];
	memset(to, 0, sizeof(to));
	to[0].seed = 1;
	to[1].seed = 2;
	to[2].seed = 3;
	for (int i = 0; i < 3; i++) {
		bust_battle_start_versus(&d[i], a, SEED, DANCER0, DANCER1, 0, 0, STAGE);
		bust_battle_net_begin(&d[i], i < 2 ? i : -1);   /* the third watches */
	}
	counter kw = { 0, 0 };
	counter k[2] = { { 0, 0 }, { 0, 0 } };
	two_outcome r;
	memset(&r, 0, sizeof(r));
	bool corrupted = false;
	u32 step = 0;
	while ((d[0].phase != BUST_PHASE_DONE || d[1].phase != BUST_PHASE_DONE || d[2].phase != BUST_PHASE_DONE) && step < 60000) {
		for (int i = 0; i < 3; i++) {
			link_deliver(&to[i], step, &d[i]);
		}
		if (step >= WATCH_START && d[2].phase != BUST_PHASE_DONE) {   /* the spectator: behind, nobody's pad */
			bust_battle_set_pad(&d[2], 0);
			bust_battle_tick(&d[2]);
			if (d[2].net.stalled || bust_battle_net_waits(&d[2])) {
				r.watch_held++;
			} else {
				count(&d[2], &kw);
			}
		}
		for (int i = 0; i < 2; i++) {
			if (d[i].phase == BUST_PHASE_DONE) {
				continue;
			}
			script_side(&d[i], i, &k[i]);
			bust_battle_set_pad(&d[i], 0);
			bool const playing = d[i].phase == BUST_PHASE_PLAY;
			int const cursor = d[i].ctx.pad[i].cursor;
			s32 const shown0[2] = { bust_battle_shown_score(&d[i], 0), bust_battle_shown_score(&d[i], 1) };
			bust_battle_tick(&d[i]);
			bool const moved = bust_battle_shown_score(&d[i], 0) != shown0[0] || bust_battle_shown_score(&d[i], 1) != shown0[1];
			if (moved && d[i].net.pending) {   /* moved on a tick that leaves the other side's pulse still to come */
				r.shown_moved[i]++;
			} else if (moved) {
				r.shown_whole[i]++;
			}
			if (!d[i].net.stalled) {
				count(&d[i], &k[i]);
				r.side[i].ticks++;
				r.side[i].held_clip[i ^ 1] += clip_spent(&d[i], i ^ 1);   /* the other side's dancer, whose commands come late */
				int const moved = (d[i].ctx.pad[i].cursor - cursor + BUST_PAD_RING_LEN) % BUST_PAD_RING_LEN;
				if (playing && d[i].phase == BUST_PHASE_PLAY && moved != 1) {
					r.pad_off[i]++;
				}
			}
			bust_net_out o;
			while (bust_battle_net_out(&d[i], &o)) {
				if (o.kind == BUST_NET_OUT_WATCH) {
					link_send(&to[2], step, delay, jitter, &o);   /* the host's, to its spectator */
				} else {
					link_send(&to[i ^ 1], step, delay, jitter, &o);
				}
			}
		}
		bust_net_out pr;
		memset(&pr, 0, sizeof(pr));
		pr.kind = PROGRESS;
		pr.tick = bust_battle_net_ready(&d[0]);
		link_send(&to[2], step, delay, jitter, &pr);
		if (corrupt && !corrupted && d[1].net.done == corrupt_after && !d[1].net.pending) {
			d[1].ctx.score[0] += corrupt;
			corrupted = true;
		}
		step++;
	}
	for (int i = 0; i < 2; i++) {
		CHECK(d[i].phase == BUST_PHASE_DONE, "device %d's round ends (delay %u)", i, delay);
		r.side[i].pulses = k[i].pulses;
		for (int p = 0; p < 2; p++) {
			r.side[i].score[p] = d[i].ctx.score[p];
			r.side[i].gauge[p] = d[i].ctx.gauge[p];
		}
		r.stalls[i] = d[i].net.stall_ticks;
		r.late_max[i] = d[i].net.late_max;
		r.desyncs[i] = d[i].net.desyncs;
		r.lost[i] = d[i].net.lost;
		CHECK(r.pad_off[i] == 0, "device %d: one pad sample a tick into its player's history (%u ticks otherwise, delay %u)", i,
			r.pad_off[i], delay);
		CHECK(r.shown_moved[i] == 0 && r.shown_whole[i] > 0, "device %d: the camera's scores move only once a pulse is whole (%u ticks "
			"otherwise, %u moves, delay %u)", i, r.shown_moved[i], r.shown_whole[i], delay);
		bust_battle_free(&d[i]);
	}
	CHECK(d[2].phase == BUST_PHASE_DONE, "the spectator's round ends (delay %u)", delay);
	r.watch.pulses = kw.pulses;
	for (int p = 0; p < 2; p++) {
		r.watch.score[p] = d[2].ctx.score[p];
		r.watch.gauge[p] = d[2].ctx.gauge[p];
	}
	r.watch_desyncs = d[2].net.desyncs;
	bust_battle_free(&d[2]);
	CHECK(!corrupt || corrupted, "the corruption happened");
	return r;
}

static void same_round(outcome const *const ref, two_outcome const *const r, char const *const what)
{
	for (int i = 0; i < 2; i++) {
		for (int p = 0; p < 2; p++) {
			CHECK(r->side[i].score[p] == ref->score[p] && r->side[i].gauge[p] == ref->gauge[p],
				"%s: device %d ends side %d at score %d gauge %d, the one-device round at %d, %d", what, i, p,
				r->side[i].score[p], r->side[i].gauge[p], ref->score[p], ref->gauge[p]);
		}
		CHECK(r->side[i].pulses == ref->pulses, "%s: device %d saw %u pulses, the one-device round %u", what, i,
			r->side[i].pulses, ref->pulses);
		CHECK(r->lost[i] == 0, "%s: device %d dropped %u items", what, i, r->lost[i]);
	}
}

/* The queues and the checks on their own. */
static void test_sync_parts(void)
{
	bust_net_sync n = { 0 };
	bust_net_sync_init(&n, 1);
	CHECK(n.on && n.local == 1, "on, side 1");
	bust_net_decision d = { 3, true, { 50, true, 2 } }, got;
	bust_net_sync_decision(&n, &d);
	CHECK(bust_net_sync_has(&n, 3) && !bust_net_sync_has(&n, 2), "a decision ahead is held by its pulse");
	CHECK(bust_net_sync_take(&n, 3, &got) && got.scan.code == 50 && got.scan.armed && got.scan.err == 2, "taken as sent");
	CHECK(!bust_net_sync_take(&n, 3, &got), "taken once");
	d.pulse = BUST_NET_INBOX;
	bust_net_sync_decision(&n, &d);
	CHECK(n.lost == 1 && !bust_net_sync_has(&n, BUST_NET_INBOX), "one too far ahead is dropped");
	n.pulse = 5;
	d.pulse = 4;
	bust_net_sync_decision(&n, &d);
	CHECK(n.lost == 2, "one for a pulse gone is dropped");
	for (u16 i = 0; i < 5; i++) {
		bust_net_sync_pad(&n, (u16)(i * 3));
	}
	u16 h = 0;
	bool order = true;
	for (u16 i = 0; i < 5; i++) {
		order = order && bust_net_sync_pop_pad(&n, &h) && h == i * 3;
	}
	CHECK(order && !bust_net_sync_pop_pad(&n, &h), "the pad samples come out in order");
	bust_net_out o = { BUST_NET_OUT_PAD, 9, 0x42, { 0 }, { 0 }, { 0 }, 0 }, oo;
	bust_net_sync_emit(&n, &o);
	CHECK(bust_net_sync_next_out(&n, &oo) && oo.tick == 9 && oo.held == 0x42 && !bust_net_sync_next_out(&n, &oo), "one out");

	/* checks: the other side's (side 0 here) compared whichever comes first */
	bust_net_check both[2], theirs, owner;
	memset(both, 0, sizeof(both));
	both[0].pulse = both[1].pulse = 6;
	both[0].score = 100;
	theirs = both[0];
	CHECK(!bust_net_sync_own(&n, both, &owner) && !bust_net_sync_theirs(&n, &theirs, &owner), "equal checks: no desync");
	both[0].pulse = both[1].pulse = 7;
	theirs = both[0];
	theirs.score = 101;
	CHECK(!bust_net_sync_theirs(&n, &theirs, &owner), "theirs first: kept");
	CHECK(bust_net_sync_own(&n, both, &owner) && owner.score == 101 && n.desyncs == 1, "then ours differs: the owner's");

	/* the other edition: the fields in ticks differ without a desync, the others still count */
	both[0].pulse = both[1].pulse = 8;
	theirs = both[0];
	theirs.timing_err = 3;
	theirs.countdown = 40;
	CHECK(!bust_net_sync_theirs(&n, &theirs, &owner) && bust_net_sync_own(&n, both, &owner) && n.desyncs == 2,
		"same edition: a timing error in other ticks is a desync");
	n.mixed = true;
	both[0].pulse = both[1].pulse = 9;
	theirs = both[0];
	theirs.timing_err = 3;
	theirs.countdown = 40;
	CHECK(!bust_net_sync_theirs(&n, &theirs, &owner) && !bust_net_sync_own(&n, both, &owner) && n.desyncs == 2,
		"mixed: the timing error and the countdown are left out");
	both[0].pulse = both[1].pulse = 10;
	theirs = both[0];
	theirs.combo = 4;
	CHECK(!bust_net_sync_theirs(&n, &theirs, &owner) && bust_net_sync_own(&n, both, &owner) && n.desyncs == 3,
		"mixed: another field still is a desync");
	bust_net_sync_round(&n);
	CHECK(n.on && n.local == 1 && n.mixed && n.desyncs == 3 && n.pulse == 0 && n.out_count == 0, "a round clears all but the counts and the edition's mark");
	bust_net_sync_free(&n);
}

int main(int const argc, char **const argv)
{
	test_sync_parts();
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; the rounds skipped\n%s\n", failures ? "FAILED" : "OK");
		return failures != 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc content; the rounds skipped\n%s\n", failures ? "FAILED" : "OK");
		return failures != 0;
	}
	outcome const ref = one_device(a);
	printf("  one device: %u ticks, %u pulses, scores %d - %d, gauges %d - %d\n", ref.ticks, ref.pulses, ref.score[0],
		ref.score[1], ref.gauge[0], ref.gauge[1]);
	CHECK(ref.score[0] > 0 && ref.score[1] > 0, "both sides score");

	static u32 const delays[][2] = { { 0, 0 }, { 1, 0 }, { 3, 2 }, { 8, 6 }, { 14, 0 }, { 25, 10 }, { 60, 0 } };
	for (size_t i = 0; i < sizeof(delays) / sizeof(delays[0]); i++) {
		two_outcome const r = two_devices(a, delays[i][0], delays[i][1], 0, 0);
		char what[64];
		snprintf(what, sizeof(what), "delay %u+%u", delays[i][0], delays[i][1]);
		same_round(&ref, &r, what);
		CHECK(r.desyncs[0] == 0 && r.desyncs[1] == 0, "%s: no desync (%u, %u)", what, r.desyncs[0], r.desyncs[1]);
		CHECK(r.watch.score[0] == ref.score[0] && r.watch.score[1] == ref.score[1] && r.watch.gauge[0] == ref.gauge[0]
			&& r.watch.gauge[1] == ref.gauge[1] && r.watch.pulses == ref.pulses && r.watch_desyncs == 0,
			"%s: the spectator ends at %d - %d, %d - %d after %u pulses, %u desyncs (the round's %d - %d)", what, r.watch.score[0],
			r.watch.score[1], r.watch.gauge[0], r.watch.gauge[1], r.watch.pulses, r.watch_desyncs, ref.score[0], ref.score[1]);
		printf("  %s: the spectator held %u ticks\n", what, r.watch_held);
		printf("  %s: late at most %u / %u ticks, held %u / %u ticks\n", what, r.late_max[0], r.late_max[1], r.stalls[0],
			r.stalls[1]);
		printf("  %s: the other dancer on a spent clip %u / %u ticks (one device: %u / %u)\n", what, r.side[0].held_clip[1],
			r.side[1].held_clip[0], ref.held_clip[1], ref.held_clip[0]);
		/* its commands come late: its dancer's idle takes over past the game frame where one device's would apply, so at most
		 * the two ticks before that a pulse (without it, the whole delay a pulse: 290 ticks at 3+2, 745 at 8+6) */
		CHECK(r.side[0].held_clip[1] <= ref.held_clip[1] + 2u * ref.pulses && r.side[1].held_clip[0] <= ref.held_clip[0] + 2u * ref.pulses,
			"%s: the other side's dancer holds at most two ticks a pulse longer than on one device", what);
		if (delays[i][0] + delays[i][1] <= 10) {
			CHECK(r.stalls[0] == 0 && r.stalls[1] == 0, "%s: no tick held", what);
		}
		if (delays[i][0] >= 40) {
			CHECK(r.stalls[0] > 0 && r.stalls[1] > 0, "%s: the clocks hold for the decisions", what);
		}
	}

	/* device 1's copy of side 0 goes wrong: side 0's next check puts it right */
	two_outcome const c = two_devices(a, 5, 0, 20, 777);
	same_round(&ref, &c, "corrupted");
	CHECK(c.desyncs[1] >= 1 && c.desyncs[0] == 0, "the desync is found on device 1 only (%u, %u)", c.desyncs[0], c.desyncs[1]);

	printf("%s\n", failures ? "FAILED" : "OK");
	return failures != 0;
}
