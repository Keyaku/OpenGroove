/* dbus.c — a minimal D-Bus client: the system bus's socket, its wire format, file descriptors passed with messages. */
#include "dbus.h"

#if !defined(_WIN32) && !defined(__APPLE__)   /* BlueZ's bus: bt_linux.c alone speaks to it */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

/* ---- writing ---- */

static void w_pad(bust_dbus_w *const w, int const align)
{
	while (w->n % align) {
		if (w->n >= (int)sizeof(w->buf)) {
			w->bad = true;
			return;
		}
		w->buf[w->n++] = 0;
	}
}

static void w_bytes(bust_dbus_w *const w, void const *const p, int const n)
{
	if (w->n + n > (int)sizeof(w->buf)) {
		w->bad = true;
		return;
	}
	memcpy(w->buf + w->n, p, (size_t)n);
	w->n += n;
}

void bust_dbus_w_init(bust_dbus_w *const w) { memset(w, 0, sizeof(*w)); }

void bust_dbus_w_u8(bust_dbus_w *const w, u8 const v) { w_bytes(w, &v, 1); }

void bust_dbus_w_u16(bust_dbus_w *const w, u16 const v)
{
	u8 b[2];
	w_pad(w, 2);
	wr16(b, v);
	w_bytes(w, b, 2);
}

void bust_dbus_w_u32(bust_dbus_w *const w, u32 const v)
{
	u8 b[4];
	w_pad(w, 4);
	wr32(b, v);
	w_bytes(w, b, 4);
}

void bust_dbus_w_bool(bust_dbus_w *const w, bool const v) { bust_dbus_w_u32(w, v ? 1u : 0u); }

void bust_dbus_w_str(bust_dbus_w *const w, char const *const s)
{
	u32 const n = (u32)strlen(s);
	bust_dbus_w_u32(w, n);
	w_bytes(w, s, (int)n + 1);
}

void bust_dbus_w_sig(bust_dbus_w *const w, char const *const s)
{
	u8 const n = (u8)strlen(s);
	w_bytes(w, &n, 1);
	w_bytes(w, s, n + 1);
}

void bust_dbus_w_array(bust_dbus_w *const w, int const align)
{
	bust_dbus_w_u32(w, 0);
	if (w->depth >= 8) {
		w->bad = true;
		return;
	}
	w->open[w->depth] = w->n - 4;
	w_pad(w, align);   /* the padding to the first element is not in the length */
	w->first[w->depth] = w->n;
	w->depth++;
}

void bust_dbus_w_array_end(bust_dbus_w *const w)
{
	if (w->depth <= 0) {
		w->bad = true;
		return;
	}
	w->depth--;
	wr32(w->buf + w->open[w->depth], (u32)(w->n - w->first[w->depth]));
}

void bust_dbus_w_struct(bust_dbus_w *const w) { w_pad(w, 8); }

static void w_variant_sig(bust_dbus_w *const w, char const *const sig) { bust_dbus_w_sig(w, sig); }

void bust_dbus_w_entry_str(bust_dbus_w *const w, char const *const key, char const *const value)
{
	bust_dbus_w_struct(w);
	bust_dbus_w_str(w, key);
	w_variant_sig(w, "s");
	bust_dbus_w_str(w, value);
}

void bust_dbus_w_entry_bool(bust_dbus_w *const w, char const *const key, bool const value)
{
	bust_dbus_w_struct(w);
	bust_dbus_w_str(w, key);
	w_variant_sig(w, "b");
	bust_dbus_w_bool(w, value);
}

void bust_dbus_w_entry_u16(bust_dbus_w *const w, char const *const key, u16 const value)
{
	bust_dbus_w_struct(w);
	bust_dbus_w_str(w, key);
	w_variant_sig(w, "q");
	bust_dbus_w_u16(w, value);
}

