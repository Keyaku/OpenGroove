/* turn.c — the per-player update. */
#include "turn.h"

#include "ai.h"

#define PS(c, p) (&(c)->ps[(p)])

static void miss_penalty(bust_battle_ctx *const c, int const p)
{
	bust_player_state const *const ps = PS(c, p);
	bust_player_reset(c, p);
	if (ps->flags & BUST_PF_MOVE_ARMED) {
		c->gauge[p] -= c->gauge[p] / 5;
	} else {
		c->gauge[p] -= 0x300;
	}
}

/* The wind-up's countdown, a game frame on: the special's voice at 1 when `voice`, done at 0. */
static void windup_tick(bust_battle_ctx *const c, int const p, bool const voice)
{
	bust_player_state *const ps = PS(c, p);
	if (voice && ps->countdown == 1) {
		bust_ctx_event(c, BUST_EV_SPECIAL_VOICE, p, 0);
	}
	ps->countdown--;
	if (ps->countdown <= 0) {
		ps->countdown = 0;
		ps->flags &= (u16)~BUST_PF_WINDUP;
	}
}

/* A steal pending: answered by the steal code, else the move is lost to a wind-up with `reaction`. The code it leaves. */
static s32 steal_resolve(bust_battle_ctx *const c, int const p, s32 code, int const reaction)
{
	bust_player_state *const ps = PS(c, p);
	if (!(ps->flags & BUST_PF_STEAL_PENDING)) {
		return code;
	}
	if (code == BUST_CODE_STEAL) {
		ps->flags &= (u16)~BUST_PF_STEAL_PENDING;
		ps->countdown = 0;
		return code;
	}
	ps->flags |= BUST_PF_WINDUP;
	ps->countdown--;
	bust_ctx_event(c, BUST_EV_REACTION, p, reaction);
	return -1;
}

/* The newest fresh face press within the scan window (PRESS TIMING), matched against `set`: its code, -1 for none; a press
 * arms the move and sets its timing error. */
static s32 scan_press(bust_battle_ctx *const c, int const p, bust_match_set const *set)
{
	bust_player_state *const ps = PS(c, p);
	bust_pad_history const *const h = &c->pad[p];
	s32 head = (h->cursor - c->pad_scan_skip + BUST_PAD_RING_LEN) % BUST_PAD_RING_LEN;
	for (int i = 0; i < c->pad_scan_frames; i++) {
		bust_pad_entry const *const e = &h->ring[head];
		if (e->rise & 0xf0) {
			s32 const age = i - 5;
			ps->flags |= BUST_PF_MOVE_ARMED;
			ps->timing_err = (u16)(age >= 0 ? age : 5 - i);
			return bust_matcher_find(h, set, c->data->slot_mask, (u32)(e->held >> 4) & 0xf, c->pad_match_param + c->pad_scan_skip);
		}
		if (--head < 0) {
			head = BUST_PAD_RING_LEN - 1;
		}
	}
	return -1;
}

/* The scan the other device made of side p's pad (netplay, game/netsync.h): what scan_press returned and armed there. */
static s32 scan_given(bust_battle_ctx *const c, int const p)
{
	bust_player_state *const ps = PS(c, p);
	bust_scan const *const s = &c->scan_in[p];
	c->scan_in_on[p] = false;
	if (s->armed) {
		ps->flags |= BUST_PF_MOVE_ARMED;
		ps->timing_err = s->err;
	}
	return s->code;
}

/* The frame's result: the active turn's scoring for the dancer whose turn it is (the special's voice on the code's edge
 * when `voice`), the move's result otherwise. */
static void turn_result(bust_battle_ctx *const c, int const p, s32 code, bool const voice)
{
	if ((u32)p + 1 == BUST_BG_TURN(c->gate)) {
		bust_score_active_turn(c, p, code);
		if (voice && (c->gate & BUST_BG_CODE_EDGE)) {
			bust_ctx_event(c, BUST_EV_SPECIAL_VOICE, p, 0);
		}
	} else {
		bust_score_move_result(c, p, code);
	}
}

void bust_turn_cpu_update(bust_battle_ctx *const c, int const p)
{
	bust_player_state *const ps = PS(c, p);
	s32 code = -1;

	bust_beat_housekeeping(c, p);
	bust_refresh_level(c, p);

	if (c->gate & BUST_BG_CONFIRM) {
		ps->flags &= (u16)~(BUST_PF_MOVE_ARMED | BUST_PF_HOLD_CLIP);
		ps->timing_err = 0;
		if (ps->flags & BUST_PF_SPECIAL_DONE) {
			ps->flags &= (u16)~BUST_PF_STEAL_PENDING;
		} else if (ps->flags & BUST_PF_WINDUP) {
			windup_tick(c, p, false);
		} else {
			u32 const turn = BUST_BG_TURN(c->gate);
			if (c->script_on[p] && (turn == 0 || turn == (u32)p + 1)) {
				code = c->script_code[p];
				c->script_on[p] = false;
			} else if (turn == 0) {
				code = bust_ai_decide_move(c, p);
			} else if (turn == (u32)p + 1) {
				code = bust_ai_continue_move(c, p);
			}

			if (turn == 0 || turn == (u32)p + 1) {
				code = steal_resolve(c, p, code, 0x21);
				if (code == -1) {
					miss_penalty(c, p);
				}
			}
		}
	}
	turn_result(c, p, code, false);
}

