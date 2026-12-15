/* xacodec.c — XA-ADPCM sound coded exactly (xacodec.h). */
#include "xacodec.h"

#include <string.h>

/* The filters' loops are written to become vector instructions. Clang makes them so at any optimising level; GCC
 * only when told. */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O3")
#endif

/* ── the model ─────────────────────────────────────────────────────────────── */

enum {
	FREQ_STEP = 24,      /* a coded symbol's count grows by this */
	FREQ_LIMIT_MAX = 12000,
};

/* The tables' places in the model's one array of contexts. */
enum { PAR_LO = 64 * 8, PAR_HI = PAR_LO + 16, CONTEXTS = PAR_HI + 256 };
_Static_assert((int)CONTEXTS == (int)BUST_XAC_CONTEXTS, "the model's tables");

/* What a version's model is made of. */
typedef struct {
	bool fast;        /* version 4's arithmetic and its second filter */
	int cross;        /* the other channel's samples the first filter reads */
	int ahead;        /* of the left's, for the right channel: these many are later than the sample being coded */
	int errs, errs_cross;   /* the second filter's inputs: the first's last errors, and the left's for the right */
	int shift, shift2;      /* a filter's normalised step: 1 / (1 << (shift - 12)) */
	u32 limit;        /* a context's total past this: every count halved */
	s32 weight_max;
} xac_version;

static xac_version const version3 = { false, 4, 0, 0, 0, 16, 0, 6000, 1 << 20 };
static xac_version const version4 = { true, BUST_XAC_CROSS, 4, BUST_XAC_ERRS, BUST_XAC_ERRS_CROSS, 18, 16, FREQ_LIMIT_MAX, (1 << 19) - 1 };

static inline xac_version const *version_of(bust_xac_model const *const m) { return m->version == 3 ? &version3 : &version4; }

static void freq_init(bust_xac_freq *const f, int const n)
{
	for (int i = 0; i < n; i++) {
		for (int k = 0; k < 16; k++) {
			f[i].c[k] = 2;
		}
		f[i].total = 32;
	}
}

static inline void freq_add(bust_xac_freq *const f, int const s, u32 const limit)
{
	f->c[s] = (u16)(f->c[s] + FREQ_STEP);
	f->total = (u16)(f->total + FREQ_STEP);
	if (f->total > limit) {
		u32 t = 0;
		for (int k = 0; k < 16; k++) {
			f->c[k] = (u16)((f->c[k] + 1) >> 1); t += f->c[k];
		}
		f->total = (u16)t;
	}
}

void bust_xac_blank(bust_xac_model *const m, int const version)
{
	memset(m, 0, sizeof *m);
	freq_init(m->nib, CONTEXTS);
	m->dev[0] = m->dev[1] = 256;
	m->version = version == 3 ? 3 : 4;
}

/* The format's filters (format/xa.h), in 64ths. */
static s32 const xa_k0[4] = { 0, 60, 115, 98 }, xa_k1[4] = { 0, 0, -52, -55 };

/* The prediction's recent error against these many steps (8 fraction bits) picks one of eight contexts. */
static s32 const dev_steps[7] = { 90, 128, 192, 256, 384, 640, 1024 };

static inline s32 clamp16(s64 const v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (s32)v; }

/* Version 3's adaptive filter: its prediction (16 fraction bits dropped), and its weights moved by the error it made,
 * a normalised step, the weights kept within +-16. */
static inline s64 filter_predict(s32 const *const w, s16 const *const x, int const n)
{
	s64 acc = 0;
	for (int i = 0; i < n; i++) {
		acc += (s64)w[i] * x[i];
	}
	return acc >> 16;
}

static inline void filter_learn(s32 *const w, s16 const *const x, int const n, s32 const err, int const shift)
{
	s64 e = 1;
	for (int i = 0; i < n; i++) {
		e += (s64)x[i] * x[i];
	}
	s64 const g = (s64)err * (1 << 28) / e;
	for (int i = 0; i < n; i++) {
		s64 t = w[i] + ((g * x[i]) >> shift);
		if (t > (1 << 20)) {
			t = 1 << 20;
		}
		if (t < -(1 << 20)) {
			t = -(1 << 20);
		}
		w[i] = (s32)t;
	}
}

