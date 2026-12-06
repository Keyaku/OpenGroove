/* test_renderer_switch.c — the renderer swapped while running (app/main.c switch_renderer): the window rebuilt for OpenGL
 * (and Vulkan in a VULKAN=1 build) and back (sdl.h bust_platform_reopen_video), the GL back end attached and detached; each frame after a switch draws.
 *   SDL_VIDEODRIVER=offscreen build/test_test_renderer_switch */
#include <stdio.h>
#include <stdlib.h>

#include <SDL3/SDL.h>

#include "../src/gfx/gfx.h"
#include "../src/gfx/gfx_gl.h"
#include "../src/platform/sdl.h"
#ifdef BUST_VULKAN
#include "../src/gfx/gfx_vk.h"
#endif

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* A frame of one colour, drawn and presented; the renderer's own pixels' centre. */
static u32 frame(bust_platform *p, bust_renderer *const r, u32 const colour)
{
	bust_gfx_begin(r, 0);
	bust_gfx_draw_rect(r, 0, 0, 512, 256, colour);
	bust_gfx_end(r);
	u32 const c = bust_gfx_pixels(r)[128 * 512 + 256] & 0xffffffu;
#ifdef BUST_VULKAN
	if (bust_gfx_vk(r)) {
		bust_platform_present_vk(p, bust_gfx_vk(r)); return c;
	}
#endif
	if (bust_gfx_gl(r)) {
		bust_platform_present_gl(p, bust_gfx_gl(r));
	} else {
		bust_platform_present(p, bust_gfx_pixels(r));
	}
	return c;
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
	bust_platform_set_window(&p, 512, 256, BUST_FIT_FIT, BUST_WINDOW_WINDOWED, 512, 256);
	bust_renderer *const r = bust_gfx_create(512, 256);
	CHECK(frame(&p, r, 0x00ff0000u) == 0xff0000u, "software: the frame draws");
	if (!bust_platform_reopen_video(&p, "test", true)) {
		printf("no OpenGL context here; the GL half is skipped\n");
	} else {
		char err[256] = "";
		bust_gl *gl = bust_gl_create(bust_platform_gl_getproc, 512, 256, err, sizeof err);
		CHECK(gl != NULL, "the GL back end comes up after the switch (%s)", err);
		if (gl) {
			bust_gfx_attach_gl(r, gl);
			u32 c = frame(&p, r, 0x0000ff00u);
			CHECK(c == 0x00ff00u, "OpenGL: the frame draws (%06x)", c);
			bust_gfx_attach_gl(r, NULL);
			bust_gl_destroy(gl);
		}
		CHECK(bust_platform_reopen_video(&p, "test", false), "back to the software window");
	}
	CHECK(frame(&p, r, 0x000000ffu) == 0x0000ffu, "software again: the frame draws");
#ifdef BUST_VULKAN
	/* a VULKAN=1 build: software -> Vulkan -> OpenGL -> software, as the RENDERER row steps */
	if (!bust_platform_reopen_vulkan(&p, "test")) {
		printf("no Vulkan window here; the Vulkan half is skipped\n");
		CHECK(bust_platform_reopen_video(&p, "test", false), "the software window back");
	} else {
		unsigned n = 0;
		char const *const *ext = bust_platform_vk_extensions(&n);
		char err[256] = "";
		bust_vk *vk = bust_vk_create((bust_vk_getproc)bust_platform_vk_getproc(), ext, n, 512, 256, err, sizeof err);
		if (!vk) {
			printf("no Vulkan 1.3 device (%s); the Vulkan half is skipped\n", err);
		} else {
			CHECK(bust_vk_set_surface(vk, bust_platform_vk_surface(&p, bust_vk_instance(vk)), err, sizeof err), "the window's surface (%s)", err);
			bust_gfx_attach_vk(r, vk);
			u32 c = frame(&p, r, 0x00ffff00u);
			CHECK(c == 0xffff00u, "Vulkan: the frame draws (%06x)", c);
			c = frame(&p, r, 0x0000ffffu);
			CHECK(c == 0x00ffffu, "Vulkan: a second frame (%06x)", c);
			bust_gfx_attach_vk(r, NULL);
			bust_vk_destroy(vk);
		}
		CHECK(bust_platform_reopen_video(&p, "test", true), "Vulkan to the OpenGL window");
		char gerr[256] = "";
		bust_gl *gl = bust_gl_create(bust_platform_gl_getproc, 512, 256, gerr, sizeof gerr);
		if (gl) {
			bust_gfx_attach_gl(r, gl);
			CHECK(frame(&p, r, 0x00ff00ffu) == 0xff00ffu, "OpenGL after Vulkan: the frame draws");
			bust_gfx_attach_gl(r, NULL);
			bust_gl_destroy(gl);
		}
		CHECK(bust_platform_reopen_video(&p, "test", false), "back to the software window");
		CHECK(frame(&p, r, 0x00808080u) == 0x808080u, "software after both: the frame draws");
	}
#endif
	bust_gfx_destroy(r);
	bust_platform_close(&p);
	printf(failures ? "FAILED\n" : "OK\n");
	return failures ? 1 : 0;
}
