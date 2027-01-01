/* ff.c — the fixed-function pipeline: polygons into runs for a chip's driver (ff.h). */
#include "ff.h"

#include <stdlib.h>
#include <string.h>

enum {
	RUN_FACES = 256,          /* a run's most, then it goes on in another */
	KINDS_IDS = 4096,         /* the textures whose rows' kinds are remembered: a higher id's are read each time */
	KNOWN = 0x80,             /* in a remembered kinds byte: it was read */
	KEEP_OWN = BUST_FF_KEEP_OWN
};

/* What a run's faces are: corners in the frame's pixels, corners on whole pixels, or places of corners the driver keeps. */
enum { RUN_FLOAT, RUN_WHOLE, RUN_KEPT };

/* The kinds of texel a texture was found to hold, a byte a palette row (a direct texture: one byte): the kinds with
 * KNOWN, or 0 (not read since it was last written). */
typedef struct { u8 *row; u32 rows; } tex_kinds;

/* What a face's state comes to: the runs it goes into, kept for the faces that ask for the same: a frame's faces are of
 * a few materials, which take turns in its order (the parts of a dancer, each a palette row, lie at the same depths). */
enum { RESOLVED = 64 };
typedef struct {
	bust_ff_state asked;
	bust_texture const *t;
	bust_ff_state run[2];
	u8 runs;          /* 0: not drawn */
	bool too_large;
	bool known;
} resolved;

struct bust_ff {
	bust_ff_driver d;
	bust_ff_state state;
	union {                         /* the faces' corners, one face after the other: of one kind in a run */
		bust_ff_vtx v[RUN_FACES * 4];
		bust_ff_wvtx w[RUN_FACES * 4];
	} c;
	u8 kind;                        /* RUN_*: the run's corners are c.v, c.w, or the driver's at `at` */
	f32 wsx, wsy;                   /* a RUN_WHOLE's: the frame's pixels to one of theirs */
	int at[RUN_FACES];              /* a RUN_KEPT's: each face's first corner's place */
	u8 nverts[RUN_FACES];
	int count, faces;
	bust_ff_wvtx *keep;             /* corners kept here (the driver takes none, or had no room), and the room for those
	                                 * being written */
	int keep_count, keep_cap;
	resolved memo[RESOLVED];        /* by the state asked for (face_runs) */
	resolved *res;                  /* the last one asked for */
	bool in_frame;
	bool open;   /* the frame's polygons are done: the 2D parts drawn over them still come */
	int pic[4];  /* the frames' place on the driver's screen: x, y, w, h (w 0: none set) */
	bool flat;   /* the frames are 2D screens' (bust_ff_set_flat) */
	bool console, dither;   /* the last begun frame's colour: a picture's too */
	tex_kinds *kinds;       /* by texture id */
	u32 kinds_count;
	f32 poly_z;             /* the depth of the polygons given now (bust_ff_set_depth) */
	u32 mat_epoch;          /* the ready states' numbers stand while this does (bust_ff_materials) */
	int mat_count;
	bust_ff_counts now, last;
};

int bust_ff_row_kinds(u16 const *const row)
{
	int kinds = 0;
	for (int i = 0; i < 256 && kinds != (BUST_FF_CLEAR | BUST_FF_SET); i++) {
		u16 const c = row[i];
		if (c & 0x8000) {
			kinds |= BUST_FF_SET;
		} else if (c) {
			kinds |= BUST_FF_CLEAR;
		}
	}
	return kinds;
}

int bust_ff_direct_kinds(u8 const *const rgba, size_t const texels)
{
	int kinds = 0;
	for (size_t i = 0; i < texels && kinds != (BUST_FF_CLEAR | BUST_FF_SET); i++) {
		u8 const a = rgba[i * 4 + 3];
		if (a == 254) {
			kinds |= BUST_FF_SET;
		} else if (a) {
			kinds |= BUST_FF_CLEAR;
		}
	}
	return kinds;
}

void bust_ff_row_8888(u16 const *const row, u32 *const out)
{
	for (int i = 0; i < 256; i++) {
		u32 const e = row[i];
		out[i] = !e ? 0 : (u32)(e & 0x8000 ? BUST_FF_ALPHA_SET : BUST_FF_ALPHA_CLEAR) << 24 | (u32)bust_expand5(e >> 10) << 16 | (u32)bust_expand5(e >> 5) << 8
			| bust_expand5(e);
	}
}

