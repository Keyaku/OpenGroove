#include "cheevos_map.h"

#include "../game/region.h"

/* PAL's addresses (decomp/symbols). */
#define A_BIOS_WORD0 0x80000000u
#define A_SCENE_KIND 0x800615b8u
#define A_BEAT_COUNTER 0x80068498u
#define A_STAGE_ID 0x80068752u
#define A_ALT_COSTUME 0x80068754u
#define A_GATE 0x8006875cu
#define A_DIFFICULTY 0x80068762u
#define A_CURSOR 0x80068763u
#define A_PROMPTS 0x80068768u
#define A_MOVESET 0x80068770u
#define A_LOADER_STAGE_ID 0x80097a78u
/* the PlayerState's served fields */
enum { PS_LAST_MOVE = 0x00, PS_FLAGS = 0x06, PS_ENERGY = 0x0e };
/* the gate's bits the engine's word does not carry (decomp/types.h BG_BAR, BG_LATE_WINDOW) */
enum { BG_BAR = 0x10, BG_LATE_WINDOW = 0x80 };
/* the confirm arms this many ticks past its beat's onset (beat_handler 0x80021a28) */
enum { CONFIRM_DELAY = 5 };

static u32 ps_addr(int const side, u32 const field)
{
	return bust_ra(BUST_PLAYER_STATE_BASE + BUST_PLAYER_STATE_STRIDE * (u32)side) + field;
}

void bust_cheevos_round_begin(bust_cheevos_round *const r)
{
	r->gate = 0;
	r->beat_counter = 0;
	r->end_frames = 0;
	r->cpu_late[0] = r->cpu_late[1] = false;
}

/* The late window (beat_handler 0x80021a28): the clock within pad_scan_frames ticks before the instant the confirm of
 * `threshold` arms, that instant included. */
static bool late_window(bust_battle_state const *const b, u32 const threshold)
{
	if (threshold < 1) {
		return false;
	}
	s32 const arm = (s32)bust_beat_time(&b->clock, threshold - 1) + CONFIRM_DELAY, now = (s32)b->clock.tick;
	return now <= arm && now >= arm - b->ctx.pad_scan_frames;
}

/* beat_handler's gate for the game frame the engine's tick stood for: the engine's bits, the bar's and the late window's. */
static u8 gate_of(bust_battle_state const *const b)
{
	bust_beat_clock const *const c = &b->clock;
	u32 const eng = b->ctx.gate;
	u8 g = (u8)(eng & (BUST_BG_BEAT | BUST_BG_CONFIRM | BUST_BG_TURN_MASK | BUST_BG_CODE_EDGE | BUST_BG_STREAM_END));
	if ((eng & BUST_BG_BEAT) && (c->phase & 3u) == 0) {
		g |= BG_BAR;
	}
	/* the window is judged before the confirm moves the threshold on: a frame that fired has the one it fired for */
	bool const fired = (eng & BUST_BG_CONFIRM) && c->threshold >= BUST_BEATS_PER_BAR;
	if (late_window(b, fired ? c->threshold - BUST_BEATS_PER_BAR : c->threshold)) {
		g |= BG_LATE_WINDOW;
	}
	return g;
}

void bust_cheevos_round_tick(bust_cheevos_round *const r, bust_battle_state const *const b)
{
	bust_beat_clock const *const c = &b->clock;
	if (c->tick & 1u) {
		/* the second vblank of a game frame: the console's rules did not run */
		for (int p = 0; p < 2; p++) {
			if (r->cpu_late[p]) {
				r->ps[p].last_move = r->cpu_last[p];
				r->cpu_late[p] = false;
			}
		}
		return;
	}
	bool const play = b->phase == BUST_PHASE_PLAY && b->stage >= 0;
	for (int p = 0; p < 2; p++) {
		bust_player_state const *const s = &b->ctx.ps[p];
		/* The console's frame is half done at its first vblank when a confirm fired: the CPU side's move is chosen after
		 * it (a played round's captures: the CPU's last move a vblank behind its flags on every confirm). */
		bool const cpu = !b->versus && p != b->human;
		r->cpu_late[p] = play && cpu && (b->ctx.gate & BUST_BG_CONFIRM) && s->last_move != r->ps[p].last_move;
		r->cpu_last[p] = s->last_move;
		r->ps[p] = (bust_cheevos_player){ r->cpu_late[p] ? r->ps[p].last_move : s->last_move, s->flags, s->energy };
	}
	if (play) {
		r->gate = gate_of(b);
		r->beat_counter = (u16)c->phase;
		r->end_frames = 0;
		/* The console takes the first onset a game frame after the clock reaches it (a played round's captures: the
		 * counter's first step and its beat pulse two vblanks after the engine's, every later one on the engine's). */
		u32 const first = bust_beat_time(c, 0) + (bust_beat_time(c, 0) & 1u);
		if (c->phase == 1 && c->tick == first) {
			r->gate &= (u8)~BUST_BG_BEAT;
			r->beat_counter = 0;
		} else if (c->phase == 1 && c->tick == first + 2) {
			r->gate |= BUST_BG_BEAT;
		}
		return;
	}
	/* The stream's end. The console's frame of the last confirm keeps the PlayerStates the confirm left (the engine has
	 * dropped the combos by then: battle.h ps_at_end) under the confirm and the end bits; the next frame leaves the play
	 * phase with the gate as it stood (beat_handler's early return) and drops the combos; from the third on the pulses
	 * are off (battle_phase_song_end 0x80021d04). */
	if (r->end_frames == 0) {
		r->gate = (u8)((r->gate & BUST_BG_TURN_MASK) | BUST_BG_CONFIRM | BUST_BG_STREAM_END | (late_window(b, c->threshold) ? BG_LATE_WINDOW : 0));
		for (int p = 0; p < 2; p++) {
			bust_player_state const *const s = &b->ps_at_end[p];
			bool const cpu = !b->versus && p != b->human;
			r->cpu_late[p] = cpu && s->last_move != r->ps[p].last_move;
			r->cpu_last[p] = s->last_move;
			r->ps[p] = (bust_cheevos_player){ r->cpu_late[p] ? r->ps[p].last_move : s->last_move, s->flags, s->energy };
		}
	} else if (r->end_frames >= 2) {
		r->gate &= (u8)~(BUST_BG_BEAT | BUST_BG_CONFIRM);
	}
	if (r->end_frames < 2) {
		r->end_frames++;
	}
}