void bust_dbus_w_bytes(bust_dbus_w *const w, u8 const *const p, int const n)
{
	bust_dbus_w_u32(w, (u32)n);
	w_bytes(w, p, n);
}

void bust_dbus_w_variant(bust_dbus_w *const w, char const *const sig) { w_variant_sig(w, sig); }

void bust_dbus_w_entry_path(bust_dbus_w *const w, char const *const key, char const *const path)
{
	bust_dbus_w_struct(w);
	bust_dbus_w_str(w, key);
	w_variant_sig(w, "o");
	bust_dbus_w_str(w, path);
}

void bust_dbus_w_entry_strs(bust_dbus_w *const w, char const *const key, char const *const *const values, int const n)
{
	bust_dbus_w_struct(w);
	bust_dbus_w_str(w, key);
	w_variant_sig(w, "as");
	bust_dbus_w_array(w, 4);
	for (int i = 0; i < n; i++) {
		bust_dbus_w_str(w, values[i]);
	}
	bust_dbus_w_array_end(w);
}

void bust_dbus_w_entry_bytes(bust_dbus_w *const w, char const *const key, u8 const *const p, int const n)
{
	bust_dbus_w_struct(w);
	bust_dbus_w_str(w, key);
	w_variant_sig(w, "ay");
	bust_dbus_w_bytes(w, p, n);
}

/* ---- reading ---- */

void bust_dbus_r_init(bust_dbus_r *const r, bust_dbus_msg const *const m)
{
	r->p = m->body;
	r->n = 0;
	r->len = m->body_len;
	r->bad = false;
}

static void r_pad(bust_dbus_r *const r, int const align)
{
	while (r->n % align) {
		r->n++;
	}
	if (r->n > r->len) {
		r->bad = true;
	}
}

u8 bust_dbus_r_u8(bust_dbus_r *const r)
{
	if (r->n + 1 > r->len) {
		r->bad = true;
		return 0;
	}
	return r->p[r->n++];
}

u16 bust_dbus_r_u16(bust_dbus_r *const r)
{
	r_pad(r, 2);
	if (r->n + 2 > r->len) {
		r->bad = true;
		return 0;
	}
	u16 const v = rd16(r->p + r->n);
	r->n += 2;
	return v;
}

u32 bust_dbus_r_u32(bust_dbus_r *const r)
{
	r_pad(r, 4);
	if (r->n + 4 > r->len) {
		r->bad = true;
		return 0;
	}
	u32 const v = rd32(r->p + r->n);
	r->n += 4;
	return v;
}

bool bust_dbus_r_bool(bust_dbus_r *const r) { return bust_dbus_r_u32(r) != 0; }

void bust_dbus_r_str(bust_dbus_r *const r, char *const out, int const cap)
{
	u32 const n = bust_dbus_r_u32(r);
	if (r->bad || r->n + (int)n + 1 > r->len) {
		r->bad = true;
		if (cap > 0) {
			out[0] = 0;
		}
		return;
	}
	if (out && cap > 0) {
		int const k = (int)n < cap - 1 ? (int)n : cap - 1;
		memcpy(out, r->p + r->n, (size_t)k);
		out[k] = 0;
	}
	r->n += (int)n + 1;
}

void bust_dbus_r_sig(bust_dbus_r *const r, char *const out, int const cap)
{
	int const n = bust_dbus_r_u8(r);
	if (r->bad || r->n + n + 1 > r->len) {
		r->bad = true;
		if (cap > 0) {
			out[0] = 0;
		}
		return;
	}
	if (out && cap > 0) {
		int const k = n < cap - 1 ? n : cap - 1;
		memcpy(out, r->p + r->n, (size_t)k);
		out[k] = 0;
	}
	r->n += n + 1;
}

int bust_dbus_r_array(bust_dbus_r *const r, int const align)
{
	u32 const n = bust_dbus_r_u32(r);
	r_pad(r, align);
	if (r->bad || r->n + (int)n > r->len) {
		r->bad = true;
		return r->n;
	}
	return r->n + (int)n;
}

