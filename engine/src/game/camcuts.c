/* camcuts.c — the engine's own camera cuts (camcuts.h). */
#include "camcuts.h"

#include <math.h>
#include <string.h>

/* A shot: the eye goes from (angle a0, distance r0, height h0) to (a1, r1, h1) about the target (0, th, 0), eased in and
 * out over n records; angle 0 is the audience's side (+z), 0x1000 a turn, a height above the floor negative. A track
 * (`track`) keeps the eye at distance r0 and slides it sideways from x a0 to a1 instead. */
typedef struct { s16 a0, a1, r0, r1, h0, h1, th, n; bool track; } shot;

static shot const GENERIC[BUST_CAMCUTS_GENERIC] = {
	/* slow turns about the dancer */
	{ -0x180, 0x180, 3000, 3000, -700, -700, -350, 120, false },
	{ 0x300, 0x100, 2200, 2400, -300, -400, -400, 120, false },
	{ -0x500, -0x280, 4200, 3800, -1500, -1200, -300, 150, false },
	{ 0x200, 0x480, 3400, 3400, -200, -250, -450, 120, false },
	/* push-ins */
	{ 0, 0, 5500, 2200, -500, -350, -400, 90, false },
	{ 0x300, 0x280, 5200, 2400, -900, -450, -400, 90, false },
	{ -0x300, -0x280, 5200, 2400, -900, -450, -400, 90, false },
	{ 0x800, 0x780, 4800, 2600, -600, -500, -400, 120, false },
	/* pull-outs */
	{ 0x80, 0x40, 1800, 4800, -150, -600, -350, 120, false },
	{ -0x80, -0x40, 1800, 4800, -2200, -2600, -300, 150, false },
	{ 0x400, 0x380, 1600, 4200, -300, -900, -400, 120, false },
	{ -0x400, -0x380, 1600, 4200, -300, -900, -400, 120, false },
	/* crane moves */
	{ 0, 0x80, 3000, 3200, -100, -2500, -400, 150, false },
	{ 0x200, 0x200, 2800, 3000, -2600, -300, -400, 150, false },
	{ -0x200, -0x300, 3200, 3400, -150, -2200, -350, 150, false },
	{ 0x600, 0x500, 3000, 3000, -2400, -500, -400, 150, false },
	/* tracks across the front */
	{ -2400, 2400, 3200, 3200, -500, -500, -400, 180, true },
	{ 2400, -2400, 2600, 2600, -900, -900, -400, 180, true },
	/* turns from above */
	{ 0, 0x400, 1400, 1400, -3200, -3200, -200, 240, false },
	{ 0x800, 0x400, 1500, 1600, -3000, -2800, -200, 240, false },
	/* a quick low turn */
	{ -0x200, 0x100, 1600, 1500, -120, -120, -450, 60, false },
};

static shot const INTRO = { 0x500, 0, 6500, 3600, -2600, -900, -400, 180, false };

static f64 ease(f64 const t) { return t * t * (3.0 - 2.0 * t); }

static s16 clamp16(f64 const v) { return (s16)(v > 32767.0 ? 32767 : v < -32768.0 ? -32768 : lround(v)); }

/* Writes one section's block at `out` (room for it checked by the caller); returns its bytes. */
static size_t write_section(u8 *const out, shot const *const s)
{
	u32 const payload = 4u + 12u * (u32)s->n;
	wr32(out, payload);
	wr16(out + 4, (u16)s->n);
	wr16(out + 6, 0x4000);
	u8 *p = out + 8;
	for (int i = 0; i < s->n; i++) {
		f64 const t = s->n > 1 ? ease((f64)i / (f64)(s->n - 1)) : 0.0;
		f64 const h = s->h0 + (s->h1 - s->h0) * t;
		f64 x, z;
		if (s->track) {
			x = s->a0 + (s->a1 - s->a0) * t;
			z = s->r0;
		} else {
			f64 const a = (s->a0 + (s->a1 - s->a0) * t) * (6.283185307179586 / 4096.0), r = s->r0 + (s->r1 - s->r0) * t;
			x = r * sin(a);
			z = r * cos(a);
		}
		s16 const rec[6] = { clamp16(x), clamp16(h), clamp16(z), 0, s->th, 0 };
		for (int k = 0; k < 6; k++) {
			wr16(p + 2 * k, (u16)rec[k]);
		}
		p += 12;
	}
	return 4u + payload;
}

static size_t list_size(shot const *const s, int const n)
{
	size_t b = 4;   /* the terminator */
	for (int i = 0; i < n; i++) {
		b += 8u + 12u * (size_t)s[i].n;
	}
	return b;
}

static u8 *build(shot const *const s, int const n, size_t *const size)
{
	size_t const total = list_size(s, n);
	u8 *const buf = bust_calloc(total, 1);
	if (!buf) {
		*size = 0; return NULL;
	}
	size_t at = 0;
	for (int i = 0; i < n; i++) {
		at += write_section(buf + at, &s[i]);
	}
	wr32(buf + at, 0);
	*size = total;
	return buf;
}

u8 const *bust_camcuts_generic(size_t *const size)
{
	static u8 const *buf;
	static size_t sz;
	if (!buf) {
		buf = build(GENERIC, BUST_CAMCUTS_GENERIC, &sz);
	}
	*size = sz;
	return buf;
}

u8 const *bust_camcuts_intro(size_t *const size)
{
	static u8 const *buf;
	static size_t sz;
	if (!buf) {
		buf = build(&INTRO, 1, &sz);
	}
	*size = sz;
	return buf;
}
