/* projection.c — the projections. */
#include "projection.h"

#include <math.h>
#include <string.h>

/* ── The original's transform ─────────────────────────────────────────────── */

/* The original's screen scale and origin, and the range its screen
 * coordinates saturate to. The parent's .claude/docs/Rendering.md has the
 * derivation. */
/* The screen scale of the engine's own transform path. The stage set and the
 * characters project with H = 384: solving for the scale against the battle
 * RAM's prim coordinates gives a sharp optimum there (43/45 vertices landing
 * exactly on a prim corner at H = 384, against 0/45 at H = 256). */
#define ORIG_H BUST_PROJ_H
enum {
	ORIG_OFX = 256,
	ORIG_OFY = 128,
	ORIG_CLAMP_MIN = -1024,
	ORIG_CLAMP_MAX = 1023,
};

/* The hardware's depth scale. The GTE init at 0x8004a588 sets ZSF3 = 0x155
 * and ZSF4 = 0x100; the perspective divide's 16-bit output is
 * SZ = (SZ3 * ZSF) >> 12, saturated to 0xffff. The ordering table buckets on
 * a sum of two of these, shifted right by 3. */
enum { ORIG_ZSF = 0x155 };

/* The GTE's perspective divide (RTPS/RTPT): n = min(0x1ffff, H / SZ3 * 0x10000),
 * computed by the hardware's Newton-Raphson on the UNR table rather than an
 * exact quotient. unr[i] = max(0, (0x40000 / (i + 0x100) + 1) / 2 - 0x101),
 * i = 0..0x100 (the formula the emulator's table also uses). The divide
 * saturates to 0x1ffff when H >= 2 * SZ3 (SZ3 = 0 included). */
static u8 unr_tab[257];
static int unr_ready;

s32 bust_gte_div(u32 const h, u32 sz3)
{
	if (!unr_ready) {
		for (int i = 0; i <= 0x100; i++) {
			s32 const v = (0x40000 / (i + 0x100) + 1) / 2 - 0x101;
			unr_tab[i] = (u8)(v < 0 ? 0 : v);
		}
		unr_ready = 1;
	}
	sz3 &= 0xffff;
	if (h >= sz3 * 2) {
		return 0x1ffff;
	}
	int z = 0;
	while (!(sz3 & (0x8000u >> z))) {
		z++;   /* count_leading_zeros16 */
	}
	u32 const n = h << z;
	s32 const d = (s32)(sz3 << z);               /* 0x8000..0xffff */
	s32 const u = unr_tab[((d & 0x7fff) + 0x40) >> 7] + 0x101;
	s32 const r = ((0x80 - u * d) >> 8) & 0x1ffff;
	u32 const recip = (u32)((u * r + 0x80) >> 8);
	u64 const res = ((u64)recip * n + 0x8000) >> 16;
	return res > 0x1ffff ? 0x1ffff : (s32)res;
}

static s32 orig_div_at(s32 sz3, s32 const h) { return bust_gte_div((u32)h, (u32)sz3); }


static s32 orig_clamp(s32 const v)
{
	if (v < ORIG_CLAMP_MIN) {
		return ORIG_CLAMP_MIN;
	}
	if (v > ORIG_CLAMP_MAX) {
		return ORIG_CLAMP_MAX;
	}
	return v;
}

/* The matrix multiply, in the original's integer arithmetic: the rotation is
 * s16 (4096 = 1.0) and the translation is in world units. */
/* The matrix in the GTE's integers (the rotation 4096 = 1.0, the translation as it is). */
static void orig_matrix(mat4 const *const world, s32 im[3][4])
{
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 4; j++) {
			im[i][j] = (s32)lrintf(world->m[i][j] * 4096.0f);
		}
	}
}

static inline void orig_mac_im(s32 const im[3][4], vec3 const v, s32 mac[3])
{
	s32 const x = (s32)v.x, y = (s32)v.y, z = (s32)v.z;
	for (int i = 0; i < 3; i++) {
		s64 acc = (s64)im[i][3];
		acc += (s64)im[i][0] * x;
		acc += (s64)im[i][1] * y;
		acc += (s64)im[i][2] * z;
		mac[i] = (s32)(acc >> 12);
	}
}

