/*
 * b_8001be08_turn.c - per-player battle update, the CPU move chooser and the
 * move-result scorer (0x80020890-0x80022204).
 *
 * Call structure (mode_substate 2, from the mode updates):
 *   mode 7 (demonstration)   : cpu_player_update(0), cpu_player_update(1)        -- both dancers CPU driven
 *   mode 13 (versus a CPU)   : human_player_update(active_player), cpu_player_update(other)
 *   mode 17 (two players)    : human_player_update(0), human_player_update(1)
 * Each update runs the score-tier/level refresh, the confirm-pulse bookkeeping, produces
 * a move `code` (-1 = nothing) and hands it to score_active_turn (0x80022958, this
 * player's turn) or score_move_result (0x80022204, otherwise).
 *
 * Move codes: -1 none; 1..0x1c plain moves; 0x1d..0x23 specials; 0x6e..0x77 attack bucket
 * (110 + k, k = attack-move index); 0xaa steal marker.
 */
#include "types.h"

/* ---- globals ---------------------------------------------------------- */
#define beat_gate           MEM32(0x8006875c)
#define beat_counter        MEMS16(0x80068498)
#define beat_countdown      MEMS16(0x80068740)
#define beat_times          ((volatile s16 *)(uintptr_t)0x800684b0)
#define clock_snapshot      MEMS32(0x8006878c)  /* music_clock sampled once per frame by the mode update */
#define score_word          ((volatile s32 *)(uintptr_t)0x80068798) /* [2] */
#define score_word2         ((volatile s32 *)(uintptr_t)0x80068790) /* [2] enthusiasm gauge */
#define moveset_index       ((volatile s32 *)(uintptr_t)0x80068770) /* [2] */
#define active_player       MEM8(0x80068782)    /* s8: used as a signed index */
#define ai_counter          MEM8(0x80068751)    /* CPU decision counter / aggression tier (AI.md) */
#define ai_used_word        ((volatile u32 *)(uintptr_t)0x80068748) /* [2] per-player CPU bit 0 = attack already used */
#define pad_scan_frames     ((volatile s8 *)(uintptr_t)0x800687a1)[0] /* frames of pad history scanned */
#define pad_match_param     MEMS32(0x800687a4)  /* third argument of pad_matcher */
#define pad_history_head    MEMS32(0x800691a0)  /* ring index of the newest history entry */
#define pad_dir_nibble    MEM16(0x800691a4)   /* buttons word of the entry that triggered the match */
#define player_side_hint         MEM16(0x80087666)   /* set to the player whose combo reached 7 */
#define move_handle         ((volatile u32 *)(uintptr_t)0x800693e8) /* [2][2] per-player anim handle, stride 8 */

#define DANCER(p)           ((void *)(uintptr_t)(0x80069400u + (u32)(p) * 0x88u))

/* pad history: 2 players * 0x96 entries * 8 bytes at 0x80068840, stride 0x4b0 per player */
#define PAD_HISTORY_BASE    0x80068840u
#define PAD_HISTORY_LEN     0x96
typedef struct PadHistEntry {
	u16 buttons;    /* +0 */
	u16 edges;      /* +2 bits 0xf0 = a fresh press in the high nibble */
	u32 rest;       /* +4 not read in this range */
} PadHistEntry;
#define PAD_HISTORY(p)      ((volatile PadHistEntry *)(uintptr_t)(PAD_HISTORY_BASE + (u32)(p) * 0x4b0u))

/* tables (data in the EXE; addresses only) */
#define enth_level_thresholds ((volatile s16 *)(uintptr_t)0x80054f80)  /* [7] gauge thresholds for levels 0..6 */
#define move_record_enth(code) MEMS16(0x8005675cu + ((u32)(code) - 1u) * 8u) /* gauge gain base, x0x100 */
#define move_record_score(code) MEMS16(0x8005675eu + ((u32)(code) - 1u) * 8u) /* score gain base */
#define combo_effect_table  ((volatile u16 *)(uintptr_t)0x80054fac)    /* effect id by (move_level % 256) */
#define attack_anim_table   ((volatile u8 *)(uintptr_t)0x80054fcc)     /* [attack_param][2]: clip id, effect (0xff none) */
#define idle_anim_table     ((volatile s8 *)(uintptr_t)0x80054d18)     /* [moveset][8] clip ids for a missed armed move */
#define input_tables_free   0x80056cf4u  /* u8 *[14]: pad record per move-set, free section */
#define input_tables_turn   0x80056d2cu  /* u8 *[14]: pad record per move-set, own turn */

