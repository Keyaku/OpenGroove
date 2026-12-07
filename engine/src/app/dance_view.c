/* dance_view.c — see dance_view.h. */
#include "dance_view.h"
#include "frontend_draw.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../game/matcher.h"
#include "../game/region.h"
#include "../script/layout.h"
#include "../script/page.h"
#include "hit.h"
#include "pad_icons.h"
#include "upload.h"
#include "view_tables.h"

enum {
	DT = 2,                 /* ticks per game frame (frame_dt) */
	CAM_PATHS = 21,         /* the generic camera sections */
	IDLE_MOVE = 0x6a,
};

static void own_camera_step(bust_dance_view *v, bool changed, bust_battle_setup *s);

void bust_dview_load(bust_dance_view *const v, bust_assets *const a, bust_renderer *const r)
{
	memset(v, 0, sizeof *v);
	bust_ascifont_load(&v->font, a, r);
	v->ui = bust_upload_art(r, a, "dview_ui", 0, NULL, NULL);
}

void bust_dview_free(bust_dance_view *const v, bust_renderer *const r)
{
	bust_ascifont_free(&v->font, r);
	if (v->ui) {
		bust_gfx_free_texture(r, v->ui);
	}
	v->ui = 0;
	v->active = false;
}

static void fill_preset(bust_dance_view *const v)
{
	if (v->preset == 0) {
		for (int i = 0; i < BUST_DVIEW_SLOTS; i++) {
			v->slot[i] = -1;
		}
		return;
	}
	int add = 0;
	for (int i = 0; i < 8; i++) {
		v->slot[i] = (s16)(bust_view_preset_base[i] + add);
		if (i < 6 && ((v->preset - 1) >> i & 1)) {
			add++;
		}
	}
}

/* The done hook (0x8009f6ac): the menu state. */
void bust_dview_start(bust_dance_view *const v, bust_battle_state *const b, bust_battle_setup *const s)
{
	bust_battle_dview_place(b);
	/* what the round before left on the scene and the setup is that round's: the pause's hidden dancers, the hold of the
	 * camera by the Tutorial or the free camera (a battle's pass sets both each pass; this screen has no such pass) */
	s->scene->dancers_hidden = false;
	s->cam_owned = false;
	v->active = true;
	for (int i = 0; i < BUST_DVIEW_SLOTS; i++) {
		v->slot[i] = -1;
	}
	v->row = 0;
	v->menu = true;
	v->free_cam = false;
	v->speed = 0x1e;
	v->preset = 0;
	v->cam = 0;
	v->cam_last = -1;
	bust_stage_def const *const sd = bust_content_stage(b->stage);
	v->cam_extra = sd ? sd->dview_cameras.count : 0;
	v->own_cams = !s->camdir_ok;
	v->own_shot = 0;
	v->own_t = 0;
	v->cur = 0;
	v->first = true;
	v->yaw = v->pitch = 0;
	v->dist = BUST_DVIEW_DISTANCE_START;
	memset(v->hold, 0, sizeof v->hold);
	v->prev = 0;
	v->seen = 0;
	v->wheel = 0;
	/* Debug switches for headless shots: BUST_DVIEW_PRESET=n, BUST_DVIEW_CAM=n, BUST_DVIEW_FREE=1, BUST_DVIEW_MENU=0. */
	char const *e;
	if ((e = getenv("BUST_DVIEW_PRESET")) && *e) {
		v->preset = atoi(e) & 0x7f;
		if (v->preset > 0x40) {
			v->preset = 0x40;
		}
		fill_preset(v);
	}
	if ((e = getenv("BUST_DVIEW_CAM")) && *e) {
		v->cam = atoi(e);
		if (v->own_cams) {
			own_camera_step(v, true, s);
		} else {
			bust_setup_dview_camera(s, v->cam, &v->cam_last);
		}
	}
	if ((e = getenv("BUST_DVIEW_FREE")) && *e) {
		v->free_cam = atoi(e) != 0;
	}
	if ((e = getenv("BUST_DVIEW_MENU")) && *e) {
		v->menu = atoi(e) != 0;
	}
}

/* The camera rows: the director's generic sections and the stage's own, or the port's shots. */
static int cam_rows(bust_dance_view const *const v) { return v->own_cams ? BUST_DVIEW_OWN_SHOTS : CAM_PATHS + v->cam_extra; }

