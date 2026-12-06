/* gltf_dancer.c — see gltf_dancer.h. */
#include "gltf_dancer.h"

#include <stdio.h>
#include <string.h>

#include "../format/gltf.h"
#include "../model/dancer_gltf.h"
#include "custom_stage.h"

static s8 identity_map[BUST_MAX_NODES];

bool bust_setup_load_gltf_body(bust_battle_setup *const s, bust_actor *const a, bust_char_def const *const d, char const *const path, char *const err, size_t const es)
{
	blob file;
	if (!blob_read_file(&file, path)) {
		snprintf(err, es, "cannot read %s", path); return false;
	}
	bust_gltf g;
	bool ok = bust_gltf_read(&g, file.data, file.size, err, es);
	blob_free(&file);
	if (!ok) {
		return false;
	}
	char dir[1024];
	snprintf(dir, sizeof dir, "%.1000s", path);
	char *const sl = strrchr(dir, '/');
	if (sl) {
		*sl = 0;
	} else {
		snprintf(dir, sizeof dir, ".");
	}
	bust_setup_free_gltf_body(s, a);
	int tim[64], w[64], h[64];
	for (int i = 0; i < g.image_count && i < 64; i++) {
		tim[i] = -1; w[i] = h[i] = 1;
		if (a->gltf_tex_count >= BUST_ACTOR_GLTF_TEX) {
			bust_warnf("glTF dancer %s: more than %d images\n", d->code, BUST_ACTOR_GLTF_TEX); break;
		}
		u32 id = 0;
		if (g.image[i].data) {
			id = bust_setup_upload_image(s, g.image[i].data, g.image[i].size, &w[i], &h[i]);
		} else if (g.image[i].uri[0]) {
			char ip[1400];
			snprintf(ip, sizeof ip, "%s/%s", dir, g.image[i].uri);
			blob im;
			if (blob_read_file(&im, ip)) {
				id = bust_setup_upload_image(s, im.data, im.size, &w[i], &h[i]); blob_free(&im);
			}
		}
		if (!id) {
			bust_errorf("glTF dancer %s: image %d is not a readable PNG or JPEG\n", d->code, i); continue;
		}
		a->gltf_tex[a->gltf_tex_count] = id;
		tim[i] = a->gltf_tex_count++;
	}
	bust_dancer_gltf_opts o;
	memset(&o, 0, sizeof o);
	o.unit = d->model_unit > 0 ? d->model_unit : 1.0f;
	o.smooth = d->model_smooth;
	o.image_tim = tim;
	o.image_w = w;
	o.image_h = h;
	for (int k = 0; k < BUST_DANCER_CLIP_SLOTS; k++) {
		o.slot_anim[k] = -1;
		if (!d->clip_anim[k][0]) {
			continue;
		}
		for (int i = 0; i < g.animation_count; i++) {
			if (!strcmp(g.animation[i].name, d->clip_anim[k])) {
				o.slot_anim[k] = i; break;
			}
		}
		if (o.slot_anim[k] < 0) {
			bust_warnf("glTF dancer %s: no animation %s for clip %d\n", d->code, d->clip_anim[k], k);
		}
	}
	bust_mesh_free(&a->mesh);
	bust_anim_free(&a->anim);
	ok = bust_dancer_from_gltf(&a->mesh, &a->anim, &g, &o, err, es);
	bust_gltf_free(&g);
	if (!ok) {
		bust_setup_free_gltf_body(s, a); return false;
	}
	for (int i = 0; i < BUST_MAX_NODES; i++) {
		identity_map[i] = (s8)i;
	}
	a->node_map = identity_map;
	a->node_map_count = a->mesh.node_count;
	return true;
}

void bust_setup_free_gltf_body(bust_battle_setup *const s, bust_actor *const a)
{
	for (int i = 0; i < a->gltf_tex_count; i++) {
		if (a->gltf_tex[i]) {
			bust_gfx_free_texture(s->r, a->gltf_tex[i]);
		}
	}
	a->gltf_tex_count = 0;
}