enum {
	MOVE_NONE   = -1,
	MOVE_ATTACK = 0x6e,   /* attack bucket 0x6e..0x77 */
	MOVE_STEAL  = 0xaa,
	MOVE_SPECIAL_FIRST = 0x1d,
	MOVE_SPECIAL_COUNT = 7
};

/* ---- callees in other ranges ------------------------------------------- */
extern void dancer_cmd(void *dancer, s32 enable, s32 anim, s32 mask, s32 tick_off); /* 0x80030160 */
extern s32  pad_matcher(const volatile void *history, const u8 *record, s32 param);   /* 0x8002a118 */
extern void score_active_turn(s32 p, s32 code);   /* 0x80022958 */
extern s32  fn_80024468(s32 x);                   /* move chain helper (previous/expected move) */
extern s32  fn_800244c8(s32 x);                   /* move info: low byte = required enthusiasm level */
extern void fn_800261c4(s32 id);                  /* reaction/effect cue */
extern void fn_80026ae4(s32 moveset, s32 code);
extern void fn_80026bdc(s32 p);
extern void fn_80019f20(u32 handle, s32 n);
extern void fn_80035204(s32 a, s32 b, s32 c, s32 d);
extern s32  rand_(void);                          /* 0x80050250 */

void score_move_result(s32 p, s32 code);

/* 0x800221c8 player_reset - a miss/rejection: drop the combo, last move and chain. */
void player_reset(s32 p)
{
	volatile PlayerState *ps = PLAYER_STATE(p);
	u16 flags = ps->flags;
	ps->combo = 0;
	ps->last_move = 0;
	ps->chain_state = 0;
	ps->flags = flags | PF_RESET;			/* the original stores this ... */
	ps->flags = (flags & ~PF_CHAIN_ACTIVE) | PF_RESET; /* ... then this */
}

/* The three step-0 blocks shared (inlined) by 0x80020890 and 0x80021d40. */
static void beat_flag_housekeeping(s32 p)
{
	volatile PlayerState *ps = PLAYER_STATE(p);
	u16 flags = ps->flags & ~(PF_RESET | PF_SCORED | PF_REJECTED);	/* & 0xfef9 */
	ps->flags = flags;
	if (beat_gate & BG_CODE_EDGE) {
		ps->combo = 0;
		ps->chain_state = 0;
		ps->flags = flags & ~PF_CHAIN_ACTIVE;
	}
}

/* Enthusiasm level = highest i in 6..0 whose threshold <= the gauge; unchanged if even
 * threshold[0] is above the gauge. */
static void refresh_level(s32 p)
{
	s32 i;
	for (i = 6; ; i--) {
		if (score_word2[p] >= enth_level_thresholds[i]) {
			PLAYER_STATE(p)->level = (s16)i;
			break;
		}
		if (i <= 0)
			break;
	}
}

/* 0x80020ee4 ai_continue_move(p) - CPU continuation of an own-turn move: returns the next
 * input code (a probability-like value 0x32/0x3c/0x46, or chain_state+1 while a chain is
 * active), or -1 for "stop". */
s32 ai_continue_move(s32 p)
{
	volatile PlayerState *ps = PLAYER_STATE(p);
	s32 ratio = (score_word[p] << 12) / (((s32)ai_counter + 1) * 1000);
	s32 code = (ratio < 0x800) ? 0x3c : 0x46;

	if (rand_() % 20 == 0)
		code = 0x32;
	if (ps->flags & PF_CHAIN_ACTIVE)
		code = (s16)ps->chain_state + 1;
	if (ai_counter < 0x33 && rand_() % 20 == 0)
		code = -1;
	return code;
}

