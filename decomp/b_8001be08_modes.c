/*
 * b_8001be08_modes.c - battle game-mode handlers, 0x8001f15c-0x80021574
 * (SCES_013.13).
 *
 * The main loop (0x8001d964) calls mode_table[mode_index]() once per frame;
 * the table is 32 words at 0x80051c48.  An init handler sets mode_index to
 * the next slot (its update handler).  Slots implemented here:
 *
 *   13 mode13_init 0x8001f15c    14 mode13_update 0x8001f260
 *   17 mode17_init 0x8002142c    18 mode17_update 0x800214bc
 *
 * Every update handler is a three-stage machine on mode_stage (0x800674f4):
 * 0 = set the round up (loads, builders), 1 = run the round, 2 = tear down
 * and either re-enter stage 0 or leave for slot 0x1f.  Inside stage 1,
 * mode_substate (0x800674f0) is the sub-phase: 0 open the music, 1 wait for
 * the start tick, 2 play (beat handler), 3/4 dancer animations, 100 the end
 * sequence.
 *
 * Mode 13/14 is the one-human-versus-computer mode with an opponent chart
 * (row/cursor); mode 17/18 is the two-human mode (inferred, see
 * .claude/docs/decomp/b_8001be08.md).
 */
#include "types.h"

#define MEMS8(a) (*(volatile s8 *)(uintptr_t)(a))

/* ---- globals ----------------------------------------------------------- */
#define mode_index         MEMS32(0x800674ec) /* index into the mode table 0x80051c48 */
#define mode_substate       MEMS32(0x800674f0)
#define mode_stage         MEMS32(0x800674f4) /* 0 setup, 1 run, 2 teardown */
#define mode_step          MEMS32(0x800674f8) /* step inside stage 0 (load sequence) */
#define clock_mode         MEMS32(0x80067400) /* every battle init stores 2; reader fn_80044d60 (role not known) */
#define clear_bg      MEMS32(0x800615c8) /* stored 1 on every stage-2 exit; also read by the main loop */
#define scene_exit_kind    MEMS32(0x800693c8) /* code handed to the slot 0x1f scene */
#define scene_exit_arg     MEM8(0x800693cc)   /* second code, always 5 here */
#define music_flag         MEMS32(0x8006849c) /* argument of fn_8003cc30 each frame */
#define music_clock        MEM32(0x80097ac0)
#define frame_snapshot     MEM32(0x8006878c)  /* music_clock copied once per frame */

#define chart_row          MEM8(0x80068750)   /* row of the opponent chart 0x80054ce8 */
#define ai_level           MEM8(0x80068751)   /* AI aggression counter, read by 0x80020b50 */
#define stage_id           MEMS16(0x80068752) /* current opponent's id; also stage and song */
#define stage_id_byte      MEM8(0x80068752)
#define alt_costume        ((volatile u8 *)(uintptr_t)0x80068754) /* [2]: player wears costume B */
#define ai_level_saved     MEM8(0x80068758)   /* ai_level at the start of a round, for a retry */
#define beat_gate          MEM32(0x8006875c)
#define difficulty         MEMS8(0x80068762)  /* 0/1/2: selects the ai_level window */
#define chart_cursor       MEMS8(0x80068763)  /* 0..11 within a chart row */
#define score_tier         MEM8(0x8006876c)   /* 0 / 1 / 2 as the score crosses 15000 / 45000 */
#define round_flag_6d      MEM8(0x8006876d)   /* cleared by mode13_init; no reader in 0x8001be08-0x80022204 */
#define tempo_saved        MEM8(0x8006876e)   /* cd_volume copy taken at init, restored at exit */
#define moveset_index      ((volatile s32 *)(uintptr_t)0x80068770) /* [2] per-player character id */
#define active_player      MEMS8(0x80068782)
#define score_word         ((volatile s32 *)(uintptr_t)0x80068798) /* [2] */
#define pad_state          ((volatile u16 *)(uintptr_t)0x800687e8) /* 4 u16 per player: +0 held, +2 edge */
#define cd_volume         MEM8(0x80097a9a)

