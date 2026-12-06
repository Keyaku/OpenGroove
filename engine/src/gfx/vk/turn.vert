// The Vulkan back end's turned whole-image vertex shader (gfx_vk.c): the upright picture drawn into a swapchain whose images
// lie on their side (a panel mounted sideways: the surface's current transform). pc.pass is the quarter turns.
#version 450

layout(push_constant) uniform PC { vec2 size; int dither; int pass; } pc;

layout(location = 0) out vec2 vUV;

void main() {
	vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
	vUV = p;
	vec2 q = p * 2.0 - 1.0;
	if (pc.pass == 1) q = vec2(-q.y, q.x);
	else if (pc.pass == 2) q = -q;
	else if (pc.pass == 3) q = vec2(q.y, -q.x);
	gl_Position = vec4(q, 0.0, 1.0);
}
