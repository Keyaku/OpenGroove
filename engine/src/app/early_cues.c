/* early_cues.c — see early_cues.h. */
#include "early_cues.h"

typedef struct { u16 *out; int max, n; } cue_list;

/* The clip's sound events after frame `from` up to `to`. */
static void take(cue_list *l, bust_clip const *c, f32 const from, f32 const to)
{
	for (int i = 0; i < c->nevents; i++) {
		f32 const f = (f32)c->events[i].frame;
		if (c->events[i].type == 2 && from < f && f <= to && l->n < l->max) {
			l->out[l->n++] = c->events[i].arg;
		}
	}
}

int bust_early_cues_step(bust_early_cues *e, bust_battle_state const *const b, int const player, int lead, u16 *const out, int const max, bool *const owned)
{
	bust_battle_dancer const *const d = &b->dancer[player & 1];
	bust_anim const *const a = b->anim[player & 1];
	u32 const now = b->clock.tick;
	*owned = false;
	lead = lead < 0 ? 0 : lead > BUST_EARLY_CUES_MAX_LEAD ? BUST_EARLY_CUES_MAX_LEAD : lead;
	if (!a || d->clip < 0 || d->clip >= a->clip_count || (!lead && !e->on)) {
		e->on = false;
		return 0;
	}
	if (!e->on) {   /* from the next tick on: this one's events pass as they do */
		*e = (bust_early_cues){ true, d->clip, d->start_tick, now, bust_battle_clip_frame(b, player, now) };
		return 0;
	}
	/* another clip, the same one started again, or another round's clock */
	if (e->clip != d->clip || e->start != d->start_tick || (s32)(e->done - now) > 2 * BUST_EARLY_CUES_MAX_LEAD) {
		if (!lead) {
			e->on = false;
			return 0;
		}
		*e = (bust_early_cues){ true, d->clip, d->start_tick, d->start_tick - 1u, 0.0f };
	}
	*owned = true;
	bust_clip const *c = &a->clips[d->clip];
	cue_list l = { out, max, 0 };
	while ((s32)(now + (u32)lead - e->done) > 0) {
		u32 const t = ++e->done;
		f32 const f = bust_battle_clip_frame(b, player, t);
		/* at a clip's end (or its wrap) the sounds within a frame of where it stopped, as scene.c actor_events */
		bool const end = !d->looping && t == d->start_tick + d->length;
		if (f < e->at || end) {
			take(&l, c, e->at, e->at + 1.0f);
		}
		if (!end) {
			take(&l, c, f < e->at ? 0.0f : e->at, f);
		}
		e->at = f;
	}
	return l.n;
}
