/* battle.c — the playable battle, on the original's model. */
#include "battle.h"

#include <math.h>
#include <string.h>

#include "../game/animmap.h"
#include "../game/records.h"
#include "../game/region.h"
#include "../game/roster.h"
#include "../game/turn.h"
#include "../script/content.h"
#include "../script/rules.h"
#include "settings.h"

enum { REACTION_NONE = 0xffff };

/* The idle between moves and at the end of a round: animation id 0x6a, WAIT. */
enum { ANIM_WAIT = 0x6a };

/* dancer_ctrl_tick 0x800319c8: a command without a beat target (tick offset 0xf8000000) plays at
 * -duration * 6 / 5 = 0x9999999 frames per tick (4.28); NTSC-U -duration = 0x8000000 (0.5 a 60 Hz tick: the same
 * 30 frames a second, .claude/docs/decomp/ntsc.md). */
#define DIRECT_RATE BUST_BY_REGION(0x9999999u, 0x8000000u)

/* Ticks a clip of `kf` keyframes takes at the direct rate. */
static u32 direct_ticks(u32 const kf) { return (u32)((((u64)kf << 28) + DIRECT_RATE - 1) / DIRECT_RATE); }

/* dancer_ctrl_setup (0x800308a4) / dancer_ctrl_init (0x800321e0): x -0x310 / +0x310 by side (dancer 10: 0x210), y -0x40
 * for dancer 12, -0x50 for 13, +0x38 for 5; follow radius 0x1e0. Stage 11 stands the dancers on stage-mesh markers with
 * the scale / 8 (not modelled: the general start is used). */
enum { FOLLOW_RADIUS = 0x1e0 };

static bust_mods g_mods;

/* Whether the port's giant rule is in force: a marker stage (data/stages markers) in versus, the Tutorial or under the goof. */
static bool giant_chosen(bust_battle_state const *const b)
{
	bust_stage_def const *const sd = bust_content_stage(b->stage);
	return sd && sd->markers.on && (b->versus || b->tutorial || b->dview || g_mods.giant);
}

bool bust_battle_giant_rule(bust_battle_state const *const b, int const p)
{
	bust_char_def const *const mine = bust_content_character_id(b->ctx.moveset[p]);
	bool const special = mine && mine->special.on;
	if (!giant_chosen(b)) {
		return special && !b->versus && p != b->human;
	}
	int const lead = b->versus ? b->lead & 1 : b->human;
	if (g_mods.giant) {
		return p == lead;
	}
	if (b->dview) {
		return special && p == lead;   /* the Dance View's dancer, alone on the stage */
	}
	bust_char_def const *const leads = bust_content_character_id(b->ctx.moveset[lead]);
	return leads && leads->special.on ? p == lead : special;
}

/* The giant when it is the special dancer (data/dancers `special`: its raise and its ready clip), or NULL. */
static bust_char_def const *special_of(bust_battle_state const *const b, int p)
{
	bust_char_def const *const cd = bust_content_character_id(b->ctx.moveset[p]);
	return cd && cd->special.on && b->dancer[p].giant ? cd : NULL;
}

int bust_battle_dancer_div(bust_battle_state const *const b, int const p)
{
	return b->markers_on && !b->dancer[p & 1].giant ? bust_stage_world_div(b->stage) : 1;
}

static void place_dancer(bust_battle_state *const b, int p)
{
	bust_battle_dancer *const d = &b->dancer[p];
	int const id = b->ctx.moveset[p];
	bust_char_def const *const cd = bust_content_character_id(id);
	int divisor = 1;
	d->flag5 = !b->versus && p != b->human;
	d->giant = bust_battle_giant_rule(b, p);
	d->giant_slot = giant_chosen(b) ? d->giant : d->flag5;
	if (b->markers_on) {
		/* dancer_ctrl_setup 0x800308a4: the giant at the origin, the others at the stage's markers (a couple + marker_x
		 * in x) with the scale and the steering radius / the stage's world divisor */
		if (d->giant) {
			d->home[0] = d->home[1] = d->home[2] = 0;
		} else {
			for (int k = 0; k < 3; k++) {
				d->home[k] = b->markers[p & 1][k];
			}
			if (cd && cd->couple.on) {
				d->home[0] += cd->couple.marker_x;
			}
			divisor = bust_stage_world_div(b->stage);
		}
	} else {
		s32 const x = cd ? cd->stand.x : 0x310;
		d->home[0] = p == 0 ? -x : x;
		d->home[1] = cd ? cd->stand.y : 0;
		d->home[2] = 0;
	}
	for (int k = 0; k < 3; k++) {
		d->xform_t[k] = d->pos[k] = d->home[k];
	}
	d->follow_radius = d->follow_radius2 = FOLLOW_RADIUS / divisor;
	d->scale = (id >= 0 && id < BUST_ROSTER_MAX ? bust_char_scale(bust_roster_codes[id]) : 128) / divisor;
	d->scale_z = 0;
	if (special_of(b, p) && !b->dview) {   /* the Dance View plays no ready move: it stands on the ground */
		/* raised until its ready move lowers it; A_POS with it, so the round's first picture has it up there too */
		d->xform_t[1] = d->pos[1] = special_of(b, p)->special.raise;
	}
	d->placed = false;
}

void bust_battle_set_dview(bust_battle_state *const b)
{
	b->dview = true;
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		place_dancer(b, p);
	}
}

void bust_battle_set_lead(bust_battle_state *const b, int const side)
{
	b->lead = side & 1;
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		place_dancer(b, p);
	}
}

void bust_battle_set_markers(bust_battle_state *const b, s32 const markers[2][3])
{
	b->markers_on = true;
	memcpy(b->markers, markers, sizeof b->markers);
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		place_dancer(b, p);
	}
}

/* The clip's root at the dancer's keyframe, in world units (root x scale / 256). */
static s32 gte_lerp(s32 a, s32 b, int wa);

/* The root in the world: `pose` false, clip_sample_root 0x80015e44's (the frame rounded up to a key: the rebase's); true,
 * pose_sample 0x80030c34's node-0 translation, the two keys around the frame lerped by the subframe (vec_lerp32): what
 * render_driver eases A_POS toward (the lerped one moves every game frame; the rounded-up key moves in steps of a key, four ticks) */
static void root_world(bust_battle_state const *const b, int p, s32 out[3], bool const pose)
{
	bust_battle_dancer const *const d = &b->dancer[p];
	bust_anim const *const a = b->anim[p];
	out[0] = out[1] = out[2] = 0;
	if (!a || d->clip < 0 || d->clip >= a->clip_count || !a->clips[d->clip].keyframes) {
		return;
	}
	bust_clip const *const c = &a->clips[d->clip];
	s32 r[3];
	if (pose) {
		int clip, f0, f1, blend;
		f32 frac;
		bust_battle_dancer_pose(b, p, &clip, &f0, &f1, &frac, &blend);
		s32 r0[3], r1[3];
		bust_anim_root(c, f0, r0);
		bust_anim_root(c, f1, r1);
		int const sub = (int)(frac * 4096.0f);
		/* the track's translation is the decoded root halved (clip_apply_tracks 0x80015f4c), lerped so */
		for (int k = 0; k < 3; k++) {
			r[k] = sub ? gte_lerp(r1[k] >> 1, r0[k] >> 1, sub) : r0[k] >> 1;
		}
	} else {
		u32 rate = c->rate ? c->rate : 1;
		bust_anim_root(c, (int)(((u32)bust_battle_dancer_keyframe(b, p) + rate - 1) / rate), r);
	}
	/* pose_root_blend 0x8001604c: local->t x scale >> 7, per axis (A_SCALE z is a deformed dancer's own) */
	if (pose) {
		for (int k = 0; k < 3; k++) {
			out[k] = (r[k] * (k == 2 && d->scale_z ? d->scale_z : d->scale)) >> 7;
		}
	} else {
		/* clip_sample_root returns the decoded root halved, with no character scale (/ 8 on a marker stage for all but the
		 * special dancer): dancer_root_rebase takes that off A_POS, while the pose puts the root back times the scale / 256.
		 * Each start or wrap so moves a dancer whose scale is not 128 by root x (scale - 128) / 256 (HIRO, 144: an eighth of
		 * the root; the real one's XFORM_T after a start is A_POS - root / 2) */
		int shift = 1;
		for (int dv = bust_battle_dancer_div(b, p); dv > 1; dv >>= 1) {
			shift++;
		}
		for (int k = 0; k < 3; k++) {
			out[k] = r[k] >> shift;
		}
	}
	/* a mirrored companion's pair clip (KAPO's 0x4d, data/dancers): dancer_cmd ticks with the placement turned by
	 * -/+pair_turn (rot_y_matrix, the rotation restored after), so the root motion turns: x' = c x + s z, z' = -s x + c z */
	int id = b->ctx.moveset[p];
	bust_char_def const *const cd = id >= 0 && id < BUST_ROSTER_MAX && bust_content_get()->loaded ? bust_content_dancer(bust_content_get(), id) : NULL;
	if (cd && cd->companion.on && cd->companion.mode == BUST_COMPANION_MIRROR && d->clip == cd->companion.pair_clip) {
		s32 const ang = p == 0 ? -cd->companion.pair_turn : cd->companion.pair_turn;
		f64 const rad = (f64)ang * 3.14159265358979 / 2048.0, cs = cos(rad), sn = sin(rad);
		s32 const x = out[0], z = out[2];
		out[0] = (s32)lround(cs * x + sn * z);
		out[2] = (s32)lround(-sn * x + cs * z);
	}
}

/* vec_lerp32 0x8004a920 per component: IR0 = wa, GPF on a (sf 1), IR0 = 0x1000 - wa, GPL on b (sf 1); IR saturates (lm 0). */
static s32 gte_lerp(s32 const a, s32 const b, int const wa)
{
	s64 mac = ((s64)(s16)a * wa) >> 12;
	mac = (mac * 4096 + (s64)(s16)b * (0x1000 - wa)) >> 12;
	return mac < -0x8000 ? -0x8000 : mac > 0x7fff ? 0x7fff : (s32)mac;
}

/* One tick of the placement, after the clip state: rebase on a new clip or a wrap, steer toward home, then A_POS. */
static void step_placement(bust_battle_state *const b, int p)
{
	bust_battle_dancer *const d = &b->dancer[p];
	/* dancer_ctrl_tick runs once a game frame: the rebase, the steering and render_driver's A_POS all on the even ticks,
	 * A_POS held on the odd ones (the real FRIE / KAPO's change every second vsync: an A_POS updated on odd ticks puts a
	 * clip's restart on a position one tick later in the clip than the original's, about 5 units a loop of the idle) */
	if ((b->clock.tick & 1) == 1 && d->placed) {
		return;
	}
	b->placed_from[p] = *d;
	b->placed_at[p] = b->clock.tick + 1;
	memcpy(d->pos_prev, d->pos, sizeof d->pos_prev);
	d->pos_tick = b->clock.tick;
	s32 rw[3], rp[3];
	root_world(b, p, rw, false);
	root_world(b, p, rp, true);
	int const kf = bust_battle_dancer_keyframe(b, p);
	bool const first = !d->placed;
	bool const restart = first || d->start_tick != d->root_start;
	bust_clip const *const cl = b->anim[p] && d->clip >= 0 && d->clip < b->anim[p]->clip_count ? &b->anim[p]->clips[d->clip] : NULL;
	bool const wrapped = !restart && bust_clip_wrapped(cl, (u32)d->root_kf, (u32)kf);
	if (restart || wrapped) {
		/* the port's: the Dance View's idle rebases at home. Its root ends a little off its start, so A_POS carried on loop
		 * after loop would walk off (about 1.6 units a second, to the steering's 480) */
		s32 const *const at = d->pin_home ? d->home : d->pos;
		/* dancer_root_rebase 0x8003166c: z times scale z / scale x when they differ (a flattened dancer) */
		s32 dz = at[2] - rw[2];
		if (d->scale_z && d->scale_z != d->scale && d->scale) {
			dz = dz * d->scale_z / d->scale;
		}
		d->xform_t[0] = at[0] - rw[0];
		d->xform_t[2] = dz;
	}
	d->placed = true;
	d->root_start = d->start_tick;
	d->root_kf = kf;
	/* follow_steer 0x80031714 (the game frame's pass, above) */
	s32 const dx = d->home[0] - d->pos[0], dz = d->home[2] - d->pos[2];
	/* `radius < SquareRoot0(dx * dx + dz * dz)` (0x8004a5e0, the 32-bit sum): the table's root keeps eight bits and is up
	 * to 0.5% low, so with the radius 480 the steering starts between 481.04 and 481.07 units (the real FRIE at (479, 44)
	 * from home is left alone, at (480, 32) steered; an exact root steers her a game frame early, 14 units for that frame) */
	/* the port's DANCER WANDERING: a smaller radius as set up (an attack's pin is left as it is) */
	s32 const radius = b->roam > 0 && d->follow_radius == d->follow_radius2 ? d->follow_radius >> b->roam : d->follow_radius;
	if (radius < bust_square_root0((s32)((u32)dx * (u32)dx + (u32)dz * (u32)dz))) {
		d->xform_t[0] -= (d->pos[0] - d->home[0]) >> 5;
		d->xform_t[2] -= (d->pos[2] - d->home[2]) >> 5;
	}
	/* pose_root_blend 0x8001604c, from render_driver after the steering: under a crossfade (weight w = the blend, capped:
	 * +0x43ea < 0x1000) A_POS eases toward XFORM_T + the pose's root through vec_lerp32 0x8004a920 (GTE GPF then GPL,
	 * sf 1, IR saturated to s16) */
	int w = d->blend < d->blend_cap && d->blend_cap > 0 ? d->blend : (d->blend_cap > 0 ? d->blend_cap : d->blend);
	/* the first frame (pose_valid 0) takes the weight 0x1000: a plain copy; a later start eases from where the dancer is */
	if (first || w >= 0x1000) {
		for (int k = 0; k < 3; k++) {
			d->pos[k] = d->xform_t[k] + rp[k];
		}
		return;
	}
	for (int k = 0; k < 3; k++) {
		d->pos[k] = gte_lerp(d->xform_t[k] + rp[k], d->pos[k], w);
	}
}

/* Starts clip `clip` on a dancer: stretched over `length` ticks (0 = the direct rate). */
static void start_clip(bust_battle_state *const b, int p, int const anim, int clip, u32 length, bool const looping, bool const slow_fade)
{
	bust_battle_dancer *d = &b->dancer[p];
	d->anim = anim;
	d->clip = clip >= 0 ? clip : BUST_CLIP_WAIT;
	if (b->anim[p] && d->clip >= b->anim[p]->clip_count) {
		d->clip = BUST_CLIP_WAIT;
	}
	d->start_tick = b->clock.tick;
	d->looping = looping;
	d->finished = false;
	/* dancer_cmd: a new clip crossfades from blend_start (0x400, step 0x100; the idle id 0x6a and a
	 * return to the neutral moves from a later clip use 0x200 and 0x40). */
	d->blend = d->blend_start = slow_fade ? 0x200 : 0x400;
	d->blend_step = slow_fade ? 0x40 : 0x100;
	/* no target duration: the direct rate (keyframes / 0.6 ticks) */
	d->direct = length == 0;
	if (!length && b->anim[p] && d->clip >= 0 && d->clip < b->anim[p]->clip_count) {
		length = direct_ticks(b->anim[p]->clips[d->clip].keyframes);
	}
	d->length = length ? length : 1;
}

