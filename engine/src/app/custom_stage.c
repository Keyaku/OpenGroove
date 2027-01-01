/* custom_stage.c — see custom_stage.h. */
#include "../script/custom_stage.h"
#include "custom_stage.h"

#include <stdio.h>
#include <string.h>

#include "../format/gltf.h"
#include "../format/music.h"
#include "../model/mesh_gltf.h"
#include "../pack/jpeg.h"
#include "../script/stage_geometry.h"
#include "upload.h"

u32 bust_setup_upload_image(bust_battle_setup *const s, u8 const *const png, size_t size, int *w, int *h)
{
	return bust_upload_image(s->r, png, size, w, h);
}

/* The .glb's animation (the definition's `animation` by name, else its first) sampled at 30 keys a second over its
 * duration (up to two minutes): every mesh node's local matrix, its channels' TRS where it has them, its own matrix where
 * not, translations x unit; played looping by the stage's tick (stage_behaviours.c). */
static void sample_clip(bust_stage *st, bust_gltf const *g, bust_mesh const *m, f32 unit, char const *const want)
{
	bust_free(st->clip.local);
	memset(&st->clip, 0, sizeof st->clip);
	int an = -1;
	for (int i = 0; i < g->animation_count && an < 0; i++) {
		if (want && want[0] && !strcmp(g->animation[i].name, want)) {
			an = i;
		}
	}
	if (an < 0 && g->animation_count && !(want && want[0])) {
		an = 0;
	}
	if (an < 0 || g->animation[an].duration <= 0) {
		return;
	}
	bust_gltf_animation const *a = &g->animation[an];
	int ord[BUST_MAX_NODES];
	int const nn = bust_mesh_gltf_order(g, ord, BUST_MAX_NODES);
	if (nn != m->node_count) {
		return;
	}
	f32 const fps = 30.0f, dur = a->duration > 120.0f ? 120.0f : a->duration;
	int const keys = (int)(dur * fps) + 1;
	st->clip.local = bust_calloc((size_t)keys * (size_t)nn, sizeof *st->clip.local);
	if (!st->clip.local) {
		return;
	}
	for (int j = 0; j < nn; j++) {
		bust_gltf_node const *const gn = &g->node[ord[j]];
		int ch[3] = { -1, -1, -1 };
		for (int c = 0; c < a->channel_count; c++) {
			if (a->channel[c].node == ord[j] && a->channel[c].path < 3) {
				ch[a->channel[c].path] = c;
			}
		}
		for (int k = 0; k < keys; k++) {
			f32 mm[16];
			if (ch[0] < 0 && ch[1] < 0 && ch[2] < 0) {
				memcpy(mm, gn->matrix, sizeof mm);
			} else {
				f32 t[3] = { gn->t[0], gn->t[1], gn->t[2] }, q[4] = { gn->r[0], gn->r[1], gn->r[2], gn->r[3] }, sc[3] = { gn->s[0], gn->s[1], gn->s[2] };
				f32 const tt = (f32)k / fps;
				if (ch[0] >= 0) {
					bust_gltf_sample(&a->channel[ch[0]], tt, t);
				}
				if (ch[1] >= 0) {
					bust_gltf_sample(&a->channel[ch[1]], tt, q);
				}
				if (ch[2] >= 0) {
					bust_gltf_sample(&a->channel[ch[2]], tt, sc);
				}
				bust_gltf_trs_matrix(mm, t, q, sc);
			}
			mat4 o = mat_identity();
			for (int r = 0; r < 4; r++) {
				for (int c = 0; c < 4; c++) {
					o.m[r][c] = mm[c * 4 + r];
				}
			}
			for (int r = 0; r < 3; r++) {
				o.m[r][3] *= unit;
			}
			st->clip.local[(size_t)k * (size_t)nn + (size_t)j] = o;
		}
	}
	st->clip.keys = keys;
	st->clip.nodes = nn;
	st->clip.fps = fps;
	st->clip.duration = dur;
}

