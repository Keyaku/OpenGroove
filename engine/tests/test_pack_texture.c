/* test_pack_texture.c — a texture read from a pack: the disc's own TIM (what a pack holds), and an older pack's PNGs.
 * A pack is made here with one archive of two entries, the same hand-built TIM in each form; both come back as the
 * texture the TIM decodes to. No disc needed. */
#include <stdio.h>
#include <string.h>

#include <unistd.h>

#include "../src/format/assets.h"
#include "../src/format/texture.h"
#include "../src/pack/pack.h"
#include "../src/pack/texture_png.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static bool same(bust_texture const *a, bust_texture const *const b)
{
	if (a->w != b->w || a->h != b->h || a->direct != b->direct || a->clut_count != b->clut_count) {
		return false;
	}
	if (a->index && memcmp(a->index, b->index, (size_t)a->w * a->h)) {
		return false;
	}
	if (a->rgba && memcmp(a->rgba, b->rgba, (size_t)a->w * a->h * 4)) {
		return false;
	}
	return !a->clut_count || !memcmp(a->clut, b->clut, (size_t)a->clut_count * 256 * sizeof(u16));
}

int main(void)
{
	printf("test: a pack's textures\n");
	/* a 4-bit TIM of 16 x 2 texels with one palette row */
	u8 tim[8 + 12 + 32 + 12 + 16], *p = tim;
	wr32(p, 0x10); wr32(p + 4, 0x08); p += 8;
	wr32(p, 12 + 32); wr16(p + 4, 0); wr16(p + 6, 480); wr16(p + 8, 16); wr16(p + 10, 1); p += 12;
	for (int i = 0; i < 16; i++, p += 2) {
		wr16(p, (u16)(i * 0x0843 | (i == 5 ? 0x8000 : 0)));
	}
	wr32(p, 12 + 16); wr16(p + 4, 320); wr16(p + 6, 0); wr16(p + 8, 4); wr16(p + 10, 2); p += 12;
	for (int i = 0; i < 16; i++) {
		*p++ = (u8)(i * 17 ^ 0x5a);
	}
	bust_texture want;
	CHECK(bust_tim_decode(tim, sizeof tim, &want) && want.w == 16 && want.h == 2 && !want.direct, "the TIM decodes (16 x 2, indexed)");
	bust_texture cut = want;
	cut.index = bust_alloc(32);
	if (cut.index) {
		memcpy(cut.index, want.index, 32);
		CHECK(!bust_texture_crop(&cut, 10, 0, 7, 1) && cut.w == 16, "a rectangle past the edge is refused");
		CHECK(bust_texture_crop(&cut, 3, 1, 5, 1) && cut.w == 5 && cut.h == 1 && !memcmp(cut.index, want.index + 16 + 3, 5), "a rectangle of it alone");
		bust_free(cut.index);
	}
	bust_texture_pngs png;
	CHECK(bust_texture_encode(&want, &png) && png.main_png && png.pal_png, "its PNGs are made");

	char path[256];
	snprintf(path, sizeof path, "/tmp/bust-test-tex-%d.bustpak", (int)getpid());
	bust_pack_writer *w = bust_pack_writer_create(path);
	static char const index[] = "BUSTARC 1\n0 tex 0 8 320 0 4 2\n1 tex 0 8 320 0 4 2\n";
	bool ok = w && bust_pack_writer_add(w, "arc/DFS1/T.DFS/index", BUST_PACK_DATA, (u8 const *)index, sizeof index - 1, true);
	ok = ok && bust_pack_writer_add(w, "arc/DFS1/T.DFS/000.tim", BUST_PACK_DATA, tim, sizeof tim, true);
	ok = ok && bust_pack_writer_add(w, "arc/DFS1/T.DFS/001.png", BUST_PACK_PNG, png.main_png, png.main_len, false);
	ok = ok && bust_pack_writer_add(w, "arc/DFS1/T.DFS/001.pal.png", BUST_PACK_PNG, png.pal_png, png.pal_len, false);
	ok = w && bust_pack_writer_finish(w) && ok;
	CHECK(ok, "the pack is written");
	bust_assets *a = ok ? bust_assets_open_pack_file(path) : NULL;
	bust_archive *ar = a ? bust_assets_archive(a, "DFS1/T.DFS") : NULL;
	CHECK(ar && bust_archive_count(ar) == 2 && bust_archive_kind(ar, 0) == BUST_ENTRY_TEXTURE, "the archive opens: two textures");
	if (ar) {
		bust_texture t;
		bool const a0 = bust_archive_texture(ar, 0, &t);
		CHECK(a0 && same(&t, &want), "the TIM entry gives the TIM's texture");
		if (a0) {
			bust_texture_free(&t);
		}
		bool const a1 = bust_archive_texture(ar, 1, &t);
		CHECK(a1 && same(&t, &want), "the PNG entries give the same texture");
		if (a1) {
			bust_texture_free(&t);
		}
		u32 flags = 0;
		u16 rect[4] = { 0 };
		CHECK(bust_archive_tim_place(ar, 0, &flags, rect) && flags == 8 && rect[0] == 320 && rect[2] == 4 && rect[3] == 2,
			"the texture's place in VRAM is the index's");
	}
	if (a) {
		bust_assets_close(a);
	}
	/* a TIM entry cut short is no texture */
	w = bust_pack_writer_create(path);
	ok = w && bust_pack_writer_add(w, "arc/DFS1/T.DFS/index", BUST_PACK_DATA, (u8 const *)index, sizeof index - 1, true);
	ok = ok && bust_pack_writer_add(w, "arc/DFS1/T.DFS/000.tim", BUST_PACK_DATA, tim, sizeof tim - 9, true);
	ok = w && bust_pack_writer_finish(w) && ok;
	a = ok ? bust_assets_open_pack_file(path) : NULL;
	ar = a ? bust_assets_archive(a, "DFS1/T.DFS") : NULL;
	bust_texture t;
	CHECK(ar && !bust_archive_texture(ar, 0, &t), "a TIM entry cut short is refused");
	CHECK(ar && !bust_archive_texture(ar, 1, &t), "an entry with neither form is refused");
	if (a) {
		bust_assets_close(a);
	}
	remove(path);
	bust_free(png.main_png);
	bust_free(png.pal_png);
	bust_texture_free(&want);
	if (failures) {
		printf("\n%d check(s) FAILED\n", failures); return 1;
	}
	printf("\nall tests PASSED\n");
	return 0;
}
