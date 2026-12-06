/* test_volume_bar.c — the volume's bar (app/volume_bar.h) over a full-screen picture as a movie's frame draws it: shown after
 * a change, over the picture, and gone once its time is up. */
#include <stdio.h>
#include <string.h>

#include "../src/app/frontend_draw.h"
#include "../src/app/volume_bar.h"
#include "../src/platform/sdl.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* The near-white pixels of the top 30 lines over a mid-grey picture. */
static int white_at_top(bust_renderer *const r, u32 const tex)
{
	bust_gfx_begin(r, 0);
	bust_fe_draw_picture(r, tex, 256, 256);
	bust_volume_bar_draw(r, 0, 0);
	bust_gfx_end(r);
	u32 const *const px = bust_gfx_pixels(r);
	int const w = bust_gfx_pixel_width(r);
	int n = 0;
	for (int i = 0; i < 30 * w; i++) {
		n += (px[i] & 0xffu) > 0xd0u && (px[i] >> 8 & 0xffu) > 0xd0u;
	}
	return n;
}

int main(void)
{
	printf("test: the volume's bar over a picture\n");
	bust_renderer *const r = bust_gfx_create(512, 256);
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = t.h = 256;
	t.direct = true;
	t.rgba = bust_alloc(256 * 256 * 4);
	memset(t.rgba, 0x60, 256 * 256 * 4);
	u32 const tex = bust_gfx_upload_texture(r, &t);
	CHECK(white_at_top(r, tex) == 0, "no bar before a change");
	CHECK((bust_gfx_pixels(r)[10 * bust_gfx_pixel_width(r) + 256] & 0xffu) > 0x40u, "the picture is under the bar's place");
	(void)bust_platform_micros();   /* the clock starts at its first use, and 0 is "not shown" */
	bust_platform_delay(5);
	bust_volume_bar_show(7, 15);
	bust_platform_delay(250);   /* its slide in */
	int const half = white_at_top(r, tex);
	CHECK(half > 100, "the bar shows over the picture (%d)", half);
	bust_volume_bar_show(15, 15);
	int const full = white_at_top(r, tex);
	CHECK(full > half + 50, "a change while it shows: in place, the new level (%d, %d)", half, full);
	bust_platform_delay(1600);
	CHECK(white_at_top(r, tex) == 0, "gone after its time");
	bust_gfx_destroy(r);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
