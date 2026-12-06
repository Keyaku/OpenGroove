/* hand_swaps.c — see hand_swaps.h. */
#include "hand_swaps.h"

#include <string.h>

#include "../script/content.h"

/* The swaps are content: computed from the dancer overlays by the content extractor and read through the registry. */
bool bust_hand_swap_lookup(char const *const code, u16 const cmd, int *const parent, int *const child)
{
	bust_char_def const *const c = bust_content_character(code);
	for (int i = 0; c && i < c->hand_count; i++) {
		if (c->hands[i].cmd != cmd) {
			continue;
		}
		if (parent) {
			*parent = c->hands[i].parent;
		}
		if (child) {
			*child = c->hands[i].child;
		}
		return true;
	}
	return false;
}

int bust_hand_default(char const *const code, int const parent)
{
	bust_char_def const *const c = bust_content_character(code);
	for (int i = 0; c && i < c->hand_count; i++) {
		if ((c->hands[i].cmd == 1 || c->hands[i].cmd == 4) && c->hands[i].parent == parent) {
			return c->hands[i].child;
		}
	}
	return -1;
}
