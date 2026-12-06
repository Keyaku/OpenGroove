/* mesh_gltf.h — a native stage mesh from a .glb (.claude/docs/engine/CONTENT.md "Custom stages").
 *
 * The glTF nodes become the mesh's nodes in depth-first order from the scene's roots (the roots chained by root_link,
 * so root slot k is the k-th root); each keeps its local matrix (translations x `unit`) and gets its rest world. Mesh
 * primitives become native faces in their node's model space (positions x `unit`); a material's base-colour texture maps
 * to the stage TIM `image_tim[image]` with the texture coordinates in its texels, its base colour (x the vertex colours'
 * mean) to the face colour (0x80 = 1.0), BLEND to the average blend, doubleSided to a two-sided face. A node whose name
 * starts with "points" is a data node (type 3): its mesh's vertices are its points (bust.mesh.node_vertices), not faces.
 * glTF's Y-up axes are the engine's model axes (the disc's own model space is Y-up; the view flips Y at render).
 */
#ifndef BUST_MODEL_MESH_GLTF_H
#define BUST_MODEL_MESH_GLTF_H

#include "../format/gltf.h"
#include "model.h"

/* image_tim / image_w / image_h: per glTF image, its stage TIM (-1 none) and size in texels. */
/* The glTF nodes in the order bust_mesh_from_gltf makes them the mesh's (depth first from the scene's roots): up to max
 * into ord; the count. */
int bust_mesh_gltf_order(bust_gltf const *g, int *ord, int max);

bool bust_mesh_from_gltf(bust_mesh *m, bust_gltf const *g, f32 unit, int const *image_tim, int const *image_w, int const *image_h,
	char *err, size_t err_size);

#endif
