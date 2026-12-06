/* extract_lights.h — a stage's initial lights, from its overlay's setup (extract_lights.c). */
#ifndef BUST_SCRIPT_EXTRACT_LIGHTS_H
#define BUST_SCRIPT_EXTRACT_LIGHTS_H

#include "../script/content.h"

/* `exe` the PS-X EXE file, `dbi` the stage DFS's DBI_ entry; false when the setup never calls scene_lights_set. `alt`
 * (may be NULL): the set the setup takes when dancer slot 0 is the CPU, when it differs (else not present). */
bool bust_extract_stage_lights(u8 const *exe, size_t exe_size, u8 const *dbi, size_t dbi_size, int stage_id,
	bust_lights_def *out, bust_lights_def *alt);

/* The light retargets the stage overlay `code` makes (the sites read from its disassembly, .claude/docs/Rendering.md "Who animates
 * the lights"): the values at each site's addresses in the overlay; returns their count. */
int bust_extract_light_retargets(u8 const *dbi, size_t dbi_size, char const *code, bust_light_retarget *out, int max);

#endif
