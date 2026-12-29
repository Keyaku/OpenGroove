/* test_xacodec.c — XA-ADPCM sound coded exactly (pack/xacodec.h), and the sectors' packed form with the sound apart
 * (pack/cdsector.h).
 *
 * Without a disc: sound encoded here from a made-up stereo signal (a plain ADPCM encoder: the filter and range with the
 * least error a unit) comes back byte for byte, from a blank model and from a trained one, whole and in chunks, mono
 * and stereo, and takes less room than its bytes; so do random bytes, every parameter value among them; a model's
 * stored form reads back; damaged streams and models do no harm. Sectors packed with their sound apart come back byte
 * for byte through the sector reader, and a song's pack entry made of them plays back the same sectors through the
 * music player's chunk reader. With <disc>: one song of every XA file comes back, in the pack's chunks. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/format/assets.h"
#include "../src/format/music.h"
#include "../src/pack/cdsector.h"
#include "../src/pack/pack.h"
#include "../src/pack/crc32.h"
#include "../src/pack/xacodec.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static u32 seed = 11;
static u32 rnd(void) { seed = seed * 1664525u + 1013904223u; return seed >> 8; }

static int const k0[4] = { 0, 60, 115, 98 }, k1[4] = { 0, 0, -52, -55 };

/* One unit (28 samples of `pcm`, a stride apart) encoded with the filter and range of least error; the decoder's two
 * last samples in h. Its nibbles and its parameter byte. */
static u8 unit_encode(s16 const *pcm, int const stride, s32 h[2], u8 nib[28])
{
	u8 best_par = 0, best[28];
	s64 best_err = -1;
	s32 best_h[2] = { 0, 0 };
	for (int filt = 0; filt < 4; filt++) {
		for (int range = 0; range <= 12; range++) {
			s32 p1 = h[0], p2 = h[1];
			s64 err = 0;
			u8 out[28];
			for (int j = 0; j < 28; j++) {
				s32 const pred = (k0[filt] * p1 + k1[filt] * p2 + 32) >> 6;
				s32 q = ((pcm[j * stride] - pred) * (1 << range) + 2048) >> 12;
				if (q > 7) {
					q = 7;
				}
				if (q < -8) {
					q = -8;
				}
				s32 v = ((q * 4096) >> range) + pred;
				if (v > 32767) {
					v = 32767;
				}
				if (v < -32768) {
					v = -32768;
				}
				err += (s64)(v - pcm[j * stride]) * (v - pcm[j * stride]);
				out[j] = (u8)(q & 15);
				p2 = p1;
				p1 = v;
			}
			if (best_err < 0 || err < best_err) {
				best_err = err;
				best_par = (u8)(filt << 4 | range);
				memcpy(best, out, 28);
				best_h[0] = p1; best_h[1] = p2;
			}
		}
	}
	memcpy(nib, best, 28);
	h[0] = best_h[0]; h[1] = best_h[1];
	return best_par;
}

/* `sectors` sectors of sound (BUST_XAC_SECTOR bytes each) from a made-up signal: two tones and some noise, the right
 * channel mostly the left under stereo. */
static u8 *music(u32 sectors, bool stereo)
{
	u32 const frames = sectors * 18 * (stereo ? 4 : 8) * 28;
	s16 *pcm = malloc((size_t)frames * 2 * sizeof *pcm);
	u8 *const out = calloc(sectors, BUST_XAC_SECTOR);
	for (u32 i = 0; i < frames; i++) {
		double const t = i / 37800.0, env = 0.5 + 0.5 * sin(t * 1.7);
		double const l = env * (9000 * sin(t * 2764.6) + 5000 * sin(t * 691.2 + 1.0)) + (int)(rnd() % 600) - 300;
		double const r = 0.8 * l + env * 2500 * sin(t * 4398.2) + (int)(rnd() % 600) - 300;
		pcm[i * 2] = (s16)l;
		pcm[i * 2 + 1] = (s16)r;
	}
	s32 h[2][2] = { { 0, 0 }, { 0, 0 } };
	u32 at[2] = { 0, 0 };
	for (u32 g = 0; g < sectors * 18; g++) {
		u8 *grp = out + (size_t)g * BUST_XAC_GROUP;
		for (int u = 0; u < 8; u++) {
			int const ch = stereo ? u & 1 : 0;
			u8 nib[28];
			grp[u] = unit_encode(pcm + (size_t)at[ch] * 2 + ch, 2, h[ch], nib);
			at[ch] += 28;
			for (int j = 0; j < 28; j++) {
				grp[8 + j * 4 + (u >> 1)] |= (u8)(u & 1 ? nib[j] << 4 : nib[j]);
			}
		}
	}
	free(pcm);
	return out;
}