static void set_dancer(bust_battle_state *const b, int p, int const anim, u32 const length, bool const looping)
{
	bust_battle_dancer *d = &b->dancer[p];
	int const cur = d->clip;
	if (anim == 0xa0 || anim == 0xa1) {
		d->links++;
	}
	d->pair_clip = -1;
	d->pending_ticks = 0;
	bool const slow = anim == ANIM_WAIT || (anim >= 0 && anim < 2 && cur > 1);
	int const first = bust_anim_pair_first(anim);
	if (first >= 0 || (anim >= 200 && anim <= 299)) {
		/* A two-part move: the first clip now at its natural speed, the second queued so that
		 * the pair fills the aimed duration (`duration - second_len * 10 / 6`). */
		int const second = bust_anim_pair_second(anim);
		start_clip(b, p, anim, first, 0, false, false);
		if (second >= 0 && b->anim[p] && second < b->anim[p]->clip_count) {
			u32 const len2 = b->anim[p]->clips[second].keyframes;
			s32 const pending = (s32)length - (s32)BUST_BY_REGION(len2 * 10u / 6u, len2 * 2u);   /* NTSC-U: 2 ticks a frame */
			d->pair_clip = second;
			d->pending_ticks = pending < 1 ? 1 : pending;
		}
		return;
	}
	int clip = bust_anim_clip_in_context(anim, cur);
	bust_char_def const *sp = special_of(b, p);
	if (sp && anim == sp->special.ready_anim) {
		d->xform_t[1] = 0; clip = sp->special.ready_clip;
	}   /* dancer_cmd: the special dancer's ready */
	start_clip(b, p, anim, clip, length, looping, slow);
}

/* Whether a two-part move's queued second clip starts now. dancer_cmd 0x80030160: every later game frame's call (start 0)
 * takes frame_dt (2) off pending_ticks and starts the clip once it is below 1; the frame that queued it takes nothing
 * (a real hit reaction's second clip comes 132 ticks after the first with 131 queued). */
static bool pair_due(bust_battle_state const *const b, bust_battle_dancer *d)
{
	if (d->pair_clip < 0 || d->pending_ticks <= 0 || (b->clock.tick & 1u) || b->clock.tick == d->start_tick) {
		return false;
	}
	d->pending_ticks -= 2;
	return d->pending_ticks < 1;
}

/* The finale's cheer: dancer_cmd(dancer, 1, 0xa0 + rand % 2, 0x1000, 0x2e9) in DS_FINALE_ENTER (0x8001be08): the clip lasts
 * 0x2e9 ticks, in time with the finale's song (0x2e9 is the clip's duration, not the blend cap) */
enum { FINALE_SKIP = BUST_PAD_START | BUST_PAD_CROSS | BUST_PAD_CIRCLE | BUST_PAD_SQUARE | BUST_PAD_TRIANGLE };
#define FINALE_CHEER_TICKS BUST_BY_REGION(0x2e9, 0x37f)   /* NTSC-U 895 (dancer_state_machine 0x8001fa3c) */

/* The anim ids of the intro: the idle and the "ready" clip. */
enum { ANIM_READY = 0x69 };
/* The stage's start cue (a voice in the stage's bank; player 0 only). */
enum { CUE_START = 0x3000 };
/* The ready clip starts this many vblanks before `pre`: of the chosen edition's (bust_settings_intro_poses), in this one's
 * ticks. */
enum { INTRO_READY_LEAD = 0x1db };
/* the longest the first beat waits for a ready clip (bust_battle_fit_intro); a longer clip is played faster */
enum { INTRO_MAX_S = 30 };

static int g_intro_poses = -1;
void bust_battle_set_intro_poses(int const edition) { g_intro_poses = edition; }

s32 bust_battle_intro_ticks(s32 const vblanks)
{
	int const e = g_intro_poses >= 0 ? g_intro_poses : bust_region_is_ntsc();
	f64 const hz = bust_region_vblank_hz_of(e ? BUST_REGION_NTSC_U : BUST_REGION_PAL);
	return (s32)((f64)vblanks * BUST_TICK_HZ / hz + 0.5);
}

s32 bust_battle_intro_pre(bust_battle_state const *const b)
{
	return (s32)bust_beat_time(&b->clock, 0) * 2 - (s32)bust_beat_time(&b->clock, 1);
}

bust_intro_banner bust_battle_intro_banner(bust_battle_state const *const b, bool const single_word)
{
	if (b->phase != BUST_PHASE_PLAY || b->intro[b->human] < 3) {
		return BUST_INTRO_BANNER_NONE;
	}
	s32 const pre = bust_battle_intro_pre(b), t = (s32)b->clock.tick;
	s32 const b0 = pre - bust_battle_intro_ticks(0x1db), b1 = pre - bust_battle_intro_ticks(0xeb);   /* the intro poses' edition */
	if (t >= b0 && t < b1 && !b->practice && !b->versus && b->tutorial != BUST_TUT_SOLO && (!b->free_play || single_word)) {
		return b->free_play ? BUST_INTRO_BANNER_SINGLE : BUST_INTRO_BANNER_STAGE;
	}
	if (t >= pre - 0x1db && t < pre + 5) {
		return BUST_INTRO_BANNER_READY;
	}
	/* the intro machine runs only before the first beat (decomp/c_80022958_turn.c) */
	if (t >= pre + 5 && t < (s32)bust_beat_time(&b->clock, 0)) {
		return BUST_INTRO_BANNER_GO;
	}
	return BUST_INTRO_BANNER_NONE;
}

static void play_cue(int slot, int id);

/* Player p's ready clip's natural length in ticks (0 without its clips). */
static s32 ready_ticks(bust_battle_state const *const b, int p)
{
	bust_anim const *const an = b->anim[p];
	int const rc = bust_anim_clip_in_context(ANIM_READY, b->dancer[p].clip);
	u32 const kf = an && rc >= 0 && rc < an->clip_count ? an->clips[rc].keyframes : 0;
	return (s32)BUST_BY_REGION(kf * 10u / 6u, kf * 2u);
}

void bust_battle_fit_intro(bust_battle_state *const b)
{
	if (!b) {
		return;
	}
	b->clock.start_tick -= (u32)b->intro_delay;
	b->intro_delay = 0;
	if (b->practice || b->stage < 0 || !b->clock.beats) {
		return;
	}
	s32 need = 0;
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		s32 const n = ready_ticks(b, p);
		if (n > need) {
			need = n;
		}
	}
	s32 const room = bust_battle_intro_pre(b) + 5 - 6;   /* the machine reaches the ready clip at tick 6 (states 0, 1, 2 on ticks 0, 2, 4) */
	s32 d = need - room;
	if (d <= 0) {
		return;
	}
	if (d > (s32)(INTRO_MAX_S * BUST_TICK_HZ)) {
		d = (s32)(INTRO_MAX_S * BUST_TICK_HZ);
	}
	d = (d + 1) & ~1;   /* the intro's machine runs on even ticks */
	b->intro_delay = d;
	b->clock.start_tick += (u32)d;
	bust_infof("battle: the first beat waits %d ticks for a ready clip of %d\n", (int)d, (int)need);
}

/* dancer_intro_machine (0x80024530, decomp/c_80022958_turn.c), run each tick
 * before the first beat: 0 start; 1 the idle clip; 2 at pre - 0x1db the ready
 * clip and the start cue; 3 when the ready clip ends the idle again; 4 at
 * pre + 5 the dance clip aimed at beat 4; 5 done. The banners and the ambience
 * fades are not modelled. */
static void intro_tick(bust_battle_state *const b)
{
	/* the intro's machine runs in the game frame's pass, as the turn handlers: its clips start on even ticks (an odd tick starts the
	 * ready clip a tick off the original's) */
	if (b->clock.tick & 1) {
		return;
	}
	s32 const pre = bust_battle_intro_pre(b);
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		bust_battle_dancer const *const d = &b->dancer[p];
		switch (b->intro[p]) {
		case 0:
			bust_ambience_rise(&b->amb, 6, 0x2d);   /* ambience_rise(6, 0x2d) */
			b->intro[p] = 1;
			break;
		case 1:
			/* the port's: the idle the round started at its tick 0 (the loading page's end) goes on; the original's
			 * restarted here at a load-dependent lead before its clock (mechanics/Placement.md) */
			if (d->anim != ANIM_WAIT || !d->looping) {
				set_dancer(b, p, ANIM_WAIT, 0, true);
			}
			b->intro[p] = 2;
			break;
		case 2: {
			s32 const lead = bust_battle_intro_ticks(INTRO_READY_LEAD), t = (s32)b->clock.tick;
			if (p == 0 && !b->intro_cue && t >= pre - lead) {
				b->intro_cue = true;
				play_cue(BUST_CUE_ANY_SLOT, CUE_START);
				bust_ambience_fall(&b->amb, 0x32, 0xf);
			}
			/* the port's, for a ready clip longer than the lead (a dancer of the content's own: the disc's all fit): it starts
			 * that much earlier, the first beat having waited for it (bust_battle_fit_intro); one that still would not end by the
			 * dance clip (pre + 5: past the wait's cap) is played faster to end there */
			s32 const natural = ready_ticks(b, p);
			s32 const start = natural > lead ? pre + 5 - natural : pre - lead;
			if (t >= start) {
				s32 const room = pre + 5 - t;
				set_dancer(b, p, ANIM_READY, natural > room && room > 0 ? (u32)room : 0, false);
				b->intro[p] = 3;
			}
			break;
		}
		case 3:
			/* The generic clip-end handling puts the idle back when the ready clip ends. */
			if (d->anim == ANIM_WAIT) {
				b->intro[p] = 4;
			}
			break;
		case 4:
			if ((s32)b->clock.tick >= pre + 5) {
				u32 const len = bust_beat_time(&b->clock, 4) - bust_beat_time(&b->clock, 0);
				set_dancer(b, p, 0, len, false);
				bust_ambience_fall(&b->amb, 0x32, 7);
				b->intro[p] = 5;
			}
			break;
		default:
			break;
		}
	}
}

static bool g_alt_song;

void bust_battle_set_alt_song(bool const alt) { g_alt_song = alt; }
bool bust_battle_alt_song(void) { return g_alt_song; }

void bust_battle_set_mods(bust_mods const *const m)
{
	if (m) {
		g_mods = *m;
	} else {
		memset(&g_mods, 0, sizeof g_mods);
	}
}

static bust_records const *g_records;
void bust_battle_set_records(bust_records const *const r) { g_records = r; }

/* mode13_skip_check (0x80021390): in the 1P mode (mode 13: not versus, Free Play, practice or the attract battle), the
 * human's pad with L2 held and Select newly pressed, every dancer cleared: the round ends as won (mode_stage 2 and PF_AHEAD,
 * then mode13_exit's ladder step). */
static bool level_skip(bust_battle_state *const b)
{
	if (!b->rules || b->versus || b->free_play || b->practice || b->demo || !g_records || !bust_records_all_cleared(g_records)) {
		return false;
	}
	bust_pad_history const *const h = &b->ctx.pad[b->human];
	bust_pad_entry const *const e = &h->ring[h->cursor];
	if (!(e->held & BUST_PSX_L2) || !(e->rise & BUST_PSX_SELECT)) {
		return false;
	}
	bust_battle_ctx *const c = &b->ctx;
	c->ps[b->human].flags |= BUST_PF_AHEAD;
	b->ladder.ai_level = c->ai_counter;
	b->result = bust_ladder_round_end(&b->ladder, true, c->score[b->human]);
	c->ai_counter = b->ladder.ai_level;
	b->phase = BUST_PHASE_DONE;
	return true;
}

/* beat_table_build (0x800253d0): with the alternate-song flag the chart is `stage + 12` (the stage's own chart ids: a custom
 * slot's follow the disc's, script/content.h); the clock and the move stream started on it. */
static void bind_chart(bust_battle_state *const b)
{
	bust_stage_def const *const sdef = bust_content_stage(b->stage);
	b->chart = sdef ? (g_alt_song ? sdef->alt_chart : sdef->chart) : b->stage >= 0 && b->stage < BUST_STAGE_COUNT && g_alt_song ? b->stage + 12 : b->stage;
	if (b->chart >= 0 && b->chart < BUST_CONTENT_CHARTS) {
		bust_beat_start_stage(&b->clock, b->chart);
		bust_chart_stream_start(&b->stream, b->chart);
	}
	b->intro_delay = 0;   /* the clock is the chart's again */
	bust_battle_fit_intro(b);
	b->ctx.pad_match_param = bust_ctx_match_param(&b->clock);
}

void bust_battle_set_stage(bust_battle_state *const b, int const stage)
{
	b->stage = stage;
	bind_chart(b);
}

/* The mods apply against the computer only: not two humans, practice or the attract battle. */
static bool mods_apply(bust_battle_state const *const b) { return b->rules && !b->versus && !b->practice && !b->demo && !b->tutorial && bust_mods_any(&g_mods); }

static void begin_round(bust_battle_state *const b)
{
	/* The original's rand() is not reseeded per round: the state carries on. */
	bust_rng rng = b->ctx.rng;
	bust_ctx_init(&b->ctx, &b->data, &b->clock);
	b->ctx.rng = rng;
	b->music_fade_request = 0;
	b->mods_started = false;
	b->cd_state = 0;
	memset(b->fx, 0, sizeof(b->fx));
	memset(b->fx_sprite_count, 0, sizeof(b->fx_sprite_count));
	bust_ambience_init(&b->amb);
	b->amb_level = -1;
	b->amb_start = true;   /* ambience_init (0x8002673c) starts the pair at level 7 */
	b->fin_state = 0;
	b->fin_due = false;
	b->fin_skipped = false;
	b->fin_music_clock = 0;
	b->fin_parked = false;
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		b->end_state[p] = 0; b->end_turn[p] = false;
	}
	b->end_banner = false;
	b->song_request = -1;
	b->music_ended = false;
	b->cd_step = 0;
	b->cd_quit = false;
	b->tie = false;
	b->ctx.active_player = b->human;
	if (b->net.on) {
		bust_net_sync_round(&b->net);
	}
	b->ctx.ai_counter = b->ladder.ai_level;
	b->ctx.moveset[0] = b->ladder.moveset[0];
	b->ctx.moveset[1] = b->ladder.moveset[1];
	/* a marker stage's homes are its own: the loader sets them again on one (bust_battle_set_markers); the next stage after
	 * ROBO's would leave both dancers floating at its markers' height */
	b->markers_on = false;
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		place_dancer(b, p);
	}
	/* beat_table_build (0x800253d0): with the alternate-song flag the chart is `stage + 12` (the stage's own chart ids:
	 * a custom slot's follow the disc's, script/content.h) */
	bind_chart(b);
	/* chart_move_build step 0: the counter is saved for a retry. */
	b->ladder.ai_level_saved = b->ladder.ai_level;
	b->reaction_pending = REACTION_NONE;     /* beat_table_build */
	b->beat_seen = 0;
	b->bar = 0;
	b->phase = BUST_PHASE_PLAY;
	b->result = BUST_ROUND_NEXT;
	b->running = true;
	b->hud_count[0] = b->hud_count[1] = 0;
	memset(b->intro, 0, sizeof(b->intro));
	b->intro_cue = false;
	b->practice_total = b->practice_hits = b->practice_finish = b->practice_turns = 0;
	b->practice_cursor = 4;
	b->practice_mark = 0;
	b->practice_msg = b->practice_msg_show = -1;
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		b->miss_on[p] = b->miss_show[p] = false; b->miss_timer[p] = 0;
	}
	b->practice_msg_timer = 0;
	b->practice_pad_prev = 0;
	b->levelup_shown = false;
	b->levelup_timer = -1;
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		b->dancer[p].anim = ANIM_WAIT;
		b->dancer[p].blend_cap = 0x1000;
		set_dancer(b, p, ANIM_WAIT, 0, true);
	}
}