void bust_ff_direct_8888(u8 const *const rgba, u32 *const out, size_t const texels)
{
	for (size_t i = 0; i < texels; i++) {
		u32 const texel = rd32(rgba + i * 4);   /* the plane's alpha is its kind: 255 clear already */
		u32 const a = texel >> 24;
		out[i] = a == 255 ? texel : !a ? 0 : (u32)(a == 254 ? BUST_FF_ALPHA_SET : BUST_FF_ALPHA_CLEAR) << 24 | (texel & 0xffffffu);
	}
}

/* Nothing resolved holds: a texture's texels changed, or the frame's dither may have. */
static void unresolve(bust_ff *const f)
{
	for (int i = 0; i < RESOLVED; i++) {
		f->memo[i].known = false;
	}
	f->mat_epoch++;   /* what a state comes to may be something else: none stays ready */
	f->mat_count = 0;
}

bust_ff *bust_ff_create(bust_ff_driver const *const driver)
{
	bust_ff *const f = bust_calloc(1, sizeof *f);
	if (!f) {
		return NULL;
	}
	f->d = *driver;
	f->res = &f->memo[0];
	f->mat_epoch = 1;
	return f;
}

void bust_ff_destroy(bust_ff *const f)
{
	if (!f) {
		return;
	}
	if (f->d.close) {
		f->d.close(f->d.self);
	}
	for (u32 i = 0; i < f->kinds_count; i++) {
		bust_free(f->kinds[i].row);
	}
	bust_free(f->kinds);
	bust_free(f->keep);
	bust_free(f);
}

bust_ff_caps bust_ff_capabilities(bust_ff const *const f) { return f ? f->d.caps : (bust_ff_caps){ 0 }; }

/* t is past the size the driver's chip draws from. */
static bool too_large(bust_ff const *const f, bust_texture const *const t)
{
	u32 const most = f->d.caps.texture_max;
	return most && (t->w > most || t->h > most);
}

/* The run's whole-pixel corners as the others, in place: from the last, whose new place is past every one not yet read. */
static void whole_to_float(bust_ff *const f)
{
	for (int i = f->count - 1; i >= 0; i--) {
		bust_ff_wvtx const w = f->c.w[i];
		f->c.v[i] = (bust_ff_vtx){ (f32)w.x * f->wsx, (f32)w.y * f->wsy, (f32)w.u, (f32)w.v, (u8)(w.rgb & 0xff), (u8)((w.rgb >> 8) & 0xff),
			(u8)((w.rgb >> 16) & 0xff), 0, 0.0f };
	}
}

static void flush(bust_ff *const f)
{
	if (!f->count) {
		return;
	}
	if (f->kind == RUN_KEPT) {
		f->d.run_kept(f->d.self, &f->state, f->at, f->nverts, f->faces);
	} else if (f->kind == RUN_WHOLE && f->d.run_whole) {
		f->d.run_whole(f->d.self, &f->state, f->c.w, f->count, f->nverts, f->faces, f->wsx, f->wsy);
	} else if (f->d.run) {
		if (f->kind == RUN_WHOLE) {
			whole_to_float(f);
		}
		f->d.run(f->d.self, &f->state, f->c.v, f->count, f->nverts, f->faces);
	}
	f->now.runs++;
	f->now.vertices += f->count;
	f->count = f->faces = 0;
}

/* The frame's place on the screen, as last set. */
static void place(bust_ff const *const f, bust_ff_frame *const frame)
{
	frame->px = f->pic[0]; frame->py = f->pic[1]; frame->pw = f->pic[2]; frame->ph = f->pic[3];
	frame->flat = f->flat;
}

void bust_ff_set_flat(bust_ff *const f, bool const flat)
{
	if (f) {
		f->flat = flat;
	}
}

void bust_ff_begin(bust_ff *const f, bust_ff_frame const *const frame)
{
	f->count = f->faces = 0;
	f->keep_count = 0;
	f->in_frame = true;
	f->open = false;
	f->poly_z = 0.0f;
	unresolve(f);
	memset(&f->now, 0, sizeof f->now);
	f->console = frame->console;
	f->dither = frame->console && frame->dither;
	if (f->d.begin) {
		bust_ff_frame placed = *frame;
		place(f, &placed);
		f->d.begin(f->d.self, &placed);
	}
}