/* 0x8002102c ai_pick_chain_move(p, hard) - next move of the CPU's last-played chain:
 * 1 if there is no previous move; the same-chain next move if `hard` and it is within the
 * player's level, else the following one (+1). */
s32 ai_pick_chain_move(s32 p, s32 hard)
{
	volatile PlayerState *ps = PLAYER_STATE(p);
	s32 prev = fn_80024468(ps->last_move);

	if (prev < 0)
		return 1;
	if (hard == 1) {
		s32 need = fn_800244c8(prev) % 256;
		if (!(ps->level < need))
			return prev;	/* within the player's level: repeat/advance the chain */
	}
	return prev + 1;
}

/* 0x800210d4 ai_try_attack_easy(p) - easy/early tier: once per word bit 0, with a coin flip,
 * the ACTIVE player's combo >= 4 and its last move's level >= 2, the CPU launches attack 0x6e.
 * Note it reads the active player's state, not p's (preserved). */
s32 ai_try_attack_easy(s32 p)
{
	volatile u32 *used = &ai_used_word[p];
	s32 ret = -1;

	if (!(*used & 1)) {
		volatile PlayerState *act = PLAYER_STATE((s8)active_player);
		s32 lvl = fn_800244c8(act->last_move) % 256;
		u32 r = (u32)rand_();
		if (!(r & 1) && act->combo >= 4 && lvl >= 2) {
			ret = MOVE_ATTACK;
			*used |= 1;
		}
	}
	return ret;
}

/* 0x800211cc ai_try_attack_hard(p) - hard tier: needs energy (+0xe) > 0, a coin flip
 * (rand() bit 0 clear), the ACTIVE player's last move level >= 3 and p's score below the
 * active player's (the CPU attacks when behind); then attack 0x6e. */
s32 ai_try_attack_hard(s32 p)
{
	volatile PlayerState *ps = PLAYER_STATE(p);

	if (ps->energy > 0) {
		volatile PlayerState *act = PLAYER_STATE((s8)active_player);
		s32 lvl = fn_800244c8(act->last_move) % 256;
		u32 r = (u32)rand_();
		if (r & 1)
			return -1;
		if (!(lvl < 3) && score_word[p] < score_word[(s8)active_player])
			return MOVE_ATTACK;
	}
	return -1;
}

/*
 * 0x80020b50 ai_decide_move(p) - CPU move decision for a free section (turn level 0).
 * This is the routine .claude/docs/mechanics/AI.md describes.
 * Tier from the decision counter: <30 easy, <50 mid, <80 hard, else hardest.
 */
s32 ai_decide_move(s32 p)
{
	volatile PlayerState *ps = PLAYER_STATE(p);
	u32 cnt = ai_counter;
	s32 ratio = (score_word[p] << 12) / (((s32)cnt + 1) * 1000);	/* score / (counter+1)/1000, 12-bit fixed */
	s32 combo_cap = (s32)(cnt / 10) + 1;
	s32 seg = 0, thr = 10;
	s32 code;

	if (cnt >= 0x1e) { seg = 1; thr = 0x19; }
	if (cnt >= 0x32) { seg = 2; thr = 0x23; }
	if (cnt >= 0x50) { seg = 3; thr = 0; }

	if (ps->flags & PF_STEAL_PENDING) {
		if (ps->combo < 5 && rand_() % 100 < thr)
			return MOVE_STEAL;
		ai_counter = (u8)(ai_counter + 1);
	}

	switch (seg) {
	case 0:
	case 1:
		code = ai_try_attack_easy(p);
		break;
	case 2:
	case 3:
		code = ai_try_attack_hard(p);
		break;
	default:
		code = -1;
		break;
	}
	if (code != -1)
		return code;

	if (ps->combo < combo_cap) {
		/* build the combo: pick by how far ahead of the counter the score is */
		s32 tier = (ratio < 0xc00) ? 0 : (ratio < 0x1000) ? 1 : 2;
		if (tier == 1) {
			return ai_pick_chain_move(p, rand_() % 2);
		} else if (tier == 0) {
			ai_pick_chain_move(p, rand_() % 5 != 0);	/* result discarded (preserved) */
			return ai_pick_chain_move(p, 1);
		} else {
			if (rand_() % 10 == 0)
				return -1;
			return ai_pick_chain_move(p, 0);
		}
	}

	/* combo already at the cap */
	if (rand_() % 3 == 0)
		return rand_() % 3 + 1;
	ps->flags |= PF_MOVE_ARMED;
	return -1;
}

