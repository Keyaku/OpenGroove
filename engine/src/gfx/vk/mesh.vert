#version 450
// mesh.vert — the GPU meshes' vertex shader (gfx.h "GPU meshes"), for both GPU back ends: Vulkan compiles this file
// (tools/vk_spirv.sh), OpenGL 3.3 / ES 3.0 takes everything below the first line as a string (src/gfx/mesh_glsl.h, written
// by the same script) behind its own version header. A corner reads its whole face's record (bust_mesh_rec: FACE below,
// by the vertex's number, four to a face); the shader places the face's corners under their nodes' matrices, projects them as app/projection.c does, tests the face as
// gfx.c's bust_gfx_submit does (the back face, the GPU's size limit), lights the corner as model/light.c does, and hands
// the fragment shader what the polygons' vertex shader hands it.
// ORDERED 1: the frame is drawn in the painter's order through the depth buffer (gfx_vk.c, gfx_gl.c draw_ordered), and a
// corner's depth is aOrder, its face's place in the order. ORDERED 2 (gfx.h BUST_DEPTH_SCENE): a corner's depth is its own,
// nearer by aOrder, its face's step for its place among the painted faces
// HULL (a define ahead of this text: the back ends' second build of it): the faces of an outline's hull (gfx.h
// bust_gfx_set_outline) in place of the faces themselves: the ones turned from the eye, each corner pushed out along its
// outline normal by the mesh's line width, in the line's colour, unlit; drawn by vk/hull.frag (gfx_gl.c hull_fs)
#ifdef VULKAN
#define UBLOCK(b) layout(std140, set = 1, binding = b) uniform
#define VOUT(l) layout(location = l) out
#if defined(FX_VERTEX) || defined(FX_OUTLINE)
// a shader effect's vertex stage (FX_VERTEX) or its outline's (FX_OUTLINE, with HULL): vk_fx.c's builds
layout(push_constant) uniform PC { vec2 size; int dither; int pass; float fx_time_; float fx_p[8]; layout(offset = 64) int ordered; } pc;
layout(set = 2, binding = 0) uniform FxGame { float state[10]; } fx_game_;   // the game's state (gfx_vk.c fx_game)
#define fx_time pc.fx_time_
#define fx_state_ fx_game_.state
#else
layout(push_constant) uniform PC { vec2 size; int dither; int pass; layout(offset = 64) int ordered; } pc;
#endif
#define uSize pc.size
#define uPass pc.pass
#define ORDERED pc.ordered
#else
#define UBLOCK(b) layout(std140) uniform
#define VOUT(l) out
uniform vec2 uSize;   // the framebuffer's size
uniform int uPass;    // the STP pass (the fragment shader's)
uniform int uOrdered;
#define ORDERED uOrdered
#endif
layout(location = 0) in float aOrder;

// What only some pipelines need, left out of the others' code (Vulkan: the pipeline's constants, gfx_vk.c fx_spec; OpenGL
// builds it all): the dither's rule for an untextured face (the console's colour alone reads it: every corner lit once
// more), and each corner's light alone (a shader effect's fx_light: the corner lit a second time).
#ifdef VULKAN
layout(constant_id = 1) const bool PS1 = false;
layout(constant_id = 3) const bool LIGHT_ALONE = false;
#else
const bool PS1 = true;
const bool LIGHT_ALONE = true;
#endif

// The faces' records (gfx.h bust_mesh_rec, 32 words each as eight groups of four): the corners' positions and nodes
// (groups 0, 1), their normal records and lighting nodes (2, 3), their base colours and squarings (4), their texels (5),
// the texture's place and its palette as the polygons' aTex and aPal (6), then the face's node and palette row, its
// corner count and BUST_MVTX_* flags, and the corners' outline normals, two bytes each (7). Vulkan reads them from a
// buffer, OpenGL from a texture 128 faces wide.
#ifdef VULKAN
layout(std430, set = 1, binding = 3) readonly buffer Faces { ivec4 fw[]; };
#define FACE(k) fw[face * 8 + (k)]
#define VERTEX gl_VertexIndex
#else
uniform highp isampler2D uFaces;
#define FACE(k) texelFetch(uFaces, ivec2((face & 127) * 8 + (k), face >> 7), 0)
#define VERTEX gl_VertexID
#endif