void bust_ff_set_picture(bust_ff *const f, int const x, int const y, int const w, int const h)
{
	if (!f) {
		return;
	}
	bool const any = w > 0 && h > 0;
	f->pic[0] = any ? x : 0; f->pic[1] = any ? y : 0; f->pic[2] = any ? w : 0; f->pic[3] = any ? h : 0;
}

bool bust_ff_picture(bust_ff *const f, u32 const *const pixels, int const w, int const h)
{
	if (!f || !f->d.picture || !pixels || w <= 0 || h <= 0) {
		return false;
	}
	bust_ff_frame frame = { .w = w, .h = h, .console = f->console, .dither = f->dither };
	place(f, &frame);
	f->d.picture(f->d.self, &frame, pixels);
	return true;
}

void bust_ff_show(bust_ff *const f, int const blanks)
{
	if (!f) {
		return;
	}
	flush(f);
	if (f->d.show) {
		f->d.show(f->d.self, blanks);
	}
}

bool bust_ff_queue(bust_ff *const f, int const blanks)
{
	if (!f || !f->d.queue || blanks < 1) {
		return false;
	}
	flush(f);
	return f->d.queue(f->d.self, blanks);
}

int bust_ff_shows(bust_ff *const f, u32 *const blank, int const max)
{
	return f && f->d.shows && max > 0 ? f->d.shows(f->d.self, blank, max) : 0;
}

bool bust_ff_blank(bust_ff *const f, bool const wait, u32 *const count)
{
	if (!f || !f->d.blank || !f->d.caps.screen_hz) {
		return false;
	}
	*count = f->d.blank(f->d.self, wait);
	return true;
}

void bust_ff_end(bust_ff *const f)
{
	if (!f->in_frame) {
		return;
	}
	flush(f);
	f->in_frame = false;
	f->open = true;
	f->last = f->now;
	if (f->d.end) {
		f->d.end(f->d.self);
	}
}

void bust_ff_flush(bust_ff *const f)
{
	if (f) {
		flush(f);
	}
}

bool bust_ff_read(bust_ff *const f, u32 *const out)
{
	if (!f || !f->d.read) {
		return false;
	}
	flush(f);
	f->d.read(f->d.self, out);
	return true;
}

bust_ff_counts bust_ff_stats(bust_ff const *const f) { return f->last; }

/* Where the kinds of t's row `row` are remembered (a direct texture's: row 0); NULL: nowhere (no memory, an id past
 * KINDS_IDS). */
static u8 *kinds_slot(bust_ff *const f, bust_texture const *const t, u32 const row)
{
	if (t->id >= KINDS_IDS) {
		return NULL;
	}
	if (t->id >= f->kinds_count) {
		u32 const count = t->id + 64;
		tex_kinds *const nk = bust_realloc(f->kinds, count * sizeof *nk);
		if (!nk) {
			return NULL;
		}
		memset(nk + f->kinds_count, 0, (count - f->kinds_count) * sizeof *nk);
		f->kinds = nk;
		f->kinds_count = count;
	}
	tex_kinds *const k = &f->kinds[t->id];
	u32 const rows = t->direct ? 1 : t->clut_count;
	if (rows > k->rows) {
		u8 *const nr = bust_realloc(k->row, rows);
		if (!nr) {
			return NULL;
		}
		memset(nr + k->rows, 0, rows - k->rows);
		k->row = nr;
		k->rows = rows;
	}
	return &k->row[t->direct ? 0 : row];
}

/* The kinds of texel t draws under `row`, remembered until the texture or the row is written to. */
static int kinds_of(bust_ff *const f, bust_texture const *const t, u32 const row)
{
	if (!t->direct && (!t->clut || row >= t->clut_count)) {
		return 0;
	}
	u8 *const slot = kinds_slot(f, t, row);
	if (slot && (*slot & KNOWN)) {
		return *slot & ~KNOWN;
	}
	int kinds = 0;
	if (t->direct) {
		kinds = t->plain ? BUST_FF_CLEAR : t->rgba ? bust_ff_direct_kinds(t->rgba, (size_t)t->w * t->h) : BUST_FF_CLEAR | BUST_FF_SET;
	} else {
		kinds = bust_ff_row_kinds(t->clut + (size_t)row * 256);
	}
	if (slot) {
		*slot = (u8)(kinds | KNOWN);
	}
	return kinds;
}

