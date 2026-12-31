/* scene.h — scene assembly: turns a stage + characters into drawable
 * primitives for the renderer.
 *
 * Spaces and conventions (from the engine's RE):
 *   - Model space: the disc's own units (character meshes are ~±8000).
 *   - The engine seeds each independent root with a static placement
 *     (identity rotation, translation x 0.375) — see model.c.
 *   - Player placement: P = stage_pos * yaw * diag(1.5*s, -s, -s) with
 *     s ~= 131/4096. The 1.5x pre-stretch on X and the Y/Z sign flip are
 *     the PS1's +Y-down to +Y-up conversion.
 *   - The camera matrix is built from an eye and a target (TR = -C).
 */
#ifndef BUST_APP_SCENE_H
#define BUST_APP_SCENE_H

#include "../gfx/gfx.h"
#include "../model/light.h"
#include "../model/model.h"
#include "../model/panorama.h"
#include "../model/shadow_nodes.h"
#include "../model/stage.h"
#include "camera.h"
#include "projection.h"

enum { BUST_MAX_PLAYERS = 2 };

/* A node pose a stage script asks for. HINGE: the node turns by RotMatrix(rot) about its own origin, under its parent's
 * world (`parent`, -1 the mesh's parent): parent x T(t) R T(-t) x local, t the local translation. TURN_Y: the node's rest
 * world turns about the world's y axis by rot[1] (4096 a turn), its translation by the overlay's integer rotation. SET: the
 * node's world is RotMatrix(rot) x diag(scale / scale_div) x its rest linear part, at translation t. SPIN: RotMatrix(rot) x
 * the rest linear part at the rest translation. SUBTREE: the node and its subtree take pose_mats[scale_div] x their rest.
 * UNDER: the node's local (its rotation replaced by RotMatrix(rot) when scale_div is 1) under node `parent`'s (-1: its own
 * parent's) world as an earlier pose of this frame set it, else the parent's rest world. */
enum { BUST_POSE_HINGE = 1, BUST_POSE_TURN_Y, BUST_POSE_SET, BUST_POSE_WORLD, BUST_POSE_HIDE, BUST_POSE_SPIN, BUST_POSE_SUBTREE,
	BUST_POSE_UNDER };
enum {
	BUST_POSE_OPS = 96,
	BUST_SCENE_LAYERS = 4,   /* a stage's layers (data/stages [layer]) */
	BUST_POSE_MATS = 32,   /* WORLD: the node's world is pose_mats[scale_div] (a clip's pose, computed at the frame); HIDE */
};
typedef struct { u8 kind; s16 node, parent; s16 rot[3]; s32 t[3], scale[3], scale_div; } bust_pose_op;

/* The turn about y of a rest point: the rotation (lround(4096 sin), as the overlays' tables) with the point rotated in
 * integers ((c x + s z) >> 12, (-s x + c z) >> 12). */
mat4 bust_scene_turn_y(u16 angle, vec3 rest);
/* SMOOTH STAGE MOTION: a stage node's world drawn a part `w` of the way from `a` to `b`, a rigid turn along its screw (its
 * arc), any other change element by element; false for a jump over 2000 units without a turn (a spawn, drawn as it is). */
bool bust_scene_stage_node_between(mat4 const *a, mat4 const *b, f32 w, mat4 *out);
/* Whether two node worlds are one pose: equal within the round-off a world picks up when it is taken back out of a view
 * matrix (a translation within 0.05 units, a linear part within 1e-5). */
bool bust_scene_world_same(mat4 const *a, mat4 const *b);

enum { BUST_ACTOR_GLTF_TEX = 16, BUST_ACTOR_CUES = 8 };

