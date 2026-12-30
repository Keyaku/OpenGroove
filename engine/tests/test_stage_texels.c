/* test_stage_texels.c — where a stage's mesh faces read their texels. A face's UVs are its TIM's own, and the original
 * adds the TIM's place in its texture page to them for the packets (prim_template_build 0x80028148): so every textured
 * face of every stage lies on its TIM, and HAM's faces of TIM 2, the one TIM off its page's origin (row 130) that a
 * stage's mesh names, have the texels of the real game's own packets less that place.
 *
 * Capture: proprietary/re/ham/battle_ram_600.bin (or BUST_HAM_RAM), a RAM of the real game on HAM's stage; game data,
 * that part skipped without it.
 */
#include "../src/model/stage.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { TIM = 2, MOST = 4096 };

/* A face's corners in one number, whatever the order: the packets' corners are not in the mesh's. */
typedef struct {
	u64 key[MOST];
	int count;
} face_set;

static void add_face(face_set *const s, int const uv[4][2], int const corners, int const row)
{
	u16 c[4] = { 0 };
	for (int i = 0; i < corners; i++) {
		u16 const at = (u16)((uv[i][0] & 0xff) << 8 | (uv[i][1] & 0xff));
		int k = i;
		for (; k > 0 && c[k - 1] > at; k--) {
			c[k] = c[k - 1];
		}
		c[k] = at;
	}
	if (s->count < MOST) {
		s->key[s->count++] = ((u64)c[0] << 48 | (u64)c[1] << 32 | (u64)c[2] << 16 | c[3]) ^ (u64)(corners * 8 + row) * 0x9e3779b97f4a7c15u;
	}
}

static int by_key(void const *const a, void const *const b)
{
	u64 const x = *(u64 const *)a, y = *(u64 const *)b;
	return x < y ? -1 : x > y;
}

typedef struct {
	int w[BUST_MAX_STAGE_TIM], h[BUST_MAX_STAGE_TIM];
	int faces, outside;
	face_set *of_tim;   /* the faces of TIM */
} stage_check;

static void face(bust_mesh_face const *const f, void *const user)
{
	stage_check *const c = user;
	if (!f->textured || f->tim < 0 || f->tim >= BUST_MAX_STAGE_TIM) {
		return;
	}
	c->faces++;
	int uv[4][2] = { { 0 } };
	bool in = true;
	for (int i = 0; i < f->nverts; i++) {
		uv[i][0] = (int)f->u[i]; uv[i][1] = (int)f->v[i];
		in = in && uv[i][0] >= 0 && uv[i][1] >= 0 && uv[i][0] < c->w[f->tim] && uv[i][1] < c->h[f->tim];
	}
	c->outside += !in;
	if (c->of_tim && f->tim == TIM) {
		add_face(c->of_tim, (int const (*)[2])uv, f->nverts, (int)f->clut_row);
	}
}

static bool check_stage(bust_assets *const a, char const *const code, face_set *const of_tim, u16 place[4], u16 clut[2])
{
	char path[64];
	snprintf(path, sizeof path, "STAGEE/ST_%s.DFS", code);
	bust_archive *const ar = bust_assets_archive(a, path);
	static bust_stage st;
	if (!ar || !bust_stage_load(&st, ar)) {
		return false;
	}
	stage_check c = { .of_tim = of_tim };
	for (int i = 0; i < st.tim_count; i++) {
		u32 flags;
		u16 r[4];
		if (bust_archive_tim_place(ar, st.tims[i].res_index, &flags, r)) {
			c.w[i] = r[2] * st.tims[i].px_per_hw;
			c.h[i] = r[3];
			if (i == TIM && place) {
				memcpy(place, r, sizeof r);
				size_t size = 0;
				u8 const *const d = bust_archive_raw(ar, st.tims[i].res_index, &size);
				if (d && size >= 16) {   /* the palette block's place, after its length */
					clut[0] = rd16(d + 12); clut[1] = rd16(d + 14);
				}
			}
		}
	}
	bust_face_texmap tm;
	bust_stage_face_texmap(&st, &tm);
	bust_mesh_faces(&st.mesh, NULL, &tm, NULL, face, &c);
	printf("%s: %d textured faces\n", code, c.faces);
	CHECK(c.faces > 0 && c.outside == 0, "%s: %d of %d faces read outside their TIM", code, c.outside, c.faces);
	bust_stage_free(&st);
	return true;
}

