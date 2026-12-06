/* credits.c — the credits' text and scroll. */
#include "credits.h"

#include <string.h>

#include "../script/layout.h"
#include "region.h"

#define DBI_LOAD bust_region_mode_overlay_base()
#define TABLE_ADDR bust_ra_ovl(BUST_OVL_ENDING, 0x8009e71cu)   /* PAL's; NTSC-U 0x8009e9c8 */
#define RECORD_SIZE 12u   /* {s16 x; u16 y; u32 0; char *str} */

bool bust_credits_load(bust_credits *const c, u8 const *const dbi, size_t const size)
{
	memset(c, 0, sizeof(*c));
	if (!dbi || size < 12 || memcmp(dbi, "DBI_", 4) != 0) {
		return false;
	}
	u32 const copy = rd32(dbi + 4);
	if (12 + (size_t)copy > size) {
		return false;
	}
	u8 const *const body = dbi + 12;
	for (u32 i = 0; i < BUST_CREDITS_MAX_LINES; i++) {
		u32 const off = TABLE_ADDR - DBI_LOAD + i * RECORD_SIZE;
		if (off + RECORD_SIZE > copy) {
			break;
		}
		u8 const *const r = body + off;
		u32 const ptr = rd32(r + 8);
		if (ptr < DBI_LOAD || ptr - DBI_LOAD >= copy) {
			break;
		}
		u32 const so = ptr - DBI_LOAD;
		size_t n = 0;
		while (so + n < copy && body[so + n] && n + 1 < BUST_CREDITS_TEXT_MAX) {
			n++;
		}
		bust_credit_line *const l = &c->line[c->count++];
		l->x = (s16)rd16(r);
		l->y = (int)rd16(r + 2);
		memcpy(l->text, body + so, n);
		l->text[n] = 0;
	}
	return c->count > 0;
}

void bust_credits_tick(bust_credits *const c, bool const start)
{
	if (c->done) {
		return;
	}
	c->ticks++;
	/* mode 26 leaves on Start or the song's end only; past 0x186c ticks it just raises the end-of-scroll flag 0x8019316c
	 * (the mode does not leave there) */
	if (c->ticks > BUST_CREDITS_END_TICKS) {
		c->scrolled = true;
	}
	if (start) {
		c->done = true;
	}
}

int bust_credits_line_y(bust_credits const *const c, int const i)
{
	/* ending_text_draw(table, 0xa2, 0x100 - t); NTSC-U 0xf0 - t, its bottom edge on 240 lines, centred (+8) in the 256-line frame */
	/* the Japanese ENDING scrolls at half the speed: 0xf0 - counter / 2 (0x80099a48, the counter 0x8018e8d8): credits_tick_div */
	return c->line[i].y + bust_lay_i("credits_scroll.from", 0) - (int)c->ticks / bust_edition_get()->credits_tick_div;
}
