/* main.c — the PSP's start-up (.claude/docs/engine/PSP.md): the program's folder on the memory stick holds everything (the
 * engine's scripts and fonts, the packs, the settings and saves), then the engine's main (util/machine.h
 * bust_engine_main) on the main thread. */
#include <errno.h>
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
#include "util/bigheap.h"
#include "util/bust_a_groove.h"

/* A start, the title, a demo, the movies, the menus and their pages, the selects, practice, the Tutorial and a round use 49
 * KiB at the most (BUST_MEM_LOG's "main stack never used"), and the largest frame of one function is 36; the SDK's default
 * for the main thread is 256. */
PSP_MAIN_THREAD_STACK_SIZE_KB(192);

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

/* The heap (PSP.md "Memory"). The C library takes its heap from the system through _sbrk, one region of addresses
 * given whole at the first call, and the link routes that and the library's allocation calls here (-Wl,--wrap). Blocks
 * of BIG_BYTES and more are not the library's: they lie from the region's end down (util/bigheap.h), where no small
 * block that stays can sit between two of them, and the library's heap grows up from the start to the lowest of them at
 * the most. A PSP has no paged memory: the two parts' highest sum is the memory a run needed, exact whatever allocates
 * (the engine, Lua, SDL). The table is guarded by the library's own heap lock, which _sbrk is called under. */
enum { BIG_BYTES = 4 * 1024 };
void *__real__sbrk(ptrdiff_t n);
static bust_bigheap g_big;
static volatile uintptr_t g_low_end;   /* the library's heap's end: an address at or past it is a large block's */
static uintptr_t g_base;
static volatile size_t g_heap_end, g_heap_top, g_heap_refused;   /* both parts' bytes now and at the most; the growth last refused */
static SceUID g_main_thread;   /* for its stack's untouched part (sceKernelGetThreadStackFreeSize), told with the heap's */

static void heap_measure(void)
{
	g_heap_end = (g_low_end - g_base) + (g_big.top - bust_bigheap_low(&g_big));
	if (g_heap_end > g_heap_top) {
		g_heap_top = g_heap_end;
	}
}

/* The region's end: the most the system's _sbrk gives, found by asking, a halved step at a time. */
static uintptr_t region_end(uintptr_t const now)
{
	size_t have = 0;
	for (size_t step = (size_t)64 << 20; step >= 4096; step >>= 1) {
		if (__real__sbrk((ptrdiff_t)step) != (void *)-1) {
			have += step;
		}
	}
	__real__sbrk(-(ptrdiff_t)have);
	return now + have;
}

void *__wrap__sbrk(ptrdiff_t const n)
{
	if (!g_base) {
		void *const start = __real__sbrk(0);
		if (start == (void *)-1) {
			return start;
		}
		g_base = g_low_end = (uintptr_t)start;
		bust_bigheap_init(&g_big, region_end(g_base));
	}
	if (n > 0 && g_low_end + (size_t)n > bust_bigheap_low(&g_big)) {
		g_heap_refused = (size_t)n;
		errno = ENOMEM;
		return (void *)-1;
	}
	void *const was = __real__sbrk(n);
	if (was == (void *)-1) {
		g_heap_refused = n > 0 ? (size_t)n : 1;
		return was;
	}
	g_low_end = (uintptr_t)was + (size_t)n;
	heap_measure();
	return was;
}

void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t sz);
void *__real_realloc(void *p, size_t n);
void *__real_memalign(size_t a, size_t n);
void __real_free(void *p);

static bool is_big(void const *const p) { return (uintptr_t)p >= g_low_end; }

static void *big_take(size_t const n, size_t const align)
{
	if (!g_big.top) {
		return NULL;
	}
	__malloc_lock(_REENT);
	void *p = bust_bigheap_take(&g_big, n, align, g_low_end);
	if (!p) {
		malloc_trim(0);   /* the library's heap's free end back first */
		p = bust_bigheap_take(&g_big, n, align, g_low_end);
	}
	heap_measure();
	__malloc_unlock(_REENT);
	return p;
}

static void big_give(void *const p)
{
	__malloc_lock(_REENT);
	bust_bigheap_give(&g_big, p);
	heap_measure();
	__malloc_unlock(_REENT);
}

