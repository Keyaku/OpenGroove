/* test_chart_oracle.c — validates the chart against the battle RAM.
 *
 * The battle RAM is a frozen live battle (stage id 2, FRIE). It holds the game's
 * own state: the ladder row and cursor, and the opponent (stage) id. The
 * engine's chart must reproduce that triple from the same inputs.
 *
 * The RAM is a validation oracle, so the test skips itself when the dump is
 * not present.
 */
#include <stdio.h>
#include <string.h>

#include "../src/game/beat.h"
#include "../src/game/chart.h"
#include "../src/game/ladder.h"
#include "../src/script/content.h"
#include "../src/util/bust_a_groove.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The RAM dump's base address. */
#define RAM_BASE 0x80000000

static u8 *ram;
static u32 ram_len;

static u32 ram_w(u32 const addr)
{
	if (!ram || addr < RAM_BASE || addr + 4 > RAM_BASE + ram_len) {
		return 0;
	}
	return rd32(ram + (addr - RAM_BASE));
}

static u16 ram_h(u32 const addr)
{
	if (!ram || addr + 2 > RAM_BASE + ram_len) {
		return 0;
	}
	return rd16(ram + (addr - RAM_BASE));
}

static u8 ram_b(u32 const addr)
{
	if (!ram || addr >= RAM_BASE + ram_len) {
		return 0;
	}
	return ram[addr - RAM_BASE];
}

int main(int const argc, char **const argv)
{
	{
		/* the charts and the stages are content scripts (CONTENT.md) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	/* The dump lives in the parent repo's proprietary/re, which the
	 * disc-tree argument cannot reach. */
	char full[1200];
	char const *const ram_path = bust_test_ram_path(full, sizeof(full));
	FILE *const f = ram_path ? fopen(ram_path, "rb") : NULL;
	if (!f) {
		printf("no battle RAM; the oracle test is skipped\n");
		printf("OK\n");
		return 0;
	}
	fseek(f, 0, SEEK_END);
	long const sz = ftell(f);
	rewind(f);
	ram = bust_alloc((size_t)sz);
	ram_len = (u32)fread(ram, 1, (size_t)sz, f);
	fclose(f);
	printf("the battle RAM: %u bytes\n", ram_len);

	/* The game's globals. */
	u32 const cursor = ram_w(0x8006877c);
	u8 const level = ram_b(0x80068750);
	u16 const move = ram_h(0x80068752);
	u8 const step = ram_b(0x80068763);
	u16 const countdown = ram_h(0x80068740);
	u32 const m = ram_w(0x8006873e);
	u32 const n = ram_w(0x800687da);
	u32 const start = ram_w(0x80068756);
	printf("  the stream cursor  = %08x\n", cursor);
	printf("  the ladder row      = %u\n", level);
	printf("  the step cursor   = %u\n", step);
	printf("  the staged move   = %u\n", move);
	printf("  the countdown     = %u\n", countdown);
	printf("  M=%u N=%u start=%u\n", m, n, start);

	/* The beat table (0x800684b0) from its own first and last onsets: every entry, the six past the last onset and the 0
	 * after them. */
	{
		bust_beat_clock c;
		bust_beat_start(&c, n);
		c.start_tick = ram_h(0x800684b0);
		c.total_ticks = (u32)ram_h(0x800684b0 + 2 * n) - c.start_tick;
		int off = 0, first = -1;
		for (u32 i = 0; i <= n + BUST_BEAT_TABLE_TAIL + 1; i++) {
			if (bust_beat_time(&c, i) != ram_h(0x800684b0 + 2 * i)) {
				off++;
				if (first < 0) {
					first = (int)i;
				}
			}
		}
		CHECK(n > 0 && off == 0, "the beat table: %d of %u entries differ from the RAM's (the first at %d)", off, n + BUST_BEAT_TABLE_TAIL + 2, first);
	}

	/* The stage the RAM is playing: the beat count (N) is the header's
	 * N unchanged, so the stage is the one with that beat count. (The
	 * RAM's M and start tick are scaled, so they do not match.) */
	int stage = -1;
	for (int s = 0; s < BUST_CHART_STAGE_COUNT; s++) {
		bust_chart_header h;
		if (!bust_chart_header_get(s, &h)) {
			continue;
		}
		if (h.beats == n) {
			stage = s; break;
		}
	}
	CHECK(stage >= 0, "the RAM's beat count matches a stage");
	if (stage >= 0) {
		bust_chart_header h;
		bust_chart_header_get(stage, &h);
		printf("  the stage is %d (N=%u, %d bars, %.1f BPM)\n", stage, h.beats,
			h.beats / 4, bust_chart_bpm(stage));
	}

	/* The row and cursor index the opponent ladder, not a move schedule: the
	 * entry is the next opponent's id, which is the stage id (0x80068752). */
	{
		bust_exe exe;
		blob eb;
		if (bust_test_exe_load(&exe, &eb, argc > 1 ? argv[1] : NULL)) {
			bust_data d;
			if (bust_data_load(&d, &exe)) {
				int const opp = level < BUST_LADDER_ROWS && step < BUST_LADDER_COLS ? d.ladder[level][step] : -1;
				printf("  the ladder at (%u, %u) = opponent %d\n", level, step, opp);
				CHECK(opp == move, "the ladder gives the RAM's stage id (%d vs %u)", opp, move);
				bust_data_free(&d);
			}
			blob_free(&eb);
		} else {
			printf("  no SCES_013.13; the ladder check is skipped\n");
		}
	}

	/* The countdown must be the last consumed code's low byte plus one.
	 *
	 * The consumer reads the halfword at cursor+2 and then advances the
	 * cursor by two, so the cursor points at the **last consumed** code.
	 * The countdown is that code's low byte plus one, and the turn
	 * switches when the next code is consumed. */
	if (stage >= 0 && cursor) {
		/* which code is the cursor on? */
		int idx = -1;
		int const len = bust_chart_stream_length(stage);
		/* the codes are the stream's, in order; find the one whose
		 * countdown matches the live countdown */
		for (int i = 0; i < len; i++) {
			int const cd = bust_chart_stream_countdown(stage, i);
			if (cd < 0) {
				continue;
			}
			if (cd + 1 == countdown) {
				idx = i; break;
			}
		}
		CHECK(idx >= 0, "the countdown %u matches a stream code's low byte + 1",
			countdown);
		if (idx >= 0) {
			printf("  the countdown %u is the code %d's low byte %d + 1\n",
				countdown, idx, bust_chart_stream_countdown(stage, idx));
			/* The stream's level is the turn (the gate's bits 2-3); the
			 * row (0x80068750) is the ladder's, drawn by rand() mod 4.
			 * The two are separate variables. */
			int const stream_level = bust_chart_stream_level(stage, idx);
			printf("  the stream's level at that code is %d "
				"(the ladder row is %u - a separate variable)\n",
				stream_level, level);
		}
	}

	/* The stream's turns are 0 (free), 1 or 2. */
	for (int s = 0; s < BUST_STAGE_COUNT; s++) {
		int const len = bust_chart_stream_length(s);
		CHECK(len > 0, "stage %d has a stream", s);
		for (int i = 0; i < len; i++) {
			int const lv = bust_chart_stream_level(s, i);
			CHECK(lv >= 0 && lv <= 2, "stage %d code %d's turn %d is 0..2",
				s, i, lv);
		}
	}

	bust_free(ram);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
