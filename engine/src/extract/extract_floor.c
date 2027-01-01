/* extract_floor.c — a stage's floor, from its overlay's own code.
 *
 * The setup function fills a double-buffered grid of POLY_FT4 tiles in the buffer it is handed; the frame function
 * projects their corners on y = 0 and writes the colour. Run with the tagging GTE, the projected corners name their
 * world vertices, so the grid (origin, step, columns along x, rows along z) is read back from the corners; each NCDS the
 * frame pass runs is recorded (its normal and base colour) and leaves a tag in RGB2, so a packet's colour names the call
 * that wrote it. The TIM descriptors are sentinels (CLUT 0x100 + k, tpage k), so a packet's tpage is its TIM and its
 * CLUT, as the setup wrote it, is the TIM's CLUT row. */
#include "extract_floor.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../emu/overlay.h"

enum { NCDS = 0x13 };
#define TAG 0xa00000u
enum {
	MAX_PRIMS = 4096,
	MAX_NCDS = 4096,
};

typedef struct {
	s16 normal[MAX_NCDS][3];
	u32 base[MAX_NCDS];
	int count;
} ncds_log;

static bool ncds_hook(bust_mips *m, u32 const op, void *const user)
{
	if ((op & 63) != NCDS) {
		return false;
	}
	ncds_log *const l = (ncds_log *)user;
	if (l->count < MAX_NCDS) {
		bust_mips_vertex(m, 0, l->normal[l->count]);
		l->base[l->count] = m->c2[6] & 0xffffff;
		l->count++;
	}
	m->c2[20] = m->c2[21] = m->c2[22] = TAG | (u32)(l->count - 1);
	return true;
}

/* packet corner k -> (x side, z side): xy0 (x0, z1), xy1 (x1, z1), xy2 (x0, z0), xy3 (x1, z0) */
static int const PKT_SIDES[4][2] = { { 0, 1 }, { 1, 1 }, { 0, 0 }, { 1, 0 } };

static int cmp_s16(void const *a, void const *const b) { return *(s16 const *)a - *(s16 const *)b; }

/* the sorted distinct values of v[0..n) into out; returns their count */
static int uniq(s16 *const v, int const n, s16 *const out)
{
	qsort(v, (size_t)n, sizeof *v, cmp_s16);
	int k = 0;
	for (int i = 0; i < n; i++) {
		if (!k || out[k - 1] != v[i]) {
			out[k++] = v[i];
		}
	}
	return k;
}

static bool fail(char *const err, size_t const n, char const *const what)
{
	snprintf(err, n, "%s", what);
	return false;
}

/* What a read works in: its memory only while it runs. */
typedef struct {
	ncds_log ncds;
	bust_ovl_prim prims[MAX_PRIMS], setup_prims[MAX_PRIMS];
	u16 setup_clut[MAX_PRIMS];
	s16 world[MAX_PRIMS][4][3];
	bool flat[MAX_PRIMS];
	s16 xs_all[MAX_PRIMS * 4], zs_all[MAX_PRIMS * 4], xs[MAX_PRIMS * 4], zs[MAX_PRIMS * 4];
	int tcol[MAX_PRIMS], trow[MAX_PRIMS];
} floor_work;

