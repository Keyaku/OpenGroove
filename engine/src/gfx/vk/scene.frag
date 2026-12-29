// The Vulkan back end's scene fragment shader (gfx_vk.c): gfx_gl.c's scene_fs, its variants as specialisation constants.
#version 450

layout(constant_id = 0) const bool DIRECT = false;   // a direct-colour texture, else a palette one
layout(constant_id = 1) const bool PS1 = false;      // the console's 15-bit colour and dither
layout(constant_id = 2) const bool SOLID = false;    // no transparency test: every texel the polygon spans is opaque
layout(constant_id = 4) const int FILTER = 0;        // TEXTURE UPSCALING's filter (upscale.h BUST_UPSCALE_FILTER_*): 1 SMOOTH, 2 CONTOUR, 3 ADAPTIVE

layout(constant_id = 5) const bool COVER = false;    // a layer's opaque draw of CONTOUR's planes alone: the lettering's share of each pixel goes out as the alpha
layout(constant_id = 6) const bool FLAT = false;     // untextured polygons alone: no texel is read (gfx_vk.c PIPE_FLAT)
layout(constant_id = 7) const bool WRAP = true;      // the texel is wrapped into its texture; false (gfx_vk.c PIPE_INSIDE): the polygons read none past the atlas's ring

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vCol;
layout(location = 2) flat in vec4 vTexF;    // the texture's place in its plane (x, y) and its size (w, h)
layout(location = 3) flat in vec4 vPalF;    // 1 / w, 1 / h, the palette row's line in the palette texture, 1 shaded + 2 x a filtered plane's scale + 16 CONTOUR's filter
layout(location = 4) flat in vec2 vKill;    // a texel is drawn with its alpha from the first to the second
layout(location = 5) flat in float vScene;  // the 3D scene's part (gfx.h bust_gfx_part), 0 off the scene: a shader effect's fx_part
layout(location = 6) in float vLight;       // the light alone (gfx.h bust_poly.light): a shader effect's fx_light
layout(location = 7) flat in float vMark;   // the frame's alpha under a shade stage (the vertex shaders')

// FX (vk_fx.c): the build with a shader effect's shade stage, its time and parameters after the scene's own
// constants and its code in place of the marker below. FX_VERTEX: the effect has a vertex stage, which hands the light on
// as a plain strength; FX_VARY: and four values of its own, fx_v.
#ifdef FX
#ifdef FX_VARY
layout(location = 8) in vec4 vFx;
#define fx_v vFx
#endif
layout(push_constant) uniform PC { vec2 size; int dither; int pass; float fx_time_; float fx_p[8]; } pc;
layout(set = 2, binding = 0) uniform FxGame { float state[10]; } fx_game_;   // the game's state (gfx_vk.c fx_game)
#define fx_time pc.fx_time_
#define fx_state_ fx_game_.state
#define fx_part vScene
#ifdef FX_VERTEX
#define fx_light vLight
#else
#define fx_light (vLight < 0.5 ? -1.0 : (vLight - 1.0) * (1.0 / 64.0))
#endif
#else
layout(push_constant) uniform PC { vec2 size; int dither; int pass; } pc;
#endif

layout(set = 0, binding = 0) uniform usampler2D uIndex;
layout(set = 0, binding = 1) uniform sampler2D uPal;
layout(set = 0, binding = 2) uniform sampler2D uDirect;

layout(location = 0) out vec4 outColor;

const float DITHER[16] = float[16](-4.0, 0.0, -3.0, 1.0, 2.0, -2.0, 3.0, -1.0, -3.0, 1.0, -4.0, 0.0, 3.0, -1.0, 2.0, -2.0);

//@FX@

//@FILTER
// TEXTURE UPSCALING's filters, on an indexed texture's plane held at s times its size (upscale.h): this text is the OpenGL
// back end's too (tools/vk_spirv.sh writes it to ../filter_glsl.h). Two texels of different kinds (transparent, opaque,
// STP) are never blended: a fragment is of one kind, and the passes and the transparency test hold as they are (but in
// up_letter, whose draw has no passes).

