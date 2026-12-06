/*
 * b_8001be08_beat.c - battle beat clock and the small per-frame battle helpers
 * (0x8002171c-0x80021d04).
 *
 * The battle phase variable (mode_substate, 0x800674f0) selects which of the
 * phase handlers below the mode update calls each frame:
 *   0  battle_phase_open_music  0x80021954  start the song, wait for the CD
 *   1  battle_phase_wait_start  0x800219f0  wait until the music clock reaches the chart start tick
 *   2  beat_handler             0x80021a28  the beat/confirm clock (the song plays)
 *   3  battle_phase_song_end    0x80021d04  the song is over; waits for the music to go idle
 * Confidence notes are in .claude/docs/decomp/b_8001be08.md.
 */
#include "types.h"

/* ---- globals ---------------------------------------------------------- */
#define beat_gate           MEM32(0x8006875c)   /* BG_* bits */
#define beat_counter        MEMS16(0x80068498)  /* beats elapsed in the song (index into beat_times) */
#define beat_threshold      MEMS16(0x80068488)  /* next confirm beat; += 4 per confirm pulse (init 4) */
#define beat_countdown      MEMS16(0x80068740)  /* beats left in the current stream code */
#define beat_subtick        MEMS16(0x80068760)  /* "g2": ticks since the previous beat onset */
#define beat_total          MEMS16(0x800687da)  /* N: beats in the song (chart header hw[2]) */
#define beat_start_tick     MEMS16(0x80068756)  /* chart header hw[0]: music-clock tick at which beat 0 is due */
#define stream_cursor       MEM32(0x8006877c)   /* pointer to the last consumed stream code (s16 *) */
#define pad_scan_frames     ((volatile s8 *)(uintptr_t)0x800687a1)[0] /* frames of pad history a confirm looks back; also the late-window width (ticks) */
#define music_clock         MEMS32(0x80097ac0)  /* free-running 50 Hz tick counter */
#define mode_substate        MEMS32(0x800674f0)
#define stage_id            MEMS16(0x80068752)
#define alt_song_flag      MEM8(0x800615d4)    /* "alternate song" flag, +16 on the music channel */
#define xa_channel        MEMS16(0x80097abc)  /* -1 = the music driver is idle/ready */
#define xa_position_copy           MEM32(0x80097ac4)   /* music driver counter sampled at open (sector/position, inferred) */
#define xa_position           MEM32(0x80097ab8)   /* music driver counter compared against music_target */
#define music_target        MEM32(0x800684a8)   /* xa_position_copy captured when the song was opened */
#define music_hold          MEM32(0x8006849c)   /* 0 once the music clock may run; passed to fn_8003cc30 each frame */
#define score_word          ((volatile s32 *)(uintptr_t)0x80068798) /* [2] */
#define score_word2         ((volatile s32 *)(uintptr_t)0x80068790) /* [2] enthusiasm gauge */
#define beat_times          ((volatile s16 *)(uintptr_t)0x800684b0) /* per-song beat onset ticks */

/* ---- callees in other ranges ------------------------------------------- */
extern void player_reset(s32 p);                      /* 0x800221c8, b_8001be08_turn.c */
extern void fn_8003c8d4(s32 channel, s32 arg);        /* music opener (channel = stage id + 16*alt) */
extern void fn_80026828(s32 a, s32 b);                /* reaction cue (turn player leads) */
extern void fn_80026868(s32 a, s32 b);                /* reaction cue (turn player does not lead) */
extern void fn_8002613c(void);

/* 0x8002171c attack_promote - on a confirm pulse an attack queued by one player (PF_ATTACK_QUEUED)
 * lands on the other as PF_STEAL_PENDING, carrying the attacker's windup countdown and attack
 * parameter; on a stream-code edge the turn's lead picks a reaction cue. */
void attack_promote(void)
{
	if (beat_gate & BG_CONFIRM) {
		volatile PlayerState *p0 = PLAYER_STATE(0);
		volatile PlayerState *p1 = PLAYER_STATE(1);
		/* Both players' fields are snapshotted first, so the second transfer
		 * below uses the pre-transfer values. */
		u16 cd0 = p0->countdown, cd1 = p1->countdown;
		u16 ap0 = p0->attack_param, ap1 = p1->attack_param;

		if (p0->flags & PF_ATTACK_QUEUED) {
			p0->flags &= ~PF_ATTACK_QUEUED;
			p1->flags |= PF_STEAL_PENDING;
			p1->countdown = cd0;
			p1->attack_param = ap0;
		}
		/* p1's flags are re-read: a transfer into p1 above is visible here. */
		if (p1->flags & PF_ATTACK_QUEUED) {
			p1->flags &= ~PF_ATTACK_QUEUED;
			p0->flags |= PF_STEAL_PENDING;
			p0->countdown = cd1;
			p0->attack_param = ap1;
		}
	}
	if (beat_gate & BG_CODE_EDGE) {
		u32 turn = (beat_gate >> 2) & 3;
		if (turn != 0 && score_word[turn % 2] < score_word[turn - 1])
			fn_80026828(0x14, 0x14);	/* the turn's player leads strictly */
		else
			fn_80026868(0x14, 7);		/* free section, or tied/behind */
	}
}

