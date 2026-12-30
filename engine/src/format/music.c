/* music.c — the music player. */
#include "music.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <pthread.h>

#include "../pack/cdsector.h"
#include "../pack/crc32.h"
#include "../pack/deflate.h"
#include "../pack/flac.h"
#include "../pack/inflate.h"
#include "../pack/pack.h"
#include "../pack/xacodec.h"
#include "../util/bust_a_groove.h"
#include "../util/pool.h"
#include "../util/slow_io.h"
#include "assets.h"

/* The ring holds the decoded frames a read has not taken yet: half a second of stereo 16-bit audio, two of the most a
 * sector or a step of a decoded song gives (MUSIC_CHUNK_FRAMES). It is filled a sector at a time, as far as a read needs
 * (music_fill): a ring of seconds filled whenever it ran empty decoded seventy sectors in one audio callback, which
 * held the audio lock for milliseconds every few seconds while the game's thread waited for it. */
#define MUSIC_RING_FRAMES (BUST_XA_RATE_37800 / 2)
#define MUSIC_CHUNK_FRAMES (BUST_XA_RATE_37800 / 4)   /* a quarter second */

/* The five .XA files, in the EXE's order. */
static char const *music_files[5] = {
	"XA/DANCEXA1.XA", "XA/DANCEXA2.XA", "XA/DANCEXA3.XA",
	"XA/DANCEXA4.XA", "XA/DANCEXA5.XA"
};

enum { MUSIC_FILE_SONG = -2 };   /* m->song for a song played from a file (bust_music_play_file) */

/* A song's sectors as they are read. MEM: all of them in memory, about 6.7 MB (a pack before the chunked entries: its
 * whole-song entry, or the song copied out of a whole file/XA/ entry). CHUNKS: a pack's xa/songNN.xac,
 * deflated in chunks of BUST_MUSIC_CHUNK sectors with an index, one chunk inflated at a time (about 150 KB). The sectors
 * are RAW (2352 bytes, all eighteen sound groups and a subheader) or the ISO's logical 2048. Read by the audio thread
 * once the song plays; made on any. FILE: the disc tree's .XA file, the song's own sectors read from it as they play, as the
 * console's drive passes them (file_work): the chunk the player is in and the next one, about 300 KB, where the whole
 * file read at the song's start kept 6.7 MB. */
enum { SRC_MEM, SRC_CHUNKS, SRC_FILE };
typedef struct {
	int kind;
	u32 sectors;
	bool raw;
	size_t ssize;
	u8 *mem;                    /* MEM */
	bust_pack const *pk;        /* CHUNKS */
	u64 base;                   /* CHUNKS: the entry's offset in the pack */
	u32 per_chunk, chunks;
	u32 *chunk_index;           /* CHUNKS: offset (from the entry's start), packed length, CRC-32 per chunk */
	u8 *packed;
	u8 *form;                   /* CHUNKS of packed sectors (XAC2 and later): one chunk's packed form, inflated */
	/* CHUNKS: a thread of the source's own (ahead_work) makes the sectors ahead of the player: the chunk it plays and the
	 * next one, each in a slot. In the audio callback a chunk's work holds the device and, where that thread comes before
	 * the game's (a handheld's kernel, which shares a processor by priority alone), the game: a coded sound's decoding
	 * (XAC3, XAC4) is about a millisecond a sector on a phone, every 53 ms of music (a frame in forty lost at 60 a second
	 * on one); a chunk's inflating and sums are 50 ms at once on a 333 MHz MIPS, every 3.4 s of music (three pictures
	 * lost). The callback's side (src_sector) takes finished sectors under the lock and waits only after a jump to a
	 * chunk not made yet. The thread's alone: the decoder, the form reader, a sector's sound, the running CRC, `packed`
	 * and `form`.
	 * With the sound coded apart (XAC3, XAC4): the song's starting model and its decoder. */
	bust_xac_model *model;
	bust_xac_decoder *dec;
	bust_cds_reader rd;
	u8 *sound;
	u32 run_crc;
	struct ahead_slot { s64 chunk; u32 n, made; bool bad; u8 *buf; u32 pos; } cur, nxt;   /* chunk -1: none; pos (FILE): the file's slot after its last sector */
	s64 want;                   /* the chunk the player is in: cur is made for it, nxt for the one after */
	pthread_t ahead;
	pthread_mutex_t mu;
	pthread_cond_t wake, made_cv;
	bool ahead_on, quit;
	/* FILE: the open file, its sectors, the song's channel, and where in the file each chunk of the song starts (the sector
	 * index of its first sound sector's slot; found as the chunks are read, since padding sectors inside a song shift
	 * what follows) */
	FILE *file;
	char path[1024];
	u32 file_sectors;
	int channel;
	u32 *chunk_slot;
	u32 slots_known;            /* chunk_slot[0 .. slots_known - 1] are set */
} song_src;

struct bust_music {
	char root[512];

	/* From a pack: the song is one FLAC, decoded whole when it starts. */
	bust_assets *assets;
	s16 *pcm;
	u32 pcm_frames;
	u32 pcm_pos;

	/* The song's own sectors, in order (its channel's sound sectors of its file), read as they play (song_src). */
	song_src *data;
	int data_song;   /* the song `data` is (kept through a stop, so the same song again is not opened again); -1 none */
	/* A song's source opened ahead by bust_music_prepare (another thread), adopted when that song starts; -1 none. */
	int pending_song;
	song_src *pending;

	/* The song being played. */
	int song;
	bool playing;
	int channel;
	u32 sector;        /* the next of the song's sectors to decode */
	double position;   /* seconds played */

	bust_xa_decoder dec;

	/* The platform's lock around main-thread access (NULL: nothing is shared). */
	bust_music_hook_fn hook;
	void *hook_user;

	/* The ring buffer of decoded stereo frames, and after it in the same block the frames of one decoding step
	 * (MUSIC_CHUNK_FRAMES: 38 KB, more than an audio thread's whole stack where that is a console's 32 KB). */
	s16 *ring;
	s16 *step;
	u32 ring_frames;   /* the frames in the ring */
	u32 ring_read;     /* the next frame to read */
	u32 ring_write;    /* the next frame to write */
	u32 read_frames;   /* the frames of the last read, and their length in seconds (bust_music_read) */
	double read_seconds;
	bool eof;

	/* The loop (bust_music_set_loop), in the song's frames: decoding reaches loop_end and goes on from loop_start, the
	 * loop_fade frames before the end crossfaded with those before the start (kept as they first pass). */
	bool loop_on;
	u64 loop_start, loop_end;
	u32 loop_fade;
	s16 *loop_head;         /* the loop_fade frames before loop_start */
	u32 loop_head_have;
	u64 dec_frame;          /* the song's frame the decoder writes next */
	bool loop_snap_on;      /* the decoder as it was before the sector holding loop_start */
	u32 loop_snap_sector;
	u64 loop_snap_frame;
	bust_xa_decoder loop_snap_dec;
	bool loop_rejoin;       /* jumped back: the frames up to loop_start are decoded and dropped */

};

/* Is this sector a sound sector?
 *
 * The file interleaves the eight songs, one per sector, and the music
 * stops between them: the rest of the file is padding. The ISO's logical
 * sector carries no subheader, so the padding is recognised by its
 * *sample data* being all zero - a padding sector's groups hold a
 * constant parameter and no samples at all.
 *
 * The obvious alternative - testing the groups' 2x2 parameter
 * duplication - is wrong, and expensively so. Real audio does not
 * always duplicate: on the disc's file 0, 16 audio sectors have a group
 * whose duplication disagrees, and they are *music*, not padding.
 * Skipping them loses up to 28 s of a song.
 *
 * The zero-data test is exact: it skips 243-472 sectors per file. NOTE: this
 * logical path is the FALLBACK - 16 of 18 groups per sector, so the music
 * plays 1.125x fast. The raw path (all 18 groups) is the right one; see
 * .claude/docs/formats/Audio.md. */
static bool sector_is_padding(u8 const *data)
{
	for (int g = 0; g < BUST_XA_GROUPS_PER_LOGICAL; g++) {
		u8 const *const p = data + g * BUST_XA_GROUP_SIZE + BUST_XA_GROUP_PARAM_SIZE;
		for (int i = 0; i < BUST_XA_GROUP_DATA_SIZE; i++) {
			if (p[i]) {
				return false;
			}
		}
	}
	return true;
}

