/* battle_setup.c — loads a battle's stage, dancers and camera. */
#include "../util/sect.h"
#include "battle_setup.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../game/animmap.h"
#include "../game/camcuts.h"
#include "../game/chart.h"
#include "../game/exe.h"
#include "../game/roster.h"
#include "../game/stage_fx.h"
#include "../model/floor_tiles.h"
#include "../script/content.h"
#include "../script/effect.h"
#include "../script/host.h"
#include "../script/rules.h"
#include "../script/stage_script.h"
#include "custom_stage.h"
#include "gltf_dancer.h"
#include "stage_behaviours.h"
#include "ui_sounds.h"
#include "upload.h"

enum { BUST_CAM_LEAD_TICKS = 12 };   /* the camera's start ahead of the music clock (bust_setup camdir start) */

void bust_setup_init(bust_battle_setup *const s, bust_assets *const assets, bust_renderer *r,
	bust_scene *const scene)
{
	memset(s, 0, sizeof(*s));
	s->assets = assets;
	s->r = r;
	s->scene = scene;
	s->stage_id = -1;
	s->round_mark = -1;
}

/* Releases a stage's textures and data. */
/* The stage's world divisor (data/stages world_div) and its shift; a divisor above 1 is the small world. */
/* The game's one rand() stream (the battle's ctx.rng): the rules, the effects, the clip cues, the attacks, the blinks and
 * the stage scripts draw from it in the frame's order (the rules, then the dancers, then the stage; .claude/docs/mechanics/
 * Random.md). cue_rng stands in before a round is loaded. */
static bust_rng *game_rng(bust_battle_setup *const s) { return s->battle ? &s->battle->ctx.rng : &s->cue_rng; }

static int world_div(bust_battle_state const *const b) { return b ? bust_stage_world_div(b->stage) : 1; }
static int world_shift(bust_battle_state const *const b)
{
	int d = world_div(b), n = 0;
	while ((1 << n) < d) {
		n++;
	}
	return n;
}
static bool small_world(bust_battle_state const *const b) { return world_div(b) > 1; }

static void blink_apply(bust_battle_setup *s, int side, int cmd);

/* A dancer's record but its meshes and clips (mesh and anim, which follow each other, and prop): what posing changes
 * and a round's start clears. The three are most of the record (195 KB of 224), so neither is done through a copy of
 * the whole. */
_Static_assert(offsetof(bust_actor, anim) >= offsetof(bust_actor, mesh) + sizeof(bust_mesh)
	&& offsetof(bust_actor, anim) - offsetof(bust_actor, mesh) - sizeof(bust_mesh) < 8, "bust_actor: anim right after mesh");
enum {
	ACTOR_M0 = offsetof(bust_actor, mesh), ACTOR_M1 = offsetof(bust_actor, anim) + sizeof(bust_anim),
	ACTOR_P0 = offsetof(bust_actor, prop), ACTOR_P1 = ACTOR_P0 + sizeof(bust_mesh),
	ACTOR_POSE_BYTES = sizeof(bust_actor) - (ACTOR_M1 - ACTOR_M0) - (ACTOR_P1 - ACTOR_P0)
};
_Static_assert(sizeof(((bust_actor *)0)->prop) == sizeof(bust_mesh) && ACTOR_M1 <= ACTOR_P0, "bust_actor: prop a mesh, after anim");

/* The record cleared as a load leaves it: all of it but the loaded mesh and clips, the prop too when `prop`, and what
 * names the dancer and its textures. */
static void actor_clear(bust_actor *const a, bool const prop)
{
	char code[sizeof a->code];
	u32 gltf_tex[BUST_ACTOR_GLTF_TEX];
	memcpy(code, a->code, sizeof code);
	memcpy(gltf_tex, a->gltf_tex, sizeof gltf_tex);
	int const scale = a->scale, node_map_count = a->node_map_count, gltf_tex_count = a->gltf_tex_count;
	bool const no_shadow = a->no_shadow;
	s8 const *const node_map = a->node_map;
	u32 const texture = a->texture, texture2 = a->texture2, texture3 = a->texture3;
	memset(a, 0, ACTOR_M0);
	memset((char *)a + ACTOR_M1, 0, (prop ? ACTOR_P0 : ACTOR_P1) - ACTOR_M1);
	memset((char *)a + ACTOR_P1, 0, sizeof *a - ACTOR_P1);
	memcpy(a->code, code, sizeof code);
	a->scale = scale;
	a->no_shadow = no_shadow;
	a->node_map = node_map;
	a->node_map_count = node_map_count;
	a->texture = texture;
	if (prop) {   /* a dancer's own: its other atlases and a glTF body's images */
		a->texture2 = texture2;
		a->texture3 = texture3;
		memcpy(a->gltf_tex, gltf_tex, sizeof gltf_tex);
		a->gltf_tex_count = gltf_tex_count;
	}
}

/* What a round changes of a loaded dancer and its companion, as the load leaves it: the live pose and the clip's state
 * cleared (the loaded mesh, clips, prop and textures kept), the shadow list, the ground drop, the rig, the companion's home
 * and placement, the open eyes and the start's palette copies over the atlas as uploaded. */
static void actor_round_state(bust_battle_setup *const s, int side)
{
	bust_actor *const a = &s->scene->actors[side];
	{
		actor_clear(a, true);
		a->clip = -1;
	}
	bust_actor_reset_shadows(a);
	{
		bust_char_def const *gd = bust_content_character(a->code);
		a->ground_drop = bust_actor_ground_drop(a, gd ? (f32)gd->stand.y : 0.0f);
	}
	bust_actor_rig_reset(a);
	bust_char_def const *cc = bust_content_character(a->code);
	bust_actor *const c = &s->scene->companion[side];
	if (cc && c->mesh.node_count) {
		actor_clear(c, false);
		c->clip = -1;
		bust_actor_reset_shadows(c);
		s32 const hx = cc->companion.mode == BUST_COMPANION_FOLLOW ? cc->companion.home[0] : 0;
		s->comp_home[side][0] = side ? hx : -hx;
		s->comp_home[side][1] = cc->companion.home[1];
		s->comp_home[side][2] = 0;
		if (s->battle && s->battle->markers_on && s->battle->dancer[side & 1].giant) {
			/* the giant's: as far from it as from its dancer's own home */
			s32 const gx = hx ? hx - cc->stand.x : 0;
			s->comp_home[side][0] = side ? gx : -gx;
			c->scale = bust_char_scale(c->code);
		} else if (s->battle && s->battle->markers_on) {   /* side + 2 on a marker stage: the marker -/+ 0x50, scale / the world divisor */
			for (int k = 0; k < 3; k++) {
				s->comp_home[side][k] = s->battle->markers[side & 1][k];
			}
			s->comp_home[side][0] += side ? 0x50 : -0x50;
			c->scale = bust_char_scale(c->code) / world_div(s->battle);
		}
		for (int k = 0; k < 3; k++) {
			s->comp_xform[side][k] = s->comp_pos[side][k] = s->comp_home[side][k];
		}
		s->comp_root_start[side] = 0;
		s->comp_root_kf[side] = 0;
		s->comp_tick[side] = 0;
		s->comp_slide_count[side] = 0;
		s->comp_placed[side] = false;
		s->comp_links[side] = 0;
		s->comp_sliding[side] = false;
		s->comp_pinned[side] = false;
		s->scene->companion_hidden[side] = cc->companion.carried;
	}
	memset(s->blink_state[side], 0, sizeof s->blink_state[side]);
	memset(s->blink_timer[side], 0, sizeof s->blink_timer[side]);
	memset(s->blink_cell[side], 0, sizeof s->blink_cell[side]);
	if (!s->costume[side] || (cc && cc->blink_b)) {
		blink_apply(s, side, 0x65);
		blink_apply(s, side, 0x68);
		blink_apply(s, side, 0x6b);
	}
	/* the palette rows the dancer's per-frame copies at the start (HIRO: row 10 over row 2) */
	bust_texture const *const at = bust_gfx_texture_palette(s->r, a->texture);   /* its palette alone */
	for (int k = 0; cc && at && at->clut && k < cc->palette_copy_count; k++) {
		u8 const *const pcp = cc->palette_copies[k];
		if (pcp[0] != 0 || pcp[1] >= at->clut_count || pcp[2] >= at->clut_count) {
			continue;
		}
		u16 row[16];
		memcpy(row, at->clut + (size_t)pcp[1] * 256, sizeof row);
		bust_gfx_texture_set_clut_row(s->r, a->texture, pcp[2], row, 16);
	}
}

/* The world's divisor for side p's dancer and its shift: 1 and 0 for the giant. */
static int dancer_shift(bust_battle_state const *const b, int const p)
{
	int n = 0;
	for (int d = bust_battle_dancer_div(b, p); d > 1; d >>= 1) {
		n++;
	}
	return n;
}

static void unload_stage(bust_battle_setup *const s)
{
	if (!s->stage_loaded) {
		return;
	}
	bust_stage_anim_free(&s->anim);
	for (int k = 0; k < s->stage_anim_count; k++) {
		bust_anim_free(&s->stage_anims[k]);
	}
	s->stage_anim_count = 0;
	for (int k = 0; k < 8; k++) {
		if (s->pano_owned[k]) {
			bust_gfx_free_texture(s->r, s->pano_owned[k]); s->pano_owned[k] = 0;
		}
	}
	for (size_t k = 0; k < sizeof s->composed / sizeof s->composed[0]; k++) {
		if (s->composed[k].tex) {
			bust_gfx_free_texture(s->r, s->composed[k].tex); s->composed[k].tex = 0;
		}
	}
	s->scene->pano_def = NULL;
	s->scene->stage_world_on = false;   /* an animated set's worlds go with it */
	s->scene->stage_depth_shift = 0;
	s->scene->layers.count = 0;
	for (int i = 0; i < s->stage.tim_count; i++) {
		if (s->stage.tim_texture[i]) {
			bust_gfx_free_texture(s->r, s->stage.tim_texture[i]);
		}
	}
	bust_archive_unkeep(s->stage.archive);
	bust_stage_free(&s->stage);
	s->stage_loaded = false;
	s->scene->stage = NULL;
}

/* Hand command `cmd` (0x65..0x6a) of the dancer's blink: its eye-cell copies from own TIM 0 / 1 to own TIM 0 (the body
 * atlas) or 1 (the effects sheet, when that is the attack texture). */
enum { BLINK_BLOCK = 4096 };   /* the most texels of a block copied inside the dancer's own sheet */

static void blink_apply(bust_battle_setup *const s, int side, int const cmd)
{
	bust_char_def const *const cd = bust_content_character(s->scene->actors[side].code);
	if (!cd) {
		return;
	}
	for (int k = 0; k < cd->blink_count; k++) {
		bust_blink_copy const *const b = &cd->blinks[k];
		if (b->cmd != cmd) {
			continue;
		}
		u8 const *src = NULL;
		int stride = 0;
		u8 own[BLINK_BLOCK];   /* a block of the dancer's own sheet, read as the renderer holds it */
		u8 *large = NULL;      /* a mod's block past it */
		if (b->src_tim >= 1 && b->src_tim <= 2 && s->blink_sheet[side][b->src_tim].index) {
			src = s->blink_sheet[side][b->src_tim].index + (size_t)b->sy * s->blink_sheet[side][b->src_tim].w + b->sx;
			stride = (int)s->blink_sheet[side][b->src_tim].w;
		} else if (b->src_tim == 0 && b->w > 0 && b->h > 0) {
			if ((size_t)b->w * (size_t)b->h > BLINK_BLOCK) {
				large = bust_alloc((size_t)b->w * (size_t)b->h);
			}
			u8 *const block = large ? large : own;
			if (((size_t)b->w * (size_t)b->h <= BLINK_BLOCK || large)
				&& bust_gfx_texture_read_block(s->r, s->scene->actors[side].texture, b->sx, b->sy, b->w, b->h, block)) {
				src = block; stride = b->w;
			}
		}
		if (!src) {
			bust_free(large);
			continue;
		}
		/* own TIM 1: the second texture the faces with flag bit 0 draw (PINK's eye), and the attack sheet when it is that TIM */
		u32 dst = b->dst_tim == 0 ? s->scene->actors[side].texture : s->scene->actors[side].texture2;
		if (dst) {
			bust_gfx_texture_write_block(s->r, dst, b->dx, b->dy, src, stride, b->w, b->h);
		}
		if (b->dst_tim != 0 && s->blink_sheet_attack[side] && s->attack_tex[side]) {
			bust_gfx_texture_write_block(s->r, s->attack_tex[side], b->dx, b->dy, src, stride, b->w, b->h);
		}
		bust_free(large);
	}
}

/* One tick of the overlays' blink (HAM 0x801dadec, KITY 0x801dc438, ..., called once a tick with start = (u8)rand() == 0):
 * started, the cells run half (to 5), shut (6..11), half (12..17), open (18: over); the timer gains the frame's dt each
 * tick. A copy group's commands run only on a change of its cell. */
static void blink_tick(bust_battle_setup *const s, int side, int const blinker, bool const start)
{
	bust_char_def const *const cd = bust_content_character(s->scene->actors[side].code);
	if (s->costume[side] && !(cd && cd->blink_b)) {
		return;
	}
	if (start && s->blink_state[side][blinker] == 0) {
		s->blink_state[side][blinker] = 1; s->blink_timer[side][blinker] = 0;
	}
	if (s->blink_state[side][blinker] != 1) {
		return;
	}
	int t = s->blink_timer[side][blinker], cell = 1;
	if (t > 5) {
		cell = t < 0xc ? 2 : t > 0x11 ? 0 : 1;
	}
	for (int g = blinker ? 2 : 0; g < (blinker ? 3 : 2); g++) {
		if (s->blink_cell[side][g] != cell) {
			s->blink_cell[side][g] = cell; blink_apply(s, side, 0x65 + 3 * g + cell);
		}
	}
	if (cell == 0) {
		s->blink_state[side][blinker] = 0;
	}
	s->blink_timer[side][blinker] += 2;
}

/* Releases a companion's mesh and animation (its atlas is its dancer's). */
static void unload_companion(bust_actor *const c)
{
	bust_mesh_free(&c->mesh);
	bust_anim_free(&c->anim);
	memset(c, 0, sizeof(*c));
	c->clip = -1;
}

/* Releases an actor's mesh, animation and texture, leaving it empty. */
static void unload_actor(bust_battle_setup *const s, bust_actor *a)
{
	for (int i = 0; i < BUST_MAX_PLAYERS; i++) {
		if (a == &s->scene->actors[i] && s->actor_ar[i]) {
			bust_archive_unkeep(s->actor_ar[i]); s->actor_ar[i] = NULL;
		}
	}
	if (a->texture) {
		bust_gfx_free_texture(s->r, a->texture);
	}
	if (a->texture2) {
		bust_gfx_free_texture(s->r, a->texture2);
	}
	if (a->texture3) {
		bust_gfx_free_texture(s->r, a->texture3);
	}
	bust_setup_free_gltf_body(s, a);
	bust_mesh_free(&a->mesh);
	bust_mesh_free(&a->prop);
	bust_anim_free(&a->anim);
	memset(a, 0, sizeof(*a));
	a->clip = -1;
}

/* A TIM entry's image rectangle in VRAM (halfword x, y, w, h); false when it is not a TIM. */
static bool tim_rect(bust_archive *ar, u32 const res, int r[4])
{
	u32 flags;
	u16 v[4];
	if (!bust_archive_tim_place(ar, res, &flags, v)) {
		return false;   /* a disc's TIM header, or a pack's index */
	}
	for (int k = 0; k < 4; k++) {
		r[k] = v[k];
	}
	return true;
}

/* TIM `image`'s pixels with TIM `clut`'s palette, uploaded (0 when either is missing). */
/* The CLUT rows of a CLUT-only stage TIM (read raw by the archive layer) in place of `t`'s palette: false when it has none. */
static bool raw_clut_rows(bust_stage *st, int tim, bust_texture *const t)
{
	size_t n = 0;
	u8 const *d = bust_archive_raw(st->archive, st->tims[tim].res_index, &n);
	if (!d || n < 20 || rd32(d) != 0x10 || !(rd32(d + 4) & 8)) {
		return false;
	}
	u32 const w = rd16(d + 16), h = rd16(d + 18);
	if (w < 16 || h == 0 || 20 + (size_t)w * h * 2 > n) {
		return false;
	}
	u16 *const rows = bust_calloc((size_t)h * 256, sizeof(u16));
	if (!rows) {
		return false;
	}
	for (u32 r = 0; r < h; r++) {
		for (u32 i = 0; i < w && i < 256; i++) {
			rows[(size_t)r * 256 + i] = rd16(d + 20 + ((size_t)r * w + i) * 2);
		}
	}
	bust_free(t->clut);
	t->clut = rows;
	t->clut_count = h;
	return true;
}

static u32 compose_texture(bust_battle_setup *const s, int const image, int const clut)
{
	bust_stage *const st = &s->stage;
	if (image < 0 || clut < 0 || image >= st->tim_count || clut >= st->tim_count) {
		return 0;
	}
	bust_texture ti, tc;
	if (!bust_archive_texture(st->archive, st->tims[image].res_index, &ti)) {
		return 0;
	}
	u32 tex = 0;
	if (bust_archive_texture(st->archive, st->tims[clut].res_index, &tc) && tc.clut_count) {
		bust_free(ti.clut);
		ti.clut = tc.clut;
		ti.clut_count = tc.clut_count;
		tc.clut = NULL;
		bust_texture_free(&tc);
		ti.scene = BUST_SCENE_STAGE;
		tex = bust_gfx_upload_texture(s->r, &ti);
	} else if (raw_clut_rows(st, clut, &ti)) {   /* a CLUT-only TIM: its rows from the TIM itself */
		ti.scene = BUST_SCENE_STAGE;
		tex = bust_gfx_upload_texture(s->r, &ti);
	} else {
		bust_texture_free(&ti);
		return 0;
	}
	bust_texture_free(&ti);
	return tex;
}

u32 bust_setup_composed_texture(bust_battle_setup *const s, int const image_tim, int const clut_tim)
{
	int n = (int)(sizeof s->composed / sizeof s->composed[0]), fr = -1;
	for (int k = 0; k < n; k++) {
		if (s->composed[k].tex && s->composed[k].image == image_tim && s->composed[k].clut == clut_tim) {
			return s->composed[k].tex;
		}
		if (!s->composed[k].tex && fr < 0) {
			fr = k;
		}
	}
	if (fr < 0) {
		return 0;
	}
	u32 const t = compose_texture(s, image_tim, clut_tim);
	if (t) {
		s->composed[fr].image = image_tim; s->composed[fr].clut = clut_tim; s->composed[fr].tex = t;
	}
	return t;
}