/* 0x800218e8 steal_take(p) - if p has a steal pending, clear it and return 4/5 of p's gauge. */
static s32 steal_take(s32 p)
{
	volatile PlayerState *ps = PLAYER_STATE(p);
	if (!(ps->flags & PF_STEAL_PENDING))
		return 0;
	ps->flags &= ~PF_STEAL_PENDING;
	return (score_word2[p] << 2) / 5;
}

/* 0x80021858 steal_transfer - move the stolen gauge from the victim to the other player. */
void steal_transfer(void)
{
	s32 take0 = steal_take(0);
	s32 take1 = steal_take(1);
	if (take0 > 0) {
		score_word2[1] += take0;
		score_word2[0] -= take0;
	}
	if (take1 > 0) {
		score_word2[0] += take1;
		score_word2[1] -= take1;
	}
	fn_8002613c();
}

/* 0x80021954 battle_phase_open_music - open the stage's song, then wait for the driver. */
void battle_phase_open_music(void)
{
	if (xa_channel == -1) {
		s32 channel = stage_id;
		if (alt_song_flag != 0)
			channel += 0x10;
		fn_8003c8d4(channel, 0);
		music_target = xa_position_copy;
	} else if (music_target < xa_position) {	/* unsigned compare (sltu) */
		music_hold = 0;
		music_clock = 0;
		mode_substate++;
	}
}

/* 0x800219f0 battle_phase_wait_start - wait for the chart's first tick. */
void battle_phase_wait_start(void)
{
	if (!(music_clock < beat_start_tick))	/* signed */
		mode_substate++;
}

/*
 * 0x80021a28 beat_handler - the beat/confirm clock (mode_substate 2).  Every
 * path through the function reaches the sub-tick/late-window/confirm section.
 */
void beat_handler(void)
{
	u32 gate = beat_gate;

	if (gate & BG_STREAM_END) {
		/* stream over and the last confirm fired: leave phase 2 */
		mode_substate++;
		player_reset(0);
		player_reset(1);
		return;
	}

	if (music_clock < beat_times[beat_counter]) {
		/* no beat this frame: the one-frame beat/bar/code-edge pulses end */
		beat_gate = gate & ~(BG_BEAT | BG_BAR | BG_CODE_EDGE);
	} else {
		beat_gate = gate | BG_BEAT;
		beat_counter = beat_counter + 1;
		/* the decrement is the delay slot of the bne at 0x80021ac4: it runs on every beat */
		beat_countdown = beat_countdown - 1;
		if ((beat_counter & 3) == 0)
			beat_gate = gate | BG_BEAT | BG_BAR;	/* 0x11 */

		if (beat_countdown <= 0) {
			/* the stream code expired: consume the next one */
			s16 *cursor = (s16 *)(uintptr_t)stream_cursor;
			s16 next = cursor[1];
			if (next == -1) {
				beat_gate = (beat_gate | BG_CODE_EDGE) & ~BG_TURN_MASK;
				beat_countdown = beat_total - beat_counter;
			} else {
				s32 code;
				stream_cursor = (u32)(uintptr_t)(cursor + 1);
				beat_gate |= BG_CODE_EDGE;
				code = cursor[1];
				beat_countdown = code % 256;		/* low byte: beats to play */
				/* high byte (level 0..2) lands in the turn bits 2-3 */
				beat_gate = (beat_gate & ~BG_TURN_MASK) | ((code / 256) << 2);
			}
		}
	}

	/* sub-beat tick offset: ticks since the previous beat's scheduled onset */
	{
		s32 prev_onset = (beat_counter != 0) ? beat_times[beat_counter - 1] : 0;
		s32 thr_onset;
		beat_subtick = (s16)(music_clock - prev_onset);

		/* late-acceptance window: [onset(threshold-1)+5-w, onset(threshold-1)+5] where
		 * w = pad_scan_frames.  The upper edge is the instant the confirm pulse arms
		 * (subtick >= 5 on beat == threshold). */
		thr_onset = beat_times[beat_threshold - 1] + 5;
		if (thr_onset < music_clock || music_clock < thr_onset - pad_scan_frames)
			beat_gate &= ~BG_LATE_WINDOW;
		else
			beat_gate |= BG_LATE_WINDOW;
	}

	/* confirm pulse: every 4th beat, >= 5 ticks past the onset, once per threshold.
	 * threshold += 4 self-disarms it, so the bit lasts exactly one frame. */
	if ((beat_counter & 3) == 0 && beat_subtick >= 5 && beat_counter >= beat_threshold) {
		beat_threshold = beat_threshold + 4;
		beat_gate |= BG_CONFIRM;
	} else {
		beat_gate &= ~BG_CONFIRM;
	}

	if (!(beat_counter < beat_total) && (beat_gate & BG_CONFIRM))
		beat_gate |= BG_STREAM_END;
}

/* 0x80021d04 battle_phase_song_end - after the stream ends: drop the beat/confirm pulses,
 * flag 0x400 once the music driver is idle again. */
void battle_phase_song_end(void)
{
	beat_gate &= ~(BG_BEAT | BG_CONFIRM);
	if (xa_channel == -1)
		beat_gate |= BG_FLAG_400;
}
