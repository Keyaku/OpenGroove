/* session.c — a netplay session: two devices on one link, from the handshake to the rounds' ends. */
#include "session.h"

#include <stdio.h>
#include <string.h>

#include "../game/region.h"

#define HELLO_WAIT_US    5000000u   /* the other end's HELLO after the link opened */
#define PING_EARLY_US     250000u   /* before the round: the clocks settle */
#define PING_LATE_US     1000000u
#define START_LEAD_MIN_US 400000u   /* the song's start ahead of the host's decision */
#define START_LEAD_MAX_US 1500000u
#define GO_LEAD_MIN_US   1000000u   /* after a drop: the restart ahead of the host's GO */
#define GO_LEAD_MAX_US   3000000u
#define ACK_EVERY_US      250000u   /* an acknowledgement at most this often */
#define ACK_IDLE_US      1000000u   /* and one for a lone message (an ACK itself) only this often */

enum { RESUME_MARK = 0xfe, RESUME_LEN = 4 + 8 + 8 + 1 };
static u8 const RESUME_MAGIC[4] = { 'R', 'S', 'M', '1' };

static void close_with(bust_session *s, bust_net_why why, char const *text);

/* The outbox ring: [u16 length][bytes] entries, the seal numbers out_first.. in order. */
static void out_put(bust_session *const s, int const at, u8 const *const b, int const n)
{
	for (int i = 0; i < n; i++) {
		s->out[(at + i) % BUST_SESSION_OUTBOX] = b[i];
	}
}

static void out_get(bust_session const *const s, int const at, u8 *const b, int const n)
{
	for (int i = 0; i < n; i++) {
		b[i] = s->out[(at + i) % BUST_SESSION_OUTBOX];
	}
}

static int out_len(bust_session const *const s, int const at)
{
	u8 l[2];
	out_get(s, at, l, 2);
	return rd16(l);
}

/* Drops the oldest entry (the other has it, or the ring must make room). */
static void out_drop_one(bust_session *const s)
{
	int const n = 2 + out_len(s, s->out_head);
	s->out_head = (s->out_head + n) % BUST_SESSION_OUTBOX;
	s->out_used -= n;
	s->out_kept--;
	s->out_first++;
}

/* Hands the entries not yet sent to the link, in order, while it takes them. */
static void out_flush(bust_session *const s)
{
	if (s->relinking || s->resume_wait || !s->link || s->link->state != BUST_LINK_OPEN) {
		return;
	}
	int at = s->out_head;
	for (u64 k = s->out_first; k < s->out_first + s->out_kept; k++) {
		int const n = out_len(s, at);
		if (k >= s->out_sent) {
			u8 b[BUST_NET_LINK_MAX];
			out_get(s, at + 2, b, n);
			if (!bust_link_send(s->link, b, n)) {
				return;   /* the link's queue is full: the rest next pass */
			}
			s->out_sent = k + 1;
			s->msgs_out++;
		}
		at = (at + 2 + n) % BUST_SESSION_OUTBOX;
	}
}

/* A sealed message kept (its seal number keys.tx_n - 1). A full ring drops the oldest sent ones; one not yet sent cannot go. */
static void out_keep(bust_session *const s, u8 const *const b, int const n)
{
	if (!s->out) {   /* a session freed, or one that never began */
		return;
	}
	while (s->out_kept && s->out_used + 2 + n > BUST_SESSION_OUTBOX) {
		if (s->out_first >= s->out_sent) {
			close_with(s, BUST_NET_WHY_TIMEOUT, "the other end stopped taking messages");
			return;
		}
		out_drop_one(s);
	}
	if (!s->out_kept) {
		s->out_first = s->keys.tx_n - 1;
	}
	u8 l[2];
	wr16(l, (u16)n);
	int const at = (s->out_head + s->out_used) % BUST_SESSION_OUTBOX;
	out_put(s, at, l, 2);
	out_put(s, at + 2, b, n);
	s->out_used += 2 + n;
	s->out_kept++;
}

/* A message out: sealed once the keys are made (KEY alone goes in clear, before them), kept, and sent in order. */
static void send_msg(bust_session *const s, bust_msg const *const m)
{
	u8 buf[BUST_NET_MSG_MAX], sealed[BUST_NET_LINK_MAX];
	int const n = bust_msg_write(m, buf, sizeof(buf));
	if (n <= 0 || s->state == BUST_SESSION_CLOSED) {
		return;
	}
	if (!s->keyed) {
		if (m->type == BUST_MSG_KEY && bust_link_send(s->link, buf, n)) {
			s->msgs_out++;
		}
		return;
	}
	int const k = bust_net_seal(&s->keys, buf, n, sealed, sizeof(sealed));
	if (k <= 0) {
		return;
	}
	out_keep(s, sealed, k);
	out_flush(s);
}