static void orig_mac(mat4 const *const world, vec3 const v, s32 mac[3])
{
	/* the integer matrix converted once while the vertices share it (a node's corners come in a run; the twelve lrintf a
	 * vertex would be most of the projection). A caller that walks a mesh keeps each node's itself
	 * (bust_projection.matrix / project_im) and skips this compare. */
	static mat4 last;
	static s32 im[3][4];
	static bool have;
	if (!have || memcmp(&last, world, sizeof last) != 0) {
		orig_matrix(world, im);
		last = *world;
		have = true;
	}
	orig_mac_im(im, v, mac);
}

static void orig_finish(bust_projection const *p, s32 const mac[3], s32 sz_floor, bust_projected *out);

s32 bust_projection_sz_im(s32 const im[3][4], vec3 const vertex)
{
	s64 const acc = (s64)im[2][3] + (s64)im[2][0] * (s32)vertex.x + (s64)im[2][1] * (s32)vertex.y + (s64)im[2][2] * (s32)vertex.z;
	s32 const sz3 = (s32)(acc >> 12);
	return sz3 < 0 ? 0 : sz3 > 0xffff ? 0xffff : sz3;
}

static void orig_project(bust_projection const *const p, mat4 const *const world,
	vec3 const vertex, bust_projected *const out, void *const user)
{
	(void)user;
	s32 mac[3];
	orig_mac(world, vertex, mac);
	orig_finish(p, mac, 0, out);
}

static void orig_project_im(bust_projection const *const p, s32 const im[3][4], vec3 const vertex, bust_projected *const out)
{
	s32 mac[3];
	orig_mac_im(im, vertex, mac);
	orig_finish(p, mac, 0, out);
}

/* The GTE's perspective step after the matrix (RTPS from MAC1..3), `sz_floor` the least SZ3 the divide takes: 0 for the
 * engine's own geometry, 1 for an overlay's (overlay_project). */
static void orig_finish(bust_projection const *const p, s32 const mac[3], s32 const sz_floor, bust_projected *const out)
{
	/* The original has no near-plane clip: the tri packer (0x8002fc6c..) only
	 * tests NCLIP's sign. A vertex at or behind the camera relies on the
	 * GTE's saturation: SZ clamps to 0, the divide to 0x1ffff, IR1/IR2 to
	 * s16, and the screen XY to the +-1024 window. */
	s32 sz3 = mac[2];
	out->behind = sz3 < 1;
	out->vz = 0.0f;
	if (sz3 < sz_floor) {
		sz3 = sz_floor;
	}
	if (sz3 > 0xffff) {
		sz3 = 0xffff;   /* SZ3 saturates to 16 bits */
	}
	s32 const div = orig_div_at(sz3, p->h > 0 ? p->h : ORIG_H);
	s32 const ir1 = mac[0] < -0x8000 ? -0x8000 : mac[0] > 0x7fff ? 0x7fff : mac[0];
	s32 const ir2 = mac[1] < -0x8000 ? -0x8000 : mac[1] > 0x7fff ? 0x7fff : mac[1];
	s32 const rx = (s32)((((s64)ORIG_OFX << 16) + (s64)ir1 * div) >> 16);
	s32 const ry = (s32)((((s64)ORIG_OFY << 16) + (s64)ir2 * div) >> 16);
	s32 const px = orig_clamp(rx);
	s32 const py = orig_clamp(ry);
	out->flag_error = ir1 != mac[0] || ir2 != mac[1] || mac[2] < 0 || mac[2] > 0xffff || div == 0x1ffff || px != rx || py != ry;

	out->x = (f32)(px + p->x_shift);
	out->y = (f32)py;
	/* The depth is the hardware's fixed-point SZ: the view-space distance
	 * scaled into 16 bits. A larger value is farther (it is the GTE's SZ), and the ordering
	 * table buckets on a sum of two of them. */
	s64 z = ((s64)sz3 * ORIG_ZSF) >> 12;
	if (z < 0) {
		z = 0;
	}
	if (z > 0xffff) {
		z = 0xffff;
	}
	out->depth = (s32)z;
	out->sz = sz3;
}

