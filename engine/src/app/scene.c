#include "scene.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <SDL3/SDL.h>

#include "../game/animmap.h"
#include "../model/floor_tiles.h"
#include "../model/coplanar.h"
#include "../model/hand_swaps.h"
#include "../model/shadow_nodes.h"
#include "../util/pool.h"
#include "../util/sect.h"
#include "clip.h"
#ifndef M_PI
#define M_PI 3.14159265358979323846   /* strict C11 <math.h> does not define it */
#endif

/* The per-player placement scale. The engine's P = stage_pos * yaw * Scale(s)
 * with s ~= 131/4096. The stage's 1.5x X pre-stretch and the Y/Z sign flip
 * live in the camera's view matrix, not here — the combined effect is the
 * RE's "diag(1.5*s, -s, -s)". See .claude/docs/Rendering.md. */

void bust_scene_init(bust_scene *const s)
{
	memset(s, 0, sizeof(*s));
	for (int i = 0; i < BUST_MAX_PLAYERS; i++) {
		s->actors[i].clip = -1;
	}
	s->light_enabled = true;
	/* The default projection and camera reproduce the original's transform.
	 * Replace them to target something else. */
	s->projection = bust_projection_original();
	s->overlay_projection = bust_projection_overlay();
	s->camera = bust_camera_original();
}

static bool floor_pr_make(int corners);

void bust_scene_free(bust_scene *const s)
{
	if (!s) {
		return;
	}
	floor_pr_make(0);
	bust_projection_destroy(&s->projection);
	bust_projection_destroy(&s->overlay_projection);
	bust_camera_destroy(&s->camera);
	for (int i = 0; i < BUST_MAX_PLAYERS; i++) {
		bust_mesh_free(&s->actors[i].mesh);
		bust_mesh_free(&s->actors[i].prop);
		bust_anim_free(&s->actors[i].anim);
		bust_mesh_free(&s->companion[i].mesh);
		bust_anim_free(&s->companion[i].anim);
	}
}

/* matrix_blend_ortho (0x80015738): rows 1 and 2 are blended (`wa` the weight of `a`), row 0
 * is rebuilt as row1 x row2, row 2 as row0 x row1, and the three are normalised. `out` may be one of the two. */
static void rot_rows(mat4 const *m, int const r, f32 out[3]) { out[0] = m->m[r][0]; out[1] = m->m[r][1]; out[2] = m->m[r][2]; }

static void cross3(f32 const a[3], f32 const b[3], f32 o[3])
{
	o[0] = a[1] * b[2] - a[2] * b[1];
	o[1] = a[2] * b[0] - a[0] * b[2];
	o[2] = a[0] * b[1] - a[1] * b[0];
}

static void norm3(f32 v[3])
{
	f32 const l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (l > 1e-6f) {
		v[0] /= l; v[1] /= l; v[2] /= l;
	}
}

static void blend_rot_into(mat4 *const out, mat4 const *const a, mat4 const *const b, f32 const wa)
{
	f32 a1[3], a2[3], b1[3], b2[3], r1[3], r2[3], n0[3], r2n[3];
	rot_rows(a, 1, a1); rot_rows(a, 2, a2); rot_rows(b, 1, b1); rot_rows(b, 2, b2);
	for (int k = 0; k < 3; k++) {
		r1[k] = a1[k] * wa + b1[k] * (1.0f - wa);
		r2[k] = a2[k] * wa + b2[k] * (1.0f - wa);
	}
	cross3(r1, r2, n0);
	cross3(n0, r1, r2n);
	norm3(r1); norm3(r2n); norm3(n0);
	for (int k = 0; k < 3; k++) {
		out->m[0][k] = n0[k]; out->m[1][k] = r1[k]; out->m[2][k] = r2n[k];
	}
	out->m[0][3] = out->m[1][3] = out->m[2][3] = 0.0f;
	out->m[3][0] = out->m[3][1] = out->m[3][2] = 0.0f;
	out->m[3][3] = 1.0f;
}

/* The pose rule of the validated extractor (tools/mesh/extract_char_anim.py,
 * checked node by node by tests/test_ref_anim.c):
 *   node 0       the track-0 matrix {R = RotMatrix(group-0 euler), T = the 3
 *                root channels x 16 (the extractor's glTF uses / 2)}, absolute, REPLACING node 0's rest local;
 *   other roots  the loader's static placement root_s5 (extract_char_mesh):
 *                T = (trans[1], trans[2], extra[0]) * 0.375, R * S the rest
 *                rotation and disc scale (the 0.375 is on T only);
 *   other nodes  T * R * S with T the disc packing (trans[1], trans[2],
 *                extra[0]), S the disc scale, R the clip's euler for a node the
 *                character's map assigns a group (resolved through the clip's
 *                node_ids), else the rest euler;
 * world = world[parent] * local. */
#define BUST_POSE_S5 (1536.0f / 4096.0f)
/* Node 0's translation: the root in world units is root x scale / 256 (A_POS - A_XFORM_T, the battle RAM), i.e. root x 16
 * under the placement's scale / 4096. */
#define BUST_ROOT_TO_MODEL 16.0f
/* The clip's action events from the last playhead to `frame` (the clip's own frames): the hand swaps, and the sound cues
 * queued for the battle to play (bust_setup_pose_dancers). A new clip first
 * puts the defaults back, as the EXE's clip start issues commands 1 and 4 (decomp/e_8002f628_dancer_anim.c); a wrapped
 * loop runs its events again. */
/* A hand command's rig writes (the overlay's char_event_a, read back by the extractor). */
void bust_actor_rig_command(bust_actor *const a, u32 const cmd)
{
	if (!a->rig_on) {
		return;
	}
	bust_char_def const *const d = bust_content_character(a->code);
	if (!d) {
		return;
	}
	for (int k = 0; k < d->rig_write_count; k++) {
		bust_rig_write const *w = &d->rig_writes[k];
		if (w->cmd != cmd || w->node >= BUST_MAX_NODES) {
			continue;
		}
		bust_rig_node *r = &a->rig[w->node];
		if (w->field == BUST_RIG_CHILD) {
			r->child = w->value;
		} else if (w->field == BUST_RIG_SIBLING) {
			r->sibling = w->value;
		} else if (w->field == BUST_RIG_MAT) {
			r->mat = w->value;
		} else {
			r->rest = w->value;
		}
	}
}

/* The rig as the loader and the post-build leave it (the dancer script's `rig`), when it fits the mesh. */
void bust_actor_rig_reset(bust_actor *const a)
{
	bust_char_def const *const d = bust_content_character(a->code);
	a->rig_on = d && d->rig_count > 0 && d->rig_count == a->mesh.node_count && d->rig_count <= BUST_MAX_NODES;
	if (a->rig_on) {
		memcpy(a->rig, d->rig, (size_t)d->rig_count * sizeof(bust_rig_node));
	}
}

static void actor_events(bust_actor *a, int const clip, f32 const frame)
{
	bust_clip const *c = &a->anim.clips[clip];
	if (clip != a->ev_clip || frame < a->ev_frame) {
		/* the clip left (or wrapped) its sounds on its last frame unplayed: the playhead's sub-frame stops short of the
		 * last key (57.9 against a clap at 58) where the original's whole frames reach it; those within a frame of where it
		 * stopped play now) */
		if (a->ev_clip >= 0 && a->ev_clip < a->anim.clip_count && a->ev_frame > 0.0f) {   /* > 0: not a fresh actor's */
			bust_clip const *const pc = &a->anim.clips[a->ev_clip];
			for (int i = 0; i < pc->nevents; i++) {
				f32 const f = (f32)pc->events[i].frame;
				if (pc->events[i].type == 2 && a->ev_frame < f && f <= a->ev_frame + 1.0f && a->cue_count < BUST_ACTOR_CUES) {
					a->cues[a->cue_count++] = pc->events[i].arg;
				}
			}
		}
		if (clip != a->ev_clip) {
			memset(a->hand_alt, 0, sizeof a->hand_alt);
			/* the hand pieces back, the rest of the list as it stands (an actor posed before its list was loaded takes it) */
			if (!a->shadow_count) {
				bust_actor_reset_shadows(a);
			} else {
				bust_shadow_clip_start(a->code, a->shadow_list);
			}
			bust_actor_rig_command(a, 1);   /* the clip start's hand commands (dancer_cmd) */
			bust_actor_rig_command(a, 4);
			/* and the dancer's own (dancer_ctrl_tick 0x800319c8: STRI 0x44d 0x44f 0x457 0x459, HAM and SHOP 0x514 0x516) */
			bust_char_def const *const cs = bust_content_character(a->code);
			for (int k = 0; cs && k < cs->clip_start_count; k++) {
				bust_actor_rig_command(a, cs->clip_start[k]);
				bust_shadow_apply(a->code, cs->clip_start[k], a->shadow_list);
				/* the dancer's effect hears them too: HAM's and SHOP's 0x514 / 0x516 put the hands' billboards away (a clip
				 * left before its own off command would leave them up for good) */
				if (a->hand_cmd_count < 8) {
					a->hand_cmds[a->hand_cmd_count++] = (u16)cs->clip_start[k];
				}
			}
		}
		a->ev_clip = clip;
		a->ev_frame = -1.0f;
	}
	for (int i = 0; i < c->nevents; i++) {
		f32 const f = (f32)c->events[i].frame;
		if (c->events[i].type == 2 || c->events[i].type == 0x10) {
			/* a sound or an attack: anim_tick's test against the time before this tick, which a new clip starts at 0 */
			f32 const prev = a->ev_frame < 0.0f ? 0.0f : a->ev_frame;
			if (!(prev < f && f <= frame)) {
				continue;
			}
			if (c->events[i].type == 2 && a->cue_count < BUST_ACTOR_CUES) {
				a->cues[a->cue_count++] = c->events[i].arg;
			}
			if (c->events[i].type == 0x10 && a->attack_count < 4) {
				a->attacks[a->attack_count++] = c->events[i].arg;
			}
			continue;
		}
		if (c->events[i].type != 1) {
			continue;
		}
		if (!(a->ev_frame < f && f <= frame)) {
			continue;
		}
		if (a->hand_cmd_count < 8) {
			a->hand_cmds[a->hand_cmd_count++] = c->events[i].arg;
		}
		bust_actor_rig_command(a, c->events[i].arg);
		bust_char_def const *const sd = bust_content_character(a->code);
		for (int k = 0; sd && k < sd->spin.count; k++) {   /* data/dancers `spin` */
			if (c->events[i].arg == sd->spin.node[k].on) {
				a->spin_on[k] = true; a->spin_next[k] = 0; a->spin_node[k] = sd->spin.node[k].node;
			} else if (c->events[i].arg == sd->spin.node[k].off) {
				a->spin_on[k] = false;
			}
		}
		int parent, child;
		bust_shadow_apply(a->code, c->events[i].arg, a->shadow_list);
		if (!bust_hand_swap_lookup(a->code, c->events[i].arg, &parent, &child) || parent >= BUST_MAX_NODES) {
			continue;
		}
		a->hand_alt[parent] = (u8)(child == bust_hand_default(a->code, parent) ? 0 : child);
	}
	a->ev_frame = frame;
}

void bust_actor_reset_shadows(bust_actor *a)
{
	int n = 0;
	u8 const *list = bust_shadow_nodes(a->code, &n);
	memset(a->shadow_list, 0, sizeof a->shadow_list);
	if (list) {
		memcpy(a->shadow_list, list, (size_t)n);
	}
	a->shadow_count = list ? n : 0;
}

static vec3 col3(mat4 const m, int c) { return v3(m.m[0][c], m.m[1][c], m.m[2][c]); }

/* The dangling pieces (content.h bust_char_def.dangle), in world space after the walk. Units as the original's: unit
 * axes are 4096 long there, so its offsets carry over (the tip `tip` x 4 / 2^19 x 4096 down the y axis, the plane z x
 * 4096 / div off the reference node). PENDULUM: FRIE 0x801dac68, KERY 0x801dae04; TAIL: KITY 0x801dae44; SPRING: SYOW
 * 0x801dc76c. Each piece's y axis is re-aimed, its x / z rebuilt by cross products (0x801da974 and kin, in the transposed
 * matrix: z = x0 x y, x = y x z), its column lengths and translation kept, then its descendants re-posed. */
static f32 ratan2_4096(f32 y, f32 const x) { return atan2f(y, x) * 2048.0f / 3.14159265358979f; }

static void dangle_set(bust_actor *const a, mat4 const *const local, mat4 const inv, mat4 W, vec3 y, vec3 const x0, int n)
{
	bust_mesh const *m = &a->mesh;
	y = v3_norm(y);
	vec3 z = v3_cross(x0, y);
	if (v3_len(z) < 1e-6f) {
		return;
	}
	z = v3_norm(z);
	vec3 const x = v3_norm(v3_cross(y, z));
	f32 sx = v3_len(col3(W, 0)), sy = v3_len(col3(W, 1)), sz = v3_len(col3(W, 2));
	W.m[0][0] = x.x * sx; W.m[0][1] = y.x * sy; W.m[0][2] = z.x * sz;
	W.m[1][0] = x.y * sx; W.m[1][1] = y.y * sy; W.m[1][2] = z.y * sz;
	W.m[2][0] = x.z * sx; W.m[2][1] = y.z * sy; W.m[2][2] = z.z * sz;
	a->pose[n] = mat_mul(inv, W);
	int stack[BUST_MAX_NODES * 2], par[BUST_MAX_NODES * 2], top = 0;
	if (a->rig[n].child >= 0) {
		stack[top] = a->rig[n].child; par[top++] = n;
	}
	for (int guard = 0; guard < BUST_MAX_NODES * 4; guard++) {
		if (top <= 0) {
			break;
		}
		int c = stack[--top], p = par[top];
		if (c < 0 || c >= m->node_count) {
			continue;
		}
		a->pose[c] = mat_mul(a->pose[p], local[c]);
		if (top + 2 > BUST_MAX_NODES * 2) {
			continue;
		}
		if (a->rig[c].sibling >= 0) {
			stack[top] = a->rig[c].sibling; par[top++] = p;
		}
		if (a->rig[c].child >= 0) {
			stack[top] = a->rig[c].child; par[top++] = c;
		}
	}
}

static void dangle_apply(bust_actor *const a, mat4 const *const local, bool const *const reached)
{
	bust_char_def const *const d = bust_content_character(a->code);
	if (!d || !d->dangle.count || !a->place_valid) {
		return;
	}
	bust_mesh const *m = &a->mesh;
	mat4 const inv = mat_inverse_affine(a->place);
	f32 const TIP = -(f32)d->dangle.tip * 4.0f / 524288.0f * 4096.0f;
	bool const first = !a->dangle_valid;
	bool const step = first || a->dangle_frame != a->dangle_last;   /* otherwise only the aim from the points as they are */
	a->dangle_last = a->dangle_frame;
	if (step) {
		memcpy(a->dangle_aim_prev, a->dangle_aim, sizeof a->dangle_aim_prev);
		memcpy(a->dangle_aimed_prev, a->dangle_aimed, sizeof a->dangle_aimed_prev);
	}
	f32 const sway = a->dangle_wind && d->dangle.wind
		? (f32)((bust_sin((s32)((a->dangle_ticks & 0x1f) * 0x100)) >> d->dangle.wind_shift) + d->dangle.wind_push) : 0.0f;
	int const ref = d->dangle.ref >= 0 && d->dangle.ref < m->node_count ? d->dangle.ref : 0;
	mat4 const Wref = mat_mul(a->place, a->pose[ref]);
	vec3 const refz = v3_norm(col3(Wref, 2));
	f32 const refyaw = ratan2_4096(refz.z, refz.x);
	if (d->dangle.kind == BUST_DANGLE_SPRING && step && !first) {   /* the lean counter from the lean node's turn */
		s32 diff = ((s32)lroundf(refyaw - a->dangle_yaw)) & 0xfff;
		if (diff >= 0x800) {
			diff -= 0x1000;
		}
		if ((u32)(diff + 0x95) < 299u) {
			if (a->dangle_lean > 0) {
				a->dangle_lean--;
			}
		} else if (a->dangle_lean < 6) {
			a->dangle_lean++;
		}
	}
	for (int k = 0; k < d->dangle.count && k < 6; k++) {
		int n = d->dangle.piece[k].node, prev = n - 1, plane = d->dangle.piece[k].plane;
		if (n <= 0 || n >= m->node_count || !reached[n]) {
			continue;
		}
		mat4 const W = mat_mul(a->place, a->pose[n]), Wp = mat_mul(a->place, a->pose[prev]);
		if (!step && !first) {
			/* another draw of the same game frame (a render rate over 50 Hz): the step's aim again (none when the step
			 * aimed nothing); aiming from the tip the step had already reset gives another direction, and the piece
			 * flickers between the two */
			if (a->dangle_aimed[k]) {
				dangle_set(a, local, inv, W, a->dangle_aim[k][0], a->dangle_aim[k][1], n);
			}
			continue;
		}
		vec3 t = col3(W, 3), y0 = v3_norm(col3(W, 1));
		f32 *const P = a->dangle_tip[k], *const V = a->dangle_vel[k];
		bool const clamp_after = !d->dangle.floor_first && d->dangle.kind != BUST_DANGLE_SPRING;
		if (first) {
			P[0] = t.x + y0.x * TIP; P[1] = t.y + y0.y * TIP; P[2] = t.z + y0.z * TIP;
			if (clamp_after && P[1] < 0) {
				P[1] = 0;
			}
			V[0] = V[1] = V[2] = 0;
			continue;
		}
		a->dangle_aimed[k] = false;   /* this step's aim, if it makes one */
		if (d->dangle.kind == BUST_DANGLE_SPRING) {
			/* the point chases the tip under the clip's axis */
			if (step) {
				f32 const tip[3] = { t.x + y0.x * TIP, t.y + y0.y * TIP, t.z + y0.z * TIP };
				for (int c = 0; c < 3; c++) {
					V[c] += (tip[c] - P[c]) / 32.0f;
				}
				f32 const l2 = V[0] * V[0] + V[1] * V[1] + V[2] * V[2];
				if (l2 > 0x400) {
					f32 const l = sqrtf(l2);
					for (int c = 0; c < 3; c++) {
						V[c] = V[c] / l * 32.0f;
					}
				}
				for (int c = 0; c < 3; c++) {
					P[c] += V[c];
				}
				if (P[1] < 0) {
					P[1] = 0;
				}
			}
			vec3 const dv = v3(P[0] - t.x - sway, P[1] - t.y, P[2] - t.z);
			f32 const lean = (f32)(a->dangle_lean * a->dangle_lean) / 64.0f * 4096.0f;
			vec3 const y = v3(refz.x * lean - dv.x, -dv.y, refz.z * lean - dv.z);
			if (v3_len(y) < 1e-3f) {
				continue;
			}
			vec3 const x0 = v3_norm(col3(W, 0));
			if (fabsf(v3_dot(v3_norm(y), x0)) >= (f32)0xbaeb90 / 16777216.0f) {
				continue;   /* the other branch (0x8004a1fc): not read */
			}
			dangle_set(a, local, inv, W, y, x0, n);
			a->dangle_aim[k][0] = y; a->dangle_aim[k][1] = x0; a->dangle_aimed[k] = true;
			continue;
		}
		if (step && sway != 0.0f) {
			P[0] -= sway;
		}
		if (step && d->dangle.floor_first && P[1] < 0) {
			P[1] = 0;
		}
		if (plane >= 0 && plane < m->node_count && step) {   /* held off the plane node's plane: its translation - z x 4096 / div */
			mat4 const Wr = mat_mul(a->place, a->pose[plane]);
			vec3 nz = v3_norm(col3(Wr, 2)), q = v3_sub(col3(Wr, 3), v3_scale(nz, 4096.0f / (f32)d->dangle.piece[k].div));
			vec3 pv = v3(P[0], P[1], P[2]);
			f32 const side = v3_dot(nz, v3_sub(q, pv));
			if (side < 0) {
				pv = v3_add(pv, v3_scale(nz, side)); P[0] = pv.x; P[1] = pv.y; P[2] = pv.z;
			}
		}
		vec3 dir;
		if (d->dangle.kind == BUST_DANGLE_TAIL) {
			/* halved, twisted by the reference node's z axis x |the piece's yaw - its first yaw| >> 17 */
			vec3 const pz = v3_norm(col3(W, 2));
			f32 const twist = step ? fabsf(ratan2_4096(pz.z, pz.x) - a->dangle_yaw) : a->dangle_vel[k][0];
			a->dangle_vel[k][0] = twist;
			dir = v3((t.x - P[0]) / 2 + refz.x * 4096.0f * twist / 131072.0f, (0x20 - (P[1] - t.y)) / 2,
				(t.z - P[2]) / 2 + refz.z * 4096.0f * twist / 131072.0f);
			if (dir.y < 0) {
				dir.x *= 2; dir.z *= 6; dir.y = 0;
			}
		} else {
			dir = v3(t.x - P[0], t.y - P[1] + 0x20, t.z - P[2]);
			if (dir.y < 0) {
				dir.y = 0;
			}
		}
		if (v3_len(dir) < 1e-3f) {
			continue;
		}
		vec3 y = v3_add(v3_norm(dir), v3_scale(v3_norm(col3(Wp, 1)), 1.0f / (f32)(d->dangle.chain * k + 4)));
		dangle_set(a, local, inv, W, y, v3_norm(col3(Wp, 0)), n);
		a->dangle_aim[k][0] = y; a->dangle_aim[k][1] = v3_norm(col3(Wp, 0)); a->dangle_aimed[k] = true;
		if (step) {   /* the tip back under the new axis */
			vec3 const yn = v3_norm(col3(mat_mul(a->place, a->pose[n]), 1));
			P[0] = t.x + yn.x * TIP; P[1] = t.y + yn.y * TIP; P[2] = t.z + yn.z * TIP;
			if (clamp_after && P[1] < 0) {
				P[1] = 0;
			}
		}
	}
	if (!first && a->dangle_w >= 0.0f && a->dangle_w < 1.0f) {   /* drawn between ticks: from the step before's aim to this step's */
		for (int k = 0; k < d->dangle.count && k < 6; k++) {
			int n = d->dangle.piece[k].node;
			if (n <= 0 || n >= m->node_count || !reached[n] || !a->dangle_aimed[k] || !a->dangle_aimed_prev[k]) {
				continue;
			}
			f32 const w = a->dangle_w;
			vec3 y = v3_add(v3_scale(v3_norm(a->dangle_aim_prev[k][0]), 1.0f - w), v3_scale(v3_norm(a->dangle_aim[k][0]), w));
			vec3 x = v3_add(v3_scale(a->dangle_aim_prev[k][1], 1.0f - w), v3_scale(a->dangle_aim[k][1], w));
			if (v3_len(y) < 1e-3f || v3_len(x) < 1e-3f) {
				continue;
			}
			dangle_set(a, local, inv, mat_mul(a->place, a->pose[n]), y, v3_norm(x), n);
		}
	}
	a->dangle_w = -1.0f;   /* each pose sets it again */
	if (first) {
		a->dangle_yaw = refyaw;   /* TAIL: node 0's first yaw */
	} else if (d->dangle.kind == BUST_DANGLE_SPRING && step) {
		a->dangle_yaw = refyaw;
	}
	a->dangle_valid = true;
}

/* The pose along the rig: each node's local = its rest source's translation (x 0.375 for a file root) and scale around the
 * rotation of its matrix source, composed down the live child / sibling links from node 0 (the walker 0x8001604c only
 * walks node 0's tree); a node it does not reach keeps the file's parent and is hidden. */
