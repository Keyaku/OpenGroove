/* formats.h — on-disc container readers for Bust a Groove (EU, SCES_013.13).
 *
 * Containers:
 *   DFS_  "DFS_" + u32 count + count*(u32 off, u32 size) + payload
 *   BPE_  "BPE_" + u32(BE size) + Philip Gage byte-pair stream
 *   TIM   u32 0x10 + u32 flags + optional CLUT + image
 *   VAB   "pBAV" header + separate SPU-ADPCM waveform body
 *   SEDT  sub-resource table holding pBAV headers and their VB bodies
 */
#ifndef BUST_FORMAT_FORMATS_H
#define BUST_FORMAT_FORMATS_H

#include "../util/bust_a_groove.h"

/* ── DFS_ ──────────────────────────────────────────────────────────────────── */

typedef struct {
	u32 off;
	u32 size;
} dfs_entry;

typedef struct {
	u8 const *data;
	size_t size;
	dfs_entry *entries;
	u32 count;
} dfs_archive;

bool dfs_open(dfs_archive *a, u8 const *data, size_t size);
void dfs_close(dfs_archive *a);
u8 const *dfs_entry_data(dfs_archive const *a, u32 index, u32 *size_out);

/* ── length-prefixed block lists ─────────────────────────────────────────────── */

/* Walks `{u32 size (low two bits masked); payload[size]}` blocks until a zero size, storing each payload's address in
 * `out` (up to `max`); returns the block count (the original's fn_80016edc / block_list_ptrs_aligned: the camera-section
 * tables of the stage DFS and of the common DFS). */
int block_list_ptrs(u8 const *data, size_t size, u8 const **out, int max);

/* ── BPE_ ──────────────────────────────────────────────────────────────────── */

/* Decompresses a BPE_ stream into a freshly allocated buffer.
 * `out_size` receives the decompressed length. Returns NULL on failure. */
u8 *bpe_decode(u8 const *data, size_t size, size_t *out_size);

/* ── TIM ───────────────────────────────────────────────────────────────────── */

typedef struct {
	u32 flags;
	/* The PSX TIM's pixel mode: 0 = 4bpp, 2 = 16bpp. (The flags word's
	 * bit 0 selects 16bpp; there is no 8bpp on this disc.) */
	u32 pmode;
	bool has_clut;  /* the flags word's bit 3 */

	u32 clut_size;
	u16 clut_w, clut_h;
	u8 const *clut;     /* clut_w * clut_h RGB555 entries */
	u32 image_w, image_h; /* image_w in 16-bit words for direct modes */
	u8 const *pixels;
} tim_info;

bool tim_parse(u8 const *data, size_t size, tim_info *t);

/* Decodes one palette row into RGBA8. `row` selects the CLUT row.
 * 4bpp/8bpp: index lookup. 16bpp: direct colour (row ignored).
 * Returns the byte count written (w*h*4), or 0 on failure. */
u32 tim_decode_rgba(tim_info const *t, u32 row, u8 *out_rgba, u32 max_bytes);

/* ── VAB / VAG ─────────────────────────────────────────────────────────────── */

typedef struct {
	u16 nprog;
	u16 nvag;
	u32 tone_base;   /* offset of the 32-byte tone attribute table */
	u32 vagtab;      /* offset of the 256-entry VAG size table */
} vab_header;

bool vab_parse(u8 const *data, size_t size, u32 base, vab_header *h);
u32 vab_vag_size(u8 const *data, size_t size, vab_header const *h, u32 vag);
u32 vab_body_size(u8 const *data, size_t size, vab_header const *h);
u8 vab_center_note(u8 const *data, size_t size, vab_header const *h, u32 vag);
u32 vab_vag_rate(u32 center_note);

/* Decodes SPU-ADPCM into int16 PCM. Returns sample count. */
u32 vag_decode(u8 const *src, u32 size, s16 *out, u32 max_samples);
/* The same, and the loop: `*loop_start` is the sample the loop restarts at when the data ends with the
 * repeat flag (block flags 4 = loop start, 3 = end and repeat), or -1 for a clip that plays once. */
u32 vag_decode_loop(u8 const *src, u32 size, s16 *out, u32 max_samples, s32 *loop_start);
/* Its count and loop start alone, from the blocks' flags. */
u32 vag_measure(u8 const *src, u32 size, s32 *loop_start);

enum { VAG_BLOCK_SAMPLES = 28 };

/* A clip read a sample at a time: vag_decode's samples in its order, each block decoded when the read reaches it (as the SPU
 * plays a voice). A copy of the struct is a position to come back to (a loop's start). */
typedef struct {
	u8 const *src;   /* not owned */
	u32 size;
	u32 at;          /* the next block's offset */
	s32 h[2];        /* the filter's two last samples */
	s16 blk[VAG_BLOCK_SAMPLES];
	u8 i, n;         /* the next sample of `blk`, and how many it holds */
} vag_stream;
void vag_stream_open(vag_stream *st, u8 const *src, u32 size);
/* The next sample; false past the clip's last. */
bool vag_stream_next(vag_stream *st, s16 *out);

/* ── SEDT ──────────────────────────────────────────────────────────────────── */

typedef struct {
	u32 off;
	u32 size;
} sedt_sub;

typedef struct {
	u8 const *data;
	size_t size;
	sedt_sub *subs;
	u32 count;
} sedt_archive;

bool sedt_open(sedt_archive *a, u8 const *data, size_t size);
void sedt_close(sedt_archive *a);

/* Pairs each pBAV header sub with the signature-less body sub whose length
 * equals that header's VAG size-table sum. Fills `heads` and `bodies` with
 * sub indices. Returns the number of pairs. */
u32 sedt_pair_vabs(sedt_archive const *a, u32 *heads, u32 *bodies, u32 max_pairs);

#endif
