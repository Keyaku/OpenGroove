/* test_char_materials.c — the dancers' face materials against their texture files (.claude/docs/Rendering.md "A dancer's
 * own texture pages"): a textured face's flag names one of the dancer's own TIMs (b0 & 0x1f, prim_template_build
 * 0x80028148), the archive entry that many after the body atlas. For every dancer, costume and side: that entry is a
 * TIM, the face's texels lie inside it and its CLUT row is one of the TIM's; and the face list gives each material its
 * own texture. Skipped without a disc. */
#include "../src/app/battle_setup.h"
#include "../src/game/roster.h"
#include "../src/model/model.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { MATS = 3 };
typedef struct {
	bust_texture tim[MATS];
	bool have[MATS];
	int faces[MATS], outside, no_tim, bad_row, wrong_tex;
} tally;

static void face(bust_mesh_face const *const f, void *const user)
{
	tally *const t = user;
	if (!f->textured) {
		return;
	}
	if (f->tim < 0 || f->tim >= MATS || !t->have[f->tim]) {
		t->no_tim++; return;
	}
	bust_texture const *const x = &t->tim[f->tim];
	t->faces[f->tim]++;
	if (f->texture != (u32)(f->tim + 1)) {
		t->wrong_tex++;
	}
	if (f->clut_row >= x->clut_count) {
		t->bad_row++;
	}
	for (int k = 0; k < f->nverts; k++) {
		if (f->u[k] < 0 || f->v[k] < 0 || f->u[k] > (f32)x->w || f->v[k] > (f32)x->h) {
			t->outside++; break;
		}
	}
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	int files = 0, third = 0;
	for (int id = 0; id < bust_roster_count(); id++) {
		if (!bust_roster_has(id)) {
			continue;
		}
		for (int costume = 0; costume < 2; costume++) {
			for (int side = 0; side < 2; side++) {
				char mp[96], tp[96];
				if (!bust_roster_path(mp, sizeof mp, id, side, costume, false) || !bust_roster_path(tp, sizeof tp, id, side, costume, true)) {
					continue;
				}
				bust_archive *mar = bust_assets_archive(as, mp), *const tar = bust_assets_archive(as, tp);
				if (!mar || !tar) {
					continue;
				}
				size_t n = 0;
				u8 const *e = bust_archive_raw(mar, 0, &n);
				bust_mesh m;
				memset(&m, 0, sizeof m);
				if (!e || !bust_mesh_load(&m, e, n)) {
					CHECK(false, "%s loads", mp); continue;
				}
				static tally t;
				memset(&t, 0, sizeof t);
				int const atlas = bust_char_atlas_entry(tar);
				CHECK(atlas >= 0, "%s has a body atlas", tp);
				for (int k = 0; k < MATS && atlas >= 0; k++) {
					t.have[k] = (u32)(atlas + k) < bust_archive_count(tar) && bust_archive_kind(tar, (u32)(atlas + k)) == BUST_ENTRY_TEXTURE
						&& bust_archive_texture(tar, (u32)(atlas + k), &t.tim[k]);
				}
				bust_face_texmap const tm = { false, 1, 0, NULL, NULL, 2, 3 };
				bust_mesh_faces(&m, NULL, &tm, NULL, face, &t);
				int const top = bust_mesh_char_materials(&m);
				files++;
				if (top >= 2) {
					third++;
				}
				CHECK(t.no_tim == 0, "%s costume %c side %d: %d faces name a material with no TIM", bust_roster_codes[id], 'A' + costume, side + 1, t.no_tim);
				CHECK(t.wrong_tex == 0, "%s costume %c side %d: %d faces drawn from another material's texture", bust_roster_codes[id], 'A' + costume, side + 1, t.wrong_tex);
				CHECK(t.outside == 0, "%s costume %c side %d: %d faces reach outside their TIM", bust_roster_codes[id], 'A' + costume, side + 1, t.outside);
				CHECK(t.bad_row == 0, "%s costume %c side %d: %d faces name a CLUT row their TIM lacks", bust_roster_codes[id], 'A' + costume, side + 1, t.bad_row);
				CHECK((top == 2) == (t.faces[2] > 0) && top < MATS, "%s costume %c side %d: the top material is %d", bust_roster_codes[id], 'A' + costume, side + 1, top);
				if (t.faces[1] || t.faces[2]) {
					printf("  %s costume %c side %d: %d / %d / %d faces on the atlas / the second / the third TIM\n", bust_roster_codes[id], 'A' + costume,
						side + 1, t.faces[0], t.faces[1], t.faces[2]);
				}
				for (int k = 0; k < MATS; k++) {
					if (t.have[k]) {
						bust_texture_free(&t.tim[k]);
					}
				}
				bust_mesh_free(&m);
			}
		}
	}
	printf("test: %d dancer files, %d with a third TIM's faces\n", files, third);
	CHECK(files >= 40, "the dancers' files were read (%d)", files);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