/* The definition's own camera path over the stage's. */
static void apply_camera(bust_battle_setup *const s, char const *code)
{
	size_t n = 0;
	u8 *raw = bust_custom_stage_camera(code, &n);
	if (!raw) {
		return;
	}
	bust_stage *st = &s->stage;
	bust_cam_path cam;
	if (bust_cam_parse(&cam, raw, n) <= 0) {
		bust_errorf("custom stage %s: a bad camera path\n", code); bust_free(raw); return;
	}
	bust_cam_free(&st->cam);
	bust_free(st->cam_owned);
	st->cam_owned = raw;
	st->cam = cam;
	st->has_cam = true;
	st->cam_raw = raw;
	st->cam_raw_size = (u32)n;
}

bool bust_setup_apply_custom_stage(bust_battle_setup *const s, char const *code)
{
	apply_camera(s, code);
	bust_custom_stage def;
	if (!bust_custom_stage_get(code, &def) || !def.mesh[0]) {
		return false;
	}
	blob file;
	if (!blob_read_file(&file, def.mesh)) {
		bust_errorf("custom stage %s: cannot read %s\n", code, def.mesh); return false;
	}
	bust_gltf g;
	char err[160] = "";
	bool ok = bust_gltf_read(&g, file.data, file.size, err, sizeof err);
	blob_free(&file);
	if (!ok) {
		bust_errorf("custom stage %s: %s: %s\n", code, def.mesh, err); return false;
	}
	bust_stage *st = &s->stage;
	st->custom_tim0 = st->tim_count;
	int tim[64], w[64], h[64];
	for (int i = 0; i < g.image_count && i < 64; i++) {
		tim[i] = -1; w[i] = h[i] = 1;
		if (st->tim_count >= BUST_MAX_STAGE_TIM) {
			bust_warnf("custom stage %s: more than %d TIMs\n", code, BUST_MAX_STAGE_TIM); break;
		}
		u32 id = 0;
		if (g.image[i].data) {
			id = bust_setup_upload_image(s, g.image[i].data, g.image[i].size, &w[i], &h[i]);
		} else if (g.image[i].uri[0]) {
			char path[2100];
			snprintf(path, sizeof path, "%s/%s", def.dir, g.image[i].uri);
			blob im;
			if (blob_read_file(&im, path)) {
				id = bust_setup_upload_image(s, im.data, im.size, &w[i], &h[i]); blob_free(&im);
			}
		}
		if (!id) {
			bust_errorf("custom stage %s: image %d is not a readable PNG or JPEG\n", code, i); continue;
		}
		st->tim_texture[st->tim_count] = id;
		tim[i] = st->tim_count++;
	}
	bust_mesh m;
	ok = bust_mesh_from_gltf(&m, &g, def.unit, tim, w, h, err, sizeof err);
	if (ok) {
		sample_clip(st, &g, &m, def.unit, def.animation);
	}
	bust_gltf_free(&g);
	if (!ok) {
		bust_errorf("custom stage %s: %s\n", code, err); bust_mesh_free(&m); return false;
	}
	bust_mesh_free(&st->mesh);
	st->mesh = m;
	return true;
}

void bust_setup_sound_files(bust_sound_bank *const b, u16 const *cues, char const (*paths)[1024], int const *vols, int n, char const *const who)
{
	memset(b, 0, sizeof *b);
	if (n <= 0) {
		return;
	}
	b->sounds = bust_calloc((size_t)n, sizeof(bust_sound));
	b->cues = bust_calloc((size_t)n, sizeof(bust_sound_cue));
	if (!b->sounds || !b->cues) {
		bust_sound_bank_free(b); memset(b, 0, sizeof *b); return;
	}
	for (int i = 0; i < n; i++) {
		s16 *st = NULL;
		u32 frames = 0, rate = 0;
		if (!bust_audio_file_decode(paths[i], &st, &frames, &rate) || !frames) {
			bust_errorf("%s: sound %s is neither a 16-bit FLAC nor a 16-bit PCM WAVE\n", who, paths[i]);
			bust_free(st);
			continue;
		}
		s16 *const mono = bust_alloc((size_t)frames * sizeof(s16));
		if (!mono) {
			bust_free(st); continue;
		}
		for (u32 k = 0; k < frames; k++) {
			mono[k] = (s16)(((s32)st[2 * k] + (s32)st[2 * k + 1]) / 2);
		}
		bust_free(st);
		bust_sound *const so = &b->sounds[b->count];
		memset(so, 0, sizeof *so);
		char const *const base = strrchr(paths[i], '/');
		snprintf(so->name, sizeof so->name, "%.31s", base ? base + 1 : paths[i]);
		so->pcm = mono;
		so->frames = frames;
		so->rate = rate;
		so->loop_start = -1;
		so->src_kind = BUST_SOUND_PCM;
		b->cues[b->cue_count++] = (bust_sound_cue){ cues[i], b->count, rate, vols[i], 0, BUST_SOUND_GAIN_FULL, 64, 64 };
		b->count++;
	}
}

