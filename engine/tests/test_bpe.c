/* test_bpe.c — the .BPE wrappers (byte-pair streams around DFS_ archives) open through the archive layer.
 * ENDING.BPE expands to 454280 bytes (tools/formats/bpe_decode.py) and holds the credits' 18 TIMs. */
#include "../src/app/frontend_draw.h"
#include "../src/format/assets.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	bust_archive *const e = a ? bust_assets_archive(a, "DFS1/ENDING.BPE") : NULL;
	if (!e) {
		printf("no DFS1/ENDING.BPE; skipped\nOK\n");
		if (a) {
			bust_assets_close(a);
		}
		return 0;
	}
	CHECK(bust_archive_count(e) == 18, "ENDING.BPE holds 18 entries (%u)", bust_archive_count(e));
	bust_texture t;
	CHECK(bust_archive_texture(e, 0, &t) && t.w == 152 && t.h == 240 && t.clut_count >= 1, "entry 0 is a 152x240 portrait strip");
	bust_texture_free(&t);
	CHECK(bust_archive_texture(e, 17, &t) && t.w == 152 && t.h == 240, "entry 17 (the last strip) decodes");
	bust_texture_free(&t);
	static char const *const others[] = { "DFS1/M_LOGO.BPE", "DFS1/SELECT_E.BPE", "DFS1/ST_SEL.BPE" };
	for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
		bust_archive const *const x = bust_assets_archive(a, others[i]);
		CHECK(x && bust_archive_count(x) > 0, "%s opens", others[i]);
	}
	/* The front end's art: ten logo halves and twelve credit portraits, drawn through the renderer. */
	bust_renderer *const r = bust_gfx_create(512, 240);
	bust_fe_art art;
	bust_fe_art_load(&art, a, r, true);
	int logos = 0, pics = 0;
	for (int i = 0; i < 10; i++) {
		logos += art.logo[i] != 0;
	}
	for (int i = 0; i < 12; i++) {
		pics += art.credit_pic[i] != 0;
	}
	CHECK(logos == 10 && pics == 12, "logo halves %d, portraits %d", logos, pics);
	bust_gfx_begin(r, 0);
	bust_fe_draw_logo(&art, r, 1, 0);     /* logo 1: a light picture, no fade */
	bust_gfx_end(r);
	{
		u32 const *const px = bust_gfx_pixels(r);
		int lit = 0;
		for (int i = 0; i < 512 * 240; i++) {
			if (px[i] & 0x00ffffff) {
				lit++;
			}
		}
		CHECK(lit > 100000, "logo 1 fills the frame (%d lit)", lit);
	}
	bust_gfx_begin(r, 0);
	bust_fe_draw_logo(&art, r, 1, 255);   /* the fade's 255 subtracted: black */
	bust_gfx_end(r);
	{
		u32 const *const px = bust_gfx_pixels(r);
		int lit = 0;
		for (int i = 0; i < 512 * 240; i++) {
			if (px[i] & 0x00ffffff) {
				lit++;
			}
		}
		CHECK(lit == 0, "shade 0 is black (%d lit)", lit);
	}
	bust_fe_art_free(&art, r);
	bust_gfx_destroy(r);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
