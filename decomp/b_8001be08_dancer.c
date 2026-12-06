/*
 * b_8001be08_dancer.c - per-player dancer state machine (0x8001fb10).
 *
 * Range 0x8001be08-0x80022204, slice "dancer".  Verified against the
 * disassembly (REA procedure_assembly) and the real jump table at 0x80010274.
 */
#include "types.h"

/* ---- globals (EXE addresses) --------------------------------------------- */
#define beat_gate         MEM32(0x8006875c)   /* BG_* bits */
#define music_clock       MEMS32(0x80097ac0)  /* tick counter (+1 per vblank, 0x8001dda8) */
#define score_word(p)     MEMS32(0x80068798u + (u32)(p) * 4u)  /* s32[2] score per player */
#define active_player     (*(volatile s8 *)(uintptr_t)0x80068782) /* turn / AI selector byte */
#define mode_stage        MEMS32(0x800674f4)  /* 0 setup, 1 run, 2 teardown */
#define mode_step         MEMS32(0x800674f8)  /* per-mode step / frame counter */
#define tempo_byte_saved  MEM8(0x8006876e)    /* copy of 0x80097a9a taken at mode init */
#define cd_volume        MEM8(0x80097a9a)    /* per-stage tempo/pitch byte (Timing.md) */
#define music_pump_on     MEMS32(0x8006849c)  /* passed to 0x8003cc30 each frame (XA pump enable) */
#define xa_pos_at_open    MEM32(0x800684a8)   /* snapshot of xa_position_copy taken when the finale channel opens */
#define xa_position_copy        MEM32(0x80097ac4)   /* XA stream position/sector counter (inferred) */
#define xa_position      MEM32(0x80097ab8)   /* XA position at which playback is considered started (inferred) */
#define xa_channel     MEMS16(0x80097abc)  /* channel published by the music opener 0x8003c8d4; -1 = none/ended */
#define reaction_fx_word  MEM16(0x80077650)   /* 0xffff = the reaction effect finished */
#define intro_seen(p)     MEM8(0x80068478u + (u32)(p)) /* u8[2], state 0xc..0xd intro staggering flag */
#define pad_edge_flags(p) MEM16(0x800687e8u + (u32)(p) * 8u + 2u) /* pad edge array stride 8, +2 halfword */

/* Pad edge word (+2) bits tested here.  Probably abstract action bits, not raw pad. */
enum {
	PADE_SKIP  = 0x0040, /* fast-forward the continue countdown / leave finale idle */
	PADE_QUIT  = 0x0800  /* abort to teardown, sets beat_gate 0x800 (mode 13 treats it as quit) */
};

#define DANCER(p) ((void *)(uintptr_t)(0x80069400u + (u32)(p) * 0x88u)) /* dancer struct, stride 0x88 */

/* Mask arguments of dancer_cmd seen in this function.  Semantics of the mask
 * are in the dancer module (0x80030160); only the literal values matter here. */
enum {
	DC_MASK_NORMAL = 0x1000,
	DC_MASK_HOLD   = 0x100,
	DC_MASK_CHEER  = 0x200,
#ifndef BUST_NTSC_U
	DC_MASK_FINALE = 0x2e9   /* passed as the duration (the fifth argument), not a mask */
#else
	DC_MASK_FINALE = 0x37f   /* passed as the duration (the fifth argument), not a mask; NTSC 895 (PAL 0x2e9, 745) */
#endif
};

/* Dancer state numbers kept in PlayerState.chain_state (+8).  That halfword is
 * a UNION: in the battle phase it is the combo chain's last scored code
 * (0x800229cc, 0x80020818 milestone), here it is the dancer state machine's state. */
typedef enum DancerState {
	DS_TURN_DANCE      = 0,    /* performing the move; at clip end compare scores */
	DS_REACT_START     = 1,    /* wait the gate/effect, then start the win/lose reaction clip */
	DS_REACT_PLAY      = 2,    /* reaction clip playing; at its end choose next state */
	DS_REACT_HOLD      = 3,    /* hold for 60 frames then tear the mode down */
	DS_FINALE_WAIT     = 0xa,  /* wait for the music to end, then play a cue */
	DS_FINALE_OPEN     = 0xb,  /* open the finale song (channel 0xe), rescale tempo byte */
	DS_FINALE_SYNC     = 0xc,  /* wait for the XA stream to start, reset music_clock */
	DS_FINALE_ENTER    = 0xd,  /* after clock > 0x5c start the cheer clip (0xa0/0xa1) */
	DS_FINALE_DANCE    = 0xe,  /* cheer clip until its end */
	DS_FINALE_IDLE     = 0xf,  /* idle until the song ends or the skip bit */
	DS_COUNT_START     = 0x14, /* start of the 499-frame countdown */
	DS_COUNT_RUN       = 0x15, /* countdown running */
	DS_COUNT_END       = 0x16, /* 100-frame tail then teardown */
	DS_DONE            = 100   /* sentinel written to the other player by 0xd; no handler */
} DancerState;