/* The floor read back from the overlay's setup and frame passes run on `m`. `w` is zeroed. */
static bool read_floor(floor_work *const w, bust_mips *const m, u8 const *const exe, size_t const exe_size, u8 const *const dbi, size_t const dbi_size, int const stage_id,
	bust_floor_def *const out, char *const err, size_t const err_size)
{
	ncds_log const *const ncds = &w->ncds;
	m->hook = ncds_hook;
	m->hook_user = &w->ncds;
	u32 code_size = 0;
	bust_ovl_prim *const prims = w->prims, *const setup_prims = w->setup_prims;
	u16 *const setup_clut = w->setup_clut;
	s16 (*const world)[4][3] = w->world;
	bool *const flat = w->flat;
	if (!bust_ovl_load(m, exe, exe_size, dbi, dbi_size, BUST_OVL_STAGE_LOAD, &code_size)) {
		return fail(err, err_size, "no overlay");
	}
	/* the floor draw's gate: `lui r, 0x8006; lw r', 0x1474(r)` (the camera's eye y) then, within the prologue, `bltz r'` over
	 * the whole draw (FRIE 0x801e198c, HEAT 0x801e29f4; the real game links no floor tile with the eye below the floor) */
	u32 const eye_y = bust_ra(0x80061474u);   /* the camera's eye y: the edition's address of PAL's 0x80061474 */
	u32 const eye_hi = (eye_y + 0x8000u) >> 16, eye_lo = eye_y & 0xffffu;
	for (u32 a = BUST_OVL_STAGE_LOAD; a + 8 <= BUST_OVL_STAGE_LOAD + code_size && !out->eye_above; a += 4) {
		u32 const lui = bust_mips_r(m, a, 4), lw = bust_mips_r(m, a + 4, 4);
		if ((lui >> 26) != 0x0f || (lui & 0xffff) != eye_hi || (lw >> 26) != 0x23 || (lw & 0xffff) != eye_lo ||
			((lw >> 21) & 31) != ((lui >> 16) & 31)) {
			continue;
		}
		u32 const rt = (lw >> 16) & 31;
		for (int k = 1; k <= 24; k++) {
			u32 const op = bust_mips_r(m, a + 4 + 4 * (u32)k, 4);
			if ((op >> 26) == 1 && ((op >> 16) & 31) == 0 && ((op >> 21) & 31) == rt) {
				out->eye_above = true; break;
			}
		}
	}
	{
		u32 const desc = bust_mips_r(m, bust_ra(BUST_OVL_DESC_TBL + 4u * (u32)stage_id), 4);
		for (u32 k = 0; k < 16; k++) {
			bust_mips_w(m, desc + 0x30 * k + 0x14, 0x100 + k, 2);
			bust_mips_w(m, desc + 0x30 * k + 0x16, k, 2);
		}
		bust_ovl_run const run = { .code_lo = BUST_OVL_STAGE_LOAD, .code_hi = BUST_OVL_STAGE_LOAD + code_size, .max_instructions = 20000000u };
		char const *f = bust_ovl_call(m, &run, bust_mips_r(m, bust_ra(BUST_OVL_SETUP_TBL + 4u * (u32)stage_id), 4), BUST_OVL_BUF);
		if (f) {
			return fail(err, err_size, f);
		}
		/* the CLUTs as the setup wrote them (the frame pass rewrites them on some stages), by packet address */
		int const setup_count = bust_ovl_prims(m, BUST_OVL_BUF, setup_prims, MAX_PRIMS);
		for (int i = 0; i < setup_count; i++) {
			u8 c = setup_prims[i].code & 0xfc;
			setup_clut[i] = c == 0x2c || c == 0x24 ? (u16)bust_mips_r(m, setup_prims[i].addr + 0x0e, 2)
				: c == 0x3c || c == 0x34 ? (u16)bust_mips_r(m, setup_prims[i].addr + 0x12, 2) : 0;
		}
		f = bust_ovl_call(m, &run, bust_mips_r(m, bust_ra(BUST_OVL_FRAME_TBL + 4u * (u32)stage_id), 4),
			bust_mips_r(m, bust_ra(BUST_OVL_STAGE_PTR), 4));
		if (f) {
			return fail(err, err_size, f);
		}
		int const np = bust_ovl_prims(m, BUST_OVL_BUF, prims, MAX_PRIMS);

		/* the floor: the textured quads whose four corners are tagged at y = 0 */
		s16 *const xs_all = w->xs_all, *const zs_all = w->zs_all, *const xs = w->xs, *const zs = w->zs;
		int nall = 0;
		for (int i = 0; i < np; i++) {
			flat[i] = false;
			bool all = true;
			for (int k = 0; k < 4; k++) {
				if (!all) {
					break;
				}
				all = bust_mips_detag(m, bust_mips_r(m, prims[i].addr + 8 + 8 * (u32)k, 4), world[i][k]);
			}
			if (!all) {
				continue;
			}
			flat[i] = world[i][0][1] == 0 && world[i][1][1] == 0 && world[i][2][1] == 0 && world[i][3][1] == 0;
			if (!flat[i]) {
				continue;
			}
			for (int k = 0; k < 4; k++) {
				xs_all[nall] = world[i][k][0]; zs_all[nall] = world[i][k][2]; nall++;
			}
		}
		if (!nall) {
			return fail(err, err_size, "no floor tiles");
		}
		int const nx = uniq(xs_all, nall, xs), nz = uniq(zs_all, nall, zs);
		if (nx < 2 || nz < 2) {
			return fail(err, err_size, "a degenerate grid");
		}
		s16 const step = (s16)(xs[1] - xs[0]);
		for (int i = 1; i < nx; i++) {
			if (xs[i] - xs[i - 1] != step) {
				return fail(err, err_size, "an uneven x step");
			}
		}
		for (int i = 1; i < nz; i++) {
			if (zs[i] - zs[i - 1] != step) {
				return fail(err, err_size, "an uneven z step");
			}
		}
		int const cols = nx - 1, rows = nz - 1, n = cols * rows;
		if (n > BUST_CONTENT_FLOOR_TILES) {
			return fail(err, err_size, "too many tiles");
		}
		/* the grid is row-major in the buffer, double-buffered: index = base + row * cols + col, the copy n on */
		int base = 1 << 30;
		int *const tcol = w->tcol, *const trow = w->trow;
		for (int i = 0; i < np; i++) {
			if (!flat[i]) {
				continue;
			}
			s16 x0 = world[i][0][0], z0 = world[i][0][2];
			for (int k = 1; k < 4; k++) {
				if (world[i][k][0] < x0) {
					x0 = world[i][k][0];
				}
				if (world[i][k][2] < z0) {
					z0 = world[i][k][2];
				}
			}
			tcol[i] = (x0 - xs[0]) / step;
			trow[i] = (z0 - zs[0]) / step;
			int const b = i - (trow[i] * cols + tcol[i]);
			if (b < base) {
				base = b;
			}
		}
		for (int i = 0; i < np; i++) {
			if (!flat[i]) {
				continue;
			}
			int const b = i - (trow[i] * cols + tcol[i]);
			if (b != base && b != base + n) {
				return fail(err, err_size, "a tile out of the grid's order");
			}
		}
		if (base < 0 || base + 2 * n > np) {
			return fail(err, err_size, "the grid overruns the packets");
		}
		int tim = -1;
		bool ncds_colour = false, colour_set = false;
		u32 first_rgb = 0;
		out->cols = (u8)cols;
		out->rows = (u8)rows;
		out->step = step;
		out->x0 = xs[0];
		out->z0 = zs[0];
		if (!bust_floor_def_tiles(out, n)) {
			return fail(err, err_size, "no memory for the tiles");
		}
		memset(out->clut_rows, BUST_CONTENT_FLOOR_SKIP, (size_t)n);
		for (int k = 0; k < n; k++) {
			int const ia = base + k;
			int const iw = flat[ia] ? ia : flat[base + n + k] ? base + n + k : -1;
			if (iw < 0) {
				continue;   /* a tile neither copy draws (the frame pass skips it) */
			}
			u32 const a = prims[ia].addr;
			s16 x0 = world[iw][0][0], z0 = world[iw][0][2];
			for (int c = 1; c < 4; c++) {
				if (world[iw][c][0] < x0) {
					x0 = world[iw][c][0];
				}
				if (world[iw][c][2] < z0) {
					z0 = world[iw][c][2];
				}
			}
			int const col = (x0 - xs[0]) / step, row = (z0 - zs[0]) / step;
			for (int c = 0; c < 4; c++) {
				if ((world[iw][c][0] - x0) / step != PKT_SIDES[c][0] || (world[iw][c][2] - z0) / step != PKT_SIDES[c][1]) {
					return fail(err, err_size, "a tile's corners are not in the packet order");
				}
			}
			int const t = row * cols + col;
			for (int c = 0; c < 4; c++) {
				int const canon = PKT_SIDES[c][0] + 2 * PKT_SIDES[c][1];
				out->uv[8 * t + 2 * canon] = bust_mips_rb(m, a + 0x0c + 8 * (u32)c);
				out->uv[8 * t + 2 * canon + 1] = bust_mips_rb(m, a + 0x0d + 8 * (u32)c);
			}
			int const tp = (int)bust_mips_r(m, a + 0x16, 2);
			int sc = -1;
			for (int q = 0; q < setup_count; q++) {
				if (sc >= 0) {
					break;
				}
				if (setup_prims[q].addr == a) {
					sc = q;
				}
			}
			if (sc < 0) {
				return fail(err, err_size, "a tile the setup did not build");
			}
			int const dv = (int)setup_clut[sc] - 0x100 - tp;
			int const crow = dv >= 0 ? dv / 64 : -((-dv + 63) / 64);   /* floor division */
			if (crow < 0 || crow >= 64) {
				return fail(err, err_size, "a CLUT row out of range");
			}
			if (tim < 0) {
				tim = tp;
			} else if (tim != tp) {
				return fail(err, err_size, "more than one TIM");
			}
			out->clut_rows[t] = (u8)crow;
			/* the tile's word +0x1e, set by the floor build (FRIE 0x801e3424): the frame links the tile at ot + 0x3ffc - 4 x word */
			u32 const word = bust_mips_r(m, a + 0x1e, 2);
			if (word > 0xff) {
				return fail(err, err_size, "a tile's bin word out of range");
			}
			out->bins[t] = (u8)word;
			u32 const rgb = bust_mips_r(m, a + 4, 4) & 0xffffff;
			bool const is_ncds = (rgb & 0xff0000) == TAG && (int)(rgb & 0xffff) < ncds->count;
			s16 nrm[3] = { 0, 0, 0 };
			u32 col_rgb = rgb;
			if (is_ncds) {
				int c = (int)(rgb & 0xffff);
				memcpy(nrm, ncds->normal[c], sizeof nrm);
				col_rgb = ncds->base[c];
			}
			if (!colour_set) {
				colour_set = true;
				ncds_colour = is_ncds;
				first_rgb = col_rgb;
				memcpy(out->normal, nrm, sizeof nrm);
			} else if (is_ncds != ncds_colour || col_rgb != first_rgb || memcmp(nrm, out->normal, sizeof nrm) != 0) {
				return fail(err, err_size, "more than one colour");
			}
		}
		out->rgb[0] = (u8)first_rgb; out->rgb[1] = (u8)(first_rgb >> 8); out->rgb[2] = (u8)(first_rgb >> 16);
		if (tim < 0) {
			return fail(err, err_size, "no drawn tile");
		}
		out->tim = (u8)tim;
		out->colour = ncds_colour ? 1 : 0;
		out->present = true;
		return true;
	}
}

bool bust_extract_floor(u8 const *exe, size_t exe_size, u8 const *dbi, size_t dbi_size, int const stage_id, bust_floor_def *const out,
	char *const err, size_t const err_size)
{
	bust_free(out->uv);
	memset(out, 0, sizeof *out);
	bust_mips m;
	floor_work *const w = bust_calloc(1, sizeof *w);
	if (!w || !bust_mips_init(&m, BUST_GTE_TAG)) {
		bust_free(w); return fail(err, err_size, "no memory");
	}
	bool const ok = read_floor(w, &m, exe, exe_size, dbi, dbi_size, stage_id, out, err, err_size);
	bust_mips_free(&m);
	bust_free(w);
	return ok;
}