static void close_with(bust_session *const s, bust_net_why const why, char const *const text)
{
	if (s->state == BUST_SESSION_CLOSED) {
		return;
	}
	s->state = BUST_SESSION_CLOSED;
	s->why = (u8)why;
	snprintf(s->why_text, sizeof(s->why_text), "%s", text ? text : bust_session_why(why));
	bust_log("net: session closed: %s", s->why_text);
}

char const *bust_session_why(bust_net_why const why)
{
	switch (why) {
	case BUST_NET_WHY_PROTO: return "another version of the game";
	case BUST_NET_WHY_EDITION: return "another edition of the disc";
	case BUST_NET_WHY_CONTENT: return "other dancers, stages or rules";
	case BUST_NET_WHY_BUSY: return "already playing";
	case BUST_NET_WHY_QUIT: return "the other player left";
	case BUST_NET_WHY_TIMEOUT: return "the connection was lost";
	case BUST_NET_WHY_ERROR: return "the other end broke the protocol";
	case BUST_NET_WHY_ROLE: return "one device waits for a controller, the other is a player";
	default: return "closed";
	}
}

void bust_session_begin(bust_session *const s, bust_link *const link, int const side, bust_msg_hello const *const hello,
	bust_net_identity const *const id)
{
	memset(s, 0, sizeof(*s));
	/* the two rings are a session's own memory, not the record's: a record that holds no session costs neither */
	s->out = bust_calloc(BUST_SESSION_OUTBOX, 1);
	s->in = bust_calloc(BUST_SESSION_INBOX, sizeof(*s->in));
	if (!s->out || !s->in) {
		bust_free(s->out); bust_free(s->in);
		s->out = NULL; s->in = NULL;
		bust_link_free(link);
		s->state = BUST_SESSION_CLOSED;
		snprintf(s->why_text, sizeof(s->why_text), "out of memory");
		return;
	}
	s->link = link;
	s->side = side & 1;
	s->mine = *hello;
	s->mine.proto = BUST_NET_PROTO;
	s->mine.role = (u8)s->side;
	s->state = link ? BUST_SESSION_LINKING : BUST_SESSION_CLOSED;
	s->kx_ready = bust_net_kx_begin(&s->kx, id);
	if (!s->kx_ready && link) {
		s->state = BUST_SESSION_CLOSED;
		s->why = BUST_NET_WHY_ERROR;
		snprintf(s->why_text, sizeof(s->why_text), "no randomness for the encryption");
		bust_log("net: session closed: %s", s->why_text);
	}
}

/* The other's KEY: the keys made, then HELLO (the first sealed message). */
static void take_key(bust_session *const s, bust_msg const *const m)
{
	if (m->u.key.version != BUST_NET_KX_VERSION) {
		close_with(s, BUST_NET_WHY_PROTO, NULL);
		return;
	}
	if (!bust_net_kx_finish(&s->kx, s->side, m->u.key.e, m->u.key.s, &s->keys)) {
		close_with(s, BUST_NET_WHY_ERROR, "the other end's keys are unusable");
		return;
	}
	memcpy(s->their_id, m->u.key.s, BUST_NET_PUB);
	bust_net_wipe(&s->kx, sizeof(s->kx));
	s->keyed = true;
	char fp[9];
	bust_net_fingerprint(s->their_id, fp);
	bust_log("net: encrypted: the other's key %s, check code %03u %03u", fp, (unsigned)(s->keys.code / 1000), (unsigned)(s->keys.code % 1000));
	bust_msg h;
	memset(&h, 0, sizeof(h));
	h.type = BUST_MSG_HELLO;
	h.u.hello = s->mine;
	send_msg(s, &h);
}

/* RESUME on a new link: the session's token and side, and the count of messages this end opened. */
static void send_resume(bust_session *const s)
{
	u8 plain[RESUME_LEN], out[BUST_NET_LINK_MAX];
	memcpy(plain, RESUME_MAGIC, 4);
	memcpy(plain + 4, s->keys.token, 8);
	wr32(plain + 12, (u32)s->keys.rx_n);
	wr32(plain + 16, (u32)(s->keys.rx_n >> 32));
	plain[20] = (u8)s->side;
	out[0] = RESUME_MARK;
	int const k = bust_net_seal_once(s->keys.resume, plain, RESUME_LEN, out + 1, sizeof(out) - 1);
	if (k > 0 && bust_link_send(s->link, out, k + 1)) {
		s->resume_sent = true;
	}
}

