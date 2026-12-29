/* mixer.c — see mixer.h. */
#include "mixer.h"

#include <stdlib.h>
#include <string.h>

#include "../format/music.h"

void bust_mixer_init(bust_mixer *const m, u32 const device_rate)
{
	memset(m, 0, sizeof(*m));
	m->rate = device_rate ? device_rate : 44100;
	m->music_volume = 128;
	m->music_speed = BUST_MIXER_SPEED_ONE;
	m->music_gain = m->sfx_gain = 100;
	for (int i = 0; i < BUST_MIXER_VOICES; i++) {
		m->voices[i].slot = -1;
	}
}

void bust_mixer_free(bust_mixer *const m)
{
	for (int i = 0; i < BUST_MIXER_VOICES; i++) {
		free(m->voices[i].pcm);
		free(m->voices[i].vag);
		m->voices[i].pcm = NULL;
		m->voices[i].vag = NULL;
		m->voices[i].active = false;
	}
}

/* The voice a clip on `slot` starts on: the one already on the slot (>= 0), else a free one, else a stolen one. */
static bust_voice *voice_for(bust_mixer *const m, int const slot)
{
	if (slot >= 0) {
		for (int i = 0; i < BUST_MIXER_VOICES; i++) {
			if (m->voices[i].active && m->voices[i].slot == slot) {
				return &m->voices[i];
			}
		}
	}
	for (int i = 0; i < BUST_MIXER_VOICES; i++) {
		if (!m->voices[i].active) {
			return &m->voices[i];
		}
	}
	/* none free: the oldest one-shot without a slot of its own, else the oldest one-shot, else the oldest (a round-robin
	 * pointer would take whatever came next, a clap just started or the crowd's loop) */
	bust_voice *v = NULL;
	for (int pass = 0; pass < 3; pass++) {
		if (v) {
			break;
		}
		for (int i = 0; i < BUST_MIXER_VOICES; i++) {
			bust_voice *const c = &m->voices[i];
			if (pass < 2 && c->loop_start >= 0) {
				continue;
			}
			if (pass == 0 && c->slot >= 0) {
				continue;
			}
			if (!v || (s32)(c->started - v->started) < 0) {
				v = c;
			}
		}
	}
	return v;
}

/* Starts `v` at the head of a clip of `frames` frames; returns the buffer it held. */
static void *voice_start(bust_mixer *const m, bust_voice *const v, int const slot, s16 *const pcm, u8 *const vag, u32 const frames,
	u32 const rate, bool const stereo, s32 const loop_start, int const vol_l, int const vol_r)
{
	void *const old = v->pcm ? (void *)v->pcm : (void *)v->vag;
	v->started = m->next_voice++;
	v->pcm = pcm;
	v->vag = vag;
	v->frames = frames;
	v->rate = rate ? rate : m->rate;
	v->pos = 0;
	v->frac = 0;
	v->step = (((u64)v->rate << 32) + m->rate / 2) / m->rate;
	v->vol_l = vol_l;
	v->vol_r = vol_r;
	v->loop_start = (loop_start >= 0 && (u32)loop_start < frames) ? loop_start : -1;
	v->slot = slot;
	v->behind = false;
	v->stereo = stereo;
	v->pulled = false;
	v->active = true;
	return old;
}

void *bust_mixer_play(bust_mixer *const m, int const slot, s16 *const pcm, u32 const frames, u32 const rate, bool const stereo,
	s32 const loop_start, int const vol_l, int const vol_r)
{
	if (!pcm || !frames) {
		return pcm;
	}
	return voice_start(m, voice_for(m, slot), slot, pcm, NULL, frames, rate, stereo, loop_start, vol_l, vol_r);
}

/* The source frame after `i`: past the end a looping voice wraps to its loop
 * start, a one-shot voice holds its last frame. */
static u32 next_frame(bust_voice const *v, u32 i)
{
	if (i + 1 < v->frames) {
		return i + 1;
	}
	if (v->loop_start >= 0) {
		return (u32)v->loop_start;
	}
	return i;
}

/* Frame `q` of a voice on blocks, which is the reader's next, the loop's start or (a one-shot's last, held) the one in
 * `b`. Blocks that end before the voice's count give silence. */
static s16 vag_frame(bust_voice *const v, u32 const q)
{
	if (q != v->read) {
		if (v->loop_start < 0 || q != (u32)v->loop_start) {
			return v->b;
		}
		v->st = v->loop_st;
		v->read = q;
	}
	if ((s32)v->read == v->loop_start) {
		v->loop_st = v->st;
	}
	s16 s = 0;
	(void)vag_stream_next(&v->st, &s);
	v->read++;
	return s;
}

