/* light.c — see light.h. */
#include "light.h"

#include <math.h>
#include <string.h>

#include "../script/content.h"
#include "../util/math.h"

/* The direction matrix of a light: RotMatrix(e0) with row 1 replaced by -row 0 and row 2 by row 0 of RotMatrix(e2)
 * (light_anim_update, .claude/docs/decomp/d_80029fb0.md). */
static void direction_from_eulers(s16 const e0[3], s16 const e2[3], s16 out[3][3])
{
	s16 a[3][3], b[3][3];
	bust_rot_matrix_gte(e0, a);
	bust_rot_matrix_gte(e2, b);
	for (int j = 0; j < 3; j++) {
		out[0][j] = a[0][j];
		out[1][j] = (s16)-a[0][j];
		out[2][j] = b[0][j];
	}
}

static void light_from_stage(bust_stage_light const *const s, bust_light *const out)
{
	for (int k = 0; k < 9; k++) {
		out->lcm[k / 3][k % 3] = s->lcm[k];
	}
	for (int k = 0; k < 3; k++) {
		out->bk[k] = s->bk[k];
	}
	if (s->has_dir) {
		for (int k = 0; k < 9; k++) {
			out->dir[k / 3][k % 3] = s->dir[k];
		}
	} else {
		direction_from_eulers(s->e0, s->e2, out->dir);
	}
}

/* The stage's initial lights are content (extract/extract_lights.c), viewed here in the
 * engine's own form: its [lights], or with `alt` its [lights_alt] where it has one. NULL when the stage has none. */
static bust_stage_light_set const *light_set(char const *code, bool const alt)
{
	static bust_stage_light_set views[2][BUST_STAGES_MAX];
	bust_content const *c = bust_content_get();
	if (!c->loaded || !code) {
		return NULL;
	}
	for (int i = 0; i < c->stage_count; i++) {
		bust_stage_def const *const d = &c->stage[i];
		if (strcmp(d->code, code) != 0 || !d->lights.present) {
			continue;
		}
		bust_lights_def const *const set = alt && d->lights_alt.present ? &d->lights_alt : &d->lights;
		bust_stage_light_set *const v = &views[set == &d->lights_alt][i];
		v->code = d->code;
		bust_stage_light *const dst[3] = { &v->light[0], &v->light[1], &v->stage };
		for (int k = 0; k < 3; k++) {
			bust_light_def const *const l = &set->light[k];
			memcpy(dst[k]->lcm, l->lcm, sizeof dst[k]->lcm);
			memcpy(dst[k]->bk, l->bk, 3);
			dst[k]->has_dir = l->has_dir;
			memcpy(dst[k]->e0, l->e0, sizeof dst[k]->e0);
			memcpy(dst[k]->e2, l->e2, sizeof dst[k]->e2);
			memcpy(dst[k]->dir, l->dir, sizeof dst[k]->dir);
		}
		return v;
	}
	return NULL;
}

bool bust_stage_light0(char const *code, bust_light *const out)
{
	bust_stage_light_set const *const ls = light_set(code, false);
	if (!ls) {
		return false;
	}
	bust_stage_light const *const s0 = &ls->stage;
	if (!(s0->lcm[0] || s0->lcm[1] || s0->lcm[3])) {
		return false;
	}
	light_from_stage(s0, out);
	return true;
}

bool bust_light_for_stage(char const *code, int const side, bust_light *const out) { return bust_light_for_stage_alt(code, false, side, out); }

bool bust_light_for_stage_alt(char const *code, bool const alt, int side, bust_light *const out)
{
	bust_stage_light_set const *const ls = light_set(code, alt);
	if (ls) {
		bust_stage_light const *const s = &ls->light[side & 1];
		for (int k = 0; k < 9; k++) {
			out->lcm[k / 3][k % 3] = s->lcm[k];
		}
		for (int k = 0; k < 3; k++) {
			out->bk[k] = s->bk[k];
		}
		if (s->has_dir) {
			for (int k = 0; k < 9; k++) {
				out->dir[k / 3][k % 3] = s->dir[k];
			}
		} else {
			direction_from_eulers(s->e0, s->e2, out->dir);
		}
		return true;
	}
	return false;
}

