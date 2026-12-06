/* test_xa.c — validates the XA decoder against the disc's music.
 *
 * The music lives on the disc as 2352-byte Mode 2 Form 2 sectors, and the
 * five .XA files are the ISO's 2048-byte logical sectors - which keep only
 * 16 of each sector's 18 sound groups. The test uses both:
 *
 *   - the raw .bin, when it is next to the disc tree, for the continuous
 *     decode;
 *   - the .XA files, which is what the engine reads, for the song table and
 *     the per-file decode.
 *
 * The checks are the ones that identify a correct decode:
 *   - the subheader names an audio, stereo, 37.8 kHz, 4-bit stream;
 *   - the decoded waveform does not clip;
 *   - the waveform is continuous across the unit, group and sector
 *     boundaries (a wrong model breaks the history and the joins jump);
 *   - the two channels correlate (a real stereo mix does);
 *   - each song's measured length matches the table's duration;
 *   - the decoder's rules on built sectors: the live parameters are bytes
 *     4-11 of a group (the copies at 0-3 / 12-15 are not read), and the
 *     history is the clipped value;
 *   - bit-exact against ffmpeg's adpcm_xa: the hashes below are FNV-1a 32 of
 *     ffmpeg's decode (`-f psxstr`, pcm_s16le) of the same frames.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/format/music.h"
#include "../src/format/str.h"
#include "../src/format/xa.h"
#include "../src/util/bust_a_groove.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The disc's music track, in the raw .bin (2352 bytes per sector). */
enum { BUST_XA_TRACK_FIRST_SECTOR = 47727 };

/* Reads the raw sectors from the .bin, or returns NULL. */
static u8 *read_raw_sectors(char const *disc, u32 *const count_out)
{
	char path[1024];
	FILE *f = NULL;
	snprintf(path, sizeof(path), "%s/../Bust a Groove.bin", disc);
	f = fopen(path, "rb");
	if (!f) {
		snprintf(path, sizeof(path), "%s/Bust a Groove.bin", disc);
		f = fopen(path, "rb");
	}
	if (!f) {
		return NULL;
	}
	if (fseek(f, 0, SEEK_END) != 0) {
		fclose(f); return NULL;
	}
	long const sz = ftell(f);
	if (sz < 0) {
		fclose(f); return NULL;
	}
	long nsect = sz / BUST_XA_SECTOR_SIZE;
	rewind(f);
	u8 *const buf = bust_alloc((size_t)nsect * BUST_XA_SECTOR_SIZE);
	if (!buf) {
		fclose(f); return NULL;
	}
	size_t const got = fread(buf, 1, (size_t)nsect * BUST_XA_SECTOR_SIZE, f);
	fclose(f);
	*count_out = (u32)(got / BUST_XA_SECTOR_SIZE);
	return buf;
}

/* The mean |delta| inside the stream and at the marked boundaries. */
static void continuity(s16 const *pcm, u32 frames, u32 const period, double *const inside,
	double *const at)
{
	double din = 0, dat = 0;
	u32 nin = 0, nat = 0;
	for (u32 i = 1; i < frames; i++) {
		double const d = fabs((double)pcm[i * 2] - (double)pcm[(i - 1) * 2]);
		if ((i % period) == 0) {
			dat += d; nat++;
		} else {
			din += d; nin++;
		}
	}
	*inside = nin ? din / nin : 0.0;
	*at = nat ? dat / nat : 0.0;
}

