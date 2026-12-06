/* ladder.c — the run: a ladder of opponents. */
#include "ladder.h"

#include <math.h>
#include <string.h>

#include "../script/content.h"

void bust_ladder_init(bust_ladder *const l, bust_rng *const rng, int const difficulty, int const human, int const human_dancer)
{
	s32 r = bust_rand(rng);
	/* "r % 4" as the original expands it: +3 bias when negative */
	l->row = (u8)(r - (((r < 0 ? r + 3 : r) >> 2) << 2));
	l->cursor = 0;
	l->len = 0;
	l->difficulty = (s8)difficulty;
	switch (difficulty) {
	case 0: l->ai_level = 0; break;
	case 1: l->ai_level = 0x14; break;
	case 2: l->ai_level = 0x32; break;
	default: break;
	}
	l->ai_level_saved = l->ai_level;
	l->human = human & 1;
	l->moveset[l->human] = human_dancer;
	l->moveset[1 - l->human] = 0;
	l->alt_costume[0] = l->alt_costume[1] = 0;
	l->stage_id = 0;
}

int bust_ladder_peek(bust_ladder const *const l, bust_data const *const d)
{
	if (l->cursor < 0 || l->cursor >= BUST_LADDER_COLS || l->row >= BUST_LADDER_ROWS) {
		return -1;
	}
	if (l->custom) {
		return l->order[l->cursor];
	}
	int const row = d->ladder_len[l->row] ? l->row : 0;   /* content with fewer rows: the first */
	if (l->cursor >= d->ladder_len[row]) {
		return -1;
	}
	return (int)(s8)d->ladder[row][l->cursor];
}

int bust_ladder_opponent(bust_ladder *const l, bust_data const *const d)
{
	int const p = l->human, o = 1 - p;
	int const opp = bust_ladder_peek(l, d);
	s32 mine;
	if (opp < 0) {
		return -1;
	}
	if (!l->custom) {
		l->len = d->ladder_len[d->ladder_len[l->row] ? l->row : 0];
	}
	l->stage_id = bust_ladder_stage(l, opp);   /* the opponent's stage: its own id on the disc */
	if (bust_stage_base((int)l->stage_id) >= 0) {
		l->stage_id = bust_stage_base((int)l->stage_id);   /* a custom venue: its base's */
	}
	l->moveset[o] = opp;
	mine = l->moveset[p];
	mine = bust_dancer_mirror_id(mine);
	if (mine == opp) {
		l->alt_costume[o] = (u8)((l->alt_costume[p] + 1) & 1);
	} else {
		l->alt_costume[o] = 0;
	}
	return opp;
}

void bust_ladder_clamp(bust_ladder *const l)
{
	switch (l->difficulty) {
	case 0:
		if (l->ai_level > 0x28) {
			l->ai_level = 0x28;
		}
		break;
	case 1:
		if (l->ai_level > 0x46) {
			l->ai_level = 0x46;
		}
		if (l->ai_level < 0x14) {
			l->ai_level = 0x14;
		}
		break;
	case 2:
		if (l->ai_level > 99) {
			l->ai_level = 99;
		}
		if (l->ai_level < 0x32) {
			l->ai_level = 0x32;
		}
		break;
	default: break;
	}
}

bust_round_result bust_ladder_round_end(bust_ladder *const l, bool const ahead, s32 const score)
{
	if (!ahead) {
		return BUST_ROUND_LOST;
	}
	l->cursor++;
	l->ai_level = (u8)(l->ai_level + score / 15000);
	switch (l->cursor) {
	case 2:  l->ai_level += 5; break;
	case 3:  l->ai_level -= 4; break;
	case 4:
	case 11: l->ai_level += 7; break;
	case 5:  l->ai_level -= 5; break;
	default: break;
	}
	return l->cursor < (l->len ? l->len : BUST_LADDER_COLS) ? BUST_ROUND_NEXT : BUST_ROUND_CLEARED;
}

/* the counter a run at `difficulty` carries into column `col`, each earlier round won with `round_score` */
static u8 level_at(int const difficulty, int col, s32 const round_score)
{
	bust_ladder l;
	memset(&l, 0, sizeof l);
	l.difficulty = (s8)difficulty;
	l.ai_level = difficulty == 2 ? 0x32 : difficulty == 1 ? 0x14 : 0;
	bust_ladder_clamp(&l);
	for (int k = 0; k < col; k++) {
		bust_ladder_round_end(&l, true, round_score); bust_ladder_clamp(&l);
	}
	return l.ai_level;
}