static void load_panorama(bust_battle_setup *const s, char const *const code)
{
	bust_scene *const sc = s->scene;
	sc->pano_def = NULL;
	memset(sc->pano_tex, 0, sizeof sc->pano_tex);
	bust_stage *const st = &s->stage;
	bust_pano_def *const pd = &s->pano_def;
	if (!bust_pano_def_for(code, pd) || pd->ntex <= 0 || getenv("BUST_NO_PANORAMA")) {
		return;
	}
	/* The panorama's textures (model/panorama.h): each slot is the TIM's pixels with its palette; a CLUT-only TIM takes the
	 * pixels of the TIM whose VRAM rectangle holds its image origin. */
	for (int k = 0; k < pd->ntex; k++) {
		int ct = pd->tex[k].clut_tim;
		if (ct < 0) {   /* -1 - n: the custom stage's image n (after the disc's TIMs, as the floor's), drawn as it is */
			int const t = st->custom_tim0 + (-1 - ct);
			if (t >= st->custom_tim0 && t < st->tim_count) {
				sc->pano_tex[k] = st->tim_texture[t];
			}
			continue;
		}
		if (ct >= st->custom_tim0) {
			continue;
		}
		int rc[4];
		if (!tim_rect(st->archive, st->tims[ct].res_index, rc)) {
			continue;
		}
		int img = ct;
		if (rc[2] == 0 || rc[3] == 0) {
			for (int j = 0; j < st->tim_count; j++) {
				int rj[4];
				if (j != ct && tim_rect(st->archive, st->tims[j].res_index, rj) && rj[2] && rc[0] >= rj[0] && rc[0] < rj[0] + rj[2] &&
					rc[1] >= rj[1] && rc[1] < rj[1] + rj[3]) {
					img = j; break;
				}
			}
		}
		if (img == ct) {
			sc->pano_tex[k] = st->tim_texture[ct]; continue;
		}
		s->pano_owned[k] = sc->pano_tex[k] = compose_texture(s, img, ct);
	}
	sc->pano_def = pd;
	sc->pano_hold = pd->wait_lit;
	sc->pano_form_set = false;
	sc->clear_held = false;
}

/* The stage: the DFS, its textures, the floor and sky parameters, the sound
 * bank. `code` is the stage's code (the stage table at 0x80059a50 names the
 * file by the stage id). */
static bool load_stage(bust_battle_setup *s, char const *const code)
{
	/* the stage script's file (0x80059a50 by stage id); the assets' naming rule without content */
	char const *path = bust_assets_stage_path(s->assets, code);
	bust_content const *const c = bust_content_get();
	bool own = false;   /* a stage of its own: no disc file (.claude/docs/engine/STAGES.md) */
	for (int i = 0; c->loaded && i < c->stage_count; i++) {
		if (!strcmp(bust_content_stage_def(c, i)->code, code)) {
			if (bust_content_stage_def(c, i)->file[0]) {
				path = bust_content_stage_def(c, i)->file;
			}
			own = bust_content_stage_def(c, i)->own;
		}
	}
	bust_archive *ar = NULL;
	bust_stage *const st = &s->stage;
	if (own) {
		if (!bust_setup_load_own_stage(s, code)) {
			bust_stage_free(st); return false;
		}
		s->stage_loaded = true;
	} else {
		ar = bust_assets_archive(s->assets, path);
		if (!ar) {
			bust_log("setup: no stage %s\n", path); snprintf(s->load_error, sizeof s->load_error, "NO STAGE FILE %.60s", path); return false;
		}
		if (!bust_stage_load(&s->stage, ar)) {
			bust_log("setup: stage load failed\n"); snprintf(s->load_error, sizeof s->load_error, "STAGE FILE %.60s DOES NOT LOAD", path); return false;
		}
		s->stage_loaded = true;
		bust_archive_keep(ar);   /* its mesh, camera bin and clips point into it (unload_stage gives it back) */
	}
	st->floor_grid = 0;
	if (!bust_stage_floor_params(code, &st->floor_step, &st->floor_extent, &st->floor_tim,
		&st->floor_row)) {
		st->floor_step = 0;
	}
	/* The grid is 2 * extent / step tiles across. */
	if (st->floor_step) {
		st->floor_grid = 2 * st->floor_extent / st->floor_step;
	}
	st->floor_tiles = bust_floor_tiles_for(code);
	if (!own) {
		for (int i = 0; i < st->tim_count; i++) {
			bust_texture t;
			if (bust_archive_texture(ar, st->tims[i].res_index, &t)) {
				t.scene = BUST_SCENE_STAGE;
				st->tim_texture[i] = bust_gfx_upload_texture(s->r, &t);
			}
		}
		st->custom_tim0 = st->tim_count;
		bust_setup_apply_custom_stage(s, code);   /* script/custom_stage.h: a .glb's mesh and images over the disc's */
	}
	st->floor_tex_tim = -1;
	{
		st->floor_sort = -1;
		for (int i = 0; i < bust_content_get()->stage_count; i++) {
			if (!strcmp(bust_content_stage_def(bust_content_get(), i)->code, code)) {
				st->floor_sort = bust_content_stage_def(bust_content_get(), i)->floor_sort;
			}
		}
	}
	if (st->floor_tiles) {
		int ft = st->floor_tiles->tim, t = ft >= 0 ? ft : st->custom_tim0 + (-1 - ft);
		if (t >= 0 && t < st->tim_count) {
			st->floor_tex_tim = t;
		}
	}
	s->scene->stage = st;
	s->scene->stage_depth_shift = 0;
	s->scene->layers.count = 0;
	memset(s->scene->layers.of, -1, sizeof s->scene->layers.of);
	for (int i = 0; i < bust_content_get()->stage_count; i++) {
		bust_stage_def const *sd = bust_content_stage_def(bust_content_get(), i);
		if (strcmp(sd->code, code)) {
			continue;
		}
		s->scene->stage_depth_shift = sd->stage_depth;
		for (int k = 0; k < sd->layer_count && k < BUST_SCENE_LAYERS; k++) {
			s->scene->layers.under[k] = (s16)sd->layers[k].under;
			for (int q = 0; q < sd->layers[k].over_count; q++) {
				s->scene->layers.of[sd->layers[k].over[q]] = (s8)k;
			}
			s->scene->layers.count = k + 1;
		}
	}
	bust_stage_anim_init(&s->anim, code, st);
	bust_stage_anim_keep(&s->anim, st, s->r);
	load_panorama(s, code);

	/* The stage's sound banks: entry 1 is a SEDT of 7 banks. The loader (stage_load,
	 * 0x8003a...) opens bank 0 for the stages in the mask 0xc07 (ids 0, 1, 2, 10, 11)
	 * and one more at random from the rest; the other stages open one at random from
	 * all of them. The engine picks deterministically from the stage id and the round
	 * (the original's pick is rand(); which dancer a bank belongs to is not known). */
	if (own) {
		return true;   /* a stage of its own's sounds are its definition's (custom_stage.c load_own_sounds) */
	}
	memset(&s->sound_bank, 0, sizeof(s->sound_bank));
	bust_stage_sounds_def const *sd = NULL;
	{
		bust_content const *const content = bust_content_get();
		for (int i = 0; content->loaded && i < content->stage_count; i++) {
			if (!strcmp(bust_content_stage_def(content, i)->code, code)) {
				sd = &bust_content_stage_def(content, i)->sounds;
			}
		}
	}
	if (ar && sd && sd->present && bust_archive_sounds(ar, (u32)sd->entry, &s->sound_bank)) {
		/* the stage script's banks: the ones always opened, and one of the pick list (the original's pick is rand(); the
		 * engine's is deterministic from the stage and the round) */
		bust_sound_bank *const b = &s->sound_bank;
		int const pick = sd->pick_count ? sd->pick[(s->stage_id * 7 + s->round_salt) % sd->pick_count] : -1;
		int keep = 0;
		for (int i = 0; i < b->cue_count; i++) {
			bust_sound_cue const *const cue = &b->cues[i];
			bool on = cue->bank == pick;
			for (int k = 0; k < sd->always_count && !on; k++) {
				on = cue->bank == sd->always[k];
			}
			if (on) {
				b->cues[keep++] = *cue;
			}
		}
		b->cue_count = keep;
	}
	return true;
}

int bust_char_atlas_entry(bust_archive *const tr)
{
	for (u32 k = 0; tr && k < bust_archive_count(tr); k++) {
		if (bust_archive_kind(tr, k) != BUST_ENTRY_TEXTURE) {
			continue;
		}
		bust_texture t;
		if (!bust_archive_texture(tr, k, &t)) {
			continue;
		}
		bool ok = !t.direct && t.w == 256 && t.h == 256 && t.clut_count != 0;
		bust_texture_free(&t);
		if (ok) {
			return (int)k;
		}
	}
	return -1;
}

/* A dancer: mesh and animation from the PLAYER2/PLAYER4 file, the body atlas
 * from the PLAYER1E/PLAYER3E file; side 0 is the A column of the loader's
 * name tables, side 1 the B column (game/roster.h). */
/* The shared effects sheet: kyotu00's page (DFS1/G_COMM_E.DFS sub-entry 1) with the kyotu12 palette (sub-entry 4), as
 * the HUD's bursts use it (app/hud_art.c). */
static bool common_sheet(bust_assets *const assets, bust_texture *const b)
{
	bust_archive *ar = bust_assets_archive(assets, "DFS1/G_COMM_E.DFS");
	if (!ar || !bust_archive_texture(ar, 1, b)) {
		return false;
	}
	size_t pal_size = 0;
	u8 const *pal = bust_archive_raw(ar, 4, &pal_size);
	if (pal && pal_size >= 0x18 && rd32(pal) == 0x10 && (rd32(pal + 4) & 8)) {
		u32 const w = rd16(pal + 16), h = rd16(pal + 18);
		if (w == 16 && h <= b->clut_count && 20 + (size_t)w * h * 2 <= pal_size) {
			for (u32 row = 0; row < h; row++) {
				for (u32 i = 0; i < w; i++) {
					b->clut[row * 256 + i] = rd16(pal + 20 + ((size_t)row * w + i) * 2);
				}
			}
		}
	}
	return true;
}

/* The dancer's own mesh file: mesh, clips, companion and prop chain. */
static bool load_actor_mesh_file(bust_battle_setup *const s, bust_actor *const a, int const side, int const id, int const costume)
{
	char path[96];
	if (!bust_roster_path(path, sizeof(path), id, side, costume, false)) {
		snprintf(s->load_error, sizeof s->load_error, "NO DANCER %d IN THE CONTENT", id); return false;
	}
	snprintf(s->mesh_path[side], sizeof(s->mesh_path[side]), "%s", path);
	snprintf(a->code, sizeof(a->code), "%s", bust_roster_codes[id]);
	bust_archive *ar = bust_assets_archive(s->assets, path);
	if (!ar) {
		bust_log("setup: no character %s\n", path); snprintf(s->load_error, sizeof s->load_error, "NO DANCER FILE %.60s", path); return false;
	}
	bust_archive_keep(ar);   /* the mesh, the clips and the companion point into it (unload_actor gives it back) */
	s->actor_ar[side] = ar;
	size_t e0s = 0, e1s = 0;
	u8 const *e0 = bust_archive_raw(ar, 0, &e0s);
	u8 const *e1 = bust_archive_raw(ar, 1, &e1s);
	if (e0) {
		bust_mesh_load(&a->mesh, e0, e0s);
	}
	if (e1) {
		bust_anim_load(&a->anim, e1, e1s);
	}
	{   /* the companion (data/dancers; dancer_build 0x80039524: the model file's next entry, the dancer's clips) */
		bust_char_def const *cc = bust_content_character(a->code);
		bust_actor *const c = &s->scene->companion[side];
		unload_companion(c);
		size_t ces = 0;
		u8 const *ce = cc && cc->companion.on ? bust_archive_raw(ar, (u32)cc->companion.entry, &ces) : NULL;
		if (ce && bust_mesh_load(&c->mesh, ce, ces)) {
			snprintf(c->code, sizeof c->code, "%s", cc->companion.rig);
			if (e1) {
				bust_anim_load(&c->anim, e1, e1s);
			}
			if (cc->has_companion_node_map) {
				c->node_map = cc->companion_node_map; c->node_map_count = 30;
			} else {
				c->node_map = bust_char_node_map(c->code, &c->node_map_count);
			}
		}
	}
	bust_char_def const *const pd = bust_content_character_id(id);
	if (pd && pd->props) {   /* the loader's prop chain (the scene loader, 0x8003586c; data/dancers props) */
		size_t e2s = 0;
		u8 const *e2 = bust_archive_raw(ar, 2, &e2s);
		if (e2) {
			bust_mesh_load_scaled(&a->prop, e2, e2s, 1.0f);
		}
	}
	a->node_map = bust_char_node_map(a->code, &a->node_map_count);
	return true;
}

static bool load_actor(bust_battle_setup *s, int side, int id, int costume)
{
	bust_actor *a = &s->scene->actors[side];
	char path[96];
	bust_char_def const *gd = bust_content_character_id(id);
	char const *model = gd && gd->model[costume ? 1 : 0][0] ? gd->model[costume ? 1 : 0] : NULL;
	if (model) {   /* a glTF body (app/gltf_dancer.h): no mesh file, no companion, no prop chain */
		snprintf(a->code, sizeof(a->code), "%s", bust_roster_codes[id]);
		char const *const bn = strrchr(model, '/');
		snprintf(s->mesh_path[side], sizeof(s->mesh_path[side]), "%.95s", bn ? bn + 1 : model);
		unload_companion(&s->scene->companion[side]);
		char err[160] = "";
		if (!bust_setup_load_gltf_body(s, a, gd, model, err, sizeof err)) {
			bust_log("setup: %s: %s\n", model, err);
			bust_errorf("glTF dancer %s: %s: %s\n", a->code, model, err);
			snprintf(s->load_error, sizeof s->load_error, "NO DANCER FILE %.60s", s->mesh_path[side]);
			return false;
		}
	} else if (!load_actor_mesh_file(s, a, side, id, costume)) {
		return false;
	}
	/* The body atlas: a 4bpp 256x256 texture page; the earlier entries are the
	 * smaller face and prop textures. A glTF body draws its own images; its texture file (a base's), when it has one,
	 * still gives the voices, the attack art and the loading page. */
	if (!bust_roster_path(path, sizeof(path), id, side, costume, true)) {
		if (!model) {
			return false;
		}
		path[0] = 0;
	}
	snprintf(s->texture_path[side], sizeof(s->texture_path[side]), "%s", path);
	bust_archive *const tr = path[0] ? bust_assets_archive(s->assets, path) : NULL;
	int const atlas = bust_char_atlas_entry(tr);
	if (atlas >= 0) {
		a->texture = bust_upload_scene_entry(s->r, tr, (u32)atlas);
	}
	if (a->texture2) {
		bust_gfx_free_texture(s->r, a->texture2); a->texture2 = 0;
	}
	/* the second TIM, drawn by the faces whose flag sets bit 0 (PINK's eyes) */
	if (atlas >= 0) {
		a->texture2 = bust_upload_scene_entry(s->r, tr, (u32)atlas + 1);
	}
	if (a->texture3) {
		bust_gfx_free_texture(s->r, a->texture3); a->texture3 = 0;
	}
	/* the third, where faces name it (HIRO's costume B) */
	if (!model && atlas >= 0 && bust_mesh_char_materials(&a->mesh) >= 2) {
		a->texture3 = bust_upload_scene_entry(s->r, tr, (u32)atlas + 2);
	}
	/* the companion (SYOW's pet, KAPO's partner) draws from its dancer's atlas: the same texture page */
	if (s->scene->companion[side].mesh.node_count) {
		s->scene->companion[side].texture = a->texture;
	}
	/* the attack effect's texture and frame table (the dancer script's `attack`) */
	if (s->attack_tex[side]) {
		bust_gfx_free_texture(s->r, s->attack_tex[side]); s->attack_tex[side] = 0;
	}
	{
		bust_char_def const *const cd = bust_content_character(a->code);
		bust_texture at;
		bool got = false;
		if (cd && cd->attack_common) {
			got = common_sheet(s->assets, &at);
		} else if (cd && cd->attack_tex >= 0 && tr) {
			got = bust_archive_texture(tr, (u32)cd->attack_tex, &at);
		}
		if (got) {
			at.scene = BUST_SCENE_EFFECT;
			s->attack_tex[side] = bust_gfx_upload_texture(s->r, &at);
			s->attack_art[side].common = cd->attack_common;
			memcpy(s->attack_art[side].uv, cd->attack_uv, sizeof cd->attack_uv);
			s->attack_art[side].tex_u = cd->attack_origin[0];
			s->attack_art[side].tex_v = cd->attack_origin[1];
			memcpy(s->attack_art[side].vec, cd->attack_vec, sizeof cd->attack_vec);
			memcpy(s->attack_art[side].rows, cd->attack_rows, sizeof cd->attack_rows);
			memcpy(s->attack_art[side].tab, cd->attack_tab, sizeof cd->attack_tab);
			memcpy(s->attack_art[side].cells, cd->attack_cells, sizeof cd->attack_cells);
			memcpy(s->attack_art[side].points, cd->attack_points, sizeof cd->attack_points);
		}
	}
	/* the blink's source sheet: own TIM 1, the entry after the atlas; the open eyes copied in as the post-build's hand
	 * command 0 does */
	s->blink_sheet_attack[side] = false;
	memset(s->blink_state[side], 0, sizeof s->blink_state[side]);
	memset(s->blink_timer[side], 0, sizeof s->blink_timer[side]);
	memset(s->blink_cell[side], 0, sizeof s->blink_cell[side]);
	for (int k = 1; k <= 2; k++) {
		bust_texture_free(&s->blink_sheet[side][k]);
		memset(&s->blink_sheet[side][k], 0, sizeof s->blink_sheet[side][k]);
		if (atlas >= 0 && tr) {
			bust_archive_texture(tr, (u32)(atlas + k), &s->blink_sheet[side][k]);
		}
	}
	{
		bust_char_def const *const bc = bust_content_character(a->code);
		s->blink_sheet_attack[side] = bc && !bc->attack_common && bc->attack_tex == atlas + 1 && s->attack_tex[side];
		/* the blink writes into the dancer's textures during play (blink_apply), and reads its own texture for the source:
		 * their planes stay in memory, so no write waits for a read back from the GPU */
		if (bc && bc->blink_count > 0) {
			u32 const kept[3] = { s->scene->actors[side].texture, s->scene->actors[side].texture2, s->blink_sheet_attack[side] ? s->attack_tex[side] : 0 };
			for (int k = 0; k < 3; k++) {
				if (kept[k]) {
					bust_gfx_texture_keep(s->r, kept[k]);
				}
			}
		}
	}
	actor_round_state(s, side);
	/* The dancer's voice banks: the SEDT entries of the same file, in file order
	 * (the loader opens them as it reads the texture DFS). */
	s->voice_count[side] = 0;
	bust_char_def const *const cd = id >= 0 && id < BUST_ROSTER_MAX && bust_content_get()->loaded ? bust_content_dancer(bust_content_get(), id) : NULL;
	for (int k = 0; tr && cd && k < cd->voice_count && s->voice_count[side] < 2; k++) {
		if (bust_archive_sounds(tr, (u32)cd->voices[k], &s->voice[side][s->voice_count[side]])) {
			s->voice_count[side]++;
		}
	}
	if (cd && cd->sound_count > 0 && s->voice_count[side] < 2) {   /* a glTF dancer's own sounds: one more voice bank */
		char (*const paths)[1024] = bust_calloc(BUST_DANCER_SOUNDS, sizeof *paths);
		int vols[BUST_DANCER_SOUNDS];
		for (int k = 0; paths && k < cd->sound_count; k++) {
			snprintf(paths[k], sizeof paths[k], "%s", cd->sound_file[k]); vols[k] = cd->sound_volume[k];
		}
		bust_sound_bank *const vb = &s->voice[side][s->voice_count[side]];
		bust_setup_sound_files(vb, cd->sound_cue, (char const (*)[1024])paths, vols, paths ? cd->sound_count : 0, cd->code);
		bust_free(paths);
		if (vb->count) {
			s->voice_count[side]++;
		}
	}
	return true;
}