/* The raw sector's padding test: the same, over all eighteen groups. */
static bool raw_sector_is_padding(u8 const *const sector)
{
	for (int g = 0; g < BUST_XA_GROUPS_PER_SECTOR; g++) {
		u8 const *const p = sector + BUST_XA_GROUP_OFFSET + g * BUST_XA_GROUP_SIZE
			+ BUST_XA_GROUP_PARAM_SIZE;
		for (int i = 0; i < BUST_XA_GROUP_DATA_SIZE; i++) {
			if (p[i]) {
				return false;
			}
		}
	}
	return true;
}

/* A raw sector opens with the 12-byte sync pattern. */
static u8 const raw_sync[12] = { 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0 };

/* Is the sector at index `idx` of the file the channel's, and sound (not padding)? The rotation counts
 * every sector, the padding included. */
static bool keep_sector(u8 const *sec, u32 idx, int const channel, bool const raw)
{
	if ((idx % BUST_XA_CHANNELS) != (u32)channel) {
		return false;
	}
	/* a raw sector says what it is: sound has its subheader's audio bit (submode bit 2), which is what the console's
	 * drive plays. After a song's last sound sector its channel's slots hold sectors without it, some with data: not sound */
	return raw ? (sec[BUST_XA_RAW_SUBMODE] & BUST_XA_SUBMODE_AUDIO) && !raw_sector_is_padding(sec) : !sector_is_padding(sec);
}

_Static_assert((int)BUST_CDS_SOUND == (int)BUST_XAC_SECTOR, "a sector's sound apart is the coder's sector");

static void src_free(song_src *src)
{
	if (!src) {
		return;
	}
	if (src->ahead_on) {   /* before anything its thread reads is released */
		pthread_mutex_lock(&src->mu);
		src->quit = true;
		pthread_cond_signal(&src->wake);
		pthread_mutex_unlock(&src->mu);
		pthread_join(src->ahead, NULL);
		pthread_mutex_destroy(&src->mu);
		pthread_cond_destroy(&src->wake);
		pthread_cond_destroy(&src->made_cv);
	}
	if (src->file) {
		fclose(src->file);
	}
	bust_free(src->mem);
	bust_free(src->chunk_index);
	bust_free(src->packed);
	bust_free(src->chunk_slot);
	bust_free(src->form);
	bust_free(src->model);
	bust_free(src->dec);
	bust_free(src->sound);
	bust_free(src->cur.buf);
	bust_free(src->nxt.buf);
	bust_free(src);
}

static song_src *src_new(int const kind, bool const raw)
{
	song_src *src = bust_calloc(1, sizeof *src);
	if (!src) {
		return NULL;
	}
	src->kind = kind;
	src->raw = raw;
	src->ssize = raw ? BUST_XA_SECTOR_SIZE : BUST_XA_LOGICAL_SIZE;
	return src;
}

/* The sectors of chunk `c` of a coded song. */
static u32 chunk_sectors(song_src const *src, s64 c) { return (u32)c + 1 == src->chunks ? src->sectors - (u32)c * src->per_chunk : src->per_chunk; }

/* The thread that makes a chunked song's sectors ahead (song_src.ahead). It works on one chunk at a time, `at`: the
 * player's while that is unfinished, then the next one's. A chunk whose sound is coded apart is made a sector at a time
 * (a sector's decoding is the long part, and the player takes each as it is made); any other whole (its inflating is).
 * The lock is held but for the reads and the decoding; what those wrote is dropped when the player jumped meanwhile (the
 * slot was given another chunk). */
static void *ahead_work(void *const arg)
{
	song_src *src = (song_src *)arg;
	s64 at = -1;   /* the chunk the decoder and the reader are in */
	pthread_mutex_lock(&src->mu);
	while (!src->quit) {
		struct ahead_slot *sl = NULL;
		bool start = false;
		if (src->want >= 0 && src->cur.chunk != src->want) {
			src->cur.chunk = src->want; start = true; sl = &src->cur;
		} else if (src->want >= 0 && !src->cur.bad && src->cur.made < src->cur.n) {
			sl = &src->cur;
		} else if (src->want >= 0 && src->want + 1 < (s64)src->chunks && src->nxt.chunk != src->want + 1) {
			src->nxt.chunk = src->want + 1; start = true; sl = &src->nxt;
		} else if (src->nxt.chunk == src->want + 1 && !src->nxt.bad && src->nxt.made < src->nxt.n) {
			sl = &src->nxt;
		}
		if (!sl) {
			pthread_cond_wait(&src->wake, &src->mu); continue;
		}
		if (start) {
			sl->made = 0; sl->bad = false; sl->n = chunk_sectors(src, sl->chunk);
		}
		s64 const c = sl->chunk;
		u32 const index = sl->made, n = sl->n;
		u8 *out = sl->buf + (size_t)index * src->ssize;
		u32 done = 1;
		bool ok = true;
		pthread_mutex_unlock(&src->mu);
		if (start || at != c) {
			u32 const off = src->chunk_index[3 * c], len = src->chunk_index[3 * c + 1];
			size_t got = 0, used = 0;
			at = -1;
			size_t const whole = (size_t)n * src->ssize;
			ok = index == 0 && bust_pack_read_at(src->pk, src->base + off, src->packed, len) == len;
			if (ok && src->dec) {   /* the chunk's form without its sound, then the sound's stream */
				ok = bust_inflate(src->packed, len, src->form, BUST_CDS_MAX(src->per_chunk), &got, &used)
					&& bust_cds_read_begin(&src->rd, src->form, got, true) && src->rd.sectors == n;
				if (ok) {
					bust_xac_decode_begin(src->dec, src->packed + used, len - used, src->model);
					src->run_crc = 0;
					at = c;
				}
			} else if (ok && src->form) {   /* the sectors' packed form: unpacked with their EDC, which the chunk's CRC covers */
				ok = bust_inflate(src->packed, len, src->form, BUST_CDS_MAX(src->per_chunk), &got, NULL) && bust_cds_sectors(src->form, got) == n
					&& bust_cds_unpack_into(src->form, got, true, out, whole);
			} else if (ok) {   /* the sectors themselves, deflated */
				ok = bust_inflate(src->packed, len, out, whole, &got, NULL) && got == whole;
			}
			if (ok && !src->dec) {
				ok = bust_crc32(0, out, whole) == src->chunk_index[3 * c + 2];
				done = n;
			}
		}
		if (ok && src->dec) {
			int const snd = bust_cds_read_sound(&src->rd);
			ok = (!snd || bust_xac_decode_sector(src->dec, snd == 2, src->sound)) && bust_cds_read_sector(&src->rd, snd ? src->sound : NULL, out);
			if (ok) {
				src->run_crc = bust_crc32(src->run_crc, out, src->ssize);
			}
			if (ok && index + 1 == n && src->run_crc != src->chunk_index[3 * c + 2]) {
				ok = false;
			}
		}
		pthread_mutex_lock(&src->mu);
		/* the slot that still holds this chunk at this sector (the two change places when the player moves on) */
		sl = src->cur.chunk == c ? &src->cur : src->nxt.chunk == c ? &src->nxt : NULL;
		if (!sl || sl->made != index || sl->buf + (size_t)index * src->ssize != out) {
			at = -1; continue;
		}
		if (ok) {
			sl->made += done;
		} else {
			sl->bad = true; at = -1;
		}
		pthread_cond_broadcast(&src->made_cv);
	}
	pthread_mutex_unlock(&src->mu);
	return NULL;
}

