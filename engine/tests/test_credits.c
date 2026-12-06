/* test_credits.c — the credit table reads from ENDING.DBI and scrolls. */
#define CREDITS_HASH 0xc20502e4u   /* the E disc's */
#include "../src/format/assets.h"
#include "../src/game/credits.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	printf("test: the credits\n");
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *a = bust_assets_open(argv[1]);
	size_t n = 0;
	u8 const *d = a ? bust_assets_file(a, "BIN1/ENDING.DBI", &n) : NULL;
	if (!d) {
		printf("no BIN1/ENDING.DBI; skipped\nOK\n"); return 0;
	}
	static bust_credits c;
	CHECK(bust_credits_load(&c, d, n), "the credit table loads");
	printf("  %d credit lines\n", c.count);
	CHECK(c.count >= 12, "at least the twelve lines the first look found (%d)", c.count);
	/* 12-byte records: 169 lines, the first the title, the last two the closing line (x 40) and the publisher (x 70); their
	 * text is checked by a hash (FNV-1a over lines 0, 1, 167 and 168, each ended by a newline), not quoted */
	{
		u32 h = 2166136261u;
		for (int k = 0; c.count == 169 && k < 4; k++) {
			static int const at[4] = { 0, 1, 167, 168 };
			for (char const *t = c.line[at[k]].text; *t; t++) {
				h = (h ^ (u8)*t) * 16777619u;
			}
			h = (h ^ '\n') * 16777619u;
		}
		printf("  the four lines' hash %08x\n", h);
		CHECK(c.count == 169 && h == CREDITS_HASH && c.line[167].x == 40 && c.line[168].x == 70, "the whole table (%d lines, hash %08x)", c.count, h);
	}
	int sorted = 1;
	for (int i = 1; i < c.count; i++) {
		if (c.line[i].y < c.line[i - 1].y) {
			sorted = 0;
		}
	}
	CHECK(sorted, "the lines run down the page in order");
	CHECK(bust_credits_line_y(&c, 0) == c.line[0].y + 0x100, "a line starts below the screen's top edge by 0x100");
	for (int i = 0; i < BUST_CREDITS_END_TICKS + 2; i++) {
		bust_credits_tick(&c, false);
	}
	CHECK(c.scrolled && !c.done, "the scroll's end flag rises after 0x186c ticks; only Start or the song ends the credits");
	bust_credits c2 = c;
	c2.done = false; c2.ticks = 10;
	bust_credits_tick(&c2, true);
	CHECK(c2.done, "Start ends it early");
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
