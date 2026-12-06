/* test_gas_panel.c — GAS's panel (scripts/stages/beat_panel.lua with GAS's parameters, read from the overlay) against the
 * overlay's 0x801e2340 and f_801e1880: by the beats passed modulo 16, picture 0 for 0..6, 1 for 8..14, and at 7 and 15 the
 * picture steps on each frame (wrapping from 5 to 2); TIM 2's 10 x 52 halfword block of the picture onto TIM 0 at (0x35,
 * 0x74) and its CLUT row over TIM 0's row 3, only when the picture changes. */
#include "stage_script_util.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)
#define DO(src) stage_script_do(src, -999999)

int main(int const argc, char **const argv)
{
	if (!stage_script_load(argc > 1 ? argv[1] : NULL, "GAS", "stages.beat_panel")) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	DO("LOG = {} bust.vram.move_image = function(d, sx, sy, w, h, dx, dy, s) LOG[#LOG + 1] = 'b' .. s .. ':' .. sx .. ',' .. sy .. '>' .. d .. ':' .. dx .. ',' .. dy .. ':' .. w .. 'x' .. h end\n"
		"bust.vram.clut_copy = function(s, r, d, dr) LOG[#LOG + 1] = 'c' .. s .. ':' .. r .. '>' .. d .. ':' .. dr end\n"
		"function PIC(k) local p = T.self.params local q = p.pictures[k + 1] return 'b2:' .. q[1] .. ',' .. q[2] .. '>0:53,116:10x52', 'c2:' .. p.rows[k + 1] .. '>0:3' end\n"
		"function FRAME(beat) T.M.frame(T.self, { beat = beat }, 2) return T.self.shown end\n"
		"T.M.init(T.self, {}) return 0");
	printf("test: the parameters the overlay holds\n");
	CHECK(DO("local p = T.self.params return p.src_tim == 2 and p.dst_tim == 0 and #p.pictures == 5 and #p.pictures[1] == 2 and #p.rows == 5 and p.dst_row == 3"),
		"TIM 2 onto TIM 0, five pictures of (x, y) and five rows, row 3");
	printf("test: the pictures by the beat\n");
	CHECK(DO("return FRAME(0)") == 0 && DO("return #LOG") == 2, "beat 0: picture 0, one block and one CLUT row");
	CHECK(DO("local b, c = PIC(0) return LOG[1] == b and LOG[2] == c"), "picture 0: its block and row");
	CHECK(DO("LOG = {} FRAME(3) FRAME(6) return #LOG") == 0, "no copy while the picture stays");
	CHECK(DO("return FRAME(7)") == 1, "the first frame at 7 counts up from 0 to 1");
	CHECK(DO("local s = {} for i = 1, 6 do s[i] = FRAME(7) end return s[1] * 100000 + s[2] * 10000 + s[3] * 1000 + s[4] * 100 + s[5] * 10 + s[6]") == 234234,
		"then 2, 3, 4 and round again");
	CHECK(DO("return FRAME(8)") == 1 && DO("return FRAME(14)") == 1, "8..14: picture 1");
	CHECK(DO("return FRAME(15)") == 2, "15 counts up from 1");
	CHECK(DO("return FRAME(16)") == 0, "the next 16 starts over");
	CHECK(DO("LOG = {} FRAME(40) local b, c = PIC(1) return LOG[1] == b and LOG[2] == c"), "picture 1 at 40 (8 of 16)");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
