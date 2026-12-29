/* xa.c — the XA audio stream decoder. */
#include "xa.h"

/* The four filter coefficient pairs, as exact numerators over 64. */
static s32 const xa_k0[4] = { 0, 60, 115, 98 };
static s32 const xa_k1[4] = { 0, 0, -52, -55 };

/* The song table, read back from the EXE at 0x80059c40 and checked
 * against the disc: song i is the file i / 8, the interleave channel
 * i % 8, and lasts this many seconds. */
bust_xa_song const bust_xa_songs[BUST_XA_SONGS] = {
	{ 0, 0, 134 }, { 0, 1, 130 }, { 0, 2, 145 }, { 0, 3, 115 },
	{ 0, 4, 122 }, { 0, 5, 149 }, { 0, 6, 141 }, { 0, 7, 146 },
	{ 1, 0, 151 }, { 1, 1, 150 }, { 1, 2, 166 }, { 1, 3, 129 },
	{ 1, 4, 124 }, { 1, 5, 149 }, { 1, 6,  32 }, { 1, 7, 147 },
	{ 2, 0, 132 }, { 2, 1, 127 }, { 2, 2, 145 }, { 2, 3, 114 },
	{ 2, 4, 122 }, { 2, 5, 149 }, { 2, 6, 141 }, { 2, 7, 148 },
	{ 3, 0, 158 }, { 3, 1, 149 }, { 3, 2, 164 }, { 3, 3, 129 },
	{ 3, 4, 124 }, { 3, 5, 124 }, { 3, 6, 124 }, { 3, 7, 124 },
	{ 4, 0, 124 }, { 4, 1, 124 }, { 4, 2, 124 }, { 4, 3, 124 },
	{ 4, 4, 124 }, { 4, 5, 124 }, { 4, 6, 124 }, { 4, 7, 124 },
};

static bust_xa_song g_songs[BUST_XA_SONGS];
static int g_song_count = -1;   /* -1: the built-in table */

void bust_xa_set_songs(bust_xa_song const *const songs, int const count)
{
	if (!songs || count < 0) {
		g_song_count = -1; return;
	}
	g_song_count = count < BUST_XA_SONGS ? count : BUST_XA_SONGS;
	for (int i = 0; i < g_song_count; i++) {
		g_songs[i] = songs[i];
	}
}

bust_xa_song const *bust_xa_song_of(int const song)
{
	if (g_song_count < 0) {
		return song >= 0 && song < BUST_XA_SONGS ? &bust_xa_songs[song] : NULL;
	}
	return song >= 0 && song < g_song_count ? &g_songs[song] : NULL;
}

bool bust_xa_subheader(u8 const *const sector, bust_xa_format *const out)
{
	if (!sector || !out) {
		return false;
	}
	u8 const *const sh = sector + BUST_XA_SUBHEADER_OFFSET;
	out->file_no = sh[0];
	out->channel_no = sh[1];
	out->submode = sh[2];
	out->coding_info = sh[3];

	/* The submode must mark audio and Form 2. */
	if (!(out->submode & 0x04)) {
		return false;
	}
	if (!(out->submode & 0x20)) {
		return false;
	}

	out->stereo = (out->coding_info & 0x01) != 0;
	out->eight_bit = ((out->coding_info >> 4) & 0x03) == 0x01;
	switch ((out->coding_info >> 2) & 0x03) {
	case 0: out->rate = BUST_XA_RATE_37800; break;
	case 1: out->rate = BUST_XA_RATE_18900; break;
	default: out->rate = BUST_XA_RATE_37800; break;
	}
	return true;
}

void bust_xa_decoder_init(bust_xa_decoder *const d)
{
	if (!d) {
		return;
	}
	for (int i = 0; i < BUST_XA_CHANNELS; i++) {
		d->prev1[i][0] = 0;
		d->prev1[i][1] = 0;
		d->prev2[i][0] = 0;
		d->prev2[i][1] = 0;
	}
}

/* The eight live parameters of a group: bytes 4-11, one per unit. Bytes 0-3
 * and 12-15 are copies of 4-7 and 8-11 that the hardware never reads, and the
 * disc's encoder does not always fill them: from sector 14517 of DANCEXA1.XA
 * on, 2278 sectors carry copies that disagree with the live bytes. */
static void group_params(u8 const *const group, u8 *const out)
{
	for (int i = 0; i < 8; i++) {
		out[i] = group[4 + i];
	}
}