void *bust_mixer_play_vag(bust_mixer *const m, int const slot, u8 *const vag, u32 const size, u32 const frames, u32 const rate,
	s32 const loop_start, int const vol_l, int const vol_r)
{
	if (!vag || !frames) {
		return vag;
	}
	bust_voice *const v = voice_for(m, slot);
	void *const old = voice_start(m, v, slot, NULL, vag, frames, rate, false, loop_start, vol_l, vol_r);
	vag_stream_open(&v->st, vag, size);
	v->loop_st = v->st;
	v->read = 0;
	v->a = v->b = vag_frame(v, 0);
	v->b = vag_frame(v, next_frame(v, 0));
	return old;
}

void *bust_mixer_play_stream(bust_mixer *const m, int const slot, bust_mixer_stream_fn const read, void *const user, u32 const rate,
	int const vol_l, int const vol_r)
{
	if (!read) {
		return NULL;
	}
	for (int i = 0; i < BUST_MIXER_VOICES; i++) {   /* the stream is one voice's */
		if (m->voices[i].pulled) {
			m->voices[i].active = m->voices[i].pulled = false;
		}
	}
	bust_voice *const v = voice_for(m, slot);
	void *const old = voice_start(m, v, slot, NULL, NULL, 0, rate, true, -1, vol_l, vol_r);
	v->pulled = true;
	m->stream = read;
	m->stream_user = user;
	memset(&m->stream_in, 0, sizeof m->stream_in);
	return old;
}

void bust_mixer_set_slot_volume(bust_mixer *const m, int const slot, int const vol_l, int const vol_r)
{
	for (int i = 0; i < BUST_MIXER_VOICES; i++) {
		bust_voice *v = &m->voices[i];
		if (v->active && v->slot == slot) {
			v->vol_l = vol_l; v->vol_r = vol_r;
		}
	}
}

void bust_mixer_stop_slot(bust_mixer *const m, int const slot)
{
	for (int i = 0; i < BUST_MIXER_VOICES; i++) {
		if (m->voices[i].active && m->voices[i].slot == slot) {
			m->voices[i].active = false;
		}
	}
}

void bust_mixer_stop_voices(bust_mixer *const m)
{
	for (int i = 0; i < BUST_MIXER_VOICES; i++) {
		if (m->voices[i].active && m->voices[i].slot != BUST_MIXER_SLOT_MOVIE) {
			m->voices[i].active = false;
		}
	}
}

int bust_mixer_active(bust_mixer const *const m, int const slot)
{
	int n = 0;
	for (int i = 0; i < BUST_MIXER_VOICES; i++) {
		if (m->voices[i].active && (slot == -2 || m->voices[i].slot == slot)) {
			n++;
		}
	}
	return n;
}

void bust_mixer_set_music(bust_mixer *const m, struct bust_music *const music)
{
	m->music = music;
	m->music_speed = BUST_MIXER_SPEED_ONE;
	memset(&m->music_in, 0, sizeof m->music_in);
	m->music_phase = 0;
}

/* The sample `frac` (2^-32) of the way from `a` to `b`, cut towards `a`: the fraction's top 31 bits, so the product is
 * one signed multiply of two 32-bit numbers into 64 bits and its error under a step of the 16-bit sample. */
static inline s32 between(s32 const a, s32 const b, u32 const frac)
{
	return a + (s32)((s64)(b - a) * (s32)(frac >> 1) / ((s64)1 << 31));
}

/* x at a voice's volume (0..128) and at a gain in percent, as x * vol / 128 and x * gain / 100 round them: the whole
 * volume, the whole gain and silence make no product (a mix is mostly those). */
static inline s32 at_volume(s32 const x, int const vol)
{
	return vol == 128 ? x : x * vol / 128;
}

static inline s32 at_percent(s32 const x, int const gain)
{
	return gain == 100 || !x ? x : x * gain / 100;
}

/* A voice on blocks, `frames` output frames added to `out` (left, right): `a` and `b` are the two frames a voice on
 * samples reads at `pos`, and each whole frame the position gains moves them on by one, through the loop as
 * mix_pcm_voice's position does. */
static void mix_vag_voice(bust_voice *const v, s32 *out, u32 const frames)
{
	int const vol_l = v->vol_l, vol_r = v->vol_r;
	u32 const whole = (u32)(v->step >> 32), part = (u32)v->step;
	u32 frac = v->frac;
	s32 a = v->a, b = v->b;
	for (u32 i = 0; i < frames; i++, out += 2) {
		s32 const s = between(a, b, frac);
		out[0] += at_volume(s, vol_l);
		out[1] += at_volume(s, vol_r);
		u32 const was = frac;
		frac += part;
		for (u32 n = whole + (frac < was); n; n--) {
			u32 pos = v->pos + 1;
			if (pos >= v->frames) {
				if (v->loop_start < 0) {
					v->active = false;
					v->frac = frac;
					return;
				}
				pos = (u32)v->loop_start;
			}
			v->pos = pos;
			v->a = v->b;
			v->b = vag_frame(v, next_frame(v, pos));
			a = v->a;
			b = v->b;
		}
	}
	v->frac = frac;
}