// The two signed 16-bit pairs of two words.
ivec4 pairs(int a, int b) { return ivec4((a << 16) >> 16, a >> 16, (b << 16) >> 16, b >> 16); }

// The frame's nodes and meshes (gfx.c mesh_pool). A node: its matrix's three rows (the integers of the original's
// transform, or the floats' bits), and its light matrix's rows with, in w, the depth cue's IR0, the hidden flag and its
// mesh. A mesh: its light's colour matrix rows (w: the back colour), then (kind, h, lit, light model); and (the drawing
// space's scale x, y, its y at the top, the projection's x shift), (the near plane, the mesh's own colour r | g << 8 |
// b << 16, its part, its outline's mark), (its outline's colour r, g, b and width in pixels of a 720-line picture).
UBLOCK(0) Nodes { ivec4 nm[1008]; };
UBLOCK(1) Lights { ivec4 nl[1008]; };
UBLOCK(2) Meshes { ivec4 mi[64]; vec4 mf[48]; };

VOUT(0) vec2 vUV;
VOUT(1) vec3 vCol;
flat VOUT(2) vec4 vTexF;
flat VOUT(3) vec4 vPalF;
flat VOUT(4) vec2 vKill;
flat VOUT(5) float vScene;
VOUT(6) float vLight;   // the corner's light alone (gfx.h bust_poly.light), as the polygons' vertex shader hands it
flat VOUT(7) float vMark;   // the frame's alpha under a shade stage: the part's mark (scene.vert's)
#if defined(FX_VERTEX) || defined(FX_OUTLINE)
// (OpenGL puts the effect's uniforms, fx_time and fx_state_ among them, in front of its code at the marker)
float fx_part;   // the corner's part, as the shade stage's
#ifdef FX_VARY
VOUT(8) vec4 vFx;       // the vertex stage's own values: the shade stage's fx_v
#define fx_v vFx
#endif
//@FX@
#endif

const int OFX = 256, OFY = 128;
const int FLAG_DOUBLE = 1, FLAG_LIT = 2, FLAG_BIAS = 4, FLAG_SHADED = 8, FLAG_REC_VARY = 16, FLAG_BASE_VARY = 32, FLAG_MESH_COLOUR = 64, FLAG_HULL = 128;
const float DEPTH_UNIT = 4096.0 / 341.0;   // a depth unit (SZ x ZSF >> 12, ZSF 0x155) in view units

// The GTE's MAC1..3 of a vertex under a node: (t + R . v) >> 12, a 64-bit sum on the console, here in two halves.
ivec3 node_mac(int n, ivec3 v)
{
	ivec3 r;
	for (int i = 0; i < 3; i++) {
		ivec4 m = nm[n * 3 + i];
		ivec3 hi = m.xyz >> 12, lo = m.xyz & 4095;
		int h = (m.w >> 12) + hi.x * v.x + hi.y * v.y + hi.z * v.z;
		int l = (m.w & 4095) + lo.x * v.x + lo.y * v.y + lo.z * v.z;
		r[i] = h + (l >> 12);
	}
	return r;
}