/* The packets of the RAM drawn from TIM's page under one of its palette rows, their texels less the TIM's place. */
static void packets(u8 const *const ram, size_t const size, u16 const place[4], u16 const clut[2], face_set *const out)
{
	int const page = place[0] / 64 + place[1] / 256 * 16;
	for (size_t at = 0; at + 52 <= size; at += 4) {
		u8 const code = ram[at + 7] & 0xfc;   /* the packet's code, over its first colour: a textured three or four corners, flat or shaded */
		if (code != 0x24 && code != 0x2c && code != 0x34 && code != 0x3c) {
			continue;
		}
		int const corners = code & 8 ? 4 : 3, step = code & 0x10 ? 12 : 8;
		size_t const uv0 = at + 12;
		int const row = (rd16(ram + uv0 + 2) >> 6) - clut[1];
		if ((rd16(ram + uv0 + 2) & 0x3f) != clut[0] / 16 || row < 0 || row > 3 || (rd16(ram + uv0 + (size_t)step + 2) & 0x1f) != page) {
			continue;
		}
		int uv[4][2] = { { 0 } };
		for (int i = 0; i < corners; i++) {
			uv[i][0] = ram[uv0 + (size_t)(i * step)] - place[0] % 64 * 4;
			uv[i][1] = ram[uv0 + (size_t)(i * step) + 1] - place[1] % 256;
		}
		add_face(out, (int const (*)[2])uv, corners, row);
	}
}

int main(int const argc, char **const argv)
{
	bust_assets *const a = argc > 1 && argv[1][0] ? bust_assets_open(argv[1]) : NULL;
	if (!a) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	static char const *const codes[] = { "HEAT", "FRIE", "KERY", "HIRO", "PINK", "KAPO", "KITY", "GAS", "SYOW", "STRI", "ROBO" };
	for (size_t i = 0; i < sizeof codes / sizeof *codes; i++) {
		CHECK(check_stage(a, codes[i], NULL, NULL, NULL), "%s loads", codes[i]);
	}
	static face_set mesh, ram_faces;
	u16 place[4] = { 0 }, clut[2] = { 0 };
	CHECK(check_stage(a, "HAM", &mesh, place, clut), "HAM loads");
	CHECK(place[1] % 256 == 130 && mesh.count > 200, "HAM's TIM %d lies at row 130 of its page (%d), %d faces", TIM, place[1] % 256, mesh.count);

	char root[1024], path[1200] = "";
	char const *const env = getenv("BUST_HAM_RAM");
	if (env && *env) {
		snprintf(path, sizeof path, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(path, sizeof path, "%s/proprietary/re/ham/battle_ram_600.bin", root);
	}
	blob ram = { 0 };
	if (!path[0] || !blob_read_file(&ram, path)) {
		printf("no RAM of HAM's stage: the packets skipped\n");
	} else {
		packets(ram.data, ram.size, place, clut, &ram_faces);
		/* the game builds two pools of packets, one a frame shown: each of the mesh's faces is there twice */
		qsort(mesh.key, (size_t)mesh.count, sizeof *mesh.key, by_key);
		qsort(ram_faces.key, (size_t)ram_faces.count, sizeof *ram_faces.key, by_key);
		int same = 0;
		for (int i = 0; i < mesh.count && 2 * i + 1 < ram_faces.count; i++) {
			same += ram_faces.key[2 * i] == mesh.key[i] && ram_faces.key[2 * i + 1] == mesh.key[i];
		}
		CHECK(ram_faces.count == 2 * mesh.count && same == mesh.count, "the real game's packets: %d for %d faces, %d the same", ram_faces.count, mesh.count, same);
		blob_free(&ram);
	}
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures != 0;
}
