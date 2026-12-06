/* camera.h — the pluggable camera.
 *
 * A camera turns a placement (a position and a look-at target) into the
 * matrix the projection consumes. It is an interface for the same reason the
 * projection is: the orientation conventions belong to the stage, not to the
 * engine, and a different target has its own.
 *
 * A camera provides:
 *   - a view matrix, mapping a world point to the space the projection reads;
 *   - the forward direction, which the scene needs for the sky's scroll and
 *     for anything else that depends on where the camera is looking.
 *
 * The distinction between the two matrices the original keeps — a camera
 * matrix and a view matrix — is one implementation's business, not the
 * interface's. An implementation that needs only one matrix returns the same
 * one for both.
 */
#ifndef BUST_APP_CAMERA_H
#define BUST_APP_CAMERA_H

#include "../game/region.h"
#include "../util/bust_a_groove.h"
#include "../util/math.h"

/* Where the camera is and what it is looking at. */
typedef struct {
	vec3 eye;
	vec3 target;
	f32 roll;      /* a rotation about the view axis */
} bust_camera_placement;

/* The interface. `user` is the implementation's own state. */
typedef struct bust_camera_impl {
	/* Builds the view matrix for a placement. */
	void (*build)(struct bust_camera_impl const *c,
		bust_camera_placement const *p, mat4 *view, void *user);

	/* The forward direction, in world space, for the given placement. */
	void (*forward)(struct bust_camera_impl const *c,
		bust_camera_placement const *p, vec3 *out, void *user);

	/* Releases the implementation's state. May be NULL. */
	void (*destroy)(struct bust_camera_impl const *c, void *user);

	void *user;
	/* the original's camera: its integer builder (camera_matrix_build), set under the ORIGINAL projection */
	bool gte;
} bust_camera_impl;

/* The original's camera: a look-at in a Y-down world, with the stage's 1.5x X
 * stretch folded into the view matrix and the eye negated into the
 * translation. See the parent repo's .claude/docs/Rendering.md. */
bust_camera_impl bust_camera_original(void);

/* A plain look-at in the same world orientation as the original, but with
 * no stage-specific stretch. The portable default for a target that is not
 * the original. */
bust_camera_impl bust_camera_lookat(void);

/* Releases a camera's state, if it has any. */
void bust_camera_destroy(bust_camera_impl *c);

/* The original camera's X stretch (1.5015 PAL, 1.6 NTSC-U) and the Y zoom that keeps NTSC-U's 240-line framing in the
 * engine's 256-line frame (1 on PAL, 16/15 on NTSC-U); the view matrix carries both. */
float bust_orig_x_stretch(void);
/* camera_matrix_build (0x80016cf4) in the original's integers: the look-at angles (camera_angles_update 0x80016c3c:
 * {-ratan2(dy, SquareRoot0(dx^2 + dz^2)), 0x400 - ratan2(dz, dx), 0x800}), libgte's RotMatrix of them, the roll
 * (4096 a turn), T = ApplyMatrixLV(R, -eye), then row 0 and T.x times the X stretch (>> 12; T.x / 4096 towards zero). */
void bust_camera_gte_view(s32 const eye[3], s32 const target[3], s32 roll, bust_gte_matrix *view);
float bust_orig_y_zoom(void);

#endif