/* The texture was written to: its rows' kinds are read again (`row` < 0: every one). */
static void forget(bust_ff *const f, u32 const id, s32 const row)
{
	unresolve(f);
	if (id >= f->kinds_count) {
		return;
	}
	tex_kinds *const k = &f->kinds[id];
	if (row < 0 && k->rows) {
		memset(k->row, 0, k->rows);
	} else if (row >= 0 && (u32)row < k->rows) {
		k->row[row] = 0;
	}
}

static bool same(bust_ff_state const *const a, bust_ff_state const *const b)
{
	return a->texture == b->texture && a->row == b->row && a->blend == b->blend && a->texels == b->texels && a->shaded == b->shaded
		&& a->mask == b->mask;
}

/* Room for a face of nverts corners in the run of state s and of that kind of corner: where they go. */
static int room(bust_ff *const f, bust_ff_state const *const s, int const nverts, int const kind)
{
	if (f->faces && (f->faces == RUN_FACES || f->kind != kind || !same(&f->state, s))) {
		flush(f);
	}
	if (!f->faces) {
		f->state = *s;
		f->kind = (u8)kind;
	}
	int const at = f->count;
	f->nverts[f->faces++] = (u8)nverts;
	f->count += nverts;
	return at;
}

static void put(bust_ff *const f, bust_ff_state const *const s, bust_ff_vtx const *const v, int const nverts)
{
	bust_ff_vtx *const o = &f->c.v[room(f, s, nverts, RUN_FLOAT)];
	o[0] = v[0]; o[1] = v[1]; o[2] = v[2];
	if (nverts == 4) {
		o[3] = v[3];
	}
}

static void put_whole(bust_ff *const f, bust_ff_state const *const s, bust_ff_wvtx const *const v, int const nverts, f32 const sx, f32 const sy)
{
	if (f->faces && f->kind == RUN_WHOLE && (f->wsx != sx || f->wsy != sy)) {
		flush(f);
	}
	f->wsx = sx; f->wsy = sy;
	bust_ff_wvtx *const o = &f->c.w[room(f, s, nverts, RUN_WHOLE)];
	o[0] = v[0]; o[1] = v[1]; o[2] = v[2];
	if (nverts == 4) {
		o[3] = v[3];
	}
}

/* A face of the layer's own kept corners into a run of whole-pixel ones: as put_whole, a kept corner's mark taken off. */
static void put_own(bust_ff *const f, bust_ff_state const *const s, bust_ff_wvtx const *const v, int const nverts, f32 const sx, f32 const sy)
{
	if (f->faces && f->kind == RUN_WHOLE && (f->wsx != sx || f->wsy != sy)) {
		flush(f);
	}
	f->wsx = sx; f->wsy = sy;
	bust_ff_wvtx *const o = &f->c.w[room(f, s, nverts, RUN_WHOLE)];
	for (int i = 0; i < nverts; i++) {
		o[i] = v[i];
		o[i].rgb &= 0xffffffu;
	}
}

/* The runs a face of `state` over t goes into (f->res): one, the two of a blend over both kinds of texel (the painted
 * texels, then the blended ones), or none. */
