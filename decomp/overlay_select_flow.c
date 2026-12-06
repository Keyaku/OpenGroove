/*
 * overlay_select_flow.c - dancer / stage select overlays: SELECT.DBI (modes 11-12) and SELECT2P.DBI (modes 15-16).
 *
 * Both are installed at 0x8009cca8 by mode 31; the addresses below are overlay-local (SELECT@ / SELECT2P@ rows of
 * decomp/symbols/overlay_select.tsv).  Rendering, the cursor-sweep animations and the sfx banks are not reconstructed.
 * See .claude/docs/decomp/overlay_select.md and .claude/docs/mechanics/FrontEnd.md.
 */
#include "psx.h"

#define mode_index        MEMS32(0x800674ec)
#define scene_kind        MEM16(0x800615b8)
#define scene_next_mode   MEMS32(0x800693c8)
#define scene_overlay     MEMS32(0x800693cc)
#define xa_channel        MEMS16(0x80097abc)
#define active_player     (*(volatile s8 *)(uintptr_t)0x80068782)
#define moveset_index(p)  MEMS32(0x80068770 + 4 * (p))
#define alt_costume(p)    MEM8(0x80068754 + (p))
#define stage_id          MEMS16(0x80068752)
#define PAD_HELD(p)       MEM16(0x800687e8 + 8 * (p))
#define PAD_EDGE(p)       MEM16(0x800687ea + 8 * (p))
#define record_flag_a     MEM8(0x80051c14)
#define record_flag_b     MEM8(0x80051c15)
#define record_unlock_5   MEM8(0x80051c16)
#define record_unlock_3   MEM8(0x80051c17)
#define record_cleared(i) MEM8(0x80051c18 + (i))

extern s32 sfx_play(u32 id, s32 a, s32 b, s32 c);

/* ======================================================================================================== */
/* SELECT.DBI: 1P dancer select (scene_kind 1 story, 3 practice, 4 dance view).                              */

/* 0x800a5628: list slot -> dancer id. */
static const u8 select_slot_to_dancer[14] = { 0, 2, 1, 3, 4, 5, 8, 6, 9, 7, 10, 11, 12, 13 };

static s16 sel_cursor;           /* 0x801ca808 */
static u16 sel_mask;             /* 0x801ca854 */
static u16 sel_confirm_mask;     /* 0x801ca856: slots that may be confirmed (= sel_mask, or the cleared dancers for kind 4) */
static u8 sel_phase;             /* 0x801ca86d: 0 choosing, 1 confirmed, 2 Start+Select cancel, 3 voice ended */

/* 0x8009ced4 mode 11 init: loads dfs1\SELECT_<lang>.BPE (string table 0x800a55cc), XA channel 0xc, or 0x1f + 2*language
 * for scene_kind 1 (the "choose your dancer" voice), then builds the selectable mask. */
void select_mode11_init(void)
{
	int i;

	sel_cursor = 0;
	sel_phase = 0;
	alt_costume(0) = alt_costume(1) = 0;
	/* the screen's player order: this player is first, the other one second (0x801ca866) */
	sel_mask = 0x3ff | (u16)record_flag_a << 10 | (u16)record_flag_b << 11 |
		   (u16)record_unlock_5 << 12 | (u16)record_unlock_3 << 13;
	sel_confirm_mask = sel_mask;
	if (scene_kind == 4) {                  /* dance view: only dancers already cleared can be confirmed */
		sel_confirm_mask = 0;
		for (i = 0; i < 14; i++)
			sel_confirm_mask |= (u16)record_cleared(select_slot_to_dancer[i]) << i;   /* table 0x800a55bc */
	}
	mode_index = 0xc;
}

/* 0x800a18e4: Up/Down move the cursor over the 14 slots, wrapping mod 14; slots 10..13 are skipped while their mask
 * bit is clear.  Auto repeat after 20 ticks then every 10 (per-player timers 0x801ca858). */
static void sel_move(int dir)
{
	int n = 14;

	do {
		sel_cursor = (s16)((sel_cursor + dir + n) % n);
	} while (sel_cursor > 9 && !((sel_mask >> sel_cursor) & 1));
	sfx_play(0x101, -1, -1, -1);
}

void select_cursor(void)
{
	if (PAD_EDGE(active_player) & 0x1000)
		sel_move(-1);
	if (PAD_EDGE(active_player) & 0x4000)
		sel_move(1);
}

/* 0x8009e738: Start/Cross on a selectable slot confirms (0x801ca856: kind 4 needs the dancer's cleared byte).  Select held at the
 * moment of confirming picks costume B.  The chosen id is written by 0x8009fe64. */
void select_confirm(void)
{
	u16 e = PAD_EDGE(active_player);
	u16 h = PAD_HELD(active_player);

	if (sel_phase == 0 && (e & 0x840) && ((sel_confirm_mask >> sel_cursor) & 1)) {
		sfx_play(0x100, -1, -1, -1);
		if ((e | h) & 0x100)
			alt_costume(active_player) = 1;
		sel_phase = 1;
	}
}

/* 0x8009fe64: moveset_index[active_player] = slot_to_dancer[cursor]. */
void select_commit(void)
{
	moveset_index(active_player) = (s8)select_slot_to_dancer[sel_cursor];
}

/* 0x8009fed0: after the confirm voice: kind 2 -> mode 17 (never reached from here), 1 -> mode 13, 4 -> mode 23 with
 * overlay 1 (VIEW), otherwise (3) mode 21.  Overlay 0 (GAME) except kind 4. */
