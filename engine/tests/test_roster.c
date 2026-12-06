/* test_roster.c — the dancer ids and the disc files they select.
 *
 * Oracles: the EXE's own file-name tables (the loader indexes them with the
 * selector byte: 0x80059510 / 0x80059548 for the PLAYER1E and PLAYER3E
 * trees, 0x80059970 / 0x800599a8 for PLAYER2 and PLAYER4, 0x80059a50 for the
 * stages) and the frozen battle RAM's loader arguments (selector bytes at
 * 0x80097a84 / 0x80097a85, the stage id at 0x80097a78).
 */
#include "../src/game/chart.h"
#include "../src/game/roster.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The NUL-terminated string at a vaddr, with the disc's '\' turned into '/'. */
static void exe_name(bust_exe const *const e, u32 const table, u32 const index, char *const out, size_t const n)
{
	u32 p = bust_exe_u32(e, table + index * 4);
	size_t i = 0;
	while (i + 1 < n && bust_exe_has(e, p + (u32)i, 1)) {
		char const c = (char)bust_exe_u8(e, p + (u32)i);
		if (!c) {
			break;
		}
		out[i++] = c == '\\' ? '/' : c;
	}
	out[i] = 0;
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
	/* The order itself needs no disc. */
	CHECK(bust_roster_id("HEAT") == 0 && bust_roster_id("FRIE") == 2 && bust_roster_id("ROBO") == 11
		&& bust_roster_id("PET") == 12 && bust_roster_id("SHOP") == 13 && bust_roster_id("ZZZZ") < 0,
		"the ids");
	CHECK(bust_roster_selector(2, 0) == 0x02 && bust_roster_selector(2, 1) == 0x12, "the selector byte");
	for (int i = 0; i < BUST_STAGE_COUNT; i++) {
		CHECK(!strcmp(bust_stage_codes[i], bust_roster_codes[i]) && bust_chart_stage_of(bust_roster_codes[i]) == i,
			"stage %d is the dancer of the same id", i);
	}

	bust_exe exe;
	blob eb;
	if (!bust_test_exe_load(&exe, &eb, argc > 1 ? argv[1] : NULL)) {
		printf("no SCES_013.13; the EXE comparison is skipped\n%s\n", failures ? "FAILURES" : "OK");
		return failures ? 1 : 0;
	}

	/* The four character tables, the English language block (index 0). */
	static u32 const base[2][2] = {
		{ 0x80059970u, 0x800599a8u },   /* PLAYER2 / PLAYER4: side 0 (A), side 1 (B) */
		{ 0x80059510u, 0x80059548u }    /* PLAYER1E / PLAYER3E */
	};
	int checked = 0;
	for (int texture = 0; texture < 2; texture++) {
		for (int side = 0; side < 2; side++) {
			for (int costume = 0; costume < 2; costume++) {
				for (int id = 0; id < BUST_ROSTER_DISC; id++) {
					char want[128], got[128];
					exe_name(&exe, base[texture][side], (u32)(costume * 28 + id), want, sizeof(want));
					CHECK(bust_roster_path(got, sizeof(got), id, side, costume, texture != 0), "path %d", id);
					CHECK(!strcmp(want, got), "tex %d side %d costume %d id %d: EXE '%s', engine '%s'",
						texture, side, costume, id, want, got);
					checked++;
				}
			}
		}
	}
	printf("  %d file names agree with the EXE's tables\n", checked);

	/* The stage table is indexed by the stage id. */
	for (int id = 0; id < 12; id++) {
		char want[128], mine[128];
		exe_name(&exe, 0x80059a50u, (u32)id, want, sizeof(want));
		snprintf(mine, sizeof(mine), "STAGEE/ST_%.7s.DFS", bust_roster_codes[id]);
		CHECK(!strcmp(want, mine), "stage %d: EXE '%s', engine '%s'", id, want, mine);
	}

	/* The disc has every file the paths name. */
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	int missing = 0, present = 0;
	for (int side = 0; side < 2; side++) {
		for (int costume = 0; costume < 2; costume++) {
			for (int id = 0; id < BUST_ROSTER_DISC; id++) {
				for (int t = 0; t < 2; t++) {
					char path[128];
					size_t sz;
					bust_roster_path(path, sizeof(path), id, side, costume, t);
					if (bust_assets_file(a, path, &sz)) {
						present++;
					} else {
						missing++;
					}
				}
			}
		}
	}
	if (present) {
		CHECK(missing == 0, "%d of %d dancer files are missing from the disc tree", missing, missing + present);
	}
	bust_assets_close(a);

	/* The frozen RAM: a mirror match, FRIE against FRIE, the opponent in costume B. */
	bust_test_ram ram;
	if (!bust_test_ram_load(&ram)) {
		printf("no battle RAM; the RAM comparison is skipped\n");
	} else {
		for (int p = 0; p < 2; p++) {
			int const moveset = (int)bust_test_ram_u32(&ram, 0x80068770u + (u32)p * 4);
			int const alt = bust_test_ram_u8(&ram, 0x80068754u + (u32)p);
			int const sel = bust_test_ram_u8(&ram, 0x80097a84u + (u32)p);
			CHECK(sel == bust_roster_selector(moveset, alt), "player %d: RAM selector 0x%02x, engine 0x%02x", p, sel,
				bust_roster_selector(moveset, alt));
		}
		int const stage = bust_test_ram_u8(&ram, 0x80097a78u);
		CHECK(stage == (int)bust_test_ram_u16(&ram, 0x80068752u), "the loader's stage id is the opponent's id");
		printf("  RAM: %s vs %s (selectors 0x%02x 0x%02x), stage %s\n",
			bust_roster_codes[bust_test_ram_u32(&ram, 0x80068770u) & 15],
			bust_roster_codes[bust_test_ram_u32(&ram, 0x80068774u) & 15],
			bust_test_ram_u8(&ram, 0x80097a84u), bust_test_ram_u8(&ram, 0x80097a85u),
			bust_roster_codes[stage % BUST_ROSTER_DISC]);
		blob_free(&ram.b);
	}
	blob_free(&eb);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
