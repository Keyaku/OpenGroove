-- test_gfx_vk.c's scene shader: the shade stage gives the scene's polygons a fixed colour (its red the parameter), the
-- post stage inverts the frame. Built for Vulkan by tools/vk_effect.py (vkfx_scene.spv).
return {
	name = "TEST SCENE",
	params = { { id = "red", values = { 200, 90 }, default = 200 } },
	shade = [[
vec3 fx_shade(vec3 c, vec3 sh, vec3 tx) { return vec3(fx_red, c.g * 0.0 + 7.0, 0.0); }
]],
	post = [[
vec3 fx_post(vec2 uv) { return fx_src(uv) * vec3(1.0, 0.0, 0.0); }
]],
}
