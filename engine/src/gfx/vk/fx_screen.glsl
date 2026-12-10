// A screen shader's stage under Vulkan (vk_fx.c puts the effect's parameters and code at the marker):
// gfx_gl.c's fx_screen_head and fx_screen_main; uTex is the picture as composed at the window's resolution.
#version 450

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(push_constant) uniform PC { vec2 size; int dither; int pass; float fx_time_; float fx_p[8]; vec2 fx_src_size_; vec2 fx_out_size_; } pc;
layout(set = 2, binding = 0) uniform FxGame { float state[10]; } fx_game_;   // the game's state (gfx_vk.c fx_game)
#define fx_time pc.fx_time_
#define fx_state_ fx_game_.state
#define fx_src_size pc.fx_src_size_
#define fx_out_size pc.fx_out_size_

layout(set = 0, binding = 2) uniform sampler2D uTex;

vec3 fx_src(vec2 uv) { return texture(uTex, uv).rgb; }
float fx_scene(vec2 uv) { return 1.0; }

//@FX@

#ifdef FX_BUFFER
void main() { outColor = vec4(clamp(fx_buffer(vUV), 0.0, 1.0), 1.0); }   // a buffer's pass (gfx_gl.h bust_gl_effect.buffers)
#else
void main() { outColor = vec4(clamp(fx_screen(vUV), 0.0, 1.0), 1.0); }
#endif
