/* test_gfx_vk.c — the Vulkan back end against the software rasteriser, on test_gfx_gl.c's scene (gfx_scene.h).
 *
 * Built with VULKAN=1; without it, or with no Vulkan 1.3 device (libvulkan through SDL), it skips. Off screen: the
 * frames are read back from the back end's image. BUST_VK_DEVICE picks the device by index. */
#include <stdio.h>
#include <stdlib.h>
#ifdef BUST_VULKAN
#include "../src/gfx/gfx_vk.h"
#include "gfx_scene.h"
#include "shc_cases.h"
#include "vk_loader.h"
#endif

#ifdef BUST_VULKAN
/* a texture of `scene` at 4X by ADAPTIVE on a renderer of its own, uploaded before the back end is attached or after;
 * `letters`: the lettering smoothed beside it */
static void attached_pictures(bust_vk *const vk, u8 const scene, bool const before, bool const weak, bool const letters, u32 *const px)
{
	setenv("BUST_WEAK_GPU", weak ? "1" : "0", 1);
	bust_renderer *const r = bust_gfx_create(W, H);
	bust_gfx_set_upscale_method(r, BUST_UPSCALE_ADAPTIVE);
	bust_gfx_set_upscale(r, 4);
	if (letters) {
		bust_gfx_set_upscale_text(r, 4, BUST_UPSCALE_CONTOUR);
	}
	u32 id = before ? part_upload(r, scene) : 0;
	bust_gfx_attach_vk(r, vk);
	CHECK(bust_gfx_gpu_weak(r) == weak, "BUST_WEAK_GPU answers for the GPU");
	if (!before) {
		id = part_upload(r, scene);
	}
	part_pictures(r, id, false, px);
	bust_gfx_attach_vk(r, NULL);
	bust_gfx_destroy(r);
	setenv("BUST_WEAK_GPU", "0", 1);
}

