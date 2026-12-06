/*
 * c_80022958_turn.c - scoring for the player whose turn it is, the mode
 * 17/18 (two-player) setup / teardown, the intro and end state machines, the
 * beat-time table builder and the pause menu (0x80022958-0x80025af4).
 *
 * Move code conventions (.claude/docs/mechanics/Timing.md "The two turn handlers"):
 * -1 none; chain codes are t*10+k with t = 5..7 (chain start k = 0, then
 * k+1 each step) taken from the dancer's MoveSet (types.h).
 */
#include "c_80022958.h"

/* ---- callees in other ranges -------------------------------------------- */
extern void dancer_cmd(void *dancer, s32 start, s32 clip, u32 mask, s32 tick_off);	/* 0x80030160 */
extern u32  clip_advance(void *dancer);							/* 0x800300d0; bit 0 = clip finished */
extern s32  rand_(void);								/* 0x80050250 */
extern void player_reset(s32 p);							/* 0x800221c8 */
extern void fn_80019f20(u32 handle, s32 n);						/* combo expression / voice cue */
extern void fn_80035060(s32 a, s32 b, s32 c, s32 d, s32 e);				/* trigger a reaction object */
extern void fn_80035204(s32 a, s32 b, s32 c, s32 d);					/* trigger a sound cue */
extern void fn_80034a18(void);
extern void fn_8001d110(u32 src, u32 dst);						/* decompress_to */
extern s32  fn_8003af7c(s32 step);							/* character loader step; returns 0 when done */
extern void fn_8001980c(void);
extern void fn_800308a4(u32 dancer, u32 handle);					/* bind a dancer object to its handle */
extern void fn_8003557c(s32 left, s32 right);						/* stage ambience volumes */
extern void fn_8003cb14(u32 tempo);							/* set the music tempo byte */
extern void fn_8003cc0c(s32 a);
extern void fn_8003c86c(void);
extern void fn_8003c8d4(s32 channel, s32 arg);						/* open music channel */
extern void fn_8003ca3c(void);
extern void fn_8003a07c(void);
extern void fn_80034f84(void);
extern void fn_80034e9c(s32 v);
extern void fn_8004cd94(s32 v);
extern void tile_draw(const u16 *rect, const u8 *color, u32 *ot);			/* 0x800377f8, f_8003586c_sprites.c */

/* siblings in this range */
extern void ambience_rise(u16 frames, u8 target);					/* 0x80026828 */
extern void ambience_fall(u16 frames, u8 target);					/* 0x80026868 */
extern void ambience_swell(u16 frames, u8 target, u8 floor);				/* 0x800267ec */
extern void ambience_init(void);							/* 0x8002673c */
extern void hud_name_banner(s32 p);							/* 0x80027794 */
extern void hud_round_banner(void);							/* 0x80027adc */
extern void hud_banner_flash(void);							/* 0x80026660 */
extern void hud_banner_result(void);							/* 0x80026c5c */
extern void hud_banner_c(void);								/* 0x8002710c */
extern void hud_banner_d(void);								/* 0x800272bc */
extern void reaction_queue(u16 id);							/* 0x800261c4 */