/* The port's own shots (yaw, pitch in 4096ths of a turn, a negative pitch looks down from above; distance; yaw per tick):
 * the front, the two front three-quarters, the side, the back, from above, from low, close, and a slow orbit. */
static s16 const OWN_SHOT[BUST_DVIEW_OWN_SHOTS][4] = {
	{ 0, -0x60, 3800, 0 }, { -0x200, -0x80, 3400, 0 }, { 0x200, -0x80, 3400, 0 }, { 0x400, -0x40, 3400, 0 },
	{ 0x800, -0x80, 3800, 0 }, { 0x100, -0x300, 4400, 0 }, { -0x100, 0x30, 4200, 0 }, { 0x80, -0x40, 2200, 0 },
	{ 0, -0xa0, 4000, 3 },
};

/* One game frame of the port's rows: a new row starts its shot; RANDOM picks another shot every BUST_DVIEW_OWN_TICKS. */
static void own_camera_step(bust_dance_view *const v, bool const changed, bust_battle_setup *const s)
{
	if (changed) {
		v->own_t = 0;
		if (v->cam == 0) {
			bust_setup_reset_camera(s);
		} else if (v->cam <= BUST_DVIEW_OWN_SHOTS) {
			v->own_shot = v->cam - 1;
		} else {
			v->own_shot = (bust_rand(&s->battle->ctx.rng) % BUST_DVIEW_OWN_SHOTS);
		}
		return;
	}
	v->own_t += DT;
	if (v->cam > BUST_DVIEW_OWN_SHOTS && v->own_t >= BUST_DVIEW_OWN_TICKS) {
		int const pick = (bust_rand(&s->battle->ctx.rng) % (BUST_DVIEW_OWN_SHOTS - 1));
		v->own_shot = pick >= v->own_shot ? pick + 1 : pick;
		v->own_t = 0;
	}
}

bool bust_dview_places_camera(bust_dance_view const *const v)
{
	return v->free_cam || (v->own_cams && v->cam > 0);
}

/* One button's repeat counter: it gains the frame's ticks while held (kept below 0x80) and clears on release. */
static void hold_count(u8 *const h, bool const down)
{
	if (!down) {
		*h = 0; return;
	}
	int n = *h + DT;
	*h = (u8)n;
	if ((s8)*h < 0) {
		*h = (u8)(n - DT);
	}
}

static bool fires(u8 const *const h, bool const edge) { return edge || (s8)*h > 0x14; }

/* The chosen row's value a step on (1) or back (-1): a route step's move, the preset, the speed, the camera row. True
 * when the preset changed (its route is filled by the caller). */
static bool row_step(bust_dance_view *const v, int const dir)
{
	int const camlast = cam_rows(v) + 1;
	if (v->row < 15) {
		v->slot[v->row] = (s16)(v->slot[v->row] + dir);
		if (v->slot[v->row] > 0x41) {
			v->slot[v->row] = -1;
		} else if (v->slot[v->row] < -1) {
			v->slot[v->row] = 0x41;
		}
	} else if (v->row == 15) {
		v->preset = v->preset + dir > 0x40 ? 0 : v->preset + dir < 0 ? 0x40 : v->preset + dir;
		return true;
	} else if (v->row == 16) {
		v->speed = v->speed + dir > 0x3c ? 4 : v->speed + dir < 4 ? 0x3c : v->speed + dir;
	} else if (v->row == 17) {
		v->cam = v->cam + dir > camlast ? 0 : v->cam + dir < 0 ? camlast : v->cam + dir;
		v->cam_last = -1;
	}
	return false;
}

