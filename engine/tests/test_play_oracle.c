/* test_play_oracle.c — a played round against the real game, tick by tick (.claude/docs/mechanics/Placement.md "A played round"):
 * FRIE against the CPU's HIRO on HIRO's stage with a scripted player 1 (tools/trace/battle_dump.lua BD_PLAY=1, the regions
 * its dump.txt lists), proprietary/re/play_hiro (the free sections' moves and the solos) and play_hiro_attack (with
 * player 1's attacks), or the one directory $BUST_PLAY_DUMP (its stage $BUST_PLAY_STAGE). The engine is given the capture's
 * pad (the template 0x800691b0, sampled every vsync) and, before every tick, the capture's rand word; both runs are
 * aligned on the music clock (0x80097ac0 = the engine's tick); $BUST_PLAY_P1 names player 1's dancer (FRIE). Compared on every tick to a bar past the song's end: both
 * PlayerStates, the scores, each dancer's clip, A_POS and A_XFORM_T. Skipped without the dumps. A capture with the camera's regions also compares the director's eye and target on every tick (BUST_PLAY_CAMERA=1 with
 * BUST_PLAY_TRACE lists the ticks apart). BUST_PLAY_VERBOSE=1 lists
 * every clip start of both runs and the first differing states; BUST_PLAY_TRACE=FROM,TO every tick of that span. */
#include <math.h>

#include <dirent.h>

#include "../src/app/battle_setup.h"
#include "../src/app/cheevos_map.h"
#include "../src/game/chart.h"
#include "../src/game/roster.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

/* a round's achievement bytes by engine tick, the map's and the capture's (NULL where the capture has no record) */
static bust_cheevos_round const *ra_eng_at(int i);
static bust_cheevos_round const *ra_real_at(int i);

enum { MAXF = 9000, MAXR = 32 };
typedef struct { char base[8]; u32 off, len; size_t at; } region;
static region regs[MAXR];
static int nregs;
static size_t rec_len;

static bool read_regions(char const *const dir)
{
	char path[1300];
	snprintf(path, sizeof path, "%s/dump.txt", dir);
	FILE *const f = fopen(path, "r");
	if (!f) {
		return false;
	}
	rec_len = 16;
	char line[128];
	while (nregs < MAXR && fgets(line, sizeof line, f)) {
		region *const r = &regs[nregs];
		unsigned off, len, stride, count;
		if (sscanf(line, "%7[a-z0-9]+%x:%x@%x*%u", r->base, &off, &len, &stride, &count) != 5) {
			continue;
		}
		r->off = off; r->len = len * count; r->at = rec_len;
		rec_len += r->len;
		nregs++;
	}
	fclose(f);
	return nregs > 0;
}

/* The region `base+off` of a record, or NULL. */
static u8 const *reg(u8 const *const rec, char const *const base, u32 const off)
{
	for (int i = 0; i < nregs; i++) {
		if (!strcmp(regs[i].base, base) && regs[i].off == off) {
			return rec + regs[i].at;
		}
	}
	return NULL;
}

typedef struct {
	s32 pos[2][3], xf[2][3], clip[2], frame[2], score[2], gauge[2];
	u16 flags[2], last[2];
	s16 combo[2], level[2], energy[2];
	u32 gate;
	bust_cheevos_round ra;   /* the bytes the achievements read: the capture's, and the map's (app/cheevos_map.h) */
	bool ra_counter;
	s32 eye[3], tgt[3];
	bool cam;
} snap;

static u32 psx_to_pad(u16 w)
{
	static u16 const map[][2] = { { BUST_PSX_UP, BUST_PAD_UP }, { BUST_PSX_DOWN, BUST_PAD_DOWN }, { BUST_PSX_LEFT, BUST_PAD_LEFT },
		{ BUST_PSX_RIGHT, BUST_PAD_RIGHT }, { BUST_PSX_TRIANGLE, BUST_PAD_TRIANGLE }, { BUST_PSX_CIRCLE, BUST_PAD_CIRCLE },
		{ BUST_PSX_CROSS, BUST_PAD_CROSS }, { BUST_PSX_SQUARE, BUST_PAD_SQUARE } };
	u32 o = 0;
	for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
		if (w & map[i][0]) {
			o |= map[i][1];
		}
	}
	return o;
}

/* The achievements' verdicts (the set a disc's RetroAchievements login fetched: tools/dev/ra_set.py, proprietary/re/ra):
 * the client judges the set on a round's bytes, vblank by vblank, against a server of the test's own. */
static char *ra_set;          /* the server's answer with the set, or NULL */
static bust_cheevos *ra_now;

