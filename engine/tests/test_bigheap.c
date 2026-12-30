/* test_bigheap.c — the large blocks' region (util/bigheap.h): blocks lie inside the region and above the floor, on their
 * alignment, apart from each other (each keeps the bytes written into it); a freed run is taken again by the next block
 * of its size, so a round of the same blocks made and freed again and again leaves the lowest address where it was; a
 * block grows in place only into free room; a full table and a floor in the way give NULL. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/util/bigheap.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { REGION = 4 << 20, HELD = 512 };

static u32 g_seed = 12345;
static u32 rnd(void) { g_seed = g_seed * 1664525u + 1013904223u; return g_seed >> 8; }

typedef struct { u8 *p; size_t bytes; u8 tag; } held;

static void fill(held const *const b) { memset(b->p, b->tag, b->bytes); }

static bool whole(held const *const b)
{
	for (size_t i = 0; i < b->bytes; i++) {
		if (b->p[i] != b->tag) {
			return false;
		}
	}
	return true;
}

static void table_check(bust_bigheap const *const h, uintptr_t const floor, char const *const when)
{
	size_t used = 0;
	for (int i = 0; i < h->count; i++) {
		bust_bigblock const *const b = &h->block[i];
		CHECK(b->at % BUST_BIGHEAP_LINE == 0 && b->bytes % BUST_BIGHEAP_LINE == 0 && b->bytes, "%s: block %d is whole lines", when, i);
		CHECK(b->at >= floor && b->at + b->bytes <= h->top, "%s: block %d lies in the region", when, i);
		CHECK(i == 0 || h->block[i - 1].at + h->block[i - 1].bytes <= b->at, "%s: block %d lies above block %d", when, i, i - 1);
		used += b->bytes;
	}
	CHECK(used == h->used, "%s: the bytes in use are the blocks' (%zu, %zu)", when, used, h->used);
}

int main(void)
{
	u8 *const mem = malloc(REGION + BUST_BIGHEAP_LINE);
	static bust_bigheap h;
	static held b[HELD];
	if (!mem) {
		printf("FAIL: no memory\n"); return 1;
	}
	uintptr_t const floor = ((uintptr_t)mem + BUST_BIGHEAP_LINE - 1) & ~(uintptr_t)(BUST_BIGHEAP_LINE - 1);
	bust_bigheap_init(&h, floor + REGION);
	CHECK(bust_bigheap_low(&h) == floor + REGION, "an empty region's lowest address is its end");
	CHECK(!bust_bigheap_take(&h, REGION + 1, 0, floor), "a block larger than the region is refused");
	CHECK(!bust_bigheap_give(&h, mem) && !bust_bigheap_size(&h, mem), "an address that is no block's is told so");

	/* blocks made, written, grown, cut and freed at random */
	int count = 0;
	for (int step = 0; step < 20000; step++) {
		u32 const what = rnd() % 8;
		if (what < 4 && count < HELD) {
			held n = { NULL, 1 + rnd() % (48 * 1024), (u8)(1 + rnd() % 255) };
			size_t const align = (size_t)16 << rnd() % 8;   /* 16 to 2,048 */
			n.p = bust_bigheap_take(&h, n.bytes, align, floor);
			if (n.p) {
				CHECK((uintptr_t)n.p % (align > BUST_BIGHEAP_LINE ? align : BUST_BIGHEAP_LINE) == 0, "step %d: a block on its alignment", step);
				CHECK(bust_bigheap_size(&h, n.p) >= n.bytes, "step %d: a block as long as asked", step);
				fill(&n);
				b[count++] = n;
			}
		} else if (what < 6 && count) {
			int const i = (int)(rnd() % (u32)count);
			CHECK(whole(&b[i]), "step %d: a block keeps its bytes until it is freed", step);
			CHECK(bust_bigheap_give(&h, b[i].p), "step %d: a block is freed", step);
			CHECK(!bust_bigheap_give(&h, b[i].p), "step %d: and is no block after", step);
			b[i] = b[--count];
		} else if (count) {
			int const i = (int)(rnd() % (u32)count);
			size_t const bytes = 1 + rnd() % (64 * 1024);
			if (bust_bigheap_resize(&h, b[i].p, bytes)) {
				CHECK(bytes > b[i].bytes || whole(&b[i]), "step %d: a block cut or grown keeps its bytes", step);
				CHECK(bust_bigheap_size(&h, b[i].p) >= bytes, "step %d: a resized block is as long as asked", step);
				b[i].bytes = bytes;
				fill(&b[i]);
			} else {
				CHECK(bytes > bust_bigheap_size(&h, b[i].p), "step %d: a cut is never refused", step);
			}
		}
		if (step % 500 == 0) {
			table_check(&h, floor, "random");
		}
	}
	table_check(&h, floor, "random, the end");
	for (int i = 0; i < count; i++) {
		CHECK(whole(&b[i]), "the end: block %d keeps its bytes", i);
		bust_bigheap_give(&h, b[i].p);
	}
	CHECK(h.count == 0 && h.used == 0 && bust_bigheap_low(&h) == h.top, "every block freed leaves the region empty");

	/* kept blocks, then a round's blocks made and freed over and over: the region's lowest address stays */
	static size_t const kept[] = { 300000, 200000, 140000, 140000 }, round[] = { 344000, 344000, 344000, 283000, 303000, 138000, 300000, 126000, 65536, 16384, 33000 };
	enum { ROUND = sizeof round / sizeof round[0] };
	void *r[ROUND];
	for (size_t i = 0; i < sizeof kept / sizeof kept[0]; i++) {
		CHECK(bust_bigheap_take(&h, kept[i], 0, floor), "a kept block");
	}
	uintptr_t low = 0;
	for (int turn = 0; turn < 50; turn++) {
		for (int i = 0; i < ROUND; i++) {
			r[i] = bust_bigheap_take(&h, round[(i + turn) % ROUND], 0, floor);   /* another order each turn */
			CHECK(r[i], "turn %d: a round's block", turn);
		}
		if (turn == 0) {
			low = bust_bigheap_low(&h);
			/* a block that stays, made in the middle of the first round */
			CHECK(bust_bigheap_take(&h, 65536, 0, floor), "a block kept from the first round on");
		}
		CHECK(bust_bigheap_low(&h) >= low - 65536, "turn %d: the region is no lower than after the first round (%zu bytes lower)", turn, (size_t)(low - bust_bigheap_low(&h)));
		for (int i = 0; i < ROUND; i++) {
			bust_bigheap_give(&h, r[(i * 7) % ROUND]);
		}
	}
	table_check(&h, floor, "rounds");

	/* the floor */
	bust_bigheap_init(&h, floor + REGION);
	void *const high = bust_bigheap_take(&h, 1 << 20, 0, floor + REGION - (1 << 20));
	CHECK(high == (void *)(floor + REGION - (1 << 20)), "a block right down to the floor");
	CHECK(!bust_bigheap_take(&h, 64, 0, floor + REGION - (1 << 20)), "nothing under the floor");
	CHECK(bust_bigheap_take(&h, 64, 0, floor) == (void *)(floor + REGION - (1 << 20) - 64), "a lower floor makes room under the lowest block");
	CHECK(!bust_bigheap_resize(&h, (void *)(floor + REGION - (1 << 20) - 64), 65), "a block does not grow into the one above it");
	CHECK(bust_bigheap_resize(&h, high, 100) && bust_bigheap_resize(&h, high, 1 << 20), "a block cut grows back into its own room");
	CHECK(!bust_bigheap_resize(&h, high, SIZE_MAX) && !bust_bigheap_resize(&h, high, SIZE_MAX - 62) && bust_bigheap_size(&h, high) == 1 << 20,
		"a size that would wrap is refused, the block as it was");
	CHECK(!bust_bigheap_take(&h, SIZE_MAX, 0, floor) && !bust_bigheap_take(&h, SIZE_MAX - 62, 0, floor), "and no block of such a size is made");

	/* the table's end */
	bust_bigheap_init(&h, floor + REGION);
	int made = 0;
	while (bust_bigheap_take(&h, 64, 0, floor)) {
		made++;
	}
	CHECK(made == BUST_BIGHEAP_BLOCKS, "the table holds %d blocks, then refuses (%d made)", BUST_BIGHEAP_BLOCKS, made);

	free(mem);
	if (failures) {
		printf("test_bigheap: %d FAILED\n", failures);
		return 1;
	}
	printf("test_bigheap: ok\n");
	return 0;
}
