/* fmv.h — plays a PlayStation STR movie.
 *
 * Decodes the movie frame by frame (format/str.h, format/mdec.h) and hands each
 * picture to a sink with its time: the sector the frame starts in over 150
 * sectors a second. The sink decides what to do with it: write it to a file,
 * show it in a window and wait for its time, or stop the movie.
 */
#ifndef BUST_APP_FMV_H
#define BUST_APP_FMV_H

#include "../util/bust_a_groove.h"

/* Called for every decoded frame: its pixels (0xAARRGGBB), its size, its time
 * in seconds and its index from 0. Returns false to stop the movie. */
typedef bool (*bust_fmv_sink)(void *user, u32 const *argb, int width, int height,
	double seconds, u32 index);

typedef struct {
	u32 frames;          /* frames decoded */
	u32 dropped;         /* frames passed over as too late (bust_fmv_late) */
	u32 errors;          /* frames whose bitstream did not decode cleanly */
	double duration;     /* the movie's length, seconds (from its sectors) */
	int width, height;
	u32 audio_frames;    /* stereo frames of audio in the track */
	u32 audio_rate;
} bust_fmv_stats;

/* Plays the movie at `path` (raw sectors) into `sink`. Returns false when the
 * file cannot be read. `stats` may be NULL. */
bool bust_fmv_play(char const *path, bust_fmv_sink sink, void *user, bust_fmv_stats *stats);

/* Whether the frame of time `seconds` is too late to show: it is then passed over, neither decoded nor given to the
 * sink (a frame stands alone, so the next one decodes without it). */
typedef bool (*bust_fmv_late)(void *user, double seconds);

/* The same over an opened movie (format/str.h), which stays open; rewound first. `late` (may be NULL) is asked before
 * each frame is decoded: a player that cannot decode every frame in its time keeps to the movie's clock by leaving
 * some out (`stats->dropped`). */
struct bust_str;
bool bust_fmv_play_str(struct bust_str *s, bust_fmv_sink sink, bust_fmv_late late, void *user, bust_fmv_stats *stats);

/* A sink of textures' planes: each frame as width * height * 4 bytes, R, G, B and 255, in a block of bust_alloc's that
 * the sink may keep (a texture takes it: gfx.h bust_gfx_upload_texture), setting *rgba to NULL. */
typedef bool (*bust_fmv_plane_sink)(void *user, u8 **rgba, int width, int height, double seconds, u32 index);
bool bust_fmv_play_planes(struct bust_str *s, bust_fmv_plane_sink sink, bust_fmv_late late, void *user, bust_fmv_stats *stats);

/* The movie's audio as stereo 16-bit frames (free with bust_free); NULL when it
 * has none. */
s16 *bust_fmv_audio(char const *path, u32 *frames, u32 *rate);

#endif