/* A song's sector, from its thread's slots. */
static u8 const *ahead_sector(song_src *src, u32 k)
{
	s64 const c = k / src->per_chunk;
	u32 const i = k % src->per_chunk;
	u8 const *out = NULL;
	pthread_mutex_lock(&src->mu);
	if (src->cur.chunk != c && src->nxt.chunk == c) {   /* the player moves into the chunk made ahead */
		struct ahead_slot const t = src->cur;
		src->cur = src->nxt;
		src->nxt = t;
		src->nxt.chunk = -1;
	}
	if (src->want != c || src->cur.chunk != c) {   /* a chunk given up as bad is asked for again: its thread sleeps */
		src->want = c;
		pthread_cond_signal(&src->wake);
	}
	while (!(src->cur.chunk == c && (src->cur.bad || src->cur.made > i)) && k < src->sectors) {   /* FILE: the song's end found */
		pthread_cond_wait(&src->made_cv, &src->mu);
	}
	if (src->cur.chunk == c && src->cur.made > i) {
		out = src->cur.buf + (size_t)i * src->ssize;
	} else if (src->cur.chunk == c && src->cur.bad) {
		src->cur.chunk = -1;   /* asked again, it is tried again */
	}
	pthread_mutex_unlock(&src->mu);
	return out;
}

/* The next sound sector of the song at or after file sector `*pos` (one of its channel's slots), into `out`; `*pos` is then
 * the slot after it. False at the file's end. One sector is read at a time: the song's own bytes, an eighth of the file. */
static bool file_next(song_src *const src, u32 *const pos, u8 *const out)
{
	while (*pos < src->file_sectors) {
		u32 const at = *pos;
		*pos += BUST_XA_CHANNELS;
		if (fseek(src->file, (long)((size_t)at * src->ssize), SEEK_SET) != 0 || fread(out, src->ssize, 1, src->file) != 1) {
			return false;
		}
		bust_slow_io(src->path, (u64)at * src->ssize, src->ssize);   /* BUST_SLOW_IO: the simulated slow drive */
		if (keep_sector(out, at, src->channel, src->raw)) {
			return true;
		}
	}
	return false;
}

/* The thread that reads a tree's song ahead of the player (SRC_FILE; ahead_work's slots and rules): the chunk the player
 * is in, then the next. A chunk's place in the file is known once the chunk before it has been read; a jump past what
 * is known reads its way there. The song's end, when the file's is reached, cuts `sectors` to what was found. */
static void *file_work(void *const arg)
{
	song_src *src = (song_src *)arg;
	u8 *const skip = bust_alloc(src->ssize);
	pthread_mutex_lock(&src->mu);
	while (!src->quit && skip) {
		struct ahead_slot *sl = NULL;
		bool start = false;
		if (src->want >= 0 && src->cur.chunk != src->want) {
			src->cur.chunk = src->want; start = true; sl = &src->cur;
		} else if (src->want >= 0 && !src->cur.bad && src->cur.made < src->cur.n) {
			sl = &src->cur;
		} else if (src->want >= 0 && src->want + 1 < (s64)src->chunks && src->nxt.chunk != src->want + 1) {
			src->nxt.chunk = src->want + 1; start = true; sl = &src->nxt;
		} else if (src->nxt.chunk == src->want + 1 && !src->nxt.bad && src->nxt.made < src->nxt.n) {
			sl = &src->nxt;
		}
		if (!sl) {
			pthread_cond_wait(&src->wake, &src->mu); continue;
		}
		if (start) {
			sl->made = 0; sl->bad = false; sl->n = chunk_sectors(src, sl->chunk);
		}
		s64 const c = sl->chunk;
		u32 const index = sl->made;
		u8 *const out = sl->buf + (size_t)index * src->ssize;
		u32 known = src->slots_known, pos = sl->pos;
		pthread_mutex_unlock(&src->mu);
		bool end = false;
		u32 total = 0;   /* at the file's end: the song's sectors */
		/* the chunks before this one, not read yet (a jump forward): passed over, their places noted */
		while (!end && known <= (u32)c) {
			u32 at = src->chunk_slot[known - 1], i = 0;
			for (; i < src->per_chunk && !end; i++) {
				end = !file_next(src, &at, skip);
			}
			if (end) {
				total = (known - 1) * src->per_chunk + i - 1;
			} else {
				src->chunk_slot[known++] = at;
			}
		}
		if (!end) {
			if (index == 0) {
				pos = src->chunk_slot[c];
			}
			end = !file_next(src, &pos, out);
			total = (u32)c * src->per_chunk + index;
		}
		pthread_mutex_lock(&src->mu);
		src->slots_known = known;
		if (end) {
			/* the file's end: the song is the sectors found before it */
			if (total < src->sectors) {
				src->sectors = total;
				src->chunks = (total + src->per_chunk - 1) / src->per_chunk;
			}
			if (src->cur.chunk == c) {
				src->cur.n = src->cur.made;
			}
			if (src->nxt.chunk == c) {
				src->nxt.n = src->nxt.made;
			}
			pthread_cond_broadcast(&src->made_cv);
			continue;
		}
		sl = src->cur.chunk == c ? &src->cur : src->nxt.chunk == c ? &src->nxt : NULL;
		if (!sl || sl->made != index || sl->buf + (size_t)index * src->ssize != out) {
			continue;   /* the player jumped meanwhile: what was read is dropped */
		}
		sl->made++;
		sl->pos = pos;
		if (sl->made == src->per_chunk && (u32)c + 1 == src->slots_known) {
			src->chunk_slot[src->slots_known++] = pos;   /* where the next chunk starts */
		}
		pthread_cond_broadcast(&src->made_cv);
	}
	pthread_mutex_unlock(&src->mu);
	bust_free(skip);
	return NULL;
}

/* A tree's song read as it plays: the file opened and measured, the thread started, nothing read but its first bytes. */
static song_src *src_file(char const *const path, int const channel)
{
	FILE *const f = fopen(path, "rb");
	if (!f) {
		return NULL;
	}
	u8 head[12] = { 0 };
	long size = -1;
	if (fseek(f, 0, SEEK_END) == 0) {
		size = ftell(f);
	}
	bool ok = size > 0 && fseek(f, 0, SEEK_SET) == 0;
	bool const raw = ok && size >= BUST_XA_SECTOR_SIZE && size % BUST_XA_SECTOR_SIZE == 0
		&& fread(head, 1, sizeof head, f) == sizeof head && memcmp(head, raw_sync, sizeof raw_sync) == 0;
	song_src *const src = ok ? src_new(SRC_FILE, raw) : NULL;
	if (!src) {
		fclose(f); return NULL;
	}
	src->file = f;
	snprintf(src->path, sizeof src->path, "%s", path);
	src->channel = channel;
	src->file_sectors = (u32)((size_t)size / src->ssize);
	src->per_chunk = BUST_MUSIC_CHUNK;
	src->sectors = src->file_sectors > (u32)channel ? (src->file_sectors - (u32)channel + BUST_XA_CHANNELS - 1) / BUST_XA_CHANNELS : 0;   /* at most: every slot */
	src->chunks = (src->sectors + src->per_chunk - 1) / src->per_chunk;
	src->chunk_slot = bust_alloc(((size_t)src->chunks + 2) * sizeof(u32));
	src->cur.buf = bust_alloc((size_t)src->per_chunk * src->ssize);
	src->nxt.buf = bust_alloc((size_t)src->per_chunk * src->ssize);
	src->cur.chunk = src->nxt.chunk = src->want = -1;
	ok = src->sectors && src->chunk_slot && src->cur.buf && src->nxt.buf;
	if (ok) {
		src->chunk_slot[0] = (u32)channel;
		src->slots_known = 1;
		pthread_mutex_init(&src->mu, NULL);
		pthread_cond_init(&src->wake, NULL);
		pthread_cond_init(&src->made_cv, NULL);
		src->ahead_on = pthread_create(&src->ahead, NULL, file_work, src) == 0;
		if (!src->ahead_on) {
			pthread_mutex_destroy(&src->mu);
			pthread_cond_destroy(&src->wake);
			pthread_cond_destroy(&src->made_cv);
			ok = false;
		}
	}
	if (!ok) {
		src_free(src); return NULL;
	}
	return src;
}

/* The song's sector k (0 .. sectors - 1), or NULL when it cannot be read. */
static u8 const *src_sector(song_src *src, u32 k)
{
	if (!src || k >= src->sectors) {
		return NULL;
	}
	switch (src->kind) {
	case SRC_MEM:
		return src->mem + (size_t)k * src->ssize;
	default:
		return ahead_sector(src, k);
	}
}

