/* bigheap.c — see bigheap.h. */
#include "bigheap.h"

#include <string.h>

static size_t lines(size_t const bytes)
{
	return ((bytes ? bytes : 1) + BUST_BIGHEAP_LINE - 1) & ~(size_t)(BUST_BIGHEAP_LINE - 1);
}

void bust_bigheap_init(bust_bigheap *const h, uintptr_t const top)
{
	h->top = top & ~(uintptr_t)(BUST_BIGHEAP_LINE - 1);
	h->count = 0;
	h->used = 0;
}

uintptr_t bust_bigheap_low(bust_bigheap const *const h) { return h->count ? h->block[0].at : h->top; }

/* The place of the block at `at` in the table, or -1. */
static int find(bust_bigheap const *const h, uintptr_t const at)
{
	int lo = 0, hi = h->count - 1;
	while (lo <= hi) {
		int const mid = lo + (hi - lo) / 2;
		if (h->block[mid].at == at) {
			return mid;
		}
		if (h->block[mid].at < at) {
			lo = mid + 1;
		} else {
			hi = mid - 1;
		}
	}
	return -1;
}

/* The end of the free run above block i: the next block, or the region's end. */
static uintptr_t run_end(bust_bigheap const *const h, int const i) { return i + 1 < h->count ? h->block[i + 1].at : h->top; }

void *bust_bigheap_take(bust_bigheap *const h, size_t const bytes, size_t const align, uintptr_t const floor)
{
	if (!h->top || h->count == BUST_BIGHEAP_BLOCKS || bytes > h->top) {
		return NULL;
	}
	size_t const n = lines(bytes);
	uintptr_t const mask = ~(uintptr_t)((align > BUST_BIGHEAP_LINE ? align : BUST_BIGHEAP_LINE) - 1);
	/* the smallest run between two blocks (or the last one and the region's end) that holds it */
	int best = -1;
	uintptr_t best_at = 0;
	size_t best_room = 0;
	for (int i = 0; i < h->count; i++) {
		uintptr_t const from = h->block[i].at + h->block[i].bytes, to = run_end(h, i);
		size_t const room = to - from;
		if (room < n || (best >= 0 && room >= best_room)) {
			continue;
		}
		uintptr_t const at = (to - n) & mask;
		if (at >= from) {
			best = i; best_at = at; best_room = room;
		}
	}
	int place;   /* where it goes in the table */
	if (best >= 0) {
		place = best + 1;
	} else {
		uintptr_t const under = bust_bigheap_low(h);
		if (under < n || ((under - n) & mask) < floor) {
			return NULL;
		}
		best_at = (under - n) & mask;
		place = 0;
	}
	memmove(&h->block[place + 1], &h->block[place], (size_t)(h->count - place) * sizeof h->block[0]);
	h->block[place].at = best_at;
	h->block[place].bytes = n;
	h->count++;
	h->used += n;
	return (void *)best_at;
}

size_t bust_bigheap_size(bust_bigheap const *const h, void const *const p)
{
	int const i = find(h, (uintptr_t)p);
	return i < 0 ? 0 : h->block[i].bytes;
}

bool bust_bigheap_give(bust_bigheap *const h, void const *const p)
{
	int const i = find(h, (uintptr_t)p);
	if (i < 0) {
		return false;
	}
	h->used -= h->block[i].bytes;
	memmove(&h->block[i], &h->block[i + 1], (size_t)(h->count - i - 1) * sizeof h->block[0]);
	h->count--;
	return true;
}

bool bust_bigheap_resize(bust_bigheap *const h, void const *const p, size_t const bytes)
{
	int const i = find(h, (uintptr_t)p);
	if (i < 0 || bytes > h->top) {   /* a size past the region would wrap to few lines */
		return false;
	}
	size_t const n = lines(bytes);
	if (n > run_end(h, i) - h->block[i].at) {
		return false;
	}
	h->used = h->used - h->block[i].bytes + n;
	h->block[i].bytes = n;
	return true;
}