static void rig_pose(bust_actor *const a, mat4 const *const R, f32 const root[3])
{
	bust_mesh const *m = &a->mesh;
	int const nn = m->node_count;
	static mat4 local[BUST_MAX_NODES];
	for (int n = 0; n < nn; n++) {
		int const rs = a->rig[n].rest >= 0 && a->rig[n].rest < nn ? a->rig[n].rest : n;
		int const ms = a->rig[n].mat >= 0 && a->rig[n].mat < nn ? a->rig[n].mat : n;
		bust_node const *const src = &m->nodes[rs];
		if (n == 0) {
			mat_trs_into(&local[n], (vec3){ root[0], root[1], root[2] }, &R[ms], (vec3){ 1.0f, 1.0f, 1.0f }); continue;
		}
		f32 k = src->parent < 0 || src->parent >= nn ? BUST_POSE_S5 : 1.0f;
		vec3 const t = { (f32)src->trs.trans[1] * k, (f32)src->trs.trans[2] * k, (f32)src->trs.extra[0] * k };
		mat_trs_into(&local[n], t, &R[ms], (vec3){ (f32)src->trs.scale[0] / 4096.0f, (f32)src->trs.scale[1] / 4096.0f,
			(f32)src->trs.scale[2] / 4096.0f });
	}
	bool reached[BUST_MAX_NODES];
	memset(reached, 0, sizeof reached);
	/* the walk: node, its siblings under the same parent, its child under it */
	int stack[BUST_MAX_NODES * 2], parent_of[BUST_MAX_NODES * 2], top = 0;
	a->pose[0] = local[0];
	reached[0] = true;
	if (a->rig[0].child >= 0) {
		stack[top] = a->rig[0].child; parent_of[top++] = 0;
	}
	for (int guard = 0; guard < BUST_MAX_NODES * 4; guard++) {
		if (top <= 0) {
			break;
		}
		int n = stack[--top], p = parent_of[top];
		if (n < 0 || n >= nn) {
			continue;
		}
		mat4 world;   /* a walk that came back to its own node would have the product read what it writes */
		mat_mul_into(&world, &a->pose[p], &local[n]);
		a->pose[n] = world;
		bool const first = !reached[n];
		reached[n] = true;
		if (top + 2 > BUST_MAX_NODES * 2) {
			continue;
		}
		if (a->rig[n].sibling >= 0 && first) {
			stack[top] = a->rig[n].sibling; parent_of[top++] = p;
		}
		if (a->rig[n].child >= 0 && first) {
			stack[top] = a->rig[n].child; parent_of[top++] = n;
		}
	}
	/* the rest: the file's tree (the shadow rig's type-4 nodes are drawn from these) */
	for (int w = 0; w < m->walk_count; w++) {
		int n = m->walk[w];
		if (reached[n]) {
			continue;
		}
		bust_node const *const nd = &m->nodes[n];
		f32 k = nd->parent < 0 || nd->parent >= nn ? BUST_POSE_S5 : 1.0f;
		vec3 const t = { (f32)nd->trs.trans[1] * k, (f32)nd->trs.trans[2] * k, (f32)nd->trs.extra[0] * k };
		mat4 l, world;
		mat_trs_into(&l, t, &R[n], (vec3){ (f32)nd->trs.scale[0] / 4096.0f, (f32)nd->trs.scale[1] / 4096.0f, (f32)nd->trs.scale[2] / 4096.0f });
		if (nd->parent >= 0 && nd->parent < nn) {
			mat_mul_into(&world, &a->pose[nd->parent], &l);
		}
		a->pose[n] = nd->parent >= 0 && nd->parent < nn ? world : l;
	}
	for (int n = 0; n < nn; n++) {
		a->rig_hide[n] = !reached[n];
	}
	dangle_apply(a, local, reached);
}

/* The pose of a body without a rig: each node's clip rotation, rest translation and scale, accumulated down the hierarchy. */
static void pose_plain(bust_actor *const a, mat4 const *const R, f32 const *const root, bust_clip const *const c, int const f0, int const f1, f32 const frac)
{
	for (int n = 0; n < a->mesh.node_count; n++) {
		bust_node const *const nd = &a->mesh.nodes[n];
		if (n == 0) {
			mat_trs_into(&a->pose[n], (vec3){ root[0], root[1], root[2] }, &R[n], (vec3){ 1.0f, 1.0f, 1.0f });
		} else {
			f32 sx = (f32)nd->trs.scale[0] / 4096.0f;
			f32 sy = (f32)nd->trs.scale[1] / 4096.0f;
			f32 sz = (f32)nd->trs.scale[2] / 4096.0f;
			f32 k = nd->parent < 0 || nd->parent >= a->mesh.node_count ? BUST_POSE_S5 : 1.0f;
			vec3 t = { (f32)nd->trs.trans[1] * k, (f32)nd->trs.trans[2] * k, (f32)nd->trs.extra[0] * k };
			/* a glTF clip's moving joint: its own translation and scale, between the two keys */
			int const gid = a->node_map && n < a->node_map_count ? a->node_map[n] : -1;
			s32 t0[3], t1[3], s0[3], s1[3];
			if (gid >= 0 && bust_anim_node_trs(c, gid, f0, t0, s0) && bust_anim_node_trs(c, gid, f1, t1, s1)) {
				f32 q = frac > 0.0f ? frac : 0.0f;
				t = (vec3){ (f32)t0[0] + (f32)(t1[0] - t0[0]) * q, (f32)t0[1] + (f32)(t1[1] - t0[1]) * q, (f32)t0[2] + (f32)(t1[2] - t0[2]) * q };
				sx = ((f32)s0[0] + (f32)(s1[0] - s0[0]) * q) / 4096.0f;
				sy = ((f32)s0[1] + (f32)(s1[1] - s0[1]) * q) / 4096.0f;
				sz = ((f32)s0[2] + (f32)(s1[2] - s0[2]) * q) / 4096.0f;
			}
			mat_trs_into(&a->pose[n], t, &R[n], (vec3){ sx, sy, sz });
		}
	}

	/* An alternate part takes its slot's default child's local transform (translation and clip rotation). */
	static mat4 alt_local[BUST_MAX_NODES];
	for (int p = 0; p < a->mesh.node_count; p++) {
		if (!a->hand_alt[p]) {
			continue;
		}
		int const d = bust_hand_default(a->code, p);
		if (d >= 0 && d < a->mesh.node_count) {
			alt_local[p] = a->pose[d];
		}
	}

	/* Accumulate down the hierarchy (parents come first in walk order). */
	for (int n = 0; n < a->mesh.node_count; n++) {
		int const parent = a->mesh.nodes[n].parent;
		if (parent >= 0 && parent < a->mesh.node_count) {
			mat4 world;
			mat_mul_into(&world, &a->pose[parent], &a->pose[n]);
			a->pose[n] = world;
		}
	}
	for (int p = 0; p < a->mesh.node_count; p++) {
		int const alt = a->hand_alt[p];
		if (alt && alt < a->mesh.node_count && bust_hand_default(a->code, p) >= 0) {
			a->pose[alt] = mat_mul(a->pose[p], alt_local[p]);
		}
	}
}

void bust_actor_apply_pose(bust_actor *const a, int const clip, int f0, int f1, f32 frac, int blend)
{
	if (!a->mesh.node_count) {
		return;
	}
	if (clip < 0 || clip >= a->anim.clip_count) {
		return;
	}
	bust_clip const *const c = &a->anim.clips[clip];
	actor_events(a, clip, ((f32)f0 + (f32)(f1 - f0) * (frac > 0.0f ? frac : 0.0f)) * (f32)(c->rate ? c->rate : 1));
	if (frac <= 0.0f || f1 == f0) {
		f1 = f0; frac = 0.0f;
	}
	/* the crossfade's weight (A_BLEND) and what it blends against: once a game frame in the original; under blend_clock
	 * every call of a game frame against the previous game frame's output: an armed miss's 0x200
	 * cap applied against the last call at every drawn frame, 144 Hz, would move the pose 54 % a game frame toward the miss
	 * clip instead of 12.5 %: the full move, fast and bouncing, in every edition) */
	f32 bw = blend < 0 ? 0.0f : blend >= 0x1000 ? 1.0f : (f32)blend / 4096.0f;
	if (a->blend_clock && a->blend_per_tick && bw < 1.0f) {
		bw = 1.0f - sqrtf(1.0f - bw);
	}
	mat4 const *prev = a->rot_out;
	f32 const *prev_morph = a->morph;
	if (a->blend_clock) {
		u32 const frame = a->blend_per_tick ? a->blend_tick : a->blend_tick >> 1;
		if (!a->base_valid || frame != a->blend_frame) {
			memcpy(a->rot_base, a->rot_out, sizeof a->rot_base);
			memcpy(a->morph_base, a->morph, sizeof a->morph_base);
			a->blend_frame = frame;
			a->base_valid = true;
		}
		prev = a->rot_base;
		prev_morph = a->morph_base;
	}
	s32 root0[3], root1[3];
	bust_anim_root(c, f0, root0);
	bust_anim_root(c, f1, root1);
	f32 root[3];
	for (int k = 0; k < 3; k++) {
		root[k] = ((f32)root0[k] + ((f32)root1[k] - (f32)root0[k]) * frac) * BUST_ROOT_TO_MODEL;
	}

	/* A crossfade frame's output is the same for every pose of it with the same keys (it blends against the frame's base):
	 * computed at the first, kept (rot_out, morph) for the others. Drawn between ticks, those are a tick's draws; on the
	 * ticks, the pose a pass begins with after the one its last tick ended with, and the ticks of one game frame. */
	static mat4 R[BUST_MAX_NODES];
	f32 const dsub = a->blend_clock && a->draw_sub > 0.0f && a->draw_sub < 1.0f ? a->draw_sub : 0.0f;
	bool const tick_kept = a->blend_clock && a->tk_valid && a->rot_valid && a->tk_frame == a->blend_frame && a->tk_clip == clip && a->tk_f0 == f0
		&& a->tk_f1 == f1 && a->tk_frac == frac && a->tk_blend == blend;
	bool had_out = a->tk_had_out;
	if (!tick_kept) {
		for (int n = 0; n < a->mesh.node_count; n++) {
			bust_node const *const nd = &a->mesh.nodes[n];
			bool const is_root = nd->parent < 0 || nd->parent >= a->mesh.node_count;
			int gid = -1;
			if (a->node_map && n < a->node_map_count) {
				gid = a->node_map[n];
			}
			/* node 0's local is the track-0 matrix: the group-0 rotation */
			if (n == 0 && gid < 0) {
				gid = 0;
			}
			/* the other roots keep their rest placement */
			if (is_root && n != 0) {
				gid = -1;
			}

			s16 e0[3], e1[3];
			if (gid < 0 || !bust_anim_node_eulers(c, gid, f0, f1, e0, e1)) {
				for (int k = 0; k < 3; k++) {
					e0[k] = e1[k] = nd->trs.euler[k];
				}
			}
			a->euler[n][0] = e0[0]; a->euler[n][1] = e0[1]; a->euler[n][2] = e0[2];
			mat_rotate_ps1_into(&R[n], e0[0], e0[1], e0[2]);
			if (frac > 0.0f) {
				mat4 R1;
				mat_rotate_ps1_into(&R1, e1[0], e1[1], e1[2]);
				blend_rot_into(&R[n], &R1, &R[n], frac);   /* tracks_blend(f1, f0, sub): f1 weighs `sub` */
			}
		}

		/* A glTF body's morph weights: the clip's (else the rest), between the two keys, crossfaded as the rotations are. */
		if (a->mesh.native && a->mesh.native_morph_count) {
			f32 q = frac > 0.0f ? frac : 0.0f;
			for (int t = 0; t < a->mesh.native_morph_count; t++) {
				f32 w = a->mesh.native_morph_rest[t];
				if (c->morph_channels && t < c->nmorph) {
					bust_channel const *ch = &c->morph_channels[t];
					int const i0 = f0 < ch->count ? f0 : ch->count - 1, i1 = f1 < ch->count ? f1 : ch->count - 1;
					w = ((f32)ch->values[i0] + (f32)(ch->values[i1] - ch->values[i0]) * q) / 4096.0f;
				}
				if (bw < 1.0f && a->morph_valid) {
					w = w * bw + prev_morph[t] * (1.0f - bw);
				}
				a->morph[t] = w;
			}
			a->morph_valid = true;
		}

		/* The crossfade with the previous pose (A_OUT_MATS): new * blend + previous * (1 - blend). */
		had_out = a->rot_valid;
		if (bw < 1.0f && a->rot_valid) {
			for (int n = 0; n < a->mesh.node_count; n++) {
				blend_rot_into(&R[n], &R[n], &prev[n], bw);
			}
		}
		memcpy(a->rot_out, R, (size_t)a->mesh.node_count * sizeof *R);

		a->rot_valid = true;
		a->tk_valid = a->blend_clock;
		a->tk_frame = a->blend_frame; a->tk_clip = clip; a->tk_f0 = f0; a->tk_f1 = f1; a->tk_frac = frac; a->tk_blend = blend;
		a->tk_had_out = had_out;
	} else if (dsub <= 0.0f) {
		memcpy(R, a->rot_out, (size_t)a->mesh.node_count * sizeof *R);
	}
	/* Drawn between ticks (scene.h draw_sub): the clip at the draw's time, crossfaded from this tick's output by
	 * 1 - (1 - w)^sub (whole with no crossfade); the root and a glTF joint's own TRS follow that sample too. */
	int const tick_f0 = f0;
	a->dangle_w = dsub > 0.0f ? ((f32)(a->blend_tick & 1u) + dsub) * 0.5f : -1.0f;   /* the dangles' steps are on the even ticks */
	a->draw_sub = 0.0f;
	if (dsub > 0.0f) {
		int d0 = a->draw_f0, d1 = a->draw_f1;
		f32 dq = a->draw_frac;
		if (dq <= 0.0f || d1 == d0) {
			d1 = d0; dq = 0.0f;
		}
		f32 const wd = bw < 1.0f && had_out ? 1.0f - powf(1.0f - bw, dsub) : 1.0f;
		for (int n = 0; n < a->mesh.node_count; n++) {
			bust_node const *const nd = &a->mesh.nodes[n];
			bool const isroot = nd->parent < 0 || nd->parent >= a->mesh.node_count;
			int gid = a->node_map && n < a->node_map_count ? a->node_map[n] : -1;
			if (n == 0 && gid < 0) {
				gid = 0;
			}
			if (isroot && n != 0) {
				gid = -1;
			}
			s16 e0[3], e1[3];
			if (gid < 0 || !bust_anim_node_eulers(c, gid, d0, d1, e0, e1)) {
				for (int k = 0; k < 3; k++) {
					e0[k] = e1[k] = nd->trs.euler[k];
				}
			}
			mat_rotate_ps1_into(&R[n], e0[0], e0[1], e0[2]);
			if (dq > 0.0f) {
				mat4 T1;
				mat_rotate_ps1_into(&T1, e1[0], e1[1], e1[2]);
				blend_rot_into(&R[n], &T1, &R[n], dq);
			}
			if (wd < 1.0f) {
				blend_rot_into(&R[n], &R[n], &a->rot_out[n], wd);
			}
		}
		bust_anim_root(c, d0, root0);
		bust_anim_root(c, d1, root1);
		for (int k = 0; k < 3; k++) {
			root[k] = ((f32)root0[k] + ((f32)root1[k] - (f32)root0[k]) * dq) * BUST_ROOT_TO_MODEL;
		}
		f0 = d0; f1 = d1; frac = dq;   /* the joints' own TRS below */
	}
	/* an overlay's turning node: its rest rotation turned about x (STRI 0x801db470 / 0x801db4b4: 0x8001dfac, 0x8004c0d0);
	 * a game frame takes the angle, then it gains the rate x dt (2) */
	{
		bust_char_def const *const sd = bust_content_character(a->code);
		bool const adv = a->dangle_frame != a->spin_frame;
		a->spin_frame = a->dangle_frame;
		for (int k = 0; sd && k < sd->spin.count && k < 2; k++) {
			if (!a->spin_on[k]) {
				continue;
			}
			if (adv) {
				a->spin_angle[k] = (s16)a->spin_next[k]; a->spin_next[k] += sd->spin.node[k].rate * 2;
			}
		}
	}
	for (int k = 0; k < 2; k++) {
		int n = a->spin_node[k];
		if (!a->spin_on[k] || n <= 0 || n >= a->mesh.node_count) {
			continue;
		}
		s16 const *e = a->mesh.nodes[n].trs.euler;
		R[n] = mat_mul(mat_rotate_ps1(a->spin_angle[k], 0, 0), mat_rotate_ps1(e[0], e[1], e[2]));
	}

	if (a->rig_on) {
		rig_pose(a, R, root);
	} else {
		pose_plain(a, R, root, c, f0, f1, frac);
	}
	a->clip = clip;
	a->keyframe = tick_f0;
	a->posed = true;
}

void bust_actor_apply_clip(bust_actor *const a, int const clip, int const keyframe)
{
	bust_actor_apply_pose(a, clip, keyframe, keyframe, 0.0f, 0x1000);
}

/* Places the camera and rebuilds its view matrix.
 *
 * The camera is an interface, so the orientation conventions — the stage's
 * Y-down world, its 1.5x X stretch — belong to the implementation and not
 * to the engine. See .claude/docs/Rendering.md for the original's form. */
void bust_camera_build(bust_camera *const c, bust_camera_impl const *const impl,
	bust_camera_placement const *const placement)
{
	if (!placement) {
		return;
	}
	c->eye = placement->eye;
	c->target = placement->target;
	c->roll = placement->roll;
	if (impl) {
		impl->build(impl, placement, &c->view, impl->user);
	}
}

mat4 bust_camera_view(bust_camera const *const c) { return c->view; }

mat4 bust_scene_view(bust_scene const *const s) { return s->cam.view; }

/* ── Emitting primitives ───────────────────────────────────────────────────── */

/* The GPU blend of a face's ABR (model.h bust_mesh_face): 0 = 0.5 B + 0.5 F, 1 = B + F, 2 = B - F, 3 = B + F / 4. The flag's mode m is
 * ABR = m - 1 (extract_stage_mesh). */
static bust_blend face_blend(int const abr)
{
	switch (abr) {
	case 0: return BUST_BLEND_AVG;
	case 1: return BUST_BLEND_ADDITIVE;
	case 2: return BUST_BLEND_SUBTRACTIVE;
	case 3: return BUST_BLEND_QUARTER;
	default: return BUST_BLEND_OPAQUE;
	}
}

/* Submits a polygon given in view space: cut at the projection's near plane,
 * projected, and handed to the renderer. `tmpl` carries everything but the
 * vertices. A polygon that needed no cut goes out as it came (three or four
 * vertices); a cut one has up to five, which are fanned into triangles. */
/* >= 0: every polygon emitted by emit_view_poly gets this depth (the floor is the farthest layer after the sky). */
static s32 depth_override = -1;

/* An overlay's "OT n bins nearer" in the engine's depth: a polygon sorts by its corners' mean depth SZ * 0x155 >> 12
 * (about SZ / 12), and the GTE's OTZ is 0x155 * (SZ1 + SZ2 + SZ3) >> 12 (about SZ / 4), so one depth unit is 3 OT bins.
 * Offsets given in bytes of the OT are 4 bytes a bin. (n * 16 would be 48x too much, putting
 * HIRO's screen and the billboards in front of the dancers.) */
#define OT_NEARER(depth, bins) ((depth) > (s32)(bins) / 3 ? (depth) - (s32)(bins) / 3 : 0)
/* Subtracted from every projected depth (not past 0): a composite slot's decal sits one unit nearer than its underlay, so a Z
 * buffer keeps it (the sort already draws it second, on the submission order); a world quad's OT slots. */
static s32 depth_bias;

static void emit_view_poly(bust_renderer *const r, bust_projection const *const proj,
	bust_poly const *const tmpl, bust_clip_vtx const *const v, int n, bool const persp)
{
	bust_clip_vtx cut[BUST_CLIP_MAX];
	int m = bust_clip_near(v, n, proj->near, cut);
	if (m == 0) {
		return;
	}
	bust_poly p[3];
	int np = 0;
	/* Corner indices of each output polygon: a quad or triangle as it is,
	 * a longer one as a fan from vertex 0. */
	if (m <= 4) {
		p[0] = *tmpl;
		p[0].nverts = m;
		np = 1;
	} else {
		for (int tri = 0; tri < m - 2; tri++) {
			if (np >= 3) {
				break;
			}
			p[np] = *tmpl;
			p[np].nverts = 3;
			np++;
		}
	}
	for (int j = 0; j < np; j++) {
		int idx[4];
		if (m <= 4) {
			for (int k = 0; k < m; k++) {
				idx[k] = k;
			}
		} else {
			idx[0] = 0; idx[1] = j + 1; idx[2] = j + 2;
		}
		for (int k = 0; k < p[j].nverts; k++) {
			bust_clip_vtx const *c = &cut[idx[k]];
			bust_projected pr;
			proj->project_view(proj, c->p, &pr, proj->user);
			p[j].x[k] = pr.x;
			p[j].y[k] = pr.y;
			p[j].depth[k] = depth_override >= 0 ? depth_override : pr.depth > depth_bias ? pr.depth - depth_bias : 0;
			p[j].vz[k] = persp ? pr.vz : 0.0f;
			p[j].zdist[k] = depth_override >= 0 ? 0.0f : pr.vz;
			p[j].u[k] = c->u;
			p[j].v[k] = c->v;
			for (int ch = 0; ch < 3; ch++) {
				f32 const cv = c->c[ch] + 0.5f;
				u8 q = cv < 0.0f ? 0 : cv > 255.0f ? 255 : (u8)cv;
				if (ch == 0) {
					p[j].r[k] = q;
				} else if (ch == 1) {
					p[j].g[k] = q;
				} else {
					p[j].b[k] = q;
				}
			}
			if (tmpl->light[0]) {   /* a lit face's (emit_face): every corner has one, the cut's between them */
				f32 const lv = c->c[3] + 0.5f;
				p[j].light[k] = lv < 1.0f ? 1 : lv > 255.0f ? 255 : (u8)lv;
			}
		}
		bust_gfx_submit(r, &p[j]);
	}
}

/* Each node's light matrix LLM = (L x R) >> 12 with R the node's composed pure rotation (the local rotations down the hierarchy):
 * validated against the frozen battle RAM's node + 0x4c matrices (tests/test_light_oracle.c, within 476 of 4096). */
void bust_actor_node_lights(bust_actor const *const a, bust_light const *const l, s16 llm[][3][3])
{
	static f32 Rw[BUST_MAX_NODES][3][3];
	for (int n = 0; n < a->mesh.node_count && n < BUST_MAX_NODES; n++) {
		int const par = a->mesh.nodes[n].parent;
		mat4 const *const loc = a->posed ? &a->rot_out[n] : &a->mesh.nodes[n].world;
		f32 Rl[3][3];
		for (int i = 0; i < 3; i++) {
			for (int j = 0; j < 3; j++) {
				Rl[i][j] = loc->m[i][j];
			}
		}
		if (!a->posed) {
			/* an unposed actor: the node's world matrix, columns normalised */
			for (int j = 0; j < 3; j++) {
				f32 const len = sqrtf(Rl[0][j] * Rl[0][j] + Rl[1][j] * Rl[1][j] + Rl[2][j] * Rl[2][j]);
				for (int i = 0; i < 3; i++) {
					Rl[i][j] = len > 0 ? Rl[i][j] / len : (i == j);
				}
			}
			memcpy(Rw[n], Rl, sizeof(Rl));
		} else if (par >= 0 && par < n) {
			for (int i = 0; i < 3; i++) {
				for (int j = 0; j < 3; j++) {
					f32 sum = 0;
					for (int k = 0; k < 3; k++) {
						sum += Rw[par][i][k] * Rl[k][j];
					}
					Rw[n][i][j] = sum;
				}
			}
		} else {
			memcpy(Rw[n], Rl, sizeof(Rl));
		}
		bust_light_node_matrix(l, Rw[n], llm[n]);
	}
	/* an alternate part is lit as the default child it replaces */
	for (int p = 0; p < a->mesh.node_count && p < BUST_MAX_NODES; p++) {
		int const alt = a->hand_alt[p], d = alt ? bust_hand_default(a->code, p) : -1;
		if (d >= 0 && alt < a->mesh.node_count) {
			memcpy(llm[alt], llm[d], sizeof llm[d]);
		}
	}
}

static bool const *g_hide_node;   /* the stage nodes that have flown away (FRIE), or NULL */
static vec3 const *g_morph_off;   /* the drawn glTF body's morph offsets by vertex (actor_morph), or NULL */

/* A glTF body's morph offsets by vertex under its posed weights (shared, valid until the next call); NULL without morphs. */
static vec3 const *actor_morph(bust_actor const *const a)
{
	bust_mesh const *m = &a->mesh;
	if (!m->native || !m->native_morph_delta_count || !a->morph_valid) {
		return NULL;
	}
	static vec3 *off;
	static int cap;
	if (m->native_vert_count > cap) {
		vec3 *const nb = bust_realloc(off, (size_t)m->native_vert_count * sizeof *nb);
		if (!nb) {
			return NULL;
		}
		off = nb;
		cap = m->native_vert_count;
	}
	memset(off, 0, (size_t)m->native_vert_count * sizeof *off);
	for (int i = 0; i < m->native_morph_delta_count; i++) {
		bust_morph_delta const *const d = &m->native_morph[i];
		f32 const w = a->morph[d->target];
		if (w != 0.0f && (int)d->vert < m->native_vert_count) {
			off[d->vert] = v3_add(off[d->vert], v3_scale(d->d, w));
		}
	}
	return off;
}

vec3 bust_actor_native_corner(bust_actor const *a, int const face, int k)
{
	bust_mesh const *m = &a->mesh;
	bust_native_face const *const f = &m->native_faces[face];
	vec3 lp = f->local[k];
	for (int i = 0; a->morph_valid && i < m->native_morph_delta_count; i++) {
		if ((s32)m->native_morph[i].vert == f->shade[k]) {
			lp = v3_add(lp, v3_scale(m->native_morph[i].d, a->morph[m->native_morph[i].target]));
		}
	}
	return bust_mesh_corner_point(m, a->pose, f->vnode[k], lp);
}

/* One mesh's emission state for emit_face. */
typedef struct {
	bust_renderer *r;
	bust_mesh const *m;
	mat4 const *pose;
	bust_projection const *proj;
	bool persp;
	bool stage;
	bust_light const *light;
	s16 const (*llm)[3][3];
	s32 const *fog_ir0;   /* per node, or NULL */
	struct mesh_cache *mc;   /* the emitting thread's caches */
	struct mesh_out *out;    /* a piece on a thread keeps its polygons here, in order (NULL: submitted as they are made) */
	s32 stage_shift;         /* a stage face's ordering-table bucket this many farther (bust_scene.stage_depth_shift) */
	f32 const *layer_under;  /* the stage's layers in force: each one's under node's sort depth (NULL: none) */
} emit_ctx;

