/* main.c — the PSP's start-up (.claude/docs/engine/PSP.md): the program's folder on the memory stick holds everything (the
 * engine's scripts and fonts, the packs, the settings and saves), then the engine's main (util/machine.h
 * bust_engine_main) on the main thread. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <malloc.h>
#include <pspmoduleinfo.h>
#include <psppower.h>
#include <pspsysmem.h>
#include <pspthreadman.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "app/paths.h"
#include "gfx/ff.h"
#include "util/bust_a_groove.h"

/* The engine's deepest frames fit 512 KiB (IOS.md), and a start, the title, a demo, the movies and a round use 290 of
 * them there (BUST_MEM_LOG's "main stack never used"); the SDK's default for the main thread is 256. */
PSP_MAIN_THREAD_STACK_SIZE_KB(512);

/* KEY=VALUE lines (# comments) into the environment, overriding: the only way to give a PSP program BUST_* variables. */
static void read_env(char const *const path)
{
	FILE *const ef = fopen(path, "r");
	if (!ef) {
		return;
	}
	char line[512];
	while (fgets(line, sizeof line, ef)) {
		line[strcspn(line, "\r\n")] = 0;
		char *const eq = strchr(line, '=');
		if (line[0] && line[0] != '#' && eq && eq != line) {
			*eq = 0; setenv(line, eq + 1, 1);
		}
	}
	fclose(ef);
}

/* Points XDG_*, BUST_PACKS_DIR / BUST_PACKS_EXTRA, BUST_SCRIPTS, BUST_ENGINE_SCRIPTS and BUST_FONTS at the program's own
 * folder (a PSP has no user folders: everything lives beside EBOOT.PBP) and reads env.txt there. */
static void setup(void)
{
	char const *const base = SDL_GetBasePath();   /* EBOOT.PBP's folder, with its slash */
	if (!base || !*base) {
		return;
	}
	static char const *const dirs[][2] = {
		{ "XDG_CONFIG_HOME", "config" }, { "XDG_DATA_HOME", "data" }, { "XDG_STATE_HOME", "state" }, { "XDG_CACHE_HOME", "cache" },
		{ "BUST_PACKS_DIR", "packs" }, { "BUST_SCRIPTS", "data/scripts" }, { "BUST_ENGINE_SCRIPTS", "scripts" }, { "BUST_FONTS", "fonts" },
	};
	char buf[1200];
	for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
		snprintf(buf, sizeof buf, "%s%s", base, dirs[i][1]);
		setenv(dirs[i][0], buf, 0);
	}
	snprintf(buf, sizeof buf, "%spacks", base);
	bust_make_dirs(buf);
	/* no pack yet: an empty disc directory, so the engine starts without its content (CONTENT.md "Fallbacks") */
	snprintf(buf, sizeof buf, "%sdata/nodata", base);
	bust_make_dirs(buf);
	setenv("BUST_NODATA", buf, 0);
	/* a pack copied beside the program is found as one in packs/ is (app/packs.h) */
	snprintf(buf, sizeof buf, "%s", base);
	buf[strlen(buf) - 1] = 0;
	setenv("BUST_PACKS_EXTRA", buf, 0);
#ifdef BUST_RELEASE
	snprintf(buf, sizeof buf, "%slog.txt", base);
	bust_log_to_file(buf);
#endif
	snprintf(buf, sizeof buf, "%senv.txt", base);
	read_env(buf);
}

/* The processor's clock (util/machine.h), MHz. A PSP starts a program at 222, its bus at 111, and a program asks the
 * system for another, up to 333; a system set to hold a clock (a custom firmware's) keeps it. The lowest clocks a round
 * holds 60 and 30 pictures a second at, the meshes transformed by the chip (gfx/mesh_chip.h), and the clock a movie
 * plays at: every frame of every movie is shown from 155 up, and 190, the lowest of the system's clock
 * sources, keeps the fifth of a frame's time to spare that the rounds' clocks keep (PSP.md "Measured", the clock a round
 * needs, a movie's clock). */
enum { CLOCK_30 = 133, CLOCK_60 = 222, CLOCK_MOVIE = 190, CLOCK_HIGHEST = 333 };