/* A pack's chunked song (BUST_MUSIC_PACK_CHUNKS): its header and index read, nothing else. */
static song_src *src_chunks(bust_pack const *pk, int const song)
{
	char name[64];
	snprintf(name, sizeof name, BUST_MUSIC_PACK_CHUNKS, song);
	u64 off = 0, size = 0;
	if (!bust_pack_stored_range(pk, name, &off, &size) || size < 24) {
		return NULL;
	}
	u8 h[24];
	if (bust_pack_read_at(pk, off, h, sizeof h) != sizeof h || (memcmp(h, "XAC1", 4) && memcmp(h, "XAC2", 4) && memcmp(h, "XAC3", 4) && memcmp(h, "XAC4", 4))) {
		return NULL;
	}
	bool const packed_sectors = h[3] != '1', coded = h[3] >= '3';
	int const version = h[3] - '0';   /* of the sound coder's model */
	u32 const ssize = rd32(h + 4), sectors = rd32(h + 8), per = rd32(h + 12), chunks = rd32(h + 16), maxlen = rd32(h + 20);
	if ((ssize != BUST_XA_SECTOR_SIZE && ssize != BUST_XA_LOGICAL_SIZE) || !sectors || !per || chunks != (sectors + per - 1) / per
		|| 24 + (u64)chunks * 12 > size || (packed_sectors && ssize != BUST_XA_SECTOR_SIZE)) {
		return NULL;
	}
	song_src *src = src_new(SRC_CHUNKS, ssize == BUST_XA_SECTOR_SIZE);
	if (!src) {
		return NULL;
	}
	/* the song's chunks are read by the audio thread as it plays: the system fetches the entry now, in the background, so
	 * no chunk waits for a slow drive (an SD card's first read of 150 KB) in the middle of the song */
	bust_pack_read_ahead(pk, off, size);
	src->pk = pk;
	src->base = off;
	src->sectors = sectors;
	src->per_chunk = per;
	src->chunks = chunks;
	src->chunk_index = bust_alloc((size_t)chunks * 12);
	src->packed = bust_alloc(maxlen ? maxlen : 1);
	u8 *const ix = bust_alloc((size_t)chunks * 12);
	if (packed_sectors) {
		src->form = bust_alloc(BUST_CDS_MAX(per));
	}
	bool ok = src->chunk_index && src->packed && ix && (!packed_sectors || src->form) && bust_pack_read_at(pk, off + 24, ix, (size_t)chunks * 12) == (size_t)chunks * 12;
	if (ok && coded) {   /* the starting model, deflated, after the index */
		u64 const at = off + 24 + (u64)chunks * 12;
		size_t const mlen = bust_xac_model_bytes(version);
		u8 l[4], *mz = NULL, *mb = bust_alloc(BUST_XAC_MODEL_BYTES);
		size_t got = 0;
		u32 ml = 0;
		src->model = bust_alloc(sizeof *src->model);
		src->dec = bust_alloc(sizeof *src->dec);
		src->sound = bust_alloc(BUST_XAC_SECTOR);
		ok = mb && src->model && src->dec && src->sound && 28 + (u64)chunks * 12 <= size && bust_pack_read_at(pk, at, l, 4) == 4;
		if (ok) {
			ml = rd32(l);
		}
		ok = ok && ml && 28 + (u64)chunks * 12 + ml <= size;
		if (ok) {
			mz = bust_alloc(ml);
			ok = mz != NULL && bust_pack_read_at(pk, at + 4, mz, ml) == ml
				&& bust_inflate(mz, ml, mb, mlen, &got, NULL) && got == mlen && bust_xac_model_read(src->model, mb, version);
		}
		bust_free(mz);
		bust_free(mb);
	}
	for (u32 c = 0; c < chunks; c++) {
		if (!ok) {
			break;
		}
		for (int k = 0; k < 3; k++) {
			src->chunk_index[3 * c + k] = rd32(ix + 12 * c + 4 * k);
		}
		ok = src->chunk_index[3 * c + 1] <= maxlen && (u64)src->chunk_index[3 * c] + src->chunk_index[3 * c + 1] <= size;
	}
	bust_free(ix);
	src->cur.buf = bust_alloc((size_t)per * ssize);
	src->nxt.buf = bust_alloc((size_t)per * ssize);
	src->cur.chunk = src->nxt.chunk = -1;
	src->want = 0;   /* the song's first chunks are made from now, before it plays */
	ok = ok && src->cur.buf && src->nxt.buf;
	if (ok) {   /* the thread, once everything it reads is in place */
		pthread_mutex_init(&src->mu, NULL);
		pthread_cond_init(&src->wake, NULL);
		pthread_cond_init(&src->made_cv, NULL);
		src->ahead_on = pthread_create(&src->ahead, NULL, ahead_work, src) == 0;
		if (!src->ahead_on) {
			pthread_mutex_destroy(&src->mu);
			pthread_cond_destroy(&src->wake);
			pthread_cond_destroy(&src->made_cv);
			ok = false;
		}
	}
	if (!ok) {
		src_free(src); return NULL;
	}
	return src;
}

/* bust_music_song_entry's work, shared out to the machine's processors (util/pool.h): a stretch of the sound to train
 * the coder's model on, then a chunk to pack. Each job has its own buffers; the model is read alone once made. */
typedef struct {
	u8 const *d;
	u32 n, per;
	size_t ssize;
	bool raw, coded, fail;
	u8 *sound, *stereo;          /* the whole song's sound apart, for the training */
	u32 sound_sectors;
	bust_xac_stats *stats;
	bust_xac_model const *model;
	u8 **pk;
	size_t *pl;
} entry_job;

static void entry_train(void *const ctx, int const p)
{
	entry_job *j = (entry_job *)ctx;
	u32 first, n;
	bust_xac_train_span(j->sound_sectors, (u32)p, &first, &n);
	if (!bust_xac_train_part(j->sound + (size_t)first * BUST_XAC_SECTOR, n, j->stereo + first, BUST_XAC_VERSION, &j->stats[p])) {
		j->fail = true;
	}
}

static void entry_chunk(void *const ctx, int k)
{
	entry_job *j = (entry_job *)ctx;
	u32 const cn = (u32)k + 1 == (j->n + j->per - 1) / j->per ? j->n - (u32)k * j->per : j->per;
	u8 const *sec = j->d + (size_t)k * j->per * j->ssize;
	if (!j->raw) {
		j->pk[k] = bust_deflate(sec, (size_t)cn * j->ssize, &j->pl[k]); return;
	}
	if (!j->coded) {   /* the chunk's sectors without their derivable bytes, deflated */
		size_t fn = 0;
		u8 *form = bust_cds_pack(sec, cn, &fn);
		if (form) {
			j->pk[k] = bust_deflate(form, fn, &j->pl[k]);
		}
		bust_free(form);
		return;
	}
	/* the chunk's sectors without their derivable bytes or their sound, deflated; then the sound's stream */
	u8 *sound = bust_alloc((size_t)cn * BUST_CDS_SOUND + 1), *stereo = bust_alloc((size_t)cn + 1);
	size_t fn = 0, zl = 0, xl = 0;
	u32 ns = 0;
	u8 *form = sound && stereo ? bust_cds_pack_sound(sec, cn, &fn, sound, stereo, &ns) : NULL;
	u8 *z = form ? bust_deflate(form, fn, &zl) : NULL;
	u8 *x = z ? bust_xac_encode(sound, ns, stereo, j->model, &xl) : NULL;
	if (x) {
		j->pk[k] = bust_alloc(zl + xl + 1);
		if (j->pk[k]) {
			memcpy(j->pk[k], z, zl);
			memcpy(j->pk[k] + zl, x, xl);
			j->pl[k] = zl + xl;
		}
	}
	bust_free(form);
	bust_free(z);
	bust_free(x);
	bust_free(sound);
	bust_free(stereo);
}

