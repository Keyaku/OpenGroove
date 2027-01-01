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
	CHECK(getenv("BUST_VK_STORE") || bust_vk_store_on(vk) == (weak || bust_vk_tiled(vk)), "the store is a weak or tile-based GPU's");
	if (!before) {
		id = part_upload(r, scene);
	}
	part_pictures(r, id, false, px);
	bust_gfx_attach_vk(r, NULL);
	bust_gfx_destroy(r);
	setenv("BUST_WEAK_GPU", "0", 1);
}

/* ADAPTIVE's filter runs whether a texture went up before the back end's attach or after it, and not on a weak GPU. */
/* the frame of the "texels unwrapped" check: quads and triangles of texture `id` in and past its edges, untextured ones */
static void unwrapped_scene(bust_renderer *const hw, int const mode, u32 const id)
{
	bust_gfx_begin(hw, 0x00102030u);
	bust_gfx_draw_rect(hw, 0, 40, W, 30, 0x00406080u);
	bust_gfx_set_scene(hw, mode != 0);
	static int const blends[5] = { 0, 1, 2, 3, 5 };
	for (int i = 0; i < 48; i++) {
		int const x0 = 2 + (i * 29) % (W - 44), y0 = 2 + (i * 17) % (H - 36);
		bust_poly q = quad(x0, y0, x0 + 16 + i % 23, y0 + 16 + i % 13, (u32)(6000 - i * 100));
		f32 const half = i % 2 ? 0.5f : 0.0f;   /* a pixel's centre on each edge */
		for (int c = 0; c < 4; c++) {
			q.x[c] += half; q.y[c] += half;
			q.r[c] = (u8)(100 + i * 3 + c * 9); q.g[c] = (u8)(128 - c * 11); q.b[c] = (u8)(70 + i * 3);
			q.zdist[c] = 800.0f + (f32)((i * 53) % 400) + (f32)c * 20.0f;
		}
		f32 u0 = 0.0f, u1 = 16.0f, v0 = 0.0f, v1 = 16.0f;
		if (i % 6 == 1) {   /* a part of it */
			u0 = 3.0f; u1 = 12.0f; v0 = 5.0f; v1 = 16.0f;
		} else if (i % 6 == 4) {   /* past its edges: wrapped */
			u0 = i % 12 == 4 ? -8.0f : 0.0f; u1 = i % 12 == 4 ? 8.0f : 40.0f; v1 = i % 12 == 4 ? 16.0f : 24.0f;
		}
		bool const flip_u = (i & 4) != 0, flip_v = (i & 8) != 0;
		q.u[0] = q.u[3] = flip_u ? u1 : u0; q.u[1] = q.u[2] = flip_u ? u0 : u1;
		q.v[0] = q.v[1] = flip_v ? v1 : v0; q.v[2] = q.v[3] = flip_v ? v0 : v1;
		q.texture = i % 9 == 8 ? 0 : id;
		q.nverts = i % 7 == 6 ? 3 : 4;
		q.blend = (bust_blend)(i % 3 == 1 ? blends[i % 5] : 0);
		q.zgroup = mode && (i & 2);
		bust_gfx_submit(hw, &q);
	}
	bust_gfx_set_scene(hw, false);
	bust_gfx_end(hw);
}

/* the frame of the "texels stored" check: quads and triangles of the three textures `id` under their two palette rows,
 * whole or, with `parts`, the texels 3..12 x 5..16 of each alone; some past their edges, untextured and blended ones;
 * and one of `big` where it is given */
static void stored_scene(bust_renderer *const hw, int const mode, u32 const *const id, u32 const big, bool const parts)
{
	bust_gfx_begin(hw, 0x00102030u);
	bust_gfx_draw_rect(hw, 0, 40, W, 30, 0x00406080u);
	bust_gfx_set_scene(hw, mode != 0);
	static int const blends[5] = { 0, 1, 2, 3, 5 };
	for (int i = 0; i < 60 + (big != 0); i++) {
		int const x0 = 2 + (i * 29) % (W - 44), y0 = 2 + (i * 17) % (H - 36);
		bust_poly q = quad(x0, y0, x0 + 16 + i % 23, y0 + 16 + i % 13, (u32)(7000 - i * 100));
		f32 const half = i % 2 ? 0.5f : 0.0f;
		for (int c = 0; c < 4; c++) {
			q.x[c] += half; q.y[c] += half;
			q.r[c] = (u8)(100 + i * 2 + c * 9); q.g[c] = (u8)(128 - c * 11); q.b[c] = (u8)(70 + i * 2);
			q.zdist[c] = 800.0f + (f32)((i * 53) % 400) + (f32)c * 20.0f;
		}
		f32 u0 = 0.0f, u1 = 16.0f, v0 = 0.0f, v1 = 16.0f;
		if (i == 60) {
			u1 = v1 = 128.0f;
		} else if (parts || i % 6 == 1) {
			u0 = 3.0f; u1 = 12.0f; v0 = 5.0f; v1 = 16.0f;
		} else if (i % 6 == 4) {   /* past its edges: wrapped, never the store's */
			u0 = i % 12 == 4 ? -8.0f : 0.0f; u1 = i % 12 == 4 ? 8.0f : 40.0f; v1 = i % 12 == 4 ? 16.0f : 24.0f;
		}
		bool const flip_u = (i & 4) != 0, flip_v = (i & 8) != 0;
		q.u[0] = q.u[3] = flip_u ? u1 : u0; q.u[1] = q.u[2] = flip_u ? u0 : u1;
		q.v[0] = q.v[1] = flip_v ? v1 : v0; q.v[2] = q.v[3] = flip_v ? v0 : v1;
		q.texture = i == 60 ? big : i % 9 == 8 ? 0 : id[i % 3];
		q.clut_row = i == 60 ? 0 : (u32)(i / 3 % 2);
		q.nverts = i % 7 == 6 ? 3 : 4;
		q.blend = (bust_blend)(i % 3 == 1 ? blends[i % 5] : 0);
		q.zgroup = mode && (i & 2);
		bust_gfx_submit(hw, &q);
	}
	bust_gfx_set_scene(hw, false);
	bust_gfx_end(hw);
}

/* the frame of "the frame in 16 bits": a band and 40 quads over a clear, textured, untextured and shaded from corner to
 * corner; with `blended`, quads of each blend in a row of their own cells (none over another blended one); with `last`, a
 * quad that shows the frame before over the top left */