/* A stage of its own's sounds (its `sounds`, STAGES.md): each file decoded to mono at its own rate, a cue each, into the stage's
 * bank (the round's sound players take it as any stage's). A file that does not decode is left out, said once. */
static void load_own_sounds(bust_battle_setup *const s, char const *code)
{
	enum { MAX = 64 };
	char (*const paths)[1024] = bust_calloc(MAX, sizeof *paths);
	u16 cues[MAX];
	int vols[MAX];
	memset(&s->sound_bank, 0, sizeof s->sound_bank);   /* the last round's was freed with it (as the disc stage's) */
	int const n = paths ? bust_custom_stage_sounds(code, cues, paths, vols, MAX) : 0;
	if (n > 0) {
		bust_setup_sound_files(&s->sound_bank, cues, (char const (*)[1024])paths, vols, n, code);
	}
	bust_free(paths);
}

bool bust_setup_load_own_stage(bust_battle_setup *const s, char const *code)
{
	bust_stage *st = &s->stage;
	memset(st, 0, sizeof *st);
	bust_custom_stage def;
	if (!bust_custom_stage_get(code, &def)) {
		snprintf(s->load_error, sizeof s->load_error, "NO DEFINITION OF STAGE %.40s", code); return false;
	}
	/* the definition's images: the stage's TIMs 0.. (custom_tim0 0: a floor or panorama names image k as -1 - k) */
	char (*const paths)[1024] = bust_calloc(BUST_MAX_STAGE_TIM, sizeof *paths);
	int const ni = paths ? bust_custom_stage_images(code, paths, BUST_MAX_STAGE_TIM) : 0;
	int tim[BUST_MAX_STAGE_TIM], w[BUST_MAX_STAGE_TIM], h[BUST_MAX_STAGE_TIM];
	for (int i = 0; i < ni; i++) {
		tim[i] = -1; w[i] = h[i] = 1;
		blob im;
		u32 id = 0;
		if (blob_read_file(&im, paths[i])) {
			id = bust_setup_upload_image(s, im.data, im.size, &w[i], &h[i]); blob_free(&im);
		}
		if (!id) {
			bust_errorf("stage %s: image %s is not a readable PNG or JPEG\n", code, paths[i]); continue;
		}
		st->tim_texture[st->tim_count] = id;
		tim[i] = st->tim_count++;
	}
	bust_free(paths);
	st->custom_tim0 = 0;
	char err[200] = "";
	bool ok;
	if (def.geometry) {
		ok = bust_stage_geometry_build(code, &st->mesh, tim, w, h, ni, err, sizeof err);
	} else if (def.mesh[0]) {
		ok = bust_setup_apply_custom_stage(s, code);   /* the .glb's images after the definition's */
		st->custom_tim0 = 0;   /* the definition's images stay -1 - k for the floor and the panorama */
	} else {
		ok = false; snprintf(err, sizeof err, "neither a mesh nor a geometry function");
	}
	if (!ok) {
		if (err[0]) {
			bust_errorf("stage %s: %s\n", code, err);
		}
		snprintf(s->load_error, sizeof s->load_error, "STAGE %.20s DOES NOT LOAD", code);
		return false;
	}
	if (def.geometry) {
		apply_camera(s, code);   /* (apply_custom_stage did it for a .glb) */
	}
	load_own_sounds(s, code);
	return true;
}