/* arguments of the character loader fn_8003af7c */
#define stage_pool MEM32(0x80097a74)
#define loader_stage_id         MEM8(0x80097a78)
#define p1_buffer     MEM32(0x80097a7c)
#define p2_buffer    MEM32(0x80097a80)
#define p1_selector       MEM8(0x80097a84)
#define p2_selector       MEM8(0x80097a85)

/* per-dancer handles written by the loader; dancer parts are 0x44 apart:
 * player 0 = parts 0,1 (0x80069400, 0x80069444), player 1 = parts 2,3 */
#define dancer_slots      ((volatile u32 *)(uintptr_t)0x800693e8) /* [4] */
#define DANCER_PART(i)     (0x80069400u + (u32)(i) * 0x44u)

/* data tables */
#define CHART_TABLE        ((volatile s8 *)(uintptr_t)0x80054ce8) /* 7 rows x 12 */
#define STAGE_VOLUME_TABLE  ((volatile u8 *)(uintptr_t)0x80054fc0) /* by stage_id; value passed twice to fn_8003557c */
#define CHART_COLS         12

/* clear/unlock record in the EXE's data segment (ASCII "BUST_A_GROOVE" at
 * 0x80051c04..0x80051c10, then these bytes) */
#define CLEAR_BASE         0x80051c04u
#define clear_flag_a       MEM8(CLEAR_BASE + 0x10)  /* 0x80051c14 */
#define clear_flag_b       MEM8(CLEAR_BASE + 0x11)  /* 0x80051c15 */
#define unlock_char5       MEM8(CLEAR_BASE + 0x12)  /* 0x80051c16 */
#define unlock_char3       MEM8(CLEAR_BASE + 0x13)  /* 0x80051c17 */
#define char_cleared       ((volatile u8 *)(uintptr_t)(CLEAR_BASE + 0x14)) /* [14]: 0x80051c18 */
#define CLEAR_CHAR_COUNT   14

/* ---- callees in other ranges ------------------------------------------- */
extern int  rand_(void);                        /* 0x80050250 */
extern void set_geom_screen_rt(void);           /* 0x800348a8 */
extern void dancer_state_machine(s32 player);   /* 0x8001fb10 */
extern void fn_8001980c(void);
extern void fn_8001d110(u32 src, u32 dst);
extern void fn_80018634(void);
extern void fn_80020890(s32 player);            /* per-player update, computer-controlled */
extern void fn_80021858(void);
extern void fn_80021954(void);                  /* mode_substate 0: open the music */
extern void fn_800219f0(void);                  /* mode_substate 1: wait for the start tick */
extern void fn_80021a28(void);                  /* mode_substate 2: beat handler */
extern void fn_80021d04(void);                  /* mode_substate 3 */
extern void fn_80021d40(s32 player);            /* per-player update, human-controlled */
extern void fn_8002171c(void);
extern void fn_800230e0(void);
extern void fn_80024530(s32 player);
extern void fn_800248c4(s32 player);
extern void fn_80025394(void);
extern void fn_800253d0(void);                  /* builds the beat-time table for stage_id */
extern void fn_8002571c(void);                  /* mode 18 stage 0 */
extern void fn_80025920(void);                  /* mode 18 stage 2 */
extern void fn_80025af4(void);
extern void fn_800259b4(void);
extern void fn_8002673c(void);
extern void fn_800268a8(void);
extern void fn_800308a4(u32 dancer, u32 handle);
extern void fn_80034a18(void);
extern void fn_80034e9c(s32 v);
extern void fn_80034f84(void);
extern void fn_80034fc8(void);
extern void fn_80035488(s32 a, s32 b, s32 c);
extern void fn_80037af8(void);
extern void fn_8003557c(s32 left, s32 right);
extern void fn_8003a07c(void);
extern s32  fn_8003af7c(s32 step);
extern void fn_8003cb14(u32 tempo);
extern void fn_8003cc30(s32 v);
extern void fn_8004cd94(s32 v);

static void mode13_run(void);
void chart_move_build(void);
static void mode13_exit(void);
static void mode_record_clear(void);
static int  all_chars_cleared(void);
static void mode13_skip_check(void);
static void mode17_run(void);

/*
 * 0x8001f15c mode13_init - slot 13.  Draws the opponent-chart row at
 * random and seeds the AI level from the difficulty.
 */