/* A game frame's menu, camera rows and move player, without the clock's step. True when the player leaves. */
static bool dview_frame(bust_dance_view *const v, u32 const held, bust_battle_state *const b, bust_battle_setup *const s)
{
	u32 const edge = held & ~v->prev;
	v->prev = held;
	enum { H_UP, H_DOWN, H_LEFT, H_RIGHT };
	hold_count(&v->hold[H_UP], held & BUST_PAD_UP);
	hold_count(&v->hold[H_DOWN], held & BUST_PAD_DOWN);
	hold_count(&v->hold[H_LEFT], held & BUST_PAD_LEFT);
	hold_count(&v->hold[H_RIGHT], held & BUST_PAD_RIGHT);
	if (edge & BUST_PAD_START) {
		v->active = false; return true;
	}

	int const old_cam = v->cam;
	bool preset_changed = false;
	if (!v->free_cam) {
		if (edge & BUST_PAD_TRIANGLE) {
			v->menu = !v->menu;
		}
		if (v->menu) {
			if ((edge & BUST_PAD_CROSS) && v->row == 0x12) {
				bust_setup_dview_camera(s, 0, &v->cam_last);
				v->free_cam = true;
			} else {
				if (fires(&v->hold[H_RIGHT], edge & BUST_PAD_RIGHT)) {
					preset_changed |= row_step(v, 1);
				}
				if (fires(&v->hold[H_LEFT], edge & BUST_PAD_LEFT)) {
					preset_changed |= row_step(v, -1);
				}
				for (; v->wheel > 0; v->wheel--) {   /* the pointer's wheel: a step a notch */
					preset_changed |= row_step(v, 1);
				}
				for (; v->wheel < 0; v->wheel++) {
					preset_changed |= row_step(v, -1);
				}
				if (fires(&v->hold[H_DOWN], edge & BUST_PAD_DOWN)) {
					v->row++;
					if (v->row > 0x12) {
						v->row = 0;
					}
				}
				if (fires(&v->hold[H_UP], edge & BUST_PAD_UP)) {
					v->row--;
					if (v->row < 0) {
						v->row = 0x12;
					}
				}
			}
		}
		if (preset_changed) {
			fill_preset(v);
		}
		if (v->own_cams) {
			own_camera_step(v, old_cam != v->cam, s);
		} else if (old_cam != v->cam || (v->cam != 0 && bust_setup_camera_path_done(s))) {
			bust_setup_dview_camera(s, v->cam, &v->cam_last);
		}
	} else {
		/* The free camera: opposite directions cancel. */
		u32 k = held;
		if ((k & (BUST_PAD_LEFT | BUST_PAD_RIGHT)) == (BUST_PAD_LEFT | BUST_PAD_RIGHT)) {
			k &= ~(u32)(BUST_PAD_LEFT | BUST_PAD_RIGHT);
		}
		if ((k & (BUST_PAD_UP | BUST_PAD_DOWN)) == (BUST_PAD_UP | BUST_PAD_DOWN)) {
			k &= ~(u32)(BUST_PAD_UP | BUST_PAD_DOWN);
		}
		if ((k & (BUST_DVIEW_R1 | BUST_DVIEW_R2)) == (BUST_DVIEW_R1 | BUST_DVIEW_R2)) {
			k &= ~(BUST_DVIEW_R1 | BUST_DVIEW_R2);
		}
		if (edge & BUST_PAD_TRIANGLE) {
			v->menu = !v->menu;
		}
		if (v->menu && (edge & BUST_PAD_CROSS)) {
			if (v->cam == 0) {
				bust_setup_dview_camera(s, 0, &v->cam_last);
			}
			v->free_cam = false;
		}
		if (k & BUST_PAD_LEFT) {
			v->yaw = (s16)(v->yaw - 12 * DT);
		}
		if (k & BUST_PAD_RIGHT) {
			v->yaw = (s16)(v->yaw + 12 * DT);
		}
		if (k & BUST_PAD_DOWN) {
			v->pitch += 8 * DT;
			if (v->pitch > 0x380) {
				v->pitch = 0x380;
			}
		}
		if (k & BUST_PAD_UP) {
			v->pitch -= 8 * DT;
			if (v->pitch < -0x380) {
				v->pitch = -0x380;
			}
		}
		if (k & BUST_DVIEW_R1) {
			v->dist += 0x40 * DT;
			if (v->dist > 6000) {
				v->dist = 6000;
			}
		}
		if (k & BUST_DVIEW_R2) {
			v->dist -= 0x40 * DT;
			if (v->dist < 2000) {
				v->dist = 2000;
			}
		}
	}

	/* The move player: the next route step when the clip has run its time (or Cross), else the per-frame update. */
	{
		int move = 0, beats = 0;
		bool started = false;
		bool const done = b->dancer[0].finished;
		if (done || (edge & BUST_PAD_CROSS)) {
			for (int n = 0; n < BUST_DVIEW_SLOTS; n++) {
				v->cur = (v->cur + 1) % BUST_DVIEW_SLOTS;
				int const e = v->slot[v->cur];
				if (e >= 0) {
					move = bust_view_move_id[e]; beats = bust_view_move_beats[e]; started = true; break;
				}
			}
			if (!started) {
				move = IDLE_MOVE; beats = 0; started = true;
			}
		}
		if (v->first) {
			bust_battle_dview_move(b, 0, IDLE_MOVE, 0, true);
			v->first = false;
		} else if (started) {
			u32 const length = beats == 0 ? 0 : (u32)(beats * v->speed * 5 / 6);
			bust_battle_dview_move(b, 0, move, length, move == IDLE_MOVE);
		}
	}
	return false;
}