/* ---- globals ---------------------------------------------------------- */
#define clock_snapshot      MEMS32(0x8006878c)	/* music_clock sampled once per frame */
#define music_clock         MEMS32(0x80097ac0)
#define beat_times          ((volatile s16 *)(uintptr_t)0x800684b0)
#define beat_threshold      MEMS16(0x80068488)	/* next confirm beat, +4 per pulse */
#define beat_start_tick     MEMS16(0x80068756)	/* chart hw[0]: music-clock tick of beat 0 */
#define beat_num            MEMS16(0x8006873e)	/* chart hw[1] (M, ticks spanned by the first N beats; Timing.md) */
#define beat_total          MEMS16(0x800687da)	/* chart hw[2] (N) */
#define stream_cursor       (*(volatile s16 * volatile *)(uintptr_t)0x8006877c)	/* chart code stream cursor (32-bit pointer) */
#define stream_cursor_saved (*(volatile s16 * volatile *)(uintptr_t)0x80068788)
#define stage_id            MEMS16(0x80068752)
#define alt_song_flag       MEM8(0x800615d4)
#define alt_costume(p)      MEM8(0x80068754u + (u32)(p))
#define p1_selector(p)        MEM8(0x80097a84u + (u32)(p))	/* loader args: character id (+0x10 = costume B) */
#define loader_stage_id          MEM8(0x80097a78)
#define p1_buffer      MEM32(0x80097a7c)
#define p2_buffer     MEM32(0x80097a80)
#define stage_pool  MEM32(0x80097a74)
#define cd_volume          MEM8(0x80097a9a)
#define tempo_byte_saved    MEM8(0x8006876e)
#define score_tier          MEM8(0x8006876c)
#define pad_scan_frames     MEM8(0x800687a1)
#define pad_match_param     MEMS32(0x800687a4)
#define reaction_pending    MEM16(0x8006849a)	/* queued reaction id, 0xffff = none */
#define miss_text_ptr       ((volatile u32 *)(uintptr_t)0x80068490)	/* [2] */
#define ai_used_word        ((volatile u32 *)(uintptr_t)0x80068748)	/* [2] */
#define hud_debug_flags     MEM8(0x80068778)
#define menu_choice        MEM8(0x800687a8)	/* pause menu selection: 0 retry, 1 quit */
#define stagger_flag(p)     MEM8(0x80068480u + (u32)(p))	/* u8[2] end state 0xd: player 1 waits one frame behind player 0 */
#define xa_channel       MEMS16(0x80097abc)	/* -1 = none/ended */
#define music_flag       MEMS32(0x8006849c)
#define music_target      MEM32(0x800684a8)
#define xa_position_copy          MEM32(0x80097ac4)
#define xa_position        MEM32(0x80097ab8)
#define reaction_fx_word    MEM16(0x80077650)	/* 0xffff = the reaction effect finished */
#define player_side_hint         MEM16(0x80087666)
#define clear_bg            MEMS32(0x800615c8)
#define dancer_slots(p)      MEM32(0x800693e8u + (u32)(p) * 8u)	/* [2][2] dancer handles (main, partner) */
#define pad_edge_ui(p)         MEM16(0x800687eau + (u32)(p) * 8u)	/* rising-edge pad mask of player p (pad_state +2) */
#define pad_id_word(p)      MEM16(0x800691a8u + (u32)(p) * 2u)	/* low byte status (0 = ok), high byte pad id (0x41 digital) */
#define DANCER(p)           ((void *)(uintptr_t)(0x80069400u + (u32)(p) * 0x88u))
#define PLAYER(p)           ((volatile PlayerState *)(uintptr_t)PLAYER_STATE(p))
#define MOVESET(p)          ((const MoveSet *)(uintptr_t)MEM32(0x80056d64u + (u32)moveset_index[p] * 4u))	/* table of 14 */
#define TICK_NONE           ((s32)0xf8000000)	/* dancer_cmd tick offset sentinel ("no beat sync", inferred) */
#define PAD_ID_DIGITAL      0x41
#define MODE_TWO_PLAYER     0x12
#define MODE_MENU           0x1f

/* table addresses (shape only) */
#define COMBO_EFFECT_TABLE  0x80054fac	/* u16[]: reaction id by 8 - 2*(t-5) */
#define WIN_REACTION_TABLE  0x80054f90	/* u16[14]: win reaction id per dancer */
#define IDLE_ANIM_TABLE     0x80054d18	/* s8[14][8]: clip ids for a missed armed move */
#define CHART_PTR_TABLE     0x80051530	/* u32[24]: per-stage chart (+12 for the alternate song) */
#define STAGE_VOLUME_TABLE      0x80054fc0	/* u8[12]: per-stage ambience volume */
#define PAUSE_X_TABLE       0x80054de0	/* u16[5] per language: x of the first pause line (also window x + 8) */
#define PAUSE_X2_TABLE      0x80054dec	/* u16[5] per language: x of the second pause line */
#define PAUSE_W_TABLE       0x80054df8	/* u16[5] per language: window width - 0x10 */
#define PAUSE_STR_RETRY     0x800555d4	/* u32[5]: "RETRY" per language */
#define PAUSE_STR_QUIT      0x800555ac	/* u32[5]: second line per language */
/* kyotu_tim_tbl (0x8005904c, TexEntry[] of 0x30 bytes: decomp/types.h) entry i's fields, filled by the TIM loader */
#define TEX_U(i)     MEM8(0x8005904cu + 0x30u * (i) + 0x0e)
#define TEX_V(i)     MEM8(0x8005904cu + 0x30u * (i) + 0x0f)
#define TEX_W(i)     MEM16(0x8005904cu + 0x30u * (i) + 0x10)
#define TEX_H(i)     MEM16(0x8005904cu + 0x30u * (i) + 0x12)
#define TEX_CLUT(i)  MEM16(0x8005904cu + 0x30u * (i) + 0x14)
#define TEX_TPAGE(i) MEM16(0x8005904cu + 0x30u * (i) + 0x16)

/* ------------------------------------------------------------------------ */
/* 0x80022958 score_active_turn                                               */
/* ------------------------------------------------------------------------ */

/*
 * 0x80022958 - the turn handler for the ACTIVE player (turn level == p + 1),
 * called as (player, code) from the per-gate update; code -1 = no input.
 *
 * Part 1 (code != -1): accept the code only as a chain start (code % 10 == 0
 * while PF_CHAIN_ACTIVE is clear) or as the next step of the running chain
 * (code == chain_state + 1 while it is set); anything else becomes -1.  The
 * move record is {enth_mult, base_score} of the dancer's MoveSet; with
 * combo c = max(combo, 1) it adds base_score * c to the score and
 * enth_mult * 0x100 * (1 + c / 2) to the gauge word.  Lead change: if the
 * gain lifts the player past the opponent the "overtake" fade is started.
 * Part 2: send the dancer its clip for this beat: on the confirm pulse the clip
 * is the code itself, +1 or +2 depending on how far the bar is from its end
 * (countdown + 3 against 8/12/16), aimed at the matching beat time; with no
 * (or a rejected) code the player is reset (player_reset) and a miss clip is
 * started when a move was armed.
 *
 * Arithmetic from the disassembly 0x80022958-0x800230b8; the roles of the clip
 * variants are inferred.
 */
