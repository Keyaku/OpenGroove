/* test_present_resize.c — the software present after a framebuffer resize: the whole frame fills the window (a
 * streaming texture kept at the first size would show only the top-left part of a larger frame).
 *   SDL_VIDEODRIVER=offscreen build/test_test_present_resize */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../src/platform/sdl.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The output pixel at (fx, fy) of the output's size, as 0xRRGGBB. */
static u32 out_at(bust_platform *p, float const fx, float const fy)
{
	int ow = 0, oh = 0;
	SDL_GetCurrentRenderOutputSize((SDL_Renderer *)p->renderer, &ow, &oh);
	SDL_Rect const r = { (int)(fx * (float)ow), (int)(fy * (float)oh), 1, 1 };
	SDL_Surface *s = SDL_RenderReadPixels((SDL_Renderer *)p->renderer, &r);
	Uint8 cr = 0, cg = 0, cb = 0, ca = 0;
	bool ok = s && SDL_ReadSurfacePixel(s, 0, 0, &cr, &cg, &cb, &ca);
	SDL_DestroySurface(s);
	return ok ? (u32)cr << 16 | (u32)cg << 8 | cb : 0xffffffffu;
}

int main(void)
{
	if (!getenv("SDL_VIDEODRIVER")) {
		SDL_setenv_unsafe("SDL_VIDEODRIVER", "offscreen", 0);
	}
	static bust_platform p;
	if (!bust_platform_open(&p, "test", 512, 256)) {
		printf("no SDL video; skipped\nOK\n"); return 0;
	}
	static int const sizes[][2] = { { 1024, 512 }, { 640, 320 }, { 512, 256 } };
	for (int k = 0; k < 3; k++) {
		int const w = sizes[k][0], h = sizes[k][1];
		bust_platform_set_window(&p, w, h, BUST_FIT_FIT, BUST_WINDOW_WINDOWED, w, h);
		u32 *const fb = malloc((size_t)w * h * 4);
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				fb[y * w + x] = x >= w / 2 && y >= h / 2 ? 0xff00ff00u : 0xffff0000u;
			}
		}
		bust_platform_present(&p, fb);
		u32 const br = out_at(&p, 0.8f, 0.8f), tl = out_at(&p, 0.2f, 0.2f);
		printf("  %d x %d: bottom right %06x, top left %06x\n", w, h, br, tl);
		CHECK(br == 0x00ff00u, "%d x %d: the frame's bottom-right quarter fills the window's (%06x)", w, h, br);
		CHECK(tl == 0xff0000u, "%d x %d: the top left is the frame's (%06x)", w, h, tl);
		free(fb);
	}
	/* the fit modes: a 512 x 256 frame of a 4:3 picture in a 1280 x 720 window (or what the display allows): FIT the
	 * largest 4:3, INTEGER the largest whole multiple of 256 lines at 4:3, STRETCH the window; centred */
	{
		u32 *const fb = calloc(512 * 256, 4);
		bust_platform_set_aspect(&p, 4.0f / 3.0f);
		for (int m = 0; m < 3; m++) {
			bust_platform_set_window(&p, 512, 256, (bust_fit_mode)m, BUST_WINDOW_WINDOWED, 1280, 720);
			bust_platform_present(&p, fb);
			printf("  fit %d: %d x %d at (%d, %d) in %d x %d\n", m, p.pic_w, p.pic_h, p.pic_x, p.pic_y, p.window_width, p.window_height);
			int ow = 0, oh = 0;
			SDL_GetCurrentRenderOutputSize((SDL_Renderer *)p.renderer, &ow, &oh);
			int const fh = (float)ow / (float)oh > 4.0f / 3.0f ? oh : (int)((float)ow * 0.75f + 0.5f), fw = (int)((float)fh * 4.0f / 3.0f + 0.5f);
			int ew = m == 2 ? ow : fw, eh = m == 2 ? oh : fh;
			if (m == 1 && fh / 256 >= 1) {
				eh = fh / 256 * 256; ew = (int)((float)eh * 4.0f / 3.0f + 0.5f);
			}
			CHECK(p.pic_w == ew && p.pic_h == eh && p.pic_x == (ow - ew) / 2 && p.pic_y == (oh - eh) / 2,
				"fit %d: %d x %d (want %d x %d, centred, in %d x %d)", m, p.pic_w, p.pic_h, ew, eh, ow, oh);
		}
		free(fb);
	}
	bust_platform_close(&p);
	printf(failures ? "FAILED\n" : "OK\n");
	return failures ? 1 : 0;
}
