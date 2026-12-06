/* projection.h — the pluggable projection.
 *
 * A projection maps a world-space vertex to a screen position and a view
 * depth. The scene is written against this interface, so a different target
 * supplies its own implementation and nothing else changes.
 *
 * What a projection provides:
 *   - a screen position in the renderer's screen space (s16, 0..W-1 / 0..H-1);
 *   - a depth value, used only to sort primitives back-to-front. Larger means
 *     nearer.
 *
 * What a projection may do differently per target: the field of view, the
 * near plane, the aspect correction, whether the divide is exact or
 * approximated, whether the screen coordinates are integers or floating
 * point, and whether the depth is linear, reciprocal, or a value read back
 * from a hardware depth buffer.
 *
 * The renderer never projects: it receives screen coordinates and a depth.
 * So the projection is a scene-level concern, and swapping it touches the
 * scene and nothing else.
 */
#ifndef BUST_GFX_PROJECTION_H
#define BUST_GFX_PROJECTION_H

#include "../gfx/gfx.h"
#include "../util/bust_a_groove.h"
#include "../util/math.h"

/* The GTE's perspective divide: min(0x1ffff, H * 0x10000 / SZ3) as the hardware's
 * UNR Newton-Raphson computes it (0x1ffff when H >= 2 * SZ3). */
s32 bust_gte_div(u32 h, u32 sz3);

/* One projected vertex. */
typedef struct {
	f32 x, y;     /* the screen position, in drawing-space units */
	/* The depth: the distance from the camera, scaled into 16 bits.
	 *
	 * This grows with distance, the way the original's hardware depth does
	 * - a nearer point has a smaller value. The ordering walks the
	 * primitives from the far end to the near one, so the renderer
	 * inverts this to get its sort key.
	 *
	 * Keeping the original's scale and direction means the ordering
	 * table's buckets - which the original derives from a sum of two
	 * vertices' depths - fall out of the same numbers. */
	s32 depth;
	/* the GTE's SZ the depth comes from (a float projection's: its depth in SZ units): the ordering table's buckets sum two of
	 * them, (SZa + SZc) >> 3, three times finer than `depth` (scene.c's sort) */
	s32 sz;
	/* The vertex is at or behind the camera: its x/y are meaningless and a
	 * polygon holding it should be dropped, not drawn smeared. */
	bool behind;
	/* The GTE FLAG's error bit (31) after RotTransPers: an IR1 / IR2 or MAC overflow, SZ3 out of 16 bits, the divide's
	 * overflow (SZ3 <= H / 2) or the screen position outside the +-1024 window. billboard_draw (0x80036030) skips a
	 * sprite whose centre sets it. The float projections set it on the same conditions. */
	bool flag_error;
	/* The view-space distance, for perspective-correct texturing; 0 when the
	 * projection does not provide it (the original's integer one). */
	f32 vz;
} bust_projected;

/* The interface. `user` is the implementation's own state. */
typedef struct bust_projection {
	/* Projects one vertex. `world` is the vertex's world matrix — the
	 * camera and the placement already composed into it. */
	void (*project)(struct bust_projection const *p, mat4 const *world,
		vec3 vertex, bust_projected *out, void *user);

	/* Optional, for a caller that projects many vertices under a few matrices (a mesh's nodes): `matrix` gives a world
	 * matrix in the implementation's integers once, and `project_im` projects a vertex under it, with `project`'s result
	 * exactly. NULL when the implementation has no such form. */
	void (*matrix)(mat4 const *world, s32 im[3][4]);
	void (*project_im)(struct bust_projection const *p, s32 const im[3][4], vec3 vertex, bust_projected *out);

	/* Releases the implementation's state. May be NULL. */
	void (*destroy)(struct bust_projection const *p, void *user);

	/* The implementation's own state, passed back to every call. */
	void *user;

	/* The view-space path, for projections that keep sub-pixel positions in
	 * floating point. When both are set the scene transforms each vertex to
	 * view space itself, cuts polygons against the plane z = `near` (clip.h),
	 * and projects the survivors, because without the original's integer
	 * saturation a vertex behind the camera has no meaningful position. A
	 * projection that leaves them NULL is called through `project` alone.
	 *
	 * `to_view` is the matrix multiply; `project_view` takes a view-space
	 * point (z forward) and gives the screen position and depth. */
	void (*to_view)(struct bust_projection const *p, mat4 const *world,
		vec3 vertex, vec3 *view, void *user);
	void (*project_view)(struct bust_projection const *p, vec3 view,
		bust_projected *out, void *user);
	f32 near;

	/* Added to every projected x, in the drawing space's units. A view wider
	 * than the console's 512 units keeps the picture's centre in the middle
	 * of the screen by shifting by half the extra width. Applied after the
	 * original's saturation clamp, which is the console's own. */
	int x_shift;

	/* The GTE's projection distance H for this frame (the original's `gte_h` `0x80077538`: 0x180 by default, a camera-path
	 * section's `flags & 0xfff` while it plays, passed to SetGeomScreen every frame). 0 = the implementation's default. The
	 * original's and the enhanced projections honour it; the free perspective one ignores it. */
	int h;

	/* The form a vertex shader does this projection in (gfx.h, the GPU meshes): BUST_MESH_PROJ_NONE when there is none (the
	 * caller projects on the CPU), _INT the original's integer transform, _FLOAT the float one. */
	int gpu_kind;
} bust_projection;

