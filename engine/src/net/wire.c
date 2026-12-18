/* wire.c — the netplay session's messages, as bytes. */
#include "wire.h"

#include <string.h>

/* A bounded writer and reader: a field past the end marks them failed. */
typedef struct {
	u8 *p;
	int n, cap;
	bool bad;
} w_buf;

typedef struct {
	u8 const *p;
	int n, len;
	bool bad;
} r_buf;

static void w8(w_buf *const w, u32 const v)
{
	if (w->n + 1 > w->cap) {
		w->bad = true;
		return;
	}
	w->p[w->n++] = (u8)v;
}

static void w16(w_buf *const w, u32 const v)
{
	if (w->n + 2 > w->cap) {
		w->bad = true;
		return;
	}
	wr16(w->p + w->n, (u16)v);
	w->n += 2;
}

static void w32(w_buf *const w, u32 const v)
{
	if (w->n + 4 > w->cap) {
		w->bad = true;
		return;
	}
	wr32(w->p + w->n, v);
	w->n += 4;
}

static void w64(w_buf *const w, u64 const v)
{
	w32(w, (u32)v);
	w32(w, (u32)(v >> 32));
}

static void wtext(w_buf *const w, char const *const s, int const n)
{
	if (w->n + n > w->cap) {
		w->bad = true;
		return;
	}
	memset(w->p + w->n, 0, (size_t)n);
	size_t const l = strnlen(s, (size_t)n);
	memcpy(w->p + w->n, s, l);
	w->n += n;
}

static void wbytes(w_buf *const w, u8 const *const b, int const n)
{
	if (w->n + n > w->cap) {
		w->bad = true;
		return;
	}
	memcpy(w->p + w->n, b, (size_t)n);
	w->n += n;
}

static u32 r8(r_buf *const r)
{
	if (r->n + 1 > r->len) {
		r->bad = true;
		return 0;
	}
	return r->p[r->n++];
}

static u32 r16(r_buf *const r)
{
	if (r->n + 2 > r->len) {
		r->bad = true;
		return 0;
	}
	u32 const v = rd16(r->p + r->n);
	r->n += 2;
	return v;
}

static u32 r32(r_buf *const r)
{
	if (r->n + 4 > r->len) {
		r->bad = true;
		return 0;
	}
	u32 const v = rd32(r->p + r->n);
	r->n += 4;
	return v;
}

static u64 r64(r_buf *const r)
{
	u64 const lo = r32(r);
	return lo | (u64)r32(r) << 32;
}

static void rbytes(r_buf *const r, u8 *const b, int const n)
{
	if (r->n + n > r->len) {
		r->bad = true;
		return;
	}
	memcpy(b, r->p + r->n, (size_t)n);
	r->n += n;
}

static void rtext(r_buf *const r, char *const s, int const n)
{
	if (r->n + n > r->len) {
		r->bad = true;
		s[0] = 0;
		return;
	}
	memcpy(s, r->p + r->n, (size_t)n);
	s[n - 1] = 0;
	r->n += n;
}

static void w_check(w_buf *const w, bust_net_check const *const k)
{
	w32(w, (u32)k->score);
	w32(w, (u32)k->gauge);
	w16(w, k->last_move);
	w16(w, (u16)k->combo);
	w16(w, k->flags);
	w16(w, k->chain_state);
	w16(w, (u16)k->countdown);
	w16(w, k->timing_err);
	w16(w, (u16)k->energy);
	w16(w, (u16)k->attack_param);
}

static void r_check(r_buf *const r, bust_net_check *const k)
{
	k->score = (s32)r32(r);
	k->gauge = (s32)r32(r);
	k->last_move = (u16)r16(r);
	k->combo = (s16)r16(r);
	k->flags = (u16)r16(r);
	k->chain_state = (u16)r16(r);
	k->countdown = (s16)r16(r);
	k->timing_err = (u16)r16(r);
	k->energy = (s16)r16(r);
	k->attack_param = (s16)r16(r);
}

static void w_decision(w_buf *const w, bust_net_decision const *const d)
{
	w8(w, d->scanned);
	w32(w, (u32)d->scan.code);
	w8(w, d->scan.armed);
	w16(w, d->scan.err);
}

static void r_decision(r_buf *const r, bust_net_decision *const d)
{
	d->scanned = r8(r) != 0;
	d->scan.code = (s32)r32(r);
	d->scan.armed = r8(r) != 0;
	d->scan.err = (u16)r16(r);
}