/* ---- callees in other ranges --------------------------------------------- */
extern u32  clip_advance(void *dancer);                                    /* 0x800300d0; bit 0 = clip finished */
extern void dancer_cmd(void *dancer, s32 start, s32 clip, u32 mask, s32 tick_off); /* 0x80030160 */
extern s32  rand_(void);                                                   /* 0x80050250 */
extern void fn_8001e9dc(void);                                             /* clear the text layer */
extern void fn_80026660(void);
extern void fn_80026868(s32 a, s32 b);
extern void fn_800267ec(s32 a, s32 b, s32 c);
extern void fn_80026e08(void);
extern void fn_80026f78(void);
extern void fn_80027474(s32 n);
extern void fn_80027794(s32 player);
extern void fn_80026bdc(s32 player);
extern void fn_80035060(s32 a, s32 b, s32 c, s32 d, s32 e);
extern void fn_80035204(s32 a, s32 b, s32 c, s32 d);
extern void fn_8003c8d4(s32 channel, s32 flag);                            /* music opener */
extern void fn_8003ca3c(void);
extern void fn_8003cb14(u32 tempo);
extern void fn_8003cc0c(s32 a);

/* Reaction clip pick shared by states 1 (both branches). */
static s32 react_clip(u16 flags)
{
	if (flags & PF_AHEAD)
		return 0x8c + rand_() % 3;
	return 0x96 + rand_() % 2;
}

/* 0x8001fb10 dancer_state_machine - per-frame dancer state machine of player p
 * (called for p = 0, 1 from the battle updaters while mode_substate is 3 or 4).
 * Jump table 0x80010274, 101 entries: states 0-3, 0xa-0xf, 0x14-0x16 have
 * handlers; every other state (4-9, 0x10-0x13, 0x17-0x64) returns at once. */
