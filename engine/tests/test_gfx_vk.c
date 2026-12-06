/* test_gfx_vk.c — the Vulkan back end against the software rasteriser, on test_gfx_gl.c's scene (gfx_scene.h).
 *
 * Built with VULKAN=1; without it, or with no Vulkan 1.3 device (libvulkan through SDL), it skips. Off screen: the
 * frames are read back from the back end's image. BUST_VK_DEVICE picks the device by index. */
#include <stdio.h>
#ifdef BUST_VULKAN
#include "../src/gfx/gfx_vk.h"
#include "gfx_scene.h"
#include "vk_loader.h"
#endif

int main(void)
{
#ifndef BUST_VULKAN
	printf("test_gfx_vk: SKIP (built without VULKAN=1)\n");
	return 0;
#else
	bust_vk_getproc const gipa = test_vk_getproc();
	if (!gipa) {
		printf("test_gfx_vk: SKIP (no libvulkan)\n"); return 0;
	}
	char err[256] = "";
	bust_vk *vk = bust_vk_create(gipa, NULL, 0, W, H, err, sizeof err);
	if (!vk) {
		printf("test_gfx_vk: SKIP (%s)\n", err); return 0;
	}
	printf("vk: %s\n", bust_vk_device_name(vk));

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
		bust_gfx_attach_vk(hw, vk);   /* the texture after the attach */
		CHECK(bust_gfx_upload_tim(hw, tim, sizeof(tim)) == 1, "vk upload");
		draw_scene(sw);
		draw_scene(hw);
		compare(mode ? (ps1 ? "depth buffer + 15-bit colour" : "depth buffer")
				: (ps1 ? "painter's sort + 15-bit colour" : "painter's sort"), sw, hw);
		bust_gfx_attach_vk(hw, NULL);
		bust_gfx_destroy(sw);
		bust_gfx_destroy(hw);
	}

	/* the STP bit: a textured semi-transparent quad blends only the STP-set texels */
	{
		bust_renderer *const sw = bust_gfx_create(W, H);
		bust_renderer *const hw = bust_gfx_create(W, H);
		CHECK(upload_stp(sw) == 1 && upload_stp(hw) == 1, "STP upload");
		bust_gfx_attach_vk(hw, vk);   /* the texture before the attach: the attach sends it */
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
				CHECK(d <= 2, "STP quad %d texel %d: sw %06x vk %06x", m, col, pa, pb);
			}
		}
		CHECK((b[22 * W + 13] & 0xffffff) == 0xff0000u, "STP clear texel opaque in vk: %06x", b[22 * W + 13] & 0xffffff);
		bust_gfx_attach_vk(hw, NULL);
		bust_gfx_destroy(sw);
		bust_gfx_destroy(hw);
	}

	/* The scene's depth (gfx.h BUST_DEPTH_SCENE). */
	{
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_vk(hw, vk);
		scene_depth_check(hw, "the scene's depth");
		bust_gfx_attach_vk(hw, NULL);
		bust_gfx_destroy(hw);
	}

	/* the atlas: a texture with no room has its own and draws the same; a repack after frees; a palette row and a block
	 * rewritten in place */
	{
		bust_renderer *const sw = bust_gfx_create(W, H);
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_vk(hw, vk);
		CHECK(bust_gfx_upload_tim(sw, tim, sizeof(tim)) == 1, "atlas: software upload");
		u32 fill[8];
		for (int i = 0; i < 8; i++) {
			bust_texture t;
			memset(&t, 0, sizeof t);
			t.w = 2048; t.h = 1024; t.clut_count = 1;
			t.index = calloc((size_t)t.w * t.h, 1);
			t.clut = calloc(256, sizeof(u16));
			fill[i] = bust_gfx_upload_texture(hw, &t);
			CHECK(fill[i] != 0, "atlas: filler %d", i);
		}
		u32 const id = bust_gfx_upload_tim(hw, tim, sizeof(tim));
		CHECK(id != 0, "atlas: vk upload after the fillers");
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
		scene_tex = 1;
		bust_gfx_attach_vk(hw, NULL);
		bust_gfx_destroy(sw);
		bust_gfx_destroy(hw);
	}

	/* The last frame as a texture (BUST_GFX_FRAME_TEXTURE): a quad shows the frame before, eight pixels down and right, over
	 * three frames (the colour target and the last frame's image change places each frame), as the software rasteriser's.
	 * The first frame's quad is outside the picture: it asks for the frame and shows nothing of a frame that is not there. */
	{
		bust_renderer *const sw = bust_gfx_create(W, H);
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_vk(hw, vk);
		static u32 const clear[4] = { 0x00ff0000u, 0x000000ffu, 0x0000ff00u, 0x00ffff00u };
		for (int f = 0; f < 4; f++) {
			bust_renderer *const both[2] = { sw, hw };
			f32 const x0 = f ? 8.0f : (f32)W + 8.0f;
			for (int k = 0; k < 2; k++) {
				bust_poly q;
				memset(&q, 0, sizeof q);
				q.nverts = 4; q.double_sided = true; q.texture = BUST_GFX_FRAME_TEXTURE;
				q.x[0] = q.x[3] = x0; q.x[1] = q.x[2] = x0 + 32; q.y[0] = q.y[1] = 8; q.y[2] = q.y[3] = 40;
				q.u[0] = q.u[3] = 0; q.u[1] = q.u[2] = 32; q.v[0] = q.v[1] = 0; q.v[2] = q.v[3] = 32;
				for (int c = 0; c < 4; c++) {
					q.r[c] = q.g[c] = q.b[c] = 0x80;
				}
				bust_gfx_begin(both[k], clear[f]);
				bust_gfx_submit(both[k], &q);
				bust_gfx_end(both[k]);
			}
			if (!f) {
				continue;
			}
			u32 const *a = bust_gfx_pixels(sw), *const b = bust_gfx_pixels(hw);
			/* in the quad over the frame before's clear, in it over that frame's own quad, and outside it */
			static int const at[3][2] = { { 12, 12 }, { 36, 36 }, { 60, 20 } };
			for (int k = 0; k < 3; k++) {
				u32 const pa = a[at[k][1] * W + at[k][0]] & 0xffffffu, pb = b[at[k][1] * W + at[k][0]] & 0xffffffu;
				CHECK(pa == pb, "last frame %d at (%d, %d): sw %06x vk %06x", f, at[k][0], at[k][1], pa, pb);
			}
			CHECK((b[12 * W + 12] & 0xffffffu) == (clear[f - 1] & 0xffffffu), "last frame %d: the quad shows the frame before (%06x)", f, b[12 * W + 12] & 0xffffffu);
			CHECK((b[20 * W + 60] & 0xffffffu) == (clear[f] & 0xffffffu), "last frame %d: the rest is this frame's (%06x)", f, b[20 * W + 60] & 0xffffffu);
		}
		/* frames that show no last frame give its image up (FRAME_IDLE_FREE); the next that shows one has it again */
		for (int f = 0; f < 125; f++) {
			bust_gfx_begin(hw, clear[f & 3]); bust_gfx_end(hw);
		}
		{
			bust_poly q;
			memset(&q, 0, sizeof q);
			q.nverts = 4; q.double_sided = true; q.texture = BUST_GFX_FRAME_TEXTURE;
			q.x[0] = q.x[3] = 8; q.x[1] = q.x[2] = 40; q.y[0] = q.y[1] = 8; q.y[2] = q.y[3] = 40;
			q.u[0] = q.u[3] = 0; q.u[1] = q.u[2] = 32; q.v[0] = q.v[1] = 0; q.v[2] = q.v[3] = 32;
			for (int c = 0; c < 4; c++) {
				q.r[c] = q.g[c] = q.b[c] = 0x80;
			}
			bust_gfx_begin(hw, clear[0]);
			bust_gfx_submit(hw, &q);
			bust_gfx_end(hw);
			u32 const *b = bust_gfx_pixels(hw);
			CHECK((b[12 * W + 12] & 0xffffffu) == (clear[124 & 3] & 0xffffffu), "last frame after idle frames: the quad shows the frame before (%06x)",
				b[12 * W + 12] & 0xffffffu);
			CHECK((b[20 * W + 60] & 0xffffffu) == (clear[0] & 0xffffffu), "last frame after idle frames: the rest is this frame's (%06x)", b[20 * W + 60] & 0xffffffu);
		}
		bust_gfx_attach_vk(hw, NULL);
		bust_gfx_destroy(sw);
		bust_gfx_destroy(hw);
	}

	/* The painter's order through the depth buffer (gfx_vk.c draw_ordered): a polygon is drawn by the kinds of texel it
	 * spans (bust_gpu_texels), and the picture is the software rasteriser's. A 16 x 16 texture, as 4-bit art (indices 1 to
	 * 4) and as 8-bit art (17 to 20): columns 0 to 7 opaque, 8 to 11 with the STP bit, 12 to 15 transparent in its top
	 * half and opaque below; a second palette row swaps the first two kinds. */
	for (int wide = 0; wide < 2; wide++) {
		bust_renderer *const sw = bust_gfx_create(W, H);
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_vk(hw, vk);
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
			{ -1, 3, 0, 3 }, { 0, 3, 12, 16 } };   /* the last two reach past an edge: the texture wraps, every texel counts */
		int const want[2][8] = { { O, S, C, O, O | S, C | O | S, C | O | S, C | O | S }, { S, O, C, O, O | S, C | O | S, C | O | S, C | O | S } };
		for (int row = 0; row < 2; row++) {
			for (int b = 0; b < 8; b++) {
				int const got = bust_gpu_texels(bust_vk_base(vk), id[1], row, box[b][0], box[b][2], box[b][1], box[b][3]);
				CHECK(got == want[row][b], "texel kinds (%s art): row %d, u %d..%d v %d..%d: %d (want %d)", wide ? "8-bit" : "4-bit", row,
					box[b][0], box[b][1], box[b][2], box[b][3], got, want[row][b]);
			}
		}
		CHECK(bust_gpu_texels(bust_vk_base(vk), 0, 0, 0, 0, 3, 3) == (C | O | S) && bust_gpu_texels(bust_vk_base(vk), id[1], 2, 0, 0, 3, 3) == (C | O | S),
			"texel kinds: no texture, or a row it does not have, is every kind");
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
			u32 const *a = bust_gfx_pixels(sw), *const b = bust_gfx_pixels(hw);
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
		u32 const ver = bust_gpu_texels_version(bust_vk_base(vk), id[1]);
		u16 rowpx[256];
		CHECK(bust_gfx_texture_clut_row(hw, id[1], 0, rowpx, 256), "texel kinds: the palette row is read");
		rowpx[base + 4] = 0x7fff;
		bust_gfx_texture_set_clut_row(hw, id[1], 0, rowpx, 256);
		CHECK(bust_gpu_texels_version(bust_vk_base(vk), id[1]) == ver, "texel kinds: a colour that stays opaque changes nothing");
		rowpx[base + 4] = 0x0000;
		bust_gfx_texture_set_clut_row(hw, id[1], 0, rowpx, 256);
		CHECK(bust_gpu_texels_version(bust_vk_base(vk), id[1]) != ver, "texel kinds: a colour that turns transparent is a change");
		CHECK(bust_gpu_texels(bust_vk_base(vk), id[1], 0, 12, 8, 15, 15) == C, "texel kinds: and the cell is transparent now (%d)", bust_gpu_texels(bust_vk_base(vk), id[1], 0, 12, 8, 15, 15));
		bust_gfx_attach_vk(hw, NULL);
		bust_gfx_destroy(sw);
		bust_gfx_destroy(hw);
	}

	/* The flat layer (gfx.h): off screen there is no window to draw it on, so the check is the read-back, which draws the
	 * layer into the frame at the frame's resolution; a frame with nothing in the layer has none. */
	{
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_vk(hw, vk);
		bust_gfx_set_flat_layer(hw, 2 * W, 2 * H);
		bust_gfx_begin(hw, 0x00ffffffu);
		CHECK(bust_gfx_flat_begin(hw), "flat layer: begins under Vulkan");
		bust_gfx_draw_rect(hw, W / 2, H / 2, W / 2, H / 2, 0x0000ff00u);
		bust_poly q;
		bust_poly_quad(&q, 0, H / 2, W / 4, H); bust_poly_flat(&q, 0xff, 0, 0, 0);
		bust_gfx_submit(hw, &q);
		bust_gfx_flat_end(hw);
		bust_gfx_end(hw);
		bust_gfx_draw_rect(hw, 0, 0, 4, 4, 0x000000ffu);   /* after the end: over the layer */
		u32 const *fb = bust_gfx_pixels(hw);
		CHECK((fb[(size_t)(H * 3 / 4) * W + W * 3 / 4] & 0xffffffu) == 0x00ff00u, "flat layer: the rectangle is in the frame read back (%06x)",
			fb[(size_t)(H * 3 / 4) * W + W * 3 / 4] & 0xffffffu);
		CHECK((fb[(size_t)(H * 3 / 4) * W + W / 8] & 0xffffffu) == 0xff0000u, "flat layer: the polygon too (%06x)", fb[(size_t)(H * 3 / 4) * W + W / 8] & 0xffffffu);
		CHECK((fb[(size_t)(H / 4) * W + W / 4] & 0xffffffu) == 0xffffffu, "flat layer: the frame shows where the layer is empty");
		CHECK((fb[(size_t)1 * W + 1] & 0xffffffu) == 0x0000ffu, "flat layer: a rectangle after the end is there as well (%06x)", fb[(size_t)1 * W + 1] & 0xffffffu);
		bust_gfx_begin(hw, 0x00ffffffu);
		bust_gfx_end(hw);
		fb = bust_gfx_pixels(hw);
		CHECK((fb[(size_t)(H * 3 / 4) * W + W * 3 / 4] & 0xffffffu) == 0xffffffu, "flat layer: gone with the next frame");
		bust_gfx_attach_vk(hw, NULL);
		bust_gfx_destroy(hw);
	}

	/* Shader effects (bust_vk_set_effect, bust_vk_set_screen_effect), from the SPIR-V builds of tests/shaders/vkfx_*.lua
	 * (tools/vk_effect.py), as test_gfx_gl.c's: the shade stage colours the scene's quad alone and follows its parameter;
	 * read from what a present draws (bust_vk_present_read, a 64 x 64 window with the picture at 0, 8, 64 x 48): a scene
	 * shader's post stage works on the frame and leaves the flat layer, a screen shader works on both, nothing is drawn
	 * outside the picture. */
	{
		static u32 *spv[2][3];
		static size_t words[2][3];
		static char const *const files[2] = { "tests/shaders/vkfx_scene.spv", "tests/shaders/vkfx_screen.spv" };
		bool have = true;
		for (int e = 0; e < 2; e++) {
			FILE *f = fopen(files[e], "rb");
			static u8 buf[1 << 16];
			size_t const n = f ? fread(buf, 1, sizeof buf, f) : 0;
			if (f) {
				fclose(f);
			}
			if (n < 16 || rd32(buf) != 0x58464742u) {
				have = false; continue;
			}
			size_t at = 16 + 32 * (size_t)rd32(buf + 8);
			for (u32 st = 0; st < rd32(buf + 12); st++) {
				if (at + 12 > n) {
					break;
				}
				u32 const kind = rd32(buf + at), nw = rd32(buf + at + 8);
				at += 12;
				if (kind > 2 || at + 4 * (size_t)nw > n) {
					break;
				}
				spv[e][kind] = malloc((size_t)nw * 4);
				for (u32 w = 0; w < nw; w++) {
					spv[e][kind][w] = rd32(buf + at + 4 * (size_t)w);
				}
				words[e][kind] = nw;
				at += 4 * (size_t)nw;
			}
		}
		CHECK(have && spv[0][0] && spv[0][1] && spv[1][2], "the test effects' Vulkan builds are there (run from engine/)");
		if (have && spv[0][0] && spv[0][1] && spv[1][2]) {
			bust_renderer *const hw = bust_gfx_create(W, H);
			bust_gfx_attach_vk(hw, vk);
			bust_vk_effect scene = { spv[0][0], spv[0][1], NULL, words[0][0], words[0][1], 0, 1, { 200.0f } };
			bust_vk_effect screen = { NULL, NULL, spv[1][2], 0, 0, words[1][2], 1, { 1.0f } };
			CHECK(bust_vk_set_effect(vk, &scene, err, sizeof err), "the scene shader loads: %s", err);
			CHECK(bust_vk_effect_on(vk), "the effect is on");
			for (int pass = 0; pass < 2; pass++) {
				if (pass == 1) {
					f32 const v = 90.0f; bust_vk_set_effect_params(vk, &v, 1);
				}
				bust_gfx_begin(hw, 0);
				bust_poly a = quad(4, 4, 40, 40, 100), b = quad(60, 4, 100, 40, 100);
				bust_gfx_set_scene(hw, true);
				bust_gfx_submit(hw, &a);
				bust_gfx_set_scene(hw, false);
				bust_gfx_submit(hw, &b);
				bust_gfx_end(hw);
				u32 const *const px = bust_gfx_pixels(hw);
				u32 const in = px[20 * W + 20] & 0xffffff, out = px[20 * W + 80] & 0xffffff;
				u32 const want = ((u32)(pass ? 90 : 200) << 16) | (7u << 8);
				CHECK(in == want, "effects: pass %d: the scene's quad is the shade's colour (%06x, want %06x)", pass, in, want);
				CHECK(out == 0x808080u, "effects: pass %d: the other quad is untouched (%06x)", pass, out);
			}
			u32 const junk = 0x12345678u;
			bust_vk_effect bad = { &junk, NULL, NULL, 1, 0, 0, 0, { 0 } };
			CHECK(!bust_vk_set_effect(vk, &bad, err, sizeof err) && err[0], "effects: words that are not SPIR-V are refused");
			CHECK(!bust_vk_effect_on(vk), "effects: the plain shaders are back after a refusal");
			bust_gfx_begin(hw, 0);
			bust_poly a = quad(4, 4, 40, 40, 100);
			bust_gfx_set_scene(hw, true);
			bust_gfx_submit(hw, &a);
			bust_gfx_set_scene(hw, false);
			bust_gfx_end(hw);
			CHECK((bust_gfx_pixels(hw)[20 * W + 20] & 0xffffff) == 0x808080u, "effects: none: the plain colour");

			bust_gfx_set_flat_layer(hw, 64, 48);
			static u32 const want[4][2] = {
				{ 0xffffffu, 0x00ff00u },   /* no effect: the white frame, the layer's green rectangle */
				{ 0xff0000u, 0x00ff00u },   /* the scene shader's post: the frame alone turned red */
				{ 0xffffffu, 0x00ff00u },   /* the screen shader: red and blue swapped (white and green stay) */
				{ 0x0000ffu, 0x00ff00u },   /* both: the red frame turned blue, the layer still green */
			};
			static u32 win[64 * 64];
			for (int m = 0; m < 4; m++) {
				CHECK(bust_vk_set_effect(vk, m & 1 ? &scene : NULL, err, sizeof err), "the scene shader loads: %s", err);
				CHECK(bust_vk_set_screen_effect(vk, m & 2 ? &screen : NULL, err, sizeof err), "the screen shader loads: %s", err);
				CHECK(bust_vk_screen_effect_on(vk) == ((m & 2) != 0), "effects %d: the screen shader is %s", m, m & 2 ? "on" : "off");
				bust_gfx_begin(hw, 0x00ffffffu);
				bust_gfx_flat_begin(hw);
				bust_gfx_draw_rect(hw, W / 2, H / 2, W / 2, H / 2, 0x0000ff00u);
				bust_gfx_flat_end(hw);
				bust_gfx_end(hw);
				memset(win, 0x55, sizeof win);
				CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 8, 64, 48, win), "effects %d: the present is read", m);
				u32 const fr = win[20 * 64 + 16] & 0xffffff, ly = win[44 * 64 + 48] & 0xffffff, bar = win[2 * 64 + 32] & 0xffffff;
				CHECK(fr == want[m][0], "effects %d: the frame is %06x (want %06x)", m, fr, want[m][0]);
				CHECK(ly == want[m][1], "effects %d: the layer is %06x (want %06x)", m, ly, want[m][1]);
				CHECK(bar == 0, "effects %d: black outside the picture (%06x)", m, bar);
			}
			/* the screen shader does reach the layer: a red rectangle comes out blue, half as bright at its parameter 0.5 */
			f32 const half = 0.5f;
			bust_vk_set_effect(vk, NULL, NULL, 0);
			bust_vk_set_screen_effect_params(vk, &half, 1);
			bust_gfx_begin(hw, 0x00ffffffu);
			bust_gfx_flat_begin(hw);
			bust_gfx_draw_rect(hw, W / 2, H / 2, W / 2, H / 2, 0x00ff0000u);
			bust_gfx_flat_end(hw);
			bust_gfx_end(hw);
			CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 8, 64, 48, win), "effects: the present is read");
			u32 const ly = win[44 * 64 + 48];
			CHECK((ly >> 16 & 0xff) == 0 && (ly >> 8 & 0xff) == 0 && (ly & 0xff) >= 127 && (ly & 0xff) <= 128,
				"effects: the screen shader works on the layer: a red rectangle is half blue (%06x)", ly & 0xffffff);
			bust_vk_set_screen_effect(vk, NULL, NULL, 0);
			/* no effect: the layer on the window itself, at the window's pixels */
			bust_gfx_begin(hw, 0x00ffffffu);
			bust_gfx_flat_begin(hw);
			bust_gfx_draw_rect(hw, W / 2, H / 2, W / 2, H / 2, 0x0000ff00u);
			bust_gfx_flat_end(hw);
			bust_gfx_end(hw);
			CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 8, 64, 48, win), "the present is read");
			CHECK((win[31 * 64 + 31] & 0xffffff) == 0xffffffu && (win[32 * 64 + 32] & 0xffffff) == 0x00ff00u,
				"the flat layer on the window: its rectangle begins at the picture's middle (%06x, %06x)", win[31 * 64 + 31] & 0xffffff, win[32 * 64 + 32] & 0xffffff);

			/* A swapchain whose images lie on their side (a phone's panel, 1 to 3 quarter turns): the present draws the picture
			 * and the layer turned in one rendering, and read back upright that is the upright present pixel for pixel, at 2:1
			 * with either filter, without a layer (the upright one then the blit) and with one at odd places. In a textured
			 * polygon a texel edge on a pixel's centre (every one at 2.5 pixels a texel) is a tie the rounding of the
			 * interpolation settles, upright as turned: there a pixel may take a neighbour's texel instead (a diagonal one where
			 * both coordinates tie; the picture under it for a transparent one). */
			static u32 tu[64 * 64], under[2][64 * 64];   /* under: the picture alone, upright (a transparent texel's pixel) */
			u32 const tid = bust_gfx_upload_tim(hw, tim, sizeof(tim));
			CHECK(tid != 0, "turned: the texture is uploaded");
			for (int layer = 0; layer < 2; layer++) {
				bust_gfx_begin(hw, 0x00203040u);
				bust_poly g = quad(3, 5, 117, 90, 100);
				for (int i = 0; i < 4; i++) {
					g.r[i] = (u8)(40 * i + 20); g.g[i] = (u8)(250 - 60 * i); g.b[i] = (u8)(i & 1 ? 230 : 10);
				}
				bust_gfx_submit(hw, &g);
				bust_poly const line = quad(61, 10, 62, 80, 50);
				bust_gfx_submit(hw, &line);
				if (layer) {
					bust_gfx_flat_begin(hw);
					bust_gfx_draw_rect(hw, 7, 9, 33, 21, 0x00ff8000u);
					bust_poly t;
					bust_poly_quad(&t, 71, 13, 101, 77); bust_poly_flat(&t, 0x10, 0xe0, 0x90, 0);
					bust_gfx_submit(hw, &t);
					/* textured, 1.7 and 2.5 output pixels a texel (the HUD's art at the window's pixels) */
					for (int k = 0; k < 2; k++) {
						bust_poly front = k ? quad(10, 58, 60, 92, 0) : quad(40, 20, 74, 54, 0);
						front.texture = tid;
						front.clut_row = (u32)k;
						for (int i = 0; i < 4; i++) {
							front.u[i] = (s16)((i == 1 || i == 2) ? 10 : 0);
							front.v[i] = (s16)((i >= 2) ? (k ? 7 : 10) : 0);
							front.r[i] = front.g[i] = front.b[i] = 128;
						}
						bust_gfx_submit(hw, &front);
					}
					bust_gfx_flat_end(hw);
				}
				bust_gfx_end(hw);
				for (int lin = 0; lin < 2; lin++) {
					CHECK(bust_vk_present_read(vk, 64, 64, lin, 0, 8, 64, 48, win), "turned: the upright present is read");
					if (!layer) {
						memcpy(under[lin], win, sizeof win);
					}
					for (int turns = 1; turns < 4; turns++) {
						memset(tu, 0x55, sizeof tu);
						CHECK(bust_vk_present_read_turned(vk, turns, 64, 64, lin, 0, 8, 64, 48, tu), "turned: the present at %d turns is read", turns);
						int diff = 0, first = -1, ties = 0;
						for (int i = 0; i < 64 * 64; i++) {
							if (!((win[i] ^ tu[i]) & 0xffffff)) {
								continue;
							}
							/* the textured polygons' pixels (20..37, 18..35 and 5..30, 37..54): a tie, the texel of a neighbour */
							int const x = i % 64, y = i / 64;
							bool const textured = layer && ((x >= 20 && x < 37 && y >= 18 && y < 35) || (x >= 5 && x < 30 && y >= 37 && y < 54));
							bool tie = textured && !((under[lin][i] ^ tu[i]) & 0xffffff);   /* a transparent texel */
							for (int d = 0; d < 9 && textured; d++) {   /* both coordinates at a tie: the diagonal one */
								int const nx = x + d % 3 - 1, ny = y + d / 3 - 1;
								if (nx >= 0 && nx < 64 && ny >= 0 && ny < 64 && !((win[ny * 64 + nx] ^ tu[i]) & 0xffffff)) {
									tie = true;
								}
							}
							if (tie) {
								ties++; continue;
							}
							diff++;
							if (first < 0) {
								first = i;
							}
						}
						CHECK(diff == 0, "turned: layer %d, filter %d, %d turns: %d pixels differ from upright (first at %d, %d: %06x, %06x)",
							layer, lin, turns, diff, first % 64, first / 64, first >= 0 ? win[first] & 0xffffff : 0, first >= 0 ? tu[first] & 0xffffff : 0);
						CHECK(ties <= 80, "turned: layer %d, filter %d, %d turns: %d ties in the textured polygons", layer, lin, turns, ties);
					}
				}
			}

			/* A polygon that shows the last frame gets that frame's layer where it samples it: the next begin bakes the layer
			 * into the last frame in that box alone (a tile-based GPU then loads and stores that part). */
			for (int f = 0; f < 2; f++) {
				bust_gfx_begin(hw, 0x00ffffffu);
				if (!f) {
					bust_gfx_flat_begin(hw);
					bust_gfx_draw_rect(hw, 0, 0, W, H, 0x0000ff00u);
					bust_gfx_flat_end(hw);
				}
				bust_poly q;
				memset(&q, 0, sizeof q);
				q.nverts = 4; q.double_sided = true; q.texture = BUST_GFX_FRAME_TEXTURE;
				q.x[0] = q.x[3] = 80; q.x[1] = q.x[2] = 112; q.y[0] = q.y[1] = 40; q.y[2] = q.y[3] = 72;
				q.u[0] = q.u[3] = 8; q.u[1] = q.u[2] = 40; q.v[0] = q.v[1] = 8; q.v[2] = q.v[3] = 40;
				for (int c = 0; c < 4; c++) {
					q.r[c] = q.g[c] = q.b[c] = 0x80;
				}
				bust_gfx_submit(hw, &q);
				bust_gfx_end(hw);
			}
			u32 const seen = bust_gfx_pixels(hw)[56 * W + 96] & 0xffffffu;
			CHECK(seen == 0x00ff00u, "last frame's layer: the polygon showing the last frame shows its layer (%06x)", seen);
			bust_gfx_attach_vk(hw, NULL);
			bust_gfx_destroy(hw);
		}
		for (int e = 0; e < 2; e++) {
			for (int k = 0; k < 3; k++) {
				free(spv[e][k]);
			}
		}
	}

	/* a resize keeps working */
	bust_vk_resize(vk, 64, 48);
	bust_vk_resize(vk, W, H);
	bust_vk_destroy(vk);
	if (failures) {
		printf("test_gfx_vk: %d failure(s)\n", failures); return 1;
	}
	printf("test_gfx_vk: ok\n");
	return 0;
#endif
}
