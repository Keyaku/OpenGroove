/* movie.c — a movie's sectors with its frames coded (movie.h). */
#include "movie.h"

#include <string.h>

#include "cdsector.h"
#include "mdcodec.h"

#define PAYLOAD BUST_CDS_VIDEO
enum { CHUNKS_MAX = 64 };   /* a frame's chunks at most: 129 kB of bitstream */

/* A video chunk's header (format/str.h): the sector's data from its start. */
typedef struct { u32 chunk, chunks, frame, size; int width, height; } chunk_head;

static bool chunk_read(u8 const *const data, chunk_head *const h)
{
	if (rd16(data) != 0x0160 || rd16(data + 2) != 0x8001) {
		return false;
	}
	h->chunk = rd16(data + 4);
	h->chunks = rd16(data + 6);
	h->frame = rd32(data + 8);
	h->size = rd32(data + 12);
	h->width = rd16(data + 16);
	h->height = rd16(data + 18);
	return h->chunks >= 1 && h->chunks <= CHUNKS_MAX && h->chunk < h->chunks && h->size <= h->chunks * PAYLOAD;
}

static bool chunk_of(u8 const *const sector, chunk_head *h) { return bust_cds_form1(sector) && chunk_read(sector + 24, h); }

/* What bust_movie_pack acquires; the wrapper releases it. */
typedef struct { u8 *video, *frame, *stream, *cds; bust_mdc *c; } movie_pack_res;

static u8 *movie_pack_work(u8 const *const raw, u32 const sectors, size_t *const size, movie_pack_res *const r)
{
	u8 *out = NULL;
	size_t stream_size = 0, cds_size = 0;
	u32 taken = 0;
	if (!r->video || !r->frame || !r->c) {
		return NULL;
	}
	u32 i = 0;
	while (i < sectors) {
		chunk_head h;
		if (!chunk_of(raw + (size_t)i * BUST_CD_SECTOR, &h) || h.chunk != 0) {
			i++;
			continue;
		}
		/* the frame's other chunks: the video sectors after this one, in order */
		u32 at[CHUNKS_MAX], n = 0;
		for (u32 j = i; j < sectors && n < h.chunks; j++) {
			chunk_head g;
			u8 const *const s = raw + (size_t)j * BUST_CD_SECTOR;
			if (!chunk_of(s, &g)) {
				continue;
			}
			if (g.chunk != n || g.chunks != h.chunks || g.frame != h.frame || g.size != h.size || g.width != h.width
				|| g.height != h.height) {
				break;
			}
			memcpy(r->frame + (size_t)n * PAYLOAD, s + 24 + 32, PAYLOAD);
			at[n++] = j;
		}
		if (n != h.chunks) {
			i++;
			continue;
		}
		bool zeros = true;
		for (size_t k = h.size; k < (size_t)n * PAYLOAD; k++) {
			if (!zeros) {
				break;
			}
			zeros = r->frame[k] == 0;
		}
		if (!zeros || !bust_mdc_encode_frame(r->c, r->frame, h.size, h.width, h.height)) {
			i++;
			continue;
		}
		for (u32 k = 0; k < n; k++) {
			r->video[at[k]] = 1;
		}
		taken++;
		i = at[n - 1];
		i++;
	}
	if (taken) {
		r->stream = bust_mdc_encode_end(r->c, &stream_size);
		if (!r->stream) {
			return NULL;
		}
	}
	r->cds = bust_cds_pack_apart(raw, sectors, &cds_size, NULL, NULL, NULL, taken ? r->video : NULL);
	if (!r->cds) {
		return NULL;
	}
	if (!taken || cds_size > 0xffffffffu || stream_size > 0xffffffffu) {
		if (taken) {
			bust_free(r->cds); r->cds = bust_cds_pack(raw, sectors, &cds_size);
		}
		out = r->cds;
		r->cds = NULL;
		*size = cds_size;
		return out;
	}
	out = bust_alloc(12 + cds_size + stream_size);
	if (!out) {
		return NULL;
	}
	memcpy(out, "MOV1", 4);
	wr32(out + 4, (u32)cds_size);
	wr32(out + 8, (u32)stream_size);
	memcpy(out + 12, r->cds, cds_size);
	memcpy(out + 12 + cds_size, r->stream, stream_size);
	*size = 12 + cds_size + stream_size;
	return out;
}

u8 *bust_movie_pack(u8 const *raw, u32 sectors, size_t *const size)
{
	movie_pack_res r;
	r.video = bust_calloc(sectors ? sectors : 1, 1);
	r.frame = bust_alloc(CHUNKS_MAX * PAYLOAD);
	r.c = bust_mdc_new();
	r.stream = NULL;
	r.cds = NULL;
	u8 *const out = movie_pack_work(raw, sectors, size, &r);
	bust_free(r.video);
	bust_free(r.frame);
	bust_free(r.stream);
	bust_free(r.cds);
	bust_mdc_free(r.c);
	return out;
}

bool bust_movie_is(u8 const *const data, size_t const size)
{
	return bust_cds_is(data, size) || (data && size >= 12 && !memcmp(data, "MOV1", 4));
}

