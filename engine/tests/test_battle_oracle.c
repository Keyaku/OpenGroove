/* test_battle_oracle.c — the battle context against the frozen battle RAM.
 *
 * The RAM is a FRIE-against-FRIE battle (stage id 2) captured at the start of a round: the per-player
 * state array at 0x800687b0 (stride 0x14), the score words, the move-set
 * indices, the pad window and the history cursor. The engine's structs are
 * loaded from those bytes at the original's offsets, and the values the
 * engine derives (the match window, the level) must equal the RAM's.
 */
#include "../src/game/chart.h"
#include "../src/game/scoring.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static void load_player(bust_test_ram const *const r, bust_player_state *const ps, int p)
{
	u32 const a = BUST_PLAYER_STATE_BASE + BUST_PLAYER_STATE_STRIDE * (u32)p;
	ps->last_move = bust_test_ram_u16(r, a + 0x00);
	ps->combo = (s16)bust_test_ram_u16(r, a + 0x04);
	ps->flags = bust_test_ram_u16(r, a + 0x06);
	ps->chain_state = bust_test_ram_u16(r, a + 0x08);
	ps->countdown = (s16)bust_test_ram_u16(r, a + 0x0a);
	ps->timing_err = bust_test_ram_u16(r, a + 0x0c);
	ps->energy = (s16)bust_test_ram_u16(r, a + 0x0e);
	ps->level = (s16)bust_test_ram_u16(r, a + 0x10);
	ps->attack_param = (s16)bust_test_ram_u16(r, a + 0x12);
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
	bust_test_ram ram;
	bust_exe exe;
	blob eb;
	if (!bust_test_ram_load(&ram) || !bust_test_exe_load(&exe, &eb, argc > 1 ? argv[1] : NULL)) {
		printf("no battle RAM or no SCES_013.13; the oracle test is skipped\nOK\n");
		return 0;
	}
	bust_data d;
	CHECK(bust_data_load(&d, &exe), "tables load");
	/* The RAM is the FRIE stage: stage id 2. */
	bust_beat_clock clk;
	bust_beat_start_stage(&clk, 2);
	bust_battle_ctx c;
	bust_ctx_init(&c, &d, &clk);

	for (int p = 0; p < 2; p++) {
		load_player(&ram, &c.ps[p], p);
		c.score[p] = (s32)bust_test_ram_u32(&ram, 0x80068798 + 4u * (u32)p);
		c.gauge[p] = (s32)bust_test_ram_u32(&ram, 0x80068790 + 4u * (u32)p);
		c.moveset[p] = (s32)bust_test_ram_u32(&ram, 0x80068770 + 4u * (u32)p);
	}
	printf("  RAM player 0: combo %d flags %#x countdown %d energy %d level %d\n", c.ps[0].combo,
		c.ps[0].flags, c.ps[0].countdown, c.ps[0].energy, c.ps[0].level);
	/* Both players are the same dancer and start with the same state. */
	CHECK(memcmp(&c.ps[0], &c.ps[1], sizeof(c.ps[0])) == 0, "both players start in the same state");
	CHECK(c.moveset[0] == 2 && c.moveset[1] == 2, "both are move set 2");
	CHECK(c.ps[0].countdown == 4 && c.ps[0].energy == 2, "+0xa = 4, +0xe = 2 at the offsets of the layout");

	/* The values the engine derives equal the RAM's. */
	CHECK(c.pad_scan_frames == bust_test_ram_u8(&ram, 0x800687a1), "pad_scan_frames %d", c.pad_scan_frames);
	CHECK(c.pad_match_param == (s32)bust_test_ram_u32(&ram, 0x800687a4),
		"pad_match_param %d vs RAM %d", c.pad_match_param, (s32)bust_test_ram_u32(&ram, 0x800687a4));
	bust_player_state const before = c.ps[0];
	bust_refresh_level(&c, 0);
	CHECK(c.ps[0].level == before.level, "the level refresh from the gauge %d gives %d (RAM %d)", c.gauge[0], c.ps[0].level, before.level);
	/* The stream countdown after the header: packed + 1 (Timing.md). */
	bust_chart_header h;
	bust_chart_header_get(2, &h);
	CHECK((s32)(h.packed & 0xff) + 1 == (s16)bust_test_ram_u16(&ram, 0x80068740), "the beat countdown is packed + 1");
	/* The history cursor is inside the ring. */
	CHECK((s32)bust_test_ram_u32(&ram, 0x800691a0) < BUST_PAD_RING_LEN, "ring cursor");

	bust_data_free(&d);
	blob_free(&eb);
	blob_free(&ram.b);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