void bust_light_node_matrix(bust_light const *const l, f32 const R[3][3], s16 llm[3][3])
{
	s32 r[3][3];
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			r[i][j] = (s32)lroundf(R[i][j] * 4096.0f);
		}
	}
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			s32 sum = 0;
			for (int k = 0; k < 3; k++) {
				sum += (s32)l->dir[i][k] * r[k][j];
			}
			llm[i][j] = (s16)clampi(sum >> 12, -32768, 32767);
		}
	}
}

void bust_light_ncd(s16 const llm[3][3], bust_light const *const l, s32 const nx, s32 const ny, s32 const nz, u8 const base[3], u8 out[3])
{
	s32 ir[3];
	for (int i = 0; i < 3; i++) {
		ir[i] = clampi((llm[i][0] * nx + llm[i][1] * ny + llm[i][2] * nz) >> 12, 0, 0x7fff);
	}
	for (int j = 0; j < 3; j++) {
		s64 t = ((s64)l->bk[j] << 16) + (s64)l->lcm[j][0] * ir[0] + (s64)l->lcm[j][1] * ir[1] + (s64)l->lcm[j][2] * ir[2];
		s32 c = clampi((s32)(t >> 12), 0, 0x7fff);
		out[j] = (u8)clampi((base[j] * c) >> 12, 0, 255);
	}
}

void bust_light_ncd_sqr(s16 const llm[3][3], bust_light const *const l, s32 const nx, s32 const ny, s32 const nz, int const sqr, u8 const base[3], u8 out[3])
{
	s32 ir[3];
	for (int i = 0; i < 3; i++) {
		ir[i] = clampi((llm[i][0] * nx + llm[i][1] * ny + llm[i][2] * nz) >> 12, 0, 0x7fff);
	}
	for (int k = 0; k < sqr; k++) {
		for (int i = 0; i < 3; i++) {
			ir[i] = clampi((ir[i] * ir[i]) >> 12, 0, 0x7fff);
		}
	}
	for (int j = 0; j < 3; j++) {
		s64 t = ((s64)l->bk[j] << 16) + (s64)l->lcm[j][0] * ir[0] + (s64)l->lcm[j][1] * ir[1] + (s64)l->lcm[j][2] * ir[2];
		s32 c = clampi((s32)(t >> 12), 0, 0x7fff);
		out[j] = (u8)clampi((base[j] * c) >> 12, 0, 255);
	}
}

void bust_light_ncd_soft(s16 const llm[3][3], bust_light const *const l, s32 const nx, s32 const ny, s32 const nz, int const sqr, u8 const base[3], u8 out[3])
{
	s32 ir[3], io[3];   /* each light's term: wrapped, and the original's */
	for (int i = 0; i < 3; i++) {
		/* the wrap up to a term of 1.0, the original's term past it (a normal longer than 1.0: the shiny records'
		 * highlights), so a term is never under the original's */
		s32 const d = clampi((llm[i][0] * nx + llm[i][1] * ny + llm[i][2] * nz) >> 12, -0x1000, 0x7fff);
		s32 const h = ((d > 0x1000 ? 0x1000 : d) + 0x1000) >> 1;   /* 0 facing away .. 1.0 facing the light */
		s32 const w = (h * h) >> 12;
		ir[i] = w > d ? w : d;
		io[i] = d < 0 ? 0 : d;
	}
	for (int k = 0; k < sqr; k++) {
		for (int i = 0; i < 3; i++) {
			ir[i] = clampi((ir[i] * ir[i]) >> 12, 0, 0x7fff);
			io[i] = clampi((io[i] * io[i]) >> 12, 0, 0x7fff);
		}
	}
	for (int j = 0; j < 3; j++) {
		/* a light that takes colour away (a negative entry of the colour matrix: KAPO's stage) keeps the original's term:
		 * wrapped, it would darken past the original's own edge. So no channel is under the original's. */
		s64 t = (s64)l->bk[j] << 16;
		for (int i = 0; i < 3; i++) {
			t += (s64)l->lcm[j][i] * (l->lcm[j][i] > 0 ? ir[i] : io[i]);
		}
		s32 c = clampi((s32)(t >> 12), 0, 0x7fff);
		out[j] = (u8)clampi((base[j] * c) >> 12, 0, 255);
	}
}

void bust_light_anim_init(bust_light_anim *const a, char const *code) { bust_light_anim_init_alt(a, code, false); }

