/* test_tim.c — the TIM reader.
 *
 * The TIM flags word: bits 0..1 are the pixel mode (0 4bpp, 1 8bpp, 2 16bpp,
 * 3 24bpp), bit 3 says a CLUT block is present. The disc's TIMs are 0x08
 * (a CLUT, 4bpp) and 0x09 (a 256x1 CLUT, 8bpp: the title halves and the
 * dancers' face pages).
 *
 * The test builds TIMs of each kind and checks that the reader agrees
 * with the format, and then reads the disc's own TIMs to check that
 * they decode.
 */
#include <stdio.h>
#include <string.h>

#include "../src/format/formats.h"
#include "../src/util/bust_a_groove.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* Builds a TIM in memory: a magic, the flags, an optional CLUT block and
 * an image block. */
static u8 *build_tim(u32 const flags, bool const with_clut, u16 const w, u16 const h, size_t *const out_size)
{
	u16 const cw = (flags & 3) == 1 ? 256 : 16, ch = (flags & 3) == 1 ? 1 : 16;
	size_t const clut_bytes = with_clut ? (size_t)cw * ch * 2 : 0;
	size_t const clut_block = with_clut ? (12 + clut_bytes) : 0;
	size_t const img_bytes = (size_t)w * h * 2;   /* the header's w x h 16-bit words */
	size_t const img_block = 12 + img_bytes;
	size_t size = 8 + clut_block + img_block;
	u8 *const d = bust_calloc(size, 1);
	size_t o = 0;
	/* the magic and the flags */
	d[0] = 0x10;
	memcpy(d + 4, &flags, 4);
	o = 8;
	if (with_clut) {
		u32 const cs = (u32)clut_block;
		memcpy(d + o, &cs, 4);
		memcpy(d + o + 8, &cw, 2);
		memcpy(d + o + 10, &ch, 2);
		o += clut_block;
	}
	u32 const isz = (u32)img_block;
	memcpy(d + o, &isz, 4);
	memcpy(d + o + 8, &w, 2);
	memcpy(d + o + 10, &h, 2);
	/* the pixel data: a gradient of indices */
	for (size_t i = 0; i < img_bytes; i++) {
		d[o + 12 + i] = (u8)(i * 7);
	}
	*out_size = size;
	return d;
}