void score_active_turn(s32 p, s32 code)
{
	volatile PlayerState *ps = PLAYER(p);
	void *dancer = DANCER(p);
	s32 snap, tick;

	if (code != -1) {
		s32 combo, own, opp;
		const MoveEntry *rec;

		if (!(ps->flags & PF_CHAIN_ACTIVE)) {
			/* chain start: only t*10 codes */
			if (code % 10 != 0) {
				code = -1;
				goto dancer_part;
			}
			combo = ps->combo;
			ps->flags |= PF_CHAIN_ACTIVE | PF_SCORED;
			ps->chain_state = code;
			if (combo < 1)
				combo = 1;
			own = score_word[p];
			opp = score_word[(p + 1) % 2];
			rec = &MOVESET(p)->entry[(code / 10 - 5) * 4];
		} else {
			/* chain step: only the code after the last one */
			s16 old;

			if (code != (s16)ps->chain_state + 1) {
				code = -1;
				goto dancer_part;
			}
			old = ps->combo;
			ps->flags |= PF_SCORED;
			ps->chain_state = code;
			ps->combo = old + 1;
			if ((s16)(old + 1) > 2)
				reaction_queue(MEM16(COMBO_EFFECT_TABLE + ((code / 10 - 5) * -2 + 8) * 2));
			if (ps->combo > 1) {
				fn_80019f20(dancer_slots(p), ps->combo + 5);
				if (ps->combo > 2) {
					player_side_hint = (u16)p;
					fn_80035204(0xf, -1, -1, -1);
				}
			}
			combo = PLAYER(p)->combo;
			if (combo < 1)
				combo = 1;
			own = score_word[p];
			opp = score_word[(p + 1) % 2];
			rec = &MOVESET(p)->entry[(code / 10 - 5) * 4 + code % 10];
		}
		if (own < opp && opp < own + rec->base_score * combo)
			ambience_rise(0x14, 0x14);	/* overtook the opponent */
		score_word[p] = score_word[p] + rec->base_score * combo;
		score_word2[p] = score_word2[p] + rec->enth_mult * 0x100;
		score_word2[p] = score_word2[p] + rec->enth_mult * 0x100 * (combo / 2);
	}

dancer_part:
	snap = clock_snapshot;
	if (!(beat_gate & BG_CONFIRM)) {
		if (ps->flags & PF_HOLD_CLIP)
			dancer_cmd(dancer, 0, 0, 0x100, 0);
		else
			dancer_cmd(dancer, 0, 0, 0x1000, 0);
		return;
	}
	if (ps->flags & PF_WINDUP) {
		dancer_cmd(dancer, 0, 0, 0x1000, 0);
		return;
	}
	if (code != -1) {
		u16 armed = (u16)code;

		if (code % 10 == 0) {
			/* chain start on the pulse: pick the clip variant from the bar position */
			s32 room = beat_countdown + 3;

			if (room < 0x10) {
				if (room < 0xc) {
					if (room < 8) {
						tick = beat_times[beat_counter + 3] - snap + 5;
					} else {
						code = code + 1;
						armed = (u16)code;
						tick = beat_times[beat_counter + 7] - snap + 5;
					}
				} else {
					tick = beat_times[beat_counter + 3] - snap + 5;
				}
			} else {
				code = code + 2;
				armed = (u16)code;
				tick = beat_times[beat_counter + 0xf] - snap + 5;
			}
			ps->last_move = armed;
			dancer_cmd(dancer, 1, code, 0x1000, tick);
		} else if (code % 10 == 1 && ps->last_move % 10 == 0) {
			ps->last_move = armed;
			tick = beat_times[beat_counter + 7] - snap + 5;
			dancer_cmd(dancer, 1, code, 0x1000, tick);
		} else {
			dancer_cmd(dancer, 0, 0, 0x1000, 0);
		}
		return;
	}
	/* no usable code on the pulse: reset the combo and start the miss clip */
	player_reset(p);
	tick = beat_times[beat_counter + 3] - snap + 5;
	if (ps->flags & PF_MOVE_ARMED) {
		s32 clip;

		ps->flags |= PF_HOLD_CLIP;
		clip = (s8)MEM8(IDLE_ANIM_TABLE + (u32)(rand_() % 8) + (u32)moveset_index[p] * 8u);
		dancer_cmd(dancer, 1, clip, 0x200, tick);
	} else {
		dancer_cmd(dancer, 1, 0, 0x1000, tick);
	}
}

/* ------------------------------------------------------------------------ */
/* 0x80024530 intro state machine, 0x800248c4 end state machine               */
/* ------------------------------------------------------------------------ */