/* One mesh pass's caches (emit_mesh): a vertex record is shared by several faces' corners, a shade record by several
 * corners, and the same one under the same node gives the same result within the pass (the pose and the lights are
 * fixed through it). An entry is valid when its stamp is the pass's; the node it was made for is checked too (a type-2
 * instance draws its source's records under its own matrix). Each thread has its own (a mesh drawn on several threads,
 * emit_mesh: nothing is shared between them, and a record two threads meet is made by each). */
typedef struct mesh_cache {
	u32 epoch;   /* g_mesh_epoch when its stamps were last cleared */
	u32 stamp;   /* the pass its entries are compared with */
	struct { u32 stamp; int node; bust_projected pr; } *proj;
	u32 proj_cap;
	struct { u32 stamp; int node; u8 rgb[3], light; } *lit;
	u32 lit_cap;
	/* each node's matrix in the projection's integers (bust_projection.matrix), made at its first vertex of the pass */
	s32 node_im[BUST_MAX_NODES][3][4];
	u32 node_im_stamp[BUST_MAX_NODES];
	u32 listed;   /* mesh_caches.set when it was entered there */
} mesh_cache;
static _Thread_local mesh_cache t_mesh_cache;
/* The threads' caches, for caches_out: a thread enters its own at its first mesh. `set` is raised when the list is emptied
 * (the pool's threads end, and their caches with them). */
static struct {
	mesh_cache *of[BUST_POOL_MAX + 1];
	_Atomic u32 count;
	u32 set;
} mesh_caches = { .set = 1 };
static u32 g_mesh_pass;        /* the running pass's stamp, never 0 */
static u32 g_mesh_epoch = 1;   /* raised when the stamps wrap: every thread's cache then forgets its entries */

/* A piece's polygons, kept in the order its faces gave them. */
typedef struct mesh_out {
	bust_poly *p;
	int n, cap;
} mesh_out;

enum { MESH_PIECES = 16 };   /* the most pieces a mesh's faces are cut into for the threads */
static mesh_out g_mesh_out[MESH_PIECES];

static bool cache_reserve(void **const buf, u32 *const cap, u32 n, size_t const elem)
{
	if (n <= *cap) {
		return true;
	}
	void *const nb = bust_realloc(*buf, (size_t)n * elem);
	if (!nb) {
		return false;
	}
	memset((char *)nb + (size_t)*cap * elem, 0, (size_t)(n - *cap) * elem);   /* stamp 0: never a pass's */
	*buf = nb;
	*cap = n;
	return true;
}

/* The buffers of every thread's cache freed, for a caller no piece of a mesh runs under: each is made again at its thread's
 * next mesh. */
static void caches_out(void)
{
	u32 const n = mesh_caches.count;
	for (u32 i = 0; i < n && i < BUST_ARRAY_LEN(mesh_caches.of); i++) {
		mesh_cache *const mc = mesh_caches.of[i];
		bust_free(mc->proj); bust_free(mc->lit);
		mc->proj = NULL; mc->lit = NULL;
		mc->proj_cap = mc->lit_cap = 0;
	}
}

/* The light model of this render (bust_scene.light_model): 0 the original's NCDS, 1 SOFT. */
static int g_light_model;

/* The stage's layers of this render (bust_scene.layers under the REFINED depth; NULL: none). */
static s8 const *g_layer_of;
static s16 const *g_layer_node;
static int g_layer_count;
/* The stage's faces are tested against the scene's depth in this render (gfx.h BUST_DEPTH_SCENE under the float
 * projection), but a layer's under node's and the floor's layer's: those are painted in their place. */
static bool g_stage_depth;

static inline bool stage_zgroup(int const node)
{
	if (!g_stage_depth) {
		return false;
	}
	for (int k = 0; k < g_layer_count; k++) {
		if (g_layer_node[k] == node) {
			return false;
		}
	}
	return true;
}

#define OT_BUCKET_DEPTH (4.0f * 341.0f / 4096.0f)   /* an ordering-table bucket in sort-depth units */

/* A stage face's sort depth from its two bucket corners' SZ. */
static inline f32 bucket_depth(s32 const za, s32 const zc, s32 const shift)
{
	s32 const bucket = ((za + zc) >> 3) + shift;
	return bucket > 0 ? (f32)bucket * OT_BUCKET_DEPTH : 0.0f;
}

/* A layer's upper face the sort would paint before the under node (`depth` farther than `under`): painted after it
 * instead, in one of 40 places inside the bucket before the under node's, farther faces first as the sort had them
 * (a place a bucket up to 20 buckets past the under node, then a place every 5). The places are 1 / 128 of a depth
 * unit apart: the renderer's sort key holds 1 / 256 at these depths (gfx.c key_bits_of). */
static inline f32 layer_depth(f32 depth, f32 const under)
{
	if (!(depth > under)) {
		return depth;
	}
	s32 const d = (s32)lroundf((depth - under) / OT_BUCKET_DEPTH);
	if (d < 1) {
		return depth;
	}
	s32 place = d <= 20 ? d : 20 + (d - 16) / 5;
	if (place > 40) {
		place = 40;
	}
	return under - (f32)(41 - place) / 128.0f;
}

/* Projects and submits one face of the mesh's face list (model.h bust_mesh_faces): the corners through their own
 * node's matrix, the colour from the shade table (lit by the GTE's NCDS when the actor is lit) or the face's literal
 * rgb. */
static void emit_face(bust_mesh_face const *const f, void *const user)
{
	emit_ctx const *c = (emit_ctx const *)user;
	bust_projection const *const proj = c->proj;
	mesh_cache *const mc = c->mc;
	if (bust_gfx_poly_dump) {   /* the debug dump's tags of this face */
		bust_gfx_dump_tag = c->stage ? f->node : 100 + f->node;
		bust_gfx_dump_face[0] = f->slot; bust_gfx_dump_face[1] = f->prim; bust_gfx_dump_face[2] = f->part;
		for (int k = 0; k < 4; k++) {
			bust_gfx_dump_col[k] = k < f->nverts && f->colour == BUST_FACE_SHADE ? f->col[k] : -1;
		}
	}
	/* the constant part of a mesh face's polygon, copied; the corners are written below */
	static bust_poly const face_init = { .cull_cw = true };   /* one winding for every mesh, as the original's packer tests NCLIP's sign the same way */
	bust_poly p = face_init;
	int const nverts = f->nverts < 4 ? f->nverts : 4;   /* the corners the polygon has room for: a face has three or four */
	p.nverts = nverts;
	p.double_sided = f->double_sided;
	/* a dancer's (or a companion's) face: BUST_DEPTH_DANCERS tests it against the others; BUST_DEPTH_SCENE the stage's too */
	p.zgroup = !c->stage || (!f->backmost && stage_zgroup(f->node));
	bool const use_view = proj->to_view && proj->project_view;
	/* a pair's decal (0x9c / 0x9e, and 0xa4 / 0xa6) one bin nearer than its underlay, which it must cover */
	s32 const bias = f->part == 0 && !c->stage && (f->slot == 0x9c || f->slot == 0x9e || f->slot == 0xa4 || f->slot == 0xa6) ? 1 : 0;
	bust_clip_vtx cv[4];
	s32 face_sz[4] = { 0, 0, 0, 0 };   /* the corners' raw SZ (the OT bucket below) */
	for (int k = 0; k < nverts; k++) {
		vec3 const lp = g_morph_off ? v3_add(f->local[k], g_morph_off[f->vert[k]]) : f->local[k];
		if (use_view) {
			proj->to_view(proj, &c->pose[f->vnode[k]], lp, &cv[k].p, proj->user);
		} else {
			bust_projected pr;
			s32 const vr = f->vrec[k];
			if (vr >= 0 && (u32)vr < mc->proj_cap && mc->proj[vr].stamp == mc->stamp && mc->proj[vr].node == f->vnode[k]) {
				pr = mc->proj[vr].pr;
			} else {
				int const vn = f->vnode[k];
				if (proj->project_im && vn >= 0 && vn < BUST_MAX_NODES) {
					if (mc->node_im_stamp[vn] != mc->stamp) {
						proj->matrix(&c->pose[vn], mc->node_im[vn]); mc->node_im_stamp[vn] = mc->stamp;
					}
					proj->project_im(proj, mc->node_im[vn], lp, &pr);
				} else {
					proj->project(proj, &c->pose[vn], lp, &pr, proj->user);
				}
				if (vr >= 0 && (u32)vr < mc->proj_cap) {
					mc->proj[vr].stamp = mc->stamp; mc->proj[vr].node = f->vnode[k]; mc->proj[vr].pr = pr;
				}
			}
			p.x[k] = pr.x;
			p.y[k] = pr.y;
			p.depth[k] = f->backmost ? 0xfff0 : pr.depth > bias ? pr.depth - bias : 0;
			face_sz[k] = pr.sz;
		}
	}
	/* A back face on the screen (the original projection: its corners are final) is dropped before it is lit: the frame
	 * would drop it (bust_gfx_culled); so is a face wholly outside the picture (bust_gfx_offscreen). The debug dump keeps
	 * every face. */
	if (!use_view && !bust_gfx_poly_dump && (bust_gfx_culled(c->r, &p) || bust_gfx_offscreen(c->r, &p))) {
		return;
	}
	for (int k = 0; k < nverts; k++) {
		if (f->textured) {
			p.u[k] = f->u[k];
			p.v[k] = f->v[k];
		}
		if (f->colour == BUST_FACE_RGB) {
			p.r[k] = f->rgb[0];
			p.g[k] = f->rgb[1];
			p.b[k] = f->rgb[2];
		} else {
			u32 const col = bust_mesh_shade_colour(c->m, f->col[k]);
			p.r[k] = (u8)(col & 0xff);
			p.g[k] = (u8)((col >> 8) & 0xff);
			p.b[k] = (u8)((col >> 16) & 0xff);
			if (c->light && c->llm) {
				/* the GTE's NCDS on the corner's normal record (model/light.h) */
				s32 nrm[3];
				u8 base[3] = { p.r[k], p.g[k], p.b[k] }, lit[3];
				/* the light pass lights each node's records with that node's light matrix; a face at a seam uses its
				 * neighbour's records, lit by the neighbour (the face's own matrix darkened FRIE's chest: test_char_pool) */
				int ln = bust_mesh_shade_node(c->m, f->col[k]);
				if (ln < 0 || ln >= BUST_MAX_NODES) {
					ln = f->node;
				}
				u32 const sk = f->col[k];
				if (sk < mc->lit_cap && mc->lit[sk].stamp == mc->stamp && mc->lit[sk].node == ln) {
					p.r[k] = mc->lit[sk].rgb[0];
					p.g[k] = mc->lit[sk].rgb[1];
					p.b[k] = mc->lit[sk].rgb[2];
					p.light[k] = mc->lit[sk].light;
					continue;
				}
				bust_mesh_shade_raw(c->m, f->col[k], nrm);
				/* the light alone (bust_poly.light): the same pass on a grey base of 128, its brightest channel */
				u8 const grey[3] = { 128, 128, 128 };
				u8 alone[3];
				if (g_light_model == 1) {
					bust_light_ncd_soft(c->llm[ln], c->light, nrm[0], nrm[1], nrm[2], bust_mesh_shade_sqr(c->m, f->col[k]), base, lit);
					bust_light_ncd_soft(c->llm[ln], c->light, nrm[0], nrm[1], nrm[2], bust_mesh_shade_sqr(c->m, f->col[k]), grey, alone);
				} else {
					bust_light_ncd_sqr(c->llm[ln], c->light, nrm[0], nrm[1], nrm[2], bust_mesh_shade_sqr(c->m, f->col[k]), base, lit);
					bust_light_ncd_sqr(c->llm[ln], c->light, nrm[0], nrm[1], nrm[2], bust_mesh_shade_sqr(c->m, f->col[k]), grey, alone);
				}
				u8 const top = alone[0] > alone[1] ? (alone[0] > alone[2] ? alone[0] : alone[2]) : (alone[1] > alone[2] ? alone[1] : alone[2]);
				p.light[k] = (u8)(1 + (top + 1) / 2);   /* 1 + strength x 64: top / 128 x 64, rounded */
				if (c->fog_ir0) {
					/* NCDT depth cue towards a black far colour: the record's owner's IR0, as its light (the light pass runs per
					 * node with the IR0 its vertex transform left; a seam corner keeps its owner's, or the seam shows a step) */
					s32 const ir0 = c->fog_ir0[ln];
					for (int ch = 0; ch < 3; ch++) {
						lit[ch] = (u8)(lit[ch] - ((lit[ch] * ir0) >> 12));
					}
				}
				p.r[k] = lit[0];
				p.g[k] = lit[1];
				p.b[k] = lit[2];
				if (sk < mc->lit_cap) {
					mc->lit[sk].stamp = mc->stamp; mc->lit[sk].node = ln; memcpy(mc->lit[sk].rgb, lit, 3); mc->lit[sk].light = p.light[k];
				}
			}
		}
	}
	if (f->textured) {
		p.texture = f->texture;
		p.clut_row = f->clut_row;
	}
	p.blend = face_blend(f->abr);
	/* the original's OT bin: two corners' depths, `(z[a] + z[b]) >> 3` (the packers, .claude/docs/decomp/d_80029fb0.md), not every
	 * corner's: a large roof triangle bucketed on its two far corners sorts behind a hand just over it (ROBO) */
	if (f->sort_k[0] >= 0 && f->sort_k[1] >= 0) {
		/* the OT bucket (SZa + SZc) >> 3 of the raw SZs, three times finer than the depth units (KAPO's sky: 28 of
		 * 30 pairs of overlapping faces drawn in the other order were ties of the coarser depth), the decal's one bucket
		 * nearer; in depth units */
		s32 za, zc;
		if (use_view) {
			bust_projected pa, pb;
			proj->project_view(proj, cv[f->sort_k[0]].p, &pa, proj->user);
			proj->project_view(proj, cv[f->sort_k[1]].p, &pb, proj->user);
			za = pa.sz; zc = pb.sz;
		} else {
			za = face_sz[f->sort_k[0]]; zc = face_sz[f->sort_k[1]];
		}
		s32 const bucket = ((za + zc) >> 3) - bias + (c->stage ? c->stage_shift : 0);
		p.sort_set = true;
		p.sort_depth = bucket > 0 ? (f32)bucket * 4.0f * 341.0f / 4096.0f : 0.0f;
		if (c->layer_under && f->node < BUST_MAX_NODES && g_layer_of[f->node] >= 0) {
			p.sort_depth = layer_depth(p.sort_depth, c->layer_under[g_layer_of[f->node]]);
		}
	}
	if (use_view) {
		for (int k = 0; k < nverts; k++) {
			cv[k].u = p.u[k];
			cv[k].v = p.v[k];
			cv[k].c[0] = p.r[k];
			cv[k].c[1] = p.g[k];
			cv[k].c[2] = p.b[k];
			cv[k].c[3] = p.light[k];
		}
		depth_bias = bias;
		s32 const keep = depth_override;
		if (f->backmost) {
			depth_override = 0xfff0;   /* a stage's floor face: the floor's layer */
		}
		emit_view_poly(c->r, proj, &p, cv, nverts, c->persp);
		depth_override = keep;
		depth_bias = 0;
	} else if (c->out) {
		if (c->out->n < c->out->cap) {
			c->out->p[c->out->n++] = p;   /* a worker's run: the caller submits them in order */
		}
	} else if (!bust_gfx_poly_dump) {
		bust_gfx_submit_front(c->r, &p);   /* tested above */
	} else {
		bust_gfx_submit(c->r, &p);
	}
}

/* The depth cue's DQA / DQB in the battle (fitted to the stage colours: black from depth 12288 to 16384). */
enum {
	BUST_FOG_DQA = -0x8000,
	BUST_FOG_DQB = 0x4000000,
};
static bool g_fog;

/* IR0 per node: the light pass's NCDT reads the IR0 the vertex transform left, i.e. the depth cue of the node's last own
 * vertex. */
static void node_fog(bust_mesh const *m, mat4 const *const pose, bust_projection const *const proj, s32 *const ir0)
{
	u32 const h = proj->h > 0 ? (u32)proj->h : 384;
	for (int n = 0; n < m->node_count && n < BUST_MAX_NODES; n++) {
		ir0[n] = 0;
		u32 const nv = m->layouts[n].vert_count;
		if (!nv) {
			continue;
		}
		bust_svector const v = bust_mesh_vert(m, n, (int)nv - 1);
		f32 z = mat_transform_point(pose[n], v3((f32)v.x, (f32)v.y, (f32)v.z)).z;
		u32 const sz = z <= 0 ? 0 : z >= 65535.0f ? 0xffff : (u32)z;
		s64 const mac = (s64)BUST_FOG_DQB + (s64)BUST_FOG_DQA * bust_gte_div(h, sz);
		s64 const v0 = mac >> 12;
		ir0[n] = (s32)(v0 < 0 ? 0 : v0 > 0x1000 ? 0x1000 : v0);
	}
}

/* A mesh's decoded faces (emit_mesh), for one texture map; a few meshes kept (the stage and the dancers). */
enum {
	FACE_LISTS = 6,
	FACE_LIST_TIMS = 64,
};
typedef struct {
	bust_mesh const *m;
	u32 generation;
	bust_face_texmap tm;
	u32 tim_texture[FACE_LIST_TIMS];
	bust_mesh_face *faces;
	int count, cap;
	u32 used;   /* the pass it last served, for the replacement */
	u32 cost_us;   /* what one thread last took to emit it (0: not measured); emit_mesh shares a slow one between threads */
	u32 passes;    /* since that was measured */
} face_list;
static face_list face_lists[FACE_LISTS];
static u32 face_list_clock;

static void collect_face(bust_mesh_face const *const f, void *const user)
{
	face_list *const fl = (face_list *)user;
	if (fl->count == fl->cap) {
		int const nc = fl->cap ? fl->cap * 2 : 512;
		bust_mesh_face *n = bust_realloc(fl->faces, (size_t)nc * sizeof *n);
		if (!n) {
			fl->cap = -1; return;
		}
		fl->faces = n;
		fl->cap = nc;
	}
	if (fl->cap > 0) {
		fl->faces[fl->count++] = *f;
	}
}

static void count_face(bust_mesh_face const *const f, void *const user)
{
	(void)f;
	(*(int *)user)++;
}

static bool same_texmap(face_list const *const fl, bust_face_texmap const *const tm)
{
	if (fl->tm.is_stage != tm->is_stage || fl->tm.char_texture != tm->char_texture || fl->tm.char_texture2 != tm->char_texture2
		|| fl->tm.char_texture3 != tm->char_texture3
		|| fl->tm.tim_count != tm->tim_count || (fl->tm.tim_texture == NULL) != (tm->tim_texture == NULL)) {
		return false;
	}
	for (int i = 0; i < tm->tim_count; i++) {
		if (tm->tim_texture && fl->tim_texture[i] != tm->tim_texture[i]) {
			return false;
		}
	}
	return true;
}

/* What the renderer does not hold of the round's meshes, freed: their decoded faces (a list is 230 bytes a face, and an old
 * round's stayed until its place was wanted), the threads' caches and the pieces' polygons. */
static void lists_out(void)
{
	for (int i = 0; i < FACE_LISTS; i++) {
		bust_free(face_lists[i].faces);
	}
	memset(face_lists, 0, sizeof face_lists);
	caches_out();
	for (int j = 0; j < MESH_PIECES; j++) {
		bust_free(g_mesh_out[j].p);
	}
	memset(g_mesh_out, 0, sizeof g_mesh_out);
}

size_t bust_scene_mesh_bytes(void)
{
	size_t n = 0;
	for (int i = 0; i < FACE_LISTS; i++) {
		n += face_lists[i].cap > 0 ? (size_t)face_lists[i].cap * sizeof *face_lists[i].faces : 0;
	}
	for (u32 i = 0; i < mesh_caches.count && i < BUST_ARRAY_LEN(mesh_caches.of); i++) {
		mesh_cache const *const mc = mesh_caches.of[i];
		n += (size_t)mc->proj_cap * sizeof *mc->proj + (size_t)mc->lit_cap * sizeof *mc->lit;
	}
	for (int j = 0; j < MESH_PIECES; j++) {
		n += (size_t)g_mesh_out[j].cap * sizeof *g_mesh_out[j].p;
	}
	return n;
}

/* The mesh's faces under the texture map: the kept list, else decoded now; NULL when it cannot be kept (the caller walks
 * the mesh itself). */
static face_list *faces_of(bust_mesh const *m, bust_face_texmap const *const tm)
{
	if (!tm || tm->tim_count > FACE_LIST_TIMS || tm->tim_count < 0) {
		return NULL;
	}
	face_list_clock++;
	face_list *slot = NULL;
	for (int i = 0; i < FACE_LISTS; i++) {
		face_list *const fl = &face_lists[i];
		if (fl->m == m && fl->generation == bust_mesh_generation && same_texmap(fl, tm)) {
			fl->used = face_list_clock; return fl;
		}
	}
	for (int i = 0; i < FACE_LISTS; i++) {   /* the least recently used, an empty one first */
		if (!slot || face_lists[i].used < slot->used) {
			slot = &face_lists[i];
		}
	}
	slot->m = m;
	slot->generation = bust_mesh_generation;
	slot->tm = *tm;
	for (int i = 0; i < tm->tim_count; i++) {
		slot->tim_texture[i] = tm->tim_texture ? tm->tim_texture[i] : 0;
	}
	slot->count = 0;
	if (slot->cap < 0) {
		slot->cap = 0;
	}
	slot->used = face_list_clock;
	/* counted first, so that the list is one block of its size from the start: grown by doubling, a dancer's 1,600 faces
	 * asked for 120, 240 and 480 KB in turn, and what was let go was of no use to the blocks that followed */
	int faces = 0;
	bust_mesh_faces(m, NULL, tm, NULL, count_face, &faces);
	if (faces > slot->cap) {
		bust_mesh_face *const room = bust_realloc(slot->faces, (size_t)faces * sizeof *room);
		if (room) {
			slot->faces = room;
			slot->cap = faces;
		}
	}
	bust_mesh_faces(m, NULL, tm, NULL, collect_face, slot);
	if (slot->cap < 0) {
		slot->m = NULL; return NULL;
	}
	if (slot->count && slot->count < slot->cap) {   /* a list is held as long as its mesh is drawn: no more than its faces */
		bust_mesh_face *const fit = bust_realloc(slot->faces, (size_t)slot->count * sizeof *fit);
		if (fit) {
			slot->faces = fit;
			slot->cap = slot->count;
		}
	}
	return slot;
}

/* ── a mesh on the GPU ─────────────────────────────────────────────────────── */

/* A mesh the renderer's back end transforms itself (gfx.h "GPU meshes"): its faces' corners are handed over once, in
 * the order emit_faces walks them, and a draw gives each node's matrix and light and each face's ordering-table bucket,
 * which is all that is left of the mesh pass here (two distances a face, from the vertices its packer buckets it on).
 * The picture is emit_face's. A mesh is kept per texture map and per draw of it in a frame (a prop drawn twice has two
 * sets of nodes). Not for a glTF mesh (its floats, blended vertices and morphs), nor one whose values do not fit the
 * corner's fields: those are projected here as ever. */
typedef struct { s16 p[3]; u16 node; } gpu_zvert;      /* a vertex some face is bucketed on */
/* its two bucket vertices, its node, a decal's bucket nearer; the same two as the renderer's points (gpu_mesh.points_z);
 * and for a stage's mesh a chip transforms (chip_stage_faces), whether the chip's depth orders it */
typedef struct { u32 a, c; u16 node; u8 bias; u8 grouped; u16 pa, pc; } gpu_face;

typedef struct {
	bust_mesh const *m;
	bust_face_texmap tm;
	u32 tim_texture[FACE_LIST_TIMS];
	int handle;        /* the renderer's; 0: not on the GPU */
	int nodes;
	u32 drawn;         /* the frame that last drew it: the next draw of the same mesh in that frame takes another */
	gpu_zvert *zv;
	gpu_face *f;
	int zv_count, faces;
	bool blended;      /* a face is semi-transparent: bucketed under the whole depth buffer too (gfx.c twod_last) */
	bool points_z;     /* the renderer transforms the mesh itself and gives its points' SZ3 (gfx.h bust_gfx_mesh_points_sz):
	                    * the faces' pa, pc name them and no bucket vertex is transformed here */
	bool chip_stage;   /* a stage's mesh whose faces are a chip's (chip_stage_faces): gpu_face.grouped says each one's kind */
} gpu_mesh;

static gpu_mesh gpu_meshes[BUST_MESH_MAX];
static int gpu_mesh_count;

