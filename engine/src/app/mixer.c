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
	m->music_speed = 1.0;
	m->music_gain = m->sfx_gain = 100;
	for (int i = 0; i < BUST_MIXER_VOICES; i++) {
		m->voices[i].slot = -1;
	}
}

void bust_mixer_free(bust_mixer *const m)
{
	for (int i = 0; i < BUST_MIXER_VOICES; i++) {
		free(m->voices[i].pcm);
		m->voices[i].pcm = NULL;
		m->voices[i].active = false;
	}
}

s16 *bust_mixer_play(bust_mixer *const m, int const slot, s16 *const pcm, u32 const frames, u32 const rate, bool const stereo,
	s32 const loop_start, int const vol_l, int const vol_r)
{
	if (!pcm || !frames) {
		return pcm;
	}
	bust_voice *v = NULL;
	if (slot >= 0) {
		for (int i = 0; i < BUST_MIXER_VOICES; i++) {
			if (m->voices[i].active && m->voices[i].slot == slot) {
				v = &m->voices[i]; break;
			}
		}
	}
	for (int i = 0; i < BUST_MIXER_VOICES; i++) {
		if (v) {
			break;
		}
		if (!m->voices[i].active) {
			v = &m->voices[i];
		}
	}
	if (!v) {   /* none free: the oldest one-shot without a slot of its own, else the oldest one-shot, else the oldest (a
		 * round-robin pointer would take whatever came next, a clap just started or the crowd's loop) */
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
	}
	v->started = m->next_voice++;
	s16 *const old = v->pcm;
	v->pcm = pcm;
	v->frames = frames;
	v->rate = rate ? rate : m->rate;
	v->pos = 0.0;
	v->step = (f64)v->rate / (f64)m->rate;
	v->vol_l = vol_l;
	v->vol_r = vol_r;
	v->loop_start = (loop_start >= 0 && (u32)loop_start < frames) ? loop_start : -1;
	v->slot = slot;
	v->behind = false;
	v->stereo = stereo;
	v->active = true;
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
	m->music_speed = 1.0;
	m->music_a[0] = m->music_a[1] = 0;
	m->music_b[0] = m->music_b[1] = 0;
	m->music_phase = 0.0;
	m->music_buf_n = m->music_buf_pos = 0;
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

static void mix_voice(bust_voice *v, s32 *left, s32 *right)
{
	u32 const i0 = (u32)v->pos;
	u32 const i1 = next_frame(v, i0);
	f64 const frac = v->pos - (f64)i0;
	if (v->stereo) {
		s32 const la = v->pcm[i0 * 2], lb = v->pcm[i1 * 2];
		s32 const ra = v->pcm[i0 * 2 + 1], rb = v->pcm[i1 * 2 + 1];
		*left += (la + (s32)((f64)(lb - la) * frac)) * v->vol_l / 128;
		*right += (ra + (s32)((f64)(rb - ra) * frac)) * v->vol_r / 128;
	} else {
		s32 const a = v->pcm[i0], b = v->pcm[i1];
		s32 const s = a + (s32)((f64)(b - a) * frac);
		*left += s * v->vol_l / 128;
		*right += s * v->vol_r / 128;
	}
	v->pos += v->step;
	if (v->pos >= (f64)v->frames) {
		if (v->loop_start >= 0) {
			f64 const span = (f64)(v->frames - (u32)v->loop_start);
			while (v->pos >= (f64)v->frames) {
				v->pos -= span;
			}
		} else {
			v->active = false;
		}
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
	f64 const mstep = m->music ? (f64)bust_music_rate(m->music) * m->music_speed / (f64)m->rate : 0.0;

	for (u32 i = 0; i < frames; i++) {
		s32 left = 0, right = 0, fl = 0, fr = 0, bl = 0, br = 0;
		for (int k = 0; k < BUST_MIXER_VOICES; k++) {
			bust_voice *v = &m->voices[k];
			if (!v->active || !v->pcm) {
				continue;
			}
			if (v->behind && m->hold == BUST_MIXER_HOLD_FREEZE) {
				continue;
			}
			if (v->behind && m->hold == BUST_MIXER_HOLD_DUCK) {
				mix_voice(v, &bl, &br);
			} else if (v->slot == BUST_MIXER_SLOT_MOVIE) {
				mix_voice(v, &left, &right);
			} else {
				mix_voice(v, &fl, &fr);
			}
		}
		left += fl * m->sfx_gain / 100 + bl * m->sfx_gain / 100 * m->duck / 100;
		right += fr * m->sfx_gain / 100 + br * m->sfx_gain / 100 * m->duck / 100;
		if (m->music && m->hold != BUST_MIXER_HOLD_FREEZE) {
			int const duck = m->hold == BUST_MIXER_HOLD_DUCK ? m->duck : 100;
			for (int ch = 0; ch < 2; ch++) {
				s32 const a = m->music_a[ch], b = m->music_b[ch];
				s32 const s = (a + (s32)((f64)(b - a) * m->music_phase)) * m->music_volume / 128 * m->music_gain / 100 * duck / 100;
				if (ch == 0) {
					left += s;
				} else {
					right += s;
				}
			}
			m->music_phase += mstep;
			while (m->music_phase >= 1.0) {
				m->music_phase -= 1.0;
				if (m->music_buf_pos == m->music_buf_n) {
					m->music_buf_n = bust_music_read(m->music, m->music_buf, BUST_MIXER_MUSIC_BLOCK);
					m->music_buf_pos = 0;
				}
				m->music_a[0] = m->music_b[0];
				m->music_a[1] = m->music_b[1];
				if (m->music_buf_pos < m->music_buf_n) {
					m->music_b[0] = m->music_buf[m->music_buf_pos * 2];
					m->music_b[1] = m->music_buf[m->music_buf_pos * 2 + 1];
					m->music_buf_pos++;
				} else {
					/* The song ended or stopped: silence. */
					m->music_b[0] = m->music_b[1] = 0;
				}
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
		out[i * 2] = (s16)left;
		out[i * 2 + 1] = (s16)right;
	}
}
