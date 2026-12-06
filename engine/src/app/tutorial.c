/* tutorial.c — the Tutorial's director (tutorial.h). */
#include "tutorial.h"

#include <string.h>

#include "../game/matcher.h"
#include "../game/scoring.h"

/* The script's steps. */
enum {
	S_HUD = 0,       /* SOLO: one bar before the first beat */
	S_FIRST,         /* until the first Freeze */
	S_FIRST_DUE,     /* its lesson at the next confirm */
	S_SECOND,        /* until the second prompt row */
	S_FREE,          /* the free bars: another Freeze, or a miss once enough moves were tried */
	S_FREE_DUE,      /* the attack icons' lesson at the next confirm (a Freeze) */
	S_FREE_MISS,     /* or a moment after the miss */
	S_PAGES,         /* the lessons that end the first part */
	D_WAIT,          /* DUEL: until the confirm before the opponent's attack */
	D_ARMED,         /* the opponent's attack is due at the next confirm */
	D_DODGE_DUE,     /* the dodge's lesson on the next fourth beat */
	D_DODGED,        /* the dodge's confirm */
	D_ATTACK_DUE,    /* the attack's lesson on the next fourth beat */
	D_ATTACKED,      /* the attack's confirm */
	D_HIT,           /* the confirm it lands at */
	D_SOLO,          /* until the human's first solo turn */
	D_END
};

int bust_tutorial_face(bust_battle_state const *const b, s32 const code)
{
	int const m = b->ctx.moveset[b->human];
	if (!b->rules || !b->data.free_lists || m < 0 || m >= BUST_ROSTER_MAX) {
		return 0;
	}
	bust_match_set const *const set = &b->data.free_lists[m];
	for (int s = 0; s < BUST_MATCH_SLOTS; s++) {
		if (!set->slot[s].present) {
			continue;
		}
		for (int i = 0; i < set->slot[s].count; i++) {
			if (set->slot[s].rec[i].code == code) {
				u8 const mask = b->data.slot_mask[s];
				return mask & (u8)-mask;   /* its lowest face */
			}
		}
	}
	return 0;
}

u32 bust_tutorial_face_pad(int const nibble)
{
	return nibble == 1 ? BUST_PAD_TRIANGLE : nibble == 2 ? BUST_PAD_CIRCLE : nibble == 4 ? BUST_PAD_CROSS : nibble == 8 ? BUST_PAD_SQUARE : 0;
}

static void lesson(bust_tutorial *const t, bust_battle_state *const b, int const page, bust_tut_need const need)
{
	t->frozen = true;
	t->page = page;
	t->fade = 0;
	t->fade_dir = 1;
	t->next_page = BUST_TUT_PAGE_NONE;
	t->need = need;
	b->tut_banner_off = true;
}

void bust_tutorial_start(bust_tutorial *const t, bust_battle_state *const b, u32 const seed)
{
	memset(t, 0, sizeof *t);
	t->on = true;
	t->step = S_HUD;
	t->page = t->next_page = BUST_TUT_PAGE_NONE;
	t->seed = seed;
	t->flags_prev[0] = b->ctx.ps[0].flags;
	t->flags_prev[1] = b->ctx.ps[1].flags;
}

void bust_tutorial_duel(bust_tutorial *const t, bust_battle_state *const b)
{
	u32 const seed = t->seed;
	memset(t, 0, sizeof *t);
	t->on = true;
	t->seed = seed;
	t->step = D_WAIT;
	t->page = t->next_page = BUST_TUT_PAGE_NONE;
	t->attack_gate = 4 + (int)((seed >> 4) % 3u);   /* the confirm that ends bar 4, 5 or 6 */
	b->tut_free = true;
}

/* The gauge set to the middle of `level`'s span (0-based). */
static void gauge_to_level(bust_battle_state *const b, int level)
{
	if (level < 0) {
		level = 0;
	}
	if (level > 5) {
		level = 5;
	}
	b->ctx.gauge[b->human] = (b->data.level_thresh[level] + b->data.level_thresh[level + 1]) / 2;
}

/* The attack icons' lesson: they come into view, off. */
static void attacks_lesson(bust_tutorial *const t, bust_battle_state *const b)
{
	b->tut_hud |= BUST_TUT_HUD_STOCK;
	b->tut_shade[BUST_TUT_SHADE_STOCK] = 0;
	lesson(t, b, BUST_TUT_PAGE_ATTACKS, BUST_TUT_NEED_CONFIRM);
	t->step = S_PAGES;
}