typedef struct {
	char code[8];
	int scale;                /* the placement scale (A_SCALE), 0 = the char scale */
	bool no_shadow;           /* the stage's rule leaves this body without a shadow (stage 11: all but the special dancer) */
	bust_mesh mesh;
	bust_anim anim;
	s8 const *node_map;
	int node_map_count;
	u32 texture;              /* renderer texture id of the body atlas */
	u32 texture2;             /* the second TIM (the atlas entry + 1): the faces of material 1 */
	u32 texture3;             /* the third TIM (the atlas entry + 2), loaded when faces name material 2 (HIRO's costume B) */
	/* a glTF body (model/dancer_gltf.h): its images as textures, by the faces' tim index */
	u32 gltf_tex[BUST_ACTOR_GLTF_TEX];
	int gltf_tex_count;
	/* a glTF body's morph target weights as posed (bust_actor_apply_pose), and whether they are (the crossfade's previous) */
	f32 morph[BUST_MAX_MORPHS];
	bool morph_valid;
	/* Live pose: per-node world matrix and the per-node euler that the
	 * current clip applies. */
	mat4 pose[BUST_MAX_NODES];
	s16 euler[BUST_MAX_NODES][3];
	bool posed;
	int clip;        /* the clip being played, or -1 for the rest pose */
	int keyframe;
	/* The last pose's pure rotations, kept for the crossfade (A_OUT_MATS in the original). */
	mat4 rot_out[BUST_MAX_NODES];
	bool rot_valid;
	/* The crossfade's clock: the original blends the sampled pose into its last output once a game frame (2 ticks). A
	 * caller that poses more often (every drawn frame) sets blend_clock and the battle's tick in blend_tick: every call of a
	 * game frame blends against the output the previous game frame left (rot_base, morph_base), taken when the frame
	 * changes. Off: each call blends against the last call's output. */
	bool blend_clock;
	/* blend_per_tick (the smooth presets, all but ORIGINAL): the base is taken every tick and the weight is the per-tick
	 * root of the game frame's, 1 - sqrt(1 - w), so two ticks converge as one game frame of the original's without its
	 * 25 Hz steps */
	bool blend_per_tick;
	u32 blend_tick, blend_frame;
	bool base_valid;
	/* Drawing between ticks (draw_sub 0..1, blend_clock callers; 0: none): the clip's sample at the draw's time (draw_f0,
	 * draw_f1, draw_frac) is what is drawn, crossfaded from the tick's output (rot_out, which stays the tick's for the next
	 * tick's crossfade) by 1 - (1 - w)^sub, which reaches the next tick's output as sub reaches 1. Reset by each call. */
	f32 draw_sub;
	int draw_f0, draw_f1;
	f32 draw_frac;
	/* the tick's output kept for the tick's other draws: its game frame, clip sample and weight, and whether there was an
	 * output before it */
	bool tk_valid, tk_had_out;
	u32 tk_frame;
	int tk_clip, tk_f0, tk_f1, tk_blend;
	f32 tk_frac;
	mat4 rot_base[BUST_MAX_NODES];
	f32 morph_base[BUST_MAX_MORPHS];
	/* The alternate body parts (model/hand_swaps.h): hand_alt[parent] is the second-root node the clip's events put in place
	 * of the parent's default child, 0 for the default; ev_clip / ev_frame the playhead the events were last run to. */
	u8 hand_alt[BUST_MAX_NODES];
	/* the shadow pieces' body nodes (model/shadow_nodes.h): the dancer's list, rewritten by the same events */
	u8 shadow_list[BUST_SHADOW_PIECES];
	int shadow_count;
	int ev_clip;
	f32 ev_frame;
	/* the clip sound events (type 2) crossed since the battle last played them */
	u16 cues[BUST_ACTOR_CUES];
	int cue_count;
	/* the clip's type-0x10 events (char_event_b: the attacks) crossed since the battle last ran them */
	u16 attacks[4];
	int attack_count;
	/* the clip's hand commands (type 1) crossed since the battle last ran them (the overlays' own flags: 0x514..0x517) */
	u16 hand_cmds[8];
	int hand_cmd_count;
	/* the dancer's prop (dancers 3, 7, 9, 13: the model file's entry 2, a root chain the loader builds; 0x800693d8 /
	 * 0x800693e0), drawn while prop_on, posed like 0x800169a8: the parent prop_rot + prop_pos, the scale prop_scale (4096 = 1) */
	bust_mesh prop;
	bool prop_on;
	/* the attacks' deformation of this dancer (CharStruct + 0x43b0, its z scale in the char scale's unit, and + 0x43e8, the
	 * Y squash, 4096 = 1: the world's y and ty scaled, 0x80031094), while `deformed` */
	bool deformed;
	s32 scale_z, squash;
	/* the port's ground rule: world units the placement lowers the dancer by (bust_actor_ground_drop) */
	f32 ground_drop;
	/* nodes whose local rotation an overlay replaces with RotMatrixX(angle) x RotMatrix(rest euler) (STRI's 17 / 21) */
	/* the rig (content.h bust_rig_node): the live node tree the overlay's hand commands rewrite, while rig_on; the nodes it
	 * does not reach from node 0 are not drawn (rig_hide, after each pose) */
	/* the placement the next pose is taken under (world = place x pose), for the components that work in world space;
	 * the dangling pieces' tips (world) and the wind */
	mat4 place;
	bool place_valid;
	f32 dangle_tip[6][3], dangle_vel[6][3];
	f32 dangle_yaw;               /* TAIL: node 0's first yaw; SPRING: the lean node's last yaw (4096 a turn) */
	int dangle_lean;              /* SPRING: the lean counter 0..6 */
	bool dangle_valid;
	bool dangle_wind;
	u32 dangle_ticks;             /* the overlay frame counter for the wind's sway (0x80077534) */
	u32 dangle_frame, dangle_last;   /* the game frame of this pose and of the last tip step (the tips move once a frame) */
	vec3 dangle_aim[6][2];        /* each piece's aim (y, x) at its frame's step: the frame's other draws re-apply it */
	bool dangle_aimed[6];
	/* drawn between ticks: the aims of the step before, and how far the drawn time is from it to this step's (0..1; < 0
	 * drawn on the ticks): each piece is drawn turning from the one aim to the other over the frame after the step */
	vec3 dangle_aim_prev[6][2];
	bool dangle_aimed_prev[6];
	f32 dangle_w;
	bool rig_on;
	bust_rig_node rig[BUST_MAX_NODES];
	bool rig_hide[BUST_MAX_NODES];
	int spin_node[2];
	bool spin_on[2];
	s16 spin_angle[2];            /* the angle this pose uses */
	s32 spin_next[2];             /* the angle the next game frame uses */
	u32 spin_frame;               /* the game frame the angles last advanced */
	s32 prop_pos[3], prop_scale[3];
	s16 prop_rot[3];
	bool prop2_on;                /* the prop's second copy (GAS's for the opponent's companion), unrotated */
	s32 prop2_pos[3], prop2_scale[3];
} bust_actor;