// The GTE's divide (projection.c bust_gte_div): min(0x1ffff, h * 0x10000 / sz3) by the UNR table's Newton-Raphson.
int gte_div(int h, int sz3)
{
	if (h >= sz3 * 2) return 0x1ffff;
	int z = 0, s = sz3;
	if (s < 0x100) { z += 8; s <<= 8; }
	if (s < 0x1000) { z += 4; s <<= 4; }
	if (s < 0x4000) { z += 2; s <<= 2; }
	if (s < 0x8000) { z += 1; s <<= 1; }
	uint n = uint(h) << uint(z);
	int ti = ((s & 0x7fff) + 0x40) >> 7;
	// the UNR table's entry, 0x40000 / d by a float quotient set right by integer products (a GPU may have no
	// integer divide; the quotient is within one of the exact one, and floors one low where d divides 0x40000)
	int d = ti + 0x100, q = int(262144.0 / float(d));
	q += int((q + 1) * d <= 0x40000) - int(q * d > 0x40000);
	int u = max(0, (q + 1) / 2 - 0x101) + 0x101;
	int r = ((0x80 - u * s) >> 8) & 0x1ffff;
	uint recip = uint((u * r + 0x80) >> 8);
	// (recip * n + 0x8000) >> 16, a 64-bit product, by 16-bit halves
	uint a = recip >> 16u, b = recip & 0xffffu, c = n >> 16u, e = n & 0xffffu;
	uint res = ((a * c) << 16u) + a * e + b * c + ((b * e + 0x8000u) >> 16u);
	return int(min(res, 0x1ffffu));
}

// The original's projection of a corner (projection.c orig_finish): the screen x, y (before the x shift) and the depth.
ivec3 project_int(ivec4 p, int h)
{
	ivec3 mac = node_mac(p.w, p.xyz);
	int sz = clamp(mac.z, 0, 0xffff);
	int dv = gte_div(h, sz);
	int ir1 = clamp(mac.x, -0x8000, 0x7fff), ir2 = clamp(mac.y, -0x8000, 0x7fff);
	int dh = dv >> 16, dl = dv & 0xffff;
	int rx = OFX + ir1 * dh + ((ir1 * dl) >> 16);
	int ry = OFY + ir2 * dh + ((ir2 * dl) >> 16);
	return ivec3(clamp(rx, -1024, 1023), clamp(ry, -1024, 1023), (sz * 341) >> 12);
}

// A corner in view space under the float projection (its node's matrix as floats).
vec3 view_point(ivec4 p)
{
	vec3 v = vec3(p.xyz);
	vec4 r0 = intBitsToFloat(nm[p.w * 3]), r1 = intBitsToFloat(nm[p.w * 3 + 1]), r2 = intBitsToFloat(nm[p.w * 3 + 2]);
	return vec3(dot(r0.xyz, v) + r0.w, dot(r1.xyz, v) + r1.w, dot(r2.xyz, v) + r2.w);
}

// The float projection of a view-space point at or past the near plane (projection.c enh_project_view), before the x shift.
vec2 project_view(vec3 p, float h, float near)
{
	float k = h / max(p.z, near);
	return vec2(float(OFX) + p.x * k, float(OFY) + p.y * k);
}

// The light pass on a corner's record (light.c bust_light_ncd_sqr, bust_light_ncd_soft; the depth cue of scene.c): its
// normal and lighting node, its base colour and squarings.
ivec3 lit_colour(ivec4 rec, uint word, int mesh, int model)
{
	int ln = rec.w, sqr = int(word >> 24u);
	ivec3 nn = rec.xyz, base = ivec3(int(word & 255u), int((word >> 8u) & 255u), int((word >> 16u) & 255u));
	ivec4 l0 = nl[ln * 3], l1 = nl[ln * 3 + 1], l2 = nl[ln * 3 + 2];
	ivec3 ir = ivec3(l0.x * nn.x + l0.y * nn.y + l0.z * nn.z, l1.x * nn.x + l1.y * nn.y + l1.z * nn.z,
		l2.x * nn.x + l2.y * nn.y + l2.z * nn.z) >> 12;
	// io: the original's terms; ir: SOFT's (the wrap up to 1.0, the original's past it), the original's without it
	ivec3 io = clamp(ir, 0, 0x7fff);
	if (model == 1) {
		ivec3 d = clamp(ir, -0x1000, 0x7fff), hh = (min(d, 0x1000) + 0x1000) >> 1;
		ir = max((hh * hh) >> 12, d);
	} else ir = io;
	for (int k = 0; k < 4; k++)
		if (k < sqr) {
			ir = clamp((ir * ir) >> 12, 0, 0x7fff);
			io = clamp((io * io) >> 12, 0, 0x7fff);
		}
	// (BK << 16 + LCM . ir) >> 12, a 64-bit sum, in two halves; a negative entry of the colour matrix takes the original's term
	ivec3 o;
	for (int j = 0; j < 3; j++) {
		ivec4 c = mi[mesh * 4 + j];
		ivec3 t = ivec3(c.x > 0 ? ir.x : io.x, c.y > 0 ? ir.y : io.y, c.z > 0 ? ir.z : io.z), ih = t >> 12, il = t & 4095;
		int hi = c.w * 16 + c.x * ih.x + c.y * ih.y + c.z * ih.z;
		int lo = c.x * il.x + c.y * il.y + c.z * il.z;
		o[j] = clamp((base[j] * clamp(hi + (lo >> 12), 0, 0x7fff)) >> 12, 0, 255);
	}
	return o - ((o * l0.w) >> 12);
}