/* Codes the sound in chunks of `per` sectors from `start`, decodes them, compares; the coded length (0: failed). */
static size_t round_trip(char const *const what, u8 const *sound, u32 sectors, u8 const *stereo, u32 const per, bust_xac_model const *start)
{
	size_t total = 0;
	bool same = true;
	bust_xac_decoder *const d = malloc(sizeof *d);
	u8 back[BUST_XAC_SECTOR];
	for (u32 at = 0; at < sectors; at += per) {
		u32 const n = sectors - at < per ? sectors - at : per;
		size_t len = 0;
		u8 *x = bust_xac_encode(sound + (size_t)at * BUST_XAC_SECTOR, n, stereo + at, start, &len);
		if (!x) {
			same = false; break;
		}
		bust_xac_decode_begin(d, x, len, start);
		for (u32 i = 0; i < n; i++) {
			if (!bust_xac_decode_sector(d, stereo[at + i], back) || memcmp(back, sound + (size_t)(at + i) * BUST_XAC_SECTOR, BUST_XAC_SECTOR)) {
				same = false;
			}
		}
		total += len;
		bust_free(x);
	}
	free(d);
	CHECK(same, "%s: comes back byte for byte", what);
	return same ? total : 0;
}

static void test_built(void)
{
	printf("test: sound built here\n");
	enum { N = 40 };
	size_t const raw = (size_t)N * BUST_XAC_SECTOR;
	u8 two[N], one[N];
	memset(two, 1, sizeof two);
	memset(one, 0, sizeof one);
	u8 *st = music(N, true), *mono = music(N, false);
	size_t const whole = round_trip("stereo, one stream", st, N, two, N, NULL);
	size_t const parts = round_trip("stereo, chunks of 8, blank", st, N, two, 8, NULL);
	CHECK(whole && whole < raw * 3 / 4, "the stereo sound takes less than three quarters of its bytes (%u of %u)", (unsigned)whole, (unsigned)raw);
	CHECK(parts > whole, "chunks from a blank model cost more than one stream (%u, %u)", (unsigned)parts, (unsigned)whole);
	size_t const m1 = round_trip("mono", mono, N, one, N, NULL);
	CHECK(m1 && m1 < raw * 5 / 6, "the mono sound takes less than five sixths of its bytes (%u of %u)", (unsigned)m1, (unsigned)raw);
	round_trip("stereo read as mono", st, N, one, N, NULL);

	/* a trained model: stored, read back, the chunks from it smaller than from a blank one */
	bust_xac_model *m = malloc(sizeof *m), *r = malloc(sizeof *r);
	u8 mb[BUST_XAC_MODEL_BYTES], mb2[BUST_XAC_MODEL_BYTES];
	CHECK(bust_xac_train(st, N, two, BUST_XAC_VERSION, m), "the model trains");
	bust_xac_model_write(m, mb);
	CHECK(bust_xac_model_read(r, mb, BUST_XAC_VERSION), "the stored model reads");
	bust_xac_model_write(r, mb2);
	CHECK(!memcmp(mb, mb2, sizeof mb), "the model read writes the same bytes");
	size_t const trained = round_trip("stereo, chunks of 8, trained", st, N, two, 8, r);
	CHECK(trained && trained < parts, "chunks from the trained model are smaller than from a blank one (%u, %u)", (unsigned)trained, (unsigned)parts);
	/* a stored model the coder could not use is refused: a symbol without a count, a table past the limit, a weight */
	memcpy(mb2, mb, sizeof mb); wr16(mb2 + 32 * 5 + 6, 0);
	CHECK(!bust_xac_model_read(r, mb2, BUST_XAC_VERSION), "a model with an empty count is refused");
	memcpy(mb2, mb, sizeof mb);
	for (int k = 0; k < 16; k++) {
		wr16(mb2 + 32 * 9 + 2 * k, 4000);
	}
	CHECK(!bust_xac_model_read(r, mb2, BUST_XAC_VERSION), "a model with a table past the limit is refused");
	memcpy(mb2, mb, sizeof mb); wr32(mb2 + (64 * 8 + 16 + 256) * 32, 0x7fffffffu);
	CHECK(!bust_xac_model_read(r, mb2, BUST_XAC_VERSION), "a model with a weight out of range is refused");
	CHECK(!bust_xac_model_read(r, mb, 2), "a model of no version is refused");
	CHECK(bust_xac_model_read(r, mb, BUST_XAC_VERSION), "the stored model reads again");

	/* version 4's streams and model are the same bytes on every machine and compiler: a pack made on one plays on another */
	{
		bust_xac_model *b4 = malloc(sizeof *b4);
		size_t l1 = 0, l2 = 0;
		bust_xac_blank(b4, BUST_XAC_VERSION);
		u8 *x1 = bust_xac_encode(st, N, two, b4, &l1);
		CHECK(x1 && l1 == 59745 && bust_crc32(0, x1, l1) == 0x466f5033u, "version 4: a blank model's stream is the same everywhere (%u bytes, %08x)", (unsigned)l1, (unsigned)bust_crc32(0, x1, l1));
		CHECK(bust_crc32(0, mb, sizeof mb) == 0x306c1f74u, "version 4: the trained model is the same everywhere (%08x)", (unsigned)bust_crc32(0, mb, sizeof mb));
		u8 *x2 = bust_xac_encode(st, 8, two, r, &l2);
		CHECK(x2 && l2 == 11735 && bust_crc32(0, x2, l2) == 0xd6ceca84u, "version 4: a trained model's stream is the same everywhere (%u bytes, %08x)", (unsigned)l2, (unsigned)bust_crc32(0, x2, l2));
		bust_free(x1);
		bust_free(x2);
		free(b4);
	}

	/* version 3, an older pack's: its streams and its model are the bytes the coder gave when it was the only one */
	{
		bust_xac_model *b3 = malloc(sizeof *b3), *m3 = malloc(sizeof *m3), *r3 = malloc(sizeof *r3);
		u8 mb3[BUST_XAC_MODEL_BYTES_3];
		size_t l1 = 0, l2 = 0;
		bust_xac_blank(b3, 3);
		u8 *x1 = bust_xac_encode(st, N, two, b3, &l1);
		CHECK(x1 && l1 == 62810 && bust_crc32(0, x1, l1) == 0x7f19206au, "version 3: a blank model's stream is the old coder's (%u bytes)", (unsigned)l1);
		CHECK(bust_xac_train(st, N, two, 3, m3), "version 3: the model trains");
		bust_xac_model_write(m3, mb3);
		CHECK(bust_crc32(0, mb3, sizeof mb3) == 0x8ed92762u, "version 3: the trained model is the old coder's");
		CHECK(bust_xac_model_read(r3, mb3, 3), "version 3: the stored model reads");
		u8 *x2 = bust_xac_encode(st, 8, two, r3, &l2);
		CHECK(x2 && l2 == 12376 && bust_crc32(0, x2, l2) == 0x3ae760e9u, "version 3: a trained model's stream is the old coder's (%u bytes)", (unsigned)l2);
		size_t const old = round_trip("version 3, chunks of 8, trained", st, N, two, 8, r3);
		CHECK(trained < old, "version 4 takes less than version 3 (%u, %u)", (unsigned)trained, (unsigned)old);
		bust_free(x1);
		bust_free(x2);
		free(b3);
		free(m3);
		free(r3);
	}

	/* any bytes: every parameter value (the reserved ranges, the unused bits), samples that clip */
	u8 *noise = malloc(raw);
	for (size_t i = 0; i < raw; i++) {
		noise[i] = (u8)rnd();
	}
	for (int i = 0; i < 256; i++) {
		noise[(size_t)(i / 8) * BUST_XAC_GROUP + i % 8] = (u8)i;
	}
	u8 mixed[N];
	for (int i = 0; i < N; i++) {
		mixed[i] = (u8)(i / 5 & 1);
	}
	size_t const nz = round_trip("noise, stereo and mono by turns", noise, N, mixed, 7, NULL);
	CHECK(nz && nz < raw + raw / 8, "noise costs an eighth more than its bytes at most (%u of %u)", (unsigned)nz, (unsigned)raw);
	round_trip("noise from the trained model", noise, N, mixed, 7, r);

	/* a damaged or short stream decodes to something, within its buffers */
	{
		size_t len = 0;
		u8 *x = bust_xac_encode(st, 4, two, r, &len);
		bust_xac_decoder *d = malloc(sizeof *d);
		u8 back[BUST_XAC_SECTOR];
		bool ran = x != NULL;
		for (int pass = 0; x && pass < 3; pass++) {
			if (pass == 1) {
				for (size_t i = 0; i < len; i += 37) {
					x[i] ^= (u8)rnd();
				}
			}
			bust_xac_decode_begin(d, x, pass == 2 ? len / 3 : len, r);
			for (int i = 0; i < 6; i++) {
				if (!bust_xac_decode_sector(d, i & 1, back)) {
					ran = false;
				}
			}
		}
		CHECK(ran, "a damaged stream and a short one decode to the end");
		free(d);
		bust_free(x);
	}
	free(noise);
	free(m);
	free(r);
	free(st);
	free(mono);
}

