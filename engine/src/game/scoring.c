/* scoring.c — the per-player battle state and the two scoring handlers. */
#include "scoring.h"

#include <string.h>

#include "../script/content.h"
#include "region.h"

/* A move rejected as too late in the beat (an attack or a special at beat_countdown + 3 < 8). PAL and NTSC-U arm it too,
 * so its miss costs a fifth of the gauge and plays clip 0x7c; the Japanese edition only marks it rejected (score_move_result
 * 0x8001fd44 / 0x8001ff18: ori 0x100, no 0x7c branch in its miss handling), so the miss is an unarmed one: 0x300 and the
 * idle command (.claude/docs/decomp/japan.md "The rules"). */
static u16 rejected_flags(void)
{
	return bust_edition_get()->late_move_armed ? (u16)(BUST_PF_REJECTED | BUST_PF_MOVE_ARMED) : BUST_PF_REJECTED;
}

#define PS(c, p) (&(c)->ps[(p)])

void bust_rng_seed(bust_rng *const r, u32 const seed) { r->state = seed; }

s32 bust_rand(bust_rng *const r)
{
	r->state = r->state * 1103515245u + 12345u;
	return (s32)((r->state >> 16) & 0x7fff);
}

void bust_ctx_init(bust_battle_ctx *const c, bust_data const *const data, bust_beat_clock *const clock)
{
	memset(c, 0, sizeof(*c));
	c->data = data;
	c->clock = clock;
	c->pad_scan_frames = 10;     /* battle_prep: 0x800687a1 = 10 */
	if (clock) {
		c->pad_match_param = bust_ctx_match_param(clock);
	}
	bust_rng_seed(&c->rng, 1);
	bust_pad_history_init(&c->pad[0]);
	bust_pad_history_init(&c->pad[1]);
	for (int p = 0; p < 2; p++) {
		c->ps[p].level = 0; c->ps[p].energy = 2;
	}   /* beat_table_build 0x800253d0 */
}

void bust_ctx_event(bust_battle_ctx *const c, int const type, int const player, int const arg)
{
	if (c->ev_count >= BUST_EVENTS_MAX) {
		return;
	}
	c->ev[c->ev_count].type = type;
	c->ev[c->ev_count].player = player;
	c->ev[c->ev_count].arg = arg;
	c->ev_count++;
}

s32 bust_ctx_ticks_to_beat(bust_battle_ctx const *const c, int const k)
{
	return (s32)bust_beat_time(c->clock, (u32)(c->beat_counter + k)) - c->snapshot + 5;
}

static void dancer_cmd(bust_battle_ctx *const c, int const p, int const start, int const anim, u32 const mask, s32 const tick_off)
{
	bust_dancer_cmd *const d = &c->cmd[p];
	/* the engine runs the handlers every tick and applies the commands on a game frame (battle.c apply_commands): a start not
	 * yet applied is not replaced by a later command that starts nothing (it keeps the later cap), as the original's one
	 * call a game frame never loses it */
	if (d->valid && d->start && !start) {
		d->mask = mask; return;
	}
	d->valid = true;
	d->start = start;
	d->anim = anim;
	d->mask = mask;
	d->tick_off = tick_off;
}

s32 bust_ctx_match_param(bust_beat_clock const *const k)
{
	s32 const t0 = (s32)bust_beat_time(k, 0), t3 = (s32)bust_beat_time(k, 3), t4 = (s32)bust_beat_time(k, 4);
	return (t4 - t3) / 2 + (t3 - t0);
}

void bust_player_reset(bust_battle_ctx *const c, int const p)
{
	bust_player_state *const ps = PS(c, p);
	ps->combo = 0;
	ps->last_move = 0;
	ps->chain_state = 0;
	ps->flags = (u16)((ps->flags & ~BUST_PF_CHAIN_ACTIVE) | BUST_PF_RESET);
}