// the palette index of the plane's texel t, wrapped into the texture
uint up_index(vec2 t)
{
	vec2 size = vTexF.zw;
	t -= size * floor((t + 0.5) * vPalF.xy);   // main's wrap
	return texelFetch(uIndex, ivec2(t + vTexF.xy), 0).r;
}
vec4 up_entry(uint i) { return texelFetch(uPal, ivec2(int(i), int(vPalF.z)), 0); }

// 1 where two colours are one class, 0 where they are an edge (upscale.c CLASS_NEAR, CLASS_FAR and entry_dist)
float up_alike(vec4 a, vec4 b)
{
	if (abs(a.a - b.a) > 0.2) return 0.0;
	vec3 d = (a.rgb - b.rgb) * 255.0;
	float y = dot(d, vec3(0.2627, 0.6780, 0.0593));
	return 1.0 - smoothstep(14.0, 44.0, length(vec3(y, (d.b - y) * 0.5315, (d.r - y) * 0.6782)));
}

// SMOOTH: the four texels of the plane around the fragment, blended
vec4 up_smooth(vec2 uv)
{
	vec2 p = uv - 0.5, b = floor(p), f = p - b, n = floor(uv);
	vec4 own = up_entry(up_index(n)), sum = vec4(0.0);
	for (int k = 0; k < 4; k++) {
		vec2 o = vec2(float(k & 1), float(k >> 1));
		vec4 c = up_entry(up_index(b + o));
		vec2 w = mix(1.0 - f, f, o);
		if (abs(c.a - own.a) < 0.2) sum += vec4(c.rgb, 1.0) * (w.x * w.y);
	}
	return vec4(sum.rgb / max(sum.a, 1e-4), own.a);
}

// CONTOUR, a colour run into the original texels around the fragment that are alike (the plane read at their centres)
vec3 up_run(vec4 c, vec2 b, vec2 f, vec4 q[4])
{
	vec4 sum = vec4(c.rgb, 1.0) * 0.05;
	for (int k = 0; k < 4; k++) {
		vec2 w = mix(1.0 - f, f, vec2(float(k & 1), float(k >> 1)));
		sum += vec4(q[k].rgb, 1.0) * (w.x * w.y * up_alike(c, q[k]));
	}
	return sum.rgb / sum.a;
}

// CONTOUR: the outlines of the plane's texels as curves. Each index weighs by the texels of it around the fragment
// (a quadratic B-spline's weights, 3 x 3); the heaviest is the fragment's, and where the next one's weight comes within a
// pixel of it (by the weights' slopes on the screen, dx and dy the coordinates' steps a pixel) the two are blended.
vec4 up_contour(vec2 uv, vec2 dx, vec2 dy, float s)
{
	vec2 c = floor(uv), f = uv - c - 0.5;
	uint n[9];
	bool flat_ = true;
	for (int k = 0; k < 9; k++) {
		n[k] = up_index(c + vec2(float(k % 3) - 1.0, float(k / 3) - 1.0));
		flat_ = flat_ && n[k] == n[0];
	}
	uint first = n[4], second = n[4];
	float cover = 1.0;
	if (!flat_) {
		vec2 w[3], d[3];
		w[0] = 0.5 * (0.5 - f) * (0.5 - f); w[1] = 0.75 - f * f; w[2] = 0.5 * (0.5 + f) * (0.5 + f);
		d[0] = f - 0.5; d[1] = -2.0 * f; d[2] = f + 0.5;
		int sx = f.x < 0.0 ? -1 : 1, sy = f.y < 0.0 ? -3 : 3;
		vec3 top = vec3(-1.0, 0.0, 0.0), next = vec3(-1.0, 0.0, 0.0);
		for (int a = 0; a < 4; a++) {
			uint i = n[4 + (a & 1) * sx + (a >> 1) * sy];
			if (a > 0 && i == first) continue;
			vec3 g = vec3(0.0);   // the index's weight and its slopes
			for (int k = 0; k < 9; k++)
				if (n[k] == i) {
					int x = k % 3, y = k / 3;
					g += vec3(w[x].x * w[y].y, d[x].x * w[y].y, w[x].x * d[y].y);
				}
			if (g.x > top.x) {
				next = top; second = first; top = g; first = i;
			} else if (g.x > next.x) {
				next = g; second = i;
			}
		}
		if (next.x >= 0.0) {
			vec3 g = top - next;
			cover = clamp(0.5 + g.x / max(length(vec2(dot(g.yz, dx), dot(g.yz, dy))), 1e-5), 0.0, 1.0);
		}
	}
	vec4 a = up_entry(first);
	vec2 p = uv / s - 0.5, b = floor(p);
	vec4 q[4];
	for (int k = 0; k < 4; k++) q[k] = up_entry(up_index((b + vec2(float(k & 1), float(k >> 1))) * s + floor(s * 0.5)));
	vec3 rgb = up_run(a, b, p - b, q);
	if (cover < 1.0) {
		vec4 o = up_entry(second);
		if (abs(o.a - a.a) < 0.2) rgb = mix(up_run(o, b, p - b, q), rgb, cover);
	}
	return vec4(rgb, a.a);
}

