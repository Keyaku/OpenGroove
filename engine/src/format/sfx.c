/* sfx.c — the sound effects. */
#include "sfx.h"

#include <string.h>

#include "../util/bust_a_groove.h"

/* The callback that plays a clip. */
typedef void (*bust_sfx_play_fn)(void *user, int slot, s16 const *pcm, u32 frames, u32 rate,
	int volume);

struct bust_sfx {
	bust_sound_bank const *bank;           /* the first bank: the VAG-index API plays from it */
	bust_sound_bank const *banks[BUST_SFX_MAX_BANKS];
	int sides[BUST_SFX_MAX_BANKS];
	int bank_count;
	bust_sfx_play_fn play;
	void *user;
	bust_sfx_play_ex_fn play_ex;
	void *user_ex;
	bust_sfx_play_vag_fn play_vag;
	void *user_vag;
	int master_num, master_den;            /* the stage's master volume (SPU main volume), 1 / 1 by default */
	f32 slot_l[BUST_SFX_SLOTS], slot_r[BUST_SFX_SLOTS];   /* the factors of the cue last started on each named slot */
};

#define SCALE(m, v) ((m)->master_den > 0 ? (v) * (m)->master_num / (m)->master_den : (v))

/* A cue's left and right factors as libsnd's key-on gives them (0x80043230): the voice's volume times the VAB's
 * master, the program's and the tone's volumes over 127 each, then each pan below 64 scales the right side by pan / 63
 * and each above it the left by (127 - pan) / 63 (the tone's, then the program's). A sound effect's key-on (mode 0x21)
 * takes no square law. */
static void cue_factors(bust_sound_cue const *const c, f32 *const l, f32 *const r)
{
	f32 const g = (f32)c->gain / (f32)BUST_SOUND_GAIN_FULL;
	*l = *r = g;
	u8 const pans[2] = { c->pan_tone, c->pan_prog };
	for (int k = 0; k < 2; k++) {
		if (pans[k] < 64) {
			*r *= (f32)pans[k] / 63.0f;
		} else {
			*l *= (f32)(127 - pans[k]) / 63.0f;
		}
	}
}

static int times(int const v, f32 const f) { return (int)((f32)v * f + 0.5f); }

/* Hands clip `s` to a player at `rate` and mixer volumes l / r (to 128): as its stored blocks when the player of those is
 * set and the clip is kept that way, else as samples (decoded here when not resident), through the stereo player when
 * `ex`, else the mono one at the louder side. False when the clip has no samples. */
static bool start_clip(bust_sfx *const m, bust_sound const *const s, int const slot, u32 const rate, bool const ex, s32 const loop_start,
	int const l, int const r)
{
	if (!s->frames) {
		return false;
	}
	int const mono = l > r ? l : r;
	if (m->play_vag && !s->pcm && s->src && s->src_kind == BUST_SOUND_VAG) {
		m->play_vag(m->user_vag, slot, s->src, s->src_size, s->frames, rate, ex ? loop_start : -1, ex ? l : mono, ex ? r : mono);
		return true;
	}
	s16 *owned;
	s16 const *const pcm = bust_sound_samples(s, &owned);
	if (!pcm) {
		return false;
	}
	if (ex) {
		m->play_ex(m->user_ex, slot, pcm, s->frames, rate, loop_start, l, r);
	} else {
		m->play(m->user, slot, pcm, s->frames, rate, mono);
	}
	bust_free(owned);
	return true;
}

/* Starts a cue's clip at mixer volumes vl / vr (to 128) times its factors; a named slot keeps the factors for
 * bust_sfx_slot_volume. A looping clip on a named slot, or a side louder than the other, goes through the stereo
 * player. */
static bool start_cue(bust_sfx *const m, bust_sound_cue const *c, bust_sound const *s, int const slot, bool const loop, int const vl,
	int const vr)
{
	f32 fl, fr;
	cue_factors(c, &fl, &fr);
	int const l = times(vl, fl), r = times(vr, fr);
	bool const ex = m->play_ex && (loop || l != r);
	if (!start_clip(m, s, slot, c->rate ? c->rate : s->rate, ex, loop ? s->loop_start : -1, l, r)) {
		return false;
	}
	if (slot >= 0 && slot < BUST_SFX_SLOTS) {
		m->slot_l[slot] = fl; m->slot_r[slot] = fr;
	}
	return true;
}

