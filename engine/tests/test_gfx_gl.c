/* test_gfx_gl.c — the OpenGL back end against the software rasteriser.
 *
 * Draws the same synthetic scene twice, once per back end, and compares the
 * frames. The two rasterise differently at the sub-pixel level (the software
 * path uses 4-bit fixed-point edges, the GPU its own), so a few edge pixels
 * differ; what must agree is the interior: colour modulation, the palette
 * lookup and its transparent texel, the five blend modes, the ordering, and
 * the culling.
 *
 * It needs an OpenGL 3.3 core context. Without SDL, or where no context can
 * be created, it skips. To run it on a machine with no display:
 *   SDL_VIDEODRIVER=offscreen LIBGL_ALWAYS_SOFTWARE=1 build/test_gfx_gl
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../src/app/shaders.h"
#include "../src/app/touch_overlay.h"
#include "../src/gfx/gfx.h"
#include "../src/gfx/gfx_gl.h"
#include "../src/platform/sdl.h"
#include "gfx_scene.h"
#include "shc_cases.h"

static void *gl_getproc(char const *const name) { return (void *)SDL_GL_GetProcAddress(name); }

int main(void)
{
	/* With no display to open a window on, use SDL's off-screen driver. */
	if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) {
		SDL_setenv_unsafe("SDL_VIDEODRIVER", "offscreen", 0);
	}
	if (!SDL_Init(SDL_INIT_VIDEO)) {
		printf("test_gfx_gl: SKIP (SDL_Init: %s)\n", SDL_GetError());
		return 0;
	}
	/* BUST_GLES=1: the same checks through an OpenGL ES 3.0 context (the path of a driver without desktop 3.3) */
	/* BUST_GLES=2: through an OpenGL ES 2.0 context and the back end's ES 2.0 path */
	char const *const es_env = SDL_getenv("BUST_GLES");
	bool const es = es_env && *es_env && *es_env != '0';
	bool const es2 = es && *es_env == '2';
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, es2 ? 2 : 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, es ? 0 : 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, es ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE);
	bust_platform_gl_gpu_pick();   /* the discrete GPU where there are two, as the game takes */
	SDL_Window *const win = SDL_CreateWindow("t", 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
	SDL_GLContext const ctx = win ? SDL_GL_CreateContext(win) : NULL;
	if (!ctx) {
		printf("test_gfx_gl: SKIP (no OpenGL 3.3 context: %s)\n", SDL_GetError());
		if (win) {
			SDL_DestroyWindow(win);
		}
		SDL_Quit();
		return 0;
	}

	char err[256] = "";
	bust_gl *gl = bust_gl_create(gl_getproc, W, H, err, sizeof(err));
	if (!gl) {
		printf("FAIL: bust_gl_create: %s\n", err);
		return 1;
	}

	build_tim();
	for (int variant = 0; variant < 4; variant++) {
		int const mode = variant & 1, ps1 = variant >> 1;
		bust_renderer *const sw = bust_gfx_create(W, H);
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_set_depth_mode(sw, mode ? BUST_DEPTH_BUFFER : BUST_DEPTH_SORT);
		bust_gfx_set_depth_mode(hw, mode ? BUST_DEPTH_BUFFER : BUST_DEPTH_SORT);
		bust_gfx_set_ps1_colour(sw, ps1);
		bust_gfx_set_ps1_colour(hw, ps1);
		CHECK(bust_gfx_upload_tim(sw, tim, sizeof(tim)) == 1, "software upload");
		/* The texture goes up before the attach for one renderer's sake and
		 * after it for the other's, so both orders are covered. */
		bust_gfx_attach_gl(hw, gl);
		CHECK(bust_gfx_upload_tim(hw, tim, sizeof(tim)) == 1, "gl upload");
		draw_scene(sw);
		draw_scene(hw);
		CHECK(SDL_GL_GetCurrentContext() == ctx, "context lost");
		compare(mode ? (ps1 ? "depth buffer + 15-bit colour" : "depth buffer")
				: (ps1 ? "painter's sort + 15-bit colour" : "painter's sort"), sw, hw);
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(sw);
		bust_gfx_destroy(hw);
	}

	/* TEXTURE UPSCALING: the scaled planes in the atlas (gfx_scene.h upscale_check) */
	{
		bust_renderer *const sw = bust_gfx_create(W, H);
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		if (bust_gl_is_lite(gl)) {
			/* BUST_GL_LITE=1 with BUST_GLES=2: the lite pipeline holds a texture's own texels, so the setting scales
			 * nothing and the scene's textures are drawn as the software rasteriser draws them unscaled */
			CHECK(getenv("BUST_WEAK_GPU") || bust_gfx_gpu_weak(hw), "a GPU the lite pipeline draws counts as a weak one (TEXTURE UPSCALING offers OFF and AUTO)");
			u8 index[UP_W * UP_H];
			for (int i = 0; i < UP_W * UP_H; i++) {
				index[i] = (u8)((i % UP_W / 3 + i / UP_W / 2) % 5);
			}
			bust_texture t;
			upscale_texture(&t, index, true);
			u32 const hid = bust_gfx_upload_texture(hw, &t);
			bust_texture_free(&t);
			upscale_texture(&t, index, false);
			u32 const sid = bust_gfx_upload_texture(sw, &t);
			bust_texture_free(&t);
			for (int scale = 1; scale <= 4; scale += 3) {
				bust_gfx_set_upscale(hw, scale);
				for (int row = 0; row < 2; row++) {
					upscale_settle(hw, hid, row);
					upscale_draw(sw, sid, 1, row);
					int const d = upscale_diff(sw, hw);
					CHECK(d == 0, "the lite pipeline at TEXTURE UPSCALING %dX, row %d: %d pixels differ from the unscaled texture's", scale, row, d);
				}
			}
			CHECK(part_sent(hw) == 0, "the lite pipeline has no texel scaled (%llu)", (unsigned long long)part_sent(hw));
		} else {
			upscale_check(sw, hw, "texture upscaling");
			bust_gfx_set_upscale_method(hw, BUST_UPSCALE_SMOOTH);
			bust_gfx_set_upscale(hw, 2);
			filter_check(hw, bust_gl_filters(gl), "the filters");
			part_check(hw, "texture upscaling");
			kinds_scaled_check(sw, hw, "texture upscaling");
		}
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(sw);
		bust_gfx_destroy(hw);
	}

	/* The STP bit: a textured semi-transparent quad blends only the STP-set
	 * texels; the software path is the reference. */
	{
		bust_renderer *const sw = bust_gfx_create(W, H);
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		CHECK(upload_stp(sw) == 1 && upload_stp(hw) == 1, "STP upload");
		draw_stp(sw);
		draw_stp(hw);
		u32 const *a = bust_gfx_pixels(sw), *const b = bust_gfx_pixels(hw);
		for (int m = 0; m < 4; m++) {
			for (int col = 0; col < 4; col++) {
				int x = 4 + m * 30 + col * 6 + 3, y = 22;
				u32 const pa = a[y * W + x] & 0xffffff, pb = b[y * W + x] & 0xffffff;
				int d = 0;
				for (int s = 0; s <= 16; s += 8) {
					int e = (int)((pa >> s) & 0xff) - (int)((pb >> s) & 0xff);
					if (e < 0) {
						e = -e;
					}
					if (e > d) {
						d = e;
					}
				}
				CHECK(d <= 2, "STP quad %d texel %d: sw %06x gl %06x", m, col, pa, pb);
			}
		}
		/* The STP-clear texel is the opaque texel colour in every mode. */
		CHECK((b[22 * W + 13] & 0xffffff) == 0xff0000u, "STP clear texel opaque in gl: %06x", b[22 * W + 13] & 0xffffff);
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(sw);
		bust_gfx_destroy(hw);
	}

	/* An uploaded frame (the freeze's still) reads back as it was given: upright, its colours in place; a drawn frame after
	 * it as the drawn one. */
	{
		bust_renderer *const sw = bust_gfx_create(W, H), *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		u32 *const up = malloc((size_t)W * H * 4), *const down = malloc((size_t)W * H * 4);
		for (int y = 0; y < H; y++) {
			for (int x = 0; x < W; x++) {
				up[y * W + x] = 0xff000000u | (u32)(y & 255) << 16 | (u32)(x & 255) << 8 | 0x40u;
			}
		}
		bust_gl_upload_frame(gl, up, W, H);
		bust_gl_read(gl, down);
		CHECK(memcmp(up, down, (size_t)W * H * 4) == 0, "an uploaded frame reads back as it was");
		u32 rect[4 * 3];
		bust_gl_read_rect(gl, 5, 7, 4, 3, rect);
		for (int y = 0; y < 3; y++) {
			for (int x = 0; x < 4; x++) {
				CHECK(rect[y * 4 + x] == up[(7 + y) * W + 5 + x], "a rectangle of it: %08x", rect[y * 4 + x]);
			}
		}
		CHECK(bust_gfx_upload_tim(sw, tim, sizeof(tim)) == 1 && bust_gfx_upload_tim(hw, tim, sizeof(tim)) == 1, "upload");
		draw_scene(sw);
		draw_scene(hw);
		compare("a drawn frame after an uploaded one", sw, hw);
		free(up);
		free(down);
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(sw);
		bust_gfx_destroy(hw);
	}

	/* The atlas (gfx_gl.c): a texture that finds no room has its own and draws the same; freeing others makes the next
	 * frame pack the live ones again (the texture moves into the atlas); a palette row changed at the same size is
	 * rewritten in place. Each state against the software path. */
	{
		bust_renderer *const sw = bust_gfx_create(W, H);
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		CHECK(bust_gfx_upload_tim(sw, tim, sizeof(tim)) == 1, "atlas: software upload");
		u32 fill[8];
		for (int i = 0; i < 8; i++) {   /* 2048 x 1024 each: six fill a 4096 x 3072 atlas (two a 2048 one) */
			bust_texture t;
			memset(&t, 0, sizeof t);
			t.w = 2048; t.h = 1024; t.clut_count = 1;
			t.index = calloc((size_t)t.w * t.h, 1);
			t.clut = calloc(256, sizeof(u16));
			fill[i] = bust_gfx_upload_texture(hw, &t);
			CHECK(fill[i] != 0, "atlas: filler %d", i);
		}
		u32 id = bust_gfx_upload_tim(hw, tim, sizeof(tim));
		CHECK(id != 0, "atlas: gl upload after the fillers");
		scene_tex = 1; draw_scene(sw);
		scene_tex = id; draw_scene(hw);
		compare("atlas full: the texture's own", sw, hw);
		bust_gfx_free_texture(hw, fill[0]);
		bust_gfx_free_texture(hw, fill[1]);
		bust_gfx_free_texture(hw, fill[2]);
		scene_tex = 1; draw_scene(sw);
		scene_tex = id; draw_scene(hw);
		compare("atlas repacked", sw, hw);
		u16 const row[16] = { 0, 0x7c00, 0x03e0, 0x001f, 0x7fff, 0x4210, 0x1234, 0x2345, 0x3456, 0x4567, 0x5678, 0x6789, 0x0abc, 0x1bcd, 0x2cde, 0x3def };
		CHECK(bust_gfx_texture_set_clut_row(sw, 1, 1, row, 16) && bust_gfx_texture_set_clut_row(hw, id, 1, row, 16), "atlas: CLUT row");
		scene_tex = 1; draw_scene(sw);
		scene_tex = id; draw_scene(hw);
		compare("atlas: a CLUT row rewritten in place", sw, hw);
		CHECK(bust_gfx_texture_copy_block(sw, 1, 0, 0, 6, 5, 7, 9) && bust_gfx_texture_copy_block(hw, id, 0, 0, 6, 5, 7, 9), "atlas: block copy");
		scene_tex = 1; draw_scene(sw);
		scene_tex = id; draw_scene(hw);
		compare("atlas: a block copied (its rectangle alone uploaded)", sw, hw);
		CHECK(bust_gfx_texture_copy_block(sw, 1, 1, 2, 10, 3, 4, 4) && bust_gfx_texture_copy_block(hw, id, 1, 2, 10, 3, 4, 4)
			&& bust_gfx_texture_copy_block(sw, 1, 3, 1, 2, 10, 5, 5) && bust_gfx_texture_copy_block(hw, id, 3, 1, 2, 10, 5, 5), "atlas: two block copies");
		scene_tex = 1; draw_scene(sw);
		scene_tex = id; draw_scene(hw);
		compare("atlas: two blocks copied in a frame (one rectangle uploaded at its end)", sw, hw);
		scene_tex = 1;
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(sw);
		bust_gfx_destroy(hw);
	}

	/* The picture's shape: a white frame presented into the 64x64 window at 4:3
	 * is 64 wide and 48 tall, centred, with black bars of 8 rows. At aspect 0
	 * it fills the window. */
	{
		void (*read_px)(int, int, int, int, unsigned, unsigned, void *) =
			(void (*)(int, int, int, int, unsigned, unsigned, void *))gl_getproc("glReadPixels");
		bust_gl_begin(gl, 0x00ffffffu);
		bust_gl_end(gl);
		for (int shape = 0; shape < 2; shape++) {
			if (shape) {
				bust_gl_present(gl, 64, 64, false, 0, 0, 0, 0);
			} else {
				bust_gl_present(gl, 64, 64, false, 0, 8, 64, 48);   /* the 4:3 rectangle the platform fits */
			}
			u8 column[64 * 4];
			read_px(32, 0, 1, 64, 0x1908, 0x1401, column);   /* RGBA, bytes: x = 32, every row */
			int black_rows = 0, white_rows = 0;
			for (int y = 0; y < 64; y++) {
				if (column[y * 4] == 0) {
					black_rows++;
				} else if (column[y * 4] == 255) {
					white_rows++;
				}
			}
			if (shape == 0) {
				CHECK(black_rows == 16 && white_rows == 48, "4:3: %d black and %d white rows (want 16 and 48)",
					black_rows, white_rows);
			} else {
				CHECK(black_rows == 0 && white_rows == 64, "fill: %d black and %d white rows",
					black_rows, white_rows);
			}
		}
	}

	/* OpenGL ES 2.0 has no shader effects: each kind is refused with a reason and nothing is switched on. */
	if (bust_gl_is_es2(gl)) {
		char why[160] = "";
		bust_gl_effect fx = { "vec3 fx_shade(vec3 c, vec3 sh, vec3 tx) { return c; }\n", NULL, 0, { NULL }, { 0 }, NULL, 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
		bust_gl_effect sfx = { NULL, NULL, 0, { NULL }, { 0 }, "vec3 fx_screen(vec2 uv) { return fx_src(uv); }\n", 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
		CHECK(!bust_gl_set_effect(gl, &fx, why, sizeof why) && why[0] && !bust_gl_effect_on(gl), "ES 2.0: a scene effect is refused");
		CHECK(!bust_gl_set_screen_effect(gl, &sfx, why, sizeof why) && why[0] && !bust_gl_screen_effect_on(gl), "ES 2.0: a screen effect is refused");
		printf("  OpenGL ES 2.0: the shader effects' checks are left out\n");
	}

	/* Shader effects (bust_gl_set_effect): the shade stage colours the scene's polygons alone, its parameter is a uniform
	 * that follows bust_gl_set_effect_params; a post stage compiles and presents; GLSL that does not compile is refused and
	 * leaves the plain shaders. */
	if (!bust_gl_is_es2(gl)) {
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		bust_gl_effect fx = { "vec3 fx_shade(vec3 c, vec3 sh, vec3 tx) { return vec3(fx_red, c.g * 0.0 + 7.0, 0.0); }\n",
			"vec3 fx_post(vec2 uv) { return vec3(1.0) - fx_src(uv); }\n", 1, { "red" }, { 200.0f }, NULL, 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
		CHECK(bust_gl_set_effect(gl, &fx, err, sizeof err), "the effect compiles: %s", err);
		CHECK(bust_gl_effect_on(gl), "the effect is on");
		for (int pass = 0; pass < 2; pass++) {
			if (pass == 1) {
				f32 const v = 90.0f; bust_gl_set_effect_params(gl, &v, 1);
			}
			bust_gfx_begin(hw, 0);
			bust_poly const a = quad(4, 4, 40, 40, 100), b = quad(60, 4, 100, 40, 100);
			bust_gfx_set_scene(hw, true);
			bust_gfx_submit(hw, &a);
			bust_gfx_set_scene(hw, false);
			bust_gfx_submit(hw, &b);
			bust_gfx_end(hw);
			u32 const *const px = bust_gfx_pixels(hw);
			u32 const in = px[20 * W + 20] & 0xffffff, out = px[20 * W + 80] & 0xffffff;
			u32 const want = ((u32)(pass ? 90 : 200) << 16) | (7u << 8);
			CHECK(in == want, "pass %d: the scene's quad is the shade's colour (%06x, want %06x)", pass, in, want);
			CHECK(out == 0x808080u, "pass %d: the other quad is untouched (%06x)", pass, out);
		}
		bust_gl_present(gl, 64, 64, false, 0, 0, 64, 64);
		CHECK(SDL_GL_GetCurrentContext() == ctx, "the post stage presents");
		bust_gl_effect bad = { "vec3 fx_shade(vec3 c, vec3 sh, vec3 tx) { return nonsense; }\n", NULL, 0, { NULL }, { 0 }, NULL, 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
		/* The effect's programs linked beforehand on another context (gfx_gl.h bust_gl_prebuild_effect), as the game links
		 * an effect chosen in play off the thread that draws: the back end then makes every program from its binary and
		 * links none, the picture is the same, and an effect that was not prebuilt is linked from its text as before. */
		if (bust_gl_binaries(gl)) {
			SDL_GLContext const side = SDL_GL_CreateContext(win);   /* current from here */
			CHECK(side != NULL, "a second context for the prebuild");
			bool const built = side && bust_gl_prebuild_effect(gl_getproc, &fx, false, bust_gl_base_missing(gl), err, sizeof err);
			CHECK(built, "the effect prebuilds: %s", err);
			char why[256] = "";
			CHECK(side && !bust_gl_prebuild_effect(gl_getproc, &bad, false, 0, why, sizeof why) && why[0], "broken GLSL does not prebuild");
			SDL_GL_MakeCurrent(win, ctx);
			if (side) {
				SDL_GL_DestroyContext(side);
			}
			int loaded = 0, linked = 0;
			bust_gl_set_effect(gl, NULL, NULL, 0);
			bust_gl_use_binaries(gl, true);
			CHECK(bust_gl_set_effect(gl, &fx, err, sizeof err) && bust_gl_effect_on(gl), "the prebuilt effect is set: %s", err);
			bust_gl_binaries_used(gl, &loaded, &linked);
			printf("  a prebuilt effect: %d programs from their binaries, %d linked from their text\n", loaded, linked);
			CHECK(!built || (loaded >= 5 && linked == 0), "the prebuilt effect's programs come from their binaries (%d loaded, %d linked)", loaded, linked);
			bust_gfx_begin(hw, 0);
			bust_poly const pa = quad(4, 4, 40, 40, 100), pb = quad(60, 4, 100, 40, 100);
			bust_gfx_set_scene(hw, true);
			bust_gfx_submit(hw, &pa);
			bust_gfx_set_scene(hw, false);
			bust_gfx_submit(hw, &pb);
			bust_gfx_end(hw);
			u32 const in = bust_gfx_pixels(hw)[20 * W + 20] & 0xffffff, out = bust_gfx_pixels(hw)[20 * W + 80] & 0xffffff;
			CHECK(in == 0xc80700u && out == 0x808080u, "the prebuilt effect draws as the linked one (%06x, %06x)", in, out);
			/* nothing kept for it: linked here */
			bust_gl_effect other = { "vec3 fx_shade(vec3 c, vec3 sh, vec3 tx) { return vec3(0.0, 0.0, 9.0); }\n", NULL, 0, { NULL }, { 0 }, NULL, 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
			CHECK(bust_gl_set_effect(gl, &other, err, sizeof err), "an effect that was not prebuilt is set: %s", err);
			bust_gl_binaries_used(gl, &loaded, &linked);
			CHECK(linked > 0, "an effect that was not prebuilt is linked from its text (%d)", linked);
			bust_gl_use_binaries(gl, false);
			bust_gl_binaries_drop();
		} else {
			printf("  no program binaries on this context: the prebuild's checks are left out\n");
		}
		CHECK(!bust_gl_set_effect(gl, &bad, err, sizeof err) && err[0], "broken GLSL is refused");
		printf("  broken GLSL (its line 1): %s", err);
		CHECK(!bust_gl_effect_on(gl), "the plain shaders are back after a refusal");
		bust_gfx_begin(hw, 0);
		bust_poly a = quad(4, 4, 40, 40, 100);
		bust_gfx_set_scene(hw, true);
		bust_gfx_submit(hw, &a);
		bust_gfx_end(hw);
		CHECK((bust_gfx_pixels(hw)[20 * W + 20] & 0xffffff) == 0x808080u, "no effect: the plain colour");
		/* a vertex stage (test_gfx_vk.c's code): each scene corner's colour halved, its light set and a value
		 * of its own handed to the shade stage, which shows the three; a polygon off the scene is left alone */
		{
			bust_gl_effect vert = { "vec3 fx_shade(vec3 c, vec3 sh, vec3 tx) { return vec3(c.r, fx_light * 200.0, fx_v.y); }\n", NULL, 0, { NULL }, { 0 },
				NULL, 0, { NULL }, { NULL }, { 0 }, { 0 },
				"void fx_vertex(inout vec3 shade, inout float light) { shade *= 0.5; light = 0.25; fx_v = vec4(0.0, 60.0, 0.0, 0.0); }\n", NULL };
			CHECK(bust_gl_set_effect(gl, &vert, err, sizeof err), "the vertex effect compiles: %s", err);
			bust_gfx_begin(hw, 0);
			bust_poly const va = quad(4, 4, 40, 40, 100), vb = quad(60, 4, 100, 40, 100);
			bust_gfx_set_scene(hw, true);
			bust_gfx_submit(hw, &va);
			bust_gfx_set_scene(hw, false);
			bust_gfx_submit(hw, &vb);
			bust_gfx_end(hw);
			u32 const in = bust_gfx_pixels(hw)[20 * W + 20] & 0xffffff, out = bust_gfx_pixels(hw)[20 * W + 80] & 0xffffff;
			CHECK(in == 0x40323cu, "vertex stage: the scene's quad: half the colour, the light 0.25, the stage's own 60 (%06x, want 40323c)", in);
			CHECK(out == 0x808080u, "vertex stage: the other quad is untouched (%06x)", out);
			bust_gl_effect only = { NULL, NULL, 0, { NULL }, { 0 }, NULL, 0, { NULL }, { NULL }, { 0 }, { 0 },
				"void fx_vertex(inout vec3 shade, inout float light) { shade = vec3(10.0, 20.0, 30.0); }\n", NULL };
			CHECK(bust_gl_set_effect(gl, &only, err, sizeof err) && bust_gl_effect_on(gl), "a vertex stage alone compiles: %s", err);
			bust_gfx_begin(hw, 0);
			bust_gfx_set_scene(hw, true);
			bust_gfx_submit(hw, &va);
			bust_gfx_set_scene(hw, false);
			bust_gfx_end(hw);
			u32 const lone = bust_gfx_pixels(hw)[20 * W + 20] & 0xffffff;
			CHECK(lone == 0x0a141eu, "a vertex stage alone: the corner's colour is the stage's (%06x, want 0a141e)", lone);
			bust_gl_set_effect(gl, NULL, NULL, 0);
		}
		/* what the stages are told (gfx_scene.h parts_scene): the shade stage each polygon's part and light, the frame's
		 * alpha the part under a blended polygon too, the post stage the part under each pixel */
		void (*read_px)(int, int, int, int, unsigned, unsigned, void *) =
			(void (*)(int, int, int, int, unsigned, unsigned, void *))gl_getproc("glReadPixels");
		/* a buffer switched by a parameter (`when`; test_gfx_vk.c's code): left out at 0 (its target as it was
		 * made: black), drawn at 1 */
		{
			bust_gl_effect when = { NULL, "vec3 fx_post(vec2 uv) { return fx_lit(uv); }\n", 1, { "on" }, { 0.0f }, NULL, 1, { "lit" },
				{ "vec3 fx_buffer(vec2 uv) { return vec3(1.0); }\n" }, { 1.0f }, { 1 }, NULL, NULL };
			CHECK(bust_gl_set_effect(gl, &when, err, sizeof err), "the switched buffer's effect compiles: %s", err);
			for (int on = 0; on < 2; on++) {
				f32 const v = (f32)on;
				u8 c[4] = { 9, 9, 9, 9 };
				bust_gl_set_effect_params(gl, &v, 1);
				bust_gfx_begin(hw, 0);
				bust_gfx_end(hw);
				bust_gl_present(gl, 64, 64, false, 0, 0, 64, 64);
				read_px(32, 32, 1, 1, 0x1908, 0x1401, c);
				CHECK(c[0] == (on ? 255 : 0) && c[1] == c[0], "when: the buffer's pass is %s at %d (%d)", on ? "drawn" : "left out", on, c[0]);
			}
			bust_gl_set_effect(gl, NULL, NULL, 0);
		}
		bust_gl_effect parts = { PARTS_SHADE, PARTS_POST, 0, { NULL }, { 0 }, NULL, 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
		CHECK(bust_gl_set_effect(gl, &parts, err, sizeof err), "the parts effect compiles: %s", err);
		parts_scene(hw);
		parts_check(bust_gfx_pixels(hw), "parts");
		bust_gl_present(gl, 64, 64, false, 0, 0, 64, 64);
		for (int i = 0; i < 4; i++) {
			u8 c[4];
			read_px(parts_post_at[i].x, 63 - parts_post_at[i].y, 1, 1, 0x1908, 0x1401, c);
			CHECK((u32)c[0] + 1 >= parts_post_at[i].red && c[0] <= parts_post_at[i].red + 1, "parts: the post stage's fx_part at %d, %d is %d / 255 (want %u)",
				parts_post_at[i].x, parts_post_at[i].y, c[0], parts_post_at[i].red);
		}
		/* the post stage's fx_depth (gfx_scene.h depth_scene) */
		for (int m = 0; m < 2; m++) {
			depth_scene(hw, m ? BUST_DEPTH_SORT : BUST_DEPTH_SCENE);
			bust_gl_present(gl, 64, 64, false, 0, 0, 64, 64);
			u8 q[4], f[4];
			read_px(parts_post_at[0].x, 63 - parts_post_at[0].y, 1, 1, 0x1908, 0x1401, q);
			read_px(parts_post_at[1].x, 63 - parts_post_at[1].y, 1, 1, 0x1908, 0x1401, f);
			u32 const want = m ? 0 : 64;
			CHECK(q[1] + 1u >= want && q[1] <= want + 1 && f[1] == 0, "depth: fx_depth under %s: %d / 255 on the quad (want %u), %d on the floor",
				m ? "the sort" : "the scene's depth", q[1], want, f[1]);
		}
		/* the post stage's view of the depth (gfx_scene.h view_scene) */
		{
			bust_gl_effect const vfx = { NULL, VIEW_POST, 1, { "mode" }, { 0.0f }, NULL, 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
			CHECK(bust_gl_set_effect(gl, &vfx, err, sizeof err), "view: the effect compiles: %s", err);
			for (int k = 0; k < 3; k++) {
				bool const slant = k == 1;
				f32 const mode = k == 2 ? 1.0f : 0.0f;
				bust_gl_set_effect_params(gl, &mode, 1);
				view_scene(hw, slant);
				bust_gl_present(gl, 64, 64, false, 0, 0, 64, 64);
				u8 c[4];
				read_px(32, 63 - 32, 1, 1, 0x1908, 0x1401, c);
				f32 want[3];
				view_want(slant, (int)mode, want);
				bool near = true;
				for (int j = 0; j < 3; j++) {
					near = near && fabsf((f32)c[j] - want[j]) <= 3.0f;
				}
				CHECK(near, "view: %s: %d %d %d (want %.0f %.0f %.0f)", k == 0 ? "the facing quad's normal" : k == 1 ? "the slanted quad's normal"
					: "the facing quad's view position", c[0], c[1], c[2], (double)want[0], (double)want[1], (double)want[2]);
			}
		}
		bust_gl_set_effect(gl, NULL, NULL, 0);
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(hw);
	}

	/* The scene's depth (gfx.h BUST_DEPTH_SCENE). */
	{
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		scene_depth_check(hw, "the scene's depth");
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(hw);
	}

	/* Every shipped effect (scripts/shaders/) compiles on this context, draws a frame and presents. */
	if (!bust_gl_is_es2(gl)) {
		int const n = bust_shaders_scan();
		CHECK(n >= 2, "the shipped effects are listed (%d)", n);
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		for (int i = 0; i < n; i++) {
			bust_shader_def const *d = bust_shaders_get(i);
			bust_gl_effect fx = { d->shade, d->post, d->params, { NULL }, { 0 }, d->screen, d->buffers, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
			for (int k = 0; k < d->params; k++) {
				fx.param_name[k] = d->param[k].id; fx.param[k] = d->param[k].value[d->param[k].def];
			}
			for (int k = 0; k < d->buffers; k++) {
				fx.buf_id[k] = d->buf[k].id; fx.buf_code[k] = d->buf[k].code; fx.buf_scale[k] = d->buf[k].scale;
				fx.buf_when[k] = d->buf[k].when + 1;
			}
			fx.vertex = d->vertex;
			fx.outline = d->outline.code;
			CHECK(bust_gl_set_effect(gl, &fx, err, sizeof err), "%s compiles: %s", d->id, err);
			CHECK(bust_gl_set_screen_effect(gl, &fx, err, sizeof err), "%s's screen stage compiles: %s", d->id, err);
			CHECK(bust_gl_effect_on(gl) != bust_gl_screen_effect_on(gl), "%s is a scene shader or a screen shader", d->id);
			bust_gfx_begin(hw, 0);
			bust_poly a = quad(4, 4, 40, 40, 100);
			bust_gfx_set_scene(hw, true);
			bust_gfx_submit(hw, &a);
			bust_gfx_set_scene(hw, false);
			bust_gfx_end(hw);
			bust_gl_present(gl, 64, 64, false, 0, 0, 64, 64);
		}
		bust_gl_set_effect(gl, NULL, NULL, 0);
		bust_gl_set_screen_effect(gl, NULL, NULL, 0);
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(hw);
	}

	/* A second back end on the same context, as main.c shader_cost measures the effects' cost in the game's own: its frames,
	 * its effects and its presents off screen leave the first one's frame and its present as they were. */
	if (!bust_gl_is_es2(gl)) {
		void (*read_px)(int, int, int, int, unsigned, unsigned, void *) =
			(void (*)(int, int, int, int, unsigned, unsigned, void *))gl_getproc("glReadPixels");
		static u32 before[W * H];
		u8 win_before[64 * 4], win_after[64 * 4];
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		for (int pass = 0; pass < 2; pass++) {
			bust_gfx_begin(hw, 0x00203040u);
			bust_poly a = quad(4, 4, 40, 40, 100);
			bust_gfx_set_scene(hw, true);
			bust_gfx_submit(hw, &a);
			bust_gfx_set_scene(hw, false);
			bust_gfx_end(hw);
			bust_gl_present(gl, 64, 64, false, 0, 0, 64, 64);
			read_px(20, 0, 1, 64, 0x1908, 0x1401, pass ? win_after : win_before);   /* RGBA, bytes: x = 20, every row */
			if (!pass) {
				memcpy(before, bust_gfx_pixels(hw), sizeof before);
				bust_gl *const g2 = bust_gl_create(gl_getproc, W, H, err, sizeof err);
				CHECK(g2 != NULL, "a second back end on the same context: %s", err);
				if (g2) {
					bust_renderer *const hw2 = bust_gfx_create(W, H);
					bust_gfx_attach_gl(hw2, g2);
					bust_gl_effect const post = { NULL, "vec3 fx_post(vec2 uv) { return fx_src(uv).gbr; }\n", 0, { NULL }, { 0 }, NULL, 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
					bust_gl_effect const scr = { NULL, NULL, 0, { NULL }, { 0 }, "vec3 fx_screen(vec2 uv) { return 1.0 - fx_inv(uv); }\n",
						1, { "inv" }, { "vec3 fx_buffer(vec2 uv) { return vec3(1.0) - fx_src(uv); }\n" }, { 0.5f }, { 0 }, NULL, NULL };
					CHECK(bust_gl_set_effect(g2, &post, err, sizeof err) && bust_gl_set_screen_effect(g2, &scr, err, sizeof err),
						"the second back end's effects compile: %s", err);
					for (int k = 0; k < 3; k++) {
						bust_gfx_begin(hw2, 0x00ff0000u);
						bust_poly b = quad(10, 10, 60, 60, 50);
						bust_gfx_set_scene(hw2, true);
						bust_gfx_submit(hw2, &b);
						bust_gfx_set_scene(hw2, false);
						bust_gfx_end(hw2);
						CHECK(bust_gl_present_offscreen(g2, k ? 96 : 80, 72, true), "a present off screen (%d)", k);
					}
					bust_gfx_attach_gl(hw2, NULL);
					bust_gfx_destroy(hw2);
					bust_gl_destroy(g2);
				}
			}
		}
		CHECK(!memcmp(before, bust_gfx_pixels(hw), sizeof before), "the first back end's frame is the same after the second's");
		CHECK(!memcmp(win_before, win_after, sizeof win_before), "and so is its present");
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(hw);
	}

	/* A scene shader's stages work on the 3D frame alone; a screen shader's on the whole picture, the flat layer in it.
	 * The frame is white, the layer a green rectangle over the picture's lower right quarter. The scene shader's post
	 * turns the frame red and leaves the layer green; the screen shader swaps red and blue on everything; both at once
	 * give a blue frame under a green layer. */
	if (!bust_gl_is_es2(gl)) {
		void (*read_px)(int, int, int, int, unsigned, unsigned, void *) =
			(void (*)(int, int, int, int, unsigned, unsigned, void *))gl_getproc("glReadPixels");
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		bust_gfx_set_flat_layer(hw, 64, 48);
		bust_gl_effect scene = { NULL, "vec3 fx_post(vec2 uv) { return fx_src(uv) * vec3(1.0, 0.0, 0.0); }\n", 0, { NULL }, { 0 }, NULL, 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
		bust_gl_effect screen = { NULL, NULL, 1, { "k" }, { 1.0f }, "vec3 fx_screen(vec2 uv) { return fx_src(uv).bgr * fx_k; }\n", 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
		static u8 const want[4][2][3] = {
			{ { 255, 255, 255 }, { 0, 255, 0 } },   /* no effect */
			{ { 255, 0, 0 }, { 0, 255, 0 } },       /* the scene shader: the frame alone */
			{ { 255, 255, 255 }, { 0, 255, 0 } },   /* the screen shader: red and blue swapped (white and green stay) */
			{ { 0, 0, 255 }, { 0, 255, 0 } },       /* both: the red frame turned blue, the layer still green */
		};
		for (int m = 0; m < 4; m++) {
			CHECK(bust_gl_set_effect(gl, m & 1 ? &scene : NULL, err, sizeof err), "the scene shader compiles: %s", err);
			CHECK(bust_gl_set_screen_effect(gl, m & 2 ? &screen : NULL, err, sizeof err), "the screen shader compiles: %s", err);
			bust_gfx_begin(hw, 0x00ffffffu);
			bust_gfx_flat_begin(hw);
			bust_gfx_draw_rect(hw, W / 2, H / 2, W / 2, H / 2, 0x0000ff00u);
			bust_gfx_flat_end(hw);
			bust_gfx_end(hw);
			bust_gl_present(gl, 64, 64, false, 0, 8, 64, 48);
			u8 a[4], b[4], d[4];
			read_px(16, 63 - 20, 1, 1, 0x1908, 0x1401, a);   /* the frame, in the picture's upper left */
			read_px(48, 63 - 44, 1, 1, 0x1908, 0x1401, b);   /* the layer's rectangle */
			read_px(32, 63 - 2, 1, 1, 0x1908, 0x1401, d);    /* the bar above the picture */
			CHECK(a[0] == want[m][0][0] && a[1] == want[m][0][1] && a[2] == want[m][0][2], "effects %d: the frame is %d %d %d (want %d %d %d)", m,
				a[0], a[1], a[2], want[m][0][0], want[m][0][1], want[m][0][2]);
			CHECK(b[0] == want[m][1][0] && b[1] == want[m][1][1] && b[2] == want[m][1][2], "effects %d: the layer is %d %d %d (want %d %d %d)", m,
				b[0], b[1], b[2], want[m][1][0], want[m][1][1], want[m][1][2]);
			CHECK(d[0] == 0 && d[1] == 0 && d[2] == 0, "effects %d: black outside the picture", m);
		}
		/* the screen shader does reach the layer: a red rectangle comes out blue, and its parameter is a uniform */
		f32 const half = 0.5f;
		bust_gl_set_effect(gl, NULL, NULL, 0);
		bust_gl_set_screen_effect_params(gl, &half, 1);
		bust_gfx_begin(hw, 0x00ffffffu);
		bust_gfx_flat_begin(hw);
		bust_gfx_draw_rect(hw, W / 2, H / 2, W / 2, H / 2, 0x00ff0000u);
		bust_gfx_flat_end(hw);
		bust_gfx_end(hw);
		bust_gl_present(gl, 64, 64, false, 0, 8, 64, 48);
		u8 b[4];
		read_px(48, 63 - 44, 1, 1, 0x1908, 0x1401, b);
		CHECK(b[0] == 0 && b[1] == 0 && b[2] >= 127 && b[2] <= 128, "the screen shader works on the layer: a red rectangle is half blue (%d %d %d)", b[0], b[1], b[2]);
		/* the game's state (bust_gl_set_fx_state) reaches each stage (the code test_gfx_vk.c's): the shade stage colours the scene's quad by the beat's fraction,
		 * who leads and a hit's fade, the post stage the rest of the frame by the section, the turn and a miss's age, a
		 * screen stage the picture by Fever Time, the round and the bar */
		{
			bust_gl_set_screen_effect(gl, NULL, NULL, 0);
			f32 st[BUST_GL_FX_STATE] = { 3.25f, 1.0f, 1.0f, 0.5f, 4.0f, 1.0f, 9.0f, 1.0f, 2.0f, 9.0f };
			bust_gl_set_fx_state(gl, st);
			bust_gl_effect const sst = {
				"vec3 fx_shade(vec3 c, vec3 shade, vec3 texel) { return vec3(fract(fx_beat) * 256.0, (fx_lead * 0.5 + 0.5) * 255.0, fx_fade(fx_hit.y, 2.0) * 255.0); }\n",
				"vec3 fx_post(vec2 uv) { return fx_scene(uv) > 0.5 ? fx_src(uv) : vec3(fx_section / 8.0, fx_turn / 2.0, fx_miss.x / 4.0); }\n",
				0, { NULL }, { 0 }, NULL, 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
			CHECK(bust_gl_set_effect(gl, &sst, err, sizeof err), "state: the scene shader compiles: %s", err);
			bust_gfx_begin(hw, 0);
			bust_poly q = quad(4, 4, 40, 40, 100);
			bust_gfx_set_scene(hw, true);
			bust_gfx_submit(hw, &q);
			bust_gfx_set_scene(hw, false);
			bust_gfx_end(hw);
			u32 const in = bust_gfx_pixels(hw)[20 * W + 20] & 0xffffff;
			CHECK(in == 0x40bf80u, "state: the shade stage sees the beat, the lead and the hit (%06x, want 40bf80)", in);
			bust_gl_present(gl, 64, 64, false, 0, 8, 64, 48);
			u8 o[4];
			read_px(60, 63 - 50, 1, 1, 0x1908, 0x1401, o);
			CHECK(o[0] >= 127 && o[0] <= 128 && o[1] >= 127 && o[1] <= 128 && o[2] >= 127 && o[2] <= 128,
				"state: the post stage sees the section, the turn and the miss (%d %d %d)", o[0], o[1], o[2]);
			bust_gl_set_effect(gl, NULL, NULL, 0);
			bust_gl_effect const sss = { NULL, NULL, 0, { NULL }, { 0 }, "vec3 fx_screen(vec2 uv) { return vec3(fx_fever, fx_round * 0.5, fract(fx_bar)); }\n", 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
			CHECK(bust_gl_set_screen_effect(gl, &sss, err, sizeof err), "state: the screen shader compiles: %s", err);
			bust_gfx_begin(hw, 0);
			bust_gfx_end(hw);
			bust_gl_present(gl, 64, 64, false, 0, 8, 64, 48);
			read_px(30, 63 - 30, 1, 1, 0x1908, 0x1401, o);
			CHECK(o[0] == 255 && o[1] >= 127 && o[1] <= 128 && o[2] >= 207 && o[2] <= 208,
				"state: the screen stage sees Fever Time, the round and the bar (%d %d %d, want 255 128 207)", o[0], o[1], o[2]);
			f32 const zero[BUST_GL_FX_STATE] = { 0 };
			bust_gl_set_fx_state(gl, zero);
		}
		/* the cases the engine's own compiler is checked with (shc_cases.h, run under Vulkan by test_gfx_vk.c), through
		 * the driver's compiler: each draws green, so the cases are the language's */
		for (int i = 0; i < BUST_ARRAY_LEN(shc_cases); i++) {
			static char text[1 << 15];
			if (shc_cases[i].where == SHC_VULKAN || (shc_cases[i].where == SHC_NOT_ES && es)) {
				continue;
			}
			shc_case_text(&shc_cases[i], text, sizeof text);
			bust_gl_effect const cfx = { NULL, NULL, 1, { "k" }, { 1.0f }, text, 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
			u8 o[4];
			CHECK(bust_gl_set_screen_effect(gl, &cfx, err, sizeof err), "the compiler's case %s compiles: %s", shc_cases[i].name, err);
			bust_gfx_begin(hw, 0);
			bust_gfx_end(hw);
			bust_gl_present(gl, 64, 64, false, 0, 8, 64, 48);
			read_px(30, 63 - 30, 1, 1, 0x1908, 0x1401, o);
			CHECK(o[0] == 0 && o[1] == 255 && o[2] == 0, "the compiler's case %s is the language's (%d %d %d, want 0 255 0)", shc_cases[i].name, o[0], o[1], o[2]);
			bust_gl_set_screen_effect(gl, NULL, NULL, 0);
		}
		/* buffers (the code test_gfx_vk.c's): `half` takes the white frame to orange, `swap`
		 * reads it this frame and swaps red and blue, `acc` reads itself (the last frame's) and adds a quarter, `size` is
		 * drawn at half the frame and gives its own size; the post stage shows one by fx_show. A screen shader's buffer
		 * turns the picture over (1 - the colour). */
		{
			bust_gl_set_screen_effect(gl, NULL, NULL, 0);
			bust_gl_effect const bfx = { NULL, "vec3 fx_post(vec2 uv) { return fx_show < 0.5 ? fx_swap(uv) : fx_show < 1.5 ? fx_acc(uv) : fx_size(uv); }\n",
				1, { "show" }, { 0.0f }, NULL, 4, { "half", "swap", "acc", "size" },
				{ "vec3 fx_buffer(vec2 uv) { return fx_src(uv) * vec3(1.0, 0.5, 0.0); }\n",
				  "vec3 fx_buffer(vec2 uv) { return fx_half(uv).bgr; }\n",
				  "vec3 fx_buffer(vec2 uv) { return fx_acc(uv) + vec3(0.25); }\n",
				  "vec3 fx_buffer(vec2 uv) { return vec3(fx_out_size / 255.0, 0.0); }\n" },
				{ 1.0f, 1.0f, 1.0f, 0.5f }, { 0 }, NULL, NULL };
			CHECK(bust_gl_set_effect(gl, &bfx, err, sizeof err), "buffers: the effect compiles: %s", err);
			static char const *const what[3] = { "an earlier buffer, this frame's", "a buffer reading itself, the last frame's", "a buffer at half the frame" };
			for (int show = 0; show < 3; show++) {
				f32 const sv = (f32)show;
				if (show == 1) {   /* the buffers run every frame: made again, `acc` starts black */
					bust_gl_set_effect(gl, &bfx, err, sizeof err);
				}
				bust_gl_set_effect_params(gl, &sv, 1);
				u8 c[4] = { 0 };
				for (int frame = 0; frame < 3; frame++) {
					bust_gfx_begin(hw, 0x00ffffffu);
					bust_gfx_end(hw);
					bust_gl_present(gl, 64, 64, false, 0, 8, 64, 48);
					read_px(16, 63 - 20, 1, 1, 0x1908, 0x1401, c);
					if (show == 1) {   /* black when made with the effect, a quarter more each frame */
						u32 const level = (u32)(frame + 1) * 64;
						CHECK(c[0] + 1u >= level && c[0] <= level + 1 && c[0] == c[1] && c[1] == c[2], "buffers: %s, frame %d: %d %d %d (want %u)",
							what[show], frame, c[0], c[1], c[2], level);
					}
				}
				if (show == 0) {
					CHECK(c[0] == 0 && c[1] >= 127 && c[1] <= 128 && c[2] == 255, "buffers: %s: %d %d %d (want 0 128 255)", what[show], c[0], c[1], c[2]);
				} else if (show == 2) {
					CHECK(c[0] == 64 && c[1] == 48 && c[2] == 0, "buffers: %s: %d %d %d (want 64 48 0: its size)", what[show], c[0], c[1], c[2]);
				}
			}
			bust_gl_set_effect(gl, NULL, NULL, 0);
			bust_gl_effect const sfx2 = { NULL, NULL, 0, { NULL }, { 0 }, "vec3 fx_screen(vec2 uv) { return fx_inv(uv); }\n",
				1, { "inv" }, { "vec3 fx_buffer(vec2 uv) { return vec3(1.0) - fx_src(uv); }\n" }, { 1.0f }, { 0 }, NULL, NULL };
			CHECK(bust_gl_set_screen_effect(gl, &sfx2, err, sizeof err), "buffers: the screen effect compiles: %s", err);
			bust_gfx_begin(hw, 0x0000ff00u);
			bust_gfx_end(hw);
			bust_gl_present(gl, 64, 64, false, 0, 8, 64, 48);
			u8 c[4];
			read_px(16, 63 - 20, 1, 1, 0x1908, 0x1401, c);
			CHECK(c[0] == 255 && c[1] == 0 && c[2] == 255, "buffers: a screen shader's buffer: %d %d %d (want 255 0 255)", c[0], c[1], c[2]);
			bust_gl_set_screen_effect(gl, NULL, NULL, 0);
			bust_gl_effect const nopost = { "vec3 fx_shade(vec3 c, vec3 s, vec3 t) { return c; }\n", NULL, 0, { NULL }, { 0 }, NULL,
				1, { "x" }, { "vec3 fx_buffer(vec2 uv) { return vec3(0.0); }\n" }, { 1.0f }, { 0 }, NULL, NULL };
			CHECK(!bust_gl_set_effect(gl, &nopost, err, sizeof err) && strstr(err, "post"), "buffers: refused without a post stage (%s)", err);
		}
		bust_gl_effect bad = { NULL, NULL, 0, { NULL }, { 0 }, "vec3 fx_screen(vec2 uv) { return nonsense; }\n", 0, { NULL }, { NULL }, { 0 }, { 0 }, NULL, NULL };
		CHECK(!bust_gl_set_screen_effect(gl, &bad, err, sizeof err) && err[0] && !bust_gl_screen_effect_on(gl), "a broken screen stage is refused");
		bust_gl_set_screen_effect(gl, NULL, NULL, 0);
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(hw);
	}

	/* The debug buttons' answer (app/touch_overlay.h) on the screen layer, a unit a window pixel: its text shows over its
	 * box. A text of rectangles goes into the picture, which the layer's box then covers. */
	{
		void (*read_px)(int, int, int, int, unsigned, unsigned, void *) =
			(void (*)(int, int, int, int, unsigned, unsigned, void *))gl_getproc("glReadPixels");
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		bool const lit[BUST_TOUCH_DEBUG_BUTTONS] = { false };
		char const *const text = "AB";
		int q[4];
		bust_touch_debug_line_rect(text, q);
		bust_gfx_begin(hw, 0x00ffffffu);
		bust_touch_debug_draw(hw, NULL, 64, 64, 1.0f, lit, text);
		bust_gfx_end(hw);
		bust_gl_present(gl, 64, 64, false, 0, 8, 64, 48);
		int box = 0, ink = 0, other = 0;
		for (int y = q[1]; y < q[1] + q[3] && y < 64; y++) {
			for (int x = q[0]; x < q[0] + q[2] && x < 64; x++) {
				u8 c[4];
				read_px(x, 63 - y, 1, 1, 0x1908, 0x1401, c);
				bool const is_box = c[0] == 0x10 && c[1] == 0x10 && c[2] == 0x10, is_ink = c[0] == 0xff && c[1] == 0xff && c[2] == 0x60;
				box += is_box;
				ink += is_ink;
				other += !is_box && !is_ink;
			}
		}
		/* A and B in the 5 x 7 font: 18 and 20 set pixels */
		CHECK(q[1] + q[3] <= 64 && q[0] + q[2] <= 64, "debug line: its box (%d,%d %dx%d) is inside the test's window", q[0], q[1], q[2], q[3]);
		CHECK(ink == 38 && other == 0 && box == q[2] * q[3] - 38, "debug line: %d pixels of text (want 38), %d of the box, %d of neither", ink, box, other);
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(hw);
	}

	/* The flat layer (gfx.h): drawn after the picture is presented, over the picture's rectangle at the window's own
	 * pixels; a read-back of the frame holds it at the frame's resolution. */
	{
		void (*read_px)(int, int, int, int, unsigned, unsigned, void *) =
			(void (*)(int, int, int, int, unsigned, unsigned, void *))gl_getproc("glReadPixels");
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		bust_gfx_set_flat_layer(hw, 64, 48);
		bust_gfx_begin(hw, 0x00ffffffu);
		CHECK(bust_gfx_flat_begin(hw), "flat layer: begins under GL");
		bust_gfx_draw_rect(hw, W / 2, H / 2, W / 2, H / 2, 0x0000ff00u);   /* the lower right quarter of the drawing space */
		bust_poly q;
		bust_poly_quad(&q, 0, H / 2, W / 4, H); bust_poly_flat(&q, 0xff, 0, 0, 0);   /* the lower left eighth */
		bust_gfx_submit(hw, &q);
		bust_gfx_flat_end(hw);
		bust_gfx_end(hw);
		bust_gl_present(gl, 64, 64, false, 0, 8, 64, 48);
		u8 a[4], b[4], c[4], d[4];
		read_px(48, 63 - 44, 1, 1, 0x1908, 0x1401, a);   /* the window's (48, 44) from the top: in the rectangle */
		read_px(8, 63 - 44, 1, 1, 0x1908, 0x1401, b);    /* in the polygon */
		read_px(16, 63 - 20, 1, 1, 0x1908, 0x1401, c);   /* the picture's upper half: the frame */
		read_px(32, 63 - 2, 1, 1, 0x1908, 0x1401, d);    /* the bar above the picture */
		CHECK(a[0] == 0 && a[1] == 255 && a[2] == 0, "flat layer: the rectangle on the window (%d %d %d)", a[0], a[1], a[2]);
		CHECK(b[0] == 255 && b[1] == 0 && b[2] == 0, "flat layer: the polygon on the window (%d %d %d)", b[0], b[1], b[2]);
		CHECK(c[0] == 255 && c[1] == 255 && c[2] == 255, "flat layer: the frame shows where the layer is empty (%d %d %d)", c[0], c[1], c[2]);
		CHECK(d[0] == 0 && d[1] == 0 && d[2] == 0, "flat layer: nothing outside the picture's rectangle (%d %d %d)", d[0], d[1], d[2]);
		u32 const *const fb = bust_gfx_pixels(hw);
		CHECK((fb[(size_t)(H * 3 / 4) * W + W * 3 / 4] & 0xffffffu) == 0x00ff00u && (fb[(size_t)(H * 3 / 4) * W + W / 8] & 0xffffffu) == 0xff0000u
			&& (fb[(size_t)(H / 4) * W + W / 4] & 0xffffffu) == 0xffffffu, "flat layer: a read-back of the frame holds it");
		/* a frame with nothing in the layer leaves none on the window */
		bust_gfx_begin(hw, 0x00ffffffu);
		bust_gfx_end(hw);
		bust_gl_present(gl, 64, 64, false, 0, 8, 64, 48);
		read_px(48, 63 - 44, 1, 1, 0x1908, 0x1401, a);
		CHECK(a[0] == 255 && a[1] == 255 && a[2] == 255, "flat layer: gone with the next frame (%d %d %d)", a[0], a[1], a[2]);
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(hw);
	}

	/* The lettering's edges blended with the picture under the layer (gfx_scene.h letter_check); desktop OpenGL's filters */
	if (bust_gl_filters(gl)) {
		void (*read_px)(int, int, int, int, unsigned, unsigned, void *) =
			(void (*)(int, int, int, int, unsigned, unsigned, void *))gl_getproc("glReadPixels");
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		bust_gfx_set_flat_layer(hw, 64, 48);
		u32 const id = letter_upload(hw);
		for (int scale = 1; scale <= 3; scale += 2) {
			letter_draw(hw, id, scale);
			bust_gl_present(gl, 64, 64, false, 0, 8, 64, 48);
			static u8 rgba[64 * 48][4], px[64 * 48][2];
			read_px(0, 8, 64, 48, 0x1908, 0x1401, rgba);
			for (int i = 0; i < 64 * 48; i++) {
				px[i][0] = rgba[i][0]; px[i][1] = rgba[i][1];
			}
			letter_check((u8 const (*)[2])px, 64, 48, scale > 1, scale > 1 ? "lettering, 3X" : "lettering, unscaled");
		}
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(hw);
	}

	/* The last frame as a texture (BUST_GFX_FRAME_TEXTURE): a quad shows the frame before, eight pixels down and right, over
	 * three frames (the colour target and the last frame's texture change places each frame), as the software
	 * rasteriser's; then frames that show none give the texture up (FRAME_IDLE_FREE) and the next that shows one has it. */
	{
		bust_renderer *const sw = bust_gfx_create(W, H);
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		static u32 const clear[4] = { 0x00ff0000u, 0x000000ffu, 0x0000ff00u, 0x00ffff00u };
		bust_poly q;
		memset(&q, 0, sizeof q);
		q.nverts = 4; q.double_sided = true; q.texture = BUST_GFX_FRAME_TEXTURE;
		q.x[0] = q.x[3] = 8; q.x[1] = q.x[2] = 40; q.y[0] = q.y[1] = 8; q.y[2] = q.y[3] = 40;
		q.u[0] = q.u[3] = 0; q.u[1] = q.u[2] = 32; q.v[0] = q.v[1] = 0; q.v[2] = q.v[3] = 32;
		for (int c = 0; c < 4; c++) {
			q.r[c] = q.g[c] = q.b[c] = 0x80;
		}
		for (int f = 0; f < 4; f++) {
			bust_renderer *const both[2] = { sw, hw };
			/* the first frame's quad is outside the picture: it asks for the frame, there being none to show yet */
			bust_poly p = q;
			if (!f) {
				for (int c = 0; c < 4; c++) {
					p.x[c] += (f32)W;
				}
			}
			for (int k = 0; k < 2; k++) {
				bust_gfx_begin(both[k], clear[f]);
				bust_gfx_submit(both[k], &p);
				bust_gfx_end(both[k]);
			}
			if (!f) {
				continue;
			}
			u32 const *const a = bust_gfx_pixels(sw), *const b = bust_gfx_pixels(hw);
			static int const at[3][2] = { { 12, 12 }, { 36, 36 }, { 60, 20 } };
			for (int k = 0; k < 3; k++) {
				u32 const pa = a[at[k][1] * W + at[k][0]] & 0xffffffu, pb = b[at[k][1] * W + at[k][0]] & 0xffffffu;
				CHECK(pa == pb, "last frame %d at (%d, %d): sw %06x gl %06x", f, at[k][0], at[k][1], pa, pb);
			}
			CHECK((b[12 * W + 12] & 0xffffffu) == (clear[f - 1] & 0xffffffu), "last frame %d: the quad shows the frame before (%06x)", f, b[12 * W + 12] & 0xffffffu);
		}
		for (int f = 0; f < 125; f++) {
			bust_gfx_begin(hw, clear[f & 3]); bust_gfx_end(hw);
		}
		bust_gfx_begin(hw, clear[0]);
		bust_gfx_submit(hw, &q);
		bust_gfx_end(hw);
		u32 const *b = bust_gfx_pixels(hw);
		CHECK((b[12 * W + 12] & 0xffffffu) == (clear[124 & 3] & 0xffffffu), "last frame after idle frames: the quad shows the frame before (%06x)",
			b[12 * W + 12] & 0xffffffu);
		CHECK((b[20 * W + 60] & 0xffffffu) == (clear[0] & 0xffffffu), "last frame after idle frames: the rest is this frame's (%06x)", b[20 * W + 60] & 0xffffffu);
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(sw);
		bust_gfx_destroy(hw);
	}

	/* The painter's order through the depth buffer (gfx_gl.c draw_ordered, as test_gfx_vk.c's check of gfx_vk.c's): a
	 * polygon is drawn by the kinds of texel it spans (bust_gpu_texels), and the picture is the software rasteriser's. A
	 * 16 x 16 texture, as 4-bit art (indices 1 to 4) and as 8-bit art (17 to 20): columns 0 to 7 opaque, 8 to 11 with
	 * the STP bit, 12 to 15 transparent in its top half and opaque below; a second palette row swaps the first two kinds.
	 * Where the back end orders: OpenGL ES 3.0, or any but ES 2.0 under BUST_GL_ORDER=1. */
	char const *const order_env = getenv("BUST_GL_ORDER");
	bool const ordering = !bust_gl_is_es2(gl) && (order_env && *order_env ? order_env[0] == '1' : bust_gl_is_es(gl));
	for (int wide = 0; wide < 2 && ordering; wide++) {
		bust_renderer *const sw = bust_gfx_create(W, H);
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_gl(hw, gl);
		u8 const base = wide ? 16 : 0;
		u32 id[2];
		for (int k = 0; k < 2; k++) {
			bust_texture t;
			memset(&t, 0, sizeof t);
			t.w = t.h = 16;
			t.index = calloc(256, 1);
			t.clut_count = 2;
			t.clut = calloc(512, sizeof(u16));
			for (int y = 0; y < 16; y++) {
				for (int x = 0; x < 16; x++) {
					t.index[y * 16 + x] = (u8)(base + (x < 8 ? 1 : x < 12 ? 2 : y < 8 ? 3 : 4));
				}
			}
			t.clut[base + 1] = 0x001f; t.clut[base + 2] = 0x83e0; t.clut[base + 3] = 0x0000; t.clut[base + 4] = 0x7c00;
			t.clut[256 + base + 1] = 0x801f; t.clut[256 + base + 2] = 0x03e0; t.clut[256 + base + 3] = 0x0000; t.clut[256 + base + 4] = 0x7c00;
			id[k] = bust_gfx_upload_texture(k ? hw : sw, &t);
			free(t.index); free(t.clut);
		}
		CHECK(id[0] && id[0] == id[1], "texel kinds: the texture is uploaded (%u, %u)", id[0], id[1]);
		int const C = BUST_TEXELS_CLEAR, O = BUST_TEXELS_OPAQUE, S = BUST_TEXELS_STP;
		static int const box[8][4] = { { 0, 7, 0, 15 }, { 8, 11, 0, 15 }, { 12, 15, 0, 7 }, { 12, 15, 8, 15 }, { 4, 9, 0, 3 }, { 0, 15, 0, 15 },
			{ -1, 3, 0, 3 }, { 0, 3, 12, 16 } };   /* the last two reach past an edge: the texture wraps, the far edge's cells count */
		int const want[2][8] = { { O, S, C, O, O | S, C | O | S, C | O, O }, { S, O, C, O, O | S, C | O | S, C | S, S } };
		for (int row = 0; row < 2; row++) {
			for (int b = 0; b < 8; b++) {
				int const got = bust_gpu_texels(bust_gl_base(gl), id[1], row, box[b][0], box[b][2], box[b][1], box[b][3]);
				CHECK(got == want[row][b], "texel kinds (%s art): row %d, u %d..%d v %d..%d: %d (want %d)", wide ? "8-bit" : "4-bit", row,
					box[b][0], box[b][1], box[b][2], box[b][3], got, want[row][b]);
			}
		}
		/* the picture: polygons of every kind over one another, unblended and with each blend, in both palette rows. Far
		 * to near: an opaque ground, a quad with transparent texels, an STP one, a flat blended one, one spanning it all */
		for (int pass = 0; pass < 2; pass++) {
			bust_renderer *const both[2] = { sw, hw };
			for (int k = 0; k < 2; k++) {
				bust_renderer *const r = both[k];
				bust_gfx_begin(r, 0x00203040u);
				static int const blends[5] = { 0, 1, 2, 3, 5 };
				for (int m = 0; m < 5; m++) {
					int const x0 = 2 + m * 25, row = (m + pass) & 1;
					for (int layer = 0; layer < 5; layer++) {
						bust_poly q = quad(x0 + layer * 2, 4 + layer * 14, x0 + 22 + layer * 2 - (layer == 4 ? 6 : 0), 30 + layer * 14, (u32)(5000 - layer * 100));
						static int const uv[5][4] = { { 0, 8, 8, 16 }, { 12, 16, 0, 8 }, { 8, 12, 0, 16 }, { 0, 0, 0, 0 }, { 0, 16, 0, 16 } };
						if (layer != 3) {
							q.texture = id[k];
							q.clut_row = (u32)row;
							for (int i = 0; i < 4; i++) {
								q.u[i] = (s16)(i == 1 || i == 2 ? uv[layer][1] : uv[layer][0]);
								q.v[i] = (s16)(i >= 2 ? uv[layer][3] : uv[layer][2]);
							}
						} else {
							for (int i = 0; i < 4; i++) {
								q.r[i] = 200; q.g[i] = 60; q.b[i] = 20;
							}
						}
						q.blend = (bust_blend)(layer == 0 ? 0 : layer == 3 && !blends[m] ? 1 : blends[m]);
						bust_gfx_submit(r, &q);
					}
				}
				bust_gfx_end(r);
			}
			CHECK(bust_gl_frame_ordered(gl), "texel kinds (%s art), pass %d: the frame is ordered", wide ? "8-bit" : "4-bit", pass);
			u32 const *const a = bust_gfx_pixels(sw), *const b = bust_gfx_pixels(hw);
			int bad = 0, worst = 0, at = -1;
			for (int i = 0; i < W * H; i++) {
				int d = 0;
				for (int sh = 0; sh <= 16; sh += 8) {
					int const x = abs((int)((a[i] >> sh) & 0xff) - (int)((b[i] >> sh) & 0xff));
					if (x > d) {
						d = x;
					}
				}
				if (d > worst) {
					worst = d; at = i;
				}
				if (d > 12) {
					bad++;
				}
			}
			printf("  texel kinds (%s art), pass %d: %d of %d pixels differ by more than 12 (worst %d)\n", wide ? "8-bit" : "4-bit", pass, bad, W * H, worst);
			CHECK(bad == 0, "texel kinds (%s art), pass %d: %d pixels differ from the software rasteriser (worst %d at %d, %d: %06x, %06x)",
				wide ? "8-bit" : "4-bit", pass, bad, worst, at % W, at / W, at >= 0 ? a[at] & 0xffffff : 0, at >= 0 ? b[at] & 0xffffff : 0);
		}
		/* a palette row whose entries change kind changes the answers; one that only changes colours does not */
		u32 const ver = bust_gpu_texels_version(bust_gl_base(gl), id[1]);
		u16 rowpx[256];
		CHECK(bust_gfx_texture_clut_row(hw, id[1], 0, rowpx, 256), "texel kinds: the palette row is read");
		rowpx[base + 4] = 0x7fff;
		bust_gfx_texture_set_clut_row(hw, id[1], 0, rowpx, 256);
		CHECK(bust_gpu_texels_version(bust_gl_base(gl), id[1]) == ver, "texel kinds: a colour that stays opaque changes nothing");
		rowpx[base + 4] = 0x0000;
		bust_gfx_texture_set_clut_row(hw, id[1], 0, rowpx, 256);
		CHECK(bust_gpu_texels_version(bust_gl_base(gl), id[1]) != ver, "texel kinds: a colour that turns transparent is a change");
		CHECK(bust_gpu_texels(bust_gl_base(gl), id[1], 0, 12, 8, 15, 15) == C, "texel kinds: and the cell is transparent now (%d)", bust_gpu_texels(bust_gl_base(gl), id[1], 0, 12, 8, 15, 15));
		bust_gfx_attach_gl(hw, NULL);
		bust_gfx_destroy(sw);
		bust_gfx_destroy(hw);
	}

	/* A resize keeps working. */
	bust_gl_resize(gl, 64, 48);
	bust_gl_resize(gl, W, H);

	bust_gl_destroy(gl);
	SDL_GL_DestroyContext(ctx);
	SDL_DestroyWindow(win);
	SDL_Quit();
	if (failures) {
		printf("test_gfx_gl: %d failure(s)\n", failures); return 1;
	}
	printf("test_gfx_gl: ok\n");
	return 0;
}

