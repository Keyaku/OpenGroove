/* cdsector.h — a file of RAW 2352-byte CD-ROM Mode 2 sectors without what each sector's own bytes give back.
 *
 * A raw sector is 12 bytes of sync, a 4-byte header (its address on the disc and the mode), an 8-byte subheader (four
 * bytes, twice) and then, by the subheader's form bit, 2048 bytes of data with a 4-byte EDC and 276 bytes of ECC
 * (Form 1), or 2324 bytes of data with a 4-byte EDC (Form 2). The sync is constant, the address is the sector before's
 * plus one, the subheader's copy is a copy, and the EDC and ECC are sums of the bytes before them: 304 of a Form 1
 * sector's 2352 bytes carry nothing. The packed form keeps the data and the subheader, and of the rest only what does
 * not come out as the rule gives it, so unpacking returns the same bytes whatever the sectors hold.
 *
 *   "CDS1", u32 sectors
 *   a flag byte a sector (CDS_*)
 *   the sectors' fields, in order: the header (4 bytes) when it is not the one before's plus one; the subheader
 *     (4 bytes); its copy (4 bytes) when it differs
 *   the sectors' data, in order: 2048 or 2324 bytes, then the bytes after them (280 or 4) when they are not the
 *     sums; or all 2352 bytes of a sector that is not Mode 2 or has another sync. A Form 2 sound sector's data
 *     (18 sound groups of 128 bytes, each opening with 8 header bytes written twice) is 2180 bytes, each group's
 *     header once, when every copy is one
 *
 * A sound sector's sound can be kept apart, for a coder made for it (pack/xacodec.h): each group's eight live
 * parameter bytes (its bytes 4..11) and its 112 sound bytes, BUST_CDS_SOUND bytes a sector. The form then holds of
 * that sector's data the 20 bytes after the groups, behind each group's other eight header bytes (144) when they are
 * not the copies.
 *
 * A Form 1 sector's data after its first 32 bytes can be kept apart the same way (BUST_CDS_VIDEO bytes): a movie's video
 * sector opens with a 32-byte chunk header, and the rest is its frame's bitstream, which has a coder of its own
 * (pack/mdcodec.h, pack/movie.h).
 *
 * The packed form is not compressed: a movie's data is, and its video sectors end in runs of zeros, so it is stored
 * deflated. */
#ifndef BUST_PACK_CDSECTOR_H
#define BUST_PACK_CDSECTOR_H

#include "../util/bust_a_groove.h"

enum { BUST_CD_SECTOR = 2352 };

/* The packed form of `sectors` raw sectors (a bust_alloc buffer, its length in *size), or NULL without memory. */
u8 *bust_cds_pack(u8 const *raw, u32 sectors, size_t *size);

/* Whether the bytes are a packed form (its magic). */
bool bust_cds_is(u8 const *cds, size_t size);

/* The raw sectors again (a bust_alloc buffer, *size bytes: 2352 a sector), or NULL when the form is damaged. With
 * `sums` false the EDC and ECC the rule gives are left as zeros (a player reads the data alone, and they are the
 * unpacking's cost); with it true every byte is the original's. */
u8 *bust_cds_unpack(u8 const *cds, size_t cds_size, bool sums, size_t *size);
/* The same into the caller's buffer of `cap` bytes (no allocation: a player's thread), and the form's sector count
 * (0 when it is not one). */
bool bust_cds_unpack_into(u8 const *cds, size_t cds_size, bool sums, u8 *out, size_t cap);
u32 bust_cds_sectors(u8 const *cds, size_t cds_size);
/* The packed form with the sound of the four-bit sound sectors apart: `sound` takes BUST_CDS_SOUND bytes for each of
 * them, in order, `stereo` a byte (the coding's bit 0), `*sound_sectors` their count; both hold `sectors` entries at
 * most. */
enum { BUST_CDS_SOUND = 18 * 120 };
u8 *bust_cds_pack_sound(u8 const *raw, u32 sectors, size_t *size, u8 *sound, u8 *stereo, u32 *sound_sectors);

/* The same, and with the data after the first 32 bytes of the sectors `video` marks kept apart too (video: a byte a
 * sector, or NULL; only a sector bust_cds_form1 accepts may be marked). The caller holds those bytes. */
enum { BUST_CDS_VIDEO = 2016 };
bool bust_cds_form1(u8 const *sector);
u8 *bust_cds_pack_apart(u8 const *raw, u32 sectors, size_t *size, u8 *sound, u8 *stereo, u32 *sound_sectors, u8 const *video);

/* A form read a sector at a time (no allocation: a player's thread). */
typedef struct {
	u8 const *flags, *f, *d;
	u32 sectors, at;
	u8 expect[4];
	bool sums;
} bust_cds_reader;
/* False when the form is damaged. `sums` as bust_cds_unpack's. */
bool bust_cds_read_begin(bust_cds_reader *r, u8 const *cds, size_t cds_size, bool sums);
/* The next sector's sound is apart: 0 no, 1 mono, 2 stereo. */
int bust_cds_read_sound(bust_cds_reader const *r);
/* The next sector's data after its first 32 bytes is apart: those 32 bytes (a video chunk's header), else NULL. */
u8 const *bust_cds_read_video(bust_cds_reader const *r);
/* The next sector (2352 bytes) into `out`; `apart`: what of it is apart (BUST_CDS_SOUND or BUST_CDS_VIDEO bytes), else
 * unused. False past the last sector, or without the bytes that are apart. */
bool bust_cds_read_sector(bust_cds_reader *r, u8 const *apart, u8 *out);

/* The packed form's greatest length for `sectors` sectors. */
#define BUST_CDS_MAX(sectors) (8 + (size_t)(sectors) * (1 + BUST_CD_SECTOR))

#endif
