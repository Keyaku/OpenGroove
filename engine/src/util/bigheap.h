/* bigheap.h — large blocks kept apart from the C library's heap, for a machine without paged memory whose heap is one
 * region of addresses (the PSP: ports/psp/src/main.c). The library's heap grows up from the region's start; these
 * blocks are placed from its end down, so a small block that stays (a name, a palette row, a thread's record) never
 * lies between two large ones that go, where it would keep their memory from the next large block. What glibc does
 * with a mapping a block (bust_heap_setup).
 *
 * The blocks are known by a table, not by headers in the memory: by address, 64 bytes apart at the least. A block takes
 * the smallest free run between two blocks that holds it, at the run's upper end; without one, the place under the
 * lowest block, down to the floor the caller gives (the library's heap's end). No lock of its own: the caller's. */
#ifndef BUST_UTIL_BIGHEAP_H
#define BUST_UTIL_BIGHEAP_H

#include "bust_a_groove.h"

enum {
	BUST_BIGHEAP_BLOCKS = 2048,
	BUST_BIGHEAP_LINE = 64,   /* a block's alignment and its size's unit: a line of the PSP's cache (gu.c chip_alloc) */
};

typedef struct {
	uintptr_t at;
	size_t bytes;   /* whole lines */
} bust_bigblock;

typedef struct {
	uintptr_t top;    /* the region's end; 0: not set up */
	int count;
	size_t used;      /* the blocks' bytes */
	bust_bigblock block[BUST_BIGHEAP_BLOCKS];   /* by address, the lowest first */
} bust_bigheap;

/* The region ends at `top` (cut down to a whole line). */
void bust_bigheap_init(bust_bigheap *h, uintptr_t top);

/* A block of `bytes` at a multiple of `align` (a power of two; below a line: a line), nowhere under `floor`. NULL: no
 * room, or the table is full. */
void *bust_bigheap_take(bust_bigheap *h, size_t bytes, size_t align, uintptr_t floor);

/* p's block's bytes; 0: not one of its blocks. */
size_t bust_bigheap_size(bust_bigheap const *h, void const *p);

/* p's block is free. False: not one of its blocks. */
bool bust_bigheap_give(bust_bigheap *h, void const *p);

/* p's block is `bytes` long where it lies: cut, or grown into the free run above it. False: no room there. */
bool bust_bigheap_resize(bust_bigheap *h, void const *p, size_t bytes);

/* The lowest block's address (the region's end with none): the library's heap may grow to here. */
uintptr_t bust_bigheap_low(bust_bigheap const *h);

#endif
