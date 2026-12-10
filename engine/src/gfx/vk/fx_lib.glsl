// The shader effects' library (.claude/docs/engine/SHADERS.md "The library"): names and helpers every effect's code is given,
// in front of it, by both back ends: OpenGL compiles it with the effect (gfx_gl.c, from src/gfx/fx_lib_glsl.h, which
// tools/vk_spirv.sh writes from this file), Vulkan gets it built into each stage (vk_fx.c). GLSL 3.30 core, ES 3.00 and
// 4.50 alike. The stage it is compiled for is defined ahead of it: FX_IN_VERTEX (the vertex stage and an outline's code),
// FX_IN_SHADE, FX_IN_POST or FX_IN_SCREEN.

// ── The scene's parts (gfx.h bust_gfx_part): what fx_part says a polygon or a pixel is ──
const float FX_PART_NONE = 0.0;         // not the scene: the HUD where the frame holds it, the battle's effects
const float FX_PART_STAGE = 1.0;        // the stage: its sets, its sky and its scripts' objects
const float FX_PART_FLOOR = 2.0;
const float FX_PART_SHADOW_1 = 3.0;
const float FX_PART_SHADOW_2 = 4.0;
const float FX_PART_DANCER_1 = 5.0;
const float FX_PART_DANCER_2 = 6.0;
const float FX_PART_COMPANION_1 = 7.0;
const float FX_PART_COMPANION_2 = 8.0;

bool fx_is_scene(float p) { return p > 0.5; }
bool fx_is_stage(float p) { return p > 0.5 && p < 1.5; }
bool fx_is_floor(float p) { return p > 1.5 && p < 2.5; }
bool fx_is_shadow(float p) { return p > 2.5 && p < 4.5; }
bool fx_is_dancer(float p) { return p > 4.5 && p < 6.5; }
bool fx_is_companion(float p) { return p > 6.5 && p < 8.5; }
// a dancer or a companion: what has a figure's outline
bool fx_is_figure(float p) { return p > 4.5 && p < 8.5; }
// whose a shadow, a dancer or a companion is: 1 or 2 (the player), 0 for the stage, the floor and what is not the scene
int fx_player(float p) { return p > 2.5 && p < 8.5 ? 1 + (int(p + 0.5) - 3) % 2 : 0; }

// Sets of parts, for the helpers that take one (fx_lines, fx_outline): fx_parts(p) is a part's bit, the sets are their ORs.
int fx_parts(float p) { return 1 << int(p + 0.5); }
const int FX_PARTS_STAGE = 1 << 1;
const int FX_PARTS_FLOOR = 1 << 2;
const int FX_PARTS_SHADOWS = (1 << 3) | (1 << 4);
const int FX_PARTS_DANCERS = (1 << 5) | (1 << 6);
const int FX_PARTS_COMPANIONS = (1 << 7) | (1 << 8);
const int FX_PARTS_FIGURES = FX_PARTS_DANCERS | FX_PARTS_COMPANIONS;
const int FX_PARTS_SCENE = 0x1fe;
// whether part p is in the set: its bit read in floats (a phone's GPU is slow at integer operations)
bool fx_in(float p, int parts) { return p > 0.5 && fract(float(parts) * exp2(-floor(p + 0.5) - 1.0)) >= 0.5; }

// ── The game (gfx_gl.h BUST_GL_FX_STATE): 0 off a round ──
#define fx_beat fx_state_[0]      // the song's beats passed (the stage scripts' ctx.beat), the way to the next as the fraction
#define fx_bar (fx_state_[0] * 0.25)   // bars of four beats, as fx_beat
#define fx_round fx_state_[1]     // 1 while a round is on the screen
#define fx_fever fx_state_[2]     // 1 during Fever Time (the round's bonus finale)
#define fx_lead fx_state_[3]      // who leads: -1..1, over 0 player 1 (the scores' difference over their sum)
#define fx_section fx_state_[4]   // the chart's section, 1 the first
#define fx_turn fx_state_[5]      // whose turn: 0 free, 1 or 2 a player's
#define fx_hit vec2(fx_state_[6], fx_state_[7])    // seconds since each player's last scored move (large: none yet)
#define fx_miss vec2(fx_state_[8], fx_state_[9])   // seconds since each player's last miss
// 1 on each beat's onset, falling off as exp(-decay x the beat's fraction); 0 off a round
float fx_beat_pulse(float decay) { return fx_round * exp(-decay * fract(fx_beat)); }
// 1 when an event (an age in seconds: fx_hit.x, fx_miss.y, ...) has just happened, 0 after `seconds`
float fx_fade(float age, float seconds) { return clamp(1.0 - age / seconds, 0.0, 1.0); }