/*
 * 0x80020890 cpu_player_update(p) - the CPU-driven per-player update (modes 7 and 13's second dancer).
 */
void cpu_player_update(s32 p)
{
	volatile PlayerState *ps = PLAYER_STATE(p);
	s32 code = MOVE_NONE;

	beat_flag_housekeeping(p);
	refresh_level(p);

	if (beat_gate & BG_CONFIRM) {
		u16 flags;
		ps->flags &= ~(PF_MOVE_ARMED | PF_HOLD_CLIP);
		ps->pad0c = 0;
		flags = ps->flags;

		if (flags & PF_SPECIAL_DONE) {
			ps->flags = flags & ~PF_STEAL_PENDING;
		} else if (flags & PF_WINDUP) {
			ps->countdown = ps->countdown - 1;
			if (ps->countdown <= 0) {
				ps->countdown = 0;
				ps->flags &= ~PF_WINDUP;
			}
		} else {
			u32 turn = (beat_gate >> 2) & 3;
			if (turn == 0)
				code = ai_decide_move(p);
			else if (turn == (u32)p + 1)
				code = ai_continue_move(p);
			/* else: the other player's turn; code stays -1 and nothing else runs */

			if (turn == 0 || turn == (u32)p + 1) {
				flags = ps->flags;
				if (flags & PF_STEAL_PENDING) {
					if (code == MOVE_STEAL) {
						ps->flags = flags & ~PF_STEAL_PENDING;
						ps->countdown = 0;
					} else {
						code = -1;
						ps->flags = flags | PF_WINDUP;
						ps->countdown = ps->countdown - 1;
						fn_800261c4(0x21);
					}
				}
				if (code == -1) {
					player_reset(p);
					if (ps->flags & PF_MOVE_ARMED)
						score_word2[p] -= score_word2[p] / 5;
					else
						score_word2[p] -= 0x300;
				}
			}
		}
	}

	if ((u32)p + 1 == ((beat_gate >> 2) & 3))
		score_active_turn(p, code);
	else
		score_move_result(p, code);
}

/*
 * 0x80021d40 human_player_update(p) - the pad-driven per-player update.  Same skeleton as
 * cpu_player_update, but the move code comes from matching the player's pad history ring
 * (0x80068840 + p*0x4b0, 0x96 entries) against the move-set's input record via pad_matcher,
 * and the steal/miss branches use different cue ids (0x16 / 0x15).
 */