/* The shadow direction is the dancers' light 1's (the stage's lights are content): its first euler triple's direction
 * (RotMatrix column 0), or row 0 of a light given as a matrix (HIRO). */
static void shadow_dir_for(int stage, s16 out[3])
{
	bust_content const *const c = bust_content_get();
	out[0] = 0; out[1] = 4096; out[2] = 0;
	if (!c->loaded || stage < 0 || stage >= c->stage_count || !bust_content_stage_def(c, stage)->lights.present) {
		return;
	}
	bust_light_def const *const l = &bust_content_stage_def(c, stage)->lights.light[0];
	if (l->has_dir) {
		out[0] = l->dir[0]; out[1] = l->dir[1]; out[2] = l->dir[2];
		return;
	}
	s16 const *const e = l->e0;
	double const ax = (e[0] & 0xfff) * 6.283185307179586 / 4096.0, ay = (e[1] & 0xfff) * 6.283185307179586 / 4096.0;
	double const az = (e[2] & 0xfff) * 6.283185307179586 / 4096.0;
	double cx = cos(ax), sx = sin(ax), cy = cos(ay), sy = sin(ay), cz = cos(az), sz = sin(az);
	out[0] = (s16)(cz * cy * 4096.0);
	out[1] = (s16)((cz * sy * sx - sz * cx) * 4096.0);
	out[2] = (s16)((cz * sy * cx + sz * sx) * 4096.0);
}

/* ── the camera director ────────────────────────────────────────────────── */

static s32 cd_rand(void *const u) { bust_battle_setup *const s = (bust_battle_setup *)u; return bust_rand(&s->battle->ctx.rng); }
static u8 const *cd_cut(void *u, int i) { bust_battle_setup const *const s = (bust_battle_setup *)u; return i >= 0 && i < s->cut_count ? s->cut_sections[i] : NULL; }
static u8 const *cd_stage(void *u, int i) { bust_battle_setup const *const s = (bust_battle_setup *)u; return i >= 0 && i < s->stage_count ? s->stage_sections[i] : NULL; }

/* clip_sample_root (0x80015e44): the root translation of the dancer's current clip at its first or last stored keyframe,
 * halved (engine value = decoded / 2), and / 8 in stage 11 for a dancer without flag 5. */
static void cd_clip_root(void *u, int const player, int const last, s32 out[3])
{
	bust_battle_setup const *const s = (bust_battle_setup *)u;
	bust_anim const *const a = s->battle->anim[player & 1];
	int const ci = s->battle->dancer[player & 1].clip;
	out[0] = out[1] = out[2] = 0;
	if (!a || ci < 0 || ci >= a->clip_count || !a->clips[ci].keyframes) {
		return;
	}
	bust_clip const *const c = &a->clips[ci];
	bust_anim_root(c, last ? (int)c->keyframes - 1 : 0, out);
	for (int i = 0; i < 3; i++) {
		out[i] >>= 1;
	}
	if (!s->battle->dancer[player & 1].giant_slot) {
		for (int i = 0; i < 3; i++) {
			out[i] >>= world_shift(s->battle);
		}
	}
}

/* The port's resting shot for a marker stage's round without a giant (bust_camdir_env.rest_on): from REST_UP above and
 * REST_BACK in front of the two homes' middle, aimed just over it. Not practice's or the Dance View's (one dancer: the
 * original's own poses). Checked on ROBO's stage: both dancers in the 4:3 frame, no building in the way. */
enum { REST_UP = 1250, REST_BACK = 3400, REST_AIM = 50 };
static void camdir_rest_fill(bust_battle_setup *const s)
{
	bust_battle_state const *const b = s->battle;
	bust_camdir_env *const e = &s->cenv;
	e->rest_on = e->special_stage && b->markers_on && !b->dancer[0].giant && !b->dancer[1].giant && !s->dview && !b->practice;
	if (!e->rest_on) {
		return;
	}
	for (int k = 0; k < 3; k++) {
		e->rest_target[k] = e->rest_eye[k] = (b->dancer[0].home[k] + b->dancer[1].home[k]) / 2;
	}
	e->rest_target[1] += REST_AIM;
	e->rest_eye[1] += REST_UP;
	e->rest_eye[2] += REST_BACK;
}

/* What the director reads, from the battle's state (the original's globals): the turn level in gate bits 2-3, the result
 * shot's bit 0x100 while the result plays, the solo timeline's bit 0x200 during the bonus finale. The original's director
 * runs before its frame's scoring and dancer updates (.claude/docs/mechanics/Camera.md "Checked against the real game"):
 * the gate, the clock and the beat times are its own frame's, the scores, the players' flags and the dancers' places and
 * clips the frame before's. The engine's runs after its frame's tick, so those are given a camera frame late. */
static void camdir_env_fill(bust_battle_setup *const s)
{
	bust_battle_state const *const b = s->battle;
	bust_camdir_env *const e = &s->cenv;
	camdir_rest_fill(s);
	e->dt = 2;
	e->beat_gate = BUST_BG_TURN(b->ctx.gate) << 2;
	if (b->phase == BUST_PHASE_RESULT) {
		e->beat_gate |= 0x100;
	}
	if (b->phase == BUST_PHASE_RESULT && b->fin_state >= 2 && b->fin_state <= 5) {
		e->beat_gate = (e->beat_gate & ~0x100u) | 0x200;
	}
	e->music_clock = b->fin_state >= 3 ? b->fin_music_clock : (s32)b->clock.tick;   /* the finale's song restarts the clock */
	for (int p = 0; p < 2; p++) {
		e->score[p] = bust_battle_shown_score(b, p);   /* a network round's pulse shown whole, both sides at once */
		e->flags[p] = bust_battle_shown_flags(b, p);
		bust_camdir_dancer *const d = &e->dancer[p];
		d->kind = s->dancer_id[p];
		d->flag5 = s->battle->dancer[p].flag5;   /* scene_start: the CPU opponent's slot (side 1 in every real-game capture) */
		d->giant_slot = s->battle->dancer[p].giant_slot;
		d->side = p;
		/* A_POS on the tick, with a stage script's platform (bust.dancer.offset): not the drawn place, which the smooth
		 * presets ease between ticks at the draw's moment (the director's shot would follow the machine's draw times) */
		vec3 const off = s->dancer_offset[p];
		d->root[0] = (s32)((f32)b->dancer[p].pos[0] + off.x); d->root[1] = (s32)((f32)b->dancer[p].pos[1] + off.y);
		d->root[2] = (s32)((f32)b->dancer[p].pos[2] + off.z); d->root[3] = 0;
		for (int i = 0; i < 3; i++) {
			d->partner_root[i] = d->root[i];
		}
		/* The couple's second body stands couple.partner_x outside the first (KAPO's 512, 0x200: the real partner's A_POS in
		 * 4851 of 4858 frames of a KAPO-as-player-1 capture); the camera frames
		 * their midpoint. */
		bust_char_def const *const cd = bust_content_character_id(d->kind);
		bust_camdir_dancer_traits(d);
		if (s->battle->dancer[p].giant) {
			d->special = true;   /* the director's special dancer is the giant, whoever it is */
		}
		if (d->couple) {
			d->partner_root[0] = d->root[0] + (p ? cd->couple.partner_x : -cd->couple.partner_x);
		}
		/* CH_AIM_Y (+0x43dc): the placement init (0x800322f4..0x8003237c) scales node 0's rest translation by the placement
		 * scale, >> 12 toward zero; dancer 3 adds the scale (data/dancers aim_plus_scale). The real game's: STRI 1031, FRIE
		 * 782, KAPO 703 (captured values) */
		{
			bust_actor const *const act = &s->scene->actors[p];
			int const sc = cd ? bust_char_scale(cd->code) : 128;
			d->aim_y = act->mesh.node_count > 0 ? (s32)(((s64)act->mesh.nodes[0].trs.trans[2] * sc) / 4096) : 782;
			if (cd && cd->aim_plus_scale) {
				d->aim_y += sc;
			}
		}
		d->cam_x = (cd ? cd->stand.x : 0x310) * (p ? 1 : -1);
		d->floor_y = 0;
		d->clip = b->dancer[p].clip;
		/* the world heights of head nodes 12 and 8 in the frozen RAM's pose (FRIE, rest frame; live they follow the animation) */
		d->head_y[0] = 1199;
		d->head_y[1] = 1062;
	}
	e->active_player = b->human;
	e->beat_t0 = (s32)bust_beat_time(&b->clock, 0);
	e->beat_t16 = (s32)bust_beat_time(&b->clock, 16);
	{
		__typeof__(s->cam_late) now;
		now.have = true;
		/* the result's and the finale's bits are written after the camera too (0x100 / 0x200: with the result's clip,
		 * which the result shot tests), the turn's before it */
		now.gate = e->beat_gate & 0x300u;
		if (s->cam_late.have) {
			e->beat_gate = (e->beat_gate & ~0x300u) | s->cam_late.gate;
		}
		for (int p = 0; p < 2; p++) {
			now.score[p] = e->score[p]; now.flags[p] = e->flags[p]; now.clip[p] = e->dancer[p].clip;
			memcpy(now.root[p], e->dancer[p].root, sizeof now.root[p]);
			memcpy(now.partner_root[p], e->dancer[p].partner_root, sizeof now.partner_root[p]);
		}
		for (int p = 0; p < 2 && s->cam_late.have; p++) {
			e->score[p] = s->cam_late.score[p]; e->flags[p] = s->cam_late.flags[p]; e->dancer[p].clip = s->cam_late.clip[p];
			memcpy(e->dancer[p].root, s->cam_late.root[p], sizeof now.root[p]);
			memcpy(e->dancer[p].partner_root, s->cam_late.partner_root[p], sizeof now.partner_root[p]);
		}
		s->cam_late = now;
	}
}

static void camdir_publish(bust_battle_setup *const s)
{
	bust_camdir const *const c = &s->camdir;
	s->cam_cur_eye = v3((f32)c->eye[0], (f32)c->eye[1], (f32)c->eye[2]);
	s->cam_cur_target = v3((f32)c->target[0], (f32)c->target[1], (f32)c->target[2]);
	s->cam_cur_roll = (f32)c->roll * 360.0f / 4096.0f;
	s->scene->projection.h = c->gte_h;   /* SetGeomScreen(gte_h) every frame (0x800348a8) */
	s->scene->overlay_projection.h = c->gte_h;   /* the overlays draw through the same GTE screen */
}

/* Starts the director for the round the battle is on; false without the EXE's tables (the stage path plays instead). */
static bool camdir_begin(bust_battle_setup *const s)
{
	s->camdir_ok = false;
	if (!s->battle || !s->battle->rules) {
		return false;
	}
	if (!bust_rules_camdir(&s->camdir)) {
		return false;
	}
	if (s->camdir.tl_from_beats) {   /* the round's beat, over its first 16 beats */
		bust_camdir_beat_timeline(&s->camdir, (s32)bust_beat_time(&s->battle->clock, 16) - (s32)bust_beat_time(&s->battle->clock, 0));
	}
	s->cut_count = 0;
	s->stage_count = 0;
	bust_archive *gc = bust_assets_archive(s->assets, "DFS1/G_COMM_E.DFS");
	size_t sz = 0;
	u8 const *raw = gc ? bust_archive_raw(gc, 0, &sz) : NULL;
	if (raw) {
		s->cut_count = block_list_ptrs(raw, sz, s->cut_sections, 24);
	}
	if (s->cut_count < BUST_CAMCUTS_GENERIC) {   /* without the disc's generic cuts: the engine's own (game/camcuts.h) */
		u8 const *own = bust_camcuts_generic(&sz);
		s->cut_count = own ? block_list_ptrs(own, sz, s->cut_sections, 24) : 0;
	}
	if (s->stage_loaded && s->stage.cam_raw) {
		s->stage_count = block_list_ptrs(s->stage.cam_raw, s->stage.cam_raw_size, s->stage_sections, 24);
	}
	if (s->stage_count < 1) {   /* a stage without a camera: the engine's intro */
		u8 const *own = bust_camcuts_intro(&sz);
		s->stage_count = own ? block_list_ptrs(own, sz, s->stage_sections, 24) : 0;
	}
	if (s->cut_count < BUST_CAMCUTS_GENERIC || s->stage_count < 1) {
		return false;
	}
	bust_camdir_env *const e = &s->cenv;
	memset(e, 0, sizeof(*e));
	e->user = s;
	e->rand = cd_rand;
	e->cut_path = cd_cut;
	e->stage_path = cd_stage;
	e->clip_root = cd_clip_root;
	e->stage_id = s->battle->stage;
	e->special_stage = bust_stage_camera_special(s->battle->stage);
	e->scene_kind = s->dview ? 4 : s->battle->practice ? 3 : 0;
	camdir_rest_fill(s);
	s->cam_late.have = false;
	camdir_env_fill(s);
	bust_camdir_start(&s->camdir, e);
	bust_camdir_frame(&s->camdir, e);   /* the first frame fetches the intro path's first record */
	/* The real game starts the camera when the battle mode starts and the music clock again when the XA song begins, 10
	 * vsyncs later: against the music clock (the engine's tick) the camera is 12 ticks ahead (KAPO's intro, every frame of
	 * it within a unit at that lead; inferred for the other stages, the lead being the CD's seek). */
	if (!s->dview) {
		for (int k = 0; k < BUST_CAM_LEAD_TICKS / 2; k++) {
			camdir_env_fill(s); bust_camdir_frame(&s->camdir, e);
		}
	}
	camdir_publish(s);
	s->cam_prev_eye = s->cam_cur_eye; s->cam_prev_target = s->cam_cur_target; s->cam_prev_roll = s->cam_cur_roll;
	s->cam_phase = 0;
	s->camdir_ok = true;
	return true;
}

/* The Dance View's camera row (VIEW.DBI 0x8009d348): 0 the default pose, 1..21 the generic path sections, then the stage's own
 * sections (data/stages dview_cameras: ROBO's 7..16), and past the last one a random pick among them that is not the previous one. */
void bust_setup_dview_camera(bust_battle_setup *s, int const sel, int *const last)
{
	if (!s->camdir_ok) {
		return;
	}
	bust_camdir *const c = &s->camdir;
	if (sel == 0) {
		bust_camdir_reset_default(c); *last = -1; return;
	}
	bust_battle_state const *const b = s->battle;
	bust_stage_def const *const sd = bust_content_stage(b->stage);
	int const extra = sd ? sd->dview_cameras.count : 0, first = sd ? sd->dview_cameras.first : 0;
	bust_cam_offset off;
	memset(&off, 0, sizeof off);
	off.v[0] = (s32)s->scene->dancer_pos[0].x; off.v[1] = (s32)s->scene->dancer_pos[0].y; off.v[2] = (s32)s->scene->dancer_pos[0].z;
	/* the section mirrored in x (flags 5) for port 1: the generic sections only on the special stage (0x8009dd5c..0x8009dd88,
	 * RANDOM 0x8009de8c..0x8009deb8), the stage's own always (0x8009de0c..0x8009de1c) */
	bool const port1 = b->ctx.active_player != 0;
	int const generic_flags = port1 && bust_stage_camera_special(b->stage) ? 5 : 1;
	off.flags = generic_flags;
	u8 const *path = NULL;
	if (sel <= 21) {
		path = cd_cut(s, sel - 1);
	} else if (sel <= 21 + extra) {
		path = cd_stage(s, sel - 22 + first);
		off.flags = port1 ? 5 : 1;
	} else {
		/* "RANDOM": any of the sections but the one shown last. */
		int n = 21 + extra, pick;
		if (*last < 0) {
			pick = (int)(bust_rand(&s->battle->ctx.rng) % (u32)n);
		} else {
			pick = (int)(bust_rand(&s->battle->ctx.rng) % (u32)(n - 1));
			if (*last <= pick) {
				pick++;
			}
		}
		*last = pick;
		path = pick < 21 ? cd_cut(s, pick) : cd_stage(s, pick - 21 + first);
	}
	if (path) {
		bust_camdir_path_start(c, path, (s32)0xfffff800, &off);
	}
}

bool bust_setup_camera_path_done(bust_battle_setup const *s)
{
	return !s->camdir_ok || s->camdir.mode != BUST_CAM_PATH;
}

void bust_setup_reset_camera(bust_battle_setup *s)
{
	bust_scene *const sc = s->scene;
	/* The stage's path, or a default; --cam pins one. */
	vec3 eye = v3(0, 2000, -4000), target = v3(0, 1000, 0);
	if (!s->have_cam_override && camdir_begin(s)) {
		s->placement.eye = s->cam_cur_eye;
		s->placement.target = s->cam_cur_target;
		s->placement.roll = s->cam_cur_roll;
		bust_camera_build(&sc->cam, &sc->camera, &s->placement);
		return;
	}
	if (s->stage_loaded && s->stage.has_cam) {
		bust_cam_playhead_start(&s->cam_head, 0);
		vec3 e2, t2;
		f32 roll = 0;
		if (bust_cam_sample(&s->stage.cam, 0, 0.0f, &e2, &t2, &roll)) {
			eye = e2;
			target = t2;
		}
	}
	if (s->have_cam_override) {
		/* A fixed camera: the path does not drive it. */
		eye = v3(s->cam_override[0], s->cam_override[1], s->cam_override[2]);
		target = v3(s->cam_override[3], s->cam_override[4], s->cam_override[5]);
	}
	s->placement.eye = eye;
	s->placement.target = target;
	s->placement.roll = 0.0f;
	bust_camera_build(&sc->cam, &sc->camera, &s->placement);
}