/* The camera's current state: where it is, what it looks at, and the view
 * matrix those produce. */
typedef struct {
	mat4 view;      /* world -> view */
	vec3 eye;
	vec3 target;
	f32 roll;
} bust_camera;

typedef struct {
	bust_stage *stage;
	/* How a world vertex becomes a screen position, and where the camera
	 * is. Swapping these is how the engine is retargeted.
	 *
	 * The environment (the floor and the sky) is drawn through the stage
	 * overlay's own geometry path, which has its own screen scale, so it
	 * has its own projection. */
	bust_projection projection;
	/* the original's integer matrix chain (the ORIGINAL projection): the stage's rest nodes draw VIEW x gworld through
	 * CompMatrix (model.h), so shared corners meet as on the console */
	bool gte_chain;
	bust_projection overlay_projection;
	/* Textures mapped perspective-correct rather than affine (the console's):
	 * only for a projection that provides the view distance. */
	bool persp_texture;
	/* The meshes (the stage, the dancers, their companions and props) are transformed, lit and projected by the renderer's
	 * GPU back end where it can (gfx.h "GPU meshes"; scene.c gpu_emit): the picture is the same, the mesh pass is the
	 * GPU's. Off: every face is projected here. */
	bool gpu_mesh;
	/* With gpu_mesh: the mesh pass still runs here to measure the draw groups (gfx.h bust_gfx_measured: an automation
	 * script's state().draw), its polygons not drawn. */
	bool measure_meshes;
	bust_camera_impl camera;
	bust_actor actors[BUST_MAX_PLAYERS];
	int actor_count;
	bool debug_hidden[2];  /* the debug console's: this side's dancer, companion and shadow not drawn */
	bool debug_no_shadow;  /* the debug console's: no planar shadows */
	bool debug_no_stage;   /* the debug console's `stage off`: no stage mesh, floor or scripts' drawing (the sky stays) */
	bool broken;           /* CHEATS > BROKEN MODE: the dancers and companions drawn unlit in their rest pose */
	bool dancers_hidden;   /* the pause menu (mode substate 100): the turn handlers that draw the dancers do not run */
	u8 actor_dark[BUST_MAX_PLAYERS];   /* the port's: a dancer's light taken down by this of 0x80 (0x80: black), its fade into view (the Tutorial's opponent) */
	/* Per-player stage placement. */
	vec3 player_pos[BUST_MAX_PLAYERS];   /* the placement (A_XFORM_T) the pose's root is added to */
	vec3 dancer_pos[BUST_MAX_PLAYERS];   /* the dancer's world position (A_POS) */
	f32 player_yaw[BUST_MAX_PLAYERS];
	/* the dancers' companions by side (data/dancers: SYOW's pet, KAPO's partner), drawn while their mesh is loaded,
	 * with their own placement (A_XFORM_T) and yaw, and the side's light */
	bust_actor companion[BUST_MAX_PLAYERS];
	vec3 companion_pos[BUST_MAX_PLAYERS];
	bool companion_hidden[BUST_MAX_PLAYERS];   /* carried (not drawn) */
	bool actor_hidden[BUST_MAX_PLAYERS];       /* not drawn, shadow and companion included (the finale's parked player) */
	f32 companion_yaw[BUST_MAX_PLAYERS];
	bust_camera cam;
	/* The planar shadows (shadow_draw 0x8002e338): the scene's light direction (p.x, p.y, p.z, 12-bit; shadows need p.y > 0)
	 * and whether the stage casts any (not STRI; ROBO only for its special dancers). */
	s16 shadow_dir[3];
	bool shadow_on;
	/* The dancers' lights (model/light.h): player 1 takes light 1, player 2 light 2; off for a stage without a table or BUST_UNLIT. */
	bust_light light[BUST_MAX_PLAYERS];
	bool light_on;
	bust_light stage_light;   /* the stage's own light 0: the NCDS floor's colour (model/floor_tiles.h) and the stage mesh's */
	bool stage_light_on;      /* false for a stage without a table or under BUST_UNLIT */
	/* drawn between ticks: the lights after the game frame before and after this one (bust_scene_note_lights), the tick
	 * of this one, and whether the pair is valid (a stage and its lights unchanged since) */
	bust_light light_prev[BUST_MAX_PLAYERS], light_cur[BUST_MAX_PLAYERS], stage_light_prev, stage_light_cur;
	u32 light_tick;
	int light_pairs;   /* 0 none, 1 this frame's only, 2 both */
	bool lights_blended;   /* light / stage_light hold a blend for this draw (bust_scene_unblend_lights puts them back) */
	bool light_enabled;   /* the PC setting (Graphics > Lighting): ORIGINAL draws the lit colours, OFF the base ones */
	int light_model;      /* with light_enabled: 0 the original's NCDS, 1 SOFT (half Lambert) */
	bool fog_enabled;     /* Graphics > Depth fog: the GTE depth cue on the lit faces */
	/* The overlay's horizon panorama (model/panorama.h): a texture per content slot, the overlay's frame counter
	 * (0x80077534). */
	bust_pano_def const *pano_def;   /* the stage's panorama (NULL: the sky instead) */
	bool pano_hold;                  /* its after_wall: held until a stage script releases it */
	bool pano_form_set;              /* a stage script's band form for every layer (bust_pano_band_build), else the def's */
	bust_pano_form pano_form;
	bool depth_window_off;           /* the debug free camera's: the floor's depth window (the original's cull of far tiles) is not applied */
	bool clear_held;                 /* a stage script's: the clear_tier colour is not applied (KAPO's early sky clears black) */
	/* its content: the quads of band `layer` for an A (odd 0) or B half, back to front (the stage scripts' panorama hook) */
	int (*pano_content)(void *user, int layer, int odd, bust_pano_quad *out, int max);
	/* the stage scripts' drawing (set by the setup): called after the floor, before the shadows and the dancers */
	void (*stage_draw)(void *user, bust_renderer *r, mat4 const *view);
	void *stage_draw_user;
	u32 pano_tex[8];
	bust_pano_state pano;
	/* The stage scripts' node poses this frame (script/stage_script.h), applied in order after the stage's own. */
	/* an animated .glb set's node worlds this tick (stage_behaviours.c), in place of the rest worlds; stage_world_on */
	mat4 stage_world[BUST_MAX_NODES];
	bool stage_world_on;
	/* the stage's faces sort this many ordering-table buckets farther than the dancers' at an equal depth (data/stages
	 * stage_depth; ROBO's 0x24: stage_draw 0x80037d04 moves the OT head 0x90 bytes on stage type 11) */
	s32 stage_depth_shift;
	/* data/stages [layer], under the REFINED depth (the port's; .claude/docs/engine/SETTINGS.md "DEPTH: REFINED"): the
	 * faces of a layer's upper nodes that the sort would paint before its under node are painted straight after it,
	 * in the order the sort gave them. layer_of: a node's layer as an upper node, -1 none. */
	struct { int count; s16 under[BUST_SCENE_LAYERS]; s8 of[BUST_MAX_NODES]; } layers;
	bust_pose_op pose_ops[BUST_POSE_OPS];
	int pose_op_count;
	mat4 pose_mats[BUST_POSE_MATS];
	int pose_mat_count;
	/* SMOOTH STAGE MOTION (the port's): the original steps its stage objects once a game frame (two vblanks, the
	 * whole battle loop's rate); the scripts' poses that came on a frame's tick are drawn half-way from the frame's before
	 * on that tick and whole on the next, so they move at the dancers' 50 Hz a tick late. pose_tick: the battle tick drawn;
	 * pose_update_tick: the tick the stage scripts last changed the poses on */
	bool smooth_props;
	u32 pose_tick, pose_update_tick;
	/* the draw's place between pose_tick and the next tick (0..1; 0: drawn on the tick), battle.h render_sub */
	f32 draw_sub;
	int tier;         /* the score tier (0x8006876c), as the stage scripts' draw sees it */
} bust_scene;