/*
 * 0x80024530 - per-player intro state machine (state in PlayerState.countdown,
 * +0xa; run before the first beat by the mode updates 7, 13 and 17).  `pre`
 * is the extrapolated time of the beat before beat 0 (2*bt[0] - bt[1]).
 *   0 start the ambience swell;  1 first clip (0x6a);  2 at pre - 0x1db the
 *   ready clip (0x69) and the start cue;  3 banner (round banner in mode 14
 *   until pre - 0xeb, else banner C) while the clip runs, then clip 0x6a;
 *   4 banner C until pre + 5, then the dance clip aimed at beat 4;  5 banner D.
 * The banner roles are inferred.
 */
void dancer_intro_machine(s32 p)
{
	volatile PlayerState *ps = PLAYER(p);
	void *dancer = DANCER(p);
	s32 pre = beat_times[0] * 2 - beat_times[1];

	switch (ps->countdown) {
	case 0:
		ambience_rise(6, 0x2d);
		ps->countdown = ps->countdown + 1;
		return;
	case 1:
		dancer_cmd(dancer, 1, 0x6a, 0x1000, TICK_NONE);
		break;
	case 2:
		if (music_clock >= pre - 0x1db) {
			dancer_cmd(dancer, 1, 0x69, 0x1000, TICK_NONE);
			ps->countdown = ps->countdown + 1;
			if (p != 0 && mode_index != 0x16)
				return;
			if (mode_index == 0x16)
				fn_80035060(0x17, 0x4c03, -1, -1, -1);
			else
				fn_80035204(0x3000, -1, -1, -1);
			ambience_fall(0x32, 0xf);
			return;
		}
		dancer_cmd(dancer, 0, 0, 0x1000, 0);
		return;
	case 3:
		if (p == active_player) {
			if (music_clock < pre - 0xeb && mode_index == 0xe)
				hud_round_banner();
			else
				hud_banner_c();
		}
		if (clip_advance(dancer) & 1) {
			dancer_cmd(dancer, 1, 0x6a, 0x1000, TICK_NONE);
			break;
		}
		dancer_cmd(dancer, 0, 0, 0x1000, 0);
		return;
	case 4:
		if (p == active_player)
			hud_banner_c();
		if (music_clock < pre + 5) {
			dancer_cmd(dancer, 0, 0, 0x1000, 0);
			return;
		}
		dancer_cmd(dancer, 1, 0, 0x1000, beat_times[4] - beat_times[0]);
		ambience_fall(0x32, 7);
		break;
	case 5:
		if (p == active_player)
			hud_banner_d();
		dancer_cmd(dancer, 0, 0, 0x1000, 0);
		return;
	default:
		return;
	}
	ps->countdown = ps->countdown + 1;
}

/*
 * 0x800248c4 - per-player end-of-song state machine of mode 17/18 (state in
 * PlayerState.chain_state, +8; `break` = fall to the idle dancer command).
 *   0  when the dancer's clip ends compare the scores: the higher score gets
 *      the win reaction (table 0x80054f90 by dancer), PF_AHEAD and PF_TURN_DANCER (0x600) and a
 *      fade; a tie sends both to state 0x14 (Enthusiasm.md "Song-end")
 *   1..4 announce the result (name banner for the turn dancer), play the
 *      result clip; at state 3 a score >= 50000, level 6 and PF_AHEAD start
 *      the bonus finale (states 0xa..0xf, music channel 0xe, tempo * 155/127)
 *   0x14/0x15 the tie / loser countdown banner, ending with mode_stage = 2
 * The exact event meaning of the finale is inferred from the thresholds.
 */
