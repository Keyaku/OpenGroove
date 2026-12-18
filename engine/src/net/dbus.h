/* dbus.h — a minimal D-Bus client: the system bus's socket, its wire format, file descriptors passed with messages.
 *
 * Enough for BlueZ (net/bt_linux.c): method calls out, their returns and errors in, method calls in (an object the bus
 * calls) answered, and the values those carry. Little-endian messages only (what the bus sends on the machines the engine
 * runs on). No library: the protocol's own bytes on a Unix socket. .claude/docs/engine/NETPLAY.md "Bluetooth".
 */
#ifndef BUST_NET_DBUS_H
#define BUST_NET_DBUS_H

#include "../util/bust_a_groove.h"

#ifndef _WIN32

enum { BUST_DBUS_MSG = 1 << 16, BUST_DBUS_FDS = 8 };

typedef enum { BUST_DBUS_CALL = 1, BUST_DBUS_RETURN = 2, BUST_DBUS_ERROR = 3, BUST_DBUS_SIGNAL = 4 } bust_dbus_type;

/* A body being written: values aligned as the protocol says (the body starts 8-aligned in the message). */
typedef struct {
	u8 buf[2048];
	int n;
	bool bad;
	int open[8];      /* the arrays open: where each one's length is */
	int first[8];     /* and where its first element starts (the length counts from there) */
	int depth;
	int fds[BUST_DBUS_FDS];
	int nfds;
} bust_dbus_w;

void bust_dbus_w_init(bust_dbus_w *w);
void bust_dbus_w_u8(bust_dbus_w *w, u8 v);
void bust_dbus_w_bool(bust_dbus_w *w, bool v);
void bust_dbus_w_u16(bust_dbus_w *w, u16 v);
void bust_dbus_w_u32(bust_dbus_w *w, u32 v);
void bust_dbus_w_str(bust_dbus_w *w, char const *s);   /* s and o */
void bust_dbus_w_sig(bust_dbus_w *w, char const *s);   /* g */
/* An array: its elements' alignment (8 for structs and dict entries); close it after its elements. */
void bust_dbus_w_array(bust_dbus_w *w, int align);
void bust_dbus_w_array_end(bust_dbus_w *w);
void bust_dbus_w_struct(bust_dbus_w *w);   /* a struct or a dict entry: 8-aligned */
/* A dict entry {sv} with a string, a boolean, an unsigned 16 value. */
void bust_dbus_w_entry_str(bust_dbus_w *w, char const *key, char const *value);
void bust_dbus_w_entry_bool(bust_dbus_w *w, char const *key, bool value);
void bust_dbus_w_entry_u16(bust_dbus_w *w, char const *key, u16 value);
/* An array of bytes (ay); a variant's signature (its value written after); dict entries holding an object path, an array
 * of strings, an array of bytes. */
void bust_dbus_w_bytes(bust_dbus_w *w, u8 const *p, int n);
void bust_dbus_w_variant(bust_dbus_w *w, char const *sig);
void bust_dbus_w_entry_path(bust_dbus_w *w, char const *key, char const *path);
void bust_dbus_w_entry_strs(bust_dbus_w *w, char const *key, char const *const *values, int n);
void bust_dbus_w_entry_bytes(bust_dbus_w *w, char const *key, u8 const *p, int n);

/* A message read. */
typedef struct {
	u8 type;
	u32 serial;
	u32 reply_serial;
	char path[160];
	char iface[96];
	char member[64];
	char error[96];
	char sender[64];
	char sig[96];
	u8 *body;          /* into the connection's buffer: valid until the next read */
	int body_len;
	int fds[BUST_DBUS_FDS];
	int nfds;          /* the descriptors that came with it: the reader owns them */
} bust_dbus_msg;

/* A body being read: by the signature. */
typedef struct {
	u8 const *p;
	int n, len;
	bool bad;
} bust_dbus_r;

void bust_dbus_r_init(bust_dbus_r *r, bust_dbus_msg const *m);
u8 bust_dbus_r_u8(bust_dbus_r *r);
bool bust_dbus_r_bool(bust_dbus_r *r);
u16 bust_dbus_r_u16(bust_dbus_r *r);   /* q, and n as its bits */
/* An array of bytes (ay): up to `cap` copied (NULL: skipped); the count copied. */
int bust_dbus_r_bytes(bust_dbus_r *r, u8 *out, int cap);
u32 bust_dbus_r_u32(bust_dbus_r *r);
/* A string, object path (into out, cut to cap) or signature. */
void bust_dbus_r_str(bust_dbus_r *r, char *out, int cap);
void bust_dbus_r_sig(bust_dbus_r *r, char *out, int cap);
/* An array: its end (the offset past its last element) for a loop `while (r->n < end)`. */
int bust_dbus_r_array(bust_dbus_r *r, int align);
void bust_dbus_r_struct(bust_dbus_r *r);
/* Skips one value of the single complete type at *sig, moving *sig past it. */
void bust_dbus_r_skip(bust_dbus_r *r, char const **sig);

typedef struct {
	int fd;
	u32 serial;
	char unique[64];   /* the bus's name for this connection */
	u8 *in;            /* bytes read, not yet a whole message */
	int in_len;
	int fds[BUST_DBUS_FDS * 2];   /* descriptors read, not yet given to a message */
	int nfds;
	int used;          /* the bytes of the message handed out last, dropped at the next read */
} bust_dbus;

/* The system bus ($DBUS_SYSTEM_BUS_ADDRESS's unix:path, else /run/dbus/system_bus_socket): connected, authenticated
 * (EXTERNAL, file descriptors agreed), Hello said. False and a reason on failure. */
bool bust_dbus_open_system(bust_dbus *d, char *why, int cap);
void bust_dbus_close(bust_dbus *d);

/* A method call (its serial, 0 on failure). `sig` the body's signature ("" none). */
u32 bust_dbus_call(bust_dbus *d, char const *dest, char const *path, char const *iface, char const *member, char const *sig,
	bust_dbus_w const *body);
/* An answer to a call received: a return with `sig` / body, or an error named `error`. */
bool bust_dbus_return(bust_dbus *d, bust_dbus_msg const *to, char const *sig, bust_dbus_w const *body);
bool bust_dbus_error(bust_dbus *d, bust_dbus_msg const *to, char const *error, char const *text);
/* A signal from `path` (no destination: to whoever listens). */
bool bust_dbus_signal(bust_dbus *d, char const *path, char const *iface, char const *member, char const *sig, bust_dbus_w const *body);

/* The next whole message: 1, 0 none waiting (after `wait_ms` at most), -1 the connection broke. */
int bust_dbus_read(bust_dbus *d, bust_dbus_msg *m, int wait_ms);
/* A call's answer, waiting up to `wait_ms`, other messages handed to `other` meanwhile (may be NULL: dropped). 1 a
 * return, 0 an error (m->error) or the time ran out, -1 the connection broke. */
int bust_dbus_wait(bust_dbus *d, u32 serial, bust_dbus_msg *m, int wait_ms, void (*other)(void *user, bust_dbus_msg *m),
	void *user);

#endif
#endif