bool bust_dview_tick(bust_dance_view *const v, u32 const held, bust_battle_state *const b, bust_battle_setup *const s)
{
	if (dview_frame(v, held, b, s)) {
		return true;
	}
	bust_battle_dview_step(b, DT);
	return false;
}

bool bust_dview_step(bust_dance_view *const v, u32 const held, bust_battle_state *const b, bust_battle_setup *const s)
{
	v->seen |= held;
	if ((b->clock.tick & 1u) == 0) {
		u32 const pad = held | v->seen;
		v->seen = 0;
		if (dview_frame(v, pad, b, s)) {
			return true;
		}
	}
	bust_battle_dview_step(b, 1);
	return false;
}

void bust_dview_wheel(bust_dance_view *const v, int const notches)
{
	if (v->menu && !v->free_cam) {
		v->wheel += notches;
	} else if (v->free_cam) {
		v->dist -= 0x80 * notches;   /* toward the dancer on a notch up */
		v->dist = v->dist > 6000 ? 6000 : v->dist < 2000 ? 2000 : v->dist;
	}
}

void bust_dview_camera(bust_dance_view const *const v, bust_battle_setup *const s)
{
	bust_scene *const sc = s->scene;
	/* The camera orbits the default view's target: RotMatrix(pitch, yaw, 0) applied to (0, 0, dist). */
	s32 ya = v->yaw, pi = v->pitch, di = v->dist;
	if (!v->free_cam && v->own_cams && v->cam > 0) {
		s16 const *const o = OWN_SHOT[v->own_shot];
		ya = o[0] + o[3] * v->own_t; pi = o[1]; di = o[2];
	}
	f32 const yaw = (f32)ya * 6.2831853f / 4096.0f, pit = (f32)pi * 6.2831853f / 4096.0f;
	f32 const d = (f32)di;
	vec3 const tgt = v3(0.0f, 752.0f, 0.0f);
	s->placement.target = tgt;
	s->placement.eye = v3(tgt.x + d * cosf(pit) * sinf(yaw), tgt.y - d * sinf(pit), tgt.z + d * cosf(pit) * cosf(yaw));
	s->placement.roll = 0.0f;
	bust_camera_build(&sc->cam, &sc->camera, &s->placement);
}

/* ── Drawing ────────────────────────────────────────────────────────────── */

static void sprite(bust_dance_view const *const v, bust_renderer *const r, int const ox, int const oy, int const x, int const y, int const u, int const w, int const h, int const row)
{
	if (!v->ui) {
		return;
	}
	bust_poly p;
	bust_poly_quad(&p, (f32)(ox + x), (f32)(oy + y), (f32)(ox + x + w), (f32)(oy + y + h));
	bust_poly_window(&p, v->ui, (u32)row, (f32)u, 0, (f32)(u + w), (f32)h);
	bust_gfx_submit(r, &p);
}

/* The sheet's windows by what they show; without DAN_VIEW.DFS (a content-less build) the port draws its own: the button's
 * picture in the icon set in force (pad_icons.h), else its short name, the cursor as '>' and ON / OFF as text. */
enum { W_ARROW, W_TRIANGLE, W_ONOFF, W_CROSS, W_DPAD, W_R1, W_R2 };
static char const *const WIN_NAME[] = { "dview.win_arrow", "dview.win_triangle", "dview.win_onoff", "dview.win_cross",
	"dview.win_dpad", "dview.win_r1", "dview.win_r2" };

static void own_button(bust_dance_view const *const v, bust_renderer *const r, int const ox, int const oy, int const x, int const y, int const h, int const btn)
{
	bust_icons_scheme const *const sc = bust_padicons_scheme();
	int const w = sc && !sc->text ? bust_padicons_draw(r, sc->layout, btn, true, ox + x, oy + y, h, 0, 0x80, true) : 0;
	if (!w) {
		bust_ascifont_draw(&v->font, r, ox, oy, x, y, bust_padicons_short(sc ? sc->layout : 0, btn), 2, 2);
	}
}

