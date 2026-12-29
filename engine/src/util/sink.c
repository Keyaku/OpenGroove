/* sink.c — a writer's bytes to a file or a hash. */
#include "sink.h"

#include <stdarg.h>
#include <string.h>

void bust_sink_init(bust_sink *const o, FILE *const f)
{
	memset(o, 0, sizeof *o);
	o->f = f;
	o->hash = 0xcbf29ce484222325uLL;
	o->ok = true;
}

void bust_sink_init_mem(bust_sink *const o)
{
	bust_sink_init(o, NULL);
	o->keep = true;
}

/* n more bytes at the end of a memory sink's block, which doubles when it is full. */
static void keep_bytes(bust_sink *const o, void const *const p, size_t const n)
{
	if (!o->ok) {
		return;
	}
	if (o->len + n > o->cap) {
		size_t cap = o->cap ? o->cap : 1024;
		while (cap < o->len + n) {
			cap *= 2;
		}
		u8 *const grown = bust_realloc(o->mem, cap);
		if (!grown) {
			o->ok = false; return;
		}
		o->mem = grown;
		o->cap = cap;
	}
	memcpy(o->mem + o->len, p, n);
	o->len += n;
}

void bust_sink_write(bust_sink *const o, void const *const p, size_t n)
{
	u8 const *const b = (u8 const *)p;
	for (size_t i = 0; i < n; i++) {
		o->hash = (o->hash ^ b[i]) * 0x100000001b3uLL;
	}
	if (o->f && fwrite(p, 1, n, o->f) != n) {
		o->ok = false;
	}
	if (o->keep && n) {
		keep_bytes(o, p, n);
	}
}

void bust_sink_printf(bust_sink *const o, char const *const fmt, ...)
{
	char buf[512];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	if (n < 0) {
		o->ok = false; return;
	}
	if ((size_t)n >= sizeof buf) {
		n = (int)sizeof buf - 1;
	}
	bust_sink_write(o, buf, (size_t)n);
}