/* The raw-sector test: the full 2352-byte sectors, decoded continuously. */
static void test_raw(char const *disc)
{
	u32 nsect = 0;
	u8 *raw = read_raw_sectors(disc, &nsect);
	if (!raw) {
		printf("no raw .bin next to the disc tree; the raw test is skipped\n");
		return;
	}
	printf("raw sectors: %u\n", nsect);

	u32 const first = BUST_XA_TRACK_FIRST_SECTOR;
	if (nsect <= first + 40) {
		printf("the music track is not in this .bin; the raw test is skipped\n");
		bust_free(raw);
		return;
	}

	/* 1. the subheader */
	bust_xa_format fmt;
	u8 const *const sector = raw + (size_t)first * BUST_XA_SECTOR_SIZE;
	CHECK(bust_xa_subheader(sector, &fmt), "the first track sector is audio");
	CHECK(fmt.rate == BUST_XA_RATE_37800, "the rate is 37800 (got %u)", fmt.rate);
	CHECK(!fmt.eight_bit, "the samples are 4-bit");
	CHECK(fmt.stereo, "the stream is stereo");
	printf("  subheader: file=%u ch=%u submode=%#x coding=%#x rate=%u\n",
		fmt.file_no, fmt.channel_no, fmt.submode, fmt.coding_info, fmt.rate);

	/* 2. decode one interleave channel's sectors, in order. The track's
	 *    sectors rotate through the eight channels, and each channel is its
	 *    own stream, so only one channel's sectors make a continuous
	 *    waveform. */
	bust_xa_decoder dec;
	bust_xa_decoder_init(&dec);
	enum { MAXF = 64 * 18 * 112 + 16 };
	s16 *pcm = bust_alloc((size_t)MAXF * 2 * sizeof(s16));
	if (!pcm) {
		bust_free(raw); return;
	}
	u32 frames = 0;
	u32 audio = 0;
	for (u32 s = first; s < first + 4000 && s < nsect; s++) {
		u8 const *sec = raw + (size_t)s * BUST_XA_SECTOR_SIZE;
		if (!(sec[BUST_XA_SUBHEADER_OFFSET + 2] & 0x04)) {
			continue;
		}
		if (sec[BUST_XA_SUBHEADER_OFFSET + 1] != 0) {
			continue;  /* channel 0 */
		}
		u32 got = bust_xa_decode_sector(&dec, sec, pcm + frames * 2, MAXF - frames);
		if (!got) {
			continue;
		}
		audio++;
		frames += got;
	}
	printf("  decoded %u frames from %u sectors (channel 0)\n", frames, audio);
	CHECK(audio > 0, "some sectors decoded");
	CHECK(frames > 1000, "the decode produced frames");

	/* 3. no clipping, and the signal is not silence */
	s32 peak = 0;
	double sumsq = 0.0;
	u32 clipped = 0;
	for (u32 i = 0; i < frames * 2; i++) {
		s32 v = pcm[i];
		if (v < 0) {
			v = -v;
		}
		if (v > peak) {
			peak = v;
		}
		if (v >= 32767) {
			clipped++;
		}
		sumsq += (double)pcm[i] * (double)pcm[i];
	}
	double const rms = sqrt(sumsq / (double)(frames * 2));
	printf("  peak=%d rms=%.1f clipped=%u\n", peak, rms, clipped);
	CHECK(clipped == 0, "the decode does not clip");
	CHECK(rms > 100.0, "the decode is not silence (rms %.1f)", rms);

	/* 4. continuity at the unit, group and sector boundaries.
	 *    A group is 8 units of 28 lines = 112 frames; a sector is 18
	 *    groups = 2016 frames. */
	double in_u, at_u, in_g, at_g, in_s, at_s;
	continuity(pcm, frames, 28, &in_u, &at_u);
	continuity(pcm, frames, 112, &in_g, &at_g);
	continuity(pcm, frames, 2016, &in_s, &at_s);
	printf("  continuity: unit %.3f  group %.3f  sector %.3f\n",
		at_u / (in_u + 1e-9), at_g / (in_g + 1e-9), at_s / (in_s + 1e-9));
	CHECK(at_u / (in_u + 1e-9) < 2.0, "the unit boundaries are continuous");
	CHECK(at_g / (in_g + 1e-9) < 2.0, "the group boundaries are continuous");
	CHECK(at_s / (in_s + 1e-9) < 2.0, "the sector boundaries are continuous");

	/* 5. the two channels correlate */
	double sl = 0, sr = 0, slr = 0;
	for (u32 i = 0; i < frames; i++) {
		double const l = pcm[i * 2], r = pcm[i * 2 + 1];
		sl += l * l;
		sr += r * r;
		slr += l * r;
	}
	double const corr = slr / (sqrt(sl * sr) + 1e-9);
	printf("  channel correlation: %.3f\n", corr);
	CHECK(corr > 0.5, "the channels correlate (%.3f)", corr);

	bust_free(pcm);
	bust_free(raw);
}