void bust_battle_start(bust_battle_state *const b, bust_assets *const assets, u32 const seed,
	int const human_dancer, int const difficulty, int const forced_stage)
{
	bust_exe exe;
	memset(b, 0, sizeof(*b));
	bust_content_ensure_default(assets);   /* the charts and the stages are content */
	b->human = 0;
	b->stage = -1;
	b->rules = bust_rules_data(&b->data);   /* the rule tables are content (script/rules.h) */
	if (b->rules) {
		bust_data_load_lang(&b->data, bust_exe_open(&exe, assets) ? &exe : NULL);
	} else {
		bust_log("battle: the content has no rule tables (rules.bdat); the battle runs without rules\n");
		memset(&b->data, 0, sizeof(b->data));
	}
	bust_ctx_init(&b->ctx, &b->data, &b->clock);
	bust_rng_seed(&b->ctx.rng, seed ? seed : 1);
	bust_ladder_init(&b->ladder, &b->ctx.rng, difficulty, b->human, human_dancer);
	if (b->rules) {
		int const opp = bust_ladder_opponent(&b->ladder, &b->data);
		int const forced_base = bust_stage_base(forced_stage);
		int forced_opp = bust_stage_dancer(forced_stage);   /* the stage's own dancer (a custom slot: its base's) is the opponent */
		if (forced_stage >= 0 && forced_opp < 0 && bust_content_stage(forced_stage)) {
			forced_opp = opp;   /* a stage no dancer owns (the debug stage): the ladder's opponent */
		}
		if (forced_stage >= 0 && forced_base >= 0 && forced_opp >= 0) {
			/* A forced first opponent: the ladder's mirror rule still applies. */
			b->ladder.stage_id = forced_base;
			b->ladder.moveset[1 - b->human] = forced_opp;
			s32 const mine = bust_dancer_mirror_id(b->ladder.moveset[b->human]);
			b->ladder.alt_costume[1 - b->human] = (u8)(mine == forced_opp);
			b->stage = forced_stage;
		} else {
			b->stage = bust_dancer_stage(opp);   /* -1: a character without a stage (the round's load says so) */
		}
	} else {
		b->stage = forced_stage >= 0 ? forced_stage : 0;
		b->ladder.moveset[b->human] = human_dancer;
		b->ladder.moveset[1 - b->human] = b->stage;
	}
	begin_round(b);
}

void bust_battle_set_order(bust_battle_state *const b, s8 const *const order, s8 const *const venue, int const len)
{
	bust_ladder_set_order(&b->ladder, order, venue, len);
	if (!b->rules || b->ladder.cursor != 0) {
		return;
	}
	{ int const o = bust_ladder_opponent(&b->ladder, &b->data); b->stage = bust_ladder_stage(&b->ladder, o); }   /* the first opponent again, from the new order */
	begin_round(b);
}

void bust_battle_start_versus(bust_battle_state *const b, bust_assets *const assets, u32 const seed,
	int const dancer0, int const dancer1, int const costume0, int const costume1, int const stage)
{
	bust_battle_start(b, assets, seed, dancer0, 1, stage);
	b->versus = true;
	b->ladder.moveset[0] = dancer0;
	b->ladder.moveset[1] = dancer1;
	/* The select's costumes (frontend.c v_costume); a caller passing none for the same dancer twice gets the select's
	 * same-dancer rule: the second in B. */
	b->ladder.alt_costume[0] = (u8)(costume0 != 0);
	b->ladder.alt_costume[1] = (u8)(costume1 || (!costume0 && dancer0 == dancer1));
	b->ctx.moveset[0] = dancer0;
	b->ctx.moveset[1] = dancer1;
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		place_dancer(b, p);
	}
}

/* A round outside the ladder: the two dancers chosen, the second in the other costume when both are the same, placed. */
static void free_pair(bust_battle_state *const b, int const dancer0, int const dancer1)
{
	b->free_play = true;
	b->ladder.moveset[0] = dancer0;
	b->ladder.moveset[1] = dancer1;
	b->ladder.alt_costume[1] = (u8)(dancer0 == dancer1);
	b->ctx.moveset[0] = dancer0;
	b->ctx.moveset[1] = dancer1;
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		place_dancer(b, p);
	}
}

void bust_battle_start_free(bust_battle_state *const b, bust_assets *const assets, u32 const seed, int const dancer0, int const dancer1, int const difficulty)
{
	bust_battle_start(b, assets, seed, dancer0, difficulty, bust_battle_vs_stage(dancer1));
	free_pair(b, dancer0, dancer1);
}

/* A Tutorial part's state over a round begun: SOLO's endless clock and bare HUD, DUEL's whole one. */
static void tutorial_part(bust_battle_state *const b, int const part)
{
	b->tutorial = (u8)part;
	b->tut_free = false;
	b->tut_banner_off = false;
	b->tut_level_pin = part == BUST_TUT_SOLO;
	b->tut_attack_off[0] = b->tut_attack_off[1] = true;
	b->tut_attack_kept[0] = b->tut_attack_kept[1] = -1;
	b->tut_hud = part == BUST_TUT_SOLO ? BUST_TUT_HUD_BAR : BUST_TUT_HUD_ALL;
	b->tut_free_release = false;
	b->tut_gauge_floor = 0;
	b->tut_prompts_show = false;
	memset(b->tut_shade, 0x80, sizeof b->tut_shade);
	bust_beat_set_loop(&b->clock, part == BUST_TUT_SOLO);
	b->ladder.ai_level = 0;
	b->ctx.ai_counter = 0;
}

void bust_battle_start_tutorial(bust_battle_state *const b, bust_assets *const assets, u32 const seed, int const dancer0, int const dancer1)
{
	bust_battle_start(b, assets, seed, dancer0, 0, bust_battle_vs_stage(dancer0));
	b->tutorial = BUST_TUT_SOLO;   /* the Tutorial's giant rule, before the dancers are placed */
	free_pair(b, dancer0, dancer1);
	tutorial_part(b, BUST_TUT_SOLO);
}

void bust_battle_tutorial_duel(bust_battle_state *const b)
{
	if (!b || !b->tutorial) {
		return;
	}
	begin_round(b);
	tutorial_part(b, BUST_TUT_DUEL);
}

void bust_battle_force_end(bust_battle_state *const b, bool const win)
{
	if (!b || !b->running || b->phase == BUST_PHASE_DONE || b->practice) {
		return;
	}
	int const h = b->human, o = 1 - h;
	b->ctx.score[h] = win ? 999999 : 0;
	b->ctx.score[o] = win ? 0 : 999999;
	if (b->phase == BUST_PHASE_PLAY) {
		/* the song's end now: what the stream's end does (beat_handler), then the end machines compare the scores */
		b->phase = BUST_PHASE_SONG_END;
		b->ps_at_end[0] = b->ctx.ps[0]; b->ps_at_end[1] = b->ctx.ps[1];
		bust_player_reset(&b->ctx, 0);
		bust_player_reset(&b->ctx, 1);
		b->hud_count[0] = b->hud_count[1] = 0;
		for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
			b->dancer[p].finished = false; b->dancer[p].looping = false;
			b->dancer[p].start_tick = b->clock.tick; b->dancer[p].length = 1;
		}
	}
}

void bust_battle_set_human_costume(bust_battle_state *const b, bool const costume_b)
{
	int const p = b->human, o = 1 - p;
	b->ladder.alt_costume[p] = costume_b ? 1 : 0;
	/* chart_move_build's mirror rule for the opponent already picked, with the human's costume now known */
	if (!b->versus && b->ladder.moveset[o] >= 0) {
		b->ladder.alt_costume[o] = (u8)(bust_dancer_mirror_id(b->ladder.moveset[p]) == b->ladder.moveset[o] ? (b->ladder.alt_costume[p] + 1) & 1 : 0);
	}
}

void bust_battle_set_ai_level(bust_battle_state *const b, u8 const level)
{
	b->ladder.ai_level = b->ladder.ai_level_saved = level;
	b->ctx.ai_counter = level;
}

void bust_battle_set_pad2(bust_battle_state *const b, u32 const held) { b->pad_held2 = held; }

void bust_battle_start_demo(bust_battle_state *const b, bust_assets *const assets, u32 const seed, int const demo_round)
{
	/* the row and its stage from the EXE's table (a first start without rules falls back to stage 0) */
	bust_battle_start(b, assets, seed, 0, 1, -1);
	int row = demo_round & 3;
	int const stage = b->rules ? b->data.ladder[row][0] : 0;
	bust_rng r;
	bust_rng_seed(&r, seed ? seed : 1);
	/* the player is one of the dancers open without a record (rand() % 10 in the original: ids 0..9, the ones with no
	 * needs_clear / needs_unlock), never the stage's own */
	int open[BUST_ROSTER_MAX], n = 0;
	for (int id = 0; id < bust_roster_count(); id++) {
		if (bust_content_character_id(id) && bust_records_dancer_open(NULL, id)) {
			open[n++] = id;
		}
	}
	int d0 = 0;
	if (n > 1 || (n == 1 && open[0] != stage)) {
		do {
			d0 = open[bust_rand(&r) % n];
		} while (d0 == stage);
	}
	bust_battle_free(b);   /* the first start was only for the row's table */
	bust_battle_start(b, assets, seed, d0, 1, bust_dancer_stage(stage));   /* `stage` is the row's first opponent */
	b->demo = true;
	b->ladder.moveset[0] = d0;
	b->ladder.moveset[1] = stage;
	b->ladder.alt_costume[0] = b->ladder.alt_costume[1] = 0;
	b->ctx.moveset[0] = d0;
	b->ctx.moveset[1] = stage;
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		place_dancer(b, p);
	}
	b->ladder.ai_level = 0x32;   /* branch_byte = 0x32 */
	b->ctx.ai_counter = 0x32;
}

/* The debug autoplay's move (F5): what a player following the HUD enters at the confirm, at the level b->autoplay (F6). An
 * attack pending on it is dodged (the dodge code 0xaa); otherwise the HUD's last prompt row (the second row, the level-gated
 * move, when it shows; the first move when there is no last one), LOW its first; it never attacks (the HUD never prompts an
 * attack). */
static s32 autoplay_move(bust_battle_state const *const b, int p)
{
	bust_player_state const *const ps = &b->ctx.ps[p];
	if (ps->flags & BUST_PF_STEAL_PENDING) {
		return BUST_CODE_STEAL;
	}
	u32 const turn = BUST_BG_TURN(b->ctx.gate);
	if (turn != 0 && turn != (u32)p + 1) {
		return -1;
	}
	if (turn == (u32)p + 1 && b->rules && !(ps->flags & BUST_PF_CHAIN_ACTIVE)) {
		/* a chain start in its own turn: the tier (codes 50 / 60 / 70, four moves each; 50 is the chain the HUD does not
		 * prompt) whose moves that still fit in the section (a move a bar) score the most: in a four-bar solo that is the
		 * hidden chain, in a two-bar one the prompted second row */
		int m = b->ctx.moveset[p], fit = b->ctx.beat_countdown / 4, best = 2;
		if (fit < 1) {
			fit = 1;
		}
		if (fit > 4) {
			fit = 4;
		}
		/* BEST weighs the hidden chain (tier 0) too; GOOD the prompted ones' best, LOW their worst */
		bool const low = b->autoplay == BUST_AUTO_LOW;
		s32 best_sum = low ? 0x7fffffff : -1;
		for (int tier = b->autoplay == BUST_AUTO_BEST ? 0 : 1; m >= 0 && m < BUST_ROSTER_MAX && tier < 3; tier++) {
			s32 sum = 0;
			for (int k = 0; k < fit; k++) {
				sum += b->data.set[m][tier * 4 + k].score;
			}
			if (low ? sum < best_sum : sum > best_sum) {
				best_sum = sum; best = tier;
			}
		}
		return 50 + 10 * best;
	}
	if (b->hud_count[p] < 1) {
		return -1;
	}
	s32 const code = b->hud[p][b->autoplay == BUST_AUTO_LOW ? 0 : b->hud_count[p] - 1].code;   /* the second row when shown: the level-gated move scores about 3x (FRIE: 108514 against 30100) */
	return code < 0 ? 1 : code;
}

static void refresh_hud(bust_battle_state *b, int p);

int bust_battle_practice_input(bust_battle_state *const b, u32 const pressed)
{
	if (!bust_practice_select_shown(b)) {
		return 0;
	}
	bust_player_state *const ps = &b->ctx.ps[b->human];
	int lvl = ps->level, nl = lvl;
	if (pressed & BUST_PAD_LEFT) {
		nl--;
		if (nl < 0) {
			nl = 0;
		}
	}
	if (pressed & BUST_PAD_RIGHT) {
		nl++;
		if (nl > 6) {
			nl = 6;
		}
	}
	ps->level = (s16)nl;
	if (pressed & BUST_PAD_CROSS) {
		b->practice_done = true; return 0x24;
	}   /* the play waits for the first beat */
	return nl != lvl ? 0x1f : 0;
}

bool bust_practice_select_shown(bust_battle_state const *const b)
{
	return b && b->practice && b->practice_select && !b->practice_done;
}

bool bust_battle_hud_on(bust_battle_state const *const b)
{
	return b && b->phase == BUST_PHASE_PLAY && b->intro[0] >= BUST_INTRO_HUD;
}

int bust_battle_vs_stage(int const dancer)
{
	return bust_dancer_stage(dancer);   /* mode22_init: data/dancers stage; -1 without one */
}

void bust_battle_start_practice(bust_battle_state *const b, bust_assets *const assets, u32 const seed,
	int const dancer, int const start_level)
{
	int const stage = bust_battle_vs_stage(dancer);
	bust_battle_start(b, assets, seed, dancer, 1, stage);
	b->practice = true;
	b->practice_select = true;
	b->practice_done = false;
	b->ctx.ps[b->human].level = (s16)(start_level < 0 ? 0 : start_level > 6 ? 6 : start_level);
	b->levelup_timer = -1;
}

s32 bust_practice_playhead(bust_battle_state const *const b) { return bust_practice_playhead_at(b, 0.0f); }

/* At the drawn time (render_sub, the part of a tick past the clock: the smooth types draw between ticks), as a float. */
s32 bust_practice_playhead_at(bust_battle_state const *const b, f32 sub)
{
	if (sub > 0.0f) {
		f32 const t0 = (f32)bust_beat_time(&b->clock, (u32)(b->practice_cursor - 4));
		f32 const span = (f32)bust_beat_time(&b->clock, (u32)b->practice_cursor) - t0;
		if (span <= 0.0f) {
			return 0;
		}
		return (s32)(((f32)b->clock.tick + sub - t0) / span * (f32)0xaa);
	}
	/* ((music_clock - t0) * 0x1000 / span) * 0xaa >> 12, the window being beat_times[cursor - 4 .. cursor] */
	s32 const t0 = (s32)bust_beat_time(&b->clock, (u32)(b->practice_cursor - 4));
	s32 const span = (s32)bust_beat_time(&b->clock, (u32)b->practice_cursor) - t0;
	if (span <= 0) {
		return 0;
	}
	s32 px = (s32)(((u32)((s32)b->clock.tick - t0) * 0x1000u) / (u32)span * 0xaau);   /* the MIPS multiply's low word: it wraps */
	if (px < 0) {
		px += 0xfff;
	}
	return (s16)(px >> 12);
}