void mode13_init(void)
{
	s32 r;

	clock_mode = 2;
	round_flag_6d = 0;
	r = rand_();
	/* signed "r % 4" exactly as expanded: bias +3 when negative */
	chart_row = (u8)(r - (((r < 0 ? r + 3 : r) >> 2) << 2));
	chart_cursor = 0;

	switch (difficulty) {
	case 0:  ai_level = 0;    break;
	case 1:  ai_level = 0x14; break;
	case 2:  ai_level = 0x32; break;
	default: break;           /* other values leave ai_level as is */
	}
	fn_80035488(3, 0x7f, 0x7f);
	mode_substate = 0;
	mode_stage = 0;
	mode_step = 0;
	mode_index = 14;          /* next frame runs mode13_update */
	tempo_saved = cd_volume;
}

/* 0x8001f260 mode13_update - slot 14: per-frame dispatch on mode_stage. */
void mode13_update(void)
{
	fn_8003cc30(music_flag);
	fn_80034fc8();
	set_geom_screen_rt();
	fn_800268a8();
	frame_snapshot = music_clock;

	if (mode_stage == 1)
		mode13_run();
	else if (mode_stage == 0)
		chart_move_build();
	else if (mode_stage == 2)
		mode13_exit();
}

/*
 * 0x8001f318 mode13_run - stage 1, one frame of a round.  Latches the score
 * tier, clamps the AI level, runs the beat machinery by mode_substate, then
 * the two players and the HUD.
 */
static void mode13_run(void)
{
	s32 own = score_word[active_player];

	if (own >= 15000)
		score_tier = 1;
	if (own > 44999)          /* 0xafc7 */
		score_tier = 2;

	/* AI level window per difficulty; difficulty 0 only has an upper bound */
	switch (difficulty) {
	case 0:
		if (ai_level > 0x28)
			ai_level = 0x28;
		break;
	case 1:
		if (ai_level > 0x46)
			ai_level = 0x46;
		if (ai_level < 0x14)
			ai_level = 0x14;
		break;
	case 2:
		if (ai_level > 99)
			ai_level = 99;
		if (ai_level < 0x32)
			ai_level = 0x32;
		break;
	default:
		break;
	}

	switch (mode_substate) {   /* jump table 0x80010234; phase 4+ falls out */
	case 0: fn_80021954(); break;
	case 1: fn_800219f0(); break;
	case 2: fn_80021a28(); break;
	case 3: fn_80021d04(); break;
	default: break;
	}
	fn_80018634();
	fn_80037af8();

	if (mode_substate == 2) {
		/* playing: the active player is the human, the other the computer */
		fn_8002171c();
		fn_80021d40(active_player);
		fn_80020890((active_player + 1) % 2);
		fn_80021858();
		fn_800230e0();
	} else if (mode_substate < 3) {
		if (mode_substate < 0)
			return;
		fn_80024530(0);
		fn_80024530(1);
		if (MEMS16(0x800687ba) >= 2) /* player 0 countdown (PlayerState.countdown) */
			fn_800230e0();
	} else if (mode_substate < 5) {
		dancer_state_machine(0);
		dancer_state_machine(1);
		return;           /* no HUD tail in the dancer phases */
	} else {
		if (mode_substate == 100)
			fn_80025af4();
		return;
	}
	mode13_skip_check();
	fn_800259b4();
}

/*
 * 0x8001f5b4 chart_move_build - stage 0 of mode 13: pick the next opponent
 * from the chart, load both dancers, build the beat-time table.
 *
 * CHART_TABLE[row*12 + cursor] is the next OPPONENT's character id (rows
 * 0..3 are shuffles of the ids 0..10 ending in 11; rows 4..6 hold other
 * values and are never selected).  The id doubles as the stage id: each
 * dancer has their own stage and song.
 */