/* The stage's floor as a mesh of the same kind (floor_gpu): a face a drawn tile, under one node (the view). */
typedef struct {
	bust_floor_table const *ft;   /* the table and texture it was made for; NULL: not made yet */
	u32 tex;
	int handle;                   /* the renderer's; 0: the floor stays on the CPU */
	int faces;
	u32 drawn;                    /* the frame that last drew it (a second draw in that frame is the CPU's) */
	u16 *tile;                    /* a face's tile */
	s16 *row;                     /* and its palette row this frame */
	u32 *face;                    /* the frame's faces and their sort depths */
	f32 *depth;
} gpu_floor;
static gpu_floor g_floor;

/* A body's shadow as a layer of the renderer's (shadow_gpu): a face a piece's face, a node a piece. */
enum { SHADOW_MESHES = 2 * BUST_MAX_PLAYERS };
typedef struct {
	bust_mesh const *m;   /* the body it was made for; NULL: free */
	int handle;           /* the renderer's; 0: the shadow stays polygons */
	int pieces, faces;
	u32 drawn;            /* the frame that last drew it (a second draw in that frame is polygons) */
	u32 *face;            /* every face's number, and the shadows' depth for each */
	f32 *depth;
} gpu_shadow;
static gpu_shadow g_shadow[SHADOW_MESHES];
static bust_renderer const *gpu_renderer;   /* whose meshes these are */
static u32 gpu_generation, gpu_epoch;       /* bust_mesh_generation and the renderer's epoch they were made under */
static bool g_gpu_mesh;                     /* this render's bust_scene.gpu_mesh */
static bool g_measure_meshes;               /* and its measure_meshes */

static bool gpu_same_texmap(gpu_mesh const *const g, bust_face_texmap const *const tm)
{
	if (g->tm.is_stage != tm->is_stage || g->tm.char_texture != tm->char_texture || g->tm.char_texture2 != tm->char_texture2
		|| g->tm.char_texture3 != tm->char_texture3
		|| g->tm.tim_count != tm->tim_count || (g->tm.tim_texture == NULL) != (tm->tim_texture == NULL)) {
		return false;
	}
	for (int i = 0; i < tm->tim_count; i++) {
		if (tm->tim_texture && g->tim_texture[i] != tm->tim_texture[i]) {
			return false;
		}
	}
	return true;
}

static bool fits_s16(f32 const v) { return v >= -32768.0f && v <= 32767.0f && v == (f32)(s32)v; }

/* The records' outline normals (gfx.h bust_mesh_rec.onrm, BUST_MVTX_HULL): at each point of a node, the mean of the
 * normals of the single-sided faces that have a corner there, each weighted by its angle at the corner, so that the
 * faces around a point are pushed out one way and an outline's hull stays closed along their edges whatever their own
 * shading normals are (a flat-shaded box, an unlit set). A face counts where its corners share the corner's node (the
 * normal is the node's model space's). A face whose corners all got one is marked. */
static void outline_normals(bust_mesh_rec *const v, int const n)
{
	typedef struct { s16 node, p[3]; bool used; f32 sum[3]; } slot;
	u32 cap = 64;
	while (cap < (u32)n * 8u) {
		cap *= 2;
	}
	slot *const tab = bust_calloc(cap, sizeof *tab);
	if (!tab) {
		return;
	}
#define SLOT_OF(out, c) do { \
		u32 h = (u32)(u16)(c)[3] * 0x9e3779b1u ^ (u32)(u16)(c)[0] * 0x85ebca6bu ^ (u32)(u16)(c)[1] * 0xc2b2ae35u ^ (u32)(u16)(c)[2] * 0x27d4eb2fu; \
		h ^= h >> 15; \
		for (h &= cap - 1;; h = (h + 1) & (cap - 1)) { \
			slot *const at_ = &tab[h]; \
			if (!at_->used) { \
				at_->used = true; at_->node = (c)[3]; at_->p[0] = (c)[0]; at_->p[1] = (c)[1]; at_->p[2] = (c)[2]; \
			} \
			if (at_->node == (c)[3] && at_->p[0] == (c)[0] && at_->p[1] == (c)[1] && at_->p[2] == (c)[2]) { \
				(out) = at_; break; \
			} \
		} \
	} while (0)
	for (int pass = 0; pass < 2; pass++) {
		for (int i = 0; i < n; i++) {
			bust_mesh_rec *const c = &v[i];
			int const nv = c->nverts == 3 ? 3 : 4;
			bool whole = !(c->flags & BUST_MVTX_DOUBLE);
			for (int k = 0; k < nv && (pass == 0 ? !(c->flags & BUST_MVTX_DOUBLE) : whole); k++) {
				s16 const *const a = c->pos[k], *const b = c->pos[(k + 1) % nv], *const d = c->pos[(k + nv - 1) % nv];
				slot *e = NULL;
				SLOT_OF(e, a);
				if (pass == 1) {
					f32 const l = sqrtf(e->sum[0] * e->sum[0] + e->sum[1] * e->sum[1] + e->sum[2] * e->sum[2]);
					if (l < 1e-6f) {
						whole = false; break;
					}
					f32 const u[3] = { e->sum[0] / l, e->sum[1] / l, e->sum[2] / l };
					bust_gfx_oct_encode(u, c->onrm[k]);
					continue;
				}
				if (b[3] != a[3] || d[3] != a[3]) {
					continue;
				}
				f32 const e1[3] = { (f32)(b[0] - a[0]), (f32)(b[1] - a[1]), (f32)(b[2] - a[2]) };
				f32 const e2[3] = { (f32)(d[0] - a[0]), (f32)(d[1] - a[1]), (f32)(d[2] - a[2]) };
				f32 const x[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
				f32 const lx = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
				f32 const l1 = sqrtf(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]), l2 = sqrtf(e2[0] * e2[0] + e2[1] * e2[1] + e2[2] * e2[2]);
				if (lx < 1e-6f || l1 < 1e-6f || l2 < 1e-6f) {
					continue;
				}
				f32 cs = (e1[0] * e2[0] + e1[1] * e2[1] + e1[2] * e2[2]) / (l1 * l2);
				cs = cs < -1.0f ? -1.0f : cs > 1.0f ? 1.0f : cs;
				f32 const w = acosf(cs) / lx;
				e->sum[0] += x[0] * w; e->sum[1] += x[1] * w; e->sum[2] += x[2] * w;
			}
			if (pass == 1 && whole) {
				if (nv == 3) {
					c->onrm[3][0] = c->onrm[0][0]; c->onrm[3][1] = c->onrm[0][1];
				}
				c->flags |= BUST_MVTX_HULL;
			}
		}
	}
#undef SLOT_OF
	bust_free(tab);
}

/* Two faces within this of each other's plane are on one plane to a depth of 16 bits a pixel, and outlines that meet by
 * this or less along a direction only touch (model/coplanar.h), in a stage's units. */
static f32 const CHIP_STAGE_GAP = 8.0f, CHIP_STAGE_TOUCH = 0.5f;

/* A stage's faces for a chip that transforms the mesh: the `n` records' faces (`src[i]`: the list's face of record i),
 * each said to be the depth's (gf[i].zgroup: drawn with the mesh's others, tested and writing its depth) or the sort's
 * (drawn at its own turn, tested against the others' depth). The sort's are the semi-transparent faces and every face
 * that lies on another's plane and over it, with the nodes at rest: a decal and the face under it, which a depth cannot
 * order. The scene's layers give no order here: they are the REFINED depth's, and a chip's frame is a sorted one.
 * False: no memory, the faces stay the processor's. */
static bool chip_stage_faces(gpu_mesh *const g, bust_mesh const *const m, face_list const *const fl, int const *const src,
	bust_mesh_gface *const gf, int const n)
{
	bust_coplanar_face *const cf = bust_calloc((size_t)n, sizeof *cf);
	u8 *const mark = bust_calloc((size_t)n, 1);
	bool const ok = cf && mark;
	for (int i = 0; ok && i < n; i++) {
		bust_mesh_face const *const f = &fl->faces[src[i]];
		cf[i].n = (u8)f->nverts;
		cf[i].two_sided = f->double_sided;
		for (int k = 0; k < f->nverts; k++) {
			cf[i].p[k] = mat_transform_point(m->nodes[f->vnode[k]].world, f->local[k]);
		}
	}
	int blended = 0, planes = 0;
	if (ok && bust_coplanar_mark(cf, n, CHIP_STAGE_GAP, CHIP_STAGE_TOUCH, mark)) {
		for (int i = 0; i < n; i++) {
			bool const blend = gf[i].blend != BUST_BLEND_OPAQUE;
			blended += blend;
			planes += !blend && mark[i];
			g->f[i].grouped = !blend && !mark[i];
			gf[i].zgroup = g->f[i].grouped != 0;
			gf[i].chip = true;
		}
		g->chip_stage = true;
		bust_log("chip stage: %d faces, %d at their own turn: %d semi-transparent, %d on another's plane", n,
			blended + planes, blended, planes);
	}
	bust_free(cf);
	bust_free(mark);
	return g->chip_stage;
}

/* The mesh's faces as the GPU's records, in emit_faces' order (the last face first, a pair's underlay before its decal);
 * false when a value does not fit (the mesh stays on the CPU). `shifted`: a stage's mesh whose faces are ordered some
 * buckets farther than they are (bust_scene.stage_depth_shift): a chip's depth is a corner's own distance, so such a
 * mesh stays the processor's, which gives each corner the shifted one. */
static bool gpu_build(bust_renderer *const r, gpu_mesh *const g, bust_mesh const *m, face_list const *const fl, bool const stage, bool const shifted)
{
	int const n = fl->count;
	u32 const recs = (u32)(m->size / 8 + 1);
	bust_mesh_rec *const v = bust_calloc((size_t)(n > 0 ? n : 1), sizeof *v);
	bust_mesh_gface *const gf = bust_calloc((size_t)(n > 0 ? n : 1), sizeof *gf);
	s32 *const rec_zv = bust_alloc((size_t)recs * sizeof *rec_zv);   /* a vertex record's gpu_zvert, -1 none yet */
	bool const chip_stage = stage && !shifted && bust_gfx_mesh_layers(r);
	int *const src = chip_stage ? bust_alloc((size_t)(n > 0 ? n : 1) * sizeof *src) : NULL;   /* a record's face of the list */
	g->zv = bust_alloc((size_t)(n > 0 ? n : 1) * 2 * sizeof *g->zv);
	g->f = bust_alloc((size_t)(n > 0 ? n : 1) * sizeof *g->f);
	bool ok = v && gf && rec_zv && g->zv && g->f && n > 0 && m->node_count <= BUST_MAX_NODES;
	if (ok) {
		memset(rec_zv, 0xff, (size_t)recs * sizeof *rec_zv);
	}
	int out = 0;
	g->zv_count = 0;
	g->blended = false;
	int i = n - 1;
	while (i >= 0 && ok) {
		int const pair = i > 0 && fl->faces[i].part == 0 && fl->faces[i - 1].part == 1 ? 2 : 1;
		for (int q = i - pair + 1; q <= i; q++, out++) {
			if (!ok) {
				break;
			}
			bust_mesh_face const *const f = &fl->faces[q];
			if (f->nverts < 3 || f->nverts > 4 || f->sort_k[0] < 0 || f->sort_k[1] < 0 || f->sort_k[0] >= f->nverts
				|| f->sort_k[1] >= f->nverts || f->backmost || f->node < 0 || f->node >= m->node_count) {
				ok = false; break;
			}
			bool const bias = f->part == 0 && !stage && (f->slot == 0x9c || f->slot == 0x9e || f->slot == 0xa4 || f->slot == 0xa6);
			bool rec_vary = false, base_vary = false;
			u32 base0 = 0;
			for (int k = 0; k < f->nverts; k++) {
				if (f->vnode[k] < 0 || f->vnode[k] >= m->node_count || !fits_s16(f->local[k].x) || !fits_s16(f->local[k].y)
					|| !fits_s16(f->local[k].z) || (f->textured && (!fits_s16(f->u[k]) || !fits_s16(f->v[k])))) {
					ok = false; break;
				}
				if (f->colour == BUST_FACE_SHADE) {
					u32 const col = bust_mesh_shade_colour(m, f->col[k]) & 0xffffff;
					if (k == 0) {
						base0 = col;
					}
					if (f->col[k] != f->col[0]) {
						rec_vary = true;
					}
					if (col != base0) {
						base_vary = true;
					}
				}
			}
			if (!ok) {
				break;
			}
			u8 const flags = (u8)((f->double_sided ? BUST_MVTX_DOUBLE : 0) | (f->colour == BUST_FACE_SHADE ? BUST_MVTX_LIT : 0)
				| (bias ? BUST_MVTX_BIAS : 0) | (f->textured ? BUST_MVTX_SHADED : 0) | (!f->textured && rec_vary ? BUST_MVTX_REC_VARY : 0)
				| (!f->textured && base_vary ? BUST_MVTX_BASE_VARY : 0));
			bust_mesh_rec *c = &v[out];
			for (int j = 0; j < 4; j++) {   /* a triangle's fourth corner is not drawn: its first again */
				int const e = j < f->nverts ? j : 0;
				c->pos[j][0] = (s16)f->local[e].x; c->pos[j][1] = (s16)f->local[e].y; c->pos[j][2] = (s16)f->local[e].z;
				c->pos[j][3] = (s16)f->vnode[e];
				if (f->textured) {
					c->uv[j][0] = (s16)f->u[e]; c->uv[j][1] = (s16)f->v[e];
				}
			}
			for (int j = 0; j < 4; j++) {   /* each corner's shade record, or the face's literal colour */
				if (!ok) {
					break;
				}
				int const e = j < f->nverts ? j : 0;
				c->nrm[j][3] = (s16)f->node;
				if (f->colour != BUST_FACE_SHADE) {
					c->base[j] = (u32)f->rgb[0] | (u32)f->rgb[1] << 8 | (u32)f->rgb[2] << 16;
					continue;
				}
				s32 nrm[3];
				bust_mesh_shade_raw(m, f->col[e], nrm);
				int const sqr = bust_mesh_shade_sqr(m, f->col[e]);
				int ln = bust_mesh_shade_node(m, f->col[e]);
				if (ln < 0 || ln >= BUST_MAX_NODES) {
					ln = f->node;
				}
				if (ln >= m->node_count || sqr < 0 || sqr > 4 || nrm[0] < -32768 || nrm[0] > 32767 || nrm[1] < -32768 || nrm[1] > 32767
					|| nrm[2] < -32768 || nrm[2] > 32767) {
					ok = false; break;
				}
				c->nrm[j][0] = (s16)nrm[0]; c->nrm[j][1] = (s16)nrm[1]; c->nrm[j][2] = (s16)nrm[2];
				c->nrm[j][3] = (s16)ln;
				c->base[j] = (bust_mesh_shade_colour(m, f->col[e]) & 0xffffff) | (u32)sqr << 24;
			}
			if (!ok) {
				break;
			}
			c->flags = flags;
			c->nverts = (u8)f->nverts;
			c->node = (s16)f->node;
			if (f->textured) {
				if (f->clut_row > 32767) {
					ok = false; break;
				}
				c->row = (s16)f->clut_row;
			}
			if (!ok) {
				break;
			}
			gf[out].texture = f->textured ? f->texture : 0;
			gf[out].blend = (u8)face_blend(f->abr);
			if (gf[out].blend != BUST_BLEND_OPAQUE) {
				g->blended = true;
			}
			gf[out].nverts = (u8)f->nverts;
			gf[out].zgroup = !stage;
			if (src) {
				src[out] = q;
			}
			/* the two vertices the packer buckets the face on: one gpu_zvert per vertex record under a node */
			u32 zi[2];
			for (int e = 0; e < 2; e++) {
				int const k = f->sort_k[e];
				s32 const vr = f->vrec[k];
				s32 z = vr >= 0 && (u32)vr < recs ? rec_zv[vr] : -1;
				if (z < 0 || g->zv[z].node != (u16)f->vnode[k]) {
					z = g->zv_count++;
					g->zv[z].p[0] = (s16)f->local[k].x; g->zv[z].p[1] = (s16)f->local[k].y; g->zv[z].p[2] = (s16)f->local[k].z;
					g->zv[z].node = (u16)f->vnode[k];
					if (vr >= 0 && (u32)vr < recs) {
						rec_zv[vr] = z;
					}
				}
				zi[e] = (u32)z;
			}
			g->f[out].a = zi[0];
			g->f[out].c = zi[1];
			g->f[out].pa = (u16)f->sort_k[0];   /* the corners, until the mesh is made */
			g->f[out].pc = (u16)f->sort_k[1];
			g->f[out].node = (u16)f->node;
			g->f[out].bias = bias ? 1 : 0;
			g->f[out].grouped = 0;
		}
		i -= pair;
	}
	g->faces = out;
	g->nodes = m->node_count;
	g->chip_stage = false;
	if (ok && src) {
		(void)chip_stage_faces(g, m, fl, src, gf, out);
	}
	bust_free(src);
	if (ok && !bust_gfx_mesh_soft(r)) {   /* the pipeline draws no outline */
		outline_normals(v, out);
	}
	g->handle = ok ? bust_gfx_mesh_create(r, v, gf, out, g->nodes) : 0;
	g->points_z = g->handle != 0;
	for (int i = 0; g->points_z && i < g->faces; i++) {
		int const pa = bust_gfx_mesh_face_point(r, g->handle, i, g->f[i].pa), pc = bust_gfx_mesh_face_point(r, g->handle, i, g->f[i].pc);
		g->points_z = pa >= 0 && pc >= 0;
		if (g->points_z) {
			g->f[i].pa = (u16)pa; g->f[i].pc = (u16)pc;
		}
	}
	bust_free(v);
	bust_free(gf);
	bust_free(rec_zv);
	if (!g->handle) {
		bust_free(g->zv); bust_free(g->f); g->zv = NULL; g->f = NULL; g->faces = g->zv_count = 0;
	}
	return g->handle != 0;
}

static void gpu_forget(void)
{
	for (int i = 0; i < gpu_mesh_count; i++) {
		bust_free(gpu_meshes[i].zv); bust_free(gpu_meshes[i].f);
	}
	memset(gpu_meshes, 0, sizeof gpu_meshes);
	gpu_mesh_count = 0;
	bust_free(g_floor.tile); bust_free(g_floor.row); bust_free(g_floor.face); bust_free(g_floor.depth);
	memset(&g_floor, 0, sizeof g_floor);
	for (int i = 0; i < SHADOW_MESHES; i++) {
		bust_free(g_shadow[i].face); bust_free(g_shadow[i].depth);
	}
	memset(g_shadow, 0, sizeof g_shadow);
}

void bust_scene_meshes_out(bust_renderer *const r)
{
	lists_out();
	if (gpu_renderer != r) {
		return;
	}
	gpu_forget();
	bust_gfx_mesh_reset(r);
	bust_gfx_mesh_trim(r);
	gpu_epoch = bust_gfx_mesh_epoch(r);
}

/* The kept meshes are this renderer's and this load's: under another renderer or back end, or once the meshes were
 * loaded anew, every one of them is void. */
static void gpu_sync(bust_renderer *const r)
{
	if (gpu_renderer == r && gpu_generation == bust_mesh_generation && gpu_epoch == bust_gfx_mesh_epoch(r)) {
		return;
	}
	gpu_forget();
	bust_gfx_mesh_reset(r);
	gpu_renderer = r;
	gpu_generation = bust_mesh_generation;
	gpu_epoch = bust_gfx_mesh_epoch(r);
}

/* The kept mesh for this draw, made at its first; NULL when it cannot be on the GPU. */
static gpu_mesh *gpu_mesh_for(bust_renderer *const r, bust_mesh const *m, bust_face_texmap const *const tm, bool const shifted)
{
	gpu_sync(r);
	u32 const frame = bust_gfx_frame(r);
	for (int i = 0; i < gpu_mesh_count; i++) {
		gpu_mesh *const g = &gpu_meshes[i];
		if (g->m != m || g->drawn == frame || !gpu_same_texmap(g, tm)) {
			continue;
		}
		g->drawn = frame;
		return g->handle ? g : NULL;
	}
	if (gpu_mesh_count == BUST_MESH_MAX || tm->tim_count > FACE_LIST_TIMS || tm->tim_count < 0) {
		return NULL;
	}
	face_list *const fl = faces_of(m, tm);
	if (!fl) {
		return NULL;
	}
	gpu_mesh *const g = &gpu_meshes[gpu_mesh_count++];
	memset(g, 0, sizeof *g);
	g->m = m;
	g->tm = *tm;
	for (int i = 0; i < tm->tim_count; i++) {
		g->tim_texture[i] = tm->tim_texture ? tm->tim_texture[i] : 0;
	}
	g->drawn = frame;
	bool const built = gpu_build(r, g, m, fl, tm->is_stage, shifted);
	/* the renderer holds the mesh now and emit_mesh walks the list no more (it does to measure the groups' boxes, and then
	 * decodes it again): a list is 230 bytes a face, a round's three 0.9 MB */
	if (built && (!g_measure_meshes || bust_gfx_mesh_soft(r))) {
		bust_free(fl->faces);
		fl->faces = NULL;
		fl->count = fl->cap = 0;
		fl->m = NULL;
	}
	return built ? g : NULL;
}

/* A bucket vertex's SZ under the frame's nodes. */
static s32 zvert_sz(gpu_mesh const *const g, bust_mesh_node const *const node, u32 const i)
{
	gpu_zvert const *const z = &g->zv[i];
	return bust_projection_sz_im(node[z->node].m, v3((f32)z->p[0], (f32)z->p[1], (f32)z->p[2]));
}

/* Draws the mesh through the GPU: the frame's nodes, and each face's bucket as emit_face makes it. False when the mesh,
 * the projection or the renderer does not allow it: the caller projects the faces itself. */