void bust_light_anim_init_alt(bust_light_anim *a, char const *code, bool const alt)
{
	memset(a, 0, sizeof *a);
	a->code = "";
	bust_stage_light_set const *const ls = light_set(code, alt);
	if (ls) {
		{
			/* light 0 is installed even when the dancer lights are fixed (matrix form) */
			bust_stage_light const *const s0 = &ls->stage;
			if (s0->lcm[0] || s0->lcm[1] || s0->lcm[3]) {
				light_from_stage(s0, &a->l0); a->has_l0 = true;
			}
		}
		for (int side = 0; side < 2; side++) {
			bust_stage_light const *const s = &ls->light[side];
			if (s->has_dir) {
				return;
			}
			bust_light_key *k = &a->cur[side];
			memcpy(k->bk, s->bk, 3);
			memcpy(k->lcm, s->lcm, sizeof k->lcm);
			memcpy(k->e0, s->e0, sizeof k->e0);
			memcpy(k->e2, s->e2, sizeof k->e2);
			a->tgt[side] = *k;
		}
		{
			bust_stage_light const *const s = &ls->stage;
			bust_light_key *k = &a->cur[2];
			memcpy(k->bk, s->bk, 3);
			memcpy(k->lcm, s->lcm, sizeof k->lcm);
			memcpy(k->e0, s->e0, sizeof k->e0);
			memcpy(k->e2, s->e2, sizeof k->e2);
			a->tgt[2] = *k;
			light_from_stage(s, &a->l0);
			a->has_l0 = true;
		}
		a->on = true;
		a->code = ls->code;
		return;
	}
}

void bust_light_anim_retarget(bust_light_anim *a, int side, bust_light_key const *k, int const blends, s32 const interval)
{
	if (side < 0 || side > 2) {
		return;
	}
	bust_light_key *const t = &a->tgt[side];
	if (blends & BUST_LR_COLOUR) {
		memcpy(t->bk, k->bk, 3); a->int_col[side] = interval; a->cur_col[side] = 0;
	}
	if (blends & BUST_LR_MATRIX) {
		memcpy(t->lcm, k->lcm, sizeof t->lcm); a->int_mat[side] = interval; a->cur_mat[side] = 0;
	}
	if (blends & BUST_LR_EULER) {
		memcpy(t->e0, k->e0, sizeof t->e0);
		memcpy(t->e2, k->e2, sizeof t->e2);
		a->int_eul[side] = interval;
		a->cur_eul[side] = 0;
	}
}

/* The stage's retargets are content (extract/extract_lights.c). */
static void apply_retarget(bust_light_anim *a, bust_light_trigger const trig)
{
	bust_light_retarget const *rs = NULL;
	int n = bust_content_light_retargets(a->code, &rs);
	for (int i = 0; i < n; i++) {
		bust_light_retarget const *const r = &rs[i];
		if (r->trigger != trig) {
			continue;
		}
		for (int side = 0; side < r->nkeys && side < 3; side++) {
			bust_light_anim_retarget(a, side, &r->key[side], r->blends, r->interval);
		}
	}
}

static bust_light_retarget const *find_trigger(bust_light_anim const *a, bust_light_trigger const trig)
{
	bust_light_retarget const *rs = NULL;
	int n = bust_content_light_retargets(a->code, &rs);
	for (int i = 0; i < n; i++) {
		if (rs[i].trigger == trig) {
			return &rs[i];
		}
	}
	return NULL;
}

static bool has_trigger(bust_light_anim const *a, bust_light_trigger const trig) { return find_trigger(a, trig) != NULL; }

void bust_light_anim_frame(bust_light_anim *a, int const tier, s32 const beat, s32 const dt, bust_light out[2])
{
	if (!a->on) {
		return;
	}
	/* the flicker (HEAT, 0x801e43b8): whenever light 1's matrix blend is idle, each of the three lights takes the next count
	 * and aims at the stage's own matrices (even) or the dimmer set (odd) over 4. Lights 1 and 2 are in antiphase. */
	if (has_trigger(a, BUST_LR_FLICKER_A) && a->int_mat[0] == 0) {
		/* the overlay's order: light 0, then lights 1 and 2 */
		static int const order[3] = { 2, 0, 1 };
		for (int o = 0; o < 3; o++) {
			int const side = order[o];
			a->heat_count++;
			bust_light_trigger const t = (a->heat_count & 1) ? BUST_LR_FLICKER_B : BUST_LR_FLICKER_A;
			bust_light_retarget const *rs = NULL;
			int n = bust_content_light_retargets(a->code, &rs);
			for (int i = 0; i < n; i++) {
				if (rs[i].trigger == t && side < rs[i].nkeys) {
					bust_light_anim_retarget(a, side, &rs[i].key[side], rs[i].blends, rs[i].interval);
				}
			}
		}
	}
	if (tier != a->tier_prev) {
		bust_light_retarget const *const early = find_trigger(a, BUST_LR_TIER2_EARLY);
		if (early) {   /* KAPO: the tier-2 set by the song's beat */
			if (tier == 2) {
				apply_retarget(a, beat < early->beat ? BUST_LR_TIER2_EARLY : BUST_LR_TIER2_LATE);
			}
		} else {
			apply_retarget(a, tier == 1 ? BUST_LR_TIER1 : BUST_LR_TIER_NOT1);
		}
	}
	a->tier_prev = tier;
	bust_light_anim_step(a, dt, out);
}

