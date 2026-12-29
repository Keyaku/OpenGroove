/* movie.c — a movie's sectors with its frames coded (movie.h). */
#include "movie.h"

#include <string.h>

#include "cdsector.h"
#include "crc32.h"
#include "deflate.h"
#include "inflate.h"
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

/* A movie's frames through their coder: every frame the coder takes is marked in `video` (a byte a sector) and coded.
 * The stream is cut into parts, one for each run of `per` sectors (one in all when per is 0): a part holds the frames
 * whose first sector is in its run. */
typedef struct {
	u8 *video, *frame;
	bust_mdc *c;
	u8 **part;
	size_t *part_n;
	u32 parts, taken;
} movie_coded;

static void coded_free(movie_coded *const m)
{
	for (u32 k = 0; m->part && k < m->parts; k++) {
		bust_free(m->part[k]);
	}
	bust_free(m->part);
	bust_free(m->part_n);
	bust_free(m->video);
	bust_free(m->frame);
	bust_mdc_free(m->c);
}

/* The parts up to `upto` (not included) ended: the coder's bytes since the part before. */
static bool coded_close(movie_coded *const m, u32 *const open, u32 const upto)
{
	for (; *open < upto; (*open)++) {
		m->part[*open] = bust_mdc_encode_part(m->c, &m->part_n[*open]);
		if (!m->part[*open]) {
			return false;
		}
	}
	return true;
}

static bool coded_make(movie_coded *const m, u8 const *const raw, u32 const sectors, u32 const per)
{
	memset(m, 0, sizeof *m);
	m->parts = per ? (sectors + per - 1) / per : 1;
	m->video = bust_calloc(sectors ? sectors : 1, 1);
	m->frame = bust_alloc(CHUNKS_MAX * PAYLOAD);
	m->c = bust_mdc_new();
	m->part = bust_calloc(m->parts ? m->parts : 1, sizeof *m->part);
	m->part_n = bust_calloc(m->parts ? m->parts : 1, sizeof *m->part_n);
	if (!m->video || !m->frame || !m->c || !m->part || !m->part_n) {
		return false;
	}
	u32 i = 0, open = 0;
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
			memcpy(m->frame + (size_t)n * PAYLOAD, s + 24 + 32, PAYLOAD);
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
			zeros = m->frame[k] == 0;
		}
		if (!coded_close(m, &open, per ? i / per : 0)) {
			return false;
		}
		if (!zeros || !bust_mdc_encode_frame(m->c, m->frame, h.size, h.width, h.height)) {
			i++;
			continue;
		}
		for (u32 k = 0; k < n; k++) {
			m->video[at[k]] = 1;
		}
		m->taken++;
		i = at[n - 1];
		i++;
	}
	return coded_close(m, &open, m->parts);
}

u8 *bust_movie_pack(u8 const *raw, u32 sectors, size_t *const size)
{
	movie_coded m;
	u8 *out = NULL, *cds = NULL;
	size_t cds_size = 0;
	if (coded_make(&m, raw, sectors, 0)) {
		cds = bust_cds_pack_apart(raw, sectors, &cds_size, NULL, NULL, NULL, m.taken ? m.video : NULL);
	}
	size_t const stream_size = m.part_n ? m.part_n[0] : 0;
	if (cds && (!m.taken || cds_size > 0xffffffffu || stream_size > 0xffffffffu)) {
		if (m.taken) {
			bust_free(cds); cds = bust_cds_pack(raw, sectors, &cds_size);
		}
		out = cds;
		cds = NULL;
		*size = cds_size;
	} else if (cds) {
		out = bust_alloc(12 + cds_size + stream_size);
	}
	if (out && cds) {
		memcpy(out, "MOV1", 4);
		wr32(out + 4, (u32)cds_size);
		wr32(out + 8, (u32)stream_size);
		memcpy(out + 12, cds, cds_size);
		memcpy(out + 12 + cds_size, m.part[0], stream_size);
		*size = 12 + cds_size + stream_size;
	}
	bust_free(cds);
	coded_free(&m);
	return out;
}

/* ── the chunked entry ──────────────────────────────────────────────────────────────────────────────────────────── */

