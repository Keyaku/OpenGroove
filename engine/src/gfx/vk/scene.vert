// The Vulkan back end's scene vertex shader (gfx_vk.c): gfx_gl.c's scene_vs for Vulkan's window space (y down, depth 0..1).
#version 450

layout(location = 0) in vec3 aPos;    // x, y in framebuffer pixels; z = depth 0..1
layout(location = 1) in vec2 aUV;
layout(location = 2) in float aRow;
layout(location = 3) in vec4 aCol;    // a = 1 for a shaded primitive, 0 for a flat one
layout(location = 4) in float aW;     // the view distance for a perspective-correct polygon, else 0
layout(location = 5) in uvec4 aTex;   // the texture's place: x, y in its texture (the atlas, or 0, 0), w, h
layout(location = 6) in uvec4 aPal;   // the palette's first row, its rows, the mode (0 flat, 1 indexed, 2 direct), the scene's part | the light << 8

// turns: a present's layer drawn straight into a swapchain image that lies on its side, turned as turn.vert turns the
// picture (gfx_vk.c layer_draw), and moved by nudge (in clip space: one sub-pixel step, so that no pixel's centre lies on
// an edge and a turned polygon covers the pixels the upright one does); 0 everywhere else. Their place is the push
// constants' after a shader effect's.
// FX_VERTEX (vk_fx.c): the build with a shader effect's vertex stage, its time and parameters between the
// scene's own constants and the turn, its code in place of the marker below.
#ifdef FX_VERTEX
layout(push_constant) uniform PC { vec2 size; int dither; int pass; float fx_time_; float fx_p[8]; int turns; vec2 nudge; } pc;
layout(set = 2, binding = 0) uniform FxGame { float state[10]; } fx_game_;   // the game's state (gfx_vk.c fx_game)
#define fx_time pc.fx_time_
#define fx_state_ fx_game_.state
float fx_part;   // the corner's part, as the shade stage's
#else
layout(push_constant) uniform PC { vec2 size; int dither; int pass; layout(offset = 52) int turns; vec2 nudge; } pc;
#endif

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec3 vCol;
layout(location = 2) flat out vec4 vTexF;   // the texture's place in its plane (x, y) and its size (w, h)
layout(location = 3) flat out vec4 vPalF;   // 1 / w, 1 / h, the palette row's line in the palette texture, 1 shaded + 2 x a filtered plane's scale + 16 CONTOUR's filter
layout(location = 4) flat out vec2 vKill;   // a texel is drawn with its alpha from the first to the second
layout(location = 5) flat out float vScene; // the 3D scene's part (gfx.h bust_gfx_part), 0 off it: a shader effect's fx_part
layout(location = 6) out float vLight;      // the corner's light alone (gfx.h bust_poly.light: 0 none, 1 + strength x 64)
layout(location = 7) flat out float vMark;  // the frame's alpha under a shade stage: the part's mark, 0.5 off the scene
#ifdef FX_VERTEX
#ifdef FX_VARY
layout(location = 8) out vec4 vFx;          // the vertex stage's own values: the shade stage's fx_v
#define fx_v vFx
#endif

//@FX@
#endif

void main() {
	// pixel y runs down as Vulkan's does; vertices on integer pixel corners, w 1 (affine) unless a distance is given
	vec3 ndc = vec3(aPos.x / pc.size.x * 2.0 - 1.0, aPos.y / pc.size.y * 2.0 - 1.0, aPos.z);
	float w = aW > 0.0 ? aW : 1.0;
	// a palette row its texture does not have draws nothing: every corner at one point outside the picture
	int row = int(aRow + 0.5);
	gl_Position = aPal.z != 2u && row >= int(aPal.y) ? vec4(2.0, 2.0, 2.0, 1.0) : vec4(ndc * w, w);
	if (pc.turns == 1) gl_Position.xy = vec2(-gl_Position.y, gl_Position.x);
	else if (pc.turns == 2) gl_Position.xy = -gl_Position.xy;
	else if (pc.turns == 3) gl_Position.xy = vec2(gl_Position.y, -gl_Position.x);
	gl_Position.xy += pc.nudge * gl_Position.w;
	vCol = aCol.rgb;
	// what a polygon's fragments share is worked out here, once a corner, not once a pixel
	// TEXTURE UPSCALING: an indexed texture held at s times its size has s - 1 in its width's bits 13 and 14
	// (gpu_draw.h BUST_GPU_SCALE_SHIFT), and bit 15 where its method has a filter (its height's bit 15: CONTOUR's); its
	// texels are then the scaled plane's
	// mode 3: such a texture's texels read from the store (gpu_draw.h bust_gpu_store), by the direct pipelines: the place is
	// its view's origin with BUST_GPU_STORE_BIAS added, the size and the scale as they are
	bool held = aPal.z == 1u || aPal.z == 3u;
	uint scale = held ? ((aTex.z >> 13u) & 3u) + 1u : 1u;
	// its plane has a filter (scene.frag FILTER): twice its scale, and 16 more where the filter is CONTOUR's (the height's top bit)
	float filtered = aPal.z == 1u && aTex.z >= 0x8000u ? 2.0 * float(scale) + (aTex.w >= 0x8000u ? 16.0 : 0.0) : 0.0;
	uvec2 size = (held ? aTex.zw & uvec2(0x1fffu, 0x7fffu) : aTex.zw) * scale;
	vUV = aUV * float(scale);
	vTexF = vec4(vec2(aTex.xy) - (aPal.z == 3u ? 4096.0 : 0.0), vec2(size));
	vPalF = vec4(1.0 / vec2(max(size, uvec2(1u))), float(int(aPal.x) + row), floor(aCol.a + 0.5) + filtered);
	// the alpha carries the STP bit (0 transparent, 0.5 STP clear, 1 STP set): every texel but the transparent, the
	// STP-clear ones alone, or the STP-set ones alone (an 8-bit alpha over 0.75 is over 191.5 / 255)
	vKill = pc.pass == 2 ? vec2(191.5 / 255.0, 2.0) : vec2(0.25, pc.pass == 1 ? 0.75 : 2.0);
	vScene = float(aPal.w & 255u);
	vLight = float(aPal.w >> 8u);
	// the alpha marks the scene's pixels and their part for a post stage's fx_scene and fx_part: (192 + 4 x part) / 255
	// on the scene's (over 0.75, as an STP-set texel's), 0.5 on the others'
	vMark = vScene != 0.0 ? (192.0 + 4.0 * vScene) * (1.0 / 255.0) : 0.5;
#ifdef FX_VERTEX
	// the vertex stage, on the 3D scene's corners: the Gouraud colour 0..255 and the light alone (-1 none), both of which it
	// may change; the light then goes on as it is, the shade stage's fx_light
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
}
