// The turned picture's fragment shader (turn.vert): the upright picture's texel.
#version 450

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 2) uniform sampler2D uTex;

void main() { outColor = vec4(texture(uTex, vUV).rgb, 1.0); }
