/* stage_geometry.h — a stage's mesh built by Lua (.claude/docs/engine/STAGES.md "Geometry").
 *
 * A stage definition's `geometry` function (script/custom_stage.h) is called with the `bust` table and returns
 *
 *   { nodes = { { name = "floor", parent = 0, t = { x, y, z }, r = { rx, ry, rz }, points = { { x, y, z }, ... } }, ... },
 *     faces = { { node = 1, { x, y, z }, { x, y, z }, { x, y, z } [, { x, y, z }], rgb = { r, g, b } | colours = { per corner },
 *                 normal = { x, y, z } | normals = { per corner }, image = k, uv = { { u, v }, ... }, blend = "average" |
 *                 "add" | "sub" | "quarter", double = true, floor = true, lit = false }, ... } }
 *
 * in engine model units, Y up (the view flips it), a node's `parent` its 1-based index in `nodes` (0 or none: a root; the
 * roots chained in order, root slot k the k-th), `r` RotMatrix eulers in 4096ths of a turn; a node with `points` is a data
 * node (bust.mesh.node_vertices, the markers). A face is a triangle or a quad (split 0-1-2, 0-2-3) whose corners run
 * counter-clockwise seen from its front, as glTF's; `double` draws both sides. Colours are 0..255, 128 the neutral under an
 * image; a face with `normal`(s) and not `lit = false` is lit by the stage's light 0 (its colours the base the light
 * scales), else drawn as given. `image` is the definition's `images` entry (1-based), `uv` its coordinates 0..1 per corner.
 * `floor` faces are drawn at the floor's depth, behind the dancers, the shadows and everything else but the sky.
 */
#ifndef BUST_SCRIPT_STAGE_GEOMETRY_H
#define BUST_SCRIPT_STAGE_GEOMETRY_H

#include "../model/model.h"

/* Builds stage `code`'s mesh from its definition's geometry. image_tim / w / h: per definition image (0-based), its stage
 * TIM and size (-1: not loaded). False with a message when the function fails or returns a malformed table. */
bool bust_stage_geometry_build(char const *code, bust_mesh *m, int const *image_tim, int const *image_w, int const *image_h,
	int image_count, char *err, size_t err_size);

#endif