s32 bust_practice_rate(bust_battle_state const *const b)
{
	return b->practice_turns > 0 ? b->practice_hits * 100 / b->practice_turns : 0;
}

s32 bust_practice_total(bust_battle_state const *const b)
{
	s32 const third = (s16)(b->practice_turns / 9);
	if (third <= 0) {
		return bust_practice_rate(b);
	}
	return bust_practice_rate(b) + ((b->practice_total / 24000) * 100) / third + (b->practice_finish * 100) / third;
}

int bust_battle_steps_entered(bust_battle_state const *const b, int const p, int const row)
{
	if (!b || p < 0 || p >= BUST_BATTLE_PLAYERS || row < 0 || row >= b->hud_count[p] || row >= 2) {
		return 0;
	}
	/* The confirm matches over the window ending at its own tick: of the presses held now, only those still inside it then
	 * count. A press before that (the previous move's) is not a step of this one, whatever it matched now. */
	int const window = (int)b->ctx.pad_match_param + b->ctx.pad_scan_skip;
	int const frames = window - ((int)bust_beat_next_confirm(&b->clock) - (int)b->clock.tick);
	if (frames <= 0) {
		return 0;
	}
	bust_steps const *const st = &b->hud[p][row].steps;
	int const n = bust_match_progress(&b->ctx.pad[p], st, frames < window ? frames : window);
	return n < st->len - 1 ? n : st->len - 1;   /* the last step is the confirm, pressed at the beat: never marked */
}

int bust_battle_code_face(bust_battle_state const *const b, int const p, s32 const code)
{
	if (!b || p < 0 || p >= BUST_BATTLE_PLAYERS || !b->rules || !b->data.free_lists) {
		return 0;
	}
	int const m = b->ctx.moveset[p];
	if (m < 0 || m >= BUST_ROSTER_MAX) {
		return 0;
	}
	bust_match_set const *const set = bust_data_free_list(&b->data, m);
	for (int s = 0; s < BUST_MATCH_SLOTS; s++) {
		if (!set->slot[s].present) {
			continue;
		}
		for (int i = 0; i < set->slot[s].count; i++) {
			if (set->slot[s].rec[i].code == code) {
				u8 const mask = b->data.slot_mask[s];
				return mask & (u8)-mask;   /* its lowest face */
			}
		}
	}
	return 0;
}

bool bust_battle_attack_ready(bust_battle_state const *const b, int const p)
{
	if (!b || p < 0 || p >= BUST_BATTLE_PLAYERS || b->practice || (b->tutorial && b->tut_attack_off[p])) {
		return false;
	}
	bust_player_state const *const ps = &b->ctx.ps[p];
	return BUST_BG_TURN(b->ctx.gate) == 0 && ps->energy >= 1 && b->ctx.beat_countdown + 3 >= 8
		&& !(ps->flags & (BUST_PF_WINDUP | BUST_PF_SPECIAL_DONE));
}

bool bust_battle_attack_button_side(bust_battle_state const *const b, int const p)
{
	return b && !b->practice && (p == b->human || b->versus);
}

void bust_battle_free(bust_battle_state *const b)
{
	if (b && b->rules) {
		bust_data_free(&b->data);
	}
	if (b) {
		b->rules = false;
		bust_net_sync_free(&b->net);
	}
}

void bust_battle_bind_anims(bust_battle_state *const b, bust_anim const *const p0, bust_anim const *const p1)
{
	b->anim[0] = p0;
	b->anim[1] = p1;
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		set_dancer(b, p, b->dancer[p].anim, 0, b->dancer[p].looping);
	}
	bust_battle_fit_intro(b);
}

void bust_battle_dview_place(bust_battle_state *const b)
{
	/* dancer_ctrl_setup, scene kind 4: x 0 (dancer 10: +0x100 / -0x100 by side) */
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		bust_battle_dancer *const d = &b->dancer[p];
		place_dancer(b, p);
		bust_char_def const *const cd = bust_content_character_id(b->ctx.moveset[p]);
		s32 x = cd && cd->couple.on ? cd->couple.dance_view_x : 0;
		if (b->markers_on && !d->giant) {
			x = d->home[0];   /* a marker stage's small dancer keeps its building (the port's: at x 0 it would hang between two) */
		} else {
			x = p == 0 ? x : -x;
		}
		d->home[0] = x;
		for (int k = 0; k < 3; k++) {
			d->xform_t[k] = d->pos[k] = d->home[k];
		}
	}
}

void bust_battle_dview_move(bust_battle_state *const b, int p, int const anim, u32 const length, bool const idle)
{
	b->dancer[p].pin_home = idle;
	set_dancer(b, p, anim, length, false);
}

void bust_battle_dview_step(bust_battle_state *const b, int const dt)
{
	for (int t = 0; t < dt; t++) {
		b->clock.tick++;
		for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
			bust_battle_dancer *const d = &b->dancer[p];
			if (pair_due(b, d)) {
				int const second = d->pair_clip;
				d->pair_clip = -1;
				start_clip(b, p, d->anim, second, 0, false, false);
			}
			if ((b->clock.tick & 1) == 0) {
				d->blend += d->blend_step;   /* a game frame's step, as in the battle */
			}
			if (d->blend > 0x1000) {
				d->blend = 0x1000;
			}
			if (!d->finished && !d->looping && d->pair_clip < 0 && b->clock.tick - d->start_tick >= d->length) {
				d->finished = true;
			}
			step_placement(b, p);
		}
	}
}

void bust_battle_set_pad(bust_battle_state *const b, u32 const held) { b->pad_held = held; }

void bust_battle_set_scale_z(bust_battle_state *const b, int p, int z, bool const same_frame)
{
	if (p < 0 || p >= BUST_BATTLE_PLAYERS || b->dancer[p].scale_z == z) {
		return;
	}
	if (same_frame && b->placed_at[p] == b->clock.tick + 1) {
		b->dancer[p] = b->placed_from[p];
		b->dancer[p].scale_z = z;
		step_placement(b, p);
	} else {
		b->dancer[p].scale_z = z;
	}
}

int bust_battle_dancer_clip(bust_battle_state const *const b, int const player)
{
	return b->dancer[player & 1].clip;
}

/* A timed clip's frame `el` ticks after its start, as dancer_ctrl_tick (0x800319c8) counts it: a 4.28 rate added every
 * tick, fitted by dancer_rate_fit (0x800318e4) so the clip reaches each sync point of its header after its share of the
 * `length` ticks (`length * idx / n - length * prev / n`; the last segment's target is the clip's last frame, len - 1),
 * re-fitted when a segment's ticks run out; then the frame wraps at the clip's length (or holds at its last frame). The
 * frame plus the fraction (A_SUBFRAME). Stretching the clip linearly over `length` (all its keyframes, no sync points)
 * runs every timed move off the original's frames and ends the idle's loop on another root, so each wrap's rebase moves
 * the dancers less than the original's. */
/* The clip's frame clock `el` ticks after its start, unwrapped, with its 28-bit fraction and the rate then in force. */
static void timed_clip_clock(bust_clip const *const c, u32 const length, u32 const el, u32 *const frame_out, u32 *const frac_out, u32 *const rate_out)
{
	u32 const len = c->keyframes;
	u32 const n = c->nsync ? c->nsync : 1;
	u32 frame = 0, frac = 0, rate = 0, sync_idx = 0, last_target = 0;
	s32 resync = -1;
	/* dancer_rate_fit: clip_next_sync from sync_idx (zero entries skipped), the segment's ticks, the rate */
#define RATE_FIT() do { \
		u32 idx = sync_idx, target = len ? len - 1 : 0; \
		for (;;) { \
			if (n - 1 <= idx) { \
				target = len ? len - 1 : 0; idx = n; break; \
			} \
			u32 v = c->sync[idx < BUST_MAX_SYNC ? idx : BUST_MAX_SYNC - 1]; \
			idx++; \
			if (v) { \
				target = v; break; \
			} \
		} \
		u32 ticks = (length * idx) / n - (length * sync_idx) / n; \
		if (!ticks) { \
			ticks = 1; \
		} \
		rate = ((u32)(target - last_target) * 0x1000u / ticks) << 16; \
		resync = n == idx ? -1 : (s32)ticks; \
		sync_idx = idx; \
		last_target = target; \
	} while (0)
	RATE_FIT();
	for (u32 t = 0; t < el; t++) {
		u32 const sum = frac + rate;
		frame += sum >> 28;
		frac = sum & 0xfffffffu;
		if (resync != -1) {
			resync--;
			if (resync == 0) {
				RATE_FIT();
			}
		}
	}
#undef RATE_FIT
	*frame_out = frame;
	*frac_out = frac;
	*rate_out = rate;
}

static f64 timed_clip_pos(bust_clip const *const c, u32 const length, u32 el)
{
	u32 frame, frac, rate;
	timed_clip_clock(c, length, el, &frame, &frac, &rate);
	u32 const len = c->keyframes;
	if (len && frame >= len) {
		frame = c->hold ? len - 1 : frame % len;
	}
	return (f64)frame + (f64)frac / (f64)(1u << 28);
}

/* dancer_clip_status (0x800317dc) bit 0: the clip is over when its frame plus the frames two game frames add
 * ((frac + rate * frame_dt * 2) >> 28) reaches its length; the callers then start the next clip a game frame or two before
 * the last frame would show (the intro's ready clip hands over to the idle at the real 438, not at 440 for the clip's whole length) */
static bool clip_over(bust_battle_state const *const b, int p)
{
	bust_battle_dancer const *const d = &b->dancer[p];
	bust_anim const *const a = b->anim[p];
	u32 el = b->clock.tick - d->start_tick;
	/* a timed clip's follow-up is the beat's command, not this test (the idle's loops restart on the beat) */
	if (!d->direct || !a || d->clip < 0 || d->clip >= a->clip_count || !a->clips[d->clip].keyframes) {
		return el >= d->length;
	}
	bust_clip const *const c = &a->clips[d->clip];
	/* the status is read by a game frame's handlers and the command they raise takes effect at the next game frame's tick:
	 * the clock a game frame back */
	u32 const e = el >= 2 ? el - 2 : 0;
	u64 const acc = (u64)e * DIRECT_RATE;
	u32 const frame = (u32)(acc >> 28), frac = (u32)(acc & 0xfffffffu);
	/* three ticks ahead (fitted to the played rounds of the real game, Placement.md "Other dancers": four ended HEAT's clip 74
	 * a game frame early against KITY, the idle showing before the next command; two ends others late) */
	u32 const ahead = (u32)(((u64)frac + (u64)DIRECT_RATE * 3u) >> 28);
	return c->keyframes <= frame + ahead || el >= d->length;
}

int bust_battle_dancer_keyframe(bust_battle_state const *const b, int const player)
{
	bust_battle_dancer const *const d = &b->dancer[player & 1];
	bust_anim const *const a = b->anim[player & 1];
	if (!a || d->clip < 0 || d->clip >= a->clip_count) {
		return 0;
	}
	bust_clip const *const c = &a->clips[d->clip];
	if (!c->keyframes) {
		return 0;
	}
	u32 el = b->clock.tick - d->start_tick;
	if (d->looping) {
		return (int)((((u64)el * DIRECT_RATE) >> 28) % c->keyframes);
	}
	/* a timed move: the original's fitted rate; one with no duration at the direct rate */
	if (el >= d->length) {
		el = d->length - 1;
	}
	if (d->direct) {
		u32 const f = (u32)(((u64)el * DIRECT_RATE) >> 28); return (int)(f < c->keyframes ? f : c->keyframes - 1u);
	}
	return (int)timed_clip_pos(c, d->length, el);
}

void bust_battle_dancer_pose(bust_battle_state const *const b, int const player, int *const clip, int *const f0, int *const f1,
	f32 *const frac, int *const blend)
{
	bust_battle_dancer_pose_at(b, player, 0.0f, clip, f0, f1, frac, blend);
}

static void dancer_pose(bust_battle_state const *b, int player, u32 ahead, f32 at, int *clip, int *f0, int *f1, f32 *frac, int *blend);

void bust_battle_dancer_pose_at(bust_battle_state const *const b, int const player, f32 const at, int *const clip, int *const f0, int *const f1,
	f32 *const frac, int *const blend)
{
	dancer_pose(b, player, 0, at, clip, f0, f1, frac, blend);
}

f32 bust_battle_clip_frame(bust_battle_state const *const b, int const player, u32 const tick)
{
	bust_anim const *const a = b->anim[player & 1];
	int clip, f0, f1, blend;
	f32 frac;
	dancer_pose(b, player, tick - b->clock.tick, 0.0f, &clip, &f0, &f1, &frac, &blend);
	u32 const rate = a && clip >= 0 && clip < a->clip_count && a->clips[clip].rate ? a->clips[clip].rate : 1;
	return ((f32)f0 + (f32)(f1 - f0) * frac) * (f32)rate;   /* scene.c bust_actor_apply_pose's */
}

void bust_battle_dancer_pose_ahead(bust_battle_state const *const b, int const player, u32 const ticks, int *const clip, int *const f0, int *const f1,
	f32 *const frac, int *const blend)
{
	dancer_pose(b, player, ticks, 0.0f, clip, f0, f1, frac, blend);
	/* the crossfade as far on: a step a game frame */
	bust_battle_dancer const *const d = &b->dancer[player & 1];
	int w = d->blend + d->blend_step * (int)(ticks / 2);
	if (w > 0x1000) {
		w = 0x1000;
	}
	*blend = w < d->blend_cap && d->blend_cap > 0 ? w : (d->blend_cap > 0 ? d->blend_cap : w);
}

/* The pose `ahead` ticks and `at` of a tick past the clock's, the clip going on as it is. */
static void dancer_pose(bust_battle_state const *const b, int const player, u32 const ahead, f32 const at, int *const clip, int *const f0, int *const f1, f32 *const frac, int *const blend)
{
	bust_battle_dancer const *const d = &b->dancer[player & 1];
	bust_anim const *const a = b->anim[player & 1];
	*clip = d->clip;
	*f0 = *f1 = 0;
	*frac = 0.0f;
	*blend = d->blend < d->blend_cap && d->blend_cap > 0 ? d->blend : (d->blend_cap > 0 ? d->blend_cap : d->blend);
	if (!a || d->clip < 0 || d->clip >= a->clip_count) {
		return;
	}
	bust_clip const *const c = &a->clips[d->clip];
	if (!c->keyframes) {
		return;
	}
	u32 el = b->clock.tick - d->start_tick + ahead;
	f64 sub = at > 0.0f && at < 1.0f ? (f64)at : 0.0;   /* past the tick, toward the next */
	f64 pos;
	if (d->looping) {
		pos = fmod(((f64)el + sub) * (f64)DIRECT_RATE / (f64)(1u << 28), (f64)c->keyframes);
	} else {
		if (el + 1u >= d->length) {
			el = d->length - 1; sub = 0.0;
		}
		if (d->direct) {
			pos = ((f64)el + sub) * (f64)DIRECT_RATE / (f64)(1u << 28);
			if (pos > (f64)(c->keyframes - 1u)) {
				pos = (f64)(c->keyframes - 1u);
			}
		} else {
			pos = timed_clip_pos(c, d->length, el);
			if (sub > 0.0) {   /* toward the next tick's frame, unless the clip wrapped or jumped back there */
				f64 const next = timed_clip_pos(c, d->length, el + 1u);
				if (next >= pos) {
					pos += (next - pos) * sub;
				}
			}
		}
	}
	/* pose_sample 0x80030c34: `pos` is in clip frames (A_FRAME); the two frames snap to the key stride (f0 = the stride
	 * multiple below, f1 = f0 + stride, capped at the clip's last frame, len - 1) and the sub-frame spans them; a frame is
	 * read at its key rounded up, so a clip whose last frame is not a stride multiple ends on the key past it (FRIE's
	 * clip 62, 240 frames at 3 a key: frame 239 reads key 80; clamping at key 79 ends the intro
	 * 6 units short of the original's root) */
	u32 const rate = c->rate ? c->rate : 1;
	f64 const lastf = (f64)(c->keyframes - 1u);
	if (pos > lastf) {
		pos = lastf;
	}
	u32 fr0 = (u32)(pos / (f64)rate) * rate, fr1 = fr0 + rate;
	if ((f64)fr1 > lastf) {
		fr1 = c->keyframes - 1u;
	}
	*f0 = (int)(fr0 / rate);
	*f1 = (int)((fr1 + rate - 1) / rate);
	f64 const q = fr1 > fr0 ? (pos - (f64)fr0) / (f64)(fr1 - fr0) : 0.0;
	/* a fraction just under 1 stays under it (A_SUBFRAME, the top 12 bits: a direct clip's 0.6 a tick reaches 0xfff
	 * there, not the next key) */
	*frac = q < 1.0 && (f32)q >= 1.0f ? nextafterf(1.0f, 0.0f) : (f32)q;
}