void bust_scene_init(bust_scene *s);
void bust_scene_free(bust_scene *s);

/* Applies a clip to an actor: computes each node's world matrix by walking
 * the hierarchy and replacing the rest rotation with the clip's euler. */
void bust_actor_apply_clip(bust_actor *a, int clip, int keyframe);
/* A glTF body's native face `face`, corner k, under the actor's pose with its morph targets as posed (model space). */
vec3 bust_actor_native_corner(bust_actor const *a, int face, int k);

/* The dancer controller's pose (pose_sample, 0x80030c34): keyframes `f0` and `f1` of the
 * clip blended by `frac` (0..1), then crossfaded with the previous pose by `blend`
 * (0x1000 = the new pose alone, A_BLEND). Rotations blend as the original's
 * matrix_blend_ortho does (rows 1 and 2 blended, the third by cross product, all
 * normalised); the root translation is interpolated linearly. */
/* The actor's per-node light matrices for the light `l` (model/light.h). */
void bust_actor_node_lights(bust_actor const *a, bust_light const *l, s16 llm[][3][3]);
/* A model-space point through actor `actor`'s posed node `node` (its world transform, as the shadows use it), in world
 * units; false without the node. */
bool bust_scene_node_point(bust_scene const *s, int actor, int node, vec3 model, vec3 *out);