/* ADAPTIVE's filter runs whether a texture went up before the back end's attach or after it, and not on a weak GPU. */
static void attach_order_check(bust_vk *const vk)
{
	static u32 after[PART_VIEWS * W * H], before[PART_VIEWS * W * H], weak[PART_VIEWS * W * H];
	attached_pictures(vk, BUST_SCENE_STAGE, false, false, false, after);
	attached_pictures(vk, BUST_SCENE_STAGE, true, false, false, before);
	attached_pictures(vk, BUST_SCENE_STAGE, false, true, false, weak);
	int bad = 0, plain = 0;
	for (int i = 0; i < PART_VIEWS * W * H; i++) {
		bad += after[i] != before[i];
		plain += after[i] != weak[i];
	}
	printf("  uploaded before the attach: %d pixels differ; a weak GPU: %d unfiltered\n", bad, plain);
	CHECK(bad == 0, "a texture uploaded before the attach: %d pixels differ", bad);
	CHECK(plain > 0, "a weak GPU's planes are filtered");

	/* a dancer's plane has the lettering's method: FONT SMOOTHING on a weak GPU leaves it unfiltered */
	attached_pictures(vk, BUST_SCENE_DANCER, false, false, false, after);
	attached_pictures(vk, BUST_SCENE_DANCER, false, true, false, weak);
	attached_pictures(vk, BUST_SCENE_DANCER, false, true, true, before);
	bad = plain = 0;
	for (int i = 0; i < PART_VIEWS * W * H; i++) {
		bad += weak[i] != before[i];
		plain += after[i] != weak[i];
	}
	printf("  a weak GPU's dancer: %d pixels unfiltered, %d changed by the lettering's filter\n", plain, bad);
	CHECK(plain > 0 && bad == 0, "a weak GPU's dancer: %d unfiltered, %d changed by the lettering", plain, bad);
}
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
	attach_order_check(vk);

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

	/* TEXTURE UPSCALING: the scaled planes in the atlas (gfx_scene.h upscale_check) */
	{
		bust_renderer *const sw = bust_gfx_create(W, H);
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_vk(hw, vk);
		upscale_check(sw, hw, "texture upscaling");
		filter_check(hw, true, "the filters");
		part_check(hw, "texture upscaling");
		kinds_scaled_check(sw, hw, "texture upscaling");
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
			{ -1, 3, 0, 3 }, { 0, 3, 12, 16 } };   /* the last two reach past an edge: the texture wraps, the far edge's cells count */
		int const want[2][8] = { { O, S, C, O, O | S, C | O | S, C | O, O }, { S, O, C, O, O | S, C | O | S, C | S, S } };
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

	/* The lettering's edges blended with the picture under the layer (gfx_scene.h letter_check) */
	{
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_vk(hw, vk);
		bust_gfx_set_flat_layer(hw, 64, 48);
		u32 const id = letter_upload(hw);
		for (int scale = 1; scale <= 3; scale += 2) {
			letter_draw(hw, id, scale);
			static u32 win[64 * 64];
			static u8 px[64 * 48][2];
			CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 8, 64, 48, win), "lettering: the present is read");
			for (int i = 0; i < 64 * 48; i++) {
				px[i][0] = (u8)(win[8 * 64 + i] >> 16); px[i][1] = (u8)(win[8 * 64 + i] >> 8);
			}
			letter_check((u8 const (*)[2])px, 64, 48, scale > 1, scale > 1 ? "lettering, 3X" : "lettering, unscaled");
		}
		bust_gfx_attach_vk(hw, NULL);
		bust_gfx_destroy(hw);
	}

	/* Shader effects (bust_vk_set_effect, bust_vk_set_screen_effect), their GLSL compiled by the back end (vk_fx.h), as
	 * test_gfx_gl.c's and the same code: the shade stage colours the scene's quad alone and follows its parameter; read
	 * from what a present draws (bust_vk_present_read, a 64 x 64 window with the picture at 0, 8, 64 x 48): a scene
	 * shader's post stage works on the frame and leaves the flat layer, a screen shader works on both, nothing is drawn
	 * outside the picture. */
	{
		{
			bust_renderer *const hw = bust_gfx_create(W, H);
			bust_gfx_attach_vk(hw, vk);
			bust_vk_effect scene = { .shade = "vec3 fx_shade(vec3 c, vec3 sh, vec3 tx) { return vec3(fx_red, c.g * 0.0 + 7.0, 0.0); }\n",
				.post = "vec3 fx_post(vec2 uv) { return fx_src(uv) * vec3(1.0, 0.0, 0.0); }\n", .params = 1, .param_name = { "red" }, .param = { 200.0f } };
			bust_vk_effect screen = { .screen = "vec3 fx_screen(vec2 uv) { return fx_src(uv).bgr * fx_k; }\n", .params = 1, .param_name = { "k" }, .param = { 1.0f } };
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
			bust_vk_effect bad = { .shade = "\nvec3 fx_shade(vec3 c, vec3 sh, vec3 tx) { return nonsense; }\n" };
			CHECK(!bust_vk_set_effect(vk, &bad, err, sizeof err) && strstr(err, "shade stage: line 2") && strstr(err, "nonsense"),
				"effects: GLSL that does not compile is refused, the error naming the stage, its line and the name (%s)", err);
			CHECK(!bust_vk_effect_on(vk), "effects: the plain shaders are back after a refusal");
			bust_gfx_begin(hw, 0);
			bust_poly a = quad(4, 4, 40, 40, 100);
			bust_gfx_set_scene(hw, true);
			bust_gfx_submit(hw, &a);
			bust_gfx_set_scene(hw, false);
			bust_gfx_end(hw);
			CHECK((bust_gfx_pixels(hw)[20 * W + 20] & 0xffffff) == 0x808080u, "effects: none: the plain colour");
			/* a vertex stage: each scene corner's colour halved, its light set and a value of its own handed to the shade
			 * stage, which shows the three; a polygon off the scene is left alone */
			{
				bust_vk_effect vert = { .shade = "vec3 fx_shade(vec3 c, vec3 sh, vec3 tx) { return vec3(c.r, fx_light * 200.0, fx_v.y); }\n",
					.vertex = "void fx_vertex(inout vec3 shade, inout float light) { shade *= 0.5; light = 0.25; fx_v = vec4(0.0, 60.0, 0.0, 0.0); }\n" };
				CHECK(bust_vk_set_effect(vk, &vert, err, sizeof err), "the vertex effect loads: %s", err);
				bust_gfx_begin(hw, 0);
				bust_poly va = quad(4, 4, 40, 40, 100), vb = quad(60, 4, 100, 40, 100);
				bust_gfx_set_scene(hw, true);
				bust_gfx_submit(hw, &va);
				bust_gfx_set_scene(hw, false);
				bust_gfx_submit(hw, &vb);
				bust_gfx_end(hw);
				u32 const in = bust_gfx_pixels(hw)[20 * W + 20] & 0xffffff, out = bust_gfx_pixels(hw)[20 * W + 80] & 0xffffff;
				CHECK(in == 0x40323cu, "vertex stage: the scene's quad: half the colour, the light 0.25, the stage's own 60 (%06x, want 40323c)", in);
				CHECK(out == 0x808080u, "vertex stage: the other quad is untouched (%06x)", out);
				bust_vk_set_effect(vk, NULL, NULL, 0);
			}
			/* a buffer switched by a parameter (`when`): left out at 0 (its target as it was made: black), drawn at 1 */
			{
				static u32 ww[64 * 64];
				bust_vk_effect when = { .post = "vec3 fx_post(vec2 uv) { return fx_lit(uv); }\n", .params = 1, .param_name = { "on" }, .param = { 0.0f },
					.buffers = 1, .buf_id = { "lit" }, .buf_code = { "vec3 fx_buffer(vec2 uv) { return vec3(1.0); }\n" }, .buf_scale = { 1.0f }, .buf_when = { 1 } };
				CHECK(bust_vk_set_effect(vk, &when, err, sizeof err), "the switched buffer's effect loads: %s", err);
				for (int on = 0; on < 2; on++) {
					f32 const v = (f32)on;
					bust_vk_set_effect_params(vk, &v, 1);
					bust_gfx_begin(hw, 0);
					bust_gfx_end(hw);
					CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 0, 64, 64, ww), "when: the present is read");
					CHECK((ww[32 * 64 + 32] & 0xffffff) == (on ? 0xffffffu : 0u), "when: the buffer's pass is %s at %d (%06x)", on ? "drawn" : "left out", on,
						ww[32 * 64 + 32] & 0xffffff);
				}
				bust_vk_set_effect(vk, NULL, NULL, 0);
			}
			/* what the stages are told (gfx_scene.h parts_scene): the shade stage each polygon's part and light, the frame's
			 * alpha the part under a blended polygon too, the post stage the part under each pixel */
			{
				bust_vk_effect parts = { .shade = PARTS_SHADE, .post = PARTS_POST, .depth = true };
				static u32 pw[64 * 64];
				CHECK(bust_vk_set_effect(vk, &parts, err, sizeof err), "the parts effect loads: %s", err);
				parts_scene(hw);
				parts_check(bust_gfx_pixels(hw), "parts");
				CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 0, 64, 64, pw), "parts: the present is read");
				for (int i = 0; i < 4; i++) {
					u32 const red = pw[parts_post_at[i].y * 64 + parts_post_at[i].x] >> 16 & 0xff;
					CHECK(red + 1 >= parts_post_at[i].red && red <= parts_post_at[i].red + 1, "parts: the post stage's fx_part at %d, %d is %u / 255 (want %u)",
						parts_post_at[i].x, parts_post_at[i].y, red, parts_post_at[i].red);
				}
				/* the post stage's fx_depth (gfx_scene.h depth_scene) */
				for (int m = 0; m < 2; m++) {
					depth_scene(hw, m ? BUST_DEPTH_SORT : BUST_DEPTH_SCENE);
					CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 0, 64, 64, pw), "depth: the present is read");
					u32 const q = pw[parts_post_at[0].y * 64 + parts_post_at[0].x] >> 8 & 0xff;
					u32 const f = pw[parts_post_at[1].y * 64 + parts_post_at[1].x] >> 8 & 0xff;
					u32 const want = m ? 0 : 64;
					CHECK(q + 1 >= want && q <= want + 1 && f == 0, "depth: fx_depth under %s: %u / 255 on the quad (want %u), %u on the floor",
						m ? "the sort" : "the scene's depth", q, want, f);
				}
				/* the post stage's view of the depth (gfx_scene.h view_scene) */
				{
					bust_vk_effect const vfx = { .post = VIEW_POST, .params = 1, .param_name = { "mode" }, .param = { 0.0f }, .depth = true };
					CHECK(bust_vk_set_effect(vk, &vfx, err, sizeof err), "view: the effect loads: %s", err);
					for (int k = 0; k < 3; k++) {
						bool const slant = k == 1;
						f32 const mode = k == 2 ? 1.0f : 0.0f;
						bust_vk_set_effect_params(vk, &mode, 1);
						view_scene(hw, slant);
						CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 0, 64, 64, pw), "view: the present is read");
						u32 const px = pw[32 * 64 + 32];
						f32 const got[3] = { (f32)(px >> 16 & 0xff), (f32)(px >> 8 & 0xff), (f32)(px & 0xff) };
						f32 want[3];
						view_want(slant, (int)mode, want);
						bool near = true;
						for (int j = 0; j < 3; j++) {
							near = near && fabsf(got[j] - want[j]) <= 3.0f;
						}
						CHECK(near, "view: %s: %.0f %.0f %.0f (want %.0f %.0f %.0f)", k == 0 ? "the facing quad's normal" : k == 1 ? "the slanted quad's normal"
							: "the facing quad's view position", (double)got[0], (double)got[1], (double)got[2], (double)want[0], (double)want[1], (double)want[2]);
					}
				}
				bust_vk_set_effect(vk, NULL, NULL, 0);
			}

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
				if (m == 1) {   /* the post stage drawn straight into an image on its side (fx_turn.vert), read back upright */
					static u32 tu[64 * 64];
					for (int turns = 1; turns < 4; turns++) {
						memset(tu, 0x55, sizeof tu);
						CHECK(bust_vk_present_read_turned(vk, turns, 64, 64, false, 0, 8, 64, 48, tu), "effects: the post stage at %d turns is read", turns);
						int diff = 0;
						for (int i = 0; i < 64 * 64; i++) {
							diff += (tu[i] & 0xffffff) != (win[i] & 0xffffff);
						}
						CHECK(diff == 0, "effects: the post stage at %d turns: %d pixels differ from upright", turns, diff);
					}
				}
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
			/* the game's state (bust_vk_set_fx_state) reaches each stage through its uniform block (fx_game): the shade stage
			 * colours the scene's quad by the beat's fraction, who leads and a hit's fade, the post stage the rest of the frame by
			 * the section, the turn and a miss's age, a screen stage the picture by Fever Time, the round and the bar */
			{
				f32 st[BUST_VK_FX_STATE] = { 3.25f, 1.0f, 1.0f, 0.5f, 4.0f, 1.0f, 9.0f, 1.0f, 2.0f, 9.0f };
				bust_vk_set_fx_state(vk, st);
				bust_vk_effect const sst = {
					.shade = "vec3 fx_shade(vec3 c, vec3 shade, vec3 texel) { return vec3(fract(fx_beat) * 256.0, (fx_lead * 0.5 + 0.5) * 255.0, fx_fade(fx_hit.y, 2.0) * 255.0); }\n",
					.post = "vec3 fx_post(vec2 uv) { return fx_scene(uv) > 0.5 ? fx_src(uv) : vec3(fx_section / 8.0, fx_turn / 2.0, fx_miss.x / 4.0); }\n" };
				CHECK(bust_vk_set_effect(vk, &sst, err, sizeof err), "state: the scene shader loads: %s", err);
				bust_gfx_begin(hw, 0);
				bust_poly q = quad(4, 4, 40, 40, 100);
				bust_gfx_set_scene(hw, true);
				bust_gfx_submit(hw, &q);
				bust_gfx_set_scene(hw, false);
				bust_gfx_end(hw);
				u32 const in = bust_gfx_pixels(hw)[20 * W + 20] & 0xffffff;
				CHECK(in == 0x40bf80u, "state: the shade stage sees the beat, the lead and the hit (%06x, want 40bf80)", in);
				CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 8, 64, 48, win), "state: the present is read");
				u32 const off = win[50 * 64 + 60];
				CHECK((off >> 16 & 0xff) >= 127 && (off >> 16 & 0xff) <= 128 && (off >> 8 & 0xff) >= 127 && (off >> 8 & 0xff) <= 128
					&& (off & 0xff) >= 127 && (off & 0xff) <= 128, "state: the post stage sees the section, the turn and the miss (%06x)", off & 0xffffff);
				bust_vk_set_effect(vk, NULL, NULL, 0);
				bust_vk_effect const sss = { .screen = "vec3 fx_screen(vec2 uv) { return vec3(fx_fever, fx_round * 0.5, fract(fx_bar)); }\n" };
				CHECK(bust_vk_set_screen_effect(vk, &sss, err, sizeof err), "state: the screen shader loads: %s", err);
				bust_gfx_begin(hw, 0);
				bust_gfx_end(hw);
				CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 8, 64, 48, win), "state: the present is read");
				u32 const sc = win[30 * 64 + 30];
				CHECK((sc >> 16 & 0xff) == 255 && (sc >> 8 & 0xff) >= 127 && (sc >> 8 & 0xff) <= 128 && (sc & 0xff) >= 207 && (sc & 0xff) <= 208,
					"state: the screen stage sees Fever Time, the round and the bar (%06x, want ff80cf)", sc & 0xffffff);
				bust_vk_set_screen_effect(vk, NULL, NULL, 0);
				f32 const zero[BUST_VK_FX_STATE] = { 0 };
				bust_vk_set_fx_state(vk, zero);
			}
			/* the compiler's cases (shc_cases.h), each a screen stage that draws green where every result is the language's */
			for (int i = 0; i < BUST_ARRAY_LEN(shc_cases); i++) {
				static char text[1 << 15];
				shc_case_text(&shc_cases[i], text, sizeof text);
				bust_vk_effect const cfx = { .screen = text, .params = 1, .param_name = { "k" }, .param = { 1.0f } };
				CHECK(bust_vk_set_screen_effect(vk, &cfx, err, sizeof err), "compiler: %s compiles: %s", shc_cases[i].name, err);
				bust_gfx_begin(hw, 0);
				bust_gfx_end(hw);
				CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 8, 64, 48, win), "compiler: the present is read");
				CHECK((win[30 * 64 + 30] & 0xffffff) == 0x00ff00u && (win[12 * 64 + 50] & 0xffffff) == 0x00ff00u,
					"compiler: %s: every result is the language's (%06x, want 00ff00)", shc_cases[i].name, win[30 * 64 + 30] & 0xffffff);
				bust_vk_set_screen_effect(vk, NULL, NULL, 0);
			}
			{   /* and a case that is wrong draws red */
				bust_vk_effect const wrong = { .screen = SHC_CASE_HEAD "bool ok(float one, float zero) { return one + zero < 0.5; }\n" SHC_CASE_TAIL,
					.params = 1, .param_name = { "k" }, .param = { 1.0f } };
				CHECK(bust_vk_set_screen_effect(vk, &wrong, err, sizeof err), "compiler: the wrong case compiles: %s", err);
				bust_gfx_begin(hw, 0);
				bust_gfx_end(hw);
				CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 8, 64, 48, win) && (win[30 * 64 + 30] & 0xffffff) == 0xff0000u,
					"compiler: a case that is wrong draws red (%06x)", win[30 * 64 + 30] & 0xffffff);
				bust_vk_set_screen_effect(vk, NULL, NULL, 0);
			}
			/* a present off screen (main.c shader_cost), with a screen shader on and its window's size changing, leaves the
			 * presents after it as they were */
			{
				bust_vk_effect const off = screen;
				CHECK(bust_vk_set_screen_effect(vk, &off, err, sizeof err), "off screen: the screen shader loads: %s", err);
				bust_gfx_begin(hw, 0x00ffffffu);
				bust_gfx_end(hw);
				CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 8, 64, 48, win), "off screen: the present is read");
				u32 const was = win[30 * 64 + 30];
				CHECK(bust_vk_present_offscreen(vk, 80, 60, true) && bust_vk_present_offscreen(vk, 96, 72, true), "off screen: presented twice");
				CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 8, 64, 48, win) && win[30 * 64 + 30] == was,
					"off screen: the present after it is the same (%08x, was %08x)", win[30 * 64 + 30], was);
				bust_vk_set_screen_effect(vk, NULL, NULL, 0);
			}
			/* buffers (test_gfx_gl.c's): an earlier buffer this frame's, a buffer reading itself the last frame's, a buffer at
			 * half the frame its own size, a screen shader's buffer */
			{
				bust_vk_effect const bfx = { .post = "vec3 fx_post(vec2 uv) { return fx_show < 0.5 ? fx_swap(uv) : fx_show < 1.5 ? fx_acc(uv) : fx_size(uv); }\n",
					.params = 1, .param_name = { "show" }, .param = { 0.0f }, .buffers = 4, .buf_id = { "half", "swap", "acc", "size" },
					.buf_code = { "vec3 fx_buffer(vec2 uv) { return fx_src(uv) * vec3(1.0, 0.5, 0.0); }\n",
						"vec3 fx_buffer(vec2 uv) { return fx_half(uv).bgr; }\n",
						"vec3 fx_buffer(vec2 uv) { return fx_acc(uv) + vec3(0.25); }\n",
						"vec3 fx_buffer(vec2 uv) { return vec3(fx_out_size / 255.0, 0.0); }\n" },
					.buf_scale = { 1.0f, 1.0f, 1.0f, 0.5f } };
				static char const *const what[3] = { "an earlier buffer, this frame's", "a buffer reading itself, the last frame's", "a buffer at half the frame" };
				for (int show = 0; show < 3; show++) {
					CHECK(bust_vk_set_effect(vk, &bfx, err, sizeof err), "buffers: the effect loads: %s", err);
					f32 const sv = (f32)show;
					bust_vk_set_effect_params(vk, &sv, 1);
					u32 px = 0;
					for (int frame = 0; frame < 3; frame++) {
						bust_gfx_begin(hw, 0x00ffffffu);
						bust_gfx_end(hw);
						CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 8, 64, 48, win), "buffers: the present is read");
						px = win[20 * 64 + 16];
						u32 const r = px >> 16 & 0xff, g = px >> 8 & 0xff, b = px & 0xff;
						if (show == 1) {
							u32 const level = (u32)(frame + 1) * 64;
							CHECK(r + 1 >= level && r <= level + 1 && r == g && g == b, "buffers: %s, frame %d: %u %u %u (want %u)", what[show], frame, r, g, b, level);
						}
					}
					u32 const r = px >> 16 & 0xff, g = px >> 8 & 0xff, b = px & 0xff;
					if (show == 0) {
						CHECK(r == 0 && g >= 127 && g <= 128 && b == 255, "buffers: %s: %u %u %u (want 0 128 255)", what[show], r, g, b);
					} else if (show == 2) {
						CHECK(r == 64 && g == 48 && b == 0, "buffers: %s: %u %u %u (want 64 48 0: its size)", what[show], r, g, b);
					}
				}
				bust_vk_set_effect(vk, NULL, NULL, 0);
				bust_vk_effect const sfx = { .screen = "vec3 fx_screen(vec2 uv) { return fx_inv(uv); }\n", .buffers = 1, .buf_id = { "inv" },
					.buf_code = { "vec3 fx_buffer(vec2 uv) { return vec3(1.0) - fx_src(uv); }\n" }, .buf_scale = { 1.0f } };
				CHECK(bust_vk_set_screen_effect(vk, &sfx, err, sizeof err), "buffers: the screen effect loads: %s", err);
				bust_gfx_begin(hw, 0x0000ff00u);
				bust_gfx_end(hw);
				CHECK(bust_vk_present_read(vk, 64, 64, false, 0, 8, 64, 48, win), "buffers: the present is read");
				u32 const sp = win[20 * 64 + 16];
				CHECK((sp & 0xffffff) == 0xff00ffu, "buffers: a screen shader's buffer: %06x (want ff00ff)", sp & 0xffffff);
				bust_vk_set_screen_effect(vk, NULL, NULL, 0);
			}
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