/* Version 4's: the same filter in sums and products of 32 bits over 16-bit inputs, which a compiler turns into vector
 * instructions. It predicts with the weights' upper 16 bits `ws` (12 fraction bits, the weights kept within +-8); the
 * sum wraps past 32 bits, in the decoder as in the encoder. The step's gain is 14 bits and a shift, and a weight's
 * change is rounded (a floored one drifts down). `energy`: the inputs' squares, summed. A filter always
 * runs over all of its `n` inputs, the ones a sample does not have being zero (they add nothing and move no weight):
 * loops of a constant length. `live`: the inputs the sample has. */
enum { WEIGHT_MAX = (1 << 19) - 1, WEIGHT_MIN = -(1 << 19), ENERGY_FLOOR = 16 };

static inline s32 fast_predict(s16 const *const ws, s16 const *const x, int const n)
{
	u32 acc = 0;
	for (int i = 0; i < n; i++) {
		acc += (u32)((s32)ws[i] * x[i]);
	}
	return (s32)acc >> 12;
}

/* The place of a value's highest set bit (0 for 0 and 1). */
static inline int top_bit(u64 v)
{
#if defined(__GNUC__)
	return 63 - __builtin_clzll(v | 1);
#else
	int n = 0;
	for (int step = 32; step; step >>= 1) {
		if (v >> step) {
			v >>= step; n += step;
		}
	}
	return n;
#endif
}

static inline void fast_learn(s32 *const w, s16 *const ws, s16 const *const x, int const n, int const live, s32 err, s64 energy, int const shift)
{
	if (!err) {
		return;
	}
	/* the gain, err / energy with 28 fraction bits, as 14 bits and a shift: the error brought up to 30 bits and the
	 * energy down to 16, a division of 32 bits */
	energy += 1 + live * ENERGY_FLOOR;
	err = err > 65535 ? 65535 : err < -65535 ? -65535 : err;
	int const up = 29 - top_bit((u32)(err < 0 ? -err : err)), down = top_bit((u64)energy) - 15;
	s32 mant = err * (1 << up) / (s32)(down >= 0 ? energy >> down : energy << -down);
	int sh = shift - 28 + up + down;
	for (; mant >= 1 << 14 || mant < -(1 << 14); mant >>= 1) {
		sh--;
	}
	if (sh > 30) {
		return;   /* a step under any weight's last bit */
	}
	if (sh < 0) {   /* a step past any weight's range: the largest one */
		mant = mant < 0 ? -(1 << 14) : (1 << 14) - 1;
		sh = 0;
	}
	s32 const half = sh ? 1 << (sh - 1) : 0;
	for (int i = 0; i < n; i++) {
		s32 t = w[i] + ((mant * x[i] + half) >> sh);
		t = t > WEIGHT_MAX ? WEIGHT_MAX : t;
		t = t < WEIGHT_MIN ? WEIGHT_MIN : t;
		w[i] = t;
		ws[i] = (s16)(t >> 4);
	}
}

static inline s64 squares(s16 const *const x, int const n)
{
	s64 e = 0;
	for (int i = 0; i < n; i++) {
		e += (s32)x[i] * x[i];
	}
	return e;
}

/* A model's weights as version 4 predicts with them. */
static void weights_ready(bust_xac_model *const m)
{
	for (int c = 0; c < 2; c++) {
		for (int i = 0; i < BUST_XAC_TAPS; i++) {
			m->ws[c][i] = (s16)(m->w[c][i] >> 4);
		}
		for (int i = 0; i < BUST_XAC_TAPS2; i++) {
			m->ws2[c][i] = (s16)(m->w2[c][i] >> 4);
		}
	}
}

/* The left's unit of the pair, sample `at` of it or the last one known. */
static inline int left_at(int const at) { return 4 + (at > 27 ? 27 : at); }

/* One sample's turn, before its correction is known: the filters' inputs and predictions, the ADPCM filter's
 * prediction, and the correction's context. `k`: the unit's step is 1 << k. */