/* The actor's shadow list back to its dancer's init list (model/shadow_nodes.h). */
void bust_actor_reset_shadows(bust_actor *a);
/* The rig: back to the dancer script's state (after the mesh is loaded), and a hand command's writes. */
void bust_actor_rig_reset(bust_actor *a);
/* The port's ground rule (feet on the floor): how far the wait clip's first frame, placed at
 * home y `stand_y` under the dancer's scale, holds its lowest drawn vertex above the floor (y 0), when that is more than
 * BUST_GROUND_TOLERANCE; else 0. Poses `a` (call before the rig reset). */
#define BUST_GROUND_TOLERANCE 8.0f
f32 bust_actor_ground_drop(bust_actor *a, f32 stand_y);
/* Dancer `player`'s placement (world = placement x pose). */
mat4 bust_scene_placement(bust_scene const *s, int player);
/* A model-space point of the companion of `side` through its node `node` (false without it). */
bool bust_scene_companion_point(bust_scene const *s, int side, int node, vec3 model, vec3 *out);
void bust_actor_rig_command(bust_actor *a, u32 cmd);

/* The lights as a game frame left them (after its scripts and light step): the pair the draws between ticks blend. */
void bust_scene_note_lights(bust_scene *sc, u32 tick);
/* Drawn between ticks: the lights `w` of the way from the frame before's to this frame's (0..1), into light / stage_light. */
void bust_scene_blend_lights(bust_scene *sc, f32 w);
/* After the draw: the frame's own lights back. */
void bust_scene_unblend_lights(bust_scene *sc);
void bust_actor_apply_pose(bust_actor *a, int clip, int f0, int f1, f32 frac, int blend);

/* Places the camera and rebuilds its view matrix. */
void bust_camera_build(bust_camera *c, bust_camera_impl const *impl,
	bust_camera_placement const *placement);
mat4 bust_camera_view(bust_camera const *c);

/* The engine's const VIEW matrix @0x80061410 — the outermost matrix in the
 * chain (`node+0x6c = VIEW x node+0x2c`). */