u8 *bust_movie_unpack(u8 const *const data, size_t const data_size, bool const sums, size_t *const size)
{
	if (bust_cds_is(data, data_size)) {
		return bust_cds_unpack(data, data_size, sums, size);
	}
	if (!bust_movie_is(data, data_size)) {
		return NULL;
	}
	size_t const cds_size = rd32(data + 4), stream_size = rd32(data + 8);
	if (cds_size > data_size - 12 || stream_size != data_size - 12 - cds_size) {
		return NULL;
	}
	bust_cds_reader r;
	if (!bust_cds_read_begin(&r, data + 12, cds_size, sums)) {
		return NULL;
	}
	size_t const n = (size_t)r.sectors * BUST_CD_SECTOR;
	u8 *const out = bust_alloc(n ? n : 1);
	u8 *const frame = bust_alloc(CHUNKS_MAX * PAYLOAD);
	bust_mdc *const c = bust_mdc_new();
	bool ok = out && frame && c;
	if (ok) {
		bust_mdc_decode_begin(c, data + 12 + cds_size, stream_size);
	}
	u32 next = 0, chunks = 0;   /* the chunk a coded frame's next sector must be, of how many */
	for (u32 i = 0; ok && i < r.sectors; i++) {
		u8 const *const head = bust_cds_read_video(&r), *apart = NULL;
		if (head) {
			chunk_head h;
			ok = chunk_read(head, &h) && h.chunk == (next < chunks ? next : 0);
			if (ok && h.chunk == 0) {
				chunks = h.chunks;
				memset(frame, 0, (size_t)chunks * PAYLOAD);
				ok = bust_mdc_decode_frame(c, h.width, h.height, frame, h.size);
			} else if (ok) {
				ok = h.chunks == chunks;
			}
			if (!ok) {
				break;
			}
			apart = frame + (size_t)h.chunk * PAYLOAD;
			next = h.chunk + 1;
		}
		ok = bust_cds_read_sector(&r, apart, out + (size_t)i * BUST_CD_SECTOR);
	}
	bust_free(frame);
	bust_mdc_free(c);
	if (!ok) {
		bust_free(out); return NULL;
	}
	*size = n;
	return out;
}

struct bust_movie_fill {
	bust_mdc *c;
	u8 *mark;       /* a byte a sector: its bitstream is the coder's */
	u8 *frame;
	u32 sectors, at;
	bool bad;
};

void bust_movie_fill_end(bust_movie_fill *const f)
{
	if (!f) {
		return;
	}
	bust_mdc_free(f->c);
	bust_free(f->mark);
	bust_free(f->frame);
	bust_free(f);
}

u8 *bust_movie_unpack_begin(u8 const *const data, size_t const data_size, size_t *const size, bust_movie_fill **const fill)
{
	*fill = NULL;
	if (bust_cds_is(data, data_size)) {
		return bust_cds_unpack(data, data_size, false, size);
	}
	if (!bust_movie_is(data, data_size)) {
		return NULL;
	}
	size_t const cds_size = rd32(data + 4), stream_size = rd32(data + 8);
	if (cds_size > data_size - 12 || stream_size != data_size - 12 - cds_size) {
		return NULL;
	}
	bust_cds_reader r;
	if (!bust_cds_read_begin(&r, data + 12, cds_size, false)) {
		return NULL;
	}
	size_t const n = (size_t)r.sectors * BUST_CD_SECTOR;
	u8 *const out = bust_alloc(n ? n : 1);
	bust_movie_fill *const f = bust_calloc(1, sizeof *f);
	bool ok = out && f;
	if (ok) {
		f->c = bust_mdc_new();
		f->mark = bust_calloc(r.sectors ? r.sectors : 1, 1);
		f->frame = bust_alloc(CHUNKS_MAX * PAYLOAD);
		f->sectors = r.sectors;
		ok = f->c && f->mark && f->frame;
	}
	static u8 const zeros[PAYLOAD];
	for (u32 i = 0; ok && i < r.sectors; i++) {
		f->mark[i] = bust_cds_read_video(&r) != NULL;
		ok = bust_cds_read_sector(&r, zeros, out + (size_t)i * BUST_CD_SECTOR);
	}
	if (!ok) {
		bust_free(out); bust_movie_fill_end(f); return NULL;
	}
	bust_mdc_decode_begin(f->c, data + 12 + cds_size, stream_size);
	*size = n;
	*fill = f;
	return out;
}

bool bust_movie_fill_next(bust_movie_fill *const f, u8 *const sectors, u32 *const ready)
{
	*ready = f->sectors;
	if (f->bad) {
		return false;
	}
	u32 i = f->at;
	while (i < f->sectors && !f->mark[i]) {
		i++;
	}
	if (i == f->sectors) {
		f->at = i; return false;
	}
	chunk_head h;
	f->bad = true;   /* until the frame is whole */
	if (!chunk_read(sectors + (size_t)i * BUST_CD_SECTOR + 24, &h) || h.chunk != 0) {
		return false;
	}
	memset(f->frame, 0, (size_t)h.chunks * PAYLOAD);
	if (!bust_mdc_decode_frame(f->c, h.width, h.height, f->frame, h.size)) {
		return false;
	}
	for (u32 k = 0; k < h.chunks; k++, i++) {
		while (i < f->sectors && !f->mark[i]) {
			i++;
		}
		chunk_head g;
		if (i == f->sectors || !chunk_read(sectors + (size_t)i * BUST_CD_SECTOR + 24, &g) || g.chunk != k || g.chunks != h.chunks) {
			return false;
		}
		memcpy(sectors + (size_t)i * BUST_CD_SECTOR + 24 + 32, f->frame + (size_t)k * PAYLOAD, PAYLOAD);
	}
	f->bad = false;
	f->at = i;
	*ready = i;
	return true;
}