void select_exit(void)
{
	if (xa_channel != -1)
		return;
	mode_index = 0x1f;
	if (scene_kind == 2) {
		scene_overlay = 0; scene_next_mode = 0x11;
	} else if (scene_kind == 1) {
		scene_overlay = 0; scene_next_mode = 0xd;
	} else if (scene_kind == 4) {
		scene_overlay = 1; scene_next_mode = 0x17;
	} else {
		scene_overlay = 0; scene_next_mode = 0x15;
	}
}

/* 0x8009ffa8: Start+Select cancel (phase 2) returns to the main menu (mode 9), the idle voice ending returns to the
 * title (mode 5); both reload ADVER (overlay 5). */
void select_back(void)
{
	if (xa_channel != -1)
		return;
	scene_next_mode = (sel_phase == 2) ? 9 : 5;
	scene_overlay = 5;
	mode_index = 0x1f;
}

/* ======================================================================================================== */
/* SELECT2P.DBI: versus select, both dancers and the stage on one screen (scene_kind 2; also used for 1P rematch). */

static const u8 s2p_id_to_pos[14]   = { 0, 2, 1, 3, 4, 5, 7, 9, 6, 8, 10, 11, 12, 13 };
static const u8 s2p_pos_to_cell[14] = { 1, 2, 3, 4, 5, 8, 9, 10, 11, 12, 0, 6, 7, 13 };
static const u8 s2p_cell_to_dancer[14] = { 10, 0, 2, 1, 3, 4, 11, 12, 5, 8, 6, 9, 7, 13 };
static const u8 s2p_pos_to_stage[12] = { 0, 2, 1, 3, 4, 5, 8, 6, 9, 7, 10, 11 };

static s8 s2p_phase[2];          /* 0x800a3508: 0 picking a dancer, 1 dancer locked, 2 ready */
static u8 s2p_cell[2];           /* 0x800a350a */
static u8 s2p_stage_pos;         /* 0x800a3511 */
static u16 s2p_cell_mask;        /* 0x800a34ee */
static u16 s2p_stage_mask;       /* 0x800a34f0 */

/* 0x8009ce2c mode 15 init: the cursors start on the previous selection (moveset_index[0..1], stage_id). */
void select2p_mode15_init(void)
{
	s2p_cell[0] = s2p_pos_to_cell[s2p_id_to_pos[moveset_index(0)]];
	s2p_cell[1] = s2p_pos_to_cell[s2p_id_to_pos[moveset_index(1)]];
	s2p_stage_pos = s2p_id_to_pos[stage_id];
	s2p_phase[0] = s2p_phase[1] = 0;
	/* bit n = grid cell n selectable */
	s2p_cell_mask = record_flag_a | 0x1f3e | (u16)record_flag_b << 6 | (u16)record_unlock_5 << 7 |
			(u16)record_unlock_3 << 13;
	s2p_stage_mask = 0x3ff | (u16)record_flag_a << 10;
	mode_index = 0x10;
}

/* 0x800a2780 / 0x800a27e8: Up -7, Down +7 (mod 14) on the 2 x 7 grid; a locked target cell leaves the cursor
 * unchanged.  0x800a284c / 0x800a28e0: Left / Right +-1 with the same lock rule. */
static void s2p_step(int p, int delta)
{
	u8 old = s2p_cell[p];
	u8 now = (u8)((old + delta + 14) % 14);

	if ((s2p_cell_mask >> now) & 1)
		s2p_cell[p] = now;
	sfx_play(0x101, -1, -1, -1);
}

/* 0x800a2258 per player: Start/Cross on a selectable cell advances the phase 0 -> 1 (-> 2 when the other player is
 * already locked); phase 2 + Start/Cross on a selectable stage cell chooses the stage; Triangle (0x10) steps back. */
void select2p_phase(int p)
{
	u16 e = PAD_EDGE(p);

	if ((e & 0x840) && ((s2p_cell_mask >> s2p_cell[p]) & 1)) {
		s2p_phase[p]++;
		if (s2p_phase[p] == 1) {
			sfx_play(0x100, -1, -1, -1);
			if (s2p_phase[p ^ 1] > 0)
				s2p_phase[p] = 2;
			/* Select held with both on the same dancer: second player gets costume B (alt_costume) */
		} else if (s2p_phase[p] == 2) {
			if (!((s2p_stage_mask >> s2p_stage_pos) & 1))
				s2p_phase[p]--;
			else
				sfx_play(0x100, -1, -1, -1);
		} else {
			s2p_phase[p] = 2;
		}
	} else if (e & 0x10) {
		s2p_phase[p]--;
		if (s2p_phase[p] < 0)
			s2p_phase[p] = 0;
		sfx_play(0x100, -1, -1, -1);
	}
}

/* 0x8009f5c4: when both phases are 2 and the voices ended: write the choice and leave. */
void select2p_exit(void)
{
	if (xa_channel != -1)
		return;
	moveset_index(0) = (s8)s2p_cell_to_dancer[s2p_cell[0]];
	moveset_index(1) = (s8)s2p_cell_to_dancer[s2p_cell[1]];
	stage_id = (s8)s2p_pos_to_stage[s2p_stage_pos];
	scene_overlay = 0;
	switch (scene_kind) {
	case 2: scene_next_mode = 0x11; break;
	case 3: scene_next_mode = 0x15; break;
	case 4: scene_overlay = 1; scene_next_mode = 0x17; break;
	default: scene_next_mode = 0xd; break;
	}
	mode_index = 0x1f;
}

/* 0x8009f768: Start+Select cancels to mode 9, the idle voice ending goes to mode 5; both through ADVER (overlay 5). */
void select2p_back(int cancelled)
{
	scene_next_mode = cancelled ? 9 : 5;
	scene_overlay = 5;
	mode_index = 0x1f;
}
