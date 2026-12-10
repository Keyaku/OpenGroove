// The Vulkan back end's scene fragment shader (gfx_vk.c): gfx_gl.c's scene_fs, its variants as specialisation constants.
#version 450

layout(constant_id = 0) const bool DIRECT = false;   // a direct-colour texture, else a palette one
layout(constant_id = 1) const bool PS1 = false;      // the console's 15-bit colour and dither
layout(constant_id = 2) const bool SOLID = false;    // no transparency test: every texel the polygon spans is opaque

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vCol;
layout(location = 2) flat in vec4 vTexF;    // the texture's place in its plane (x, y) and its size (w, h)
layout(location = 3) flat in vec4 vPalF;    // 1 / w, 1 / h, the palette row's line in the palette texture, 1 shaded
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

void main() {
	// the Gouraud colour, rounded to 8 bits as the GPU does
	vec3 sh = floor(vCol * 255.0 + 0.5);
	// the texel, wrapped into the texture (gfx_gl.c's scene_fs: in floats, the size's reciprocal the vertex shader's),
	// then its place in the plane
	vec2 size = vTexF.zw;
	vec2 tf = floor(vUV);
	tf -= size * floor(tf * vPalF.xy);
	tf -= size * step(size, tf);
	tf += size * (1.0 - step(0.0, tf));
	ivec2 t = ivec2(tf + vTexF.xy);
	vec4 tx;
	if (DIRECT) {
		tx = texelFetch(uDirect, t, 0);
	} else {
		uint idx = texelFetch(uIndex, t, 0).r;
		tx = texelFetch(uPal, ivec2(int(idx), int(vPalF.z)), 0);
	}
	// the alpha carries the STP bit (0 transparent, 0.5 STP clear, 1 STP set); the pass's range is the vertex shader's
	// (a shader that can discard is shaded for every layer of a pixel on a tile-based GPU; one that cannot, for the visible
	// layer alone and nothing behind it)
	if (!SOLID) { if (tx.a < vKill.x || tx.a > vKill.y) discard; }
	// Gouraud modulation: texel * vertex_colour / 128, truncated; over 255 the target's 8 bits (or the console's
	// colour below) stop it
	vec3 texel = floor(tx.rgb * 255.0 + 0.5);
	vec3 c = floor(texel * sh * (1.0 / 128.0));
#ifdef FX
	// the shade stage, on the 3D scene's polygons: the modulated colour, the Gouraud colour and the texel, 0..255 (the
	// colour past 255 where a bright shade lights a bright texel). What it returns is rounded and stopped at 0 and 255 by
	// the target's 8 bits, or by the console's colour below: nothing here, once a layer of a pixel
	if (vScene != 0.0) c = fx_shade(c, sh, texel);
#endif
	if (PS1) {   // the dither by the pixel's place (row 0 on top), then 5 bits a channel expanded by bit replication
#ifdef FX
		c = floor(c + 0.5);
#endif
		int px = int(gl_FragCoord.x), py = int(gl_FragCoord.y);
		float d = (vPalF.w > 0.5 && pc.dither != 0) ? DITHER[(py & 3) * 4 + (px & 3)] : 0.0;
		vec3 c5 = floor(clamp(c + d, 0.0, 255.0) * 0.125);
		c = c5 * 8.0 + floor(c5 * 0.25);
	}
#ifdef FX
	// the alpha marks the scene's pixels and their part for the post stage's fx_scene and fx_part (the vertex shaders' vMark)
	outColor = vec4(c * (1.0 / 255.0), vMark);
#else
	outColor = vec4(c * (1.0 / 255.0), 1.0);
#endif
}