static bool gpu_emit(bust_renderer *const r, bust_mesh const *m, mat4 const *const pose, bust_face_texmap const *tm, bust_projection const *const proj,
	bool const persp, bust_light const *const light, s16 const (*llm)[3][3], s32 const *const fog_ir0, s32 const stage_shift)
{
	int const kind = proj->gpu_kind;
	if (!g_gpu_mesh || m->native || g_morph_off || bust_gfx_poly_dump || kind == BUST_MESH_PROJ_NONE) {
		return false;
	}
	/* the float projection's meshes are perspective-correct there (the affine mapping of a face cut at the near plane is
	 * the CPU path's) */
	if (kind == BUST_MESH_PROJ_FLOAT && (!persp || proj->near != 192.0f)) {
		return false;
	}
	if (!bust_gfx_mesh_capable(r) || (kind != BUST_MESH_PROJ_INT && bust_gfx_mesh_soft(r))) {
		return false;
	}
	gpu_mesh const *const g = gpu_mesh_for(r, m, tm, tm->is_stage && stage_shift != 0);
	if (!g) {
		return false;
	}

	static bust_mesh_node node[BUST_MAX_NODES];
	bool const lit = light && llm;
	for (int n = 0; n < g->nodes; n++) {
		bust_mesh_node *o = &node[n];
		if (kind == BUST_MESH_PROJ_INT) {
			proj->matrix(&pose[n], o->m);
		} else {
			for (int i = 0; i < 3; i++) {
				memcpy(o->m[i], pose[n].m[i], sizeof o->m[i]);
			}
		}
		if (lit) {
			memcpy(o->llm, llm[n], sizeof o->llm);
		} else {
			memset(o->llm, 0, sizeof o->llm);
		}
		o->ir0 = lit && fog_ir0 ? fog_ir0[n] : 0;
		o->hide = g_hide_node && g_hide_node[n];
	}
	bust_mesh_frame fr;
	memset(&fr, 0, sizeof fr);
	fr.kind = kind;
	fr.h = proj->h > 0 ? proj->h : BUST_PROJ_H;
	fr.x_shift = proj->x_shift;
	fr.near = proj->near;
	fr.deeper = tm->is_stage ? 4 * stage_shift : 0;   /* a bucket is 4 of distance on each of its two vertices */
	fr.lit = lit;
	fr.light_model = g_light_model;
	if (lit) {
		memcpy(fr.lcm, light->lcm, sizeof fr.lcm); memcpy(fr.bk, light->bk, sizeof fr.bk);
	}
	bust_gfx_mesh_frame(r, g->handle, &fr, node);

	/* each bucket vertex's SZ, then each face's bucket (emit_face's sort_depth) */
	static s32 *sz;
	static u32 *face;
	static f32 *depth;
	static u8 *group;
	static int sz_cap, face_cap;
	if (g->zv_count > sz_cap) {
		s32 *const nb = bust_realloc(sz, (size_t)g->zv_count * sizeof *nb);
		if (!nb) {
			return true;
		}
		sz = nb;
		sz_cap = g->zv_count;
	}
	if (g->faces > face_cap) {
		u32 *const nf = bust_realloc(face, (size_t)g->faces * sizeof *nf);
		if (nf) {
			face = nf;
		}
		f32 *const nd = bust_realloc(depth, (size_t)g->faces * sizeof *nd);
		if (nd) {
			depth = nd;
		}
		u8 *const ng = bust_realloc(group, (size_t)g->faces);
		if (ng) {
			group = ng;
		}
		if (!nf || !nd || !ng) {
			return true;
		}
		face_cap = g->faces;
	}
	/* under the whole depth buffer the frame is not sorted (gfx.c bust_gfx_end): no bucket is needed, but for a mesh
	 * with semi-transparent faces, painted after the opaque ones far to near (gfx.c twod_last) */
	bool const sorted = bust_gfx_depth_mode(r) != BUST_DEPTH_BUFFER || g->blended;
	/* a mesh the renderer transforms itself: its points' SZ3 are these, already made */
	u16 const *const psz = sorted && kind == BUST_MESH_PROJ_INT && g->points_z ? bust_gfx_mesh_points_sz(r, g->handle) : NULL;
	/* a mesh a chip orders itself (gfx/mesh_chip.h): the few faces that take a place have theirs worked out
	 * where they are read */
	u32 const *own = NULL;
	int const owned = sorted && !psz && kind == BUST_MESH_PROJ_INT ? bust_gfx_mesh_chip(r, g->handle, &own) : -1;
	bool const lazy = owned >= 0;
	if (!sorted) {
		memset(sz, 0, (size_t)g->zv_count * sizeof *sz);
	} else if (psz || lazy) {
		;
	} else if (kind == BUST_MESH_PROJ_INT) {
		for (int i = 0; i < g->zv_count; i++) {
			gpu_zvert const *const z = &g->zv[i];
			sz[i] = bust_projection_sz_im(node[z->node].m, v3((f32)z->p[0], (f32)z->p[1], (f32)z->p[2]));
		}
	} else {
		for (int i = 0; i < g->zv_count; i++) {
			gpu_zvert const *z = &g->zv[i];
			sz[i] = bust_projection_sz_view(proj, mat_transform_point(pose[z->node], v3((f32)z->p[0], (f32)z->p[1], (f32)z->p[2])).z);
		}
	}
	/* the stage's layers: each under node's depth (its nearest face's), then its upper nodes' faces after it */
	f32 under[BUST_SCENE_LAYERS];
	bool const layered = tm->is_stage && g_layer_count > 0 && sorted;
	if (layered) {
		for (int k = 0; k < g_layer_count; k++) {
			under[k] = -1.0f;
		}
		for (int i = 0; i < g->faces; i++) {
			gpu_face const *const f = &g->f[i];
			if (node[f->node].hide) {
				continue;
			}
			for (int k = 0; k < g_layer_count; k++) {
				if (f->node != (u16)g_layer_node[k]) {
					continue;
				}
				if (lazy) {
					sz[f->a] = zvert_sz(g, node, f->a);
					sz[f->c] = zvert_sz(g, node, f->c);
				}
				f32 const d = psz ? bucket_depth(psz[f->pa], psz[f->pc], stage_shift) : bucket_depth(sz[f->a], sz[f->c], stage_shift);
				if (under[k] < 0.0f || d < under[k]) {
					under[k] = d;
				}
			}
		}
	}
	int n = 0;
	if (lazy) {
		for (int k = 0; k < owned; k++) {
			if (own[k] < (u32)g->faces && !node[g->f[own[k]].node].hide) {
				face[n++] = own[k];
			}
		}
	} else {
		for (int i = 0; i < g->faces; i++) {
			if (!node[g->f[i].node].hide) {
				face[n++] = (u32)i;
			}
		}
		/* a depth is worked out for the faces the frame draws: the renderer that tests them itself says which first */
		n = bust_gfx_mesh_visible(r, g->handle, face, n);
	}
	for (int k = 0; k < n; k++) {
		gpu_face const *const f = &g->f[face[k]];
		if (lazy) {
			sz[f->a] = zvert_sz(g, node, f->a);
			sz[f->c] = zvert_sz(g, node, f->c);
		}
		s32 const zsum = psz ? psz[f->pa] + psz[f->pc] : sz[f->a] + sz[f->c];
		s32 const bucket = (zsum >> 3) - f->bias + (tm->is_stage ? stage_shift : 0);
		depth[k] = bucket > 0 ? (f32)bucket * 4.0f * 341.0f / 4096.0f : 0.0f;
		if (layered && f->node < BUST_MAX_NODES && g_layer_of[f->node] >= 0 && under[g_layer_of[f->node]] >= 0.0f) {
			depth[k] = layer_depth(depth[k], under[g_layer_of[f->node]]);
		}
		group[k] = g->chip_stage ? f->grouped : !tm->is_stage || stage_zgroup(f->node);
	}
	bust_gfx_mesh_faces(r, g->handle, face, depth, group, n);
	return true;
}

/* The calling thread's cache made ready for the running pass (g_mesh_pass) and the mesh's records. */
static mesh_cache *cache_begin(bust_mesh const *m)
{
	mesh_cache *mc = &t_mesh_cache;
	if (mc->listed != mesh_caches.set) {
		u32 const at = mesh_caches.count++;
		if (at < BUST_ARRAY_LEN(mesh_caches.of)) {   /* the pool's most threads and the caller: never past it */
			mesh_caches.of[at] = mc;
		}
		mc->listed = mesh_caches.set;
	}
	if (mc->epoch != g_mesh_epoch) {   /* the stamps wrapped since: forget every entry */
		if (mc->proj) {
			memset(mc->proj, 0, (size_t)mc->proj_cap * sizeof *mc->proj);
		}
		if (mc->lit) {
			memset(mc->lit, 0, (size_t)mc->lit_cap * sizeof *mc->lit);
		}
		memset(mc->node_im_stamp, 0, sizeof mc->node_im_stamp);
		mc->epoch = g_mesh_epoch;
	}
	mc->stamp = g_mesh_pass;
	cache_reserve((void **)&mc->proj, &mc->proj_cap, (u32)(m->size / 8 + 1), sizeof *mc->proj);
	cache_reserve((void **)&mc->lit, &mc->lit_cap, (u32)(m->shade_count > 0 ? m->shade_count : 1), sizeof *mc->lit);
	return mc;
}

/* The face list's faces from index `first` down to `last`, emitted. Last first: the ordering table draws a bucket's
 * packets in the reverse of their linking (each AddPrim goes to the bucket's head), and the renderer's sort keeps the
 * submission order within a key (KAPO's sky: of 912 pairs of overlapping faces against the real OT, 2 come out in the
 * other order). A pair (model.c: the underlay, part 1, straight before its decal) keeps its order: the underlay first,
 * the decal over it (a stage's pair has no depth bias; reversed, KERY's carousel, HAM's and SYOW's pairs draw the
 * underlay over the decal: blank faces). */
static void emit_faces(emit_ctx const *c, face_list const *const fl, int first, int last)
{
	int i = first;
	while (i >= last) {
		int n = i > last && fl->faces[i].part == 0 && fl->faces[i - 1].part == 1 ? 2 : 1;
		for (int k = i - n + 1; k <= i; k++) {
			if (!g_hide_node || !g_hide_node[fl->faces[k].node]) {
				emit_face(&fl->faces[k], (void *)c);
			}
		}
		i -= n;
	}
}

/* ── a mesh's faces on several threads ─────────────────────────────────────── */

enum {
	MESH_PIECE_FACES = 96,   /* a piece's least faces */
	MESH_THREAD_US = 300,    /* a mesh one thread emits in less is not shared */
	MESH_REMEASURE = 256,    /* passes between two measurements of a mesh on one thread */
};

static bust_pool *g_mesh_pool;
static int g_mesh_threads = -1;   /* the threads a mesh may use; -1 not yet asked */
static bool g_mesh_forced;        /* BUST_MESH_THREADS: every large mesh is shared, whatever one thread takes */
static struct {
	emit_ctx c;
	face_list const *fl;
	int first[MESH_PIECES], last[MESH_PIECES];
} g_mesh_job;

/* SDL's monotonic clock: Android before API 29 has no timespec_get, MinGW's msvcrt none at all */
static u64 mesh_clock_us(void)
{
	return SDL_GetTicksNS() / 1000u;
}

void bust_scene_set_mesh_threads(int threads)
{
	if (g_mesh_pool) {
		caches_out();   /* the pool's threads take their caches with them, not the buffers */
		mesh_caches.count = 0;
		mesh_caches.set++;
		bust_pool_destroy(g_mesh_pool); g_mesh_pool = NULL;
	}
	if (threads > BUST_POOL_MAX) {
		threads = BUST_POOL_MAX;
	}
	g_mesh_forced = threads > 0;
	g_mesh_threads = threads > 0 ? threads : -1;   /* -1: asked again at the next mesh */
	if (threads > 1) {
		g_mesh_pool = bust_pool_create(threads);
	}
	if (threads > 1 && !g_mesh_pool) {
		g_mesh_threads = 1;
	}
	bust_gte_div(1, 1);
}

/* The pieces a mesh of `faces` faces is cut into: 1 with one thread (BUST_MESH_THREADS, else the machine's processors, at
 * most four), else MESH_PIECE_FACES faces a piece at least and MESH_PIECES pieces at most. More pieces than threads: a
 * thread takes the next piece as it ends one (bust_pool_run), so a slower core, or one that wakes late, takes fewer and
 * the caller is not kept waiting for it. */
static int mesh_pieces(int const faces)
{
	if (g_mesh_threads < 0) {
		char const *e = getenv("BUST_MESH_THREADS");
		int want = e && *e ? atoi(e) : bust_pool_processors();
		if (want > 4 && !(e && *e)) {
			want = 4;
		}
		if (want > BUST_POOL_MAX) {
			want = BUST_POOL_MAX;
		}
		if (want < 1) {
			want = 1;
		}
		g_mesh_forced = e && *e;
		g_mesh_threads = want;
		if (want > 1) {
			g_mesh_pool = bust_pool_create(want);
		}
		if (!g_mesh_pool) {
			g_mesh_threads = 1;
		}
		bust_gte_div(1, 1);   /* its table is made at the first call: now, on this thread */
	}
	if (g_mesh_threads < 2) {
		return 1;
	}
	int pieces = faces / MESH_PIECE_FACES;
	if (pieces > MESH_PIECES) {
		pieces = MESH_PIECES;
	}
	return pieces < 1 ? 1 : pieces;
}

/* Cuts the face list into `pieces` contiguous pieces (from the last face down, as emit_faces walks; a cut never parts a
 * pair) with room for a polygon a face in each. False when the room cannot be made. */
static bool mesh_piece_setup(emit_ctx const *c, face_list const *const fl, int pieces)
{
	int first = fl->count - 1;
	for (int j = 0; j < pieces; j++) {
		int last = j == pieces - 1 ? 0 : fl->count - (int)((s64)fl->count * (j + 1) / pieces);
		if (last > 0 && fl->faces[last].part == 0 && fl->faces[last - 1].part == 1) {
			last--;   /* the pair's underlay with its decal */
		}
		if (last > first) {
			last = first + 1;   /* an empty piece */
		}
		mesh_out *o = &g_mesh_out[j];
		int const need = first - last + 1;
		if (need > o->cap) {
			bust_poly *const np = bust_realloc(o->p, (size_t)need * sizeof(bust_poly));
			if (!np) {
				return false;
			}
			o->p = np;
			o->cap = need;
		}
		o->n = 0;
		g_mesh_job.first[j] = first;
		g_mesh_job.last[j] = last;
		first = last - 1;
	}
	g_mesh_job.c = *c;
	g_mesh_job.fl = fl;
	return true;
}

/* A piece, on whichever thread took it: that thread's cache, the piece's own output. */
static void mesh_piece(void *const ctx, int j)
{
	(void)ctx;
	emit_ctx c = g_mesh_job.c;
	c.mc = cache_begin(c.m);
	c.out = &g_mesh_out[j];
	emit_faces(&c, g_mesh_job.fl, g_mesh_job.first[j], g_mesh_job.last[j]);
}

static void emit_mesh(bust_renderer *const r, bust_mesh const *m, mat4 const *const pose,
	bust_face_texmap const *tm, bust_projection const *const proj, bool const persp,
	bust_light const *const light, s16 const (*llm)[3][3], s32 const stage_shift)
{
	static s32 fog_ir0[BUST_MAX_NODES];
	bool const fog = g_fog && light && llm;
	if (fog) {
		node_fog(m, pose, proj, fog_ir0);
	}
	/* on the GPU where it can be; the pass below then runs only when the groups' boxes are wanted, to measure (the
	 * renderer's own transform measures its faces itself) */
	bool const on_gpu = gpu_emit(r, m, pose, tm, proj, persp, light, llm, fog ? fog_ir0 : NULL, stage_shift);
	if (on_gpu && (!g_measure_meshes || bust_gfx_mesh_soft(r))) {
		return;
	}
	if (on_gpu) {
		bust_gfx_set_measure_only(r, true);
	}
	emit_ctx c = { r, m, pose, proj, persp, tm->is_stage, light, llm, fog ? fog_ir0 : NULL, NULL, NULL, stage_shift, NULL };
	if (++g_mesh_pass == 0) {
		g_mesh_pass = 1; g_mesh_epoch++;
	}   /* the stamps wrapped */
	/* The faces decoded once (the mesh's records, its seam tables and the texture map do not change between loads), then
	 * walked each frame: decoding is about a seventh of a GL frame's CPU. No pose: emit_face projects each corner from
	 * its node's matrix itself. The hidden nodes are skipped here, as bust_mesh_faces skips them. */
	face_list *const fl = faces_of(m, tm);
	f32 under[BUST_SCENE_LAYERS];
	if (fl && c.stage && g_layer_count > 0) {   /* the stage's layers: each under node's depth (its nearest face's) */
		bool any = false;
		for (int k = 0; k < g_layer_count; k++) {
			under[k] = -1.0f;
		}
		for (int i = 0; i < fl->count; i++) {
			bust_mesh_face const *const f = &fl->faces[i];
			if (f->sort_k[0] < 0 || f->sort_k[1] < 0 || (g_hide_node && g_hide_node[f->node])) {
				continue;
			}
			for (int k = 0; k < g_layer_count; k++) {
				if (f->node != g_layer_node[k]) {
					continue;
				}
				s32 z[2];
				for (int e = 0; e < 2; e++) {
					bust_projected pr;
					proj->project(proj, &pose[f->vnode[f->sort_k[e]]], f->local[f->sort_k[e]], &pr, proj->user);
					z[e] = pr.sz;
				}
				f32 const d = bucket_depth(z[0], z[1], stage_shift);
				if (under[k] < 0.0f || d < under[k]) {
					under[k] = d;
				}
				any = true;
			}
		}
		/* a layer whose under node draws nothing leaves its upper faces where they are */
		for (int k = 0; k < g_layer_count; k++) {
			if (under[k] < 0.0f) {
				under[k] = 3.0e38f;
			}
		}
		if (any) {
			c.layer_under = under;
		}
	}
	if (fl) {
		/* A large mesh's faces are shared between threads, cut into contiguous pieces (mesh_pieces): the pieces' polygons
		 * are submitted in the pieces' order, so the render list is the one a single thread makes. Only a mesh one thread
		 * is slow at (MESH_THREAD_US, measured: on a fast machine waking the threads costs more than the faces do;
		 * measured again every MESH_REMEASURE passes), or every large one when a thread count is given. Not under the
		 * float projection (its clipper keeps state between faces) nor a debug dump. */
		int pieces = fl->count >= MESH_PIECE_FACES * 2 && !(proj->to_view && proj->project_view) && !bust_gfx_poly_dump
			? mesh_pieces(fl->count) : 1;
		bool measure = pieces > 1 && !g_mesh_forced;
		if (measure && fl->cost_us) {
			fl->passes++;
			measure = fl->passes >= MESH_REMEASURE;
		}
		if (pieces > 1 && !g_mesh_forced && (measure || fl->cost_us < MESH_THREAD_US)) {
			pieces = 1;
		}
		if (pieces > 1 && mesh_piece_setup(&c, fl, pieces)) {
			bust_pool_run(g_mesh_pool, mesh_piece, NULL, pieces);
			for (int j = 0; j < pieces; j++) {
				for (int k = 0; k < g_mesh_out[j].n; k++) {
					bust_gfx_submit_front(r, &g_mesh_out[j].p[k]);
				}
			}
		} else {
			u64 const t0 = measure ? mesh_clock_us() : 0;
			c.mc = cache_begin(m);
			emit_faces(&c, fl, fl->count - 1, 0);
			if (measure) {
				u64 const d = mesh_clock_us() - t0;
				fl->cost_us = d < 1 ? 1 : d > 1000000 ? 1000000 : (u32)d;
				fl->passes = 0;
			}
		}
	} else {
		c.mc = cache_begin(m);
		bust_mesh_faces(m, NULL, tm, g_hide_node, emit_face, &c);
	}
	if (on_gpu) {
		bust_gfx_set_measure_only(r, false);
	}
	bust_gfx_dump_tag = -1;
	bust_gfx_dump_face[0] = bust_gfx_dump_face[1] = bust_gfx_dump_face[2] = -1;
}

/* The player's placement: P = T(player_pos) x Ry(yaw) x Scale(s), s = bust_char_scale / 4096 (uniform; the 1.5x X stretch
 * and the Y / Z flip are in the view matrix). */
f32 bust_actor_ground_drop(bust_actor *a, f32 const stand_y)
{
	if (!a->mesh.node_count || BUST_CLIP_WAIT >= a->anim.clip_count) {
		return 0.0f;
	}
	bool hide[BUST_MAX_NODES] = { false };
	bust_char_hidden_nodes(&a->mesh, a->code, hide);
	a->place = mat_identity();
	a->place_valid = true;
	bust_actor_apply_pose(a, BUST_CLIP_WAIT, 0, 1, 0.0f, 0x1000);
	f32 lo = 1e30f;
	for (int i = 0; a->mesh.native && i < a->mesh.native_face_count; i++) {   /* a glTF body: its faces' corners */
		bust_native_face const *f = &a->mesh.native_faces[i];
		if (hide[f->node]) {
			continue;
		}
		for (int k = 0; k < 3; k++) {
			vec3 const w = bust_mesh_corner_point(&a->mesh, a->pose, f->vnode[k], f->local[k]);
			if (w.y < lo) {
				lo = w.y;
			}
		}
	}
	for (int n = 0; !a->mesh.native && n < a->mesh.node_count; n++) {
		if (a->mesh.nodes[n].type != 1 || hide[n]) {
			continue;
		}
		for (u32 i = 0; i < a->mesh.layouts[n].vert_count; i++) {
			bust_svector const v = bust_mesh_vert(&a->mesh, n, (int)i);
			vec3 const w = mat_transform_point(a->pose[n], v3((f32)v.x, (f32)v.y, (f32)v.z));
			if (w.y < lo) {
				lo = w.y;
			}
		}
	}
	a->place_valid = false;
	if (lo > 1e29f) {
		return 0.0f;
	}
	f32 const lift = stand_y + lo * (f32)bust_char_scale(a->code) / 4096.0f;
	return lift > BUST_GROUND_TOLERANCE ? lift : 0.0f;
}

static mat4 actor_placement(bust_actor const *const a, vec3 pos, f32 const yaw_deg)
{
	pos.y -= a->ground_drop;
	f32 const sc = (f32)(a->scale ? a->scale : bust_char_scale(a->code)) / 4096.0f;
	s16 const yaw = (s16)(yaw_deg * 4096.0f / 360.0f);
	mat4 R = mat_rotate_ps1(0, yaw, 0);
	mat4 const scm = mat_scale(sc, sc, a->deformed ? (f32)a->scale_z / 4096.0f : sc);
	mat4 const T = mat_translate(pos.x, pos.y, pos.z);
	mat4 const P = mat_mul(T, mat_mul(R, scm));
	/* the Y squash scales the world's row 1, its translation included (inferred: the scale is applied in model axes, the
	 * original's per node in each node's own axes) */
	return a->deformed ? mat_mul(mat_scale(1.0f, (f32)a->squash / 4096.0f, 1.0f), P) : P;
}

static mat4 player_placement(bust_scene const *const s, int const player)
{
	return actor_placement(&s->actors[player], s->player_pos[player], s->player_yaw[player]);
}

mat4 bust_scene_placement(bust_scene const *const s, int const player)
{
	return player_placement(s, player);
}

/* 0x800169a8: node n and its sibling chain under `parent` with the scale s (4096 = 1): world = parent x (RotMatrix(euler),
 * the rest translation x s), its columns x (s x the node's scale); the children under the unscaled world and that scale. */
static void prop_pose(bust_mesh const *m, int n, mat4 const parent, f32 const s[3], mat4 *const out, int depth)
{
	for (; n >= 0 && n < m->node_count && depth < BUST_MAX_NODES; n = m->nodes[n].sibling, depth++) {
		bust_trs const *const t = &m->nodes[n].trs;
		f32 const sc[3] = { s[0] * (f32)t->scale[0] / 4096.0f, s[1] * (f32)t->scale[1] / 4096.0f, s[2] * (f32)t->scale[2] / 4096.0f };
		mat4 const local = mat_mul(mat_translate((f32)t->trans[1] * s[0], (f32)t->trans[2] * s[1], (f32)t->extra[0] * s[2]),
			mat_rotate_ps1(t->euler[0], t->euler[1], t->euler[2]));
		mat4 const comp = mat_mul(parent, local);
		out[n] = mat_mul(comp, mat_scale(sc[0], sc[1], sc[2]));
		prop_pose(m, m->nodes[n].child, comp, sc, out, depth + 1);
	}
}

bool bust_scene_companion_point(bust_scene const *const s, int const side, int const node, vec3 const model, vec3 *const out)
{
	if (!s || side < 0 || side >= BUST_MAX_PLAYERS) {
		return false;
	}
	bust_actor const *const a = &s->companion[side];
	if (node < 0 || node >= a->mesh.node_count) {
		return false;
	}
	mat4 const W = mat_mul(actor_placement(a, s->companion_pos[side], s->companion_yaw[side]), a->posed ? a->pose[node] : a->mesh.nodes[node].world);
	*out = mat_transform_point(W, model);
	return true;
}

bool bust_scene_node_point(bust_scene const *const s, int const actor, int const node, vec3 const model, vec3 *out)
{
	if (!s || actor < 0 || actor >= s->actor_count) {
		return false;
	}
	bust_actor const *const a = &s->actors[actor];
	if (node < 0 || node >= a->mesh.node_count) {
		return false;
	}
	mat4 const W = mat_mul(player_placement(s, actor), a->posed ? a->pose[node] : a->mesh.nodes[node].world);
	*out = mat_transform_point(W, model);
	return true;
}

/* Whether two node worlds are the same pose. A world taken back out of a view matrix (inverse x view x world) carries the
 * round-off of the view it went through, so the same pose under a moving camera differs in its last bits: a translation
 * within 0.05 units and a linear part within 1e-5 are one pose. */
bool bust_scene_world_same(mat4 const *const a, mat4 const *const b)
{
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			if (fabsf(a->m[i][j] - b->m[i][j]) > 1e-5f) {
				return false;
			}
		}
		if (fabsf(a->m[i][3] - b->m[i][3]) > 0.05f) {
			return false;
		}
	}
	return true;
}

/* The stage floor: a flat plane built at runtime as a grid of textured
 * quads. The grid is world-fixed (it does not follow the camera), at world
 * y = 0, the dancers' ground level.
 *
 * Each tile is the overlay's own POLY_FT4 (model/floor_tables.h): its four
 * (u, v), CLUT row, TIM and colour come from the stage's table, read back
 * from the overlay's setup by the emulator. */
#define BUST_FLOOR_Y 0.0f

/* A floor corner's projection, worked out once a draw: the tiles share their corners (four tiles a corner, and a tile's
 * are read for its test and for its polygon), so a grid of n tiles has about n corners where it asked for 8 n. */
enum { FLOOR_CORNERS = 4096 };
typedef struct {
	bust_projection const *proj;
	mat4 const *view;
	bust_floor_table const *ft;
	int cw;        /* corners a line; 0: a grid too large (or without a step), every corner projected as asked */
} floor_corners;
static bust_projected *floor_pr;   /* floor_pr_room corners, the largest floor's so far (bust_scene_free) */
static u8 *floor_pr_on;
static int floor_pr_room;

/* Room for `corners` of them; 0: given back. */
static bool floor_pr_make(int const corners)
{
	if (corners && corners <= floor_pr_room) {
		return true;
	}
	bust_free(floor_pr);
	bust_free(floor_pr_on);
	floor_pr = NULL;
	floor_pr_on = NULL;
	floor_pr_room = 0;
	if (!corners) {
		return true;
	}
	floor_pr = bust_alloc((size_t)corners * sizeof *floor_pr);
	floor_pr_on = bust_alloc((size_t)corners);
	floor_pr_room = floor_pr && floor_pr_on ? corners : 0;
	return floor_pr_room > 0;
}

static bust_projected const *floor_corner(floor_corners const *const fc, s32 x, s32 z, bust_projected *const tmp)
{
	bust_projected *o = tmp;
	if (fc->cw) {
		int const i = ((z - fc->ft->z0) / fc->ft->step) * fc->cw + ((x - fc->ft->x0) / fc->ft->step);
		if (floor_pr_on[i]) {
			return &floor_pr[i];
		}
		floor_pr_on[i] = 1;
		o = &floor_pr[i];
	}
	fc->proj->project(fc->proj, fc->view, v3((f32)x, BUST_FLOOR_Y, (f32)z), o, fc->proj->user);
	return o;
}