void bust_sfx_slot_volume(bust_sfx const *const m, int const slot, int *const vol_l, int *const vol_r)
{
	if (!m || slot < 0 || slot >= BUST_SFX_SLOTS || (m->slot_l[slot] <= 0.0f && m->slot_r[slot] <= 0.0f)) {
		return;
	}
	if (vol_l) {
		*vol_l = times(*vol_l, m->slot_l[slot]);
	}
	if (vol_r) {
		*vol_r = times(*vol_r, m->slot_r[slot]);
	}
}

bust_sfx *bust_sfx_create(bust_sound_bank const *const bank)
{
	if (!bank) {
		return NULL;
	}
	bust_sfx *const m = bust_calloc(1, sizeof(*m));
	if (!m) {
		return NULL;
	}
	m->bank = bank;
	m->banks[0] = bank;
	m->sides[0] = BUST_SFX_SIDE_ANY;
	m->bank_count = 1;
	m->master_num = m->master_den = 1;
	return m;
}

bust_sfx *bust_sfx_create_banks(bust_sound_bank const *const *banks, int const *const sides, int const count)
{
	if (!banks || count < 1 || count > BUST_SFX_MAX_BANKS) {
		return NULL;
	}
	bust_sfx *const m = bust_sfx_create(banks[0]);
	if (!m) {
		return NULL;
	}
	for (int i = 0; i < count; i++) {
		m->banks[i] = banks[i];
		m->sides[i] = sides ? sides[i] : BUST_SFX_SIDE_ANY;
	}
	m->bank_count = count;
	return m;
}

void bust_sfx_set_vag_bank(bust_sfx *const m, int const index)
{
	if (m && index >= 0 && index < m->bank_count) {
		m->bank = m->banks[index];
	}
}

/* The cue in `bank`, or NULL. */
static bust_sound_cue const *find_cue(bust_sound_bank const *const bank, u16 const cue)
{
	if (!bank) {
		return NULL;
	}
	for (int i = 0; i < bank->cue_count; i++) {
		if (bank->cues[i].cue == cue) {
			return &bank->cues[i];
		}
	}
	return NULL;
}

/* The debug console's muted cues (audio cue ID off): asked for, not played. */
static u16 g_muted[32];
static int g_muted_n;

bool bust_sfx_cue_muted(u16 const cue)
{
	for (int i = 0; i < g_muted_n; i++) {
		if (g_muted[i] == cue) {
			return true;
		}
	}
	return false;
}

void bust_sfx_mute_cue(u16 const cue, bool const mute)
{
	int const count = g_muted_n;
	for (int i = 0; i < count; i++) {
		if (g_muted[i] == cue) {
			if (!mute) {
				g_muted[i] = g_muted[--g_muted_n];
			}
			return;
		}
	}
	if (mute && g_muted_n < (int)(sizeof g_muted / sizeof g_muted[0])) {
		g_muted[g_muted_n++] = cue;
	}
}

/* A cue's clip: the side's own banks first, then the rest in registration order. True with its cue and sound; false
 * when no bank has the cue or its sound is out of range. */
static bool resolve_cue(bust_sfx const *const m, u16 const cue, int const side, bust_sound_cue const **const cp, bust_sound const **const sp)
{
	for (int pass = 0; pass < 2; pass++) {
		for (int i = 0; i < m->bank_count; i++) {
			bool const own = side != BUST_SFX_SIDE_ANY && m->sides[i] == side;
			if (pass == 0 && !own) {
				continue;
			}
			if (pass == 1 && own) {
				continue;
			}
			bust_sound_bank const *const b = m->banks[i];
			bust_sound_cue const *c = find_cue(b, cue);
			if (!c) {
				continue;
			}
			if (c->sound < 0 || c->sound >= b->count) {
				return false;
			}
			*cp = c; *sp = &b->sounds[c->sound];
			return true;
		}
	}
	return false;
}