/* A pulled source moved on by one frame: a new block is read when the last one is used up, and a source that gives
 * none (its end, or nothing yet) plays silence. */
static void pulled_step(bust_pulled *const p, bust_mixer_stream_fn const read, void *const user)
{
	if (p->pos == p->n && !p->end && !p->dry) {
		p->n = read(user, p->buf, BUST_MIXER_MUSIC_BLOCK, &p->end);
		p->pos = 0;
	}
	p->a[0] = p->b[0];
	p->a[1] = p->b[1];
	if (p->pos < p->n) {
		p->b[0] = p->buf[p->pos * 2];
		p->b[1] = p->buf[p->pos * 2 + 1];
		p->pos++;
	} else {
		p->b[0] = p->b[1] = 0;
		p->drained = p->end;
	}
}

/* The music's reader as a stream's: a song that ended or stopped gives nothing, and is asked again. */
static u32 music_pull(void *const user, s16 *const out, u32 const frames, bool *const end)
{
	(void)end;
	return bust_music_read((struct bust_music *)user, out, frames);
}

/* The voice on the mixer's stream, `frames` output frames added to `out`. It ends once the stream's last frame has
 * played down to silence. A stream with nothing to give is not asked again in the same mix: a reader that waits for a
 * thread (a movie's) would be asked once a frame, under its lock, by the thread everything else waits behind. */
static void mix_pulled_voice(bust_mixer *const m, bust_voice *const v, s32 *out, u32 const frames)
{
	bust_pulled *const p = &m->stream_in;
	for (u32 i = 0; i < frames; i++, out += 2) {
		out[0] += at_volume(between(p->a[0], p->b[0], v->frac), v->vol_l);
		out[1] += at_volume(between(p->a[1], p->b[1], v->frac), v->vol_r);
		u64 const next = (u64)v->frac + v->step;
		v->frac = (u32)next;
		for (u32 n = (u32)(next >> 32); n; n--) {
			if (p->drained) {
				v->active = v->pulled = false;
				return;
			}
			pulled_step(p, m->stream, m->stream_user);
			p->dry = p->pos == p->n && p->n == 0 && !p->end;
		}
	}
}

/* A voice on samples, `frames` output frames added to `out`. */
static void mix_pcm_voice(bust_voice *const v, s32 *out, u32 const frames)
{
	int const vol_l = v->vol_l, vol_r = v->vol_r;
	u32 const whole = (u32)(v->step >> 32), part = (u32)v->step, count = v->frames;
	s16 const *const pcm = v->pcm;
	bool const stereo = v->stereo;
	u32 frac = v->frac, pos = v->pos;
	for (u32 i = 0; i < frames; i++, out += 2) {
		u32 const i0 = pos;
		u32 const i1 = i0 + 1 < count ? i0 + 1 : v->loop_start >= 0 ? (u32)v->loop_start : i0;
		if (stereo) {
			out[0] += at_volume(between(pcm[i0 * 2], pcm[i1 * 2], frac), vol_l);
			out[1] += at_volume(between(pcm[i0 * 2 + 1], pcm[i1 * 2 + 1], frac), vol_r);
		} else {
			s32 const s = between(pcm[i0], pcm[i1], frac);
			out[0] += at_volume(s, vol_l);
			out[1] += at_volume(s, vol_r);
		}
		u32 const was = frac;
		frac += part;
		pos += whole + (frac < was);
		if (pos < count) {
			continue;
		}
		if (v->loop_start < 0) {
			v->active = false;
			break;
		}
		u32 const span = count - (u32)v->loop_start;
		while (pos >= count) {
			pos -= span;
		}
	}
	v->frac = frac;
	v->pos = pos;
}

/* A voice's next `frames` output frames added to `out`; a voice that ends inside them adds no more. */
static void mix_voice(bust_mixer *const m, bust_voice *const v, s32 *const out, u32 const frames)
{
	if (v->pulled) {
		mix_pulled_voice(m, v, out, frames);
	} else if (v->vag) {
		mix_vag_voice(v, out, frames);
	} else {
		mix_pcm_voice(v, out, frames);
	}
}