#ifdef HULL
// A corner's outline normal (gfx.h bust_mesh_rec.onrm, bust_gfx_oct_encode) in its node's model space.
vec3 oct_decode(int word, int k)
{
	vec2 e = vec2(float((word >> (k * 16)) & 255), float((word >> (k * 16 + 8)) & 255)) * (2.0 / 255.0) - 1.0;
	vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
	float t = max(-n.z, 0.0);
	n.xy += vec2(n.x >= 0.0 ? -t : t, n.y >= 0.0 ? -t : t);
	return n;
}
#endif

void main()
{
	int face = VERTEX >> 2, corner = VERTEX & 3;
	ivec4 g0 = FACE(0), g1 = FACE(1), g2 = FACE(2), g3 = FACE(3), g5 = FACE(5), g6 = FACE(6), g7 = FACE(7);
	uvec4 aBase = uvec4(FACE(4));
	ivec4 aNode = ivec4(pairs(g7.x, g5[corner]));   // the face's node, the palette row, u, v
	uvec4 aTex = uvec4(pairs(g6.x, g6.y)) & 0xffffu, aPal = uvec4(pairs(g6.z, g6.w)) & 0xffffu;
	int count = g7.y & 255, flags = (g7.y >> 8) & 255;
	ivec4 own = nl[aNode.x * 3 + 1], inst = nl[aNode.x * 3 + 2];
	int mesh = inst.w;
	ivec4 mk = mi[mesh * 4 + 3];   // kind, h, lit, light model
	vec4 view = mf[mesh * 3];      // scale x, scale y, y at the top, x shift
	float near = mf[mesh * 3 + 1].x;
	int h = mk.y;
#ifdef HULL
	vec4 line = mf[mesh * 3 + 2];   // the mesh's line this frame: its colour and its width
#ifdef FX_OUTLINE
	// the effect's own say on it: the colour (0..1) and the width, by the part and the game
	fx_part = aPal.w == 0u ? 0.0 : max(mf[mesh * 3 + 1].z, 1.0);
	line = fx_outline(line);
#endif
#endif
	ivec4 P[4];
	P[0] = pairs(g0.x, g0.y); P[1] = pairs(g0.z, g0.w); P[2] = pairs(g1.x, g1.y); P[3] = pairs(g1.z, g1.w);
	bool drop = own.w != 0;   // a hidden node's face
	bool two_sided = (flags & FLAG_DOUBLE) != 0;
	int bias = (flags & FLAG_BIAS) != 0 ? 1 : 0;
	vec4 pos;
	if (mk.x == 1) {
		// the original's transform: every corner on a whole pixel; the face's winding and its size on the screen
		ivec3 S[4];
		for (int i = 0; i < 4; i++) S[i] = i < count ? project_int(P[i], h) : ivec3(0);
		ivec2 lo = S[0].xy, hi = S[0].xy;
		int area = 0;
		for (int i = 0; i < count; i++) {
			ivec3 a = S[i], b = S[i + 1 < count ? i + 1 : 0];
			area += a.x * b.y - b.x * a.y;
			lo = min(lo, a.xy);
			hi = max(hi, a.xy);
		}
		drop = drop || hi.x - lo.x > 1023 || hi.y - lo.y > 511 || (!two_sided && area <= 0);
		ivec3 q = S[corner];
		float px = float(q.x + int(view.w)) * view.x, py = (float(q.y) - view.z) * view.y;
		// the depth buffer's value as gfx.h bust_gfx_mesh_depth gives it to the polygons beside the meshes
		int d = max(q.z - bias, 0);
		float z = d < 17 ? 0.5 * (1.0 - 192.0 / (17.0 * DEPTH_UNIT)) * float(d) / 17.0 : 0.5 * (1.0 - 192.0 / (float(d) * DEPTH_UNIT));
		if (ORDERED == 1) z = aOrder;
		else if (ORDERED == 2) z = max(z - aOrder, 0.0);
#ifdef VULKAN
		pos = vec4(px / uSize.x * 2.0 - 1.0, py / uSize.y * 2.0 - 1.0, z, 1.0);
#else
		pos = vec4(px / uSize.x * 2.0 - 1.0, 1.0 - py / uSize.y * 2.0, z * 2.0 - 1.0, 1.0);
#endif
	} else {
		// the float transform: the face cut at the near plane as app/clip.c cuts it, for its winding and size alone (the
		// GPU cuts the triangles themselves at the same plane, through the clip-space z below)
		vec3 V[4];
		for (int i = 0; i < 4; i++) V[i] = i < count ? view_point(P[i]) : vec3(0.0);
		float fh = float(h);
		int kept = 0;
		vec2 first = vec2(0.0), prev = vec2(0.0), lo = vec2(1e30), hi = vec2(-1e30);
		float area = 0.0;
		for (int i = 0; i < count; i++) {
			vec3 a = V[i], b = V[i + 1 < count ? i + 1 : 0];
			bool a_in = a.z >= near, b_in = b.z >= near;
			for (int step = 0; step < 2; step++) {
				if (step == 0 ? !a_in : a_in == b_in) continue;
				vec3 c = a;
				if (step == 1) {
					c = a + (b - a) * ((near - a.z) / (b.z - a.z));
					c.z = near;
				}
				vec2 s = project_view(c, fh, near);
				if (kept == 0) first = s;
				else area += prev.x * s.y - s.x * prev.y;
				prev = s;
				lo = min(lo, s);
				hi = max(hi, s);
				kept++;
			}
		}
		area += prev.x * first.y - first.x * prev.y;
		drop = drop || kept < 3 || hi.x - lo.x > 1023.0 || hi.y - lo.y > 511.0;
#ifdef HULL
		// the hull is the faces turned from the eye, of a mesh with a line this frame
		drop = drop || two_sided || area >= 0.0 || line.a <= 0.0 || (flags & FLAG_HULL) == 0;
#else
		drop = drop || (!two_sided && area <= 0.0);
#endif
		// this corner in clip space, w its distance: x and y the projection's, z from the near plane (0) to half the buffer at
		// the far end (the other half is the layers' that are given a depth past every distance: gfx.h bust_gfx_mesh_depth)
		vec3 v = V[corner];
#ifdef HULL
		if (!drop) {
			// Each corner pushed out along its outline normal (its node's matrix turns it into the view; the side the face is
			// turned to, away from the eye) by the line's width, so many of the picture's pixels at the corner's distance.
			// Only what lies within a line's width of the part's silhouette can show, and the silhouette runs through the
			// corners whose normal is across the eye's ray: a corner whose normal points well away from the eye (`far`) is
			// pulled along the face's edge to within three widths of its neighbour that does not, and a face of such corners
			// alone is dropped. A closed part looks the same; an open one (a lid without its underside, a set piece modelled
			// from the front) no longer shows the inside of its hull through the opening.
			vec3 fn = cross(V[1] - V[0], V[2] - V[0]);
			fn = dot(fn, V[0]) < 0.0 ? -fn : fn;
			float px = line.a * uSize.y * (1.0 / 720.0) / (fh * view.y);   // the width in view units at distance 1
			vec3 H[4];
			bool far[4];
			bool any = false;
			for (int i = 0; i < 4; i++) {
				int e = i < count ? i : 0;
				int pn = P[e].w;
				vec3 on = oct_decode(e < 2 ? g7.z : g7.w, e & 1);
				vec3 nv = vec3(dot(intBitsToFloat(nm[pn * 3]).xyz, on), dot(intBitsToFloat(nm[pn * 3 + 1]).xyz, on), dot(intBitsToFloat(nm[pn * 3 + 2]).xyz, on));
				nv = dot(nv, fn) < 0.0 ? -nv : nv;
				nv *= 1.0 / max(length(nv), 1e-6);
				H[i] = V[e] + nv * (px * max(V[e].z, near));
				far[i] = dot(nv, V[e]) > 0.6 * length(V[e]);
				any = any || !far[i];
			}
			drop = drop || !any;
			v = H[corner];
			if (far[corner] && any) {
				int prev = corner == 0 ? count - 1 : corner - 1, next = corner + 1 < count ? corner + 1 : 0;
				int opp = corner + 2 < count ? corner + 2 : corner + 2 - count;
				vec3 t = !far[prev] && !far[next] ? 0.5 * (H[prev] + H[next]) : !far[prev] ? H[prev] : !far[next] ? H[next] : H[opp];
				vec3 d = v - t;
				v = t + d * min(1.0, 3.0 * px * max(t.z, near) / max(length(d), 1e-6));
			}
		}
#endif
		float sx = 2.0 * view.x / uSize.x, sy = 2.0 * view.y / uSize.y;
		float zc = 0.5 * (v.z - near - float(bias) * DEPTH_UNIT * near / max(V[0].z, near));
		if (ORDERED == 2) zc -= aOrder * v.z;
		float xc = ((float(OFX) + view.w) * sx - 1.0) * v.z + v.x * fh * sx;
		float yc = ((float(OFY) - view.z) * sy - 1.0) * v.z + v.y * fh * sy;
#ifdef VULKAN
		pos = vec4(xc, yc, zc, v.z);
#else
		pos = vec4(xc, -yc, 2.0 * zc - v.z, v.z);
#endif
	}
	drop = drop || (aPal.z != 2u && aNode.y >= int(aPal.y));   // a palette row the texture does not have
	gl_Position = drop ? vec4(2.0, 2.0, 2.0, 1.0) : pos;   // every corner of a dropped face at one point outside the picture

#ifdef HULL
	if (mk.x == 1) gl_Position = vec4(2.0, 2.0, 2.0, 1.0);   // no hull under the original's transform
	vCol = clamp(line.rgb, 0.0, 1.0);
	vMark = mf[mesh * 3 + 1].w;
	vUV = vec2(0.0);
	vTexF = vec4(0.0);
	vPalF = vec4(0.0);
	vKill = vec2(0.0);
	vScene = aPal.w == 0u ? 0.0 : max(mf[mesh * 3 + 1].z, 1.0);
	vLight = 0.0;
#else
	bool lit = (flags & FLAG_LIT) != 0 && mk.z != 0;
	ivec4 N[4];
	N[0] = pairs(g2.x, g2.y); N[1] = pairs(g2.z, g2.w); N[2] = pairs(g3.x, g3.y); N[3] = pairs(g3.z, g3.w);
	uint word = (flags & FLAG_MESH_COLOUR) != 0 ? uint(mf[mesh * 3 + 1].y) : aBase[corner];
	ivec3 col = lit ? lit_colour(N[corner], word, mesh, mk.w)
		: ivec3(int(word & 255u), int((word >> 8u) & 255u), int((word >> 16u) & 255u));
	// dithered under the console's colour as a polygon is (gfx.h bust_poly_shaded): textured, or its corners' colours differ
	bool shaded = (flags & FLAG_SHADED) != 0 || (!lit && (flags & FLAG_BASE_VARY) != 0);
	if (PS1 && !shaded && lit && (flags & FLAG_REC_VARY) != 0) {
		ivec3 c0 = lit_colour(N[0], aBase[0], mesh, mk.w);
		for (int i = 1; i < count; i++)
			if (lit_colour(N[i], aBase[i], mesh, mk.w) != c0) shaded = true;
	}
	vCol = vec3(col) / 255.0;
	vUV = vec2(aNode.zw);
	// the polygons' vertex shader's (scene.vert): the texture's place and size, its size's reciprocal, the palette row's
	// line, the alphas drawn in this pass
	// and TEXTURE UPSCALING's scale, as scene.vert reads it
	// (mode 3: its texels read from the store, the place its view's origin with the bias added)
	bool held = aPal.z == 1u || aPal.z == 3u;
	uint scale = held ? ((aTex.z >> 13u) & 3u) + 1u : 1u;
	// its plane has a filter (scene.frag FILTER): twice its scale, and 16 more where the filter is CONTOUR's (the height's top bit)
	float filtered = aPal.z == 1u && aTex.z >= 0x8000u ? 2.0 * float(scale) + (aTex.w >= 0x8000u ? 16.0 : 0.0) : 0.0;
	uvec2 size = (held ? aTex.zw & uvec2(0x1fffu, 0x7fffu) : aTex.zw) * scale;
	vUV *= float(scale);
	vTexF = vec4(vec2(aTex.xy) - (aPal.z == 3u ? 4096.0 : 0.0), vec2(size));
	vPalF = vec4(1.0 / vec2(max(size, uvec2(1u))), float(int(aPal.x) + aNode.y), (shaded ? 1.0 : 0.0) + filtered);
	vKill = uPass == 2 ? vec2(191.5 / 255.0, 2.0) : vec2(0.25, uPass == 1 ? 0.75 : 2.0);
	// the scene's part (gfx.h bust_gfx_part): the mesh's, from its frame (bust_gfx_mesh_frame), on a face of the scene's
	vScene = aPal.w == 0u ? 0.0 : max(mf[mesh * 3 + 1].z, 1.0);
	// the light alone: the corner lit on a grey base of 128 (its squarings kept) without the depth cue, as scene.c's
	// emit_face, its brightest channel, 1 + strength x 64
	vLight = 0.0;
	if (LIGHT_ALONE && lit) {
		ivec3 alone = lit_colour(N[corner], (word & 0xff000000u) | 0x808080u, mesh, mk.w);
		float cue = 1.0 - float(nl[N[corner].w * 3].w) * (1.0 / 4096.0);
		vLight = 1.0 + min(float(max(alone.r, max(alone.g, alone.b))) / max(cue, 1.0 / 16.0), 255.0) * 0.5;
	}
	vMark = vScene != 0.0 ? (192.0 + 4.0 * vScene) * (1.0 / 255.0) : 0.5;
#ifdef FX_VERTEX
	// the vertex stage, as the polygons' vertex shader runs it (scene.vert)
#ifdef FX_VARY
	vFx = vec4(0.0);
#endif
	float light = vLight < 0.5 ? -1.0 : (vLight - 1.0) * (1.0 / 64.0);
	if (vScene != 0.0) {
		fx_part = vScene;
		vec3 shade = vCol * 255.0;
		fx_vertex(shade, light);
		vCol = clamp(shade, 0.0, 255.0) * (1.0 / 255.0);
	}
	vLight = light;
#endif
#endif
}
