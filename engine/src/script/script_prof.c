/* script_prof.c — see script_prof.h. */
#include "script_prof.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../platform/sdl.h"
#include "script.h"

enum { ENTRIES = 128 };

typedef struct {
	char module[48], hook[16];
	u64 calls, us, bytes, worst_us, worst_bytes;
} entry;

static entry g_e[ENTRIES];
static int g_n;
static bool g_on;

void bust_script_prof_set(bool const on) { g_on = on; }
bool bust_script_prof_on(void) { return g_on; }
void bust_script_prof_reset(void) { g_n = 0; }

bust_prof_mark bust_script_prof_begin(void)
{
	bust_prof_mark m = { g_on, 0, 0 };
	if (g_on) {
		m.t0 = bust_platform_micros(); m.a0 = bust_script_alloc_bytes();
	}
	return m;
}

void bust_script_prof_end(bust_prof_mark const *const m, char const *module, char const *const hook)
{
	if (!m->on) {
		return;
	}
	u64 const us = bust_platform_micros() - m->t0, bytes = bust_script_alloc_bytes() - m->a0;
	if (!module) {
		module = "?";
	}
	entry *e = NULL;
	for (int i = 0; i < g_n; i++) {
		if (e) {
			break;
		}
		if (!strcmp(g_e[i].module, module) && !strcmp(g_e[i].hook, hook)) {
			e = &g_e[i];
		}
	}
	if (!e) {
		if (g_n == ENTRIES) {
			return;
		}
		e = &g_e[g_n++];
		memset(e, 0, sizeof *e);
		snprintf(e->module, sizeof e->module, "%s", module);
		snprintf(e->hook, sizeof e->hook, "%s", hook);
	}
	e->calls++;
	e->us += us;
	e->bytes += bytes;
	if (us > e->worst_us) {
		e->worst_us = us;
	}
	if (bytes > e->worst_bytes) {
		e->worst_bytes = bytes;
	}
}

static int by_time(void const *const a, void const *const b)
{
	entry const *const x = (entry const *)a, *const y = (entry const *)b;
	return x->us < y->us ? 1 : x->us > y->us ? -1 : 0;
}

size_t bust_script_prof_report(char *const out, size_t const n)
{
	if (!n) {
		return 0;
	}
	static entry sorted[ENTRIES];
	memcpy(sorted, g_e, (size_t)g_n * sizeof g_e[0]);
	qsort(sorted, (size_t)g_n, sizeof sorted[0], by_time);
	size_t used = 0;
	int k = snprintf(out, n, "%-28s %-13s %8s %10s %9s %9s %10s %10s", "module", "hook", "calls", "ms", "us/call", "worst us",
		"bytes/call", "worst");
	used = k > 0 ? ((size_t)k < n ? (size_t)k : n - 1) : 0;
	for (int i = 0; i < g_n; i++) {
		if (used + 1 >= n) {
			break;
		}
		entry const *const e = &sorted[i];
		k = snprintf(out + used, n - used, "\n%-28s %-13s %8llu %10.2f %9.2f %9llu %10llu %10llu", e->module, e->hook,
			(unsigned long long)e->calls, (double)e->us / 1000.0, e->calls ? (double)e->us / (double)e->calls : 0.0,
			(unsigned long long)e->worst_us, (unsigned long long)(e->calls ? e->bytes / e->calls : 0), (unsigned long long)e->worst_bytes);
		if (k < 0) {
			break;
		}
		used += (size_t)k < n - used ? (size_t)k : n - used - 1;
	}
	return used;
}
