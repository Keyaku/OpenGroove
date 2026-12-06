/*
 * a_800156c4_pose.c - pose-tree walkers (0x8001604c-0x800169a8).
 *
 * Range 0x800156c4-0x8001ba88, slice "pose".  Each walker takes a PoseNode (stride 0x100,
 * links +0xe4 sibling / +0xe8 child), the parent's world MATRIX and the accumulated
 * scale vector, and fills node->world (and, for the "lit" variants, node->light and
 * node->view).  Verified against the disassembly; the GTE column scaling is plain
 * fixed-point arithmetic.  Details: .claude/docs/decomp/a_800156c4.md.
 *
 * Family:
 *   root, blended      : pose_root_blend (0x8001604c)      -> pose_children
 *   root, blended, lit : pose_root_blend_lit (0x800164f4)  -> pose_children_lit
 *   children           : pose_children (0x800162a4), pose_children_lit (0x8001677c)
 *   local-matrix tree  : pose_children_local_lit (0x800169a8)
 *   relight only       : pose_relight (0x800163ec)
 */
#include "types.h"

/* ---- globals / callees --------------------------------------------------- */
#define pose_node_counter   MEM8(0x80061300)	/* u8, reset by the root call, ++ per node in pose_children (possibly a debug/visit counter; never read in this range) */
#define light_matrix_ptr    MEM32(0x800693c0)	/* MATRIX * = &StageCtx.light (set by f_8003586c) */
#define view_matrix         ((MATRIX *)(uintptr_t)0x80061410)	/* VIEW, rewritten each frame by camera_matrix_build */

extern void vec_lerp32(const s32 *a, const s32 *b, s32 wa, s32 wb, s32 *out);	/* 0x8004a920: out = (a*wa + b*wb) >> 12 */
extern void gte_node_xform(const MATRIX *m0, const MATRIX *m1, MATRIX *out);	/* 0x8004acc0: libgte CompMatrix, out = m0 * m1 (rotation and translation) */
extern void fn_8004abb0(const MATRIX *m0, const MATRIX *m1, MATRIX *out);	/* libgte MulMatrix0: rotation only, out = m0 * m1 */
extern void fn_8001e17c(MATRIX *dst, const MATRIX *src);			/* CopyMatrix (dst, src) */
extern void matrix_blend_ortho(const MATRIX *a, const MATRIX *b, MATRIX *dst, s32 weight_a, s32 count);	/* 0x80015738 */

#define LIGHT_MATRIX ((const MATRIX *)(uintptr_t)light_matrix_ptr)

/* ---- 0x800168f4 ---------------------------------------------------------- */

/*
 * 0x800168f4 matrix_scale_columns - m[r][c] = (m[r][c] * (s16)scale[c]) >> 12 for the
 * 3x3 rotation, i.e. M * diag(scale).  GTE GPF (sf=1) per column with IR0 = scale[c];
 * the MAC is stored without saturation (truncated to s16).  The translation is untouched.
 */
void matrix_scale_columns(MATRIX *m, const s32 scale[3])
{
	for (int c = 0; c < 3; c++) {
		for (int r = 0; r < 3; r++)
			m->m[r][c] = (s16)(((s32)m->m[r][c] * (s16)scale[c]) >> 12);
	}
}

/* ---- walkers --------------------------------------------------------------- */

/*
 * 0x800162a4 pose_children - non-lit walker.  For each node:
 *   scaled = scale * node->scale >> 12 (passed down to the children);
 *   local->t = node->rest_trans * scale >> 12 (written into the node's local MATRIX);
 *   world = parent * local (CompMatrix); siblings reuse `parent`, children get this world.
 */
void pose_children(PoseNode *node, const MATRIX *parent, const s32 *scale)
{
	s32 scaled[3];
	MATRIX tmp;

	if (node == 0)
		return;
	for (int i = 0; i < 3; i++)
		scaled[i] = scale[i] * node->scale[i] >> 12;
	for (int i = 0; i < 3; i++)
		node->local->t[i] = node->rest_trans[i] * scale[i] >> 12;
	pose_node_counter++;
	gte_node_xform(parent, node->local, &tmp);
	fn_8001e17c(&node->world, &tmp);
	pose_children(node->sibling, parent, scale);
	pose_children(node->child, &tmp, scaled);
}

/*
 * 0x8001677c pose_children_lit - pose_children plus the lit matrices: after world is set,
 * light = LightMatrix * world (rotation only), world's columns are scaled by `scaled`,
 * and view = VIEW * world.  The children are given the UNscaled world (tmp).
 */
void pose_children_lit(PoseNode *node, const MATRIX *parent, const s32 *scale)
{
	s32 scaled[3];
	MATRIX tmp;

	if (node == 0)
		return;
	for (int i = 0; i < 3; i++)
		scaled[i] = scale[i] * node->scale[i] >> 12;
	for (int i = 0; i < 3; i++)
		node->local->t[i] = node->rest_trans[i] * scale[i] >> 12;
	gte_node_xform(parent, node->local, &tmp);
	fn_8001e17c(&node->world, &tmp);
	fn_8004abb0(LIGHT_MATRIX, &tmp, &node->light);
	matrix_scale_columns(&node->world, scaled);
	gte_node_xform(view_matrix, &node->world, &node->view);
	pose_children_lit(node->sibling, parent, scale);
	pose_children_lit(node->child, &tmp, scaled);
}

/*
 * 0x800163ec pose_relight - recompute light and view for an already-posed tree: take the
 * node's existing world matrix, light = LightMatrix * world, scale world's columns, view =
 * VIEW * world.  `parent` is only passed through to siblings (unused here).
 */
