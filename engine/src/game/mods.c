/* mods.c — see mods.h. */
#include "mods.h"

#include <stddef.h>
#include <string.h>

enum { MODS_MARKER = 0x4d };   /* 'M' */

static u8 *field(bust_mods *const m, char const *name, int *const count)
{
	static struct { char const *name; size_t off; int count; } const F[] = {
		{ "player_attacks", offsetof(bust_mods, attacks), BUST_MOD_ATTACKS_COUNT },
		{ "cpu_attacks", offsetof(bust_mods, attacks) + 1, BUST_MOD_ATTACKS_COUNT },
		{ "player_start", offsetof(bust_mods, start_max), 2 }, { "cpu_start", offsetof(bust_mods, start_max) + 1, 2 },
		{ "player_growth", offsetof(bust_mods, frozen), 2 }, { "cpu_growth", offsetof(bust_mods, frozen) + 1, 2 },
		{ "limit", offsetof(bust_mods, limit), 7 }, { "broken", offsetof(bust_mods, broken), 2 },
		{ "self_attack", offsetof(bust_mods, self_attack), 2 }, { "giant", offsetof(bust_mods, giant), 2 },
		{ "free_play_curve", offsetof(bust_mods, free_play_curve), BUST_FP_CURVE_COUNT },
		{ "stage_order", offsetof(bust_mods, stage_order), BUST_STAGE_ORDER_COUNT },
	};
	for (size_t i = 0; name && i < sizeof F / sizeof F[0]; i++) {
		if (!strcmp(F[i].name, name)) {
			if (count) {
				*count = F[i].count;
			}
			return m ? (u8 *)m + F[i].off : NULL;
		}
	}
	if (count) {
		*count = 0;
	}
	return NULL;
}

int bust_mods_get(bust_mods const *m, char const *name)
{
	u8 const *f = field((bust_mods *)m, name, NULL);
	return f ? *f : -1;
}

bool bust_mods_set(bust_mods *m, char const *name, int const value)
{
	int n = 0;
	u8 *f = field(m, name, &n);
	if (!f || value < 0 || value >= n) {
		return false;
	}
	*f = (u8)value;
	return true;
}

int bust_mods_count(char const *name)
{
	int n = 0;
	field(NULL, name, &n);
	return n;
}

bool bust_mods_any(bust_mods const *const m)
{
	bust_mods g = *m;
	g.broken = 0;
	g.giant = 0;
	g.free_play_curve = 0;
	g.stage_order = 0;
	static bust_mods const none;
	return memcmp(&g, &none, sizeof none) != 0;
}

void bust_mods_pack(bust_mods const *const m, u8 out[8])
{
	out[0] = MODS_MARKER;
	out[1] = m->attacks[0]; out[2] = m->attacks[1];
	out[3] = m->start_max[0]; out[4] = m->start_max[1];
	out[5] = m->frozen[0]; out[6] = m->frozen[1];
	out[7] = m->limit;
}

void bust_mods_unpack(bust_mods *const m, u8 const in[8])
{
	bust_mods_default(m);
	if (in[0] != MODS_MARKER) {
		return;
	}
	bust_mods v = { { in[1], in[2] }, { in[3], in[4] }, { in[5], in[6] }, in[7], 0, 0, BUST_FP_CURVE_STORY, 0, 0 };
	for (int s = 0; s < 2; s++) {
		if (v.attacks[s] >= BUST_MOD_ATTACKS_COUNT) {
			v.attacks[s] = 0;
		}
		v.start_max[s] = v.start_max[s] != 0;
		v.frozen[s] = v.frozen[s] != 0;
	}
	if (v.limit > 6) {
		v.limit = 0;
	}
	*m = v;
}

enum { GOOFS_MARKER = 0x47 };   /* 'G' */

void bust_mods_pack_goofs(bust_mods const *const m, u8 out[4])
{
	out[0] = GOOFS_MARKER;
	out[1] = m->broken;
	out[2] = (u8)((m->self_attack ? 1 : 0) | (m->giant ? 2 : 0));
	out[3] = (u8)(m->free_play_curve + 1);
}

void bust_mods_unpack_goofs(bust_mods *const m, u8 const in[4])
{
	m->broken = in[0] == GOOFS_MARKER && in[1] != 0;
	m->self_attack = in[0] == GOOFS_MARKER && (in[2] & 1) != 0;
	m->giant = in[0] == GOOFS_MARKER && (in[2] & 2) != 0;
	m->free_play_curve = in[3] >= 1 && in[3] <= BUST_FP_CURVE_COUNT ? (u8)(in[3] - 1) : BUST_FP_CURVE_STORY;
}

void bust_mods_default(bust_mods *const m)
{
	memset(m, 0, sizeof *m);
	m->free_play_curve = BUST_FP_CURVE_STORY;
}

/* the cap: the gauge at most the threshold of the limit's level, so the level is at most the limit */
static void cap(bust_battle_ctx *const c, bust_mods const *const m, int p)
{
	if (m->limit && c->gauge[p] > c->data->level_thresh[m->limit]) {
		c->gauge[p] = c->data->level_thresh[m->limit];
	}
}

static void hold_stock(bust_battle_ctx *const c, bust_mods const *const m, int p, int const side)
{
	if (m->attacks[side] == BUST_MOD_ATTACKS_INFINITE) {
		c->ps[p].energy = 2;
	} else if (m->attacks[side] == BUST_MOD_ATTACKS_NONE) {
		c->ps[p].energy = 0;
	}
}

void bust_mods_round_start(bust_battle_ctx *const c, bust_mods const *const m, int const human)
{
	if (!c || !m || !c->data) {
		return;
	}
	c->self_attack = m->self_attack != 0;
	for (int p = 0; p < 2; p++) {
		int const side = p == human ? 0 : 1;
		hold_stock(c, m, p, side);
		if (m->start_max[side]) {
			c->gauge[p] = c->data->level_thresh[6];
		}
		cap(c, m, p);
		bust_refresh_level(c, p);
	}
}

void bust_mods_after_rules(bust_battle_ctx *const c, bust_mods const *const m, int const human, s32 const gauge_before[2])
{
	if (!c || !m || !c->data) {
		return;
	}
	for (int p = 0; p < 2; p++) {
		int const side = p == human ? 0 : 1;
		hold_stock(c, m, p, side);
		if (m->frozen[side]) {
			c->gauge[p] = gauge_before[p];   /* held: no rise and no fall (a miss at the top level kept it under)*/
		}
		cap(c, m, p);
		bust_refresh_level(c, p);
	}
}