/* a window of the sheet (scripts/data/layout [dview] win_*: u w h) at (x, y) */
static void win(bust_dance_view const *const v, bust_renderer *const r, int const ox, int const oy, int const x, int const y, int const which, int const row)
{
	s16 const *const w = bust_layv(WIN_NAME[which]);
	bust_icons_scheme const *const sc = bust_padicons_scheme();
	bool const button = which != W_ARROW && which != W_ONOFF;
	/* the sheet's own pictures: the cursor and ON / OFF always; a button's under the console's icon set alone, and not the
	 * confirm's (Cross or Circle by the CONFIRM BUTTON setting: the front end's icon draws the one in force) */
	if (v->ui && (!button || (sc->kind == BUST_ICONS_ORIGINAL && which != W_CROSS))) {
		sprite(v, r, ox, oy, x, y, w[0], w[1], w[2], row); return;
	}
	if (v->ui && button) {
		/* the icon set in force, as the menus' bar draws it (a pad's pictures, the keys bound), ending where the sheet's
		 * picture would */
		bool const keys = sc->kind == BUST_ICONS_KEYBOARD;
		int const icon = which == W_CROSS ? BUST_FE_ICON_CONFIRM : which == W_TRIANGLE ? BUST_FE_ICON_STOP
			: which == W_R1 && keys ? BUST_FE_ICON_L1 : which == W_R2 && keys ? BUST_FE_ICON_R1 : -1;   /* the keyboard's zoom keys are L1 / R1's */
		int const btn = which == W_R1 ? BUST_BTN_R1 : which == W_R2 ? BUST_BTN_R2 : BUST_BTN_DLEFT;
		int const bw = icon >= 0 ? bust_fe_named_action(r, 0, 0, icon, false) : bust_fe_named_button(r, 0, 0, btn, false);
		int const bx = ox + x + w[1] - bw, by = oy + y + 1;
		if (icon >= 0) {
			bust_fe_named_action(r, bx, by, icon, true);
		} else {
			bust_fe_named_button(r, bx, by, btn, true);
		}
		return;
	}
	switch (which) {
	case W_ARROW: bust_ascifont_draw(&v->font, r, ox, oy, x, y, ">", 2, 2); break;
	case W_ONOFF: bust_ascifont_draw(&v->font, r, ox, oy, x, y, "ON/OFF", 2, 6); break;
	case W_TRIANGLE: own_button(v, r, ox, oy, x, y, w[2], BUST_BTN_TOP); break;
	case W_CROSS: own_button(v, r, ox, oy, x, y, w[2], BUST_BTN_BOTTOM); break;
	case W_R1: own_button(v, r, ox, oy, x, y, w[2], BUST_BTN_R1); break;
	case W_R2: own_button(v, r, ox, oy, x, y, w[2], BUST_BTN_R2); break;
	case W_DPAD: own_button(v, r, ox, oy, x, y, w[2], BUST_BTN_DLEFT); break;
	default: break;
	}
}