enum { CHUNK_HEAD = 12 };

/* Chunk k's bytes: its sectors' packed form deflated, behind the three lengths, and its part of the frames' stream. */
static u8 *chunk_pack(u8 const *const raw, u32 const n, u8 const *const video, u8 const *const part, size_t const part_n,
	size_t *const size, size_t *const form)
{
	size_t cds_n = 0, z_n = 0;
	u8 *const cds = bust_cds_pack_apart(raw, n, &cds_n, NULL, NULL, NULL, video);
	u8 *const z = cds ? bust_deflate(cds, cds_n, &z_n) : NULL;
	bust_free(cds);
	u8 *const out = z && cds_n <= 0xffffffffu && z_n <= 0xffffffffu && part_n <= 0xffffffffu ? bust_alloc(CHUNK_HEAD + z_n + part_n) : NULL;
	if (out) {
		wr32(out, (u32)cds_n);
		wr32(out + 4, (u32)z_n);
		wr32(out + 8, (u32)part_n);
		memcpy(out + CHUNK_HEAD, z, z_n);
		if (part_n) {
			memcpy(out + CHUNK_HEAD + z_n, part, part_n);
		}
		*size = CHUNK_HEAD + z_n + part_n;
		*form = cds_n;
	}
	bust_free(z);
	return out;
}

u8 *bust_movie_pack_chunks(u8 const *const raw, u32 const sectors, u32 const per, bool const coded, size_t *const size)
{
	if (!sectors || !per || per > BUST_MOVIE_PER_MAX) {
		return NULL;
	}
	u32 const chunks = (sectors + per - 1) / per;
	movie_coded m;
	memset(&m, 0, sizeof m);
	u8 **const chunk = bust_calloc(chunks, sizeof *chunk);
	size_t *const chunk_n = bust_calloc(chunks, sizeof *chunk_n);
	bool ok = chunk && chunk_n && (!coded || coded_make(&m, raw, sectors, per));
	size_t total = BUST_MOVIE_HEAD + (size_t)chunks * BUST_MOVIE_INDEX, longest = 0, form = 0;
	for (u32 k = 0; ok && k < chunks; k++) {
		u32 const first = k * per, n = sectors - first < per ? sectors - first : per;
		size_t f = 0;
		chunk[k] = chunk_pack(raw + (size_t)first * BUST_CD_SECTOR, n, coded ? m.video + first : NULL, coded ? m.part[k] : NULL,
			coded ? m.part_n[k] : 0, &chunk_n[k], &f);
		ok = chunk[k] != NULL;
		if (ok) {
			total += chunk_n[k];
			longest = chunk_n[k] > longest ? chunk_n[k] : longest;
			form = f > form ? f : form;
		}
	}
	u8 *const out = ok && total <= 0xffffffffu ? bust_alloc(total) : NULL;
	if (out) {
		memcpy(out, "MOV2", 4);
		wr32(out + 4, sectors);
		wr32(out + 8, per);
		wr32(out + 12, chunks);
		wr32(out + 16, (u32)longest);
		wr32(out + 20, (u32)form);
		size_t at = BUST_MOVIE_HEAD + (size_t)chunks * BUST_MOVIE_INDEX;
		for (u32 k = 0; k < chunks; k++) {
			u8 *const ix = out + BUST_MOVIE_HEAD + (size_t)k * BUST_MOVIE_INDEX;
			wr32(ix, (u32)at);
			wr32(ix + 4, (u32)chunk_n[k]);
			wr32(ix + 8, bust_crc32(0, chunk[k], chunk_n[k]));
			memcpy(out + at, chunk[k], chunk_n[k]);
			at += chunk_n[k];
		}
		*size = total;
	}
	for (u32 k = 0; chunk && k < chunks; k++) {
		bust_free(chunk[k]);
	}
	bust_free(chunk);
	bust_free(chunk_n);
	coded_free(&m);
	return out;
}

