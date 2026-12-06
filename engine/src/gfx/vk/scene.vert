// The Vulkan back end's scene vertex shader (gfx_vk.c): gfx_gl.c's scene_vs for Vulkan's window space (y down, depth 0..1).
#version 450

layout(location = 0) in vec3 aPos;    // x, y in framebuffer pixels; z = depth 0..1
layout(location = 1) in vec2 aUV;
layout(location = 2) in float aRow;
layout(location = 3) in vec4 aCol;    // a = 1 for a shaded primitive, 0 for a flat one
layout(location = 4) in float aW;     // the view distance for a perspective-correct polygon, else 0
layout(location = 5) in uvec4 aTex;   // the texture's place: x, y in its texture (the atlas, or 0, 0), w, h
layout(location = 6) in uvec4 aPal;   // the palette's first row, its rows, the mode (0 flat, 1 indexed, 2 direct)

// turns: a present's layer drawn straight into a swapchain image that lies on its side, turned as turn.vert turns the
// picture (gfx_vk.c layer_draw), and moved by nudge (in clip space: one sub-pixel step, so that no pixel's centre lies on
// an edge and a turned polygon covers the pixels the upright one does); 0 everywhere else. Their place is the push
// constants' after a shader effect's.
layout(push_constant) uniform PC { vec2 size; int dither; int pass; layout(offset = 52) int turns; vec2 nudge; } pc;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec3 vCol;
layout(location = 2) flat out vec4 vTexF;   // the texture's place in its plane (x, y) and its size (w, h)
layout(location = 3) flat out vec4 vPalF;   // 1 / w, 1 / h, the palette row's line in the palette texture, 1 shaded
layout(location = 4) flat out vec2 vKill;   // a texel is drawn with its alpha from the first to the second
layout(location = 5) flat out float vScene; // 1 on the 3D scene's polygons (a shader effect's shade stage)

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
	vUV = aUV;
	vCol = aCol.rgb;
	// what a polygon's fragments share is worked out here, once a corner, not once a pixel
	vTexF = vec4(aTex);
	vPalF = vec4(1.0 / vec2(max(aTex.zw, uvec2(1u))), float(int(aPal.x) + row), aCol.a);
	// the alpha carries the STP bit (0 transparent, 0.5 STP clear, 1 STP set): every texel but the transparent, the
	// STP-clear ones alone, or the STP-set ones alone (an 8-bit alpha over 0.75 is over 191.5 / 255)
	vKill = pc.pass == 2 ? vec2(191.5 / 255.0, 2.0) : vec2(0.25, pc.pass == 1 ? 0.75 : 2.0);
	vScene = float(aPal.w);
}
