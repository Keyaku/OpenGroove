/* matcher.c — the pad history ring and the move matcher. */
#include "matcher.h"

#include <string.h>

u16 bust_pad_to_psx(u32 const b)
{
	u16 w = 0;
	if (b & BUST_PAD_UP) {
		w |= BUST_PSX_UP;
	}
	if (b & BUST_PAD_DOWN) {
		w |= BUST_PSX_DOWN;
	}
	if (b & BUST_PAD_LEFT) {
		w |= BUST_PSX_LEFT;
	}
	if (b & BUST_PAD_RIGHT) {
		w |= BUST_PSX_RIGHT;
	}
	if (b & BUST_PAD_START) {
		w |= BUST_PSX_START;
	}
	if (b & BUST_PAD_TRIANGLE) {
		w |= BUST_PSX_TRIANGLE;
	}
	if (b & BUST_PAD_CIRCLE) {
		w |= BUST_PSX_CIRCLE;
	}
	if (b & BUST_PAD_CROSS) {
		w |= BUST_PSX_CROSS;
	}
	if (b & BUST_PAD_SQUARE) {
		w |= BUST_PSX_SQUARE;
	}
	if (b & BUST_PAD_L2) {
		w |= BUST_PSX_L2;
	}
	if (b & BUST_PAD_SELECT) {
		w |= BUST_PSX_SELECT;
	}
	return w;
}

void bust_pad_history_init(bust_pad_history *const h)
{
	memset(h, 0, sizeof(*h));
}

void bust_pad_push(bust_pad_history *const h, u16 const held)
{
	u16 const changed = (u16)(held ^ h->prev);
	h->cursor++;
	if (h->cursor >= BUST_PAD_RING_LEN) {
		h->cursor = 0;
	}
	bust_pad_entry *const e = &h->ring[h->cursor];
	e->held = held;
	e->rise = (u16)(held & changed);
	e->fall = (u16)(h->prev & changed);
	h->prev = held;
}

int bust_match_progress(bust_pad_history const *const h, bust_steps const *s, int frames)
{
	if (frames > BUST_PAD_RING_LEN) {
		frames = BUST_PAD_RING_LEN;
	}
	if (frames <= 0) {
		return 0;
	}
	int idx = (h->cursor + 1) - frames;
	if (idx < 0) {
		idx += BUST_PAD_RING_LEN;
	}
	int pos = 0;   /* index into the step bytes; pos == len is the 0xff */
	for (int n = 0; n < frames && pos < s->len; n++) {
		bust_pad_entry const *const e = &h->ring[idx];
		u32 const dpad_held = (u32)(e->held >> 8) & 0xf0;
		u32 const face_held = (u32)(e->held >> 4) & 0xf;
		u32 cur = s->step[pos];
		if ((((e->fall | e->rise) >> 8) & 0xf0) != 0 && dpad_held == cur) {
			pos++;
		}
		cur = pos < s->len ? s->step[pos] : 0xff;
		if (pos < s->len && (((e->fall | e->rise) >> 4) & 0xf) != 0 && face_held == cur) {
			pos++;
		}
		idx++;
		if (idx >= BUST_PAD_RING_LEN) {
			idx = 0;
		}
	}
	return pos;
}

bool bust_match_sequence(bust_pad_history const *const h, bust_steps const *s, int const frames)
{
	return s->len > 0 && bust_match_progress(h, s, frames) >= s->len;
}

s32 bust_matcher_find(bust_pad_history const *const h, bust_match_set const *const set,
	u8 const *const slot_mask, u32 const face_nibble, int const frames)
{
	for (int s = 0; s < BUST_MATCH_SLOTS; s++) {
		if ((face_nibble & slot_mask[s]) == 0) {
			continue;
		}
		bust_match_slot const *const sl = &set->slot[s];
		if (!sl->present) {
			continue;
		}
		for (int i = 0; i < sl->count; i++) {
			if (bust_match_sequence(h, &sl->rec[i].steps, frames)) {
				return sl->rec[i].code;
			}
		}
	}
	return -1;
}