typedef struct {
	s16 x[BUST_XAC_TAPS], x2[BUST_XAC_TAPS2];
	s32 first;        /* the first filter's prediction */
	s32 second;       /* the second's, of the first's error */
	s32 pred, pad;
	int taps, taps2;
} sample_state;

static inline bust_xac_freq *sample_context(bust_xac_model *const m, xac_version const *const v, int const ch, bool const stereo, int j, int const filt, int k, sample_state *const s)
{
	s16 const *const h = m->hist[ch];
	memset(s->x, 0, sizeof s->x);
	memset(s->x2, 0, sizeof s->x2);
	memcpy(s->x, h, sizeof m->hist[ch]);
	s->taps = BUST_XAC_OWN;
	s->taps2 = v->errs;
	if (v->errs) {
		memcpy(s->x2, m->errs[ch], sizeof m->errs[ch]);
	}
	if (stereo) {
		/* the other channel: for the right, the left's samples around this very time (its unit of the pair is decoded);
		 * for the left, the right's last ones */
		if (ch) {
			for (int i = 0; i < v->cross; i++) {
				s->x[BUST_XAC_OWN + i] = m->left[left_at(j + v->ahead - i)];
			}
			for (int i = 0; i < v->errs_cross; i++) {
				s->x2[v->errs + i] = m->left_errs[left_at(j + v->ahead - i)];
			}
			s->taps2 += v->errs_cross;
		} else {
			for (int i = 0; i < v->cross; i++) {
				s->x[BUST_XAC_OWN + i] = m->hist[1][i];
			}
		}
		s->taps += v->cross;
	}
	if (v->fast) {
		s32 const first = fast_predict(m->ws[ch], s->x, BUST_XAC_TAPS);
		s->first = clamp16(first);
		s->second = fast_predict(m->ws2[ch], s->x2, BUST_XAC_TAPS2);
		s->pred = clamp16((s64)first + s->second);
	} else {
		s->first = s->pred = clamp16(filter_predict(m->w[ch], s->x, s->taps));
		s->second = 0;
	}
	s->pad = (s32)((((s64)xa_k0[filt] * h[0]) + ((s64)xa_k1[filt] * h[1]) + 32) >> 6);
	/* the distance between the two predictions in half steps, rounded */
	s32 const d = s->pred - s->pad;
	s32 q = k == 0 ? 2 * d : k == 1 ? d : (d + (1 << (k - 2))) >> (k - 1);
	q += 32;
	if (q < 0) {
		q = 0;
	}
	if (q > 63) {
		q = 63;
	}
	int db = 0;
	while (db < 7 && m->dev[ch] >= dev_steps[db] << k) {
		db++;
	}
	return &m->nib[q * 8 + db];
}

/* The sample's correction `nib` (4 bits) is known: the sample itself, and what the model learns from it. */
static inline void sample_learn(bust_xac_model *const m, xac_version const *const v, int const ch, int j, int shift, sample_state const *const s, int const nib)
{
	s32 const sn = nib & 8 ? nib - 16 : nib;
	s32 const out = clamp16((s64)((sn * 4096) >> shift) + s->pad);
	s32 const e1 = clamp16(out - s->first), err = out - s->pred;
	s16 *const h = m->hist[ch];
	if (v->fast) {
		s16 *const r = m->errs[ch];
		fast_learn(m->w[ch], m->ws[ch], s->x, BUST_XAC_TAPS, s->taps, e1, m->energy[ch] + squares(s->x + BUST_XAC_OWN, BUST_XAC_CROSS), v->shift);
		fast_learn(m->w2[ch], m->ws2[ch], s->x2, BUST_XAC_TAPS2, s->taps2, e1 - s->second, m->energy2[ch] + squares(s->x2 + BUST_XAC_ERRS, BUST_XAC_ERRS_CROSS), v->shift2);
		m->energy[ch] += (s32)out * out - (s32)h[BUST_XAC_OWN - 1] * h[BUST_XAC_OWN - 1];
		m->energy2[ch] += (s32)e1 * e1 - (s32)r[BUST_XAC_ERRS - 1] * r[BUST_XAC_ERRS - 1];
		memmove(r + 1, r, (BUST_XAC_ERRS - 1) * sizeof *r);
		r[0] = (s16)e1;
	} else {
		filter_learn(m->w[ch], s->x, s->taps, err, v->shift);
	}
	m->dev[ch] += (((err < 0 ? -err : err) << 8) - m->dev[ch]) >> 5;
	memmove(h + 1, h, (BUST_XAC_OWN - 1) * sizeof *h);
	h[0] = (s16)out;
	if (!ch) {
		m->left[4 + j] = (s16)out;
		m->left_errs[4 + j] = (s16)e1;
	}
}

