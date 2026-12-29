/* str.c — see str.h. */
#include "str.h"

#include <stdio.h>
#include <string.h>

#include <pthread.h>

#include "../pack/movie.h"
#include "xa.h"

enum {
	CHUNK_PAYLOAD = 2016,
	CHUNK_HEADER = 32,
	DATA_OFFSET = 24,
	SOUND_FRAMES = 4032,   /* a sound sector's frames at most: 18 groups of 8 units of 28 samples, in mono */
};

/* A movie read as it plays: its sectors come a chunk at a time (a chunked entry's own chunks, or BUST_MOVIE_CHUNK sectors
 * of a file of raw ones), made by a thread into one of a few windows. The frames' reader and the sound's each stand in
 * a chunk; the thread keeps the frames' chunk and makes up to the one after the further of the two, into the oldest
 * window whose chunk the frames have left: the sound keeps what it reads while it is in the frames' chunk, the one
 * before or the one after. */
enum { WINDOWS = 3 };

typedef struct {
	u8 *sectors;
	s32 chunk;           /* -1: none, or being made */
	u32 n;               /* its sectors */
} str_window;

typedef struct {
	bust_io io;
	bust_movie_stream *mov;   /* a chunked entry's reader; NULL over raw sectors */
	u8 *packed;               /* a chunk as stored */
	u32 per, chunks, sectors;
	str_window w[WINDOWS];
	pthread_t thread;
	pthread_mutex_t mu;
	pthread_cond_t wake;      /* the thread's: a reader moved on, or the movie closes */
	pthread_cond_t made_cv;   /* the frames' reader's: a chunk was made */
	/* under mu */
	bool stop, bad;
	u32 made;                 /* the chunk to make next: those before it were made in order */
	u32 video, audio;         /* the chunk each reader stands in */
} str_stream;

struct bust_str {
	u8 *data;
	size_t size;
	u32 sectors;
	u32 cursor;
	u8 *frame;           /* the assembly buffer */
	size_t frame_cap;
	/* read as it plays (bust_str_open_stream): the window the frames' reader is in */
	str_stream *st;
	u8 const *win;
	u32 win_first, win_n;
	/* the sound's reader (bust_str_read_audio): its sector, and the one decoded last */
	bust_xa_decoder xa;
	s16 *pcm;
	u32 pcm_n, pcm_pos;
	u32 sound_at;
	bool sound_end;
	/* a pack's entry whose frames a thread decodes ahead (bust_str_open_entry) */
	u8 *entry;
	bust_movie_fill *fill;
	pthread_t filler;
	pthread_mutex_t mu;
	pthread_cond_t filled;
	bool filling;        /* the thread exists */
	bool stop;           /* under mu */
	u32 ready;           /* under mu: the sectors from the first whose video is there */
	u32 seen;            /* the reader's own copy of it */
};

static void *fill_work(void *const arg)
{
	bust_str *s = (bust_str *)arg;
	for (;;) {
		pthread_mutex_lock(&s->mu);
		bool const stop = s->stop;
		pthread_mutex_unlock(&s->mu);
		if (stop) {
			break;
		}
		u32 ready = 0;
		bool const more = bust_movie_fill_next(s->fill, s->data, &ready);
		pthread_mutex_lock(&s->mu);
		s->ready = ready;
		pthread_cond_broadcast(&s->filled);
		pthread_mutex_unlock(&s->mu);
		if (!more) {
			break;
		}
	}
	return NULL;
}

/* Waits until the sector's video is there. */
static void wait_sector(bust_str *const s, u32 const index)
{
	if (index < s->seen) {
		return;
	}
	pthread_mutex_lock(&s->mu);
	while (s->ready <= index) {
		pthread_cond_wait(&s->filled, &s->mu);
	}
	s->seen = s->ready;
	pthread_mutex_unlock(&s->mu);
}

