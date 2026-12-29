/* test_save_mark.c — the mark of a save being read or written (app/save_mark.h): when it shows (during a use, and half a
 * second after its end; uses under way at once), its pulse (between the two shades, without a jump), its place at every
 * shape of frame (the layout's notice.save: inside the visible frame, 4 units from its right, clear of SHOW FPS's line
 * and of the battle HUD's score and attack boxes in every edition), its record (app/ui_record.h) and its pixels (inside
 * its box, nothing outside); and that the save slots' reads and writes show it (app/slots.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <time.h>
#include <unistd.h>

#include "../src/app/save_mark.h"
#include "../src/app/slots.h"
#include "../src/app/ui_record.h"
#include "../src/app/view.h"
#include "../src/game/region.h"
#include "../src/platform/sdl.h"
#include "../src/script/layout.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { FAR = 100000, FPS_CHARS = 7, CELL_W = 6, CELL_H = 8 };

static bool meet(int const *const a, int const *const b)
{
	return (a[0] > b[0] ? a[0] : b[0]) < (a[2] < b[2] ? a[2] : b[2]) && (a[1] > b[1] ? a[1] : b[1]) < (a[3] < b[3] ? a[3] : b[3]);
}

/* The mark's place on a window of w x h pixels, in the edition set. */
static void place(int const w, int const h, char const *const edition)
{
	bust_renderer *const r = bust_gfx_create(w, h);
	bust_view vw;
	bust_view_for(w, h, &vw);
	bust_gfx_set_view(r, vw.view_w, vw.view_h);
	bust_gfx_set_view_y0(r, -vw.y_shift);
	bust_lay_frame const f = bust_lay_frame_of(r);
	int b[4];
	bust_save_mark_box(r, b);
	CHECK(b[2] - b[0] == BUST_SAVE_MARK_W && b[3] - b[1] == BUST_SAVE_MARK_H, "%dx%d %s: the mark's size", w, h, edition);
	CHECK(b[2] == f.w - 4 && b[0] >= 0 && b[1] >= f.top && b[3] <= f.bottom, "%dx%d %s: inside the frame, 4 from its right (%d..%d of %d, %d..%d of %d..%d)",
		w, h, edition, b[0], b[2], f.w, b[1], b[3], f.top, f.bottom);
	/* SHOW FPS's line: seven characters ending at its right end */
	int const fx = bust_lay_x("notice.fps", 0, &f), fy = bust_lay_y("notice.fps", 1, &f);
	int const fps[4] = { fx - FPS_CHARS * CELL_W, fy, fx, fy + CELL_H };
	CHECK(!meet(b, fps), "%dx%d %s: clear of SHOW FPS's line", w, h, edition);
	/* the opponent's score and the two players' attack boxes, one to eight a side (hud.c: the second player's grow
	 * leftward past two) */
	int const sx = bust_lay_x("hud.score_p2", 0, &f), sy = bust_lay_y("hud.score_p2", 1, &f);
	int const score[4] = { sx - 10 * CELL_W, sy, sx, sy + CELL_H };
	CHECK(!meet(b, score), "%dx%d %s: clear of the opponent's score", w, h, edition);
	s16 const *const st = bust_layv("hud.stock");
	for (int p = 0; p < 2; p++) {
		for (int count = 1; count <= 8; count++) {
			int const first = bust_gfx_origin_x(r) + p * st[1] + st[0] - (p * st[1] + st[0] > st[5] && count > 2 ? (count - 2) * st[3] : 0);
			int const box[4] = { first, st[2], first + count * st[3], st[2] + st[4] };
			CHECK(!meet(b, box), "%dx%d %s: clear of player %d's %d attack boxes (%d..%d, %d..%d)", w, h, edition, p, count, box[0], box[2], box[1], box[3]);
		}
	}

	/* its record and its pixels: drawn inside the box alone */
	static bust_ui_node nodes[8];
	int count = 0;
	bust_ui_record(nodes, 8, &count);
	bust_gfx_begin(r, 0x00000000u);
	bool const drew = bust_save_mark_draw(r, NULL, bust_platform_ticks());
	bust_gfx_end(r);
	bust_ui_record(NULL, 0, NULL);
	CHECK(drew && count == 1 && nodes[0].kind == BUST_UI_ICON && !strcmp(nodes[0].role, "notice.save") && nodes[0].x0 == b[0] && nodes[0].y0 == b[1]
		&& nodes[0].x1 == b[2] && nodes[0].y1 == b[3], "%dx%d %s: the mark is recorded as it is drawn (%d nodes)", w, h, edition, count);
	u32 const *const px = bust_gfx_pixels(r);
	/* the box in pixels, a pixel's margin for the edges' rounding */
	int const x0 = b[0] * w / f.w - 1, x1 = (b[2] * w + f.w - 1) / f.w + 1;
	int const y0 = (b[1] - f.top) * h / (f.bottom - f.top) - 1, y1 = ((b[3] - f.top) * h + (f.bottom - f.top) - 1) / (f.bottom - f.top) + 1;
	int inside = 0, outside = 0;
	for (int y = 0; px && y < h; y++) {
		for (int x = 0; x < w; x++) {
			if (!(px[(size_t)y * (size_t)w + (size_t)x] & 0x00ffffffu)) {
				continue;
			}
			if (x >= x0 && x < x1 && y >= y0 && y < y1) {
				inside++;
			} else {
				outside++;
			}
		}
	}
	CHECK(px && inside > 0 && outside == 0, "%dx%d %s: the mark's pixels are in its box (%d in, %d out; %d..%d, %d..%d)", w, h, edition, inside, outside, x0, x1, y0, y1);
	bust_gfx_destroy(r);
}