/* The overlay's depth test of tile k and the tile's sort depth (FRIE 0x801e1af4..0x801e1b94). A tile goes only when one
 * corner's depth is in the drawer's window ((SZ >> 2) - 0x60 < 0x1000 unsigned: a tile at the camera's feet is dropped,
 * not drawn stretched). The depth read is `lw 0x1b0(t0)`: the tile's column in depth buffer 0, which holds the grid's
 * even lines (the two row buffers alternate as the rows are projected), so the tested corner is the tile's first column
 * on the even one of its two lines.
 * The sort depth: the floor's far layer; STRI's sorted floor takes the tile's OT bin (SZ >> 2) - 0x60 + floor_sort in the
 * engine's depth units (a bin is 4 x 0x155 / 4096 of them, as the overlays' other OT offsets; .claude/docs/Rendering.md "The
 * OT bucket and its ties"). The meshes' faces are linked from draw_frame's base ot - 0x180 (0x60 bins nearer), which the
 * engine leaves out of every face; the floor's bin is absolute, so it takes the 0x60 back to stay 0x80 bins behind a
 * face at its depth (a sort 0x20 behind sinks the dancers' feet into the floor). */
static bool floor_tile_depth(bust_stage const *const st, mat4 const *const view, int k, bool const depth_window_off, s32 *const depth)
{
	bust_floor_table const *const ft = st->floor_tiles;
	int const row = k / ft->cols, line = row + (row & 1);
	/* the GTE's raw SZ: the view-space depth, saturated to 16 bits (the projection's `depth` is SZ times the depth
	 * scale, an ordering-table value) */
	f32 const tz = mat_point_z(view, v3((f32)(ft->x0 + (k % ft->cols) * ft->step), BUST_FLOOR_Y, (f32)(ft->z0 + line * ft->step)));
	s32 const sz = tz < 0 ? 0 : tz > 65535.0f ? 0xffff : (s32)tz;
	if (!(depth_window_off ? sz > 0 : (u32)((sz >> 2) - 0x60) < 0x1000u)) {
		return false;
	}
	*depth = st->floor_sort >= 0 ? (s32)((((s64)((sz >> 2) + st->floor_sort)) * 4 * 0x155) >> 12) : 0xfff0;
	return true;
}

/* The packet's corners as the renderer takes a quad's: the GPU cuts an FT4 into (0, 1, 2) and (1, 2, 3); the renderer
 * fans a quad from its first corner, so the corners go in as 1, 3, 2, 0 to keep the same diagonal. */
static int const floor_ring[4] = { 1, 3, 2, 0 };

/* The floor through the GPU (gfx.h "GPU meshes"): the tiles are world-fixed, so their corners are handed over once and
 * a frame gives the view as the one node's matrix, the tiles' colour, the palette rows that changed and each drawn
 * tile's sort depth; the per-tile depth test stays here. For the original's projection under the sorted depth alone:
 * a tile's depth is its layer's, not its distance, so under a depth buffer the tiles stay polygons. The tiles past a
 * side of the screen, which emit_floor leaves out, cover no pixel: the GPU drops them. Where every tile is in the far
 * layer the mesh is one (gfx.h bust_mesh_gface.layer). False: the caller draws the floor. */
static bool floor_gpu(bust_renderer *const r, bust_stage const *const st, mat4 const *const view, bust_projection const *const proj, u32 const tex,
	u8 const rgb[3], bool const depth_window_off)
{
	bust_floor_table const *const ft = st->floor_tiles;
	static int allowed = -1;   /* BUST_GPU_FLOOR=0: the tiles stay polygons */
	if (allowed < 0) {
		char const *const e = getenv("BUST_GPU_FLOOR"); allowed = !(e && e[0] == '0');
	}
	if (!allowed) {
		return false;
	}
	/* the draw groups' boxes are measured from polygons, but where the renderer draws the floor as a layer: a chip's
	 * meshes are not measured */
	bool const layer = st->floor_sort < 0 && bust_gfx_mesh_layers(r);
	if (!g_gpu_mesh || (g_measure_meshes && !layer) || bust_gfx_poly_dump || proj->gpu_kind != BUST_MESH_PROJ_INT
		|| bust_gfx_depth_mode(r) != BUST_DEPTH_SORT || !bust_gfx_mesh_capable(r)) {
		return false;
	}
	gpu_sync(r);
	gpu_floor *const g = &g_floor;
	int const tiles = ft->cols * ft->rows;
	if (!g->ft) {
		g->ft = ft;
		g->tex = tex;
		bust_mesh_rec *const v = bust_calloc((size_t)(tiles > 0 ? tiles : 1), sizeof *v);
		bust_mesh_gface *const gf = bust_calloc((size_t)(tiles > 0 ? tiles : 1), sizeof *gf);
		g->tile = bust_alloc((size_t)(tiles > 0 ? tiles : 1) * sizeof *g->tile);
		g->row = bust_alloc((size_t)(tiles > 0 ? tiles : 1) * sizeof *g->row);
		g->face = bust_alloc((size_t)(tiles > 0 ? tiles : 1) * sizeof *g->face);
		g->depth = bust_alloc((size_t)(tiles > 0 ? tiles : 1) * sizeof *g->depth);
		bool ok = v && gf && g->tile && g->row && g->face && g->depth && tiles > 0 && tiles <= 0xffff;
		int out = 0;
		for (int k = 0; k < tiles; k++) {
			if (!ok) {
				break;
			}
			bust_floor_quad q;
			if (!bust_floor_quad_at(ft, k, NULL, 0, &q)) {
				continue;
			}
			bust_mesh_rec *const c = &v[out];
			for (int j = 0; j < 4; j++) {
				int const e = floor_ring[j];
				if (q.x[e] < -32768 || q.x[e] > 32767 || q.z[e] < -32768 || q.z[e] > 32767) {
					ok = false;
				}
				c->pos[j][0] = (s16)q.x[e]; c->pos[j][1] = (s16)BUST_FLOOR_Y; c->pos[j][2] = (s16)q.z[e];
				c->uv[j][0] = q.u[e]; c->uv[j][1] = q.v[e];
			}
			c->row = (s16)q.clut_row;
			c->nverts = 4;
			c->flags = BUST_MVTX_DOUBLE | BUST_MVTX_SHADED | BUST_MVTX_MESH_COLOUR;
			gf[out].texture = tex;
			gf[out].blend = BUST_BLEND_OPAQUE;
			gf[out].nverts = 4;
			gf[out].layer = st->floor_sort < 0;   /* every tile in the far layer: none over another */
			g->row[out] = c->row;
			g->tile[out++] = (u16)k;
		}
		g->faces = out;
		g->handle = ok && out ? bust_gfx_mesh_create(r, v, gf, out, 1) : 0;
		bust_free(v);
		bust_free(gf);
	}
	u32 const frame = bust_gfx_frame(r);
	if (!g->handle || g->ft != ft || g->tex != tex || g->drawn == frame) {
		return false;
	}
	g->drawn = frame;
	bust_mesh_node node;
	memset(&node, 0, sizeof node);
	proj->matrix(view, node.m);
	bust_mesh_frame fr;
	memset(&fr, 0, sizeof fr);
	fr.kind = BUST_MESH_PROJ_INT;
	fr.h = proj->h > 0 ? proj->h : BUST_PROJ_H;
	fr.x_shift = proj->x_shift;
	fr.near = proj->near;
	memcpy(fr.colour, rgb, 3);
	bust_gfx_mesh_frame(r, g->handle, &fr, &node);
	int n = 0;
	for (int i = 0; i < g->faces; i++) {
		int const k = g->tile[i];
		g->row[i] = (s16)(st->floor_rows ? st->floor_rows[k] : ft->clut_rows[k] + st->floor_row);
		s32 depth;
		if (!floor_tile_depth(st, view, k, depth_window_off, &depth)) {
			continue;
		}
		g->face[n] = (u32)i;
		g->depth[n++] = (f32)depth;
	}
	bust_gfx_mesh_rows(r, g->handle, g->row);
	bust_gfx_mesh_faces(r, g->handle, g->face, g->depth, NULL, n);
	return true;
}

static void emit_floor(bust_renderer *const r, bust_stage const *const st, mat4 const *const view,
	bust_projection const *const proj, bool const persp, bust_light const *const light, bool const depth_window_off)
{
	bust_floor_table const *const ft = st->floor_tiles;
	if (!ft || st->floor_tex_tim < 0 || st->floor_tex_tim >= st->tim_count) {
		return;
	}
	u32 const tex = st->tim_texture[st->floor_tex_tim];
	if (!tex) {
		return;
	}
	/* FT4: one colour for every corner of every tile. */
	u8 rgb[3];
	bust_floor_colour(ft, light, rgb);
	if (floor_gpu(r, st, view, proj, tex, rgb, depth_window_off)) {
		return;
	}
	int const *const ring = floor_ring;
	floor_corners fc = { proj, view, ft, 0 };
	int const corners = (ft->cols + 1) * (ft->rows + 1);
	if (ft->step > 0 && corners <= FLOOR_CORNERS && floor_pr_make(corners)) {
		fc.cw = ft->cols + 1;
		memset(floor_pr_on, 0, (size_t)corners);
	}
	bust_projected tmp;
	for (int k = 0; k < ft->cols * ft->rows; k++) {
		bust_floor_quad q;
		if (!bust_floor_quad_at(ft, k, st->floor_rows, st->floor_row, &q)) {
			continue;
		}
		/* the overlay's tile tests (FRIE 0x801e1af4..0x801e1b94): the depth window (floor_tile_depth), and a tile whose four
		 * corners are all off one side of the screen (x < 0 or x >= 0x200) does not go */
		s32 tile_depth;
		{
			bool all_left = true, all_right = true;
			for (int j = 0; j < 4; j++) {
				bust_projected const *const pr = floor_corner(&fc, q.x[j], q.z[j], &tmp);
				if (pr->x >= 0) {
					all_left = false;
				}
				if (pr->x < (f32)bust_gfx_width(r)) {
					all_right = false;   /* 0x200 in the console frame */
				}
			}
			if (!floor_tile_depth(st, view, k, depth_window_off, &tile_depth) || all_left || all_right) {
				continue;
			}
		}
		bust_poly p;
		memset(&p, 0, sizeof(p));
		p.nverts = 4;
		p.double_sided = true;
		p.texture = tex;
		p.clut_row = (u32)q.clut_row;
		p.blend = BUST_BLEND_OPAQUE;
		/* STRI's sorted floor sorts on its tile's bin under every projection: the float one's clipped path (emit_view_poly)
		 * took each corner's own depth, no bin behind the faces at all */
		if (st->floor_sort >= 0) {
			p.sort_set = true; p.sort_depth = (f32)tile_depth;
		}
		if (proj->to_view && proj->project_view) {
			bust_clip_vtx cv[4];
			for (int j = 0; j < 4; j++) {
				int c = ring[j];
				proj->to_view(proj, view, v3((f32)q.x[c], BUST_FLOOR_Y, (f32)q.z[c]), &cv[j].p, proj->user);
				cv[j].u = q.u[c];
				cv[j].v = q.v[c];
				cv[j].c[0] = rgb[0];
				cv[j].c[1] = rgb[1];
				cv[j].c[2] = rgb[2];
			}
			s32 const keep = depth_override;
			if (st->floor_sort < 0) {
				depth_override = tile_depth;
			}
			emit_view_poly(r, proj, &p, cv, 4, persp);
			depth_override = keep;
			continue;
		}
		for (int j = 0; j < 4; j++) {
			int c = ring[j];
			bust_projected const *const pr = floor_corner(&fc, q.x[c], q.z[c], &tmp);
			p.x[j] = pr->x;
			p.y[j] = pr->y;
			p.depth[j] = tile_depth;
			p.u[j] = q.u[c];
			p.v[j] = q.v[c];
			p.r[j] = rgb[0];
			p.g[j] = rgb[1];
			p.b[j] = rgb[2];
		}
		bust_gfx_submit(r, &p);
	}
}

/* The overlay's horizon panorama (model/panorama.h): the band from the camera matrix (VIEW without its X stretch), its
 * halves A / B alternating, each half's content back to front (the overlay links into one OT bin, last linked drawn
 * first), all at the farthest depth like the sky. */
/* NTSC-U runs the same overlay code on a 240-line screen: its projection's centre is y 120 (SetGeomOffset(256, 120)) and
 * the band's points are that screen's pixels. They come into the engine's 256-line frame as the 3D does (camera.c): x as
 * is, y scaled by 16/15 (120 -> 128). On PAL both steps are the identity. */
#define PANO_OFY_SHIFT (bust_region_is_ntsc() ? 8 : 0)
static f32 pano_frame_y(f32 y) { return bust_region_is_ntsc() ? y * 16.0f / 15.0f : y; }

static void pano_project(s32 const c[3], f32 *const sx, f32 *const sy, void *const user)
{
	bust_projection const *const proj = (bust_projection const *)user;
	mat4 const id = mat_identity();
	bust_projected pr;
	proj->project(proj, &id, v3((f32)c[0], (f32)c[1], (f32)c[2]), &pr, proj->user);
	*sx = pr.x;
	*sy = pr.y - (f32)PANO_OFY_SHIFT;
}

bool bust_scene_pano_halves_flip, bust_scene_pano_interleave = true;

static void emit_panorama(bust_renderer *r, bust_scene const *const s)
{
	mat4 const *v = &s->cam.view;
	f32 const stretch = bust_orig_x_stretch(), yzoom = bust_orig_y_zoom();   /* the view's, undone (camera.c) */
	s16 rot[3][3];
	s32 trans[3];
	for (int i = 0; i < 3; i++) {
		f32 k = i == 0 ? 1.0f / stretch : i == 1 ? 1.0f / yzoom : 1.0f;
		for (int j = 0; j < 3; j++) {
			rot[i][j] = (s16)lroundf(v->m[i][j] * k * 4096.0f);
		}
		trans[i] = (s32)lroundf(v->m[i][3] * k);
	}
	bust_pano_def const *const pd = s->pano_def;
	int const layers = pd->layers;
	static bust_pano_quad qs[4][BUST_PANO_MAX_QUADS];
	static int const ring[4] = { 0, 1, 3, 2 };
	if (!s->pano_content) {
		return;
	}
	for (int layer = 0; layer < layers; layer++) {
	int count[4] = { -1, -1, -1, -1 };   /* the halves' content, asked once a band (per parity, or per index & 3) */
	bust_pano_band band;
	bust_pano_band_build(rot, trans, pd->dist[layer], s->pano_form_set ? s->pano_form : pd->form[layer], pano_project,
		(void *)&s->overlay_projection, &band);
	/* the halves walked last to first: a scrolled strip's overhang into the next half lies over that half's gradient
	 * (drawn first to last, every half's gradient would cover the previous half's overhangs) */
	/* the halves in their walk order, with their content (the console's `sky halves flip` walks them first to last) */
	int walk[BUST_PANO_SLOTS], wkey[BUST_PANO_SLOTS], nw = 0, most = 0;
	for (int kk = BUST_PANO_SLOTS - 1; kk >= 0; kk--) {
		int const k = bust_scene_pano_halves_flip ? BUST_PANO_SLOTS - 1 - kk : kk;
		int i = band.first + k;
		if (!bust_pano_half_visible(pd, &band, k)) {
			continue;
		}
		int const key = pd->by_index ? (i & 3) : (i & 1);
		if (count[key] < 0) {
			count[key] = s->pano_content(s->stage_draw_user, layer, key, qs[key], BUST_PANO_MAX_QUADS);
		}
		walk[nw] = k; wkey[nw++] = key;
		if (count[key] > most) {
			most = count[key];
		}
	}
	/* the m-th quad of every half before the next (strip by strip across the halves): a strip scrolled past its half's
	 * edge overhangs into the next half, and drawn half by half (the console's `sky interleave off`) that overhang lay
	 * over the next half's nearer strips until the strip's texture looped (KAPO's clouds) */
	bool const across = bust_scene_pano_interleave;
	for (int outer = 0; outer < (across ? most : nw); outer++) {
		for (int inner = 0; inner < (across ? nw : most); inner++) {
			int const h = across ? inner : outer, m = across ? outer : inner;
			int const k = walk[h], n = count[wkey[h]];
			if (m >= n) {
				continue;
			}
			bust_pano_quad const *q = qs[wkey[h]];
			/* The overlay links into one LIFO bin: the last linked paints first. SYOW's backdrop (its quad 0) is linked last. */
			bust_pano_quad const *const e = q[0].tex < 0 ? &q[m == 0 ? 0 : n - m] : &q[n - 1 - m];
			bust_poly p;
			memset(&p, 0, sizeof p);
			p.nverts = 4;
			p.double_sided = true;
			p.blend = (bust_blend)e->blend;
			if (e->tex >= 0) {
				p.texture = s->pano_tex[e->tex];
				if (!p.texture) {
					continue;
				}
				p.clut_row = (u32)e->clut_row;
			}
			for (int j = 0; j < 4; j++) {
				int c = ring[j];
				bust_pano_point(&band.half[k], e->bx[c], e->by[c], &p.x[j], &p.y[j]);
				if (e->bx_frac > 0.0f) {   /* between two whole band x's, each mapped as the original maps them */
					f32 nx, ny;
					bust_pano_point(&band.half[k], e->bx[c] + 1, e->by[c], &nx, &ny);
					p.x[j] += (nx - p.x[j]) * e->bx_frac;
					p.y[j] += (ny - p.y[j]) * e->bx_frac;
				}
				if (e->cx[c] != 0.0f || e->cy[c] != 0.0f) {   /* a corner between two lists: its own fractions, by the band's steps there */
					f32 ox, oy, nx, ny, mx, my;
					bust_pano_point(&band.half[k], e->bx[c], e->by[c], &ox, &oy);
					bust_pano_point(&band.half[k], e->bx[c] + 1, e->by[c], &nx, &ny);
					bust_pano_point(&band.half[k], e->bx[c], e->by[c] + 1, &mx, &my);
					p.x[j] += (nx - ox) * e->cx[c] + (mx - ox) * e->cy[c];
					p.y[j] += (ny - oy) * e->cx[c] + (my - oy) * e->cy[c];
				}
				p.y[j] = pano_frame_y(p.y[j] + (f32)e->screen_dy);
				p.depth[j] = 0xfffe - layer;   /* bins 0x3ffc, 0x3ff8: the near band over the far one */
				p.u[j] = e->u[c];
				p.v[j] = e->v[c];
				if (e->tex >= 0) {
					p.r[j] = p.g[j] = p.b[j] = 128;
				} else {
					p.r[j] = e->rgb[c][0]; p.g[j] = e->rgb[c][1]; p.b[j] = e->rgb[c][2];
				}
			}
			bust_gfx_submit(r, &p);
		}
	}
	}
}



static s32 turn_sin(u32 const a) { return (s32)lround(sin((a & 0xfff) * M_PI / 2048.0) * 4096.0); }

mat4 bust_scene_turn_y(u16 const angle, vec3 const rest)
{
	s32 c = turn_sin((u32)angle + 0x400), sn = turn_sin(angle);
	s32 const in[3] = { (s32)rest.x, (s32)rest.y, (s32)rest.z };
	f32 const cf = (f32)c / 4096.0f, sf = (f32)sn / 4096.0f;
	mat4 m = mat_identity();
	m.m[0][0] = cf;  m.m[0][2] = sf;
	m.m[2][0] = -sf; m.m[2][2] = cf;
	m.m[0][3] = (f32)((c * in[0] + sn * in[2]) >> 12);
	m.m[1][3] = (f32)in[1];
	m.m[2][3] = (f32)((-sn * in[0] + c * in[2]) >> 12);
	return m;
}

/* A node world's rotation: its linear part's columns made orthonormal (Gram-Schmidt, x first), so a node scaled unevenly
 * (HAM's bins: 0.3751, 0.3753, 0.3751) still gives a true rotation; false for a degenerate part. */
static bool world_rotation(mat4 const *const m, f32 q[3][3])
{
	vec3 c[3];
	for (int j = 0; j < 3; j++) {
		c[j] = v3(m->m[0][j], m->m[1][j], m->m[2][j]);
	}
	for (int j = 0; j < 3; j++) {
		for (int k = 0; k < j; k++) {
			f32 const d = v3_dot(c[j], c[k]);
			c[j] = v3(c[j].x - c[k].x * d, c[j].y - c[k].y * d, c[j].z - c[k].z * d);
		}
		f32 const l = sqrtf(v3_dot(c[j], c[j]));
		if (!(l > 1e-6f)) {
			return false;
		}
		c[j] = v3(c[j].x / l, c[j].y / l, c[j].z / l);
	}
	for (int j = 0; j < 3; j++) {
		q[0][j] = c[j].x; q[1][j] = c[j].y; q[2][j] = c[j].z;
	}
	return true;
}

/* A stage node's world drawn a part `w` of the way from `a` to `b` (smooth stage motion). Each world is taken apart into a
 * rotation (world_rotation), the rest of its linear part (its scale and shear, S = Q^T L) and its place. A change whose
 * rotation turns by 0.6 to 90 degrees is followed along the screw that carries a's place to b's with that turn (a node
 * carried round a far axis, KERY's ring of walls 6000 units out turning up to 22.5 degrees a game frame, keeps its arc and
 * distance), the scale and shear blended element by element: the path ends on b exactly, a node's uneven scale included
 * (taken whole into the turn, it made the turn's axis wrong, and HAM's bins swung up to 90 units off between ticks). Any
 * other change is blended element by element, and a jump over 2000 units without a turn (a spawn) is not blended: false. */
bool bust_scene_stage_node_between(mat4 const *const a, mat4 const *const b, f32 const w, mat4 *const out)
{
	f32 qa[3][3], qb[3][3];
	if (world_rotation(a, qa) && world_rotation(b, qb)) {
		f32 R[3][3];   /* the turn from a to b: Qb Qa^T */
		for (int i = 0; i < 3; i++) {
			for (int j = 0; j < 3; j++) {
				R[i][j] = qb[i][0] * qa[j][0] + qb[i][1] * qa[j][1] + qb[i][2] * qa[j][2];
			}
		}
		f32 const cs = (R[0][0] + R[1][1] + R[2][2] - 1.0f) * 0.5f;
		if (cs < 0.99995f && cs > 0.0f) {   /* a turn of 0.6 to 90 degrees */
			f32 const th = acosf(cs), sn = sinf(th);
			vec3 u = v3((R[2][1] - R[1][2]) / (2.0f * sn), (R[0][2] - R[2][0]) / (2.0f * sn), (R[1][0] - R[0][1]) / (2.0f * sn));
			f32 const ul = sqrtf(v3_dot(u, u));
			if (ul > 0.5f) {
				u = v3(u.x / ul, u.y / ul, u.z / ul);
				vec3 const ta = v3(a->m[0][3], a->m[1][3], a->m[2][3]), tb = v3(b->m[0][3], b->m[1][3], b->m[2][3]);
				/* the screw's slide: b's place less a's place turned (t = tb - R ta) */
				vec3 const t = v3(tb.x - (R[0][0] * ta.x + R[0][1] * ta.y + R[0][2] * ta.z), tb.y - (R[1][0] * ta.x + R[1][1] * ta.y + R[1][2] * ta.z),
					tb.z - (R[2][0] * ta.x + R[2][1] * ta.y + R[2][2] * ta.z));
				f32 const along = v3_dot(t, u);
				vec3 const tp = v3(t.x - u.x * along, t.y - u.y * along, t.z - u.z * along), uxt = v3_cross(u, tp);
				f32 const cot = cosf(th * 0.5f) / sinf(th * 0.5f);
				vec3 const c = v3((tp.x + cot * uxt.x) * 0.5f, (tp.y + cot * uxt.y) * 0.5f, (tp.z + cot * uxt.z) * 0.5f);   /* on the axis */
				f32 const wt = th * w, wc = cosf(wt), ws = sinf(wt), k = 1.0f - wc;
				f32 P[3][3];   /* the turn by w of it */
				f32 const ua[3] = { u.x, u.y, u.z };
				for (int i = 0; i < 3; i++) {
					for (int j = 0; j < 3; j++) {
						P[i][j] = ua[i] * ua[j] * k + (i == j ? wc : 0.0f);
					}
				}
				P[0][1] -= u.z * ws; P[0][2] += u.y * ws;
				P[1][0] += u.z * ws; P[1][2] -= u.x * ws;
				P[2][0] -= u.y * ws; P[2][1] += u.x * ws;
				/* the scale and shear of each (S = Q^T L), blended */
				f32 S[3][3];
				for (int i = 0; i < 3; i++) {
					for (int j = 0; j < 3; j++) {
						f32 sa = 0.0f, sb = 0.0f;
						for (int r = 0; r < 3; r++) {
							sa += qa[r][i] * a->m[r][j]; sb += qb[r][i] * b->m[r][j];
						}
						S[i][j] = sa + (sb - sa) * w;
					}
				}
				/* the linear part: P Qa S; the place: a's turned about the axis, slid along it */
				*out = mat_identity();
				for (int i = 0; i < 3; i++) {
					f32 PQ[3];
					for (int j = 0; j < 3; j++) {
						PQ[j] = P[i][0] * qa[0][j] + P[i][1] * qa[1][j] + P[i][2] * qa[2][j];
					}
					for (int j = 0; j < 3; j++) {
						out->m[i][j] = PQ[0] * S[0][j] + PQ[1] * S[1][j] + PQ[2] * S[2][j];
					}
				}
				f32 const ca[3] = { c.x, c.y, c.z }, d[3] = { ta.x - c.x, ta.y - c.y, ta.z - c.z };
				for (int i = 0; i < 3; i++) {
					out->m[i][3] = ca[i] + P[i][0] * d[0] + P[i][1] * d[1] + P[i][2] * d[2] + ua[i] * along * w;
				}
				return true;
			}
		}
	}
	f32 const dx = b->m[0][3] - a->m[0][3], dy = b->m[1][3] - a->m[1][3], dz = b->m[2][3] - a->m[2][3];
	if (dx * dx + dy * dy + dz * dz > 2000.0f * 2000.0f) {
		return false;
	}
	for (int i = 0; i < 4; i++) {
		for (int j = 0; j < 4; j++) {
			out->m[i][j] = a->m[i][j] + (b->m[i][j] - a->m[i][j]) * w;
		}
	}
	return true;
}

