/* xacodec.c — XA-ADPCM sound coded exactly (xacodec.h). */
#include "xacodec.h"

#include <string.h>

/* ── the model ─────────────────────────────────────────────────────────────── */

enum {
	FREQ_STEP = 24,      /* a coded symbol's count grows by this */
	FREQ_LIMIT = 6000,   /* a context's total past this: every count halved */
};

/* The tables' places in the model's one array of contexts. */
enum { PAR_LO = 64 * 8, PAR_HI = PAR_LO + 16, CONTEXTS = PAR_HI + 256 };

static void freq_init(bust_xac_freq *const f, int const n)
{
	for (int i = 0; i < n; i++) {
		for (int k = 0; k < 16; k++) {
			f[i].c[k] = 2;
		}
		f[i].total = 32;
	}
}

static inline void freq_add(bust_xac_freq *const f, int const s)
{
	f->c[s] = (u16)(f->c[s] + FREQ_STEP);
	f->total = (u16)(f->total + FREQ_STEP);
	if (f->total > FREQ_LIMIT) {
		u32 t = 0;
		for (int k = 0; k < 16; k++) {
			f->c[k] = (u16)((f->c[k] + 1) >> 1); t += f->c[k];
		}
		f->total = (u16)t;
	}
}

static void model_init(bust_xac_model *const m)
{
	memset(m, 0, sizeof *m);
	freq_init(m->nib, CONTEXTS);
	m->dev[0] = m->dev[1] = 256;
}

/* The format's filters (format/xa.h), in 64ths. */
static s32 const xa_k0[4] = { 0, 60, 115, 98 }, xa_k1[4] = { 0, 0, -52, -55 };

/* The filter's recent error against these many steps (8 fraction bits) picks one of eight contexts. */
static s32 const dev_steps[7] = { 90, 128, 192, 256, 384, 640, 1024 };

/* One sample's turn, before its correction is known: the adaptive filter's inputs `x` and prediction, the ADPCM
 * filter's prediction, and the correction's context. `k`: the unit's step is 1 << k. */
typedef struct { s32 x[BUST_XAC_TAPS]; s32 pred, pad; int taps; } sample_state;