static void ra_sent(void *ctx, u32 const id, bust_cheevos_request const *const req)
{
	(void)ctx;
	char const *const q = req->post ? req->post : req->url;
	char const *body = "{\"Success\":true}";
	if (strstr(q, "r=login2")) {
		body = "{\"Success\":true,\"User\":\"Player\",\"AvatarUrl\":\"http://server/UserPic/Player.png\",\"Token\":\"T\",\"Score\":0,\"SoftcoreScore\":0,\"Messages\":0}";
	} else if (strstr(q, "r=achievementsets")) {
		body = ra_set;
	}
	bust_cheevos_answer(ra_now, id, 200, body, strlen(body));
}

static void ra_set_read(char const *const root)
{
	char dir[1200], path[1600];
	snprintf(dir, sizeof dir, "%s/proprietary/re/ra", root);
	DIR *const d = opendir(dir);
	if (!d) {
		return;
	}
	for (struct dirent *e; !ra_set && (e = readdir(d)) != NULL;) {
		if (strncmp(e->d_name, "set_", 4) != 0 || !strstr(e->d_name, ".json")) {
			continue;
		}
		snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
		FILE *const f = fopen(path, "rb");
		if (f) {
			ra_set = calloc(1, 1u << 20);
			if (!fread(ra_set, 1, (1u << 20) - 1, f)) {
				free(ra_set); ra_set = NULL;
			}
			fclose(f);
		}
	}
	closedir(d);
}

enum { RA_UNLOCKS = 16 };
typedef struct { u32 id; int at; } ra_unlock;

/* The set judged on `n` vblanks of a round's bytes (`at(i)`), in a ladder round on HARD with the prompts off; the
 * unlocks and their vblanks. The bytes go to NTSC-U's addresses, the set's. */
static int ra_verdicts(bust_cheevos_round const *(*const at)(int i), int const n, ra_unlock out[RA_UNLOCKS])
{
	int count = 0;
	ra_now = bust_cheevos_open("v0", "test", ra_sent, NULL);
	bust_region const region = bust_region_get();
	bust_region_set(BUST_REGION_NTSC_U);
	bust_cheevos_map_declare(ra_now);
	bust_cheevos_login_password(ra_now, "Player", "secret");
	bust_cheevos_load(ra_now, "0123456789abcdef0123456789abcdef");
	bust_cheevos_game const g = { .scene_kind = 1, .difficulty = 2, .cursor = 3, .moveset = { 2, 8 }, .stage_id = 8, .loader_stage_id = 8 };
	for (int i = 0; i < n && bust_cheevos_loaded(ra_now); i++) {
		bust_cheevos_round const *const r = at(i);
		if (!r) {
			continue;
		}
		bust_cheevos_map_serve(ra_now, &g, r);
		bust_cheevos_frame(ra_now);
		bust_cheevos_event e;
		while (bust_cheevos_next_event(ra_now, &e)) {
			if (e.kind == BUST_CHEEVOS_EV_UNLOCK && count < RA_UNLOCKS) {
				out[count++] = (ra_unlock){ e.id, i };
			}
		}
	}
	bust_region_set(region);
	bust_cheevos_close(ra_now);
	return count;
}

static snap const *ra_view_eng, *ra_view_real;
static int const *ra_view_rec;
static bust_cheevos_round const *ra_eng_at(int const i) { return ra_view_rec[i] >= 4 ? &ra_view_eng[i].ra : NULL; }
static bust_cheevos_round const *ra_real_at(int const i) { return ra_view_rec[i] >= 4 ? &ra_view_real[ra_view_rec[i]].ra : NULL; }