/* A palette-only TIM: header, CLUT block. */
bool bust_setup_stage_clut_row(bust_battle_setup *s, int tim, int const row, u16 out[16])
{
	if (tim < 0 || tim >= s->stage.tim_count || !s->stage.archive) {
		return false;
	}
	size_t n = 0;
	u8 const *t = bust_archive_raw(s->stage.archive, s->stage.tims[tim].res_index, &n);
	if (!t || n < 20 || rd32(t) != 0x10 || !(rd32(t + 4) & 8)) {
		return false;
	}
	u32 const w = rd16(t + 16), h = rd16(t + 18);
	if ((u32)row >= h || w < 16 || 20 + ((size_t)row * w + 16) * 2 > n) {
		return false;
	}
	for (int i = 0; i < 16; i++) {
		out[i] = rd16(t + 20 + ((size_t)row * w + i) * 2);
	}
	return true;
}

u32 bust_setup_common_texture(bust_battle_setup *const s)
{
	if (!s->common_tex) {
		bust_texture ct;
		if (common_sheet(s->assets, &ct)) {
			ct.scene = BUST_SCENE_EFFECT;
			s->common_tex = bust_gfx_upload_texture(s->r, &ct); bust_texture_free(&ct);
		}
	}
	return s->common_tex;
}

u32 bust_setup_archive_texture(bust_battle_setup *const s, char const *path, int const index)
{
	int n = (int)(sizeof s->script_tex / sizeof s->script_tex[0]), fr = -1;
	for (int i = 0; i < n; i++) {
		if (s->script_tex[i].tex && s->script_tex[i].index == index && !strcmp(s->script_tex[i].path, path)) {
			return s->script_tex[i].tex;
		}
		if (!s->script_tex[i].tex && fr < 0) {
			fr = i;
		}
	}
	if (fr < 0 || strlen(path) >= sizeof s->script_tex[0].path) {
		return 0;
	}
	bust_archive *const ar = bust_assets_archive(s->assets, path);
	bust_texture kt;
	if (!ar || !bust_archive_texture(ar, index, &kt)) {
		return 0;
	}
	snprintf(s->script_tex[fr].path, sizeof s->script_tex[fr].path, "%s", path);
	s->script_tex[fr].index = index;
	kt.scene = BUST_SCENE_EFFECT;
	s->script_tex[fr].tex = bust_gfx_upload_texture(s->r, &kt);
	bust_texture_free(&kt);
	return s->script_tex[fr].tex;
}

void bust_setup_reload_announcer(bust_battle_setup *const s)
{
	if (!s) {
		return;
	}
	if (s->announcer_loaded) {
		bust_sound_bank_free(&s->announcer);
	}
	s->announcer_loaded = false;
	bust_setup_load_announcer(s);
}

bust_sound_bank const *bust_setup_load_announcer(bust_battle_setup *const s)
{
	/* The announcer's bank is loaded once and stays (the loader opens it at boot). */
	if (!s->announcer_loaded) {
		int const mark = bust_assets_mark(s->assets);
		bust_archive *const jo = bust_assets_archive(s->assets, "DFS1/JOCYUS_E.DFS");
		s->announcer_loaded = jo && bust_archive_sounds(jo, 0, &s->announcer);
		bust_assets_release_since(s->assets, mark);   /* the bank holds its clips' own bytes */
		/* without the disc's bank: a mod's files and the engine's own tones (app/ui_sounds.h) */
		if (!s->announcer_loaded && bust_announcer_fallback_bank(&s->announcer)) {
			s->announcer_loaded = true;
			printf("sound: the engine's announcer bank (no JOCYUS bank): %d cues\n", s->announcer.cue_count);
		}
	}
	return s->announcer_loaded ? &s->announcer : NULL;
}

int bust_setup_load_voices(bust_battle_setup *const s, int const dancer, char const *const tex_path, bust_sound_bank *const out, int const max)
{
	if (!tex_path || !tex_path[0] || dancer < 0 || dancer >= BUST_ROSTER_MAX || !bust_content_get()->loaded) {
		return 0;
	}
	bust_archive *const tr = bust_assets_archive(s->assets, tex_path);
	bust_char_def const *const cd = bust_content_dancer(bust_content_get(), dancer);
	int n = 0;
	for (int k = 0; tr && k < cd->voice_count && n < max; k++) {
		memset(&out[n], 0, sizeof out[n]);
		if (bust_archive_sounds(tr, (u32)cd->voices[k], &out[n])) {
			n++;
		}
	}
	return n;
}

int bust_setup_round_files(bust_battle_setup const *const s, bust_battle_state const *const b, char files[][BUST_SETUP_PATH_MAX], int const max,
	int ids[2], char tex[2][BUST_SETUP_PATH_MAX])
{
	int n = 0;
	int stage_id = b->stage;
	if (stage_id < 0 || stage_id >= (bust_content_stage_count() ? bust_content_stage_count() : BUST_STAGE_COUNT)) {
		stage_id = 0;
	}
	char const *const code = bust_stage_code(stage_id);
	char const *path = bust_assets_stage_path(s->assets, code);   /* load_stage's rule */
	bust_content const *c = bust_content_get();
	for (int i = 0; c->loaded && i < c->stage_count; i++) {
		if (!strcmp(bust_content_stage_def(c, i)->code, code) && bust_content_stage_def(c, i)->file[0]) {
			path = bust_content_stage_def(c, i)->file;
		}
	}
	if (path && n < max) {
		snprintf(files[n++], BUST_SETUP_PATH_MAX, "%s", path);
	}
	for (int side = 0; side < 2; side++) {   /* load_round's dancers */
		int id = b->ladder.moveset[side];
		if (id < 0 || id >= BUST_ROSTER_MAX) {
			id = 0;
		}
		int costume = b->ladder.alt_costume[side] ? 1 : 0;
		if (s->costume_override) {
			costume = s->costume_override == 'B' ? 1 : 0;
		}
		ids[side] = id;
		tex[side][0] = 0;
		bust_roster_path(tex[side], BUST_SETUP_PATH_MAX, id, side, costume, true);
		if (tex[side][0] && n < max) {
			snprintf(files[n++], BUST_SETUP_PATH_MAX, "%s", tex[side]);
		}
		if (n < max && !bust_roster_path(files[n], BUST_SETUP_PATH_MAX, id, side, costume, false)) {
			files[n][0] = 0;
		}
		if (n < max && files[n][0]) {
			n++;
		}
	}
	if (n < max) {
		snprintf(files[n++], BUST_SETUP_PATH_MAX, "DFS1/G_COMM_E.DFS");
	}
	if (n < max && !s->announcer_loaded) {
		snprintf(files[n++], BUST_SETUP_PATH_MAX, "DFS1/JOCYUS_E.DFS");
	}
	return n;
}

/* The dancers' homes on a marker stage (data/stages markers). */
static void round_markers(bust_battle_setup const *const s, bust_battle_state *const b)
{
	bust_stage_def const *const sd = bust_content_stage(s->stage_id);
	if (sd && sd->markers.on && s->stage_loaded) {
		/* dancer_ctrl_setup: the dancers home at the marker node's vertices (WorkCel[node] geometry + 4) x scale / 4096
		 * (data/stages markers) */
		bust_mesh const *const m = &s->stage.mesh;
		int const mn = sd->markers.node;
		s16 pts[8];
		if (bust_mesh_points(m, mn, pts, 2) >= 2) {
			s32 mk[2][3];
			for (int k = 0; k < 2; k++) {
				for (int c = 0; c < 3; c++) {
					mk[k][c] = ((s32)pts[4 * k + c] * sd->markers.scale) / 4096;
				}
			}
			bust_battle_set_markers(b, mk);
		}
	}
}

/* The round's start over the loaded stage and dancers: the placement, the shadows, the lights, the stage's behaviours,
 * the camera and the dancers' first clip. */
static void round_tail(bust_battle_setup *const s, bust_battle_state *const b)
{
	bust_scene *const sc = s->scene;
	/* The placement: the battle's xform_t; node 0 adds root x scale / 256 (WorkCel + 0x40 = A_POS). */
	for (int p = 0; p < 2; p++) {
		bust_battle_dancer const *const d = &b->dancer[p];
		sc->player_pos[p] = v3((f32)d->xform_t[0], (f32)d->xform_t[1], (f32)d->xform_t[2]);
		sc->dancer_pos[p] = v3((f32)d->pos[0], (f32)d->pos[1], (f32)d->pos[2]);
	}
	sc->player_yaw[0] = 0.0f;
	sc->player_yaw[1] = 0.0f;
	if (s->have_cam_override) {
		s->stage.has_cam = false;
	}
	/* The planar shadows: the stage script's rule; "special": only the special dancer (render_driver 0x800315d0: ROBO flagged
	 * on stage 11) casts one */
	{
		bust_content const *const c = bust_content_get();
		int const rule = c->loaded && b->stage >= 0 && b->stage < c->stage_count ? (int)bust_content_stage_def(c, b->stage)->shadows : BUST_SHADOWS_NONE;
		sc->shadow_on = rule == BUST_SHADOWS_ALL || rule == BUST_SHADOWS_SPECIAL;
		for (int i = 0; i < BUST_MAX_PLAYERS; i++) {
			sc->actors[i].no_shadow = rule == BUST_SHADOWS_SPECIAL && !(i < BUST_BATTLE_PLAYERS && b->dancer[i].giant);
			sc->companion[i].no_shadow = rule == BUST_SHADOWS_SPECIAL;
		}
	}
	shadow_dir_for(b->stage, sc->shadow_dir);
	/* a stage's second set ([lights_alt], ROBO's) when dancer slot 0 is the CPU (CharStruct + 5): the setup's test
	 * (0x801e58e8..0x801e5980; in practice and Dance View it reads active_player, which scene_start's flag follows there) */
	bool const alt = b->dancer[0].giant_slot;
	sc->light_on = !getenv("BUST_UNLIT") && bust_light_for_stage_alt(bust_stage_code(b->stage), alt, 0, &sc->light[0]) &&
		bust_light_for_stage_alt(bust_stage_code(b->stage), alt, 1, &sc->light[1]);
	bust_light_anim_init_alt(&s->lights, bust_stage_code(b->stage), alt);
	sc->stage_light_on = !getenv("BUST_UNLIT") && s->lights.has_l0;
	if (sc->stage_light_on) {
		sc->stage_light = s->lights.l0;
	}
	bust_stage_behaviours_init(s, b);   /* the modules the stage runs (data/stages) */
	for (int side = 0; side < 2; side++) {
		bust_attack_warm(&s->attack[side], &s->attack_art[side]);
		/* the look-ahead's copies of the effect's state (attack_ahead), made here: a state's first copy makes every table
		 * and set of it, the later ones write over them. The records stay as they were, as nothing reads a copy before
		 * its first look-ahead. */
		bust_attack *const copies[2] = { &s->attack_next[side], &s->attack_mid[side] };
		for (int k = 0; k < 2; k++) {
			bust_attack const kept = *copies[k];
			bust_effect_copy(copies[k], &s->attack[side]);
			bool const scripted = copies[k]->scripted;
			*copies[k] = kept;
			copies[k]->scripted = scripted;
		}
	}
	bust_host_collect();   /* the load's garbage goes now: the round starts on a collected heap */
	bust_setup_reset_camera(s);

	/* The dancers wait until the chart says otherwise. */
	for (int i = 0; i < sc->actor_count; i++) {
		bust_actor_apply_clip(&sc->actors[i], BUST_CLIP_WAIT, 0);
	}
	bust_battle_bind_anims(b, &sc->actors[0].anim, &sc->actors[1].anim);
}

void bust_setup_round_out(bust_battle_setup *const s)
{
	bust_scene *const sc = s->scene;
	for (int i = 0; i < BUST_MAX_PLAYERS; i++) {
		unload_actor(s, &sc->actors[i]); unload_companion(&sc->companion[i]);
	}
	sc->actor_count = 0;
	unload_stage(s);
	bust_scene_meshes_out(s->r);   /* the renderer's meshes of them: not held until the next round's first draw */
	/* the last round's archives go with it (its meshes, clips and stage pointed into them; everything else made copies):
	 * a run visiting every stage kept them all. The mark stays: what is opened from here to the next round's load (the
	 * loading page's) goes at that load */
	if (s->round_mark >= 0) {
		bust_assets_release_since(s->assets, s->round_mark);
	}
	/* and its scripts' instances, the stage's and the attacks' (the look-ahead copies' too): the Lua state holds no round
	 * under the menus and the movies, and one alone while the next is loaded */
	bool scripts = bust_stage_scripts_out(s);
	for (int side = 0; side < 2; side++) {
		scripts = scripts || s->attack[side].scripted || s->attack_next[side].scripted || s->attack_mid[side].scripted;
		bust_effect_free(&s->attack[side]);
		bust_effect_free(&s->attack_next[side]);
		bust_effect_free(&s->attack_mid[side]);
	}
	if (scripts) {
		bust_host_round_out();
	}
}

bool bust_setup_round_held(bust_battle_setup const *const s)
{
	bust_scene const *const sc = s->scene;
	bool held = s->stage_loaded || (s->round_mark >= 0 && bust_assets_mark(s->assets) > s->round_mark);
	for (int i = 0; i < BUST_MAX_PLAYERS; i++) {
		held = held || sc->actors[i].texture || sc->companion[i].texture;
	}
	return held;
}

bool bust_setup_load_round(bust_battle_setup *const s, bust_battle_state *const b)
{
	s->battle = b;
	s->load_error[0] = 0;
	s->script_cam_on = false;
	s->hook_cam_on = false;
	bust_effect_set_shared_rng(&b->ctx.rng);   /* the stage scripts' bust.math.shared_rng() */
	bust_scene *const sc = s->scene;
	bool ok = true;

	/* Out with the last round. */
	if (s->sfx) {
		bust_sfx_destroy(s->sfx); s->sfx = NULL;
	}
	bust_sound_bank_free(&s->sound_bank);
	for (int side = 0; side < 2; side++) {
		for (int i = 0; i < s->voice_count[side]; i++) {
			bust_sound_bank_free(&s->voice[side][i]);
		}
		s->voice_count[side] = 0;
	}
	bust_setup_round_out(s);
	s->round_mark = bust_assets_mark(s->assets);
	s->round_salt = (int)b->round_index;

	bust_setup_load_announcer(s);

	/* The stage and the dancers of the opponent the ladder chose: the stage
	 * id is the opponent's id, and the stage table is indexed by it. */
	int stage_id = b->stage;
	s->no_stage = stage_id < 0;
	if (s->no_stage) {   /* the opponent (the practice's dancer) has no stage in the content: the round does not start */
		int who = b->ladder.moveset[1 - b->human];
		if (who < 0 || who >= BUST_ROSTER_MAX) {
			who = 0;
		}
		bust_char_def const *const cd = bust_content_character_id(who);
		snprintf(s->load_error, sizeof s->load_error, "%.40s", cd && cd->name[0] ? cd->name : bust_roster_codes[who]);   /* the name: the notice adds the words */
		ok = false;
	}
	if (stage_id < 0 || stage_id >= (bust_content_stage_count() ? bust_content_stage_count() : BUST_STAGE_COUNT)) {
		stage_id = 0;
	}
	s->stage_id = stage_id;
	if (!s->no_stage) {
		if (!bust_stage_code(stage_id)[0]) {
			snprintf(s->load_error, sizeof s->load_error, "NO STAGE %d IN THE CONTENT", stage_id); ok = false;
		} else if (!load_stage(s, bust_stage_code(stage_id))) {
			ok = false;
		}
	}
	/* a stage missing or failing: the round goes on on the debug stage (.claude/docs/engine/STAGES.md), its chart rebound */
	int const debug = bust_debug_stage_id();
	if (!ok && debug >= 0 && stage_id != debug) {
		bust_warnf("setup: %s; the round plays on the debug stage\n", s->load_error[0] ? s->load_error : "no stage");
		unload_stage(s);
		bust_battle_set_stage(b, debug);
		s->stage_id = debug;
		s->no_stage = false;
		s->load_error[0] = 0;
		ok = load_stage(s, bust_stage_code(debug));
		s->fell_back = ok;
	} else {
		s->fell_back = false;
	}
	round_markers(s, b);

	for (int side = 0; side < BUST_MAX_PLAYERS; side++) {
		int id = b->ladder.moveset[side];
		if (id < 0 || id >= BUST_ROSTER_MAX) {
			id = 0;
		}
		int costume = b->ladder.alt_costume[side] ? 1 : 0;
		if (s->costume_override) {
			costume = s->costume_override == 'B' ? 1 : 0;
		}
		s->dancer_id[side] = id;
		s->costume[side] = costume;
		bust_attack_init(&s->attack[side], id, side);
		s->attack_tick = b->clock.tick & ~1u;
		s->tick_posed = s->gate_tick = ~0u;
			memset(s->early, 0, sizeof s->early);
		if (!load_actor(s, side, id, costume)) {
			if (!s->load_error[0]) {
				snprintf(s->load_error, sizeof s->load_error, "DANCER %.8s DOES NOT LOAD", bust_roster_codes[id]);
			}
			ok = false;
			continue;
		}
		if (b->markers_on) {
			sc->actors[side].ground_drop = 0.0f;   /* the markers replace the home y the ground rule corrects */
		}
		sc->actor_count++;
	}

	/* The cue player over the banks in the loader's order: the announcer, then
	 * each dancer's voice banks (tagged with the side), then the stage's. */
	{
		bust_sound_bank const *banks[BUST_SFX_MAX_BANKS];
		int sides[BUST_SFX_MAX_BANKS], n = 0;
		if (s->announcer_loaded) {
			banks[n] = &s->announcer; sides[n++] = BUST_SFX_SIDE_ANY;
		}
		for (int side = 0; side < 2; side++) {
			for (int i = 0; i < s->voice_count[side] && n < BUST_SFX_MAX_BANKS; i++) {
				banks[n] = &s->voice[side][i]; sides[n++] = side;
			}
		}
		int const stage_index = n;
		if (n < BUST_SFX_MAX_BANKS) {
			banks[n] = &s->sound_bank; sides[n++] = BUST_SFX_SIDE_ANY;
		}
		s->sfx = bust_sfx_create_banks(banks, sides, n);
		/* The placeholder blips (VAG indices) play from the stage's bank. */
		bust_sfx_set_vag_bank(s->sfx, stage_index);
	}

	round_tail(s, b);
	return ok;
}

static void revert_tex(bust_battle_setup *const s, u32 id)
{
	if (id) {
		bust_gfx_texture_revert(s->r, id);
	}
}