bust_projection bust_projection_original(void)
{
	bust_projection p;
	memset(&p, 0, sizeof p);
	p.project = orig_project;
	p.matrix = orig_matrix;
	p.project_im = orig_project_im;
	p.gpu_kind = BUST_MESH_PROJ_INT;
	p.destroy = NULL;
	p.user = NULL;
	p.x_shift = 0;
	p.to_view = NULL;
	p.project_view = NULL;
	p.near = 0.0f;
	return p;
}

/* ── The stage overlay's transform ─────────────────────────────────────────── */

/* The overlays' geometry path: the same GTE arithmetic and H (SetGeomScreen(gte_h), 0x800348a8). */

static void overlay_project(bust_projection const *const p, mat4 const *const world,
	vec3 const vertex, bust_projected *const out, void *const user)
{
	(void)user;
	s32 mac[3];
	orig_mac(world, vertex, mac);
	orig_finish(p, mac, 1, out);
}

bust_projection bust_projection_overlay(void)
{
	bust_projection p;
	memset(&p, 0, sizeof p);
	p.project = overlay_project;
	p.destroy = NULL;
	p.user = NULL;
	p.x_shift = 0;
	p.to_view = NULL;
	p.project_view = NULL;
	p.near = 0.0f;
	return p;
}

/* ── The float projection ─────────────────────────────────────────────────── */

/* The same transform as the original's, without its integer steps. The GTE
 * forms screen = OFX + (mac * H / SZ) with a rounded reciprocal and saturated
 * results; here the multiply, the divide and the position are floats. The
 * depth keeps the hardware's scale (SZ * ZSF / 4096, 16 bits) so a depth
 * buffer and the ordering agree with the original's.
 *
 * The near plane is where the original's divide saturates (SZ <= H / 2). */
typedef struct {
	f32 h;
} enhanced_state;

static enhanced_state const enhanced_mesh = { (f32)ORIG_H };
static enhanced_state const enhanced_overlay_state = { (f32)ORIG_H };

static void enh_to_view(bust_projection const *const p, mat4 const *const world, vec3 const vertex,
	vec3 *const view, void *const user)
{
	(void)p; (void)user;
	*view = mat_transform_point(*world, vertex);
}

/* The depth of a view-space distance, in the hardware's units (SZ * ZSF / 4096, 16 bits). */
static inline f32 enh_depth(f32 sz)
{
	f32 z = sz * (f32)ORIG_ZSF / 4096.0f;
	if (z < 0.0f) {
		z = 0.0f;
	}
	if (z > 65535.0f) {
		z = 65535.0f;
	}
	return z;
}

static void enh_project_view(bust_projection const *const p, vec3 const view, bust_projected *const out,
	void *const user)
{
	enhanced_state const *const st = (enhanced_state const *)user;
	f32 sz = view.z;
	out->behind = sz < p->near;
	if (sz < p->near) {
		sz = p->near;
	}
	f32 const h = p->h > 0 ? (f32)p->h : st->h;
	f32 const k = h / sz;
	out->x = (f32)ORIG_OFX + view.x * k + (f32)p->x_shift;
	out->y = (f32)ORIG_OFY + view.y * k;
	f32 const ux = (f32)ORIG_OFX + view.x * k, uy = out->y;
	out->flag_error = view.z <= h / 2.0f || view.z > 65535.0f || ux < (f32)ORIG_CLAMP_MIN || ux > (f32)ORIG_CLAMP_MAX ||
		uy < (f32)ORIG_CLAMP_MIN || uy > (f32)ORIG_CLAMP_MAX;
	f32 z = enh_depth(sz);
	out->depth = (s32)z;
	out->sz = (s32)(z * 4096.0f / (f32)ORIG_ZSF);
	out->vz = sz;
}

s32 bust_projection_sz_view(bust_projection const *const p, f32 const view_z)
{
	return (s32)(enh_depth(view_z < p->near ? p->near : view_z) * 4096.0f / (f32)ORIG_ZSF);
}

