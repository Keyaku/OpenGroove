/* netpace.c — see netpace.h. */
#include "netpace.h"
#include <string.h>

void bust_net_pace_reset(bust_net_pace *const p) { memset(p, 0, sizeof(*p)); }

/* The pulse's place, cleared of the pulse that had it before. */
static int place(bust_net_pace *const p, u32 const pulse)
{
	int const i = (int)(pulse % BUST_PACE_PULSES);
	if (p->pulse[i] != pulse) {
		p->pulse[i] = pulse;
		p->here[i] = p->there[i] = 0;
	}
	return i;
}

static void measure(bust_net_pace *const p, int const i, u32 const rtt_us)
{
	if (!p->here[i] || !p->there[i]) {
		return;
	}
	p->ahead[p->count % BUST_PACE_OF] = (s64)(p->there[i] - p->here[i]) - (s64)(rtt_us / 2);
	p->count++;
}

void bust_net_pace_here(bust_net_pace *const p, u32 const pulse, u64 const now_us, u32 const rtt_us)
{
	int const i = place(p, pulse);
	p->here[i] = now_us;
	measure(p, i, rtt_us);
}

void bust_net_pace_there(bust_net_pace *const p, u32 const pulse, u64 const now_us, u32 const rtt_us)
{
	int const i = place(p, pulse);
	p->there[i] = now_us;
	measure(p, i, rtt_us);
}

u32 bust_net_pace_ahead(bust_net_pace const *const p)
{
	if (p->count < BUST_PACE_OF) {
		return 0;
	}
	s64 least = p->ahead[0];
	for (int i = 1; i < BUST_PACE_OF; i++) {
		least = p->ahead[i] < least ? p->ahead[i] : least;
	}
	return least > 0 ? (u32)least : 0;
}

double bust_net_pace_speed(bust_net_pace const *const p)
{
	u32 const ahead = bust_net_pace_ahead(p);
	if (ahead <= BUST_PACE_NEAR_US) {
		return 1.0;
	}
	double const slower = (double)(ahead - BUST_PACE_NEAR_US) / BUST_PACE_OVER_US;
	return 1.0 - (slower < BUST_PACE_MOST ? slower : BUST_PACE_MOST);
}

void bust_pad_log_clear(bust_pad_log *const l) { l->count = 0; }

void bust_pad_log_add(bust_pad_log *const l, u64 const us, u32 const held, u32 const pressed)
{
	if (!pressed && l->count && l->e[l->count - 1].held == held) {
		return;
	}
	if (l->count == BUST_PAD_LOG) {   /* full: the last one takes it (a press is never lost) */
		l->e[l->count - 1].held = held;
		l->e[l->count - 1].pressed |= pressed;
		return;
	}
	l->e[l->count].us = us;
	l->e[l->count].held = held;
	l->e[l->count].pressed = pressed;
	l->count++;
}

u32 bust_pad_log_tick(bust_pad_log const *const l, u64 const from_us, u64 const to_us)
{
	u32 held = 0, pressed = 0;
	for (int i = 0; i < l->count && l->e[i].us <= to_us; i++) {
		held = l->e[i].held;
		if (l->e[i].us > from_us) {
			pressed |= l->e[i].pressed;
		}
	}
	return held | pressed;
}

u32 bust_pad_log_after(bust_pad_log const *const l, u64 const us)
{
	u32 pressed = 0;
	for (int i = 0; i < l->count; i++) {
		pressed |= l->e[i].us > us ? l->e[i].pressed : 0;
	}
	return pressed;
}
