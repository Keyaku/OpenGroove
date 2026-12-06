/* camera.c — the cameras. */
#include "camera.h"

#include <math.h>

/* ── The original's camera ────────────────────────────────────────────────── */

/* The stage's X stretch. The original's value is 6150/4096, its normalised
 * 1.5x, not an exact 1.5 — the difference shows at the screen edge. NTSC-U's is 0x199a/4096 = 1.6 (.claude/docs/decomp/ntsc.md).
 *
 * NTSC-U draws 240 lines with the same projection distance, so its picture, shown as tall as the engine's 256-line frame,
 * is 256/240 = 16/15 larger on both axes (1.6 = 1.5 x 16/15 across): ORIG_Y_ZOOM scales row 1 by that, which keeps
 * NTSC's framing in the engine's frame (an engine-side mapping, not a value of the original's). */
float bust_orig_x_stretch(void) { return BUST_BY_REGION(6150.0f / 4096.0f, 6554.0f / 4096.0f); }
float bust_orig_y_zoom(void) { return BUST_BY_REGION(1.0f, 16.0f / 15.0f); }
#define ORIG_X_STRETCH bust_orig_x_stretch()

/* The look-at basis, shared by both cameras.
 *
 * right = up x fwd, up = fwd x right, and the third row is the forward
 * direction. The translation is -R.eye, so the projection's depth term comes
 * out as fwd . (v - eye).
 *
 * `world_up` is the world's up axis; the two cameras differ in it. */
static void lookat_basis(vec3 const eye, vec3 const target, f32 const roll, vec3 const world_up,
	vec3 *const right, vec3 *const up, vec3 *const fwd)
{
	*fwd = v3_norm(v3_sub(target, eye));
	*right = v3_cross(world_up, *fwd);
	if (v3_len(*right) < 1e-6f) {
		*right = v3_cross(v3(0, 0, 1), *fwd);
	}
	*right = v3_norm(*right);
	*up = v3_norm(v3_cross(*fwd, *right));

	/* Roll: a rotation about the view axis. */
	if (roll != 0.0f) {
		mat4 const r = mat_rotate_ps1(0, 0, (s16)(roll * 4096.0f / 360.0f));
		mat4 v = mat_identity();
		v.m[0][0] = right->x; v.m[0][1] = right->y; v.m[0][2] = right->z;
		v.m[1][0] = up->x;    v.m[1][1] = up->y;    v.m[1][2] = up->z;
		v.m[2][0] = fwd->x;   v.m[2][1] = fwd->y;   v.m[2][2] = fwd->z;
		v = mat_mul(r, v);
		right->x = v.m[0][0]; right->y = v.m[0][1]; right->z = v.m[0][2];
		up->x = v.m[1][0]; up->y = v.m[1][1]; up->z = v.m[1][2];
		fwd->x = v.m[2][0]; fwd->y = v.m[2][1]; fwd->z = v.m[2][2];
	}
}

/* Builds the matrix from a basis and an eye: the rotation's rows, and the
 * eye negated into the translation. */
static mat4 compose(vec3 const *const right, vec3 const *const up, vec3 const *const fwd,
	vec3 const eye)
{
	mat4 m = mat_identity();
	m.m[0][0] = right->x; m.m[0][1] = right->y; m.m[0][2] = right->z;
	m.m[1][0] = up->x;    m.m[1][1] = up->y;    m.m[1][2] = up->z;
	m.m[2][0] = fwd->x;   m.m[2][1] = fwd->y;   m.m[2][2] = fwd->z;
	m.m[0][3] = -(right->x * eye.x + right->y * eye.y + right->z * eye.z);
	m.m[1][3] = -(up->x * eye.x + up->y * eye.y + up->z * eye.z);
	m.m[2][3] = -(fwd->x * eye.x + fwd->y * eye.y + fwd->z * eye.z);
	return m;
}

