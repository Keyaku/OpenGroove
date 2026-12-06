// A scene shader's post stage under Vulkan (tools/vk_effect.py puts the effect's parameters and code at the marker):
// gfx_gl.c's fx_post_head and fx_post_main. vUV runs from the picture's top left, as the frame's rows do.
#version 450

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(push_constant) uniform PC { vec2 size; int dither; int pass; float fx_time_; float fx_p[8]; vec2 fx_src_size_; vec2 fx_out_size_; } pc;
#define fx_time pc.fx_time_
#define fx_src_size pc.fx_src_size_
#define fx_out_size pc.fx_out_size_

layout(set = 0, binding = 2) uniform sampler2D uTex;

vec3 fx_src(vec2 uv) { return texture(uTex, uv).rgb; }
float fx_scene(vec2 uv) { return step(0.75, texture(uTex, uv).a); }

//@FX@

void main() { outColor = vec4(clamp(fx_post(vUV), 0.0, 1.0), 1.0); }