void bust_tutorial_tick(bust_tutorial *const t, bust_battle_state *const b)
{
	if (!t->on || !b->tutorial || !b->running || b->phase != BUST_PHASE_PLAY || t->frozen) {
		return;
	}
	bust_battle_ctx *const c = &b->ctx;
	int const h = b->human, o = 1 - h;
	bool const confirm = (c->gate & BUST_BG_CONFIRM) != 0;
	u16 const fl = c->ps[h].flags, was = t->flags_prev[h];
	bool const froze = (fl & BUST_PF_SPECIAL_DONE) && !(was & BUST_PF_SPECIAL_DONE);
	bool const busy = (fl & (BUST_PF_WINDUP | BUST_PF_SPECIAL_DONE)) != 0;
	s32 const tick = (s32)b->clock.tick;
	if (b->tutorial == BUST_TUT_DUEL) {
		/* the human's solos: one danced along the hidden route (the move set's third chain, codes 50..53) from its first
		 * confirm to its last gets a page of its own when it ends, once */
		bool const mine = BUST_BG_TURN(c->gate) == (u32)h + 1;
		if (mine && !t->solo_on) {
			t->solo_on = true;
			t->solo_moves = t->solo_secret = 0;
			t->solo_whole = true;
		}
		if (mine && confirm) {
			bool const secret = (fl & BUST_PF_SCORED) && (fl & BUST_PF_CHAIN_ACTIVE) && c->ps[h].chain_state / 10 == 5;
			t->solo_moves++;
			t->solo_secret += secret;
			t->solo_whole = t->solo_whole && secret;
		}
		if (!mine && t->solo_on) {
			t->solo_on = false;
			if (t->step == D_END && t->solo_whole && t->solo_secret >= 2) {
				/* the route pays only over a long solo's four moves (Scoring.md: 150 against 900 after two, 4650 against
				 * 3000 after four): a short solo's page says so */
				bool const brief = t->solo_moves <= 2;
				bool *const told = brief ? &t->secret_short_told : &t->secret_told;
				if (!*told) {
					*told = true;
					lesson(t, b, brief ? BUST_TUT_PAGE_SECRET_SHORT : BUST_TUT_PAGE_SECRET, BUST_TUT_NEED_CONFIRM);
				}
			}
		}
	}
	switch (t->step) {
	case S_HUD: {
		s32 const bar = (s32)bust_beat_time(&b->clock, 4) - (s32)bust_beat_time(&b->clock, 0);
		if (tick >= (s32)bust_beat_time(&b->clock, 0) - bar) {
			t->cam_fixed = true;
			lesson(t, b, BUST_TUT_PAGE_HUD, BUST_TUT_NEED_CONFIRM);
			t->step = S_FIRST;
		}
		break;
	}
	case S_FIRST:
		if (froze) {
			/* the first Freeze: the gauge, held at level 1 until now, goes to level 2 */
			b->tut_level_pin = false;
			gauge_to_level(b, 1);
			b->tut_gauge_floor = b->data.level_thresh[1];   /* and no lower until the second row's lesson */
			t->step = S_FIRST_DUE;
		}
		break;
	case S_FIRST_DUE:
		if (confirm) {
			lesson(t, b, BUST_TUT_PAGE_FREEZE, BUST_TUT_NEED_CONFIRM);
			t->step = S_SECOND;
			t->gates = 0;
			t->hold = 0;
		}
		break;
	case S_SECOND:
		if (b->hud_count[h] >= 2 && !busy) {
			if (++t->hold >= BUST_TUT_SECOND_HOLD) {
				lesson(t, b, BUST_TUT_PAGE_SECOND, BUST_TUT_NEED_CONFIRM);
				b->tut_gauge_floor = 0;   /* from here the gauge is the player's */
				t->step = S_FREE;
				t->gates = 0;
				t->tried = 0;
			}
		} else {
			t->hold = 0;
		}
		/* a level whose rows the player's path never doubles: the next one */
		if (t->step == S_SECOND && confirm) {
			t->gates++;
			if (t->gates % BUST_TUT_SECOND_GATES == 0) {
				gauge_to_level(b, c->ps[h].level + 1);
			}
		}
		break;
	case S_FREE:
		if (confirm && (fl & (BUST_PF_MOVE_ARMED | BUST_PF_SCORED))) {
			t->tried++;
		}
		if (froze) {
			t->step = S_FREE_DUE;
		} else if ((fl & BUST_PF_RESET) && t->tried >= BUST_TUT_TRIED_MIN) {
			t->hold = BUST_TUT_MISS_HOLD;
			t->step = S_FREE_MISS;
		}
		break;
	case S_FREE_DUE:
		if (confirm) {
			attacks_lesson(t, b);
		}
		break;
	case S_FREE_MISS:
		if (--t->hold <= 0) {
			attacks_lesson(t, b);
		}
		break;
	case D_WAIT:
		if (confirm) {
			t->gates++;
		}
		if (confirm && t->gates >= t->attack_gate - 1) {
			if (c->ps[o].flags & (BUST_PF_WINDUP | BUST_PF_SPECIAL_DONE)) {
				break;   /* it cannot attack at the next confirm: the one after */
			}
			b->tut_attack_off[o] = false;
			c->ps[o].energy = 2;
			c->script_on[o] = true;
			c->script_code[o] = BUST_CODE_ATTACK;
			t->step = D_ARMED;
		}
		break;
	case D_ARMED:
		if (confirm) {
			c->script_on[o] = false;
			if (c->ps[o].flags & BUST_PF_ATTACK_QUEUED) {
				t->due_tick = bust_beat_time(&b->clock, (u32)c->beat_counter + 3);
				t->step = D_DODGE_DUE;
			} else {   /* refused: again at the next confirm */
				c->script_on[o] = true;
				c->script_code[o] = BUST_CODE_ATTACK;
			}
		}
		break;
	case D_DODGE_DUE:
		if (tick >= (s32)t->due_tick) {
			lesson(t, b, BUST_TUT_PAGE_DODGE, BUST_TUT_NEED_DODGE);
			t->step = D_DODGED;
		}
		break;
	case D_DODGED:
		if (confirm) {
			c->script_on[h] = false;
			/* the opponent's one attack is spent: no other until the first solo, its stock kept as it stands */
			b->tut_attack_kept[o] = (s8)c->ps[o].energy;
			b->tut_attack_off[o] = true;
			/* the human's attack, for its lesson */
			b->tut_attack_off[h] = false;
			c->ps[h].energy = 2;
			t->due_tick = bust_beat_time(&b->clock, (u32)c->beat_counter + 3);
			t->step = D_ATTACK_DUE;
		}
		break;
	case D_ATTACK_DUE:
		if (tick >= (s32)t->due_tick) {
			if (busy || c->ps[h].energy < 1) {   /* caught, or mid Freeze: the fourth beat after */
				if (c->ps[h].energy < 1) {
					c->ps[h].energy = 1;
				}
				t->due_tick = bust_beat_time(&b->clock, (u32)c->beat_counter + 4 + 3 - (u32)(c->beat_counter % 4));
				break;
			}
			lesson(t, b, BUST_TUT_PAGE_ATTACK, BUST_TUT_NEED_ATTACK);
			t->step = D_ATTACKED;
		}
		break;
	case D_ATTACKED:
		if (confirm) {
			c->script_on[h] = false;
			if (fl & BUST_PF_ATTACK_QUEUED) {
				/* the opponent plays nothing at the confirm the attack lands at: caught */
				c->script_on[o] = true;
				c->script_code[o] = -1;
				t->step = D_HIT;
			} else {
				t->due_tick = bust_beat_time(&b->clock, (u32)c->beat_counter + 3);
				t->step = D_ATTACK_DUE;
			}
		}
		break;
	case D_HIT:
		if (confirm) {
			c->script_on[o] = false;
			/* the lesson's attack landed: no other, from either side, until the first solo; the stock kept */
			b->tut_attack_kept[h] = (s8)c->ps[h].energy;
			b->tut_attack_off[h] = true;
			b->tut_free_release = true;   /* the chart's turns from its next section on */
			t->hold = 0;
			t->step = D_SOLO;
		}
		break;
	case D_SOLO:
		if (BUST_BG_TURN(c->gate) == (u32)h + 1) {
			if (++t->hold >= BUST_TUT_SOLO_HOLD) {
				lesson(t, b, BUST_TUT_PAGE_SOLO, BUST_TUT_NEED_CONFIRM);
				/* the first solo: both sides' attacks from here on */
				for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
					b->tut_attack_off[p] = false;
					c->ps[p].energy = b->tut_attack_kept[p] >= 0 ? b->tut_attack_kept[p] : 2;
					b->tut_attack_kept[p] = -1;
				}
				t->step = D_END;
			}
		}
		break;
	default:
		break;
	}
	t->flags_prev[0] = c->ps[0].flags;
	t->flags_prev[1] = c->ps[1].flags;
}