static void frame16_scene(bust_renderer *const hw, int const mode, u32 const id, bool const blended, bool const last, int const tick)
{
	bust_gfx_begin(hw, 0x00102030u);
	bust_gfx_draw_rect(hw, 0, 40, W, 30, 0x00406080u);
	bust_gfx_set_scene(hw, mode != 0);
	for (int i = 0; i < 40; i++) {
		int const x0 = 2 + (i * 29 + tick * 5) % (W - 44), y0 = 2 + (i * 17) % (H - 36);
		bust_poly q = quad(x0, y0, x0 + 16 + i % 23, y0 + 16 + i % 13, (u32)(6000 - i * 100));
		for (int c = 0; c < 4; c++) {
			q.r[c] = (u8)(60 + i * 4 + c * 23); q.g[c] = (u8)(150 - c * 31 + i); q.b[c] = (u8)(40 + i * 5 - c * 7);
			q.zdist[c] = 800.0f + (f32)((i * 53) % 400) + (f32)c * 20.0f;
		}
		q.u[0] = q.u[3] = 0.0f; q.u[1] = q.u[2] = 16.0f; q.v[0] = q.v[1] = 0.0f; q.v[2] = q.v[3] = 16.0f;
		q.texture = i % 3 == 2 ? 0 : id;
		q.nverts = i % 7 == 6 ? 3 : 4;
		bust_gfx_submit(hw, &q);
	}
	static int const blends[4] = { 1, 2, 3, 5 };
	for (int i = 0; blended && i < 12; i++) {
		bust_poly q = quad(4 + i * 10, 30 + i % 3 * 20, 12 + i * 10, 44 + i % 3 * 20, (u32)(1000 - i));
		for (int c = 0; c < 4; c++) {
			q.r[c] = (u8)(90 + i * 9); q.g[c] = (u8)(200 - i * 11 - c * 9); q.b[c] = (u8)(30 + c * 40);
			q.zdist[c] = 100.0f + (f32)i;
		}
		q.u[0] = q.u[3] = 0.0f; q.u[1] = q.u[2] = 16.0f; q.v[0] = q.v[1] = 0.0f; q.v[2] = q.v[3] = 16.0f;
		q.texture = i % 2 ? id : 0;
		q.blend = (bust_blend)blends[i % 4];
		bust_gfx_submit(hw, &q);
	}
	bust_gfx_set_scene(hw, false);
	if (last) {
		bust_poly q;
		memset(&q, 0, sizeof q);
		q.nverts = 4; q.double_sided = true; q.texture = BUST_GFX_FRAME_TEXTURE;
		q.x[0] = q.x[3] = 6; q.x[1] = q.x[2] = 70; q.y[0] = q.y[1] = 4; q.y[2] = q.y[3] = 52;
		q.u[0] = q.u[3] = 20; q.u[1] = q.u[2] = 84; q.v[0] = q.v[1] = 30; q.v[2] = q.v[3] = 78;
		for (int c = 0; c < 4; c++) {
			q.r[c] = q.g[c] = q.b[c] = 0x80;
		}
		bust_gfx_submit(hw, &q);
	}
	bust_gfx_end(hw);
}

/* The pixels of `got`, read from a 16-bit frame, that do not hold `want`'s colours: a channel of n / 255 is held at a level
 * l of its 31 or 63, and l x 255 is within `slack` of n x 31 or 63. 127: the nearest level (a picture the engine stores
 * itself); 254: one of the two levels the colour lies between, which is what a GPU owes a colour it stores (it should take
 * the nearest and need not: one here takes the lower for a green of 249, 61.52 levels); 509: a level more, a blend of stored
 * colours stored again. The last such pixel in `at`. */
static int frame16_differ(u32 const *const want, u32 const *const got, int const slack, int *const at)
{
	static int const levels[3] = { 31, 63, 31 };   /* blue, green, red: the bytes from the low one */
	int bad = 0;
	for (int i = 0; i < W * H; i++) {
		for (int c = 0; c < 3; c++) {
			int const m = levels[c], n = (int)((want[i] >> (c * 8)) & 0xffu), l = ((int)((got[i] >> (c * 8)) & 0xffu) * m + 127) / 255;
			if (abs(l * 255 - n * m) > slack) {
				bad++; *at = i;
				break;
			}
		}
	}
	return bad;
}

/* what a "texels stored" run draws and what it has counted */
typedef struct {
	bust_vk *vk;
	bust_renderer *hw;
	int mode;
	bool scaled;
	u32 id[3], big;
	bool parts;
	char const *what;   /* the run's name */
	u32 *shot;          /* two frames */
	int frames, bad;    /* the frames compared and the pixels that differed */
	u32 draws, resolved;
} stored_run;

/* One frame with the store and the same without it (no polygon asks it: each is drawn by a pipeline that reads the atlas),
 * compared; the views ready after it. */
static int stored_pair(stored_run *const s, char const *const step)
{
	u32 draws = 0, resolved = 0;
	stored_scene(s->hw, s->mode, s->id, s->big, s->parts);
	bust_vk_warm_wait(s->vk);
	memcpy(s->shot, bust_gfx_pixels(s->hw), (size_t)W * H * sizeof(u32));
	bust_vk_take_stored(s->vk, &draws, &resolved);
	s->draws += draws;
	s->resolved += resolved;
	bust_vk_base(s->vk)->f.inside_on = false;
	stored_scene(s->hw, s->mode, s->id, s->big, s->parts);
	bust_vk_base(s->vk)->f.inside_on = true;
	u32 const *const ref = bust_gfx_pixels(s->hw);
	int bad = 0, at = -1;
	for (int i = 0; i < W * H; i++) {
		if ((s->shot[i] & 0xffffffu) != (ref[i] & 0xffffffu)) {
			bad++; at = i;
		}
	}
	bust_vk_take_stored(s->vk, &draws, &resolved);
	CHECK(draws == 0, "%s, %s: a frame whose polygons ask for no view draws none from the store (%u)", s->what, step, draws);
	s->resolved += resolved;
	if (bad && !s->bad) {
		CHECK(false, "%s, %s: frame %d has %d pixels that differ from the atlas's (the last at %d, %d: %06x, %06x)", s->what, step, s->frames, bad,
			at % W, at / W, s->shot[at] & 0xffffffu, ref[at] & 0xffffffu);
	}
	s->frames++;
	s->bad += bad;
	int w, h, views = 0;
	long used, lost;
	(void)bust_vk_store_info(s->vk, &w, &h, &used, &lost, &views);
	return views;
}

