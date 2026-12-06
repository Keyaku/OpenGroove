/* stage.h — stage scene data: mesh, textures, camera path, floor/sky.
 *
 * Stage container (STAGEE/ST_<CODE>.DFS), entries in DFS order:
 *   0        DBI_W3  sound bank
 *   1        SEDT    stage audio (VAB banks)
 *   2..N-3  TIM     stage texture atlases (4bpp 256x256, multi-row CLUT)
 *   N-2      walker/mesh entry (u32 node_count + directory + command stream)
 *   N-1      camera-path bin (sectioned spline)
 *
 * The mesh entry is the SAME node/walker container as the character entry0.
 *
 * Per-face material flags (the textured prim's flag u16):
 *   b0 (bits 0-4)  = TIM index within the stage's TIM list
 *   b1 (bits 8-15) = CLUT row within that TIM
 *   bits 5-7       = blend mode: 0 = opaque, m >= 1 = semi-transparent with
 *                    GPU ABR = m - 1 (0 avg, 1 additive, 2 subtractive, 3 B+F/4)
 *
 * Camera-path bin: sections `{u32 size}{u16 count}{u16 flags}` + `count`
 * records of 12 bytes ({eye xyz, target xyz}) or 14 (with a trailing s16
 * roll), terminated by a u32 0. Flags bit 0x4000 is always set; 0x8000
 * selects the 14-byte stride.
 */
#ifndef BUST_MODEL_STAGE_H
#define BUST_MODEL_STAGE_H

#include "../format/assets.h"
#include "../format/formats.h"
#include "floor_tables.h"
#include "model.h"

enum {
	BUST_MAX_STAGE_TIM = 32,   /* the face flag's b0 & 0x1f; a custom stage appends its images after the disc's TIMs */
	BUST_MAX_CAM_SECTIONS = 24,
	BUST_FLOOR_GRID = 26,
	BUST_MAX_CAM_RECORDS = 512,
};

typedef struct {
	s16 eye[3];
	s16 target[3];
	s16 roll;
	bool has_roll;
} bust_cam_record;

typedef struct {
	u16 flags;
	u32 record_count;
	bust_cam_record records[BUST_MAX_CAM_RECORDS];
} bust_cam_section;

/* The camera's playback.
 *
 * The original drives the path with a phase accumulator scaled by
 * (record_count - 1), and advances it by a rate every tick. The rate is the
 * section's flags' low twelve bits, and 0 means the default 0x180.
 *
 * The phase is a 12-bit fraction over the records, so the whole path takes
 * (record_count - 1) * 0x1000 ticks to run. */
enum {
	BUST_CAM_DEFAULT_RATE = 0x180,
	BUST_CAM_PHASE_BITS = 12,
	BUST_CAM_PHASE_ONE = 1 << BUST_CAM_PHASE_BITS,
};

typedef struct {
	u32 count;
	bust_cam_section sections[BUST_MAX_CAM_SECTIONS];
} bust_cam_path;

/* A texture of the stage's archive. */
typedef struct {
	u32 res_index;      /* the archive entry index of the texture */
	u8 px_per_hw;       /* texture pixels in a VRAM halfword: 4 (4-bit), 2 (8-bit), 1 (16-bit); 0 without an image */
} bust_stage_tim;