// a letter sheet's index: up_index for a texel next to one inside the sheet, stopped at its sides (a sheet is never tiled)
uint up_sheet(vec2 t) { return texelFetch(uIndex, ivec2(clamp(t, vec2(0.0), vTexF.zw - 1.0) + vTexF.xy), 0).r; }

// The lettering of a layer drawn over the finished picture: up_contour's curves, and the share of the pixel inside the
// glyph as the alpha, which the draw blends by. The outline is where the opaque texels of the plane weigh as much as the
// transparent ones; the colour is the opaque index that weighs most, also in the half pixel outside the outline, and
// runs into the next one as up_contour's does, the next one as the palette has it. Written for a GPU that pays for both
// sides of a branch: the indices looked at are the four of the fragment's quarter, the others of the 3 x 3 count for
// theirs, and the original texels around are run into the heaviest colour alone.
vec4 up_letter(vec2 uv, vec2 dx, vec2 dy, float s)
{
	uv -= vTexF.zw * floor(uv * vPalF.xy);
	vec2 c = floor(uv), f = uv - c - 0.5;
	// the 3 x 3 mirrored so that the quarter is its second and third rows and columns: the weights, their slopes, the indices
	vec2 m = vec2(f.x < 0.0 ? -1.0 : 1.0, f.y < 0.0 ? -1.0 : 1.0), g = abs(f);
	vec3 wx = vec3(0.5 * (0.5 - g.x) * (0.5 - g.x), 0.75 - g.x * g.x, 0.5 * (0.5 + g.x) * (0.5 + g.x));
	vec3 wy = vec3(0.5 * (0.5 - g.y) * (0.5 - g.y), 0.75 - g.y * g.y, 0.5 * (0.5 + g.y) * (0.5 + g.y));
	vec3 ex = vec3(g.x - 0.5, -2.0 * g.x, g.x + 0.5) * m.x, ey = vec3(g.y - 0.5, -2.0 * g.y, g.y + 0.5) * m.y;
	uvec3 r0 = uvec3(up_sheet(c - m), up_sheet(c + vec2(0.0, -m.y)), up_sheet(c + vec2(m.x, -m.y)));
	uvec3 r1 = uvec3(up_sheet(c + vec2(-m.x, 0.0)), up_sheet(c), up_sheet(c + vec2(m.x, 0.0)));
	uvec3 r2 = uvec3(up_sheet(c + vec2(-m.x, m.y)), up_sheet(c + vec2(0.0, m.y)), up_sheet(c + m));
	uint n[4] = uint[4](r1.y, r1.z, r2.y, r2.z);
	vec3 top = vec3(-1.0, 0.0, 0.0), next = vec3(-1.0, 0.0, 0.0), clear = vec3(0.0);   // a weight and its slopes
	vec4 a = vec4(0.0), o = vec4(0.0);
	for (int k = 0; k < 4; k++) {
		if ((k > 0 && n[k] == n[0]) || (k > 1 && n[k] == n[1]) || (k > 2 && n[k] == n[2])) continue;
		vec3 m0 = vec3(equal(r0, uvec3(n[k]))), m1 = vec3(equal(r1, uvec3(n[k]))), m2 = vec3(equal(r2, uvec3(n[k])));
		vec3 sx = vec3(dot(m0, wx), dot(m1, wx), dot(m2, wx)), tx = vec3(dot(m0, ex), dot(m1, ex), dot(m2, ex));
		vec3 h = vec3(dot(sx, wy), dot(tx, wy), dot(sx, ey));
		vec4 e = up_entry(n[k]);
		if (e.a < 0.25) {
			clear += h;
		} else if (h.x > top.x) {
			next = top; o = a; top = h; a = e;
		} else if (h.x > next.x) {
			next = h; o = e;
		}
	}
	if (top.x < 0.0) return vec4(0.0);
	// the opaque texels' weight less the transparent ones' is 1 - 2 x clear: 0 on the outline
	float ink = clamp(0.5 + (0.5 - clear.x) / max(length(vec2(dot(clear.yz, dx), dot(clear.yz, dy))), 1e-5), 0.0, 1.0);
	vec2 p = uv / s - 0.5, b = floor(p);
	vec4 q[4];
	for (int k = 0; k < 4; k++) q[k] = up_entry(up_sheet((b + vec2(float(k & 1), float(k >> 1))) * s + floor(s * 0.5)));
	vec3 rgb = up_run(a, b, p - b, q);
	if (next.x >= 0.0) {
		vec3 d = top - next;
		rgb = mix(o.rgb, rgb, clamp(0.5 + d.x / max(length(vec2(dot(d.yz, dx), dot(d.yz, dy))), 1e-5), 0.0, 1.0));
	}
	return vec4(rgb, ink);
}

