/* test_sfx_gain.c — a cue's volume as libsnd's key-on gives it (0x80043230): its own volume times the VAB's master,
 * the program's and the tone's volumes over 127 each, then the tone's and the program's pans; a named slot keeps those
 * factors for later volumes (format/sfx.h bust_sfx_slot_volume). No game data.
 */
#include <string.h>

#include "../src/format/sfx.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

typedef struct { int plays, slot, volume; } mono_rec;
typedef struct { int plays, slot, l, r; s32 loop; } ex_rec;

static void mono(void *const user, int const slot, s16 const *const pcm, u32 const frames, u32 const rate, int const volume)
{
	(void)pcm; (void)frames; (void)rate;
	mono_rec *const m = (mono_rec *)user;
	m->plays++; m->slot = slot; m->volume = volume;
}

static void ex(void *const user, int const slot, s16 const *const pcm, u32 const frames, u32 const rate, s32 const loop_start, int const vol_l, int const vol_r)
{
	(void)pcm; (void)frames; (void)rate;
	ex_rec *const e = (ex_rec *)user;
	e->plays++; e->slot = slot; e->l = vol_l; e->r = vol_r; e->loop = loop_start;
}

int main(void)
{
	static s16 pcm[64];
	bust_sound snd[2];
	memset(snd, 0, sizeof snd);
	snd[0].pcm = pcm; snd[0].frames = 64; snd[0].rate = 22050; snd[0].loop_start = -1;
	snd[1] = snd[0]; snd[1].loop_start = 8;
	bust_sound_cue cues[4] = {
		{ 0x4000, 0, 22050, 127, 0, 127 * 127 * 88, 64, 64 },   /* a tone at 88: HEAT's glass */
		{ 0x4001, 0, 22050, 100, 0, BUST_SOUND_GAIN_FULL, 32, 64 },   /* a tone panned half left */
		{ 0x4002, 1, 22050, 127, 0, 127 * 100 * 127, 127, 64 },   /* a looping tone hard right, program at 100 */
		{ 0x4003, 0, 22050, 127, 0, BUST_SOUND_GAIN_FULL, 64, 64 },   /* every layer full */
	};
	bust_sound_bank bank;
	memset(&bank, 0, sizeof bank);
	bank.sounds = snd; bank.count = 2; bank.cues = cues; bank.cue_count = 4;
	bust_sound_bank const *const banks[1] = { &bank };
	bust_sfx *sfx = bust_sfx_create_banks(banks, NULL, 1);
	mono_rec m; ex_rec e;
	memset(&m, 0, sizeof m); memset(&e, 0, sizeof e);
	bust_sfx_set_player(sfx, mono, &m);
	bust_sfx_set_player_ex(sfx, ex, &e);

	/* full layers: 127 is the mixer's 128 */
	CHECK(bust_sfx_play_cue(sfx, 0x4003, BUST_SFX_SIDE_ANY, -1, -1) && m.volume == 128, "all layers full: 128 (%d)", m.volume);
	/* a tone at 88: 128 x 88 / 127 */
	CHECK(bust_sfx_play_cue(sfx, 0x4000, BUST_SFX_SIDE_ANY, -1, -1) && m.volume == 89, "the tone's 88 of 127: 89 (%d)", m.volume);
	/* pan 32: the right side x 32 / 63, the left whole, through the stereo player, once */
	CHECK(bust_sfx_play_cue(sfx, 0x4001, BUST_SFX_SIDE_ANY, -1, -1) && e.plays == 1 && e.loop == -1
		&& e.l == 100 && e.r == 51, "pan 32: left 100, right 51, once (%d, %d, loop %d)", e.l, e.r, e.loop);
	/* a looping tone hard right on a named slot: the left silent, the program's 100 / 127 on the right */
	CHECK(bust_sfx_play_cue(sfx, 0x4002, BUST_SFX_SIDE_ANY, 0x15, -1) && e.plays == 2 && e.slot == 0x15 && e.loop == 8
		&& e.l == 0 && e.r == 101, "hard right, program 100: (0, 101) looping on 0x15 (%d, %d, loop %d)", e.l, e.r, e.loop);
	/* a later volume on that slot keeps the factors; a slot no cue started is untouched */
	int l = 64, r = 64;
	bust_sfx_slot_volume(sfx, 0x15, &l, &r);
	CHECK(l == 0 && r == 50, "the slot's later volume keeps the factors: (0, 50) (%d, %d)", l, r);
	l = r = 64;
	bust_sfx_slot_volume(sfx, 0x16, &l, &r);
	CHECK(l == 64 && r == 64, "an unused slot is untouched (%d, %d)", l, r);
	/* the explicit volumes of play_cue_ex take the factors too */
	CHECK(bust_sfx_play_cue_ex(sfx, 0x4000, BUST_SFX_SIDE_ANY, 0x16, 127, 0) && e.l == 89 && e.r == 0, "explicit (127, 0) at 88: (89, 0) (%d, %d)", e.l, e.r);
	bust_sfx_destroy(sfx);
	if (!failures) {
		printf("OK\n");
	}
	return failures ? 1 : 0;
}
