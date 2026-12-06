/* objects.h — the retained objects (.claude/docs/engine/CONTENT.md "Retained objects").
 *
 * Sets of records a script makes once (in init) and changes on the tick; the engine draws them in every draw with the
 * original's arithmetic, at the place of the owning instance's draw hook (before the hook's own drawing), each set in the
 * order it was made, and draws a record that moved between its state at the update before and its state now when the
 * draw falls between ticks (the smooth graphics types). No Lua runs for them in a draw. The kinds:
 *
 *   billboards  camera-facing rectangles at world points (billboard_draw 0x80036030)
 *   quads       textured quads of four world corners (RotTransPers4)
 *   lines       segments between two world points: a one-pixel line, or a beam tapering from a width to a point
 *   rigs        a stage node's rest frame turned and scaled about its rest point; a set in a rig's frame takes its
 *               points through it, a set following a rig moves with the rig's origin between ticks
 *
 * Their functions are bust.scene's and bust.draw's (script/api_list.h, owners OBJ and DRAW). */
#ifndef BUST_SCRIPT_OBJECTS_H
#define BUST_SCRIPT_OBJECTS_H

#include "../app/battle_setup.h"
#include "../game/attack.h"

struct lua_State;

/* The call being made: the round, the draw's renderer and view (NULL outside a draw), the draw's place past the tick
 * (0 on the ticks and without the smooth types), and the instance whose init or hook runs (-1 none). */
typedef struct {
	bust_battle_setup *s;
	bust_battle_state *b;
	bust_renderer *r;
	mat4 const *view;
	f32 sub;
	int inst;
} bust_obj_ctx;

void bust_objects_bind(bust_obj_ctx const *c);

/* Every set and rig freed (a round's instances made anew). */
void bust_objects_reset(void);

/* The sets of instance `owner` of a phase: 0 before its draw hook's own drawing, 1 after it (made with after = true), 2 at
 * its late draw (late = true), under the bound draw. */
enum { BUST_OBJ_BEFORE, BUST_OBJ_AFTER, BUST_OBJ_LATE };
void bust_objects_draw(int owner, int phase);

/* The OBJ functions added to the table on the top of the stack. */
void bust_objects_register(struct lua_State *L);

/* The effects' sets (bust.draw): owned by an effect (its attack record), made and changed in its hooks while bound here
 * (NULL: none), copied with it for the look-ahead, freed with it, drawn into its quad list through its projection after
 * `n` quads; the list's new count. */
void bust_objects_bind_fx(void const *owner);
void bust_objects_fx_copy(void const *dst, void const *src);
void bust_objects_fx_free(void const *owner);
int bust_objects_fx_draw(void const *owner, bust_attack_project project, bust_attack_project project_view, void *user, bust_attack_quad *out, int n,
	int max);
void bust_objects_register_draw(struct lua_State *L);

/* BUST_BLEND_* of a blend's name ("opaque", "additive", "subtractive", "quarter", else the average); NULL opaque. */
int bust_blend_named(char const *name);

/* RotMatrixY(yaw) then ScaleMatrix(scale / 4096) about `rest`, moved by (dx, 0, dz) (bust.math.yaw_scale). */
mat4 bust_yaw_scale(vec3 rest, s16 yaw, s64 scale, s64 dx, s64 dz);

#endif
