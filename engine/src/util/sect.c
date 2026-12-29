/* sect.c — a pass's parts timed (sect.h). */
#include "sect.h"

#include <stdio.h>
#include <stdlib.h>

bool bust_sect_on;
u32 bust_sect_tag;

static u64 (*g_clock)(void);
static bust_sect *g_first, *g_last;
static u32 g_every, g_passes;
static u64 g_since;

void bust_sect_start(u64 (*const clock)(void))
{
	char const *const e = getenv("BUST_SECT");
	int const n = e ? atoi(e) : 0;
	g_clock = clock;
	g_every = n > 0 ? (u32)n : 0;
	bust_sect_on = g_every && clock;
	g_since = bust_sect_on ? clock() : 0;
}

u64 bust_sect_now(void) { return g_clock(); }

void bust_sect_add(bust_sect *const s, u64 const since)
{
	s->us += g_clock() - since;
	s->calls++;
	if (!s->listed) {   /* in the order the parts first ran */
		s->listed = true;
		if (g_last) {
			g_last->next = s;
		} else {
			g_first = s;
		}
		g_last = s;
	}
}

void bust_sect_pass(void)
{
	if (!bust_sect_on || ++g_passes < g_every) {
		return;
	}
	u64 const now = g_clock();
	bust_log("sect: %u passes, %u us a pass, tag %u, at %u ms", (unsigned)g_passes, (unsigned)((now - g_since) / g_passes), (unsigned)bust_sect_tag,
		(unsigned)(now / 1000));
	for (bust_sect *s = g_first; s; s = s->next) {
		if (s->calls) {
			bust_log("sect: %-18s %7u us a pass, %u.%02u times", s->name, (unsigned)(s->us / g_passes), (unsigned)(s->calls / g_passes),
				(unsigned)((u64)s->calls * 100 / g_passes % 100));
		}
		s->us = 0;
		s->mark = 0;
		s->calls = 0;
		s->mark_calls = 0;
	}
	g_passes = 0;
	g_since = g_clock();
}

void bust_sect_stretch(char const *const what)
{
	static char line[1536];
	size_t n = 0;
	if (!bust_sect_on) {
		return;
	}
	for (bust_sect *s = g_first; s; s = s->next) {
		u64 const us = s->us - s->mark;
		u32 const calls = s->calls - s->mark_calls;
		s->mark = s->us;
		s->mark_calls = s->calls;
		if (!what || us < 100 || n + 56 >= sizeof line) {
			continue;
		}
		n += (size_t)snprintf(line + n, sizeof line - n, "%s %s %u", n ? "," : "", s->name, (unsigned)us);
		if (calls != 1) {
			n += (size_t)snprintf(line + n, sizeof line - n, " x%u", (unsigned)calls);
		}
	}
	if (what) {
		bust_log("sect: %s:%s", what, n ? line : " nothing timed");
	}
}
