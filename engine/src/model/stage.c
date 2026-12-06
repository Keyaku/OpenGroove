#include "stage.h"

#include <string.h>

#include "floor_tiles.h"

/* Detects and parses a sectioned camera-path bin: blocks {u32 size; u16 count; u16 flags; ...}, a u32 0 after the last,
 * read as camera_path_fetch (0x80016f14) reads a section: flags >> 14 is the record's mode, 0 the eye alone (6 bytes),
 * 1 eye and target (12), 2 eye and roll (8), 3 eye, target and roll (14); with bit 14 clear the section's one target
 * (s16 x 3) follows the header and the records start after it. The roll is 0 without bit 15. The walker (0x80016edc)
 * steps size & ~3. Structural validation is strict (size == header + count * stride, the blocks ending exactly at the
 * bin's end or at its u32 0), so this doubles as the detector that finds the bin among a stage DFS's entries. */
int bust_cam_parse(bust_cam_path *const cam, u8 const *const data, size_t const size)
{
	static u32 const STRIDE[4] = { 6, 12, 8, 14 };
	memset(cam, 0, sizeof(*cam));
	size_t off = 0;
	while (off + 4 <= size) {
		u32 const sec_size = le32(data + off);
		if (sec_size == 0) {
			off += 4; break;
		}
		if (sec_size < 8 || off + 4 + sec_size > size) {
			return 0;
		}
		u16 count = le16(data + off + 4);
		u16 const flags = le16(data + off + 6);
		u32 const mode = flags >> 14, stride = STRIDE[mode];
		bool const own_target = flags & 0x4000, roll = flags & 0x8000;
		u32 const hdr = own_target ? 4 : 10;
		if (sec_size != hdr + count * stride) {
			return 0;
		}
		if (cam->count >= BUST_MAX_CAM_SECTIONS) {
			return 0;
		}
		bust_cam_section *const sec = &cam->sections[cam->count++];
		sec->flags = flags;
		sec->record_count = count;
		if (count > BUST_MAX_CAM_RECORDS) {
			count = BUST_MAX_CAM_RECORDS;
		}
		s16 target[3] = { 0, 0, 0 };
		if (!own_target) {
			for (int k = 0; k < 3; k++) {
				target[k] = le16s(data + off + 8 + 2 * k);
			}
		}
		u32 const base = (u32)off + 4 + hdr;
		for (u32 i = 0; i < count; i++) {
			u8 const *p = data + base + i * stride;
			bust_cam_record *const r = &sec->records[i];
			for (int k = 0; k < 3; k++) {
				r->eye[k] = le16s(p + 2 * k);
				r->target[k] = own_target ? le16s(p + 6 + 2 * k) : target[k];
			}
			if (roll) {
				r->roll = le16s(p + (own_target ? 12 : 6));
				r->has_roll = true;
			}
		}
		off += 4 + (sec_size & ~3u);
	}
	if (cam->count == 0 || off != size) {
		return 0;
	}
	return (int)cam->count;
}

/* The camera path's records are in the world's own units: the battle RAM's
 * camera, eye (0, 752, 4000) and target (0, 752, 0), is the size of the
 * records (the path's radius is 4135..5205). The 0.375 is the stage mesh's
 * root scale, not the camera's. */
#define BUST_CAM_SCALE 1.0f

bool bust_cam_sample(bust_cam_path const *const cam, int const section, f32 const t,
	vec3 *const eye, vec3 *const target, f32 *const roll)
{
	if (section < 0 || section >= (int)cam->count) {
		return false;
	}
	bust_cam_section const *const sec = &cam->sections[section];
	if (sec->record_count == 0) {
		return false;
	}
	/* The engine's phase accumulator is scaled by (count-1), giving a
	 * record index plus a 12-bit fraction; the LERP weights are
	 * (0x1000-frac) and frac. */
	f32 const span = (f32)(sec->record_count - 1);
	f32 const pos = t * span;
	u32 i = (u32)pos;
	if (i >= sec->record_count - 1) {
		i = sec->record_count - 2;
	}
	f32 const frac = pos - (f32)i;
	bust_cam_record const *const a = &sec->records[i];
	bust_cam_record const *const b = &sec->records[i + 1];
	f32 const ea = (f32)a->eye[0], eb = (f32)b->eye[0];
	f32 const ta = (f32)a->target[0], tb = (f32)b->target[0];
	eye->x = (ea + (eb - ea) * frac) * BUST_CAM_SCALE;
	eye->y = ((f32)a->eye[1] + ((f32)b->eye[1] - (f32)a->eye[1]) * frac) * BUST_CAM_SCALE;
	eye->z = ((f32)a->eye[2] + ((f32)b->eye[2] - (f32)a->eye[2]) * frac) * BUST_CAM_SCALE;
	target->x = (ta + (tb - ta) * frac) * BUST_CAM_SCALE;
	target->y = ((f32)a->target[1] + ((f32)b->target[1] - (f32)a->target[1]) * frac) * BUST_CAM_SCALE;
	target->z = ((f32)a->target[2] + ((f32)b->target[2] - (f32)a->target[2]) * frac) * BUST_CAM_SCALE;
	if (roll) {
		f32 const r0 = a->has_roll ? (f32)a->roll : 0.0f;
		f32 const r1 = b->has_roll ? (f32)b->roll : 0.0f;
		*roll = r0 + (r1 - r0) * frac;
	}
	return true;
}