void bust_dbus_r_struct(bust_dbus_r *const r) { r_pad(r, 8); }

int bust_dbus_r_bytes(bust_dbus_r *const r, u8 *const out, int const cap)
{
	int const end = bust_dbus_r_array(r, 1);
	if (r->bad) {
		return 0;
	}
	int const n = end - r->n;
	int const k = n < cap ? n : cap;
	if (out && k > 0) {
		memcpy(out, r->p + r->n, (size_t)k);
	}
	r->n = end;
	return k;
}

static int type_align(char const c)
{
	switch (c) {
	case 'y': case 'g': case 'v': return 1;
	case 'n': case 'q': return 2;
	case 'b': case 'i': case 'u': case 's': case 'o': case 'a': case 'h': return 4;
	case 'x': case 't': case 'd': case '(': case '{': return 8;
	default: return 1;
	}
}

/* The end of the single complete type starting at s. */
static char const *type_end(char const *s)
{
	if (*s == 'a') {
		return type_end(s + 1);
	}
	if (*s == '(' || *s == '{') {
		char const close = *s == '(' ? ')' : '}';
		s++;
		while (*s && *s != close) {
			s = type_end(s);
		}
		return *s ? s + 1 : s;
	}
	return *s ? s + 1 : s;
}

void bust_dbus_r_skip(bust_dbus_r *const r, char const **const sig)
{
	char const *s = *sig;
	if (r->bad || !*s) {
		r->bad = true;
		return;
	}
	switch (*s) {
	case 'y': bust_dbus_r_u8(r); break;
	case 'n': case 'q': bust_dbus_r_u16(r); break;
	case 'b': case 'i': case 'u': case 'h': bust_dbus_r_u32(r); break;
	case 'x': case 't': case 'd':
		r_pad(r, 8);
		r->n += 8;
		if (r->n > r->len) {
			r->bad = true;
		}
		break;
	case 's': case 'o': bust_dbus_r_str(r, NULL, 0); break;
	case 'g': bust_dbus_r_sig(r, NULL, 0); break;
	case 'v': {
		char vs[64];
		bust_dbus_r_sig(r, vs, sizeof(vs));
		char const *p = vs;
		bust_dbus_r_skip(r, &p);
		break;
	}
	case 'a': {
		int const end = bust_dbus_r_array(r, type_align(s[1]));
		if (!r->bad) {
			r->n = end;
		}
		*sig = type_end(s);
		return;
	}
	case '(': case '{': {
		r_pad(r, 8);
		char const close = *s == '(' ? ')' : '}';
		char const *p = s + 1;
		while (*p && *p != close && !r->bad) {
			bust_dbus_r_skip(r, &p);
		}
		*sig = *p ? p + 1 : p;
		return;
	}
	default: r->bad = true; return;
	}
	*sig = s + 1;
}

/* ---- the connection ---- */

static bool send_all(int const fd, void const *const p, size_t const n, int const *const fds, int const nfds)
{
	struct iovec io = { (void *)p, n };
	struct msghdr mh;
	memset(&mh, 0, sizeof(mh));
	mh.msg_iov = &io;
	mh.msg_iovlen = 1;
	char ctrl[CMSG_SPACE(sizeof(int) * BUST_DBUS_FDS)];
	if (nfds > 0) {
		memset(ctrl, 0, sizeof(ctrl));
		mh.msg_control = ctrl;
		mh.msg_controllen = CMSG_SPACE(sizeof(int) * (size_t)nfds);
		struct cmsghdr *const c = CMSG_FIRSTHDR(&mh);
		c->cmsg_level = SOL_SOCKET;
		c->cmsg_type = SCM_RIGHTS;
		c->cmsg_len = CMSG_LEN(sizeof(int) * (size_t)nfds);
		memcpy(CMSG_DATA(c), fds, sizeof(int) * (size_t)nfds);
	}
	size_t done = 0;
	while (done < n) {
		io.iov_base = (char *)p + done;
		io.iov_len = n - done;
		ssize_t const k = sendmsg(fd, &mh, MSG_NOSIGNAL);
		if (k < 0) {
			if (errno == EINTR) {
				continue;
			}
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				struct pollfd pf = { fd, POLLOUT, 0 };
				poll(&pf, 1, 100);
				continue;
			}
			return false;
		}
		done += (size_t)k;
		mh.msg_control = NULL;   /* the descriptors go with the first part only */
		mh.msg_controllen = 0;
	}
	return true;
}

