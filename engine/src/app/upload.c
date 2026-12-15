/* upload.c — see upload.h. */
#include "upload.h"

#include <string.h>

#include "../pack/jpeg.h"
#include "../script/page.h"

static u32 entry_upload(bust_renderer *const r, bust_archive *const ar, u32 const entry, int *const w, int *const h, int const scene)
{
	bust_texture t;
	if (!ar || !bust_archive_texture(ar, entry, &t)) {
		return 0;
	}
	t.scene = (u8)scene;
	if (w) {
		*w = (int)t.w;
	}
	if (h) {
		*h = (int)t.h;
	}
	u32 const id = bust_gfx_upload_texture(r, &t);
	bust_texture_free(&t);   /* what the renderer did not take */
	return id;
}

u32 bust_upload_entry(bust_renderer *const r, bust_archive *const ar, u32 const entry, int *const w, int *const h)
{
	return entry_upload(r, ar, entry, w, h, BUST_SCENE_NONE);
}

u32 bust_upload_scene_entry(bust_renderer *const r, bust_archive *const ar, u32 const entry)
{
	return entry_upload(r, ar, entry, NULL, NULL, BUST_SCENE_DANCER);
}

u32 bust_upload_art(bust_renderer *const r, bust_assets *const a, char const *const key, int i, int *const w, int *const h)
{
	u32 e;
	bust_archive *const ar = bust_art_archive(a, key, i, &e);
	return ar ? bust_upload_entry(r, ar, e, w, h) : 0;
}

u32 bust_upload_image(bust_renderer *const r, u8 const *const png, size_t const size, int *const w, int *const h)
{
	bust_image im;
	if (!bust_image_decode(png, size, &im)) {
		return 0;
	}
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = im.width;
	t.h = im.height;
	t.direct = true;
	t.rgba = bust_alloc((size_t)im.width * im.height * 4);
	if (!t.rgba) {
		bust_free(im.pixels); return 0;
	}
	for (size_t i = 0; i < (size_t)im.width * im.height; i++) {
		u8 const *const p = im.pixels + i * (size_t)im.channels;
		u8 const red = p[0], g = im.channels >= 3 ? p[1] : p[0], b = im.channels >= 3 ? p[2] : p[0], a = im.channels == 4 ? p[3] : 255;
		t.rgba[4 * i] = red; t.rgba[4 * i + 1] = g; t.rgba[4 * i + 2] = b; t.rgba[4 * i + 3] = a < 128 ? 0 : 255;
	}
	bust_free(im.pixels);
	*w = (int)t.w;
	*h = (int)t.h;
	u32 const id = bust_gfx_upload_texture(r, &t);
	bust_texture_free(&t);
	return id;
}