bool bust_setup_reset_round(bust_battle_setup *const s, bust_battle_state *const b)
{
	if (!s->stage_loaded || s->stage_id != b->stage) {
		return bust_setup_load_round(s, b);
	}
	for (int side = 0; side < BUST_MAX_PLAYERS; side++) {
		int id = b->ladder.moveset[side];
		if (id < 0 || id >= BUST_ROSTER_MAX) {
			id = 0;   /* bust_setup_load_round's */
		}
		if (s->dancer_id[side] != id ||
			s->costume[side] != (s->costume_override ? s->costume_override == 'B' : b->ladder.alt_costume[side] ? 1 : 0)) {
			return bust_setup_load_round(s, b);
		}
	}
	s->battle = b;
	bust_effect_set_shared_rng(&b->ctx.rng);
	bust_scene *const sc = s->scene;
	/* the textures as uploaded: the stage's palette cycling and texel moves, the scripts' writes, the blinks undone */
	for (int i = 0; i < s->stage.tim_count; i++) {
		revert_tex(s, s->stage.tim_texture[i]);
	}
	for (size_t k = 0; k < sizeof s->composed / sizeof s->composed[0]; k++) {
		revert_tex(s, s->composed[k].tex);
	}
	for (size_t k = 0; k < sizeof s->script_tex / sizeof s->script_tex[0]; k++) {
		revert_tex(s, s->script_tex[k].tex);
	}
	for (int k = 0; k < 8; k++) {
		revert_tex(s, s->pano_owned[k]);
	}
	revert_tex(s, s->common_tex);
	for (int side = 0; side < BUST_MAX_PLAYERS; side++) {
		revert_tex(s, sc->actors[side].texture);
		revert_tex(s, sc->actors[side].texture2);
		revert_tex(s, sc->actors[side].texture3);
		if (side < 2) {
			revert_tex(s, s->attack_tex[side]);
		}
	}
	bust_stage_anim_free(&s->anim);
	bust_stage_anim_init(&s->anim, bust_stage_code(s->stage_id), &s->stage);
	bust_stage_anim_keep(&s->anim, &s->stage, s->r);
	for (int k = 0; k < s->stage_anim_count; k++) {
		bust_anim_free(&s->stage_anims[k]);
	}
	s->stage_anim_count = 0;
	s->stage.floor_rows = NULL;
	if (sc->pano_def) {   /* the panorama's hold, band form and clear as load_panorama leaves them (the scripts change them) */
		sc->pano_hold = sc->pano_def->wait_lit;
		sc->pano_form_set = false;
	}
	sc->clear_held = false;
	round_markers(s, b);
	for (int side = 0; side < BUST_MAX_PLAYERS; side++) {
		if (!sc->actors[side].mesh.node_count) {
			continue;
		}
		bust_attack_init(&s->attack[side], s->dancer_id[side], side);
		s->attack_tick = b->clock.tick & ~1u;
		s->tick_posed = s->gate_tick = ~0u;
			memset(s->early, 0, sizeof s->early);
		actor_round_state(s, side);
		if (b->markers_on) {
			sc->actors[side].ground_drop = 0.0f;
		}
	}
	s->attack_gate = 0;
	round_tail(s, b);
	return true;
}

/* One clip sound event: its replacement and its rolls on `rng`, and, where `audible`, the cue. */
static void clip_cue(bust_battle_setup *const s, bust_battle_state const *const b, int const side, bust_actor const *const a, u16 cue, bust_rng *rng, bool const audible)
{
	bust_content const *const c = bust_content_get();
	bust_stage_def const *const st = c->loaded && b->stage >= 0 && b->stage < c->stage_count ? bust_content_stage_def(c, b->stage) : NULL;
	bust_char_def const *const ch = bust_content_character(a->code);
	for (int i = 0; st && i < st->cue_remap_count; i++) {
		if (st->cue_remap[i][0] == cue) {
			cue = st->cue_remap[i][1];
			break;
		}
	}
	bool play = true;
	for (int i = 0; ch && i < ch->cue_chance_count; i++) {
		if (ch->cue_chance[i][0] == cue && ch->cue_chance[i][1] && (bust_rand(rng) % ch->cue_chance[i][1]) != 0) {
			play = false;
		}
	}
	for (int i = 0; ch && s->dview && i < ch->cue_dview_off_count; i++) {
		if (ch->cue_dview_off[i] == cue) {
			play = false;
		}
	}
	if (!audible) {
		return;
	}
	bool const ok = play && bust_sfx_play_cue(s->sfx, cue, side, BUST_CUE_ANY_SLOT, -1);
	if (bust_cue_debug) {
		bust_infof("clip cue 0x%x side %d clip %d: %s\n", cue, side, a->ev_clip, !play ? "skipped" : ok ? "played" : "no bank has it");
	}
}

/* anim_tick's clip sound events (0x80031b74): not while the player holds a clip (PF_HOLD_CLIP) outside the Dance View, the
 * stage's own replacements, the dancers' one-in-n and Dance View exceptions, then sfx_play with the side hint. */
static void play_clip_cues(bust_battle_setup *const s, bust_battle_state const *const b, int const side, bust_actor const *const a)
{
	u16 early[2 * BUST_ACTOR_CUES];
	bool owned;
	int const n = bust_early_cues_step(&s->early[side], b, side, s->sound_lead, early, BUST_ARRAY_LEN(early), &owned);
	if (!s->sfx || s->scene->dancers_hidden || (!a->cue_count && !n)) {
		return;
	}
	if ((b->ctx.ps[side].flags & BUST_PF_HOLD_CLIP) && !s->dview) {
		return;
	}
	for (int k = 0; k < n; k++) {
		clip_cue(s, b, side, a, early[k], &s->early_rng, true);
	}
	for (int k = 0; k < a->cue_count; k++) {
		clip_cue(s, b, side, a, a->cues[k], game_rng(s), !owned);
	}
}

/* The attacker's posed nodes for the attack module. `ahead`: the run-ahead frame (drawing between ticks), which reads a
 * point one game frame on. Under the smooth types the two dancers are posed a game frame on for it (`posed_ahead`,
 * pose_ghost), at the frame's first read of a body (`reach`: the ticks on it reads at): the point is the body's own
 * there. A companion, and any body when nothing is drawn between frames, is posed for this frame only: its point is
 * carried on by its own move over the last game frame (point_cache). */
typedef struct { bust_scene const *sc; int actor; bool companion; bool ahead; u32 frame; bool posed_ahead; u32 reach; } attack_body;

/* The two dancers posed `reach` ticks on, for a read of the look ahead (the look ahead's dancers, below). */
static void ghost_reach(u32 reach);

/* The points the effects read on the last two game frames, by dancer, node and offset (a flash at a hand, a prop's parent). */
typedef struct { bool used, has_prev; s8 actor; bool companion; s16 node; s16 v[3]; u32 frame; s32 now[3], prev[3]; } point_entry;
static point_entry point_cache[64];

static point_entry *point_find(attack_body const *const ab, int const node, s16 const v[3], bool const add)
{
	point_entry *free_e = NULL, *old = &point_cache[0];
	for (int i = 0; i < BUST_ARRAY_LEN(point_cache); i++) {
		point_entry *const e = &point_cache[i];
		if (!e->used) {
			if (!free_e) {
				free_e = e;
			}
			continue;
		}
		if (e->actor == ab->actor && e->companion == ab->companion && e->node == node && e->v[0] == v[0] && e->v[1] == v[1] && e->v[2] == v[2]) {
			return e;
		}
		if (e->frame < old->frame) {
			old = e;
		}
	}
	if (!add) {
		return NULL;
	}
	point_entry *const e = free_e ? free_e : old;
	*e = (point_entry){ true, false, (s8)ab->actor, ab->companion, (s16)node, { v[0], v[1], v[2] }, 0, { 0, 0, 0 }, { 0, 0, 0 } };
	return e;
}

static bool attack_body_to_view(void *const user, s32 const world[3], s32 out[3])
{
	attack_body const *const ab = (attack_body const *)user;
	vec3 v = mat_transform_point(ab->sc->cam.view, v3((f32)world[0], (f32)world[1], (f32)world[2]));
	out[0] = (s32)lroundf(v.x); out[1] = (s32)lroundf(v.y); out[2] = (s32)lroundf(v.z);
	return true;
}

static int attack_body_hand(void *const user, int const parent)
{
	attack_body const *const ab = (attack_body const *)user;
	if (ab->ahead) {
		ghost_reach(ab->reach);
	}
	if (ab->companion || ab->actor < 0 || ab->actor >= ab->sc->actor_count || parent < 0 || parent >= BUST_MAX_NODES) {
		return 0;
	}
	bust_actor const *const a = &ab->sc->actors[ab->actor];
	if (a->rig_on) {
		return a->rig[parent].child > 0 ? a->rig[parent].child : 0;   /* the slot's live first child */
	}
	return a->hand_alt[parent];
}

static bool attack_body_point(void *const user, int const node, s16 const v[3], s32 out[3])
{
	attack_body const *const ab = (attack_body const *)user;
	if (ab->ahead) {
		ghost_reach(ab->reach);
	}
	vec3 w;
	vec3 const mv = v3((f32)v[0], (f32)v[1], (f32)v[2]);
	if (ab->companion ? !bust_scene_companion_point(ab->sc, ab->actor, node, mv, &w) : !bust_scene_node_point(ab->sc, ab->actor, node, mv, &w)) {
		return false;
	}
	out[0] = (s32)lroundf(w.x); out[1] = (s32)lroundf(w.y); out[2] = (s32)lroundf(w.z);
	if (ab->frame) {
		point_entry *e = point_find(ab, node, v, !ab->ahead);
		if (!ab->ahead) {   /* the frame's own read: kept, and the one before it */
			e->has_prev = e->frame + 1 == ab->frame;
			if (e->has_prev) {
				memcpy(e->prev, e->now, sizeof e->prev);
			}
			memcpy(e->now, out, sizeof e->now);
			e->frame = ab->frame;
		} else if (!ab->posed_ahead && e && e->frame == ab->frame && e->has_prev) {   /* one frame on: as far again as it went */
			for (int k = 0; k < 3; k++) {
				out[k] = 2 * e->now[k] - e->prev[k];
			}
		}
	}
	return true;
}

/* The dancer's head node (CharStruct + 0x36f2, the dancer script's `head_nodes`). */
static int head_node(bust_battle_setup const *s, int side)
{
	bust_char_def const *const cd = bust_content_character(s->scene->actors[side].code);
	return cd && cd->head_nodes[0] ? cd->head_nodes[0] : 12;
}

/* A dancer's body for the attack module: its nodes, head, position, placement and PlayerState. */
/* The body's traits as an effect's target and a couple (data/dancers target, couple). */
static void body_traits(bust_attack_body *o, bust_char_def const *const cd)
{
	o->pair_shift = cd && cd->couple.on ? cd->couple.pair_shift : 0;
	o->beam_ground = cd && cd->target.beam_ground;
	o->squash_companion = cd && cd->target.squash_companion;
	o->companion_z = cd && cd->companion.on ? bust_char_scale(cd->companion.rig) : 0;
	o->prop_scale_add = cd ? cd->target.prop_scale_add : 0;
	o->squash_floor = cd ? cd->target.squash_floor : 0;
	for (int k = 0; k < 3; k++) {
		o->head_offset[k] = cd ? cd->target.head_offset[k] : 0;
	}
}

static bust_attack_body attack_body_of(bust_battle_setup const *s, bust_battle_state const *const b, int side, attack_body *const ab)
{
	ab->sc = s->scene;
	ab->actor = side;
	ab->companion = false;
	ab->ahead = false;
	ab->posed_ahead = false;
	ab->frame = 0;
	ab->reach = 0;
	bust_char_def const *const cd = bust_content_character(s->scene->actors[side].code);
	bust_attack_body o = { attack_body_point, attack_body_hand, attack_body_to_view, ab, head_node(s, side),
		cd && cd->head_nodes[1] ? cd->head_nodes[1] : 8,
		{ b->dancer[side].pos[0], b->dancer[side].pos[1], b->dancer[side].pos[2] },
		{ b->dancer[side].home[0], b->dancer[side].home[1], b->dancer[side].home[2] },
		b->ctx.ps[side].flags, b->ctx.ps[side].countdown, s->dancer_id[side], b->dancer[side].scale, 0, false, { 0, 0, 0 }, 0, false, 0, 0 };
	body_traits(&o, bust_content_character_id(s->dancer_id[side]));
	return o;
}

/* The companion of `side` for the attack module when it is out (drawn): its nodes, A_POS, home, scale and head nodes, and
 * its dancer's PlayerState. */
static bool attack_companion_of(bust_battle_setup const *const s, bust_battle_state const *const b, int const side, attack_body *const ab, bust_attack_body *const out)
{
	bust_scene const *const sc = s->scene;
	bust_actor const *const c = &sc->companion[side];
	bust_char_def const *const dd = bust_content_character(sc->actors[side].code);
	if (!c->mesh.node_count || sc->companion_hidden[side] || !dd || !dd->companion.on) {
		return false;
	}
	bust_char_def const *const rd = bust_content_character(c->code);
	ab->sc = sc; ab->actor = side; ab->companion = true; ab->ahead = false; ab->posed_ahead = false; ab->frame = 0; ab->reach = 0;
	memset(out, 0, sizeof *out);
	out->point = attack_body_point; out->hand = attack_body_hand; out->to_view = attack_body_to_view; out->user = ab;
	out->head = rd && rd->head_nodes[0] ? rd->head_nodes[0] : 12;
	out->chest = rd && rd->head_nodes[1] ? rd->head_nodes[1] : 8;
	bust_battle_dancer const *const d = &b->dancer[side];
	if (dd->companion.mode == BUST_COMPANION_FOLLOW) {
		for (int k = 0; k < 3; k++) {
			out->pos[k] = s->comp_pos[side][k]; out->home[k] = s->comp_home[side][k];
		}
	} else {
		s32 xoff = side ? dd->companion.offset : -dd->companion.offset;
		xoff >>= dancer_shift(b, side);
		for (int k = 0; k < 3; k++) {
			out->pos[k] = d->pos[k]; out->home[k] = d->home[k];
		}
		out->pos[0] += xoff; out->home[0] += xoff;
	}
	out->flags = b->ctx.ps[side].flags;
	out->countdown = b->ctx.ps[side].countdown;
	out->dancer = rd ? rd->id : -1;
	out->scale = bust_char_scale(c->code);
	body_traits(out, rd ? bust_content_character_id(rd->id) : NULL);
	return true;
}

/* anim_tick's type-0x10 clip events (0x80031d98): char_event_b with the clip's ticks left, not in practice or the Dance
 * View (play modes 3 / 4); the attack module starts the dancer's effect. */
static void start_attacks(bust_battle_setup *const s, bust_battle_state const *b, int const side, bust_actor const *const a)
{
	if (!a->attack_count || b->practice || s->dview || s->scene->dancers_hidden) {
		return;
	}
	int const tgt = b->ctx.self_attack ? side : side ^ 1;   /* the SELF ATTACK goof aims the effect at its own dancer */
	bust_battle_dancer const *const d = &b->dancer[side], *const o = &b->dancer[tgt];
	attack_body ab, ao;
	bust_attack_body const body = attack_body_of(s, b, side, &ab), otherb = attack_body_of(s, b, tgt, &ao);
	for (int k = 0; k < a->attack_count; k++) {
		/* the ticks left at the game frame that runs the event (its even tick: a frame crossed on the odd tick is the next
		 * frame's in the original, whose events run once a game frame); HAM's prop takes its lift rate from it */
		s32 const left = (s32)(d->start_tick + d->length) - (s32)((b->clock.tick + 1u) & ~1u);
		attack_body ac;
		s->attack[side].other2_on = attack_companion_of(s, b, tgt, &ac, &s->attack[side].other2);
		int const cue = bust_attack_event(&s->attack[side], &s->attack_art[side], a->attacks[k], left > 0 ? left : 1, d->pos, o->pos,
			o->scale ? o->scale : 132, small_world(b), &body, &otherb, game_rng(s));
		if (cue >= 0 && s->sfx) {
			bust_sfx_play_cue(s->sfx, (u16)cue, BUST_SFX_SIDE_ANY, BUST_CUE_ANY_SLOT, -1);
		}
		for (int v = 0; v < s->attack[side].voice_op_count && s->voice_ctl; v++) {
			s->voice_ctl(s->voice_user, s->attack[side].voice_ops[v].slot, s->attack[side].voice_ops[v].vol_l, s->attack[side].voice_ops[v].vol_r);
		}
		s->attack[side].voice_op_count = 0;
	}
}

bool bust_setup_attack_event(bust_battle_setup *const s, bust_battle_state const *b, int const side, int const arg, s32 const timer)
{
	if (side < 0 || side > 1 || !s->attack[side].scripted) {
		return false;
	}
	int const tgt = b->ctx.self_attack ? side : side ^ 1;
	attack_body ab, ao, ac;
	bust_attack_body body = attack_body_of(s, b, side, &ab), otherb = attack_body_of(s, b, tgt, &ao);
	s->attack[side].other2_on = attack_companion_of(s, b, tgt, &ac, &s->attack[side].other2);
	bust_battle_dancer const *const d = &b->dancer[side], *o = &b->dancer[tgt];
	bust_attack_event(&s->attack[side], &s->attack_art[side], arg, timer > 0 ? timer : 1, d->pos, o->pos, o->scale ? o->scale : 132,
		small_world(b), &body, &otherb, game_rng(s));
	return true;
}

/* Where the picture has dancer `i` standing `k` ticks on (`between`: on the walk from the last A_POS step to this one;
 * drawn on the ticks, that rule's place), as the scene's place of it; false when its clip is not the round's (left). */
static bool stand_ghost(bust_battle_setup *const s, bust_battle_state const *const b, int const i, bool const between, u32 const k)
{
	bust_scene *const sc = s->scene;
	bust_actor const *const a = &sc->actors[i];
	bust_battle_dancer const *const d = &b->dancer[i];
	if (a->clip < 0 || a->clip >= a->anim.clip_count || a->clip != b->dancer[i].clip) {
		return false;
	}
	sc->dancer_pos[i] = v3((f32)d->pos[0], (f32)d->pos[1], (f32)d->pos[2]);
	if (d->placed && b->clock.tick - d->pos_tick < 2u) {
		/* drawn on the ticks a step is half-way on its own tick and whole on the next (pose_actors) */
		f32 const w = between ? ((f32)(b->clock.tick - d->pos_tick) + (f32)k) * 0.5f : b->clock.tick + k == d->pos_tick + 1u ? 1.0f : 1.5f;
		sc->dancer_pos[i] = v3((f32)d->pos_prev[0] + (f32)(d->pos[0] - d->pos_prev[0]) * w,
			(f32)d->pos_prev[1] + (f32)(d->pos[1] - d->pos_prev[1]) * w, (f32)d->pos_prev[2] + (f32)(d->pos[2] - d->pos_prev[2]) * w);
	}
	sc->dancer_pos[i] = v3_add(sc->dancer_pos[i], s->dancer_offset[i]);
	return true;
}

/* A dancer posed `k` ticks on, for the attacks' look ahead (called for each tick in turn: under a crossfade a tick's
 * output is blended from the one before, as the picture's poses are): the clip's sample there, standing where the
 * picture has the body then (stand_ghost). Nothing a pose sets off (cues, attacks, hand commands) runs, and the caller
 * puts the dancer back. */
