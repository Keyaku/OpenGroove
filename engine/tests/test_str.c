/* test_str.c — the MDEC decoder and the STR container.
 *
 * The first half needs no disc: bitstreams built by hand, with the pixels
 * worked out from the arithmetic in mdec.h. The second half decodes every
 * frame of every movie under <disc>/STR (raw sectors) when they are there. */
#include <stdio.h>
#include <string.h>

#include <dirent.h>

#include "../src/app/fmv.h"
#include "../src/format/assets.h"
#include "../src/format/mdec.h"
#include "../src/format/str.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* A bit writer for the stream's layout: 16-bit little-endian words, bits from
 * the top of each word. */
typedef struct {
	u8 buf[512];
	size_t bits;
} bw;

static void put(bw *const w, u32 const value, int const n)
{
	for (int i = n - 1; i >= 0; i--) {
		size_t const pos = w->bits++;
		size_t const word = pos / 16;
		int const bit = 15 - (int)(pos % 16);
		if ((value >> i) & 1) {
			u16 v = (u16)(w->buf[word * 2] | (w->buf[word * 2 + 1] << 8));
			v = (u16)(v | (1u << bit));
			w->buf[word * 2] = (u8)v;
			w->buf[word * 2 + 1] = (u8)(v >> 8);
		}
	}
}

/* The 8-byte header, then the blocks. */
static size_t frame_bytes(bw const *const w, u8 *const out, int const qscale)
{
	size_t const body = (w->bits + 15) / 16 * 2;
	out[0] = 0; out[1] = 0;
	out[2] = 0x00; out[3] = 0x38;
	out[4] = (u8)qscale; out[5] = 0;
	out[6] = 2; out[7] = 0;
	memcpy(out + 8, w->buf, body);
	return 8 + body;
}

static void put_block(bw *const w, int const dc)
{
	put(w, (u32)dc & 0x3ff, 10);
	put(w, 0x2, 2);   /* end of block */
}