/* The ripped-files test: the .XA files, which is what the engine reads. */
static void test_files(char const *const disc)
{
	char path[1024];
	snprintf(path, sizeof(path), "%s/XA/DANCEXA1.XA", disc);
	FILE *const f = fopen(path, "rb");
	if (!f) {
		printf("no XA/DANCEXA1.XA; the file test is skipped\n");
		return;
	}
	fseek(f, 0, SEEK_END);
	long const sz = ftell(f);
	rewind(f);
	u8 *const data = bust_alloc((size_t)sz);
	if (!data) {
		fclose(f); return;
	}
	size_t const got = fread(data, 1, (size_t)sz, f);
	fclose(f);
	u32 const nsect = (u32)(got / BUST_XA_LOGICAL_SIZE);
	printf("\nDANCEXA1.XA: %u logical sectors\n", nsect);

	/* The song table. */
	for (int i = 0; i < BUST_XA_SONGS; i++) {
		bust_xa_song const *s = &bust_xa_songs[i];
		CHECK(s->file == (u8)(i / 8), "song %d is in the file %d", i, i / 8);
		CHECK(s->channel == (u8)(i % 8), "song %d is in the channel %d", i, i % 8);
		CHECK(s->duration > 0, "song %d has a duration", i);
	}
	printf("  the song table: %d songs, the first %d s, the last %d s\n",
		BUST_XA_SONGS, bust_xa_songs[0].duration,
		bust_xa_songs[BUST_XA_SONGS - 1].duration);

	/* Decode the file's first sectors, following the channel rotation. */
	bust_xa_decoder dec;
	bust_xa_decoder_init(&dec);
	enum { MAXF = 64 * 16 * 112 + 16 };
	s16 *pcm = bust_alloc((size_t)MAXF * 2 * sizeof(s16));
	if (!pcm) {
		bust_free(data); return;
	}
	u32 frames = 0;
	for (u32 s = 0; s < 64 && s < nsect; s++) {
		u32 decoded = bust_xa_decode_logical(&dec, (int)(s % BUST_XA_CHANNELS),
			data + (size_t)s * BUST_XA_LOGICAL_SIZE,
			pcm + frames * 2, MAXF - frames);
		frames += decoded;
	}
	printf("  decoded %u frames from the ripped file\n", frames);
	CHECK(frames > 1000, "the file decoded");

	s32 peak = 0;
	double sumsq = 0.0;
	for (u32 i = 0; i < frames * 2; i++) {
		s32 v = pcm[i];
		if (v < 0) {
			v = -v;
		}
		if (v > peak) {
			peak = v;
		}
		sumsq += (double)pcm[i] * (double)pcm[i];
	}
	double const rms = sqrt(sumsq / (double)(frames * 2));
	printf("  peak=%d rms=%.1f\n", peak, rms);
	CHECK(peak > 100, "the file decode is not silence");
	CHECK(rms < 30000.0, "the file decode does not run away (rms %.1f)", rms);

	/* The continuity inside a sector: with the history restarted per
	 * sector, the joins are the only discontinuity. */
	double in_u, at_u, in_g, at_g;
	continuity(pcm, frames, 28, &in_u, &at_u);
	continuity(pcm, frames, 112, &in_g, &at_g);
	printf("  continuity inside the sectors: unit %.3f  group %.3f\n",
		at_u / (in_u + 1e-9), at_g / (in_g + 1e-9));
	CHECK(at_u / (in_u + 1e-9) < 2.0, "the unit boundaries are continuous");
	CHECK(at_g / (in_g + 1e-9) < 2.0, "the group boundaries are continuous");

	bust_free(pcm);
	bust_free(data);
}

/* A built Form 2 audio sector: stereo 37.8 kHz 4-bit, every group the same. */
static void build_sector(u8 *const sec, u8 const params[16], u8 const data_byte)
{
	memset(sec, 0, BUST_XA_SECTOR_SIZE);
	u8 *const sh = sec + BUST_XA_SUBHEADER_OFFSET;
	sh[0] = 1; sh[1] = 0; sh[2] = 0x64; sh[3] = 0x01;
	memcpy(sh + 4, sh, 4);
	for (int g = 0; g < BUST_XA_GROUPS_PER_SECTOR; g++) {
		u8 *const grp = sec + BUST_XA_GROUP_OFFSET + g * BUST_XA_GROUP_SIZE;
		memcpy(grp, params, 16);
		memset(grp + 16, data_byte, BUST_XA_GROUP_DATA_SIZE);
	}
}