void bust_dview_draw(bust_dance_view const *const v, bust_renderer *const r)
{
	if (!v->active || !v->menu) {
		return;
	}
	int const ox = bust_gfx_origin_x(r), oy = bust_gfx_origin_y(r);
	bust_ascifont const *const f = &v->font;
	char buf[48];
	s16 const *const bt = bust_layv("dview.bottom");   /* icons' y, texts' y, ON / OFF's y, a text's dx */
	if (!v->free_cam) {
		int const x = bust_view_x_label;
		s16 const *const lb = bust_layv("dview.labels");
		bust_ascifont_draw(f, r, ox, oy, x, lb[0], bust_view_s_route, 2, 6);
		snprintf(buf, sizeof buf, bust_view_s_no_fmt, v->preset);
		bust_ascifont_draw(f, r, ox, oy, x, lb[1], buf, 2, 6);
		bust_ascifont_draw(f, r, ox, oy, x, lb[2], bust_view_s_speed, 2, 6);
		snprintf(buf, sizeof buf, "%2d", v->speed);
		bust_ascifont_draw(f, r, ox, oy, x, lb[3], buf, 2, v->speed == 0x1e ? 4 : 6);
		bust_ascifont_draw(f, r, ox, oy, x, lb[4], bust_view_s_camera, 2, 6);
		if (cam_rows(v) < v->cam) {
			snprintf(buf, sizeof buf, "%s", bust_view_s_random);
		} else {
			snprintf(buf, sizeof buf, bust_view_s_no_fmt, v->cam);
		}
		bust_ascifont_draw(f, r, ox, oy, x, lb[5], buf, 2, 6);
		bust_ascifont_draw(f, r, ox, oy, x, lb[6], bust_view_s_move, 2, 6);
		bust_ascifont_draw(f, r, ox, oy, x, lb[7], bust_view_s_camera2, 2, 6);
		/* the step list */
		s16 const *const st = bust_layv("dview.steps"), *const sh = bust_layv("dview.step_hit");
		int const ly0 = st[1], lpitch = st[2];
		for (int k = 0; k < BUST_DVIEW_SLOTS; k++) {
			if (v->slot[k] < 0) {
				snprintf(buf, sizeof buf, "---");
			} else {
				snprintf(buf, sizeof buf, "%s", bust_view_move_name[v->slot[k]]);
			}
			bust_ascifont_draw(f, r, ox, oy, st[0], ly0 + lpitch * k, buf, 2, v->cur != k);
		}
		/* the port's mouse targets: the steps, then the preset, speed, camera and free-camera rows (label and value) */
		for (int k = 0; k < BUST_DVIEW_SLOTS; k++) {
			bust_hit_add(BUST_HIT_DVIEW, k, ox + sh[0], oy + ly0 + sh[1] + lpitch * k, ox + x + sh[2], oy + ly0 + sh[1] + lpitch * (k + 1));
		}
		s16 const *const vy = bust_layv("dview.value_rows"), *const vh = bust_layv("dview.value_hit");
		for (int k = 0; k < 4; k++) {
			bust_hit_add(BUST_HIT_DVIEW, 15 + k, ox + x + vh[0], oy + vy[k] + vh[1], ox + 512 + vh[2], oy + vy[k] + vh[3]);
		}
		/* The cursor arrow. */
		s16 const *const ar = bust_layv("dview.arrow"), *const av = bust_layv("dview.arrow_values");
		int ax = ar[0], ay;
		if (v->row < 15) {
			ay = ar[1] + v->row * ar[2];
		} else {
			ax = x + av[0];
			ay = av[1 + (v->row < 19 ? v->row - 15 : 3)];
		}
		win(v, r, ox, oy, ax, ay, W_ARROW, 1);
		win(v, r, ox, oy, bust_view_x_display, bt[0], W_TRIANGLE, 0);
		bust_ascifont_draw(f, r, ox, oy, bust_view_x_display + bt[3], bt[1], bust_view_s_display, 2, 2);
		win(v, r, ox, oy, bust_view_x_onoff, bt[2], W_ONOFF, 1);
		if (v->row == 0x12) {
			win(v, r, ox, oy, bust_view_x_cross, bt[0], W_CROSS, 0);
			bust_ascifont_draw(f, r, ox, oy, bust_view_x_cross + bt[3], bt[1], bust_view_s_cross_label, 2, 2);
		}
	} else {
		s16 const *const p = bust_view_cam_pos, *const ft = bust_layv("dview.free_text");
		win(v, r, ox, oy, p[0], p[1], W_DPAD, 0);
		bust_ascifont_draw(f, r, ox, oy, p[0] + ft[0], p[1] + ft[2], bust_view_s_move, 2, 2);
		win(v, r, ox, oy, p[2], p[3], W_R1, 0);
		bust_ascifont_draw(f, r, ox, oy, p[6] + ft[1], p[7] + ft[2], bust_view_s_zoom_out, 2, 2);
		win(v, r, ox, oy, p[4], p[5], W_R2, 0);
		bust_ascifont_draw(f, r, ox, oy, p[8] + ft[1], p[9] + ft[2], bust_view_s_zoom_in, 2, 2);
		win(v, r, ox, oy, bust_view_x_display, bt[0], W_TRIANGLE, 0);
		bust_ascifont_draw(f, r, ox, oy, bust_view_x_display + bt[3], bt[1], bust_view_s_display, 2, 2);
		win(v, r, ox, oy, bust_view_x_onoff_free, bt[2], W_ONOFF, 1);
		win(v, r, ox, oy, bust_view_x_cross, bt[0], W_CROSS, 0);
		bust_ascifont_draw(f, r, ox, oy, bust_view_x_cross + bt[3], bt[1], bust_view_s_back, 2, 2);
	}
}
