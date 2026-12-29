/* test_mesh_chip — a mesh laid out for a chip that transforms it (gfx/mesh_chip.h), against the processor's transform:
 * a driver that records the draws projects their corners in floats, and each face must land where the coprocessor's
 * integers put it (util/gte.h). The corners a group's faces share are written once, a face across two nodes is drawn
 * under a set of matrices, a semi-transparent face keeps its own turn, and a lit corner's colour is the light pass's.
 * Then the faces handed back to the processor (bust_mchip_hand_back): every face the console draws that the chip
 * cannot draw as it does, and none the chip can. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/gfx/mesh_chip.h"
#include "../src/model/light.h"
#include "../src/util/gte.h"
#include "chip_rec.h"

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

enum { NODES = 2, FACES = 7, STRIP = 4, LIT_FACE = 4, JOINT_FACE = 5, OWN_FACE = 6, TRIS_MOST = 64, H = 256, LAYER = 5 };

static bust_texture const *no_texture(void *const ctx, u32 const id)
{
	(void)ctx; (void)id;
	return NULL;
}

/* A quad's or a triangle's corners under their nodes. */
static void face_put(bust_mesh_rec *const r, int const nverts, s16 const p[][4], u32 const base, u8 const flags)
{
	memset(r, 0, sizeof *r);
	r->nverts = (u8)nverts;
	r->flags = flags;
	r->node = p[0][3];
	for (int k = 0; k < nverts; k++) {
		memcpy(r->pos[k], p[k], sizeof r->pos[k]);
		r->base[k] = base;
		r->nrm[k][2] = -4096;
		r->nrm[k][3] = p[k][3];
	}
}

/* The triangle of three of a face's corners as the coprocessor projects them, found among the drawn ones: the first
 * unused one within a pixel and a half at every corner (the integers drop a place's fraction, and their division is a
 * unit off at most). */
static drawn_tri *tri_find(chip_rec *const c, bust_mesh_rec const *const r, int const a, int const b, int const d, s32 const node_m[][3][4])
{
	int const corner[3] = { a, b, d };
	f32 ex[3], ey[3];
	for (int k = 0; k < 3; k++) {
		s16 const *const p = r->pos[corner[k]];
		s32 mac[3], sx, sy, sz;
		bust_gte_mac(node_m[p[3]], p[0], p[1], p[2], mac);
		bust_gte_screen(mac, H, &sx, &sy, &sz);
		ex[k] = (f32)sx; ey[k] = (f32)sy;
	}
	for (int i = 0; i < c->tris; i++) {
		drawn_tri *const t = &c->tri[i];
		bool same = !t->used;
		for (int k = 0; k < 3; k++) {
			same = same && fabsf(t->x[k] - ex[k]) <= 1.5f && fabsf(t->y[k] - ey[k]) <= 1.5f;
		}
		if (same) {
			t->used = true;
			return t;
		}
	}
	return NULL;
}

/* The faces handed back: quads of one node at the eye's own place and axes, so a corner's numbers are its place before
 * the eye; at every distance from behind the eye to far before it, from far left to far right, each tilted across two
 * distances, wide ones that start in the frame and end past the reach, long thin ones, and two before the eye that
 * land wider and taller than the console draws. Held against the console's own
 * transform of the same faces (mesh_soft.h bust_msoft_begin, bust_msoft_drawn). */
enum { HAND_Z = 9, HAND_X = 11, HAND_WIDE = 3, HAND_LONG = 2, HAND_BIG = 2, HAND_FACES = HAND_Z * HAND_X + HAND_WIDE + HAND_LONG + HAND_BIG, HAND_W = 512, HAND_TALL = 256 };
#define HAND_REACH 4.0f

/* One frame of the handed-back mesh under a node's matrix: each face's corners before the eye are the coprocessor's
 * own sums. `axes`: the eye's own axes, where the kinds of face are known to be there. */
