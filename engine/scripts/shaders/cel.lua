-- Cel shading: a template to copy (.claude/docs/engine/SHADERS.md). The 3D scene's light falls in flat bands instead of the
-- console's smooth Gouraud ramps, and the scene's shapes get dark ink edges. The HUD and the menus are left as they are.
--
-- A shader effect is a Lua file returning a table: its name and description for EXTRA > SHADERS, its parameters (each a
-- GLSL uniform `float fx_<id>` with the values the page steps through), and GLSL for its stages. This one is a scene
-- shader: it works on the 3D picture, with one or both of
--   shade: vec3 fx_shade(vec3 c, vec3 shade, vec3 texel)  per pixel of the scene's polygons, 0..255 in and out
--   post:  vec3 fx_post(vec2 uv)                            per pixel of the 3D frame, 0..1 out; fx_src(uv), fx_scene(uv),
--                                                           fx_src_size, fx_out_size, fx_time are there to use
-- A screen shader (crt.lua) works on the whole screen, the HUD and the menus too, with the one stage
--   screen: vec3 fx_screen(vec2 uv)                         per pixel of the screen, the same helpers
-- One of each kind can be on at once.
-- The code can sit in a file beside this one instead (shade_file = "cel_shade.glsl").
return {
	name = "CEL SHADING",
	description = "Flat bands of light and ink edges on the stage and the dancers.",
	params = {
		{ id = "bands", label = "LIGHT BANDS", values = { 2, 3, 4, 5, 6 }, default = 3 },
		{ id = "ink", label = "INK EDGES", values = { 0, 1, 2 }, labels = { "OFF", "THIN", "BOLD" }, default = 1 },
		{ id = "colour", label = "COLOUR", values = { 1.0, 1.15, 1.3 }, labels = { "AS IS", "BRIGHT", "VIVID" }, default = 1.15 },
	},
	shade = [[
vec3 fx_shade(vec3 c, vec3 shade, vec3 texel) {
	/* the shade's brightness (128 the texel as it is, 255 twice as bright) put in bands, its hue kept */
	float l = max(max(shade.r, shade.g), shade.b);
	vec3 hue = l > 0.0 ? shade / l : vec3(1.0);
	float top = 255.0, n = fx_bands;
	float band = clamp(floor(l / top * n + 0.5), 1.0, n) / n * top;
	vec3 lit = min(floor(texel * hue * band / 128.0), vec3(255.0));
	/* more colour: away from the pixel's grey by fx_colour */
	float grey = dot(lit, vec3(0.299, 0.587, 0.114));
	return grey + (lit - grey) * fx_colour;
}
]],
	post = [[
float cel_luma(vec2 uv) { return dot(fx_src(uv), vec3(0.299, 0.587, 0.114)); }

vec3 fx_post(vec2 uv) {
	vec3 c = fx_src(uv);
	if (fx_ink < 0.5 || fx_scene(uv) < 0.5) return c;
	/* a Sobel edge on the frame's brightness, a source pixel apart (BOLD: two) */
	vec2 d = fx_ink / fx_src_size;
	float tl = cel_luma(uv + vec2(-d.x, -d.y)), t = cel_luma(uv + vec2(0.0, -d.y)), tr = cel_luma(uv + vec2(d.x, -d.y));
	float l = cel_luma(uv + vec2(-d.x, 0.0)), r = cel_luma(uv + vec2(d.x, 0.0));
	float bl = cel_luma(uv + vec2(-d.x, d.y)), b = cel_luma(uv + vec2(0.0, d.y)), br = cel_luma(uv + vec2(d.x, d.y));
	float gx = (tr + 2.0 * r + br) - (tl + 2.0 * l + bl);
	float gy = (bl + 2.0 * b + br) - (tl + 2.0 * t + tr);
	float e = smoothstep(0.25, 0.6, sqrt(gx * gx + gy * gy));
	return mix(c, c * 0.15, e);
}
]],
}
