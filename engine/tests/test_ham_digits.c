/* test_ham_digits.c — HAM's counter display (scripts/stages/counter_digits.lua with HAM's parameters): fixed patterns for
 * the first 64 ticks of each 256-tick cycle (the counter is a byte), random digits for the other 192, copies only on change. */
#include <string.h>

#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

/* One frame at `tick`: the copies it made. */
static int frame(u32 const tick)
{
	char src[160];
	snprintf(src, sizeof src, "T.M.frame(T.self, { tick = %u }, 2) return #T.self.copies", tick);
	return (int)stage_script_do(src, -1);
}

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "HAM", "stages.counter_digits")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	stage_script_do("T.M.init(T.self, {}) return 0", 0);
	int n = frame(0);
	CHECK(n <= 8, "at most eight copies");
	int const again = frame(2);
	CHECK(again == 0, "a fixed pattern does not copy again (%d)", again);
	int total = 0;
	for (u32 t = 128; t < 128 + 100; t += 2) {
		total += frame(t);
	}
	CHECK(total > 100, "random digits copy cells (%d)", total);
	/* The counter is a byte: tick 256 starts a new cycle with a fixed pattern again (rows from the pattern table). */
	frame(255);
	frame(256);
	for (int r = 1; r <= 2; r++) {
		char src[300];
		snprintf(src, sizeof src, "local w = T.self.want[%d] for _, p in ipairs(T.self.params.patterns) do "
			"if p[1] == w[1] and p[2] == w[2] and p[3] == w[3] and p[4] == w[4] then return true end end return false", r);
		CHECK(stage_script_do(src, 0), "tick 256 shows a fixed pattern on row %d", r);
	}
	CHECK(frame(258) == 0, "the second cycle's fixed pattern does not copy again");
	frame(64);
	CHECK(!stage_script_do("return T.self.fixed_done", 1), "tick 64 is random");
	frame(320);
	CHECK(!stage_script_do("return T.self.fixed_done", 1), "tick 320 (= 64 mod 256) is random");
	frame(512);
	CHECK(stage_script_do("return T.self.fixed_done", 0), "tick 512 (= 0 mod 256) is a fixed pattern");
	n = frame(400);
	for (int i = 1; i <= n; i++) {
		char src[200];
		snprintf(src, sizeof src, "local c = T.self.copies[%d] return c[1] >= 0x1a and c[1] <= 0x1a + 18 and c[2] == 0x10 and c[4] == 3 "
			"and c[5] == 2 and c[6] == 10", i);
		CHECK(stage_script_do(src, 0), "copy %d geometry", i);
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
