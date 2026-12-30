/* music.h — the music player.
 *
 * The disc's music is CD-XA ADPCM spread over five .XA files and eight
 * interleave channels: 40 songs in all. A song is a stream of the file's
 * logical sectors that carry one interleave channel.
 *
 * The player streams: it decodes a few seconds of a song at a time, keeps
 * the decoded PCM in a ring buffer, and the platform's audio callback pulls
 * from it. That keeps the memory bounded and the start-up instant, which is
 * what a streaming player does.
 *
 * See .claude/docs/formats/Audio.md in the parent repo for the disc's layout.
 */
#ifndef BUST_FORMAT_MUSIC_H
#define BUST_FORMAT_MUSIC_H

#include "formats.h"
#include "xa.h"

typedef struct bust_music bust_music;

/* Creates a player. `disc_root` is the directory holding the XA/ tree. */
bust_music *bust_music_create(char const *disc_root);
/* Creates a player over a pack's songs (audio/music/songNN.flac). */
struct bust_assets;
bust_music *bust_music_create_assets(struct bust_assets *assets);
/* The same, trying the disc tree's raw XA files first (`disc_root` may be empty). */
bust_music *bust_music_create_assets_disc(struct bust_assets *assets, char const *disc_root);
void bust_music_destroy(bust_music *m);

/* The platform's lock. The audio callback pulls from the player on its own
 * thread (already under the device lock), so every other access takes the
 * lock through this hook: `op` is a BUST_MUSIC_* value. DETACH comes from
 * destroy, before the player is freed: the platform drops its pointer.
 * With no hook (a headless run) nothing is shared and nothing locks. */
enum { BUST_MUSIC_LOCK = 0, BUST_MUSIC_UNLOCK, BUST_MUSIC_DETACH };
typedef void (*bust_music_hook_fn)(void *user, bust_music *m, int op);
void bust_music_set_hook(bust_music *m, bust_music_hook_fn fn, void *user);

/* Selects a song by its index in the table (0..39) and starts it. Returns
 * false if the song is not there. */
bool bust_music_play(bust_music *m, int song);
/* The song's sectors, in order (its channel's sound sectors of its file, about 1/8 of it): what the player keeps of a song,
 * and what a pack stores as BUST_MUSIC_PACK_ENTRY (bustpack). `*raw`: 2352-byte RAW sectors, else 2048-byte logical ones.
 * The buffer is the caller's (bust_free). */
bool bust_music_song_sectors(bust_music *m, int song, u8 **data, u32 *sectors, bool *raw);
/* A pack's entry for a song's sectors: "xa/songNN.raw" (RAW) or "xa/songNN.iso" (logical); a pack without them has the
 * whole files as file/XA/DANCEXAn.XA (an older pack). */
#define BUST_MUSIC_PACK_ENTRY "xa/song%02d.%s"
/* The pack's chunked song, stored: "XAC2", the sector size, the sectors, the sectors a chunk
 * (BUST_MUSIC_CHUNK), the chunks, the largest chunk's packed length (u32 LE each), then per chunk its offset from the
 * entry's start, packed length and CRC-32 of its sectors, then the chunks, each deflated apart: the player inflates one
 * chunk at a time instead of holding the song (6.7 MB). A chunk is its RAW sectors' packed form (pack/cdsector.h: no
 * sync, the EDC worked out again); "XAC1", an older pack's, has the sectors themselves.
 * "XAC4" and "XAC3": after the index comes the song's starting model for the sound's coder (pack/xacodec.h; a u32
 * length, then the model deflated), and a chunk is its packed form with the sound apart, deflated, then the sound's
 * stream. The digit is the coder's model version: 4 is what is written, 3 an older pack's. A thread of the player's
 * makes such a song's sectors ahead of the audio callback. */
#define BUST_MUSIC_PACK_CHUNKS "xa/song%02d.xac"
enum { BUST_MUSIC_CHUNK = 64 };
/* A song's sectors (as bust_music_song_sectors gives them) as that entry: for RAW sectors "XAC4", or with `coded`
 * false "XAC2" (no coder's work: a pack made quickly, about a quarter larger); "XAC1" for logical ones. A bust_alloc buffer, its length in *size; NULL without memory. */
u8 *bust_music_song_entry(u8 const *sectors, u32 n, bool raw, bool coded, size_t *size);
/* Reads the song's sectors ahead (the heavy part of bust_music_play), for the next bust_music_play of that song.
 * May run on another thread while the music plays, but not alongside another call on this player but bust_music_read and
 * bust_music_position (the round loader joins it before the song starts). */
bool bust_music_prepare(bust_music *m, int song);
/* bust_music_prepare for a song that is read as it plays (a tree's file, a pack's chunked entry), whose opening is a few
 * small reads: false, with nothing read, for a song held whole. For the song a screen will ask for later while another
 * plays (a round's finale): opened ahead, its first sectors are made before its start; opened at its start, the audio
 * callback waits for them with the mixer held, and the game with it on a processor its thread shares with the song's. */
bool bust_music_prepare_streamed(bust_music *m, int song);

/* Plays a song from a file (a custom stage's): a 16-bit FLAC or a 16-bit PCM WAVE, mono or stereo, at any rate (resampled to
 * the player's 37800). False when the file is unreadable. */
bool bust_music_play_file(bust_music *m, char const *path);
/* Plays interleaved stereo 16-bit `pcm` of `frames` at `rate` (resampled to the player's), taking it (bust_free'd here). */
bool bust_music_play_pcm(bust_music *m, s16 *pcm, u32 frames, u32 rate);

/* Stops the music. */
void bust_music_stop(bust_music *m);

/* Stops the music and lets go of the song's data and of the song prepared after it: the next play reads its own. */
void bust_music_unload(bust_music *m);

/* Fills `out` with up to `frames` stereo frames of PCM. Returns the number
 * of frames written. The player's ring buffer is refilled as needed. The
 * audio thread's call: the caller holds the platform's lock. */
u32 bust_music_read(bust_music *m, s16 *out, u32 frames);

/* The song's sample rate (37800). */
u32 bust_music_rate(bust_music const *m);

/* How far the song has played, in seconds. */
double bust_music_position(bust_music const *m);

/* The song forward, unheard, to `seconds` (never back): the debug speed's song meeting the battle's clock again, a network
 * round going on after a drop. A long way is a jump in the song's sectors, so the time it takes does not grow with the way. */
void bust_music_skip_to(bust_music *m, double seconds);

/* Loops the song being played (the port's Tutorial): once it has played to `end` seconds it goes on from `start`, the
 * `fade` seconds before the end crossfaded with those before the start (none when they have already played); the
 * position keeps counting, so a clock that follows it runs on. end <= start: no loop. A song's start or stop ends it. */
void bust_music_set_loop(bust_music *m, double start, double end, double fade);
/* The song's length in seconds, from the table. */
double bust_music_duration(bust_music const *m);

/* True when the song's file holds RAW 2352-byte sectors (all eighteen sound
 * groups). The logical 2048-byte sectors keep sixteen, so a song decoded from
 * them plays 18/16 too fast. */
bool bust_music_is_raw(bust_music const *m);

/* True when the song has reached its end. */
bool bust_music_finished(bust_music const *m);

/* A 16-bit FLAC or PCM WAVE file (mono or stereo) as stereo frames at its own rate; the buffer is the caller's (bust_free). */
bool bust_audio_file_decode(char const *path, s16 **pcm, u32 *frames, u32 *rate);

#endif
