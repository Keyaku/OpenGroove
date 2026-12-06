/* test_ui_sounds.c — the engine's front-end sounds (app/ui_sounds.h): the select bank's four cues, each a sound that is
 * heard, does not clip and ends at rest. No disc needed. */
#include <stdlib.h>

#include "../src/app/ui_sounds.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(void)
{
	bust_sound_bank b;
	CHECK(bust_ui_sounds_bank(&b), "the bank builds");
	CHECK(b.count == 6 && b.cue_count == 6, "six sounds, six cues (%d, %d)", b.count, b.cue_count);
	static u16 const cues[4] = { 0x100, 0x101, 0x102, 0x103 };
	static f64 const len_min[4] = { 0.2, 0.03, 0.4, 0.6 }, len_max[4] = { 0.4, 0.1, 0.7, 1.0 };
	for (int i = 0; i < b.cue_count && i < 4; i++) {
		bust_sound_cue const *c = &b.cues[i];
		CHECK(c->cue == cues[i] && c->sound == i && c->rate == BUST_UI_SOUND_RATE && c->volume > 0, "cue %d is 0x%x", i, cues[i]);
		bust_sound const *const s = &b.sounds[c->sound];
		f64 const secs = (f64)s->frames / s->rate;
		CHECK(s->pcm && secs >= len_min[i] && secs <= len_max[i], "cue 0x%x lasts %.3f s", cues[i], secs);
		int peak = 0;
		for (u32 k = 0; s->pcm && k < s->frames; k++) {
			int const v = abs(s->pcm[k]);
			if (v > peak) {
				peak = v;
			}
		}
		CHECK(peak > 6000 && peak < 32767, "cue 0x%x is heard and does not clip (peak %d)", cues[i], peak);
		CHECK(s->pcm && abs(s->pcm[s->frames - 1]) < 64, "cue 0x%x ends at rest (%d)", cues[i], s->pcm ? s->pcm[s->frames - 1] : 0);
		CHECK(s->loop_start == -1, "cue 0x%x plays once", cues[i]);
	}
	bust_sound_bank_free(&b);

	/* the announcer bank without the disc's: the battle's non-voice cues and the result jingles, each heard, unclipped,
	 * ending at rest (no sound_files.bdat in the engine's own data: nothing from files) */
	CHECK(bust_announcer_fallback_bank(&b), "the announcer bank builds");
	static u16 const want[] = { 0x00, 0x04, 0x08, 0x0f, 0x10, 0x11, 0x12, 0x15, 0x1f, 0x20, 0x23, 0x24 };
	for (size_t w = 0; w < sizeof want / sizeof want[0]; w++) {
		bust_sound_cue const *c = NULL;
		for (int i = 0; i < b.cue_count; i++) {
			if (b.cues[i].cue == want[w]) {
				c = &b.cues[i];
			}
		}
		CHECK(c != NULL, "cue 0x%x is there", want[w]);
		if (!c) {
			continue;
		}
		bust_sound const *const s = &b.sounds[c->sound];
		int peak = 0;
		for (u32 k = 0; s->pcm && k < s->frames; k++) {
			int const v = abs(s->pcm[k]);
			if (v > peak) {
				peak = v;
			}
		}
		CHECK(s->pcm && peak > 4000 && peak < 32767, "cue 0x%x is heard and does not clip (peak %d)", want[w], peak);
		CHECK(s->pcm && abs(s->pcm[s->frames - 1]) < 64, "cue 0x%x ends at rest", want[w]);
	}
	for (int i = 0; i < b.cue_count; i++) {
		CHECK(b.cues[i].cue != 0x13 && b.cues[i].cue != 0x1e, "no voice line is made (0x%x)", b.cues[i].cue);
	}
	bust_sound_bank_free(&b);
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