void bust_scene_colour_quad(bust_scene const *const s, bust_renderer *const r, mat4 const *const view, vec3 const p[4], u8 const rgb[4][3], int const blend)
{
	bust_projection const *const proj = &s->overlay_projection;
	bust_poly q;
	memset(&q, 0, sizeof q);
	q.double_sided = true;
	q.blend = blend;
	if (proj->to_view && proj->project_view) {
		bust_clip_vtx cv[4];
		for (int j = 0; j < 4; j++) {
			proj->to_view(proj, view, p[j], &cv[j].p, proj->user);
			cv[j].u = cv[j].v = 0;
			for (int c = 0; c < 3; c++) {
				cv[j].c[c] = rgb[j][c];
			}
		}
		emit_view_poly(r, proj, &q, cv, 4, s->persp_texture);
		return;
	}
	q.nverts = 4;
	for (int j = 0; j < 4; j++) {
		bust_projected pr;
		proj->project(proj, view, p[j], &pr, proj->user);
		q.x[j] = pr.x; q.y[j] = pr.y; q.depth[j] = pr.depth;
		q.r[j] = rgb[j][0]; q.g[j] = rgb[j][1]; q.b[j] = rgb[j][2];
	}
	bust_gfx_submit(r, &q);
}

/* world_quad's polygon from its corners as projected: the stage TIM's texels, one shade, each corner's depth `bins`
 * slots nearer. */
static void world_quad_put(bust_scene const *const s, bust_renderer *const r, bust_projected const pr[4], f32 const u[4], f32 const v[4], int const tim,
	int const row, int const blend, u8 const shade, int const bins)
{
	bust_poly q;
	memset(&q, 0, sizeof q);
	q.double_sided = true;
	q.texture = s->stage->tim_texture[tim];
	q.clut_row = (u32)row;
	q.blend = blend;
	q.nverts = 4;
	for (int j = 0; j < 4; j++) {
		q.x[j] = pr[j].x; q.y[j] = pr[j].y; q.depth[j] = OT_NEARER(pr[j].depth, bins);
		q.u[j] = u[j]; q.v[j] = v[j];
		q.r[j] = q.g[j] = q.b[j] = shade;
	}
	bust_gfx_submit(r, &q);
}

static bool world_quad_tim(bust_scene const *const s, int const tim)
{
	return s->stage && tim >= 0 && tim < s->stage->tim_count && s->stage->tim_texture[tim];
}

void bust_scene_world_quad(bust_scene const *const s, bust_renderer *const r, mat4 const *const view, vec3 const p[4], f32 const u[4], f32 const v[4],
	int const tim, int const row, int const blend, u8 const shade, int const bins)
{
	if (!world_quad_tim(s, tim)) {
		return;
	}
	bust_projection const *const proj = &s->overlay_projection;
	if (proj->to_view && proj->project_view) {
		bust_poly q;
		memset(&q, 0, sizeof q);
		q.double_sided = true;
		q.texture = s->stage->tim_texture[tim];
		q.clut_row = (u32)row;
		q.blend = blend;
		bust_clip_vtx cv[4];
		for (int j = 0; j < 4; j++) {
			proj->to_view(proj, view, p[j], &cv[j].p, proj->user);
			cv[j].u = u[j];
			cv[j].v = v[j];
			cv[j].c[0] = cv[j].c[1] = cv[j].c[2] = shade;
		}
		s32 const bias = depth_bias;
		depth_bias = bias + bins / 3;
		emit_view_poly(r, proj, &q, cv, 4, s->persp_texture);
		depth_bias = bias;
		return;
	}
	bust_projected pr[4];
	for (int j = 0; j < 4; j++) {
		proj->project(proj, view, p[j], &pr[j], proj->user);
	}
	world_quad_put(s, r, pr, u, v, tim, row, blend, shade, bins);
}

void bust_scene_world_quad_projected(bust_scene const *const s, bust_renderer *const r, bust_projected const pr[4], f32 const u[4], f32 const v[4],
	int const tim, int const row, int const blend, u8 const shade, int const bins)
{
	if (world_quad_tim(s, tim)) {
		world_quad_put(s, r, pr, u, v, tim, row, blend, shade, bins);
	}
}

void bust_scene_sprite(bust_scene const *const s, bust_renderer *const r, mat4 const *const view, vec3 const at, s32 const ox[4], s32 const oy[4],
	f32 const u[4], f32 const v[4], int const tim, int const row, int const blend, u8 const shade, int const nearer)
{
	if (!s->stage || tim < 0 || tim >= s->stage->tim_count || !s->stage->tim_texture[tim]) {
		return;
	}
	bust_projection const *const proj = &s->overlay_projection;
	bust_projected pr;
	proj->project(proj, view, at, &pr, proj->user);
	bust_poly q;
	memset(&q, 0, sizeof q);
	q.nverts = 4;
	q.double_sided = true;
	q.texture = s->stage->tim_texture[tim];
	q.clut_row = (u32)row;
	q.blend = blend;
	for (int j = 0; j < 4; j++) {
		q.x[j] = pr.x + (f32)ox[j]; q.y[j] = pr.y + (f32)oy[j];
		q.u[j] = u[j]; q.v[j] = v[j];
		q.r[j] = q.g[j] = q.b[j] = shade;
		q.depth[j] = nearer ? OT_NEARER(pr.depth, nearer) : pr.depth;
	}
	bust_gfx_submit(r, &q);
}

void bust_scene_screen_poly(bust_scene const *const s, bust_renderer *const r, int n, f32 const x[4], f32 const y[4], f32 const u[4], f32 const v[4],
	u8 const rgb[4][3], s32 const depth[4], int const tim, u32 const texture, int const row, int const blend)
{
	bust_poly q;
	memset(&q, 0, sizeof q);
	q.nverts = n < 3 ? 3 : n > 4 ? 4 : n;
	q.double_sided = true;
	q.blend = blend;
	q.clut_row = (u32)row;
	if (tim < 0) {
		q.texture = texture;
	} else {
		if (!s->stage || tim >= s->stage->tim_count || !s->stage->tim_texture[tim]) {
			return;
		}
		q.texture = s->stage->tim_texture[tim];
	}
	for (int j = 0; j < q.nverts; j++) {
		q.x[j] = x[j]; q.y[j] = y[j]; q.u[j] = u[j]; q.v[j] = v[j];
		q.r[j] = rgb[j][0]; q.g[j] = rgb[j][1]; q.b[j] = rgb[j][2];
		q.depth[j] = depth[j];
	}
	bust_gfx_submit(r, &q);
}

void bust_scene_project(bust_scene const *const s, mat4 const *const view, vec3 const at, bust_projected *const out)
{
	s->overlay_projection.project(&s->overlay_projection, view, at, out, s->overlay_projection.user);
}

bool bust_scene_view_im(bust_scene const *const s, mat4 const *const view, s32 im[3][4])
{
	bust_projection const *const proj = &s->overlay_projection;
	if (!proj->matrix || !proj->project_im || (proj->to_view && proj->project_view)) {
		return false;
	}
	proj->matrix(view, im);
	return true;
}

void bust_scene_project_im(bust_scene const *const s, s32 const im[3][4], vec3 const at, bust_projected *const out)
{
	s->overlay_projection.project_im(&s->overlay_projection, im, at, out);
}

f32 bust_scene_view_otz(mat4 const *const view, vec3 const at) { return mat_transform_point(*view, at).z / 4.0f; }


/* The shadow pieces' nodes (type 4) of a character mesh in stream order, and the body node each follows: the n-th piece
 * uses list[n] (CharStruct + 0x36d2; read from the frozen RAM for FRIE, taken to be the same for every dancer: the
 * skeleton is). */

/* shadow_draw (0x8002e338): each piece's vertices go through `world(body node)`, are flattened onto y = 0 along the light
 * direction (x' = x - p.x / p.y * y, z' = z - p.z / p.y * y), projected and drawn as flat 0x30 subtractive polygons,
 * front-facing ones only (the original's signed-area test). */
/* One body's shadow pieces under its placement P (the body nodes its shadow list names). */
/* BROKEN MODE (CHEATS > GOOFS): the rest pose carried by the root's animated motion, node 0's pose over its rest (its
 * height, travel and turns, and the rest file's 0.375 root scale undone: the bare rest pose draws the bodies 2.7x small), so
 * the body moves on every axis as the clip does and only the limbs stay still. */
static mat4 root_motion(bust_actor const *const a)
{
	return a->posed ? mat_mul(a->pose[0], mat_inverse_affine(a->mesh.nodes[0].world)) : mat_identity();
}

/* Node n's matrix under the placement: the clip's pose, the rest pose when not posed, or BROKEN MODE's (rm: root_motion). */
static mat4 node_local(bust_scene const *const s, bust_actor const *const a, int n, mat4 const *const rm)
{
	if (s->broken) {
		return mat_mul(*rm, a->mesh.nodes[n].world);
	}
	return a->posed ? a->pose[n] : a->mesh.nodes[n].world;
}

/* A glTF body's shadow: its shadow pieces (model.h bust_native_face.shadow), else its own faces, flattened along the light
 * onto the floor as the disc's pieces are (below): the faces whose flattened corners turn the front way, subtractive 0x30
 * under the draw mask, so overlaps darken once. */
static void emit_native_shadow(bust_renderer *const r, bust_scene const *const s, bust_actor const *const a, mat4 const P, mat4 const *const view, f32 const kx, f32 const kz)
{
	bust_mesh const *const m = &a->mesh;
	static mat4 *W;
	static int wcap;
	int const np = bust_mesh_pose_count(m);
	if (np > wcap) {
		mat4 *const nb = bust_realloc(W, (size_t)np * sizeof *nb);
		if (!nb) {
			return;
		}
		W = nb;
		wcap = np;
	}
	mat4 const rm = root_motion(a);
	for (int n = 0; n < m->node_count; n++) {
		W[n] = mat_mul(P, node_local(s, a, n, &rm));
	}
	bust_mesh_blend_poses(m, W);
	bool const pieces = m->native_shadow_count > 0;
	vec3 const *const morph = actor_morph(a);
	bust_gfx_dump_tag = 200;
	for (int i = 0; i < m->native_face_count; i++) {
		bust_native_face const *f = &m->native_faces[i];
		if (f->shadow != pieces) {
			continue;
		}
		bust_projected pv[3];
		for (int k = 0; k < 3; k++) {
			vec3 wv = mat_transform_point(W[f->vnode[k]], morph ? v3_add(f->local[k], morph[f->shade[k]]) : f->local[k]);
			wv.x -= kx * wv.y;
			wv.z -= kz * wv.y;
			wv.y = BUST_FLOOR_Y;
			s->projection.project(&s->projection, view, wv, &pv[k], s->projection.user);
		}
		f32 const cross_a = (pv[1].x - pv[0].x) * (pv[2].y - pv[0].y), cross_b = (pv[1].y - pv[0].y) * (pv[2].x - pv[0].x);
		if (!(cross_b < cross_a)) {
			continue;
		}
		bust_poly p;
		memset(&p, 0, sizeof(p));
		p.nverts = 3;
		p.double_sided = true;
		p.blend = BUST_BLEND_SUBTRACTIVE;
		p.mask = true;
		for (int k = 0; k < 3; k++) {
			p.x[k] = pv[k].x; p.y[k] = pv[k].y;
			p.r[k] = p.g[k] = p.b[k] = 0x30;
			p.depth[k] = 0xffe0;
		}
		bust_gfx_submit(r, &p);
	}
}

/* A body's shadow pieces: its type-4 nodes in stream order. Their count. */
static int shadow_pieces(bust_mesh const *const m, int order[BUST_MAX_NODES])
{
	int nshadow = 0;
	for (int n = 0; n < m->node_count; n++) {
		if (m->nodes[n].type == 4) {
			order[nshadow++] = n;
		}
	}
	for (int a1 = 1; a1 < nshadow; a1++) {
		for (int b1 = a1; b1 > 0 && m->nodes[order[b1]].state_off < m->nodes[order[b1 - 1]].state_off; b1--) {
			int const t = order[b1]; order[b1] = order[b1 - 1]; order[b1 - 1] = t;
		}
	}
	return nshadow;
}

/* A piece's face record (shadow_node_draw, 0x8002dfd8): a triangle's corners are the record's bytes 1, 2, 3 (byte 0 is not
 * one); a quad's F4 takes bytes 3, 0, 2, 1 in the GPU's order, the ring 3, 0, 1, 2; both are face-tested on bytes 1, 2, 3. */
static int const shadow_tri_at[3] = { 1, 2, 3 }, shadow_quad_at[4] = { 3, 0, 1, 2 };

/* The shadow's mesh for the renderer: every piece's faces, a piece's corners under the piece's number as their node. A
 * quad's ring starts at byte 1, so that the corners the face is tested on are the record's first three and the cut into
 * two triangles is the ring's own (bytes 1 and 3). */
static bool shadow_build(bust_renderer *const r, gpu_shadow *const g, bust_mesh const *const m)
{
	int order[BUST_MAX_NODES];
	int const pieces = shadow_pieces(m, order);
	int faces = 0;
	for (int k = 0; k < pieces; k++) {
		u8 const *const st = m->data + m->nodes[order[k]].state_off;
		u32 const nv = rd32(st + 0x10);
		faces += nv == 0 || nv > 256 ? 0 : rd16(st + 0x14) + rd16(st + 0x16);
	}
	if (!pieces || !faces) {
		return false;
	}
	bust_mesh_rec *const v = bust_calloc((size_t)faces, sizeof *v);
	bust_mesh_gface *const gf = bust_calloc((size_t)faces, sizeof *gf);
	g->face = bust_alloc((size_t)faces * sizeof *g->face);
	g->depth = bust_alloc((size_t)faces * sizeof *g->depth);
	int out = 0;
	for (int k = 0; k < pieces && v && gf && g->face && g->depth; k++) {
		u8 const *const st = m->data + m->nodes[order[k]].state_off;
		u32 const nv = rd32(st + 0x10), ntri = rd16(st + 0x14), nquad = rd16(st + 0x16);
		if (nv == 0 || nv > 256) {
			continue;
		}
		u8 const *rec = st + 0x4c + 8 * nv;
		for (u32 f = 0; f < ntri + nquad; f++, rec += 8) {
			int const n4 = f < ntri ? 3 : 4;
			if (rec[1] >= nv || rec[2] >= nv || rec[3] >= nv || (n4 == 4 && rec[0] >= nv)) {
				continue;
			}
			bust_mesh_rec *const c = &v[out];
			for (int q = 0; q < 4; q++) {
				u8 const *const vp = st + 0x4c + 8 * (u32)rec[q < n4 ? (q + 1) & 3 : 3];
				c->pos[q][0] = (s16)rd16(vp); c->pos[q][1] = (s16)rd16(vp + 2); c->pos[q][2] = (s16)rd16(vp + 4);
				c->pos[q][3] = (s16)k;
				c->nrm[q][3] = (s16)k;
				c->base[q] = 0x303030u;
			}
			c->node = (s16)k;
			c->nverts = (u8)n4;
			gf[out].blend = BUST_BLEND_SUBTRACTIVE;
			gf[out].nverts = (u8)n4;
			gf[out].layer = true;
			gf[out].mask = true;   /* shadow_draw brackets the pieces with SetDrawMask(1, 1): overlaps darken once */
			g->face[out] = (u32)out;
			g->depth[out++] = (f32)0xffe0;   /* after the floor, before everything else */
		}
	}
	g->pieces = pieces;
	g->faces = out;
	g->handle = out ? bust_gfx_mesh_create(r, v, gf, out, pieces) : 0;
	if (g->handle && !bust_gfx_mesh_layer(r, g->handle)) {
		g->handle = 0;
	}
	bust_free(v);
	bust_free(gf);
	return g->handle != 0;
}

/* A body's shadow through the renderer's layers (gfx.h bust_mesh_gface.layer), where it draws them: the pieces' corners
 * are handed over once and a frame gives each piece its body node's matrix, flattened onto the floor along the light
 * and under the view; the face test is the renderer's. For the original's projection under the sorted depth. False: the
 * caller draws the pieces as polygons. */
static bool shadow_gpu(bust_renderer *const r, bust_scene const *const s, bust_actor const *const a, mat4 const *const P, mat4 const *const view,
	f32 const kx, f32 const kz)
{
	static int allowed = -1;   /* BUST_GPU_SHADOW=0: the pieces stay polygons */
	if (allowed < 0) {
		char const *const e = getenv("BUST_GPU_SHADOW"); allowed = !(e && e[0] == '0');
	}
	bust_projection const *const proj = &s->projection;
	if (!allowed || !g_gpu_mesh || bust_gfx_poly_dump || proj->gpu_kind != BUST_MESH_PROJ_INT
		|| bust_gfx_depth_mode(r) != BUST_DEPTH_SORT || !bust_gfx_mesh_layers(r)) {
		return false;
	}
	gpu_sync(r);
	bust_mesh const *const m = &a->mesh;
	gpu_shadow *g = NULL;
	for (int i = 0; i < SHADOW_MESHES && !g; i++) {
		if (g_shadow[i].m == m) {
			g = &g_shadow[i];
		}
	}
	for (int i = 0; i < SHADOW_MESHES && !g; i++) {
		if (!g_shadow[i].m) {
			g = &g_shadow[i];
			g->m = m;
			shadow_build(r, g, m);
		}
	}
	u32 const frame = bust_gfx_frame(r);
	if (!g || !g->handle || g->drawn == frame) {
		return false;
	}
	g->drawn = frame;
	/* the floor's plane along the light, then the view: x - kx y, the floor's height, z - kz y */
	mat4 flat = mat_identity(), on_floor, seen;
	flat.m[0][1] = -kx;
	flat.m[1][1] = 0.0f;
	flat.m[1][3] = BUST_FLOOR_Y;
	flat.m[2][1] = -kz;
	mat_mul_into(&on_floor, &flat, P);
	mat_mul_into(&seen, view, &on_floor);
	static bust_mesh_node node[BUST_MAX_NODES];
	mat4 const rm = root_motion(a);
	for (int k = 0; k < g->pieces; k++) {
		bust_mesh_node *const o = &node[k];
		memset(o, 0, sizeof *o);
		int const body = k < a->shadow_count ? a->shadow_list[k] : m->node_count;
		if (body >= m->node_count) {
			o->hide = true;
			continue;
		}
		mat4 const local = node_local(s, a, body, &rm);
		mat4 w;
		mat_mul_into(&w, &seen, &local);
		proj->matrix(&w, o->m);
	}
	bust_mesh_frame fr;
	memset(&fr, 0, sizeof fr);
	fr.kind = BUST_MESH_PROJ_INT;
	fr.h = proj->h > 0 ? proj->h : BUST_PROJ_H;
	fr.x_shift = proj->x_shift;
	fr.near = proj->near;
	bust_gfx_mesh_frame(r, g->handle, &fr, node);
	bust_gfx_mesh_faces(r, g->handle, g->face, g->depth, NULL, g->faces);
	return true;
}

static void emit_body_shadow(bust_renderer *const r, bust_scene const *const s, bust_actor const *const a, mat4 const P, mat4 const *const view, f32 const kx, f32 const kz)
{
	bust_mesh const *const m = &a->mesh;
	if (m->native && m->node_count && !a->no_shadow) {
		emit_native_shadow(r, s, a, P, view, kx, kz); return;
	}
	if (!m->node_count || !m->data || a->no_shadow) {
		return;
	}
	int order[BUST_MAX_NODES];
	int const nshadow = shadow_pieces(m, order);
	int const nlist = a->shadow_count;
	u8 const *const list = a->shadow_list;
	if (!nlist) {
		return;
	}
	if (shadow_gpu(r, s, a, &P, view, kx, kz)) {
		return;
	}
	mat4 const rm = root_motion(a);
	/* a projection that keeps its matrix in integers is given it once, not a vertex (bust_projection.project_im) */
	bust_projection const *const proj = &s->projection;
	bool const kept = proj->matrix && proj->project_im;
	s32 im[3][4];
	if (kept) {
		proj->matrix(view, im);
	}
	/* every piece's polygon but for its corners' places */
	bust_poly p;
	memset(&p, 0, sizeof(p));
	p.double_sided = true;
	p.blend = BUST_BLEND_SUBTRACTIVE;
	p.mask = true;   /* shadow_draw brackets the pieces with SetDrawMask(1, 1): overlaps darken once */
	for (int q = 0; q < 4; q++) {
		p.r[q] = p.g[q] = p.b[q] = 0x30;
		p.depth[q] = 0xffe0;   /* after the floor, before everything else */
	}
	for (int k = 0; k < nshadow && k < nlist; k++) {
		bust_node const *const nd = &m->nodes[order[k]];
		int const body = list[k];
		bust_gfx_dump_tag = 200 + k;
		if (body >= m->node_count) {
			continue;
		}
		mat4 const local = node_local(s, a, body, &rm);
		mat4 W;
		mat_mul_into(&W, &P, &local);
		u8 const *const st = m->data + nd->state_off;
		u32 const nv = rd32(st + 0x10);
		u32 ntri = rd16(st + 0x14), nquad = rd16(st + 0x16);
		if (nv == 0 || nv > 256) {
			continue;
		}
		bust_projected pv[256];
		for (u32 v = 0; v < nv; v++) {
			u8 const *const vp = st + 0x4c + 8 * v;
			vec3 wv = mat_point(&W, v3((f32)(s16)rd16(vp), (f32)(s16)rd16(vp + 2), (f32)(s16)rd16(vp + 4)));
			wv.x -= kx * wv.y;
			wv.z -= kz * wv.y;
			wv.y = BUST_FLOOR_Y;
			if (kept) {
				proj->project_im(proj, im, wv, &pv[v]);
			} else {
				proj->project(proj, view, wv, &pv[v], proj->user);
			}
		}
		u8 const *rec = st + 0x4c + 8 * nv;
		for (u32 f = 0; f < ntri + nquad; f++, rec += 8) {
			int const n4 = f < ntri ? 3 : 4;
			bust_projected const *c[4];
			bool bad = false;
			for (int q = 0; q < n4; q++) {
				u32 const id = rec[n4 == 3 ? shadow_tri_at[q] : shadow_quad_at[q]];
				if (id >= nv) {
					bad = true; break;
				}
				c[q] = &pv[id];
			}
			if (bad || rec[1] >= nv || rec[2] >= nv || rec[3] >= nv) {
				continue;
			}
			bust_projected const *const fa = &pv[rec[1]], *const fb = &pv[rec[2]], *const fc = &pv[rec[3]];
			f32 const cross_a = (fb->x - fa->x) * (fc->y - fa->y);
			f32 const cross_b = (fb->y - fa->y) * (fc->x - fa->x);
			if (!(cross_b < cross_a)) {
				continue;
			}
			p.nverts = n4;
			p.x[3] = p.y[3] = 0.0f;
			for (int q = 0; q < n4; q++) {
				p.x[q] = c[q]->x; p.y[q] = c[q]->y;
			}
			bust_gfx_submit(r, &p);
		}
	}
}

/* shadow_draw (0x8002e338) projects along row 0 of the light direction matrix at *0x800693c0, which the per-CharStruct draw
 * (0x80031138) points at the dancer's own block (+0x4400): each dancer's shadow follows its own light as light_anim_update
 * turns it; no shadow while that row's y is not positive. */
static void emit_shadows(bust_renderer *const r, bust_scene const *const s, mat4 const *const view)
{
	if (!s->shadow_on || s->debug_no_shadow) {
		return;
	}
	if (s->cam.eye.y <= 0.0f) {
		return;   /* render_driver skips them while the eye is at or below the floor (0x800315bc, blez on 0x80061474) */
	}
	for (int i = 0; i < s->actor_count && i < BUST_MAX_PLAYERS; i++) {
		s16 const *const d = s->light_on ? s->light[i].dir[0] : s->shadow_dir;
		if (d[1] <= 0 || s->actor_hidden[i] || s->debug_hidden[i]) {
			continue;
		}
		f32 const kx = (f32)d[0] / (f32)d[1], kz = (f32)d[2] / (f32)d[1];
		bust_gfx_set_group(r, BUST_GROUP_SHADOW1 + i);
		emit_body_shadow(r, s, &s->actors[i], player_placement(s, i), view, kx, kz);
		if (s->companion[i].mesh.node_count && !s->companion_hidden[i]) {
			emit_body_shadow(r, s, &s->companion[i], actor_placement(&s->companion[i], s->companion_pos[i], s->companion_yaw[i]), view, kx, kz);
		}
	}
	bust_gfx_dump_tag = -1;
	bust_gfx_dump_face[0] = bust_gfx_dump_face[1] = bust_gfx_dump_face[2] = -1;
}