/* A RAW Mode 2 Form 2 sound sector around `sound` (BUST_XAC_SECTOR bytes), its group headers written twice. */
static void sector_make(u8 *s, u32 const number, u8 const *sound, u8 coding)
{
	memset(s, 0, BUST_CD_SECTOR);
	memset(s + 1, 0xff, 10);
	s[12] = 0; s[13] = 2; s[14] = (u8)(number / 10 << 4 | number % 10); s[15] = 2;
	s[16] = s[20] = 1; s[17] = s[21] = 3; s[18] = s[22] = 0x64; s[19] = s[23] = coding;
	for (int g = 0; g < 18; g++) {
		u8 *const grp = s + 24 + g * 128;
		memcpy(grp + 4, sound + g * BUST_XAC_GROUP, 8);
		memcpy(grp, grp + 4, 4);
		memcpy(grp + 12, grp + 8, 4);
		memcpy(grp + 16, sound + g * BUST_XAC_GROUP + 8, 112);
	}
	for (int k = 0; k < 20; k++) {
		s[24 + 18 * 128 + k] = (u8)rnd();
	}
}

static void test_sectors(void)
{
	printf("test: sectors with their sound apart\n");
	enum { N = 10 };
	u8 *snd = music(N, true);
	u8 *raw = malloc((size_t)N * BUST_CD_SECTOR);
	for (u32 i = 0; i < N; i++) {
		sector_make(raw + (size_t)i * BUST_CD_SECTOR, i, snd + (size_t)i * BUST_XAC_SECTOR, i == 6 ? 0 : 1);
	}
	raw[2 * BUST_CD_SECTOR + 24 + 3 * 128 + 1] ^= 4;             /* a group header's copy off */
	raw[4 * BUST_CD_SECTOR + 19] = raw[4 * BUST_CD_SECTOR + 23] = 0x11;   /* eight-bit sound: not the coder's */
	raw[8 * BUST_CD_SECTOR + 18] = raw[8 * BUST_CD_SECTOR + 22] = 0x08;   /* a Form 1 data sector */
	u8 *sound = malloc((size_t)N * BUST_CDS_SOUND), stereo[N];
	size_t n = 0, plain_n = 0, back_n = 0;
	u32 ns = 0;
	u8 *form = bust_cds_pack_sound(raw, N, &n, sound, stereo, &ns);
	u8 *plain = bust_cds_pack(raw, N, &plain_n);
	CHECK(form && plain && ns == N - 2, "eight of the ten sectors have their sound apart (%u)", (unsigned)ns);
	CHECK(n + (size_t)ns * BUST_CDS_SOUND == plain_n, "the form is shorter by the sound (%u + %u, %u)", (unsigned)n, (unsigned)(ns * BUST_CDS_SOUND), (unsigned)plain_n);
	CHECK(stereo[0] == 1 && stereo[5] == 0, "a sector's coding says stereo or mono");   /* sector 6 is the sixth with sound apart */
	u8 *whole = bust_cds_unpack(form, n, true, &back_n);
	CHECK(!whole, "a form with sound apart does not unpack without it");
	bust_free(whole);
	bust_cds_reader rd;
	bool ok = bust_cds_read_begin(&rd, form, n, true), same = true;
	u8 sec[BUST_CD_SECTOR];
	u32 k = 0;
	/* the sums the reader makes are the rule's: compare with the plain form's unpacking */
	u8 *want = bust_cds_unpack(plain, plain_n, true, &back_n);
	for (u32 i = 0; i < N; i++) {
		if (!ok || !want) {
			break;
		}
		int const s = bust_cds_read_sound(&rd);
		if (s && stereo[k] != (s == 2)) {
			same = false;
		}
		if (!bust_cds_read_sector(&rd, s ? sound + (size_t)k * BUST_CDS_SOUND : NULL, sec)) {
			ok = false; break;
		}
		if (s) {
			k++;
		}
		if (memcmp(sec, want + (size_t)i * BUST_CD_SECTOR, BUST_CD_SECTOR)) {
			same = false;
		}
	}
	CHECK(ok && want && same && k == ns, "the reader gives every sector back");
	CHECK(!bust_cds_read_sector(&rd, sound, sec), "and nothing after the last");
	if (want) {
		CHECK(!memcmp(want, raw, 24) && !memcmp(want + 24, raw + 24, 2324), "the unpacked sectors hold the made ones' data");
	}
	bust_free(want);
	bust_free(form);
	bust_free(plain);
	free(sound);
	free(raw);
	free(snd);
}