/* A TIM's texture-page-relative UV origin from its VRAM placement (extract_stage_mesh.dfs_tim_table's tim_uv0): the
 * image's x within its 64-halfword page times the texels per halfword (4 at 4bpp, 2 at 8bpp, 1 at 16bpp), and its y
 * within its 256-line page. The stage prims' UVs address the page; a prop TIM placed off the page origin (HAM, KITY,
 * SYOW) is sampled at (u - u0, v - v0). (0, 0) when the header is not readable (a CLUT-only TIM, or a pack, whose
 * textures carry no VRAM placement). */
static void tim_uv0_place(u32 const flags, u16 const px, u16 const py, s16 out[2])
{
	u32 const tpw = (flags & 7) == 0 ? 4 : (flags & 7) == 1 ? 2 : 1;
	out[0] = (s16)((px & 0x3f) * tpw);
	out[1] = (s16)(py & 0xff);
}

static void tim_uv0(u8 const *const d, size_t const n, s16 out[2])
{
	u32 flags;
	u16 r[4];
	out[0] = out[1] = 0;
	if (bust_tim_place(d, n, &flags, r)) {
		tim_uv0_place(flags, r[0], r[1], out);
	}
}

/* The floor's per-stage parameters, from the overlay's own tables (model/floor_tables.h): the tile step, the
 * half-span of the grid's longer side (so 2 * extent / step is its tile count: HIRO's 12), the terrain TIM's index in
 * the stage's TIM list, and the CLUT row offset (0: the tiles carry their own rows).
 *
 * STRI's grid is 12 x 20 (x -2928..2928, z -4880..4880) and KITY's 18 x 16 (z -5120..5120), not squares; the CLUT
 * rows (HAM 2, KERY 1, PINK 10, ...) are per tile. */
bool bust_stage_floor_params(char const *const code, int *const step, int *const extent, int *const tim,
	int *const row)
{
	bust_floor_table const *const t = bust_floor_tiles_for(code);
	if (!t) {
		return false;
	}
	int const n = t->cols > t->rows ? t->cols : t->rows;
	if (step) {
		*step = t->step;
	}
	if (extent) {
		*extent = n * t->step / 2;
	}
	if (tim) {
		*tim = t->tim;
	}
	if (row) {
		*row = 0;
	}
	return true;
}

