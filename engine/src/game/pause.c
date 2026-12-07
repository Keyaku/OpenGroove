/* pause.c — the battle's pause menu. */
#include "pause.h"

#include <stdio.h>
#include <string.h>

#include "../format/lang.h"
#include "../script/layout.h"
#include "../script/page.h"
#include "matcher.h"
#include "region.h"

void bust_pause_init(bust_pause *const p, bust_exe const *const exe)
{
	memset(p, 0, sizeof(*p));
	s16 const *const d = bust_layv("pause_defaults.battle");   /* scripts/data/layout: without the EXE's tables */
	p->x1 = d[0]; p->x2 = d[1]; p->width = d[2];
	snprintf(p->retry, sizeof p->retry, "%s", bust_text("pause.retry"));
	snprintf(p->quit, sizeof p->quit, "%s", bust_text("pause.quit"));
	if (!exe || !bust_edition_get()->lang_tables || !bust_exe_has(exe, 0x800555d4, 4)) {
		return;   /* no per-language tables on the Japanese disc */
	}
	p->x1 = bust_exe_u16(exe, 0x80054de0 + 2u * (u32)bust_lang());
	p->x2 = bust_exe_u16(exe, 0x80054dec + 2u * (u32)bust_lang());
	p->width = bust_exe_u16(exe, 0x80054df8 + 2u * (u32)bust_lang());
	bust_exe_string(exe, bust_exe_ptr(exe, 0x800555d4 + 4u * (u32)bust_lang()), p->retry, sizeof(p->retry));
	bust_exe_string(exe, bust_exe_ptr(exe, 0x800555ac + 4u * (u32)bust_lang()), p->quit, sizeof(p->quit));
}

void bust_pause_init_view(bust_pause *const p, bust_exe const *const exe)
{
	memset(p, 0, sizeof(*p));
	p->view = true;
	s16 const *const d = bust_layv("pause_defaults.view");
	p->x1 = d[0]; p->x2 = d[1]; p->width = d[2];
	snprintf(p->retry, sizeof p->retry, "%s", bust_text("pause.cancel"));
	snprintf(p->quit, sizeof p->quit, "%s", bust_text("pause.quit"));
	if (!exe || !bust_edition_get()->lang_tables || !bust_exe_has(exe, 0x80055598, 4)) {
		return;
	}
	p->x1 = bust_exe_u16(exe, 0x80059c08 + 2u * (u32)bust_lang());
	p->x2 = bust_exe_u16(exe, 0x80059c14 + 2u * (u32)bust_lang());
	p->width = bust_exe_u16(exe, 0x80059c20 + 2u * (u32)bust_lang());
	bust_exe_string(exe, bust_exe_ptr(exe, 0x80055598 + 4u * (u32)bust_lang()), p->retry, sizeof(p->retry));
	bust_exe_string(exe, bust_exe_ptr(exe, 0x800555ac + 4u * (u32)bust_lang()), p->quit, sizeof(p->quit));
}

void bust_pause_init_prompt(bust_pause *const p, bust_exe const *const exe)
{
	bust_pause_init(p, exe);
	p->prompt = true;
	snprintf(p->exit, sizeof p->exit, "%s", bust_text("pause.exit_stage"));
}

void bust_pause_init_ask(bust_pause *const p, bust_exe const *const exe)
{
	bust_pause_init(p, exe);
	p->ask = true;
	snprintf(p->retry, sizeof p->retry, "%s", bust_text("pause.yes"));
	snprintf(p->quit, sizeof p->quit, "%s", bust_text("pause.no"));
	snprintf(p->title, sizeof p->title, "%s", bust_text("pause.really_quit"));
}

void bust_pause_init_tutorial(bust_pause *const p, bust_exe const *const exe)
{
	bust_pause_init(p, exe);
	p->prompt = true;
	p->two = true;
	snprintf(p->retry, sizeof p->retry, "%s", bust_text("pause.restart_tutorial"));
}

void bust_pause_init_versus(bust_pause *const p, bust_exe const *const exe)
{
	bust_pause_init(p, exe);
	p->prompt = true;
	p->two = true;
	snprintf(p->retry, sizeof p->retry, "%s", bust_text("pause.rematch"));
	snprintf(p->quit, sizeof p->quit, "%s", bust_text("pause.exit"));
}

void bust_pause_init_loss(bust_pause *const p, bust_exe const *const exe)
{
	bust_pause_init(p, exe);
	p->prompt = true;
	p->two = true;
}