u8 *bust_music_song_entry(u8 const *d, u32 n, bool const raw, bool coded, size_t *size)
{
	coded = coded && raw;
	if (!d || !n || !size) {
		return NULL;
	}
	size_t const ssize = raw ? BUST_XA_SECTOR_SIZE : BUST_XA_LOGICAL_SIZE;
	u32 const per = BUST_MUSIC_CHUNK, chunks = (n + per - 1) / per;
	u8 **const pk = bust_calloc(chunks, sizeof *pk);
	size_t *const pl = bust_calloc(chunks, sizeof *pl);
	bust_pool *pool = bust_pool_create(0);
	bool ok = pk && pl && pool;
	/* RAW sectors: the sound coded apart (pack/xacodec.h), from a model trained on stretches of the whole song's */
	u8 *sound = coded ? bust_alloc((size_t)n * BUST_CDS_SOUND + 1) : NULL, *stereo = coded ? bust_alloc((size_t)n + 1) : NULL;
	bust_xac_model *model = coded ? bust_alloc(sizeof *model) : NULL;
	u8 *mz = NULL;
	size_t mzl = 0;
	entry_job job = { d, n, per, ssize, raw, coded, false, sound, stereo, 0, NULL, model, pk, pl };
	if (coded) {
		size_t fn = 0;
		u8 *form = sound && stereo && model ? bust_cds_pack_sound(d, n, &fn, sound, stereo, &job.sound_sectors) : NULL;
		u32 const parts = bust_xac_train_parts(job.sound_sectors);
		job.stats = bust_alloc((size_t)(parts ? parts : 1) * sizeof *job.stats);
		u8 mb[BUST_XAC_MODEL_BYTES];
		ok = ok && form && job.stats;
		if (ok) {
			bust_pool_run(pool, entry_train, &job, (int)parts);
			ok = !job.fail;
		}
		if (ok) {
			bust_xac_train_finish(job.stats, parts, model);
			bust_xac_model_write(model, mb);
			mz = bust_deflate(mb, sizeof mb, &mzl);
		}
		ok = ok && mz && bust_xac_model_read(model, mb, BUST_XAC_VERSION);   /* as the player will hold it */
		bust_free(form);
		bust_free(job.stats);
	}
	size_t total = 24 + (size_t)chunks * 12 + (coded ? 4 + mzl : 0), maxlen = 0;
	if (ok) {
		bust_pool_run(pool, entry_chunk, &job, (int)chunks);
	}
	for (u32 k = 0; k < chunks; k++) {
		if (!ok) {
			break;
		}
		ok = pk[k] != NULL;
		total += pl[k];
		if (pl[k] > maxlen) {
			maxlen = pl[k];
		}
	}
	if (pool) {
		bust_pool_destroy(pool);
	}
	u8 *const e = ok ? bust_alloc(total) : NULL;
	if (e) {
		memcpy(e, coded ? "XAC4" : raw ? "XAC2" : "XAC1", 4);
		wr32(e + 4, (u32)ssize); wr32(e + 8, n); wr32(e + 12, per); wr32(e + 16, chunks); wr32(e + 20, (u32)maxlen);
		size_t off = 24 + (size_t)chunks * 12;
		if (coded) {
			wr32(e + off, (u32)mzl);
			memcpy(e + off + 4, mz, mzl);
			off += 4 + mzl;
		}
		for (u32 k = 0; k < chunks; k++) {
			u32 const cn = k + 1 == chunks ? n - k * per : per;
			wr32(e + 24 + 12 * k, (u32)off);
			wr32(e + 24 + 12 * k + 4, (u32)pl[k]);
			wr32(e + 24 + 12 * k + 8, bust_crc32(0, d + (size_t)k * per * ssize, (size_t)cn * ssize));
			memcpy(e + off, pk[k], pl[k]);
			off += pl[k];
		}
		*size = total;
	}
	for (u32 k = 0; pk && k < chunks; k++) {
		bust_free(pk[k]);
	}
	bust_free(pk);
	bust_free(pl);
	bust_free(sound);
	bust_free(stereo);
	bust_free(model);
	bust_free(mz);
	return e;
}

/* A song read as it plays: the tree's file, else the pack's chunked entry. NULL when the song has neither. Its opening
 * is a few small reads, and its thread makes the first sectors from then on. */
static song_src *music_read_streamed(bust_music const *const m, int const song)
{
	bust_xa_song const *const xs = bust_xa_song_of(song);
	if (!xs) {
		return NULL;
	}
	if (m->root[0]) {
		char path[1024];
		snprintf(path, sizeof(path), "%s/%s", m->root, music_files[xs->file]);
		song_src *const src = src_file(path, xs->channel);
		if (src) {
			return src;
		}
	}
	return m->assets && bust_assets_pack(m->assets) ? src_chunks(bust_assets_pack(m->assets), song) : NULL;
}

/* The song's sectors: from the unpacked tree, the channel's own (one in eight) read from the file as they play; from a pack, its chunked entry, else its whole-song entry, else the whole file/XA/ entry's
 * song copied out. */
static song_src *music_read_song(bust_music *m, int const song)
{
	bust_xa_song const *const xs = bust_xa_song_of(song);
	if (!xs) {
		return NULL;
	}
	char const *name = music_files[xs->file];
	song_src *src = music_read_streamed(m, song);
	if (src) {
		return src;
	}
	if (m->assets && bust_assets_pack(m->assets)) {
		/* a pack from before the chunks: the song's own entry, whole, RAW or logical */
		for (int k = 0; k < 2; k++) {
			char ename[64];
			snprintf(ename, sizeof ename, BUST_MUSIC_PACK_ENTRY, song, k ? "iso" : "raw");
			size_t got = 0;
			u8 *d = bust_pack_get(bust_assets_pack(m->assets), ename, &got);
			size_t const ssize = k ? BUST_XA_LOGICAL_SIZE : BUST_XA_SECTOR_SIZE;
			if (d && got && got % ssize == 0) {
				src = src_new(SRC_MEM, !k);
				if (src) {
					src->mem = d; src->sectors = (u32)(got / ssize); return src;
				}
			}
			bust_free(d);
		}
	}
	if (m->assets) {
		size_t got = 0;
		u8 *file = bust_assets_read(m->assets, name, &got);
		if (file && got) {
			bool const raw = got >= BUST_XA_SECTOR_SIZE && got % BUST_XA_SECTOR_SIZE == 0 && memcmp(file, raw_sync, sizeof raw_sync) == 0;
			song_src *const src = src_new(SRC_MEM, raw);
			size_t const ssize = raw ? BUST_XA_SECTOR_SIZE : BUST_XA_LOGICAL_SIZE;
			u32 total = (u32)(got / ssize), n = 0;
			if (src) {
				src->mem = bust_alloc(((size_t)total / BUST_XA_CHANNELS + 1) * ssize);
			}
			for (u32 idx = (u32)xs->channel; src && src->mem && idx < total; idx += BUST_XA_CHANNELS) {
				if (keep_sector(file + (size_t)idx * ssize, idx, xs->channel, raw)) {
					memcpy(src->mem + (size_t)n++ * ssize, file + (size_t)idx * ssize, ssize);
				}
			}
			bust_free(file);
			if (src && src->mem && n) {
				src->sectors = n; return src;
			}
			src_free(src);
		} else {
			bust_free(file);
		}
	}
	bust_log("music: no %s", name);
	return NULL;
}

bust_music *bust_music_create(char const *const disc_root)
{
	if (!disc_root) {
		return NULL;
	}
	bust_music *const m = bust_calloc(1, sizeof(*m));
	if (!m) {
		return NULL;
	}
	snprintf(m->root, sizeof(m->root), "%s", disc_root);
	size_t n = strlen(m->root);
	while (n > 1 && m->root[n - 1] == '/') {
		m->root[--n] = 0;
	}
	m->ring = bust_alloc(((size_t)MUSIC_RING_FRAMES + MUSIC_CHUNK_FRAMES) * 2 * sizeof(s16));
	if (!m->ring) {
		bust_free(m); return NULL;
	}
	m->step = m->ring + (size_t)MUSIC_RING_FRAMES * 2;
	bust_xa_decoder_init(&m->dec);
	m->song = -1;
	m->pending_song = -1;
	m->data_song = -1;
	return m;
}

bust_music *bust_music_create_assets(bust_assets *assets)
{
	bust_music *const m = bust_music_create("");
	if (m) {
		m->assets = assets;
	}
	return m;
}

