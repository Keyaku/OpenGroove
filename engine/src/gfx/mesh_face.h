/* mesh_face.h — a GPU mesh's face as gfx.c's pool keeps it and the back ends draw it (gpu_draw.h
 * bust_gpu_frame_mesh_faces). */
#ifndef BUST_GFX_MESH_FACE_H
#define BUST_GFX_MESH_FACE_H

#include "../util/bust_a_groove.h"

typedef struct {
	u32 texture, key;   /* the engine texture; the back end's batch key for it */
	u8 blend, mode, nverts;
	bool zgroup, dead;  /* dead: its texture is gone, nothing is drawn */
	bool hull;          /* this frame it is also drawn as a face of its part's outline (gfx.h bust_gfx_set_outline) */
	bool atlas;         /* its texels are the atlas's (an untextured face's too), whatever its batch */
	bool inside;        /* its corners' texels lie inside its texture, or it has none (gpu_draw.h BUST_GPU_INSIDE) */
	bool stored;        /* and its record's place is its view's in the store (gpu_draw.h BUST_GPU_STORED) */
	bool mask;          /* drawn under the console's mask bit (gfx.h bust_mesh_gface.mask) */
	/* the kinds of texel its corners span (texels.h BUST_TEXELS_*: what an ordered frame draws it by), as of its
	 * texture's version + 1 (0: not worked out) */
	u8 texels;
	u8 mesh;            /* the pool's mesh it is a face of */
	s16 row;            /* its palette row (the record's) */
	u32 texels_ver;
} bust_mesh_pface;

#endif