static int hand_frame(chip_rec *const c, bust_ff *const ff, bust_mchip *const chip, bust_msoft *const soft, bust_msoft *const console, bust_mesh_rec const *const v,
	s32 const node_m[1][3][4], bool const axes)
{
	static s32 const node_l[1][3][4];
	bust_msoft_frame const f = { .node_m = node_m, .node_l = node_l, .h = H, .sx = 1.0f, .sy = 1.0f, .right = HAND_W - 1, .bottom = HAND_TALL - 1 };
	bust_mchip_frame(chip, ff, soft, v, &f);
	bust_msoft_begin(console, &f);
	static u32 all[HAND_FACES], kept[HAND_FACES];
	bool drawn[HAND_FACES] = { false };
	for (u32 i = 0; i < HAND_FACES; i++) {
		all[i] = i;
	}
	int const draws = bust_msoft_drawn(console, all, HAND_FACES, kept, NULL);
	for (int k = 0; k < draws; k++) {
		drawn[all[kept[k]]] = true;
	}
	/* the chip's nearest depth, or half the projection distance: from there the console's divide is the chip's */
	f32 const near = 0.5f * (f32)H + 1.0f > BUST_FF_NEAR ? 0.5f * (f32)H + 1.0f : BUST_FF_NEAR;
	/* the reach from the axis, a few pixels either way left in doubt: across, where the console holds a corner at its
	 * coordinates' end (nearer than the driver's reach here); up and down, the driver's heights from the frame's middle */
	f32 const reach_x = (f32)(BUST_GTE_XY_MAX - BUST_GTE_OFX) - 1.0f, reach_y = HAND_REACH * (f32)(HAND_TALL - 1), doubt = 3.0f;
	int handed = 0, behind_drawn = 0, past_drawn = 0, large_handed = 0, chips = 0, unseen = 0;
	for (int i = 0; i < HAND_FACES; i++) {
		bool nearer = false, past = false, may_be_past = false, behind = true;
		/* every corner well past one side of the frame, where the console itself puts it */
		enum { OFF = 6 };
		bool left = true, right = true, above = true, below = true, out = false;
		s32 x0 = 0, x1 = 0, y0 = 0, y1 = 0;
		for (int k = 0; k < 4; k++) {
			s32 mac[3], sx, sy, sz;
			bust_gte_mac(node_m[0], v[i].pos[k][0], v[i].pos[k][1], v[i].pos[k][2], mac);
			bust_gte_screen(mac, H, &sx, &sy, &sz);
			left = left && sx < -OFF;
			right = right && sx > HAND_W - 1 + OFF;
			above = above && sy < -OFF;
			below = below && sy > HAND_TALL - 1 + OFF;
			x0 = !k || sx < x0 ? sx : x0; x1 = !k || sx > x1 ? sx : x1;
			y0 = !k || sy < y0 ? sy : y0; y1 = !k || sy > y1 ? sy : y1;
			f32 const x = fabsf((f32)mac[0]) * (f32)H, y = fabsf((f32)mac[1]) * (f32)H, z = (f32)mac[2];
			nearer = nearer || z < near;
			behind = behind && z <= 0.0f;
			past = past || x > (reach_x + doubt) * z || y > (reach_y + doubt) * z;
			may_be_past = may_be_past || x > (reach_x - doubt) * z || y > (reach_y - doubt) * z;
		}
		/* larger than the console draws (it drops it), or within a few pixels of that */
		bool const large = x1 - x0 > 1023 || y1 - y0 > 511, may_be_large = x1 - x0 > 1023 - 8 || y1 - y0 > 511 - 8;
		/* wholly off the frame, where the chip draws nothing either: its to keep, whatever its corners */
		out = x1 < 0 || x0 > HAND_W - 1 || y1 < 0 || y0 > HAND_TALL - 1;
		bool const is = bust_mchip_face_handed(chip, i);
		handed += is;
		CHECK(is || (!drawn[i] && out) || !(nearer || past || large), "face %d is not the chip's to draw as the console does, and is not handed back", i);
		CHECK(!is || nearer || may_be_past || may_be_large, "face %d is the chip's whole, and is handed back", i);
		large_handed += is && !nearer && !past && large;
		bool const off = left || right || above || below;
		CHECK(!is || !off, "face %d lands past one side of the frame whole, and is handed back", i);
		unseen += off && (nearer || past);
		behind_drawn += is && drawn[i] && behind;
		past_drawn += is && drawn[i] && !nearer && past;
		chips += !is && drawn[i];
	}
	if (axes) {
		CHECK(behind_drawn > 0, "the console draws a face behind the eye, its corners twice as far from the axis: handed back (%d)", behind_drawn);
		CHECK(past_drawn > 0, "it draws a face that ends past the reach, that corner at its space's side: handed back (%d)", past_drawn);
		CHECK(large_handed == HAND_BIG, "it drops a face wider or taller than it draws: handed back, not the chip's (%d)", large_handed);
	}
	CHECK(!axes || (chips > 0 && handed > 0 && unseen > 0), "the chip keeps faces before the eye, and near ones past a side are left alone: %d kept, %d handed, %d left of %d",
		chips, handed, unseen, HAND_FACES);
	u32 const *turn = NULL;
	CHECK(bust_mchip_own(chip, &turn) == handed, "the handed back take a turn in the frame's order (%d)", handed);
	/* the chip's draw has the other faces' triangles alone: a handed face's are three times one corner */
	c->tris = 0;
	bust_mchip_draw(chip, ff, no_texture, NULL);
	int whole = 0;
	for (int i = 0; i < c->tris && i < c->tri_room; i++) {
		drawn_tri const *const t = &c->tri[i];
		whole += t->x[0] != t->x[1] || t->y[0] != t->y[1] || t->x[0] != t->x[2] || t->y[0] != t->y[2];
	}
	/* (a face seen from its edge is no triangle either: the count is exact under the eye's own axes) */
	CHECK(c->tris == 2 * HAND_FACES && whole <= 2 * (HAND_FACES - handed) && (!axes || whole == 2 * (HAND_FACES - handed)), "the chip draws the faces not handed back, and no other: %d triangles of %d for %d faces",
		whole, c->tris, HAND_FACES - handed);
	return handed;
}