bool bust_stage_load(bust_stage *const s, bust_archive *ar)
{
	memset(s, 0, sizeof(*s));
	if (!ar) {
		return false;
	}
	s->archive = ar;

	/* Classify the entries: textures, the walker/mesh entry, the camera bin. */
	u8 const *mesh = NULL;
	u32 mesh_size = 0;
	for (u32 i = 0; i < bust_archive_count(ar); i++) {
		bust_entry_kind const kind = bust_archive_kind(ar, i);
		if (kind == BUST_ENTRY_TEXTURE) {
			if (s->tim_count < BUST_MAX_STAGE_TIM) {
				/* the TIM's VRAM place: the TIM's header on a disc, the archive index in a pack */
				u32 flags;
				u16 r[4];
				s->tim_uv0[s->tim_count][0] = s->tim_uv0[s->tim_count][1] = 0;
				s->tims[s->tim_count].px_per_hw = 4;
				if (bust_archive_tim_place(ar, i, &flags, r)) {
					tim_uv0_place(flags, r[0], r[1], s->tim_uv0[s->tim_count]);
					s->tims[s->tim_count].px_per_hw = (flags & 3) == 0 ? 4 : (flags & 3) == 1 ? 2 : 1;   /* the TIM's pixel mode */
				}
				s->tims[s->tim_count++].res_index = i;
			}
			continue;
		}
		if (kind != BUST_ENTRY_RAW) {
			continue;
		}
		size_t sz = 0;
		u8 const *p = bust_archive_raw(ar, i, &sz);
		if (!p || sz < 4) {
			continue;
		}
		if (le32(p) == 0x10) {
			/* A CLUT-only TIM (no image block): still a TIM of the overlay's array, so the list's index stays the
			 * overlay's TIM index (the panorama composes these, KITY's billboard and HIRO's screen index past them).
			 * Its texture stays 0. */
			if (s->tim_count < BUST_MAX_STAGE_TIM) {
				tim_uv0(p, sz, s->tim_uv0[s->tim_count]);
				s->tims[s->tim_count++].res_index = i;
			}
			continue;
		}
		/* The mesh entry starts with a plausible node count. */
		if (!mesh && sz >= 8) {
			u32 const n = le32(p);
			if (n > 0 && n <= 64 && (size_t)4 + (size_t)n * 16 <= sz) {
				mesh = p;
				mesh_size = (u32)sz;
				continue;
			}
		}
		/* The camera bin validates structurally. */
		if (!s->has_cam) {
			bust_cam_path probe;
			if (bust_cam_parse(&probe, p, (u32)sz) > 0) {
				s->cam = probe;
				s->has_cam = true;
				s->cam_raw = p;
				s->cam_raw_size = (u32)sz;
				continue;
			}
		}
	}
	if (!mesh) {
		return false;
	}
	s->mesh_data = mesh;
	s->mesh_size = mesh_size;
	if (!bust_mesh_load(&s->mesh, mesh, mesh_size)) {
		return false;
	}
	return true;
}

void bust_stage_face_texmap(bust_stage const *const s, bust_face_texmap *const tm)
{
	memset(tm, 0, sizeof(*tm));
	tm->is_stage = true;
	tm->tim_count = s->tim_count;
	tm->tim_texture = s->tim_texture;
	tm->tim_uv0 = (s16 const (*)[2])s->tim_uv0;
}

void bust_stage_free(bust_stage *const s)
{
	if (!s) {
		return;
	}
	bust_free(s->cam_owned);
	s->cam_owned = NULL;
	bust_mesh_free(&s->mesh);
	bust_free(s->clip.local);
	memset(&s->clip, 0, sizeof s->clip);
}

/* ── The camera's playhead ─────────────────────────────────────────────────── */

void bust_cam_playhead_start(bust_cam_playhead *const p, int const section)
{
	if (!p) {
		return;
	}
	p->phase = 0;
	p->section = section;
}

bool bust_cam_playhead_advance(bust_cam_playhead *const p, bust_cam_path const *const cam)
{
	if (!p || !cam) {
		return false;
	}
	if (p->section < 0 || p->section >= (int)cam->count) {
		return false;
	}
	bust_cam_section const *const sec = &cam->sections[p->section];
	/* The rate is the section's flags' low twelve bits; 0 means the
	 * default. */
	u32 rate = sec->flags & 0xfff;
	if (!rate) {
		rate = BUST_CAM_DEFAULT_RATE;
	}

	/* The phase runs over the section's records, scaled by
	 * (record_count - 1). */
	u32 const span = sec->record_count > 1 ? (sec->record_count - 1) : 1;
	u64 const total = (u64)span << BUST_CAM_PHASE_BITS;
	p->phase += rate;
	if (p->phase >= total) {
		p->phase -= (u32)total;
		/* The section is done: the next one starts. */
		p->section++;
		if (p->section >= (int)cam->count) {
			p->section = 0;
		}
		return true;
	}
	return false;
}

bool bust_cam_playhead_sample(bust_cam_playhead const *const p, bust_cam_path const *const cam,
	vec3 *const eye, vec3 *const target, f32 *const roll)
{
	if (!p || !cam) {
		return false;
	}
	if (p->section < 0 || p->section >= (int)cam->count) {
		return false;
	}
	bust_cam_section const *const sec = &cam->sections[p->section];
	if (sec->record_count == 0) {
		return false;
	}
	/* The phase is a fraction over the records. */
	f32 const span = (f32)(sec->record_count - 1);
	f32 const t = span > 0.0f ? ((f32)p->phase / (f32)BUST_CAM_PHASE_ONE) / span : 0.0f;
	return bust_cam_sample(cam, p->section, t, eye, target, roll);
}
