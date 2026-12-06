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
};

struct bust_str {
	u8 *data;
	size_t size;
	u32 sectors;
	u32 cursor;
	u8 *frame;           /* the assembly buffer */
	size_t frame_cap;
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

void bust_str_close(bust_str *const s)
{
	if (!s) {
		return;
	}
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
	if (s) {
		s->cursor = 0;
	}
}

static u8 const *sector_at(bust_str const *const s, u32 i) { return s->data + (size_t)i * BUST_STR_SECTOR; }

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
		u8 const *const sec = sector_at(s, index);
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

s16 *bust_str_decode_audio(bust_str const *const s, u32 *const frames, u32 *const rate)
{
	if (!s) {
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