/* The page that follows `page` in the same stop, NONE when the round goes on after it. */
static int page_after(int const page)
{
	switch (page) {
	case BUST_TUT_PAGE_FREEZE: return BUST_TUT_PAGE_GAUGE;
	case BUST_TUT_PAGE_ATTACKS: return BUST_TUT_PAGE_ENEMY;
	case BUST_TUT_PAGE_ENEMY: return BUST_TUT_PAGE_RESET;
	case BUST_TUT_PAGE_SOLO: return BUST_TUT_PAGE_FINAL;
	default: return BUST_TUT_PAGE_NONE;
	}
}

bust_tut_event bust_tutorial_frame(bust_tutorial *const t, bust_battle_state *const b, int const ticks, u32 const pressed, bool const confirm)
{
	if (!t->on || !b->tutorial) {
		return BUST_TUT_EV_NONE;
	}
	for (int k = 0; k < BUST_TUT_SHADES; k++) {
		int const s = b->tut_shade[k] + BUST_TUT_SHADE_STEP * (ticks > 0 ? ticks : 0);
		b->tut_shade[k] = (u8)(s > 0x80 ? 0x80 : s);
	}
	if (!t->frozen) {
		return BUST_TUT_EV_NONE;
	}
	bust_tut_event ev = BUST_TUT_EV_NONE;
	if (t->fade_dir > 0) {
		t->fade += ticks;
		if (t->fade >= BUST_TUT_FADE) {
			t->fade = BUST_TUT_FADE; t->fade_dir = 0;
		}
	} else if (t->fade_dir < 0) {
		t->fade -= ticks;
		if (t->fade <= 0) {
			t->fade = 0;
			t->fade_dir = 0;
			int const left = t->page;
			if (t->next_page != BUST_TUT_PAGE_NONE) {
				t->page = t->next_page;
				t->next_page = BUST_TUT_PAGE_NONE;
				t->fade_dir = 1;
				t->need = BUST_TUT_NEED_CONFIRM;
				if (t->page == BUST_TUT_PAGE_GAUGE) {   /* the gauge fades into view */
					b->tut_hud |= BUST_TUT_HUD_GAUGE;
					b->tut_shade[BUST_TUT_SHADE_GAUGE] = 0;
				} else if (t->page == BUST_TUT_PAGE_ENEMY) {   /* the opponent comes in */
					b->tut_hud |= BUST_TUT_HUD_ENEMY;
					b->tut_shade[BUST_TUT_SHADE_ENEMY] = 0;
					/* both prompt bars stand for the page, whatever the turn handlers would hide: the opponent's with the
					 * free section's first prompt */
					for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
						if (b->hud_count[p] < 1) {
							b->hud[p][0].code = -1;
							b->hud[p][0].steps = b->data.dummy_steps;
							b->hud_count[p] = 1;
						}
					}
					b->tut_prompts_show = true;
					t->cam_pair = true;
					ev = BUST_TUT_EV_ENEMY;
				}
			} else {
				t->page = BUST_TUT_PAGE_NONE;
				t->frozen = false;
				b->tut_banner_off = false;
				ev = left == BUST_TUT_PAGE_RESET ? BUST_TUT_EV_DUEL : BUST_TUT_EV_RESUME;
			}
		}
		return ev;
	}
	/* the page is up (or nearly): the press that takes it away */
	if (t->fade * 2 < BUST_TUT_FADE || t->fade_dir < 0) {
		return ev;
	}
	bust_battle_ctx *const c = &b->ctx;
	bool go = false;
	switch (t->need) {
	case BUST_TUT_NEED_DODGE:
		go = (pressed & bust_tutorial_face_pad(bust_tutorial_face(b, BUST_CODE_STEAL))) != 0;
		if (go) {   /* the dodge, whatever the press's timing against the frozen beat */
			c->script_on[b->human] = true;
			c->script_code[b->human] = BUST_CODE_STEAL;
		}
		break;
	case BUST_TUT_NEED_ATTACK:
		go = (pressed & bust_tutorial_face_pad(bust_tutorial_face(b, BUST_CODE_ATTACK))) != 0;
		if (go) {
			c->script_on[b->human] = true;
			c->script_code[b->human] = BUST_CODE_ATTACK;
		}
		break;
	default:
		go = confirm;
		break;
	}
	if (go) {
		t->fade_dir = -1;
		t->next_page = page_after(t->page);
		if (t->next_page == BUST_TUT_PAGE_NONE && t->page != BUST_TUT_PAGE_RESET) {
			ev = BUST_TUT_EV_RELEASE;
		}
	}
	return ev;
}