/* A block's bytes, whichever part holds it. */
static size_t block_bytes(void *const p)
{
	if (!is_big(p)) {
		return malloc_usable_size(p);
	}
	__malloc_lock(_REENT);
	size_t const n = bust_bigheap_size(&g_big, p);
	__malloc_unlock(_REENT);
	return n;
}

/* A block of n bytes (align 0: any place): a large one among the large ones; either kind in the other part when its
 * own has no room. */
static void *heap_take(size_t const n, size_t const align)
{
	void *p = n >= BIG_BYTES ? big_take(n, align) : NULL;
	if (!p) {
		p = align ? __real_memalign(align, n) : __real_malloc(n);
	}
	if (!p && n < BIG_BYTES) {
		p = big_take(n, align);
	}
	return p;
}

static void heap_give(void *const p)
{
	if (p && is_big(p)) {
		big_give(p);
	} else {
		__real_free(p);
	}
}

static void *heap_resize(void *const was, size_t const n)
{
	if (!was) {
		return heap_take(n, 0);
	}
	if (!n) {
		heap_give(was);
		return NULL;
	}
	if (!is_big(was) && n < BIG_BYTES) {
		void *const p = __real_realloc(was, n);
		if (p) {
			return p;
		}
	}
	if (is_big(was) && n >= BIG_BYTES / 2) {
		__malloc_lock(_REENT);
		bool const there = bust_bigheap_resize(&g_big, was, n);
		__malloc_unlock(_REENT);
		if (there) {
			return was;
		}
	}
	void *const p = heap_take(n, 0);
	if (p) {
		size_t const had = block_bytes(was);
		memcpy(p, was, had < n ? had : n);
		heap_give(was);
		return p;
	}
	/* no room for a second block: where it lies, if that part can */
	if (!is_big(was)) {
		return __real_realloc(was, n);
	}
	__malloc_lock(_REENT);
	bool const there = bust_bigheap_resize(&g_big, was, n);
	__malloc_unlock(_REENT);
	return there ? was : NULL;
}

/* The blocks' owners: every live block with the address it was asked from, kept while BUST_MEM_LOG is set. A table of
 * LIVE_SLOTS places found by the block's address, taken from the heap when the log starts (1 MiB of the heap the log
 * then reports). */
enum { LIVE_SLOTS = 1 << 17, OWNERS = 2048 };
typedef struct { void *p; void *from; } live_slot;
static live_slot *g_live;
static SDL_SpinLock g_live_lock;
static void *const LIVE_GONE = (void *)1;   /* a place a freed block left: a search goes past it */

static unsigned live_place(void const *const p) { return (unsigned)(((uintptr_t)p >> 3) * 2654435761u) >> 15; }

/* The block that lies highest of the library's heap so far: the one its end last grew for. */
static volatile uintptr_t g_reach_end;
static volatile unsigned g_reach_bytes;
static void *volatile g_reach_from;

