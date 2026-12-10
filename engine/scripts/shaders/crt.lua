-- A CRT television: the screen shader to copy (the format: docs/manual/shaders.md; cel.lua is the scene shader's). Its one
-- stage works on the whole screen, the HUD and the menus too: curved like a tube's glass, with the console's lines, a
-- shadow mask and darker corners, and a halo of light around the bright parts (a buffer: a pass of its own at a quarter of
-- the picture, read back as fx_bright, run only while HALO is on). The engine gives it the effects' library and each
-- parameter below as `float fx_<id>`.
return {
	name = "CRT TELEVISION",
	description = "The picture as a curved tube shows it: scanlines, a shadow mask, soft corners.",
	params = {
		{ id = "curve", label = "CURVATURE", values = { 0, 0.5, 1.0, 1.5 }, labels = { "FLAT", "SLIGHT", "TUBE", "ROUND" }, default = 1.0 },
		{ id = "scan", label = "SCANLINES", values = { 0, 0.5, 0.8 }, labels = { "OFF", "SOFT", "STRONG" }, default = 0.5 },
		{ id = "mask", label = "SHADOW MASK", values = { 0, 0.5, 1.0 }, labels = { "OFF", "SOFT", "STRONG" }, default = 0.5 },
		{ id = "glow", label = "GLOW", values = { 1.0, 1.15, 1.3 }, labels = { "OFF", "SOFT", "STRONG" }, default = 1.15 },
		{ id = "halo", label = "HALO", values = { 0, 0.5, 1.0 }, labels = { "OFF", "SOFT", "STRONG" }, default = 0 },
	},
	-- the picture's bright parts, blurred: drawn each frame before the screen stage at a quarter of its size, while HALO
	-- is not OFF (`when`: the parameter whose value 0 leaves the pass out)
	buffers = {
		{ id = "bright", scale = 0.25, when = "halo", code = [[
vec3 fx_buffer(vec2 uv) {
	vec3 s = vec3(0.0);
	for (int y = -2; y <= 2; y++) {
		for (int x = -2; x <= 2; x++) {
			s += max(fx_src(uv + vec2(float(x), float(y)) * fx_px) - 0.6, 0.0);
		}
	}
	return s * (2.5 / 25.0);
}
]] },
	},
	screen = [[
vec2 crt_curve(vec2 uv) {
	vec2 p = uv * 2.0 - 1.0;
	vec2 off = abs(p.yx) / vec2(5.0, 4.0) * fx_curve;
	p += p * off * off;
	return p * 0.5 + 0.5;
}

vec3 fx_screen(vec2 uv) {
	vec2 q = crt_curve(uv);
	if (q.x < 0.0 || q.x > 1.0 || q.y < 0.0 || q.y > 1.0) return vec3(0.0);
	/* the composite signal's softness: a little of the neighbours along the line */
	vec2 px = vec2(1.0 / fx_src_size.x, 0.0);
	vec3 c = fx_src(q) * 0.6 + (fx_src(q - px) + fx_src(q + px)) * 0.2;
	/* the halo: the bright parts' light spread in the glass */
	if (fx_halo > 0.0) c += fx_bright(q) * fx_halo;
	/* the console's lines: bright at a source row's middle, dark between rows */
	float row = fract(q.y * fx_src_size.y);
	float beam = 1.0 - fx_scan * (1.0 - smoothstep(0.0, 0.5, row) * smoothstep(1.0, 0.5, row) * 1.6);
	c *= clamp(beam, 0.0, 1.2);
	/* the shadow mask: red, green and blue stripes by the window's pixel column */
	float m = mod(floor(uv.x * fx_out_size.x), 3.0);
	vec3 mask = vec3(m < 0.5 ? 1.0 : 0.7, (m > 0.5 && m < 1.5) ? 1.0 : 0.7, m > 1.5 ? 1.0 : 0.7);
	c *= mix(vec3(1.0), mask, fx_mask);
	/* the corners: darker towards the glass's edge */
	vec2 v = q * (1.0 - q);
	c *= clamp(pow(v.x * v.y * 16.0, 0.2), 0.0, 1.0);
	return c * fx_glow;
}
]],
}
