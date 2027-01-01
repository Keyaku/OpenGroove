/* netsync.c — a versus round played on two devices: the bookkeeping of the confirm pulses' judgements. */
#include "netsync.h"

#include <string.h>

void bust_net_sync_free(bust_net_sync *const n)
{
	bust_free(n->watch);
	bust_free(n->out);
	memset(n, 0, sizeof(*n));
}

bool bust_net_sync_init(bust_net_sync *const n, int const local)
{
	bust_net_sync_free(n);
	n->watch = bust_calloc(BUST_NET_WATCHES, sizeof(*n->watch));
	n->out = bust_calloc(BUST_NET_OUT, sizeof(*n->out));
	if (!n->watch || !n->out) {
		bust_net_sync_free(n);
		return false;
	}
	n->on = true;
	n->local = local & 1;
	return true;
}

void bust_net_sync_round(bust_net_sync *const n)
{
	bool const on = n->on, watching = n->watching, mixed = n->mixed;
	int const local = n->local;
	u32 const stalls = n->stalls, stall_ticks = n->stall_ticks, late_max = n->late_max, desyncs = n->desyncs, lost = n->lost;
	bust_net_watch *const watch = n->watch;
	bust_net_out *const out = n->out;
	memset(n, 0, sizeof(*n));
	n->watch = watch;
	n->out = out;
	n->on = on;
	n->watching = watching;
	n->mixed = mixed;
	n->local = local;
	n->stalls = stalls;
	n->stall_ticks = stall_ticks;
	n->late_max = late_max;
	n->desyncs = desyncs;
	n->lost = lost;
}

void bust_net_sync_watch_in(bust_net_sync *const n, bust_net_watch const *const w)
{
	if (w->pulse < n->pulse || w->pulse >= n->pulse + BUST_NET_WATCHES) {
		n->lost++;
		return;
	}
	int const i = (int)(w->pulse % BUST_NET_WATCHES);
	n->watch[i] = *w;
	n->watch_on[i] = true;
}

bool bust_net_sync_watch_take(bust_net_sync *const n, u32 const pulse, bust_net_watch *const out)
{
	int const i = (int)(pulse % BUST_NET_WATCHES);
	if (!n->watch_on[i] || n->watch[i].pulse != pulse) {
		return false;
	}
	*out = n->watch[i];
	n->watch_on[i] = false;
	return true;
}

void bust_net_sync_progress(bust_net_sync *const n, u32 const tick)
{
	if (tick > n->ready_tick) {
		n->ready_tick = tick;
	}
}

void bust_net_sync_decision(bust_net_sync *const n, bust_net_decision const *const d)
{
	if (d->pulse < n->pulse - (n->pending ? 1u : 0u) || d->pulse >= n->pulse + BUST_NET_INBOX) {
		n->lost++;
		return;
	}
	int const i = (int)(d->pulse % BUST_NET_INBOX);
	n->inbox[i] = *d;
	n->inbox_on[i] = true;
}

bool bust_net_sync_has(bust_net_sync const *const n, u32 const pulse)
{
	int const i = (int)(pulse % BUST_NET_INBOX);
	return n->inbox_on[i] && n->inbox[i].pulse == pulse;
}

bool bust_net_sync_take(bust_net_sync *const n, u32 const pulse, bust_net_decision *const out)
{
	if (!bust_net_sync_has(n, pulse)) {
		return false;
	}
	int const i = (int)(pulse % BUST_NET_INBOX);
	*out = n->inbox[i];
	n->inbox_on[i] = false;
	return true;
}

void bust_net_sync_pad(bust_net_sync *const n, u16 const held)
{
	if (n->pad_count >= BUST_NET_PADS) {
		n->lost++;
		return;
	}
	n->pads[(n->pad_head + n->pad_count) % BUST_NET_PADS] = held;
	n->pad_count++;
}

bool bust_net_sync_pop_pad(bust_net_sync *const n, u16 *const held)
{
	if (n->pad_count <= 0) {
		return false;
	}
	*held = n->pads[n->pad_head];
	n->pad_head = (n->pad_head + 1) % BUST_NET_PADS;
	n->pad_count--;
	return true;
}

void bust_net_sync_emit(bust_net_sync *const n, bust_net_out const *const o)
{
	if (n->out_count >= BUST_NET_OUT) {
		n->lost++;
		return;
	}
	n->out[(n->out_head + n->out_count) % BUST_NET_OUT] = *o;
	n->out_count++;
}

bool bust_net_sync_next_out(bust_net_sync *const n, bust_net_out *const o)
{
	if (n->out_count <= 0) {
		return false;
	}
	*o = n->out[n->out_head];
	n->out_head = (n->out_head + 1) % BUST_NET_OUT;
	n->out_count--;
	return true;
}

bust_net_check bust_net_check_of(bust_battle_ctx const *const c, int const p, u32 const pulse)
{
	bust_player_state const *const ps = &c->ps[p & 1];
	bust_net_check k;
	memset(&k, 0, sizeof(k));
	k.pulse = pulse;
	k.score = c->score[p & 1];
	k.gauge = c->gauge[p & 1];
	k.last_move = ps->last_move;
	k.combo = ps->combo;
	k.flags = (u16)(ps->flags & BUST_NET_CHECK_FLAGS);
	k.chain_state = ps->chain_state;
	k.countdown = ps->countdown;
	k.timing_err = ps->timing_err;
	k.energy = ps->energy;
	k.attack_param = ps->attack_param;
	return k;
}

bool bust_net_check_equal(bust_net_check const *const a, bust_net_check const *const b)
{
	return a->pulse == b->pulse && a->score == b->score && a->gauge == b->gauge && a->last_move == b->last_move
		&& a->combo == b->combo && a->flags == b->flags && a->chain_state == b->chain_state && a->countdown == b->countdown
		&& a->timing_err == b->timing_err && a->energy == b->energy && a->attack_param == b->attack_param;
}

/* Two checks of one side agree: every field, or (the other edition) every field but those in ticks. */
static bool same(bust_net_sync const *const n, bust_net_check const *const a, bust_net_check const *const b)
{
	if (!n->mixed) {
		return bust_net_check_equal(a, b);
	}
	bust_net_check x = *a;
	x.countdown = b->countdown;
	x.timing_err = b->timing_err;
	return bust_net_check_equal(&x, b);
}

bool bust_net_sync_own(bust_net_sync *const n, bust_net_check const both[2], bust_net_check *const out)
{
	u32 const pulse = both[0].pulse;
	int const i = (int)(pulse % BUST_NET_CHECKS);
	n->own[i][0] = both[0];
	n->own[i][1] = both[1];
	n->own_on[i] = true;
	n->done = pulse + 1;
	int const other = n->local ^ 1;
	if (n->theirs_on[i] && n->theirs[i].pulse == pulse) {
		n->theirs_on[i] = false;
		if (!same(n, &n->theirs[i], &both[other])) {
			n->desyncs++;
			*out = n->theirs[i];
			return true;
		}
	}
	return false;
}

bool bust_net_sync_theirs(bust_net_sync *const n, bust_net_check const *const c, bust_net_check *const out)
{
	int const i = (int)(c->pulse % BUST_NET_CHECKS);
	int const other = n->local ^ 1;
	if (n->own_on[i] && n->own[i][other].pulse == c->pulse) {
		if (!same(n, &n->own[i][other], c)) {
			n->desyncs++;
			*out = *c;
			return true;
		}
		return false;
	}
	n->theirs[i] = *c;
	n->theirs_on[i] = true;
	return false;
}