/* A unit begins: its parameter byte's contexts (the range first, then the other half under it). */
static inline bust_xac_freq *par_lo_context(bust_xac_model *const m, int const ch) { return &m->nib[PAR_LO + (m->last_par[ch] & 15)]; }
static inline bust_xac_freq *par_hi_context(bust_xac_model *const m, int const ch, int const lo) { return &m->nib[PAR_HI + (m->last_par[ch] >> 4) * 16 + lo]; }

static inline void unit_begin(bust_xac_model *const m, int const ch, int const par)
{
	m->last_par[ch] = (u8)par;
	if (!ch) {
		memmove(m->left, m->left + 28, 4 * sizeof m->left[0]);   /* the last four of the left's unit before */
		memmove(m->left_errs, m->left_errs + 28, 4 * sizeof m->left_errs[0]);
	}
}

/* A unit's place in a group's 112 sound bytes: sample j of unit u is a nibble of byte j * 4 + u / 2, the high one for
 * an odd unit. */
#define UNIT_BYTE(j, u) ((j) * 4 + ((u) >> 1))

/* ── the range coder ───────────────────────────────────────────────────────── */

typedef struct {
	u8 *out;
	size_t len, cap;
	u64 low;
	u32 range;
	u8 cache;
	u64 pending;
	bool fail;
} rc_enc;

static void rc_put(rc_enc *const r, u8 const b)
{
	if (r->len == r->cap) {
		size_t const nc = r->cap ? r->cap * 2 : 1 << 16;
		u8 *const n = bust_realloc(r->out, nc);
		if (!n) {
			r->fail = true; return;
		}
		r->out = n;
		r->cap = nc;
	}
	r->out[r->len++] = b;
}

static void rc_shift(rc_enc *const r)
{
	if ((u32)r->low < 0xff000000u || (r->low >> 32) != 0) {
		u8 const carry = (u8)(r->low >> 32);
		u8 c = r->cache;
		do {
			rc_put(r, (u8)(c + carry));
			c = 0xff;
		} while (--r->pending);
		r->cache = (u8)(r->low >> 24);
	}
	r->pending++;
	r->low = (r->low & 0x00ffffffu) << 8;
}

static inline void rc_encode(rc_enc *const r, bust_xac_freq *const f, int s, u32 const limit)
{
	u32 cum = 0;
	for (int k = 0; k < s; k++) {
		cum += f->c[k];
	}
	u32 const q = r->range / f->total;
	r->low += (u64)q * cum;
	r->range = q * f->c[s];
	while (r->range < (1u << 24)) {
		r->range <<= 8; rc_shift(r);
	}
	freq_add(f, s, limit);
}

static inline u8 rc_byte(bust_xac_decoder *const d) { return d->in < d->end ? *d->in++ : 0; }

static inline int rc_decode(bust_xac_decoder *const d, bust_xac_freq *const f, u32 const limit)
{
	u32 const q = d->range / f->total;
	u32 v = d->code / q;
	if (v >= f->total) {
		v = f->total - 1u;
	}
	int s = 0;
	u32 cum = 0;
	while (s < 15 && cum + f->c[s] <= v) {
		cum += f->c[s++];
	}
	d->code -= q * cum;
	d->range = q * f->c[s];
	while (d->range < (1u << 24)) {
		d->range <<= 8; d->code = (d->code << 8) | rc_byte(d);
	}
	freq_add(f, s, limit);
	return s;
}

/* ── the two directions ────────────────────────────────────────────────────── */

