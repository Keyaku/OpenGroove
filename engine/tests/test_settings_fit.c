/* test_settings_fit.c — the SYSTEM and CONTROLS rows stay in two columns in the menus' look at 512 wide: each label
 * (font 2) + 16 + its widest value (font 1) within the list's 448 (frontend_draw.c bust_fe_draw_list stacks every row
 * when one does not fit). */
#include <stdio.h>

#include "../src/app/ascifont.h"
#include "../src/format/assets.h"
#include "../src/gfx/gfx.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_ascifont f;
	if (!bust_ascifont_load(&f, a, r)) {
		printf("no font; skipped\nOK\n"); return 0;
	}
	/* each row with its longest value */
	static char const *const rows[][2] = {
		{ "GRAPHICS TYPE", "PS1 (ORIGINAL)" }, { "GRAPHICS TYPE", "PERFORMANCE" }, { "WINDOW TYPE", "FULLSCREEN" },
		{ "WINDOW RESOLUTION", "3840X2160" }, { "DISPLAY ASPECT", "16:10" }, { "FRAME RATE", "50 (PAL)" }, { "VSYNC", "OFF" },
		{ "RENDER RESOLUTION", "MATCH" }, { "RENDER RESOLUTION", "PS1 8X" }, { "RENDER ASPECT", "4:3 (ORIGINAL)" }, { "RENDER ASPECT", "WIDESCREEN" },
		{ "RENDER RESOLUTION", "MATCH 3X" }, { "RENDERER", "SOFTWARE (RESTART)" }, { "UPSCALE FILTER", "NEAREST" }, { "FIT MODE", "INTEGER" },
		{ "VERTEX PRECISION", "PS1 (WOBBLE)" }, { "TEXTURE CORRECTION", "OFF (PS1)" }, { "DEPTH", "SORTED" },
		{ "COLOUR DEPTH", "15-BIT (PS1)" }, { "LIGHTING", "ORIGINAL" }, { "DEPTH FOG", "ORIGINAL" },
		{ "CONTROLLER ICONS", "PLAYSTATION" }, { "SHOW HUD", "OFF" }, { "SHOW SCORE", "OFF" }, { "SHOW FPS", "OFF" },
		{ "CONFIRM BUTTON", "X (WESTERN)" }, { "LOGOS", "OFF" }, { "INTRO MOVIE", "OFF" }, { "ANNOUNCE BATTLERS", "OFF" },
		{ "KEY TRIANGLE", "BACKSPACE LSHIFT" }, { "ATTACK BUTTON", "BOTTOM" },
	};
	int worst = 0;
	for (int i = 0; i < BUST_ARRAY_LEN(rows); i++) {
		int const w = bust_ascifont_width(rows[i][0], 2) + 16 + bust_ascifont_width(rows[i][1], 1);
		if (w > worst) {
			worst = w;
		}
		CHECK(w <= 448, "%s / %s is %d wide (the list's 448)", rows[i][0], rows[i][1], w);
	}
	printf("  widest row %d of 448\n", worst);
	printf(failures ? "FAILED\n" : "OK\n");
	return failures ? 1 : 0;
}
