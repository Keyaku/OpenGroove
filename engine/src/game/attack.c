/* attack.c — see attack.h: the entry points, run by the dancer's effect script (script/effect.h). */
#include "attack.h"

#include <string.h>

#include "../script/content.h"
#include "../script/effect.h"

void bust_attack_init(bust_attack *const a, int const dancer, int const side)
{
	memset(a, 0, sizeof *a);
	a->dancer = dancer;
	a->side = side;
	bust_char_def const *const cd = bust_content_character_id(dancer);
	if (cd && cd->attack_effect.script[0]) {
		bust_effect_make(a, cd->attack_effect.script, cd->code);
	}
}

void bust_attack_warm(bust_attack const *const a, bust_attack_art const *const art)
{
	if (a->scripted) {
		bust_effect_warm_art(art);
	}
}

bool bust_attack_active(bust_attack const *const a) { return a->scripted && bust_effect_active(a); }

int bust_attack_event(bust_attack *const a, bust_attack_art const *const art, int const arg, s32 const timer, s32 const own[3], s32 const other[3],
	s32 const other_scale, bool const small_world, bust_attack_body const *const body, bust_attack_body const *const other_body, bust_rng *const rng)
{
	return bust_effect_event(a, art, arg, timer, own, other, other_scale, small_world, body, other_body, rng);
}

void bust_attack_frame(bust_attack *const a, s32 const dt, bust_rng *const rng, bool const small_world, bust_attack_body const *const body,
	bust_attack_body const *const other)
{
	a->cue_count = 0;
	a->voice_op_count = 0;
	a->pin[0] = a->pin[1] = 0;
	if (dt > 0) {
		bust_effect_frame(a, dt, rng, small_world, body, other);
	}
}

int bust_attack_draw(bust_attack const *const a, bust_attack_art const *const art, bust_attack_project const project,
	bust_attack_project const project_view, void *const user, bust_attack_quad *const out, int const max)
{
	if (!art || !project) {
		return 0;
	}
	return bust_effect_draw(a, project, project_view, user, out, max);
}

void bust_attack_hand_command(bust_attack *const a, bust_attack_art const *const art, int const cmd, bust_attack_body const *const body, bust_rng *const rng)
{
	bust_effect_hand(a, art, cmd, body, rng);
}