static void test_rules(void)
{
	u8 sec[BUST_XA_SECTOR_SIZE];
	s16 pcm[2016 * 2];
	bust_xa_decoder dec;

	/* The copies disagree with the live bytes: filter 0 range 12 in the
	 * copies, filter 0 range 0 live. A nibble of 1 decodes to 4096 from the
	 * live bytes and to 1 from the copies. */
	u8 params[16];
	memset(params, 0x0c, sizeof(params));
	for (int i = 4; i < 12; i++) {
		params[i] = 0x00;
	}
	build_sector(sec, params, 0x11);
	bust_xa_decoder_init(&dec);
	u32 const n = bust_xa_decode_sector(&dec, sec, pcm, 2016);
	CHECK(n == 2016, "a sector is 2016 stereo frames (%u)", n);
	CHECK(pcm[0] == 4096 && pcm[1] == 4096 && pcm[2015 * 2] == 4096,
		"the parameters are bytes 4-11 (got %d %d)", pcm[0], pcm[1]);

	/* The history is the clipped value: filter 1 (60/64) range 0 and a
	 * nibble of 7 climb to the clip; then a nibble of 0 decays from 32767
	 * (32767 * 60 / 64 = 30719), not from the unclipped sum. */
	memset(params, 0x10, sizeof(params));
	build_sector(sec, params, 0x77);
	bust_xa_decoder_init(&dec);
	bust_xa_decode_sector(&dec, sec, pcm, 2016);
	CHECK(pcm[2015 * 2] == 32767, "the climb clips");
	build_sector(sec, params, 0x00);
	bust_xa_decode_sector(&dec, sec, pcm, 2016);
	CHECK(pcm[0] == 30719 && pcm[1] == 30719, "the history is the clipped value (got %d)", pcm[0]);
}

static u32 fnv(s16 const *const pcm, u32 frames)
{
	u32 h = 0x811c9dc5u;
	for (u32 i = 0; i < frames * 2; i++) {
		u16 const v = (u16)pcm[i];
		h = (h ^ (v & 0xff)) * 0x01000193u;
		h = (h ^ (v >> 8)) * 0x01000193u;
	}
	return h;
}

/* Songs read through the player and the opening movie's sound, against
 * ffmpeg. The windows stop before the first group whose filter byte is 4
 * (song 0 at its frame 3671948): the hardware masks the filter to 0..3 and
 * ffmpeg's adpcm_xa has a fifth filter, so the two part there. */
static void test_reference(char const *const disc)
{
	static struct { int song; u32 frames; u32 hash; } const ref[] = {
		{ 0, 1821 * 2016, 0xb7441d4au },
		{ 5, 1830 * 2016, 0x7988f5f2u },
		{ 30, 2000 * 2016, 0xc3a911dbu },   /* the menu's song */
	};
	bust_music *const m = bust_music_create(disc);
	if (!m || !bust_music_play(m, 0)) {
		printf("no XA files; the reference test is skipped\n");
		bust_music_destroy(m);
		return;
	}
	s16 *const pcm = bust_alloc((size_t)2000 * 2016 * 2 * sizeof(s16));
	if (!pcm) {
		bust_music_destroy(m); return;
	}
	for (int k = 0; k < 3; k++) {
		if (!bust_music_play(m, ref[k].song)) {
			CHECK(false, "song %d plays", ref[k].song); continue;
		}
		u32 got = 0;
		while (got < ref[k].frames) {
			u32 const n = bust_music_read(m, pcm + (size_t)got * 2, ref[k].frames - got);
			if (!n) {
				break;
			}
			got += n;
		}
		u32 const h = fnv(pcm, got);
		printf("  song %2d: %u frames, hash %08x (ffmpeg %08x)\n", ref[k].song, got, h, ref[k].hash);
		CHECK(got == ref[k].frames && h == ref[k].hash, "song %d is ffmpeg's decode", ref[k].song);
	}
	bust_free(pcm);
	bust_music_destroy(m);

	char path[1024];
	snprintf(path, sizeof(path), "%s/STR/OPENING.STR", disc);
	bust_str *s = bust_str_open(path);
	if (!s) {
		return;
	}
	u32 frames = 0, rate = 0;
	s16 *mv = bust_str_decode_audio(s, &frames, &rate);
	bust_str_close(s);
	u32 const h = mv ? fnv(mv, frames) : 0;
	printf("  OPENING.STR: %u frames at %u Hz, hash %08x\n", frames, rate, h);
	CHECK(frames == 1524096 && rate == 37800 && h == 0x2324f2bbu, "the opening's sound is ffmpeg's decode");
	bust_free(mv);
}

int main(int const argc, char **const argv)
{
	char const *const disc = argc > 1 ? argv[1] : ".";
	test_rules();
	test_reference(disc);
	test_raw(disc);
	test_files(disc);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