void bust_cheevos_map_declare(bust_cheevos *const ra)
{
	/* the BIOS's own (SCPH-7502 and the other retail ROMs: the word at 0 is 3): a set compares a byte with it */
	bust_cheevos_poke8(ra, A_BIOS_WORD0, 3);
	bust_cheevos_map(ra, bust_ra(A_SCENE_KIND), 2);
	bust_cheevos_map(ra, bust_ra(A_BEAT_COUNTER), 2);
	bust_cheevos_map(ra, bust_ra(A_STAGE_ID), 1);
	bust_cheevos_map(ra, bust_ra(A_ALT_COSTUME), 2);
	bust_cheevos_map(ra, bust_ra(A_GATE), 1);
	bust_cheevos_map(ra, bust_ra(A_DIFFICULTY), 1);
	bust_cheevos_map(ra, bust_ra(A_CURSOR), 1);
	bust_cheevos_map(ra, bust_ra(A_PROMPTS), 1);
	bust_cheevos_map(ra, bust_ra(A_MOVESET), 8);
	bust_cheevos_map(ra, bust_ra(A_LOADER_STAGE_ID), 1);
	for (int p = 0; p < 2; p++) {
		bust_cheevos_map(ra, ps_addr(p, PS_LAST_MOVE), 2);
		bust_cheevos_map(ra, ps_addr(p, PS_FLAGS), 2);
		bust_cheevos_map(ra, ps_addr(p, PS_ENERGY), 2);
	}
}

void bust_cheevos_map_serve(bust_cheevos *const ra, bust_cheevos_game const *const g, bust_cheevos_round const *const r)
{
	if (g) {
		bust_cheevos_poke16(ra, bust_ra(A_SCENE_KIND), g->scene_kind);
		bust_cheevos_poke8(ra, bust_ra(A_STAGE_ID), g->stage_id);
		bust_cheevos_poke8(ra, bust_ra(A_ALT_COSTUME), g->alt_costume[0]);
		bust_cheevos_poke8(ra, bust_ra(A_ALT_COSTUME) + 1, g->alt_costume[1]);
		bust_cheevos_poke8(ra, bust_ra(A_DIFFICULTY), g->difficulty);
		bust_cheevos_poke8(ra, bust_ra(A_CURSOR), g->cursor);
		bust_cheevos_poke8(ra, bust_ra(A_PROMPTS), g->prompts);
		bust_cheevos_poke32(ra, bust_ra(A_MOVESET), (u32)g->moveset[0]);
		bust_cheevos_poke32(ra, bust_ra(A_MOVESET) + 4, (u32)g->moveset[1]);
		bust_cheevos_poke8(ra, bust_ra(A_LOADER_STAGE_ID), g->loader_stage_id);
	}
	if (r) {
		bust_cheevos_poke8(ra, bust_ra(A_GATE), r->gate);
		bust_cheevos_poke16(ra, bust_ra(A_BEAT_COUNTER), r->beat_counter);
		for (int p = 0; p < 2; p++) {
			bust_cheevos_poke16(ra, ps_addr(p, PS_LAST_MOVE), r->ps[p].last_move);
			bust_cheevos_poke16(ra, ps_addr(p, PS_FLAGS), r->ps[p].flags);
			bust_cheevos_poke16(ra, ps_addr(p, PS_ENERGY), (u16)r->ps[p].energy);
		}
	}
}