void bust_camera_gte_view(s32 const eye[3], s32 const target[3], s32 const roll, bust_gte_matrix *const view)
{
	s32 const stretch = BUST_BY_REGION(0x1806, 0x199a);
	s32 const dx = target[0] - eye[0], dy = target[1] - eye[1], dz = target[2] - eye[2];
	s32 const d = bust_square_root0((s32)((u32)dx * (u32)dx + (u32)dz * (u32)dz));
	s16 const ang[3] = { (s16)-bust_ratan2(dy, d), (s16)(0x400 - bust_ratan2(dz, dx)), 0x800 };
	s16 r[3][3];
	bust_rot_matrix_libgte(ang, r);
	bust_rot_matrix_z_apply(roll, r);
	s32 const neg[3] = { -eye[0], -eye[1], -eye[2] };
	bust_apply_matrix_lv(r, neg, view->t);
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			view->r[i][j] = (s16)(i ? r[i][j] : (r[i][j] * stretch) >> 12);
		}
	}
	view->t[0] = (s32)((s64)view->t[0] * stretch / 0x1000);
}

static void orig_build(bust_camera_impl const *const c, bust_camera_placement const *const p,
	mat4 *const view, void *const user)
{
	(void)user;
	if (c->gte) {
		s32 const e[3] = { (s32)lrintf(p->eye.x), (s32)lrintf(p->eye.y), (s32)lrintf(p->eye.z) };
		s32 const t[3] = { (s32)lrintf(p->target.x), (s32)lrintf(p->target.y), (s32)lrintf(p->target.z) };
		bust_gte_matrix g;
		bust_camera_gte_view(e, t, (s32)lrintf(p->roll * 4096.0f / 360.0f), &g);
		*view = bust_gte_to_mat4(&g);
		if (bust_region_is_ntsc()) {
			for (int j = 0; j < 4; j++) {
				view->m[1][j] *= bust_orig_y_zoom();
			}
		}
		return;
	}
	/* The stage is Y-down: its roots sit above the floor, so the world's up
	 * is -Y. */
	vec3 right, up, fwd;
	lookat_basis(p->eye, p->target, p->roll, v3(0, -1, 0), &right, &up, &fwd);
	mat4 m = compose(&right, &up, &fwd, p->eye);
	/* The view matrix carries the stage's X stretch: camera_matrix_build
	 * (0x80016cf4) scales the whole of row 0 (GPF with IR0 = 0x1806) and the
	 * translation's x. */
	for (int j = 0; j < 4; j++) {
		m.m[0][j] *= ORIG_X_STRETCH;
	}
	if (bust_region_is_ntsc()) {
		for (int j = 0; j < 4; j++) {
			m.m[1][j] *= bust_orig_y_zoom();
		}
	}
	*view = m;
}

static void lookat_forward(bust_camera_impl const *const c, bust_camera_placement const *const p,
	vec3 *const out, void *const user)
{
	(void)c; (void)user;
	vec3 right, up, fwd;
	lookat_basis(p->eye, p->target, p->roll, v3(0, -1, 0), &right, &up, &fwd);
	*out = fwd;
}

bust_camera_impl bust_camera_original(void)
{
	bust_camera_impl c;
	c.build = orig_build;
	c.forward = lookat_forward;
	c.destroy = NULL;
	c.user = NULL;
	c.gte = false;
	return c;
}

/* ── The portable look-at ─────────────────────────────────────────────────── */

static void plain_build(bust_camera_impl const *const c, bust_camera_placement const *const p,
	mat4 *const view, void *const user)
{
	(void)c; (void)user;
	/* The same world orientation as the original - the stage is Y-down - but
	 * without the stage's X stretch. A target whose world is Y-up would use
	 * v3(0, 1, 0) here. */
	vec3 right, up, fwd;
	lookat_basis(p->eye, p->target, p->roll, v3(0, -1, 0), &right, &up, &fwd);
	*view = compose(&right, &up, &fwd, p->eye);
}

bust_camera_impl bust_camera_lookat(void)
{
	bust_camera_impl c;
	c.build = plain_build;
	c.forward = lookat_forward;   /* the original's forward: the stretch is not in it */
	c.destroy = NULL;
	c.user = NULL;
	c.gte = false;
	return c;
}

void bust_camera_destroy(bust_camera_impl *const c)
{
	if (!c) {
		return;
	}
	if (c->destroy) {
		c->destroy(c, c->user);
	}
	c->build = NULL;
	c->forward = NULL;
	c->destroy = NULL;
	c->user = NULL;
}
