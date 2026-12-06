-- test_gfx_vk.c's screen shader: red and blue swapped, times its parameter. Built for Vulkan by tools/vk_effect.py
-- (vkfx_screen.spv).
return {
	name = "TEST SCREEN",
	params = { { id = "k", values = { 1.0, 0.5 }, default = 1.0 } },
	screen = [[
vec3 fx_screen(vec2 uv) { return fx_src(uv).bgr * fx_k; }
]],
}