bust_music *bust_music_create_assets_disc(bust_assets *assets, char const *const disc_root)
{
	bust_music *const m = bust_music_create(disc_root ? disc_root : "");
	if (m) {
		m->assets = assets;
	}
	return m;
}

/* The audio thread and the main thread share the player: the platform's hook
 * takes its audio-device lock around every main-thread access (the callback
 * already runs under it). With no hook - a headless run - nothing is shared. */
static void music_lock(bust_music const *const m)
{
	if (m->hook) {
		m->hook(m->hook_user, (bust_music *)m, BUST_MUSIC_LOCK);
	}
}

static void music_unlock(bust_music const *const m)
{
	if (m->hook) {
		m->hook(m->hook_user, (bust_music *)m, BUST_MUSIC_UNLOCK);
	}
}

void bust_music_set_hook(bust_music *const m, bust_music_hook_fn const fn, void *const user)
{
	if (!m) {
		return;
	}
	m->hook = fn;
	m->hook_user = user;
}

void bust_music_destroy(bust_music *const m)
{
	if (!m) {
		return;
	}
	/* The platform lets go of it first: its callback must not read what is freed. */
	if (m->hook) {
		m->hook(m->hook_user, m, BUST_MUSIC_DETACH);
	}
	bust_free(m->pcm);
	src_free(m->data);
	src_free(m->pending);
	bust_free(m->ring);
	bust_free(m->loop_head);
	bust_free(m);
}

/* Empties the ring (the lock is held, or nothing is shared). */
/* A song's start or stop: the ring emptied, the decoder's place at the song's first frame, no loop. */
static void music_reset_ring(bust_music *const m)
{
	m->ring_frames = 0;
	m->ring_read = 0;
	m->ring_write = 0;
	m->dec_frame = 0;
	m->loop_on = false;
	m->loop_snap_on = false;
	m->loop_rejoin = false;
	m->loop_head_have = 0;
}

bool bust_music_song_sectors(bust_music *const m, int const song, u8 **data, u32 *const sectors, bool *const raw)
{
	if (!m || song < 0 || song >= BUST_XA_SONGS || !data || !sectors || !raw) {
		return false;
	}
	song_src *const src = music_read_song(m, song);
	if (!src) {
		return false;
	}
	/* a tree's song knows its end only when its file's is reached (SRC_FILE): `sectors` is at most this until then */
	u8 *const d = bust_alloc((size_t)src->sectors * src->ssize);
	bool ok = d != NULL;
	u32 k = 0;
	for (; ok && k < src->sectors; k++) {
		u8 const *const sec = src_sector(src, k);
		if (sec) {
			memcpy(d + (size_t)k * src->ssize, sec, src->ssize);
		} else if (k >= src->sectors) {
			break;   /* the end, found by this read */
		} else {
			ok = false;
		}
	}
	ok = ok && k > 0;
	*sectors = k;
	*raw = src->raw;
	src_free(src);
	if (!ok) {
		bust_free(d); return false;
	}
	*data = d;
	return true;
}

static bool music_prepare(bust_music *const m, int const song, bool const streamed_only)
{
	if (!m || song < 0 || song >= BUST_XA_SONGS || !(m->root[0] || m->assets)) {
		return false;
	}
	if ((m->data && m->data_song == song) || (m->pending && m->pending_song == song)) {
		return true;
	}
	song_src *const src = streamed_only ? music_read_streamed(m, song) : music_read_song(m, song);
	if (!src) {
		return false;
	}
	src_free(m->pending);
	m->pending = src;
	m->pending_song = song;
	return true;
}

bool bust_music_prepare(bust_music *const m, int const song) { return music_prepare(m, song, false); }

bool bust_music_prepare_streamed(bust_music *const m, int const song) { return music_prepare(m, song, true); }

bool bust_music_play(bust_music *m, int const song)
{
	if (!m || song < 0 || song >= BUST_XA_SONGS) {
		return false;
	}
	bust_xa_song const *const s = bust_xa_song_of(song);
	if (!s) {
		return false;
	}

	/* The heavy work first, off the lock: the song's sectors (read ahead by bust_music_prepare, or now), or its FLAC. */
	s16 *new_pcm = NULL;
	u32 new_frames = 0;
	song_src *new_data = NULL;
	bool const keep = m->data && m->data_song == song;
	if (!keep && m->pending && m->pending_song == song) {
		new_data = m->pending;
		m->pending = NULL; m->pending_song = -1;
	}
	/* the raw XA (a tree's, or a pack's) first, the pack's FLAC songs (older packs) after */
	if (!keep && !new_data && (m->root[0] || m->assets)) {
		new_data = music_read_song(m, song);
	}
	bool const from_disc = keep || new_data;
	if (from_disc) {
		/* streamed from the sectors below */
	} else if (m->assets && bust_assets_pack(m->assets)) {
		char name[64];
		snprintf(name, sizeof(name), "audio/music/song%02d.flac", song);
		size_t n = 0;
		u8 *fd = bust_pack_get(bust_assets_pack(m->assets), name, &n);
		bust_flac_audio fa;
		if (!fd || !bust_flac_decode(fd, n, &fa)) {
			bust_free(fd); bust_log("music: no %s in the pack", name); bust_music_stop(m); return false;
		}
		bust_free(fd);
		if (fa.channels != 2) {
			bust_free(fa.pcm); bust_music_stop(m); return false;
		}
		new_pcm = fa.pcm;
		new_frames = fa.frames;
	} else {
		bust_music_stop(m);
		return false;
	}

	/* The swap, under the lock; the old buffers are freed after it. */
	song_src *old_data = NULL;
	music_lock(m);
	s16 *const old_pcm = m->pcm;
	m->pcm = new_pcm;
	m->pcm_frames = new_frames;
	m->pcm_pos = 0;
	if (!keep) {
		old_data = m->data;
		m->data = new_data;
		m->data_song = new_data ? song : -1;
	}
	m->song = song;
	m->channel = s->channel;
	m->sector = 0;
	m->position = 0.0;
	m->playing = true;
	m->eof = false;
	music_reset_ring(m);
	bust_xa_decoder_init(&m->dec);
	music_unlock(m);

	bust_free(old_pcm);
	src_free(old_data);
	return true;
}

/* A RIFF WAVE file of 16-bit PCM, mono or stereo: its frames as stereo, the rate. */
static bool wav_decode(u8 const *const d, size_t const n, s16 **const out, u32 *frames, u32 *rate)
{
	if (n < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) {
		return false;
	}
	int channels = 0, bits = 0;
	u8 const *data = NULL;
	u32 data_size = 0;
	for (size_t off = 12; off + 8 <= n;) {
		u32 const len = rd32(d + off + 4);
		if (!memcmp(d + off, "fmt ", 4) && len >= 16 && off + 8 + 16 <= n) {
			if (rd16(d + off + 8) != 1) {
				return false;   /* PCM only */
			}
			channels = rd16(d + off + 10);
			*rate = rd32(d + off + 12);
			bits = rd16(d + off + 22);
		} else if (!memcmp(d + off, "data", 4)) {
			data = d + off + 8;
			data_size = len <= n - off - 8 ? len : (u32)(n - off - 8);
		}
		off += 8 + len + (len & 1);
	}
	if (!data || bits != 16 || (channels != 1 && channels != 2) || !*rate) {
		return false;
	}
	*frames = data_size / (u32)(2 * channels);
	*out = bust_alloc((size_t)*frames * 4);
	if (!*out) {
		return false;
	}
	for (u32 i = 0; i < *frames; i++) {
		s16 const l = (s16)rd16(data + (size_t)i * 2 * (size_t)channels), r = channels == 2 ? (s16)rd16(data + (size_t)i * 4 + 2) : l;
		(*out)[2 * i] = l;
		(*out)[2 * i + 1] = r;
	}
	return true;
}