int bust_machine_clock_for(int const rate)
{
	if (rate > 0 && rate <= 30) {
		return CLOCK_30;
	}
	return CLOCK_60;
}

int bust_machine_clock_movie(void) { return CLOCK_MOVIE; }

/* The processor asked to run at `mhz`, its bus at half of it, from the lowest of the system's four clock sources that
 * reaches it; the answer is the clock the system then tells. */
int bust_machine_set_clock(int const mhz)
{
	static int const source[] = { 190, 222, 266, 333 };
	int pll = CLOCK_HIGHEST;
	for (int i = (int)(sizeof source / sizeof source[0]) - 1; i >= 0; i--) {
		if (source[i] >= mhz) {
			pll = source[i];
		}
	}
	int const cpu = mhz < pll ? mhz : pll;
	scePowerSetClockFrequency(pll, cpu, cpu / 2);
	return (int)(scePowerGetCpuClockFrequencyFloat() + 0.5f);
}

/* The heap's measure (PSP.md "Memory"): the C library takes its heap from the system through _sbrk, which the link
 * routes here (-Wl,--wrap=_sbrk), so the heap's end and the highest it has stood are exact whatever allocates (the
 * engine, Lua, SDL). A PSP has no paged memory: the highest end is the memory a run needed. */
void *__real__sbrk(ptrdiff_t n);
static volatile size_t g_heap_end, g_heap_top, g_heap_refused;
static SceUID g_main_thread;   /* for its stack's untouched part (sceKernelGetThreadStackFreeSize), told with the heap's */

void *__wrap__sbrk(ptrdiff_t const n)
{
	void *const was = __real__sbrk(n);
	if (was == (void *)-1) {
		g_heap_refused = n > 0 ? (size_t)n : 1;
		return was;
	}
	static char *base;
	if (!base) {
		base = was;
	}
	g_heap_end = (size_t)((char *)was + n - base);
	if (g_heap_end > g_heap_top) {
		g_heap_top = g_heap_end;
	}
	return was;
}

/* The blocks' owners: every live block with the address it was asked from, kept while BUST_MEM_LOG is set (the link
 * routes the C library's allocation calls here: -Wl,--wrap). A table of LIVE_SLOTS places found by the block's address,
 * taken from the heap when the log starts (1 MiB of the heap the log then reports). */
enum { LIVE_SLOTS = 1 << 17, OWNERS = 2048 };
typedef struct { void *p; void *from; } live_slot;
static live_slot *g_live;
static SDL_SpinLock g_live_lock;
static void *const LIVE_GONE = (void *)1;   /* a place a freed block left: a search goes past it */

void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t sz);
void *__real_realloc(void *p, size_t n);
void *__real_memalign(size_t a, size_t n);
void *__real_aligned_alloc(size_t a, size_t n);
void __real_free(void *p);

static unsigned live_place(void const *const p) { return (unsigned)(((uintptr_t)p >> 3) * 2654435761u) >> 15; }

/* The block that lies highest of all so far: the one the heap's end last grew for. */
static volatile uintptr_t g_reach_end;
static volatile unsigned g_reach_bytes;
static void *volatile g_reach_from;

static void live_add(void *const p, void *const from)
{
	if (!g_live || !p) {
		return;
	}
	SDL_LockSpinlock(&g_live_lock);
	unsigned const bytes = (unsigned)malloc_usable_size(p);
	if ((uintptr_t)p + bytes > g_reach_end) {
		g_reach_end = (uintptr_t)p + bytes; g_reach_bytes = bytes; g_reach_from = from;
	}
	unsigned at = live_place(p);
	for (int tries = 0; tries < LIVE_SLOTS; tries++, at = (at + 1) & (LIVE_SLOTS - 1)) {
		if (!g_live[at].p || g_live[at].p == LIVE_GONE) {
			g_live[at].p = p; g_live[at].from = from;
			break;
		}
	}
	SDL_UnlockSpinlock(&g_live_lock);
}