// ── Colour ──
// the brightness of a colour (any scale): the television's weights
float fx_luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
// more (s over 1) or less (under 1) colour: away from or towards the colour's own grey
vec3 fx_saturation(vec3 c, float s) { float g = fx_luma(c); return g + (c - g) * s; }

#ifdef FX_IN_SHADE
// ── The shade stage ──
// The light at the pixel: fx_light on a lit polygon; on one its lights do not shade (fx_light -1: the stage's sets whose
// shading is painted into the corners' colours, the floor), the shade's brightest channel over the neutral 128 stands for
// it. 1 leaves the colour as it is.
float fx_light_at(vec3 shade) { return fx_light > 0.001 ? fx_light : max(max(shade.r, shade.g), shade.b) * (1.0 / 128.0); }
#endif
#if defined(FX_IN_SHADE) || defined(FX_IN_VERTEX)
// The colour c lit by q instead of t: the texture's and the base colour's own colours kept, 0..255.
vec3 fx_relight(vec3 c, float t, float q) { return min(c * (q / t), vec3(255.0)); }
#endif

#if defined(FX_IN_POST) || defined(FX_IN_SCREEN)
// ── The post and screen stages ──
// a pixel of the picture on the window, in uv
#define fx_px (vec2(1.0) / fx_out_size)
// a width given in pixels of a 720-line picture, in this picture's pixels: lines as wide on any screen
float fx_scaled(float w) { return w * fx_out_size.y / 720.0; }
#endif

#ifdef FX_IN_POST
// 1 / the distance from the eye at uv (fx_depth), 0 where the frame has no depth there: even across any flat face
float fx_inv_depth(vec2 uv) { float d = fx_depth(uv); return d > 0.0 ? 1.0 / d : 0.0; }
// A break of the depth at a pixel whose fx_inv_depth is w0, from two samples a and b on opposite sides of it: their
// second difference is 0 on a face however it slopes, well under 0 on the nearer side of a silhouette (and on a ridge).
// k the break's least size, in w0's (0.03 the shipped cel shading's). A sample without depth counts as infinitely far.
bool fx_depth_break(float w0, float a, float b, float k) { return a + b - 2.0 * w0 < -k * w0; }

// The point of the scene at uv in the view (world units: x right, y down, z the distance ahead), from the depth and the
// frame's projection; (0, 0, 0) where the frame has no depth.
vec3 fx_view_pos(vec2 uv)
{
	vec2 p = floor(uv * fx_src_size) + 0.5;
	float d = fx_depth(p / fx_src_size);
	return d > 0.0 && fx_view_.x > 0.0 ? vec3((p - fx_view_.zw) / fx_view_.xy * d, d) : vec3(0.0);
}
// The surface's facing at uv in the view (unit length, towards the eye: z under 0), from the positions of the frame's
// neighbouring pixels: the face's own, flat across it; on each axis the side whose depth is nearer the pixel's, so a
// silhouette does not bend it. (0, 0, 0) where the frame has no depth.
vec3 fx_normal(vec2 uv)
{
	vec2 t = 1.0 / fx_src_size;
	vec3 c = fx_view_pos(uv);
	if (c.z <= 0.0) return vec3(0.0);
	vec3 r = fx_view_pos(uv + vec2(t.x, 0.0)), l = fx_view_pos(uv - vec2(t.x, 0.0));
	vec3 d = fx_view_pos(uv + vec2(0.0, t.y)), u = fx_view_pos(uv - vec2(0.0, t.y));
	bool rx = r.z > 0.0 && (l.z <= 0.0 || abs(r.z - c.z) <= abs(c.z - l.z));
	bool dy = d.z > 0.0 && (u.z <= 0.0 || abs(d.z - c.z) <= abs(c.z - u.z));
	vec3 ex = rx ? r - c : c - l, ey = dy ? d - c : c - u;
	if ((rx ? r.z : l.z) <= 0.0 || (dy ? d.z : u.z) <= 0.0) return vec3(0.0);
	vec3 n = cross(ey, ex);
	float k = length(n);
	return k > 0.0 ? n / k : vec3(0.0);
}

