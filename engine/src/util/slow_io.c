/* slow_io.c — the simulated slow drive (slow_io.h). */
#include "slow_io.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

enum {
	BLOCK_SHIFT = 20,                /* 1 MiB blocks */
	CACHED_MAX = 65536,              /* the blocks remembered (64 GiB of reads): past it nothing is cached */
};

static atomic_flag lock = ATOMIC_FLAG_INIT;
static int state = -1;                /* -1 unread, 0 off, 1 on */
static double bytes_per_us, request_us;
static u64 *cached;                   /* CACHED_MAX of them once the switch is on: hash(name) ^ block, open addressing; 0 empty */

static u64 key_of(char const *name)
{
	u64 h = 1469598103934665603uLL;   /* FNV-1a */
	for (; *name; name++) {
		h = (h ^ (u8)*name) * 1099511628211uLL;
	}
	return h;
}

/* Whether the block was cached; caches it. Under the lock. */
static bool touch(u64 k)
{
	if (!k) {
		k = 1;
	}
	for (u32 i = 0, at = (u32)(k % CACHED_MAX); i < CACHED_MAX; i++, at = (at + 1) % CACHED_MAX) {
		if (cached[at] == k) {
			return true;
		}
		if (!cached[at]) {
			cached[at] = k; return false;
		}
	}
	return false;
}

static void sleep_us(double const us)
{
	if (us <= 0) {
		return;
	}
#ifdef _WIN32
	Sleep((DWORD)(us / 1000.0));
#else
	struct timespec const ts = { (time_t)(us / 1e6), (long)((us - (double)(time_t)(us / 1e6) * 1e6) * 1000.0) };
	nanosleep(&ts, NULL);
#endif
}

void bust_slow_io(char const *const name, u64 const offset, u64 const n)
{
	if (state < 0) {
		char const *const e = getenv("BUST_SLOW_IO");
		double const mbps = e ? atof(e) : 0.0;
		char const *const c = e ? strchr(e, ',') : NULL;
		bytes_per_us = mbps > 0 ? mbps : 0.0;   /* 1 MB/s = 1 byte a microsecond */
		request_us = c ? atof(c + 1) * 1000.0 : 0.0;
		cached = mbps > 0 ? bust_calloc(CACHED_MAX, sizeof *cached) : NULL;
		state = cached ? 1 : 0;
		if (state) {
			bust_infof("slow io: %.1f MB/s, %.1f ms a request\n", mbps, request_us / 1000.0);
		}
	}
	if (state != 1 || !name || n == 0) {
		return;
	}
	u64 k = key_of(name), uncached = 0;
	bust_flag_lock(&lock);
	for (u64 b = offset >> BLOCK_SHIFT; b <= (offset + n - 1) >> BLOCK_SHIFT; b++) {
		if (!touch(k ^ (b * 0x9e3779b97f4a7c15uLL))) {
			uncached += (u64)1 << BLOCK_SHIFT;
		}
	}
	atomic_flag_clear(&lock);
	if (!uncached) {
		return;
	}
	if (uncached > n) {
		uncached = n;
	}
	sleep_us(request_us + (double)uncached / bytes_per_us);
}