void bust_beat_housekeeping(bust_battle_ctx *const c, int const p)
{
	bust_player_state *const ps = PS(c, p);
	ps->flags &= (u16)~(BUST_PF_RESET | BUST_PF_SCORED | BUST_PF_REJECTED);
	if (c->gate & BUST_BG_CODE_EDGE) {
		ps->combo = 0;
		ps->chain_state = 0;
		ps->flags &= (u16)~BUST_PF_CHAIN_ACTIVE;
	}
}

void bust_refresh_level(bust_battle_ctx *const c, int const p)
{
	for (int i = 6; i >= 0; i--) {
		if (c->gauge[p] >= c->data->level_thresh[i]) {
			PS(c, p)->level = (s16)i;
			return;
		}
	}
}

s32 bust_move_row_index(s32 move)
{
	if ((u32)(move - 1) < 0x1c) {
		if (move < 0x16) {
			s32 row = 1, tri = 1;
			do {
				if (move <= tri) {
					return row + move;
				}
				row++;
				tri += row;
			} while (row < 0x16);
			move = row + move;
		} else {
			move += 7;
		}
	} else {
		move = -10;
	}
	return move;
}

s32 bust_move_level_info(s32 const move)
{
	s32 row, tri;
	if ((u32)(move - 1) > 0x23) {
		return -1;
	}
	if (move > 0x1c) {
		return 0x723 - move;
	}
	row = 1;
	tri = 1;
	do {
		if (move <= tri) {
			return (row - 1) * 0x100 + (tri - move);
		}
		row++;
		tri += row;
	} while (row < 0x1d);
	tri -= row;
	return (row - 1) * 0x100 + (tri - move);
}

static bust_move_entry const *set_entry(bust_battle_ctx const *const c, int const p, int i)
{
	int m = c->moveset[p];
	if (m < 0 || m >= BUST_ROSTER_MAX) {
		m = 0;
	}
	if (i < 0 || i >= BUST_SET_ENTRIES) {
		i = 0;
	}
	return &c->data->set[m][i];
}

/* Scores a move code of the active role against its chain state. False when the code does not continue or start a chain. */
static bool score_chain_move(bust_battle_ctx *const c, int const p, s32 const code)
{
	bust_player_state *const ps = PS(c, p);
	s32 combo, own, opp;
	bust_move_entry const *rec;
	int const tier = code / 10 - 5;

	if (!(ps->flags & BUST_PF_CHAIN_ACTIVE)) {
		if (code % 10 != 0 || tier < 0 || tier > 2) {
			return false;
		}
		combo = ps->combo;
		ps->flags |= BUST_PF_CHAIN_ACTIVE | BUST_PF_SCORED;
		ps->chain_state = (u16)code;
		if (combo < 1) {
			combo = 1;
		}
		rec = set_entry(c, p, tier * 4);
	} else {
		s16 old;
		if (code != (s16)ps->chain_state + 1 || tier < 0 || tier > 2 || code % 10 > 3) {
			return false;
		}
		old = ps->combo;
		ps->flags |= BUST_PF_SCORED;
		ps->chain_state = (u16)code;
		ps->combo = (s16)(old + 1);
		if ((s16)(old + 1) > 2) {
			bust_ctx_event(c, BUST_EV_REACTION, p, c->data->combo_effect[tier * -2 + 8]);
		}
		if (ps->combo > 1) {
			bust_ctx_event(c, BUST_EV_COMBO_EXPR, p, ps->combo + 5);
			if (ps->combo > 2) {
				bust_ctx_event(c, BUST_EV_HEAT, p, 0);
			}
		}
		combo = ps->combo;
		if (combo < 1) {
			combo = 1;
		}
		rec = set_entry(c, p, tier * 4 + code % 10);
	}
	own = c->score[p];
	opp = c->score[(p + 1) % 2];
	if (own < opp && opp < own + rec->score * combo) {
		bust_ctx_event(c, BUST_EV_OVERTAKE, p, 0);
	}
	c->score[p] += rec->score * combo;
	c->gauge[p] += rec->enth * 0x100;
	c->gauge[p] += rec->enth * 0x100 * (combo / 2);
	return true;
}