/* The other's RESUME: what it opened, so what to resend. False when it is not this session's (the new link is dropped). */
static bool take_resume(bust_session *const s, u8 const *const buf, int const n)
{
	u8 plain[64];
	if (n < 1 || buf[0] != RESUME_MARK || bust_net_open_once(s->keys.resume, buf + 1, n - 1, plain, sizeof(plain)) != RESUME_LEN
		|| memcmp(plain, RESUME_MAGIC, 4) != 0 || memcmp(plain + 4, s->keys.token, 8) != 0 || plain[20] != (u8)(s->side ^ 1)) {
		return false;
	}
	u64 const opened = rd32(plain + 12) | (u64)rd32(plain + 16) << 32;
	if (opened > s->keys.tx_n || (opened < s->out_first && s->out_kept) || (!s->out_kept && opened != s->keys.tx_n)) {
		close_with(s, BUST_NET_WHY_TIMEOUT, "the other end missed messages this end no longer has");
		return true;
	}
	while (s->out_kept && s->out_first < opened) {
		out_drop_one(s);
	}
	s->out_sent = opened;
	s->resume_wait = false;
	bust_log("net: the session goes on over the new link (%llu messages sent again)", (unsigned long long)(s->keys.tx_n - opened));
	out_flush(s);
	return true;
}

/* A message in: opened with the keys (KEY alone comes in clear, before them). False when the session closed over it. */
static bool read_in(bust_session *const s, u8 const *const buf, int const n, bust_msg *const m)
{
	if (!s->keyed) {
		if (!bust_msg_read(buf, n, m) || m->type != BUST_MSG_KEY) {
			close_with(s, BUST_NET_WHY_PROTO, "another version of the game (no key exchange)");
			return false;
		}
		return true;
	}
	u8 plain[BUST_NET_LINK_MAX];
	int const k = bust_net_open(&s->keys, buf, n, plain, sizeof(plain));
	if (k < 0) {
		close_with(s, BUST_NET_WHY_ERROR, "a message failed its check (tampered with, or another session's)");
		return false;
	}
	if (!bust_msg_read(plain, k, m)) {
		s->bad++;
		m->type = 0;
	}
	bust_net_wipe(plain, sizeof(plain));
	return true;
}

bool bust_session_open(bust_session const *const s)
{
	return s->state > BUST_SESSION_HELLO && s->state < BUST_SESSION_CLOSED;
}

static void flush_pads(bust_session *const s)
{
	if (s->pads.count == 0) {
		return;
	}
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_PADS;
	m.u.pads = s->pads;
	send_msg(s, &m);
	s->pads.count = 0;
}

static void flush_fe(bust_session *const s)
{
	if (s->fe_out.count == 0) {
		return;
	}
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_FE;
	m.u.fe = s->fe_out;
	send_msg(s, &m);
	s->fe_out.count = 0;
}

static void push_in(bust_session *const s, bust_net_out const *const o)
{
	if (!s->in) {
		return;
	}
	if (s->in_count >= BUST_SESSION_INBOX) {
		close_with(s, BUST_NET_WHY_ERROR, "the battle's items were not taken");
		return;
	}
	s->in[(s->in_head + s->in_count) % BUST_SESSION_INBOX] = *o;
	s->in[(s->in_head + s->in_count) % BUST_SESSION_INBOX].round = s->round;
	s->in_count++;
}

static void take_hello(bust_session *const s, bust_msg_hello const *const h)
{
	s->theirs = *h;
	s->hello_got = true;
	bust_net_why why = BUST_NET_WHY_NONE;
	u8 const want = s->side != 0 ? BUST_NET_ROLE_HOST : s->controller ? BUST_NET_ROLE_CONTROLLER
		: s->spectator ? BUST_NET_ROLE_SPECTATOR : BUST_NET_ROLE_PLAYER;
	if (h->proto != BUST_NET_PROTO) {
		why = BUST_NET_WHY_PROTO;
	} else if (h->nonce == s->mine.nonce) {
		why = BUST_NET_WHY_ERROR;   /* a program talking to itself */
	} else if (h->role != want) {
		why = s->side == 0 && h->role != BUST_NET_ROLE_HOST ? BUST_NET_WHY_ROLE : BUST_NET_WHY_ERROR;   /* another kind of guest; two hosts */
	} else if (!s->controller && h->edition != s->mine.edition
		&& (h->edition == BUST_REGION_JA || s->mine.edition == BUST_REGION_JA || s->spectator)) {
		why = BUST_NET_WHY_EDITION;   /* PAL and NTSC-U play each other (the same content in other ticks); not the Japanese, nor a spectator */
	} else if (!s->controller && h->content != s->mine.content) {
		why = BUST_NET_WHY_CONTENT;
	}
	if (why != BUST_NET_WHY_NONE) {
		bust_msg m;
		memset(&m, 0, sizeof(m));
		m.type = BUST_MSG_REFUSE;
		m.u.refuse.why = (u8)why;
		send_msg(s, &m);
		char text[96];
		snprintf(text, sizeof(text), "%s (%s, %s)", bust_session_why(why), h->name[0] ? h->name : "?", h->version);
		close_with(s, why, text);
		return;
	}
	s->mixed = !s->controller && h->edition != s->mine.edition;
	bust_log("net: playing with %s (%s, %s%s)", h->name[0] ? h->name : "?", h->version, s->link->what, s->mixed ? ", the other edition" : "");
	s->state = BUST_SESSION_LOBBY;
}

