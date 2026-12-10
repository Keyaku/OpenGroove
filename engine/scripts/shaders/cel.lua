-- Cel shading: the scene shader to copy (the format: docs/manual/shaders.md; crt.lua is the screen shader's). The light on
-- the dancers falls in flat tones instead of the console's smooth Gouraud ramps, and they are outlined in ink; the stage's
-- objects can be outlined too (STAGE), their colours left as they are. The HUD and the menus are left as they are.
--
-- It is made of the three things a scene shader has that cost a slow GPU next to nothing: a vertex stage (each corner of
-- the scene's polygons: the light is taken out of the corner's colour there, once a corner), a shade stage (each pixel:
-- the light put back in tones, a few operations) and outlines (the engine draws each part's own faces again, pushed out
-- and filled with the line's colour: no pass over the picture). The engine gives every stage the effects' library
-- (fx_is_figure, fx_saturation, ...) and each parameter below as `float fx_<id>`.
return {
	name = "CEL SHADING",
	description = "Flat tones of light and ink outlines on the dancers, and on the stage's objects too.",
	-- the outlines are tested against the scene's own depth: the REFINED depth and the precise projection
	requires = { depth = "refined", vertex_precision = "precise" },
	params = {
		{ id = "bands", label = "LIGHT TONES", values = { 2, 3, 4 }, default = 3 },
		-- a line's width, in pixels of a 720-line picture
		{ id = "ink", label = "OUTLINES", values = { 0, 1.5, 2.5 }, labels = { "OFF", "THIN", "BOLD" }, default = 1.5 },
		{ id = "colour", label = "COLOUR", values = { 1.0, 1.15, 1.3 }, labels = { "AS IS", "BRIGHT", "VIVID" }, default = 1.0 },
		{ id = "stage", label = "STAGE", values = { 0, 2.5 }, labels = { "AS IS", "INKED" }, default = 2.5 },
	},
	-- the lines: the dancers' and their companions' by OUTLINES, the stage's objects' by STAGE
	outline = { figures = "ink", stage = "stage", colour = { 0.07, 0.06, 0.1 } },
	vertex = [[
/* A lit corner of a dancer or a companion: its colour without the light, which goes on to the shade stage by itself. Any
 * other corner keeps its colour, with a light of 1: the tone that changes nothing (the stage's light is mostly painted
 * into its textures and its corners' colours, and what its lights add is often coloured or past white: in tones it
 * bleaches a wall). */
void fx_vertex(inout vec3 shade, inout float light) {
	if (light > 0.001 && fx_is_figure(fx_part)) shade *= 1.0 / max(light, 0.1);
	else light = 1.0;
}
]],
	shade = [[
/* The tone for a light of strength t: the nearest of the tones in ratio (each edge the geometric mean of its two tones),
 * a soft step a fortieth of a light wide between two. Under the lowest tone's edge the light falls off to black as it
 * was, so a dancer in the dark stays dark. 2 tones: shade and light; 3: and a highlight; 4: and a deep shade. A light
 * of 1 gives 1 with any of them. */
float cel_step(float t, float edge) { return clamp((t - edge) * 40.0 + 0.5, 0.0, 1.0); }
float cel_tone(float t) {
	if (fx_bands < 2.5) return min(t * (1.0 / 0.75), 0.6) + 0.4 * cel_step(t, 0.7745967);
	if (fx_bands < 3.5) return min(t * (1.0 / 0.75), 0.6) + 0.4 * cel_step(t, 0.7745967) + 0.7 * cel_step(t, 1.3038405);
	return min(t * (1.0 / 0.75), 0.4) + 0.25 * cel_step(t, 0.509902) + 0.35 * cel_step(t, 0.8062258) + 0.7 * cel_step(t, 1.3038405);
}

/* c is the texel lit by the corner's colour, which the vertex stage left without its light: the tone is the light */
vec3 fx_shade(vec3 c, vec3 shade, vec3 texel) {
	c *= cel_tone(fx_light);
	if (fx_colour != 1.0) c = fx_saturation(c, fx_colour);
	return c;
}
]],
}
