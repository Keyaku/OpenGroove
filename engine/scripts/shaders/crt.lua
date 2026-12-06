-- A CRT television: a template to copy (.claude/docs/engine/SHADERS.md; cel.lua describes the format). A screen shader: its one
-- stage works on the whole screen, the HUD and the menus too, curved like a tube's glass, with the console's lines, a
-- shadow mask and darker corners.
return {
	name = "CRT TELEVISION",
	description = "The picture as a curved tube shows it: scanlines, a shadow mask, soft corners.",
	params = {
		{ id = "curve", label = "CURVATURE", values = { 0, 0.5, 1.0, 1.5 }, labels = { "FLAT", "SLIGHT", "TUBE", "ROUND" }, default = 1.0 },
		{ id = "scan", label = "SCANLINES", values = { 0, 0.5, 0.8 }, labels = { "OFF", "SOFT", "STRONG" }, default = 0.5 },
		{ id = "mask", label = "SHADOW MASK", values = { 0, 0.5, 1.0 }, labels = { "OFF", "SOFT", "STRONG" }, default = 0.5 },
		{ id = "glow", label = "GLOW", values = { 1.0, 1.15, 1.3 }, labels = { "OFF", "SOFT", "STRONG" }, default = 1.15 },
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