/* A song's entry (format/music.h BUST_MUSIC_PACK_CHUNKS) made from built sectors, in a pack: the player's reader gives
 * the same sectors, a chunk's sectors one at a time; a damaged chunk is refused. */
static void test_entry(void)
{
	printf("test: a song's pack entry\n");
	enum { N = 150 };   /* two chunks and a part of a third */
	u8 *snd = music(N, true);
	u8 *raw = malloc((size_t)N * BUST_CD_SECTOR);
	for (u32 i = 0; i < N; i++) {
		sector_make(raw + (size_t)i * BUST_CD_SECTOR, i % 75, snd + (size_t)i * BUST_XAC_SECTOR, 1);
	}
	raw[70 * BUST_CD_SECTOR + 24 + 9 * 128 + 13] ^= 0x20;   /* a group header's copy off */
	/* the sectors as a disc has them: with their EDC (the reader makes it; the chunk's CRC covers it) */
	{
		size_t fn = 0, bn = 0;
		u8 *form = bust_cds_pack(raw, N, &fn);
		u8 *back = form ? bust_cds_unpack(form, fn, true, &bn) : NULL;
		if (back && bn == (size_t)N * BUST_CD_SECTOR) {
			memcpy(raw, back, bn);
		}
		bust_free(form);
		bust_free(back);
	}
	/* the ISO's view of the same sectors (2048 bytes after the subheader), for an older pack's entry */
	u8 *logical = malloc((size_t)N * 2048);
	for (u32 i = 0; i < N; i++) {
		memcpy(logical + (size_t)i * 2048, raw + (size_t)i * BUST_CD_SECTOR + 24, 2048);
	}
	/* the entry with the sound through its coder, the quick pack's (the packed sectors deflated), an older pack's (the
	 * logical sectors deflated) */
	static char const *const magic[3] = { "XAC4", "XAC2", "XAC1" };
	static char const *const what[3] = { "coded", "quick", "logical" };
	for (int form = 0; form < 3; form++) {
	bool const coded = form == 0, is_logical = form == 2;
	u8 const *const want = is_logical ? logical : raw;
	size_t const ssize = is_logical ? 2048 : BUST_CD_SECTOR;
	size_t en = 0;
	u8 *entry = bust_music_song_entry(want, N, !is_logical, coded, &en);
	CHECK(entry && en > 28 && !memcmp(entry, magic[form], 4), "the entry is made (%s)", what[form]);
	if (coded) {
		CHECK(entry && en < (size_t)N * BUST_XAC_SECTOR * 5 / 6, "and takes less than five sixths of the sound's bytes (%u)", (unsigned)en);
	}
	for (int pass = 0; entry && pass < 2; pass++) {
		char const *const path = "/tmp/bust-test-xac.bustpak";
		if (pass) {
			entry[en - 40] ^= 0x10;   /* in the last chunk's sound */
		}
		bust_pack_writer *const w = bust_pack_writer_create(path);
		char name[64];
		snprintf(name, sizeof name, BUST_MUSIC_PACK_CHUNKS, 0);
		bool ok = w && bust_pack_writer_add(w, name, BUST_PACK_DATA, entry, en, false);
		ok = w && bust_pack_writer_finish(w) && ok;
		bust_assets *const as = ok ? bust_assets_open_pack_file(path) : NULL;
		bust_music *m = as ? bust_music_create_assets(as) : NULL;
		u8 *got = NULL;
		u32 n = 0;
		bool is_raw = false;
		bool const read = m && bust_music_song_sectors(m, 0, &got, &n, &is_raw);
		if (!pass) {
			CHECK(read && n == N && is_raw == !is_logical && !memcmp(got, want, (size_t)N * ssize), "the player reads the same %d sectors from the pack (%s)", N, what[form]);
		} else {
			CHECK(m && !read, "a damaged chunk is refused");
		}
		bust_free(got);
		if (!pass) {   /* a song opened ahead of its play (the finale's, behind a round's) */
			CHECK(m && !bust_music_prepare_streamed(m, 1), "a song the pack has no chunked entry of is not opened ahead");
			CHECK(m && bust_music_prepare_streamed(m, 0) && bust_music_play(m, 0), "the song opened ahead plays (%s)", what[form]);
		}
		if (m) {
			bust_music_destroy(m);
		}
		if (as) {
			bust_assets_close(as);
		}
		remove(path);
	}
	bust_free(entry);
	}
	free(logical);
	free(raw);
	free(snd);
}

