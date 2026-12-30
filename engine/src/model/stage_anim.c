/* stage_anim.c — CLUT cycling for the stage textures. */
#include "stage_anim.h"

#include <stdlib.h>
#include <string.h>

#include "../script/content.h"

/* One row (16 entries) of a TIM's CLUT from the raw TIM bytes; false when the TIM has none. */
static bool raw_tim_row(u8 const *d, size_t const size, u32 const row, u16 out[16])
{
	if (size < 28 || rd32(d) != 0x10 || !(rd32(d + 4) & 8)) {
		return false;
	}
	u32 const w = rd16(d + 16), h = rd16(d + 18);
	if (w < 16 || row >= h || 20 + ((size_t)row * w + 16) * 2 > size) {
		return false;
	}
	for (int i = 0; i < 16; i++) {
		out[i] = rd16(d + 20 + ((size_t)row * w + (size_t)i) * 2);
	}
	return true;
}

static bool source_row(bust_stage *const st, u32 res, u32 const row, u16 out[16])
{
	bust_archive *ar = st->archive;
	if (!ar || res >= bust_archive_count(ar)) {
		return false;
	}
	if (bust_archive_kind(ar, res) == BUST_ENTRY_RAW) {
		size_t sz = 0;
		u8 const *d = bust_archive_raw(ar, res, &sz);
		return d && raw_tim_row(d, sz, row, out);
	}
	bust_texture t;
	if (!bust_archive_texture(ar, res, &t)) {
		return false;
	}
	bool ok = t.clut && row < t.clut_count;
	if (ok) {
		for (int i = 0; i < 16; i++) {
			out[i] = t.clut[(size_t)row * 256 + i];
		}
	}
	bust_texture_free(&t);
	return ok;
}

/* The schedules are content (a custom stage's [cycler] / [texel_moves] sections), read through the registry. */
static bust_stage_def const *stage_def(char const *const code)
{
	bust_content const *c = bust_content_get();
	for (int i = 0; c->loaded && code && i < c->stage_count; i++) {
		if (!strcmp(bust_content_stage_def(c, i)->code, code)) {
			return bust_content_stage_def(c, i);
		}
	}
	return NULL;
}

int bust_stage_anim_for(char const *const code, bust_clut_cycler const **const out)
{
	bust_stage_def const *const d = stage_def(code);
	*out = d && d->cycler_count ? d->cyclers : NULL;
	return d ? d->cycler_count : 0;
}

int bust_stage_texel_for(char const *const code, bust_texel_move const **const out)
{
	bust_stage_def const *const d = stage_def(code);
	*out = d && d->texel_count ? d->texel : NULL;
	return d ? d->texel_count : 0;
}

bool bust_stage_anim_init(bust_stage_anim *const a, char const *const code, bust_stage *const st)
{
	memset(a, 0, sizeof(*a));
	a->tier_frame = -1;
	a->last_frame = -1;
	a->texel_count = bust_stage_texel_for(code, &a->texel);
	a->count = bust_stage_anim_for(code, &a->cyc);
	if (a->count <= 0) {
		a->count = 0; return true;
	}
	if (a->count > 64) {
		a->count = 64;
	}
	size_t cap = 1;
	for (int c = 0; c < a->count; c++) {
		cap += (size_t)a->cyc[c].nsrc * (a->cyc[c].rows ? a->cyc[c].rows : 1);
	}
	a->rows = (u16 (*)[16])bust_calloc(cap, sizeof(u16[16]));
	if (!a->rows) {
		a->count = 0; return false;
	}
	for (int c = 0; c < a->count; c++) {
		int const nrows = a->cyc[c].rows ? a->cyc[c].rows : 1;
		for (int k = 0; k < BUST_ANIM_MAX_SRC; k++) {
			a->row_of[c][k] = -1;
		}
		for (int k = 0; k < a->cyc[c].nsrc; k++) {
			/* `nrows` consecutive rows of the source, stored one after another */
			int const first = a->rows_count;
			bool ok = true;
			for (int j = 0; j < nrows; j++) {
				if (!ok) {
					break;
				}
				ok = source_row(st, a->cyc[c].src[k].res, (u32)(a->cyc[c].src[k].row + j), a->rows[first + j]);
			}
			if (ok) {
				a->row_of[c][k] = first; a->rows_count += nrows;
			}
		}
	}
	return true;
}

void bust_stage_anim_free(bust_stage_anim *const a)
{
	bust_free(a->rows);
	memset(a, 0, sizeof(*a));
}

/* The renderer texture of archive entry `res`, or 0. */
static u32 texture_of(bust_stage const *const st, u32 const res)
{
	for (int i = 0; i < st->tim_count; i++) {
		if (st->tims[i].res_index == res) {
			return st->tim_texture[i];
		}
	}
	return 0;
}

void bust_stage_anim_keep(bust_stage_anim const *const a, bust_stage const *const st, bust_renderer *const r)
{
	for (int i = 0; a && st && r && i < a->texel_count; i++) {
		u32 const tex = texture_of(st, a->texel[i].res);
		if (tex) {
			bust_gfx_texture_keep(r, tex);
		}
	}
}

void bust_stage_anim_frame(bust_stage_anim *const a, bust_stage const *const st, bust_renderer *const r, int const frame, int const tier)
{
	if ((!a->count && !a->texel_count) || frame < 0 || frame == a->last_frame) {
		return;
	}
	a->last_frame = frame;
	for (int i = 0; i < a->texel_count; i++) {
		bust_texel_move const *const m = &a->texel[i];
		int const f = m->period ? frame % m->period : frame;
		if (f != m->frame) {
			continue;
		}
		u32 const tex = texture_of(st, m->res);
		if (tex) {
			bust_gfx_texture_copy_block(r, tex, m->sx * m->pxscale, m->sy, m->dx * m->pxscale, m->dy,
				m->w * m->pxscale, m->h);
		}
	}
	if (tier >= 2 && a->tier_frame < 0) {
		a->tier_frame = frame;
	}
	for (int c = 0; c < a->count && !a->clut_held; c++) {
		bust_clut_cycler const *const y = &a->cyc[c];
		int t = frame;
		if (y->trigger_tier) {
			if (a->tier_frame < 0) {
				continue;
			}
			t = frame - a->tier_frame;
		}
		t -= y->first + y->after;
		if (t < 0 || y->nsrc == 0) {
			continue;
		}
		int k;
		if (y->step) {
			if (t % y->step != 0) {
				continue;
			}
			k = (t / y->step) % y->nsrc;
		} else {
			/* irregular delays: find the move that starts exactly at t within the cycle */
			int period = 0;
			for (int i = 0; i < y->nsrc; i++) {
				period += y->delta[i];
			}
			if (period <= 0) {
				continue;
			}
			int tt = t % period, acc = 0;
			k = -1;
			for (int i = 0; i < y->nsrc; i++) {
				if (acc == tt) {
					k = i; break;
				}
				acc += y->delta[i];
			}
			if (k < 0) {
				continue;
			}
		}
		int const ri = a->row_of[c][k];
		if (ri < 0) {
			continue;
		}
		u32 const tex = texture_of(st, y->dst_res);
		int const nrows = y->rows ? y->rows : 1;
		if (tex) {
			for (int j = 0; j < nrows; j++) {
				bust_gfx_texture_set_clut_row(r, tex, (u32)(y->dst_row + j), a->rows[ri + j], 16);
			}
		}
	}
}