void bust_turn_human_update(bust_battle_ctx *const c, int const p)
{
	bust_player_state *const ps = PS(c, p);
	s32 code = -1;

	bust_beat_housekeeping(c, p);
	bust_refresh_level(c, p);
	if ((u32)p + 1 == BUST_BG_TURN(c->gate)) {
		ps->flags &= (u16)~BUST_PF_STEAL_PENDING;
	}

	if (c->gate & BUST_BG_CONFIRM) {
		ps->flags &= (u16)~(BUST_PF_MOVE_ARMED | BUST_PF_HOLD_CLIP);
		ps->timing_err = 0;
		c->scan_out_on[p] = false;
		if (ps->flags & BUST_PF_SPECIAL_DONE) {
			ps->flags &= (u16)~BUST_PF_STEAL_PENDING;
		} else if (ps->flags & BUST_PF_WINDUP) {
			windup_tick(c, p, true);
		} else {
			u32 const turn = BUST_BG_TURN(c->gate);
			bust_match_set const *set = NULL;
			int m = c->moveset[p];
			if (m < 0 || m >= BUST_ROSTER_MAX) {
				m = 0;
			}
			if (turn == 0) {
				set = bust_data_free_list(c->data, m);
			} else if (turn == (u32)p + 1) {
				set = bust_data_turn_list(c->data, m);
			}

			if (set) {
				s32 found = c->scan_in_on[p] ? scan_given(c, p) : scan_press(c, p, set);
				if (c->script_on[p]) {
					found = c->script_code[p];
					c->script_on[p] = false;
					ps->flags |= BUST_PF_MOVE_ARMED;
				}
				c->scan_out_on[p] = true;
				c->scan_out[p].code = found;
				c->scan_out[p].armed = (ps->flags & BUST_PF_MOVE_ARMED) != 0;
				c->scan_out[p].err = ps->timing_err;
				code = steal_resolve(c, p, found, 0x16);
				if (code == -1) {
					bust_player_reset(c, p);
					if (ps->flags & BUST_PF_MOVE_ARMED) {
						c->gauge[p] -= c->gauge[p] / 5;
						if (!(ps->flags & BUST_PF_WINDUP) && bust_rand(&c->rng) % 3 == 0) {
							bust_ctx_event(c, BUST_EV_REACTION, p, 0x15);
						}
					} else {
						c->gauge[p] -= 0x300;
					}
				}
			}
		}
	}
	turn_result(c, p, code, true);
}

void bust_turn_practice_update(bust_battle_ctx *const c, int const p)
{
	bust_player_state *const ps = PS(c, p);
	s32 code = -1;

	ps->flags &= (u16)~(BUST_PF_RESET | BUST_PF_SCORED);
	if ((c->gate & BUST_BG_CONFIRM) && !(ps->flags & BUST_PF_SPECIAL_DONE)) {
		ps->flags &= (u16)~(BUST_PF_MOVE_ARMED | BUST_PF_HOLD_CLIP);
		ps->timing_err = 0;
		int m = c->moveset[p];
		if (m < 0 || m >= BUST_ROSTER_MAX) {
			m = 0;
		}
		code = scan_press(c, p, bust_data_free_list(c->data, m));
		if (code == -1) {
			bust_player_reset(c, p);
		}
	} else if (c->gate & BUST_BG_CONFIRM) {
		ps->flags &= (u16)~(BUST_PF_MOVE_ARMED | BUST_PF_HOLD_CLIP);
		ps->timing_err = 0;
	}
	bust_score_move_result(c, p, code);
}

void bust_turn_scripted_update(bust_battle_ctx *const c, int const p, s32 const given)
{
	bust_player_state *const ps = PS(c, p);
	s32 code = -1;

	bust_beat_housekeeping(c, p);
	bust_refresh_level(c, p);
	if ((u32)p + 1 == BUST_BG_TURN(c->gate)) {
		ps->flags &= (u16)~BUST_PF_STEAL_PENDING;
	}
	if (c->gate & BUST_BG_CONFIRM) {
		ps->flags &= (u16)~(BUST_PF_MOVE_ARMED | BUST_PF_HOLD_CLIP);
		ps->timing_err = 0;
		if (ps->flags & BUST_PF_SPECIAL_DONE) {
			ps->flags &= (u16)~BUST_PF_STEAL_PENDING;
		} else if (ps->flags & BUST_PF_WINDUP) {
			windup_tick(c, p, true);
		} else {
			u32 const turn = BUST_BG_TURN(c->gate);
			if (turn == 0 || turn == (u32)p + 1) {
				s32 move = given;
				if (c->script_on[p]) {
					move = c->script_code[p];
					c->script_on[p] = false;
				}
				if (move != -1) {
					ps->flags |= BUST_PF_MOVE_ARMED; code = move;
				}
				code = steal_resolve(c, p, code, 0x16);
				if (code == -1) {
					bust_player_reset(c, p);
				}
			}
		}
	}
	turn_result(c, p, code, true);
}