bool bust_movie_head_read(u8 const *const data, size_t const size, bust_movie_head *const h)
{
	if (!data || size < BUST_MOVIE_HEAD || memcmp(data, "MOV2", 4)) {
		return false;
	}
	h->sectors = rd32(data + 4);
	h->per = rd32(data + 8);
	h->chunks = rd32(data + 12);
	h->longest = rd32(data + 16);
	h->form = rd32(data + 20);
	return h->sectors && h->per && h->per <= BUST_MOVIE_PER_MAX && h->chunks == (h->sectors + h->per - 1) / h->per
		&& h->longest >= CHUNK_HEAD && h->form <= BUST_CDS_MAX(h->per);
}

/* A coded movie's sectors as they come back, in order: the coder, the frame being given out and the chunk of it the
 * frame's next sector must be, of how many. */
typedef struct {
	bust_mdc *c;
	u8 *frame;
	u32 next, chunks;
} frames_back;

/* The form's next sector into out; a coded frame's first sector decodes the frame. */
static bool sector_back(frames_back *const b, bust_cds_reader *const r, u8 *const out)
{
	u8 const *const head = bust_cds_read_video(r), *apart = NULL;
	if (head) {
		chunk_head h;
		if (!chunk_read(head, &h) || h.chunk != (b->next < b->chunks ? b->next : 0)) {
			return false;
		}
		if (h.chunk == 0) {
			b->chunks = h.chunks;
			memset(b->frame, 0, (size_t)h.chunks * PAYLOAD);
			if (!bust_mdc_decode_frame(b->c, h.width, h.height, b->frame, h.size)) {
				return false;
			}
		} else if (h.chunks != b->chunks) {
			return false;
		}
		apart = b->frame + (size_t)h.chunk * PAYLOAD;
		b->next = h.chunk + 1;
	}
	return bust_cds_read_sector(r, apart, out);
}

struct bust_movie_stream {
	bust_movie_head h;
	u8 *index;          /* a chunk's offset, length and checksum, as stored */
	u8 *form;           /* a chunk's packed form, inflated */
	frames_back back;
	u32 at;             /* the chunk bust_movie_stream_next gives next */
	bool sums, bad;
};

void bust_movie_stream_free(bust_movie_stream *const s)
{
	if (!s) {
		return;
	}
	bust_mdc_free(s->back.c);
	bust_free(s->back.frame);
	bust_free(s->index);
	bust_free(s->form);
	bust_free(s);
}

bust_movie_stream *bust_movie_stream_new(bust_movie_head const *const h, u8 const *const index, u64 const entry_size, bool const sums)
{
	size_t const index_n = (size_t)h->chunks * BUST_MOVIE_INDEX;
	bust_movie_stream *const s = bust_calloc(1, sizeof *s);
	if (!s) {
		return NULL;
	}
	s->h = *h;
	s->sums = sums;
	s->index = bust_alloc(index_n);
	s->form = bust_alloc(h->form ? h->form : 1);
	s->back.c = bust_mdc_new();
	s->back.frame = bust_alloc(CHUNKS_MAX * PAYLOAD);
	bool ok = s->index && s->form && s->back.c && s->back.frame;
	if (ok) {
		memcpy(s->index, index, index_n);
	}
	for (u32 k = 0; ok && k < h->chunks; k++) {
		u32 const off = rd32(s->index + (size_t)k * BUST_MOVIE_INDEX), len = rd32(s->index + (size_t)k * BUST_MOVIE_INDEX + 4);
		ok = off >= BUST_MOVIE_HEAD + index_n && len >= CHUNK_HEAD && len <= h->longest && (u64)off + len <= entry_size;
	}
	if (!ok) {
		bust_movie_stream_free(s); return NULL;
	}
	return s;
}

bool bust_movie_stream_place(bust_movie_stream const *const s, u32 const k, u32 *const offset, u32 *const length)
{
	if (!s || k >= s->h.chunks) {
		return false;
	}
	*offset = rd32(s->index + (size_t)k * BUST_MOVIE_INDEX);
	*length = rd32(s->index + (size_t)k * BUST_MOVIE_INDEX + 4);
	return true;
}