static void take_pong(bust_session *const s, u64 const t0, u64 const t1, u64 const t2)
{
	u64 const t3 = s->now;
	if (t3 < t0 || t2 < t1) {
		return;
	}
	u64 const there = t2 - t1;
	u64 const total = t3 - t0;
	u32 const rtt = (u32)(total > there ? total - there : 0);
	s64 const offset = ((s64)(t1 - t0) + ((s64)t2 - (s64)t3)) / 2;
	s->clock[s->clock_next].offset = offset;
	s->clock[s->clock_next].rtt = rtt;
	s->clock_next = (s->clock_next + 1) % BUST_SESSION_CLOCKS;
	if (s->clocks < BUST_SESSION_CLOCKS) {
		s->clocks++;
	}
	int best = 0;
	for (int i = 1; i < s->clocks; i++) {
		if (s->clock[i].rtt < s->clock[best].rtt) {
			best = i;
		}
	}
	s->rtt_us = s->clock[best].rtt;
	if (s->side == 1) {
		s->offset_us = s->clock[best].offset;
	}
	s->clock_known = true;
}

/* The host: both ends built the round; the song starts a little ahead, its own clock's instant sent. */
static void maybe_start(bust_session *const s)
{
	if (s->side != 0 || s->state != BUST_SESSION_LOADING || !s->loaded[0] || !s->loaded[1]) {
		return;
	}
	u64 lead = (u64)s->rtt_us * 2 + 150000u;
	lead = lead < START_LEAD_MIN_US ? START_LEAD_MIN_US : lead > START_LEAD_MAX_US ? START_LEAD_MAX_US : lead;
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_START;
	m.u.start.round = s->round;
	m.u.start.at = s->now + lead;
	send_msg(s, &m);
	s->start_at = m.u.start.at;
	s->state = BUST_SESSION_STARTING;
}

/* The host, both sides stopped: the later tick plays at an instant ahead, the earlier side starting as many ticks before. */
static void maybe_go(bust_session *const s)
{
	if (s->side != 0 || !s->paused[0] || !s->paused[1] || s->go_at || s->state != BUST_SESSION_PLAYING) {
		return;
	}
	u32 const hi = s->pause_ms[0] > s->pause_ms[1] ? s->pause_ms[0] : s->pause_ms[1];
	u32 const lo = s->pause_ms[0] < s->pause_ms[1] ? s->pause_ms[0] : s->pause_ms[1];
	u64 lead = (u64)s->rtt_us * 2 + 300000u;
	lead = lead < GO_LEAD_MIN_US ? GO_LEAD_MIN_US : lead > GO_LEAD_MAX_US ? GO_LEAD_MAX_US : lead;
	u64 const at = s->now + lead + (u64)(hi - lo) * 1000u;
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_GO;
	m.u.go.round = s->round;
	m.u.go.at = at;
	m.u.go.tick = hi;
	send_msg(s, &m);
	s->go_at = at - (u64)(hi - s->pause_ms[0]) * 1000u;
	bust_log("net: both sides stopped (at %u and %u ms of the song): going on in %llu ms", (unsigned)s->pause_ms[0], (unsigned)s->pause_ms[1],
		(unsigned long long)((s->go_at - s->now) / 1000));
}