static void pose_ghost(bust_battle_setup *const s, bust_battle_state const *b, int i, bool const between, u32 k)
{
	bust_scene *const sc = s->scene;
	bust_actor *const a = &sc->actors[i];
	bust_battle_dancer const *const d = &b->dancer[i];
	if (!stand_ghost(s, b, i, between, k)) {
		return;
	}
	sc->player_pos[i] = v3((f32)d->xform_t[0], (f32)d->xform_t[1], (f32)d->xform_t[2]);
	a->place = bust_scene_placement(sc, i);
	int clip, f0, f1, blend;
	f32 frac;
	bust_battle_dancer_pose_ahead(b, i, k, &clip, &f0, &f1, &frac, &blend);
	a->blend_tick = b->clock.tick + k;
	a->draw_sub = 0.0f;
	bust_actor_apply_pose(a, a->clip, f0, f1, frac, blend);
	mat4 const w = mat_mul(bust_scene_placement(sc, i), a->pose[0]);
	sc->player_pos[i].x += sc->dancer_pos[i].x - w.m[0][3];
	sc->player_pos[i].y += sc->dancer_pos[i].y - a->ground_drop - w.m[1][3];
	sc->player_pos[i].z += sc->dancer_pos[i].z - w.m[2][3];
	a->place = bust_scene_placement(sc, i);
}

/* An attack's frame `dt` ticks on, on the copy `dst`: its own state and generator, no cue, nothing steered. `ghost`: the
 * dancers are posed there (pose_ghost). */
static void attack_ahead(bust_battle_setup *const s, bust_battle_state const *b, int p, bust_attack *dst, int dt, bool const ghost)
{
	attack_body ab, ao, acp;
	int const tgt = b->ctx.self_attack ? p : p ^ 1;
	bust_attack_body body = attack_body_of(s, b, p, &ab), other = attack_body_of(s, b, tgt, &ao);
	bust_rng rng = *game_rng(s);
	*dst = s->attack[p];
	BUST_SECT("ahead copy", bust_effect_copy(dst, &s->attack[p]));   /* its own state: the copy steps, the effect does not */
	dst->other2_on = attack_companion_of(s, b, tgt, &acp, &dst->other2);
	ab.frame = ao.frame = acp.frame = (s->attack_tick >> 1) + 1;
	ab.ahead = ao.ahead = acp.ahead = true;
	ab.posed_ahead = ao.posed_ahead = ghost;
	ab.reach = ao.reach = acp.reach = (u32)dt;
	BUST_SECT("ahead run", bust_attack_frame(dst, dt, &rng, small_world(b), &body, &other));
}

/* A dancer's state as posing changes it (the record but its meshes and clips, which a pose reads alone), kept in
 * ACTOR_POSE_BYTES and put back. */
static void actor_pose_keep(u8 *const dst, bust_actor const *const src)
{
	memcpy(dst, src, ACTOR_M0);
	memcpy(dst + ACTOR_M0, (char const *)src + ACTOR_M1, ACTOR_P0 - ACTOR_M1);
	memcpy(dst + ACTOR_M0 + (ACTOR_P0 - ACTOR_M1), (char const *)src + ACTOR_P1, sizeof *src - ACTOR_P1);
}

static void actor_pose_back(bust_actor *const dst, u8 const *const src)
{
	memcpy(dst, src, ACTOR_M0);
	memcpy((char *)dst + ACTOR_M1, src + ACTOR_M0, ACTOR_P0 - ACTOR_M1);
	memcpy((char *)dst + ACTOR_P1, src + ACTOR_M0 + (ACTOR_P0 - ACTOR_M1), sizeof *dst - ACTOR_P1);
}

/* The look ahead's dancers: each stands where the picture has it that far on (the place a script's ctx reads), and is
 * posed there, tick by tick, when a frame of the look ahead first reads a body (a flash at a hand, a held prop's
 * parent); both are put back at its end. An effect that reads no body (a shimmer down the screen, a rain) costs no
 * pose, nor the two dancers' keeping. `k`: the ticks on they are posed at; 0: as the tick left them. */
static struct {
	bust_battle_setup *s;
	bust_battle_state const *b;
	bool on, between;
	u32 k;
	vec3 player[2], dancer[2];
} g_ghost;
static u8 g_ghost_keep[2][ACTOR_POSE_BYTES];

static void ghost_begin(bust_battle_setup *const s, bust_battle_state const *const b, bool const on, bool const between)
{
	g_ghost.s = s;
	g_ghost.b = b;
	g_ghost.on = on;
	g_ghost.between = between;
	g_ghost.k = 0;
	for (int i = 0; on && i < 2; i++) {
		g_ghost.dancer[i] = s->scene->dancer_pos[i];
	}
}

static void ghost_reach(u32 const reach)
{
	if (!g_ghost.on || g_ghost.k >= reach) {
		return;
	}
	bust_scene *const sc = g_ghost.s->scene;
	for (int i = 0; !g_ghost.k && i < 2; i++) {
		actor_pose_keep(g_ghost_keep[i], &sc->actors[i]);
		g_ghost.player[i] = sc->player_pos[i];
	}
	while (g_ghost.k < reach) {
		g_ghost.k++;
		for (int i = 0; i < 2; i++) {
			BUST_SECT("ahead pose", pose_ghost(g_ghost.s, g_ghost.b, i, g_ghost.between, g_ghost.k));
		}
	}
}

static void ghost_end(void)
{
	bust_scene *const sc = g_ghost.s->scene;
	for (int i = 0; g_ghost.on && i < 2; i++) {
		if (g_ghost.k) {
			actor_pose_back(&sc->actors[i], g_ghost_keep[i]);
			sc->player_pos[i] = g_ghost.player[i];
		}
		sc->dancer_pos[i] = g_ghost.dancer[i];
	}
	g_ghost.on = false;
	g_ghost.k = 0;
}

/* The attacks' look ahead, on copies (drawing between frames). Drawn between ticks it is the next game frame, two ticks
 * on (attack_next), with the tick between them (attack_mid): a draw walks this frame's pieces to the middle one's
 * places, then to the next frame's. Drawn on the ticks (the smooth types) it is the frame's second tick, shown there as
 * it is. A straight walk between two game frames leaves a fast hand by up to 4 pixels in the middle and comes back, once
 * a game frame. Under the smooth types the dancers are posed that far on for the reads (ghost_reach) and put back. */
static void attacks_ahead(bust_battle_setup *const s, bust_battle_state const *b, bool const between)
{
	bust_scene *const sc = s->scene;
	bool any = false;
	for (int p = 0; p < 2; p++) {
		s->attack_next_ok[p] = bust_attack_active(&s->attack[p]);
		s->attack_mid_ok[p] = false;
		any = any || s->attack_next_ok[p];
	}
	s->attack_frame_tick = s->attack_tick;
	u32 const span = between || !sc->smooth_props ? 2 : 1;
	s->attack_ahead_span = (int)span;
	if (!any) {
		return;
	}
	bool const posed = sc->smooth_props && sc->actor_count >= 2;
	ghost_begin(s, b, posed, between);
	for (u32 k = 1; k <= span; k++) {
		for (int i = 0; posed && i < 2; i++) {
			stand_ghost(s, b, i, between, k);
		}
		for (int p = 0; p < 2; p++) {
			if (!s->attack_next_ok[p]) {
				continue;
			}
			if (k == span) {
				BUST_SECT("ahead frame", attack_ahead(s, b, p, &s->attack_next[p], (int)span, posed));
			} else if (posed) {
				BUST_SECT("ahead frame", attack_ahead(s, b, p, &s->attack_mid[p], (int)k, posed)); s->attack_mid_ok[p] = true;
			}
		}
	}
	ghost_end();
}

/* The attack effects' per-frame functions, once per game frame (2 ticks); frozen while the pause hides the dancers.
 * `between`: the picture is drawn between ticks (the look ahead's placement, pose_ghost). */
static void step_attacks(bust_battle_setup *const s, bust_battle_state const *b, bool const between)
{
	u32 const now = b->clock.tick & ~1u;
	/* the gate's pulses last a tick, kept for the next game frame; taken once a tick, as the original reads the word once a
	 * game frame: posed again on the same tick (a pass that runs no tick, a draw between ticks), a pulse the frame just took
	 * would reach the next frame too, and only where a pass did not end on the tick (a round would depend on the draw rate) */
	if (s->gate_tick != b->clock.tick) {
		s->attack_gate |= b->ctx.gate; s->gate_tick = b->clock.tick;
	}
	if (s->scene->dancers_hidden || s->attack_tick > now) {
		s->attack_tick = now; return;
	}
	for (int n = 0; s->attack_tick < now && n < 64; n++) {
		s->attack_tick += 2;
		for (int p = 0; p < 2; p++) {
			/* the per-frame's blinkers, each a loop of dt (2) ticks with its own rand(); the second only where the dancer has
			 * its commands (SYOW 0x801dc26c: 0x6b..0x6d) */
			bust_char_def const *const bc = bust_content_character(s->scene->actors[p].code);
			bool second = false;
			for (int k = 0; bc && k < bc->blink_count; k++) {
				second = second || bc->blinks[k].cmd >= 0x6b;
			}
			for (int k = 0; k < 2; k++) {
				blink_tick(s, p, 0, (bust_rand(game_rng(s)) & 0xff) == 0);
			}
			for (int k = 0; second && k < 2; k++) {
				blink_tick(s, p, 1, (bust_rand(game_rng(s)) & 0xff) == 0);
			}
			for (int k = 0; bc && k < bc->frame_rands; k++) {
				(void)bust_rand(game_rng(s));   /* the per-frame's draws after them */
			}
		}
		for (int p = 0; p < 2; p++) {
			attack_body ab, ao;
			int const tgt = b->ctx.self_attack ? p : p ^ 1;
			bust_attack_body const body = attack_body_of(s, b, p, &ab), other = attack_body_of(s, b, tgt, &ao);
			s->attack[p].gate = s->attack_gate;
			attack_body acp;
			s->attack[p].other2_on = attack_companion_of(s, b, tgt, &acp, &s->attack[p].other2);
			ab.frame = ao.frame = (s->attack_tick >> 1) + 1;   /* the game frame (never 0: 0 reads no cache) */
			BUST_SECT("attack frame", bust_attack_frame(&s->attack[p], 2, game_rng(s), small_world(b), &body, &other));
			for (int k = 0; k < s->attack[p].cue_count && s->sfx; k++) {
				bust_sfx_play_cue(s->sfx, (u16)s->attack[p].cues[k], BUST_SFX_SIDE_ANY, s->attack[p].cue_slots[k], -1);
			}
			bust_actor *const pa = &s->scene->actors[p];
			pa->prop_on = s->attack[p].prop_on;
			memcpy(pa->prop_pos, s->attack[p].prop_pos, sizeof pa->prop_pos);
			memcpy(pa->prop_scale, s->attack[p].prop_scale, sizeof pa->prop_scale);
			memcpy(pa->prop_rot, s->attack[p].prop_rot, sizeof pa->prop_rot);
			pa->prop2_on = s->attack[p].prop2_on;
			memcpy(pa->prop2_pos, s->attack[p].prop2_pos, sizeof pa->prop2_pos);
			memcpy(pa->prop2_scale, s->attack[p].prop2_scale, sizeof pa->prop2_scale);
			if (s->attack[p].other_deformed && (p ^ 1) < s->scene->actor_count) {
				bust_actor *const oa = &s->scene->actors[p ^ 1];
				oa->deformed = true;
				oa->scale_z = s->attack[p].other_z;
				oa->squash = s->attack[p].other_squash;
				if (s->battle) {
					bust_battle_set_scale_z(s->battle, p ^ 1, s->attack[p].other_z, p < (p ^ 1));   /* its root motion's z too */
				}
			}
			if (s->attack[p].other2_deformed && (p ^ 1) < BUST_MAX_PLAYERS && s->scene->companion[p ^ 1].mesh.node_count) {
				bust_actor *const oc = &s->scene->companion[p ^ 1];
				oc->deformed = true;
				oc->scale_z = s->attack[p].other2_z;
				oc->squash = s->attack[p].other2_squash;
			}
			if (s->attack[p].pin[0] && s->battle) {   /* the other dancer's steering (DancerCtrl + 0x34) */
				bust_battle_dancer *const od = &s->battle->dancer[p ^ 1];
				od->follow_radius = s->attack[p].pin[0] == 1 ? 0x7fffffff : od->follow_radius2;
			}
			if (s->attack[p].pin[1]) {
				s->comp_pinned[p ^ 1] = s->attack[p].pin[1] == 1;
			}
			for (int k = 0; k < s->attack[p].voice_op_count && s->voice_ctl; k++) {
				s->voice_ctl(s->voice_user, s->attack[p].voice_ops[k].slot, s->attack[p].voice_ops[k].vol_l, s->attack[p].voice_ops[k].vol_r);
			}
		}
		BUST_SECT("attacks ahead", attacks_ahead(s, b, between));
		s->attack_gate = 0;
	}
	s->attack_tick = now;
}

/* A carried companion's release (SYOW 0x801daf48): its command with the dancer's combo high enough, not in the Dance View. */
static void companion_release(bust_battle_setup *const s, bust_battle_state const *b, int const side, u32 const cmd)
{
	bust_scene *const sc = s->scene;
	bust_char_def const *const cd = bust_content_character(sc->actors[side].code);
	if (!cd || !cd->companion.carried || !sc->companion_hidden[side] || cmd != cd->companion.release_cmd) {
		return;
	}
	if (s->dview || b->ctx.ps[side].combo < cd->companion.release_combo) {
		return;
	}
	sc->companion_hidden[side] = false;
	bust_actor_rig_command(&sc->actors[side], cd->companion.release_rig);
	bust_shadow_apply(sc->actors[side].code, cd->companion.release_rig, sc->actors[side].shadow_list);   /* the hook's stores to +0x36d2 */
	vec3 w;
	if (bust_scene_node_point(sc, side, cd->companion.release_node, v3(0, 0, 0), &w)) {
		s->comp_xform[side][0] = (s32)lroundf(w.x); s->comp_xform[side][1] = (s32)lroundf(w.y); s->comp_xform[side][2] = (s32)lroundf(w.z);
		for (int k = 0; k < 3; k++) {
			s->comp_pos[side][k] = s->comp_xform[side][k];
		}
	}
	s->comp_placed[side] = false;
	s->comp_sliding[side] = true;
	s->comp_slide_count[side] = 0;
	if (s->sfx && cd->companion.release_cue > 0) {
		bust_sfx_play_cue(s->sfx, (u16)cd->companion.release_cue, BUST_SFX_SIDE_ANY, BUST_CUE_ANY_SLOT, -1);
	}
}

/* The companion of side `side` after its dancer's pose (dancer_cmd 0x80030160, data/dancers):
 * FOLLOW (SYOW's pet) samples the dancer's clip at the same frame through its own node map and walks its own placement:
 * the clip's root x the companion's scale / 256 added to A_XFORM_T, rebased on a new clip or a wrap, steered home past
 * 0x1e0 (dancer_ctrl_tick 0x800319c8 / follow_steer 0x80031714); its hand commands are not run (the EXE would call the
 * table entry of dancer 12 inside the dancer's overlay).
 * MIRROR (KAPO's partner) takes the dancer's posed tree and swapped parts, `offset` to the side (left for player 1, / 8
 * on stage 11); on the pair clip it is turned by +/-`pair_turn` (its own controller then plays the same clip at the same
 * frame, so the pose is the same). */
/* A jump of the companion's placement past this many units in a tick is a cut, not drawn between (its respawn, a rebase) */
#define COMP_CUT_DIST 2000.0f

/* The companion's placement as drawn: on the PS1 types the tick's; on the smooth types the average of its last two ticks'
 * (the drop steps once a game frame, the root once a tick: the average moves evenly), drawn between ticks from the
 * average before to this one at the drawn time `sub` (continuous across ticks, a tick and a half late; the dancers' body
 * is a tick late, STAGES.md "Smooth stage motion"). */
static void companion_drawn_place(bust_battle_setup *const s, int const side, f32 sub)
{
	bust_scene *const sc = s->scene;
	if (!sc->smooth_props || !s->comp_hist[side]) {
		return;
	}
	f32 const *const a = s->comp_avg_prev[side], *c = s->comp_avg[side];
	sc->companion_pos[side] = v3(a[0] + (c[0] - a[0]) * sub, a[1] + (c[1] - a[1]) * sub, a[2] + (c[2] - a[2]) * sub);
}

/* A new tick's placement into the history (comp_last, comp_avg, comp_avg_prev); a gap or a jump starts it over. */
static void companion_history(bust_battle_setup *const s, int const side, u32 const tick, s32 const p[3], bool const restart)
{
	f32 *const last = s->comp_last[side], *const avg = s->comp_avg[side], *const prev = s->comp_avg_prev[side];
	f32 d2 = 0.0f;
	for (int k = 0; k < 3; k++) {
		d2 += ((f32)p[k] - last[k]) * ((f32)p[k] - last[k]);
	}
	if (restart || !s->comp_hist[side] || tick != s->comp_tick[side] + 1u || d2 > COMP_CUT_DIST * COMP_CUT_DIST) {
		for (int k = 0; k < 3; k++) {
			last[k] = avg[k] = prev[k] = (f32)p[k];
		}
		s->comp_hist[side] = true;
		return;
	}
	for (int k = 0; k < 3; k++) {
		prev[k] = avg[k];
		avg[k] = (last[k] + (f32)p[k]) * 0.5f;
		last[k] = (f32)p[k];
	}
}