static void hand_back_check(void)
{
	static drawn_tri tri_room[4 * HAND_FACES];
	chip_rec c;
	memset(&c, 0, sizeof c);
	c.tri = tri_room;
	c.tri_room = 4 * HAND_FACES;
	bust_ff_driver const d = { .self = &c, .caps = { .mesh_reach_x = HAND_REACH, .mesh_reach_y = HAND_REACH }, .begin = rec_begin, .run = rec_run,
		.end = rec_end, .chip_mem = rec_mem, .chip_mem_free = rec_mem_free, .mesh_view = rec_view, .mesh_node = rec_node, .mesh_joints = rec_joints,
		.mesh_draw = rec_draw };
	bust_ff *const ff = bust_ff_create(&d);
	static s16 const zs[HAND_Z] = { -900, -300, -60, 20, 110, 170, 260, 600, 2000 };
	static s16 const xs[HAND_X] = { -3000, -1200, -500, -180, -60, 0, 60, 180, 500, 1200, 3000 };
	static s16 const ys[4] = { 0, -260, 900, -2400 };   /* a row's height: in the frame, at its side, past it, far past it */
	static bust_mesh_rec v[HAND_FACES];
	static bust_mesh_gface gf[HAND_FACES];
	static bust_mchip_face cf[HAND_FACES];
	int n = 0;
	for (int zi = 0; zi < HAND_Z; zi++) {
		for (int xi = 0; xi < HAND_X; xi++) {
			s16 const x0 = (s16)(xs[xi] - 30), x1 = (s16)(xs[xi] + 30), z0 = zs[zi], z1 = (s16)(zs[zi] + 50);
			s16 const y0 = (s16)(ys[(zi + xi) % 4] - 30), y1 = (s16)(y0 + 60);
			s16 const p[4][4] = { { x0, y0, z0, 0 }, { x1, y0, z1, 0 }, { x1, y1, z1, 0 }, { x0, y1, z0, 0 } };
			face_put(&v[n++], 4, p, 0x808080u, BUST_MVTX_DOUBLE);
		}
	}
	for (int k = 0; k < HAND_WIDE; k++) {   /* from inside the frame to past the reach, 200 to 300 before the eye */
		s16 const z = (s16)(200 + 50 * k);
		s16 const p[4][4] = { { 100, -30, z, 0 }, { 3000, -30, z, 0 }, { 3000, 30, z, 0 }, { 100, 30, z, 0 } };
		face_put(&v[n++], 4, p, 0x808080u, BUST_MVTX_DOUBLE);
	}
	for (int k = 0; k < HAND_BIG; k++) {   /* 300 before the eye, 1,400 across then 700 up: 1,195 and 597 pixels */
		s16 const x = (s16)(k ? 100 : 700), y = (s16)(k ? 350 : 30);
		s16 const p[4][4] = { { (s16)-x, (s16)-y, 300, 0 }, { x, (s16)-y, 300, 0 }, { x, y, 300, 0 }, { (s16)-x, y, 300, 0 } };
		face_put(&v[n++], 4, p, 0x808080u, BUST_MVTX_DOUBLE);
	}
	for (int k = 0; k < HAND_LONG; k++) {   /* long and thin along the direction the turned node's view stretches most */
		s16 const y = (s16)(k * 40);
		s16 const p[4][4] = { { -200, y, -200, 0 }, { 200, y, 200, 0 }, { 200, (s16)(y + 10), 200, 0 }, { -200, (s16)(y + 10), -200, 0 } };
		face_put(&v[n++], 4, p, 0x808080u, BUST_MVTX_DOUBLE);
	}
	for (int i = 0; i < HAND_FACES; i++) {
		gf[i] = (bust_mesh_gface){ .nverts = 4, .zgroup = true, .chip = true };
		cf[i] = (bust_mchip_face){ 0, 0, BUST_BLEND_OPAQUE, true, false };
	}
	bust_msoft *const soft = bust_msoft_create(v, gf, HAND_FACES, 0, 1), *const console = bust_msoft_create(v, gf, HAND_FACES, 0, 1);
	bust_mchip *const chip = ff && soft ? bust_mchip_create(ff, soft, v, cf, HAND_FACES) : NULL;
	CHECK(soft && console && chip && bust_mchip_hand_back(chip, ff, v), "a mesh whose faces are handed back");
	if (!soft || !console || !chip) {
		return;
	}
	/* the eye's own axes; then the node turned 45 degrees about the upright axis under a view that stretches x by one and
	 * a half (the scene's: a row of the matrix is longer than any column), at many places; then the first again */
	static s32 const straight[1][3][4] = { { { 4096, 0, 0, 0 }, { 0, 4096, 0, 0 }, { 0, 0, 4096, 0 } } };
	s32 turned[1][3][4] = { { { 4344, 0, 4344, 0 }, { 0, 4096, 0, -50 * 4096 }, { -2896, 0, 2896, 0 } } };
	bust_ff_frame const frame = { .w = HAND_W, .h = HAND_TALL };
	bust_ff_begin(ff, &frame);
	int const first = hand_frame(&c, ff, chip, soft, console, v, straight, true);
	for (int z = -150; z <= 450; z += 150) {   /* moved a little at a time, behind the eye too (there a side's bound is on x alone, the stretched axis) */
		for (int x = -2000; x <= 2000; x += 23) {
			turned[0][0][3] = x * 4096;
			turned[0][2][3] = z * 4096;
			(void)hand_frame(&c, ff, chip, soft, console, v, (s32 const (*)[3][4])turned, false);
		}
	}
	CHECK(hand_frame(&c, ff, chip, soft, console, v, straight, true) == first, "a frame's handed faces are that frame's alone");
	bust_ff_end(ff);
	bust_mchip_destroy(ff, chip);
	bust_msoft_destroy(soft);
	bust_msoft_destroy(console);
	bust_ff_destroy(ff);
}