static inline bust_xac_freq *sample_context(bust_xac_model *const m, int const ch, bool const stereo, int j, int const filt, int k, sample_state *const s)
{
	s32 const *const h = m->hist[ch];
	for (int i = 0; i < BUST_XAC_OWN; i++) {
		s->x[i] = h[i];
	}
	s->taps = BUST_XAC_OWN;
	if (stereo) {
		/* the other channel: for the right, the left's samples up to this very time (its unit of the pair is decoded);
		 * for the left, the right's last ones */
		if (ch) {
			for (int i = 0; i < BUST_XAC_CROSS; i++) {
				s->x[BUST_XAC_OWN + i] = m->left[4 + j - i];
			}
		} else {
			for (int i = 0; i < BUST_XAC_CROSS; i++) {
				s->x[BUST_XAC_OWN + i] = m->hist[1][i];
			}
		}
		s->taps = BUST_XAC_TAPS;
	}
	s64 acc = 0;
	s32 const *const w = m->w[ch];
	for (int i = 0; i < s->taps; i++) {
		acc += (s64)w[i] * s->x[i];
	}
	s64 p = acc >> 16;
	if (p > 32767) {
		p = 32767;
	}
	if (p < -32768) {
		p = -32768;
	}
	s->pred = (s32)p;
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
static inline void sample_learn(bust_xac_model *const m, int const ch, int j, int shift, sample_state const *const s, int const nib)
{
	s32 const sn = nib & 8 ? nib - 16 : nib;
	s64 out = (s64)((sn * 4096) >> shift) + s->pad;
	if (out > 32767) {
		out = 32767;
	}
	if (out < -32768) {
		out = -32768;
	}
	s32 const err = (s32)out - s->pred;
	/* a normalised step of 1 / 16: w += err x / (16 |x|^2), the weights kept within +-16 */
	s64 e = 1;
	for (int i = 0; i < s->taps; i++) {
		e += (s64)s->x[i] * s->x[i];
	}
	s64 const g = (s64)err * (1 << 28) / e;
	s32 *const w = m->w[ch];
	for (int i = 0; i < s->taps; i++) {
		s64 v = w[i] + ((g * s->x[i]) >> 16);
		if (v > (1 << 20)) {
			v = 1 << 20;
		}
		if (v < -(1 << 20)) {
			v = -(1 << 20);
		}
		w[i] = (s32)v;
	}
	m->dev[ch] += (((err < 0 ? -err : err) << 8) - m->dev[ch]) >> 5;
	s32 *const h = m->hist[ch];
	memmove(h + 1, h, (BUST_XAC_OWN - 1) * sizeof *h);
	h[0] = (s32)out;
	if (!ch) {
		m->left[4 + j] = (s32)out;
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

static inline void rc_encode(rc_enc *const r, bust_xac_freq *const f, int s)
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
	freq_add(f, s);
}

static inline u8 rc_byte(bust_xac_decoder *const d) { return d->in < d->end ? *d->in++ : 0; }

static inline int rc_decode(bust_xac_decoder *const d, bust_xac_freq *const f)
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
	freq_add(f, s);
	return s;
}

/* ── the two directions ────────────────────────────────────────────────────── */

/* A stream's model at its start: the given one's tables and filters, or the blank one; no sample before it. */
static void model_begin(bust_xac_model *const m, bust_xac_model const *const start)
{
	if (!start) {
		model_init(m); return;
	}
	*m = *start;
	memset(m->hist, 0, sizeof m->hist);
	memset(m->left, 0, sizeof m->left);
	m->last_par[0] = m->last_par[1] = 0;
}

/* A trained model: the adaptive model run over stretches of the sound as a coder would run it, with every context's
 * symbols counted along the way and the filters' weights and errors summed (bust_xac_train_part, a stretch each: they
 * do not depend on each other, so a caller with threads runs them side by side). The counts, scaled down to a total
 * the coder still moves quickly from, and the means are the starting model (bust_xac_train_finish): what the sound is
 * like on the whole, not what its last seconds were (a fade to silence). */
enum { TRAIN_TOTAL = 1600 };

static inline void train_add(bust_xac_model const *const m, bust_xac_stats *const t, bust_xac_freq *const f, int const s)
{
	t->count[f - m->nib][s]++;   /* the three tables are one array of contexts (bust_xac_model) */
	freq_add(f, s);
}

bool bust_xac_train_part(u8 const *const sound, u32 const sectors, u8 const *const stereo, bust_xac_stats *t)
{
	bust_xac_model *const m = bust_alloc(sizeof *m);
	if (!m) {
		return false;
	}
	memset(t, 0, sizeof *t);
	model_init(m);
	sample_state st;
	for (u32 i = 0; i < sectors; i++) {
		bool const two = stereo && stereo[i];
		for (int g = 0; g < 18; g++) {
			u8 const *const grp = sound + (size_t)i * BUST_XAC_SECTOR + (size_t)g * BUST_XAC_GROUP;
			for (int u = 0; u < 8; u++) {
				int const ch = two ? u & 1 : 0, par = grp[u], filt = (par >> 4) & 3;
				int shift = par & 15;
				train_add(m, t, par_lo_context(m, ch), shift);
				train_add(m, t, par_hi_context(m, ch, shift), par >> 4);
				unit_begin(m, ch, par);
				if (shift > 12) {
					shift = 9;
				}
				for (int j = 0; j < 28; j++) {
					u8 const b = grp[8 + UNIT_BYTE(j, u)];
					int const nib = u & 1 ? b >> 4 : b & 15;
					train_add(m, t, sample_context(m, ch, two, j, filt, 12 - shift, &st), nib);
					sample_learn(m, ch, j, shift, &st, nib);
				}
				for (int k = 0; k < BUST_XAC_TAPS; k++) {
					t->wsum[ch][k] += m->w[ch][k];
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
	model_init(m);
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
		s64 units = 0, dsum = 0, wsum[BUST_XAC_TAPS];
		memset(wsum, 0, sizeof wsum);
		for (u32 p = 0; p < n; p++) {
			units += parts[p].units[c];
			dsum += parts[p].dsum[c];
			for (int k = 0; k < BUST_XAC_TAPS; k++) {
				wsum[k] += parts[p].wsum[c][k];
			}
		}
		if (!units) {
			continue;
		}
		for (int k = 0; k < BUST_XAC_TAPS; k++) {
			m->w[c][k] = (s32)(wsum[k] / units);
		}
		m->dev[c] = (s32)(dsum / units);
	}
}

bool bust_xac_train(u8 const *const sound, u32 const sectors, u8 const *const stereo, bust_xac_model *const m)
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
		ok = bust_xac_train_part(sound + (size_t)first * BUST_XAC_SECTOR, n, stereo ? stereo + first : NULL, &t[p]);
	}
	if (ok) {
		bust_xac_train_finish(t, parts, m);
	}
	bust_free(t);
	return ok;
}

void bust_xac_model_write(bust_xac_model const *const m, u8 *out)
{
	for (int i = 0; i < CONTEXTS; i++) {
		for (int k = 0; k < 16; k++, out += 2) {
			wr16(out, m->nib[i].c[k]);
		}
	}
	for (int c = 0; c < 2; c++) {
		for (int i = 0; i < BUST_XAC_TAPS; i++, out += 4) {
			wr32(out, (u32)m->w[c][i]);
		}
		wr32(out, (u32)m->dev[c]);
		out += 4;
	}
}

bool bust_xac_model_read(bust_xac_model *const m, u8 const *in)
{
	memset(m, 0, sizeof *m);
	for (int i = 0; i < CONTEXTS; i++) {
		u32 total = 0;
		for (int k = 0; k < 16; k++, in += 2) {
			m->nib[i].c[k] = rd16(in);
			total += m->nib[i].c[k];
			if (!m->nib[i].c[k]) {
				return false;   /* a symbol with no room in the coder's range */
			}
		}
		if (total > FREQ_LIMIT) {
			return false;
		}
		m->nib[i].total = (u16)total;
	}
	for (int c = 0; c < 2; c++) {
		for (int i = 0; i < BUST_XAC_TAPS; i++, in += 4) {
			m->w[c][i] = (s32)rd32(in);
			if (m->w[c][i] > (1 << 20) || m->w[c][i] < -(1 << 20)) {
				return false;
			}
		}
		m->dev[c] = (s32)rd32(in);
		if (m->dev[c] < 0 || m->dev[c] > (65536 << 8)) {
			return false;
		}
		in += 4;
	}
	return true;
}

u8 *bust_xac_encode(u8 const *const sound, u32 const sectors, u8 const *const stereo, bust_xac_model const *const start, size_t *const size)
{
	bust_xac_model *const m = bust_alloc(sizeof *m);
	if (!m) {
		return NULL;
	}
	model_begin(m, start);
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
				rc_encode(&r, par_lo_context(m, ch), shift);
				rc_encode(&r, par_hi_context(m, ch, shift), par >> 4);
				unit_begin(m, ch, par);
				if (shift > 12) {
					shift = 9;   /* the reserved ranges act as 9 */
				}
				for (int j = 0; j < 28; j++) {
					u8 const b = grp[8 + UNIT_BYTE(j, u)];
					int const nib = u & 1 ? b >> 4 : b & 15;
					rc_encode(&r, sample_context(m, ch, two, j, filt, 12 - shift, &st), nib);
					sample_learn(m, ch, j, shift, &st, nib);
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
	sample_state st;
	memset(out, 0, BUST_XAC_SECTOR);
	for (int g = 0; g < 18; g++) {
		u8 *const grp = out + (size_t)g * BUST_XAC_GROUP;
		for (int u = 0; u < 8; u++) {
			int const ch = stereo ? u & 1 : 0;
			int shift = rc_decode(d, par_lo_context(m, ch));
			int const par = rc_decode(d, par_hi_context(m, ch, shift)) << 4 | shift, filt = (par >> 4) & 3;
			grp[u] = (u8)par;
			unit_begin(m, ch, par);
			if (shift > 12) {
				shift = 9;
			}
			for (int j = 0; j < 28; j++) {
				int const nib = rc_decode(d, sample_context(m, ch, stereo, j, filt, 12 - shift, &st));
				grp[8 + UNIT_BYTE(j, u)] |= (u8)(u & 1 ? nib << 4 : nib);
				sample_learn(m, ch, j, shift, &st, nib);
			}
		}
	}
	return true;
}