static void pose_companion(bust_battle_setup *const s, bust_battle_state const *b, int side, int const clip, int const f0, int const f1, f32 const frac, int const blend,
	f32 sub, int dclip, int d0, int d1, f32 dfrac)
{
	bust_scene *const sc = s->scene;
	bust_actor *c = &sc->companion[side], *const a = &sc->actors[side];
	bust_char_def const *const cd = bust_content_character(a->code);
	if (!c->mesh.node_count || !cd || !cd->companion.on) {
		return;
	}
	if (cd->companion.mode == BUST_COMPANION_MIRROR) {
		int n = c->mesh.node_count < a->mesh.node_count ? c->mesh.node_count : a->mesh.node_count;
		for (int k = 0; k < n; k++) {
			c->pose[k] = a->pose[k]; c->rot_out[k] = a->rot_out[k];
		}
		for (int k = n; k < c->mesh.node_count; k++) {
			c->pose[k] = c->mesh.nodes[k].world; c->rot_out[k] = c->mesh.nodes[k].world;
		}
		c->posed = a->posed;
		c->rot_valid = a->rot_valid;   /* its lights: the light matrices are built from the node rotations (KAPO's partner) */
		memcpy(c->hand_alt, a->hand_alt, sizeof c->hand_alt);
		s32 xoff = side ? cd->companion.offset : -cd->companion.offset;
		xoff >>= dancer_shift(b, side);
		sc->companion_pos[side] = v3(sc->player_pos[side].x + (f32)xoff, sc->player_pos[side].y, sc->player_pos[side].z);
		f32 const turn = clip == cd->companion.pair_clip ? (f32)(side ? -cd->companion.pair_turn : cd->companion.pair_turn) * 360.0f / 4096.0f : 0.0f;
		sc->companion_yaw[side] = sc->player_yaw[side] + turn;
		return;
	}
	/* FOLLOW */
	if (sc->companion_hidden[side] || clip < 0 || clip >= c->anim.clip_count) {
		return;
	}
	c->blend_clock = true;
	c->blend_per_tick = s->scene->smooth_props;
	c->blend_tick = b->clock.tick;
	/* the dancer's clip at the drawn time, as the dancer's own (pose_actors) */
	if (sub > 0.0f && dclip == clip) {
		c->draw_sub = sub; c->draw_f0 = d0; c->draw_f1 = d1; c->draw_frac = dfrac;
	} else if (sub <= 0.0f) {
		c->draw_sub = 0.0f;
	}
	bust_actor_apply_pose(c, clip, f0, f1, frac, blend);
	memset(c->hand_alt, 0, sizeof c->hand_alt);
	c->cue_count = c->attack_count = c->hand_cmd_count = 0;
	bust_battle_dancer const *const d = &b->dancer[side];
	bust_clip const *const cl = &c->anim.clips[clip];
	if (s->comp_placed[side] && s->comp_tick[side] == b->clock.tick) {   /* the placement steps once a tick */
		companion_drawn_place(s, side, sub);
		return;
	}
	bool const was_placed = s->comp_placed[side];
	if (d->links != s->comp_links[side]) {   /* ids 0xa0 / 0xa1: A_POS = the dancer's + (the homes' difference) in x, z */
		s->comp_links[side] = d->links;
		if (!s->dview && !b->practice) {
			s->comp_pos[side][0] = d->pos[0] + (s->comp_home[side][0] - d->home[0]);
			s->comp_pos[side][2] = d->pos[2] + (s->comp_home[side][2] - d->home[2]);
			s->comp_placed[side] = false;   /* the pose restarts (A_POSE_VALID 0): rebased below */
		}
	}
	u32 const rate = cl->rate ? cl->rate : 1;
	int const kf = bust_battle_dancer_keyframe(b, side);
	s32 r[3] = { 0, 0, 0 }, rw[3];
	if (cl->keyframes) {
		bust_anim_root(cl, (int)(((u32)kf + rate - 1) / rate), r);
	}
	int const scale = bust_char_scale(c->code);
	for (int k = 0; k < 3; k++) {
		rw[k] = (r[k] * scale) >> 8;
	}
	bool const restart = !s->comp_placed[side] || d->start_tick != s->comp_root_start[side];
	if (restart || bust_clip_wrapped(cl, (u32)s->comp_root_kf[side], (u32)kf)) {
		s->comp_xform[side][0] = s->comp_pos[side][0] - rw[0];
		s->comp_xform[side][2] = s->comp_pos[side][2] - rw[2];
	}
	s->comp_placed[side] = true;
	s->comp_root_start[side] = d->start_tick;
	s->comp_root_kf[side] = kf;
	s32 const radius = 0x1e0 / bust_battle_dancer_div(b, side);
	s32 const dx = s->comp_home[side][0] - s->comp_pos[side][0], dz = s->comp_home[side][2] - s->comp_pos[side][2];
	if (!s->comp_pinned[side] && (f64)dx * dx + (f64)dz * dz > (f64)radius * radius) {
		s->comp_xform[side][0] -= (s->comp_pos[side][0] - s->comp_home[side][0]) >> 5;
		s->comp_xform[side][2] -= (s->comp_pos[side][2] - s->comp_home[side][2]) >> 5;
	}
	if (s->comp_sliding[side] && !(b->clock.tick & 1)) {   /* the drop, once a game frame (dt 2): SYOW 0x801dd020 */
		s32 k = bust_battle_dancer_div(b, side), dt = 2;
		if (s->comp_home[side][1] < s->comp_xform[side][1]) {
			s->comp_xform[side][1] -= (s->comp_slide_count[side] - cd->companion.slide_lift) * dt / k;
			if (s->comp_xform[side][1] < s->comp_home[side][1]) {
				s->comp_xform[side][1] = s->comp_home[side][1];
			}
			s->comp_xform[side][0] += (side ? 1 : -1) * cd->companion.slide_x * dt / k;
			s->comp_slide_count[side] += dt;
		} else {
			s->comp_sliding[side] = false;
		}
	}
	for (int k = 0; k < 3; k++) {
		s->comp_pos[side][k] = s->comp_xform[side][k] + rw[k];
	}
	sc->companion_pos[side] = v3((f32)s->comp_xform[side][0], (f32)s->comp_xform[side][1], (f32)s->comp_xform[side][2]);
	sc->companion_yaw[side] = sc->player_yaw[side];
	companion_history(s, side, b->clock.tick, s->comp_xform[side], !was_placed || restart);
	s->comp_tick[side] = b->clock.tick;
	companion_drawn_place(s, side, sub);
}

bool bust_setup_head_point(bust_battle_setup const *const s, int side, s32 out[3])
{
	/* the head node's translation plus twice its matrix's column 1 (fx_orbit 0x8001a964): ApplyMatrix of (0, 0x2000, 0) */
	vec3 w;
	if (side < 0 || side >= 2 || side >= s->scene->actor_count || s->scene->actor_hidden[side]) {
		return false;
	}
	if (!bust_scene_node_point(s->scene, side, head_node(s, side), v3(0.0f, 8192.0f, 0.0f), &w)) {
		return false;
	}
	out[0] = (s32)lroundf(w.x); out[1] = (s32)lroundf(w.y); out[2] = (s32)lroundf(w.z);
	return true;
}

/* How far a draw is from the attacks' game frame toward the look ahead's (0..1): drawn between ticks, the draw's place in
 * the game frame's two ticks; drawn on the ticks under the smooth types, the frame's second tick shows the look ahead's
 * frame, which is that tick's (a flash kept on the frame's place for both ticks steps at half the hand's rate, 5 pixels
 * back and forth on HIRO's). */
static f32 attack_blend(bust_battle_setup const *const s, bust_battle_state const *b)
{
	if (!(b->render_sub > 0.0f) && !s->scene->smooth_props) {
		return 0.0f;
	}
	f32 const w = ((f32)(b->clock.tick - s->attack_frame_tick) + b->render_sub) / (f32)(s->attack_ahead_span > 0 ? s->attack_ahead_span : 2);
	return w < 0.0f ? 0.0f : w > 1.0f ? 1.0f : w;
}

/* The held props as drawn: this frame's (step_attacks), or between ticks toward the next frame's (run ahead) while the
 * prop is on in both. */
static void blend_props(bust_battle_setup *const s, bust_battle_state const *b)
{
	f32 const w = attack_blend(s, b);
	for (int p = 0; p < 2 && p < s->scene->actor_count; p++) {
		bust_actor *const pa = &s->scene->actors[p];
		/* the two frames the draw is between (through the look ahead's middle tick when there is one), and its place */
		bust_attack const *c = &s->attack[p], *n = &s->attack_next[p];
		f32 u = w;
		if (s->attack_mid_ok[p] && s->attack_mid[p].prop_on == c->prop_on && s->attack_mid[p].prop2_on == c->prop2_on) {
			if (w < 0.5f) {
				n = &s->attack_mid[p]; u = w * 2.0f;
			} else {
				c = &s->attack_mid[p]; u = w * 2.0f - 1.0f;
			}
		}
		bool const on = w > 0.0f && s->attack_next_ok[p];
		for (int k = 0; k < 3; k++) {
			pa->prop_pos[k] = c->prop_pos[k]; pa->prop_scale[k] = c->prop_scale[k]; pa->prop_rot[k] = c->prop_rot[k];
			pa->prop2_pos[k] = c->prop2_pos[k]; pa->prop2_scale[k] = c->prop2_scale[k];
			if (on && c->prop_on && n->prop_on) {
				pa->prop_pos[k] += (s32)lroundf((f32)(n->prop_pos[k] - c->prop_pos[k]) * u);
				pa->prop_scale[k] += (s32)lroundf((f32)(n->prop_scale[k] - c->prop_scale[k]) * u);
				s32 const d = ((s32)n->prop_rot[k] - (s32)c->prop_rot[k] + 2048) % 4096;   /* the short way round */
				pa->prop_rot[k] = (s16)(c->prop_rot[k] + (s32)lroundf((f32)((d < 0 ? d + 4096 : d) - 2048) * u));
			}
			if (on && c->prop2_on && n->prop2_on) {
				pa->prop2_pos[k] += (s32)lroundf((f32)(n->prop2_pos[k] - c->prop2_pos[k]) * u);
				pa->prop2_scale[k] += (s32)lroundf((f32)(n->prop2_scale[k] - c->prop2_scale[k]) * u);
			}
		}
	}
}

static void pose_actors(bust_battle_setup *s, bust_battle_state const *b, f32 at, bool between);

void bust_setup_pose_dancers(bust_battle_setup *s, bust_battle_state const *b)
{
	bust_scene const *const sc = s->scene;
	if (b->render_sub > 0.0f || sc->smooth_props) {
		blend_props(s, b);
	}
	f32 const sub = sc->smooth_props ? b->render_sub : 0.0f;   /* drawn between ticks (battle.h render_sub) */
	/* What a tick steps reads the bodies on the tick, not at the drawn time: the attacks' game frame (a hand, a node's
	 * point), the dangling pieces' step and the crossfade's base. Drawn between ticks, a tick's first pose is therefore on
	 * the tick, then again at the drawn time for the picture: posed at the first draw's moment, they would follow the
	 * machine's draw times. */
	bool const tick_due = sub > 0.0f && s->tick_posed != b->clock.tick;
	if (sub <= 0.0f || tick_due) {
		s->tick_posed = b->clock.tick;
	}
	/* drawn between ticks, a pose on the tick (the loop poses every tick a pass runs at render_sub 0) is the between mode's
	 * at 0: taken for an on-ticks draw, the attacks' look ahead spans one tick, and a prop walks in a frame's first tick and
	 * stands through its second */
	bool const between = sub > 0.0f || (s->draws_between && sc->smooth_props);
	BUST_SECT("pose actors", pose_actors(s, b, tick_due ? 0.0f : sub, between));
	BUST_SECT("attacks' frame", step_attacks(s, b, between));
	if (tick_due) {
		pose_actors(s, b, sub, true);
	}
}

/* The dancers posed at the tick plus `at`, their clip events acting (each pose reports the frames it newly crossed).
 * `between`: the picture is drawn between ticks, so the placement is that walk's (at 0, its start: what the attacks' frame
 * reads then stands on the body the draws that follow show; the on-tick rule's half step would put a flash half an A_POS
 * step ahead of its hand for the whole game frame). */
static void pose_actors(bust_battle_setup *s, bust_battle_state const *b, f32 at, bool const between)
{
	bust_scene *const sc = s->scene;
	for (int i = 0; i < sc->actor_count && i < BUST_MAX_PLAYERS; i++) {
		bust_actor *const a = &sc->actors[i];
		int clip, f0, f1, blend;
		f32 frac;
		bust_battle_dancer_pose(b, i, &clip, &f0, &f1, &frac, &blend);
		int dclip = clip, d0 = f0, d1 = f1, dbl = blend;
		f32 dfrac = frac;
		f32 const sub = at;
		if (sub > 0.0f) {
			bust_battle_dancer_pose_at(b, i, sub, &dclip, &d0, &d1, &dfrac, &dbl);
		}
		if (i < 2) {
			bust_battle_dancer const *const d = &b->dancer[i];
			sc->player_pos[i] = v3((f32)d->xform_t[0], (f32)d->xform_t[1], (f32)d->xform_t[2]);
			sc->dancer_pos[i] = v3((f32)d->pos[0], (f32)d->pos[1], (f32)d->pos[2]);
			/* A_POS steps once a game frame (step_placement); the smooth presets draw the body half-way on the step's tick
			 * and whole on the next, so it moves at the limbs' 50 Hz a tick late (bodies pinned to A_POS
			 * would move at half rate) */
			if (sc->smooth_props && d->placed && b->clock.tick - d->pos_tick < 2u) {
				/* drawn on ticks: half-way on the step's tick, whole on the next; drawn between ticks: from the step's start
				 * to its end over the two ticks after it (A_POS steps on the even ticks only, so the walk is continuous) */
				f32 w = between ? ((f32)(b->clock.tick - d->pos_tick) + sub) * 0.5f : b->clock.tick == d->pos_tick ? 0.5f : 1.0f;
				sc->dancer_pos[i] = v3((f32)d->pos_prev[0] + (f32)(d->pos[0] - d->pos_prev[0]) * w,
					(f32)d->pos_prev[1] + (f32)(d->pos[1] - d->pos_prev[1]) * w, (f32)d->pos_prev[2] + (f32)(d->pos[2] - d->pos_prev[2]) * w);
			}
		}
		if (i < 2) {   /* a stage script's platform (bust.dancer.offset) */
			vec3 o = s->dancer_offset[i];
			if (sub > 0.0f && b->clock.tick == s->dancer_offset_tick[i]) {
				o = v3_add(s->dancer_offset_prev[i], v3_scale(v3_sub(o, s->dancer_offset_prev[i]), sub));
			}
			sc->dancer_pos[i] = v3_add(sc->dancer_pos[i], o);
		}
		if (clip < 0 || clip >= a->anim.clip_count) {
			clip = BUST_CLIP_WAIT; f0 = f1 = 0; frac = 0.0f;
		}
		sc->actor_hidden[i] = i < 2 && b->fin_parked && i != b->human;   /* DS_DONE: the finale's other player */
		if (a->clip != clip) {
			a->clip = clip;
		}
		if (a->clip < 0 || a->clip >= a->anim.clip_count) {
			continue;
		}
		if (i < 2) {
			a->scale = b->dancer[i].scale;   /* A_SCALE: the char scale, / 8 on stage 11 */
		}
		if (i < 2) {   /* the world-space components' placement and the stage's wind (bust.stage.wind) */
			a->place = bust_scene_placement(sc, i);
			a->place_valid = true;
			a->dangle_wind = s->stage_wind;
			a->dangle_ticks = sc->pano.ticks;
			a->dangle_frame = b->clock.tick >> 1;   /* also the turning nodes' frame */
		}
		a->blend_clock = true;   /* posed every drawn frame: the crossfade counts game frames (scene.h), ticks when smooth */
		a->blend_per_tick = sc->smooth_props;
		a->blend_tick = b->clock.tick;
		if (sub > 0.0f && dclip == a->clip) {
			a->draw_sub = sub; a->draw_f0 = d0; a->draw_f1 = d1; a->draw_frac = dfrac;
		} else if (sub <= 0.0f) {
			a->draw_sub = 0.0f;   /* on the tick */
		}
		bust_actor_apply_pose(a, a->clip, f0, f1, frac, blend);
		if (i < 2) {
			/* the body is drawn at A_POS (WorkCel node 0's translation is A_POS exactly, Placement.md), which eases toward
			 * XFORM_T + the root: the placement moves so the posed root lands there (drawn at XFORM_T + the
			 * pose's own root it would be up to 37 units off the real game's during KAPO's intro walk, tests/test_place_oracle.c); the port's ground drop stays */
			mat4 const w = mat_mul(bust_scene_placement(sc, i), a->pose[0]);
			sc->player_pos[i].x += sc->dancer_pos[i].x - w.m[0][3];
			sc->player_pos[i].y += sc->dancer_pos[i].y - a->ground_drop - w.m[1][3];
			sc->player_pos[i].z += sc->dancer_pos[i].z - w.m[2][3];
			a->place = bust_scene_placement(sc, i);
		}
		if (i < 2) {
			play_clip_cues(s, b, i, a);
		}
		if (i < 2) {
			start_attacks(s, b, i, a);
		}
		for (int k = 0; i < 2 && k < a->hand_cmd_count; k++) {
			attack_body ab;
			bust_attack_body const body = attack_body_of(s, b, i, &ab);
			bust_attack_hand_command(&s->attack[i], &s->attack_art[i], a->hand_cmds[k], &body, game_rng(s));
			bust_char_def const *const cd = bust_content_character(a->code);
			if (cd && cd->camera_shake.on && (u32)a->hand_cmds[k] == cd->camera_shake.cmd) {
				s->camdir.shake = cd->camera_shake.amount;
			}
			if (i < 2) {
				companion_release(s, b, i, a->hand_cmds[k]);
			}
			/* data/dancers `palette_swap`: a row of the dancer's own texture copied over another (MoveImage) */
			bust_texture const *const pt = cd ? bust_gfx_texture_palette(s->r, a->texture) : NULL;   /* its palette alone */
			for (int q = 0; pt && pt->clut && q < cd->palette_swap.count; q++) {
				if (cd->palette_swap.row[q].cmd != (u32)a->hand_cmds[k]) {
					continue;
				}
				u32 const src = cd->palette_swap.row[q].source, dst = cd->palette_swap.row[q].target;
				if (src >= pt->clut_count || dst >= pt->clut_count) {
					continue;
				}
				u16 row[16];
				memcpy(row, pt->clut + (size_t)src * 256, sizeof row);
				bust_gfx_texture_set_clut_row(s->r, a->texture, dst, row, 16);
			}
		}
		a->cue_count = 0;
		a->attack_count = 0;
		a->hand_cmd_count = 0;
		if (i < 2) {
			pose_companion(s, b, i, a->clip, f0, f1, frac, blend, sub, dclip, d0, d1, dfrac);
		}
	}
}

static void step_camera(bust_battle_setup *s, int ticks);

void bust_setup_step_camera(bust_battle_setup *s, int const ticks)
{
	step_camera(s, ticks);   /* the director and the path keep running under a script's hold */
	/* a stage script's camera hook, each tick (.claude/docs/engine/STAGES.md "The camera"): its placement over the director's */
	if (ticks > 0 && s->battle && s->stage_loaded && !s->have_cam_override) {
		bust_camera_placement hp;
		s->hook_cam_on = bust_stage_scripts_camera(s, s->battle, bust_stage_tier(s->battle->ctx.score[s->battle->human]), &hp);
		if (s->hook_cam_on) {
			s->hook_cam = hp;
		}
	}
	if (s->have_cam_override || s->cam_owned) {
		return;
	}
	if (s->script_cam_on) {
		s->placement = s->script_cam;
	} else if (s->hook_cam_on) {
		s->placement = s->hook_cam;
	} else {
		return;
	}
	bust_camera_build(&s->scene->cam, &s->scene->camera, &s->placement);
}