/* Stereo PCM at `rate` to the player's 37800 (linear interpolation). */
static s16 *resample(s16 const *const in, u32 frames, u32 rate, u32 *const out_frames)
{
	if (rate == BUST_XA_RATE_37800) {
		s16 *const o = bust_alloc((size_t)frames * 4);
		if (o) {
			memcpy(o, in, (size_t)frames * 4);
		}
		*out_frames = frames;
		return o;
	}
	u32 n = (u32)((u64)frames * BUST_XA_RATE_37800 / rate);
	s16 *const o = bust_alloc((size_t)(n ? n : 1) * 4);
	if (!o) {
		return NULL;
	}
	for (u32 i = 0; i < n; i++) {
		double const t = (double)i * rate / BUST_XA_RATE_37800;
		u32 const a = (u32)t;
		double f = t - a;
		u32 const b = a + 1 < frames ? a + 1 : a;
		for (int c = 0; c < 2; c++) {
			o[2 * i + c] = (s16)lround(in[2 * a + c] * (1 - f) + in[2 * b + c] * f);
		}
	}
	*out_frames = n;
	return o;
}

/* A 16-bit FLAC (mono or stereo) or PCM WAVE file's bytes as interleaved stereo samples; false when it is neither. */
static bool decode_audio(blob const *f, s16 **const pcm_out, u32 *const frames_out, u32 *const rate_out)
{
	s16 *pcm = NULL;
	u32 frames = 0, rate = 0;
	bust_flac_audio fa;
	if (f->size >= 4 && !memcmp(f->data, "fLaC", 4) && bust_flac_decode(f->data, f->size, &fa) && (fa.channels == 1 || fa.channels == 2)) {
		pcm = bust_alloc((size_t)fa.frames * 4);
		for (u32 i = 0; pcm && i < fa.frames; i++) {
			pcm[2 * i] = fa.pcm[(size_t)i * fa.channels];
			pcm[2 * i + 1] = fa.pcm[(size_t)i * fa.channels + (fa.channels - 1)];
		}
		frames = fa.frames;
		rate = fa.rate;
		bust_free(fa.pcm);
	} else if (!wav_decode(f->data, f->size, &pcm, &frames, &rate)) {
		pcm = NULL;
	}
	if (!pcm) {
		return false;
	}
	*pcm_out = pcm; *frames_out = frames; *rate_out = rate;
	return true;
}

bool bust_audio_file_decode(char const *const path, s16 **const pcm_out, u32 *const frames_out, u32 *const rate_out)
{
	blob f;
	if (!path || !blob_read_file(&f, path)) {
		return false;
	}
	bool const ok = decode_audio(&f, pcm_out, frames_out, rate_out);
	blob_free(&f);
	return ok;
}

bool bust_music_play_file(bust_music *const m, char const *const path)
{
	if (!m || !path) {
		return false;
	}
	blob f;
	if (!blob_read_file(&f, path)) {
		bust_log("music: cannot read %s", path); return false;
	}
	s16 *pcm = NULL;
	u32 frames = 0, rate = 0;
	bool const ok = decode_audio(&f, &pcm, &frames, &rate);
	blob_free(&f);
	if (!ok) {
		bust_log("music: %s is neither a 16-bit FLAC nor a 16-bit PCM WAVE", path); return false;
	}
	return bust_music_play_pcm(m, pcm, frames, rate);
}

bool bust_music_play_pcm(bust_music *const m, s16 *pcm, u32 frames, u32 rate)
{
	if (!m || !pcm) {
		bust_free(pcm); return false;
	}
	u32 n = 0;
	s16 *new_pcm = resample(pcm, frames, rate, &n);
	bust_free(pcm);
	if (!new_pcm) {
		return false;
	}
	music_lock(m);
	s16 *const old_pcm = m->pcm;
	song_src *const old_data = m->data;
	m->pcm = new_pcm;
	m->pcm_frames = n;
	m->pcm_pos = 0;
	m->data = NULL;
	m->data_song = -1;
	m->song = MUSIC_FILE_SONG;
	m->channel = 0;
	m->sector = 0;
	m->position = 0.0;
	m->playing = true;
	m->eof = false;
	music_reset_ring(m);
	music_unlock(m);
	bust_free(old_pcm);
	src_free(old_data);
	return true;
}

void bust_music_stop(bust_music *const m)
{
	if (!m) {
		return;
	}
	music_lock(m);
	m->playing = false;
	m->song = -1;
	m->position = 0.0;   /* a stopped song has no position: the next round's clock would sync to the last one's */
	music_reset_ring(m);
	music_unlock(m);
}

void bust_music_unload(bust_music *const m)
{
	if (!m) {
		return;
	}
	bust_music_stop(m);
	music_lock(m);
	song_src *const data = m->data;
	song_src *const pending = m->pending;
	s16 *const pcm = m->pcm;
	m->data = m->pending = NULL;
	m->data_song = m->pending_song = -1;
	m->pcm = NULL;
	m->pcm_frames = 0;
	m->pcm_pos = 0;
	music_unlock(m);
	src_free(data);
	src_free(pending);
	bust_free(pcm);
}

/* Decodes more of the song into the ring buffer.
 *
 * The file's sectors carry the eight interleave channels in rotation: the
 * sector at index k holds the channel k mod 8. The rotation does not shift
 * at a gap — the gap is a sector of the rotation like any other, and the
 * channel after it continues the count. (Verified against every audio
 * sector of all five files.)
 *
 * The sectors that are not the song's are skipped, and the ones that carry
 * it are decoded in order. On the raw path the ADPCM history carries across
 * sectors; only the logical-sector fallback (the ISO's sector is missing two
 * of the eighteen sound groups) restarts it at each sector. */
/* The song's frame `m->dec_frame` into the ring, by the loop's rules: a frame before the loop's start after a jump back is
 * dropped (the decoder running up to it), the frames before the start are kept for the crossfade, and those before the end
 * are mixed with them. True when the frame was the loop's last: the decoder goes back. */
static inline bool ring_put(bust_music *const m, s16 l, s16 r, bool const rejoin)
{
	u64 const f = m->dec_frame++;
	if (m->loop_on) {
		if (rejoin && f < m->loop_start) {
			return false;
		}
		if (!rejoin && m->loop_head && f + m->loop_fade >= m->loop_start && f < m->loop_start) {
			u32 const k = (u32)(f + m->loop_fade - m->loop_start);
			m->loop_head[k * 2] = l; m->loop_head[k * 2 + 1] = r;
			if (k + 1 > m->loop_head_have) {
				m->loop_head_have = k + 1;
			}
		}
		if (f >= m->loop_end) {
			return true;
		}
		if (m->loop_head && m->loop_head_have == m->loop_fade && f + m->loop_fade >= m->loop_end) {
			u32 const k = (u32)(f + m->loop_fade - m->loop_end);
			s32 const t = (s32)(((u64)(k + 1) << 12) / (m->loop_fade + 1));   /* the head's share, 0 .. 0x1000 */
			l = (s16)((l * (0x1000 - t) + m->loop_head[k * 2] * t) >> 12);
			r = (s16)((r * (0x1000 - t) + m->loop_head[k * 2 + 1] * t) >> 12);
		}
	}
	u32 const w = m->ring_write;   /* kept inside the ring: no division a frame */
	m->ring[w * 2] = l;
	m->ring[w * 2 + 1] = r;
	m->ring_write = w + 1 == MUSIC_RING_FRAMES ? 0 : w + 1;
	m->ring_frames++;
	return m->loop_on && f + 1 == m->loop_end;
}