void bust_score_active_turn(bust_battle_ctx *const c, int const p, s32 code)
{
	bust_player_state *const ps = PS(c, p);
	s32 tick;

	if (code != -1) {
		if (!score_chain_move(c, p, code)) {
			code = -1;
		}
	}

	if (!(c->gate & BUST_BG_CONFIRM)) {
		if (ps->flags & BUST_PF_HOLD_CLIP) {
			dancer_cmd(c, p, 0, 0, 0x100, 0);
		} else {
			dancer_cmd(c, p, 0, 0, 0x1000, 0);
		}
		return;
	}
	if (ps->flags & BUST_PF_WINDUP) {
		dancer_cmd(c, p, 0, 0, 0x1000, 0);
		return;
	}
	if (code != -1) {
		u16 armed = (u16)code;
		if (code % 10 == 0) {
			s32 const room = c->beat_countdown + 3;
			if (room < 0x10) {
				if (room < 0xc) {
					if (room < 8) {
						tick = bust_ctx_ticks_to_beat(c, 3);
					} else {
						code += 1;
						armed = (u16)code;
						tick = bust_ctx_ticks_to_beat(c, 7);
					}
				} else {
					tick = bust_ctx_ticks_to_beat(c, 3);
				}
			} else {
				code += 2;
				armed = (u16)code;
				tick = bust_ctx_ticks_to_beat(c, 0xf);
			}
			ps->last_move = armed;
			dancer_cmd(c, p, 1, code, 0x1000, tick);
		} else if (code % 10 == 1 && ps->last_move % 10 == 0) {
			ps->last_move = armed;
			tick = bust_ctx_ticks_to_beat(c, 7);
			dancer_cmd(c, p, 1, code, 0x1000, tick);
		} else {
			dancer_cmd(c, p, 0, 0, 0x1000, 0);
		}
		return;
	}
	bust_player_reset(c, p);
	tick = bust_ctx_ticks_to_beat(c, 3);
	if (ps->flags & BUST_PF_MOVE_ARMED) {
		int m = c->moveset[p];
		if (m < 0 || m >= BUST_ROSTER_MAX) {
			m = 0;
		}
		ps->flags |= BUST_PF_HOLD_CLIP;
		dancer_cmd(c, p, 1, c->data->idle_anim[m][bust_rand(&c->rng) % 8], 0x200, tick);
	} else {
		dancer_cmd(c, p, 1, 0, 0x1000, tick);
	}
}

/* Validates and applies one move code for the non-active role (the part of
 * 0x80022204 before the confirm-pulse dancer command). Returns the code, or
 * -1 when it was rejected. */
