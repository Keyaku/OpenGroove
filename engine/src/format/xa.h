/* xa.h — the XA music stream.
 *
 * The disc's music is CD-XA ADPCM, level B: 4-bit, stereo, 37.8 kHz.
 *
 * Physical framing (the disc is a single MODE2/2352 track):
 *
 *     +0x000  sync (12 B: 00 + 10xFF + 00)
 *     +0x00C  MM SS FF mode (the mode byte is 2)
 *     +0x010  the XA subheader (4 bytes, stored twice)
 *     +0x018  18 sound groups of 128 bytes
 *     +0x918  padding (20 B)
 *     +0x92C  the EDC (4 B)
 *
 * A sound group is 128 bytes: 16 sound-parameter bytes then 112 bytes of 4-bit
 * nibbles. The live parameters are bytes 4-11 (unit 0..7); bytes 0-3 and 12-15
 * are copies of 4-7 and 8-11, not read by the hardware, and on the disc they
 * do not always match.
 *
 * The parameter bytes are `(filter << 4) | range`; the high nibble is the
 * filter (0..3), the low nibble the range (0..12; 13-15 act as 9). The 112 data bytes are 28
 * lines of 4 bytes; in a line, byte p holds unit 2p in its low nibble and
 * unit 2p+1 in its high nibble.
 *
 * Decoding a nibble:
 *
 *     shifted = (sign_extend(nibble, 4) << 12) >> range
 *     value   = shifted + ((k0[filter] * prev1 + k1[filter] * prev2 + 32) >> 6)
 *
 * with k0 = {0, 60, 115, 98} and k1 = {0, 0, -52, -55} over 64; the +32
 * rounds the predictor. The value is clipped to 16 bits and the clipped value
 * is both the output and the history (as ffmpeg's adpcm_xa and mednafen).
 *
 * The eight XA interleave channels rotate sector by sector, so one track
 * holds eight independent streams; the five .XA files are consecutive ranges
 * of that rotation, and a stream continues across the file boundaries.
 *
 * Two ways to feed the decoder, because the disc's ISO and the disc's raw
 * track hold different amounts of the audio:
 *
 *   - the RAW sector (2352 bytes) has all 18 sound groups, and the history
 *     runs continuously from sector to sector. This is what the original
 *     reads, and it is what the SPU's hardware decoder reconstructs.
 *   - the LOGICAL sector (the 2048 bytes the ISO keeps) has only the first
 *     16 groups; the other two are gone. The history then has to restart at
 *     every sector, which costs a short click, but the music is right.
 *
 * The parent repo's .claude/docs/formats/Audio.md has the disc's layout, the song table
 * and the open items.
 */
#ifndef BUST_FORMAT_XA_H
#define BUST_FORMAT_XA_H

#include "formats.h"

/* The sector and group sizes. */
enum {
	BUST_XA_SECTOR_SIZE = 2352,
	BUST_XA_GROUP_SIZE = 128,
};
/* The group's 16 parameter bytes, then its 112 sample bytes. */
enum {
	BUST_XA_GROUP_PARAM_SIZE = 16,
	BUST_XA_GROUP_DATA_SIZE = 112,
	BUST_XA_GROUPS_PER_SECTOR = 18,
	BUST_XA_GROUPS_PER_LOGICAL = 16,
	BUST_XA_SUBHEADER_OFFSET = 0x10,
	BUST_XA_GROUP_OFFSET = 0x18,
	BUST_XA_RAW_SUBMODE = 0x12,     /* a raw sector's subheader: file, channel, submode, coding at 0x10 (and again at 0x14) */
	BUST_XA_SUBMODE_AUDIO = 0x04,   /* the submode's audio bit: the sector is sound */
	BUST_XA_PAYLOAD_SIZE = BUST_XA_GROUPS_PER_SECTOR * BUST_XA_GROUP_SIZE,
	BUST_XA_LOGICAL_SIZE = 2048,
};

/* The sample rates a subheader can name. */
enum {
	BUST_XA_RATE_37800 = 37800,
	BUST_XA_RATE_18900 = 18900,
};

/* The interleave channels a track holds. */
enum { BUST_XA_CHANNELS = 8 };

/* What a subheader says about a stream. */
typedef struct {
	u8 file_no;
	u8 channel_no;
	u8 submode;        /* bit 2 = audio, bit 5 = Form 2 */
	u8 coding_info;    /* bit 0 = stereo, bits 2-3 = rate, bits 4-5 = depth */
	u32 rate;
	bool stereo;
	bool eight_bit;
} bust_xa_format;

/* Reads a subheader. Returns false if it is not an audio one. */
bool bust_xa_subheader(u8 const *sector, bust_xa_format *out);

/* The decoder's running state: the predictor history of the eight interleave
 * channels, left and right. The history is what makes the decode continuous,
 * so it is kept across the calls that decode consecutive sectors - and
 * across the .XA file boundaries, because a stream runs through them. */
typedef struct {
	s32 prev1[BUST_XA_CHANNELS][2];
	s32 prev2[BUST_XA_CHANNELS][2];
} bust_xa_decoder;

/* Starts a decoder with a zero history. */
void bust_xa_decoder_init(bust_xa_decoder *d);

/* Decodes one RAW sector (2352 bytes).
 *
 * The sector's interleave channel (the subheader's ch_no) selects the
 * history, and the history continues from the previous sector of that
 * channel.
 *
 * `out` receives interleaved stereo frames: left, right, left, right...
 * The number of frames written is returned; 0 if the sector is not audio. */
u32 bust_xa_decode_sector(bust_xa_decoder *d, u8 const *sector, s16 *out,
	u32 max_frames);

/* Decodes one LOGICAL sector (the 2048 bytes the ISO keeps).
 *
 * The history restarts, because the two sound groups the ISO dropped would
 * otherwise corrupt the reconstruction for the rest of the sector. The
 * `channel` is the interleave channel of the sector, which the caller
 * tracks. */
u32 bust_xa_decode_logical(bust_xa_decoder *d, int channel, u8 const *data,
	s16 *out, u32 max_frames);

/* The song table: 40 songs, five files of eight interleave channels each.
 *
 * Song i is in the file i / 8, in the interleave channel i % 8, and lasts
 * `duration` seconds. The table's values were read back from the EXE at
 * 0x80059c40 and checked against the disc. */
typedef struct {
	u8 file;            /* 0..4, the DANCEXA file */
	u8 channel;         /* 0..7, the interleave channel */
	u16 duration;       /* seconds */
} bust_xa_song;

enum { BUST_XA_SONGS = 40 };

/* The built-in table, in the EXE's order (PAL's and NTSC-U's): the songs until the content gives its own. */
extern bust_xa_song const bust_xa_songs[BUST_XA_SONGS];
/* The content's song table (music.bdat, read from the edition's EXE: the Japanese disc has four files, 32 songs and its own
 * lengths); NULL goes back to the built-in one. */
void bust_xa_set_songs(bust_xa_song const *songs, int count);
/* Song `song` of the current table; NULL for a song it does not have. */
bust_xa_song const *bust_xa_song_of(int song);

#endif