void chart_move_build(void)
{
	s32 p = active_player;
	s32 o = (p + 1) % 2;
	s32 mine;
	s32 opp;
	u8 ch;

	opp = (s32)(s16)(s8)CHART_TABLE[(s32)chart_cursor + (s32)(s8)chart_row * CHART_COLS];
	stage_id = (s16)opp;
	moveset_index[o] = opp;

	mine = moveset_index[p];
	if (mine == 0xc)          /* secret dancer 12 is matched as dancer 5 */
		mine = 5;
	/* same dancer on both sides: the opponent wears the other costume */
	if (mine == opp)
		alt_costume[o] = (u8)((alt_costume[p] + 1) & 1);
	else
		alt_costume[o] = 0;

	switch (mode_step) {
	case 0:
		fn_80025394();
		if (beat_gate & 0x800) {
			/* retry request: skip the loads, restore the AI level */
			beat_gate &= ~0x800u;
			ai_level = ai_level_saved;
			mode_step += 3;
			return;
		}
		ai_level_saved = ai_level;
		mode_step += 1;
		return;
	case 1:
		fn_80034a18();
		fn_8001d110(0x800d7f90, 0x800e2f90);
		ch = (u8)moveset_index[0];
		if (alt_costume[0] == 1)
			ch += 0x10;
		p1_selector = ch;
		ch = (u8)moveset_index[1];
		if (alt_costume[1] == 1)
			ch += 0x10;
		p2_selector = ch;
		p1_buffer = 0x800e2f90;
		p2_buffer = 0x8015d0c0;
		stage_pool = 0x8009ccb0;
		loader_stage_id = stage_id_byte;
		fn_8003af7c(0);
		mode_step += 1;
		return;
	case 2:
		if (fn_8003af7c(1) != 0)
			return;   /* still loading */
		mode_step += 1;
		return;
	case 3:
		fn_8001980c();
		fn_800308a4(DANCER_PART(0), dancer_slots[0]);
		fn_800308a4(DANCER_PART(2), dancer_slots[2]);
		fn_800308a4(DANCER_PART(1), dancer_slots[1]);
		fn_800308a4(DANCER_PART(3), dancer_slots[3]);
		fn_800253d0();
		fn_8003557c(STAGE_VOLUME_TABLE[stage_id], STAGE_VOLUME_TABLE[stage_id]);
		fn_8002673c();
		mode_stage = 1;
		mode_step = 0;
		return;
	default:
		return;
	}
}

/*
 * 0x8001f8b4 mode13_exit - stage 2: a round ended.  PF_AHEAD in the active
 * player's flags (set by the dancer state machine when a clip finishes while
 * that player's score is above, or tied with, the opponent's) means the
 * round was won: the chart cursor steps and the AI level is raised.  Twelve
 * steps clear the row.
 */
static void mode13_exit(void)
{
	fn_8004cd94(0);
	mode_substate = 0;
	mode_stage = 0;
	mode_step = 0;

	if (!(PLAYER_STATE(active_player)->flags & PF_AHEAD)) {
		/* not ahead */
		if (beat_gate & 0x800) {
			/* retry requested: forget the AI level and hand over */
			ai_level = 0;
			ai_level_saved = 0;
			fn_8003a07c();
			return;
		}
		fn_80034f84();
		fn_8003557c(0, 0);
		cd_volume = tempo_saved;
		fn_8003cb14(tempo_saved);
		fn_80034e9c(1);
		clear_bg = 1;
		scene_exit_kind = 5;
	} else {
		chart_cursor++;
		ai_level = (u8)(ai_level + score_word[active_player] / 15000);
		switch (chart_cursor) {   /* jump table 0x8001024c, indexed cursor-2 */
		case 2:  ai_level += 5; break;
		case 3:  ai_level -= 4; break;
		case 4:
		case 11: ai_level += 7; break;
		case 5:  ai_level -= 5; break;
		default: break;           /* 6..10 and anything else: no change */
		}
		fn_80034f84();
		fn_8003557c(0, 0);
		fn_80034e9c(1);
		clear_bg = 1;
		if (chart_cursor < CHART_COLS)
			return;           /* next opponent: stage 0 runs again */

		/* last opponent beaten: record the clear and leave */
		fn_80034f84();
		fn_8003557c(0, 0);
		cd_volume = tempo_saved;
		fn_8003cb14(tempo_saved);
		fn_80034e9c(1);
		clear_bg = 1;     /* stored in the jal's delay slot, before the callee runs */
		mode_record_clear();
		scene_exit_kind = 0x1b;
	}
	scene_exit_arg = 5;
	mode_index = 0x1f;
}