int main(void)
{
	/* when it shows */
	u32 const start = bust_platform_ticks();
	CHECK(!bust_save_mark_shown(start) && !bust_save_mark_shown(start + FAR), "nothing shown before a save is used");
	bust_save_mark_begin();
	CHECK(bust_save_mark_shown(bust_platform_ticks()) && bust_save_mark_shown(bust_platform_ticks() + FAR), "shown for as long as a use lasts");
	bust_save_mark_begin();
	bust_save_mark_end();
	CHECK(bust_save_mark_shown(bust_platform_ticks() + FAR), "two uses at once: shown until the second ends");
	bust_save_mark_end();
	u32 const ended = bust_platform_ticks();
	CHECK(bust_save_mark_shown(ended) && bust_save_mark_shown(ended + BUST_SAVE_MARK_MS - 100), "shown after a use's end");
	CHECK(!bust_save_mark_shown(ended + BUST_SAVE_MARK_MS) && !bust_save_mark_shown(ended + FAR), "gone %d ms after it", BUST_SAVE_MARK_MS);

	/* the pulse */
	int low = 0x100, high = 0, jump = 0;
	for (u32 t = 0; t < 3 * BUST_SAVE_MARK_PULSE_MS; t++) {
		int const s = bust_save_mark_shade(t), next = bust_save_mark_shade(t + 1), d = next > s ? next - s : s - next;
		low = s < low ? s : low;
		high = s > high ? s : high;
		jump = d > jump ? d : jump;
	}
	CHECK(low == BUST_SAVE_MARK_DIM && high == 0x80 && jump <= 1, "the pulse goes from %#x to 0x80 and back without a jump (%#x..%#x, %d)", BUST_SAVE_MARK_DIM, low, high, jump);

	/* the place: 4:3, 5:4, 16:9, a PSP's screen, a phone's, a narrow window; each edition's HUD */
	static int const size[][2] = { { 640, 480 }, { 1280, 1024 }, { 1280, 720 }, { 480, 272 }, { 2400, 1080 }, { 320, 240 }, { 400, 480 } };
	static struct { int region; char const *name; } const edition[] = { { BUST_REGION_PAL, "PAL" }, { BUST_REGION_NTSC_U, "NTSC-U" }, { BUST_REGION_JA, "JA" } };
	bust_save_mark_begin();
	for (size_t e = 0; e < sizeof edition / sizeof edition[0]; e++) {
		bust_region_set(edition[e].region);
		for (size_t i = 0; i < sizeof size / sizeof size[0]; i++) {
			place(size[i][0], size[i][1], edition[e].name);
		}
	}
	bust_save_mark_end();
	bust_region_set(BUST_REGION_PAL);

	/* the slots: a load and a save each show it */
	char dir[] = "/tmp/bust_save_mark_XXXXXX";
	CHECK(mkdtemp(dir) != NULL, "a scratch folder");
	bust_slots *const s = bust_slots_create();
	u32 const before = bust_platform_ticks() + FAR;   /* past the uses above */
	CHECK(!bust_save_mark_shown(before), "nothing shown before the slots are used");
	CHECK(bust_slots_load(s, dir) && bust_save_mark_shown(bust_platform_ticks()), "a load of the saves shows the mark");
	struct timespec const nap = { 0, (BUST_SAVE_MARK_MS + 50) * 1000000L };
	nanosleep(&nap, NULL);
	CHECK(!bust_save_mark_shown(bust_platform_ticks()), "and it goes after its time");
	char cmd[128], copy[64];
	snprintf(copy, sizeof copy, "%s/copy", dir);
	snprintf(cmd, sizeof cmd, "mkdir -p %s", copy);
	CHECK(system(cmd) == 0, "a second folder");
	CHECK(bust_slots_save(s, copy) && bust_slots_flush(s) && bust_save_mark_shown(bust_platform_ticks()), "a write of the saves shows the mark");
	bust_slots_destroy(s);
	snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
	CHECK(system(cmd) == 0, "the scratch folder removed");

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