static void resolve(bust_ff *const f, bust_ff_state const *const state, bust_texture const *const t)
{
	resolved *const o = f->res;
	o->asked = *state;
	o->t = t;
	o->known = true;
	o->runs = 0;
	o->too_large = false;
	bust_ff_state s = *state;
	s.texels = 0;
	s.shaded = s.shaded && f->dither;   /* nothing dithers: a shaded face shares the others' runs */
	if (!s.texture) {
		s.row = 0;
		o->run[0] = s;
		o->runs = 1;
		return;
	}
	int kinds = BUST_FF_SET;   /* the last frame's texels: all with the bit (gfx.c) */
	u32 const row = s.row;
	s.row = 0;
	if (s.texture != BUST_GFX_FRAME_TEXTURE) {
		if (!t) {
			return;
		}
		if (too_large(f, t)) {
			o->too_large = true;
			return;
		}
		s.row = t->direct ? 0 : row;
		kinds = kinds_of(f, t, row);
		if (!kinds) {
			return;   /* every texel of the row is transparent */
		}
	}
	if (s.blend == BUST_BLEND_OPAQUE || f->d.caps.texel_kinds || kinds != (BUST_FF_CLEAR | BUST_FF_SET)) {
		s.texels = (u8)kinds;
		if (kinds == BUST_FF_CLEAR) {
			s.blend = BUST_BLEND_OPAQUE;   /* nothing of it is blended */
		}
		o->run[0] = s;
		o->runs = 1;
		return;
	}
	o->run[0] = s;
	o->run[0].texels = BUST_FF_CLEAR;
	o->run[0].blend = BUST_BLEND_OPAQUE;
	o->run[1] = s;
	o->run[1].texels = BUST_FF_SET;
	o->runs = 2;
}

static bool corners_ok(int const nverts)
{
	return nverts == 3 || nverts == 4;
}

/* `faces` faces of one state counted and their runs known (f->res); false: they are not drawn. */
static bool face_runs(bust_ff *const f, bust_ff_state const *const state, bust_texture const *const t, int const faces)
{
	if (!(f->in_frame || f->open)) {
		return false;
	}
	f->now.polys += (u32)faces;
	resolved *const o = &f->memo[(state->texture * 31u + state->row * 7u + state->blend * 3u + state->shaded * 2u + state->mask) % RESOLVED];
	f->res = o;
	if (!o->known || o->t != t || o->asked.texture != state->texture || o->asked.row != state->row || o->asked.blend != state->blend
		|| (f->dither && o->asked.shaded != state->shaded) || o->asked.mask != state->mask) {
		resolve(f, state, t);
	}
	if (o->too_large) {
		f->now.too_large += (u32)faces;
	}
	if (o->runs == 2) {
		f->now.split += (u32)faces;
	}
	return o->runs != 0;
}

void bust_ff_face(bust_ff *const f, bust_ff_state const *const state, bust_ff_vtx const *const v, int const nverts, bust_texture const *const t)
{
	if (!corners_ok(nverts) || !face_runs(f, state, t, 1)) {
		return;
	}
	for (int i = 0; i < f->res->runs; i++) {
		put(f, &f->res->run[i], v, nverts);
	}
}

void bust_ff_face_whole(bust_ff *const f, bust_ff_state const *const state, bust_ff_wvtx const *const v, int const nverts, bust_texture const *const t,
	f32 const sx, f32 const sy)
{
	if (!corners_ok(nverts) || !face_runs(f, state, t, 1)) {
		return;
	}
	for (int i = 0; i < f->res->runs; i++) {
		put_whole(f, &f->res->run[i], v, nverts, sx, sy);
	}
}

bust_ff_wvtx *bust_ff_keep_room(bust_ff *const f, int const count)
{
	if (!f || !f->in_frame || count <= 0 || f->keep_count >= KEEP_OWN - count) {
		return NULL;
	}
	if (f->keep_count + count > f->keep_cap) {
		int cap = f->keep_cap ? f->keep_cap * 2 : 4096;
		while (cap < f->keep_count + count) {
			cap *= 2;
		}
		bust_ff_wvtx *const nk = bust_realloc(f->keep, (size_t)cap * sizeof *nk);
		if (!nk) {
			return NULL;
		}
		f->keep = nk;
		f->keep_cap = cap;
	}
	return &f->keep[f->keep_count];
}

int bust_ff_keep(bust_ff *const f, int const count, f32 const sx, f32 const sy)
{
	if (!f || !f->in_frame || count <= 0 || f->keep_count + count > f->keep_cap) {
		return -1;
	}
	if (f->d.keep && f->d.run_kept) {
		int const at = f->d.keep(f->d.self, &f->keep[f->keep_count], count, sx, sy);
		if (at >= 0) {
			return at;
		}
	}
	int const at = f->keep_count;
	f->keep_count += count;
	return at | KEEP_OWN;
}