static void take(bust_session *const s, bust_msg const *const m)
{
	s->msgs_in++;
	if (m->type == BUST_MSG_KEY) {
		if (!s->keyed) {
			take_key(s, m);
		}
		return;
	}
	if (m->type == BUST_MSG_HELLO) {
		take_hello(s, &m->u.hello);
		return;
	}
	if (m->type == BUST_MSG_REFUSE) {
		char text[96];
		snprintf(text, sizeof(text), "refused: %s", bust_session_why((bust_net_why)m->u.refuse.why));
		close_with(s, (bust_net_why)m->u.refuse.why, text);
		return;
	}
	if (m->type == BUST_MSG_LEAVE) {
		close_with(s, m->u.leave.why == BUST_NET_WHY_QUIT ? BUST_NET_WHY_QUIT : (bust_net_why)m->u.leave.why, NULL);
		return;
	}
	if (m->type == BUST_MSG_PING) {
		bust_msg r;
		memset(&r, 0, sizeof(r));
		r.type = BUST_MSG_PONG;
		r.u.pong.t0 = m->u.ping.t0;
		r.u.pong.t1 = s->now;
		r.u.pong.t2 = s->now;
		send_msg(s, &r);
		return;
	}
	if (m->type == BUST_MSG_PONG) {
		take_pong(s, m->u.pong.t0, m->u.pong.t1, m->u.pong.t2);
		return;
	}
	if (m->type == BUST_MSG_ACK) {
		while (s->out_kept && s->out_first < m->u.ack.count && s->out_first < s->out_sent) {
			out_drop_one(s);
		}
		return;
	}
	if (!bust_session_open(s)) {
		return;   /* nothing else before the handshake */
	}
	bust_net_out o;
	memset(&o, 0, sizeof(o));
	int const other = s->side ^ 1;
	switch (m->type) {
	case BUST_MSG_FE:
		if (m->u.fe.gen != s->round) {
			break;   /* an earlier select's */
		}
		for (int i = 0; i < m->u.fe.count; i++) {
			if (s->fe_count >= BUST_SESSION_FE) {
				close_with(s, BUST_NET_WHY_ERROR, "the select's inputs were not taken");
				break;
			}
			bust_session_fe *const e = &s->fe_in[(s->fe_head + s->fe_count) % BUST_SESSION_FE];
			e->tick = m->u.fe.first_tick + (u32)i;
			e->pressed = m->u.fe.pressed[i];
			e->held = m->u.fe.held[i];
			e->point = m->u.fe.point[i];
			e->stage = m->u.fe.stage[i];
			e->gen = m->u.fe.gen;
			s->fe_count++;
		}
		break;
	case BUST_MSG_ROUND:
		if (s->side == 1) {
			s->setup = m->u.round;
			s->round = m->u.round.round;
			s->setup_got = true;
			s->loaded[0] = s->loaded[1] = false;
			s->start_at = 0;
			s->end_choice[0] = s->end_choice[1] = 0;
			s->paused[0] = s->paused[1] = false;
			s->go_at = 0;
			if (!s->spectator) {
				s->in_count = 0;   /* a spectator may still watch the round before: its items stay, each tagged with its round */
			}
			s->pads.count = 0;
			/* the select's inputs stay: this side's select may be a few ticks behind the host's, whose end sent the round
			 * (its last ticks are queued here); a later select skips them by their generation (bust_netplay_select_next) */
			s->fe_out.count = 0;
			s->state = BUST_SESSION_LOADING;
		}
		break;
	case BUST_MSG_LOADED:
		if (m->u.loaded.round == s->round) {
			s->loaded[other] = true;
			maybe_start(s);
		}
		break;
	case BUST_MSG_START:
		if (s->side == 1 && m->u.start.round == s->round) {
			s->start_at = (u64)((s64)m->u.start.at - s->offset_us);
			s->state = BUST_SESSION_STARTING;
		}
		break;
	case BUST_MSG_PADS:
		o.kind = BUST_NET_OUT_PAD;
		for (int i = 0; i < m->u.pads.count; i++) {
			o.tick = m->u.pads.first_tick + (u32)i;
			o.held = m->u.pads.held[i];
			push_in(s, &o);
		}
		break;
	case BUST_MSG_DECISION:
		o.kind = BUST_NET_OUT_DECISION;
		o.decision = m->u.decision;
		push_in(s, &o);
		break;
	case BUST_MSG_CHECK:
		o.kind = BUST_NET_OUT_CHECK;
		o.check = m->u.check;
		push_in(s, &o);
		break;
	case BUST_MSG_END:
		if (m->u.end.round == s->round) {
			s->end_choice[other] = m->u.end.rematch ? 1 : 2;
		}
		break;
	case BUST_MSG_WATCH:
		if (s->spectator && s->side == 1) {
			o.kind = BUST_NET_OUT_WATCH;
			o.watch = m->u.watch;
			push_in(s, &o);
		}
		break;
	case BUST_MSG_PROGRESS:
		if (s->spectator && s->side == 1) {
			o.kind = BUST_NET_OUT_PROGRESS;
			o.tick = m->u.progress.tick;
			push_in(s, &o);
		}
		break;
	case BUST_MSG_CTRL:
		if (s->controller && s->side == 0) {
			s->ctrl_held = m->u.ctrl.held;
			s->ctrl_at = s->now;
		}
		break;
	case BUST_MSG_PAUSE:
		if (m->u.pause.round == s->round && s->state == BUST_SESSION_PLAYING && !s->paused[other]) {
			s->paused[other] = true;
			s->pause_ms[other] = m->u.pause.tick;
			bust_log("net: the other side stopped at %u ms of the song", (unsigned)m->u.pause.tick);
			maybe_go(s);
		}
		break;
	case BUST_MSG_GO:
		if (s->side == 1 && m->u.go.round == s->round && s->paused[1] && !s->go_at) {
			u64 const behind = m->u.go.tick > s->pause_ms[1] ? (u64)(m->u.go.tick - s->pause_ms[1]) * 1000u : 0;
			s->go_at = (u64)((s64)m->u.go.at - s->offset_us) - behind;
			bust_log("net: going on in %lld ms", (long long)((s64)s->go_at - (s64)s->now) / 1000);
		}
		break;
	default:
		break;
	}
}

/* The messages queued on a link that closed: the other end's LEAVE says more than the link's end. */
static void read_queued(bust_session *const s)
{
	u8 buf[BUST_NET_LINK_MAX];
	for (int k = 0; k < 4096 && s->state != BUST_SESSION_CLOSED; k++) {
		int const n = bust_link_recv(s->link, buf, sizeof(buf));
		bust_msg m;
		if (n <= 0) {
			break;
		}
		if (read_in(s, buf, n, &m) && m.type) {
			take(s, &m);
		}
	}
}

