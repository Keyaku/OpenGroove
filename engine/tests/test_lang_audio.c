/* test_lang_audio.c — the five languages' announcer banks (JOCYUS_<lang>.DFS entry 0): the cue table and clips per language. */
#include <stdio.h>
#include <string.h>

#include "../src/format/assets.h"
#include "../src/format/lang.h"

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("test_lang_audio: skipped (give the disc tree)\n"); return 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	if (!a) {
		printf("FAIL: cannot open %s\n", argv[1]); return 1;
	}
	bust_sound_bank b[BUST_LANGS];
	int failures = 0;
	for (int l = 0; l < BUST_LANGS; l++) {
		bust_lang_set(l);
		memset(&b[l], 0, sizeof b[l]);
		bust_archive *const ar = bust_assets_archive(a, "DFS1/JOCYUS_E.DFS");
		if (!ar || !bust_archive_sounds(ar, 0, &b[l])) {
			printf("FAIL: language %d: no bank\n", l); failures++; continue;
		}
		printf("language %d: %d clips, %d cues\n", l, b[l].count, b[l].cue_count);
	}
	bust_lang_set(0);
	/* the stage banks (the SOUNDS entries of STAGE<lang>/ST_*.DFS): the same entries, clip counts and cue tables per stage */
	static char const *const stages[] = { "FRIE", "GAS", "HAM", "HEAT", "HIRO", "KAPO", "KERY", "KITY", "PINK", "ROBO", "STRI", "SYOW" };
	int stage_diff = 0, stage_same = 0;
	for (size_t si = 0; si < sizeof stages / sizeof stages[0]; si++) {
		char path[64];
		snprintf(path, sizeof path, "STAGEE/ST_%s.DFS", stages[si]);
		int cues[BUST_LANGS], clips[BUST_LANGS], n[BUST_LANGS];
		for (int l = 0; l < BUST_LANGS; l++) {
			bust_lang_set(l);
			cues[l] = clips[l] = n[l] = 0;
			bust_archive *const ar = bust_assets_archive(a, path);
			for (u32 i = 0; ar && i < bust_archive_count(ar); i++) {
				bust_sound_bank sb;
				if (bust_archive_kind(ar, i) != BUST_ENTRY_SOUNDS || !bust_archive_sounds(ar, i, &sb)) {
					continue;
				}
				n[l]++; cues[l] += sb.cue_count; clips[l] += sb.count;
				bust_sound_bank_free(&sb);
			}
		}
		for (int l = 1; l < BUST_LANGS; l++) {
			if (n[l] == n[0] && cues[l] == cues[0] && clips[l] == clips[0]) {
				stage_same++;
			} else {
				stage_diff++; printf("DIFF stage %s language %d: %d banks %d clips %d cues vs English %d / %d / %d\n", stages[si], l, n[l], clips[l], cues[l], n[0], clips[0], cues[0]);
			}
		}
	}
	printf("stage banks: %d language/stage pairs match English's bank, clip and cue counts, %d differ\n", stage_same, stage_diff);
	bust_lang_set(0);
	/* the cue -> clip table of every language against English's: the same cues on the same clips, level and bank; the pitch (the
	 * playback rate of the announcer lines) is each bank's own and is read from it, so a difference there is information only */
	for (int l = 1; l < BUST_LANGS; l++) {
		if (b[l].cue_count != b[0].cue_count || b[l].count != b[0].count) {
			printf("FAIL: language %d: %d cues / %d clips vs English's %d / %d\n", l, b[l].cue_count, b[l].count, b[0].cue_count, b[0].count);
			failures++;
			continue;
		}
		int rates = 0;
		for (int i = 0; i < b[0].cue_count; i++) {
			bust_sound_cue const *const e = &b[0].cues[i], *const c = &b[l].cues[i];
			if (e->cue != c->cue || e->sound != c->sound || e->volume != c->volume || e->bank != c->bank) {
				printf("FAIL: language %d cue 0x%x: sound %d vol %d bank %d vs English sound %d vol %d bank %d\n", l, c->cue, c->sound,
					c->volume, c->bank, e->sound, e->volume, e->bank);
				failures++;
			}
			if (e->rate != c->rate) {
				rates++;
			}
		}
		printf("language %d: the same %d cues on the same clips; %d play at another rate than English's\n", l, b[0].cue_count, rates);
	}
	for (int l = 0; l < BUST_LANGS; l++) {
		bust_sound_bank_free(&b[l]);
	}
	bust_assets_close(a);
	return failures ? 1 : 0;
}