/* What the HUD offers a player (hud_player, 0x8002313c): in the free section the prompt of the
 * move the player is on and the one before it; on the player's own turn, at a chain start the
 * prompts of the t=7 and t=6 chains (entries 8 and 4), mid-chain the next entry of the chain. */
static void refresh_hud(bust_battle_state *const b, int p)
{
	bust_battle_ctx const *const c = &b->ctx;
	int const m = c->moveset[p];
	u32 const turn = BUST_BG_TURN(c->gate);
	bust_battle_hud_prompt *const h = b->hud[p];
	b->hud_count[p] = 0;
	if (!b->rules || m < 0 || m >= BUST_ROSTER_MAX || (b->tutorial == BUST_TUT_SOLO && p != b->human)) {
		return;
	}
	if (b->practice) {
		/* hud_status (0x80033348): the active player's one prompt row, none while the level select is up: the record of the
		 * last move's row (TAB_MOVE_REC + 8 row = move_steps[row + 1]), the one before it once the level reaches the row's
		 * (and not past move 0x15); no last move: the fixed prompt */
		if (p != b->human || b->practice_select) {
			return;
		}
		bust_player_state const *const ps = &c->ps[p];
		s32 row = bust_move_row_index(ps->last_move);
		if (row < 0) {
			h[0].code = -1; h[0].steps = b->data.dummy_steps; b->hud_count[p] = 1; return;
		}
		if (ps->last_move > 0x15) {
			row--;
		}
		s32 const packed = bust_move_level_info(row);
		s32 idx = ps->level < packed % 256 || ps->last_move > 0x15 ? row + 1 : row;
		if (idx >= 0 && idx < BUST_MOVE_CODES) {
			h[0].code = idx; h[0].steps = b->data.move_steps[idx]; b->hud_count[p] = 1;
		}
		return;
	}
#define ADD_SET(cc) do { \
		int idx = ((cc) / 10 - 5) * 4 + (cc) % 10; \
		if (b->hud_count[p] < BUST_HUD_PROMPTS && idx >= 0 && idx < BUST_SET_ENTRIES) { \
			h[b->hud_count[p]].code = (cc); \
			h[b->hud_count[p]].steps = b->data.set_steps[m][idx]; \
			b->hud_count[p]++; } } while (0)
	if (turn == (u32)p + 1) {
		if (c->ps[p].flags & BUST_PF_CHAIN_ACTIVE) {
			int const next = (s16)c->ps[p].chain_state + 1;
			if (next % 10 <= 3) {
				ADD_SET(next);
			}
		} else {
			ADD_SET(70);
			ADD_SET(60);
		}
	} else if (turn == 0) {
		/* hud_player 0x8002313c: row 1 the prompt record idx of the move table (0x80056760 + 8 idx = move_steps[idx + 1]),
		 * idx = the last move's row (one less past move 0x15); row 2 the record before it, only when the player's level
		 * reaches move_level_info(idx) and the last move is not past 0x15. No last move: the fixed prompt 0x80055a98. */
		bust_player_state const *const ps = &c->ps[p];
		s32 idx = bust_move_row_index(ps->last_move);
		if (idx < 0) {
			h[0].code = -1;
			h[0].steps = b->data.dummy_steps;
			b->hud_count[p] = 1;
		} else {
			if (ps->last_move > 0x15) {
				idx--;
			}
			if (idx + 1 >= 0 && idx + 1 < BUST_MOVE_CODES) {
				h[0].code = idx + 1;
				h[0].steps = b->data.move_steps[idx + 1];
				b->hud_count[p] = 1;
			}
			if (!(ps->level < bust_move_level_info(idx) % 256 || ps->last_move > 0x15) && idx >= 0 && idx < BUST_MOVE_CODES
				&& b->hud_count[p] < BUST_HUD_PROMPTS) {
				h[b->hud_count[p]].code = idx;
				h[b->hud_count[p]].steps = b->data.move_steps[idx];
				b->hud_count[p]++;
			}
		}
	}
#undef ADD_SET
}

/* The scores are compared when a dancer's clip finishes (dancer_state_machine
 * state 0): the leader is flagged ahead, and a tie flags the player after the
 * active one. */
static void compare_scores(bust_battle_state *const b, int p)
{
	bust_battle_ctx *const c = &b->ctx;
	if (c->score[(p + 1) % 2] < c->score[p]) {
		c->ps[p].flags |= BUST_PF_AHEAD;
	}
	if (c->score[p] == c->score[(p + 1) % 2]) {
		c->ps[(c->active_player + 1) % 2].flags |= BUST_PF_AHEAD;
	}
}

static void play_cue(int const slot, int const id)
{
	bust_cue const c = { slot, id, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 };
	bust_cue_play(&c);
}

/* What the rules reported becomes sound: the table is .claude/docs/mechanics/Cues.md.
 * A reaction is queued and released on the third beat of the bar
 * (reaction_dispatch, 0x8002613c); a heat combo is cue 0xf at once. The other
 * events (the dancers' expressions, the ambience, the special-move voices) are
 * not sounds the port plays yet. */
void bust_battle_fx_start(bust_battle_state *const b, int p, int const kind)
{
	bust_battle_ctx *const c = &b->ctx;
	bust_char_def const *const cd = bust_content_character_id(c->moveset[p]);
	bust_fx_start(&b->fx[p], kind, b->dancer[p].pos, b->dancer[p].scale > 0 ? b->dancer[p].scale : BUST_FX_INTENSITY,
		cd && cd->couple.on ? p + 1 : 0, bust_battle_dancer_div(b, p) > 1, &c->rng);
}

static void drain_events(bust_battle_state *const b)
{
	bust_battle_ctx *const c = &b->ctx;
	for (int i = 0; i < c->ev_count; i++) {
		bust_event const *const e = &c->ev[i];
		/* practice (mode22_run) never calls reaction_dispatch: its level up plays the reaction itself */
		if (e->type == BUST_EV_REACTION) {
			if (!b->practice) {
				b->reaction_pending = e->arg & 0xffff;
			}
		} else if (e->type == BUST_EV_HEAT) {
			play_cue(BUST_CUE_ANY_SLOT, BUST_CUE_HEAT);
		} else if (e->type == BUST_EV_COMBO_EXPR && e->player >= 0 && e->player < BUST_BATTLE_PLAYERS) {
			/* fx_start(dancer, kind) at the dancer's position (CH_ROOT_POS), which the frames follow; its intensity is the
			 * dancer's A_SCALE (0x800322c4..d4 store the one word at +0x43b8 and +0x43bc): / 8 on stage 11 */
			bust_battle_fx_start(b, e->player, e->arg);
		} else if (e->type == BUST_EV_OVERTAKE) {
			bust_ambience_rise(&b->amb, 0x14, 0x14);
		} else if (e->type == BUST_EV_LEAD_CUE) {
			/* attack_promote's code-edge call (0x80026828 / 0x80026868): the crowd rises when the turn's player leads
			 * strictly, else it falls towards 7 (a free section, tied or behind). */
			if (e->arg) {
				bust_ambience_rise(&b->amb, 0x14, 0x14);
			} else {
				bust_ambience_fall(&b->amb, 0x14, 7);
			}
		} else if (e->type == BUST_EV_SPECIAL_VOICE && e->player >= 0 && e->player < BUST_BATTLE_PLAYERS) {
			/* special_move_voice 0x80026bdc: the dancer's [dancer] special_voice, one cue of the range at random */
			bust_char_def const *const cd = bust_content_character_id(c->moveset[e->player]);
			if (cd && cd->special_voice.count > 0) {
				play_cue(BUST_CUE_ANY_SLOT, (bust_rand(&c->rng) % cd->special_voice.count + cd->special_voice.first) & 0xffff);
			}
		}
	}
	c->ev_count = 0;
	if (b->reaction_pending != REACTION_NONE && c->beat_counter % 4 == 2) {
		play_cue(BUST_CUE_REACTION_SLOT, b->reaction_pending);
		b->reaction_pending = REACTION_NONE;
	}
}

static void apply_commands(bust_battle_state *const b)
{
	/* dancer_cmd is called from the turn handlers, which run once a game frame: a command takes effect on an even tick
	 * (one raised on an odd tick waits for the next; the real idle restarts on even vsyncs only, 626 / 736) */
	if (b->clock.tick & 1) {
		return;
	}
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		bust_dancer_cmd *const cmd = &b->ctx.cmd[p];
		if (!cmd->valid) {
			continue;
		}
		cmd->valid = false;
		b->dancer[p].blend_cap = cmd->mask ? (int)cmd->mask : 0x1000;
		if (!cmd->start) {
			continue;
		}
		/* The tick offset is the time to the beat the move is aimed at: the clip's rate is fitted to it at its sync points
		 * (timed_clip_clock, dancer_rate_fit) */
		u32 const len = cmd->tick_off > 0 && cmd->tick_off != BUST_TICK_NONE ? (u32)cmd->tick_off : 0;
		bool const idle = cmd->anim == ANIM_WAIT || cmd->anim == 0;
		set_dancer(b, p, cmd->anim, len, idle && !len);
	}
}

/* beat_bar_hud (0x80032964, mode22_run phase 2 only): the window steps a bar once the music passes its end; a face
 * button's press keeps the playhead's x */
static void practice_bar_step(bust_battle_state *const b)
{
	if (!b->practice_select && (s32)bust_beat_time(&b->clock, (u32)b->practice_cursor) < (s32)b->clock.tick) {
		b->practice_cursor += 4;
	}
	u32 const edge = b->pad_held & ~b->practice_pad_prev;
	b->practice_pad_prev = b->pad_held;
	/* 0x80032b4c: the pad record's newly-pressed word & 0xf0, the face buttons (the PS1's byte-swapped order) */
	if (!b->practice_select && (bust_pad_to_psx(edge) & 0xf0)) {
		b->practice_mark = bust_practice_playhead(b);
	}
}

/* The stream ended (beat_handler): leave the play phase, drop every combo, the dancers' last clips. */
static void song_end(bust_battle_state *const b)
{
	bust_battle_ctx *const c = &b->ctx;
	b->phase = BUST_PHASE_SONG_END;
	b->ps_at_end[0] = c->ps[0]; b->ps_at_end[1] = c->ps[1];
	bust_player_reset(c, 0);
	bust_player_reset(c, 1);
	b->hud_count[0] = b->hud_count[1] = 0;
	/* An idle dancer plays its final clip once; a dancer still in a
	 * move finishes that. In the 1P battle a dancer whose clip is over dances one more bar (the real FRIE ending: the
	 * end states start 100 frames, a bar, after the stream's end) before the end state machine compares the scores. */
	u32 const bar = 4 * (bust_beat_time(&b->clock, b->clock.beats) - bust_beat_time(&b->clock, b->clock.beats - 1));
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		b->end_state[p] = 0;
		b->end_turn[p] = false;
		bust_battle_dancer const *const dd = &b->dancer[p];
		bool const over = dd->looping || dd->finished || b->clock.tick - dd->start_tick + 1 >= dd->length;
		if (b->versus || b->practice || b->demo) {
			if (dd->looping) {
				set_dancer(b, p, ANIM_WAIT, 0, false);
			}
		} else if (over) {
			set_dancer(b, p, 0, bar, false);
		}
	}
	b->end_banner = false;
}

/* hud_player (0x8002313c, both players each frame of the play: hud_frame 0x800230e0) keeps the gauge within 0..0x6400 (0 to
 * 100.0) before it draws: an idle miss's -0x300 never takes it below 0, so the level does not wait for a debt to be paid back
 * (practice, mode 22, draws its own HUD and has no such clamp) */
static void clamp_gauges(bust_battle_state *const b)
{
	for (int p = 0; p < BUST_BATTLE_PLAYERS && !b->practice; p++) {
		if (b->ctx.gauge[p] > 0x6400) {
			b->ctx.gauge[p] = 0x6400;
		}
		if (b->ctx.gauge[p] < 0) {
			b->ctx.gauge[p] = 0;
		}
	}
}

/* Netplay (game/netsync.h, .claude/docs/engine/NETPLAY.md "The round"). */

/* Side p's human update; a decision from the other device is its confirm's scan. */
static void net_update(bust_battle_state *const b, int const p, bust_net_decision const *const d)
{
	bust_battle_ctx *const c = &b->ctx;
	if (d) {
		c->scan_in_on[p] = true;
		c->scan_in[p] = d->scan;
	}
	bust_turn_human_update(c, p);
	c->scan_in_on[p] = false;
	if (d && (c->gate & BUST_BG_CONFIRM) && c->scan_out_on[p] != d->scanned) {
		bust_log("net: pulse %u: side %d %s here but not on its device", d->pulse, p, d->scanned ? "scanned none" : "scanned");
	}
}

/* The other side's state as its owner has it after a pulse (a desync), taken while no later pulse of that side has run
 * here. */
static void net_take_owner(bust_battle_state *const b, bust_net_check const *const k)
{
	bust_net_sync *const n = &b->net;
	int const other = n->local ^ 1;
	if (n->done != k->pulse + 1 || n->pending) {
		return;
	}
	bust_player_state *const ps = &b->ctx.ps[other];
	b->ctx.score[other] = k->score;
	b->ctx.gauge[other] = k->gauge;
	ps->last_move = k->last_move;
	ps->combo = k->combo;
	ps->flags = (u16)((ps->flags & ~BUST_NET_CHECK_FLAGS) | (k->flags & BUST_NET_CHECK_FLAGS));
	ps->chain_state = k->chain_state;
	if (!n->mixed) {   /* the other edition's ticks are not this one's */
		ps->countdown = k->countdown;
		ps->timing_err = k->timing_err;
	}
	ps->energy = k->energy;
	ps->attack_param = k->attack_param;
}

/* Both sides' checks after a complete pulse: this device's own side's goes out; a check of the other side's that came
 * first and differs puts its owner's state in place. */
static void net_pulse_done(bust_battle_state *const b, u32 const pulse)
{
	bust_net_sync *const n = &b->net;
	bust_net_check both[2] = { bust_net_check_of(&b->ctx, 0, pulse), bust_net_check_of(&b->ctx, 1, pulse) };
	bust_net_out o;
	memset(&o, 0, sizeof(o));
	o.kind = BUST_NET_OUT_CHECK;
	o.check = both[n->local];
	bust_net_sync_emit(n, &o);
	bust_net_check owner;
	if (bust_net_sync_own(n, both, &owner)) {
		bust_log("net: pulse %u: the other side's state differs here (score %d, gauge %d against %d, %d): taken", pulse,
			both[n->local ^ 1].score, both[n->local ^ 1].gauge, owner.score, owner.gauge);
		net_take_owner(b, &owner);
	}
}