void end_machine(s32 p)
{
	volatile PlayerState *ps = PLAYER(p);
	void *dancer = DANCER(p);
	s32 o = (p + 1) % 2;
	s32 fin;

	switch (ps->chain_state) {
	case 0:
		text_clear_all();
		fin = clip_advance(dancer) & 1;
		if (!fin) {
			if (!(ps->flags & PF_HOLD_CLIP))
				break;
			dancer_cmd(dancer, 0, 0, 0x100, 0);
			return;
		}
		if (score_word[o] < score_word[p]) {
			fn_80035060(0x17, MEM16(WIN_REACTION_TABLE + (u32)moveset_index[p] * 2u), -1, -1, -1);
			ps->flags |= PF_AHEAD | PF_TURN_DANCER;
			ambience_swell(100, 0x55, 0x14);
			ps->chain_state = ps->chain_state + 1;
		} else {
			ps->chain_state = ps->chain_state + 1;
		}
		if (score_word[p] == score_word[o]) {
			if (p == 0)
				PLAYER(0)->flags |= PF_TURN_DANCER;
			ps->chain_state = 0x14;
		}
		ps->countdown = 0;
		dancer_cmd(dancer, 1, 0x6a, 0x1000, TICK_NONE);
		return;
	case 1: {
		u16 old = ps->flags;

		ps->flags = old & 0xffbf;
		if (old & PF_TURN_DANCER) {
			hud_name_banner(p);
			if (reaction_fx_word != 0xffff)
				break;
			fn_80035060(0x17, 0x10, -1, -1, -1);
		}
		ps->chain_state = ps->chain_state + 1;
		break;
	}
	case 2:
		if (!(ps->flags & PF_TURN_DANCER)) {
			if (beat_gate & BG_FLAG_100) {
				dancer_cmd(dancer, 1, rand_() % 2 + 0x96, 0x1000, TICK_NONE);
				ps->chain_state = ps->chain_state + 1;
				return;
			}
		} else {
			hud_name_banner(p);
			if (reaction_fx_word == 0xffff) {
				dancer_cmd(dancer, 1, rand_() % 3 + 0x8c, 0x1000, TICK_NONE);
				beat_gate |= BG_FLAG_100;
				fn_8003cc0c(0x32);
				ps->chain_state = ps->chain_state + 1;
				return;
			}
		}
		break;
	case 3:
		if (ps->flags & PF_TURN_DANCER) {
			hud_name_banner(p);
			if (clip_advance(dancer) & 1) {
				if (score_word[p] < 50000 || ps->level < 6 || !(ps->flags & PF_AHEAD)) {
					mode_step = 0;
					ambience_fall(0x32, 7);
					ps->chain_state = ps->chain_state + 1;
				} else {
					fn_8003ca3c();
					ps->chain_state = 10;
					beat_gate = (beat_gate & ~BG_FLAG_100) | BG_FLAG_200;
				}
			}
		}
		break;
	case 4:
		hud_name_banner(p);
		mode_step = mode_step + 1;
		if (mode_step > 0x3b) {
			mode_step = 0;
			mode_stage = 2;
			beat_gate = beat_gate & ~BG_FLAG_100;
		}
		break;
	case 10:
		text_clear_all();
		dancer_cmd(dancer, 0, 0, 0x1000, 0);
		if (xa_channel == -1) {
			ambience_fall(0x32, 0x14);
			ps->chain_state = ps->chain_state + 1;
		}
		hud_banner_flash();
		return;
	case 0xb:
		dancer_cmd(dancer, 0, 0, 0x1000, 0);
		cd_volume = (u8)((u32)tempo_byte_saved * 0x9b / 0x7f);
		fn_8003cb14(cd_volume);
		fn_8003c8d4(0xe, 0);
		music_flag = 1;
		ps->chain_state = ps->chain_state + 1;
		music_target = xa_position_copy;
		hud_banner_flash();
		return;
	case 0xc:
		dancer_cmd(dancer, 0, 0, 0x1000, 0);
		if (xa_position > music_target) {
			music_flag = 0;
			music_clock = 0;
			stagger_flag(p) = 0;
			ps->chain_state = ps->chain_state + 1;
		}
		hud_banner_flash();
		return;
	case 0xd:
#ifndef BUST_NTSC_U
		if (music_clock < 0x5d) {
#else
		if (music_clock < 0x71) {	/* NTSC 113 (PAL 0x5d, 93) */
#endif
			dancer_cmd(dancer, 0, 0, 0x1000, 0);
			hud_banner_flash();
			return;
		}
		if (p == 0 || stagger_flag(p) != 0) {
			stagger_flag(p) = 0;
#ifndef BUST_NTSC_U
			dancer_cmd(dancer, 1, rand_() % 2 + 0xa0, 0x1000, 0x2e9);
#else
			dancer_cmd(dancer, 1, rand_() % 2 + 0xa0, 0x1000, 0x37f);	/* NTSC 895 (PAL 0x2e9) */
#endif
			ps->chain_state = ps->chain_state + 1;
		} else {
			stagger_flag(p) = 1;
			dancer_cmd(dancer, 0, 0, 0x1000, 0);
		}
		PLAYER(o)->chain_state = 100;
		hud_banner_flash();
		return;
	case 0xe:
#ifndef BUST_NTSC_U
		if (music_clock < 0xb8)
#else
		if (music_clock < 0xcc)	/* NTSC 204 (PAL 0xb8, 184) */
#endif
			hud_banner_flash();
		if (clip_advance(dancer) & 1) {
			fn_8003cc0c(0x50);
			ambience_swell(0x50, 0x55, 7);
			ps->chain_state = ps->chain_state + 1;
		}
		break;
	case 0xf:
		dancer_cmd(dancer, 0, 0, 0x1000, 0);
		if (xa_channel != -1)
			return;
		mode_stage = 2;
		return;
	case 0x14:
		dancer_cmd(dancer, 1, rand_() % 2 + 0x96, 0x1000, TICK_NONE);
		if (ps->flags & PF_TURN_DANCER) {
			ambience_fall(0x32, 0);
			beat_gate |= BG_FLAG_100;
			fn_8003cc0c(0x46);
		}
		ps->chain_state = ps->chain_state + 1;
		return;
	case 0x15:
		if (ps->flags & PF_TURN_DANCER) {
			hud_banner_result();
			if (clip_advance(dancer) & 1) {
				mode_stage = 2;
				beat_gate = beat_gate & ~BG_FLAG_100;
			}
		}
		break;
	default:
		return;
	}
	dancer_cmd(dancer, 0, 0, 0x1000, 0);
}

/* ------------------------------------------------------------------------ */
/* 0x80025394 / 0x800253d0 round preparation                                  */
/* ------------------------------------------------------------------------ */

/* 0x80025394 - stage-0 housekeeping of the battle modes: stop the music, enable the pump, clear the text layer and its style. */
void battle_prep(void)
{
	fn_8003c86c();
	music_flag = 1;
	text_clear_all();
	text_font = 0;
	text_palette = 0;
}

/*
 * 0x800253d0 - build the per-song beat table and reset the per-round state.
 * The chart for the stage (CHART_PTR_TABLE[stage], +12 for the alternate song)
 * starts with three halfwords: start tick, M, N; beat_times[i] = start + (i*M + N/2) / N
 * for i = 0..N, then six more beats at the first beat's spacing.  The tempo byte is
 * the saved tempo scaled by 225/127 (alternate song: 230/127, stages 9 and 11:
 * 205/127 and 210/127).  See Timing.md; the doc's `+0x80054...` details are there.
 */
void beat_table_build(void)
{
	s32 stage = stage_id;
	s16 start;
	s32 i;
	s32 n;
	u32 tempo;

	hud_debug_flags = 0;
	pad_scan_frames = 10;
	if (alt_song_flag == 0) {
		tempo = (u32)tempo_byte_saved * 0xe1 / 0x7f;
		cd_volume = (u8)tempo;
	} else {
		s32 k = 0xe6;

		if (stage == 9)
			k = 0xcd;
		if (stage == 0xb)
			k = 0xd2;
		stage = stage + 0xc;
		tempo = (u32)k * tempo_byte_saved / 0x7f;
		cd_volume = (u8)tempo;
	}
	fn_8003cb14(tempo & 0xff);
	stream_cursor = (s16 *)(uintptr_t)MEM32(CHART_PTR_TABLE + (u32)stage * 4u);
	start = stream_cursor[0];
	beat_num = stream_cursor[1];
	beat_total = stream_cursor[2];
	stream_cursor = stream_cursor + 3;
	beat_countdown = (s16)(*stream_cursor - (*stream_cursor / 256) * 256 + 1);
	n = beat_total;
	beat_start_tick = start;
	stream_cursor_saved = stream_cursor;
	if (n >= 0) {
		s32 acc = 0;

		for (i = 0; i <= n; i++) {
			beat_times[i] = start + (acc + (n >> 1)) / n;	/* n >= 0 here */
			acc = acc + beat_num;
		}
	}
	for (i = 1; i < 7; i++)
		beat_times[beat_total + i] = beat_times[beat_total] + (beat_times[1] - beat_times[0]) * i;
	beat_counter = 0;
	beat_subtick = 0;
	beat_threshold = 4;
	score_tier = 0;
	beat_gate = 0;
	reaction_pending = 0xffff;
	pad_match_param = (beat_times[4] - beat_times[3]) / 2 + (beat_times[3] - beat_times[0]);
	for (i = 0; i < 2; i++) {
		volatile PlayerState *ps = PLAYER(i);

		miss_text_ptr[i] = 0;
		score_word[i] = 0;
		score_word2[i] = 0;
		ps->last_move = 0;
		ps->combo = 0;
		ps->flags = 0;
		ps->chain_state = 0;
		ps->countdown = 0;
		ps->energy = 2;
		ps->level = 0;
		ps->attack_param = 0;
		ai_used_word[i] = 0;
	}
	text_clear_all();
}

/* ------------------------------------------------------------------------ */
/* 0x8002571c / 0x80025920 mode 17/18 setup and teardown                       */
/* ------------------------------------------------------------------------ */

/*
 * 0x8002571c - mode 18 stage 0 (setup), one step per frame in mode_step:
 *   0 battle_prep; a pending retry bit (beat_gate 0x800) jumps to step 3;
 *   1 stage the character data and start the loader (decompress the data
 *     blob to 0x800e2f90; loader args: chars, costumes, bases, stage);
 *   2 pump the loader until it reports done;
 *   3 bind the four dancer objects, build the beat table, set the stage
 *     ambience, then mode_stage = 1 (run).
 */
void mode18_setup(void)
{
	if (mode_step == 1) {
		s32 c1;

		fn_80034a18();
		fn_8001d110(0x800d7f90, 0x800e2f90);
		p1_selector(0) = (u8)moveset_index[0];
		if (alt_costume(0) == 1)
			p1_selector(0) = p1_selector(0) + 0x10;
		c1 = moveset_index[1];
		if (alt_costume(1) == 1)
			c1 = moveset_index[1] + 0x10;
		p1_selector(1) = (u8)c1;
		p1_buffer = 0x800e2f90;
		p2_buffer = 0x8015d0c0;
		stage_pool = 0x8009ccb0;
		loader_stage_id = (u8)stage_id;
		fn_8003af7c(0);
	} else if (mode_step < 2) {
		if (mode_step != 0)
			return;
		battle_prep();
		if (beat_gate & BG_FLAG_800) {
			mode_step = mode_step + 3;
			beat_gate = beat_gate & ~BG_FLAG_800;
			return;
		}
	} else {
		if (mode_step != 2) {
			if (mode_step != 3)
				return;
			fn_8001980c();
			fn_800308a4(0x80069400, dancer_slots(0));
			fn_800308a4(0x80069488, dancer_slots(1));
			fn_800308a4(0x80069444, MEM32(0x800693ec));
			fn_800308a4(0x800694cc, MEM32(0x800693f4));
			beat_table_build();
			fn_8003557c(MEM8(STAGE_VOLUME_TABLE + (u32)stage_id), MEM8(STAGE_VOLUME_TABLE + (u32)stage_id));
			ambience_init();
			mode_stage = 1;
			mode_step = 0;
			return;
		}
		if (fn_8003af7c(1) != 0)
			return;
	}
	mode_step = mode_step + 1;
}

/* 0x80025920 - mode 18 stage 2 (teardown): back to the menu mode (0x1f). */
void mode18_teardown(void)
{
	fn_8004cd94(0);
	mode_substate = 0;
	mode_stage = 0;
	mode_step = 0;
	fn_80034f84();
	fn_8003557c(0, 0);
	fn_80034e9c(1);
	cd_volume = tempo_byte_saved;
	clear_bg = 1;
	fn_8003cb14(tempo_byte_saved);
	mode_index = MODE_MENU;
	MEM8(0x800693cc) = 3;	/* menu arguments (roles unknown) */
	MEM32(0x800693c8) = 0xf;
}

/* ------------------------------------------------------------------------ */
/* 0x800259b4 pause trigger, 0x80025af4 pause menu                            */
/* ------------------------------------------------------------------------ */

/*
 * Pad state used by both pause routines: the pressed-edge mask of the pad(s) in
 * play (both pads in mode 0x12, else the active player's) and whether every pad
 * in play is a connected digital pad (status byte 0, id 0x41).
 */
static u16 pause_pad_read(s32 *pads_ok)
{
	u16 bits;
	s32 ok = 0;

	if (mode_index == MODE_TWO_PLAYER) {
		bits = pad_edge_ui(0) | pad_edge_ui(1);
		if ((pad_id_word(0) & 0xff) == 0 && (pad_id_word(1) & 0xff) == 0 && (pad_id_word(0) >> 8) == PAD_ID_DIGITAL)
			ok = (pad_id_word(1) >> 8) == PAD_ID_DIGITAL;
	} else {
		s32 a = active_player;

		bits = pad_edge_ui(a);
		if ((pad_id_word(a) & 0xff) == 0)
			ok = (pad_id_word(a) >> 8) == PAD_ID_DIGITAL;
	}
	*pads_ok = ok;
	return bits;
}

/* 0x800259b4 - enter the pause menu (mode_substate 100) when START (edge 0x800) is pressed or a needed pad is not a connected digital pad. */
void pause_check(void)
{
	s32 ok;
	u16 bits = pause_pad_read(&ok);

	if ((bits & 0x800) != 0 || !ok) {
		fn_8003cc0c(0x3c);
		fn_80034f84();
		text_clear_all();
		fn_80035204(0x23, -1, -1, -1);
		beat_gate = 0;
		menu_choice = 0;
		mode_substate = 100;
		mode_stage = 1;
		mode_step = 0;
	}
}

/*
 * 0x80025af4 - the pause menu (mode_substate 100): Up (0x1000) / Down (0x4000)
 * move the highlight (cue 0x1f), two text lines, a blue highlight bar, a grey
 * semi-transparent window (taller when no digital pad is connected).  After 30
 * frames START or CROSS (0x840) confirm: choice 0 retries the round (retry bit
 * 0x800 in beat_gate, loader restart), choice 1 leaves for the menu mode.
 * Pause-menu text layout tables are per language.
 */
void pause_menu(void)
{
	s32 ok;
	u16 bits;
	u8 prev;
	u8 lang = language;
	u16 rect[4];
	u8 color[4];
	s16 hl_x, hl_w;

	text_clear_all();
	bits = pause_pad_read(&ok);
	prev = menu_choice;
	if (bits & 0x1000)
		menu_choice = 0;
	if (bits & 0x4000)
		menu_choice = 1;
	if (prev != (u8)(s8)menu_choice)
		fn_80035204(0x1f, -1, -1, -1);
	TEXT_ROW_X(0) = MEM16(PAUSE_X_TABLE + (u32)lang * 2u);
#ifndef BUST_NTSC_U
	TEXT_ROW_Y(0) = 0x58;
#else
	TEXT_ROW_Y(0) = 0x50;	/* NTSC: PAL 0x58 */
#endif
	text_font = 2;
	text_palette = 0;
	text_put_string(0, 0, (const char *)(uintptr_t)MEM32(PAUSE_STR_RETRY + (u32)lang * 4u));
	text_font = 2;
	text_palette = 0;
	TEXT_ROW_X(1) = MEM16(PAUSE_X2_TABLE + (u32)lang * 2u);
#ifndef BUST_NTSC_U
	TEXT_ROW_Y(1) = 0x6c;
#else
	TEXT_ROW_Y(1) = 0x64;	/* NTSC: PAL 0x6c */
#endif
	text_put_string(0, 1, (const char *)(uintptr_t)MEM32(PAUSE_STR_QUIT + (u32)lang * 4u));

	color[0] = 0;
	color[1] = 0;
	color[2] = 0xff;
	color[3] = 0;
	if (ok) {
#ifndef BUST_NTSC_U
		rect[1] = (s8)menu_choice * 0x14 + 0x55;
#else
		rect[1] = (s8)menu_choice * 0x14 + 0x4d;	/* NTSC: PAL 0x55 */
#endif
		rect[0] = MEM16(PAUSE_X_TABLE + (u32)lang * 2u) - 4;
		rect[3] = 0xf;
		rect[2] = MEM16(PAUSE_W_TABLE + (u32)lang * 2u) + 8;
		tile_draw(rect, color, (u32 *)(uintptr_t)ot_head);
		rect[0] = MEM16(PAUSE_X_TABLE + (u32)lang * 2u) - 8;
		rect[3] = 0x32;
		rect[2] = MEM16(PAUSE_W_TABLE + (u32)lang * 2u) + 0x10;
	} else {
		if (lang == 0 || lang == 3) {
			hl_x = 0xab;
			hl_w = 0xab;
		} else {
			hl_x = MEM16(PAUSE_X_TABLE + (u32)lang * 2u) - 4;
			hl_w = MEM16(PAUSE_W_TABLE + (u32)lang * 2u) + 8;
		}
#ifndef BUST_NTSC_U
		/* the no-pad picture: kyotu_tim_tbl entry 5 (controll.tim) whole, centred on x 0x100 at y 0x82 (a SPRT built in place:
		 * 0x8004fcc0, then 0x8004fd40 for its tpage; u, v, w, h, clut and tpage are the entry's, filled by the loader) */
		hud_sprite(0x100 - TEX_W(5) / 2, 0x82, TEX_U(5), TEX_V(5), TEX_W(5), TEX_H(5), TEX_CLUT(5), TEX_TPAGE(5), 0, 0x80);
		rect[1] = (s8)menu_choice * 0x14 + 0x55;
#else
		hud_sprite(0x100 - TEX_W(5) / 2, 0x7a, TEX_U(5), TEX_V(5), TEX_W(5), TEX_H(5), TEX_CLUT(5), TEX_TPAGE(5), 0, 0x80);	/* NTSC: PAL 0x82 */
		rect[1] = (s8)menu_choice * 0x14 + 0x4d;	/* NTSC: PAL 0x55 */
#endif
		rect[3] = 0xf;
		rect[0] = hl_x;
		rect[2] = hl_w;
		tile_draw(rect, color, (u32 *)(uintptr_t)ot_head);
		if (lang == 0 || lang == 3) {
			rect[0] = 0xa6;
			rect[2] = 0xb4;
		} else {
			rect[0] = MEM16(PAUSE_X_TABLE + (u32)lang * 2u) - 8;
			rect[2] = MEM16(PAUSE_W_TABLE + (u32)lang * 2u) + 0x10;
		}
		rect[3] = 0x50;
	}
	color[0] = 0xc4;
	color[1] = 0xc4;
	color[2] = 0xc4;
	color[3] = 2;
#ifndef BUST_NTSC_U
	rect[1] = 0x4e;
#else
	rect[1] = 0x46;	/* NTSC: PAL 0x4e */
#endif
	tile_draw(rect, color, (u32 *)(uintptr_t)ot_head);

	mode_step = mode_step + 1;
	if (mode_step > 0x1e && (bits & 0x840) != 0) {
		if (menu_choice == 0) {
			/* retry */
			fn_80034f84();
			fn_80035204(0x24, -1, -1, -1);
			beat_gate = beat_gate | BG_FLAG_800;
			fn_8003a07c();
			mode_substate = 0;
			mode_stage = 0;
			mode_step = 0;
		} else {
			/* quit to the menu mode */
			mode_substate = 0;
			mode_stage = 0;
			mode_step = 0;
			fn_80034e9c(1);
			fn_80035204(0x24, -1, -1, -1);
			clear_bg = 1;
			fn_8003557c(0, 0);
			cd_volume = tempo_byte_saved;
			fn_8003cb14(tempo_byte_saved);
			if (mode_index == MODE_TWO_PLAYER) {
				MEM8(0x800693cc) = 3;
				MEM32(0x800693c8) = 0xf;
			} else {
				MEM8(0x800693cc) = 5;
				MEM32(0x800693c8) = 5;
			}
			mode_index = MODE_MENU;
		}
	}
}
