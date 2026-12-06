/* test_ham_stack.c — HAM's tier-2 stack (scripts/stages/piece_stack.lua with HAM's parameters; ST_HAM 0x801e3128): the
 * shake, the squash that carries the pieces above, the swing, the pieces coming back one by one, the reset and the next
 * direction. */
#include "stage_script_util.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "HAM", "stages.piece_stack")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	printf("test: HAM's stack\n");
	/* the disc's nodes 11..17 */
	DO("T.M.build(T.self, { { -3984, 1, -3000 }, { -3984, 240, -3000 }, { -3984, 490, -3000 }, { -3984, 743, -3000 },"
		"{ -3984, 1083, -3000 }, { -3984, 1435, -3000 }, { -3984, 1774, -3000 } }) return 0");
	CHECK(DO("local s = T.self return s.state == 0 and s.cur == 2 and s.scale[3][2] == 0x600 and s.t[7][2] == 1774"), "the reset");
	/* count += 2 a frame, k = 8 - count / 32 reaches 0 at count 256: 128 frames */
	s64 const frames = DO("local s, f = T.self, 0 S_moved = 0 while s.state == 0 and f < 1000 do T.M.step(s, 2) f = f + 1 "
		"if s.t[7][1] ~= -3984 then S_moved = S_moved + 1 end end S_frames = f return f");
	CHECK(frames == 128, "the shake lasts 128 frames (%lld)", (long long)frames);
	CHECK(DO("return S_moved > 50 and T.self.t[7][1] == -3984"), "the top piece shook and came back");
	CHECK(DO("local s, sq = T.self, 0 while s.state == 1 and S_frames < 2000 do T.M.step(s, 2) S_frames = S_frames + 1 "
		"if s.scale[2][2] < 0x600 and s.t[7][2] < 1774 then sq = sq + 1 end end return sq") > 5, "the squash lowers the pieces above");
	CHECK(DO("local s, sw = T.self, 0 while s.state == 2 and S_frames < 3000 do T.M.step(s, 2) S_frames = S_frames + 1 "
		"if s.t[7][2] > 1774 then sw = sw + 1 end end return sw > 0 and s.phase == 0x400"), "the swing lifts the pieces, ending at the peak");
	CHECK(DO("local s = T.self local d0 = s.dir while s.state == 3 and S_frames < 5000 do T.M.step(s, 2) S_frames = S_frames + 1 end "
		"return s.state == 0 and s.dir == (d0 + 1) % 3 and s.cur == 2"), "after the seventh piece: the reset and the next direction");
	CHECK(DO("local s = T.self return s.t[7][1] == -3984 and s.t[7][2] == 1774 and s.ez[7] == 0"), "every piece at rest");
	printf("  one cycle: %lld frames\n", (long long)DO("return S_frames"));
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