typedef struct {
	bust_archive *archive;   /* the stage's archive (owned by the assets) */
	u8 const *mesh_data;
	u32 mesh_size;
	bust_mesh mesh;

	/* TIM list in DFS order; index = the face flag's b0 field. */
	int tim_count;
	bust_stage_tim tims[BUST_MAX_STAGE_TIM];
	/* Renderer texture ids, parallel to `tims` (0 = not uploaded). */
	u32 tim_texture[BUST_MAX_STAGE_TIM];
	/* Each TIM's texture-page-relative UV origin (stage.c tim_uv0): the mesh UVs minus it address the TIM's texture. */
	s16 tim_uv0[BUST_MAX_STAGE_TIM][2];

	bust_cam_path cam;
	bool has_cam;
	u8 const *cam_raw;       /* the camera bin's bytes (a block list of path sections), for the camera director */
	u8 *cam_owned;           /* a custom stage's own camera bin (cam_raw points at it), freed with the stage */
	u32 cam_raw_size;

	/* The floor: a flat y=0 plane drawn as a grid of textured quads, built
	 * by the stage overlay at runtime (there is no floor geometry on disc;
	 * the tiles are `floor_tiles`, model/floor_tables.h). `step` is the tile
	 * size in world units, `extent` the half-span of the longer side, and
	 * `tim` the index of the terrain TIM. */
	int floor_step;
	int floor_extent;
	int floor_tim;      /* the terrain page */
	int floor_row;     /* added to every tile's CLUT row (0; PINK's frame code swaps it to 10 and back) */
	int floor_grid;

	/* The floor's tiles (model/floor_tables.h), or NULL when the stage has none. */
	bust_floor_table const *floor_tiles;
	/* The TIM the floor draws: the tiles' own, or custom image k for a tiles' tim of -1 - k (a custom stage's images start
	 * at custom_tim0, after the disc's TIMs); -1 none. */
	int floor_tex_tim;
	int floor_sort;     /* -1: the floor in the far bins, each tile at 4095 - its word (+0x1e); else each tile at its own (SZ >> 2) - 0x60 + floor_sort bins */
	int custom_tim0;
	/* Per-tile CLUT rows (grid row-major: rows along z, columns along x), or NULL for `floor_row` everywhere (HIRO's
	 * disco floor writes them every frame, scripts/stages/pattern_floor.lua). */
	u8 const *floor_rows;
	/* A .glb stage's animation (app/custom_stage.c, .claude/docs/engine/STAGES.md "Animated sets"): every node's local matrix
	 * (engine units) at `keys` keys `fps` apart, keys x node_count, looping over `duration` seconds; NULL none. */
	struct { mat4 *local; int keys, nodes; f32 fps, duration; } clip;
} bust_stage;

bool bust_stage_load(bust_stage *s, bust_archive *archive);
void bust_stage_free(bust_stage *s);
/* The stage's face texturing for bust_mesh_faces: its TIM list, their texture ids and UV origins. */
void bust_stage_face_texmap(bust_stage const *s, bust_face_texmap *tm);

/* Sets the floor parameters for a stage code. Returns false for a code with
 * no known floor. */
bool bust_stage_floor_params(char const *code, int *step, int *extent, int *tim,
	int *row);

/* Parses a camera-path bin. Returns the number of sections, 0 on failure. */
int bust_cam_parse(bust_cam_path *cam, u8 const *data, size_t size);

/* Samples the camera path at normalised phase `t` in [0,1).
 * The engine LERPs record k -> k+1 with a 12-bit fraction; `t` is mapped
 * onto the section's record count the same way. Writes the eye, target and
 * roll. Returns false when there is no path. */
bool bust_cam_sample(bust_cam_path const *cam, int section, f32 t,
	vec3 *eye, vec3 *target, f32 *roll);

/* The camera's playhead: the phase accumulator and the section it is on.
 *
 * The original advances the phase by the section's rate every tick and
 * moves to the next section when the phase runs out. */
typedef struct {
	u32 phase;    /* the 12-bit fraction within the section */
	int section;  /* the section being played */
} bust_cam_playhead;

/* Starts the playhead on a section. */
void bust_cam_playhead_start(bust_cam_playhead *p, int section);

/* Advances the playhead by one tick. Returns true when the section
 * changed. */
bool bust_cam_playhead_advance(bust_cam_playhead *p, bust_cam_path const *cam);

/* Samples the path at the playhead's phase. */
bool bust_cam_playhead_sample(bust_cam_playhead const *p, bust_cam_path const *cam,
	vec3 *eye, vec3 *target, f32 *roll);

#endif