void dancer_state_machine(s32 p)
{
	volatile PlayerState *ps = PLAYER_STATE(p);
	volatile PlayerState *other = PLAYER_STATE((p + 1) % 2);
	void *dancer = DANCER(p);
	u32 finished;
	u16 flags;
	s32 clip;

	switch (ps->chain_state) {
	case DS_TURN_DANCE:
		fn_8001e9dc();
		finished = clip_advance(dancer);
		if (finished & 1) {
			/* clip ended: whoever is ahead on score gets PF_AHEAD */
			if (score_word((p + 1) % 2) < score_word(p))
				ps->flags |= PF_AHEAD;
			/* a tie flags the player AFTER the active one, not the active one */
			if (score_word(p) == score_word((p + 1) % 2))
				PLAYER_STATE((active_player + 1) % 2)->flags |= PF_AHEAD;
			if (p == active_player) {
				ps->flags |= PF_TURN_DANCER;
				/* 5-argument call: the fifth (stack) argument is -1 */
				fn_80035060(0x17, (ps->flags & PF_AHEAD) ? 0x11 : 0x12, -1, -1, -1);
			}
			ps->countdown = 0;
			dancer_cmd(dancer, 1, 0x6a, DC_MASK_NORMAL, (s32)0xf8000000);
			ps->chain_state++;
			return;
		}
		if (ps->flags & PF_HOLD_CLIP)
			dancer_cmd(dancer, 0, 0, DC_MASK_HOLD, 0);
		else
			dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
		return;

	case DS_REACT_START:
		flags = ps->flags;
		ps->flags = flags & ~PF_HOLD_CLIP;
		if (flags & PF_TURN_DANCER) {
			if (flags & PF_AHEAD)
				fn_80027794(p);
			else
				fn_80026f78();
			if (reaction_fx_word == 0xffff) {
				/* the 0xf8000000 tick offset is the same literal as in state 0 */
				if (ps->flags & PF_AHEAD) {
					clip = 0x8c + rand_() % 3;
					dancer_cmd(dancer, 1, clip, DC_MASK_NORMAL, (s32)0xf8000000);
					fn_800267ec(100, 0x55, 0x14);
				} else {
					clip = 0x96 + rand_() % 2;
					dancer_cmd(dancer, 1, clip, DC_MASK_NORMAL, (s32)0xf8000000);
					fn_80026868(0x32, 7);
				}
				beat_gate |= BG_FLAG_100;
				fn_8003cc0c(0x32);
				ps->chain_state++;
				return;
			}
		} else if (beat_gate & BG_FLAG_100) {
			/* the off-turn dancer reacts once the turn dancer raised the bit */
			clip = react_clip(flags);
			dancer_cmd(dancer, 1, clip, DC_MASK_NORMAL, (s32)0xf8000000);
			ps->chain_state++;
			return;
		}
		dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
		return;

	case DS_REACT_PLAY:
		if (ps->flags & PF_TURN_DANCER) {
			if (ps->flags & PF_AHEAD)
				fn_80027794(p);
			else
				fn_80026f78();
			finished = clip_advance(dancer);
			if (finished & 1) {
				/* >= 50000 points, level 6 and ahead: go to the finale */
				if (score_word(p) > 49999 && ps->level >= 6 && (ps->flags & PF_AHEAD)) {
					fn_8003ca3c();
					ps->chain_state = DS_FINALE_WAIT;
					beat_gate = (beat_gate & ~BG_FLAG_100) | BG_FLAG_200;
				} else {
					mode_step = 0;
					if (ps->flags & PF_AHEAD) {
						ps->chain_state++;
						fn_80026868(0x32, 0);
					} else {
						ps->chain_state = DS_COUNT_START;
					}
				}
			}
		}
		dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
		return;

	case DS_REACT_HOLD:
		fn_80027794(p);
		mode_step++;
		if (mode_step >= 0x3c) {
			mode_step = 0;
			mode_stage = 2;
			beat_gate &= ~BG_FLAG_100;
		}
		dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
		return;

	case DS_FINALE_WAIT:
		fn_8001e9dc();
		dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
		if (xa_channel == -1) {
			fn_80026868(0x32, 0x14);
			ps->chain_state++;
		}
		fn_80026660();
		return;

	case DS_FINALE_OPEN:
		dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
		/* 155/127 via the signed reciprocal 0x81020409; the byte is unsigned so
		 * this is an ordinary divide */
		cd_volume = (u8)(((u32)tempo_byte_saved * 0x9b) / 0x7f);
		fn_8003cb14(cd_volume);
		fn_8003c8d4(0xe, 0);
		music_pump_on = 1;
		xa_pos_at_open = xa_position_copy;
		ps->chain_state++;
		fn_80026660();
		return;

	case DS_FINALE_SYNC:
		dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
		if (xa_pos_at_open < xa_position) { /* unsigned compare (sltu) */
			music_pump_on = 0;
			music_clock = 0;
			intro_seen(p) = 0;
			ps->chain_state++;
		}
		fn_80026660();
		return;

	case DS_FINALE_ENTER:
#ifndef BUST_NTSC_U
		if (music_clock >= 0x5d) {
#else
		if (music_clock >= 0x71) {	/* NTSC 113 (PAL 0x5d, 93) */
#endif
			/* Player 1 only acts once intro_seen[1] is set; player 0 always.
			 * Either way the OTHER player is parked in DS_DONE (odd but faithful:
			 * player 0 therefore always parks player 1 first). */
			if (p == 0 || intro_seen(p) != 0) {
				intro_seen(p) = 0;
				clip = 0xa0 + rand_() % 2;
				dancer_cmd(dancer, 1, clip, DC_MASK_NORMAL, DC_MASK_FINALE);
				ps->chain_state++;
			} else {
				intro_seen(p) = 1;
				dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
			}
			other->chain_state = DS_DONE;
		} else {
			dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
		}
		fn_80026660();
		return;

	case DS_FINALE_DANCE:
#ifndef BUST_NTSC_U
		if (music_clock < 0x9a)
#else
		if (music_clock < 0xae)	/* NTSC 174 (PAL 0x9a, 154) */
#endif
			fn_80026660();
		finished = clip_advance(dancer);
		if (finished & 1) {
			fn_8003cc0c(0x50);
			fn_800267ec(0x50, 0x55, 7);
			ps->chain_state++;
		}
		dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
		if (pad_edge_flags(active_player) & PADE_SKIP)
			mode_stage = 2;
		return;

	case DS_FINALE_IDLE:
		dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
		if (xa_channel == -1)
			mode_stage = 2;
		if (pad_edge_flags(active_player) & PADE_SKIP)
			mode_stage = 2;
		return;

	case DS_COUNT_START:
		dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
		fn_8001e9dc();
		mode_step = 499;
		ps->chain_state++;
		return;

	case DS_COUNT_RUN:
		dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
		fn_80027474(mode_step / 50);
		mode_step--;
		if (mode_step % 50 == 0)
			fn_80035204(0xe, -1, -1, -1);
		if ((mode_step - 0x19) % 100 == 0)
			fn_80026bdc(p);
		if (pad_edge_flags(active_player) & PADE_SKIP)
			mode_step -= 0x32;
		if (pad_edge_flags(active_player) & PADE_QUIT) {
			mode_stage = 2;
			beat_gate |= BG_FLAG_800;
		}
		if (mode_step < 0) {
			mode_step = 100;
			ps->chain_state++;
		}
		return;

	case DS_COUNT_END:
		dancer_cmd(dancer, 0, 0, DC_MASK_NORMAL, 0);
		fn_80026e08();
		mode_step--;
		if (mode_step < 0) {
			mode_stage = 2;
			fn_8003ca3c();
		}
		return;

	default:
		return;
	}
}