/* The ring filled until it holds `want` frames, as far as it has room for a sector's. */
static void music_fill(bust_music *const m, u32 const want)
{
	if (!m->playing || m->eof) {
		return;
	}
	s16 *const chunk = m->step;
	if (m->pcm) {
		while (m->ring_frames < want && m->ring_frames + MUSIC_CHUNK_FRAMES <= MUSIC_RING_FRAMES) {
			u32 got = m->pcm_frames - m->pcm_pos;
			if (got == 0) {
				m->eof = true; break;
			}
			if (got > MUSIC_CHUNK_FRAMES) {
				got = MUSIC_CHUNK_FRAMES;
			}
			u32 i = 0;
			bool back = false;
			for (; i < got && !back; i++) {
				back = ring_put(m, m->pcm[(size_t)(m->pcm_pos + i) * 2], m->pcm[(size_t)(m->pcm_pos + i) * 2 + 1], false);
			}
			m->pcm_pos += i;
			if (back) {
				m->pcm_pos = (u32)m->loop_start; m->dec_frame = m->loop_start;
			}
		}
		return;
	}
	bool const raw = m->data && m->data->raw;
	bool rejoin = m->loop_rejoin;

	while (m->ring_frames < want && m->ring_frames + MUSIC_CHUNK_FRAMES <= MUSIC_RING_FRAMES) {
		/* the decoder before the sector that holds the loop's start: where a jump back takes it up again */
		if (m->loop_on && !m->loop_snap_on && m->dec_frame + MUSIC_CHUNK_FRAMES > m->loop_start) {
			m->loop_snap_on = true; m->loop_snap_sector = m->sector; m->loop_snap_frame = m->dec_frame; m->loop_snap_dec = m->dec;
		}
		/* the next of the song's sectors (music_read_song kept only its channel's sound sectors) */
		u8 const *const sec = src_sector(m->data, m->sector++);
		if (!sec) {
			m->eof = true; break;
		}

		u32 const got = raw
			? bust_xa_decode_sector(&m->dec, sec, chunk, MUSIC_CHUNK_FRAMES)
			: bust_xa_decode_logical(&m->dec, m->channel, sec, chunk,
				MUSIC_CHUNK_FRAMES);
		if (!got) {
			m->eof = true; break;
		}
		bool back = false;
		for (u32 i = 0; i < got && !back; i++) {
			back = ring_put(m, chunk[i * 2], chunk[i * 2 + 1], rejoin);
		}
		if (m->dec_frame >= m->loop_start) {
			rejoin = false;
		}
		if (back && m->loop_snap_on) {
			m->sector = m->loop_snap_sector; m->dec_frame = m->loop_snap_frame; m->dec = m->loop_snap_dec;
			rejoin = true;
		}
		m->loop_rejoin = rejoin;
	}
}

void bust_music_set_loop(bust_music *const m, double const start, double const end, double const fade)
{
	if (!m) {
		return;
	}
	music_lock(m);
	bust_free(m->loop_head);
	m->loop_head = NULL;
	m->loop_head_have = 0;
	m->loop_snap_on = false;
	m->loop_on = end > start && start >= 0.0;
	if (m->loop_on) {
		m->loop_start = (u64)(start * BUST_XA_RATE_37800 + 0.5);
		m->loop_end = (u64)(end * BUST_XA_RATE_37800 + 0.5);
		u64 f = fade > 0.0 ? (u64)(fade * BUST_XA_RATE_37800) : 0;
		if (f > m->loop_start) {
			f = m->loop_start;
		}
		if (m->dec_frame + f > m->loop_start) {
			f = 0;   /* the frames before the start have passed: a plain jump */
		}
		m->loop_fade = (u32)f;
		m->loop_head = f ? bust_alloc((size_t)f * 4) : NULL;
		if (!m->loop_head) {
			m->loop_fade = 0;
		}
		if (!m->pcm && m->dec_frame + MUSIC_CHUNK_FRAMES > m->loop_start) {
			/* the decoder is past the start already: a jump back decodes from the song's first sector */
			m->loop_snap_on = true; m->loop_snap_sector = 0; m->loop_snap_frame = 0;
			bust_xa_decoder_init(&m->loop_snap_dec);
		}
	}
	music_unlock(m);
}

u32 bust_music_read(bust_music *const m, s16 *const out, u32 const frames)
{
	if (!m || !out) {
		return 0;
	}
	u32 written = 0;
	while (written < frames) {
		if (m->ring_frames == 0) {
			/* the ring is empty: what this read still needs. The write position goes on where it left off (a true ring) */
			music_fill(m, frames - written);
			if (m->ring_frames == 0) {
				break;   /* the song ended */
			}
		}
		u32 const avail = m->ring_frames;
		u32 take = frames - written;
		if (take > avail) {
			take = avail;
		}
		/* up to the ring's end, then from its start */
		u32 const first = take < MUSIC_RING_FRAMES - m->ring_read ? take : MUSIC_RING_FRAMES - m->ring_read;
		memcpy(&out[(size_t)written * 2], &m->ring[(size_t)m->ring_read * 2], (size_t)first * 2 * sizeof(s16));
		memcpy(&out[(size_t)(written + first) * 2], m->ring, (size_t)(take - first) * 2 * sizeof(s16));
		m->ring_read = m->ring_read + take >= MUSIC_RING_FRAMES ? m->ring_read + take - MUSIC_RING_FRAMES : m->ring_read + take;
		m->ring_frames -= take;
		written += take;
		/* a read's share of a second, kept for the next read of as many frames (the mixer's are all of one size): a
		 * double's division is the processor's own work where it has only single floats */
		if (take != m->read_frames) {
			m->read_frames = take;
			m->read_seconds = (double)take / (double)BUST_XA_RATE_37800;
		}
		m->position += m->read_seconds;
	}
	return written;
}

u32 bust_music_rate(bust_music const *const m)
{
	(void)m;
	return BUST_XA_RATE_37800;
}

double bust_music_position(bust_music const *const m)
{
	if (!m) {
		return 0.0;
	}
	music_lock(m);
	double const pos = m->position;
	music_unlock(m);
	return pos;
}

/* The song taken up again a little before `seconds`, when that is further than reading there is worth: a decoded song's
 * frame, or the sector a few before its own, whose frames bring the ADPCM history back (a wrong history fades within a
 * sector). The song's sectors are read by chunks with no order of their own. Not in a loop, whose frames count on. */
static void music_jump(bust_music *const m, double const seconds)
{
	enum { WARM = 4, FAR = 24 };   /* sectors: decoded for their history; the shortest way worth a jump (1.3 s) */
	if (!m->playing || m->loop_on) {
		return;
	}
	u64 const frame = (u64)(seconds * BUST_XA_RATE_37800);
	u32 const per = m->pcm ? 1 : (m->data && m->data->raw ? BUST_XA_GROUPS_PER_SECTOR : BUST_XA_GROUPS_PER_LOGICAL) * 28 * 4;
	u64 const at = frame / per > WARM ? frame / per - WARM : 0;
	if (seconds - m->position < (double)(FAR * 2016) / BUST_XA_RATE_37800 || at >= (m->pcm ? m->pcm_frames : m->data ? m->data->sectors : 0)) {
		return;
	}
	music_reset_ring(m);
	if (m->pcm) {
		m->pcm_pos = (u32)at;
	} else {
		m->sector = (u32)at;
		bust_xa_decoder_init(&m->dec);
	}
	m->dec_frame = at * per;
	m->position = (double)(at * per) / BUST_XA_RATE_37800;
	m->eof = false;
}

void bust_music_skip_to(bust_music *const m, double const seconds)
{
	if (!m) {
		return;
	}
	static s16 scratch[4096 * 2];
	music_lock(m);
	music_jump(m, seconds);
	while (m->position < seconds) {
		u32 want = (u32)((seconds - m->position) * BUST_XA_RATE_37800) + 1;
		if (want > 4096) {
			want = 4096;
		}
		if (!bust_music_read(m, scratch, want)) {
			break;   /* the song ended */
		}
	}
	music_unlock(m);
}

double bust_music_duration(bust_music const *const m)
{
	if (!m) {
		return 0.0;
	}
	music_lock(m);
	int const song = m->song;
	music_unlock(m);
	if (song == MUSIC_FILE_SONG) {
		return (double)m->pcm_frames / BUST_XA_RATE_37800;
	}
	if (song < 0 || song >= BUST_XA_SONGS) {
		return 0.0;
	}
	return bust_xa_song_of(song) ? (double)bust_xa_song_of(song)->duration : 0.0;
}

bool bust_music_finished(bust_music const *const m)
{
	if (!m) {
		return true;
	}
	music_lock(m);
	double const dur = bust_xa_song_of(m->song) ? (double)bust_xa_song_of(m->song)->duration
		: m->song == MUSIC_FILE_SONG ? (double)m->pcm_frames / BUST_XA_RATE_37800 : 0.0;
	bool const done = m->eof || (!m->loop_on && m->position >= dur);
	music_unlock(m);
	return done;
}

bool bust_music_is_raw(bust_music const *const m)
{
	if (!m) {
		return false;
	}
	music_lock(m);
	bool const raw = m->song >= 0 && (m->pcm || (m->data && m->data->raw));
	music_unlock(m);
	return raw;
}