int bust_ff_keep_direct(bust_ff *const f, int const count, f32 const sx, f32 const sy, bust_ff_direct *const out)
{
	if (!f || !f->in_frame || count <= 0 || !f->d.keep_direct || !f->d.keep_trim || !f->d.run_kept) {
		return -1;
	}
	return f->d.keep_direct(f->d.self, count, sx, sy, out);
}

void bust_ff_keep_direct_end(bust_ff *const f, int const used)
{
	f->d.keep_trim(f->d.self, used);
}

/* The driver holds the corners of these faces of one state: one run of them all goes to it as it is given, the run
 * that was open first; where the state is two runs they go a face a time, as the others. */
void bust_ff_faces_held(bust_ff *const f, bust_ff_state const *const state, int const *const at, u8 const *const nverts, int const faces,
	int const corners, bust_texture const *const t)
{
	if (!f->d.run_kept || faces <= 0 || state->texture == BUST_GFX_FRAME_TEXTURE || !face_runs(f, state, t, faces)) {
		return;
	}
	if (f->res->runs == 1) {
		flush(f);
		f->d.run_kept(f->d.self, &f->res->run[0], at, nverts, faces);
		f->now.runs++;
		f->now.vertices += (u32)corners;
		return;
	}
	for (int i = 0; i < faces; i++) {
		for (int k = 0; k < f->res->runs; k++) {
			(void)room(f, &f->res->run[k], nverts[i], RUN_KEPT);
			f->at[f->faces - 1] = at[i];
		}
	}
}

u32 bust_ff_materials(bust_ff const *const f)
{
	return f->mat_epoch;
}

int bust_ff_material(bust_ff *const f, bust_ff_state const *const state, bust_texture const *const t)
{
	if (!f->d.material || !f->d.run_material || !f->d.run_kept || state->texture == BUST_GFX_FRAME_TEXTURE || f->mat_count >= BUST_FF_MATERIALS
		|| !face_runs(f, state, t, 0) || f->res->runs != 1) {
		return -1;
	}
	/* a texture the lookup brought back resolves again and takes the numbers with it: this one is of the new count */
	if (!f->d.material(f->d.self, f->mat_count, &f->res->run[0])) {
		return -1;
	}
	return f->mat_count++;
}

void bust_ff_faces_material(bust_ff *const f, int const slot, int const *const at, u8 const *const nverts, int const faces, int const corners)
{
	if (slot < 0 || slot >= f->mat_count || faces <= 0 || !(f->in_frame || f->open)) {
		return;
	}
	f->now.polys += (u32)faces;
	flush(f);
	f->d.run_material(f->d.self, slot, at, nverts, faces);
	f->now.runs++;
	f->now.vertices += (u32)corners;
}

void bust_ff_faces_kept(bust_ff *const f, bust_ff_state const *const state, int const *const at, u8 const *const nverts, int const faces,
	bust_texture const *const t, f32 const sx, f32 const sy)
{
	if (state->texture == BUST_GFX_FRAME_TEXTURE) {
		return;
	}
	for (int i = 0; i < faces;) {
		int held = 0;
		while (f->d.run_kept && i + held < faces && at[i + held] >= 0 && !(at[i + held] & KEEP_OWN) && corners_ok(nverts[i + held])) {
			held++;
		}
		if (held) {
			int corners = 0;
			for (int k = 0; k < held; k++) {
				corners += nverts[i + k];
			}
			bust_ff_faces_held(f, state, &at[i], &nverts[i], held, corners, t);
			i += held;
			continue;
		}
		int const own = at[i] & ~KEEP_OWN, n = nverts[i];
		i++;
		if (at[i - 1] < 0 || !(at[i - 1] & KEEP_OWN) || !corners_ok(n) || own + n > f->keep_count || !face_runs(f, state, t, 1)) {
			continue;
		}
		for (int k = 0; k < f->res->runs; k++) {
			put_own(f, &f->res->run[k], &f->keep[own], n, sx, sy);
		}
	}
}

bool bust_ff_mesh_capable(bust_ff const *const f)
{
	return f && f->d.chip_mem && f->d.chip_mem_free && f->d.mesh_view && f->d.mesh_node && f->d.mesh_joints && f->d.mesh_draw;
}