/* The count of messages opened, to the other end (it drops what it kept for a new link): often while they come, and once a
 * second for a lone one (the other's ACK). */
static void maybe_ack(bust_session *const s)
{
	u64 const opened = s->keys.rx_n;
	if (!s->keyed || !bust_session_open(s) || opened == s->acked_sent || s->now - s->ack_at < ACK_EVERY_US
		|| (opened - s->acked_sent <= 1 && s->now - s->ack_at < ACK_IDLE_US)) {
		return;
	}
	s->acked_sent = opened;
	s->ack_at = s->now;
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_ACK;
	m.u.ack.count = opened;
	send_msg(s, &m);
}

/* Nothing from the other end for BUST_SESSION_QUIET_US (what was waiting already read): the session ends. */
static bool too_quiet(bust_session *const s)
{
	if (!s->heard_at || s->now - s->heard_at <= BUST_SESSION_QUIET_US) {
		return false;
	}
	close_with(s, BUST_NET_WHY_TIMEOUT, s->relinking || s->resume_wait ? "the link broke and no new one came" : "nothing came from the other end for 10 s");
	return true;
}

void bust_session_pump(bust_session *const s, u64 const now_us)
{
	s->now = now_us;
	if (s->state == BUST_SESSION_CLOSED || s->state == BUST_SESSION_IDLE) {
		return;
	}
	if (s->relinking) {
		too_quiet(s);   /* a new link awaited (bust_session_relink) */
		return;
	}
	bust_link_pump(s->link, now_us);
	if (s->link->state == BUST_LINK_CLOSED) {
		if (!s->resume_wait) {
			read_queued(s);
		}
		if (s->state == BUST_SESSION_CLOSED) {
			return;
		}
		if (bust_session_open(s) && s->keyed) {
			bust_log("net: the link broke (%s): waiting for a new one", s->link->error[0] ? s->link->error : "closed");
			bust_link_free(s->link);
			s->link = NULL;
			s->relinking = true;
			s->resume_wait = false;
			return;
		}
		close_with(s, BUST_NET_WHY_TIMEOUT, s->link->error[0] ? s->link->error : NULL);
		return;
	}
	if (s->link->state != BUST_LINK_OPEN) {
		return;
	}
	if (s->state == BUST_SESSION_LINKING) {
		s->state = BUST_SESSION_HELLO;
		s->linked_at = now_us;
		s->heard_at = now_us;
		bust_msg m;
		memset(&m, 0, sizeof(m));
		m.type = BUST_MSG_KEY;
		m.u.key.version = BUST_NET_KX_VERSION;
		memcpy(m.u.key.e, s->kx.e_pub, BUST_NET_PUB);
		memcpy(m.u.key.s, s->kx.id.pub, BUST_NET_PUB);
		send_msg(s, &m);
	}
	u8 buf[BUST_NET_LINK_MAX];
	if (s->resume_wait) {   /* a new link: RESUME each way first */
		if (!s->resume_sent) {
			send_resume(s);
		}
		int const n = bust_link_recv(s->link, buf, sizeof(buf));
		if (n > 0 && !take_resume(s, buf, n)) {
			bust_log("net: a new link that is not this session's: dropped");
			bust_link_free(s->link);
			s->link = NULL;
			s->relinking = true;
			s->resume_wait = false;
			return;
		}
		if (n > 0) {
			s->heard_at = now_us;
		}
		if (s->resume_wait || s->state == BUST_SESSION_CLOSED) {
			too_quiet(s);
			return;
		}
	}
	for (int k = 0; k < 4096; k++) {
		int const n = bust_link_recv(s->link, buf, sizeof(buf));
		if (n <= 0) {
			break;
		}
		s->heard_at = now_us;
		bust_msg m;
		if (!read_in(s, buf, n, &m)) {
			return;
		}
		if (!m.type) {
			continue;
		}
		take(s, &m);
		if (s->state == BUST_SESSION_CLOSED) {
			return;
		}
	}
	if (s->state == BUST_SESSION_HELLO && now_us - s->linked_at > HELLO_WAIT_US) {
		close_with(s, BUST_NET_WHY_TIMEOUT, "no answer to the handshake: not the game?");
		return;
	}
	if (too_quiet(s)) {
		return;
	}
	u64 const every = s->state == BUST_SESSION_PLAYING ? PING_LATE_US : PING_EARLY_US;
	if (s->keyed && (!s->last_ping_us || now_us - s->last_ping_us >= every)) {
		s->last_ping_us = now_us;
		bust_msg m;
		memset(&m, 0, sizeof(m));
		m.type = BUST_MSG_PING;
		m.u.ping.t0 = now_us;
		send_msg(s, &m);
	}
	flush_pads(s);
	flush_fe(s);
	maybe_ack(s);
	out_flush(s);
	bust_link_pump(s->link, now_us);   /* what was queued goes now, not a pass later */
}