/* One dancer body: its posed mesh under the placement P (hidden nodes and swapped-in parts as the clip leaves them), lit
 * with `light`, and its prop. */
static void emit_actor(bust_renderer *const r, bust_scene const *const s, bust_actor const *a, mat4 const P, bust_light const *const light, mat4 const *const viewp)
{
	mat4 const view = *viewp;
	if (!a->mesh.node_count) {
		return;
	}
	/* the nodes' matrices, then a smooth-skinned body's blended vertices' (model.h bust_mesh_blend_poses) */
	static mat4 *pose;
	static int pose_cap;
	int const np = bust_mesh_pose_count(&a->mesh);
	if (np > pose_cap) {
		mat4 *const nb = bust_realloc(pose, (size_t)np * sizeof *nb);
		if (!nb) {
			return;
		}
		pose = nb;
		pose_cap = np;
	}
	mat4 const rm = root_motion(a);
	for (int n = 0; n < a->mesh.node_count; n++) {
		mat4 const local = node_local(s, a, n, &rm);
		mat4 world;
		mat_mul_into(&world, &P, &local);
		mat_mul_into(&pose[n], viewp, &world);
	}
	bust_mesh_blend_poses(&a->mesh, pose);
	/* a glTF body's faces name its own images (bust_actor.gltf_tex) */
	bust_face_texmap const tm = { false, a->texture, a->gltf_tex_count, a->gltf_tex_count ? a->gltf_tex : NULL, a->texture2, a->texture3 };
	s16 llm[BUST_MAX_NODES][3][3];
	bool const lit = s->light_on && s->light_enabled && !s->broken;
	if (lit) {
		bust_actor_node_lights(a, light, llm);
	}
	bool hide[BUST_MAX_NODES];
	if (a->rig_on && a->posed && !s->broken) {
		memcpy(hide, a->rig_hide, sizeof hide);   /* what the live tree does not reach */
	} else {
		bust_char_hidden_nodes(&a->mesh, a->code, hide);   /* the second root's chain is not drawn (model.h) */
		for (int p = 0; p < a->mesh.node_count; p++) {
			/* except the alternate parts the clip has swapped in, which hide the default ones */
			int const alt = a->hand_alt[p], d = alt ? bust_hand_default(a->code, p) : -1;
			if (d >= 0 && alt < a->mesh.node_count) {
				hide[alt] = false; hide[d] = true;
			}
		}
	}
	g_hide_node = hide;
	g_morph_off = actor_morph(a);
	emit_mesh(r, &a->mesh, pose, &tm, &s->projection, s->persp_texture, lit ? light : NULL, lit ? (s16 const (*)[3][3])llm : NULL, 0);
	g_morph_off = NULL;
	g_hide_node = NULL;
	if (a->prop_on && a->prop.node_count) {   /* drawn with the body atlas, unlit */
		mat4 world[BUST_MAX_NODES];
		for (int n = 0; n < a->prop.node_count; n++) {
			world[n] = mat_identity();
		}
		f32 const sc[3] = { (f32)a->prop_scale[0] / 4096.0f, (f32)a->prop_scale[1] / 4096.0f, (f32)a->prop_scale[2] / 4096.0f };
		mat4 const parent = mat_mul(mat_translate((f32)a->prop_pos[0], (f32)a->prop_pos[1], (f32)a->prop_pos[2]),
			mat_rotate_ps1(a->prop_rot[0], a->prop_rot[1], a->prop_rot[2]));
		prop_pose(&a->prop, 0, parent, sc, world, 0);
		for (int n = 0; n < a->prop.node_count; n++) {
			world[n] = mat_mul(view, world[n]);
		}
		emit_mesh(r, &a->prop, world, &tm, &s->projection, s->persp_texture, NULL, NULL, 0);
	}
	if (a->prop2_on && a->prop.node_count) {
		mat4 world[BUST_MAX_NODES];
		for (int n = 0; n < a->prop.node_count; n++) {
			world[n] = mat_identity();
		}
		f32 const sc[3] = { (f32)a->prop2_scale[0] / 4096.0f, (f32)a->prop2_scale[1] / 4096.0f, (f32)a->prop2_scale[2] / 4096.0f };
		prop_pose(&a->prop, 0, mat_translate((f32)a->prop2_pos[0], (f32)a->prop2_pos[1], (f32)a->prop2_pos[2]), sc, world, 0);
		for (int n = 0; n < a->prop.node_count; n++) {
			world[n] = mat_mul(view, world[n]);
		}
		emit_mesh(r, &a->prop, world, &tm, &s->projection, s->persp_texture, NULL, NULL, 0);
	}
}

void bust_scene_render(bust_scene *const s, bust_renderer *const r)
{
	/* The engine's chain, outermost last:
	 *   world = view x camera x placement x local
	 * where local is the hierarchy accumulant (the root's placement with the
	 * parent's local composed down the chain).
	 *
	 * The battle camera stays out of this chain: the RAM's stage node
	 * matrices reproduce the view-and-local product exactly. The camera
	 * drives the stage's procedural floor and sky. */
	mat4 const view = s->cam.view;
	g_fog = s->fog_enabled;
	g_light_model = s->light_model;
	g_gpu_mesh = s->gpu_mesh;
	g_measure_meshes = s->measure_meshes;
	bust_gfx_set_scene(r, true);
	bust_gfx_set_scene_view(r, s->projection.h > 0 ? s->projection.h : BUST_PROJ_H, s->projection.x_shift);
	bust_gfx_set_group(r, BUST_GROUP_STAGE);

	/* The sky is the backdrop: it is drawn first, in screen space, and its
	 * depth is the farthest. */
	/* HEAT draws its panorama once a wall tile is lit (0x801e5834). */
	if (s->stage && s->pano_def && !s->pano_hold) {
		BUST_SECT("sky", emit_panorama(r, s));
	}

	/* Stage mesh: its nodes carry their own disc-pose world matrices. */
	if (s->stage && s->stage->mesh.node_count) {
		bust_face_texmap tm;
		bust_stage_face_texmap(s->stage, &tm);
		mat4 pose[BUST_MAX_NODES];
		/* the integer chain needs the disc's TRS (a native mesh, a custom stage's .glb, has no gworld: it would draw as a point) */
		bool const gte = s->gte_chain && !s->stage->mesh.native;
		if (gte) {
			bust_gte_matrix const gv = bust_gte_from_mat4(view);
			for (int n = 0; n < s->stage->mesh.node_count; n++) {
				bust_gte_matrix g;
				bust_gte_comp(&gv, &s->stage->mesh.gworld[n], &g);
				pose[n] = bust_gte_to_mat4(&g);
			}
		} else {
			for (int n = 0; n < s->stage->mesh.node_count; n++) {
				pose[n] = mat_mul(view, s->stage_world_on ? s->stage_world[n] : s->stage->mesh.nodes[n].world);
			}
		}

		bool hide[BUST_MAX_NODES];
		memset(hide, 0, sizeof hide);




		bool any_hide = false;
		static mat4 opw[BUST_MAX_NODES];   /* the worlds the poses below set (UNDER's parents) */
		static bool opw_on[BUST_MAX_NODES];
		memset(opw_on, 0, sizeof opw_on);
		for (int k = 0; k < s->pose_op_count; k++) {   /* the stage scripts' poses */
			bust_pose_op const *const op = &s->pose_ops[k];
			bust_mesh const *const m = &s->stage->mesh;
			int n = op->node;
			if (n < 0 || n >= m->node_count) {
				continue;
			}
			if (op->kind == BUST_POSE_HINGE && gte && op->parent < 0 && !op->rot[1] && !op->rot[2] &&
				m->nodes[n].parent >= 0 && m->nodes[n].parent < m->node_count && !opw_on[m->nodes[n].parent]) {
				/* the overlays' hinge in the original's integers (KAPO's panels, HAM's arms; .claude/docs/decomp/overlay_stages.md):
				 * the local rotation rebuilt as RotMatrix(rest euler) then RotMatrixX(angle), the chain (fcn.8002dd20)
				 * composing it and the node's subtree under it */
				static bust_gte_matrix hw[BUST_MAX_NODES];
				static bool hset[BUST_MAX_NODES];
				memset(hset, 0, sizeof hset);
				bust_mesh_gte_hinge_x(m, n, op->rot[0], hw, hset);
				bust_gte_matrix const gv = bust_gte_from_mat4(view);
				for (int q = 0; q < m->node_count; q++) {
					if (!hset[q]) {
						continue;
					}
					bust_gte_matrix g;
					bust_gte_comp(&gv, &hw[q], &g);
					pose[q] = bust_gte_to_mat4(&g);
					opw[q] = bust_gte_to_mat4(&hw[q]);
					opw_on[q] = true;
				}
			} else if (op->kind == BUST_POSE_HINGE) {
				int const par = op->parent >= 0 ? op->parent : m->nodes[n].parent;
				if (par < 0 || par >= m->node_count) {
					continue;
				}
				mat4 const local = bust_mesh_local(m, n);
				vec3 const t = v3(local.m[0][3], local.m[1][3], local.m[2][3]);
				mat4 const rot = mat_mul(mat_translate(t.x, t.y, t.z), mat_mul(mat_rotate_ps1(op->rot[0], op->rot[1], op->rot[2]), mat_translate(-t.x, -t.y, -t.z)));
				mat4 const w = mat_mul(m->nodes[par].world, mat_mul(rot, local));
				pose[n] = mat_mul(view, w);
				opw[n] = w;
				opw_on[n] = true;
				/* the node's children follow its new local matrix, as the overlays' hierarchy walk does (KAPO's panels
				 * 2, 5, ..., 35 carry their speakers on children 3, 6, ..., 36: those stayed in the air) */
				int stack[BUST_MAX_NODES], sp = 0;
				for (int c = m->nodes[n].child; c >= 0 && c < m->node_count && sp < BUST_MAX_NODES; c = m->nodes[c].sibling) {
					stack[sp++] = c;
				}
				while (sp) {
					int const q = stack[--sp], qp = m->nodes[q].parent;
					if (qp < 0 || qp >= m->node_count || !opw_on[qp]) {
						continue;
					}
					opw[q] = mat_mul(opw[qp], bust_mesh_local(m, q));
					opw_on[q] = true;
					pose[q] = mat_mul(view, opw[q]);
					for (int c = m->nodes[q].child; c >= 0 && c < m->node_count && sp < BUST_MAX_NODES; c = m->nodes[c].sibling) {
						stack[sp++] = c;
					}
				}
			} else if (op->kind == BUST_POSE_UNDER) {
				int const par = op->parent >= 0 ? op->parent : m->nodes[n].parent;
				if (par < 0 || par >= m->node_count) {
					continue;
				}
				if (!opw_on[par]) {
					opw[par] = m->nodes[par].world;
				}
				mat4 lc = bust_mesh_local(m, n);
				if (op->scale_div == 1) {
					mat4 L = lc, R = mat_rotate_ps1(op->rot[0], op->rot[1], op->rot[2]);
					L.m[0][3] = L.m[1][3] = L.m[2][3] = 0;
					mat4 nl = mat_mul(R, L);
					nl.m[0][3] = lc.m[0][3]; nl.m[1][3] = lc.m[1][3]; nl.m[2][3] = lc.m[2][3];
					lc = nl;
				}
				opw[n] = mat_mul(opw[par], lc);
				opw_on[n] = true;
				pose[n] = mat_mul(view, opw[n]);
			} else if (op->kind == BUST_POSE_SUBTREE) {
				if (op->scale_div < 0 || op->scale_div >= s->pose_mat_count) {
					continue;
				}
				mat4 const sm = s->pose_mats[op->scale_div];
				int stack[BUST_MAX_NODES], sp = 0;
				stack[sp++] = n;
				while (sp) {
					int const q = stack[--sp];
					pose[q] = mat_mul(view, mat_mul(sm, m->nodes[q].world));
					for (int c = m->nodes[q].child; c >= 0 && c < m->node_count && sp < BUST_MAX_NODES; c = m->nodes[c].sibling) {
						stack[sp++] = c;
					}
				}
			} else if (op->kind == BUST_POSE_SPIN) {
				mat4 w = m->nodes[n].world, L = w;
				L.m[0][3] = L.m[1][3] = L.m[2][3] = 0;
				mat4 o = mat_mul(mat_rotate_ps1(op->rot[0], op->rot[1], op->rot[2]), L);
				o.m[0][3] = w.m[0][3]; o.m[1][3] = w.m[1][3]; o.m[2][3] = w.m[2][3];
				pose[n] = mat_mul(view, o);
			} else if (op->kind == BUST_POSE_WORLD) {
				if (op->scale_div >= 0 && op->scale_div < s->pose_mat_count) {
					pose[n] = mat_mul(view, s->pose_mats[op->scale_div]);
				}
			} else if (op->kind == BUST_POSE_HIDE) {
				hide[n] = true;
				any_hide = true;
			} else if (op->kind == BUST_POSE_SET) {
				mat4 L = m->nodes[n].world;
				L.m[0][3] = L.m[1][3] = L.m[2][3] = 0;
				mat4 S = mat_identity();
				for (int a = 0; a < 3; a++) {
					S.m[a][a] = (f32)op->scale[a] / (f32)(op->scale_div ? op->scale_div : 4096);
				}
				mat4 o = mat_mul(mat_rotate_ps1(op->rot[0], op->rot[1], op->rot[2]), mat_mul(S, L));
				o.m[0][3] = (f32)op->t[0]; o.m[1][3] = (f32)op->t[1]; o.m[2][3] = (f32)op->t[2];
				pose[n] = mat_mul(view, o);
				opw[n] = o;
				opw_on[n] = true;
			} else if (op->kind == BUST_POSE_TURN_Y) {
				/* the rotation and the rotated rest translation, on top of the node's own linear part */
				mat4 w = m->nodes[n].world, gm = bust_scene_turn_y((u16)op->rot[1], v3(w.m[0][3], w.m[1][3], w.m[2][3])), R = gm, L = w;
				R.m[0][3] = R.m[1][3] = R.m[2][3] = 0;
				L.m[0][3] = L.m[1][3] = L.m[2][3] = 0;
				mat4 o = mat_mul(R, L);
				o.m[0][3] = gm.m[0][3]; o.m[1][3] = gm.m[1][3]; o.m[2][3] = gm.m[2][3];
				pose[n] = mat_mul(view, o);
			}
		}
		mat4 const iv = mat_invert(view);   /* a node's world from its pose */
		if (s->smooth_props && !s->stage->mesh.native) {
			/* each posed node's world at its last two changes (a change is a pose that differs by more than the view's round-off,
			 * bust_scene_world_same: an exact compare took a moving camera for a change on every update, and a node posed every second tick
			 * beside one posed on the ticks between moved a whole step in one tick and stood the next): a node that changed at the tick drawn, two ticks after its
			 * change before, is drawn half-way between them (bust_scene_stage_node_between: a turn along its arc, a spawn not blended). Each node keeps its
			 * own ticks: a script posing other nodes on the odd ticks (HAM's stack) leaves a node posed every second tick
			 * still on its own two-tick gap. */
			static mat4 prev_w[BUST_MAX_NODES], cur_w[BUST_MAX_NODES];
			static bool prev_on[BUST_MAX_NODES], cur_on[BUST_MAX_NODES];
			static u32 node_tick[BUST_MAX_NODES], node_gap[BUST_MAX_NODES];
			static u32 cur_tick = 0xffffffffu;
			static void const *cur_stage;
			int const nn = s->stage->mesh.node_count < BUST_MAX_NODES ? s->stage->mesh.node_count : BUST_MAX_NODES;
			if (cur_stage != s->stage || (cur_tick != 0xffffffffu && s->pose_update_tick < cur_tick)) {   /* another stage, or a round from its start */
				memset(prev_on, 0, sizeof prev_on); memset(cur_on, 0, sizeof cur_on); memset(node_gap, 0, sizeof node_gap);
				cur_tick = 0xffffffffu; cur_stage = s->stage;
			}
			if (s->pose_update_tick != cur_tick) {   /* a new pose: a node that changed keeps its last world as the one before */
				bool const first = cur_tick == 0xffffffffu;
				for (int n = 0; n < nn; n++) {
					mat4 const w = mat_mul(iv, pose[n]);
					mat4 const *const rw = s->stage_world_on ? &s->stage_world[n] : &s->stage->mesh.nodes[n].world;
					bool const on = !bust_scene_world_same(&w, rw) && !hide[n];
					if (first || on != cur_on[n] || !bust_scene_world_same(&w, &cur_w[n])) {
						node_gap[n] = first ? 0 : s->pose_update_tick - node_tick[n];
						prev_w[n] = cur_w[n]; prev_on[n] = cur_on[n];
						cur_w[n] = w; cur_on[n] = on;
						node_tick[n] = s->pose_update_tick;
					}
				}
				cur_tick = s->pose_update_tick;
			}
			/* drawn on ticks: half-way on the change's tick, whole on the next; drawn between ticks (draw_sub): from the
			 * world before to this one over the gap between them (one tick or two) after it */
			f32 const dsub = s->draw_sub > 0.0f && s->draw_sub < 1.0f ? s->draw_sub : 0.0f;
			for (int n = 0; n < nn; n++) {
				if (!cur_on[n] || !prev_on[n]) {
					continue;
				}
				u32 const gap = node_gap[n], since = s->pose_tick - node_tick[n];
				if (dsub > 0.0f ? !((gap == 1 || gap == 2) && since < gap) : !(gap == 2 && since == 0)) {
					continue;
				}
				f32 const w = dsub > 0.0f ? ((f32)since + dsub) / (f32)gap : 0.5f;
				mat4 h;
				if (!bust_scene_stage_node_between(&prev_w[n], &cur_w[n], w, &h)) {
					continue;
				}
				pose[n] = mat_mul(view, h);
			}
		}
		if (any_hide) {
			g_hide_node = hide;
		}
		/* Stage faces are lit by light 0 (NCDS per corner); a node's light matrix is L x its world rotation (view removed,
		 * columns normalised). */
		s16 sllm[BUST_MAX_NODES][3][3];
		bust_light const *const slight = s->stage_light_on && s->light_enabled ? &s->stage_light : NULL;
		if (slight) {
			for (int n = 0; n < s->stage->mesh.node_count && n < BUST_MAX_NODES; n++) {
				mat4 const w = mat_mul(iv, pose[n]);
				f32 R[3][3];
				for (int j = 0; j < 3; j++) {
					f32 const len = sqrtf(w.m[0][j] * w.m[0][j] + w.m[1][j] * w.m[1][j] + w.m[2][j] * w.m[2][j]);
					for (int i = 0; i < 3; i++) {
						R[i][j] = len > 0 ? w.m[i][j] / len : (f32)(i == j);
					}
				}
				bust_light_node_matrix(slight, R, sllm[n]);
			}
		}
		/* the layers are the REFINED depth's (the sort alone is the original's order) */
		bust_depth_mode const dm = bust_gfx_depth_mode(r);
		g_layer_count = dm == BUST_DEPTH_DANCERS || dm == BUST_DEPTH_SCENE ? s->layers.count : 0;
		g_layer_of = s->layers.of;
		g_layer_node = s->layers.under;
		g_stage_depth = dm == BUST_DEPTH_SCENE && s->projection.to_view && s->projection.project_view;
		if (!s->debug_no_stage) {   /* the debug console's `stage off` */
			BUST_SECT("stage mesh", emit_mesh(r, &s->stage->mesh, pose, &tm, &s->projection, s->persp_texture, slight,
				slight ? (s16 const (*)[3][3])sllm : NULL, s->stage_depth_shift));
		}
		g_layer_count = 0;
		g_stage_depth = false;
		g_hide_node = NULL;
	}
	/* The floor is a world-space plane, so it takes the view matrix alone. Most overlays skip it whole while the camera's eye
	 * is below it (the floor's eye_above: FRIE 0x801e1994 bltz on the eye's y, 0x80061474; the real game links no tile then). */
	if (s->stage && !s->debug_no_stage && !(s->stage->floor_tiles && s->stage->floor_tiles->eye_above && s->cam.eye.y < 0.0f)) {
		bust_gfx_set_group(r, BUST_GROUP_FLOOR);
		depth_override = s->stage->floor_sort >= 0 ? -1 : 0xfff0;   /* the floor behind the shadows and everything else (STRI: sorted) */
		/* The floor: the scene's projection; NCDS colour from light 0 (stage ctx + 0x40 / + 0x60), the base colour without it. */
		BUST_SECT("floor", emit_floor(r, s->stage, &view, &s->projection, s->persp_texture,
			s->stage_light_on && s->light_enabled ? &s->stage_light : NULL, s->depth_window_off));
		depth_override = -1;
	}
	bust_gfx_set_group(r, BUST_GROUP_STAGE);
	if (s->stage && s->stage_draw && !s->debug_no_stage) {
		BUST_SECT("stage scripts", s->stage_draw(s->stage_draw_user, r, &view));   /* the stage scripts */
	}
	if (!s->dancers_hidden) {
		BUST_SECT("shadows", emit_shadows(r, s, &view));
	}
	/* Actors, then their companions. */
	for (int i = 0; i < (s->dancers_hidden ? 0 : s->actor_count) && i < BUST_MAX_PLAYERS; i++) {
		if (!s->actor_hidden[i] && !s->debug_hidden[i]) {
			bust_gfx_set_group(r, BUST_GROUP_DANCER1 + i);
			bust_light lit = s->light[i];
			if (s->actor_dark[i]) {
				int const k = s->actor_dark[i] >= 0x80 ? 0 : 0x80 - s->actor_dark[i];
				for (int c = 0; c < 9; c++) {
					lit.lcm[c / 3][c % 3] = (s16)(lit.lcm[c / 3][c % 3] * k / 0x80);
				}
				for (int c = 0; c < 3; c++) {
					lit.bk[c] = (u8)(lit.bk[c] * k / 0x80);
				}
			}
			BUST_SECT("dancers", emit_actor(r, s, &s->actors[i], player_placement(s, i), &lit, &view));
		}
	}
	for (int i = 0; i < (s->dancers_hidden ? 0 : s->actor_count) && i < BUST_MAX_PLAYERS; i++) {
		if (s->companion[i].mesh.node_count && !s->companion_hidden[i] && !s->actor_hidden[i] && !s->debug_hidden[i]) {
			bust_gfx_set_group(r, BUST_GROUP_COMPANION1 + i);
			emit_actor(r, s, &s->companion[i], actor_placement(&s->companion[i], s->companion_pos[i], s->companion_yaw[i]), &s->light[i], &view);
		}
	}
	bust_gfx_set_group(r, BUST_GROUP_NONE);
	bust_gfx_set_scene(r, false);
}

void bust_scene_note_lights(bust_scene *const sc, u32 const tick)
{
	memcpy(sc->light_prev, sc->light_cur, sizeof sc->light_prev);
	sc->stage_light_prev = sc->stage_light_cur;
	memcpy(sc->light_cur, sc->light, sizeof sc->light_cur);
	sc->stage_light_cur = sc->stage_light;
	sc->light_pairs = tick - sc->light_tick == 2u ? (sc->light_pairs < 2 ? sc->light_pairs + 1 : 2) : 1;   /* frames in a row */
	sc->light_tick = tick;
}

static void light_lerp(bust_light *const out, bust_light const *const a, bust_light const *const b, f32 const w)
{
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			out->dir[i][j] = (s16)lroundf((f32)a->dir[i][j] + (f32)(b->dir[i][j] - a->dir[i][j]) * w);
			out->lcm[i][j] = (s16)lroundf((f32)a->lcm[i][j] + (f32)(b->lcm[i][j] - a->lcm[i][j]) * w);
		}
	}
	for (int i = 0; i < 3; i++) {
		out->bk[i] = (u8)lroundf((f32)a->bk[i] + (f32)(b->bk[i] - a->bk[i]) * w);
	}
}

void bust_scene_blend_lights(bust_scene *const sc, f32 const w)
{
	if (sc->light_pairs < 2 || !(w >= 0.0f && w < 1.0f)) {
		return;
	}
	/* this frame's lights must still be the ones drawn (nothing changed them since the frame) */
	if (memcmp(sc->light, sc->light_cur, sizeof sc->light) || memcmp(&sc->stage_light, &sc->stage_light_cur, sizeof sc->stage_light)) {
		return;
	}
	for (int i = 0; i < BUST_MAX_PLAYERS; i++) {
		light_lerp(&sc->light[i], &sc->light_prev[i], &sc->light_cur[i], w);
	}
	light_lerp(&sc->stage_light, &sc->stage_light_prev, &sc->stage_light_cur, w);
	sc->lights_blended = true;
}

void bust_scene_unblend_lights(bust_scene *const sc)
{
	if (!sc->lights_blended) {
		return;
	}
	memcpy(sc->light, sc->light_cur, sizeof sc->light);
	sc->stage_light = sc->stage_light_cur;
	sc->lights_blended = false;
}