/* The other side's pulse, once its decision is in: its update in the pulse's gate word and clock, the steal transfer, the
 * gauges' clamp; the dancer's command is as late as the decision. False while it has not come. */
static bool net_resolve(bust_battle_state *const b)
{
	bust_net_sync *const n = &b->net;
	bust_battle_ctx *const c = &b->ctx;
	bust_net_decision d;
	if (!n->pending || !bust_net_sync_take(n, n->pend_pulse, &d)) {
		return !n->pending;
	}
	int const other = n->local ^ 1;
	u32 const gate = c->gate;
	s32 const snapshot = c->snapshot, counter = c->beat_counter, countdown = c->beat_countdown;
	c->gate = n->pend_gate;
	c->snapshot = n->pend_snapshot;
	c->beat_counter = n->pend_counter;
	c->beat_countdown = n->pend_countdown;
	net_update(b, other, &d);
	bust_steal_transfer(c);
	clamp_gauges(b);
	c->gate = gate;
	c->snapshot = snapshot;
	c->beat_counter = counter;
	c->beat_countdown = countdown;
	n->pending = false;
	u32 const late = b->clock.tick - n->pend_tick;
	if (late > n->late_max) {
		n->late_max = late;
	}
	/* the move aims at the same beat, from later: its clip is fitted to the ticks left (apply_commands) */
	bust_dancer_cmd *const cmd = &c->cmd[other];
	if (cmd->valid && cmd->start && cmd->tick_off != BUST_TICK_NONE && cmd->tick_off > 0) {
		cmd->tick_off = cmd->tick_off - (s32)late > 2 ? cmd->tick_off - (s32)late : 2;
	}
	/* hud_player's MISS for the pulse's reset, which the side's next update clears */
	if (c->ps[other].flags & BUST_PF_RESET) {
		b->miss_on[other] = true;
		b->miss_timer[other] = 0x1e;
	}
	net_pulse_done(b, n->pend_pulse);
	if (n->local == 0) {   /* the host: the pulse whole, for its spectators */
		bust_net_out w;
		memset(&w, 0, sizeof(w));
		w.kind = BUST_NET_OUT_WATCH;
		w.watch.pulse = n->pend_pulse;
		w.watch.tick = n->pend_tick;
		w.watch.d[0] = n->pend_local;
		w.watch.d[1] = d;
		w.watch.k[0] = bust_net_check_of(c, 0, n->pend_pulse);
		w.watch.k[1] = bust_net_check_of(c, 1, n->pend_pulse);
		bust_net_sync_emit(n, &w);
	}
	if (n->pend_end) {
		n->pend_end = false;
		song_end(b);
	}
	return true;
}

/* Side p's state set to the host's after a pulse (a spectator's copy that differs). */
static void net_take_side(bust_battle_state *const b, int const p, bust_net_check const *const k)
{
	bust_player_state *const ps = &b->ctx.ps[p];
	b->ctx.score[p] = k->score;
	b->ctx.gauge[p] = k->gauge;
	ps->last_move = k->last_move;
	ps->combo = k->combo;
	ps->flags = (u16)((ps->flags & ~BUST_NET_CHECK_FLAGS) | (k->flags & BUST_NET_CHECK_FLAGS));
	ps->chain_state = k->chain_state;
	ps->countdown = k->countdown;
	ps->timing_err = k->timing_err;
	ps->energy = k->energy;
	ps->attack_param = k->attack_param;
}

/* A spectator's rules: both sides from the host's resolved pulses, which come ahead of the pulse (the spectator plays
 * behind the players, and bust_battle_net_waits holds it past what the host has run); each pulse's outcome checked against
 * the host's, the host's taken where it differs. */
static void net_watch_rules(bust_battle_state *const b)
{
	bust_net_sync *const n = &b->net;
	bust_battle_ctx *const c = &b->ctx;
	bust_attack_promote(c);
	if (!(c->gate & BUST_BG_CONFIRM)) {
		bust_turn_human_update(c, 0);
		bust_turn_human_update(c, 1);
		return;
	}
	u32 const pulse = n->pulse++;
	bust_net_watch w;
	bool const have = bust_net_sync_watch_take(n, pulse, &w);
	if (!have) {
		bust_log("net: watching: pulse %u here before the host's came", pulse);
	}
	net_update(b, 0, have ? &w.d[0] : NULL);
	net_update(b, 1, have ? &w.d[1] : NULL);
	bust_steal_transfer(c);
	clamp_gauges(b);
	for (int p = 0; p < 2 && have; p++) {
		bust_net_check const mine = bust_net_check_of(c, p, pulse);
		if (!bust_net_check_equal(&mine, &w.k[p])) {
			n->desyncs++;
			bust_log("net: watching: pulse %u: side %d differs here (score %d, gauge %d against %d, %d): the host's taken", pulse, p,
				mine.score, mine.gauge, w.k[p].score, w.k[p].gauge);
			net_take_side(b, p, &w.k[p]);
		}
	}
	n->done = pulse + 1;
}

/* The other side's command is as late as its decision: past the game frame where it would have taken effect on one device,
 * a move's clip that has run its length would hold (or wrap) until it comes, a pause at the end of each of that dancer's
 * moves. Its idle takes over instead, and the late move crossfades in from it (presentation: no rule reads a clip). */
static void net_idle_other(bust_battle_state *const b, int const other)
{
	bust_net_sync const *const n = &b->net;
	bust_battle_dancer const *const d = &b->dancer[other];
	if (b->phase != BUST_PHASE_PLAY || b->clock.tick < n->pend_tick + 2u || (b->clock.tick & 1u) || d->looping || d->direct
		|| d->pair_clip >= 0 || !clip_over(b, other)) {
		return;
	}
	set_dancer(b, other, ANIM_WAIT, 0, true);
}

/* A versus round's rules with the other side on another device: this side's pad and pulse at once, the other side's pulse
 * when its decision comes (its update, which reads no pad between pulses, waits with it). */
static void net_rules(bust_battle_state *const b)
{
	bust_net_sync *const n = &b->net;
	bust_battle_ctx *const c = &b->ctx;
	if (n->watching) {
		net_watch_rules(b);
		return;
	}
	int const local = n->local, other = local ^ 1;
	u16 held;
	while (bust_net_sync_pop_pad(n, &held)) {
		bust_pad_push(&c->pad[other], bust_pad_to_psx(held));
	}
	/* the local pad is in its history already (the tick's sample into b->human's ring, b->human being the local side): a
	 * second push would put two samples a tick there and halve the matcher's windows */
	bust_net_out o;
	memset(&o, 0, sizeof(o));
	o.kind = BUST_NET_OUT_PAD;
	o.tick = b->clock.tick;
	o.held = (u16)b->pad_held;
	bust_net_sync_emit(n, &o);
	net_resolve(b);
	if (!(c->gate & BUST_BG_CONFIRM)) {
		bust_attack_promote(c);
		bust_turn_human_update(c, local);
		if (!n->pending) {
			bust_turn_human_update(c, other);
		} else {
			net_idle_other(b, other);
		}
		return;
	}
	if (n->pending) {   /* bust_battle_net_waits holds the clock before the next beat, so before the next pulse */
		bust_log("net: pulse %u came with pulse %u still waiting", n->pulse, n->pend_pulse);
	}
	u32 const pulse = n->pulse++;
	bust_attack_promote(c);
	if (b->autoplay) {
		s32 const code = autoplay_move(b, local);
		c->scan_in_on[local] = true;
		c->scan_in[local] = (bust_scan){ code, code != -1, 0 };
	}
	n->shown_score = c->score[local];   /* the presentation's, until the other side's pulse is in */
	n->shown_flags = c->ps[local].flags;
	net_update(b, local, NULL);
	memset(&o, 0, sizeof(o));
	o.kind = BUST_NET_OUT_DECISION;
	o.decision.pulse = pulse;
	o.decision.scanned = c->scan_out_on[local];
	o.decision.scan = c->scan_out[local];
	bust_net_sync_emit(n, &o);
	n->pend_local = o.decision;
	n->pending = true;
	n->pend_pulse = pulse;
	n->pend_tick = b->clock.tick;
	n->pend_gate = c->gate;
	n->pend_phase = b->clock.phase;
	n->pend_snapshot = c->snapshot;
	n->pend_counter = c->beat_counter;
	n->pend_countdown = c->beat_countdown;
	n->pend_end = false;
	net_resolve(b);
}

bool bust_battle_net_begin(bust_battle_state *const b, int const local)
{
	if (!bust_net_sync_init(&b->net, local < 0 ? 0 : local)) {
		return false;
	}
	b->net.watching = local < 0;   /* a spectator: neither side is this device's (player 1's view) */
	b->human = local < 0 ? 0 : local & 1;
	b->ctx.active_player = b->human;
	return true;
}

void bust_battle_net_watch(bust_battle_state *const b, bust_net_watch const *const w)
{
	if (b->net.on && b->net.watching) {
		bust_net_sync_watch_in(&b->net, w);
	}
}

void bust_battle_net_progress(bust_battle_state *const b, u32 const tick)
{
	if (b->net.on && b->net.watching) {
		bust_net_sync_progress(&b->net, tick);
	}
}

void bust_battle_net_mixed(bust_battle_state *const b, bool const mixed) { b->net.mixed = mixed; }

/* the flags the camera reads of a side's standing: the lead and an attack's queue and windup */
#define SHOWN_FLAGS (BUST_PF_AHEAD | BUST_PF_ATTACK_QUEUED | BUST_PF_WINDUP)

static bool shown_held(bust_battle_state const *const b, int const p)
{
	bust_net_sync const *const n = &b->net;
	return n->on && !n->watching && n->pending && p == n->local;
}

s32 bust_battle_shown_score(bust_battle_state const *const b, int const p)
{
	return shown_held(b, p) ? b->net.shown_score : b->ctx.score[p & 1];
}

u16 bust_battle_shown_flags(bust_battle_state const *const b, int const p)
{
	u16 const live = b->ctx.ps[p & 1].flags;
	return shown_held(b, p) ? (u16)((live & ~SHOWN_FLAGS) | (b->net.shown_flags & SHOWN_FLAGS)) : live;
}

u32 bust_battle_net_ready(bust_battle_state const *const b)
{
	bust_net_sync const *const n = &b->net;
	if (!n->on || n->watching) {
		return 0;
	}
	if (b->phase != BUST_PHASE_PLAY && !n->pending) {
		return 0xffffffffu;   /* the stream is over: no pulse is left, every tick may run */
	}
	return n->pending ? n->pend_tick - 1 : b->clock.tick;
}

void bust_battle_net_pad(bust_battle_state *const b, u16 const held)
{
	if (b->net.on) {
		bust_net_sync_pad(&b->net, held);
	}
}

void bust_battle_net_decision(bust_battle_state *const b, bust_net_decision const *const d)
{
	if (b->net.on) {
		bust_net_sync_decision(&b->net, d);
	}
}

void bust_battle_net_check(bust_battle_state *const b, bust_net_check const *const k)
{
	bust_net_check owner;
	if (b->net.on && bust_net_sync_theirs(&b->net, k, &owner)) {
		bust_log("net: pulse %u: the other side's state differs here: its device's taken", owner.pulse);
		net_take_owner(b, &owner);
	}
}

bool bust_battle_net_out(bust_battle_state *const b, bust_net_out *const o) { return bust_net_sync_next_out(&b->net, o); }

bool bust_battle_net_waits(bust_battle_state const *const b)
{
	bust_net_sync const *const n = &b->net;
	if (n->on && n->watching) {
		return b->running && b->clock.tick + 1 > n->ready_tick;   /* past what the host has run: its pulses not known yet */
	}
	if (!n->on || !n->pending || !b->running || bust_net_sync_has(n, n->pend_pulse)) {
		return false;
	}
	/* the clock's phase steps on the even ticks (bust_beat_tick): the next tick would take the onset after the pulse */
	u32 const next = b->clock.tick + 1;
	if ((next & 1u) || (!b->clock.loop && n->pend_phase >= b->clock.beats)) {
		return false;
	}
	return next >= bust_beat_time(&b->clock, n->pend_phase);
}