void bust_session_set_controller(bust_session *const s)
{
	s->controller = true;
	if (s->side == 1) {
		s->mine.role = BUST_NET_ROLE_CONTROLLER;
	}
}

void bust_session_set_spectator(bust_session *const s)
{
	s->spectator = true;
	if (s->side == 1) {
		s->mine.role = BUST_NET_ROLE_SPECTATOR;
	}
}

void bust_session_watch_round(bust_session *const s, bust_msg_round const *const setup, u64 const start_at, u64 const delay_us)
{
	if (!s->spectator || s->side != 0 || !bust_session_open(s)) {
		return;
	}
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_ROUND;
	m.u.round = *setup;
	send_msg(s, &m);
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_START;
	m.u.start.round = setup->round;
	m.u.start.at = start_at + delay_us;
	send_msg(s, &m);
}

void bust_session_watch_item(bust_session *const s, bust_net_watch const *const w)
{
	if (!s->spectator || s->side != 0 || !bust_session_open(s)) {
		return;
	}
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_WATCH;
	m.u.watch = *w;
	send_msg(s, &m);
}

void bust_session_watch_progress(bust_session *const s, u32 const tick)
{
	if (!s->spectator || s->side != 0 || !bust_session_open(s)) {
		return;
	}
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_PROGRESS;
	m.u.progress.tick = tick;
	send_msg(s, &m);
}

void bust_session_ctrl_out(bust_session *const s, u32 const held)
{
	if (!s->controller || s->side != 1 || !bust_session_open(s)) {
		return;
	}
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_CTRL;
	m.u.ctrl.held = held;
	send_msg(s, &m);
}

void bust_session_pause(bust_session *const s, u32 const tick, u32 const tick_us)
{
	if (s->state != BUST_SESSION_PLAYING || s->paused[s->side]) {
		return;
	}
	s->paused[s->side] = true;
	s->tick_us = tick_us ? tick_us : 20000u;
	s->pause_ms[s->side] = (u32)((u64)tick * s->tick_us / 1000u);   /* the song's time: the same on any edition's clock */
	bust_log("net: this side stopped at tick %u (%u ms of the song)", (unsigned)tick, (unsigned)s->pause_ms[s->side]);
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_PAUSE;
	m.u.pause.round = s->round;
	m.u.pause.tick = s->pause_ms[s->side];
	send_msg(s, &m);
	maybe_go(s);
}

bool bust_session_pause_asked(bust_session const *const s)
{
	return s->state == BUST_SESSION_PLAYING && s->paused[s->side ^ 1] && !s->paused[s->side];
}

u64 bust_session_go_at(bust_session const *const s) { return s->go_at; }

void bust_session_resumed(bust_session *const s)
{
	s->paused[0] = s->paused[1] = false;
	s->go_at = 0;
}

u32 bust_session_rtt_now(bust_session const *const s)
{
	return s->clocks ? s->clock[(s->clock_next + BUST_SESSION_CLOCKS - 1) % BUST_SESSION_CLOCKS].rtt : 0;
}

u64 bust_session_quiet(bust_session const *const s) { return s->heard_at && s->now > s->heard_at ? s->now - s->heard_at : 0; }

bool bust_session_relinking(bust_session const *const s) { return s->state != BUST_SESSION_CLOSED && s->relinking; }

void bust_session_relink(bust_session *const s, bust_link *const link)
{
	if (!s->relinking || !link) {
		bust_link_free(link);
		return;
	}
	bust_link_free(s->link);
	s->link = link;
	s->relinking = false;
	s->resume_wait = true;
	s->resume_sent = false;
}

void bust_session_leave(bust_session *const s, bust_net_why const why)
{
	if (s->state != BUST_SESSION_CLOSED && s->link && s->link->state == BUST_LINK_OPEN && !s->relinking && !s->resume_wait) {
		bust_msg m;
		memset(&m, 0, sizeof(m));
		m.type = BUST_MSG_LEAVE;
		m.u.leave.why = (u8)why;
		send_msg(s, &m);
		bust_link_pump(s->link, s->now);
	}
	close_with(s, why, "left");
}

void bust_session_free(bust_session *const s)
{
	bust_link_free(s->link);
	s->link = NULL;
	if (s->out) {
		bust_net_wipe(s->out, BUST_SESSION_OUTBOX);
	}
	bust_free(s->out); bust_free(s->in);
	s->out = NULL; s->in = NULL;
	s->out_used = 0; s->out_kept = 0; s->in_count = 0;
	bust_net_wipe(&s->kx, sizeof(s->kx));
	bust_net_wipe(&s->keys, sizeof(s->keys));
	if (s->state != BUST_SESSION_IDLE) {
		s->state = BUST_SESSION_CLOSED;
	}
}