// ADAPTIVE's likeness of two colours: 1 up to the distance under which the scaler cuts no edge between them (upscale.c
// ALIKE), so every step it left is blended away, falling to 0 at twice that
float up_like(vec4 a, vec4 b)
{
	if (abs(a.a - b.a) > 0.2) return 0.0;
	vec3 d = (a.rgb - b.rgb) * 255.0;
	float y = dot(d, vec3(0.2627, 0.6780, 0.0593));
	return 1.0 - smoothstep(30.0, 60.0, length(vec3(y, (d.b - y) * 0.5315, (d.r - y) * 0.6782)));
}

// ADAPTIVE: the plane's texel holds its index in four bits and, above them, its blend (upscale.h BUST_UPSCALE_BLEND_*). The
// fragment's colour is its new texel's, run into the three other original texels around the fragment (the plane read at
// their centres) by a bilinear's weights: as far as each is alike it (blend 0: shading runs smooth, an edge stays one),
// each of its kind in full (2), or none (1).
vec4 up_adaptive(vec2 uv, float s)
{
	uint own = up_index(floor(uv));
	vec4 a = up_entry(own & 15u);
	uint blend = own >> 4;
	if (blend == 1u) return a;
	vec2 p = uv / s - 0.5, b = floor(p), f = p - b, near = step(0.5, f);
	vec3 sum = vec3(0.0);
	for (int k = 0; k < 4; k++) {
		vec2 o = vec2(float(k & 1), float(k >> 1));
		if (o == near) continue;   // the fragment's own texel: its weight stays the new texel's colour
		uint t = up_index((b + o) * s + floor(s * 0.5)), i = t & 15u;
		if (i == (own & 15u)) continue;
		vec4 c = up_entry(i);
		vec2 w = mix(1.0 - f, f, o);
		sum += (c.rgb - a.rgb) * (w.x * w.y * (blend == 2u || (t >> 4) == 2u ? step(abs(c.a - a.a), 0.2) : up_like(a, c)));
	}
	return vec4(a.rgb + sum, a.a);
}
//@END