static void battle_tick_body(bust_battle_state *const b)
{
	if (!b->running) {
		return;
	}
	bust_battle_ctx *const c = &b->ctx;
	if (bust_beat_tick(&b->clock)) {
		b->bar = bust_beat_bar(&b->clock);
	}
	{
		int const lv = bust_ambience_update(&b->amb);
		if (lv >= 0) {
			b->amb_level = lv;
		}
	}

	/* The gate: the confirm pulse from the clock, the turn from the stream. */
	u32 gate = 0;
	if (b->phase == BUST_PHASE_PLAY && b->stage >= 0) {
		int const beat = (int)b->clock.phase;
		bool edge = false;
		while (b->beat_seen < beat) {
			b->beat_seen++;
			gate |= BUST_BG_BEAT;
			bust_chart_stream_advance(&b->stream, b->chart);
			/* the code edge: a new code, and the stream's end (the -1 after the last code: the closing free section starts
			 * with every combo and chain dropped, as any other section) */
			if (b->stream.edge) {
				edge = true;
			}
		}
		if (edge) {
			gate |= BUST_BG_CODE_EDGE;
		}
		if (bust_beat_confirm(&b->clock)) {
			gate |= BUST_BG_CONFIRM;
		}
		gate |= (u32)(b->stream.level & 3) << 2;
		c->beat_counter = beat;
		c->beat_countdown = b->stream.countdown;
		/* The stream ends at the confirm pulse at or after the last beat. */
		if (beat >= (int)b->clock.beats && (gate & BUST_BG_CONFIRM)) {
			gate |= BUST_BG_STREAM_END;
		}
		/* the Tutorial's free sections: SOLO's without end, DUEL's while its lesson holds the turns back; no turn, no code
		 * edge, room for any move (a Freeze and an attack want 5 beats left) */
		/* DUEL's hold ends at the stream's next code edge, or at once while the stream is in a free section of its own */
		if (b->tut_free && b->tut_free_release && (edge || (b->stream.level & 3) == 0)) {
			b->tut_free = b->tut_free_release = false;
		}
		/* DUEL holds back only a turn the stream is in: in the stream's own free section the gate and the beats left are
		 * the chart's, so the bar before a solo is as in any round (no prompt, no Freeze, no attack: Enthusiasm.md "type-8
		 * block") */
		if (b->tutorial == BUST_TUT_SOLO || (b->tutorial == BUST_TUT_DUEL && b->tut_free && ((b->stream.level & 3) != 0 || edge))) {
			gate &= ~(u32)(BUST_BG_TURN_MASK | BUST_BG_CODE_EDGE);
			if (b->tutorial == BUST_TUT_SOLO) {
				gate &= ~(u32)BUST_BG_STREAM_END;
			}
			c->beat_countdown = 64;
		}
	}
	c->gate = gate;
	c->snapshot = (s32)b->clock.tick;

	if (b->phase == BUST_PHASE_PLAY && b->stage >= 0 && (s32)b->clock.tick < (s32)bust_beat_time(&b->clock, 0)) {
		intro_tick(b);
	}

	s32 gauge_before[2] = { c->gauge[0], c->gauge[1] };
	if (b->phase == BUST_PHASE_PLAY && mods_apply(b) && !b->mods_started) {
		bust_mods_round_start(c, &g_mods, b->human);   /* the stock and the starting gauge, before the round's first rules */
		b->mods_started = true;
		gauge_before[0] = c->gauge[0]; gauge_before[1] = c->gauge[1];
	}
	if (b->phase == BUST_PHASE_PLAY) {
		/* The pad is sampled every tick into the human's ring. */
		bust_pad_push(&c->pad[b->human], bust_pad_to_psx(b->pad_held));
		if (b->rules) {
			/* The confirm that ends the stream evaluates the last bar's input (mode13_run's
			 * substate handler 0x80021a28 leaves before the turn handlers, so the last bar must be evaluated here). A freeze or an attack
			 * there is refused by the handlers' room rule (0x80068740 + 3 < 8, Enthusiasm.md "type-8 block"). */
			if (b->versus && b->net.on) {
				net_rules(b);
			} else if (b->versus) {
				/* mode 0x12: both sides are humans; each has its own pad ring. */
				bust_pad_push(&c->pad[1 - b->human], bust_pad_to_psx(b->pad_held2));
				bust_attack_promote(c);
				bust_turn_human_update(c, b->human);
				bust_turn_human_update(c, 1 - b->human);
				bust_steal_transfer(c);
			} else if (b->practice) {
				/* the start level select ends at the first beat with the level it shows (mode22_run phases 0 / 1 run the
				 * stage while practice_level_select is drawn; phase 2 starts the turns) */
				if (b->practice_select && (s32)b->clock.tick >= (s32)bust_beat_time(&b->clock, 0)) {
					b->practice_select = false; refresh_hud(b, b->human);
				}
				/* turn_beat_handler (0x80032fdc): the player's turn only; each confirm beat
				 * clears the turn's score, counts the turn, and a finished special raises
				 * the level when the combo is above 6. */
				bust_player_state *const ps = &c->ps[b->human];
				bool const confirm = (gate & BUST_BG_CONFIRM) != 0;
				if (ps->level > 8) {
					ps->level = 8;
				}
				if (ps->level < 0) {
					ps->level = 0;
				}
				if (confirm) {
					c->score[b->human] = 0;
					ps->energy = 2;
					b->practice_turns++;
					if (ps->flags & BUST_PF_SPECIAL_DONE) {
						b->practice_hits++;
						s32 const lvl = bust_move_level_info(ps->last_move) % 256;
						if (ps->combo > 6 && ps->level <= lvl) {
							play_cue(BUST_CUE_REACTION_SLOT, b->data.combo_effect[ps->level % 10]);
							play_cue(BUST_CUE_ANY_SLOT, BUST_CUE_LEVEL_UP);
							b->levelup_timer = 0x3c;
							ps->level++;
						}
						b->practice_finish++;
					}
				}
				bust_turn_practice_update(c, b->human);
				if (confirm) {
					b->practice_total += c->score[b->human];
					if (ps->flags & BUST_PF_SCORED) {
						b->practice_hits++;
					}
				}
				b->levelup_shown = b->levelup_timer >= 0;
				if (b->levelup_timer >= 0) {
					b->levelup_timer--;
				}
				/* hud_status (0x80033348): the turn's message, 30 ticks */
				if (ps->flags & BUST_PF_RESET) {
					b->practice_msg = (ps->flags & BUST_PF_MOVE_ARMED) ? 2 : 0; b->practice_msg_timer = 0x1e;
				}
				/* turn_beat_handler: a reset with a move armed plays cue 0x15 */
				if ((ps->flags & BUST_PF_RESET) && (ps->flags & BUST_PF_MOVE_ARMED)) {
					play_cue(BUST_CUE_ANY_SLOT, BUST_CUE_MISS);
				}
				if (ps->flags & BUST_PF_SCORED) {
					b->practice_msg = 1; b->practice_msg_timer = 0x1e;
				}
				b->practice_msg_show = b->practice_msg;
				if (b->practice_msg >= 0) {
					b->practice_msg_timer--;
					if (b->practice_msg_timer < 0) {
						b->practice_msg = -1;
					}
				}
				practice_bar_step(b);
			} else if (b->tutorial == BUST_TUT_SOLO) {
				/* the Tutorial's first part: the human's battle rules alone (the gauge and its level, no opponent, no
				 * attack), with practice's beat bar */
				c->ps[b->human].energy = 0;
				c->ps[1 - b->human].energy = 0;
				if (b->tut_level_pin && c->gauge[b->human] >= b->data.level_thresh[1]) {
					c->gauge[b->human] = b->data.level_thresh[1] - 1;
				}
				if (b->autoplay) {
					bust_turn_scripted_update(c, b->human, autoplay_move(b, b->human));
				} else {
					bust_turn_human_update(c, b->human);
				}
				if (c->gauge[b->human] < b->tut_gauge_floor) {
					c->gauge[b->human] = b->tut_gauge_floor;
				}
				practice_bar_step(b);
			} else if (b->demo) {
				/* mode7_run: 0x80020890 for both players */
				bust_attack_promote(c);
				bust_turn_cpu_update(c, 0);
				bust_turn_cpu_update(c, 1);
				bust_steal_transfer(c);
			} else {
				for (int p = 0; p < BUST_BATTLE_PLAYERS && b->tutorial; p++) {
					if (b->tut_attack_off[p]) {
						c->ps[p].energy = 0;
					}
				}
				bust_attack_promote(c);
				if (b->autoplay) {
					bust_turn_scripted_update(c, b->human, autoplay_move(b, b->human));
				} else {
					bust_turn_human_update(c, b->human);
				}
				bust_turn_cpu_update(c, 1 - b->human);
				bust_steal_transfer(c);
			}
			drain_events(b);
			if (mods_apply(b)) {
				bust_mods_after_rules(c, &g_mods, b->human, gauge_before);
			}
			if (level_skip(b)) {
				return;
			}
			/* one byte (0x80068751): the AI's increments reach the clamp, and the clamp reaches the AI */
			if (!b->demo) {   /* mode13_run clamps; mode7_run (the attract battle) does not */
				b->ladder.ai_level = b->ctx.ai_counter;
				bust_ladder_clamp(&b->ladder);
				b->ctx.ai_counter = b->ladder.ai_level;
			}
			apply_commands(b);
			/* hud_player (0x8002313c, both players each frame of the play: hud_frame 0x800230e0) keeps the gauge within
			 * 0..0x6400 (0 to 100.0) before it draws: an idle miss's -0x300 never takes it below 0, so the level does not wait
			 * for a debt to be paid back (practice, mode 22, draws its own HUD and has no such clamp) */
			if (!b->net.pending) {   /* netplay: with the other side's pulse to come, after its update and the transfer */
				clamp_gauges(b);
			}
			refresh_hud(b, 0);
			refresh_hud(b, 1);
			/* hud_player (0x8002313c): a reset shows the MISS message for 30 of its calls (practice has its own, hud_status).
			 * The count is hud_player's (0x80023610..3c: the halfword 0x80067b5c + 2p less one each draw), so a game frame
			 * a step, 2 ticks: 60 ticks */
			for (int p = 0; p < BUST_BATTLE_PLAYERS && !b->practice; p++) {
				if (c->ps[p].flags & BUST_PF_RESET) {
					b->miss_on[p] = true; b->miss_timer[p] = 0x1e;
				}
				b->miss_show[p] = b->miss_on[p];
				if (b->miss_on[p] && (b->clock.tick & 1) == 0) {
					b->miss_timer[p]--;
					if (b->miss_timer[p] < 0) {
						b->miss_on[p] = false;
					}
				}
			}
		}
		if ((gate & BUST_BG_STREAM_END) && b->net.pending) {
			b->net.pend_end = true;   /* netplay: the last pulse ends when the other side's decision comes (net_resolve) */
		} else if (gate & BUST_BG_STREAM_END) {
			song_end(b);
		}
	}

	/* The queued second clip of a two-part move starts when its time has run out. */
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		bust_battle_dancer *const d = &b->dancer[p];
		if (pair_due(b, d)) {
			int const second = d->pair_clip;
			d->pair_clip = -1;
			start_clip(b, p, d->anim, second, 0, false, false);
		}
	}

	/* The crossfade weight gains blend_step a game frame, on the even ticks (dancer_ctrl_tick runs once a game frame and adds
	 * the step once, not times frame_dt: the real FRIE / KAPO's +0x43ea gains 0x40 or 0x100 every second vsync; a step every
	 * tick finishes the fades in half the time, and clip 0's, which in the original never reaches 0x1000 before its loop
	 * wraps, leaves A_POS easing behind the root: each wrap's rebase then moves the dancer less); a clip that wraps restarts it (`if (mode == 1 || wrapped)
	 * blend = blend_start`, the wrap test shifted by the header's phase, bust_clip_wrapped). root_kf is still the previous
	 * tick's: step_placement runs after this. */
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		bust_battle_dancer *const d = &b->dancer[p];
		bust_anim const *const an = b->anim[p];
		if (d->placed && d->start_tick == d->root_start && an && d->clip >= 0 && d->clip < an->clip_count
			&& bust_clip_wrapped(&an->clips[d->clip], (u32)d->root_kf, (u32)bust_battle_dancer_keyframe(b, p))) {
			d->blend = d->blend_start;
		}
		if ((b->clock.tick & 1) == 0) {
			d->blend += d->blend_step;
		}
		if (d->blend > 0x1000) {
			d->blend = 0x1000;
		}
	}

	/* A move's clip that has run its length: raise the event once (on a game frame, an even tick, as the commands: a clip
	 * ending on an odd tick would put the dancer back to the idle a tick before the command that follows it) */
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		bust_battle_dancer *const d = &b->dancer[p];
		/* A first clip waits on its last frame for the queued second one. */
		if (!d->finished && !d->looping && d->pair_clip < 0 && (b->clock.tick & 1) == 0 && clip_over(b, p)) {
			d->finished = true;
			if (b->phase == BUST_PHASE_SONG_END) {
				if (b->versus || b->practice || b->demo) {
					compare_scores(b, p);
				}
			} else if (b->fin_state >= 4 && p == b->human) {
				/* DS_FINALE_DANCE / IDLE: no new clip, the cheer's last pose holds */
			} else if (b->phase == BUST_PHASE_RESULT || (b->anim[p] && d->clip >= 0 && d->clip < b->anim[p]->clip_count && b->anim[p]->clips[d->clip].hold)) {
				/* the result's win / lose clips, and any clip whose header says hold_at_end: the last frame stays until a new
				 * command, whatever follows the round (the next stage, Free Play's prompt) */
			} else if (!d->direct && b->phase == BUST_PHASE_PLAY) {
				/* a timed clip in play is followed by the beat's command, not by its end (the original has no such fallback for
				 * them: the frame runs on until the command; an idle here would show for the game frame between) */
			} else {
				set_dancer(b, p, ANIM_WAIT, 0, true);
			}
		}
	}
	if (b->phase == BUST_PHASE_SONG_END && !b->versus && !b->practice && !b->demo && b->rules) {
		/* dancer_state_machine (0x8001fb10): 0 at the clip's end the scores are compared, the active dancer says the result
		 * (cue 0x11 ahead / 0x12 behind on the announcer's slot) and both go to the idle; 1 the active dancer's banner shows
		 * and, once its voice has finished, its result clip starts (ahead 0x8c..0x8e with the ambience swell, behind
		 * 0x96 / 0x97), BG_FLAG_100 (the result shot) and the music's fade; the other reacts when the flag rises */
		for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
			bust_battle_dancer const *const d = &b->dancer[p];
			bust_player_state const *const ps = &c->ps[p];
			if (b->end_state[p] == 0 && d->finished) {
				compare_scores(b, p);
				if (p == c->active_player) {
					b->end_turn[p] = true;
					play_cue(BUST_CUE_REACTION_SLOT, (ps->flags & BUST_PF_AHEAD) ? 0x11 : 0x12);
					b->voice_busy = true;   /* until the app reports the slot free */
					b->voice_tick = b->clock.tick;
				}
				set_dancer(b, p, ANIM_WAIT, 0, true);
				b->end_state[p] = 1;
			}
		}
		for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
			if (b->end_state[p] != 1 || !b->end_turn[p]) {
				continue;
			}
			b->end_banner = true;
			/* the app's report; with none (headless, the tests) the real game's 76 frames from the line to the result */
			if (b->voice_reported ? (b->voice_busy || b->clock.tick - b->voice_tick < 4) : b->clock.tick - b->voice_tick < 76) {
				continue;
			}
			bool const ahead = (c->ps[p].flags & BUST_PF_AHEAD) != 0;
			if (ahead) {
				set_dancer(b, p, 0x8c + (bust_rand(&c->rng) % 3), 0, false); bust_ambience_swell(&b->amb, 100, 0x55, 0x14);
			} else {
				set_dancer(b, p, 0x96 + (bust_rand(&c->rng) % 2), 0, false); bust_ambience_fall(&b->amb, 0x32, 7);
			}
			b->end_state[p] = 2;
			b->phase = BUST_PHASE_RESULT;   /* BG_FLAG_100: the result shot */
			b->result_tick = b->clock.tick;
			b->music_fade_request = 0x32;
			int const o = p ^ 1;
			if (b->end_state[o] == 1) {
				bool const oa = (c->ps[o].flags & BUST_PF_AHEAD) != 0;
				set_dancer(b, o, oa ? 0x8c + (bust_rand(&c->rng) % 3) : 0x96 + (bust_rand(&c->rng) % 2), 0, false);
				b->end_state[o] = 2;
			}
		}
	}
	if (b->phase == BUST_PHASE_SONG_END && (b->versus || b->practice || b->demo || !b->rules) && b->dancer[0].finished && b->dancer[1].finished) {
		/* end_machine (0x800248c4): the leader gets the win reaction on the announcer's slot,
		 * then the result clips: the winner celebrates (0x8c..0x8e), the other droops
		 * (0x96/0x97). A tie (states 0x14/0x15) droops both. The round is decided 60 ticks after the clips
		 * end (state 4). The bonus finale (score >= 50000 at level 6) and the banners are
		 * not modelled. */
		if (b->practice) {
			b->phase = BUST_PHASE_DONE; return;
		}   /* the practice result screen follows */
		b->phase = BUST_PHASE_RESULT;
		b->result_tick = b->clock.tick;
		b->music_fade_request = 0x32;   /* the turn dancer's reaction starts: fn_8003cc0c(0x32) */
		if (b->rules && c->score[0] == c->score[1]) {
			/* States 0x14 / 0x15: both dancers droop (clip 0x96 / 0x97), the leader-less turn dancer (player 0) drops the
			 * ambience and starts the longer fade (0x46); the round ends with its clip, with no 60-tick hold. */
			b->tie = true;
			b->music_fade_request = 0x46;
			bust_ambience_fall(&b->amb, 0x32, 0);
			for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
				set_dancer(b, p, 0x96 + (bust_rand(&c->rng) % 2), 0, false);
			}
		}
		if (c->score[0] != c->score[1]) {
			bust_ambience_swell(&b->amb, 100, 0x55, 0x14);   /* the leader's reaction */
		}
		bool const tie = c->score[0] == c->score[1];
		if (b->rules && !tie) {
			int const w = c->score[0] > c->score[1] ? 0 : 1;
			int const m = c->moveset[w];
			if (m >= 0 && m < BUST_ROSTER_MAX) {
				play_cue(BUST_CUE_REACTION_SLOT, b->data.win_reaction[m]);
			}
			set_dancer(b, w, 0x8c + (bust_rand(&c->rng) % 3), 0, false);
			set_dancer(b, 1 - w, 0x96 + (bust_rand(&c->rng) % 2), 0, false);
		}
	}
	if (b->phase == BUST_PHASE_RESULT) {
		bool ended = true;
		for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
			if (!b->dancer[p].finished && !b->dancer[p].looping) {
				ended = false;
			}
		}
		bool const behind = b->rules && !b->versus && !b->demo && !b->free_play && !(c->ps[b->human].flags & BUST_PF_AHEAD);
		if (behind && b->cd_state == 0 && ended && b->loss_prompt) {
			b->cd_state = 4;   /* the port's prompt: the app asks */
			bust_ambience_fall(&b->amb, 0x32, 0);
		} else if (behind && b->cd_state == 0 && ended) {
			/* DS_COUNT_START: mode_step = 499 */
			b->cd_state = 1;
			b->cd_step = 499;
			bust_ambience_fall(&b->amb, 0x32, 0);
			b->cd_prev_pad = b->pad_held;
			b->cd_edges = 0;
		}
		if (b->cd_state == 1) {   /* the pad's presses gathered every tick, read on the game frame (a one-tick tap counts) */
			b->cd_edges |= b->pad_held & ~b->cd_prev_pad;
			b->cd_prev_pad = b->pad_held;
		}
		if (b->cd_state == 1 && (b->clock.tick & 1) == 0) {
			/* the countdown and its tail step once a game frame (2 ticks), as dancer_state_machine runs: the real Japanese
			 * game's digit changes every 100 vblanks (.claude/docs/mechanics/Enthusiasm.md) */
			/* DS_COUNT_RUN: a cue every 50 frames; Cross takes 50 off the count; Start is the continue: mode_stage = 2 and gate
			 * 0x800 at once (0x800207c8..0x800207dc), so mode13_exit retries the round with no tail. */
			u32 const edge = b->cd_edges;
			b->cd_edges = 0;
			b->cd_step--;
			if (b->cd_step % 50 == 0) {
				play_cue(BUST_CUE_ANY_SLOT, 0xe);
			}
			if (edge & BUST_PAD_CROSS) {
				b->cd_step -= 0x32;
			}
			if (edge & BUST_PAD_START) {
				b->cd_quit = true;
			}
			if (b->cd_quit) {
				b->cd_state = 3;
			} else if (b->cd_step < 0) {
				b->cd_state = 2; b->cd_step = 100;
			}
		} else if (b->cd_state == 2 && (b->clock.tick & 1) == 0) {
			/* DS_COUNT_END: 100 game frames, then the mode ends */
			b->cd_step--;
			if (b->cd_step < 0) {
				b->cd_state = 3;
			}
		}
		if (behind) {
			ended = b->cd_state == 3;
		}
		/* The bonus finale replaces the 60-tick hold of a winner with 50000+ points at level 6+. */
		bool const finale_ok = b->rules && !b->versus && !behind && c->score[b->human] > 49999
			&& c->ps[b->human].level >= 6 && !b->no_finale;
		b->fin_due = finale_ok && b->fin_state == 0;
		/* the port's: Start or any face button skips the whole finale, from the result's reaction that leads into it (the
		 * original reads Cross in DS_FINALE_DANCE / IDLE only): the picture and the sound fade out (fin_state 7), then the round ends */
		static u32 fin_prev_pad;
		u32 const fin_edge = b->pad_held & ~fin_prev_pad;
		fin_prev_pad = b->pad_held;
		if (fin_edge & FINALE_SKIP) {
			bust_battle_skip_finale(b);   /* only while the finale is due or on */
		}
		if (finale_ok && b->fin_state == 0 && ended) {
			b->fin_state = 1;
		}
		if (b->fin_state >= 3 && b->fin_state <= 5) {
			b->fin_music_clock++;
		}
		if (b->fin_state) {
			switch (b->fin_state) {
			case 1:   /* DS_FINALE_OPEN: song 0xe; the app scales the volume by 155/127 */
				b->song_request = BUST_BATTLE_FINALE_SONG;
				bust_ambience_fall(&b->amb, 0x32, 0x14);
				b->music_ended = false;
				b->fin_clock = 0;
				b->fin_state = 2;
				break;
			case 2:   /* DS_FINALE_SYNC: the stream starts, the music clock restarts */
				if (++b->fin_clock >= 3) {
					b->fin_clock = 0; b->fin_music_clock = 0; b->fin_state = 3;
				}
				break;
			case 3:   /* DS_FINALE_ENTER: at clock 0x5d the cheer clip 0xa0/0xa1 stretched over 0x2e9 ticks (dancer_cmd's
				   * duration; its blend cap is 0x1000), and the other player parked in DS_DONE */
				if (++b->fin_clock >= BUST_BY_REGION(0x5d, 0x71)) {   /* NTSC-U 113 */
					set_dancer(b, b->human, 0xa0 + (bust_rand(&c->rng) % 2), FINALE_CHEER_TICKS, false);
					b->dancer[b->human].blend_cap = 0x1000;
					b->fin_parked = true;
					b->fin_state = 4;
				}
				break;
			case 4:   /* DS_FINALE_DANCE: at the clip's end the 0x50-tick fade; the dancer then holds the clip's last pose
				   * (DS_FINALE_IDLE gives it no new clip) */
				if (b->dancer[b->human].finished) {
					b->music_fade_request = 0x50; bust_ambience_swell(&b->amb, 0x50, 0x55, 7); b->fin_state = 5;
				}
				break;
			case 5:   /* DS_FINALE_IDLE: until the song ends or Cross */
				if (b->music_ended) {
					b->fin_state = 6;
				}
				break;
			case 7:   /* the port's skip: the fade, then over */
				if (++b->fin_clock >= BUST_FIN_SKIP_TICKS) {
					b->fin_state = 6;
				}
				break;
			}
			ended = b->fin_state == 6;
		}
		/* The clips end and the dancers go back to the idle; 60 ticks after that the round is decided. */
		if (ended && (behind || b->tie || b->fin_state == 6 || b->clock.tick - b->result_tick >= 60)) {
			if (b->versus || b->free_play) {
				b->result = c->score[0] > c->score[1] ? BUST_ROUND_NEXT : BUST_ROUND_LOST;   /* player 0 won or not; the screen reads the scores */
			} else if (behind && b->cd_quit) {
				b->result = BUST_ROUND_RETRY;   /* mode13_exit: beat_gate 0x800 */
			} else {
				b->ladder.ai_level = b->ctx.ai_counter;   /* the round's increments carry to the next round */
				b->result = bust_ladder_round_end(&b->ladder, (c->ps[b->human].flags & BUST_PF_AHEAD) != 0,
					c->score[b->human]);
				b->ctx.ai_counter = b->ladder.ai_level;
			}
			b->phase = BUST_PHASE_DONE;
		}
	}
}

