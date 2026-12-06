/* ai.c — the computer opponent. */
#include "ai.h"

#define PS(c, p) (&(c)->ps[(p)])

/* (score << 12) / ((counter + 1) * 1000) in the original's 32-bit arithmetic. */
static s32 ratio_of(bust_battle_ctx const *const c, int const p, u32 const counter)
{
	s32 const num = (s32)((u32)c->score[p] << 12);
	s32 const den = (s32)(counter + 1) * 1000;
	return num / den;
}

int bust_ai_segment(u32 const cnt)
{
	int seg = 0;
	if (cnt >= 0x1e) {
		seg = 1;
	}
	if (cnt >= 0x32) {
		seg = 2;
	}
	if (cnt >= 0x50) {
		seg = 3;
	}
	return seg;
}

s32 bust_ai_continue_move(bust_battle_ctx *const c, int const p)
{
	bust_player_state const *const ps = PS(c, p);
	s32 code = (ratio_of(c, p, c->ai_counter) < 0x800) ? 0x3c : 0x46;
	if (bust_rand(&c->rng) % 20 == 0) {
		code = 0x32;
	}
	if (ps->flags & BUST_PF_CHAIN_ACTIVE) {
		code = (s16)ps->chain_state + 1;
	}
	if (c->ai_counter < 0x33 && bust_rand(&c->rng) % 20 == 0) {
		code = -1;
	}
	return code;
}

s32 bust_ai_pick_chain_move(bust_battle_ctx const *const c, int const p, int const hard)
{
	bust_player_state const *const ps = PS(c, p);
	s32 const prev = bust_move_row_index(ps->last_move);
	if (prev < 0) {
		return 1;
	}
	if (hard == 1) {
		s32 const need = bust_move_level_info(prev) % 256;
		if (!(ps->level < need)) {
			return prev;
		}
	}
	return prev + 1;
}

s32 bust_ai_try_attack_easy(bust_battle_ctx *const c, int const p)
{
	s32 ret = -1;
	/* the stock test is the port's: the original's easy branch attacks once a round from a stock of 2, so it never lacks
	 * one; a CPU held at 0 (game/mods.h) would otherwise have the attack rejected and lose its combo */
	if (!(c->ai_used[p] & 1) && PS(c, p)->energy > 0) {
		bust_player_state const *const act = PS(c, c->active_player & 1);
		s32 const lvl = bust_move_level_info(act->last_move) % 256;
		u32 const r = (u32)bust_rand(&c->rng);
		if (!(r & 1) && act->combo >= 4 && lvl >= 2) {
			ret = BUST_CODE_ATTACK;
			c->ai_used[p] |= 1;
		}
	}
	return ret;
}

s32 bust_ai_try_attack_hard(bust_battle_ctx *const c, int const p)
{
	bust_player_state const *const ps = PS(c, p);
	if (ps->energy > 0) {
		int const a = c->active_player & 1;
		bust_player_state const *const act = PS(c, a);
		s32 const lvl = bust_move_level_info(act->last_move) % 256;
		u32 const r = (u32)bust_rand(&c->rng);
		if (r & 1) {
			return -1;
		}
		if (!(lvl < 3) && c->score[p] < c->score[a]) {
			return BUST_CODE_ATTACK;
		}
	}
	return -1;
}

s32 bust_ai_decide_move(bust_battle_ctx *const c, int const p)
{
	bust_player_state *const ps = PS(c, p);
	u32 const cnt = c->ai_counter;
	s32 const ratio = ratio_of(c, p, cnt);
	s32 const combo_cap = (s32)(cnt / 10) + 1;
	int const seg = bust_ai_segment(cnt);
	s32 const thr = seg == 0 ? 10 : seg == 1 ? 0x19 : seg == 2 ? 0x23 : 0;
	s32 code;

	if (ps->flags & BUST_PF_STEAL_PENDING) {
		if (ps->combo < 5 && bust_rand(&c->rng) % 100 < thr) {
			return BUST_CODE_STEAL;
		}
		c->ai_counter = (u8)(c->ai_counter + 1);
	}
	code = (seg <= 1) ? bust_ai_try_attack_easy(c, p) : bust_ai_try_attack_hard(c, p);
	if (code != -1) {
		return code;
	}

	if (ps->combo < combo_cap) {
		s32 const tier = (ratio < 0xc00) ? 0 : (ratio < 0x1000) ? 1 : 2;
		if (tier == 1) {
			return bust_ai_pick_chain_move(c, p, bust_rand(&c->rng) % 2);
		}
		if (tier == 0) {
			bust_ai_pick_chain_move(c, p, bust_rand(&c->rng) % 5 != 0);   /* discarded (preserved) */
			return bust_ai_pick_chain_move(c, p, 1);
		}
		if (bust_rand(&c->rng) % 10 == 0) {
			return -1;
		}
		return bust_ai_pick_chain_move(c, p, 0);
	}
	if (bust_rand(&c->rng) % 3 == 0) {
		return bust_rand(&c->rng) % 3 + 1;
	}
	ps->flags |= BUST_PF_MOVE_ARMED;
	return -1;
}