bool bust_ladder_seek(bust_ladder *const l, bust_data const *const d, int const opp, s32 const round_score)
{
	if (l->custom) {
		return false;
	}
	int const row = d->ladder_len[l->row] ? l->row : 0;
	for (int col = 0; col < d->ladder_len[row] && col < BUST_LADDER_COLS; col++) {
		if ((s8)d->ladder[row][col] != opp) {
			continue;
		}
		l->cursor = (s8)col;
		l->len = d->ladder_len[row];
		l->ai_level = level_at(l->difficulty, col, round_score);
		l->ai_level_saved = l->ai_level;
		return true;
	}
	return false;
}

/* the dancers of the run's rows (0..3), in first-seen order; `last` is row 0's last */
static int row_dancers(bust_data const *const d, s8 out[BUST_ROSTER_MAX], int *const last)
{
	int n = 0;
	*last = d->ladder_len[0] ? (s8)d->ladder[0][d->ladder_len[0] - 1] : -1;
	for (int row = 0; row < 4; row++) {
		for (int col = 0; col < d->ladder_len[row]; col++) {
			int const id = (s8)d->ladder[row][col];
			bool seen = id < 0 || id >= BUST_ROSTER_MAX;
			for (int k = 0; k < n; k++) {
				if (seen) {
					break;
				}
				seen = out[k] == id;
			}
			if (!seen) {
				out[n++] = (s8)id;
			}
		}
	}
	return n;
}

int bust_ladder_weighted_order(bust_data const *const d, f32 const place[BUST_ROSTER_MAX], f32 const spread, bust_rng *const rng,
	s8 order[BUST_LADDER_COLS])
{
	s8 ids[BUST_ROSTER_MAX];
	int last;
	int const count = row_dancers(d, ids, &last);
	if (!count) {
		return 0;
	}
	f32 key[BUST_ROSTER_MAX];
	s8 pick[BUST_ROSTER_MAX];
	int n = 0;
	for (int k = 0; k < count; k++) {
		int const id = ids[k];
		if (id == last) {
			continue;
		}
		f32 const u = (f32)(bust_rand(rng) & 0x7fff) / 32767.0f;   /* 0..1 */
		key[n] = place[id] + spread * (2.0f * u - 1.0f);
		pick[n++] = (s8)id;
	}
	for (int i = 1; i < n; i++) {   /* insertion sort by key, stable */
		for (int j = i; j > 0; j--) {
			if (key[j] >= key[j - 1]) {
				break;
			}
			f32 const tk = key[j]; key[j] = key[j - 1]; key[j - 1] = tk;
			s8 const to = pick[j]; pick[j] = pick[j - 1]; pick[j - 1] = to;
		}
	}
	int const lead = n < BUST_LADDER_COLS - 1 ? n : BUST_LADDER_COLS - 1;   /* the earliest keys, then the last */
	memcpy(order, pick, (size_t)lead);
	int len = lead;
	if (last >= 0) {
		order[len++] = (s8)last;
	}
	return len;
}