int main(void)
{
	static drawn_tri tri_room[TRIS_MOST];
	chip_rec c;
	memset(&c, 0, sizeof c);
	c.tri = tri_room;
	c.tri_room = TRIS_MOST;
	bust_ff_driver const d = { .self = &c, .begin = rec_begin, .run = rec_run, .end = rec_end, .chip_mem = rec_mem, .chip_mem_free = rec_mem_free,
		.mesh_view = rec_view, .mesh_node = rec_node, .mesh_joints = rec_joints, .mesh_draw = rec_draw };
	bust_ff *const ff = bust_ff_create(&d);
	CHECK(ff && bust_ff_mesh_capable(ff), "a driver with the chip's transform");
	if (!ff) {
		return 1;
	}

	/* a strip of four quads under node 0 that share their sides' corners, a lit triangle under node 1, a quad across the
	 * two nodes, and a semi-transparent quad under node 1 */
	bust_mesh_rec v[FACES];
	bust_mesh_gface gf[FACES];
	bust_mchip_face cf[FACES];
	for (int k = 0; k < STRIP; k++) {
		s16 const x0 = (s16)(k * 40), x1 = (s16)(x0 + 40);
		s16 const p[4][4] = { { x0, 0, 0, 0 }, { x1, 0, 0, 0 }, { x1, 40, 0, 0 }, { x0, 40, 0, 0 } };
		face_put(&v[k], 4, p, 0x406080u, 0);
	}
	{
		s16 const p[3][4] = { { 0, 0, 0, 1 }, { 50, 10, 20, 1 }, { 10, 60, -20, 1 } };
		face_put(&v[LIT_FACE], 3, p, 0x808080u, BUST_MVTX_LIT);
	}
	{
		s16 const p[4][4] = { { 160, 0, 0, 0 }, { 160, 40, 0, 0 }, { 0, 60, 0, 1 }, { 0, 0, 0, 1 } };
		face_put(&v[JOINT_FACE], 4, p, 0x2040c0u, 0);
	}
	{
		s16 const p[4][4] = { { -60, -60, 30, 1 }, { -20, -60, 30, 1 }, { -20, -20, 30, 1 }, { -60, -20, 30, 1 } };
		face_put(&v[OWN_FACE], 4, p, 0xc0c0c0u, 0);
	}
	int corners = 0;
	for (int i = 0; i < FACES; i++) {
		gf[i] = (bust_mesh_gface){ .blend = i == OWN_FACE ? BUST_BLEND_AVG : BUST_BLEND_OPAQUE, .nverts = v[i].nverts, .zgroup = true };
		cf[i] = (bust_mchip_face){ 0, 0, gf[i].blend, true, false };
		corners += v[i].nverts;
	}
	bust_msoft *const soft = bust_msoft_create(v, gf, FACES, 0, NODES);
	bust_mchip *const chip = soft ? bust_mchip_create(ff, soft, v, cf, FACES) : NULL;
	CHECK(soft && chip, "the mesh's tables and its corners for the chip");
	if (!soft || !chip) {
		return 1;
	}
	CHECK(c.mems == 3, "the corners, the joints' and the triangles in the chip's memory (%d)", c.mems);

	/* node 0 straight before the eye, node 1 turned 30 degrees about the eye's axis; the light straight down that axis */
	s32 node_m[NODES][3][4] = {
		{ { 4096, 0, 0, -40 * 4096 }, { 0, 4096, 0, 20 * 4096 }, { 0, 0, 4096, 900 * 4096 } },
		{ { 3547, -2048, 0, 60 * 4096 }, { 2048, 3547, 0, -30 * 4096 }, { 0, 0, 4096, 1100 * 4096 } },
	};
	s32 node_l[NODES][3][4];
	memset(node_l, 0, sizeof node_l);
	node_l[1][0][2] = -3000; node_l[1][1][2] = -1000;
	bust_msoft_frame f = { .node_m = (s32 const (*)[3][4])node_m, .node_l = (s32 const (*)[3][4])node_l, .lit = true, .h = H, .sx = 1.0f, .sy = 1.0f };
	bust_light light;
	memset(&light, 0, sizeof light);
	for (int i = 0; i < 3; i++) {
		light.lcm[i][0] = (s16)(3000 + 500 * i); light.lcm[i][1] = (s16)(900 - 700 * i);
		light.bk[i] = (u8)(40 + 30 * i);
	}
	memcpy(f.lcm, light.lcm, sizeof f.lcm);
	memcpy(f.bk, light.bk, sizeof f.bk);

	bust_ff_frame const frame = { .w = 512, .h = 256 };
	bust_ff_begin(ff, &frame);
	bust_mchip_frame(chip, ff, soft, v, &f);
	u32 const *own = NULL;
	CHECK(bust_mchip_own(chip, &own) == 1 && own[0] == OWN_FACE && bust_mchip_face_own(chip, OWN_FACE) && !bust_mchip_face_own(chip, 0),
		"the semi-transparent face alone keeps its own turn");
	CHECK(bust_mchip_grouped(chip), "the others are drawn together");
	bust_mchip_draw(chip, ff, no_texture, NULL);
	CHECK(c.tris == 2 * STRIP + 1 + 2, "the opaque faces' triangles: %d", c.tris);
	CHECK(c.draws == 3 && c.joint_draws == 1 && c.joints == 2, "a draw a node and one of the joint under its two matrices: %d draws, %d of joints, %d matrices",
		c.draws, c.joint_draws, c.joints);
	CHECK(c.corners_most == 2 * (STRIP + 1) && c.corners_most < 4 * STRIP, "the strip's quads share their corners: %d for %d", c.corners_most, 4 * STRIP);
	s16 const llm[3][3] = { { 0, 0, -3000 }, { 0, 0, -1000 }, { 0, 0, 0 } };
	u32 const lit = bust_ff_direct_colour(bust_light_sqr_rgb(llm, &light, 0, 0, -4096, 0, 0x808080u, bust_light_narrow(&light)), false);
	for (int i = 0; i < FACES; i++) {
		if (i == OWN_FACE) {
			continue;
		}
		drawn_tri const *const a = tri_find(&c, &v[i], 0, 1, 2, node_m);
		drawn_tri const *const b = v[i].nverts == 4 ? tri_find(&c, &v[i], 0, 2, 3, node_m) : a;
		CHECK(a && b, "face %d is where the coprocessor puts it", i);
		if (!a || !b) {
			continue;
		}
		u32 const want = i == LIT_FACE ? lit : bust_ff_direct_colour(v[i].base[0], false);
		CHECK(a->colour[0] == want && a->colour[2] == want && b->colour[1] == want, "face %d's colour: %08x for %08x", i, (unsigned)a->colour[0], (unsigned)want);
		CHECK((a->flags & BUST_FF_MESH_WRITE) && ((a->flags & BUST_FF_MESH_JOINTS) != 0) == (i == JOINT_FACE) && (a->flags & BUST_FF_MESH_CULL),
			"face %d writes its depth, one side drawn (%x)", i, (unsigned)a->flags);
	}
	CHECK(lit != bust_ff_direct_colour(0x808080u, false), "the lit face's colour is the light's (%08x)", (unsigned)lit);

	int const before = c.tris;
	bust_mchip_draw_face(chip, ff, OWN_FACE, no_texture, NULL);
	CHECK(c.tris == before + 2 && c.own_draws == 1, "the semi-transparent face at its turn: its own four corners");
	drawn_tri const *const o = tri_find(&c, &v[OWN_FACE], 0, 1, 2, node_m);
	CHECK(o && tri_find(&c, &v[OWN_FACE], 0, 2, 3, node_m) && !(o->flags & BUST_FF_MESH_WRITE), "in its place, writing no depth");
	bust_mchip_draw_face(chip, ff, 0, no_texture, NULL);
	CHECK(c.tris == before + 2, "a face of a group has no turn of its own");

	/* a face made semi-transparent leaves its group at the next frame */
	cf[1].blend = BUST_BLEND_ADDITIVE;
	bust_mchip_face_set(chip, 1, &cf[1]);
	CHECK(!bust_mchip_grouped(chip) && bust_mchip_own(chip, &own) == 0, "the groups wait for the frame");
	bust_mchip_frame(chip, ff, soft, v, &f);
	c.tris = c.corners_most = 0;
	bust_mchip_draw(chip, ff, no_texture, NULL);
	CHECK(bust_mchip_own(chip, &own) == 2 && c.tris == 2 * (STRIP - 1) + 1 + 2, "two faces at their own turn then, the others together: %d triangles", c.tris);
	CHECK(c.corners_most == 2 * (STRIP + 1), "the strip's other quads still name every corner of it once (%d)", c.corners_most);

	f32 const far = bust_mchip_far(chip);
	CHECK(far >= 1100.0f && far < 1100.0f + 400.0f, "no corner is past the farthest node's origin and the mesh's reach: %.0f", (double)far);

	/* a layer: five quads no depth is tested for, two masked under node 0, one under node 1, one additive under node 0, and
	 * one the frame leaves out; the frame's four are a draw a material and a node, in the mesh's one place */
	bust_mesh_rec lv[LAYER];
	bust_mesh_gface lg[LAYER];
	bust_mchip_face lf[LAYER];
	for (int i = 0; i < LAYER; i++) {
		s16 const n = i == 1 ? 1 : 0, x0 = (s16)(i * 30 - 60), x1 = (s16)(x0 + 30);
		s16 const p[4][4] = { { x0, 0, 0, n }, { x1, 0, 0, n }, { x1, 30, 0, n }, { x0, 30, 0, n } };
		face_put(&lv[i], 4, p, 0x303030u, 0);
		lg[i] = (bust_mesh_gface){ .blend = i == 3 ? BUST_BLEND_ADDITIVE : BUST_BLEND_SUBTRACTIVE, .nverts = 4, .layer = true, .mask = i != 3 };
		lf[i] = (bust_mchip_face){ 0, 0, lg[i].blend, false, lg[i].mask };
	}
	bust_msoft *const lsoft = bust_msoft_create(lv, lg, LAYER, 0, NODES);
	bust_mchip *const layer = lsoft ? bust_mchip_create(ff, lsoft, lv, lf, LAYER) : NULL;
	CHECK(lsoft && layer, "a layer's tables and corners");
	if (lsoft && layer) {
		bust_mchip_frame(layer, ff, lsoft, lv, &f);
		CHECK(bust_mchip_own(layer, &own) == LAYER && !bust_mchip_grouped(layer), "every face of a layer is one drawn at its own turn");
		u32 const listed[4] = { 0, 1, 2, 3 };
		bust_mchip_layer(layer, listed, 4);
		c.tris = c.draws = c.own_draws = c.masked_draws = c.blended_draws = 0;
		bust_mchip_draw(layer, ff, no_texture, NULL);
		CHECK(c.draws == 3 && c.own_draws == 0 && c.tris == 8, "the frame's four faces in three draws: %d draws (%d of one face), %d triangles", c.draws, c.own_draws, c.tris);
		CHECK(c.masked_draws == 2 && c.blended_draws == 3, "the masked ones under the mask bit, every one blended: %d, %d", c.masked_draws, c.blended_draws);
		for (int i = 0; i < 4; i++) {
			drawn_tri const *const a = tri_find(&c, &lv[i], 0, 1, 2, node_m);
			CHECK(a && tri_find(&c, &lv[i], 0, 2, 3, node_m), "the layer's face %d is where the coprocessor puts it", i);
			CHECK(a && !(a->flags & BUST_FF_MESH_WRITE) && (a->flags & BUST_FF_MESH_CULL) && a->colour[0] == bust_ff_direct_colour(0x303030u, false),
				"writing no depth, one side drawn, in its colour");
		}
		/* another row or mask bit is the draw's alone: the corners stay, and the faces told after it are drawn by it */
		lf[0].mask = false;
		bust_mchip_face_set(layer, 0, &lf[0]);
		CHECK(bust_mchip_own(layer, &own) == LAYER, "a face's mask bit changed: the corners are not made again");
		bust_mchip_layer(layer, listed, 4);
		c.draws = c.masked_draws = 0;
		bust_mchip_draw(layer, ff, no_texture, NULL);
		CHECK(c.draws == 4 && c.masked_draws == 2, "and its draw is another: %d draws, %d masked", c.draws, c.masked_draws);
		/* a face told twice, alone of its material: its triangles' room is one face's, the second is a draw of its own */
		u32 const twice[2] = { 3, 3 };
		bust_mchip_layer(layer, twice, 2);
		c.draws = c.own_draws = 0;
		bust_mchip_draw(layer, ff, no_texture, NULL);
		CHECK(c.draws == 2 && c.own_draws == 1, "a face told twice: %d draws (%d of one face)", c.draws, c.own_draws);
		/* the next frame begins with no face listed */
		bust_mchip_frame(layer, ff, lsoft, lv, &f);
		c.draws = 0;
		bust_mchip_draw(layer, ff, no_texture, NULL);
		CHECK(c.draws == 0, "a frame that lists no face draws none (%d)", c.draws);
	}
	bust_mchip_destroy(ff, layer);
	bust_msoft_destroy(lsoft);

	bust_ff_end(ff);
	bust_mchip_destroy(ff, chip);
	bust_msoft_destroy(soft);
	CHECK(c.mems == 0, "the chip's memory given back (%d)", c.mems);
	bust_ff_destroy(ff);
	hand_back_check();
	if (failures) {
		printf("%d failure(s)\n", failures);
		return 1;
	}
	printf("test_mesh_chip: ok (%d corners given, %d in the strip's draw)\n", corners, 2 * (STRIP + 1));
	return 0;
}
