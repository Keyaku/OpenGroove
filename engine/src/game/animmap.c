/* animmap.c — the move id to animation clip mapping.
 *
 * The tables are content (the content scripts' moves.lua, read from the EXE's dancer_cmd tables 0x80055884..; the clip
 * names are in .claude/docs/formats/Animations.md "Clip names"). Without content every lookup is -1. */
#include "animmap.h"

#include "../script/content.h"

static bust_moves_def const *moves(void)
{
	bust_content const *const c = bust_content_get();
	return c->loaded && c->moves.present ? &c->moves : NULL;
}

int bust_anim_clip_for_move(int const move_id)
{
	bust_moves_def const *const m = moves();
	if (!m) {
		return -1;
	}
	if (move_id >= 0 && move_id < 36) {
		return m->command[move_id];
	}
	/* the solos: the id's decade is the set (50 / 60 / 70), its unit the length (0..2) */
	if (move_id >= 50 && move_id < 80 && move_id % 10 < 3) {
		return m->solo[(move_id / 10 - 5) * 3 + move_id % 10];
	}
	return -1;
}

int bust_anim_clip_for_state(int const state_id)
{
	bust_moves_def const *const m = moves();
	if (!m || state_id < 100 || state_id >= 180) {
		return -1;
	}
	u8 const c = m->state[state_id - 100];
	return c == 0xff ? -1 : c;
}

int bust_anim_clip_for_id(int const id)
{
	int clip = bust_anim_clip_for_move(id);
	if (clip >= 0) {
		return clip;
	}
	return bust_anim_clip_for_state(id);
}

int bust_anim_clip_in_context(int const id, int const current_clip)
{
	bust_moves_def const *const m = moves();
	int clip = bust_anim_clip_for_id(id);
	if (!m || clip < 0 || id < 0 || id >= 0x24) {
		return clip;
	}
	for (int r = 0; r < 15; r++) {
		if (clip == m->alt[r][0] && (current_clip == m->alt[r][2] || current_clip == m->alt[r][3])) {
			clip = m->alt[r][1];
		}
	}
	return clip;
}

int bust_anim_pair_first(int const id)
{
	bust_moves_def const *const m = moves();
	if (!m || id < 200 || id > 299) {
		return -1;
	}
	int const idx = (id + 0x38) & 0xff;
	return idx < 8 && m->pair_a[idx] != 255 ? m->pair_a[idx] : -1;
}

int bust_anim_pair_second(int const id)
{
	bust_moves_def const *const m = moves();
	if (!m || id < 200 || id > 299) {
		return -1;
	}
	int const idx = (id + 0x38) & 0xff;
	return idx < 8 && m->pair_b[idx] != 255 ? m->pair_b[idx] : -1;
}