bust_str *bust_str_open_entry(u8 *entry, size_t size)
{
	bust_movie_fill *fill = NULL;
	size_t n = 0;
	u8 *data = entry ? bust_movie_unpack_begin(entry, size, &n, &fill) : NULL;
	bust_str *const s = data ? bust_str_open_owned(data, n) : NULL;
	if (!s || !fill) {
		bust_movie_fill_end(fill);
		bust_free(entry);
		return s;
	}
	s->entry = entry;
	s->fill = fill;
	pthread_mutex_init(&s->mu, NULL);
	pthread_cond_init(&s->filled, NULL);
	s->filling = pthread_create(&s->filler, NULL, fill_work, s) == 0;
	if (!s->filling) {   /* no thread: every frame now */
		u32 ready;
		while (bust_movie_fill_next(fill, s->data, &ready)) {
			/* every frame is filled here */
		}
		pthread_mutex_destroy(&s->mu);
		pthread_cond_destroy(&s->filled);
	}
	s->seen = s->filling ? 0 : s->sectors;
	return s;
}

bust_str *bust_str_open(char const *const path)
{
	blob b;
	if (!blob_read_file(&b, path)) {
		return NULL;
	}
	return bust_str_open_owned(b.data, b.size);   /* it takes the bytes, and frees them when they are no movie */
}

bust_str *bust_str_open_owned(u8 *const data, size_t const size)
{
	if (!data || size == 0 || size % BUST_STR_SECTOR != 0) {
		bust_free(data); return NULL;
	}
	bust_str *const s = bust_calloc(1, sizeof(*s));
	if (!s) {
		bust_free(data); return NULL;
	}
	s->data = data;
	s->size = size;
	s->sectors = (u32)(size / BUST_STR_SECTOR);
	s->seen = s->sectors;
	return s;
}

/* ── read as it plays ───────────────────────────────────────────────────────────────────────────────────────────── */

static str_window *window_of(str_stream *const t, u32 const chunk)
{
	for (int i = 0; i < WINDOWS; i++) {
		if (t->w[i].chunk == (s32)chunk) {
			return &t->w[i];
		}
	}
	return NULL;
}

/* Chunk k's sectors into out: read, and unpacked when the source is a chunked entry. */
static bool stream_chunk(str_stream *const t, u32 const k, u8 *const out, u32 *const n)
{
	if (t->mov) {
		u32 off = 0, len = 0;
		return bust_movie_stream_place(t->mov, k, &off, &len) && t->io.read_at(t->io.user, off, t->packed, len) == len
			&& bust_movie_stream_next(t->mov, t->packed, len, out, n);
	}
	u32 const first = k * t->per;
	*n = t->sectors - first < t->per ? t->sectors - first : t->per;
	size_t const bytes = (size_t)*n * BUST_STR_SECTOR;
	return t->io.read_at(t->io.user, (u64)first * BUST_STR_SECTOR, out, bytes) == bytes;
}

static void *stream_work(void *const arg)
{
	str_stream *const t = arg;
	pthread_mutex_lock(&t->mu);
	for (;;) {
		str_window *w = NULL;
		while (!t->stop) {
			u32 const ahead = (t->video > t->audio ? t->video : t->audio) + 1;
			if (!t->bad && t->made < t->chunks && t->made <= ahead) {
				/* the oldest the frames have left: the sound may still be a chunk behind them */
				for (int i = 0; i < WINDOWS; i++) {
					if (t->w[i].chunk < (s32)t->video && (!w || t->w[i].chunk < w->chunk)) {
						w = &t->w[i];
					}
				}
				if (w) {
					break;
				}
			}
			pthread_cond_wait(&t->wake, &t->mu);
		}
		if (t->stop) {
			break;
		}
		u32 const k = t->made;
		w->chunk = -1;   /* no reader's while it is written */
		pthread_mutex_unlock(&t->mu);
		u32 n = 0;
		bool const ok = stream_chunk(t, k, w->sectors, &n);
		pthread_mutex_lock(&t->mu);
		if (ok) {
			w->chunk = (s32)k;
			w->n = n;
			t->made = k + 1;
		} else {
			t->bad = true;   /* the movie ends where it cannot be read */
		}
		pthread_cond_broadcast(&t->made_cv);
	}
	pthread_mutex_unlock(&t->mu);
	return NULL;
}

static void stream_free(str_stream *const t)
{
	if (!t) {
		return;
	}
	bust_movie_stream_free(t->mov);
	bust_free(t->packed);
	for (int i = 0; i < WINDOWS; i++) {
		bust_free(t->w[i].sectors);
	}
	if (t->io.close) {
		t->io.close(t->io.user);
	}
	bust_free(t);
}

