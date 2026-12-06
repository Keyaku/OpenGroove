/* panorama.c — see panorama.h. Addresses are the stage overlays' (ST_SYOW.DFS entry 0 unless noted). */
#include "panorama.h"

#include <math.h>
#include <string.h>

#include "../script/content.h"
#include "../util/math.h"

/* VectorNormal (libgte, EXE 0x8004a710 -> 0x8004a770): s = x^2 + y^2 + z^2 (GTE SQR), n = LZCS(s) & ~1, the
 * mantissa m = s scaled to 24 - n bits (64..255), out = v * table[m - 64] >> ((31 - n) / 2), with the EXE's table at
 * 0x8005c76c = floor(4096 * sqrt(64 / (i + 64))) (all 192 entries checked against the disc). */
static void normal3(s32 v[3])
{
	s32 iv[3];
	for (int k = 0; k < 3; k++) {
		iv[k] = (s16)v[k];   /* the GTE's IR registers */
	}
	s32 const sum = iv[0] * iv[0] + iv[1] * iv[1] + iv[2] * iv[2];
	if (sum <= 0) {
		return;
	}
	int lz = 0;
	while (lz < 32 && !(((u32)sum << lz) & 0x80000000u)) {
		lz++;
	}
	int n = lz & ~1, sh = (31 - n) >> 1;
	s32 const m = n >= 24 ? sum << (n - 24) : sum >> (24 - n);
	s32 const t = (s32)floor(4096.0 * sqrt(64.0 / (f64)m));
	for (int k = 0; k < 3; k++) {
		v[k] = (s32)((s64)iv[k] * t) >> sh;
	}
}

static void cam_point(s16 const rot[3][3], s32 const trans[3], s32 const x, s32 const y, s32 const z, s32 out[3])
{
	for (int i = 0; i < 3; i++) {
		out[i] = (s32)(((s64)rot[i][0] * x + (s64)rot[i][1] * y + (s64)rot[i][2] * z) >> 12) + trans[i];
	}
}

void bust_pano_band_build(s16 const rot[3][3], s32 const trans[3], int const dist, bust_pano_form const form, bust_pano_project const project,
	void *const user, bust_pano_band *const out)
{
	/* The yaw (ratan2(m22, m20), 4096 a turn) scrolls the band by 512 a turn. */
	s32 const a = bust_ratan2(rot[2][2], rot[2][0]);
	s32 const scroll = (-((a + 0x600) & 0xfff) / (form.scroll_div > 0 ? form.scroll_div : 2)) & form.scroll_mask;
	out->gate = -((a + 0x600) & 0xfff);
	/* Three far points: 4 x the horizontal forward, one step right, one step down the world's y. */
	s32 v[3] = { rot[2][0], 0, rot[2][2] };
	normal3(v);
	s16 const p0x = (s16)(v[0] * dist), p0z = (s16)(v[2] * dist);
	s32 c[3];
	f32 s0x, s0y, s1x, s1y, s2x, s2y;
	cam_point(rot, trans, p0x, 0, p0z, c);
	project(c, &s0x, &s0y, user);
	cam_point(rot, trans, (s16)(p0x + rot[0][0]), 0, (s16)(p0z + rot[0][2]), c);
	project(c, &s1x, &s1y, user);
	cam_point(rot, trans, p0x, 0x1000, p0z, c);
	project(c, &s2x, &s2y, user);
	s32 S0x = (s32)floorf(s0x), S0y = (s32)floorf(s0y);
	s32 d1[3] = { (s32)floorf(s1x) - S0x, (s32)floorf(s1y) - S0y, 0 };
	s32 d2[3] = { (s32)floorf(s2x) - S0x, (s32)floorf(s2y) - S0y, 0 };
	normal3(d1);
	normal3(d2);
	S0x = S0x - d2[0] / 64 + d1[0] * scroll / 0xa00;
	S0y = S0y - d2[1] / 64 + d1[1] * scroll / 4096;
	s32 const e1x = S0x + d1[0] / 10, e1y = S0y + d1[1] / 16;
	s32 e2x = S0x + d2[0] / 10, e2y = S0y + d2[1] / 16;
	if (form.tall) {
		e2x = S0x + (d2[0] * 8 / 5) * form.tall / 4096; e2y = S0y + d2[1] * form.tall / 4096;
	}
	s32 const bx = e1x - S0x, by = e1y - S0y;
	s32 const cx = S0x - e2x, cy = S0y - e2y;
	/* The halves i = -4 .. 1 from the base e2 (the band's top edge). */
	out->first = -4;
	for (int k = 0; k < BUST_PANO_SLOTS; k++) {
		int const i = out->first + k;
		bust_pano_half *const h = &out->half[k];
		h->ox = (f32)(s16)(e2x + bx * i);
		h->oy = (f32)(s16)(e2y + by * i);
		h->bx = (f32)bx; h->by = (f32)by;
		h->cx = (f32)cx; h->cy = (f32)cy;
		h->ydiv = form.tall ? form.tall : 0x100;
	}
}

void bust_pano_point(bust_pano_half const *const h, s32 const x, s32 const y, f32 *const sx, f32 *const sy)
{
	s32 const yd = h->ydiv ? h->ydiv : 0x100;
	*sx = h->ox + (f32)(((s32)h->bx * x) / 256) + (f32)(((s32)h->cx * y) / yd);
	*sy = h->oy + (f32)(((s32)h->by * x) / 256) + (f32)(((s32)h->cy * y) / yd);
}

bool bust_pano_half_visible(bust_pano_def const *const d, bust_pano_band const *const band, int k)
{
	/* the yaw window (HAM's): (-((yaw + 0x600) & 0xfff) - step k + base) < span (unsigned) */
	if (!d->yaw_window) {
		return true;
	}
	return (u32)(band->gate - d->yaw_step * k + d->yaw_base) < (u32)d->yaw_span;
}

bool bust_pano_def_for(char const *const code, bust_pano_def *const d)
{
	memset(d, 0, sizeof *d);
	d->dist[0] = 4; d->dist[1] = 3;
	if (!code || !bust_stage_has_module(code, BUST_MOD_PANORAMA)) {
		return false;
	}
	d->layers = (int)bust_stage_module_param(code, BUST_MOD_PANORAMA, "layers", 1);
	s32 v[8];
	int n = bust_stage_module_params(code, BUST_MOD_PANORAMA, "dist", v, 2);
	for (int k = 0; k < n; k++) {
		d->dist[k] = (int)v[k];
	}
	d->form[0] = d->form[1] = BUST_PANO_FORM_DEFAULT;
	n = bust_stage_module_params(code, BUST_MOD_PANORAMA, "band", v, 2);
	for (int k = 0; k < n; k++) {
		d->form[k].tall = v[k];
	}
	d->ntex = bust_stage_module_params(code, BUST_MOD_PANORAMA, "tex", v, 8);
	for (int k = 0; k < d->ntex; k++) {
		d->tex[k].clut_tim = (int)v[k];
	}
	d->wait_lit = bust_stage_module_param(code, BUST_MOD_PANORAMA, "after_wall", 0) != 0;
	d->by_index = bust_stage_module_param(code, BUST_MOD_PANORAMA, "by_index", 0) != 0;
	if (bust_stage_module_params(code, BUST_MOD_PANORAMA, "yaw_window", v, 3) == 3) {
		d->yaw_window = true;
		d->yaw_step = v[0]; d->yaw_base = v[1]; d->yaw_span = v[2];
	}
	return true;
}