static void step_camera(bust_battle_setup *s, int const ticks)
{
	if (s->camdir_ok && !s->have_cam_override) {
		s->cam_phase += ticks;
		while (s->cam_phase >= 2) {
			s->cam_phase -= 2;
			s->cam_prev_eye = s->cam_cur_eye; s->cam_prev_target = s->cam_cur_target; s->cam_prev_roll = s->cam_cur_roll;
			camdir_env_fill(s);
			bust_camdir_frame(&s->camdir, &s->cenv);
			camdir_publish(s);
			{   /* a cut: the shot changes at once, no glide across it (the director's own steps move < 300 units) */
				vec3 const de = v3(s->cam_cur_eye.x - s->cam_prev_eye.x, s->cam_cur_eye.y - s->cam_prev_eye.y, s->cam_cur_eye.z - s->cam_prev_eye.z);
				vec3 const dt = v3(s->cam_cur_target.x - s->cam_prev_target.x, s->cam_cur_target.y - s->cam_prev_target.y, s->cam_cur_target.z - s->cam_prev_target.z);
				s->cam_cut = de.x * de.x + de.y * de.y + de.z * de.z > BUST_CAM_CUT_DIST * BUST_CAM_CUT_DIST ||
					dt.x * dt.x + dt.y * dt.y + dt.z * dt.z > BUST_CAM_CUT_DIST * BUST_CAM_CUT_DIST;
			}
		}
		if (s->cam_owned) {
			return;   /* the free camera's: the director must not fight it in the solos */
		}
		/* the director steps once a game frame (2 ticks); the eye glides between its last two steps, by tick, or between
		 * ticks when drawn there (battle.h render_sub) */
		f32 sub = s->battle && s->scene->smooth_props ? s->battle->render_sub : 0.0f;
		if (sub < 0.0f || sub >= 1.0f) {
			sub = 0.0f;
		}
		f32 w = ((f32)s->cam_phase + sub) / 2.0f;
		if (s->cam_cut && sub > 0.0f) {
			w = 1.0f;
		}
		s->placement.eye = v3(s->cam_prev_eye.x + (s->cam_cur_eye.x - s->cam_prev_eye.x) * w,
			s->cam_prev_eye.y + (s->cam_cur_eye.y - s->cam_prev_eye.y) * w,
			s->cam_prev_eye.z + (s->cam_cur_eye.z - s->cam_prev_eye.z) * w);
		s->placement.target = v3(s->cam_prev_target.x + (s->cam_cur_target.x - s->cam_prev_target.x) * w,
			s->cam_prev_target.y + (s->cam_cur_target.y - s->cam_prev_target.y) * w,
			s->cam_prev_target.z + (s->cam_cur_target.z - s->cam_prev_target.z) * w);
		s->placement.roll = s->cam_prev_roll + (s->cam_cur_roll - s->cam_prev_roll) * w;
		bust_camera_build(&s->scene->cam, &s->scene->camera, &s->placement);
		return;
	}
	if (!s->stage_loaded || !s->stage.has_cam) {
		return;
	}
	for (int e = 0; e < ticks; e++) {
		bust_cam_playhead_advance(&s->cam_head, &s->stage.cam);
	}
	if (s->cam_owned) {
		return;
	}
	vec3 ce, ct;
	f32 cr = 0.0f;
	if (bust_cam_playhead_sample(&s->cam_head, &s->stage.cam, &ce, &ct, &cr)) {
		s->placement.eye = ce;
		s->placement.target = ct;
		s->placement.roll = cr;
		bust_camera_build(&s->scene->cam, &s->scene->camera, &s->placement);
	}
}

void bust_setup_free(bust_battle_setup *s)
{
	if (s->battle) {
		bust_effect_set_shared_rng(NULL);   /* the battle may go: no stale stream for the next scripts */
	}
	bust_host_round_end(s);   /* nor a ctx reading this round (script/host.h) */
	bust_scene *const sc = s->scene;
	for (int i = 0; i < BUST_MAX_PLAYERS; i++) {
		unload_actor(s, &sc->actors[i]); unload_companion(&sc->companion[i]);
	}
	sc->actor_count = 0;
	if (s->common_tex) {
		bust_gfx_free_texture(s->r, s->common_tex); s->common_tex = 0;
	}
	for (size_t i = 0; i < sizeof s->script_tex / sizeof s->script_tex[0]; i++) {
		if (s->script_tex[i].tex) {
			bust_gfx_free_texture(s->r, s->script_tex[i].tex); s->script_tex[i].tex = 0;
		}
	}
	if (s->sfx) {
		bust_sfx_destroy(s->sfx); s->sfx = NULL;
	}
	bust_sound_bank_free(&s->sound_bank);
	for (int side = 0; side < 2; side++) {
		for (int i = 0; i < s->voice_count[side]; i++) {
			bust_sound_bank_free(&s->voice[side][i]);
		}
	}
	bust_sound_bank_free(&s->announcer);
	for (int side = 0; side < 2; side++) {
		/* the effects' Lua instances and retained sets, the look-ahead copies' too (keyed by these records) */
		bust_effect_free(&s->attack[side]);
		bust_effect_free(&s->attack_next[side]);
		bust_effect_free(&s->attack_mid[side]);
		if (s->attack_tex[side]) {
			bust_gfx_free_texture(s->r, s->attack_tex[side]); s->attack_tex[side] = 0;
		}
		for (int k = 0; k < 3; k++) {
			bust_texture_free(&s->blink_sheet[side][k]); memset(&s->blink_sheet[side][k], 0, sizeof s->blink_sheet[side][k]);
		}
	}
	unload_stage(s);
	if (s->round_mark >= 0) {
		bust_assets_release_since(s->assets, s->round_mark);
	}
	s->round_mark = -1;
}

/* The engine's projection as the effects' RotTransPers: the screen point and otz (the GTE's SZ / 4). */
/* ox: the wide frame's origin; the projection's x carries it (view.h x_shift), the attacks work in the console's 512 */
typedef struct { bust_scene const *sc; int ox; } attack_proj;

/* The parts of a pixel the scripts' whole-pixel projections dropped, by the point they returned: a projection that keeps
 * them (the scene's polygons then stand between pixels) gets them back on the quads' corners (quad_parts), so a piece at
 * a hand is not a pixel grid's step away from it. */
typedef struct { s16 x, y; f32 dx, dy; } proj_part;
static proj_part proj_parts[768];
static int proj_part_count;
static bool proj_parts_on;

static void proj_part_add(s32 const sx, s32 const sy, f32 const px, f32 const py)
{
	if (!proj_parts_on || proj_part_count >= BUST_ARRAY_LEN(proj_parts)) {
		return;
	}
	proj_parts[proj_part_count++] = (proj_part){ (s16)sx, (s16)sy, px - (f32)lroundf(px), py - (f32)lroundf(py) };
}

/* The corners' dropped parts: a corner that is a projected point takes that point's; a quad with no such corner (a
 * sprite laid around its projected centre) moves whole by the parts of the point within a pixel of its centre. */
static void quad_parts(bust_attack_quad const *const q, f32 dx[4], f32 dy[4])
{
	int hits = 0;
	for (int k = 0; k < 4; k++) {
		dx[k] = dy[k] = 0.0f;
		for (int i = 0; i < proj_part_count; i++) {
			if (proj_parts[i].x == q->x[k] && proj_parts[i].y == q->y[k]) {
				dx[k] = proj_parts[i].dx; dy[k] = proj_parts[i].dy; hits++; break;
			}
		}
	}
	if (hits) {
		return;
	}
	f32 const cx = (f32)(q->x[0] + q->x[1] + q->x[2] + q->x[3]) * 0.25f, cy = (f32)(q->y[0] + q->y[1] + q->y[2] + q->y[3]) * 0.25f;
	f32 best = 1.0f;
	int at = -1;
	for (int i = 0; i < proj_part_count; i++) {
		f32 const ex = fabsf((f32)proj_parts[i].x - cx), ey = fabsf((f32)proj_parts[i].y - cy), e = ex > ey ? ex : ey;
		if (e <= best) {
			best = e; at = i;
		}
	}
	for (int k = 0; at >= 0 && k < 4; k++) {
		dx[k] = proj_parts[at].dx; dy[k] = proj_parts[at].dy;
	}
}

static bool attack_project(void *const user, s32 const world[3], s32 *const sx, s32 *const sy, s32 *const otz)
{
	attack_proj const *ap = (attack_proj const *)user;
	bust_projected pr;
	mat4 const view = ap->sc->cam.view;
	vec3 const w = v3((f32)world[0], (f32)world[1], (f32)world[2]);
	ap->sc->projection.project(&ap->sc->projection, &view, w, &pr, ap->sc->projection.user);
	if (pr.behind) {
		return false;
	}
	*sx = (s32)lroundf(pr.x) - ap->ox;
	*sy = (s32)lroundf(pr.y);
	proj_part_add(*sx, *sy, pr.x, pr.y);
	*otz = (s32)(mat_transform_point(view, w).z / 4.0f);   /* the GTE's SZ / 4, as the bursts take it */
	return *otz > 0;
}

/* A view-space point projected as RotTransPers with an identity VIEW. */
static bool attack_project_view(void *const user, s32 const v[3], s32 *const sx, s32 *const sy, s32 *const otz)
{
	attack_proj const *ap = (attack_proj const *)user;
	bust_projected pr;
	mat4 const id = mat_identity();
	vec3 const w = v3((f32)v[0], (f32)v[1], (f32)v[2]);
	ap->sc->projection.project(&ap->sc->projection, &id, w, &pr, ap->sc->projection.user);
	if (pr.behind) {
		return false;
	}
	*sx = (s32)lroundf(pr.x) - ap->ox;
	*sy = (s32)lroundf(pr.y);
	proj_part_add(*sx, *sy, pr.x, pr.y);
	*otz = (s32)(w.z / 4.0f);
	return *otz > 0;
}

/* A whole value `w` of the way toward another, rounded as lroundf does; two equal ones are that value (an effect's
 * strips keep their rows, shades and colours from frame to frame: most of a quad's values). */
static inline s32 toward(s32 const a, s32 const n, f32 const w)
{
	return a == n ? a : bust_lroundf((f32)a + (f32)(n - a) * w);
}

/* A quad `w` of the way toward the same quad of the next frame (its corners, shades and colours; the texture's cell stays
 * this frame's), when the two are the same kind of quad; false when they are not (left as it is). */
static bool blend_quad(bust_attack_quad *const q, bust_attack_quad const *const n, f32 const w)
{
	if (q->flat != n->flat || q->rgb != n->rgb || q->atlas != n->atlas || q->common != n->common || q->frame != n->frame ||
		q->abr != n->abr || q->row != n->row) {
		return false;
	}
	for (int k = 0; k < 4; k++) {
		q->x[k] = (s16)toward(q->x[k], n->x[k], w);
		q->y[k] = (s16)toward(q->y[k], n->y[k], w);
		q->shade[k] = (u8)toward(q->shade[k], n->shade[k], w);
		for (int c = 0; c < 3; c++) {
			q->col[k][c] = (u8)toward(q->col[k][c], n->col[k][c], w);
		}
	}
	if (q->frame) {   /* a copy of the finished frame: its source moves with the quad */
		for (int k = 0; k < 4; k++) {
			q->fu[k] = (s16)toward(q->fu[k], n->fu[k], w);
			q->fv[k] = (s16)toward(q->fv[k], n->fv[k], w);
		}
	}
	if (q->otz && n->otz) {
		q->otz = toward(q->otz, n->otz, w);   /* 0, the OT's head, stays so */
	}
	return true;
}

/* Whether a quad of the next frame is the same piece moved: the same kind (texture, palette row, blend), its first corner
 * within its own size plus 64 pixels (a flash flown at the camera grows and moves fast). */
static bool same_quad(bust_attack_quad const *const a, bust_attack_quad const *n)
{
	if (a->flat != n->flat || a->atlas != n->atlas || a->common != n->common || a->frame != n->frame || a->row != n->row
		|| a->abr != n->abr || a->rgb != n->rgb) {
		return false;
	}
	int x0 = a->x[0], x1 = a->x[0], y0 = a->y[0], y1 = a->y[0];
	for (int k = 1; k < 4; k++) {
		if (a->x[k] < x0) {
			x0 = a->x[k];
		}
		if (a->x[k] > x1) {
			x1 = a->x[k];
		}
		if (a->y[k] < y0) {
			y0 = a->y[k];
		}
		if (a->y[k] > y1) {
			y1 = a->y[k];
		}
	}
	s64 const reach = (s64)((x1 - x0) > (y1 - y0) ? x1 - x0 : y1 - y0) + 64;
	s64 const dx = a->x[0] - n->x[0], dy = a->y[0] - n->y[0];
	return dx * dx + dy * dy <= reach * reach;
}

void bust_setup_draw_attacks(bust_battle_setup *s, bust_renderer *const r, bust_battle_state const *b)
{
	if (!s || !b || s->scene->dancers_hidden) {
		return;
	}
	int const ox = bust_gfx_origin_x(r);
	attack_proj ap = { s->scene, ox };
	static bust_attack_quad quads[BUST_ATTACK_QUADS], ahead[BUST_ATTACK_QUADS];
	static bust_attack_quad mids[BUST_ATTACK_QUADS];
	static f32 fx[BUST_ATTACK_QUADS][4], fy[BUST_ATTACK_QUADS][4];   /* the corners as drawn, with their parts of a pixel */
	static f32 mx[BUST_ATTACK_QUADS][4], my[BUST_ATTACK_QUADS][4];
	static bool mid_on[BUST_ATTACK_QUADS];
	bool const fine = s->scene->projection.project_view != NULL;
	/* drawn between game frames: each quad between this frame's and the next's (run ahead), where the lists match */
	f32 const w = attack_blend(s, b);
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		if (!s->attack_tex[p] || !bust_attack_active(&s->attack[p])) {
			continue;
		}
		proj_part_count = 0;
		proj_parts_on = fine;
		int n = bust_attack_draw(&s->attack[p], &s->attack_art[p], attack_project, attack_project_view, &ap, quads,
			BUST_ATTACK_QUADS);
		for (int i = 0; i < n; i++) {
			f32 dx[4], dy[4];
			quad_parts(&quads[i], dx, dy);
			for (int k = 0; k < 4; k++) {
				fx[i][k] = (f32)quads[i].x[k] + dx[k]; fy[i][k] = (f32)quads[i].y[k] + dy[k];
			}
		}
		if (w > 0.0f && s->attack_next_ok[p]) {
			/* each quad toward its place in the next frame: the same slot of the next frame's list when it is the same kind of
			 * quad nearby (a spark born or gone changes the count, and the rest still move smoothly); a quad without one stays
			 * on the tick. With the look ahead's middle tick the walk goes through that quad's place there. The corners keep
			 * their parts of a pixel under a projection that has them: a quad stepping a pixel at a time beside a hand that
			 * glides twitches against it. */
			int nm = 0;
			if (s->attack_mid_ok[p]) {
				proj_part_count = 0;
				nm = bust_attack_draw(&s->attack_mid[p], &s->attack_art[p], attack_project, attack_project_view, &ap,
					mids, BUST_ATTACK_QUADS);
				for (int i = 0; i < n && i < nm; i++) {
					f32 dx[4], dy[4];
					mid_on[i] = nm == n || same_quad(&quads[i], &mids[i]);
					if (!mid_on[i]) {
						continue;
					}
					quad_parts(&mids[i], dx, dy);
					for (int k = 0; k < 4; k++) {
						mx[i][k] = (f32)mids[i].x[k] + dx[k]; my[i][k] = (f32)mids[i].y[k] + dy[k];
					}
				}
			}
			proj_part_count = 0;
			int const na = bust_attack_draw(&s->attack_next[p], &s->attack_art[p], attack_project, attack_project_view,
				&ap, ahead, BUST_ATTACK_QUADS);
			for (int i = 0; i < n && i < na; i++) {   /* the same count: the lists match as they are */
				if (na != n && !same_quad(&quads[i], &ahead[i])) {
					continue;
				}
				f32 dx[4], dy[4];
				quad_parts(&ahead[i], dx, dy);
				if (!blend_quad(&quads[i], &ahead[i], w)) {
					continue;
				}
				bool const through = i < nm && mid_on[i];
				for (int k = 0; k < 4; k++) {
					f32 const ex = (f32)ahead[i].x[k] + dx[k], ey = (f32)ahead[i].y[k] + dy[k];
					if (!through) {
						fx[i][k] += (ex - fx[i][k]) * w; fy[i][k] += (ey - fy[i][k]) * w;
					} else if (w < 0.5f) {
						fx[i][k] += (mx[i][k] - fx[i][k]) * w * 2.0f; fy[i][k] += (my[i][k] - fy[i][k]) * w * 2.0f;
					} else {
						fx[i][k] = mx[i][k] + (ex - mx[i][k]) * (w * 2.0f - 1.0f); fy[i][k] = my[i][k] + (ey - my[i][k]) * (w * 2.0f - 1.0f);
					}
				}
			}
		}
		for (int i = 0; i < n; i++) {
			bust_attack_quad const *const aq = &quads[i];
			bust_poly q;
			memset(&q, 0, sizeof q);
			q.nverts = 4;
			q.double_sided = true;
			if (aq->common && !s->common_tex) {
				bust_texture ct;
				if (common_sheet(s->assets, &ct)) {
					ct.scene = BUST_SCENE_EFFECT;
					s->common_tex = bust_gfx_upload_texture(s->r, &ct);
				}
			}
			q.texture = aq->frame ? BUST_GFX_FRAME_TEXTURE : aq->flat ? 0 : aq->atlas ? s->scene->actors[p].texture
				: aq->common ? s->common_tex : s->attack_tex[p];
			q.clut_row = aq->row;
			static int const ABR[4] = { BUST_BLEND_AVG, BUST_BLEND_ADDITIVE, BUST_BLEND_SUBTRACTIVE, BUST_BLEND_QUARTER };
			q.blend = aq->abr < 0 ? BUST_BLEND_OPAQUE : ABR[aq->abr & 3];
			/* the quad's OT depth (SZ / 4) in the scene's depth (SZ * 0x155 >> 12, projection.c): OTZ * 4 * 0x155 >> 12 */
			s32 depth = (s32)(((s64)(aq->otz > 1 ? aq->otz : 1) * 4 * 0x155) >> 12);
			if (depth < 1) {
				depth = 1;
			}
			static int const corner[4] = { 0, 1, 3, 2 };   /* the packet's 0 1 / 2 3 around the polygon */
			for (int k = 0; k < 4; k++) {
				int const c = corner[k];
				q.x[k] = (fine ? fx[i][c] : (f32)bust_lroundf(fx[i][c])) + (f32)ox;   /* whole pixels with the console's projection */
				q.y[k] = fine ? fy[i][c] : (f32)bust_lroundf(fy[i][c]);
				q.u[k] = aq->frame ? (f32)(aq->fu[c] + ox) : aq->u[c];
				q.v[k] = aq->frame ? (f32)aq->fv[c] : aq->v[c];
				if (aq->rgb) {
					q.r[k] = aq->col[c][0]; q.g[k] = aq->col[c][1]; q.b[k] = aq->col[c][2];
				} else {
					q.r[k] = q.g[k] = q.b[k] = aq->shade[c];
				}
				q.depth[k] = depth;
			}
			bust_gfx_submit(r, &q);
		}
	}
}
