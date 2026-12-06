/* str.h — the PlayStation STR movie container.
 *
 * A movie is a file of RAW 2352-byte CD-ROM XA sectors (Mode 2), video and
 * audio interleaved. The ISO's own 2048-byte view of the file drops the
 * subheader and the audio's last sound groups, so a movie must be read from
 * the raw sectors (the same trap as the music; see .claude/docs/formats/Audio.md).
 *
 *   sector   12 sync, 4 header (minute, second, frame, mode), 8 subheader
 *            (file, channel, submode, coding, twice), then the data
 *   video    submode bit 3 (0x08, with 0x40 and 0x01 variants): a 32-byte chunk
 *            header and up to 2016 bytes of the frame's bitstream
 *   audio    submode bit 2 (0x04): XA ADPCM, which `xa.h` decodes
 *
 * A video chunk header: u16 0x0160, u16 0x8001, u16 chunk number, u16 chunk
 * count, u32 frame number, u32 demuxed size (the frame's bitstream length),
 * u16 width, u16 height, then the bitstream header (also at the start of the
 * assembled frame). A frame is the chunk payloads, in order, cut to the
 * demuxed size. A movie runs at double CD speed (150 sectors a second), and
 * the sector a frame starts in is its time.
 *
 * See ../../../.claude/docs/formats/Str.md.
 */
#ifndef BUST_FORMAT_STR_H
#define BUST_FORMAT_STR_H

#include "../util/bust_a_groove.h"

enum {
	BUST_STR_SECTOR = 2352,
	BUST_STR_SECTORS_PER_SECOND = 150,
};

typedef struct bust_str bust_str;

typedef struct {
	u32 number;            /* the frame's number in the file */
	int width, height;
	u32 first_sector;      /* the sector of its first chunk: its time is first_sector / 150 s */
	u8 const *bits;        /* the assembled bitstream; valid until the next call */
	size_t size;
} bust_str_frame;

/* Reads the whole file into memory. NULL when it cannot be read or is not a
 * whole number of sectors. */
bust_str *bust_str_open(char const *path);
/* The same over sectors already in memory: takes `data` (a bust_alloc buffer; freed by bust_str_close, or here on failure). */
bust_str *bust_str_open_owned(u8 *data, size_t size);
/* The same over a pack's movie entry (pack/movie.h): takes `entry` (a bust_alloc buffer). The sound and the sectors'
 * headers are there at once; the frames are decoded by a thread of the movie's own, and bust_str_next_frame waits for
 * the one it wants when the thread has not reached it. */
bust_str *bust_str_open_entry(u8 *entry, size_t size);
void bust_str_close(bust_str *s);

u32 bust_str_sector_count(bust_str const *s);

/* The next frame, from the cursor (which starts at the first sector). False at
 * the end of the movie. */
bool bust_str_next_frame(bust_str *s, bust_str_frame *f);
void bust_str_rewind(bust_str *s);

/* Decodes the movie's whole audio track (every audio sector, in order) into
 * stereo 16-bit frames at `rate` (37800 or 18900 Hz). The buffer is the
 * caller's to free with `bust_free`; NULL when the movie has no audio. */
s16 *bust_str_decode_audio(bust_str const *s, u32 *frames, u32 *rate);

#endif