/* A stream's model at its start: the given one's tables and filters, or the blank one; no sample before it. */
static void model_begin(bust_xac_model *const m, bust_xac_model const *const start)
{
	if (!start) {
		bust_xac_blank(m, BUST_XAC_VERSION); return;
	}
	*m = *start;
	memset(m->hist, 0, sizeof m->hist);
	memset(m->errs, 0, sizeof m->errs);
	memset(m->left, 0, sizeof m->left);
	memset(m->left_errs, 0, sizeof m->left_errs);
	memset(m->energy, 0, sizeof m->energy);
	memset(m->energy2, 0, sizeof m->energy2);
	m->last_par[0] = m->last_par[1] = 0;
}

/* A trained model: the adaptive model run over stretches of the sound as a coder would run it, with every context's
 * symbols counted along the way and the filters' weights and errors summed (bust_xac_train_part, a stretch each: they
 * do not depend on each other, so a caller with threads runs them side by side). The counts, scaled down to a total
 * the coder still moves quickly from, and the means are the starting model (bust_xac_train_finish): what the sound is
 * like on the whole, not what its last seconds were (a fade to silence). */
enum { TRAIN_TOTAL = 1600 };

static inline void train_add(bust_xac_model const *const m, bust_xac_stats *const t, bust_xac_freq *const f, int const s, u32 const limit)
{
	t->count[f - m->nib][s]++;   /* the three tables are one array of contexts (bust_xac_model) */
	freq_add(f, s, limit);
}

bool bust_xac_train_part(u8 const *const sound, u32 const sectors, u8 const *const stereo, int const version, bust_xac_stats *t)
{
	bust_xac_model *const m = bust_alloc(sizeof *m);
	if (!m) {
		return false;
	}
	memset(t, 0, sizeof *t);
	bust_xac_blank(m, version);
	t->version = m->version;
	xac_version const *const v = version_of(m);
	sample_state st;
	for (u32 i = 0; i < sectors; i++) {
		bool const two = stereo && stereo[i];
		for (int g = 0; g < 18; g++) {
			u8 const *const grp = sound + (size_t)i * BUST_XAC_SECTOR + (size_t)g * BUST_XAC_GROUP;
			for (int u = 0; u < 8; u++) {
				int const ch = two ? u & 1 : 0, par = grp[u], filt = (par >> 4) & 3;
				int shift = par & 15;
				train_add(m, t, par_lo_context(m, ch), shift, v->limit);
				train_add(m, t, par_hi_context(m, ch, shift), par >> 4, v->limit);
				unit_begin(m, ch, par);
				if (shift > 12) {
					shift = 9;
				}
				for (int j = 0; j < 28; j++) {
					u8 const b = grp[8 + UNIT_BYTE(j, u)];
					int const nib = u & 1 ? b >> 4 : b & 15;
					train_add(m, t, sample_context(m, v, ch, two, j, filt, 12 - shift, &st), nib, v->limit);
					sample_learn(m, v, ch, j, shift, &st, nib);
				}
				for (int k = 0; k < BUST_XAC_TAPS; k++) {
					t->wsum[ch][k] += m->w[ch][k];
				}
				for (int k = 0; k < BUST_XAC_TAPS2; k++) {
					t->w2sum[ch][k] += m->w2[ch][k];
				}
				t->dsum[ch] += m->dev[ch];
				t->units[ch]++;
			}
		}
	}
	bust_free(m);
	return true;
}

