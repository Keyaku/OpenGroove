// The Vulkan back end's store shader (gfx_vk.c store_record): a rectangle of the store resolved from a palette texture's
// plane in the atlas and one palette row, each texel the entry the scene's shader reads for it in two reads (scene.frag).
#version 450

// at: the plane's texel under the rectangle's first one, less the rectangle's place (x, y), and the plane's place in the
// atlas (z, w); line: the palette row's line in the palette texture
layout(push_constant) uniform PC { ivec4 at; int line; } pc;

layout(set = 0, binding = 0) uniform usampler2D uIndex;
layout(set = 0, binding = 1) uniform sampler2D uPal;

layout(location = 0) out vec4 outColor;

void main() {
	// a texel one past the plane's edge is the atlas's ring (gpu_draw.h BUST_GPU_RING): the texel a wrap gives there
	uint idx = texelFetch(uIndex, ivec2(gl_FragCoord.xy) + pc.at.xy + pc.at.zw, 0).r;
	outColor = texelFetch(uPal, ivec2(int(idx), pc.line), 0);
}