static bool line_in(int const fd, char *const out, int const cap)
{
	int n = 0;
	for (int tries = 0; tries < 200 && n < cap - 1;) {
		char c;
		ssize_t const k = recv(fd, &c, 1, 0);
		if (k == 1) {
			out[n++] = c;
			if (n >= 2 && out[n - 2] == '\r' && out[n - 1] == '\n') {
				out[n - 2] = 0;
				return true;
			}
		} else if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
			struct pollfd pf = { fd, POLLIN, 0 };
			poll(&pf, 1, 10);
			tries++;
		} else {
			return false;
		}
	}
	return false;
}

static void put_field_str(bust_dbus_w *const w, u8 const code, char const *const sig, char const *const s)
{
	bust_dbus_w_struct(w);
	bust_dbus_w_u8(w, code);
	bust_dbus_w_sig(w, sig);
	if (sig[0] == 'g') {
		bust_dbus_w_sig(w, s);
	} else {
		bust_dbus_w_str(w, s);
	}
}

static void put_field_u32(bust_dbus_w *const w, u8 const code, u32 const v)
{
	bust_dbus_w_struct(w);
	bust_dbus_w_u8(w, code);
	bust_dbus_w_sig(w, "u");
	bust_dbus_w_u32(w, v);
}

/* A whole message: the header (fixed part, the fields' array), padding to 8, the body. */
static u32 send_msg(bust_dbus *const d, u8 const type, u32 const reply_to, char const *const dest, char const *const path,
	char const *const iface, char const *const member, char const *const error, char const *const sig, bust_dbus_w const *const body)
{
	static bust_dbus_w h;
	bust_dbus_w_init(&h);
	u32 const serial = ++d->serial;
	int const body_len = body ? body->n : 0;
	bust_dbus_w_u8(&h, 'l');
	bust_dbus_w_u8(&h, type);
	bust_dbus_w_u8(&h, type == BUST_DBUS_CALL ? 0 : 1);   /* replies expect none */
	bust_dbus_w_u8(&h, 1);
	bust_dbus_w_u32(&h, (u32)body_len);
	bust_dbus_w_u32(&h, serial);
	bust_dbus_w_u32(&h, 0);   /* the fields' length, set below */
	int const fields = h.n;
	if (path) {
		put_field_str(&h, 1, "o", path);
	}
	if (iface) {
		put_field_str(&h, 2, "s", iface);
	}
	if (member) {
		put_field_str(&h, 3, "s", member);
	}
	if (error) {
		put_field_str(&h, 4, "s", error);
	}
	if (reply_to) {
		put_field_u32(&h, 5, reply_to);
	}
	if (dest) {
		put_field_str(&h, 6, "s", dest);
	}
	if (sig && sig[0]) {
		put_field_str(&h, 8, "g", sig);
	}
	if (body && body->nfds) {
		put_field_u32(&h, 9, (u32)body->nfds);
	}
	wr32(h.buf + 12, (u32)(h.n - fields));
	bust_dbus_w_struct(&h);   /* the body starts 8-aligned */
	if (h.bad || h.n + body_len > BUST_DBUS_MSG) {
		return 0;
	}
	u8 *const all = malloc((size_t)(h.n + body_len));
	if (!all) {
		return 0;
	}
	memcpy(all, h.buf, (size_t)h.n);
	if (body_len) {
		memcpy(all + h.n, body->buf, (size_t)body_len);
	}
	bool const ok = send_all(d->fd, all, (size_t)(h.n + body_len), body ? body->fds : NULL, body ? body->nfds : 0);
	free(all);
	return ok ? serial : 0;
}

