/* custom_stage.h — loading a custom stage's assets over a disc stage (script/custom_stage.h). */
#ifndef BUST_APP_CUSTOM_STAGE_H
#define BUST_APP_CUSTOM_STAGE_H

#include "battle_setup.h"

/* When stage `code` has a custom definition: its .glb's images uploaded after the stage's TIMs and its mesh in place of the
 * disc's. False (and the disc's stage kept) when there is none or it cannot be read (reported on stderr). */
bool bust_setup_apply_custom_stage(bust_battle_setup *s, char const *code);
/* A stage of its own (no disc file, .claude/docs/engine/STAGES.md): its definition's images, then its mesh (its .glb, else its
 * geometry function) and camera into s->stage, with no archive. False (and the reason in s->load_error) when it has
 * neither mesh nor geometry or they do not load. */
bool bust_setup_load_own_stage(bust_battle_setup *s, char const *code);

/* A bank of `n` sound files (16-bit FLAC or PCM WAVE, any rate, mixed to mono), each played as its cue id at its volume
 * (0..127); a file that does not decode is left out and said, with `who`. */
void bust_setup_sound_files(bust_sound_bank *b, u16 const *cues, char const (*paths)[1024], int const *vols, int n, char const *who);
/* A PNG or a JPEG as a direct RGBA texture (alpha under 128 a transparent texel, else opaque): its renderer id (0 when it does not
 * decode) and size. */
u32 bust_setup_upload_image(bust_battle_setup *s, u8 const *png, size_t size, int *w, int *h);

#endif