void human_player_update(s32 p)
{
	volatile PlayerState *ps = PLAYER_STATE(p);
	s32 code = MOVE_NONE;

	beat_flag_housekeeping(p);
	refresh_level(p);
	if ((u32)p + 1 == ((beat_gate >> 2) & 3))
		ps->flags &= ~PF_STEAL_PENDING;

	if (beat_gate & BG_CONFIRM) {
		u16 flags;
		ps->flags &= ~(PF_MOVE_ARMED | PF_HOLD_CLIP);
		ps->pad0c = 0;
		flags = ps->flags;

		if (flags & PF_SPECIAL_DONE) {
			ps->flags = flags & ~PF_STEAL_PENDING;
		} else if (flags & PF_WINDUP) {
			if (ps->countdown == 1)
				fn_80026bdc(p);
			ps->countdown = ps->countdown - 1;
			if (ps->countdown <= 0) {
				ps->countdown = 0;
				ps->flags &= ~PF_WINDUP;
			}
		} else {
			u32 turn = (beat_gate >> 2) & 3;
			const u8 *record = 0;

			if (turn == 0)
				record = (const u8 *)(uintptr_t)((volatile u32 *)(uintptr_t)input_tables_free)[moveset_index[p]];
			else if (turn == (u32)p + 1)
				record = (const u8 *)(uintptr_t)((volatile u32 *)(uintptr_t)input_tables_turn)[moveset_index[p]];
			else
				goto dispatch;	/* other player's turn: no input handling */

			/* Scan the last pad_scan_frames history entries, newest first, for a fresh
			 * press (edges & 0xf0).  The ring index is a local copy. */
			{
				s32 head = pad_history_head;
				s32 i;
				for (i = 0; i < pad_scan_frames; i++) {
					volatile PadHistEntry *e = &PAD_HISTORY(p)[head];
					if (e->edges & 0xf0) {
						s32 age = i - 5;
						ps->flags |= PF_MOVE_ARMED;
						ps->pad0c = (u16)(age >= 0 ? age : 5 - i);
						pad_dir_nibble = e->buttons;
						code = pad_matcher(PAD_HISTORY(p), record, pad_match_param);
						break;
					}
					if (--head < 0)
						head = PAD_HISTORY_LEN - 1;
				}
			}

			flags = ps->flags;
			if (flags & PF_STEAL_PENDING) {
				if (code == MOVE_STEAL) {
					ps->flags = flags & ~PF_STEAL_PENDING;
					ps->countdown = 0;
				} else {
					code = -1;
					ps->flags = flags | PF_WINDUP;
					ps->countdown = ps->countdown - 1;
					fn_800261c4(0x16);
				}
			}
			if (code == -1) {
				player_reset(p);
				if (ps->flags & PF_MOVE_ARMED) {
					score_word2[p] -= score_word2[p] / 5;
					if (!(ps->flags & PF_WINDUP) && rand_() % 3 == 0)
						fn_800261c4(0x15);
				} else {
					score_word2[p] -= 0x300;
				}
			}
		}
	}

dispatch:
	if ((u32)p + 1 == ((beat_gate >> 2) & 3)) {
		score_active_turn(p, code);
		if (beat_gate & BG_CODE_EDGE)
			fn_80026bdc(p);
	} else {
		score_move_result(p, code);
	}
}

/* ticks from now (the per-frame clock snapshot) until beat counter+k, plus a 5-tick lead. */
static s32 ticks_to_beat(s32 k)
{
	return (s32)beat_times[beat_counter + k] - clock_snapshot + 5;
}

/*
 * Validate/apply one move code for the NON-active turn role.  Returns the (possibly
 * rejected = -1) code.  Part of 0x80022204, split out here; control flow is the
 * original's in order.
 */
static s32 apply_move_code(s32 p, s32 code)
{
	volatile PlayerState *ps = PLAYER_STATE(p);
	s32 combo, mult, level_req;

	if ((code / 10) * 10 == MOVE_ATTACK) {
		s32 need = code % 10 + 1;	/* energy the attack spends */
		if (ps->energy < need) {
			player_reset(p);
			return -1;
		}
		if (beat_countdown + 3 < 8) {	/* too late in the bar */
			player_reset(p);
			ps->flags |= PF_REJECTED | PF_MOVE_ARMED;		/* 0x900 */
			return -1;
		}
		ps->energy = (s16)(ps->energy - need);
		ps->countdown = 3;
		ps->flags |= PF_ATTACK_QUEUED | PF_SCORED;			/* 0xc */
		ps->attack_param = (s16)moveset_index[p];
		return code;
	}
	if (code == MOVE_STEAL) {
		ps->flags |= PF_SCORED;
		return code;
	}

	level_req = fn_800244c8(code) % 256;
	if (ps->level < level_req) {
		player_reset(p);
		return -1;
	}
	{
		s32 prev = fn_80024468(ps->last_move);
		s32 next = (code < MOVE_SPECIAL_FIRST) ? prev + 1 : prev;
		if (prev == code || next == code) {
			ps->combo = ps->combo + 1;
		} else {
			ps->combo = 0;
			if (code >= MOVE_SPECIAL_FIRST) {	/* a special must continue the chain */
				player_reset(p);
				return -1;
			}
		}
	}

	if ((u32)(code - MOVE_SPECIAL_FIRST) < MOVE_SPECIAL_COUNT) {
		if (beat_countdown + 3 < 8) {
			player_reset(p);
			ps->flags |= PF_REJECTED | PF_MOVE_ARMED;		/* 0x900 */
			return -1;
		}
		fn_80026bdc(p);
		ps->flags |= PF_SPECIAL_DONE;
	}

	combo = ps->combo;
	if (combo >= 3) {
		fn_80019f20(move_handle[p * 2], combo + 1);
		if (ps->combo >= 7) {
			player_side_hint = (u16)p;
			fn_80035204(0xf, -1, -1, -1);
		}
	}
	if (ps->combo >= 7 && code != MOVE_STEAL)		/* the != 0xaa test is dead code here */
		fn_800261c4(combo_effect_table[fn_800244c8(code) % 256]);

	fn_80026ae4(moveset_index[p], code);
	ps->flags |= PF_SCORED;
	mult = ps->combo;
	if (mult <= 0)
		mult = 1;
	score_word[p] += (s32)move_record_score(code) * mult;
	{
		s32 gain = (s32)move_record_enth(code) << 8;
		score_word2[p] += gain + gain * (mult / 2);	/* gain * (1 + mult/2) */
	}
	return code;
}