static void live_drop(void const *const p)
{
	if (!g_live || !p) {
		return;
	}
	SDL_LockSpinlock(&g_live_lock);
	unsigned at = live_place(p);
	for (int tries = 0; tries < LIVE_SLOTS && g_live[at].p; tries++, at = (at + 1) & (LIVE_SLOTS - 1)) {
		if (g_live[at].p == p) {
			g_live[at].p = LIVE_GONE;
			break;
		}
	}
	SDL_UnlockSpinlock(&g_live_lock);
}

__attribute__((noinline)) void *__wrap_malloc(size_t const n)
{
	void *const p = __real_malloc(n);
	live_add(p, __builtin_return_address(0));
	return p;
}

__attribute__((noinline)) void *__wrap_calloc(size_t const n, size_t const sz)
{
	void *const p = __real_calloc(n, sz);
	live_add(p, __builtin_return_address(0));
	return p;
}

__attribute__((noinline)) void *__wrap_memalign(size_t const a, size_t const n)
{
	void *const p = __real_memalign(a, n);
	live_add(p, __builtin_return_address(0));
	return p;
}

__attribute__((noinline)) void *__wrap_realloc(void *const was, size_t const n)
{
	void *const p = __real_realloc(was, n);
	if (p || !n) {
		live_drop(was);
	}
	live_add(p, __builtin_return_address(0));
	return p;
}

__attribute__((noinline)) void *__wrap_aligned_alloc(size_t const a, size_t const n)
{
	void *const p = __real_aligned_alloc(a, n);
	live_add(p, __builtin_return_address(0));
	return p;
}

void __wrap_free(void *const p)
{
	live_drop(p);
	__real_free(p);
}

/* The live blocks summed by the address that asked for them: a line an asker, its blocks' bytes as the C library holds
 * them (malloc_usable_size) and their count. */
static void live_report(void)
{
	static struct { void *from; unsigned bytes, blocks; } owner[OWNERS];
	int owners = 0;
	unsigned others = 0, other_blocks = 0;
	SDL_LockSpinlock(&g_live_lock);
	for (int i = 0; i < LIVE_SLOTS; i++) {
		if (!g_live[i].p || g_live[i].p == LIVE_GONE) {
			continue;
		}
		unsigned const n = (unsigned)malloc_usable_size(g_live[i].p);
		int k = 0;
		while (k < owners && owner[k].from != g_live[i].from) {
			k++;
		}
		if (k == OWNERS) {
			others += n; other_blocks++;
			continue;
		}
		if (k == owners) {
			owner[owners].from = g_live[i].from; owner[owners].bytes = 0; owner[owners].blocks = 0;
			owners++;
		}
		owner[k].bytes += n; owner[k].blocks++;
	}
	SDL_UnlockSpinlock(&g_live_lock);
	struct mallinfo const mi = mallinfo();
	bust_log("mem: live blocks, heap end %u KiB, in use %u KiB", (unsigned)(g_heap_end >> 10), (unsigned)((size_t)mi.uordblks >> 10));
	for (int k = 0; k < owners; k++) {
		bust_log("mem: live %u %u %p", owner[k].bytes, owner[k].blocks, owner[k].from);
	}
	if (other_blocks) {
		bust_log("mem: live %u %u 0", others, other_blocks);
	}
	bust_log("mem: live end");
}

/* The heap's free runs of 32 KiB or more, in address order, each with the live block below it and the one above (their
 * bytes and askers): what keeps the free memory in pieces. */
static int live_by_address(void const *const a, void const *const b)
{
	live_slot const *const x = a, *const y = b;
	return (uintptr_t)x->p < (uintptr_t)y->p ? -1 : (uintptr_t)x->p > (uintptr_t)y->p;
}