void bust_ladder_weighted_venues(s8 const *const order, int len, s16 const *const custom, int ncustom, f32 const weight, bust_rng *rng,
	s8 venue[BUST_LADDER_COLS])
{
	for (int k = 0; k < BUST_LADDER_COLS; k++) {
		venue[k] = -1;
	}
	int const rounds = len - 1;   /* the last round keeps its own stage */
	if (rounds <= 0 || ncustom <= 0 || weight <= 0.0f) {
		return;
	}
	if (ncustom > BUST_STAGES_MAX) {
		ncustom = BUST_STAGES_MAX;
	}
	/* which custom stages play: `rounds` venues drawn without replacement by weight (a key u^(1/w), the largest win) from
	 * the rounds' own stages (1 each) and the custom stages (`weight` each) */
	int const pool = rounds + ncustom;
	f32 key[BUST_LADDER_COLS + BUST_STAGES_MAX];
	for (int i = 0; i < pool; i++) {
		f32 const u = ((f32)(bust_rand(rng) & 0x7fff) + 1.0f) / 32769.0f;   /* (0, 1) */
		key[i] = logf(u) / (i < rounds ? 1.0f : weight);
	}
	bool in[BUST_LADDER_COLS + BUST_STAGES_MAX] = { false };
	for (int t = 0; t < rounds; t++) {
		int best = -1;
		for (int i = 0; i < pool; i++) {
			if (!in[i] && (best < 0 || key[i] > key[best])) {
				best = i;
			}
		}
		in[best] = true;
	}
	/* each one drawn takes its home dancer's round when it is free, else a random free round */
	for (int pass = 0; pass < 2; pass++) {
		for (int c = 0; c < ncustom; c++) {
			if (!in[rounds + c]) {
				continue;
			}
			int r = -1;
			if (pass == 0) {
				int const home = bust_stage_dancer(custom[c]);
				for (int k = 0; k < rounds; k++) {
					if (r >= 0) {
						break;
					}
					if (venue[k] < 0 && order[k] == home) {
						r = k;
					}
				}
				if (r < 0) {
					continue;
				}
			} else {
				int free = 0;
				for (int k = 0; k < rounds; k++) {
					free += venue[k] < 0;
				}
				int nth = (int)((u32)(bust_rand(rng) & 0x7fff) % (u32)free);
				for (int k = 0; k < rounds; k++) {
					if (r >= 0) {
						break;
					}
					if (venue[k] < 0) {
						if (nth == 0) {
							r = k;
						}
						nth--;
					}
				}
			}
			venue[r] = (s8)custom[c];
			in[rounds + c] = false;
		}
	}
}

void bust_ladder_set_order(bust_ladder *const l, s8 const *const order, s8 const *const venue, int len)
{
	if (len > BUST_LADDER_COLS) {
		len = BUST_LADDER_COLS;
	}
	memset(l->order, -1, sizeof l->order);
	memset(l->venue, -1, sizeof l->venue);
	memcpy(l->order, order, (size_t)len);
	if (venue) {
		memcpy(l->venue, venue, (size_t)len);
	}
	l->len = (u8)len;
	l->custom = true;
}

int bust_ladder_stage(bust_ladder const *const l, int const opp)
{
	if (l->custom && l->cursor >= 0 && l->cursor < BUST_LADDER_COLS && l->venue[l->cursor] >= 0) {
		return l->venue[l->cursor];
	}
	return bust_dancer_stage(opp);   /* -1: a character without a stage (the round's load says so) */
}

u8 bust_ladder_story_level_weighted(bust_data const *const d, int const difficulty, int const stage, s32 const round_score,
	f32 const place[BUST_ROSTER_MAX], f32 const spread, int const samples)
{
	bust_rng rng;
	bust_rng_seed(&rng, 0x5eed);
	s8 order[BUST_LADDER_COLS];
	int sum = 0, n = 0;
	for (int k = 0; k < samples; k++) {
		int const len = bust_ladder_weighted_order(d, place, spread, &rng, order);
		for (int col = 0; col < len; col++) {
			if (order[col] == stage) {
				sum += level_at(difficulty, col, round_score); n++;
			}
		}
	}
	if (!n) {
		return level_at(difficulty, 0, round_score);
	}
	bust_ladder l;
	memset(&l, 0, sizeof l);
	l.difficulty = (s8)difficulty;
	l.ai_level = (u8)((sum + n / 2) / n);
	bust_ladder_clamp(&l);
	return l.ai_level;
}

u8 bust_ladder_story_level(bust_data const *const d, int const difficulty, int const stage, s32 const round_score)
{
	bust_ladder l;
	memset(&l, 0, sizeof l);
	l.difficulty = (s8)difficulty;
	l.ai_level = difficulty == 2 ? 0x32 : difficulty == 1 ? 0x14 : 0;
	u8 const seed = l.ai_level;
	int sum = 0, n = 0;
	for (int row = 0; row < 4; row++) {   /* the run's rows: rand() % 4 (the table's rows 4..6 are other data) */
		for (int col = 0; col < d->ladder_len[row]; col++) {
			if ((int)(s8)d->ladder[row][col] != stage) {
				continue;
			}
			l.ai_level = seed;
			l.cursor = 0;
			bust_ladder_clamp(&l);
			for (int k = 0; k < col; k++) {
				bust_ladder_round_end(&l, true, round_score); bust_ladder_clamp(&l);
			}
			sum += l.ai_level;
			n++;
		}
	}
	if (!n) {
		return seed;
	}
	l.ai_level = (u8)((sum + n / 2) / n);
	bust_ladder_clamp(&l);
	return l.ai_level;
}
