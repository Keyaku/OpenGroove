// An outline's hull under Vulkan (gfx_vk.c; gfx.h bust_gfx_set_outline): the line's colour, and in the alpha its part's
// mark as the scene's fragment shader writes it under a shade stage. No texel and no test: a tile-based GPU shades it
// where it shows and nowhere else.
#version 450

layout(location = 1) in vec3 vCol;
layout(location = 7) flat in float vMark;

layout(location = 0) out vec4 outColor;

void main() { outColor = vec4(vCol, vMark); }