/* The source's layout read and its buffers made: false when it is no movie, or without memory. */
static bool stream_begin(str_stream *const t)
{
	static u8 const sync[12] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };
	u8 head[BUST_MOVIE_HEAD];
	bust_movie_head h;
	if (t->io.size < sizeof head || t->io.read_at(t->io.user, 0, head, sizeof head) != sizeof head) {
		return false;
	}
	if (bust_movie_head_read(head, sizeof head, &h)) {
		size_t const index_n = (size_t)h.chunks * BUST_MOVIE_INDEX;
		u8 *const index = BUST_MOVIE_HEAD + (u64)index_n <= t->io.size ? bust_alloc(index_n) : NULL;
		if (index && t->io.read_at(t->io.user, BUST_MOVIE_HEAD, index, index_n) == index_n) {
			t->mov = bust_movie_stream_new(&h, index, t->io.size, false);
		}
		bust_free(index);
		t->packed = bust_alloc(h.longest);
		t->per = h.per;
		t->sectors = h.sectors;
		if (!t->mov || !t->packed) {
			return false;
		}
	} else if (t->io.size % BUST_STR_SECTOR == 0 && !memcmp(head, sync, sizeof sync)) {
		t->per = BUST_MOVIE_CHUNK;
		t->sectors = (u32)(t->io.size / BUST_STR_SECTOR);
	} else {
		return false;
	}
	t->chunks = (t->sectors + t->per - 1) / t->per;
	for (int i = 0; i < WINDOWS; i++) {
		t->w[i].sectors = bust_alloc((size_t)t->per * BUST_STR_SECTOR);
		t->w[i].chunk = -1;
		if (!t->w[i].sectors) {
			return false;
		}
	}
	return true;
}

bust_str *bust_str_open_stream(bust_io const *const io)
{
	if (!io || !io->read_at) {
		return NULL;
	}
	str_stream *const t = bust_calloc(1, sizeof *t);
	bust_str *const s = bust_calloc(1, sizeof *s);
	if (!t || !s) {
		if (io->close) {
			io->close(io->user);
		}
		bust_free(t);
		bust_free(s);
		return NULL;
	}
	t->io = *io;
	bool ok = stream_begin(t);
	if (ok) {
		pthread_mutex_init(&t->mu, NULL);
		pthread_cond_init(&t->wake, NULL);
		pthread_cond_init(&t->made_cv, NULL);
		ok = pthread_create(&t->thread, NULL, stream_work, t) == 0;
		if (!ok) {
			pthread_mutex_destroy(&t->mu);
			pthread_cond_destroy(&t->wake);
			pthread_cond_destroy(&t->made_cv);
		}
	}
	if (!ok) {
		stream_free(t);
		bust_free(s);
		return NULL;
	}
	s->st = t;
	s->sectors = t->sectors;
	s->seen = s->sectors;
	return s;
}

void bust_str_close(bust_str *const s)
{
	if (!s) {
		return;
	}
	if (s->st) {
		str_stream *const t = s->st;
		pthread_mutex_lock(&t->mu);
		t->stop = true;
		pthread_cond_signal(&t->wake);
		pthread_mutex_unlock(&t->mu);
		pthread_join(t->thread, NULL);
		pthread_mutex_destroy(&t->mu);
		pthread_cond_destroy(&t->wake);
		pthread_cond_destroy(&t->made_cv);
		stream_free(t);
	}
	bust_free(s->pcm);
	if (s->filling) {
		pthread_mutex_lock(&s->mu);
		s->stop = true;
		pthread_mutex_unlock(&s->mu);
		pthread_join(s->filler, NULL);
		pthread_mutex_destroy(&s->mu);
		pthread_cond_destroy(&s->filled);
	}
	bust_movie_fill_end(s->fill);
	bust_free(s->entry);
	bust_free(s->data);
	bust_free(s->frame);
	bust_free(s);
}