u32 bust_dbus_call(bust_dbus *const d, char const *const dest, char const *const path, char const *const iface,
	char const *const member, char const *const sig, bust_dbus_w const *const body)
{
	if (body && body->bad) {
		return 0;
	}
	return send_msg(d, BUST_DBUS_CALL, 0, dest, path, iface, member, NULL, sig, body);
}

bool bust_dbus_return(bust_dbus *const d, bust_dbus_msg const *const to, char const *const sig, bust_dbus_w const *const body)
{
	return send_msg(d, BUST_DBUS_RETURN, to->serial, to->sender[0] ? to->sender : NULL, NULL, NULL, NULL, NULL, sig, body) != 0;
}

bool bust_dbus_signal(bust_dbus *const d, char const *const path, char const *const iface, char const *const member, char const *const sig,
	bust_dbus_w const *const body)
{
	if (body && body->bad) {
		return false;
	}
	return send_msg(d, BUST_DBUS_SIGNAL, 0, NULL, path, iface, member, NULL, sig, body) != 0;
}

bool bust_dbus_error(bust_dbus *const d, bust_dbus_msg const *const to, char const *const error, char const *const text)
{
	bust_dbus_w w;
	bust_dbus_w_init(&w);
	bust_dbus_w_str(&w, text ? text : "");
	return send_msg(d, BUST_DBUS_ERROR, to->serial, to->sender[0] ? to->sender : NULL, NULL, NULL, NULL, error, "s", &w) != 0;
}

/* Bytes and descriptors from the socket into the connection's buffers: false when it broke. */
static bool fill(bust_dbus *const d, int const wait_ms)
{
	struct pollfd pf = { d->fd, POLLIN, 0 };
	if (poll(&pf, 1, wait_ms) <= 0) {
		return true;
	}
	if (d->in_len >= BUST_DBUS_MSG * 2) {
		return false;
	}
	struct iovec io = { d->in + d->in_len, (size_t)(BUST_DBUS_MSG * 2 - d->in_len) };
	char ctrl[CMSG_SPACE(sizeof(int) * BUST_DBUS_FDS)];
	struct msghdr mh;
	memset(&mh, 0, sizeof(mh));
	mh.msg_iov = &io;
	mh.msg_iovlen = 1;
	mh.msg_control = ctrl;
	mh.msg_controllen = sizeof(ctrl);
	ssize_t const k = recvmsg(d->fd, &mh, MSG_CMSG_CLOEXEC);
	if (k == 0) {
		return false;
	}
	if (k < 0) {
		return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
	}
	d->in_len += (int)k;
	for (struct cmsghdr *c = CMSG_FIRSTHDR(&mh); c; c = CMSG_NXTHDR(&mh, c)) {
		if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
			int const n = (int)((c->cmsg_len - CMSG_LEN(0)) / sizeof(int));
			int fds[BUST_DBUS_FDS];
			memcpy(fds, CMSG_DATA(c), sizeof(int) * (size_t)(n < BUST_DBUS_FDS ? n : BUST_DBUS_FDS));
			for (int i = 0; i < n && i < BUST_DBUS_FDS; i++) {
				if (d->nfds < BUST_DBUS_FDS * 2) {
					d->fds[d->nfds++] = fds[i];
				} else {
					close(fds[i]);
				}
			}
		}
	}
	return true;
}

static int pad8(int const n) { return (n + 7) & ~7; }