static s32 apply_move_code(bust_battle_ctx *const c, int const p, s32 code)
{
	bust_player_state *const ps = PS(c, p);
	s32 combo, mult, level_req;

	if ((code / 10) * 10 == BUST_CODE_ATTACK) {
		s32 const need = code % 10 + 1;
		if (ps->energy < need) {
			bust_player_reset(c, p); return -1;
		}
		if (c->beat_countdown + 3 < 8) {
			bust_player_reset(c, p);
			ps->flags |= rejected_flags();
			return -1;
		}
		ps->energy = (s16)(ps->energy - need);
		ps->countdown = 3;
		ps->flags |= BUST_PF_ATTACK_QUEUED | BUST_PF_SCORED;
		ps->attack_param = (s16)c->moveset[p];
		return code;
	}
	if (code == BUST_CODE_STEAL) {
		ps->flags |= BUST_PF_SCORED;
		return code;
	}
	/* Only the plain codes 1..35 have a move record; anything else is not
	 * a code the lists can produce (guard, not in the original). */
	if (code < 1 || code >= BUST_MOVE_CODES) {
		bust_player_reset(c, p); return -1;
	}

	level_req = bust_move_level_info(code) % 256;
	if (ps->level < level_req) {
		bust_player_reset(c, p); return -1;
	}
	{
		s32 const prev = bust_move_row_index(ps->last_move);
		s32 const next = (code < BUST_CODE_SPECIAL_FIRST) ? prev + 1 : prev;
		if (prev == code || next == code) {
			ps->combo = (s16)(ps->combo + 1);
		} else {
			ps->combo = 0;
			if (code >= BUST_CODE_SPECIAL_FIRST) {
				bust_player_reset(c, p); return -1;
			}
		}
	}
	if ((u32)(code - BUST_CODE_SPECIAL_FIRST) < BUST_CODE_SPECIAL_COUNT) {
		if (c->beat_countdown + 3 < 8) {
			bust_player_reset(c, p);
			ps->flags |= rejected_flags();
			return -1;
		}
		bust_ctx_event(c, BUST_EV_SPECIAL_VOICE, p, 0);
		ps->flags |= BUST_PF_SPECIAL_DONE;
	}
	combo = ps->combo;
	if (combo >= 3) {
		bust_ctx_event(c, BUST_EV_COMBO_EXPR, p, combo + 1);
		if (ps->combo >= 7) {
			bust_ctx_event(c, BUST_EV_HEAT, p, 0);
		}
	}
	if (ps->combo >= 7 && code != BUST_CODE_STEAL) {
		s32 const lv = bust_move_level_info(code) % 256;
		if (lv >= 0 && lv < 10) {
			bust_ctx_event(c, BUST_EV_REACTION, p, c->data->combo_effect[lv]);
		}
	}
	/* fn_80026ae4: one time in ten, a move of the dancer's signature row (its [dancer] signature_row) queues
	 * reaction 0x19. */
	{
		s32 const r = bust_rand(&c->rng);
		bust_char_def const *const cd = bust_content_character_id(c->moveset[p]);
		int const row = cd ? cd->signature_row : -1;
		if (r == (r / 10) * 10 && row >= 0 && row < 5) {
			for (int i = 0; i < 3; i++) {
				if (code == c->data->signature[row][i]) {
					bust_ctx_event(c, BUST_EV_REACTION, p, 0x19);
					break;
				}
			}
		}
	}
	ps->flags |= BUST_PF_SCORED;
	mult = ps->combo;
	if (mult <= 0) {
		mult = 1;
	}
	c->score[p] += c->data->move[code].score * mult;
	{
		s32 const gain = (s32)c->data->move[code].enth << 8;
		c->gauge[p] += gain + gain * (mult / 2);
	}
	return code;
}