/* One song of an XA file (the sound sectors of channel `chan`), coded as a pack codes it: a model trained on the whole,
 * chunks of 64 sectors. */
static void test_file(char const *const path, int const chan)
{
	FILE *const f = fopen(path, "rb");
	if (!f) {
		printf("  (no %s)\n", path); return;
	}
	u8 sec[BUST_CD_SECTOR], *snd = NULL, *st = NULL;
	u32 n = 0, cap = 0;
	while (fread(sec, 1, sizeof sec, f) == sizeof sec) {
		if (sec[17] != chan || !(sec[18] & 4) || (sec[19] & 0x10)) {
			continue;
		}
		if (n == cap) {
			cap = cap ? cap * 2 : 1024; snd = realloc(snd, (size_t)cap * BUST_XAC_SECTOR); st = realloc(st, cap);
		}
		for (int g = 0; g < 18; g++) {
			memcpy(snd + (size_t)n * BUST_XAC_SECTOR + g * BUST_XAC_GROUP, sec + 24 + g * 128 + 4, 8);
			memcpy(snd + (size_t)n * BUST_XAC_SECTOR + g * BUST_XAC_GROUP + 8, sec + 24 + g * 128 + 16, 112);
		}
		st[n++] = sec[19] & 1;
	}
	fclose(f);
	bust_xac_model *const m = malloc(sizeof *m);
	CHECK(n > 0 && bust_xac_train(snd, n, st, BUST_XAC_VERSION, m), "%s: a song's sound to train on", path);
	if (n) {
		size_t const len = round_trip(path, snd, n, st, 64, m);
		printf("  %s channel %d: %u sectors, %.3f of their sound's bytes\n", path, chan, (unsigned)n, (double)len / ((double)n * BUST_XAC_SECTOR));
		CHECK(len && len < (size_t)n * BUST_XAC_SECTOR * 3 / 4, "%s: under three quarters of its bytes", path);
	}
	free(m);
	free(snd);
	free(st);
}

int main(int const argc, char **const argv)
{
	test_built();
	test_sectors();
	test_entry();
	if (argc > 1 && argv[1][0]) {
		printf("test: the disc's songs\n");
		for (int k = 1; k <= 5; k++) {
			char path[1024];
			snprintf(path, sizeof path, "%s/XA/DANCEXA%d.XA", argv[1], k);
			test_file(path, k);
		}
	}
	if (failures) {
		printf("%d FAILED\n", failures); return 1;
	}
	printf("all tests passed\n");
	return 0;
}