/*
 * 0x80022204 score_move_result(p, code) - move-result handler: validates/scores `code` for a
 * player that is not the turn's active player (and for both players in a free section), then
 * on the confirm pulse tells the dancer what to play.
 */
void score_move_result(s32 p, s32 code)
{
	volatile PlayerState *ps = PLAYER_STATE(p);
	void *dancer = DANCER(p);
	u16 flags;
	s32 tick_off;

	if (ps->flags & (PF_SPECIAL_DONE | PF_WINDUP))
		code = -1;
	else if (code != -1)
		code = apply_move_code(p, code);

	if (beat_gate & BG_CONFIRM) {
		flags = ps->flags;

		if (flags & PF_STEAL_PENDING) {
			/* the queued attack plays out: clip from the attack table */
			s32 ap = ps->attack_param;
			s32 anim;
			tick_off = ticks_to_beat(7);
			if (ap == 9) {
				anim = 0x7b;
			} else {
				anim = attack_anim_table[ap * 2];
				if (attack_anim_table[ap * 2 + 1] != 0xff)
					fn_80019f20(move_handle[p * 2], attack_anim_table[ap * 2 + 1]);
			}
			dancer_cmd(dancer, 1, anim, 0x1000, tick_off);
			ps->last_move = (u16)anim;
			return;
		}

		if (code != -1) {
			tick_off = ticks_to_beat((flags & PF_SPECIAL_DONE) ? 7 : 3);
			dancer_cmd(dancer, 1, code, 0x1000, tick_off);
			if (code == MOVE_STEAL || code == MOVE_ATTACK)
				return;
			ps->last_move = (u16)code;
			return;
		}

		/* code == -1 */
		if (flags & PF_SPECIAL_DONE) {
			ps->flags = flags & ~PF_SPECIAL_DONE;
		} else if (!(flags & PF_WINDUP)) {
			tick_off = ticks_to_beat(3);
			if (!(flags & PF_MOVE_ARMED)) {
				dancer_cmd(dancer, 1, 0, 0x1000, tick_off);	/* nothing armed: default clip */
			} else if (flags & PF_REJECTED) {
				dancer_cmd(dancer, 1, 0x7c, 0x1000, tick_off);
			} else {
				/* armed but not landed: random miss clip of the move-set */
				s32 r = rand_();
				ps->flags = flags | PF_HOLD_CLIP;
				dancer_cmd(dancer, 1, idle_anim_table[r % 8 + moveset_index[p] * 8], 0x200, tick_off);
			}
			return;
		}
	}

	/* no confirm pulse (or a skipped one): keep the dancer idle / held */
	if (ps->flags & PF_HOLD_CLIP)
		dancer_cmd(dancer, 0, 0, 0x100, 0);
	else
		dancer_cmd(dancer, 0, 0, 0x1000, 0);
}