void bust_xac_train_finish(bust_xac_stats const *const parts, u32 const n, bust_xac_model *const m)
{
	bust_xac_blank(m, n ? parts[0].version : BUST_XAC_VERSION);
	for (int c = 0; c < CONTEXTS; c++) {
		bust_xac_freq *const f = &m->nib[c];
		u64 count[16], total = 0;
		for (int k = 0; k < 16; k++) {
			count[k] = 0;
			for (u32 p = 0; p < n; p++) {
				count[k] += parts[p].count[c][k];
			}
			total += count[k];
		}
		if (!total) {
			continue;   /* never met: the blank context */
		}
		u32 t = 0;
		for (int k = 0; k < 16; k++) {
			f->c[k] = (u16)(1 + (total > TRAIN_TOTAL ? count[k] * TRAIN_TOTAL / total : count[k]));
			t += f->c[k];
		}
		f->total = (u16)t;
	}
	for (int c = 0; c < 2; c++) {
		s64 units = 0, dsum = 0, wsum[BUST_XAC_TAPS], w2sum[BUST_XAC_TAPS2];
		memset(wsum, 0, sizeof wsum);
		memset(w2sum, 0, sizeof w2sum);
		for (u32 p = 0; p < n; p++) {
			units += parts[p].units[c];
			dsum += parts[p].dsum[c];
			for (int k = 0; k < BUST_XAC_TAPS; k++) {
				wsum[k] += parts[p].wsum[c][k];
			}
			for (int k = 0; k < BUST_XAC_TAPS2; k++) {
				w2sum[k] += parts[p].w2sum[c][k];
			}
		}
		if (!units) {
			continue;
		}
		for (int k = 0; k < BUST_XAC_TAPS; k++) {
			m->w[c][k] = (s32)(wsum[k] / units);
		}
		for (int k = 0; k < BUST_XAC_TAPS2; k++) {
			m->w2[c][k] = (s32)(w2sum[k] / units);
		}
		m->dev[c] = (s32)(dsum / units);
	}
	weights_ready(m);
}

bool bust_xac_train(u8 const *const sound, u32 const sectors, u8 const *const stereo, int const version, bust_xac_model *const m)
{
	u32 const parts = bust_xac_train_parts(sectors);
	bust_xac_stats *const t = bust_alloc((size_t)(parts ? parts : 1) * sizeof *t);
	bool ok = t != NULL;
	for (u32 p = 0; p < parts; p++) {
		if (!ok) {
			break;
		}
		u32 first, n;
		bust_xac_train_span(sectors, p, &first, &n);
		ok = bust_xac_train_part(sound + (size_t)first * BUST_XAC_SECTOR, n, stereo ? stereo + first : NULL, version, &t[p]);
	}
	if (ok) {
		bust_xac_train_finish(t, parts, m);
	}
	bust_free(t);
	return ok;
}

/* A version's stored weights of the first filter (the second's are all stored). */
static inline int stored_taps(int const version) { return version == 3 ? 12 : BUST_XAC_TAPS; }

void bust_xac_model_write(bust_xac_model const *const m, u8 *out)
{
	for (int i = 0; i < CONTEXTS; i++) {
		for (int k = 0; k < 16; k++, out += 2) {
			wr16(out, m->nib[i].c[k]);
		}
	}
	for (int c = 0; c < 2; c++) {
		for (int i = 0; i < stored_taps(m->version); i++, out += 4) {
			wr32(out, (u32)m->w[c][i]);
		}
		wr32(out, (u32)m->dev[c]);
		out += 4;
		for (int i = 0; m->version != 3 && i < BUST_XAC_TAPS2; i++, out += 4) {
			wr32(out, (u32)m->w2[c][i]);
		}
	}
}

static bool weight_read(s32 *const w, u8 const *const in, s32 const most)
{
	*w = (s32)rd32(in);
	return *w <= most && *w >= -most;
}

bool bust_xac_model_read(bust_xac_model *const m, u8 const *in, int const version)
{
	memset(m, 0, sizeof *m);
	if (!bust_xac_model_bytes(version)) {
		return false;
	}
	m->version = (u8)version;
	xac_version const *const v = version_of(m);
	u32 const limit = v->limit;
	for (int i = 0; i < CONTEXTS; i++) {
		u32 total = 0;
		for (int k = 0; k < 16; k++, in += 2) {
			m->nib[i].c[k] = rd16(in);
			total += m->nib[i].c[k];
			if (!m->nib[i].c[k]) {
				return false;   /* a symbol with no room in the coder's range */
			}
		}
		if (total > limit) {
			return false;
		}
		m->nib[i].total = (u16)total;
	}
	for (int c = 0; c < 2; c++) {
		for (int i = 0; i < stored_taps(version); i++, in += 4) {
			if (!weight_read(&m->w[c][i], in, v->weight_max)) {
				return false;
			}
		}
		m->dev[c] = (s32)rd32(in);
		if (m->dev[c] < 0 || m->dev[c] > (65536 << 8)) {
			return false;
		}
		in += 4;
		for (int i = 0; version != 3 && i < BUST_XAC_TAPS2; i++, in += 4) {
			if (!weight_read(&m->w2[c][i], in, v->weight_max)) {
				return false;
			}
		}
	}
	weights_ready(m);
	return true;
}