/* The original's default screen scale (bust_projection.h 0 stands for it). */
enum { BUST_PROJ_H = 384 };

/* What the two GPU-capable projections give a vertex for the ordering table, exactly as `project` / `project_view` do:
 * the SZ of a vertex under the integer matrix `im` (bust_projection.matrix), and of a view-space distance. */
s32 bust_projection_sz_im(s32 const im[3][4], vec3 vertex);
s32 bust_projection_sz_view(bust_projection const *p, f32 view_z);

/* The portable default: a perspective divide with a fixed field of view.
 * This makes no assumption about the original's integer arithmetic, so it is
 * the one to use when targeting something else.
 *
 * `fov_y` is the vertical field of view in radians and `near` the distance
 * at which the depth is 1. The screen origin is the centre of the display
 * and +Y runs down.
 *
 * The returned projection owns memory; release it with
 * bust_projection_destroy. */
bust_projection bust_projection_perspective(f32 fov_y, f32 near, int width,
	int height);

/* The same, for a drawing space whose units are not square: `pixel_aspect` is
 * a unit's width over its height (2/3 for the console's 512x256 shown at
 * 4:3), so the picture keeps its proportions once the renderer scales the
 * space onto the framebuffer. */
bust_projection bust_projection_perspective_view(f32 fov_y, f32 near, int width,
	int height, f32 pixel_aspect);

/* The projection that reproduces the original's mesh transform exactly: an
 * integer matrix multiply, a reciprocal divide, and a 12-bit saturation clamp.
 * The screen scale is H = 384, solved against the battle RAM's prim
 * coordinates. See the parent repo's .claude/docs/Rendering.md.
 *
 * The matrices it consumes carry their rotation as s16 (4096 = 1.0) and their
 * translation in world units — the same convention the engine's own matrices
 * use. It needs no allocated state. */
bust_projection bust_projection_original(void);

/* The stage overlay's own transform, used for the floor and the sky. It is
 * the same arithmetic at a different screen scale (H = 256), because the
 * overlay draws the environment through its own geometry path.
 *
 * The floor's and the sky's geometry is built for this path, so anything
 * drawn in the environment space should use it. */
bust_projection bust_projection_overlay(void);

/* The original's transform and screen scale (H = 384 for the meshes), in
 * floating point and with no saturation: positions keep their sub-pixel part
 * and the scene clips at the near plane. At the console's resolution it lands
 * within a fraction of a pixel of `bust_projection_original`, which rounds
 * each vertex to a whole pixel the way the GTE does; at a higher resolution
 * that rounding is what shows as the console's vertex snapping. */
bust_projection bust_projection_enhanced(void);

/* The same at the overlay's screen scale (H = 256), for the floor and sky. */
bust_projection bust_projection_enhanced_overlay(void);

/* Releases a projection's state, if it has any. */
void bust_projection_destroy(bust_projection *p);

#endif
