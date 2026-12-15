/* test_touch_overlay.c — the touch buttons: their layout, the d-pad's sectors, AUTO's showing and hiding, the presses. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/touch_overlay.h"
#include "../src/game/matcher.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The centre of the layout's button holding `bits` (PAUSE: BUST_TOUCH_PAUSE). */
static bool centre(int const ctx, bool const can_pause, u32 const bits, int *x, int *y)
{
	bust_touch_button b[BUST_TOUCH_BUTTONS_MAX];
	int const n = bust_touch_overlay_layout(ctx, can_pause, 456, 256, b);
	for (int i = 0; i < n; i++) {
		if (b[i].bits == bits) {
			*x = b[i].x + b[i].w / 2; *y = b[i].y + b[i].h / 2; return true;
		}
	}
	return false;
}

int main(void)
{
	bust_touch_button b[BUST_TOUCH_BUTTONS_MAX];
	int x = 0, y = 0;

	/* The menus: none of the overlay's own (the bottom bar is their CONFIRM / BACK). */
	CHECK(bust_touch_overlay_layout(BUST_TOUCH_CTX_MENU, false, 456, 256, b) == 0, "no menu buttons: the bar's");
	/* A battle: the d-pad, four face buttons, PAUSE only where a pause opens. */
	CHECK(bust_touch_overlay_layout(BUST_TOUCH_CTX_BATTLE, true, 456, 256, b) == 6, "battle with PAUSE");
	CHECK(bust_touch_overlay_layout(BUST_TOUCH_CTX_BATTLE, false, 456, 256, b) == 5, "battle without PAUSE");
	CHECK(bust_touch_overlay_layout(BUST_TOUCH_CTX_NONE, false, 456, 256, b) == 0, "none elsewhere");

	/* A pick (Practice's level select): the battle's d-pad, LEFT and RIGHT only, the confirm face and PAUSE, in the battle's
	 * places; the confirm face follows the swap. */
	{
		bust_touch_button bt[BUST_TOUCH_BUTTONS_MAX];
		int const nbt = bust_touch_overlay_layout(BUST_TOUCH_CTX_BATTLE, true, 456, 256, bt);
		bust_touch_overlay_set_confirm(BUST_PAD_CROSS);
		int const np = bust_touch_overlay_layout(BUST_TOUCH_CTX_PICK, true, 456, 256, b);
		CHECK(np == 3 && b[0].bits == BUST_TOUCH_DPAD && b[1].bits == BUST_PAD_CROSS && b[2].bits == BUST_TOUCH_PAUSE, "pick: d-pad, Cross, PAUSE (%d)", np);
		CHECK(bust_touch_overlay_layout(BUST_TOUCH_CTX_PICK, false, 456, 256, b) == 2, "pick without PAUSE");
		bust_touch_overlay_layout(BUST_TOUCH_CTX_PICK, true, 456, 256, b);
		for (int i = 0; i < np; i++) {
			bool same = false;
			for (int j = 0; j < nbt; j++) {
				same |= bt[j].bits == b[i].bits && bt[j].x == b[i].x && bt[j].y == b[i].y && bt[j].w == b[i].w && bt[j].h == b[i].h;
			}
			CHECK(same, "pick: button %d in its battle place", i);
		}
		bust_touch_button const *const pd = &b[0];
		CHECK(pd->arms == (BUST_PAD_LEFT | BUST_PAD_RIGHT), "pick: the d-pad's arms LEFT and RIGHT");
		int const px = pd->x + pd->w / 2, py = pd->y + pd->h / 2;
		CHECK(bust_touch_button_bits(pd, px - 30, py) == BUST_PAD_LEFT && bust_touch_button_bits(pd, px + 30, py) == BUST_PAD_RIGHT, "pick: left and right");
		CHECK(bust_touch_button_bits(pd, px - 5, py - 30) == BUST_PAD_LEFT && bust_touch_button_bits(pd, px + 5, py + 30) == BUST_PAD_RIGHT, "pick: up and down arms press the half's side");
		CHECK(bust_touch_button_bits(pd, px, py) == 0, "pick: the centre presses nothing");
		bust_touch_overlay_set_confirm(BUST_PAD_CIRCLE);
		CHECK(bust_touch_overlay_layout(BUST_TOUCH_CTX_PICK, true, 456, 256, b) == 3 && b[1].bits == BUST_PAD_CIRCLE, "pick: Circle with the swap");
		bust_touch_overlay_set_confirm(BUST_PAD_CROSS);
	}

	/* The d-pad's eight sectors and its dead centre. */
	bust_touch_overlay_layout(BUST_TOUCH_CTX_BATTLE, false, 456, 256, b);
	bust_touch_button const *const d = &b[0];
	int const cx = d->x + d->w / 2, cy = d->y + d->h / 2;
	CHECK(bust_touch_button_bits(d, cx, cy) == 0, "the centre presses nothing");
	CHECK(bust_touch_button_bits(d, cx + 30, cy) == BUST_PAD_RIGHT, "right");
	CHECK(bust_touch_button_bits(d, cx, cy - 30) == BUST_PAD_UP, "up");
	CHECK(bust_touch_button_bits(d, cx - 25, cy + 25) == (BUST_PAD_LEFT | BUST_PAD_DOWN), "down-left");
	CHECK(bust_touch_button_bits(d, cx + 200, cy) == 0, "off the pad");

	/* AUTO: shown with a touch screen; the touch that shows hidden buttons presses none; another device hides them. */
	bust_touch_overlay ov;
	bust_touch_overlay_init(&ov, true);
	centre(BUST_TOUCH_CTX_BATTLE, true, BUST_PAD_TRIANGLE, &x, &y);
	bust_touch_finger f = { 1, x, y, true };
	bust_touch_overlay_update(&ov, BUST_TOUCH_AUTO, &f, 1, true, false, BUST_TOUCH_CTX_BATTLE, true, 456, 256);
	CHECK(bust_touch_overlay_pressed(&ov) == BUST_PAD_TRIANGLE && bust_touch_overlay_held(&ov) == BUST_PAD_TRIANGLE, "a tap on Triangle");
	f.began = false;
	bust_touch_overlay_update(&ov, BUST_TOUCH_AUTO, &f, 1, false, false, BUST_TOUCH_CTX_BATTLE, true, 456, 256);
	CHECK(bust_touch_overlay_pressed(&ov) == 0 && bust_touch_overlay_held(&ov) == BUST_PAD_TRIANGLE, "held, not pressed again");
	bust_touch_overlay_update(&ov, BUST_TOUCH_AUTO, NULL, 0, false, true, BUST_TOUCH_CTX_BATTLE, true, 456, 256);
	CHECK(!bust_touch_overlay_visible(&ov, BUST_TOUCH_AUTO) && bust_touch_overlay_held(&ov) == 0, "a pad's input hides them");
	CHECK(bust_touch_overlay_visible(&ov, BUST_TOUCH_SHOW), "SHOW shows them anyway");
	f.began = true;
	bust_touch_overlay_update(&ov, BUST_TOUCH_AUTO, &f, 1, true, false, BUST_TOUCH_CTX_BATTLE, true, 456, 256);
	CHECK(bust_touch_overlay_visible(&ov, BUST_TOUCH_AUTO) && bust_touch_overlay_held(&ov) == 0, "the touch shows them and presses nothing");
	f.began = false;
	bust_touch_overlay_update(&ov, BUST_TOUCH_AUTO, &f, 1, false, false, BUST_TOUCH_CTX_BATTLE, true, 456, 256);
	CHECK(bust_touch_overlay_held(&ov) == 0, "that finger stays ignored while down");
	bust_touch_overlay_update(&ov, BUST_TOUCH_AUTO, NULL, 0, false, false, BUST_TOUCH_CTX_BATTLE, true, 456, 256);

	/* Two fingers: a direction and a face button together; PAUSE presses its own flag. */
	bust_touch_finger two[2] = { { 2, cx + 30, cy, true }, { 3, 0, 0, true } };
	centre(BUST_TOUCH_CTX_BATTLE, true, BUST_PAD_CROSS, &two[1].x, &two[1].y);
	bust_touch_overlay_update(&ov, BUST_TOUCH_AUTO, two, 2, true, false, BUST_TOUCH_CTX_BATTLE, true, 456, 256);
	CHECK(bust_touch_overlay_held(&ov) == (BUST_PAD_RIGHT | BUST_PAD_CROSS), "right and cross at once (%x)", bust_touch_overlay_held(&ov));
	centre(BUST_TOUCH_CTX_BATTLE, true, BUST_TOUCH_PAUSE, &x, &y);
	bust_touch_finger const p = { 4, x, y, true };
	bust_touch_overlay_update(&ov, BUST_TOUCH_AUTO, &p, 1, true, false, BUST_TOUCH_CTX_BATTLE, true, 456, 256);
	CHECK(bust_touch_overlay_pause(&ov) && bust_touch_overlay_held(&ov) == 0, "PAUSE");
	CHECK(bust_touch_overlay_covers(&ov, BUST_TOUCH_AUTO, x, y) && !bust_touch_overlay_covers(&ov, BUST_TOUCH_HIDE, x, y), "PAUSE covers its point unless hidden");
	bust_touch_overlay_update(&ov, BUST_TOUCH_HIDE, &p, 1, true, false, BUST_TOUCH_CTX_BATTLE, true, 456, 256);
	CHECK(!bust_touch_overlay_pause(&ov), "HIDE presses nothing");

	{
		/* A stretched picture (xs 1.34: the 16:9 drawing space on a 4:3 screen): the buttons are drawn wider in drawing units,
		 * and a finger on a drawn button presses it (the hit test once used the unstretched layout) */
		bust_touch_overlay so;
		bust_touch_overlay_init(&so, true);
		bust_touch_overlay_set_shape(&so, 1024, 768, 456, 256);
		CHECK(so.xs > 1.3f && so.xs < 1.4f, "the shape's xs (%f)", (double)so.xs);
		bust_touch_overlay_update(&so, BUST_TOUCH_AUTO, NULL, 0, false, false, BUST_TOUCH_CTX_BATTLE, true, 456, 256);
		bust_touch_button sb[BUST_TOUCH_BUTTONS_MAX];
		int const sn = bust_touch_overlay_layout_xs(BUST_TOUCH_CTX_BATTLE, true, 456, 256, so.xs, sb);
		static u32 const faces[4] = { BUST_PAD_TRIANGLE, BUST_PAD_SQUARE, BUST_PAD_CIRCLE, BUST_PAD_CROSS };
		for (int i = 0; i < sn; i++) {
			if (sb[i].bits == BUST_TOUCH_DPAD || sb[i].bits == BUST_TOUCH_PAUSE) {
				continue;
			}
			bust_touch_finger finger = { 10 + i, sb[i].x + sb[i].w / 2, sb[i].y + sb[i].h / 2, false };
			bust_touch_overlay_update(&so, BUST_TOUCH_AUTO, &finger, 1, false, false, BUST_TOUCH_CTX_BATTLE, true, 456, 256);
			CHECK(bust_touch_overlay_held(&so) == sb[i].bits, "the drawn face %x pressed at its centre (%x)", sb[i].bits,
				bust_touch_overlay_held(&so));
			CHECK(bust_touch_overlay_covers(&so, BUST_TOUCH_AUTO, finger.x, finger.y), "and covered there");
		}
		(void)faces;
		/* the d-pad: a square on the screen, its sectors by the screen's angle: a point up and right at 45 degrees on the
		 * screen is (+d * xs, -d) in drawing units */
		bust_touch_button const *const sd = &sb[0];
		CHECK(sd->bits == BUST_TOUCH_DPAD && sd->w > sd->h, "the d-pad is wider in drawing units (%d x %d)", sd->w, sd->h);
		int const dcx = sd->x + sd->w / 2, dcy = sd->y + sd->h / 2, dd = sd->h * 2 / 5;
		CHECK(bust_touch_button_bits(sd, dcx + (int)((f32)dd * so.xs), dcy - dd) == (BUST_PAD_UP | BUST_PAD_RIGHT), "a screen diagonal is the diagonal");
		CHECK(bust_touch_button_bits(sd, dcx + sd->w * 2 / 5, dcy) == BUST_PAD_RIGHT, "right at the drawn edge");
		CHECK(bust_touch_button_bits(sd, dcx, dcy + sd->h * 2 / 5) == BUST_PAD_DOWN, "down at the drawn edge");
	}


	{   /* The debug buttons (DEBUG BUTTONS): a row at the top left inside the safe area, none overlapping another or PAUSE, each
		 * found by a point on it and nothing found beside them; landscape and upright, with and without a notch's inset. */
		static int const sp[][6] = { { 456, 256, 0, 0, 0, 0 }, { 555, 256, 30, 0, 30, 12 }, { 256, 555, 0, 30, 0, 20 } };
		for (size_t k = 0; k < sizeof sp / sizeof sp[0]; k++) {
			int const W = sp[k][0], H = sp[k][1];
			bust_touch_overlay_set_insets(sp[k][2], sp[k][3], sp[k][4], sp[k][5]);
			bust_touch_overlay_set_blocks(NULL);
			int q[BUST_TOUCH_DEBUG_BUTTONS][4];
			bust_touch_debug_rects(W, H, q);
			bust_touch_button pb[BUST_TOUCH_BUTTONS_MAX];
			int const npb = bust_touch_overlay_layout(BUST_TOUCH_CTX_BATTLE, true, W, H, pb);
			for (int i = 0; i < BUST_TOUCH_DEBUG_BUTTONS; i++) {
				CHECK(q[i][0] >= sp[k][2] && q[i][1] >= sp[k][3] && q[i][0] + q[i][2] <= W / 2 && q[i][1] + q[i][3] <= H / 4,
					"%dx%d: debug button %d in the top left inside the insets (%d,%d %dx%d)", W, H, i, q[i][0], q[i][1], q[i][2], q[i][3]);
				CHECK(bust_touch_debug_hit(W, H, q[i][0] + q[i][2] / 2, q[i][1] + q[i][3] / 2) == i, "%dx%d: debug button %d hit", W, H, i);
				for (int j = i + 1; j < BUST_TOUCH_DEBUG_BUTTONS; j++) {
					CHECK(q[i][0] + q[i][2] <= q[j][0], "%dx%d: debug buttons %d and %d apart", W, H, i, j);
				}
				for (int j = 0; j < npb; j++) {
					if (pb[j].bits == BUST_TOUCH_PAUSE) {
						CHECK(q[i][0] + q[i][2] <= pb[j].x || q[i][1] + q[i][3] <= pb[j].y, "%dx%d: debug button %d clear of PAUSE", W, H, i);
					}
				}
			}
			CHECK(bust_touch_debug_hit(W, H, W / 2, H / 2) < 0 && bust_touch_debug_hit(W, H, q[2][0] + q[2][2] + 4, q[2][1]) < 0,
				"%dx%d: nothing beside the debug buttons", W, H);
			/* a button's answer: under the row, inside the insets and the screen, under no button of the game */
			int ln[4];
			bust_touch_debug_line_rect("upscale method ADAPTIVE", ln);
			CHECK(ln[0] >= sp[k][2] && ln[1] >= q[0][1] + q[0][3] && ln[0] + ln[2] <= W - sp[k][4] && ln[1] + ln[3] <= H / 4,
				"%dx%d: the debug line under the row, on the screen (%d,%d %dx%d)", W, H, ln[0], ln[1], ln[2], ln[3]);
			for (int j = 0; j < npb; j++) {
				CHECK(ln[0] + ln[2] <= pb[j].x || pb[j].x + pb[j].w <= ln[0] || ln[1] + ln[3] <= pb[j].y || pb[j].y + pb[j].h <= ln[1],
					"%dx%d: the debug line clear of the game's button %d", W, H, j);
			}
			/* a desktop's: CONSOLE and FREEZE left out, A/B in their place */
			int d[BUST_TOUCH_DEBUG_BUTTONS][4];
			bust_touch_debug_show(1u << BUST_TOUCH_DEBUG_AB | 1u << BUST_TOUCH_DEBUG_METHOD);
			bust_touch_debug_rects(W, H, d);
			CHECK(d[BUST_TOUCH_DEBUG_CONSOLE][2] == 0 && d[BUST_TOUCH_DEBUG_FREEZE][2] == 0, "%dx%d: CONSOLE or FREEZE still has a width", W, H);
			CHECK(d[BUST_TOUCH_DEBUG_AB][0] == q[0][0] && d[BUST_TOUCH_DEBUG_METHOD][0] > d[BUST_TOUCH_DEBUG_AB][0], "%dx%d: A/B and METHOD not at the row's start", W, H);
			CHECK(bust_touch_debug_hit(W, H, d[2][0] + d[2][2] / 2, d[2][1] + d[2][3] / 2) == BUST_TOUCH_DEBUG_AB, "%dx%d: A/B hit at the row's start", W, H);
			bust_touch_debug_show(~0u);
		}
		bust_touch_overlay_set_insets(0, 0, 0, 0);
	}

	{   /* The placed blocks: the default squares match the corner layout; a placed block moves and sizes its buttons, kept
		 * between the smallest side and the short side and inside the space. */
		bust_touch_button drawn[BUST_TOUCH_BUTTONS_MAX], c[BUST_TOUCH_BUTTONS_MAX];
		int const W = 456, H = 256;
		bust_touch_overlay_set_insets(0, 0, 0, 0);
		bust_touch_overlay_set_blocks(NULL);
		bust_touch_overlay_set_area(0);
		int const nd = bust_touch_overlay_layout(BUST_TOUCH_CTX_BATTLE, true, W, H, drawn);
		int dx, dy, ds, fx, fy, fs;
		bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_DPAD, W, H, &dx, &dy, &ds);
		bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_FACE, W, H, &fx, &fy, &fs);
		CHECK(nd == 6 && drawn[0].x == dx && drawn[0].y == dy && drawn[0].w == ds, "the d-pad's default square is the corner layout's (%d,%d %d)", dx, dy, ds);
		int x0 = W, y0 = H, x1 = 0, y1 = 0;
		for (int i = 1; i <= 4; i++) {
			if (drawn[i].x < x0) {
				x0 = drawn[i].x;
			}
			if (drawn[i].y < y0) {
				y0 = drawn[i].y;
			}
			if (drawn[i].x + drawn[i].w > x1) {
				x1 = drawn[i].x + drawn[i].w;
			}
			if (drawn[i].y + drawn[i].h > y1) {
				y1 = drawn[i].y + drawn[i].h;
			}
		}
		CHECK(x0 == fx && y0 == fy && x1 - x0 == fs && y1 - y0 == fs, "the faces' default square holds the diamond (%d,%d %d against %d,%d %dx%d)", fx, fy, fs, x0, y0, x1 - x0, y1 - y0);
		/* the same squares given as placed blocks: the same buttons */
		bust_touch_block const same[BUST_TOUCH_ITEMS] = { { ((f32)dx + (f32)ds * 0.5f) / (f32)W, ((f32)dy + (f32)ds * 0.5f) / (f32)H, (f32)ds / (f32)H },
			{ ((f32)fx + (f32)fs * 0.5f) / (f32)W, ((f32)fy + (f32)fs * 0.5f) / (f32)H, (f32)fs / (f32)H } };
		bust_touch_overlay_set_blocks(same);
		int const nc = bust_touch_overlay_layout(BUST_TOUCH_CTX_BATTLE, true, W, H, c);
		bool eq = nc == nd;
		for (int i = 0; i < nd; i++) {
			if (!eq) {
				break;
			}
			eq = drawn[i].x == c[i].x && drawn[i].y == c[i].y && drawn[i].w == c[i].w && drawn[i].h == c[i].h && drawn[i].bits == c[i].bits;
		}
		CHECK(eq, "blocks placed where the defaults are give the default's buttons");
		/* moved to the middle and doubled; too small and too large are held to the limits; a centre off the space is brought in */
		bust_touch_block const moved[BUST_TOUCH_ITEMS] = { { 0.5f, 0.5f, 0.01f }, { 2.0f, -1.0f, 5.0f } };
		bust_touch_overlay_set_blocks(moved);
		bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_DPAD, W, H, &dx, &dy, &ds);
		CHECK(ds == 48 && dx == W / 2 - 24 && dy == H / 2 - 24, "a block too small is the smallest, at its centre (%d,%d %d)", dx, dy, ds);
		bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_FACE, W, H, &fx, &fy, &fs);
		CHECK(fs == W / 2 && fx == W - W / 2 && fy == 0, "a block too large on a wide screen is half its width, inside the space (%d,%d %d)", fx, fy, fs);
		CHECK(bust_touch_block_max(256, 455) == 256 && bust_touch_block_max(600, 256) == 256, "upright, or wider than twice its height: the short side");
		bust_touch_overlay_layout(BUST_TOUCH_CTX_BATTLE, true, W, H, c);
		CHECK(c[0].w == 48 && c[1].w > drawn[1].w * 2, "the buttons take their block's size (d-pad %d, a face %d from %d)", c[0].w, c[1].w, drawn[1].w);

		/* The editor: a finger on a block drags it, two fingers size it, RESET puts both back, DONE ends. */
		bust_touch_overlay_set_blocks(NULL);
		bust_touch_edit e;
		bust_touch_edit_open(&e, NULL);
		bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_DPAD, W, H, &dx, &dy, &ds);
		bust_touch_finger fingers[2] = { { 7, dx + ds / 2 + 3, dy + ds / 2 - 2, true }, { 8, 0, 0, false } };
		bust_touch_edit_update(&e, fingers, 1, W, H);
		CHECK(e.sel == BUST_TOUCH_BLOCK_DPAD, "a finger down on the d-pad picks it (%d)", e.sel);
		fingers[0].began = false; fingers[0].x += 100; fingers[0].y -= 60;
		bust_touch_edit_update(&e, fingers, 1, W, H);
		bust_touch_overlay_set_blocks(e.b);
		int mx, my, ms;
		bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_DPAD, W, H, &mx, &my, &ms);
		CHECK(mx == dx + 100 && my == dy - 60 && ms == ds, "the drag moves it by the finger's move, its size kept (%d,%d %d from %d,%d %d)", mx, my, ms, dx, dy, ds);
		bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_FACE, W, H, &fx, &fy, &fs);
		int fx0, fy0, fs0;
		bust_touch_overlay_set_blocks(NULL);
		bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_FACE, W, H, &fx0, &fy0, &fs0);
		CHECK(fx == fx0 && fy == fy0 && fs == fs0, "the other block stays");
		/* a second finger: the picked block's side follows the fingers' distance */
		fingers[1] = (bust_touch_finger){ 8, fingers[0].x + 50, fingers[0].y, true };
		bust_touch_edit_update(&e, fingers, 2, W, H);
		fingers[1].began = false; fingers[1].x = fingers[0].x + 75;
		for (int k = 0; k < 30; k++) {
			bust_touch_edit_update(&e, fingers, 2, W, H);   /* the size eases towards the fingers */
		}
		bust_touch_overlay_set_blocks(e.b);
		int px, py, ps;
		bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_DPAD, W, H, &px, &py, &ps);
		CHECK(ps == ms * 3 / 2 && px + ps / 2 == mx + ms / 2, "a pinch half again as wide makes it half again as large, about its centre (%d from %d)", ps, ms);
		fingers[1].x = fingers[0].x + 5000;
		for (int k = 0; k < 30; k++) {
			bust_touch_edit_update(&e, fingers, 2, W, H);
		}
		bust_touch_overlay_set_blocks(e.b);
		bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_DPAD, W, H, &px, &py, &ps);
		CHECK(ps == W / 2 && py >= 0 && py + ps <= H, "it grows no larger than half the wide screen's width, inside it (%d)", ps);
		fingers[1].x = fingers[0].x + 1;
		for (int k = 0; k < 30; k++) {
			bust_touch_edit_update(&e, fingers, 2, W, H);
		}
		bust_touch_overlay_set_blocks(e.b);
		bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_DPAD, W, H, &px, &py, &ps);
		CHECK(ps == 48, "and no smaller than the smallest (%d)", ps);
		bust_touch_edit_update(&e, fingers, 0, W, H);
		{   /* snapping: a drag that brings the d-pad's centre within BUST_TOUCH_SNAP of the faces' row is held on it, and a
			 * drag that goes on past lets go; with SNAP off nothing is held */
			bust_touch_edit sn;
			bust_touch_edit_open(&sn, NULL);
			int ax, ay, as, bx, by, bs;
			bust_touch_overlay_set_blocks(NULL);
			bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_DPAD, W, H, &ax, &ay, &as);
			bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_FACE, W, H, &bx, &by, &bs);
			int const acy = ay + as / 2, bcy = by + bs / 2;
			bust_touch_finger g[1] = { { 21, ax + as / 2, acy, true } };
			bust_touch_edit_update(&sn, g, 1, W, H);
			g[0].began = false; g[0].y = acy - 40;   /* far from the faces' centre row */
			bust_touch_edit_update(&sn, g, 1, W, H);
			CHECK(sn.snap_y < 0, "far from any line: not held");
			g[0].y = bcy + (acy - (ay + as / 2)) + 3;   /* the d-pad's centre 3 from the faces' centre row */
			bust_touch_edit_update(&sn, g, 1, W, H);
			bust_touch_overlay_set_blocks(sn.b);
			int nx, ny, ns;
			bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_DPAD, W, H, &nx, &ny, &ns);
			/* the two default blocks are nearly the same size, so their centre rows and their top lines are 1 apart: the nearest line
			 * holds it, the d-pad's centre or its top on it */
			CHECK(sn.snap_y >= 0 && (abs(ny + ns / 2 - sn.snap_y) <= 1 || ny == sn.snap_y || ny + ns == sn.snap_y) && abs(sn.snap_y - bcy) <= 45,
				"3 units off the faces' centre row: held on the nearest of its lines (the d-pad %d..%d, the line %d)", ny, ny + ns, sn.snap_y);
			g[0].y = bcy + 12;
			bust_touch_edit_update(&sn, g, 1, W, H);
			CHECK(sn.snap_y < 0, "12 past it: let go");
			bust_touch_edit_update(&sn, g, 0, W, H);
			int qq[BUST_TOUCH_EDIT_BUTTONS][4];
			bust_touch_edit_buttons(W, H, qq);
			g[0] = (bust_touch_finger){ 22, qq[BUST_TOUCH_EDIT_SNAP][0] + 2, qq[BUST_TOUCH_EDIT_SNAP][1] + 2, true };
			bust_touch_edit_update(&sn, g, 1, W, H);
			CHECK(sn.snap, "a button acts on its finger's lift, not its press");
			bust_touch_edit_update(&sn, g, 0, W, H);
			CHECK(!sn.snap, "SNAP turns snapping off");
			/* a finger that slides off a button lets it be */
			g[0] = (bust_touch_finger){ 24, qq[BUST_TOUCH_EDIT_SNAP][0] + 2, qq[BUST_TOUCH_EDIT_SNAP][1] + 2, true };
			bust_touch_edit_update(&sn, g, 1, W, H);
			g[0].began = false; g[0].y += 60;
			bust_touch_edit_update(&sn, g, 1, W, H);
			bust_touch_edit_update(&sn, g, 0, W, H);
			CHECK(!sn.snap, "a finger slid off SNAP before lifting: nothing");
			bust_touch_edit_update(&sn, g, 0, W, H);
			bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_DPAD, W, H, &ax, &ay, &as);
			g[0] = (bust_touch_finger){ 23, ax + as / 2, ay + as / 2, true };
			bust_touch_edit_update(&sn, g, 1, W, H);
			g[0].began = false; g[0].y = bcy + 2;
			bust_touch_edit_update(&sn, g, 1, W, H);
			CHECK(sn.snap_y < 0, "with SNAP off nothing is held");
			bust_touch_overlay_set_blocks(NULL);
		}
		int qb[BUST_TOUCH_EDIT_BUTTONS][4];
		bust_touch_edit_buttons(W, H, qb);
		int const *const done = qb[BUST_TOUCH_EDIT_DONE], *const reset = qb[BUST_TOUCH_EDIT_RESET];
		{   /* the four buttons apart from each other and inside the space, in a wide space and an upright one */
			for (int u = 0; u < 2; u++) {
				int qs[BUST_TOUCH_EDIT_BUTTONS][4];
				int const sw = u ? 256 : W, shh = u ? 455 : H;
				bust_touch_edit_buttons(sw, shh, qs);
				bool apart = true;
				for (int a2 = 0; a2 < BUST_TOUCH_EDIT_BUTTONS; a2++) {
					apart &= qs[a2][0] >= 0 && qs[a2][0] + qs[a2][2] <= sw;
					for (int b2 = a2 + 1; b2 < BUST_TOUCH_EDIT_BUTTONS; b2++) {
						apart &= qs[a2][0] + qs[a2][2] <= qs[b2][0] || qs[b2][0] + qs[b2][2] <= qs[a2][0] || qs[a2][1] + qs[a2][3] <= qs[b2][1] || qs[b2][1] + qs[b2][3] <= qs[a2][1];
					}
				}
				CHECK(apart, "the editor's buttons apart and inside (%s)", u ? "upright" : "wide");
			}
		}
		bust_touch_block const before[2] = { e.b[0], e.b[1] };
		fingers[0] = (bust_touch_finger){ 9, reset[0] + 2, reset[1] + 2, true };
		bust_touch_edit_update(&e, fingers, 1, W, H);
		bust_touch_edit_update(&e, fingers, 0, W, H);
		CHECK(e.b[0].size == 0.0f && e.b[1].size == 0.0f && !e.done, "RESET puts both blocks back");
		int const *const undo = qb[BUST_TOUCH_EDIT_UNDO];
		fingers[0] = (bust_touch_finger){ 11, undo[0] + 2, undo[1] + 2, true };
		bust_touch_edit_update(&e, fingers, 1, W, H);
		bust_touch_edit_update(&e, fingers, 0, W, H);
		CHECK(e.b[0].size == e.saved[0].size && e.b[0].cx == e.saved[0].cx && e.b[1].cx == e.saved[1].cx, "UNDO: the layout the editor opened with");
		(void)before;
		fingers[0] = (bust_touch_finger){ 10, done[0] + 2, done[1] + 2, true };
		bust_touch_edit_update(&e, fingers, 1, W, H);
		CHECK(!e.done, "DONE pressed: not yet");
		bust_touch_edit_update(&e, fingers, 0, W, H);
		CHECK(e.done, "DONE lifted on it: ends the editing");

		{   /* START is placed too: a drag moves it, and with SNAP on it is kept off the pads (it never resizes) */
			bust_touch_overlay_set_blocks(NULL);
			bust_touch_edit st;
			bust_touch_edit_open(&st, NULL);
			int sx0, sy0, sw0, sh0, dx0, dy0, ds0;
			bust_touch_overlay_item_rect(BUST_TOUCH_BLOCK_START, W, H, &sx0, &sy0, &sw0, &sh0);
			bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_DPAD, W, H, &dx0, &dy0, &ds0);
			bust_touch_finger g[1] = { { 31, sx0 + sw0 / 2, sy0 + sh0 / 2, true } };
			bust_touch_edit_update(&st, g, 1, W, H);
			CHECK(st.sel == BUST_TOUCH_BLOCK_START, "a finger on START picks it (%d)", st.sel);
			g[0].began = false; g[0].x = 200; g[0].y = 120;   /* to open space */
			bust_touch_edit_update(&st, g, 1, W, H);
			bust_touch_overlay_set_blocks(st.b);
			int sx, sy, sw, sh;
			bust_touch_overlay_item_rect(BUST_TOUCH_BLOCK_START, W, H, &sx, &sy, &sw, &sh);
			CHECK(abs(sx + sw / 2 - 200) <= 1 && abs(sy + sh / 2 - 120) <= 1 && sw == sw0 && sh == sh0, "dragged to (200, 120), its size kept (%d,%d %dx%d)", sx, sy, sw, sh);
			g[0].x = dx0 + ds0 / 2; g[0].y = dy0 + ds0 / 2;   /* onto the d-pad */
			bust_touch_edit_update(&st, g, 1, W, H);
			bust_touch_overlay_set_blocks(st.b);
			bust_touch_overlay_item_rect(BUST_TOUCH_BLOCK_START, W, H, &sx, &sy, &sw, &sh);
			bool const clear = sx + sw <= dx0 || dx0 + ds0 <= sx || sy + sh <= dy0 || dy0 + ds0 <= sy;
			CHECK(clear, "dropped on the d-pad, START is put beside it (%d,%d against %d,%d %d)", sx, sy, dx0, dy0, ds0);
			bust_touch_overlay_layout(BUST_TOUCH_CTX_BATTLE, true, W, H, b);
			CHECK(b[5].x == sx && b[5].y == sy, "the battle's PAUSE is where START was put");
			bust_touch_overlay_set_blocks(NULL);
		}
		{   /* the editor's buttons at the top: an item dragged onto them is put beside them, with SNAP on or off */
			bust_touch_overlay_set_blocks(NULL);
			bust_touch_edit eb;
			bust_touch_edit_open(&eb, NULL);
			eb.snap = false;
			int qb2[BUST_TOUCH_EDIT_BUTTONS][4];
			bust_touch_edit_buttons(W, H, qb2);
			CHECK(qb2[BUST_TOUCH_EDIT_RESET][1] < 30 && qb2[BUST_TOUCH_EDIT_DONE][1] < 60, "the buttons at the top (%d, %d)", qb2[BUST_TOUCH_EDIT_RESET][1], qb2[BUST_TOUCH_EDIT_DONE][1]);
			int sx0, sy0, sw0, sh0;
			bust_touch_overlay_item_rect(BUST_TOUCH_BLOCK_START, W, H, &sx0, &sy0, &sw0, &sh0);
			bust_touch_finger g[1] = { { 41, sx0 + sw0 / 2, sy0 + sh0 / 2, true } };
			bust_touch_edit_update(&eb, g, 1, W, H);
			g[0].began = false; g[0].x = qb2[BUST_TOUCH_EDIT_UNDO][0] + 5; g[0].y = qb2[BUST_TOUCH_EDIT_UNDO][1] + 5;
			bust_touch_edit_update(&eb, g, 1, W, H);
			bust_touch_overlay_set_blocks(eb.b);
			int sx, sy, sw, sh;
			bust_touch_overlay_item_rect(BUST_TOUCH_BLOCK_START, W, H, &sx, &sy, &sw, &sh);
			bool clear = true;
			for (int k = 0; k < BUST_TOUCH_EDIT_BUTTONS; k++) {
				clear &= sx + sw <= qb2[k][0] || qb2[k][0] + qb2[k][2] <= sx || sy + sh <= qb2[k][1] || qb2[k][1] + qb2[k][3] <= sy;
			}
			CHECK(clear, "START dropped on the buttons is put beside them (%d,%d)", sx, sy);
			bust_touch_overlay_set_blocks(NULL);
		}
		{   /* the controller has SELECT (HELP on a menu), at the top left of its area */
			bust_touch_overlay_set_controller(true, 1.0f);
			bust_touch_overlay_set_area(192);
			bust_touch_overlay_set_on_menu(true);
			bust_touch_button cb[BUST_TOUCH_BUTTONS_MAX];
			int const nc2 = bust_touch_overlay_layout(BUST_TOUCH_CTX_BATTLE, true, 256, 455, cb);
			int si = -1;
			for (int i = 0; i < nc2; i++) {
				if (cb[i].bits == BUST_PAD_SELECT) {
					si = i;
				}
			}
			CHECK(si >= 0 && cb[si].y >= 192 && cb[si].x < 128 && !strcmp(cb[si].label, "HELP"), "the controller's SELECT reads HELP on a menu, top left of the area");
			bust_touch_overlay_set_on_menu(false);
			bust_touch_overlay_set_controller(false, 1.0f);
			bust_touch_overlay_layout(BUST_TOUCH_CTX_BATTLE, true, 256, 455, cb);
			bust_touch_overlay_set_area(0);
		}
		/* A controller's area (an upright phone): the blocks at the middle of its height, PAUSE at its top. */
		bust_touch_overlay_set_blocks(NULL);
		bust_touch_overlay_set_area(192);
		int const np = bust_touch_overlay_layout(BUST_TOUCH_CTX_BATTLE, true, 256, 455, c);
		CHECK(np == 6 && c[0].y + c[0].h / 2 == (192 + 455) / 2 && c[5].y >= 192, "under the picture: the d-pad at the area's middle (%d), PAUSE inside it (%d)", c[0].y + c[0].h / 2, c[5].y);
		bust_touch_overlay_set_area(0);
	}

	if (failures) {
		return 1;
	}
	printf("OK\n");
	return 0;
}