void bust_session_fe_out(bust_session *const s, bust_session_fe const *const in)
{
	u32 const tick = in->tick;
	if (s->state != BUST_SESSION_LOBBY) {
		return;
	}
	if (s->fe_out.count > 0 && (s->fe_out.first_tick + s->fe_out.count != tick || s->fe_out.count >= BUST_NET_FE_MAX)) {
		flush_fe(s);
	}
	if (s->fe_out.count == 0) {
		s->fe_out.gen = s->round;
		s->fe_out.first_tick = tick;
	}
	s->fe_out.pressed[s->fe_out.count] = in->pressed;
	s->fe_out.held[s->fe_out.count] = in->held;
	s->fe_out.point[s->fe_out.count] = in->point;
	s->fe_out.stage[s->fe_out.count] = in->stage;
	s->fe_out.count++;
}

bool bust_session_fe_in(bust_session *const s, bust_session_fe *const out)
{
	if (s->fe_count <= 0) {
		return false;
	}
	*out = s->fe_in[s->fe_head];
	s->fe_head = (s->fe_head + 1) % BUST_SESSION_FE;
	s->fe_count--;
	return true;
}

void bust_session_round(bust_session *const s, bust_msg_round const *const setup)
{
	if (s->side != 0 || !bust_session_open(s)) {
		return;
	}
	/* the select's last inputs out first (the link keeps the order): the guest's select may be a few ticks behind this one's
	 * end and needs them; dropped here, it never reached its end */
	flush_fe(s);
	s->round++;
	s->setup = *setup;
	s->setup.round = s->round;
	s->loaded[0] = s->loaded[1] = false;
	s->start_at = 0;
	s->end_choice[0] = s->end_choice[1] = 0;
	s->paused[0] = s->paused[1] = false;
	s->go_at = 0;
	s->in_count = 0;
	s->pads.count = 0;
	s->fe_count = 0;
	s->fe_out.count = 0;
	s->state = BUST_SESSION_LOADING;
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_ROUND;
	m.u.round = s->setup;
	send_msg(s, &m);
}

void bust_session_loaded(bust_session *const s)
{
	if (s->state != BUST_SESSION_LOADING || s->loaded[s->side]) {
		return;
	}
	s->loaded[s->side] = true;
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_LOADED;
	m.u.loaded.round = s->round;
	send_msg(s, &m);
	maybe_start(s);
}

void bust_session_playing(bust_session *const s)
{
	if (s->state == BUST_SESSION_STARTING) {
		s->state = BUST_SESSION_PLAYING;
	}
}

void bust_session_end(bust_session *const s, bool const rematch)
{
	if (!bust_session_open(s)) {
		return;
	}
	flush_pads(s);
	s->state = BUST_SESSION_ENDED;
	s->end_choice[s->side] = rematch ? 1 : 2;
	bust_msg m;
	memset(&m, 0, sizeof(m));
	m.type = BUST_MSG_END;
	m.u.end.round = s->round;
	m.u.end.rematch = rematch;
	send_msg(s, &m);
}

void bust_session_lobby(bust_session *const s)
{
	if (!bust_session_open(s)) {
		return;
	}
	s->state = BUST_SESSION_LOBBY;
	s->start_at = 0;
	s->loaded[0] = s->loaded[1] = false;
	s->fe_out.count = 0;   /* the select starts again from its tick 0 on both ends; what is queued is the old one's */
}

void bust_session_battle_out(bust_session *const s, bust_net_out const *const o)
{
	if (!bust_session_open(s)) {
		return;
	}
	bust_msg m;
	memset(&m, 0, sizeof(m));
	if (o->kind == BUST_NET_OUT_PAD) {
		if (s->pads.count > 0 && (s->pads.first_tick + s->pads.count != o->tick || s->pads.count >= BUST_NET_PADS_MAX)) {
			flush_pads(s);
		}
		if (s->pads.count == 0) {
			s->pads.first_tick = o->tick;
		}
		s->pads.held[s->pads.count++] = o->held;
		return;
	}
	flush_pads(s);   /* in order: a decision after the samples before it */
	if (o->kind == BUST_NET_OUT_DECISION) {
		m.type = BUST_MSG_DECISION;
		m.u.decision = o->decision;
	} else if (o->kind == BUST_NET_OUT_CHECK) {
		m.type = BUST_MSG_CHECK;
		m.u.check = o->check;
	} else {
		return;
	}
	send_msg(s, &m);
}

bool bust_session_battle_peek(bust_session const *const s, bust_net_out *const o)
{
	if (s->in_count <= 0) {
		return false;
	}
	*o = s->in[s->in_head];
	return true;
}

bool bust_session_battle_in(bust_session *const s, bust_net_out *const o)
{
	if (s->in_count <= 0) {
		return false;
	}
	*o = s->in[s->in_head];
	s->in_head = (s->in_head + 1) % BUST_SESSION_INBOX;
	s->in_count--;
	return true;
}
