/* test_texels.c — the texel kinds a GPU back end keeps beside a texture (src/gfx/texels.h): a 4-bit texture's cells and
 * palette rows, the kinds a box spans under a row, the wide form an index over 15 turns on, a direct texture's alpha,
 * the version a change of kinds takes, and the memo's answers; and the shaders' wrap of a texel into its texture. No disc
 * needed.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/gfx/texels.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { W = 16, H = 8, CLEAR = BUST_TEXELS_CLEAR, OPAQUE = BUST_TEXELS_OPAQUE, STP = BUST_TEXELS_STP };

/* A 16 x 8 4-bit texture: the left 8 columns index 1, the right 8 index 2, its top-left 4 x 4 cell index 0; two palette
 * rows: row 0 entry 0 clear, 1 opaque, 2 STP; row 1 entry 2 opaque too. */
static void make_texture(bust_texture *const t, u8 *const index, u16 *const clut)
{
	memset(t, 0, sizeof *t);
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			index[y * W + x] = x < 4 && y < 4 ? 0 : x < 8 ? 1 : 2;
		}
	}
	memset(clut, 0, 2 * 256 * sizeof *clut);
	clut[1] = 0x7fff; clut[2] = 0x801f;
	clut[256 + 1] = 0x03e0; clut[256 + 2] = 0x001f;
	t->w = W; t->h = H; t->index = index; t->clut = clut; t->clut_count = 2;
}

static void check_indexed(void)
{
	static u8 index[W * H];
	static u16 clut[2 * 256];
	bust_texture t;
	make_texture(&t, index, clut);
	bust_texels k;
	memset(&k, 0, sizeof k);
	u32 count = 0;
	bust_texels_palette(&k, &t, 2, &count);
	bust_texels_cells(&k, &t, W, H, 2, 1, 0, 0, W, H, &count);
	CHECK(!k.wide && k.ver > 0, "4-bit art keeps the narrow form, a version taken (%u)", k.ver);
	CHECK(bust_texels_of(&k, 1, W, H, 2, 0, 0, 0, 3, 3) == CLEAR, "the top-left cell is clear (%d)", bust_texels_of(&k, 1, W, H, 2, 0, 0, 0, 3, 3));
	CHECK(bust_texels_of(&k, 1, W, H, 2, 0, 4, 0, 7, 7) == OPAQUE, "the left half's other cells are opaque");
	CHECK(bust_texels_of(&k, 1, W, H, 2, 0, 8, 0, 15, 7) == STP, "the right half carries the STP bit under row 0");
	CHECK(bust_texels_of(&k, 1, W, H, 2, 1, 8, 0, 15, 7) == OPAQUE, "and is opaque under row 1");
	CHECK(bust_texels_of(&k, 1, W, H, 2, 0, 0, 0, 15, 7) == (CLEAR | OPAQUE | STP), "the whole texture: every kind");
	/* a box past an edge: the cells on the other side, not the whole texture */
	CHECK(bust_texels_of(&k, 1, W, H, 2, 0, 4, -2, 7, 1) == OPAQUE, "a box over the top edge: the bottom's cells with it (%d)", bust_texels_of(&k, 1, W, H, 2, 0, 4, -2, 7, 1));
	CHECK(bust_texels_of(&k, 1, W, H, 2, 0, -2, 4, 1, 7) == (OPAQUE | STP), "a box over the left edge: the right edge's cells with it (%d)", bust_texels_of(&k, 1, W, H, 2, 0, -2, 4, 1, 7));
	CHECK(bust_texels_of(&k, 1, W, H, 2, 0, 14, 0, 17, 3) == (CLEAR | STP), "a box over the right edge: the left edge's cells with it (%d)", bust_texels_of(&k, 1, W, H, 2, 0, 14, 0, 17, 3));
	CHECK(bust_texels_of(&k, 1, W, H, 2, 0, -1, 4, 16, 7) == (OPAQUE | STP), "a box wider than the texture: its rows' cells (%d)", bust_texels_of(&k, 1, W, H, 2, 0, -1, 4, 16, 7));
	CHECK(bust_texels_of(&k, 1, W, H, 2, 0, 5, 3, 4, 3) == (CLEAR | OPAQUE | STP), "a box turned inside out: every cell");

	/* the same kinds in other colours: no new version; a kind changed: a new one */
	u32 const v = k.ver;
	clut[1] = 0x1234;
	bust_texels_palette(&k, &t, 2, &count);
	CHECK(k.ver == v, "a palette animated within the kinds keeps the version");
	clut[1] = 0;
	bust_texels_palette(&k, &t, 2, &count);
	CHECK(k.ver != v && bust_texels_of(&k, 1, W, H, 2, 0, 4, 0, 7, 7) == CLEAR, "entry 1 turned clear: a new version, the cells clear");

	/* an index over 15: the wide form, kinds per cell and row */
	index[W * H - 1] = 200;
	clut[200] = 0x8000;
	bust_texels_palette(&k, &t, 2, &count);
	bust_texels_cells(&k, &t, W, H, 2, 1, W - 1, H - 1, 1, 1, &count);
	CHECK(k.wide, "an index over 15 turns the wide form on");
	CHECK(bust_texels_of(&k, 1, W, H, 2, 0, 12, 4, 15, 7) == STP, "the last cell under row 0 (%d)", bust_texels_of(&k, 1, W, H, 2, 0, 12, 4, 15, 7));
	CHECK(bust_texels_palette_keeps(&k, &t, 2), "the same palette keeps the wide cells");
	clut[200] = 0;
	CHECK(!bust_texels_palette_keeps(&k, &t, 2), "a palette that changes an entry's kind does not");
	bust_texels_free(&k);
	CHECK(!k.cells16 && !k.kinds && !k.trans && !k.wide, "freed");
}

