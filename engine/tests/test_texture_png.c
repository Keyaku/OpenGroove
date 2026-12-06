/* test_texture_png.c — a texture to PNGs and back is exact: every texture in
 * the disc's DFS files (given a disc tree), and the awkward colours by hand. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>

#include "../src/format/formats.h"
#include "../src/format/texture.h"
#include "../src/pack/texture_png.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static bool same(bust_texture const *const a, bust_texture const *const b)
{
	if (a->w != b->w || a->h != b->h || a->direct != b->direct) {
		return false;
	}
	if (a->direct) {
		return !memcmp(a->rgba, b->rgba, (size_t)a->w * a->h * 4);
	}
	if (a->clut_count != b->clut_count) {
		printf("  clut rows %u vs %u\n", a->clut_count, b->clut_count); return false;
	}
	if (memcmp(a->index, b->index, (size_t)a->w * a->h)) {
		printf("  index plane differs\n");
	}
	for (size_t i = 0; i < (size_t)a->clut_count * 256; i++) {
		if (a->clut[i] != b->clut[i]) {
			printf("  clut[%zu] (row %zu, col %zu): %04x became %04x\n", i, i / 256, i % 256, a->clut[i], b->clut[i]); break;
		}
	}
	return !memcmp(a->index, b->index, (size_t)a->w * a->h)
		&& !memcmp(a->clut, b->clut, (size_t)a->clut_count * 256 * sizeof(u16));
}

static bool round_trip(bust_texture const *const t)
{
	bust_texture_pngs p;
	if (!bust_texture_encode(t, &p)) {
		return false;
	}
	bust_texture back;
	bool const ok = bust_texture_decode(p.main_png, p.main_len, p.pal_png, p.pal_len, &back) && same(t, &back);
	if (!ok && getenv("BUST_DUMP_FAIL")) {
		FILE *f = fopen("/tmp/fail_main.png", "wb");
		if (f) {
			fwrite(p.main_png, 1, p.main_len, f); fclose(f);
		}
		f = fopen("/tmp/fail_pal.png", "wb");
		if (f && p.pal_png) {
			fwrite(p.pal_png, 1, p.pal_len, f); fclose(f);
		}
		f = fopen("/tmp/fail_pal.raw", "wb");
		if (f && !t->direct) {
			for (size_t i = 0; i < (size_t)t->clut_count * 256; i++) {
				u16 const c = t->clut[i]; u8 px[4];
				u32 const stp = (c >> 15) & 1, rgb = c & 0x7fff;
				px[0] = (u8)(((c & 31) << 3) | ((c & 31) >> 2)); px[1] = (u8)((((c >> 5) & 31) << 3) | (((c >> 5) & 31) >> 2));
				px[2] = (u8)((((c >> 10) & 31) << 3) | (((c >> 10) & 31) >> 2)); px[3] = (u8)(!rgb && !stp ? 0 : (stp ? 254 : 255));
				fwrite(px, 1, 4, f);
			}
			fclose(f);
		}
	}
	if (ok) {
		bust_texture_free(&back);
	}
	bust_free(p.main_png);
	bust_free(p.pal_png);
	return ok;
}

int main(int const argc, char **const argv)
{
	/* Every colour class: the transparent texel, opaque colours, black with the
	 * semi-transparency bit, white, and a colour whose 5-bit fields are all
	 * distinct, in two palette rows. */
	printf("test: palette colours\n");
	{
		bust_texture t;
		memset(&t, 0, sizeof(t));
		t.w = 16; t.h = 4; t.clut_count = 2;
		t.index = bust_alloc(64);
		t.clut = bust_calloc(2 * 256, sizeof(u16));
		for (int i = 0; i < 64; i++) {
			t.index[i] = (u8)(i * 7);
		}
		t.clut[0] = 0x0000;          /* transparent */
		t.clut[1] = 0x8000;          /* black, semi-transparent bit */
		t.clut[2] = 0x7fff;          /* white */
		t.clut[3] = 0xffff;          /* white with the bit */
		t.clut[4] = 0x0001;          /* the darkest red */
		t.clut[5] = (u16)(3 | (17 << 5) | (30 << 10));
		for (int i = 6; i < 512; i++) {
			t.clut[i] = (u16)((i * 2579) & 0xffff);
		}
		CHECK(round_trip(&t), "an indexed texture with every colour class round-trips");
		bust_texture_free(&t);

		memset(&t, 0, sizeof(t));
		t.w = 3; t.h = 2; t.direct = true;
		t.rgba = bust_alloc(24);
		for (int i = 0; i < 24; i++) {
			t.rgba[i] = (u8)(i * 11);
		}
		CHECK(round_trip(&t), "a direct texture round-trips");
		bust_texture_free(&t);
	}

	char const *const disc = argc > 1 ? argv[1] : "";
	static char const *dirs[] = { "STAGEE", "PLAYER1E", "PLAYER3E", "DFS1" };
	int textures = 0, bad = 0;
	for (size_t d = 0; disc[0] && d < sizeof(dirs) / sizeof(dirs[0]); d++) {
		char path[1100];
		snprintf(path, sizeof(path), "%s/%s", disc, dirs[d]);
		DIR *const dir = opendir(path);
		if (!dir) {
			continue;
		}
		struct dirent *e;
		while ((e = readdir(dir))) {
			size_t const n = strlen(e->d_name);
			if (n < 5 || strcmp(e->d_name + n - 4, ".DFS")) {
				continue;
			}
			snprintf(path, sizeof(path), "%s/%s/%s", disc, dirs[d], e->d_name);
			blob b;
			if (!blob_read_file(&b, path)) {
				continue;
			}
			dfs_archive ar;
			if (dfs_open(&ar, b.data, b.size)) {
				for (u32 i = 0; i < ar.count; i++) {
					u32 sz = 0;
					u8 const *p = dfs_entry_data(&ar, i, &sz);
					if (!p || sz < 8 || le32(p) != 0x10) {
						continue;
					}
					bust_texture t;
					if (!bust_tim_decode(p, sz, &t)) {
						continue;
					}
					textures++;
					if (!round_trip(&t)) {
						bad++; printf("  mismatch: %s/%s entry %u (%ux%u, direct %d, clut rows %u)\n", dirs[d], e->d_name, i, t.w, t.h, t.direct, t.clut_count);
					}
					bust_texture_free(&t);
				}
				dfs_close(&ar);
			}
			blob_free(&b);
		}
		closedir(dir);
	}
	if (disc[0]) {
		printf("test: %d textures from the disc's DFS files\n", textures);
		CHECK(textures > 20, "found %d textures", textures);
		CHECK(bad == 0, "%d textures do not round-trip", bad);
	} else {
		printf("test: the disc's textures SKIP (no disc tree)\n");
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