void bust_light_anim_prop(bust_light_anim *const a, bool const word)
{
	if (!a->on || word == a->prop_prev) {
		return;
	}
	apply_retarget(a, BUST_LR_PROP);
	a->prop_prev = word;
}

/* The wrapped difference of two 4096-per-turn angles, in [-2048, 2047]. */
static s32 angle_delta(s16 const target, s16 const cur) { return (s32)((u32)(s32)(target - cur) << 20) >> 20; }

void bust_light_anim_step(bust_light_anim *const a, s32 const dt, bust_light out[2])
{
	if (!a->on) {
		return;
	}
	for (int i = 0; i < 3; i++) {
		bust_light *const dst = i < 2 ? &out[i] : &a->l0;   /* light 0 last */
		bust_light_key *c = &a->cur[i];
		bust_light_key const *const t = &a->tgt[i];
		bust_light_key o = *c;
		/* A: the back colour (the GTE byte blend 0x8004ab30). */
		if (a->int_col[i]) {
			a->cur_col[i] += dt;
			if (a->cur_col[i] < a->int_col[i]) {
				s32 const w = a->cur_col[i] * 4096 / a->int_col[i];
				for (int k = 0; k < 3; k++) {
					o.bk[k] = (u8)((c->bk[k] * (4096 - w) + t->bk[k] * w) >> 12);
				}
			} else {
				memcpy(c->bk, t->bk, 3);
				memcpy(o.bk, c->bk, 3);
				a->int_col[i] = 0;
			}
		}
		/* B: the colour matrix (GPF/GPL, truncated to s16). */
		s32 frac_b = 0;
		if (a->int_mat[i]) {
			a->cur_mat[i] += dt;
			if (a->cur_mat[i] < a->int_mat[i]) {
				s32 const w1 = a->cur_mat[i] * 4096 / a->int_mat[i], w0 = 4096 - w1;
				frac_b = w1;
				for (int k = 0; k < 9; k++) {
					s64 const m = ((s64)c->lcm[k] * w0) >> 12;
					o.lcm[k] = (s16)((m * 4096 + (s64)t->lcm[k] * w1) >> 12);
				}
			} else {
				memcpy(c->lcm, t->lcm, sizeof c->lcm);
				memcpy(o.lcm, c->lcm, sizeof o.lcm);
				a->int_mat[i] = 0;
			}
		}
		/* C: the eulers, wrapped per axis. Quirk: the fraction is blend B's (a zero B interval would divide by zero in
		 * the original; the engine's retargets always set both). */
		if (a->int_eul[i]) {
			a->cur_eul[i] += dt;
			if (a->cur_eul[i] < a->int_eul[i]) {
				s32 const f = a->int_mat[i] ? frac_b : 4096;
				for (int k = 0; k < 3; k++) {
					o.e0[k] = (s16)(c->e0[k] + (s16)(((u32)angle_delta(t->e0[k], c->e0[k]) * (u32)f) >> 12));
					o.e2[k] = (s16)(c->e2[k] + (s16)(((u32)angle_delta(t->e2[k], c->e2[k]) * (u32)f) >> 12));
				}
			} else {
				memcpy(c->e0, t->e0, sizeof c->e0);
				memcpy(c->e2, t->e2, sizeof c->e2);
				memcpy(o.e0, c->e0, sizeof o.e0);
				memcpy(o.e2, c->e2, sizeof o.e2);
				a->int_eul[i] = 0;
			}
		}
		memcpy(dst->bk, o.bk, 3);
		for (int k = 0; k < 9; k++) {
			dst->lcm[k / 3][k % 3] = o.lcm[k];
		}
		direction_from_eulers(o.e0, o.e2, dst->dir);
	}
}
