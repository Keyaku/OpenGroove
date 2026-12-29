/* fmv.c — see fmv.h. */
#include "fmv.h"
#include "../util/sect.h"

#include "../format/mdec.h"
#include "../format/str.h"

bool bust_fmv_play(char const *const path, bust_fmv_sink const sink, void *const user, bust_fmv_stats *stats)
{
	bust_str *s = bust_str_open(path);
	if (!s) {
		return false;
	}
	bool const ok = bust_fmv_play_str(s, sink, NULL, user, stats);
	bust_str_close(s);
	return ok;
}

/* The movie's frames into one of the two sinks: `sink`'s pictures in a buffer kept from frame to frame, `planes`' each
 * in a block of its own when the sink kept the last. */
static bool play(bust_str *s, bust_fmv_sink const sink, bust_fmv_plane_sink const planes, bust_fmv_late const late, void *const user,
	bust_fmv_stats *stats)
{
	if (!s) {
		return false;
	}
	bust_str_rewind(s);
	bust_fmv_stats local = { 0 };
	if (!stats) {
		stats = &local;
	}
	*stats = (bust_fmv_stats){ 0 };
	stats->duration = (double)bust_str_sector_count(s) / BUST_STR_SECTORS_PER_SECOND;

	bust_str_frame f;
	void *pixels = NULL;
	size_t cap = 0;
	while (bust_str_next_frame(s, &f)) {
		double const t = (double)f.first_sector / BUST_STR_SECTORS_PER_SECOND;
		if (late && late(user, t)) {
			stats->dropped++;
			continue;
		}
		size_t const need = (size_t)f.width * (size_t)f.height;
		if (need > cap || !pixels) {
			bust_free(pixels);
			pixels = bust_alloc(need * 4);
			cap = need;
			if (!pixels) {
				break;
			}
		}
		stats->width = f.width;
		stats->height = f.height;
		bust_mdec_status st = BUST_MDEC_OK;
		if (planes) {
			BUST_SECT("movie decode", st = bust_mdec_decode_rgba(f.bits, f.size, f.width, f.height, pixels));
		} else {
			BUST_SECT("movie decode", st = bust_mdec_decode(f.bits, f.size, f.width, f.height, pixels));
		}
		if (st != BUST_MDEC_OK) {
			stats->errors++;
		}
		u32 const index = stats->frames++;
		if (planes) {
			u8 *plane = pixels;
			bool const on = planes(user, &plane, f.width, f.height, t, index);
			pixels = plane;   /* NULL when the sink kept it */
			if (!on) {
				break;
			}
		} else if (sink && !sink(user, pixels, f.width, f.height, t, index)) {
			break;
		}
	}
	bust_free(pixels);
	u32 frames = 0, rate = 0;
	s16 *pcm = bust_str_decode_audio(s, &frames, &rate);
	if (pcm) {
		stats->audio_frames = frames; stats->audio_rate = rate; bust_free(pcm);
	}
	return true;
}

bool bust_fmv_play_str(bust_str *const s, bust_fmv_sink const sink, bust_fmv_late const late, void *const user, bust_fmv_stats *const stats)
{
	return play(s, sink, NULL, late, user, stats);
}

bool bust_fmv_play_planes(bust_str *const s, bust_fmv_plane_sink const sink, bust_fmv_late const late, void *const user, bust_fmv_stats *const stats)
{
	return play(s, NULL, sink, late, user, stats);
}

s16 *bust_fmv_audio(char const *const path, u32 *const frames, u32 *const rate)
{
	bust_str *const s = bust_str_open(path);
	if (!s) {
		return NULL;
	}
	s16 *const pcm = bust_str_decode_audio(s, frames, rate);
	bust_str_close(s);
	return pcm;
}