void *bust_ff_chip_mem(bust_ff *const f, size_t const bytes)
{
	return bust_ff_mesh_capable(f) ? f->d.chip_mem(f->d.self, bytes) : NULL;
}

void bust_ff_chip_mem_free(bust_ff *const f, void *const mem)
{
	if (mem && bust_ff_mesh_capable(f)) {
		f->d.chip_mem_free(f->d.self, mem);
	}
}

void bust_ff_mesh_view(bust_ff *const f, bust_ff_view const *const view)
{
	flush(f);
	f->d.mesh_view(f->d.self, view);
}

void bust_ff_mesh_node(bust_ff *const f, s32 const m[3][4])
{
	f->d.mesh_node(f->d.self, m);
}

void bust_ff_mesh_joints(bust_ff *const f, s32 const (*const node_m)[3][4], u16 const *const node, int const count)
{
	f->d.mesh_joints(f->d.self, node_m, node, count);
}

void bust_ff_mesh_draw(bust_ff *const f, bust_ff_state const *const state, bust_texture const *const t, void const *const first,
	u16 const *const index, int const count, u32 const flags)
{
	if (count < 3 || state->texture == BUST_GFX_FRAME_TEXTURE || !face_runs(f, state, t, index ? count / 3 : 1)) {
		return;
	}
	flush(f);
	for (int i = 0; i < f->res->runs; i++) {
		/* a blended run writes no depth: what lies behind it stays to be blended over */
		u32 const fl = f->res->run[i].blend != BUST_BLEND_OPAQUE ? flags & ~(u32)BUST_FF_MESH_WRITE : flags;
		f->d.mesh_draw(f->d.self, &f->res->run[i], first, index, count, fl);
		f->now.runs++;
		f->now.vertices += (u32)count;
	}
}

bool bust_ff_mesh_shades(bust_ff *const f, bust_ff_lights const *const l, bust_ff_shade const *const shade, int const count, u32 *const words)
{
	if (!f->d.mesh_shades) {
		return false;
	}
	f->d.mesh_shades(f->d.self, l, shade, count, words);
	return true;
}

void bust_ff_set_depth(bust_ff *const f, f32 const z)
{
	f->poly_z = z;
}

void bust_ff_poly(bust_ff *const f, bust_poly const *const p, bust_texture const *const t)
{
	if (p->nverts != 3 && p->nverts != 4) {
		return;
	}
	bust_ff_state const s = { p->texture, p->clut_row, (u8)p->blend, 0, bust_poly_shaded(p), p->mask };
	bust_ff_vtx v[4];
	for (int c = 0; c < p->nverts; c++) {
		v[c] = (bust_ff_vtx){ p->x[c], p->y[c], p->u[c], p->v[c], p->r[c], p->g[c], p->b[c], 0, f->poly_z };
	}
	bust_ff_face(f, &s, v, p->nverts, t);
}

void bust_ff_texture(bust_ff *const f, u32 const id, bust_texture const *const t)
{
	forget(f, id, -1);
	bool const past = t && too_large(f, t);
	if (past) {
		bust_warnf("ff: texture %u is %u x %u, past the chip's %u a side: not drawn\n", (unsigned)id, (unsigned)t->w, (unsigned)t->h,
			(unsigned)f->d.caps.texture_max);
	}
	if (f->d.texture) {
		f->d.texture(f->d.self, id, past ? NULL : t);
	}
}

void bust_ff_texels(bust_ff *const f, u32 const id, bust_texture const *const t, int const x, int const y, int const w, int const h)
{
	if (t && t->direct) {
		forget(f, id, -1);   /* a direct plane's texels carry their kind; an indexed plane's rows keep theirs */
	}
	if (t && too_large(f, t)) {
		return;
	}
	if (f->d.texels) {
		f->d.texels(f->d.self, id, t, x, y, w, h);
	}
}

bool bust_ff_texture_read(bust_ff *const f, u32 const id, u8 *const out)
{
	return f && f->d.texture_read && f->d.texture_read(f->d.self, id, out);
}

void bust_ff_palette(bust_ff *const f, u32 const id, bust_texture const *const t, u32 const row)
{
	forget(f, id, (s32)row);
	if (t && too_large(f, t)) {
		return;
	}
	if (f->d.palette) {
		f->d.palette(f->d.self, id, t, row);
	}
}
