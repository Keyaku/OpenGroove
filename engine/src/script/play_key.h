/* play_key.h — which content the game is played with, for its save slots (.claude/docs/engine/CONTENT.md "The content's
 * save slots").
 *
 * The original content (the disc with the engine's own data, mods or not) keeps its six slots; a content whose mods change
 * how the game is played has six of its own. What counts: the roster, the stages and their order (the roster, the ladder,
 * the selects' and the story's order, custom stages), the story and unlock rules, the charts and their timing. What does
 * not: the looks and the sound (models, textures, shaders, effects, songs, menus, styles, translations, completion). */
#ifndef BUST_SCRIPT_PLAY_KEY_H
#define BUST_SCRIPT_PLAY_KEY_H

#include "../util/bust_a_groove.h"

/* 0 for the original content; else a hash of what the enabled mods change in play (the same mods give the same key). Read
 * from the mods' files as bust_engine_file resolves them; call after the mods are read. */
u64 bust_play_key(void);

/* The play-relevant part of a .bdat's text, hashed: for a dancer's file ("data/dancers/") its [dancer] keys needs_unlock,
 * needs_clear, sets_unlock, stage and rules and its [moveset] and [rules] sections; for a stage's ("data/stages/") its
 * [stage] keys needs_clear and versus and its [chart] section; for another file all of it. 0 when it holds none of that
 * (or does not parse). */
u64 bust_play_key_bdat(char const *rel, char const *text, size_t n);

#endif