static void check_direct(void)
{
	static u8 rgba[W * H * 4];
	for (int i = 0; i < W * H; i++) {
		rgba[i * 4 + 3] = i < W ? 0 : i < 2 * W ? 254 : 255;   /* row 0 transparent, row 1 STP, the rest opaque */
	}
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = W; t.h = H; t.direct = true; t.rgba = rgba;
	bust_texels k;
	memset(&k, 0, sizeof k);
	u32 count = 0;
	bust_texels_cells(&k, &t, W, H, 0, 1, 0, 0, W, H, &count);
	CHECK(bust_texels_of(&k, 2, W, H, 0, 0, 0, 0, 15, 3) == (CLEAR | STP | OPAQUE), "the top cells: all three kinds");
	CHECK(bust_texels_of(&k, 2, W, H, 0, 0, 0, 4, 15, 7) == OPAQUE, "the bottom cells: opaque");

	bust_texels_memo memo;
	memset(&memo, 0, sizeof memo);
	int const a = bust_texels_memo_of(&memo, 7, &k, 2, W, H, 0, 0, 0, 4, 15, 7);
	int const b = bust_texels_memo_of(&memo, 7, &k, 2, W, H, 0, 0, 0, 4, 15, 7);
	CHECK(a == OPAQUE && b == OPAQUE, "the memo answers as bust_texels_of, twice");
	CHECK(bust_texels_memo_of(&memo, 7, &k, 2, W, H, 0, 0, 0, 0, 15, 7) == (CLEAR | STP | OPAQUE), "another box: its own answer");
	bust_texels_free(&k);
}

/* The fragment shaders' wrap of a texel into its texture (vk/scene.frag main and up_index, gfx_gl.c scene_fs), in the
 * single-precision floats they work in: the texel less the size times the floor of (the texel + 0.5) x the size's
 * reciprocal, the reciprocal rounded as the vertex shader's division rounds it. It must be the whole-number remainder
 * for every size a plane can have (a texture's side to 8191, held at up to four times it) and every texel a polygon's
 * coordinates reach, the ones on either side of each multiple of the size first. */
static int wrap_of(volatile float const texel, volatile float const size)
{
	volatile float const recip = 1.0f / size;
	volatile float const half = texel + 0.5f;
	volatile float const q = floorf(half * recip);
	volatile float const prod = size * q;
	return (int)(texel - prod);
}

static void check_wrap(void)
{
	int bad = 0;
	for (int size = 1; size <= 4 * 8191 && bad < 5; size += size < 4200 ? 1 : 7) {
		for (int k = -40; k <= 40 && bad < 5; k++) {
			for (int d = -2; d <= 2; d++) {
				int const texel = k * size + d, want = ((texel % size) + size) % size;
				if (texel < -1000000 || texel > 1000000) {
					continue;
				}
				int const got = wrap_of((float)texel, (float)size);
				if (got != want) {
					CHECK(false, "texel %d wraps into a size of %d as %d (%d)", texel, size, want, got); bad++;
				}
			}
		}
	}
	/* every texel of a wide range, for the sizes that are and are not a power of two */
	static int const sizes[] = { 1, 2, 3, 5, 7, 16, 24, 48, 63, 64, 96, 100, 127, 128, 192, 255, 256, 384, 511, 640, 768, 1023, 3072, 4095, 8191 };
	for (size_t i = 0; i < sizeof sizes / sizeof sizes[0] && bad < 5; i++) {
		int const size = sizes[i];
		for (int texel = -70000; texel <= 70000; texel++) {
			int const want = ((texel % size) + size) % size, got = wrap_of((float)texel, (float)size);
			if (got != want) {
				CHECK(false, "texel %d wraps into a size of %d as %d (%d)", texel, size, want, got);
				if (++bad >= 5) {
					break;
				}
			}
		}
	}
}

int main(void)
{
	check_indexed();
	check_direct();
	check_wrap();
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