/* Frames, each compared, until the store has stood still with `want` views ready for longer than a view or a reset waits
 * (gpu_draw.h BUST_GPU_STORE_QUIET; a view written twice waits four times that); `first`: the views ready after the first. */
static void stored_settle(stored_run *const s, char const *const step, int const want, int *const first)
{
	if (s->scaled) {   /* the scaled planes of what was written, before the frames compared (they come from threads) */
		stored_scene(s->hw, s->mode, s->id, s->big, s->parts);
		bust_gfx_upscale_finish(s->hw);
	}
	int const bad = s->bad, from = s->frames;
	u32 const draws = s->draws, resolved = s->resolved;
	int views = -1, still = 0, w = 0, h = 0;
	long used = 0, lost = 0;
	u32 last = 0;
	for (int n = 0; n < 1200 && (views != want || still < 3 * BUST_GPU_STORE_QUIET); n++) {
		int const w0 = w, h0 = h, v0 = views;
		long const used0 = used, lost0 = lost;
		u32 const before = s->draws;
		views = stored_pair(s, step);
		(void)bust_vk_store_info(s->vk, &w, &h, &used, &lost, &views);
		still = w == w0 && h == h0 && views == v0 && used == used0 && lost == lost0 && s->draws - before == last ? still + 1 : 0;
		last = s->draws - before;
		if (!n && first) {
			*first = views;
		}
	}
	printf("  %s, %s: %d frames, %d pixels differ; %d views ready in %ld texels of %d x %d (%ld left behind), %u draws from the store in the last, %u rectangles resolved\n",
		s->what, step, s->frames - from, s->bad - bad, views, used, w, h, lost, last, s->resolved - resolved);
	CHECK(views == want, "%s, %s: %d views are ready (%d)", s->what, step, want, views);
	CHECK(last > 0 && s->draws > draws, "%s, %s: polygons are drawn from the store", s->what, step);
}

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

	/* The untextured polygons' pipelines (gfx_vk.c PIPE_FLAT): an ordered frame draws them from a list of their own and
	 * by a shader that reads no texel, and its pixels are the ones the palette pipelines give off the neutral texel,
	 * each of them. Under both orders (the painter's through the depth buffer, the scene's depth): untextured polygons
	 * with a colour a corner, unblended and in each blend, tested and not, among textured ones and over a rectangle under
	 * the polygons. */
	for (int mode = 0; mode < 2; mode++) {
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_vk(hw, vk);
		bust_gfx_set_depth_mode(hw, mode ? BUST_DEPTH_SCENE : BUST_DEPTH_SORT);
		bust_texture t;
		memset(&t, 0, sizeof t);
		t.w = t.h = 16;
		t.index = calloc(256, 1);
		t.clut_count = 1;
		t.clut = calloc(256, sizeof(u16));
		for (int i = 0; i < 256; i++) {
			t.index[i] = (u8)(1 + (i & 1));
		}
		t.clut[1] = 0x2e5f; t.clut[2] = 0xfd08;
		u32 const id = bust_gfx_upload_texture(hw, &t);
		free(t.index); free(t.clut);
		CHECK(id != 0, "untextured polygons: the texture among them is uploaded");
		u32 *const shot = malloc((size_t)W * H * 2 * sizeof(u32));
		int lists[2] = { 0, 0 };
		for (int on = 0; shot && on < 2; on++) {
			bust_vk_base(vk)->f.plain_on = on != 0;
			bust_gfx_begin(hw, 0x00102030u);
			bust_gfx_draw_rect(hw, 0, 40, W, 30, 0x00406080u);
			bust_gfx_set_scene(hw, mode != 0);
			static int const blends[5] = { 0, 1, 2, 3, 5 };
			for (int i = 0; i < 45; i++) {
				int const x0 = 2 + (i * 29) % (W - 40), y0 = 2 + (i * 17) % (H - 30);
				bust_poly q = quad(x0, y0, x0 + 14 + i % 23, y0 + 10 + i % 17, (u32)(6000 - i * 100));
				for (int c = 0; c < 4; c++) {
					q.r[c] = (u8)(i * 37 + c * 61); q.g[c] = (u8)(i * 91 + c * 23); q.b[c] = (u8)(255 - i * 5 - c * 40);
					q.zdist[c] = 800.0f + (f32)((i * 53) % 400) + (f32)c * 20.0f;
				}
				if (i % 4 == 3) {
					q.texture = id;
					q.u[1] = q.u[2] = 16; q.v[2] = q.v[3] = 16;
				}
				q.blend = (bust_blend)(i % 3 == 1 ? blends[i % 5] : 0);
				q.zgroup = mode && (i & 2);
				bust_gfx_submit(hw, &q);
			}
			bust_gfx_set_scene(hw, false);
			bust_gfx_end(hw);
			memcpy(shot + (size_t)on * W * H, bust_gfx_pixels(hw), (size_t)W * H * sizeof(u32));
			lists[on] = bust_vk_base(vk)->f.plain.batch_count;
		}
		bust_vk_base(vk)->f.plain_on = true;
		int bad = 0, at = -1;
		for (int i = 0; shot && i < W * H; i++) {
			if ((shot[i] & 0xffffffu) != (shot[W * H + i] & 0xffffffu)) {
				bad++; at = i;
			}
		}
		printf("  untextured polygons, %s: %d of %d pixels differ, %d batches in their list\n", mode ? "the scene's depth" : "the painter's order", bad, W * H, lists[1]);
		CHECK(shot && bad == 0, "untextured polygons, %s: %d pixels differ from the palette pipelines' (the last at %d, %d: %06x, %06x)",
			mode ? "the scene's depth" : "the painter's order", bad, at % W, at / W, at >= 0 ? shot[at] & 0xffffffu : 0, at >= 0 ? shot[W * H + at] & 0xffffffu : 0);
		CHECK(lists[0] == 0 && lists[1] > 0, "untextured polygons, %s: they go to their own list when it is on alone (%d, %d batches)",
			mode ? "the scene's depth" : "the painter's order", lists[0], lists[1]);
		free(shot);
		bust_gfx_set_depth_mode(hw, BUST_DEPTH_SORT);
		bust_gfx_attach_vk(hw, NULL);
		bust_gfx_destroy(hw);
	}

	/* The polygons drawn without the texel's wrap (gpu_draw.h BUST_GPU_INSIDE, gfx_vk.c PIPE_INSIDE): one whose corners lie
	 * in its texture is drawn by a shader that does not wrap, and its pixels are the wrapping shader's, each of them. The
	 * texture's texels all differ from their neighbours and from the textures beside it in the atlas, and the quads are
	 * laid so that pixel centres fall on their edges, a corner's texel there the texture's edge itself (u = 16 on a left
	 * edge, v = 0 on a top one, and each flipped): the texel read is then the ring's, the one the wrap gives. Among them
	 * quads that do leave the texture (wrapped in both pictures), triangles, untextured and blended ones. Then the
	 * texture's edge rows and columns written again (the ring follows a block written at an edge), and all of it on a
	 * texture held at 4 times its size. Under both orders. Without the store, which would draw them (the next check). */
	char const *const store_set = getenv("BUST_VK_STORE");
	char *const store_kept = store_set ? strdup(store_set) : NULL;
	unsetenv("BUST_VK_STORE");   /* the store as the renderer and these checks set it */
	for (int run = 0; run < 4; run++) {
		int const mode = run & 1, scaled = run >> 1;
		setenv("BUST_WEAK_GPU", "1", 1);   /* the scaled plane drawn unfiltered */
		bust_renderer *const hw = bust_gfx_create(W, H);
		if (scaled) {
			bust_gfx_set_upscale_method(hw, BUST_UPSCALE_ADAPTIVE);
			bust_gfx_set_upscale(hw, 4);
		}
		bust_gfx_attach_vk(hw, vk);
		bust_vk_set_store(vk, false);
		bust_gfx_set_depth_mode(hw, mode ? BUST_DEPTH_SCENE : BUST_DEPTH_SORT);
		u32 id[3] = { 0, 0, 0 };
		for (int k = 0; k < 3; k++) {   /* the one drawn between two others on its shelf */
			bust_texture t;
			memset(&t, 0, sizeof t);
			t.w = t.h = 16;
			t.index = calloc(256, 1);
			t.clut_count = 1;
			t.clut = calloc(256, sizeof(u16));
			for (int i = 0; i < 256; i++) {
				t.index[i] = (u8)(1 + (i % 16 * 7 + i / 16 * 11 + k * 5) % 15);
				t.clut[i] = (u16)(0x8000u | (u32)((i * 2731 + k * 977 + 0x1234) & 0x7fff));
			}
			t.scene = BUST_SCENE_STAGE;   /* a part of the scene: scaled where the scale is set */
			id[k] = bust_gfx_upload_texture(hw, &t);
			free(t.index); free(t.clut);
		}
		CHECK(id[0] && id[1] && id[2], "texels unwrapped: the textures are uploaded");
		u32 *const shot = malloc((size_t)W * H * 2 * sizeof(u32));
		for (int step = 0; shot && step < 2; step++) {
			if (step) {   /* the edges written again: each edge texel another index */
				u8 edge[16];
				for (int i = 0; i < 16; i++) {
					edge[i] = (u8)(1 + (i * 13 + 3) % 15);
				}
				CHECK(bust_gfx_texture_write_block(hw, id[1], 0, 0, edge, 16, 16, 1) && bust_gfx_texture_write_block(hw, id[1], 0, 15, edge + 1, 15, 15, 1)
					&& bust_gfx_texture_write_block(hw, id[1], 0, 1, edge + 2, 1, 1, 14) && bust_gfx_texture_write_block(hw, id[1], 15, 0, edge, 1, 1, 16),
					"texels unwrapped: the edges are written again");
			}
			if (scaled) {   /* the planes made by the rows the frame draws them with, before the pictures */
				unwrapped_scene(hw, mode, id[1]);
				bust_gfx_upscale_finish(hw);
				bust_gpu_tex const *const e = bust_gpu_tex_of(bust_vk_base(vk), id[1]);
				CHECK(e && e->scale == 4 && e->atlas && !e->filter, "texels unwrapped: the texture is held at 4X in the atlas, unfiltered (%d)", e ? e->scale : 0);
			}
			u32 unwrapped = 0;
			int marked = 0, unmarked = 0;
			for (int on = 0; on < 2; on++) {
				bust_vk_base(vk)->f.inside_on = on != 0;
				(void)bust_vk_take_unwrapped(vk);
				/* an unwrapped pipeline is made behind the draws, one at a time: the frame again until none is asked for */
				for (int again = 0; again < (on ? 24 : 1); again++) {
					unwrapped_scene(hw, mode, id[1]);
					if (!on) {
						break;
					}
					bust_gpu_frame const *const f = &bust_vk_base(vk)->f;
					bust_gpu_list const main_list = { f->st.idx, f->st.idx_count, f->st.idx_cap, f->st.batches, f->st.batch_count, f->st.batch_cap };
					bust_gpu_list const *const lists[4] = { &main_list, &f->plain, &f->cut, &f->blended };
					marked = unmarked = 0;
					for (int li = 0; li < 4; li++) {
						for (int b = 0; b < lists[li]->batch_count; b++) {
							*(lists[li]->batches[b].blend & BUST_GPU_INSIDE ? &marked : &unmarked) += 1;
						}
					}
					/* each frame asks for one more of the pipelines it has not: a frame with no more draws by them than the
					 * one before it had them all */
					bust_vk_warm_wait(vk);
					u32 const n = bust_vk_take_unwrapped(vk);
					if (again && n == unwrapped) {
						break;
					}
					unwrapped = n;
				}
				memcpy(shot + (size_t)on * W * H, bust_gfx_pixels(hw), (size_t)W * H * sizeof(u32));
			}
			bust_vk_base(vk)->f.inside_on = true;
			int bad = 0, at = -1;
			for (int i = 0; i < W * H; i++) {
				if ((shot[i] & 0xffffffu) != (shot[W * H + i] & 0xffffffu)) {
					bad++; at = i;
				}
			}
			char what[96];
			snprintf(what, sizeof what, "texels unwrapped, %s%s%s", mode ? "the scene's depth" : "the painter's order", scaled ? ", at 4X" : "", step ? ", the edges written again" : "");
			printf("  %s: %d of %d pixels differ, %d batches unwrapped in %u draws, %d wrapped\n", what, bad, W * H, marked, unwrapped, unmarked);
			CHECK(bad == 0, "%s: %d pixels differ from the wrapping pipelines' (the last at %d, %d: %06x, %06x)", what, bad, at % W, at / W,
				at >= 0 ? shot[at] & 0xffffffu : 0, at >= 0 ? shot[W * H + at] & 0xffffffu : 0);
			CHECK(marked > 0 && unwrapped > 0 && unmarked > 0, "%s: polygons inside their texture are drawn unwrapped, the others wrapped (%d batches in %u draws, %d)",
				what, marked, unwrapped, unmarked);
		}
		free(shot);
		bust_gfx_set_depth_mode(hw, BUST_DEPTH_SORT);
		bust_gfx_attach_vk(hw, NULL);
		bust_gfx_destroy(hw);
		setenv("BUST_WEAK_GPU", "0", 1);
	}

	/* The store (gpu_draw.h bust_gpu_store, gfx_vk.c PIPE_STORE): a polygon inside its texture whose view is ready reads its
	 * texels resolved, and each frame's pixels are those of the same frame drawn from the atlas, through what moves the
	 * store: the views made, their boxes grown (first a part of each texture drawn, then all of it), texels written at the
	 * edges and inside (the frame of the write itself is the one that tells: its polygons were placed by the view), one
	 * palette row changed and a texture written whole (their views resolved again, and left only where they are larger than
	 * a frame's share of written texels), a texture too large for the store's first image (at 4X: the image
	 * made anew, larger), the console's colours (other pipelines), a texture freed and another in its place. Every frame
	 * on the way is compared, under both orders, at the textures' size and at 4X. */
	{
		for (int run = 0; run < 4; run++) {
			stored_run s;
			memset(&s, 0, sizeof s);
			char what[80];
			s.vk = vk;
			s.mode = run & 1;
			s.scaled = run >> 1;
			snprintf(what, sizeof what, "texels stored, %s%s", s.mode ? "the scene's depth" : "the painter's order", s.scaled ? ", at 4X" : "");
			s.what = what;
			int w = 0, h = 0, views = 0;
			long used = 0, lost = 0;
			setenv("BUST_WEAK_GPU", "0", 1);
			bust_renderer *const strong = bust_gfx_create(W, H);
			bust_gfx_attach_vk(strong, vk);
			CHECK(!bust_vk_store_info(vk, &w, &h, &used, &lost, &views), "%s: no store on a GPU that is not weak", what);
			bust_gfx_attach_vk(strong, NULL);
			bust_gfx_destroy(strong);
			setenv("BUST_WEAK_GPU", "1", 1);
			bust_renderer *const hw = s.hw = bust_gfx_create(W, H);
			if (s.scaled) {
				bust_gfx_set_upscale_method(hw, BUST_UPSCALE_ADAPTIVE);
				bust_gfx_set_upscale(hw, 4);
			}
			bust_gfx_attach_vk(hw, vk);
			bust_gfx_set_depth_mode(hw, s.mode ? BUST_DEPTH_SCENE : BUST_DEPTH_SORT);
			CHECK(bust_vk_store_info(vk, &w, &h, &used, &lost, &views) && !views, "%s: a weak GPU's back end has the store, empty", what);
			for (int k = 0; k < 5; k++) {   /* three of 16 x 16 with two palette rows, a large one among them, and the one that takes a freed one's place */
				int const side = k == 2 ? 128 : 16;
				bust_texture t;
				memset(&t, 0, sizeof t);
				t.w = t.h = (u32)side;
				t.index = calloc((size_t)side * side, 1);
				t.clut_count = k == 2 ? 1 : 2;
				t.clut = calloc(512, sizeof(u16));
				for (int i = 0; i < side * side; i++) {
					t.index[i] = (u8)(1 + (i % side * 7 + i / side * 11 + k * 5) % 15);
				}
				for (int i = 0; i < 512; i++) {
					t.clut[i] = (u16)(0x8000u | (u32)((i * 2731 + k * 977 + 0x1234) & 0x7fff));
				}
				t.scene = BUST_SCENE_STAGE;
				if (k == 4) {
					bust_gfx_free_texture(hw, s.id[2]);
				}
				u32 const id = bust_gfx_upload_texture(hw, &t);
				free(t.index); free(t.clut);
				CHECK(id != 0, "%s: texture %d is uploaded", what, k);
				if (k == 2) {
					s.big = id;
					continue;
				}
				if (k < 4) {
					s.id[k < 2 ? k : 2] = id;
				}
				if (k < 3) {
					continue;
				}
				s.shot = s.shot ? s.shot : malloc((size_t)W * H * sizeof(u32));
				if (!s.shot) {
					break;
				}
				if (k == 4) {   /* the views of the freed one are gone with it; the new one's are made in their turn */
					s.id[2] = id;
					stored_settle(&s, "a texture in a freed one's place", 7, &views);
					CHECK(views == 5, "%s: the freed texture's views are gone, the others stay (%d of 5)", what, views);
					continue;
				}
				u32 const big = s.big;
				s.big = 0;
				s.parts = true;
				if (s.scaled) {
					stored_scene(hw, s.mode, s.id, 0, true);
					bust_gfx_upscale_finish(hw);
					bust_gpu_tex const *const e = bust_gpu_tex_of(bust_vk_base(vk), s.id[1]);
					CHECK(e && e->scale == 4 && e->atlas && !e->filter, "%s: the texture is held at 4X in the atlas, unfiltered (%d)", what, e ? e->scale : 0);
				}
				stored_settle(&s, "a part of each texture", 6, NULL);
				(void)bust_vk_store_info(vk, &w, &h, &used, &lost, &views);
				long const part = used;
				CHECK(w == 1024 && h == 512 && lost == 0, "%s: the store's first image is the smallest (%d x %d, %ld texels left behind)", what, w, h, lost);
				s.parts = false;
				stored_settle(&s, "the textures whole", 6, &views);
				CHECK(views == 6, "%s: a view whose box grows stays ready for the polygons it holds (%d of 6)", what, views);
				(void)bust_vk_store_info(vk, &w, &h, &used, &lost, &views);
				/* the second texture is only ever drawn in part: the other two's views, of both rows, grow */
				CHECK(used > part && lost == part / 6 * 4, "%s: the grown views are placed again, their first places left behind (%ld texels, %ld before, %ld left)",
					what, used, part, lost);

				u8 edge[16];
				for (int i = 0; i < 16; i++) {
					edge[i] = (u8)(1 + (i * 13 + 3) % 15);
				}
				CHECK(bust_gfx_texture_write_block(hw, s.id[1], 0, 0, edge, 16, 16, 1) && bust_gfx_texture_write_block(hw, s.id[1], 0, 15, edge + 1, 15, 15, 1)
					&& bust_gfx_texture_write_block(hw, s.id[1], 0, 1, edge + 2, 1, 1, 14) && bust_gfx_texture_write_block(hw, s.id[1], 15, 0, edge, 1, 1, 16)
					&& bust_gfx_texture_write_block(hw, s.id[0], 5, 6, edge, 4, 4, 4), "%s: texels are written", what);
				u32 const resolved = s.resolved;
				stored_settle(&s, "texels written", 6, &views);
				CHECK(views == 6, "%s: a view written in part stays ready (%d of 6)", what, views);
				CHECK(s.resolved >= resolved + 5, "%s: the written texels are resolved (%u rectangles)", what, s.resolved - resolved);

				u16 row[256];
				for (int i = 0; i < 256; i++) {
					row[i] = (u16)(0x8000u | (u32)((i * 1237 + 0x2345) & 0x7fff));
				}
				CHECK(bust_gfx_texture_set_clut_row(hw, s.id[0], 1, row, 256), "%s: a palette row is written", what);
				u32 rects = s.resolved;
				stored_settle(&s, "a palette row written", 6, &views);
				CHECK(views == 6 && s.resolved > rects, "%s: the view of a row written is resolved again and stays (%d of 6, %u rectangles)", what, views, s.resolved - rects);

				CHECK(bust_gfx_texture_revert(hw, s.id[0]), "%s: a texture is put back as it was uploaded", what);
				rects = s.resolved;
				stored_settle(&s, "a texture put back", 6, &views);
				CHECK(views == 6 && s.resolved > rects + 1, "%s: the views of a texture written whole are resolved again and stay (%d of 6, %u rectangles)", what,
					views, s.resolved - rects);

				s.big = big;
				/* frames nobody reads back: the image is made anew while the frames before it are still the GPU's, which
				 * read the old one (the validation layer tells an image or a set freed under them) */
				for (int f = 0; f < 3 * BUST_GPU_STORE_QUIET; f++) {
					stored_scene(hw, s.mode, s.id, s.big, s.parts);
				}
				stored_settle(&s, "a large texture", 7, NULL);
				(void)bust_vk_store_info(vk, &w, &h, &used, &lost, &views);
				CHECK(s.scaled ? w == 2048 && h == 1024 && lost == 0 : w == 1024 && h == 512,
					"%s: the store %s (%d x %d, %ld texels left behind)", what, s.scaled ? "is made anew for a view its image cannot take" : "keeps its image", w, h, lost);

				/* the large texture's row written: at 4X its view is more texels than a frame resolves for what is written
				 * (BUST_GPU_STORE_LIVE), so it is left until the row stands still; at the texture's size it stays */
				CHECK(bust_gfx_texture_set_clut_row(hw, s.big, 0, row, 256), "%s: the large texture's palette row is written", what);
				stored_settle(&s, "the large texture's row written", 7, &views);
				CHECK(views == (s.scaled ? 6 : 7), "%s: a view larger than a frame's share of written texels is left, a smaller one stays (%d)", what, views);

				bust_gfx_set_ps1_colour(hw, true);
				stored_settle(&s, "the console's colours", 7, &views);
				CHECK(views == 0, "%s: no view is ready before the colour mode's pipelines are (%d)", what, views);
				bust_gfx_set_ps1_colour(hw, false);
				stored_settle(&s, "24-bit colours again", 7, NULL);
			}
			CHECK(s.frames > 300 && s.bad == 0, "%s: %d pixels differ from the atlas's in %d frames", what, s.bad, s.frames);
			free(s.shot);
			bust_gfx_set_depth_mode(hw, BUST_DEPTH_SORT);
			bust_gfx_attach_vk(hw, NULL);
			bust_gfx_destroy(hw);
			setenv("BUST_WEAK_GPU", "0", 1);
		}
		if (store_kept) {
			setenv("BUST_VK_STORE", store_kept, 1);
			free(store_kept);
		}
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

	/* A blended textured polygon's passes under the scene's depth (gpu_draw.c scene_indices): an untested one is painted in
	 * two passes (its texels without the STP bit unblended, then those with it blended) only where it spans a texel
	 * without the bit; with STP-set texels alone it has the blended pass and no other. The picture is the painter's
	 * order's, which splits the passes by list (order_indices): no polygon here is tested, so the two orders paint the
	 * same frame. A 16 x 16 texture: STP-set texels at u < 8, STP-clear from there, transparent at v >= 12 (the kinds are
	 * kept by cells of 4 x 4 texels, texels.h, and a span counts the texel its last corner names). Each polygon's blend
	 * is another than the one before it, so no two share a batch. */
	{
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_vk(hw, vk);
		bust_texture t;
		memset(&t, 0, sizeof t);
		t.w = t.h = 16;
		t.index = calloc(256, 1);
		t.clut_count = 1;
		t.clut = calloc(256, sizeof(u16));
		for (int i = 0; i < 256; i++) {
			t.index[i] = (u8)(i / 16 >= 12 ? 0 : i % 16 < 8 ? 1 : 2);
		}
		t.clut[1] = 0xfd08; t.clut[2] = 0x2e5f;
		u32 const id = bust_gfx_upload_texture(hw, &t);
		free(t.index); free(t.clut);
		CHECK(id != 0, "blended passes: the texture is uploaded");
		/* u0, u1, v1 of each kind of span: STP-set alone, STP-clear alone, both, both and transparent, STP-set and transparent */
		static int const span[5][3] = { { 0, 7, 11 }, { 8, 15, 11 }, { 0, 15, 11 }, { 0, 15, 15 }, { 0, 7, 15 } };
		static int const blends[4] = { 1, 2, 3, 5 };
		u32 *const shot = malloc((size_t)W * H * 2 * sizeof(u32));
		int whole = 0, single = 0;
		for (int mode = 0; shot && mode < 2; mode++) {
			bust_gfx_set_depth_mode(hw, mode ? BUST_DEPTH_SCENE : BUST_DEPTH_SORT);
			bust_gfx_begin(hw, 0x00102030u);
			bust_gfx_draw_rect(hw, 0, 30, W, 40, 0x00406080u);
			bust_gfx_set_scene(hw, mode != 0);
			for (int i = 0; i < 40; i++) {
				int const x0 = 2 + (i * 31) % (W - 36), y0 = 2 + (i * 19) % (H - 28), kind = i % 5;
				bust_poly q = quad(x0, y0, x0 + 16 + i % 19, y0 + 12 + i % 13, (u32)(6000 - i * 100));
				for (int c = 0; c < 4; c++) {
					q.r[c] = (u8)(90 + i * 3 + c * 9); q.g[c] = (u8)(128 - c * 11); q.b[c] = (u8)(60 + i * 4);
				}
				q.texture = id;
				q.u[0] = q.u[3] = (s16)span[kind][0]; q.u[1] = q.u[2] = (s16)span[kind][1];
				q.v[2] = q.v[3] = (s16)span[kind][2];
				q.blend = (bust_blend)(i % 8 == 7 ? 0 : blends[i % 4]);
				bust_gfx_submit(hw, &q);
			}
			bust_gfx_set_scene(hw, false);
			bust_gfx_end(hw);
			memcpy(shot + (size_t)mode * W * H, bust_gfx_pixels(hw), (size_t)W * H * sizeof(u32));
			if (mode) {
				bust_gpu_list const *const l = &bust_vk_base(vk)->f.blended;
				for (int b = 0; b < l->batch_count; b++) {
					if (l->batches[b].mode && (l->batches[b].blend & 0xff) != BUST_BLEND_OPAQUE) {
						*(l->batches[b].blend & BUST_GPU_WHOLE ? &whole : &single) += l->batches[b].count / 6;
					}
				}
			}
		}
		int bad = 0, at = -1;
		for (int i = 0; shot && i < W * H; i++) {
			if ((shot[i] & 0xffffffu) != (shot[W * H + i] & 0xffffffu)) {
				bad++; at = i;
			}
		}
		printf("  blended passes: %d of %d pixels differ from the painter's order, %d polygons in two passes, %d in one\n", bad, W * H, whole, single);
		CHECK(shot && bad == 0, "blended passes: %d pixels differ from the painter's order (the last at %d, %d: %06x, %06x)",
			bad, at % W, at / W, at >= 0 ? shot[at] & 0xffffffu : 0, at >= 0 ? shot[W * H + at] & 0xffffffu : 0);
		/* of 40 polygons 35 are blended: 14 span STP-set texels alone (kinds 0 and 4), 21 a texel without the bit */
		CHECK(whole == 21 && single == 14, "blended passes: two passes where a texel without the STP bit is spanned alone (%d in two, %d in one)", whole, single);
		free(shot);
		bust_gfx_set_depth_mode(hw, BUST_DEPTH_SORT);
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

	/* The frame in 16 bits (bust_gfx_set_frame16, gfx_vk.c target_want): the colour target R5G6B5. An opaque pixel is the
	 * 24-bit frame's, each channel at one of the two of its 31, 63 and 31 levels the colour lies between (frame16_differ); a blended one is the blend of the stored colours,
	 * stored again (one such step over an opaque pixel: a level more); a polygon that shows the last
	 * frame shows those stored colours; a picture put into the target (bust_vk_upload_frame) is stored so too. The store's
	 * polygons are drawn by pipelines of the target's format, made again with it. A shader effect keeps the 24-bit target
	 * (its marks are the target's alpha), and the 16-bit one returns when it goes; the setting off, the frame is the 24-bit
	 * one again, pixel for pixel. Under both orders. */
	for (int mode = 0; mode < 2; mode++) {
		setenv("BUST_WEAK_GPU", "1", 1);
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_vk(hw, vk);
		bust_vk_set_store(vk, true);
		bust_gfx_set_depth_mode(hw, mode ? BUST_DEPTH_SCENE : BUST_DEPTH_SORT);
		bust_texture t;
		memset(&t, 0, sizeof t);
		t.w = t.h = 16;
		t.index = calloc(256, 1);
		t.clut_count = 1;
		t.clut = calloc(256, sizeof(u16));
		for (int i = 0; i < 256; i++) {
			t.index[i] = (u8)(1 + (i % 16 * 7 + i / 16 * 11) % 15);
			t.clut[i] = (u16)(0x8000u | (u32)((i * 2731 + 0x1234) & 0x7fff));
		}
		u32 const id = bust_gfx_upload_texture(hw, &t);
		free(t.index); free(t.clut);
		CHECK(id, "16-bit frame: the texture is uploaded");
		enum { PICTURES = 3, FRAMES = 4 };   /* opaque, the last frame shown (the first of them shows an opaque one), blended; the frames of a picture, each moved */
		u32 *const ref = malloc((size_t)W * H * PICTURES * FRAMES * sizeof(u32)), *const got = malloc((size_t)W * H * sizeof(u32));
		char const *const order = mode ? "the scene's depth" : "the painter's order";
		for (int k = 0; ref && got && k < PICTURES * FRAMES; k++) {
			frame16_scene(hw, mode, id, k / FRAMES == 2, k / FRAMES == 1, k % FRAMES);
			memcpy(ref + (size_t)k * W * H, bust_gfx_pixels(hw), (size_t)W * H * sizeof(u32));
		}
		CHECK(!bust_gfx_frame16(hw), "16-bit frame, %s: the frame is 24-bit until asked", order);
		bust_gfx_set_frame16(hw, true);
		frame16_scene(hw, mode, id, false, false, 0);
		if (!ref || !got || !bust_gfx_frame16(hw)) {
			printf("  the frame in 16 bits, %s: SKIP (the device draws into no such image)\n", order);
		} else {
			/* the store's pipelines of the new format are made behind the draws, and its views after them: frames until
			 * polygons are drawn from it */
			u32 stored = 0, resolved = 0;
			for (int f = 0; f < 6 * BUST_GPU_STORE_QUIET && !stored; f++) {
				frame16_scene(hw, mode, id, false, false, 0);
				bust_vk_warm_wait(vk);
				bust_vk_take_stored(vk, &stored, &resolved);
			}
			CHECK(stored > 0, "16-bit frame, %s: the store's polygons are drawn in the new format", order);
			int bad[PICTURES] = { 0, 0, 0 }, at = -1;
			for (int k = 0; k < PICTURES * FRAMES; k++) {
				frame16_scene(hw, mode, id, k / FRAMES == 2, k / FRAMES == 1, k % FRAMES);
				bad[k / FRAMES] += frame16_differ(ref + (size_t)k * W * H, bust_gfx_pixels(hw), k / FRAMES == 2 ? 509 : 254, &at);
			}
			CHECK(bad[0] == 0, "16-bit frame, %s: %d opaque pixels are not the 24-bit frame's at a level beside it (the last at %d, %d)", order, bad[0], at % W, at / W);
			CHECK(bad[1] == 0, "16-bit frame, %s: %d pixels differ where a polygon shows the last frame (the last at %d, %d)", order, bad[1], at % W, at / W);
			CHECK(bad[2] == 0, "16-bit frame, %s: %d pixels of the blended frames are two levels from the 24-bit frame's (the last at %d, %d)", order, bad[2], at % W, at / W);
			/* a picture put into the target */
			u32 *const pic = malloc((size_t)W * H * sizeof(u32));
			for (int i = 0; pic && i < W * H; i++) {
				pic[i] = 0xff000000u | (u32)((i * 2654435761u) >> 8);
			}
			int soft = -1;
			if (pic) {
				bust_vk_upload_frame(vk, pic, W, H);
				bust_vk_read(vk, got);
				soft = frame16_differ(pic, got, 127, &at);
			}
			CHECK(soft == 0, "16-bit frame, %s: %d pixels of a picture put into the target are not its colours at the nearest level", order, soft);
			free(pic);
			/* a shader effect: the 24-bit target while it is on */
			bust_vk_effect fx = { .shade = "vec3 fx_shade(vec3 c, vec3 sh, vec3 tx) { return c; }\n" };
			CHECK(bust_vk_set_effect(vk, &fx, err, sizeof err), "16-bit frame: the effect loads: %s", err);
			frame16_scene(hw, mode, id, false, false, 0);
			bool const fx24 = !bust_gfx_frame16(hw);
			bust_vk_set_effect(vk, NULL, NULL, 0);
			frame16_scene(hw, mode, id, false, false, 0);
			CHECK(fx24 && bust_gfx_frame16(hw), "16-bit frame, %s: 24-bit under a shader effect (%d), 16-bit again after it (%d)", order, fx24, bust_gfx_frame16(hw));
			int const again = frame16_differ(ref, bust_gfx_pixels(hw), 254, &at);
			CHECK(again == 0, "16-bit frame, %s: %d pixels differ after the effect", order, again);
			/* the setting off */
			bust_gfx_set_frame16(hw, false);
			int back = 0;
			for (int k = 0; k < FRAMES; k++) {
				frame16_scene(hw, mode, id, false, false, k);
				back += memcmp(ref + (size_t)k * W * H, bust_gfx_pixels(hw), (size_t)W * H * sizeof(u32)) != 0;
			}
			CHECK(!bust_gfx_frame16(hw) && back == 0, "16-bit frame, %s: the 24-bit frame again, %d of %d frames differ", order, back, FRAMES);
			printf("  the frame in 16 bits, %s: %d opaque pixels off the levels beside their colour, %d blended ones two levels away, %d wrong where the last frame shows, %d in a picture put there; %u draws from the store\n",
				order, bad[0], bad[2], bad[1], soft, stored);
		}
		free(ref); free(got);
		bust_gfx_set_frame16(hw, false);
		bust_gfx_set_depth_mode(hw, BUST_DEPTH_SORT);
		bust_gfx_attach_vk(hw, NULL);
		bust_gfx_destroy(hw);
		setenv("BUST_WEAK_GPU", "0", 1);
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

	/* The present of a frame twice the picture's sides (picture.frag at 2:1): nearest shows the texel before each pixel's
	 * centre, (2x, 2y), and no other texel of the 2 x 2 cell; linear shows the cell's mean. A frame of small rectangles,
	 * about a quarter of its cells holding texels that differ. */
	{
		bust_renderer *const hw = bust_gfx_create(W, H);
		bust_gfx_attach_vk(hw, vk);
		bust_gfx_begin(hw, 0x00102030u);
		for (int i = 0; i < W * H / 4; i++) {
			bust_gfx_draw_rect(hw, (i * 7) % W, (i * 13) % H, 1 + i % 3, 1 + i % 2, (u32)((u32)i * 2654435761u) & 0xffffffu);
		}
		bust_gfx_end(hw);
		u32 const *const fr = bust_gfx_pixels(hw);
		static u32 win[(W / 2) * (H / 2)];
		for (int lin = 0; lin < 2; lin++) {
			CHECK(bust_vk_present_read(vk, W / 2, H / 2, lin != 0, 0, 0, W / 2, H / 2, win), "present at 2:1: the present is read");
			int first = 0, mean = 0, mixed = 0;
			for (int y = 0; y < H / 2; y++) {
				for (int x = 0; x < W / 2; x++) {
					u32 const p = win[y * (W / 2) + x] & 0xffffffu;
					u32 const c[4] = { fr[2 * y * W + 2 * x] & 0xffffffu, fr[2 * y * W + 2 * x + 1] & 0xffffffu, fr[(2 * y + 1) * W + 2 * x] & 0xffffffu,
						fr[(2 * y + 1) * W + 2 * x + 1] & 0xffffffu };
					mixed += c[0] != c[1] || c[0] != c[2] || c[0] != c[3];
					first += p == c[0];
					bool near = true;
					for (int sh = 0; sh < 24; sh += 8) {
						int const sum = (int)(((c[0] >> sh) & 0xff) + ((c[1] >> sh) & 0xff) + ((c[2] >> sh) & 0xff) + ((c[3] >> sh) & 0xff));
						near = near && abs(4 * (int)((p >> sh) & 0xff) - sum) <= 4;
					}
					mean += near;
				}
			}
			printf("  present at 2:1, %s: of %d pixels %d show the texel (2x, 2y), %d the cell's mean; %d cells hold texels that differ\n",
				lin ? "linear" : "nearest", (W / 2) * (H / 2), first, mean, mixed);
			CHECK(mixed > (W / 2) * (H / 2) / 8, "present at 2:1: the frame has cells whose texels differ (%d)", mixed);
			CHECK(lin ? mean == (W / 2) * (H / 2) : first == (W / 2) * (H / 2), "present at 2:1, %s: %d pixels show the texel (2x, 2y), %d the cell's mean",
				lin ? "linear" : "nearest", first, mean);
			CHECK(lin ? first == (W / 2) * (H / 2) - mixed : mean == (W / 2) * (H / 2) - mixed, "present at 2:1, %s: a cell whose texels differ shows %s (%d, %d)",
				lin ? "linear" : "nearest", lin ? "no one texel" : "no mean", first, mean);
		}
		bust_gfx_attach_vk(hw, NULL);
		bust_gfx_destroy(hw);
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