void bust_mixer_set_hold(bust_mixer *const m, int const hold, int const duck)
{
	if (!m) {
		return;
	}
	if (hold != BUST_MIXER_HOLD_NONE && m->hold == BUST_MIXER_HOLD_NONE) {
		for (int k = 0; k < BUST_MIXER_VOICES; k++) {
			m->voices[k].behind = m->voices[k].active;
		}
	}
	if (hold == BUST_MIXER_HOLD_NONE) {
		for (int k = 0; k < BUST_MIXER_VOICES; k++) {
			m->voices[k].behind = false;
		}
	}
	m->hold = hold;
	m->duck = duck < 0 ? 0 : duck > 100 ? 100 : duck;
}

void bust_mixer_mix(bust_mixer *const m, s16 *const out, u32 const frames)
{
	m->stream_in.dry = false;
	/* source frames an output frame in 2^-32: the song's rate (under 2^24 Hz) by the speed (2^-24) over the device's rate */
	u64 const mstep = m->music ? ((((u64)bust_music_rate(m->music) * m->music_speed) << 8) + m->rate / 2) / m->rate : 0;

	/* the voices that play: none starts inside a mix (the caller holds the mixer's lock), so the rest are passed over
	 * once, not a frame */
	bust_voice *playing[BUST_MIXER_VOICES];
	int nplaying = 0;
	for (int k = 0; k < BUST_MIXER_VOICES; k++) {
		bust_voice *const v = &m->voices[k];
		if (!v->active || (!v->pcm && !v->vag && !v->pulled) || (v->behind && m->hold == BUST_MIXER_HOLD_FREEZE)) {
			continue;
		}
		playing[nplaying++] = v;
	}

	/* a block at a time: each voice adds its frames to the sum it belongs to (what plays on, what a DUCK hold lowers, a
	 * movie's sound, which takes no gain), then the sums, the music and the gains make the output's */
	bool const ducked = m->hold == BUST_MIXER_HOLD_DUCK;
	bool const music_on = m->music && m->hold != BUST_MIXER_HOLD_FREEZE;
	int const sfx_gain = m->sfx_gain, music_gain = m->music_gain, music_volume = m->music_volume, duck = m->duck;
	int const music_duck = ducked ? duck : 100;
	s16 *o = out;
	for (u32 done = 0; done < frames;) {
		u32 const n = frames - done < BUST_MIXER_BLOCK ? frames - done : BUST_MIXER_BLOCK;
		for (int k = 0; k < BUST_MIXER_SUMS; k++) {
			memset(m->sum[k], 0, (size_t)n * 2 * sizeof m->sum[k][0]);
		}
		for (int k = 0; k < nplaying; k++) {
			bust_voice *const v = playing[k];
			if (!v->active) {
				continue;   /* it ended in this mix */
			}
			int const to = v->behind && ducked ? BUST_MIXER_SUM_BEHIND : v->slot == BUST_MIXER_SLOT_MOVIE ? BUST_MIXER_SUM_MOVIE : BUST_MIXER_SUM_FRONT;
			mix_voice(m, v, m->sum[to], n);
		}
		done += n;
		s32 const *const front = m->sum[BUST_MIXER_SUM_FRONT], *const behind = m->sum[BUST_MIXER_SUM_BEHIND], *const movie = m->sum[BUST_MIXER_SUM_MOVIE];
		for (u32 i = 0; i < n; i++, o += 2) {
			s32 left = movie[i * 2] + at_percent(front[i * 2], sfx_gain) + at_percent(at_percent(behind[i * 2], sfx_gain), duck);
			s32 right = movie[i * 2 + 1] + at_percent(front[i * 2 + 1], sfx_gain) + at_percent(at_percent(behind[i * 2 + 1], sfx_gain), duck);
			if (music_on) {
				left += at_percent(at_percent(at_volume(between(m->music_in.a[0], m->music_in.b[0], m->music_phase), music_volume), music_gain), music_duck);
				right += at_percent(at_percent(at_volume(between(m->music_in.a[1], m->music_in.b[1], m->music_phase), music_volume), music_gain), music_duck);
				u64 const next = (u64)m->music_phase + mstep;
				m->music_phase = (u32)next;
				for (u32 k = (u32)(next >> 32); k; k--) {
					pulled_step(&m->music_in, music_pull, m->music);
				}
			}
			if (m->hush) {
				left = right = 0;   /* MUTE IN BACKGROUND: everything, the movies included */
			}
			if (m->mono) {
				left = right = (left + right) / 2;
			}
			if (left > 32767) {
				left = 32767;
			}
			if (left < -32768) {
				left = -32768;
			}
			if (right > 32767) {
				right = 32767;
			}
			if (right < -32768) {
				right = -32768;
			}
			o[0] = (s16)left;
			o[1] = (s16)right;
		}
	}
}
