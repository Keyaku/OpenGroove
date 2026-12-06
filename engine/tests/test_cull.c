/* test_cull.c — every mesh culls with one winding, as the original's packer tests NCLIP's sign the same way: posed on the
 * battle RAM's camera, the faces whose (shade-table) normals point at the camera survive the renderer's cull and the ones
 * facing away do not. */
#include <stdio.h>
#include <string.h>

#include "../src/app/camera.h"
#include "../src/app/scene.h"
#include "../src/format/assets.h"
#include "../src/model/stage.h"
#include "../src/script/content.h"
static bust_scene scene;
typedef struct { mat4 view, P; bust_mesh const *m; mat4 const *pose; bust_projection proj; vec3 eye; long fk, fc, ak, ac; } ctx;
static void face(bust_mesh_face const *const f, void *const u)
{
	ctx *const c = u;
	if (f->colour != BUST_FACE_SHADE || f->part) {
		return;
	}
	f32 sx[4], sy[4];
	vec3 wp[4];
	for (int k = 0; k < f->nverts; k++) {
		mat4 const W = mat_mul(c->view, mat_mul(c->P, c->pose[f->vnode[k]]));
		bust_projected pr;
		c->proj.project(&c->proj, &W, f->local[k], &pr, c->proj.user);
		sx[k] = pr.x; sy[k] = pr.y;
		wp[k] = mat_transform_point(mat_mul(c->P, c->pose[f->vnode[k]]), f->local[k]);
	}
	f64 area = 0;
	for (int k = 0; k < f->nverts; k++) {
		int const j = (k + 1) % f->nverts; area += (f64)sx[k] * sy[j] - (f64)sx[j] * sy[k];
	}
	bool const culled = area <= 0;   /* gfx_end with cull_cw (every mesh) */
	vec3 nl; bust_mesh_shade_normal(c->m, f->col[0], &nl);
	mat4 const R = mat_mul(c->P, c->pose[f->vnode[0]]);
	vec3 n = v3(R.m[0][0]*nl.x + R.m[0][1]*nl.y + R.m[0][2]*nl.z, R.m[1][0]*nl.x + R.m[1][1]*nl.y + R.m[1][2]*nl.z, R.m[2][0]*nl.x + R.m[2][1]*nl.y + R.m[2][2]*nl.z);
	vec3 const d = v3(c->eye.x - wp[0].x, c->eye.y - wp[0].y, c->eye.z - wp[0].z);
	bool const facing = n.x*d.x + n.y*d.y + n.z*d.z > 0;
	if (facing) {
		if (culled) {
			c->fc++;
		} else {
			c->fk++;
		}
	} else {
		if (culled) {
			c->ac++;
		} else {
			c->ak++;
		}
	}
}
static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)
int main(int const argc, char **const v)
{
	printf("test: the cull winding\n");
	if (argc < 2 || !v[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(v[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}   /* the node map is content */
	if (!as || !bust_assets_archive(as, "PLAYER2/P_FRIEA2.DFS")) {
		printf("no FRIE; skipped\nOK\n"); return 0;
	}
	bust_actor *const a = &scene.actors[0];
	memset(a, 0, sizeof *a);
	bust_archive *const ar = bust_assets_archive(as, "PLAYER2/P_FRIEA2.DFS");
	size_t s0, s1;
	u8 const *const e0 = bust_archive_raw(ar, 0, &s0), *const e1 = bust_archive_raw(ar, 1, &s1);
	bust_mesh_load(&a->mesh, e0, s0); bust_anim_load(&a->anim, e1, s1);
	a->node_map = bust_char_node_map("FRIE", &a->node_map_count);
	bust_actor_apply_clip(a, 60, 12);
	ctx c; memset(&c, 0, sizeof c);
	bust_camera_impl const cam = bust_camera_original();
	bust_camera_placement pl; pl.eye = v3(0, 752, 4000); pl.target = v3(0, 752, 0); pl.roll = 0;
	cam.build(&cam, &pl, &c.view, cam.user);
	f32 const k = 131.0f / 4096.0f;
	c.P = mat_mul(mat_translate(-855, 765, 295), mat_scale(k, k, k));
	c.m = &a->mesh; c.pose = a->pose; c.proj = bust_projection_original(); c.eye = pl.eye;
	bust_mesh_faces(&a->mesh, a->pose, NULL, NULL, face, &c);
	printf("  FRIE dancer: facing kept %ld culled %ld | away kept %ld culled %ld\n", c.fk, c.fc, c.ak, c.ac);
	CHECK(c.fk > 3 * c.fc && c.ac > 3 * c.ak, "the dancer's front faces survive the cull");
	bust_stage st;
	if (bust_stage_load(&st, bust_assets_archive(as, bust_assets_stage_path(as, "FRIE")))) {
		static mat4 rest[BUST_MAX_NODES];
		for (int n = 0; n < st.mesh.node_count; n++) {
			rest[n] = st.mesh.nodes[n].world;
		}
		memset(&c.fk, 0, 4 * sizeof(long));
		c.m = &st.mesh; c.pose = rest; c.P = mat_identity();
		bust_mesh_faces(&st.mesh, rest, NULL, NULL, face, &c);
		printf("  FRIE stage: facing kept %ld culled %ld | away kept %ld culled %ld\n", c.fk, c.fc, c.ak, c.ac);
		CHECK(c.fk > 2 * c.fc && c.ac > 3 * c.ak, "the stage's front faces survive the cull");
	}
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