u8 *bust_xac_encode(u8 const *const sound, u32 const sectors, u8 const *const stereo, bust_xac_model const *const start, size_t *const size)
{
	bust_xac_model *const m = bust_alloc(sizeof *m);
	if (!m) {
		return NULL;
	}
	model_begin(m, start);
	xac_version const *const v = version_of(m);
	rc_enc r;
	memset(&r, 0, sizeof r);
	r.range = 0xffffffffu;
	r.pending = 1;
	sample_state st;
	for (u32 i = 0; i < sectors; i++) {
		bool const two = stereo && stereo[i];
		for (int g = 0; g < 18; g++) {
			u8 const *const grp = sound + (size_t)i * BUST_XAC_SECTOR + (size_t)g * BUST_XAC_GROUP;
			for (int u = 0; u < 8; u++) {
				int const ch = two ? u & 1 : 0, par = grp[u], filt = (par >> 4) & 3;
				int shift = par & 15;
				rc_encode(&r, par_lo_context(m, ch), shift, v->limit);
				rc_encode(&r, par_hi_context(m, ch, shift), par >> 4, v->limit);
				unit_begin(m, ch, par);
				if (shift > 12) {
					shift = 9;   /* the reserved ranges act as 9 */
				}
				for (int j = 0; j < 28; j++) {
					u8 const b = grp[8 + UNIT_BYTE(j, u)];
					int const nib = u & 1 ? b >> 4 : b & 15;
					rc_encode(&r, sample_context(m, v, ch, two, j, filt, 12 - shift, &st), nib, v->limit);
					sample_learn(m, v, ch, j, shift, &st, nib);
				}
			}
		}
	}
	for (int k = 0; k < 5; k++) {
		rc_shift(&r);
	}
	bust_free(m);
	if (r.fail) {
		bust_free(r.out); return NULL;
	}
	*size = r.len;
	return r.out;
}

void bust_xac_decode_begin(bust_xac_decoder *const d, u8 const *const data, size_t const size, bust_xac_model const *const start)
{
	model_begin(&d->m, start);
	d->in = data;
	d->end = data + size;
	d->range = 0xffffffffu;
	d->code = 0;
	rc_byte(d);   /* the encoder's first byte is its empty cache */
	for (int k = 0; k < 4; k++) {
		d->code = (d->code << 8) | rc_byte(d);
	}
}

bool bust_xac_decode_sector(bust_xac_decoder *const d, bool const stereo, u8 *const out)
{
	if (!d->in) {
		return false;
	}
	bust_xac_model *const m = &d->m;
	xac_version const *const v = version_of(m);
	sample_state st;
	memset(out, 0, BUST_XAC_SECTOR);
	for (int g = 0; g < 18; g++) {
		u8 *const grp = out + (size_t)g * BUST_XAC_GROUP;
		for (int u = 0; u < 8; u++) {
			int const ch = stereo ? u & 1 : 0;
			int shift = rc_decode(d, par_lo_context(m, ch), v->limit);
			int const par = rc_decode(d, par_hi_context(m, ch, shift), v->limit) << 4 | shift, filt = (par >> 4) & 3;
			grp[u] = (u8)par;
			unit_begin(m, ch, par);
			if (shift > 12) {
				shift = 9;
			}
			for (int j = 0; j < 28; j++) {
				int const nib = rc_decode(d, sample_context(m, v, ch, stereo, j, filt, 12 - shift, &st), v->limit);
				grp[8 + UNIT_BYTE(j, u)] |= (u8)(u & 1 ? nib << 4 : nib);
				sample_learn(m, v, ch, j, shift, &st, nib);
			}
		}
	}
	return true;
}
