/* test_icons.c — the application icons (app/icons.h): the engine's icon without assets, the save's icon from the executable
 * (16 x 16, its clear pixels clear, scaled by whole pixels), the logo's icons opaque on black. */
#include <stdio.h>
#include <string.h>

#include "../src/app/icons.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static int count_alpha(bust_icon_image const *const im, int const min_a, int const max_a)
{
	int n = 0;
	for (int i = 0; i < im->w * im->h; i++) {
		n += im->rgba[4 * i + 3] >= min_a && im->rgba[4 * i + 3] <= max_a;
	}
	return n;
}

static int count_lit(bust_icon_image const *const im)
{
	int n = 0;
	for (int i = 0; i < im->w * im->h; i++) {
		n += im->rgba[4 * i] + im->rgba[4 * i + 1] + im->rgba[4 * i + 2] > 0;
	}
	return n;
}

int main(int const argc, char **const argv)
{
	bust_icon_image im;
	/* the engine's icon (packaging/linux/io.github.Keyaku.OpenGroove.svg): the rounded plate clear at its corners, the square
	 * one opaque; the play triangle, the label and the record's colours at their places */
	for (int clear = 0; clear < 2; clear++) {
		CHECK(bust_icon_render(NULL, 128, 1.0f, false, clear != 0, &im), "the engine's icon renders");
		CHECK(im.rgba[3] == (clear ? 0 : 255) && (clear || count_alpha(&im, 255, 255) == 128 * 128), "the corner is %s", clear ? "clear" : "opaque");
		u8 const *const tri = im.rgba + 4 * (64 * 128 + 62), *const label = im.rgba + 4 * (64 * 128 + 53), *const rec = im.rgba + 4 * (64 * 128 + 94), *const plate = im.rgba + 4 * (64 * 128 + 10);
		CHECK(tri[0] == 0xff && tri[1] == 0xd3 && tri[2] == 0x4d, "the triangle (%02x%02x%02x)", tri[0], tri[1], tri[2]);
		CHECK(label[0] == 0x0f && label[1] == 0x05 && label[2] == 0x24, "the label (%02x%02x%02x)", label[0], label[1], label[2]);
		CHECK(rec[0] == 0xff && rec[1] > 0x3d && rec[1] < 0x9a, "the record (%02x%02x%02x)", rec[0], rec[1], rec[2]);
		CHECK(plate[3] == 255 && plate[2] > plate[0] && plate[0] > plate[1], "the plate (%02x%02x%02x)", plate[0], plate[1], plate[2]);
		bust_icon_free(&im);
	}
	CHECK(bust_icon_window(NULL, 64, &im), "the window icon renders without game data");
	CHECK(im.w == 64 && im.h == 64 && im.rgba[3] == 0 && im.rgba[4 * (32 * 64 + 31)] == 0xff, "it is the engine's");
	bust_icon_free(&im);

	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a) {
		printf("no disc; the disc's icons skipped\n%s\n", failures ? "FAILURES" : "OK"); return failures ? 1 : 0;
	}
	bust_icon_image save;
	CHECK(bust_icon_save_image(a, &save), "the save's icon is in the executable");
	if (save.rgba) {
		int const opaque = count_alpha(&save, 255, 255), clear = count_alpha(&save, 0, 0);
		printf("  save icon: %d x %d, %d opaque, %d clear\n", save.w, save.h, opaque, clear);
		CHECK(save.w == 16 && save.h == 16 && opaque + clear == 256 && opaque > 64 && clear > 32, "the save icon's pixels");
		CHECK(bust_icon_render(&save, 32, 1.0f, true, true, &im), "the small icon renders");
		int same = 0;
		for (int y = 0; y < 32; y++) {
			for (int x = 0; x < 32; x++) {
				same += !memcmp(im.rgba + 4 * (y * 32 + x), save.rgba + 4 * ((y / 2) * 16 + x / 2), 4);
			}
		}
		CHECK(same == 32 * 32, "the 32 px small icon is the save's icon at 2x (%d of 1024 pixels)", same);
		bust_icon_free(&im);
		CHECK(bust_icon_window(a, 64, &im), "the window icon renders from the disc");
		same = 0;
		for (int y = 0; y < 64; y++) {
			for (int x = 0; x < 64; x++) {
				same += !memcmp(im.rgba + 4 * (y * 64 + x), save.rgba + 4 * ((y / 4) * 16 + x / 4), 4);
			}
		}
		CHECK(same == 64 * 64, "the window icon is the save's icon at 4x (%d of 4096 pixels)", same);
		bust_icon_free(&im);
	}
	bust_icon_free(&save);
	bust_icon_image logo;
	CHECK(bust_icon_logo_image(a, &logo), "the logo's picture loads");
	if (logo.rgba) {
		CHECK(bust_icon_render(&logo, 192, 0.66f, false, false, &im), "the launcher icon renders");
		int const l = count_lit(&im);
		printf("  logo %d x %d; launcher icon 192: %d lit\n", logo.w, logo.h, l);
		CHECK(count_alpha(&im, 255, 255) == 192 * 192 && im.rgba[0] == 0 && l > 1000, "the launcher icon: opaque, black corner, the logo");
		bust_icon_free(&im);
	}
	bust_icon_free(&logo);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
