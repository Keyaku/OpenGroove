// The Vulkan back end's turned whole-rectangle vertex shader for a scene shader's post stage (gfx_vk.c `post_turn_pipe`):
// blit.vert's triangle over the viewport, turned for a swapchain whose images lie on their side (a panel mounted
// sideways: the surface's current transform), vUV still 0..1 from the upright picture's top left. The quarter turns are
// the push constants' `turns` (offset 52), which the post stage's own push constants leave free (fx_post.glsl).
#version 450

layout(push_constant) uniform PC { layout(offset = 52) int turns; } pc;

layout(location = 0) out vec2 vUV;

void main() {
	vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
	vUV = p;
	vec2 q = p * 2.0 - 1.0;
	if (pc.turns == 1) q = vec2(-q.y, q.x);
	else if (pc.turns == 2) q = -q;
	else if (pc.turns == 3) q = vec2(q.y, -q.x);
	gl_Position = vec4(q, 0.0, 1.0);
}