void bust_score_move_result(bust_battle_ctx *const c, int const p, s32 code)
{
	bust_player_state *const ps = PS(c, p);
	u16 flags;
	s32 tick_off;

	if (ps->flags & (BUST_PF_SPECIAL_DONE | BUST_PF_WINDUP)) {
		code = -1;
	} else if (code != -1) {
		code = apply_move_code(c, p, code);
	}

	if (c->gate & BUST_BG_CONFIRM) {
		flags = ps->flags;
		if (flags & BUST_PF_STEAL_PENDING) {
			int ap = ps->attack_param;
			int anim;
			if (ap < 0 || ap >= BUST_ROSTER_MAX) {
				ap = 0;
			}
			tick_off = bust_ctx_ticks_to_beat(c, 7);
			bust_char_def const *const acd = bust_content_character_id(ap);
			if (acd && acd->steal_clip >= 0) {
				anim = acd->steal_clip;   /* the dancer's [dancer] steal_clip */
			} else {
				anim = c->data->attack_anim[ap][0];
				if (c->data->attack_anim[ap][1] != 0xff) {
					bust_ctx_event(c, BUST_EV_COMBO_EXPR, p, c->data->attack_anim[ap][1]);
				}
			}
			dancer_cmd(c, p, 1, anim, 0x1000, tick_off);
			ps->last_move = (u16)anim;
			return;
		}
		if (code != -1) {
			tick_off = bust_ctx_ticks_to_beat(c, (flags & BUST_PF_SPECIAL_DONE) ? 7 : 3);
			dancer_cmd(c, p, 1, code, 0x1000, tick_off);
			if (code == BUST_CODE_STEAL || code == BUST_CODE_ATTACK) {
				return;
			}
			ps->last_move = (u16)code;
			return;
		}
		if (flags & BUST_PF_SPECIAL_DONE) {
			ps->flags = (u16)(flags & ~BUST_PF_SPECIAL_DONE);
		} else if (!(flags & BUST_PF_WINDUP)) {
			tick_off = bust_ctx_ticks_to_beat(c, 3);
			if (!(flags & BUST_PF_MOVE_ARMED)) {
				dancer_cmd(c, p, 1, 0, 0x1000, tick_off);
			} else if (flags & BUST_PF_REJECTED) {
				dancer_cmd(c, p, 1, 0x7c, 0x1000, tick_off);
			} else {
				int m = c->moveset[p];
				if (m < 0 || m >= BUST_ROSTER_MAX) {
					m = 0;
				}
				ps->flags = (u16)(flags | BUST_PF_HOLD_CLIP);
				dancer_cmd(c, p, 1, c->data->idle_anim[m][bust_rand(&c->rng) % 8], 0x200, tick_off);
			}
			return;
		}
	}
	if (ps->flags & BUST_PF_HOLD_CLIP) {
		dancer_cmd(c, p, 0, 0, 0x100, 0);
	} else {
		dancer_cmd(c, p, 0, 0, 0x1000, 0);
	}
}

void bust_attack_promote(bust_battle_ctx *const c)
{
	if (c->gate & BUST_BG_CONFIRM) {
		bust_player_state *const p0 = PS(c, 0), *const p1 = PS(c, 1);
		s16 const cd0 = p0->countdown, cd1 = p1->countdown;
		s16 const ap0 = p0->attack_param, ap1 = p1->attack_param;
		/* the target: the other dancer (SELF ATTACK, the port's goof: the attacker itself) */
		bust_player_state *const t0 = c->self_attack ? p0 : p1, *const t1 = c->self_attack ? p1 : p0;
		if (p0->flags & BUST_PF_ATTACK_QUEUED) {
			p0->flags &= (u16)~BUST_PF_ATTACK_QUEUED;
			t0->flags |= BUST_PF_STEAL_PENDING;
			t0->countdown = cd0;
			t0->attack_param = ap0;
		}
		if (p1->flags & BUST_PF_ATTACK_QUEUED) {
			p1->flags &= (u16)~BUST_PF_ATTACK_QUEUED;
			t1->flags |= BUST_PF_STEAL_PENDING;
			t1->countdown = cd1;
			t1->attack_param = ap1;
		}
	}
	if (c->gate & BUST_BG_CODE_EDGE) {
		u32 const turn = BUST_BG_TURN(c->gate);
		bool const leads = turn != 0 && c->score[turn % 2] < c->score[turn - 1];
		bust_ctx_event(c, BUST_EV_LEAD_CUE, (int)turn, leads ? 1 : 0);
	}
}

static s32 steal_take(bust_battle_ctx *const c, int const p)
{
	bust_player_state *const ps = PS(c, p);
	if (!(ps->flags & BUST_PF_STEAL_PENDING)) {
		return 0;
	}
	ps->flags &= (u16)~BUST_PF_STEAL_PENDING;
	return (s32)(((s64)c->gauge[p] * 4) / 5);
}

void bust_steal_transfer(bust_battle_ctx *const c)
{
	s32 const t0 = steal_take(c, 0);
	s32 const t1 = steal_take(c, 1);
	if (t0 > 0) {
		c->gauge[1] += t0; c->gauge[0] -= t0;
	}
	if (t1 > 0) {
		c->gauge[0] += t1; c->gauge[1] -= t1;
	}
}