bool bust_movie_stream_next(bust_movie_stream *const s, u8 const *const chunk, size_t const length, u8 *const out, u32 *const sectors)
{
	if (!s || s->bad || s->at >= s->h.chunks) {
		return false;
	}
	u32 const k = s->at, first = k * s->h.per, n = s->h.sectors - first < s->h.per ? s->h.sectors - first : s->h.per;
	u8 const *const ix = s->index + (size_t)k * BUST_MOVIE_INDEX;
	s->bad = true;   /* until the chunk is whole */
	if (length != rd32(ix + 4) || bust_crc32(0, chunk, length) != rd32(ix + 8)) {
		return false;
	}
	size_t const form_n = rd32(chunk), z_n = rd32(chunk + 4), part_n = rd32(chunk + 8);
	size_t got = 0;
	if (form_n > s->h.form || z_n > length - CHUNK_HEAD || part_n != length - CHUNK_HEAD - z_n
		|| !bust_inflate(chunk + CHUNK_HEAD, z_n, s->form, form_n, &got, NULL) || got != form_n) {
		return false;
	}
	bust_cds_reader r;
	if (!bust_cds_read_begin(&r, s->form, form_n, s->sums) || r.sectors != n) {
		return false;
	}
	if (part_n) {
		bust_mdc_decode_begin(s->back.c, chunk + CHUNK_HEAD + z_n, part_n);
	}
	for (u32 i = 0; i < n; i++) {
		if (!sector_back(&s->back, &r, out + (size_t)i * BUST_CD_SECTOR)) {
			return false;
		}
	}
	s->bad = false;
	s->at++;
	*sectors = n;
	return true;
}

/* A chunked entry held whole: every chunk in turn. */
static u8 *chunks_unpack(u8 const *const data, size_t const data_size, bool const sums, size_t *const size)
{
	bust_movie_head h;
	if (!bust_movie_head_read(data, data_size, &h) || BUST_MOVIE_HEAD + (u64)h.chunks * BUST_MOVIE_INDEX > data_size) {
		return NULL;
	}
	bust_movie_stream *const s = bust_movie_stream_new(&h, data + BUST_MOVIE_HEAD, data_size, sums);
	size_t const n = (size_t)h.sectors * BUST_CD_SECTOR;
	u8 *const out = s ? bust_alloc(n) : NULL;
	bool ok = out != NULL;
	for (u32 k = 0; ok && k < h.chunks; k++) {
		u32 off = 0, len = 0, got = 0;
		ok = bust_movie_stream_place(s, k, &off, &len)
			&& bust_movie_stream_next(s, data + off, len, out + (size_t)k * h.per * BUST_CD_SECTOR, &got);
	}
	bust_movie_stream_free(s);
	if (!ok) {
		bust_free(out); return NULL;
	}
	*size = n;
	return out;
}

/* ── an entry held whole ────────────────────────────────────────────────────────────────────────────────────────── */

static bool movie_is_chunks(u8 const *const data, size_t const size) { return data && size >= BUST_MOVIE_HEAD && !memcmp(data, "MOV2", 4); }

bool bust_movie_is(u8 const *const data, size_t const size)
{
	return bust_cds_is(data, size) || movie_is_chunks(data, size) || (data && size >= 12 && !memcmp(data, "MOV1", 4));
}

u8 *bust_movie_unpack(u8 const *const data, size_t const data_size, bool const sums, size_t *const size)
{
	if (bust_cds_is(data, data_size)) {
		return bust_cds_unpack(data, data_size, sums, size);
	}
	if (movie_is_chunks(data, data_size)) {
		return chunks_unpack(data, data_size, sums, size);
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
	frames_back b = { bust_mdc_new(), bust_alloc(CHUNKS_MAX * PAYLOAD), 0, 0 };
	bool ok = out && b.frame && b.c;
	if (ok) {
		bust_mdc_decode_begin(b.c, data + 12 + cds_size, stream_size);
	}
	for (u32 i = 0; ok && i < r.sectors; i++) {
		ok = sector_back(&b, &r, out + (size_t)i * BUST_CD_SECTOR);
	}
	bust_free(b.frame);
	bust_mdc_free(b.c);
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
	if (movie_is_chunks(data, data_size)) {
		return chunks_unpack(data, data_size, false, size);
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