/*
 * 0x800212ac mode_record_clear - mark the active player's character as
 * cleared in the clear record, and advance the unlock flags.
 *
 * clear_flag_a/b are the first/second clear on a difficulty above easy;
 * once both are set, clearing as character 5 (resp. 3) sets unlock_char5
 * (resp. 3), which line up with the secret dancers 12 and 13 that the mode
 * init remaps to 5 and 3.
 */
static void mode_record_clear(void)
{
	s32 ch = moveset_index[active_player];

	char_cleared[ch] = 1;
	if ((u16)(clear_flag_a | (clear_flag_b << 8)) == 0x101) {
		if (ch == 5)
			unlock_char5 = 1;
		if (ch == 3)
			unlock_char3 = 1;
	} else if (difficulty > 0) {
		if (clear_flag_a == 0) {
			clear_flag_a = 1;
			return;
		}
		if (clear_flag_b == 0)
			clear_flag_b = 1;
	}
}

/* 0x80021350 all_chars_cleared - 1 when all 14 char_cleared bytes are 1. */
static int all_chars_cleared(void)
{
	s32 i;

	for (i = 0; i < CLEAR_CHAR_COUNT; i++)
		if (char_cleared[i] != 1)
			return 0;
	return 1;
}

/*
 * 0x80021390 mode13_skip_check - when the active player's pad shows held
 * bit 0 and edge bit 0x100 at once and every character is cleared, end the
 * round as a win: mode_stage = 2 and PF_AHEAD set.  Looks like a
 * secret skip (the buttons behind the pad bits are not decoded here).
 */
static void mode13_skip_check(void)
{
	volatile u16 *pad = &pad_state[active_player * 4];

	if ((pad[0] & 1) && (pad[1] & 0x100) && all_chars_cleared()) {
		mode_stage = 2;
		PLAYER_STATE(active_player)->flags |= PF_AHEAD;
	}
}

/*
 * 0x8002142c mode17_init - slot 17: two-human versus.  Unlike mode 13 it
 * keeps the stage chosen in the menu; secret ids 12 and 13 are remapped to
 * the dancers 5 and 3.
 */
void mode17_init(void)
{
	if (stage_id == 0xc)
		stage_id = 5;
	if (stage_id == 0xd)
		stage_id = 3;
	clock_mode = 2;
	mode_substate = 0;
	mode_stage = 0;
	mode_step = 0;
	tempo_saved = cd_volume;
	fn_80035488(3, 0x7f, 0x7f);
	mode_index = 0x12;        /* next frame runs mode17_update */
}

/* 0x800214bc mode17_update - slot 18. */
void mode17_update(void)
{
	fn_8003cc30(music_flag);
	fn_80034fc8();
	set_geom_screen_rt();
	fn_800268a8();
	frame_snapshot = music_clock;

	if (mode_stage == 1)
		mode17_run();
	else if (mode_stage == 0)
		fn_8002571c();
	else if (mode_stage == 2)
		fn_80025920();
}

/*
 * 0x80021574 mode17_run - stage 1 of the two-human mode.  Both players use
 * the human per-player update; the score tier follows the HIGHER of the two
 * scores (mode 13 follows the active player's).
 */
static void mode17_run(void)
{
	s32 hi;

	switch (mode_substate) {   /* jump table 0x80010408; phase 4+ falls out */
	case 0: fn_80021954(); break;
	case 1: fn_800219f0(); break;
	case 2: fn_80021a28(); break;
	case 3: fn_80021d04(); break;
	default: break;
	}

	hi = score_word[1];
	if (hi < score_word[0])
		hi = score_word[0];
	if (hi >= 15000)
		score_tier = 1;
	if (hi > 44999)
		score_tier = 2;

	fn_80018634();
	fn_80037af8();

	if (mode_substate == 2) {
		fn_8002171c();
		fn_80021d40(0);
		fn_80021d40(1);
		fn_80021858();
		fn_800230e0();
	} else if (mode_substate < 3) {
		if (mode_substate < 0)
			return;
		fn_80024530(0);
		fn_80024530(1);
		if (MEMS16(0x800687ba) >= 2)
			fn_800230e0();
	} else if (mode_substate < 5) {
		fn_800248c4(0);
		fn_800248c4(1);
	} else {
		if (mode_substate == 100)
			fn_80025af4();
		return;
	}
	fn_800259b4();
}
