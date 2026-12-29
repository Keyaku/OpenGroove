/* chip_rec.h — a fixed-function driver that records, for the tests of a chip that transforms meshes (gfx/ff.h): a mesh
 * draw's triangles with their corners projected in floats as the chip would put them on the frame, and a run's faces as
 * they are given. A test includes it once. */
#ifndef BUST_TESTS_CHIP_REC_H
#define BUST_TESTS_CHIP_REC_H

#include <stdlib.h>
#include <string.h>

#include "../src/gfx/ff.h"

/* A triangle as the chip would put it on the frame, and what it was drawn with. */
typedef struct {
	f32 x[3], y[3];
	u32 colour[3];
	u32 flags;
	bust_ff_state state;
	bool used;
} drawn_tri;

/* A run's face: its three or four corners on the frame, and its state. */
typedef struct {
	f32 x[4], y[4];
	int nverts;
	bust_ff_state state;
	bool used;
} run_face;

typedef struct {
	bust_ff_view view;
	f32 node[3][4];
	f32 joint[BUST_FF_JOINTS][3][4];
	int joints;
	drawn_tri *tri;     /* the test's room for `tri_room` triangles; the ones past it are counted alone */
	int tri_room;
	run_face *face;     /* and for `face_room` runs' faces (none: the runs are not recorded) */
	int face_room;
	int tris, faces, draws, joint_draws, own_draws, masked_draws, blended_draws;
	int corners_most;   /* of an indexed draw: the highest corner named, and one */
	int mems;
} chip_rec;

static void matrix_of(s32 const m[3][4], f32 out[3][4])
{
	for (int r = 0; r < 3; r++) {
		for (int k = 0; k < 4; k++) {
			out[r][k] = (f32)m[r][k] / 4096.0f;
		}
	}
}

static void *rec_mem(void *const self, size_t const bytes)
{
	chip_rec *const c = self;
	c->mems++;
	return calloc(1, bytes);
}

static void rec_mem_free(void *const self, void *const mem)
{
	chip_rec *const c = self;
	c->mems--;
	free(mem);
}

static void rec_view(void *const self, bust_ff_view const *const view)
{
	chip_rec *const c = self;
	c->view = *view;
}

static void rec_node(void *const self, s32 const m[3][4])
{
	chip_rec *const c = self;
	matrix_of(m, c->node);
}

static void rec_joints(void *const self, s32 const (*const node_m)[3][4], u16 const *const node, int const count)
{
	chip_rec *const c = self;
	c->joints = count;
	for (int i = 0; i < count && i < BUST_FF_JOINTS; i++) {
		matrix_of(node_m[node[i]], c->joint[i]);
	}
}

/* A corner's pixel: under the node's matrix, or between the joints' by its weights. */
static void corner_at(chip_rec const *const c, void const *const first, int const i, bool const joints, f32 *const x, f32 *const y, u32 *const colour)
{
	f32 p[3], m[3][4];
	if (joints) {
		bust_ff_jvtx const *const v = (bust_ff_jvtx const *)first + i;
		p[0] = v->x; p[1] = v->y; p[2] = v->z;
		*colour = v->colour;
		memset(m, 0, sizeof m);
		for (int j = 0; j < BUST_FF_JOINTS; j++) {
			for (int r = 0; r < 3; r++) {
				for (int k = 0; k < 4; k++) {
					m[r][k] += c->joint[j][r][k] * ((f32)v->w[j] / (f32)BUST_FF_JOINT_WHOLE);
				}
			}
		}
	} else {
		bust_ff_dvtx const *const v = (bust_ff_dvtx const *)first + i;
		p[0] = v->x; p[1] = v->y; p[2] = v->z;
		*colour = v->colour;
		memcpy(m, c->node, sizeof m);
	}
	f32 e[3];
	for (int r = 0; r < 3; r++) {
		e[r] = m[r][0] * p[0] + m[r][1] * p[1] + m[r][2] * p[2] + m[r][3];
	}
	*x = c->view.cx + c->view.kx * e[0] / e[2];
	*y = c->view.cy + c->view.ky * e[1] / e[2];
}

static void rec_draw(void *const self, bust_ff_state const *const s, void const *const first, u16 const *const index, int const count, u32 const flags)
{
	chip_rec *const c = self;
	c->masked_draws += s->mask;
	c->blended_draws += s->blend != BUST_BLEND_OPAQUE;
	bool const joints = (flags & BUST_FF_MESH_JOINTS) != 0;
	c->draws++;
	c->joint_draws += joints;
	c->own_draws += index == NULL;
	static int const fan[6] = { 0, 1, 2, 0, 2, 3 };
	int const corners = index ? count : count == 4 ? 6 : 3;
	for (int i = 0; i + 2 < corners && c->tris < c->tri_room; i += 3) {
		drawn_tri *const t = &c->tri[c->tris++];
		t->flags = flags;
		t->state = *s;
		t->used = false;
		for (int k = 0; k < 3; k++) {
			int const at = index ? index[i + k] : fan[i + k];
			if (index && at + 1 > c->corners_most) {
				c->corners_most = at + 1;
			}
			corner_at(c, first, at, joints, &t->x[k], &t->y[k], &t->colour[k]);
		}
	}
}

static void rec_begin(void *const self, bust_ff_frame const *const frame)
{
	(void)self; (void)frame;
}

static void rec_run(void *const self, bust_ff_state const *const s, bust_ff_vtx const *v, int const count, u8 const *const nverts, int const faces)
{
	chip_rec *const c = self;
	(void)count;
	for (int i = 0; i < faces; i++) {
		if (c->faces < c->face_room) {
			run_face *const f = &c->face[c->faces++];
			f->nverts = nverts[i];
			f->state = *s;
			f->used = false;
			for (int k = 0; k < nverts[i]; k++) {
				f->x[k] = v[k].x; f->y[k] = v[k].y;
			}
		}
		v += nverts[i];
	}
}

static void rec_end(void *const self)
{
	(void)self;
}

#endif