void bust_pause_init_end(bust_pause *const p, bust_exe const *const exe, bool const fever)
{
	bust_pause_init(p, exe);
	p->prompt = true;
	p->end = true;
	char retry[sizeof p->retry];
	snprintf(retry, sizeof retry, "%s", p->retry);
	snprintf(p->retry, sizeof p->retry, "%s", bust_text("pause.continue"));
	p->skip = fever;
	if (fever) {
		snprintf(p->exit, sizeof p->exit, "%s", bust_text("pause.skip"));
	} else {
		snprintf(p->exit, sizeof p->exit, "%s", retry);
	}
}

void bust_pause_set_manual(bust_pause *const p, bool const on)
{
	p->manual = on;
	p->prompt = on;
	snprintf(p->exit, sizeof p->exit, "%s", on ? bust_text("pause.manual") : "");
}

void bust_pause_open(bust_pause *const p)
{
	p->active = true;
	p->choice = p->ask ? 1 : 0;
	p->frames = 0;
	p->cue = BUST_PAUSE_CUE_OPEN;
}

bust_pause_result bust_pause_tick(bust_pause *const p, unsigned const pressed)
{
	p->cue = 0;
	if (!p->active) {
		return BUST_PAUSE_NONE;
	}
	int const prev = p->choice;
	if (p->ask) {
		if (pressed & BUST_PAD_UP) {
			p->choice = 0;
		}
		if (pressed & BUST_PAD_DOWN) {
			p->choice = 1;
		}
		if (prev != p->choice) {
			p->cue = BUST_PAUSE_CUE_MOVE;
		}
		if (pressed & BUST_PAD_BACK) {
			p->active = false; p->cue = BUST_PAUSE_CUE_BACK; return BUST_PAUSE_NO;
		}
		if (pressed & (BUST_PAD_START | BUST_PAD_CROSS)) {
			p->active = false;
			if (p->choice == 1) {
				p->cue = BUST_PAUSE_CUE_SELECT; return BUST_PAUSE_NO;
			}
			return BUST_PAUSE_YES;
		}
		return BUST_PAUSE_NONE;
	}
	if (p->end) {
		if ((pressed & BUST_PAD_UP) && p->choice > 0) {
			p->choice--;
		}
		if ((pressed & BUST_PAD_DOWN) && p->choice < 2) {
			p->choice++;
		}
		if (prev != p->choice) {
			p->cue = BUST_PAUSE_CUE_MOVE;
		}
		if (pressed & BUST_PAD_BACK) {
			p->active = false; p->cue = BUST_PAUSE_CUE_BACK; return BUST_PAUSE_CONTINUE;
		}
		if (pressed & (BUST_PAD_START | BUST_PAD_CROSS)) {
			p->active = false;
			p->cue = BUST_PAUSE_CUE_SELECT;
			if (p->choice == 0) {
				return BUST_PAUSE_CONTINUE;
			}
			if (p->choice == 1) {
				return p->skip ? BUST_PAUSE_SKIP : BUST_PAUSE_RETRY;
			}
			return BUST_PAUSE_QUIT;
		}
		return BUST_PAUSE_NONE;
	}
	if (p->prompt) {
		if ((pressed & BUST_PAD_UP) && p->choice > 0) {
			p->choice--;
		}
		if ((pressed & BUST_PAD_DOWN) && p->choice < (p->two ? 1 : 2)) {
			p->choice++;
		}
	} else {
		if (pressed & BUST_PAD_UP) {
			p->choice = 0;
		}
		if (pressed & BUST_PAD_DOWN) {
			p->choice = 1;
		}
	}
	if (prev != p->choice) {
		p->cue = BUST_PAUSE_CUE_MOVE;
	}
	p->frames++;
	if (p->view && (pressed & (BUST_PAD_START | BUST_PAD_CROSS)) && p->frames > 1) {
		p->active = false;
		if (p->choice == 0) {
			p->cue = BUST_PAUSE_CUE_SELECT; return BUST_PAUSE_NONE;
		}
		return BUST_PAUSE_QUIT;
	}
	if (!p->view && p->frames > BUST_PAUSE_LOCK_FRAMES && (pressed & (BUST_PAD_START | BUST_PAD_CROSS))) {
		p->active = false;
		if (p->prompt && p->two) {
			return p->choice == 0 ? BUST_PAUSE_RETRY : BUST_PAUSE_QUIT;
		}
		if (p->prompt) {
			return p->choice == 0 ? BUST_PAUSE_RETRY : p->choice == 1 ? (p->manual ? BUST_PAUSE_MANUAL : BUST_PAUSE_EXIT) : BUST_PAUSE_QUIT;
		}
		return p->choice == 0 ? BUST_PAUSE_RETRY : BUST_PAUSE_QUIT;
	}
	return BUST_PAUSE_NONE;
}