/* A whole message at the buffer's start, parsed (the body pointing into the buffer, moved out by the next read). */
static bool parse(bust_dbus *const d, bust_dbus_msg *const m, int *const used)
{
	if (d->in_len < 16) {
		return false;
	}
	u8 const *const p = d->in;
	u32 const body_len = rd32(p + 4);
	u32 const fields_len = rd32(p + 12);
	int const total = pad8(16 + (int)fields_len) + (int)body_len;
	if (total > BUST_DBUS_MSG * 2 || d->in_len < total) {
		return false;
	}
	memset(m, 0, sizeof(*m));
	m->type = p[1];
	m->serial = rd32(p + 8);
	bust_dbus_msg hm;
	memset(&hm, 0, sizeof(hm));
	hm.body = (u8 *)p;
	hm.body_len = 16 + (int)fields_len;
	bust_dbus_r r;
	bust_dbus_r_init(&r, &hm);
	r.n = 16;
	u32 nfds = 0;
	while (r.n < 16 + (int)fields_len && !r.bad) {
		bust_dbus_r_struct(&r);
		if (r.n >= 16 + (int)fields_len) {
			break;
		}
		u8 const code = bust_dbus_r_u8(&r);
		char vs[8];
		bust_dbus_r_sig(&r, vs, sizeof(vs));
		switch (code) {
		case 1: bust_dbus_r_str(&r, m->path, sizeof(m->path)); break;
		case 2: bust_dbus_r_str(&r, m->iface, sizeof(m->iface)); break;
		case 3: bust_dbus_r_str(&r, m->member, sizeof(m->member)); break;
		case 4: bust_dbus_r_str(&r, m->error, sizeof(m->error)); break;
		case 5: m->reply_serial = bust_dbus_r_u32(&r); break;
		case 7: bust_dbus_r_str(&r, m->sender, sizeof(m->sender)); break;
		case 8: bust_dbus_r_sig(&r, m->sig, sizeof(m->sig)); break;
		case 9: nfds = bust_dbus_r_u32(&r); break;
		default: {
			char const *s = vs;
			bust_dbus_r_skip(&r, &s);
			break;
		}
		}
	}
	m->body = d->in + pad8(16 + (int)fields_len);
	m->body_len = (int)body_len;
	/* the descriptors this message carries, in the order they came */
	for (u32 i = 0; i < nfds && d->nfds > 0; i++) {
		int const fd = d->fds[0];
		memmove(d->fds, d->fds + 1, sizeof(int) * (size_t)(d->nfds - 1));
		d->nfds--;
		if (m->nfds < BUST_DBUS_FDS) {
			m->fds[m->nfds++] = fd;
		} else {
			close(fd);
		}
	}
	*used = total;
	return p[0] == 'l';   /* big-endian messages are not read (their bytes are dropped) */
}

int bust_dbus_read(bust_dbus *const d, bust_dbus_msg *const m, int const wait_ms)
{
	if (d->used > 0) {   /* the message handed out last time: its bytes go now */
		memmove(d->in, d->in + d->used, (size_t)(d->in_len - d->used));
		d->in_len -= d->used;
		d->used = 0;
	}
	for (int round = 0; round < 2; round++) {
		int used = 0;
		if (d->in_len >= 16) {
			bool const ok = parse(d, m, &used);
			if (used > 0) {
				if (ok) {
					d->used = used;
					return 1;
				}
				memmove(d->in, d->in + used, (size_t)(d->in_len - used));
				d->in_len -= used;
				continue;
			}
		}
		if (!fill(d, round == 0 ? wait_ms : 0)) {
			return -1;
		}
	}
	return 0;
}

static u64 ms_now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (u64)ts.tv_sec * 1000u + (u64)ts.tv_nsec / 1000000u;
}