bool bust_sfx_play_cue(bust_sfx *m, u16 cue, int const side, int const slot, int const volume)
{
	if (!m || !m->play) {
		return false;
	}
	if (bust_sfx_cue_muted(cue)) {
		return true;
	}
	bust_sound_cue const *c;
	bust_sound const *s;
	if (!resolve_cue(m, cue, side, &c, &s)) {
		return false;
	}
	int const v = volume >= 0 ? volume : c->volume;
	/* a sample with VAG loop flags on a named voice slot repeats until that slot is stopped, as the SPU plays it (ROBO's
	 * shots, 0x1b02: 0.27 s looping from sample 616 until the eighth shot fades); on any slot it plays once, as nothing
	 * would stop it (SHOP's clip cue 0x1d03: what stops it in the original is not read). The mixer's volume runs to
	 * 128. The players copy the clip. */
	int const mv = SCALE(m, v) * 128 / 127;
	return start_cue(m, c, s, slot, s->loop_start >= 0 && slot >= 0 && m->play_ex, mv, mv);
}

s16 *bust_sfx_cue_clip(bust_sfx const *m, u16 cue, u32 *const frames, u32 *const rate, int *const volume)
{
	bust_sound_cue const *c;
	bust_sound const *s;
	if (!m || !resolve_cue(m, cue, BUST_SFX_SIDE_ANY, &c, &s) || !s->frames) {
		return NULL;
	}
	s16 *owned = NULL;
	s16 const *const pcm = bust_sound_samples(s, &owned);
	if (!pcm) {
		return NULL;
	}
	s16 *out = owned;   /* a clip decoded here is the copy */
	if (!out) {
		out = bust_alloc((size_t)s->frames * sizeof(s16));
		if (!out) {
			return NULL;
		}
		memcpy(out, pcm, (size_t)s->frames * sizeof(s16));
	}
	f32 l, r;
	cue_factors(c, &l, &r);
	*frames = s->frames;
	*rate = c->rate ? c->rate : s->rate;
	*volume = times(SCALE(m, c->volume) * 128 / 127, l > r ? l : r);
	return out;
}

bool bust_sfx_play_cue_ex(bust_sfx *const m, u16 const cue, int const side, int const slot, int const vol_l, int const vol_r)
{
	if (!m || !m->play_ex) {
		return false;
	}
	if (bust_sfx_cue_muted(cue)) {
		return true;
	}
	bust_sound_cue const *c;
	bust_sound const *s;
	if (!resolve_cue(m, cue, side, &c, &s)) {
		return false;
	}
	f32 fl, fr;
	cue_factors(c, &fl, &fr);
	/* a looping clip repeats on a named slot alone, as bust_sfx_play_cue's (nothing would stop it elsewhere) */
	if (!start_clip(m, s, slot, c->rate ? c->rate : s->rate, true, slot >= 0 ? s->loop_start : -1,
			times(SCALE(m, vol_l) * 128 / 127, fl), times(SCALE(m, vol_r) * 128 / 127, fr))) {
		return false;
	}
	if (slot >= 0 && slot < BUST_SFX_SLOTS) {
		m->slot_l[slot] = fl; m->slot_r[slot] = fr;
	}
	return true;
}

void bust_sfx_set_player_vag(bust_sfx *const m, bust_sfx_play_vag_fn const fn, void *const user)
{
	if (!m) {
		return;
	}
	m->play_vag = fn;
	m->user_vag = user;
}

void bust_sfx_set_player_ex(bust_sfx *const m, bust_sfx_play_ex_fn const fn, void *const user)
{
	if (!m) {
		return;
	}
	m->play_ex = fn;
	m->user_ex = user;
}

void bust_sfx_destroy(bust_sfx *const m)
{
	bust_free(m);
}

void bust_sfx_set_player(bust_sfx *const m, bust_sfx_play_fn const fn, void *const user)
{
	if (!m) {
		return;
	}
	m->play = fn;
	m->user = user;
}

bool bust_sfx_play(bust_sfx *const m, int const vag, int const volume)
{
	if (!m || !m->bank || !m->play) {
		return false;
	}
	/* The clips are named by their VAG index, "vNN". */
	if (vag < 1 || vag > m->bank->count) {
		return false;
	}
	int const v = SCALE(m, volume) * 128 / 127;
	return start_clip(m, &m->bank->sounds[vag - 1], -1, m->bank->sounds[vag - 1].rate, false, -1, v, v);
}

int bust_sfx_count(bust_sfx const *const m)
{
	if (!m || !m->bank) {
		return 0;
	}
	return m->bank->count;
}

void bust_sfx_set_master(bust_sfx *const m, int const num, int const den)
{
	if (!m || den <= 0 || num < 0) {
		return;
	}
	m->master_num = num;
	m->master_den = den;
}
