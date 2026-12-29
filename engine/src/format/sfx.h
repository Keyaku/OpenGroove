/* sfx.h — the sound effects.
 *
 * The stage's DFS holds a SEDT with the VAB/VAG pairs: the voice bank the
 * battle plays. The bank is decoded into named clips, and a sound effect
 * is a clip plus a volume.
 *
 * The original keys the sounds by a cue id; the bank's cue table (decoded
 * into bust_sound_cue) resolves it to a VAG. `bust_sfx_play` picks a clip by
 * its VAG index, the cue calls by the cue id. Volumes are 0..127 and the
 * mixer's 0..128.
 */
#ifndef BUST_FORMAT_SFX_H
#define BUST_FORMAT_SFX_H

#include "audio.h"
#include "formats.h"

typedef struct bust_sfx bust_sfx;

enum {
	BUST_SFX_MAX_BANKS = 16,
	BUST_SFX_SIDE_ANY = -1,
};

/* Creates the effect player over a decoded sound bank. The bank is not
 * owned: it must outlive the player. */
bust_sfx *bust_sfx_create(bust_sound_bank const *bank);
void bust_sfx_destroy(bust_sfx *m);

/* Creates the player over several banks, in the order the original registers
 * them (`sfx_bank_load`, 0x80034bbc): a cue is looked up in that order and the
 * first bank that has it plays it. `sides[i]` tags a bank with the dancer it
 * belongs to (0 or 1, or BUST_SFX_SIDE_ANY for the announcer and the stage);
 * a cue asked for with a side prefers that side's banks. The banks are not
 * owned. */
bust_sfx *bust_sfx_create_banks(bust_sound_bank const *const *banks, int const *sides, int count);

/* Chooses the bank the VAG-index API (`bust_sfx_play`) plays from; the first by default. */
void bust_sfx_set_vag_bank(bust_sfx *m, int index);

/* Plays cue `cue` (the original's SfxEntry.cue) at its default pitch; `volume`
 * 0..127, or -1 for the cue's default. Returns false when no bank has it. */
bool bust_sfx_play_cue(bust_sfx *m, u16 cue, int side, int slot, int volume);

/* The clip cue `cue` plays at its default pitch and volume, for a caller that places it in time itself: its samples (a copy,
 * bust_free), their count and rate, and the mixer's volume (0..128). NULL when no bank has it. */
s16 *bust_sfx_cue_clip(bust_sfx const *m, u16 cue, u32 *frames, u32 *rate, int *volume);

/* Plays a clip by its VAG index. Returns false if the bank has no such
 * clip. */
bool bust_sfx_play(bust_sfx *m, int vag, int volume);

/* The stage's master volume as a fraction (num / den) applied to every voice started afterwards. */
void bust_sfx_set_master(bust_sfx *m, int num, int den);

/* The number of clips in the bank. */
int bust_sfx_count(bust_sfx const *m);

/* The callback that plays a clip. */
typedef void (*bust_sfx_play_fn)(void *user, int slot, s16 const *pcm, u32 frames, u32 rate,
	int volume);

/* A voice with separate levels and a loop point (the crowd ambience). `vol_l` / `vol_r` 0..127. */
typedef void (*bust_sfx_play_ex_fn)(void *user, int slot, s16 const *pcm, u32 frames, u32 rate,
	s32 loop_start, int vol_l, int vol_r);
void bust_sfx_set_player_ex(bust_sfx *m, bust_sfx_play_ex_fn fn, void *user);
bool bust_sfx_play_cue_ex(bust_sfx *m, u16 cue, int side, int slot, int vol_l, int vol_r);

/* A clip handed over as the bank keeps it (SPU-ADPCM blocks: format/audio.h bust_sound `src`), for a player that decodes
 * it as it plays: with this player set, a cue or a clip kept that way goes here and nothing is decoded when it starts;
 * every other clip goes to the players of samples. `vol_l` / `vol_r` and `loop_start` as bust_sfx_play_ex_fn's. */
typedef void (*bust_sfx_play_vag_fn)(void *user, int slot, u8 const *vag, u32 size, u32 frames, u32 rate,
	s32 loop_start, int vol_l, int vol_r);
void bust_sfx_set_player_vag(bust_sfx *m, bust_sfx_play_vag_fn fn, void *user);

/* A cue's volume is libsnd's: its own (0..127) times the VAB's master, the program's and the tone's volumes over 127
 * each, with the tone's and the program's pans (format/audio.h bust_sound_cue gain, pan_tone, pan_prog). A named slot
 * (0..BUST_SFX_SLOTS-1) keeps the factors of the cue last started on it: a later volume for that slot (a fade, the
 * ambience's levels) is scaled by them here, as libsnd's voice volume calls apply them again. Untouched for a slot no
 * cue started. */
enum { BUST_SFX_SLOTS = 32 };
void bust_sfx_slot_volume(bust_sfx const *m, int slot, int *vol_l, int *vol_r);

/* The debug console's mute of one cue id (the battle still asks for it; nothing plays), and whether it is muted. */
void bust_sfx_mute_cue(u16 cue, bool mute);
bool bust_sfx_cue_muted(u16 cue);

/* Sets where the clips go. The platform's mixer is the usual one. */
void bust_sfx_set_player(bust_sfx *m, bust_sfx_play_fn fn, void *user);

#endif