int main(int const argc, char **const argv)
{
	char const *const disc = argc > 1 ? argv[1] : ".";

	/* The flags: bit 3 is the CLUT, bits 0..1 the mode. */
	{
		size_t sz;
		u8 *const d = build_tim(0x09, true, 64, 82, &sz);
		tim_info t;
		CHECK(tim_parse(d, sz, &t), "a TIM with flags 0x09 parses");
		CHECK(t.has_clut, "flags 0x09 has a CLUT");
		CHECK(t.pmode == 1, "flags 0x09 is 8bpp (got %u)", t.pmode);
		CHECK(t.clut_w == 256 && t.clut_h == 1, "the CLUT is 256x1");
		CHECK(t.image_w == 64 && t.image_h == 82, "the image is 64x82");
		/* And it decodes. */
		u32 const w = t.image_w * 2;
		u8 *const out = bust_alloc((size_t)w * t.image_h * 4);
		u32 const n = tim_decode_rgba(&t, 0, out, w * t.image_h * 4);
		CHECK(n == w * t.image_h * 4, "the 0x09 TIM decodes (%u bytes)", n);
		bust_free(out);
		bust_free(d);
	}
	{
		size_t sz;
		u8 *const d = build_tim(0x08, true, 64, 82, &sz);
		tim_info t;
		CHECK(tim_parse(d, sz, &t), "a TIM with flags 0x08 parses");
		CHECK(t.has_clut, "flags 0x08 has a CLUT");
		CHECK(t.pmode == 0, "flags 0x08 is 4bpp (got %u)", t.pmode);
		bust_free(d);
	}
	{
		/* No CLUT: bit 3 clear. */
		size_t sz;
		u8 *const d = build_tim(0x02, false, 32, 32, &sz);
		tim_info t;
		CHECK(tim_parse(d, sz, &t), "a TIM with flags 0x02 parses");
		CHECK(!t.has_clut, "flags 0x02 has no CLUT");
		CHECK(t.pmode == 2, "flags 0x02 is 16bpp (got %u)", t.pmode);
		bust_free(d);
	}

	/* The disc's own TIMs: the ones with flags 0x09 must decode. */
	{
		char path[1024];
		snprintf(path, sizeof(path), "%s/DFS1/MODESEL.DFS", disc);
		blob f;
		if (!blob_read_file(&f, path)) {
			printf("no MODESEL.DFS; the disc's check is skipped\n");
		} else {
			int found = 0, decoded = 0;
			/* The DFS's own directory: the entry count at 4, then the
			 * (offset, size) pairs at 8. Only the entries are real
			 * resources - a byte scan would find the magic inside
			 * other data. */
			u32 count = 0;
			memcpy(&count, f.data + 4, 4);
			for (u32 e = 0; e < count && 8 + 8 * (e + 1) <= f.size; e++) {
				u32 off = 0, size = 0;
				memcpy(&off, f.data + 8 + 8 * e, 4);
				memcpy(&size, f.data + 8 + 8 * e + 4, 4);
				if (off + size > f.size) {
					continue;
				}
				if (f.data[off] != 0x10 || f.data[off + 1] ||
					f.data[off + 2] || f.data[off + 3]) {
					continue;
				}
				tim_info t;
				if (!tim_parse(f.data + off, size, &t)) {
					continue;
				}
				if (t.flags != 0x09 && t.flags != 0x08) {
					continue;
				}
				found++;
				/* Every one of the disc's TIMs has a CLUT, and 0x09 is
				 * the 8bpp one. */
				u32 const want = (t.flags & 0x1) ? 1 : 0;
				if (!t.has_clut || t.pmode != want) {
					printf("FAIL: a disc TIM with flags 0x%02x reads as pmode %u, "
						"clut %s\n", t.flags, t.pmode,
						t.has_clut ? "yes" : "no");
					failures++;
					continue;
				}
				u32 const w = (t.pmode == 0) ? t.image_w * 4 : t.image_w * 2;
				u8 *const out = bust_alloc((size_t)w * t.image_h * 4);
				u32 const n = tim_decode_rgba(&t, 0, out, w * t.image_h * 4);
				if (n == w * t.image_h * 4) {
					decoded++;
				}
				bust_free(out);
			}
			printf("  the disc's TIMs with flags 0x08/0x09: %d found, %d decoded\n",
				found, decoded);
			CHECK(found > 0, "the disc has TIMs with flags 0x08/0x09");
			CHECK(found == decoded, "every one of them decodes");
			blob_free(&f);
		}
	}

	/* An 8bpp TIM whose CLUT is narrower than its indices: the lookup stays inside the palette (out of range = transparent),
	 * and a CLUT block size that does not cover its palette is refused. */
	{
		size_t sz;
		u8 *const d = build_tim(0x09, true, 8, 4, &sz);
		u16 const cw = 16, ch = 1;
		memcpy(d + 8 + 8, &cw, 2);
		memcpy(d + 8 + 10, &ch, 2);
		tim_info t;
		CHECK(tim_parse(d, sz, &t), "a 16-wide CLUT in an 8bpp TIM parses");
		u8 *const rgba = bust_calloc((size_t)t.image_w * 2 * t.image_h * 4, 1);
		u32 const got = tim_decode_rgba(&t, 0, rgba, t.image_w * 2 * t.image_h * 4);
		CHECK(got == t.image_w * 2 * t.image_h * 4, "it decodes (%u)", got);
		bool ok = true;
		for (u32 i = 0; i < t.image_w * 2 * t.image_h; i++) {
			if (t.pixels[i] >= 16 && rgba[i * 4 + 3] != 0) {
				ok = false;
			}
		}
		CHECK(ok, "an index past the CLUT is transparent");
		bust_free(rgba);
		u32 small = 12 + 4;   /* the block says it is smaller than its palette */
		memcpy(d + 8, &small, 4);
		CHECK(!tim_parse(d, sz, &t), "a CLUT block smaller than its palette is refused");
		small = 0xfffffff0u;
		memcpy(d + 8, &small, 4);
		CHECK(!tim_parse(d, sz, &t), "a CLUT block past the buffer is refused");
		bust_free(d);
	}

	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
