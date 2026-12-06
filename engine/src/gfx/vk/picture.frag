// The Vulkan back end's picture in a present's one rendering (gfx_vk.c picture_draw, over blit.vert): the frame scaled into
// the picture's rectangle as vkCmdBlitImage scales it, into an image that may lie on its side. The texel comes from the
// pixel's own place, so it is the same whatever the turn: fx_p holds the map from the pixel's centre in the image to the
// frame's texels (x' = p0 x + p1 y + p2, y' = p3 x + p4 y + p5: the turn, the rectangle and the scale, worked out once a
// present) and 1 / the frame's size (p6, p7). dither 0: nearest, the texel's centre sampled; else linear, the place itself.
// No whole-number division: a tile-based phone GPU has none, and this runs once a pixel of the window.
#version 450

layout(push_constant) uniform PC { vec2 size; int dither; int pass; float fx_time; float fx_p[8]; } pc;

layout(set = 0, binding = 2) uniform sampler2D uTex;

layout(location = 0) out vec4 outColor;

void main() {
	vec2 f = gl_FragCoord.xy;
	vec2 t = vec2(pc.fx_p[0] * f.x + pc.fx_p[1] * f.y + pc.fx_p[2], pc.fx_p[3] * f.x + pc.fx_p[4] * f.y + pc.fx_p[5]);
	if (pc.dither == 0) t = floor(t) + 0.5;
	outColor = vec4(texture(uTex, t * vec2(pc.fx_p[6], pc.fx_p[7])).rgb, 1.0);
}
