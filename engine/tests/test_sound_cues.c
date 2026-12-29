/* test_sound_cues.c — the SEDT cue tables resolve to clips (SfxEntry.cue, 0x80034bbc). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/format/assets.h"
#include "../src/format/formats.h"
#include "../src/format/sfx.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

typedef struct { int plays; u32 frames, rate; int volume; int slot; } rec;

static void record(void *const user, int const slot, s16 const *const pcm, u32 const frames, u32 const rate, int const volume)
{
	(void)pcm;
	rec *const r = (rec *)user;
	r->plays++; r->frames = frames; r->rate = rate; r->volume = volume; r->slot = slot;
}

void ex_record(void *const user, int const slot, s16 const *pcm, u32 const frames, u32 const rate, s32 loop, int const l, int const r)
{
	(void)pcm; (void)rate;
	struct { int plays, slot; s32 loop; int l, r; u32 frames; } *e = user;
	e->plays++; e->slot = slot; e->loop = loop; e->l = l; e->r = r; e->frames = frames;
}

typedef struct { int plays, slot; s32 loop; int l, r; u32 frames, decoded; } vagrec;

static void vag_record(void *const user, int const slot, u8 const *const vag, u32 const size, u32 const frames, u32 const rate, s32 const loop,
	int const l, int const r)
{
	(void)rate;
	vagrec *const g = user;
	g->plays++; g->slot = slot; g->loop = loop; g->l = l; g->r = r; g->frames = frames;
	g->decoded = vag_measure(vag, size, NULL);
}

static bust_sound_cue const *cue_of(bust_sound_bank const *const b, u16 const cue)
{
	for (int i = 0; i < b->cue_count; i++) {
		if (b->cues[i].cue == cue) {
			return &b->cues[i];
		}
	}
	return NULL;
}

int main(int const argc, char **const argv)
{
	printf("test: the sound cues\n");
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	bust_archive *const jo = bust_assets_archive(a, "DFS1/JOCYUS_E.DFS");
	bust_sound_bank ann;
	CHECK(jo && bust_archive_sounds(jo, 0, &ann), "the announcer bank decodes");
	if (!jo) {
		return 1;
	}

	/* The announcer's bank: 28 clips and 38 cues (0x00..0x25), the UI and battle cues. */
	CHECK(ann.count == 28 && ann.cue_count == 38, "28 clips, 38 cues (%d, %d)", ann.count, ann.cue_count);
	/* a clip's length and loop come from its blocks' flags (vag_measure): the decode's own count and loop */
	for (int i = 0; i < ann.count; i++) {
		bust_sound const *c = &ann.sounds[i];
		s16 *pcm = malloc((size_t)c->src_size * 2 * sizeof(s16));
		s32 loop = -2;
		u32 const got = vag_decode_loop(c->src, c->src_size, pcm, c->src_size * 2, &loop);
		CHECK(got == c->frames && loop == c->loop_start, "clip %d: %u frames, loop %d (the decode: %u, %d)", i, c->frames, c->loop_start, got, loop);
		free(pcm);
	}
	u16 const ids[] = { 0x0f, 0x15, 0x1f, 0x20, 0x23, 0x24 };
	for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
		bust_sound_cue const *const c = cue_of(&ann, ids[i]);
		CHECK(c && c->sound >= 0 && c->sound < ann.count && c->rate > 4000 && c->rate < 48000 && c->volume == 127,
			"cue %#x resolves to a clip at a plausible rate", ids[i]);
	}
	/* Length checks (frames / rate): the menu-move tick is short, the level-up jingle long. */
	bust_sound_cue const *const mv = cue_of(&ann, 0x1f), *const lv = cue_of(&ann, 0x20);
	if (mv && lv) {
		double const tm = (double)ann.sounds[mv->sound].frames / mv->rate, tl = (double)ann.sounds[lv->sound].frames / lv->rate;
		CHECK(tm < 0.4 && tl > 1.5, "the menu tick is short (%.2f s) and the level-up long (%.2f s)", tm, tl);
	}

	/* The player: a cue goes to the first bank that has it, at its rate. */
	bust_sound_bank const *const banks[1] = { &ann };
	bust_sfx *const sfx = bust_sfx_create_banks(banks, NULL, 1);
	rec r;
	memset(&r, 0, sizeof(r));
	bust_sfx_set_player(sfx, record, &r);
	CHECK(bust_sfx_play_cue(sfx, 0x24, BUST_SFX_SIDE_ANY, -1, -1) && r.plays == 1, "cue 0x24 plays");
	{   /* the default volume 127 is the mixer's 128 times the bank's, program's and tone's volumes (test_sfx_gain.c) */
		bust_sound_cue const *const c24 = cue_of(&ann, 0x24);
		int const want = c24 ? (int)(128.0f * (f32)c24->gain / (f32)BUST_SOUND_GAIN_FULL + 0.5f) : -1;
		CHECK(r.volume == want, "the default volume 127 is the mixer's 128 x the cue's factors: %d (%d)", want, r.volume);
	}
	CHECK(bust_sfx_play_cue(sfx, 0x15, BUST_SFX_SIDE_ANY, 0x17, -1) && r.slot == 0x17, "the announcer slot is passed on so the mixer can cut the last voice");
	r.plays = 1;
	CHECK(!bust_sfx_play_cue(sfx, 0x7777, BUST_SFX_SIDE_ANY, -1, -1) && r.plays == 1, "an unknown cue is dropped");
	/* The crowd ambience: cues 0xc / 0xd are the looping clip (VAG loop flags), panned by their levels. */
	{
		typedef struct { int plays, slot; s32 loop; int l, r; u32 frames; } exrec;
		exrec e;
		memset(&e, 0, sizeof(e));
		bust_sfx_set_player_ex(sfx, ex_record, &e);
		CHECK(bust_sfx_play_cue_ex(sfx, 0xc, BUST_SFX_SIDE_ANY, 0x15, 7, 0) && e.plays == 1, "cue 0xc plays");
		bust_sound_cue const *const cc = cue_of(&ann, 0xc);
		int const want = cc ? (int)(7.0f * (f32)cc->gain / (f32)BUST_SOUND_GAIN_FULL + 0.5f) : -1;
		CHECK(e.slot == 0x15 && e.loop >= 0 && e.l == want && e.r == 0 && e.frames == 17612, "the ambience loops (loop %d) on slot 0x15 (%d, %d; want %d, 0)", e.loop, e.l, e.r, want);
	}
	bust_sfx_destroy(sfx);

	/* A dancer's file has voice banks with their own cue ids, and the stage's SEDT has
	 * seven banks (cues 0x4200.. and 0x3000 six times). */
	bust_archive *const pl = bust_assets_archive(a, "PLAYER1E/P_FRIEA1.DFS");
	bust_sound_bank v;
	CHECK(pl && bust_archive_sounds(pl, 6, &v) && v.cue_count == 7 && cue_of(&v, 0x1100), "FRIE's voice bank has cues 0x1100..0x1106");
	bust_sound_bank_free(&v);
	/* ROBO's shots (0x1b02, the attack effect's named slot): the sample's loop is kept, so it repeats until the effect
	 * stops the slot; on any slot it plays once */
	{
		bust_archive *const ro = bust_assets_archive(a, "PLAYER1E/P_ROBOA1.DFS");
		bust_sound_bank rb;
		CHECK(ro && bust_archive_sounds(ro, 6, &rb), "ROBO's bank decodes");
		bust_sound_bank const *const rbs[1] = { &rb };
		bust_sfx *const rs = bust_sfx_create_banks(rbs, NULL, 1);
		typedef struct { int plays, slot; s32 loop; int l, r; u32 frames; } exrec;
		exrec e;
		rec r1;
		memset(&e, 0, sizeof e);
		memset(&r1, 0, sizeof r1);
		bust_sfx_set_player(rs, record, &r1);
		bust_sfx_set_player_ex(rs, ex_record, &e);
		CHECK(bust_sfx_play_cue(rs, 0x1b02, BUST_SFX_SIDE_ANY, 28, -1) && e.plays == 1 && r1.plays == 0 && e.loop == 616 && e.slot == 28,
			"the shots loop from sample 616 on their slot (%d, %d)", e.plays, e.loop);
		CHECK(bust_sfx_play_cue(rs, 0x1b02, BUST_SFX_SIDE_ANY, -1, -1) && r1.plays == 1 && e.plays == 1, "on any slot once");
		/* a player of stored clips takes the cue as the bank keeps it: the same count, loop and levels, and blocks that
		 * decode to the samples the other players were given */
		vagrec g;
		memset(&g, 0, sizeof g);
		exrec const before = e;
		bust_sfx_set_player_vag(rs, vag_record, &g);
		CHECK(bust_sfx_play_cue(rs, 0x1b02, BUST_SFX_SIDE_ANY, 28, -1) && g.plays == 1 && e.plays == before.plays && g.loop == 616 && g.slot == 28
			&& g.frames == before.frames && g.l == before.l && g.r == before.r,
			"the shots go to the player of stored clips as they are kept (%d plays, loop %d, %u frames, %d / %d)", g.plays, g.loop,
			g.frames, g.l, g.r);
		CHECK(g.decoded == g.frames, "their blocks hold the clip's %u samples (%u)", g.frames, g.decoded);
		CHECK(bust_sfx_play_cue(rs, 0x1b02, BUST_SFX_SIDE_ANY, -1, -1) && g.plays == 2 && g.loop == -1 && r1.plays == 1, "and once on any slot");
		bust_sfx_destroy(rs);
		bust_sound_bank_free(&rb);
	}
	bust_archive *const st = bust_assets_archive(a, "STAGEE/ST_FRIE.DFS");
	bust_sound_bank sb;
	CHECK(st && bust_archive_sounds(st, 1, &sb), "the stage's SEDT decodes");
	int n3000 = 0, nb = 0;
	for (int i = 0; i < sb.cue_count; i++) {
		if (sb.cues[i].cue == 0x3000) {
			n3000++;
		}
		if (sb.cues[i].bank + 1 > nb) {
			nb = sb.cues[i].bank + 1;
		}
	}
	CHECK(n3000 == 6 && nb == 7 && cue_of(&sb, 0x4200), "stage: seven banks, six start cues, cue 0x4200 (%d, %d)", n3000, nb);
	bust_sound_bank_free(&sb);

	bust_sound_bank_free(&ann);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
