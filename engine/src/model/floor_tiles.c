/* floor_tiles.c — see floor_tiles.h. */
#include "floor_tiles.h"

#include <string.h>

#include "../script/content.h"

/* The floors are content: computed from the stage overlays by the content extractor and read through the registry. */
bust_floor_table const *bust_floor_tiles_for(char const *const code)
{
	static bust_floor_table views[BUST_STAGES_MAX];
	bust_content const *c = bust_content_get();
	if (!c->loaded || !code) {
		return NULL;
	}
	for (int i = 0; i < c->stage_count; i++) {
		bust_stage_def const *const s = bust_content_stage_def(c, i);
		if (strcmp(code, s->code) || !s->floor.present) {
			continue;
		}
		bust_floor_def const *const f = &s->floor;
		bust_floor_table *const t = &views[i];
		t->code = s->code;
		t->x0 = f->x0; t->z0 = f->z0; t->step = f->step;
		t->cols = f->cols; t->rows = f->rows; t->tim = f->tim;
		t->eye_above = f->eye_above;
		t->colour = f->colour ? BUST_FLOOR_NCDS : BUST_FLOOR_RGB;
		memcpy(t->rgb, f->rgb, 3);
		memcpy(t->normal, f->normal, sizeof t->normal);
		t->uv = f->uv;
		t->clut_rows = f->clut_rows;
		t->bins = f->bins;
		return t;
	}
	return NULL;
}

/* The packet's corner k as (x side, z side): xy0 (x0, z1), xy1 (x1, z1), xy2 (x0, z0), xy3 (x1, z0); the table's
 * corner index is x side + 2 * z side. */
static u8 const pkt_side[4][2] = { { 0, 1 }, { 1, 1 }, { 0, 0 }, { 1, 0 } };

bool bust_floor_quad_at(bust_floor_table const *const t, int const k, u8 const *const rows, int const row_offset, bust_floor_quad *const q)
{
	if (!t || k < 0 || k >= t->cols * t->rows) {
		return false;
	}
	int const row = t->clut_rows[k];
	if (row == BUST_FLOOR_SKIP) {
		return false;
	}
	q->clut_row = rows ? rows[k] : row + row_offset;
	q->bin = t->bins ? t->bins[k] : 0;
	s32 const x0 = t->x0 + (k % t->cols) * t->step, z0 = t->z0 + (k / t->cols) * t->step;
	for (int c = 0; c < 4; c++) {
		int const xs = pkt_side[c][0], zs = pkt_side[c][1], j = xs + 2 * zs;
		q->x[c] = x0 + xs * t->step;
		q->z[c] = z0 + zs * t->step;
		q->u[c] = t->uv[k * 8 + 2 * j];
		q->v[c] = t->uv[k * 8 + 2 * j + 1];
	}
	return true;
}

void bust_floor_colour(bust_floor_table const *const t, bust_light const *const l, u8 rgb[3])
{
	if (t->colour == BUST_FLOOR_RGB || !l) {
		memcpy(rgb, t->rgb, 3);
		return;
	}
	/* The overlay's f_801e182c: NCDS with the light matrix as LLM (the floor has no node rotation). */
	bust_light_ncd(l->dir, l, t->normal[0], t->normal[1], t->normal[2], t->rgb, rgb);
}