bool bust_battle_finale_near(bust_battle_state const *const b)
{
	return b && b->rules && !b->versus && !b->no_finale && b->fin_state == 0 && b->ctx.score[b->human] > 49999
		&& b->ctx.ps[b->human].level >= 6;
}

bool bust_battle_in_finale(bust_battle_state const *const b) { return b && ((b->fin_state >= 1 && b->fin_state <= 5) || (b->fin_due && b->phase == BUST_PHASE_RESULT)); }

void bust_battle_loss_answer(bust_battle_state *const b, bool const retry)
{
	if (!b || b->cd_state != 4) {
		return;
	}
	if (retry) {
		b->cd_quit = true;
		b->cd_state = 3;
	} else {
		b->cd_state = 2;
		b->cd_step = 100;
	}
}

void bust_battle_skip_finale(bust_battle_state *const b)
{
	if (!bust_battle_in_finale(b)) {
		return;
	}
	b->fin_due = false;
	b->song_request = -1;   /* a finale song not yet started stays unstarted */
	if (b->free_play || b->versus || b->practice || b->demo) {
		/* no stage follows: the finale ends at once, the round's end comes up over the stage (no fade) */
		b->fin_state = 6;
		b->fin_clock = 0;
		b->music_fade_request = 8;
		bust_ambience_fall(&b->amb, 8, 0);
		return;
	}
	b->fin_state = 7;
	b->fin_skipped = true;
	b->fin_clock = 0;
	b->music_fade_request = BUST_FIN_SKIP_TICKS / 2;   /* game frames */
	bust_ambience_fall(&b->amb, BUST_FIN_SKIP_TICKS / 2, 0);
}

int bust_battle_skip_fade(bust_battle_state const *b)
{
	if (!b || !b->fin_skipped) {
		return 0;
	}
	if (b->fin_state != 7) {
		return 255;
	}
	/* cubic: a subtracted grey darkens a dim frame (the stages' mean is about 45 of 255) long before it is white, so the
	 * grey rises slowly first and the picture reaches black on the last tick */
	f32 const u = (f32)(b->fin_clock + 1) / BUST_FIN_SKIP_TICKS;
	int const v = (int)(255.0f * u * u * u + 0.5f);
	return v > 255 ? 255 : v;
}

/* The effect's next game frame on a copy (drawing between frames): the copy's own generator and cue, the root one A_POS
 * step on. The game's effect, generator and cues are untouched. */
static void fx_run_ahead(bust_battle_state *b, int p)
{
	b->fx_tick = b->clock.tick;
	b->fx_ring_on[p][0] = bust_fx_ring_get(&b->fx[p], &b->fx_ring[p][0]);
	b->fx_next_count[p] = 0;
	b->fx_ring_on[p][1] = false;
	if (!bust_fx_active(&b->fx[p])) {
		return;
	}
	static bust_fx copy;
	copy = b->fx[p];
	bust_rng rng = b->ctx.rng;
	bust_battle_dancer const *const d = &b->dancer[p];
	for (int k = 0; k < 3; k++) {
		copy.root[k] = d->pos[k] + (d->pos[k] - d->pos_prev[k]);
	}
	b->fx_next_count[p] = bust_fx_frame(&copy, 2, &rng, b->fx_next[p]);
	b->fx_ring_on[p][1] = bust_fx_ring_get(&copy, &b->fx_ring[p][1]);
}

/* How far the drawn time is from the effects' frame toward the next (0..1; game frames are two ticks). */
static f32 fx_blend(bust_battle_state const *const b)
{
	if (!(b->render_sub > 0.0f) && !b->render_smooth) {
		return 0.0f;
	}
	f32 const w = ((f32)(b->clock.tick - b->fx_tick) + b->render_sub) * 0.5f;
	return w < 0.0f ? 0.0f : w > 1.0f ? 1.0f : w;
}

static s32 lerp_s32(s32 const a, s32 const c, f32 const w) { return a + (s32)lroundf((f32)(c - a) * w); }

bust_fx_sprite bust_battle_fx_sprite_at(bust_battle_state const *const b, int p, int const i)
{
	bust_fx_sprite sp = b->fx_sprites[p][i];
	f32 const w = fx_blend(b);
	if (w <= 0.0f || b->fx_next_count[p] != b->fx_sprite_count[p]) {
		return sp;
	}
	bust_fx_sprite const *const n = &b->fx_next[p][i];
	if (n->u != sp.u || n->v != sp.v || n->clut_row != sp.clut_row || n->blend != sp.blend) {
		return sp;
	}
	sp.x = lerp_s32(sp.x, n->x, w); sp.y = lerp_s32(sp.y, n->y, w); sp.z = lerp_s32(sp.z, n->z, w);
	sp.bright = lerp_s32(sp.bright, n->bright, w);
	sp.scale = lerp_s32(sp.scale, n->scale, w);
	return sp;
}

bool bust_battle_fx_ring_at(bust_battle_state const *const b, int p, bust_fx_ring *const out)
{
	if (!bust_fx_ring_get(&b->fx[p], out)) {
		return false;   /* the live effect's (one started or stopped since stays so) */
	}
	f32 const w = fx_blend(b);
	if (w <= 0.0f || !b->fx_ring_on[p][0] || !b->fx_ring_on[p][1] || memcmp(out, &b->fx_ring[p][0], sizeof *out)) {
		return true;
	}
	bust_fx_ring const *const n = &b->fx_ring[p][1];
	out->x = lerp_s32(out->x, n->x, w); out->y = lerp_s32(out->y, n->y, w); out->z = lerp_s32(out->z, n->z, w);
	out->radius = lerp_s32(out->radius, n->radius, w);
	out->r = lerp_s32(out->r, n->r, w); out->g = lerp_s32(out->g, n->g, w); out->b = lerp_s32(out->b, n->b, w);
	return true;
}

void bust_battle_tick(bust_battle_state *const b)
{
	if (!b->running) {
		return;
	}
	/* netplay: the other side's pulse must end before the next beat; the clock holds until its decision comes (the music's
	 * catch-up runs the ticks after) */
	b->net.stalled = bust_battle_net_waits(b);
	if (b->net.stalled) {
		b->net.stall_ticks++;
		return;
	}
	battle_tick_body(b);
	/* the effects run once per game frame (2 ticks), after the rules: an effect the frame starts has its first update in
	 * that frame (fx_dispatch at the end of each CharStruct's draw follows fx_start; the real game's captures) */
	if ((b->clock.tick & 1) == 0) {
		for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
			/* the effect follows the dancer: each frame's sparks are placed from the root of that frame (Effects.md; a
			 * root kept from fx_start would leave the sparks where the dancer was when they began) */
			if (bust_fx_active(&b->fx[p])) {
				memcpy(b->fx[p].root, b->dancer[p].pos, sizeof b->fx[p].root);
			}
			b->fx_sprite_count[p] = bust_fx_active(&b->fx[p]) ? bust_fx_frame(&b->fx[p], 2, &b->ctx.rng, b->fx_sprites[p]) : 0;
			fx_run_ahead(b, p);
			if (b->fx[p].cue) {
				bust_cue const c = { BUST_CUE_ANY_SLOT, b->fx[p].cue, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 };
				bust_cue_play(&c);
				b->fx[p].cue = 0;
			}
		}
	}
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		step_placement(b, p);
	}
}

/* ticks the clock may fall behind the music before it is moved */
enum { MUSIC_DRIFT_TICKS = 5 };

int bust_battle_music_behind(bust_battle_state const *const b, double const seconds)
{
	/* The beat clock runs on game ticks (music_clock, +1 per vblank) against the song's own beat table; the music
	 * position only moves it forward after a stall, by ticks run in turn (a jump would skip their rules, the opponent's
	 * rand() and the stage's frames: the round would differ by where a machine stalled). A clock ahead of the music is
	 * left alone (an earlier tick would put the sub-beat offset before the last onset). */
	if (!b || !b->running || b->phase != BUST_PHASE_PLAY || seconds <= 0.0) {
		return 0;
	}
	s32 const target = (s32)(seconds * BUST_TICKS_PER_SECOND) + b->intro_delay;   /* the song started that much later */
	s32 const behind = target - (s32)b->clock.tick;
	return behind > MUSIC_DRIFT_TICKS ? (int)behind : 0;
}

void bust_battle_restart(bust_battle_state *const b)
{
	if (!b) {
		return;
	}
	begin_round(b);
	if (b->tutorial) {   /* the Tutorial from its first part */
		tutorial_part(b, BUST_TUT_SOLO);
	}
}

int bust_battle_next_round(bust_battle_state *const b)
{
	if (!b || b->phase != BUST_PHASE_DONE || b->result != BUST_ROUND_NEXT) {
		return -1;
	}
	int const opp = bust_ladder_opponent(&b->ladder, &b->data);
	if (opp < 0) {
		return -1;
	}
	b->stage = bust_ladder_stage(&b->ladder, opp);
	b->round_index++;
	begin_round(b);
	return opp;
}