int bust_msg_write(bust_msg const *const m, u8 *const out, int const cap)
{
	w_buf w = { out, 0, cap < BUST_NET_MSG_MAX ? cap : BUST_NET_MSG_MAX, false };
	w8(&w, m->type);
	switch (m->type) {
	case BUST_MSG_HELLO:
		w16(&w, m->u.hello.proto);
		w8(&w, m->u.hello.edition);
		w8(&w, m->u.hello.role);
		w32(&w, m->u.hello.content);
		w32(&w, m->u.hello.nonce);
		for (int i = 0; i < 4; i++) {
			w8(&w, m->u.hello.records[i]);
		}
		wtext(&w, m->u.hello.version, BUST_NET_VERSION);
		wtext(&w, m->u.hello.name, BUST_NET_NAME);
		break;
	case BUST_MSG_REFUSE:
		w8(&w, m->u.refuse.why);
		break;
	case BUST_MSG_PING:
		w64(&w, m->u.ping.t0);
		break;
	case BUST_MSG_PONG:
		w64(&w, m->u.pong.t0);
		w64(&w, m->u.pong.t1);
		w64(&w, m->u.pong.t2);
		break;
	case BUST_MSG_FE:
		if (m->u.fe.count > BUST_NET_FE_MAX) {
			return 0;
		}
		w16(&w, m->u.fe.gen);
		w32(&w, m->u.fe.first_tick);
		w8(&w, m->u.fe.count);
		for (int i = 0; i < m->u.fe.count; i++) {
			w16(&w, m->u.fe.pressed[i]);
			w16(&w, m->u.fe.held[i]);
			w8(&w, m->u.fe.point[i]);
			w8(&w, m->u.fe.stage[i]);
		}
		break;
	case BUST_MSG_ROUND:
		w16(&w, m->u.round.round);
		w32(&w, m->u.round.seed);
		w8(&w, (u8)m->u.round.dancer[0]);
		w8(&w, (u8)m->u.round.dancer[1]);
		w8(&w, m->u.round.costume[0]);
		w8(&w, m->u.round.costume[1]);
		w8(&w, (u8)m->u.round.stage);
		w8(&w, m->u.round.alt_song);
		w8(&w, m->u.round.lead);
		break;
	case BUST_MSG_LOADED:
		w16(&w, m->u.loaded.round);
		break;
	case BUST_MSG_START:
		w16(&w, m->u.start.round);
		w64(&w, m->u.start.at);
		break;
	case BUST_MSG_PADS:
		if (m->u.pads.count > BUST_NET_PADS_MAX) {
			return 0;
		}
		w32(&w, m->u.pads.first_tick);
		w8(&w, m->u.pads.count);
		for (int i = 0; i < m->u.pads.count; i++) {
			w16(&w, m->u.pads.held[i]);
		}
		break;
	case BUST_MSG_DECISION:
		w32(&w, m->u.decision.pulse);
		w8(&w, m->u.decision.scanned);
		w32(&w, (u32)m->u.decision.scan.code);
		w8(&w, m->u.decision.scan.armed);
		w16(&w, m->u.decision.scan.err);
		break;
	case BUST_MSG_CHECK:
		w32(&w, m->u.check.pulse);
		w32(&w, (u32)m->u.check.score);
		w32(&w, (u32)m->u.check.gauge);
		w16(&w, m->u.check.last_move);
		w16(&w, (u16)m->u.check.combo);
		w16(&w, m->u.check.flags);
		w16(&w, m->u.check.chain_state);
		w16(&w, (u16)m->u.check.countdown);
		w16(&w, m->u.check.timing_err);
		w16(&w, (u16)m->u.check.energy);
		w16(&w, (u16)m->u.check.attack_param);
		break;
	case BUST_MSG_END:
		w16(&w, m->u.end.round);
		w8(&w, m->u.end.rematch);
		break;
	case BUST_MSG_LEAVE:
		w8(&w, m->u.leave.why);
		break;
	case BUST_MSG_PAUSE:
		w16(&w, m->u.pause.round);
		w32(&w, m->u.pause.tick);
		break;
	case BUST_MSG_GO:
		w16(&w, m->u.go.round);
		w64(&w, m->u.go.at);
		w32(&w, m->u.go.tick);
		break;
	case BUST_MSG_ACK:
		w64(&w, m->u.ack.count);
		break;
	case BUST_MSG_CTRL:
		w32(&w, m->u.ctrl.held);
		break;
	case BUST_MSG_WATCH:
		w32(&w, m->u.watch.pulse);
		w32(&w, m->u.watch.tick);
		for (int i = 0; i < 2; i++) {
			w_decision(&w, &m->u.watch.d[i]);
		}
		for (int i = 0; i < 2; i++) {
			w_check(&w, &m->u.watch.k[i]);
		}
		break;
	case BUST_MSG_PROGRESS:
		w32(&w, m->u.progress.tick);
		break;
	case BUST_MSG_KEY:
		w8(&w, m->u.key.version);
		wbytes(&w, m->u.key.e, BUST_NET_PUB);
		wbytes(&w, m->u.key.s, BUST_NET_PUB);
		break;
	default:
		return 0;
	}
	return w.bad ? 0 : w.n;
}