void main() {
	// the Gouraud colour, rounded to 8 bits as the GPU does
	vec3 sh = floor(vCol * 255.0 + 0.5);
	// the texel, wrapped into the texture (gfx_gl.c's scene_fs: in floats, the size's reciprocal the vertex shader's),
	// then its place in the plane. The quotient is taken half a texel in: a whole texel over a whole size is then at
	// least half a size's reciprocal from a whole number, far more than the reciprocal's rounding moves it, so its
	// floor is the exact one and nothing is left to set right (two selects a pixel did that before: a fifth of this
	// shader's time on a tile-based phone GPU)
	vec2 size = vTexF.zw;
	vec2 tf = floor(vUV);
	// a polygon that stays in its texture reads at most the ring around its plane (gpu_draw.h BUST_GPU_RING), where the
	// wrap's own texel is: the same pixels without it, a seventh less of this shader on such a GPU
	if (WRAP) tf -= size * floor((tf + 0.5) * vPalF.xy);
	ivec2 t = ivec2(tf + vTexF.xy);
	vec4 tx;
	float ink = 1.0;
	bool letter = false;
	if (FLAT) {
		// an untextured polygon's texel is the atlas's neutral one, 128 in every channel (gpu_draw.c
		// bust_gpu_frame_flat_place): its value here, and neither read of it (two a pixel, each a pass of the texture unit
		// over the polygon on a tile-based GPU). It is opaque to every pass such a polygon is drawn in.
		tx = vec4(128.0 / 255.0);
	} else if (DIRECT) {
		tx = texelFetch(uDirect, t, 0);
	} else if (FILTER != 0 && vPalF.w > 1.5) {
		vec2 dx = dFdx(vUV), dy = dFdy(vUV);
		float fs = floor(vPalF.w * 0.5);   // the plane's scale, + 8 under CONTOUR's filter (the dancers' sheets under ADAPTIVE)
		letter = COVER;
		if (letter) {
			tx = up_letter(vUV, dx, dy, mod(fs, 8.0));
			ink = tx.a;
		} else tx = FILTER == 1 ? up_smooth(vUV) : FILTER == 2 || fs >= 8.0 ? up_contour(vUV, dx, dy, mod(fs, 8.0)) : up_adaptive(vUV, fs);
	} else {
		uint idx = texelFetch(uIndex, t, 0).r;
		tx = texelFetch(uPal, ivec2(int(idx), int(vPalF.z)), 0);
	}
	// the alpha carries the STP bit (0 transparent, 0.5 STP clear, 1 STP set); the pass's range is the vertex shader's
	// (a shader that can discard is shaded for every layer of a pixel on a tile-based GPU; one that cannot, for the visible
	// layer alone and nothing behind it)
	if (!SOLID && !FLAT) { if (letter ? ink <= 0.0 : tx.a < vKill.x || tx.a > vKill.y) discard; }
	// Gouraud modulation: texel * vertex_colour / 128, truncated; over 255 the target's 8 bits (or the console's
	// colour below) stop it. The neutral texel leaves the colour as it is: 128 x a whole number / 128
#ifdef FX
	vec3 texel = FLAT ? vec3(128.0) : floor(tx.rgb * 255.0 + 0.5);
	vec3 c = FLAT ? sh : floor(texel * sh * (1.0 / 128.0));
	// the shade stage, on the 3D scene's polygons: the modulated colour, the Gouraud colour and the texel, 0..255 (the
	// colour past 255 where a bright shade lights a bright texel). What it returns is rounded and stopped at 0 and 255 by
	// the target's 8 bits, or by the console's colour below: nothing here, once a layer of a pixel
	if (vScene != 0.0) c = fx_shade(c, sh, texel);
#else
	// A texel as it is read is n / 255, and n x the colour / 128 is a whole number of 128ths: the product of the read value
	// and the colour x 255 / 128, a 500th added (far more than the floats' rounding moves it, far less than a 128th), has
	// that quotient's floor, for all 256 x 256 pairs, without the texel's own rounding to n (a product, a sum and a floor
	// less a pixel: such a GPU pays for each as for a part of a texel read). A filter's blend of colours is no n / 255:
	// rounded to 8 bits first, as before
	vec3 c = FLAT ? sh : FILTER != 0 ? floor(floor(tx.rgb * 255.0 + 0.5) * sh * (1.0 / 128.0)) : floor(tx.rgb * (sh * (255.0 / 128.0)) + 0.002);
#endif
	if (PS1) {   // the dither by the pixel's place (row 0 on top), then 5 bits a channel expanded by bit replication
#ifdef FX
		c = floor(c + 0.5);
#endif
		int px = int(gl_FragCoord.x), py = int(gl_FragCoord.y);
		float d = (mod(vPalF.w, 2.0) > 0.5 && pc.dither != 0) ? DITHER[(py & 3) * 4 + (px & 3)] : 0.0;
		vec3 c5 = floor(clamp(c + d, 0.0, 255.0) * 0.125);
		c = c5 * 8.0 + floor(c5 * 0.25);
	}
#ifdef FX
	// the alpha marks the scene's pixels and their part for the post stage's fx_scene and fx_part (the vertex shaders' vMark)
	outColor = vec4(c * (1.0 / 255.0), vMark);
#else
	outColor = vec4(c * (1.0 / 255.0), ink);
#endif
}