static void live_add(void *const p, void *const from)
{
	if (!g_live || !p) {
		return;
	}
	unsigned const bytes = (unsigned)block_bytes(p);
	SDL_LockSpinlock(&g_live_lock);
	if (!is_big(p) && (uintptr_t)p + bytes > g_reach_end) {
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

__attribute__((noinline, used)) void *__wrap_malloc(size_t const n)
{
	void *const p = heap_take(n, 0);
	live_add(p, __builtin_return_address(0));
	return p;
}

__attribute__((noinline, used)) void *__wrap_calloc(size_t const n, size_t const sz)
{
	void *p = NULL;
	if (!sz || n <= SIZE_MAX / sz) {
		p = heap_take(n * sz, 0);
		if (p) {
			memset(p, 0, n * sz);
		}
	}
	live_add(p, __builtin_return_address(0));
	return p;
}

__attribute__((noinline, used)) void *__wrap_memalign(size_t const a, size_t const n)
{
	void *const p = heap_take(n, a);
	live_add(p, __builtin_return_address(0));
	return p;
}

__attribute__((noinline, used)) void *__wrap_realloc(void *const was, size_t const n)
{
	live_drop(was);   /* before its memory can be another block's */
	void *const p = heap_resize(was, n);
	live_add(p || !n ? p : was, __builtin_return_address(0));   /* refused: the old block stays */
	return p;
}

__attribute__((noinline, used)) void *__wrap_aligned_alloc(size_t const a, size_t const n)
{
	void *const p = heap_take(n, a);
	live_add(p, __builtin_return_address(0));
	return p;
}

void __wrap_free(void *const p)
{
	live_drop(p);
	heap_give(p);
}

/* The toolchain's thread library (pthread-embedded) hands a thread's first function its parameters, three words in a block
 * pthread_create made, and never frees them: 12 bytes left behind by every thread. The link routes its call for a new
 * thread here (-Wl,--wrap): the thread starts in thread_first, which reads the words into its own frame, there as long as
 * the thread is, and frees the block. The first function is one for every thread (pte_threadStart; the library's link-time
 * optimised objects call it past a wrap of its own name). */
typedef struct { void *thread; void *(*start)(void *); void *arg; } thread_parms;
typedef int (*thread_entry)(void *parms);
static thread_entry volatile g_thread_entry;

static int thread_first(void *const parms)
{
	thread_parms own;
	memcpy(&own, parms, sizeof own);
	free(parms);
	return g_thread_entry(&own);
}

int __real_pte_osThreadCreate(thread_entry entry, int stack, int priority, void *parms, SceUID *thread);
__attribute__((used)) int __wrap_pte_osThreadCreate(thread_entry const entry, int const stack, int const priority, void *const parms, SceUID *const thread)
{
	g_thread_entry = entry;
	return __real_pte_osThreadCreate(thread_first, stack, priority, parms, thread);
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
		unsigned const n = (unsigned)block_bytes(g_live[i].p);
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
	bust_log("mem: live blocks, heap end %u KiB, in use %u KiB", (unsigned)(g_heap_end >> 10), (unsigned)(((size_t)mi.uordblks + g_big.used) >> 10));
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
		uintptr_t const end = (uintptr_t)at[i].p + block_bytes(at[i].p);
		if ((uintptr_t)at[i + 1].p >= end + GAP) {
			bust_log("mem: gap %u KiB at %p, below it %u bytes from %p, above it %u bytes from %p", (unsigned)(((uintptr_t)at[i + 1].p - end) >> 10),
				(void *)end, (unsigned)block_bytes(at[i].p), at[i].from, (unsigned)block_bytes(at[i + 1].p), at[i + 1].from);
		}
	}
	bust_log("mem: gaps end");
	__real_free(at);
}

/* BUST_MEM_LOG=1: a line each time the heap's highest end has grown by 64 KiB since the last one, with the bytes in use
 * then and the block that lies highest (its bytes and who asked for it: what the end grew for), and a line when the
 * system refuses the heap more. BUST_MEM_LIVE=N[,N...]: the live blocks by asker (live_report; the addresses are for
 * psp-addr2line) at each of those seconds into the run, the earliest first. BUST_MEM_LIVE_TOP=N: the same once, when the heap's
 * highest end first reaches N KiB (the blocks of a load's peak), and the heap's free runs then (gaps_report). */
static int mem_log(void *const unused)
{
	(void)unused;
	size_t told = 0;
	size_t refused = 0;
	char const *live = getenv("BUST_MEM_LIVE");
	Uint64 const start = SDL_GetTicks();
	char const *const live_top = getenv("BUST_MEM_LIVE_TOP");
	size_t live_over = live_top ? (size_t)atoi(live_top) << 10 : 0;
	for (;;) {
		size_t const top = g_heap_top;
		if (top >= told + 64 * 1024) {
			struct mallinfo const mi = mallinfo();
			told = top;
			bust_log("mem: heap top %u KiB, end %u KiB (%u under %d large blocks), in use %u KiB, system free %u KiB, main stack never used %d KiB, for %u bytes from %p",
				(unsigned)(top >> 10), (unsigned)(g_heap_end >> 10), (unsigned)((g_big.top - bust_bigheap_low(&g_big)) >> 10), g_big.count, (unsigned)(((size_t)mi.uordblks + g_big.used) >> 10),
				(unsigned)(sceKernelTotalFreeMemSize() >> 10), sceKernelGetThreadStackFreeSize(g_main_thread) >> 10, g_reach_bytes, g_reach_from);
		}
		if (g_heap_refused != refused) {
			refused = g_heap_refused;
			bust_log("mem: the system refused the heap %u KiB more at %u KiB", (unsigned)(refused >> 10), (unsigned)(g_heap_end >> 10));
		}
		if (live && SDL_GetTicks() >= start + (Uint64)atoi(live) * 1000) {
			live = strchr(live, ',');
			live = live ? live + 1 : NULL;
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