int bust_dbus_wait(bust_dbus *const d, u32 const serial, bust_dbus_msg *const m, int const wait_ms,
	void (*const other)(void *user, bust_dbus_msg *m), void *const user)
{
	u64 const until = ms_now() + (u64)wait_ms;
	for (;;) {
		u64 const now = ms_now();
		if (now >= until) {
			return 0;
		}
		int const k = bust_dbus_read(d, m, (int)(until - now));
		if (k < 0) {
			return -1;
		}
		if (k == 0) {
			continue;
		}
		if ((m->type == BUST_DBUS_RETURN || m->type == BUST_DBUS_ERROR) && m->reply_serial == serial) {
			return m->type == BUST_DBUS_RETURN ? 1 : 0;
		}
		if (other) {
			other(user, m);
		} else {
			for (int i = 0; i < m->nfds; i++) {
				close(m->fds[i]);
			}
		}
	}
}

bool bust_dbus_open_system(bust_dbus *const d, char *const why, int const cap)
{
	memset(d, 0, sizeof(*d));
	d->fd = -1;
	char path[108] = "/run/dbus/system_bus_socket";
	char const *const env = getenv("DBUS_SYSTEM_BUS_ADDRESS");
	if (env && !strncmp(env, "unix:path=", 10)) {
		snprintf(path, sizeof(path), "%s", env + 10);
		char *const comma = strchr(path, ',');
		if (comma) {
			*comma = 0;
		}
	}
	int const fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	struct sockaddr_un a;
	memset(&a, 0, sizeof(a));
	a.sun_family = AF_UNIX;
	snprintf(a.sun_path, sizeof(a.sun_path), "%s", path);
	if (fd < 0 || connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
		snprintf(why, (size_t)cap, "no system bus at %s", path);
		if (fd >= 0) {
			close(fd);
		}
		return false;
	}
	d->fd = fd;
	char uid[24], hex[64], line[256];
	snprintf(uid, sizeof(uid), "%u", (unsigned)getuid());
	hex[0] = 0;
	for (int i = 0; uid[i]; i++) {
		snprintf(hex + 2 * i, sizeof(hex) - (size_t)(2 * i), "%02x", (unsigned)(u8)uid[i]);
	}
	char auth[128];
	int const n = snprintf(auth, sizeof(auth), "AUTH EXTERNAL %s\r\n", hex);
	if (!send_all(fd, "", 1, NULL, 0) || !send_all(fd, auth, (size_t)n, NULL, 0) || !line_in(fd, line, sizeof(line))
		|| strncmp(line, "OK ", 3) != 0) {
		snprintf(why, (size_t)cap, "the system bus refused the login");
		bust_dbus_close(d);
		return false;
	}
	if (!send_all(fd, "NEGOTIATE_UNIX_FD\r\n", 19, NULL, 0) || !line_in(fd, line, sizeof(line)) || strcmp(line, "AGREE_UNIX_FD") != 0) {
		snprintf(why, (size_t)cap, "the system bus passes no file descriptors");
		bust_dbus_close(d);
		return false;
	}
	if (!send_all(fd, "BEGIN\r\n", 7, NULL, 0)) {
		snprintf(why, (size_t)cap, "the system bus closed");
		bust_dbus_close(d);
		return false;
	}
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
	d->in = malloc(BUST_DBUS_MSG * 2);
	if (!d->in) {
		bust_dbus_close(d);
		return false;
	}
	u32 const s = bust_dbus_call(d, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "Hello", "", NULL);
	bust_dbus_msg m;
	if (!s || bust_dbus_wait(d, s, &m, 2000, NULL, NULL) != 1) {
		snprintf(why, (size_t)cap, "the system bus did not answer");
		bust_dbus_close(d);
		return false;
	}
	bust_dbus_r r;
	bust_dbus_r_init(&r, &m);
	bust_dbus_r_str(&r, d->unique, sizeof(d->unique));
	return true;
}

void bust_dbus_close(bust_dbus *const d)
{
	if (d->fd >= 0) {
		close(d->fd);
	}
	for (int i = 0; i < d->nfds; i++) {
		close(d->fds[i]);
	}
	free(d->in);
	memset(d, 0, sizeof(*d));
	d->fd = -1;
}

#endif