u32 bust_str_sector_count(bust_str const *const s) { return s ? s->sectors : 0; }
void bust_str_rewind(bust_str *const s)
{
	if (s && (!s->st || s->cursor < s->st->per)) {
		s->cursor = 0;
	}
}

static u8 const *sector_at(bust_str const *const s, u32 i) { return s->data + (size_t)i * BUST_STR_SECTOR; }

/* Sector i for the frames' reader, which asks for them in order: of a movie read as it plays, from the reader's window,
 * after a wait for the sector's chunk when the reader enters it. NULL where the movie could not be read. */
static u8 const *frame_sector(bust_str *const s, u32 const i)
{
	if (!s->st) {
		return sector_at(s, i);
	}
	if (i - s->win_first < s->win_n) {
		return s->win + (size_t)(i - s->win_first) * BUST_STR_SECTOR;
	}
	str_stream *const t = s->st;
	u32 const c = i / t->per;
	pthread_mutex_lock(&t->mu);
	t->video = c;
	pthread_cond_signal(&t->wake);
	str_window const *w = window_of(t, c);
	while (!w && !t->bad) {
		pthread_cond_wait(&t->made_cv, &t->mu);
		w = window_of(t, c);
	}
	pthread_mutex_unlock(&t->mu);
	if (!w) {
		return NULL;
	}
	/* the window is the reader's until it enters another chunk: the thread takes only chunks behind it */
	s->win = w->sectors;
	s->win_first = c * t->per;
	s->win_n = w->n;
	return s->win + (size_t)(i - s->win_first) * BUST_STR_SECTOR;
}

/* The sector carries video: the data bit of the submode, no audio bit, and a
 * chunk header. */
static bool is_video(u8 const *const sec)
{
	u8 const submode = sec[18];
	if ((submode & 0x04) || !(submode & 0x08)) {
		return false;
	}
	return rd16(sec + DATA_OFFSET) == 0x0160 && rd16(sec + DATA_OFFSET + 2) == 0x8001;
}

bool bust_str_next_frame(bust_str *const s, bust_str_frame *const f)
{
	if (!s || !f) {
		return false;
	}
	size_t have = 0;
	u32 want_frame = 0, chunks = 0, got = 0, first = 0;
	size_t demux = 0;
	int w = 0, h = 0;

	while (s->cursor < s->sectors) {
		u32 const index = s->cursor;
		u8 const *const sec = frame_sector(s, index);
		if (!sec) {
			return false;
		}
		s->cursor++;
		if (!is_video(sec)) {
			continue;
		}
		wait_sector(s, index);
		u8 const *const d = sec + DATA_OFFSET;
		u32 const chunk = rd16(d + 4), count = rd16(d + 6), number = rd32(d + 8);
		if (got == 0) {
			if (chunk != 0) {
				continue;        /* a frame starts at its first chunk */
			}
			want_frame = number;
			chunks = count;
			demux = rd32(d + 12);
			w = (int)rd16(d + 16);
			h = (int)rd16(d + 18);
			first = index;
			have = 0;
		} else if (number != want_frame) {
			/* A frame that lost chunks: drop it and start over here. */
			got = 0;
			s->cursor--;
			continue;
		}
		if (have + CHUNK_PAYLOAD > s->frame_cap) {
			size_t cap = s->frame_cap ? s->frame_cap * 2 : 65536;
			while (cap < have + CHUNK_PAYLOAD) {
				cap *= 2;
			}
			u8 *const n = bust_realloc(s->frame, cap);
			if (!n) {
				return false;
			}
			s->frame = n;
			s->frame_cap = cap;
		}
		memcpy(s->frame + have, d + CHUNK_HEADER, CHUNK_PAYLOAD);
		have += CHUNK_PAYLOAD;
		got++;
		if (got == chunks) {
			f->number = want_frame;
			f->width = w;
			f->height = h;
			f->first_sector = first;
			f->bits = s->frame;
			f->size = demux < have ? demux : have;
			return true;
		}
	}
	return false;
}

