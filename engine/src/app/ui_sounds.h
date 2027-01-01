/* ui_sounds.h — the front end's sounds made by the engine, for a build without the disc's select bank (SELECT_E.BPE entry
 * 0). The same cues as that bank, so the screens play them unchanged: 0x100 confirm, 0x101 move, 0x102 the 1P select's
 * curtain, 0x103 the versus select's shake; and the announcer bank's menu cues the disc has there, 0x1f back and 0x24 a
 * value's toggle (.claude/docs/engine/PORTABILITY.md "Running without the disc"). */
#ifndef BUST_APP_UI_SOUNDS_H
#define BUST_APP_UI_SOUNDS_H

#include "../format/audio.h"

enum { BUST_UI_SOUND_RATE = 22050 };

/* Builds the bank (four clips, resident PCM, one cue each); free it with bust_sound_bank_free. False when out of memory. */
bool bust_ui_sounds_bank(bust_sound_bank *b);

/* The announcer bank without the disc's (JOCYUS_<l>.DFS entry 0): the files of data/sound_files.bdat [sounds: cue file
 * volume] (a mod's; a 16-bit FLAC or PCM WAVE each, mixed to mono), then the engine's own tones for the battle's non-voice
 * cues it lacks: 0x00..0x04 a scale, 0x0f heat, 0x15 miss, 0x20 level up, 0x23 pause, 0x1f / 0x24 the menus' back and
 * confirm, and jingles for the result lines 0x10 (the other result), 0x11 (ahead) and 0x12 (behind). The other voice lines
 * (0x13..0x1e, 0x21) play only from files. False when out of memory. */
bool bust_announcer_fallback_bank(bust_sound_bank *b);

/* The sound of an achievement earned (RetroAchievements), the engine's own: four quick rising notes and a held one, above
 * the songs' voices. Resident PCM, freed with bust_free(s->pcm). False when out of memory. */
bool bust_ui_sound_unlock(bust_sound *s);

#endif