/* Decodes a group into a channel's sample buffer.
 *
 * `side_buf[0]` is the left channel, `side_buf[1]` the right. A group holds
 * eight units of 28 samples: the even units are the left channel, the odd
 * units the right, and each channel's units follow each other, so one group
 * is 112 stereo frames. */
static void decode_group(bust_xa_decoder *const d, int const ch, u8 const *const group, s16 side_buf[2][112])
{
	u8 params[8];
	group_params(group, params);

	for (int u = 0; u < 8; u++) {
		int const filt = (params[u] >> 4) & 3;
		int range = params[u] & 0x0f;
		if (range > 12) {
			range = 9;   /* the reserved ranges 13-15 act as 9 */
		}
		s32 const k0 = xa_k0[filt];
		s32 const k1 = xa_k1[filt];

		int const side = u & 1;
		int const slot = u >> 1;
		s32 *const p1 = &d->prev1[ch][side];
		s32 *const p2 = &d->prev2[ch][side];

		for (int l = 0; l < 28; l++) {
			u8 const byte = group[16 + l * 4 + (u >> 1)];
			int const nib = side ? (byte >> 4) : (byte & 0x0f);
			/* The nibble is a signed 4-bit value. */
			s32 s = (s32)nib;
			if (s & 0x08) {
				s -= 16;
			}

			/* within 32 bits: the history is 16 bits, the filters' gains under 128, the nibble's term 16 bits */
			s32 const shifted = (s * 4096) >> range;
			s32 const v = shifted + ((k0 * p1[0] + k1 * p2[0] + 32) >> 6);

			/* The output and the history are both the value clipped to
			 * 16 bits, as the hardware's and ffmpeg's adpcm_xa. */
			s32 o = v;
			if (o > 32767) {
				o = 32767;
			}
			if (o < -32768) {
				o = -32768;
			}
			p2[0] = p1[0];
			p1[0] = (s32)o;
			side_buf[side][slot * 28 + l] = (s16)o;
		}
	}
}

/* Writes a group's samples out as stereo frames. */
static u32 emit_group(s16 const side_buf[2][112], s16 *const out, u32 frames,
	u32 const max_frames)
{
	for (int i = 0; i < 112; i++) {
		if (frames >= max_frames) {
			return frames;
		}
		out[frames * 2] = side_buf[0][i];
		out[frames * 2 + 1] = side_buf[1][i];
		frames++;
	}
	return frames;
}

u32 bust_xa_decode_sector(bust_xa_decoder *const d, u8 const *const sector, s16 *const out,
	u32 const max_frames)
{
	if (!d || !sector || !out) {
		return 0;
	}

	bust_xa_format fmt;
	if (!bust_xa_subheader(sector, &fmt)) {
		return 0;
	}
	if (fmt.eight_bit) {
		return 0;   /* the disc's music is 4-bit */
	}

	/* The interleave channel selects the history: the eight streams are
	 * independent, and each continues across sectors and files. */
	int const ch = fmt.channel_no & (BUST_XA_CHANNELS - 1);

	u8 const *const payload = sector + BUST_XA_GROUP_OFFSET;
	u32 frames = 0;
	s16 side_buf[2][28 * 4];

	for (int g = 0; g < BUST_XA_GROUPS_PER_SECTOR; g++) {
		decode_group(d, ch, payload + g * BUST_XA_GROUP_SIZE, side_buf);
		frames = emit_group(side_buf, out, frames, max_frames);
	}
	return frames;
}

u32 bust_xa_decode_logical(bust_xa_decoder *const d, int const channel, u8 const *const data,
	s16 *const out, u32 const max_frames)
{
	if (!d || !data || !out) {
		return 0;
	}
	int const ch = channel & (BUST_XA_CHANNELS - 1);

	/* The ISO's logical sector keeps only the first 16 of the 18 sound
	 * groups, so the history that the missing groups would have left
	 * behind is unknown. Starting the sector from a zero history is what
	 * keeps the rest of the sector correct. */
	d->prev1[ch][0] = 0;
	d->prev1[ch][1] = 0;
	d->prev2[ch][0] = 0;
	d->prev2[ch][1] = 0;

	u32 frames = 0;
	s16 side_buf[2][28 * 4];
	for (int g = 0; g < BUST_XA_GROUPS_PER_LOGICAL; g++) {
		decode_group(d, ch, data + g * BUST_XA_GROUP_SIZE, side_buf);
		frames = emit_group(side_buf, out, frames, max_frames);
	}
	return frames;
}