/* One capture's round; false when it is not there. */
static bool run(char const *const disc, char const *const dp, char const *const stage_code, char const *const p1_code, f64 const stray)
{
	char path[1300];
	snprintf(path, sizeof path, "%s/dump.bin", dp);
	FILE *const f = fopen(path, "rb");
	nregs = 0;
	if (!f || !read_regions(dp)) {
		if (f) {
			fclose(f);
		}
		return false;
	}
	static u8 *buf;
	buf = malloc(rec_len * MAXF);
	int n = (int)(fread(buf, 1, rec_len * MAXF, f) / rec_len);
	fclose(f);
	static snap real[MAXF];
	static s32 clock_of[MAXF], seed_idx[MAXF * 2];   /* the record whose music clock is t */
	static u16 pad_of[MAXF];
	static u32 seed_of[MAXF];
	memset(seed_idx, 0xff, sizeof seed_idx);
	u8 ai = 0;
	bool ai_set = false;
	int restarts = 0;
	int const nrec = n;
	for (int i = 0; i < nrec; i++) {
		u8 const *const m = buf + (size_t)i * rec_len;
		u8 const *const cx = reg(m, "abs", 0x80068740u), *const ck = reg(m, "abs", 0x80097ac0u), *const pd = reg(m, "abs", 0x800691b0u);
		if (!cx || !ck || !pd) {
			printf("  %s lacks the context, the clock or the pad\n", dp); free(buf); return false;
		}
		/* the clock restarts once at the load; a second restart is the round's end (the clock counts again under the
		 * result, the final scores held, and its values would stand for the round's first ticks): the read ends there */
		if (i > 0 && (s32)rd32(ck) < 10 && clock_of[i - 1] > 100) {
			restarts++;
			if (restarts == 2) {
				n = i; break;
			}
		}   /* to 0 from a running clock */
		snap *const s = &real[i];
		for (int p = 0; p < 2; p++) {
			char const *const b = p ? "p2" : "p1";
			u8 const *const ps = cx + 0x70 + 0x14 * p, *const a = reg(m, b, 0x36f4), *const x = reg(m, b, 0x439c), *const e = reg(m, b, 0x43e8);
			for (int k = 0; k < 3; k++) {
				s->pos[p][k] = (s32)rd32(a + 4 * k); s->xf[p][k] = (s32)rd32(x + 4 * k);
			}
			s->clip[p] = (s32)rd32(e + 8);
			s->frame[p] = (s32)rd32(e + 16);
			s->score[p] = (s32)rd32(cx + 0x58 + 4 * p);
			s->gauge[p] = (s32)rd32(cx + 0x50 + 4 * p);
			s->last[p] = rd16(ps); s->combo[p] = (s16)rd16(ps + 4); s->flags[p] = rd16(ps + 6);
			s->energy[p] = (s16)rd16(ps + 0xe); s->level[p] = (s16)rd16(ps + 0x10);
		}
		s->gate = rd32(cx + 0x1c);
		s->ra.gate = cx[0x1c];
		for (int p = 0; p < 2; p++) {
			u8 const *const ps = cx + 0x70 + 0x14 * p;
			s->ra.ps[p] = (bust_cheevos_player){ rd16(ps), rd16(ps + 6), (s16)rd16(ps + 0xe) };
		}
		{
			u8 const *const bc = reg(m, "abs", 0x80068498u);
			s->ra_counter = bc != NULL;
			s->ra.beat_counter = bc ? rd16(bc) : 0;
		}
		{   /* the camera's eye and target (0x80061470, 0x800613f0), when the capture has them */
			u8 const *const ce = reg(m, "abs", 0x80061470u), *const ct = reg(m, "abs", 0x800613f0u);
			s->cam = ce && ct;
			for (int k = 0; k < 3 && s->cam; k++) {
				s->eye[k] = (s32)rd32(ce + 4 * k); s->tgt[k] = (s32)rd32(ct + 4 * k);
			}
		}
		clock_of[i] = (s32)rd32(ck);
		pad_of[i] = rd16(pd);
		seed_of[i] = rd32(m + 4);
		if (!ai_set && real[i].pos[0][1] != 0) {
			ai = cx[0x11]; ai_set = true;
		}   /* the round's first (an attack taken raises it) */
		/* the battle's clock restarts once after the load: the last record of a clock value wins */
		if (clock_of[i] >= 0 && clock_of[i] < MAXF * 2 && real[i].pos[0][1] != 0) {
			seed_idx[clock_of[i]] = i;
		}
	}
	bust_assets *const as = bust_assets_open(disc);
	if (!as || !bust_content_ensure_default(as)) {
		free(buf); return false;
	}
	char const *const sc = getenv("BUST_PLAY_STAGE");
	int const stage = bust_chart_stage_of(sc && *sc ? sc : stage_code);
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_battle_state b;
	static bust_battle_setup s;
	static bust_scene scn;
	char const *p1 = getenv("BUST_PLAY_P1");   /* player 1's dancer: the capture's BD_SLOT (the list's, else FRIE) */
	if (!p1 || !*p1) {
		p1 = p1_code;
	}
	int const p1_id = bust_roster_id(p1);
	if (p1_id < 0) {
		printf("FAIL: BUST_PLAY_P1 %s is no dancer\n", p1); failures++; free(buf); return false;
	}
	bust_battle_start(&b, as, 7, p1_id, 1, stage);
	bust_scene_init(&scn);
	bust_setup_init(&s, as, r, &scn);
	bust_setup_load_round(&s, &b);
	/* the capture's ladder table is all BD_STAGE: the AI counter is the capture's */
	b.ctx.ai_counter = b.ladder.ai_level = ai;
	bool const verbose = getenv("BUST_PLAY_VERBOSE") != NULL;
	int trace0 = 0, trace1 = -1;   /* BUST_PLAY_TRACE=FROM,TO: every tick of that span listed as the clip starts are */
	{
		char const *t = getenv("BUST_PLAY_TRACE");
		if (t && sscanf(t, "%d,%d", &trace0, &trace1) != 2) {
			trace1 = -1;
		}
	}
	static snap eng[MAXF];
	static int rec_of[MAXF], state_of[MAXF];   /* the record of the tick's clock; the one after, where the frame's rules are done */
	int en = 0, pulses = 0, unmatched = 0, max_skip = 0, end_tick = -1;
	int cam_steps = 0, cam_redrawn = 0;
	static bust_battle_state saved;
	bust_cheevos_round view;
	memset(&view, 0, sizeof view);
	bust_cheevos_round_begin(&view);
	for (; en < MAXF - 1; en++) {
		int const t = (int)b.clock.tick + 1, ri = t < MAXF * 2 ? seed_idx[t] : -1;
		if (ri < 0 && t > 2000) {
			break;
		}
		if (b.phase != BUST_PHASE_PLAY && end_tick < 0) {
			end_tick = t;
		}
		if (end_tick >= 0 && t > end_tick + 100) {
			break;   /* the last bar's moves; the result's clips are drawn at random */
		}
		if (ri > 0) {
			bust_battle_set_pad(&b, psx_to_pad(pad_of[ri]));
			b.ctx.rng.state = seed_of[ri - 1];
		}
		/* The dump falls at a vsync, inside a game frame: the frame before's last draws (its dancers' and stage's) come
		 * between the captured word and the rules' (.claude/docs/mechanics/Random.md). On a confirm pulse the tick is run again
		 * with one more draw skipped until the CPU's outcome is the real one's. The real frame is half done on the
		 * pulse's own record, and the engine's pulse on an odd tick has its command wait for the even one: the outcome is
		 * read a tick on, against the record after that. */
		saved = b;
		bust_battle_tick(&b);
		if (ri > 0 && (b.ctx.gate & BUST_BG_CONFIRM)) {
			int const cpu = 1 - b.human, tq = (t | 1) + (t & 1 ? 2 : 0), rq = tq < MAXF * 2 ? seed_idx[tq] : -1;
			int const r1 = t + 1 < MAXF * 2 ? seed_idx[t + 1] : -1;
			snap const *const q = &real[rq > 0 ? rq : ri];
			int k = -1;
			bool ok = false;
			pulses++;
			while (!ok) {
				k++;
				if (k >= 400 || rq <= 0 || r1 <= 0) {
					break;
				}
				b = saved;
				b.ctx.rng.state = seed_of[ri - 1];
				for (int j = 0; j < k; j++) {
					bust_rand(&b.ctx.rng);
				}
				bust_battle_tick(&b);
				if (t & 1) {
					bust_battle_set_pad(&b, psx_to_pad(pad_of[r1])); bust_battle_tick(&b);
				}
				/* the stream's end drops the combos on the pulse's own tick (the original a game frame later) */
				bool const ended = b.phase != BUST_PHASE_PLAY;
				ok = (ended || (b.ctx.ps[cpu].last_move == q->last[cpu] && b.ctx.ps[cpu].combo == q->combo[cpu])) && b.ctx.score[cpu] == q->score[cpu]
					&& b.ctx.ps[cpu].energy == q->energy[cpu] && b.dancer[cpu].clip == q->clip[cpu];
			}
			if (!ok) {
				unmatched++;
				if (verbose) {
					printf("  tick %5d: no draw gives the CPU's real outcome: last %u / %u combo %d / %d score %d / %d energy %d / %d clip %d / %d\n",
						t, q->last[cpu], b.ctx.ps[cpu].last_move, q->combo[cpu], b.ctx.ps[cpu].combo, (int)q->score[cpu], (int)b.ctx.score[cpu],
						q->energy[cpu], b.ctx.ps[cpu].energy, (int)q->clip[cpu], b.dancer[cpu].clip);
				}
				k = 0;
			} else if (k > max_skip) {
				max_skip = k;
			}
			b = saved;
			b.ctx.rng.state = seed_of[ri - 1];
			for (int j = 0; j < k; j++) {
				bust_rand(&b.ctx.rng);
			}
			bust_battle_tick(&b);
		}
		bust_cheevos_round_tick(&view, &b);
		bust_setup_pose_dancers(&s, &b);
		{
			/* The camera's step. A turn's cut is a section drawn at random: where the step leaves the real eye, it is run
			 * again with more draws skipped before it, until it is the real shot (as the CPU's outcome is found above). */
			int const rs = (t | 1) < MAXF * 2 ? seed_idx[t | 1] : -1;
			snap const *const q = rs > 0 ? &real[rs] : NULL;
			static bust_camdir cam0;
			static bust_camdir_env env0;
			__typeof__(s.cam_late) const late0 = s.cam_late;
			int const phase0 = s.cam_phase;
			u32 const rng0 = b.ctx.rng.state;
			cam0 = s.camdir; env0 = s.cenv;
			bust_setup_step_camera(&s, 1);
			if (q && q->cam && phase0 == 1) {
				cam_steps++;
				f64 d = 0;
				for (int k = 0; k < 3; k++) {
					d += (f64)(q->eye[k] - s.camdir.eye[k]) * (q->eye[k] - s.camdir.eye[k]);
				}
				/* a new section, or the same one started again (a turn's draw can land on the section playing: its phase
				 * starts over, play_kapo's tick 5100) */
				bool const cut = cam0.mode != s.camdir.mode || cam0.section != s.camdir.section
					|| (s.camdir.mode == BUST_CAM_PATH && s.camdir.phase < cam0.phase);
				f64 best = d;
				if (cut && getenv("BUST_PLAY_CAMERA")) {
					printf("    tick %d: the camera's mode %d > %d, the eye %.1f from the real one\n", t, (int)cam0.mode, (int)s.camdir.mode, sqrt(d));
				}
				/* past 64 draws on: any state (the real draw was made before the captured word: one section of the eight) */
				for (int skip = 1; skip <= 64 + 256; skip++) {
					if (!cut || d <= 24.0 * 24.0) {
						break;
					}
					s.camdir = cam0; s.cenv = env0; s.cam_late = late0; s.cam_phase = phase0;
					b.ctx.rng.state = skip <= 64 ? rng0 : (u32)skip * 2654435761u;
					for (int j = 0; j < skip && skip <= 64; j++) {
						bust_rand(&b.ctx.rng);
					}
					bust_setup_step_camera(&s, 1);
					d = 0;
					for (int k = 0; k < 3; k++) {
						d += (f64)(q->eye[k] - s.camdir.eye[k]) * (q->eye[k] - s.camdir.eye[k]);
					}
					if (d <= 24.0 * 24.0) {
						cam_redrawn++;
					}
					if (d < best) {
						best = d;
					}
				}
				if (cut && d > 24.0 * 24.0 && getenv("BUST_PLAY_CAMERA")) {
					printf("    tick %d: no draw gives the real cut (the nearest eye %.1f away)\n", t, sqrt(best));
				}
				b.ctx.rng.state = rng0;
			}
		}
		snap *const e = &eng[en];
		for (int k = 0; k < 3; k++) {
			e->eye[k] = s.camdir.eye[k]; e->tgt[k] = s.camdir.target[k];
		}
		rec_of[en] = ri;
		{ int const rs = (t | 1) < MAXF * 2 ? seed_idx[t | 1] : -1; state_of[en] = rs > 0 ? rs : ri; }
		for (int p = 0; p < 2; p++) {
			for (int k = 0; k < 3; k++) {
				e->pos[p][k] = b.dancer[p].pos[k]; e->xf[p][k] = b.dancer[p].xform_t[k];
			}
			e->clip[p] = b.dancer[p].clip;
			e->frame[p] = bust_battle_dancer_keyframe(&b, p);
			e->score[p] = b.ctx.score[p];
			e->gauge[p] = b.ctx.gauge[p];
			e->last[p] = b.ctx.ps[p].last_move; e->combo[p] = b.ctx.ps[p].combo; e->flags[p] = b.ctx.ps[p].flags;
			e->energy[p] = b.ctx.ps[p].energy; e->level[p] = b.ctx.ps[p].level;
		}
		e->gate = b.ctx.gate;
		e->ra = view;
	}
	printf("test: a played round against %s (%d records, %d engine ticks, AI counter %u)\n", dp, n, en, ai);
	{
		/* The achievements' bytes, vblank by vblank: the map's (app/cheevos_map.h) against the capture's record of the
		 * same clock, to the read's end. The gate, the beat counter and the energies are the console's on every vblank.
		 * A confirm's frame is half done at its first vblank on the console (where the vblank falls in the frame's rules
		 * is the emulator's timing): a side's last move or flags can be a vblank behind there, a few times a round. */
		int gate = 0, last = 0, flags = 0, energy = 0, counter = 0, tot = 0;
		for (int i = 3; i < en; i++) {
			int const ri = rec_of[i];
			if (ri < 4) {
				continue;
			}
			bust_cheevos_round const *const e = &eng[i].ra, *const q = &real[ri].ra;
			tot++;
			gate += e->gate != q->gate;
			counter += real[ri].ra_counter && e->beat_counter != q->beat_counter;
			for (int p = 0; p < 2; p++) {
				last += e->ps[p].last_move != q->ps[p].last_move;
				flags += e->ps[p].flags != q->ps[p].flags;
				energy += e->ps[p].energy != q->ps[p].energy;
				if (verbose && (e->ps[p].last_move != q->ps[p].last_move || e->ps[p].flags != q->ps[p].flags)) {
					printf("  tick %5d P%d: the achievements' bytes: last %u / %u flags %04x / %04x (gate %02x)\n", i + 1, p + 1,
						q->ps[p].last_move, e->ps[p].last_move, q->ps[p].flags, e->ps[p].flags, q->gate);
				}
			}
		}
		printf("  the achievements' bytes on %d vblanks: apart on %d (the gate), %d (the beat counter), %d (the energies), %d (the last moves), %d (the flags)\n",
			tot, gate, counter, energy, last, flags);
		CHECK(tot > 5000, "%s: the achievements' bytes were compared on %d vblanks only", dp, tot);
		CHECK(gate == 0 && counter == 0 && energy == 0, "%s: the gate (%d), the beat counter (%d) or the energies (%d) are not the console's", dp, gate, counter, energy);
		if (ra_set) {
			/* the set's verdicts on the map's bytes and on the console's: the same achievements, at the same vblanks but for a
			 * half-done frame's one */
			ra_unlock ue[RA_UNLOCKS], ur[RA_UNLOCKS];
			ra_view_eng = eng; ra_view_real = real; ra_view_rec = rec_of;
			int const ne = ra_verdicts(ra_eng_at, en, ue), nr = ra_verdicts(ra_real_at, en, ur);
			printf("  the set's verdicts: %d unlocks on the map's bytes, %d on the console's:", ne, nr);
			for (int k = 0; k < ne; k++) {
				printf(" %u at %d", (unsigned)ue[k].id, ue[k].at + 1);
			}
			printf(" /");
			for (int k = 0; k < nr; k++) {
				printf(" %u at %d", (unsigned)ur[k].id, ur[k].at + 1);
			}
			printf("\n");
			CHECK(ne == nr, "%s: the set unlocks %d achievements on the map's bytes, %d on the console's", dp, ne, nr);
			for (int k = 0; k < ne && k < nr; k++) {
				CHECK(ue[k].id == ur[k].id && abs(ue[k].at - ur[k].at) <= 1, "%s: unlock %d is %u at vblank %d on the map's bytes, %u at %d on the console's", dp, k,
					(unsigned)ue[k].id, ue[k].at + 1, (unsigned)ur[k].id, ur[k].at + 1);
			}
		}
		CHECK(last * 200 <= tot && flags * 200 <= tot, "%s: the last moves (%d) or the flags (%d) are apart on more than a confirm's half-done frames (one vblank in 200)", dp, last, flags);
	}
	int const last_play = end_tick > 0 ? end_tick - 2 : en;
	int first_state = -1, first_clip = -1, first_score = -1, clip_diff = 0, state_diff = 0, total = 0;
	f64 worst[2] = { 0, 0 }, worst_xf[2] = { 0, 0 }, late[2] = { 0, 0 };
	int worst_at[2] = { 0, 0 };
	int late_n = 0, late_off = 0;
	for (int w = 0; w < en; w += 200) {
		f64 we[2] = { 0, 0 };
		int cd = 0, sd = 0;
		for (int i = w; i < w + 200 && i < en; i++) {
			int const ri = rec_of[i];
			if (ri < 0) {
				continue;
			}
			snap const *const e = &eng[i], *const q = &real[ri], *const qs = &real[state_of[i]];
			total++;
			bool st = false, cl = false;
			for (int p = 0; p < 2; p++) {
				f64 const dx = q->pos[p][0] - e->pos[p][0], dz = q->pos[p][2] - e->pos[p][2], d = sqrt(dx * dx + dz * dz);
				if (d > we[p]) {
					we[p] = d;
				}
				if (d > worst[p]) {
					worst[p] = d; worst_at[p] = i + 1;
				}
				f64 const xx = qs->xf[p][0] - e->xf[p][0], xz = qs->xf[p][2] - e->xf[p][2];   /* the placement is mid-update on the frame's first record */
				if (sqrt(xx * xx + xz * xz) > worst_xf[p]) {
					worst_xf[p] = sqrt(xx * xx + xz * xz);
				}
				if (i > 1500 && i + 1 <= last_play && sqrt(xx * xx + xz * xz) > late[p]) {
					late[p] = sqrt(xx * xx + xz * xz);
				}
				if (i > 1500 && i + 1 <= last_play) {
					late_n++;
					if (sqrt(xx * xx + xz * xz) >= 3) {
						late_off++;
					}
				}
				if (q->clip[p] != e->clip[p] && qs->clip[p] != e->clip[p]) {
					cl = true;   /* the frame's first record can be mid-update */
				}
				/* the level follows the gauge at the next game frame's update, which the engine runs a tick on: read on the
				 * even ticks; the stream's end drops the combos on its own tick, the original a game frame later */
				if (i + 1 > last_play) {
					continue;
				}
				if (qs->last[p] != e->last[p] || qs->combo[p] != e->combo[p] || ((i & 1) && qs->level[p] != e->level[p]) || qs->energy[p] != e->energy[p]) {
					if (verbose && !st && sd < 4) {
						printf("  tick %5d P%d state: last %u / %u combo %d / %d level %d / %d energy %d / %d gauge %d / %d\n", i + 1, p + 1,
							qs->last[p], e->last[p], qs->combo[p], e->combo[p], qs->level[p], e->level[p], qs->energy[p], e->energy[p], (int)qs->gauge[p], (int)e->gauge[p]);
					}
					st = true;
				}
				if (qs->score[p] != e->score[p] && first_score < 0) {
					first_score = i + 1;
				}
				if ((verbose && (i == 0 || eng[i - 1].clip[p] != e->clip[p] || e->frame[p] < eng[i - 1].frame[p]
					|| (ri > 0 && (real[ri - 1].clip[p] != q->clip[p] || q->frame[p] < real[ri - 1].frame[p])))) || (i + 1 >= trace0 && i + 1 <= trace1)) {
					printf("  tick %5d P%d: clip %3d / %3d frame %3d / %3d  A_POS %5d %5d / %5d %5d  XFORM_T %5d %5d / %5d %5d  flags %04x / %04x "
						"last %3u / %3u combo %d / %d score %d / %d gauge %d / %d level %d / %d\n", i + 1, p + 1, (int)q->clip[p], (int)e->clip[p], (int)q->frame[p], (int)e->frame[p],
						(int)q->pos[p][0], (int)q->pos[p][2], (int)e->pos[p][0], (int)e->pos[p][2], (int)q->xf[p][0], (int)q->xf[p][2], (int)e->xf[p][0],
						(int)e->xf[p][2], qs->flags[p], e->flags[p], qs->last[p], e->last[p], qs->combo[p], e->combo[p], (int)qs->score[p], (int)e->score[p], (int)qs->gauge[p], (int)e->gauge[p], qs->level[p], e->level[p]);
				}
			}
			if (cl) {
				cd++;
				if (first_clip < 0) {
					first_clip = i + 1;
				}
			}
			if (st) {
				sd++;
				if (first_state < 0) {
					first_state = i + 1;
				}
			}
		}
		clip_diff += cd; state_diff += sd;
		printf("  ticks %5d..%5d: A_POS P1 %6.1f  P2 %6.1f  (clips differ on %d, states on %d)\n", w + 1, w + 200, we[0], we[1], cd, sd);
	}
	printf("  %d ticks compared; first differing state at tick %d, score at %d, clip at %d\n", total, first_state, first_score, first_clip);
	printf("  worst A_POS: P1 %.1f (tick %d), P2 %.1f (tick %d); worst XFORM_T: P1 %.1f, P2 %.1f, past tick 1500 P1 %.1f, P2 %.1f\n", worst[0],
		worst_at[0], worst[1], worst_at[1], worst_xf[0], worst_xf[1], late[0], late[1]);
	CHECK(total > 5000, "the round was compared (%d ticks)", total);
	CHECK(unmatched == 0, "every confirm pulse's CPU outcome is the real one's (%d of %d are not)", unmatched, pulses);
	CHECK(state_diff == 0, "the players' states agree on every tick (%d differ)", state_diff);
	CHECK(first_score < 0, "both scores agree on every tick (the first differs at tick %d)", first_score);
	CHECK(clip_diff == 0, "both dancers' clips agree on every tick (%d of %d differ)", clip_diff, total);
	/* the start differs by a few units (the original's idle begins before its clock, by its load's timing); from the
	 * first moves on the placement is the real one's */
	/* a steering step taken a game frame apart at the radius is 15 units (the start's few units put one dancer on the other
	 * side of the test); it eases out over the next steered frames */
	CHECK(worst[0] < stray && worst[1] < stray && worst_xf[0] < stray && worst_xf[1] < stray, "the placements stay within %.0f units of the real game's", stray);
	printf("  past tick 1500: A_XFORM_T 3 units or more off on %d of %d dancer ticks\n", late_off, late_n);
	CHECK(late_off * 20 < late_n, "past the first moves A_XFORM_T is the real one's (%d of %d dancer ticks are 3 units or more off; worst P1 %.1f, P2 %.1f)",
		late_off, late_n, late[0], late[1]);
	if (real[n / 2].cam) {
		/* The camera, when the capture has it: the director's eye and target on every tick against the record of that
		 * clock. A turn's cut and the solos' sections are drawn at random (a section of another draw is another shot);
		 * the duel camera, the intro and the blends are not. */
		{   /* the dancers' aim heights (CharStruct + 0x43dc), where the capture has them */
			u8 const *const m = buf + (size_t)(n / 2) * rec_len, *const a1 = reg(m, "p1", 0x43d8), *const a2 = reg(m, "p2", 0x43d8);
			if (a1 && a2) {
				printf("  aim heights: P1 %d / %d, P2 %d / %d\n", (int)(s32)rd32(a1 + 4), (int)s.cenv.dancer[0].aim_y, (int)(s32)rd32(a2 + 4), (int)s.cenv.dancer[1].aim_y);
				CHECK((s32)rd32(a1 + 4) == s.cenv.dancer[0].aim_y && (s32)rd32(a2 + 4) == s.cenv.dancer[1].aim_y, "the dancers' aim heights are the real ones");
			}
		}
		int cmp = 0, near = 0, first_far = -1, late_cmp = 0, late_far = 0;
		f64 worst_duel = 0;
		bool const cam_verbose = getenv("BUST_PLAY_CAMERA") != NULL;
		for (int w = 0; w < en; w += 200) {
			f64 we = 0, wt = 0;
			int far = 0, cnt = 0;
			for (int i = w; i < w + 200 && i < en; i++) {
				int const ri = state_of[i];
				if (ri < 0 || i + 1 > last_play) {
					continue;
				}
				snap const *const e = &eng[i], *const q = &real[ri];
				f64 de = 0, dt = 0;
				for (int k = 0; k < 3; k++) {
					de += (f64)(q->eye[k] - e->eye[k]) * (q->eye[k] - e->eye[k]); dt += (f64)(q->tgt[k] - e->tgt[k]) * (q->tgt[k] - e->tgt[k]);
				}
				de = sqrt(de); dt = sqrt(dt);
				cmp++; cnt++;
				if (de < 24 && dt < 24) {
					near++;
				} else {
					far++;
					if (first_far < 0) {
						first_far = i + 1;
					}
				}
				if (i + 1 > 500) {
					late_cmp++;
					if (!(de < 24 && dt < 24)) {
						late_far++;
					}
				}
				if (de > we) {
					we = de;
				}
				if (dt > wt) {
					wt = dt;
				}
				if (!(q->gate & 0xc) && !(e->gate & 0xc) && de > worst_duel && i > 600) {
					worst_duel = de;
				}
				if (cam_verbose && i + 1 >= trace0 && i + 1 <= trace1 && (de >= 1 || dt >= 1)) {
					printf("    tick %5d gate %03x / %03x eye %6d %6d %6d / %6d %6d %6d  target %6d %6d %6d / %6d %6d %6d\n", i + 1, q->gate & 0xfff, e->gate & 0xfff,
						(int)q->eye[0], (int)q->eye[1], (int)q->eye[2], (int)e->eye[0], (int)e->eye[1], (int)e->eye[2],
						(int)q->tgt[0], (int)q->tgt[1], (int)q->tgt[2], (int)e->tgt[0], (int)e->tgt[1], (int)e->tgt[2]);
				}
			}
			if (cnt) {
				printf("  camera, ticks %5d..%5d: eye within %7.1f, target within %7.1f (%d of %d ticks apart)\n", w + 1, w + 200, we, wt, far, cnt);
			}
		}
		printf("  camera: %d steps, %d cuts found at another draw\n", cam_steps, cam_redrawn);
		printf("  camera: %d of %d ticks within 24 units of the real eye and target (the first apart at tick %d); in the free sections past tick 600 the eye is within %.1f\n",
			near, cmp, first_far, worst_duel);
		/* the intro path starts with the load (the camera's lead on the music clock is the CD's seek, 8 to 12 ticks) */
		CHECK(late_cmp > 4000 && late_far == 0, "past the intro the camera is the real one's (%d of %d ticks apart)", late_far, late_cmp);
		CHECK(worst_duel < 8, "the duel camera follows the scores on the real game's frame (within %.1f)", worst_duel);
	}
	bust_setup_free(&s);
	bust_gfx_destroy(r);
	free(buf);
	return true;
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	char root[1024], dir[1200];
	char const *const dp = getenv("BUST_PLAY_DUMP");
	int ran = 0;
	if (dp && *dp) {
		ran += run(argv[1], dp, "HIRO", "FRIE", 16);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		ra_set_read(root);
		/* against HIRO and against KAPO (a couple, the home nearer the middle): the free sections' moves and the solos; the
		 * same with player 1's attacks; against KAPO also with every third move missed, and with nothing pressed at all */
		/* and HEAT against STRI's CPU (BD_SLOT 0): the other player-1 rounds (.claude/docs/mechanics/Placement.md "Other dancers")
		 * hold every state but stray a little more than these checks allow, run them one at a time with BUST_PLAY_DUMP */
		static char const *const caps[][3] = { { "play_hiro", "HIRO", "FRIE" }, { "play_hiro_attack", "HIRO", "FRIE" },
			{ "play_kapo", "KAPO", "FRIE" }, { "play_kapo_attack", "KAPO", "FRIE" }, { "play_kapo_miss", "KAPO", "FRIE" },
			{ "play_kapo_idle", "KAPO", "FRIE" }, { "play_p1heat_stri", "STRI", "HEAT" },
			{ "play_messy_stri", "STRI", "HEAT" },   /* a careless player (BD_PLAY_MESSY) */
			/* HIRO on FRIE's stage with the camera's eye and target (0x80061470, 0x800613f0) and the aim heights (+0x43d8)
			 * among the regions: the camera on every tick; the CPU's placement strays as the other player-1 rounds' does */
			{ "play_p1hiro_frie_cam", "FRIE", "HIRO" } };
		for (size_t i = 0; i < sizeof caps / sizeof caps[0]; i++) {
			snprintf(dir, sizeof dir, "%s/proprietary/re/%s", root, caps[i][0]);
			ran += run(argv[1], dir, caps[i][1], caps[i][2], i + 1 == sizeof caps / sizeof caps[0] ? 80 : 16);
		}
	}
	if (!ran) {
		printf("no dump; skipped\nOK\n"); return 0;
	}
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