void pose_relight(PoseNode *node, const MATRIX *parent, const s32 *scale)
{
	s32 scaled[3];
	MATRIX tmp;

	if (node == 0)
		return;
	for (int i = 0; i < 3; i++)
		scaled[i] = scale[i] * node->scale[i] >> 12;
	fn_8001e17c(&tmp, &node->world);
	fn_8004abb0(LIGHT_MATRIX, &tmp, &node->light);
	matrix_scale_columns(&node->world, scaled);
	gte_node_xform(view_matrix, &node->world, &node->view);
	pose_relight(node->sibling, parent, scale);
	pose_relight(node->child, &tmp, scaled);
}

/*
 * 0x800169a8 pose_children_local_lit - like pose_children_lit but the node's local matrix is
 * used as-is: world = local with t = local.t * scale >> 12, then world = parent * world.
 * (Siblings reuse `parent`.)
 */
void pose_children_local_lit(PoseNode *node, const MATRIX *parent, const s32 *scale)
{
	s32 scaled[3];
	MATRIX tmp;

	if (node == 0)
		return;
	for (int i = 0; i < 3; i++)
		scaled[i] = scale[i] * node->scale[i] >> 12;
	fn_8001e17c(&node->world, node->local);
	for (int i = 0; i < 3; i++)
		node->world.t[i] = node->local->t[i] * scale[i] >> 12;
	gte_node_xform(parent, &node->world, &tmp);
	fn_8001e17c(&node->world, &tmp);
	fn_8004abb0(LIGHT_MATRIX, &tmp, &node->light);
	matrix_scale_columns(&node->world, scaled);
	gte_node_xform(view_matrix, &node->world, &node->view);
	pose_children_local_lit(node->sibling, parent, scale);
	pose_children_local_lit(node->child, &tmp, scaled);
}

/*
 * 0x8001604c pose_root_blend - pose a root node, blending its result with the pose already
 * in `blend` (the previous frame's world matrix for this root).
 *   scaled   = scale * node->scale >> 12
 *   local->t = local->t * scale >> 7      (in place; the root's track translation is the
 *                                           decoded root value / 2, so this is x32/4096 of it)
 *   pos      = parent->t + local->t       (written to pos_out; lerped with the old pos_out when weight < 0x1000)
 *   composite= parent * local
 *   weight < 0x1000: blend = matrix_blend_ortho(composite, blend, weight), and the blend
 *                    translation is lerped composite.t <-> blend.t; else blend = composite
 *   node->world = blend; the tree below is walked with pose_children (siblings with the
 *   original parent, children with `blend`).
 * weight: 0x1000 = 100% the new pose.
 */
void pose_root_blend(PoseNode *node, const MATRIX *parent, const s32 *scale, MATRIX *blend,
		     s32 weight, s32 *pos_out)
{
	s32 scaled[3];
	s32 sum[3];
	MATRIX comp;

	for (int i = 0; i < 3; i++)
		scaled[i] = scale[i] * node->scale[i] >> 12;
	for (int i = 0; i < 3; i++)
		node->local->t[i] = node->local->t[i] * scale[i] >> 7;
	pose_node_counter = 0;
	for (int i = 0; i < 3; i++)
		sum[i] = parent->t[i] + node->local->t[i];
	if (weight < 0x1000)
		vec_lerp32(sum, pos_out, weight, 0x1000 - weight, pos_out);
	else
		for (int i = 0; i < 3; i++)
			pos_out[i] = sum[i];
	gte_node_xform(parent, node->local, &comp);
	if (weight < 0x1000) {
		matrix_blend_ortho(&comp, blend, blend, weight, 1);
		vec_lerp32(comp.t, blend->t, weight, 0x1000 - weight, blend->t);
	} else {
		fn_8001e17c(blend, &comp);
	}
	fn_8001e17c(&node->world, blend);
	pose_children(node->sibling, parent, scale);
	pose_children(node->child, blend, scaled);
}

/*
 * 0x800164f4 pose_root_blend_lit - pose_root_blend with the lit matrices: after
 * node->world = blend, light = LightMatrix * blend, world's columns are scaled by `scaled`,
 * view = VIEW * world, and the tree below is walked with pose_children_lit.
 */
void pose_root_blend_lit(PoseNode *node, const MATRIX *parent, const s32 *scale, MATRIX *blend,
			 s32 weight, s32 *pos_out)
{
	s32 scaled[3];
	s32 sum[3];
	MATRIX comp;

	for (int i = 0; i < 3; i++)
		scaled[i] = scale[i] * node->scale[i] >> 12;
	for (int i = 0; i < 3; i++)
		node->local->t[i] = node->local->t[i] * scale[i] >> 7;
	for (int i = 0; i < 3; i++)
		sum[i] = parent->t[i] + node->local->t[i];
	if (weight < 0x1000)
		vec_lerp32(sum, pos_out, weight, 0x1000 - weight, pos_out);
	else
		for (int i = 0; i < 3; i++)
			pos_out[i] = sum[i];
	gte_node_xform(parent, node->local, &comp);
	if (weight < 0x1000) {
		matrix_blend_ortho(&comp, blend, blend, weight, 1);
		vec_lerp32(comp.t, blend->t, weight, 0x1000 - weight, blend->t);
	} else {
		fn_8001e17c(blend, &comp);
	}
	fn_8001e17c(&node->world, blend);
	fn_8004abb0(LIGHT_MATRIX, blend, &node->light);
	matrix_scale_columns(&node->world, scaled);
	gte_node_xform(view_matrix, &node->world, &node->view);
	pose_children_lit(node->sibling, parent, scale);
	pose_children_lit(node->child, blend, scaled);
}