bool bust_msg_read(u8 const *const in, int const len, bust_msg *const m)
{
	r_buf r = { in, 0, len, false };
	memset(m, 0, sizeof(*m));
	m->type = (u8)r8(&r);
	switch (m->type) {
	case BUST_MSG_HELLO:
		m->u.hello.proto = (u16)r16(&r);
		m->u.hello.edition = (u8)r8(&r);
		m->u.hello.role = (u8)r8(&r);
		m->u.hello.content = r32(&r);
		m->u.hello.nonce = r32(&r);
		for (int i = 0; i < 4; i++) {
			m->u.hello.records[i] = (u8)r8(&r);
		}
		rtext(&r, m->u.hello.version, BUST_NET_VERSION);
		rtext(&r, m->u.hello.name, BUST_NET_NAME);
		break;
	case BUST_MSG_REFUSE:
		m->u.refuse.why = (u8)r8(&r);
		break;
	case BUST_MSG_PING:
		m->u.ping.t0 = r64(&r);
		break;
	case BUST_MSG_PONG:
		m->u.pong.t0 = r64(&r);
		m->u.pong.t1 = r64(&r);
		m->u.pong.t2 = r64(&r);
		break;
	case BUST_MSG_FE:
		m->u.fe.gen = (u16)r16(&r);
		m->u.fe.first_tick = r32(&r);
		m->u.fe.count = (u8)r8(&r);
		if (m->u.fe.count > BUST_NET_FE_MAX) {
			return false;
		}
		for (int i = 0; i < m->u.fe.count; i++) {
			m->u.fe.pressed[i] = (u16)r16(&r);
			m->u.fe.held[i] = (u16)r16(&r);
			m->u.fe.point[i] = (u8)r8(&r);
			m->u.fe.stage[i] = (u8)r8(&r);
		}
		break;
	case BUST_MSG_ROUND:
		m->u.round.round = (u16)r16(&r);
		m->u.round.seed = r32(&r);
		m->u.round.dancer[0] = (s8)r8(&r);
		m->u.round.dancer[1] = (s8)r8(&r);
		m->u.round.costume[0] = (u8)r8(&r);
		m->u.round.costume[1] = (u8)r8(&r);
		m->u.round.stage = (s8)r8(&r);
		m->u.round.alt_song = (u8)r8(&r);
		m->u.round.lead = (u8)r8(&r);
		break;
	case BUST_MSG_LOADED:
		m->u.loaded.round = (u16)r16(&r);
		break;
	case BUST_MSG_START:
		m->u.start.round = (u16)r16(&r);
		m->u.start.at = r64(&r);
		break;
	case BUST_MSG_PADS:
		m->u.pads.first_tick = r32(&r);
		m->u.pads.count = (u8)r8(&r);
		if (m->u.pads.count > BUST_NET_PADS_MAX) {
			return false;
		}
		for (int i = 0; i < m->u.pads.count; i++) {
			m->u.pads.held[i] = (u16)r16(&r);
		}
		break;
	case BUST_MSG_DECISION:
		m->u.decision.pulse = r32(&r);
		m->u.decision.scanned = r8(&r) != 0;
		m->u.decision.scan.code = (s32)r32(&r);
		m->u.decision.scan.armed = r8(&r) != 0;
		m->u.decision.scan.err = (u16)r16(&r);
		break;
	case BUST_MSG_CHECK:
		m->u.check.pulse = r32(&r);
		m->u.check.score = (s32)r32(&r);
		m->u.check.gauge = (s32)r32(&r);
		m->u.check.last_move = (u16)r16(&r);
		m->u.check.combo = (s16)r16(&r);
		m->u.check.flags = (u16)r16(&r);
		m->u.check.chain_state = (u16)r16(&r);
		m->u.check.countdown = (s16)r16(&r);
		m->u.check.timing_err = (u16)r16(&r);
		m->u.check.energy = (s16)r16(&r);
		m->u.check.attack_param = (s16)r16(&r);
		break;
	case BUST_MSG_END:
		m->u.end.round = (u16)r16(&r);
		m->u.end.rematch = (u8)r8(&r);
		break;
	case BUST_MSG_LEAVE:
		m->u.leave.why = (u8)r8(&r);
		break;
	case BUST_MSG_PAUSE:
		m->u.pause.round = (u16)r16(&r);
		m->u.pause.tick = r32(&r);
		break;
	case BUST_MSG_GO:
		m->u.go.round = (u16)r16(&r);
		m->u.go.at = r64(&r);
		m->u.go.tick = r32(&r);
		break;
	case BUST_MSG_ACK:
		m->u.ack.count = r64(&r);
		break;
	case BUST_MSG_CTRL:
		m->u.ctrl.held = r32(&r);
		break;
	case BUST_MSG_WATCH:
		m->u.watch.pulse = r32(&r);
		m->u.watch.tick = r32(&r);
		for (int i = 0; i < 2; i++) {
			r_decision(&r, &m->u.watch.d[i]);
			m->u.watch.d[i].pulse = m->u.watch.pulse;
		}
		for (int i = 0; i < 2; i++) {
			r_check(&r, &m->u.watch.k[i]);
			m->u.watch.k[i].pulse = m->u.watch.pulse;
		}
		break;
	case BUST_MSG_PROGRESS:
		m->u.progress.tick = r32(&r);
		break;
	case BUST_MSG_KEY:
		m->u.key.version = (u8)r8(&r);
		rbytes(&r, m->u.key.e, BUST_NET_PUB);
		rbytes(&r, m->u.key.s, BUST_NET_PUB);
		break;
	default:
		return false;
	}
	return !r.bad;
}