int main(int const argc, char **const argv)
{
	printf("test: the MDEC on hand-built streams\n");
	u32 px[16 * 16];
	u8 data[600];

	/* A macroblock of six empty blocks: every pixel is grey (Y = 0 + 128). */
	{
		bw w; memset(&w, 0, sizeof(w));
		for (int i = 0; i < 6; i++) {
			put_block(&w, 0);
		}
		size_t const n = frame_bytes(&w, data, 1);
		bust_mdec_status const st = bust_mdec_decode(data, n, 16, 16, px);
		CHECK(st == BUST_MDEC_OK, "an empty macroblock decodes (%s)", bust_mdec_status_name(st));
		int bad = 0;
		for (int i = 0; i < 256; i++) {
			if (px[i] != 0xff808080u) {
				bad++;
			}
		}
		CHECK(bad == 0, "every pixel is mid grey (%d are not, first %08x)", bad, px[0]);
	}

	/* The first Y block with a DC of +100: dequantised to 100 * 2 = 200, and
	 * the IDCT of a lone DC is 200 * 23170 * 23170 / 2^32 = 24.9995, rounded to
	 * 25, in the top-left 8x8 only: Y = 153. Chroma blocks are empty. */
	{
		bw w; memset(&w, 0, sizeof(w));
		put_block(&w, 0); put_block(&w, 0);          /* Cr, Cb */
		put_block(&w, 100);                          /* Y top-left */
		put_block(&w, 0); put_block(&w, 0); put_block(&w, 0);
		size_t const n = frame_bytes(&w, data, 1);
		bust_mdec_status st = bust_mdec_decode(data, n, 16, 16, px);
		CHECK(st == BUST_MDEC_OK, "a DC block decodes (%s)", bust_mdec_status_name(st));
		CHECK(px[0] == 0xff999999u, "top-left pixel %08x (want ff999999)", px[0]);
		CHECK(px[7 * 16 + 7] == 0xff999999u, "the block's far corner %08x", px[7 * 16 + 7]);
		CHECK(px[8] == 0xff808080u && px[8 * 16] == 0xff808080u, "the other three blocks stay grey");
	}

	/* A negative DC and the chroma: Cr DC = +64 gives Cr = 128 * 0.125 = 16, and
	 * red rises by 1.402 * 16 = 22.4 -> 22, green falls by 0.7143 * 16 = 11.4
	 * -> 11: (150, 117, 128). */
	{
		bw w; memset(&w, 0, sizeof(w));
		put_block(&w, 64); put_block(&w, 0);         /* Cr = +64, Cb = 0 */
		for (int i = 0; i < 4; i++) {
			put_block(&w, 0);
		}
		size_t n = frame_bytes(&w, data, 1);
		bust_mdec_decode(data, n, 16, 16, px);
		CHECK(px[0] == 0xff967580u, "chroma: pixel %08x (want ff967580: R 150, G 117, B 128)", px[0]);
		CHECK(px[255] == 0xff967580u, "chroma covers the whole macroblock (%08x)", px[255]);
	}

	/* An AC coefficient through the escape code: run 0, level 8 puts
	 * (8 * quant[1] = 16) * qscale 1 + 4 >> 3 = 16 at the second position;
	 * the picture is antisymmetric left to right. */
	{
		bw w; memset(&w, 0, sizeof(w));
		put_block(&w, 0); put_block(&w, 0);
		put(&w, 0, 10);                  /* Y: DC 0 */
		put(&w, 0x1, 6);                 /* escape */
		put(&w, 0, 6);                   /* run 0 */
		put(&w, 8, 10);                  /* level 8 */
		put(&w, 0x2, 2);
		put_block(&w, 0); put_block(&w, 0); put_block(&w, 0);
		size_t n = frame_bytes(&w, data, 1);
		bust_mdec_status st = bust_mdec_decode(data, n, 16, 16, px);
		CHECK(st == BUST_MDEC_OK, "an escaped AC decodes (%s)", bust_mdec_status_name(st));
		u8 const left = (u8)(px[3] >> 8), right = (u8)(px[4] >> 8);
		CHECK(left != 128 && (int)left + (int)right == 256, "antisymmetric about grey (%u, %u)", left, right);
		/* The same position by its table code: (run 0, level 7) is
		 * `0000001010` then the sign. It dequantises to (7 * 16 + 4) >> 3 = 14, and
		 * the IDCT puts 14 * 23170 * 32138 / 2^32 = 2.43, rounded to 2, at the
		 * left edge and -2 at the right: grey 130 and 126. */
		bw v; memset(&v, 0, sizeof(v));
		put_block(&v, 0); put_block(&v, 0);
		put(&v, 0, 10); put(&v, 0x00a, 10); put(&v, 0, 1); put(&v, 0x2, 2);   /* DC 0, (0,7), +, end */
		put_block(&v, 0); put_block(&v, 0); put_block(&v, 0);
		n = frame_bytes(&v, data, 1);
		st = bust_mdec_decode(data, n, 16, 16, px);
		CHECK(st == BUST_MDEC_OK, "a table-coded AC decodes (%s)", bust_mdec_status_name(st));
		CHECK(px[0] == 0xff828282u, "left edge %08x (want grey 130)", px[0]);
		CHECK(px[7] == 0xff7e7e7eu, "right edge %08x (want grey 126)", px[7]);
	}

	/* The failure modes. */
	{
		bw w; memset(&w, 0, sizeof(w));
		for (int i = 0; i < 6; i++) {
			put_block(&w, 0);
		}
		size_t const n = frame_bytes(&w, data, 1);
		CHECK(bust_mdec_decode(data, 4, 16, 16, px) == BUST_MDEC_BAD_HEADER, "a short stream has no header");
		data[3] = 0x37;
		CHECK(bust_mdec_decode(data, n, 16, 16, px) == BUST_MDEC_BAD_HEADER, "the magic is checked");
		data[3] = 0x38; data[6] = 4;
		CHECK(bust_mdec_decode(data, n, 16, 16, px) == BUST_MDEC_BAD_HEADER, "versions 2 and 3 only");
	}

	/* Version 3 (NTSC-U's 989STUDI.STR): the DCs are size codes and differences on running sums, 4 times the 10-bit DC.
	 * Cr and Cb size 0 (chroma "00"), Y1 size 3 "101" with +5 "101", Y2..Y4 size 0 (luma "100"): Y's DC 20 in all four,
	 * as a version 2 macroblock writes it. */
	{
		bw w; memset(&w, 0, sizeof(w));
		put(&w, 0x0, 2); put(&w, 0x2, 2);   /* Cr */
		put(&w, 0x0, 2); put(&w, 0x2, 2);   /* Cb */
		put(&w, 0x5, 3); put(&w, 0x5, 3); put(&w, 0x2, 2);
		for (int i = 0; i < 3; i++) {
			put(&w, 0x4, 3); put(&w, 0x2, 2);
		}
		u8 v3[600];
		size_t const n3 = frame_bytes(&w, v3, 1);
		v3[6] = 3;
		u32 p3[16 * 16];
		CHECK(bust_mdec_decode(v3, n3, 16, 16, p3) == BUST_MDEC_OK, "a version 3 macroblock decodes");
		bw w2; memset(&w2, 0, sizeof(w2));
		put_block(&w2, 0); put_block(&w2, 0);
		for (int i = 0; i < 4; i++) {
			put_block(&w2, 20);
		}
		size_t const n2 = frame_bytes(&w2, data, 1);
		CHECK(bust_mdec_decode(data, n2, 16, 16, px) == BUST_MDEC_OK && !memcmp(px, p3, sizeof px), "version 3's DC sums as version 2's DC");
		data[6] = 2;
		CHECK(bust_mdec_decode(data, 8 + 4, 16, 16, px) == BUST_MDEC_TRUNCATED, "a cut stream is truncated");
		/* A code that is not in the table: 0000 0000 0000 0000 after a DC. */
		bw z; memset(&z, 0, sizeof(z));
		put_block(&z, 0); put_block(&z, 0); put(&z, 0, 10); put(&z, 0, 16);
		size_t n = frame_bytes(&z, data, 1);
		CHECK(bust_mdec_decode(data, n, 16, 16, px) == BUST_MDEC_BAD_CODE, "an unknown code is reported");
	}

	/* The movies, when the disc has them. */
	char const *const disc = argc > 1 ? argv[1] : "";
	char dir[1024];
	snprintf(dir, sizeof(dir), "%s/STR", disc);
	DIR *const d = disc[0] ? opendir(dir) : NULL;
	if (!d) {
		printf("test: the movies SKIP (no %s)\n", dir);
	} else {
		printf("test: the movies in %s\n", dir);
		struct dirent *e;
		int movies = 0;
		while ((e = readdir(d))) {
			size_t const len = strlen(e->d_name);
			if (len < 5 || strcmp(e->d_name + len - 4, ".STR")) {
				continue;
			}
			char path[1100];
			snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
			bust_str *s = bust_str_open(path);
			CHECK(s != NULL, "%s opens", e->d_name);
			if (!s) {
				continue;
			}
			movies++;
			bust_str_frame f;
			u32 expect = 1, frames = 0;
			u32 *const pix = bust_alloc(320 * 240 * sizeof(u32));
			int errors = 0, bad_order = 0;
			while (bust_str_next_frame(s, &f)) {
				if (f.number != expect) {
					bad_order++;
				}
				expect = f.number + 1;
				frames++;
				if (bust_mdec_decode(f.bits, f.size, f.width, f.height, pix) != BUST_MDEC_OK) {
					errors++;
				}
				CHECK(f.width == 320 && f.height == 240, "%s frame %u is %dx%d", e->d_name, f.number, f.width, f.height);
			}
			CHECK(frames > (strcmp(e->d_name, "989STUDI.STR") ? 300u : 30u), "%s has %u frames", e->d_name, frames);   /* NTSC-U's logo: 80, version 3 */
			CHECK(errors == 0, "%s: %d frames do not decode", e->d_name, errors);
			CHECK(bad_order == 0, "%s: %d frames out of order or missing", e->d_name, bad_order);
			u32 af = 0, rate = 0;
			s16 *pcm = bust_str_decode_audio(s, &af, &rate);
			CHECK(pcm && rate == 37800, "%s has 37.8 kHz audio", e->d_name);
			/* Audio and video run the same length: within a second. */
			double const secs = (double)bust_str_sector_count(s) / BUST_STR_SECTORS_PER_SECOND;
			CHECK(pcm && (double)af / rate > secs - 2.0 && (double)af / rate < secs + 1.0,
				"%s audio %.1f s against %.1f s of sectors", e->d_name, pcm ? (double)af / rate : 0.0, secs);
			printf("  %s: %u frames, %.1f s, no errors\n", e->d_name, frames, secs);
			bust_free(pcm);
			bust_free(pix);
			bust_str_close(s);
		}
		closedir(d);
		CHECK(movies > 0, "no movies found in %s", dir);
		/* From memory, as the pack hands it over (bust_assets_read + bust_str_open_owned): the same frames and audio. */
		bust_assets *as = bust_assets_open(disc);
		size_t n = 0;
		u8 *movie = bust_assets_read(as, "STR/FRIE_END.STR", &n);
		bust_str *const m = bust_str_open_owned(movie, n);
		char fpath[1100];
		snprintf(fpath, sizeof(fpath), "%s/FRIE_END.STR", dir);
		bust_fmv_stats sa, sb;
		bool const oa = bust_fmv_play(fpath, NULL, NULL, &sa), ob = m && bust_fmv_play_str(m, NULL, NULL, &sb);
		CHECK(oa && ob && sa.frames == sb.frames && sa.audio_frames == sb.audio_frames && sb.errors == 0,
			"FRIE_END from memory: %u / %u frames, %u / %u audio", sa.frames, ob ? sb.frames : 0, sa.audio_frames, ob ? sb.audio_frames : 0);
		bust_str_close(m);
		bust_assets_close(as);
	}

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