static void enh_project(bust_projection const *const p, mat4 const *const world, vec3 const vertex,
	bust_projected *const out, void *const user)
{
	vec3 vp;
	enh_to_view(p, world, vertex, &vp, user);
	enh_project_view(p, vp, out, user);
}

static bust_projection make_enhanced(enhanced_state const *const st)
{
	bust_projection p;
	memset(&p, 0, sizeof p);
	p.project = enh_project;
	p.destroy = NULL;
	p.user = (void *)st;
	p.x_shift = 0;
	p.to_view = enh_to_view;
	p.project_view = enh_project_view;
	p.gpu_kind = BUST_MESH_PROJ_FLOAT;
	p.near = (f32)ORIG_H / 2.0f;
	return p;
}

bust_projection bust_projection_enhanced(void) { return make_enhanced(&enhanced_mesh); }
bust_projection bust_projection_enhanced_overlay(void)
{
	bust_projection const p = make_enhanced(&enhanced_overlay_state);
	return p;
}

/* ── The portable default ─────────────────────────────────────────────────── */

typedef struct {
	f32 focal;    /* 1 / tan(fov_y / 2), for y, in drawing-space units */
	f32 focal_x;  /* the same for x: a unit is pixel_aspect wide, so more of them */
	f32 near;
	f32 half_w;   /* the screen's half width, in pixels */
	f32 half_h;
	f32 z_scale;  /* the depth scale, so the depth lands in 16 bits */
} persp_state;

static void persp_project(bust_projection const *const p, mat4 const *const world,
	vec3 const vertex, bust_projected *const out, void *const user)
{
	persp_state const *const st = (persp_state const *)user;
	vec3 const vp = mat_transform_point(*world, vertex);

	/* A view-space point in front of the camera has a negative z under the
	 * engine's convention (the camera looks down -Z), so the distance is
	 * -vp.z. */
	f32 dist = -vp.z;
	out->behind = dist < st->near;
	out->flag_error = false;
	out->vz = dist < st->near ? st->near : dist;
	if (dist < st->near) {
		dist = st->near;
	}

	out->x = st->half_w + st->focal_x * vp.x / dist + (f32)p->x_shift;
	out->y = st->half_h - st->focal * vp.y / dist;
	/* The depth is scaled into the same 16-bit range the original's uses, so
	 * both projections order their primitives the same way. */
	f32 z = st->z_scale / dist;
	if (z < 0.0f) {
		z = 0.0f;
	}
	if (z > 65535.0f) {
		z = 65535.0f;
	}
	out->depth = (s32)z;
	out->sz = (s32)(z * 4096.0f / (f32)ORIG_ZSF);
}

static void persp_destroy(bust_projection const *const p, void *const user)
{
	(void)p;
	bust_free(user);
}

bust_projection bust_projection_perspective(f32 const fov_y, f32 const near, int const width,
	int const height)
{
	return bust_projection_perspective_view(fov_y, near, width, height, 1.0f);
}

bust_projection bust_projection_perspective_view(f32 const fov_y, f32 const near, int const width,
	int const height, f32 pixel_aspect)
{
	persp_state *const st = bust_calloc(1, sizeof(persp_state));
	st->focal = (f32)height * 0.5f / tanf(fov_y * 0.5f);
	if (pixel_aspect <= 0.0f) {
		pixel_aspect = 1.0f;
	}
	st->focal_x = st->focal / pixel_aspect;
	st->near = near > 0.0f ? near : 0.01f;
	st->half_w = (f32)width * 0.5f;
	st->half_h = (f32)height * 0.5f;
	/* The same 16-bit depth range the original's uses, so the ordering of
	 * the primitives matches. */
	st->z_scale = 0x155 * 256.0f;

	bust_projection p;
	memset(&p, 0, sizeof p);
	p.project = persp_project;
	p.destroy = persp_destroy;
	p.user = st;
	p.x_shift = 0;
	p.to_view = NULL;
	p.project_view = NULL;
	p.near = 0.0f;
	return p;
}

void bust_projection_destroy(bust_projection *const p)
{
	if (!p) {
		return;
	}
	if (p->destroy) {
		p->destroy(p, p->user);
	}
	p->project = NULL;
	p->destroy = NULL;
	p->user = NULL;
}