mat4 bust_view_matrix(void);

/* The VIEW matrix for the current camera. */
mat4 bust_scene_view(bust_scene const *s);

/* Emits every visible primitive of the scene into the renderer. */
void bust_scene_render(bust_scene *s, bust_renderer *r);

/* The stage scripts' primitives (script/stage_script.h), through the overlay projection and the given view.
 * A world quad: corners in ring order, per corner uv and grey, from the stage TIM `tim` in CLUT row `row`, double-sided,
 * `bins` OT slots nearer (0: at its depth). */
/* An untextured quad of world points p (corners in ring order) with a colour per corner (0..255) and the GPU blend
 * (BUST_BLEND_*), through the overlay projection (a stage script's colour_quad). */
void bust_scene_colour_quad(bust_scene const *s, bust_renderer *r, mat4 const *view, vec3 const p[4], u8 const rgb[4][3], int blend);
void bust_scene_world_quad(bust_scene const *s, bust_renderer *r, mat4 const *view, vec3 const p[4], f32 const u[4], f32 const v[4],
	int tim, int row, int blend, u8 shade, int bins);
/* The same quad from its corners as projected (bust_scene_project_im): for a view bust_scene_view_im gives a matrix of. */
void bust_scene_world_quad_projected(bust_scene const *s, bust_renderer *r, bust_projected const pr[4], f32 const u[4], f32 const v[4],
	int tim, int row, int blend, u8 shade, int bins);
/* A screen quad anchored at world point `at`: corner j at its projection + (ox[j], oy[j]) (in that order), its depth
 * `nearer` OT bins nearer (0: the point's). */
void bust_scene_sprite(bust_scene const *s, bust_renderer *r, mat4 const *view, vec3 at, s32 const ox[4], s32 const oy[4],
	f32 const u[4], f32 const v[4], int tim, int row, int blend, u8 shade, int nearer);
/* A screen polygon (3 or 4 corners, in ring order) as given: the stage TIM `tim` (else the texture handle `texture`, the
 * finished frame's BUST_GFX_FRAME_TEXTURE among them, or none for 0), its CLUT row, per-corner uv, colour and depth. */
void bust_scene_screen_poly(bust_scene const *s, bust_renderer *r, int n, f32 const x[4], f32 const y[4], f32 const u[4], f32 const v[4],
	u8 const rgb[4][3], s32 const depth[4], int tim, u32 texture, int row, int blend);
/* A world point through the overlay projection. */
void bust_scene_project(bust_scene const *s, mat4 const *view, vec3 at, bust_projected *out);
/* For a run of points under one view: the view's matrix in the projection's integers, once (false: the projection keeps
 * none, or clips in the view, and bust_scene_project is the way), then each point under it, with bust_scene_project's
 * result exactly. */
bool bust_scene_view_im(bust_scene const *s, mat4 const *view, s32 im[3][4]);
void bust_scene_project_im(bust_scene const *s, s32 const im[3][4], vec3 at, bust_projected *out);
/* The view z of a world point / 4 (the overlay's otz). */
f32 bust_scene_view_otz(mat4 const *view, vec3 at);

/* The threads a large mesh's faces are shared between (the caller included): by default the machine's processors, at most
 * four, and only for a mesh one thread is measured slow at (scene.c emit_mesh). A count given here (or in
 * BUST_MESH_THREADS) shares every large mesh between that many, 1 none; 0 goes back to the default. The polygons and
 * their order are the same at any count (tests/test_mesh_threads.c). */
void bust_scene_set_mesh_threads(int threads);

/* The debug console's `sky halves flip`: the panorama's halves drawn first to last instead of the original's last to first. */
extern bool bust_scene_pano_halves_flip;
/* The panorama's quads strip by strip across the halves (every half's m-th quad before the next; true): the debug
 * console's `sky interleave off` draws them half by half to compare. */
extern bool bust_scene_pano_interleave;

/* The meshes kept for the draws given back to the renderer `r` now, and what the processor's own mesh pass keeps of them
 * freed (they are made again at their next draw): for a caller whose models are going, which would otherwise hold them
 * until the next ones are first drawn. */
void bust_scene_meshes_out(bust_renderer *r);
/* The bytes the processor's mesh pass keeps between draws: the meshes' decoded faces, the threads' caches, their output. */
size_t bust_scene_mesh_bytes(void);

#endif
