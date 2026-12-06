/* shadow_nodes.c — see shadow_nodes.h. */
#include "shadow_nodes.h"

u8 const *bust_shadow_nodes(char const *const code, int *const count)
{
	bust_char_def const *const c = bust_content_character(code);
	if (count) {
		*count = c ? c->shadow_count : 0;
	}
	return c && c->shadow_count ? c->shadow_nodes : NULL;
}

void bust_shadow_apply(char const *const code, u32 const cmd, u8 *const list)
{
	bust_char_def const *const c = bust_content_character(code);
	for (int i = 0; c && i < c->shadow_write_count; i++) {
		if (c->shadow_writes[i].cmd == cmd) {
			list[c->shadow_writes[i].piece] = c->shadow_writes[i].node;
		}
	}
}

void bust_shadow_clip_start(char const *const code, u8 *const list)
{
	bust_shadow_apply(code, 1, list);
	bust_shadow_apply(code, 4, list);
}
