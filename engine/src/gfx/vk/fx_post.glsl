// A scene shader's post stage under Vulkan (vk_fx.c puts the effect's parameters and code at the marker):
// gfx_gl.c's fx_post_head and fx_post_main. vUV runs from the picture's top left, as the frame's rows do.
#version 450

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(push_constant) uniform PC { vec4 fx_view; float fx_time_; float fx_p[8]; vec2 fx_src_size_; vec2 fx_out_size_; int fx_depth_on; } pc;
layout(set = 2, binding = 0) uniform FxGame { float state[10]; } fx_game_;   // the game's state (gfx_vk.c fx_game)
#define fx_time pc.fx_time_
#define fx_state_ fx_game_.state
#define fx_view_ pc.fx_view   // the frame's projection: focal x, y, centre x, y in the frame's pixels (gfx_vk.c push_consts.view)
#define fx_src_size pc.fx_src_size_
#define fx_out_size pc.fx_out_size_

layout(set = 0, binding = 2) uniform sampler2D uTex;

vec3 fx_src(vec2 uv) { return texture(uTex, uv).rgb; }
float fx_scene(vec2 uv) { return step(0.75, texture(uTex, uv).a); }
// the scene's part at uv (gfx.h bust_gfx_part), from the frame's pixel there unfiltered: 0 off the scene
float fx_part(vec2 uv) {
	float a = texelFetch(uTex, ivec2(clamp(uv * fx_src_size, vec2(0.0), fx_src_size - 1.0)), 0).a;
	return max(floor(a * 63.75 - 47.5), 0.0);   // (192 + 4 part) / 255; 0 under 192, in floats (a phone's GPU is slow at integer operations)
}
// the distance from the eye at uv (world units), from the frame's depth there unfiltered: half of 1 - 192 / distance on the
// scene's faces under the scene's depth (gfx.h BUST_DEPTH_SCENE); 0 where none was written and under any other depth
layout(set = 0, binding = 0) uniform sampler2D uDepth;
float fx_depth(vec2 uv) {
	if (pc.fx_depth_on == 0) return 0.0;
	float z = texelFetch(uDepth, ivec2(clamp(uv * fx_src_size, vec2(0.0), fx_src_size - 1.0)), 0).r;
	return z < 0.4999 ? 192.0 / (1.0 - 2.0 * z) : 0.0;
}

//@FX@

#ifdef FX_BUFFER
void main() { outColor = vec4(clamp(fx_buffer(vUV), 0.0, 1.0), 1.0); }   // a buffer's pass (gfx_gl.h bust_gl_effect.buffers)
#else
void main() { outColor = vec4(clamp(fx_post(vUV), 0.0, 1.0), 1.0); }
#endif