static void gaps_report(void)
{
	enum { MOST = 16384, GAP = 32 * 1024 };
	live_slot *const at = __real_malloc(MOST * sizeof *at);
	if (!at) {
		return;
	}
	int n = 0;
	SDL_LockSpinlock(&g_live_lock);
	for (int i = 0; i < LIVE_SLOTS && n < MOST; i++) {
		if (g_live[i].p && g_live[i].p != LIVE_GONE && g_live[i].p != (void *)at) {
			at[n++] = g_live[i];
		}
	}
	SDL_UnlockSpinlock(&g_live_lock);
	qsort(at, (size_t)n, sizeof *at, live_by_address);
	bust_log("mem: gaps among %d blocks, heap end %u KiB", n, (unsigned)(g_heap_end >> 10));
	for (int i = 0; i + 1 < n; i++) {
		uintptr_t const end = (uintptr_t)at[i].p + malloc_usable_size(at[i].p);
		if ((uintptr_t)at[i + 1].p >= end + GAP) {
			bust_log("mem: gap %u KiB at %p, below it %u bytes from %p, above it %u bytes from %p", (unsigned)(((uintptr_t)at[i + 1].p - end) >> 10),
				(void *)end, (unsigned)malloc_usable_size(at[i].p), at[i].from, (unsigned)malloc_usable_size(at[i + 1].p), at[i + 1].from);
		}
	}
	bust_log("mem: gaps end");
	__real_free(at);
}

/* BUST_MEM_LOG=1: a line each time the heap's highest end has grown by 64 KiB since the last one, with the bytes in use
 * then and the block that lies highest (its bytes and who asked for it: what the end grew for), and a line when the
 * system refuses the heap more. BUST_MEM_LIVE=N: the live blocks by asker (live_report; the
 * addresses are for psp-addr2line) once, N seconds into the run. BUST_MEM_LIVE_TOP=N: the same once, when the heap's
 * highest end first reaches N KiB (the blocks of a load's peak), and the heap's free runs then (gaps_report). */
static int mem_log(void *const unused)
{
	(void)unused;
	size_t told = 0;
	size_t refused = 0;
	char const *const live = getenv("BUST_MEM_LIVE");
	Uint64 live_at = live ? SDL_GetTicks() + (Uint64)atoi(live) * 1000 : 0;
	char const *const live_top = getenv("BUST_MEM_LIVE_TOP");
	size_t live_over = live_top ? (size_t)atoi(live_top) << 10 : 0;
	for (;;) {
		size_t const top = g_heap_top;
		if (top >= told + 64 * 1024) {
			struct mallinfo const mi = mallinfo();
			told = top;
			bust_log("mem: heap top %u KiB, end %u KiB, in use %u KiB, system free %u KiB, main stack never used %d KiB, for %u bytes from %p",
				(unsigned)(top >> 10), (unsigned)(g_heap_end >> 10), (unsigned)((size_t)mi.uordblks >> 10),
				(unsigned)(sceKernelTotalFreeMemSize() >> 10), sceKernelGetThreadStackFreeSize(g_main_thread) >> 10, g_reach_bytes, g_reach_from);
		}
		if (g_heap_refused != refused) {
			refused = g_heap_refused;
			bust_log("mem: the system refused the heap %u KiB more at %u KiB", (unsigned)(refused >> 10), (unsigned)(g_heap_end >> 10));
		}
		if (live_at && SDL_GetTicks() >= live_at) {
			live_at = 0;
			live_report();
		}
		if (live_over && top >= live_over) {
			live_over = 0;
			live_report();
			gaps_report();
		}
		SDL_Delay(20);
	}
	return 0;
}

int main(int const argc, char *argv[])
{
	g_main_thread = sceKernelGetThreadId();
	setup();
	if (getenv("BUST_MEM_LOG")) {
		g_live = __real_calloc(LIVE_SLOTS, sizeof *g_live);
		SDL_Thread *const t = SDL_CreateThread(mem_log, "mem", NULL);
		if (t) {
			SDL_DetachThread(t);
		}
	}
	/* BUST_ARGS (env.txt): the engine's command line, split at its spaces; a PSP program is started without one */
	static char line[512];
	static char *args[32];
	char const *const given = getenv("BUST_ARGS");
	if (!given || !*given) {
		return bust_engine_main(argc, argv);
	}
	int n = 0;
	args[n++] = argc > 0 ? argv[0] : line + sizeof line - 1;
	snprintf(line, sizeof line - 1, "%s", given);
	char *rest = NULL;
	for (char *w = strtok_r(line, " ", &rest); w && n < (int)(sizeof args / sizeof args[0]) - 1; w = strtok_r(NULL, " ", &rest)) {
		args[n++] = w;
	}
	args[n] = NULL;
	return bust_engine_main(n, args);
}