/* The sound's next sector with sound decoded into `pcm`: false when there is none yet, or no more. */
static bool sound_next(bust_str *const s)
{
	str_stream *const t = s->st;
	bool found = false;
	if (t) {
		pthread_mutex_lock(&t->mu);
	}
	while (!found && s->sound_at < s->sectors) {
		u8 const *sec = NULL;
		if (t) {
			u32 const c = s->sound_at / t->per;
			if (c != t->audio) {
				t->audio = c;
				pthread_cond_signal(&t->wake);
			}
			str_window const *const w = window_of(t, c);
			if (!w && c < t->video) {
				s->sound_at = t->video * t->per;   /* the frames have left that second: its sound is dropped */
				continue;
			}
			if (!w) {
				break;   /* not made yet */
			}
			sec = w->sectors + (size_t)(s->sound_at - c * t->per) * BUST_STR_SECTOR;
		} else {
			sec = sector_at(s, s->sound_at);
		}
		s->sound_at++;
		if (sec[18] & 0x04) {
			s->pcm_n = bust_xa_decode_sector(&s->xa, sec, s->pcm, SOUND_FRAMES);
			s->pcm_pos = 0;
			found = s->pcm_n > 0;
		}
	}
	if (!found && (s->sound_at >= s->sectors || (t && t->bad))) {
		s->sound_end = true;
	}
	if (t) {
		pthread_mutex_unlock(&t->mu);
	}
	return found;
}

u32 bust_str_read_audio(bust_str *const s, s16 *const out, u32 const frames, bool *const end)
{
	if (!s) {
		*end = true;
		return 0;
	}
	if (!s->pcm) {
		s->pcm = bust_alloc((size_t)SOUND_FRAMES * 2 * sizeof(s16));
		bust_xa_decoder_init(&s->xa);
		if (!s->pcm) {
			s->sound_end = true;
		}
	}
	u32 got = 0;
	while (got < frames && !s->sound_end) {
		if (s->pcm_pos == s->pcm_n && !sound_next(s)) {
			break;
		}
		u32 const n = s->pcm_n - s->pcm_pos < frames - got ? s->pcm_n - s->pcm_pos : frames - got;
		memcpy(out + (size_t)got * 2, s->pcm + (size_t)s->pcm_pos * 2, (size_t)n * 2 * sizeof(s16));
		s->pcm_pos += n;
		got += n;
	}
	*end = s->sound_end;
	return got;
}

u32 bust_str_audio_rate(bust_str *const s)
{
	if (!s) {
		return 0;
	}
	u32 const span = s->st ? s->st->per : BUST_STR_SECTORS_PER_SECOND;
	u32 const second = span < s->sectors ? span : s->sectors;
	for (u32 i = 0; i < second; i++) {
		u8 const *const sec = frame_sector(s, i);
		if (!sec) {
			return 0;
		}
		if (sec[18] & 0x04) {
			return (sec[19] & 0x04) ? 18900 : 37800;
		}
	}
	return 0;
}

s16 *bust_str_decode_audio(bust_str const *const s, u32 *const frames, u32 *const rate)
{
	if (!s || s->st) {
		return NULL;
	}
	/* One sector decodes to 18 sound groups of 28 stereo samples at most:
	 * 4032 frames in 4-bit stereo; size the buffer for every audio sector. */
	u32 audio_sectors = 0;
	for (u32 i = 0; i < s->sectors; i++) {
		u8 const *const sec = sector_at(s, i);
		if (sec[18] & 0x04) {
			audio_sectors++;
		}
	}
	if (audio_sectors == 0) {
		return NULL;
	}
	u32 const cap = audio_sectors * 4032;
	s16 *const pcm = bust_alloc((size_t)cap * 2 * sizeof(s16));
	if (!pcm) {
		return NULL;
	}
	bust_xa_decoder dec;
	bust_xa_decoder_init(&dec);
	u32 total = 0;
	u32 hz = 37800;
	for (u32 i = 0; i < s->sectors; i++) {
		u8 const *const sec = sector_at(s, i);
		if (!(sec[18] & 0x04)) {
			continue;
		}
		/* The coding byte: bit 2 is the rate (0 = 37.8 kHz, 1 = 18.9 kHz). */
		hz = (sec[19] & 0x04) ? 18900 : 37800;
		total += bust_xa_decode_sector(&dec, sec, pcm + (size_t)total * 2, cap - total);
	}
	*frames = total;
	*rate = hz;
	return pcm;
}