// An ink line's cover at uv, 0..1, anti-aliased: where a part of `parts` meets another part of the scene (on both sides
// of the meeting; never against what is not the scene); on a pixel of a part in `depth_parts` where the depth breaks
// (on its nearer side: an arm across the body, a set piece against what lies behind it); on a pixel of a part in
// `fold_parts` where its surface folds by about 30 degrees or more (a box's edge, a wall's corner). The depth's lines
// only where the frame has depth. `width` the line's half-width in a 720-line picture's pixels (at least 0.9 of this
// picture's). A quick look at four samples first (most pixels are nowhere near a line), twelve more on a circle near a
// meeting or a break, and the view's points either side where the depth bends.
float fx_lines(vec2 uv, float width, int parts, int depth_parts, int fold_parts)
{
	if (parts == 0 && depth_parts == 0 && fold_parts == 0) return 0.0;
	float p0 = fx_part(uv);
	if (p0 < 0.5) return 0.0;
	float r = max(fx_scaled(width), 0.9);
	vec2 px = fx_px;
	bool own = fx_in(p0, parts);
	bool depth = fx_in(p0, depth_parts), fold = fx_in(p0, fold_parts);
	float w0 = depth || fold ? fx_inv_depth(uv) : 0.0;
	depth = depth && w0 > 0.0;
	fold = fold && w0 > 0.0;
	// the quick look, far enough out that a line r away on a slant is seen
	float o = r * 1.42 + 0.5;
	vec2 ox = vec2(o, 0.0) * px, oy = vec2(0.0, o) * px;
	float a = fx_part(uv + ox), b = fx_part(uv - ox), d = fx_part(uv + oy), e = fx_part(uv - oy);
	bool near = parts != 0 && (own || fx_in(a, parts) || fx_in(b, parts) || fx_in(d, parts) || fx_in(e, parts))
		&& (a != p0 || b != p0 || d != p0 || e != p0);
	float k = 0.0;
	if (depth || fold) {
		float sx = fx_inv_depth(uv + ox) + fx_inv_depth(uv - ox) - 2.0 * w0, sy = fx_inv_depth(uv + oy) + fx_inv_depth(uv - oy) - 2.0 * w0;
		near = near || (depth && (sx < -0.03 * w0 || sy < -0.03 * w0));
		// a fold bends the depth a little: only there are the view's points r either side looked at, a fold being where
		// they are out of line with the pixel's
		if (fold && (abs(sx) > 0.002 * w0 || abs(sy) > 0.002 * w0)) {
			vec3 c = fx_view_pos(uv);
			for (int i = 0; i < 2; i++) {
				vec2 t = (i == 0 ? vec2(r, 0.0) : vec2(0.0, r)) * px;
				vec3 f = fx_view_pos(uv + t), g = fx_view_pos(uv - t);
				vec3 df = f - c, dg = g - c;
				float s = length(cross(df, dg)) / max(length(df) * length(dg), 1e-6);
				k = max(k, f.z > 0.0 && g.z > 0.0 ? s : 0.0);
			}
		}
	}
	float folded = smoothstep(0.35, 0.55, k);
	if (!near) return folded;
	// twelve samples on a circle of radius r: the share across a line gives the distance to it
	float hit = 0.0;
	for (int i = 0; i < 12; i++) {
		float ang = float(i) * 0.5235988;
		vec2 at = vec2(cos(ang), sin(ang)) * r * px;
		float q = fx_part(uv + at);
		bool edge = parts != 0 && q != p0 && q > 0.5 && (own || fx_in(q, parts));
		if (!edge && depth) {
			float wa = fx_inv_depth(uv + at);
			edge = fx_depth_break(w0, wa, fx_inv_depth(uv - at), 0.03) && wa < w0;
		}
		if (edge) hit += 1.0;
	}
	float line = hit < 0.5 ? 0.0 : clamp(r + 0.5 - r * cos(3.1415927 * hit / 12.0), 0.0, 1.0);
	return max(line, folded);
}
// fx_lines without the folds: the outlines and the depth's lines
float fx_outline(vec2 uv, float width, int parts, int depth_parts) { return fx_lines(uv, width, parts, depth_parts, 0); }
#endif
