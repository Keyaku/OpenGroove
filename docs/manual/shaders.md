# Writing a shader effect

A shader effect changes how the picture looks: cel shading, a CRT television, a colour grade. It is one Lua file holding GLSL, picked by the player under EXTRA > SHADERS. The engine hands the GLSL what it knows about the scene (what each pixel shows, its light, its depth) and a library of helpers, so an effect needs no change to the engine's C. The facts and their checks are in [SHADERS.md](../../.claude/docs/engine/SHADERS.md).

The two shipped effects are the templates: `engine/scripts/shaders/cel.lua` (a scene shader: a vertex stage, a shade stage and outlines) and `engine/scripts/shaders/crt.lua` (a screen shader with a buffer).

## The smallest effect

`<mod>/shaders/grey.lua` (or `engine/scripts/shaders/grey.lua`):

```lua
return {
	name = "GREYSCALE",
	description = "The whole screen in shades of grey.",
	screen = [[
vec3 fx_screen(vec2 uv) {
	return vec3(fx_luma(fx_src(uv)));
}
]],
}
```

The file's name (`grey`) is the effect's id. Start the game, choose GREYSCALE under SHADERS, SCREEN. It runs under OpenGL and Vulkan alike.

## The two kinds

| Kind | Works on | Stages | Example |
|---|---|---|---|
| Scene shader | The 3D picture: the stage and the dancers. The HUD and the menus are left as they are. | any of `vertex`, `shade`, `post`, `outline` | `cel.lua` |
| Screen shader | The whole screen, the HUD and the menus too. | `screen` | `crt.lua` |

The stages a file defines make its kind; a file with both kinds' stages is refused. One scene shader and one screen shader can be on together.

## The file

| Field | What |
|---|---|
| `name` | The label on the SHADERS page (up to 39 characters). |
| `description` | One line: the row's help. |
| `params` | Up to 8 settings the player steps through on the page (below). |
| `vertex`, `shade`, `post`, `screen` | A stage's GLSL. `shade_file = "x.glsl"` (and so on) reads it from a file beside the Lua one instead. |
| `outline` | Lines around the scene's parts, drawn by the engine (below). |
| `buffers` | Extra passes run before the post or screen stage (below). |
| `requires` | The SYSTEM settings the effect needs (below). |

## The stages

| Stage | Function to define | Runs on | Colours |
|---|---|---|---|
| `vertex` | `void fx_vertex(inout vec3 shade, inout float light)` | each corner of the scene's polygons, before they are drawn | 0..255 |
| `shade` | `vec3 fx_shade(vec3 c, vec3 shade, vec3 texel)` | each pixel of the scene's polygons, before the console's colour | 0..255 |
| `post` | `vec3 fx_post(vec2 uv)` | each pixel of the 3D picture on the window, in place of the plain copy | 0..1 |
| `screen` | `vec3 fx_screen(vec2 uv)` | each pixel of the whole screen on the window | 0..1 |

`uv` runs 0..1 from the picture's top left. In `fx_shade`, `c` is the colour so far (the texel modulated by the shade; past 255 where a bright shade lights a bright texel), `shade` the Gouraud colour and `texel` the texture's colour (128 when untextured). What it returns is rounded and held to 0..255 by the picture itself.

The vertex stage sees a corner's Gouraud colour (`shade`) and its light alone (`light`: 1 leaves the base colour as it is, -1 on a polygon no light shades) and may change both. The colour goes on to be interpolated across the polygon as ever; the light is what the shade stage then reads as `fx_light`. It may also set `fx_v`, four values of its own (a `vec4`), which the shade stage reads interpolated under the same name. `fx_part` says what the corner belongs to. Work that is the same across a polygon, or that varies smoothly, belongs here: it runs once a corner instead of once a pixel.

Cel shading splits its work that way: the vertex stage takes the light out of a figure's colour, the shade stage puts it back in tones.

```glsl
void fx_vertex(inout vec3 shade, inout float light) {
	if (light > 0.001 && fx_is_figure(fx_part)) shade *= 1.0 / max(light, 0.1);
	else light = 1.0;
}
vec3 fx_shade(vec3 c, vec3 shade, vec3 texel) {
	return c * (fx_light > 0.8 ? 1.0 : 0.6);
}
```

## Outlines

```lua
outline = { figures = "ink", stage = 2.5, colour = { 0.07, 0.06, 0.1 } },
```

The engine draws a line around a part and around each of its pieces that stands in front of another (an arm across the body). It does so with the part's own faces: the ones turned away from the eye are drawn again, pushed out along their corners by the line's width and filled with the line's colour. Nothing is read back from the picture, so the lines cost a slow GPU little.

| Key | What |
|---|---|
| `stage`, `dancers`, `companions`, `figures` | The line's width for that part, in pixels of a 720-line picture: a number, or a parameter's id (its current value; 0 draws none). `figures` is the dancers and the companions. |
| `colour` | The line's colour, `{ r, g, b }` from 0 to 1. Black when left out. |
| `code` | Optional GLSL, `vec4 fx_outline(vec4 line)`: run once a corner of the lines, it is given the colour (`line.rgb`) and the width (`line.a`) and returns them changed. `fx_part`, the game's state and the parameters are there. |

A line that flashes in each player's colour on a scored move:

```lua
outline = { figures = 2, code = [[
vec4 fx_outline(vec4 line) {
	float hit = fx_player(fx_part) == 1 ? fx_hit.x : fx_hit.y;
	vec3 mine = fx_player(fx_part) == 1 ? vec3(1.0, 0.3, 0.2) : vec3(0.2, 0.5, 1.0);
	return vec4(mix(line.rgb, mine, fx_fade(hit, 0.3)), line.a);
}
]] },
```

Outlines need the scene's depth (`requires = { depth = "refined", vertex_precision = "precise" }`) and are the meshes' alone: the stage's objects, the dancers, the companions. A piece modelled without its far side (a flat sign, a wall seen from the room) gets no line.

## What the engine gives

| Name | Stages | What |
|---|---|---|
| `fx_<id>` | all | Each parameter's current value, a `float`. |
| `fx_time` | all | Seconds, the wall clock. |
| `fx_beat` | all | The song's beats passed, the way to the next beat as the fraction: `fract(fx_beat)` runs 0 to 1 over each beat. 0 off a round. |
| `fx_bar` | all | `fx_beat / 4`: bars of four beats. |
| `fx_round` | all | 1 while a round is on the screen, 0 in the menus. |
| `fx_fever` | all | 1 during Fever Time. |
| `fx_lead` | all | Who leads, -1..1: over 0 player 1. |
| `fx_section` | all | The chart's section, 1 the first (0 off a round). |
| `fx_turn` | all | Whose turn: 0 free, 1 or 2 a player's. |
| `fx_hit` | all | Seconds since each player's last scored move (`.x` player 1, `.y` player 2); large before the first. |
| `fx_miss` | all | Seconds since each player's last miss. |
| `fx_part` | vertex, shade, outline code | What the polygon is: one of the `FX_PART_*` names (below). |
| `fx_light` | shade | The light alone at the pixel: 1 leaves the colour as it is, -1 on a polygon no light shades. With a vertex stage, what that stage left in `light`. |
| `fx_v` | vertex, shade | Four values the vertex stage sets, read interpolated by the shade stage. |
| `fx_src(uv)` | post, screen | The colour under `uv`: the 3D frame (post) or the composed screen (screen). |
| `fx_scene(uv)` | post, screen | 1 on the scene's pixels, 0 elsewhere (post with a shade stage; 1 everywhere otherwise). |
| `fx_part(uv)` | post | What the pixel under `uv` shows, as `fx_part` (needs a shade stage; 0 without one). |
| `fx_depth(uv)` | post | The distance from the eye in world units; 0 where there is none (below). |
| `fx_src_size` | post, screen | The 3D frame's size in pixels (a scanline's pitch). |
| `fx_out_size` | post, screen | The picture's size on the window, in pixels. |

## The library

Every stage gets these, written once in `engine/src/gfx/vk/fx_lib.glsl`; read it for the exact definitions.

| Name | Stages | What |
|---|---|---|
| `FX_PART_NONE`, `FX_PART_STAGE`, `FX_PART_FLOOR`, `FX_PART_SHADOW_1`, `FX_PART_SHADOW_2`, `FX_PART_DANCER_1`, `FX_PART_DANCER_2`, `FX_PART_COMPANION_1`, `FX_PART_COMPANION_2` | all | The parts by name. The stage includes its sky and its scripts' objects. |
| `fx_is_scene(p)`, `fx_is_stage(p)`, `fx_is_floor(p)`, `fx_is_shadow(p)`, `fx_is_dancer(p)`, `fx_is_companion(p)`, `fx_is_figure(p)` | all | Tests on a part; a figure is a dancer or a companion. |
| `fx_player(p)` | all | 1 or 2: whose shadow, dancer or companion it is; 0 for the rest. |
| `FX_PARTS_STAGE`, `FX_PARTS_FLOOR`, `FX_PARTS_SHADOWS`, `FX_PARTS_DANCERS`, `FX_PARTS_COMPANIONS`, `FX_PARTS_FIGURES`, `FX_PARTS_SCENE`, `fx_parts(p)`, `fx_in(p, parts)` | all | Sets of parts (bits, combined with `\|`) and the test for one. |
| `fx_beat_pulse(decay)` | all | 1 on each beat, falling off over the beat (the larger `decay`, the faster); 0 off a round. |
| `fx_fade(age, seconds)` | all | 1 when an event has just happened, 0 `seconds` later: `fx_fade(fx_hit.x, 0.3)` flashes on player 1's moves. |
| `fx_luma(c)` | all | A colour's brightness. |
| `fx_saturation(c, s)` | all | More colour (`s` over 1) or less (under 1). |
| `fx_light_at(shade)` | shade | The light at the pixel, also on polygons whose light is painted into their colours. |
| `fx_relight(c, t, q)` | vertex, shade | The colour lit by `q` instead of `t`, its hue kept: `fx_relight(c, fx_light_at(shade), q)`. |
| `fx_px` | post, screen | One pixel of the picture, in `uv`. |
| `fx_scaled(w)` | post, screen | A width given for a 720-line picture, in this picture's pixels. |
| `fx_inv_depth(uv)` | post | 1 / `fx_depth(uv)`, 0 without depth. Even across any flat face. |
| `fx_depth_break(w0, a, b, k)` | post | Whether the depth breaks between two samples either side of a pixel (`fx_inv_depth` values). |
| `fx_view_pos(uv)` | post | The scene's point at `uv` in the view, in world units: x right, y down, z the distance. 0 where there is no depth. |
| `fx_normal(uv)` | post | The surface's facing at `uv` in the view, unit length, towards the eye when z is under 0: the face's own (flat across it), from the depth. 0 where there is none. |
| `fx_lines(uv, width, parts, depth_parts, fold_parts)` | post | An ink line's cover, 0..1, anti-aliased: where a part of `parts` meets the rest of the scene, where the depth breaks on a part of `depth_parts`, and where the surface of a part of `fold_parts` folds (a box's edge, a wall's corner). `width` is the half-width for a 720-line picture. |
| `fx_outline(uv, width, parts, depth_parts)` | post | `fx_lines` without folds. |

`fx_lines` and `fx_outline` find lines in the finished picture, one pixel at a time, from what its neighbours show: several texel reads for every pixel of the window. Prefer the `outline` table above, which costs a fraction of it; these stay for lines the faces cannot give (a part against another on one surface, a fold).

A screen that pulses on the beat and flashes on player 1's moves:

```glsl
vec3 fx_screen(vec2 uv) {
	vec3 c = fx_src(uv) * (1.0 + 0.15 * fx_beat_pulse(6.0));
	return mix(c, vec3(1.0), 0.3 * fx_fade(fx_hit.x, 0.25));
}
```

## Buffers

A blur, a glow or a trail needs more than one pass. A buffer is a pass of its own, run every frame before the post stage (a scene shader) or the screen stage (a screen shader), whose result the effect reads back:

```lua
buffers = {
	{ id = "trail", scale = 0.5, code = [[
vec3 fx_buffer(vec2 uv) {
	return mix(fx_src(uv), fx_trail(uv), 0.85);
}
]] },
},
screen = [[
vec3 fx_screen(vec2 uv) {
	return max(fx_src(uv), fx_trail(uv));
}
]],
```

- Up to 4. Each defines `vec3 fx_buffer(vec2 uv)` and sees what its stage sees (`fx_src`, under a post stage `fx_part` and the depth).
- `scale` (over 0, up to 1; 1 when left out) sizes its target from the stage's source; in a pass `fx_out_size` and `fx_px` are the target's.
- `fx_<id>(uv)` reads a buffer, everywhere in the effect: a buffer listed earlier gives this frame's result; the buffer itself and those after it give the last frame's. That is how an effect sees the previous frame (the trail above).
- A buffer holds 8 bits a channel, 0 to 1, and starts black.
- A buffer runs every frame, read or not, unless it names a parameter with `when`: `{ id = "bright", scale = 0.25, when = "halo", code = ... }` leaves the pass out while that parameter is 0 (its target then keeps what it held). CRT's HALO row does this (`crt.lua`).

## Parameters

```lua
params = {
	{ id = "scan", label = "SCANLINES", values = { 0, 0.5, 0.8 }, labels = { "OFF", "SOFT", "STRONG" }, default = 0.5 },
},
```

Each is the GLSL `float fx_scan`, with up to 8 values (an id whose `fx_<id>` is one of the engine's names, such as `beat` or `luma`, is refused); `labels` name them on the page (the numbers otherwise), `default` is one of the values. The player's choices are kept in `<config>/shaders.txt`.

Under Vulkan a parameter is a constant of the compiled shader, so code behind a test on it is left out when the test fails: write `if (fx_colour != 1.0) c = fx_saturation(c, fx_colour);` rather than computing with a value that changes nothing. Use a parameter as a plain `float` (not in a `const` declaration): OpenGL hands it over as a uniform.

## Settings an effect needs

```lua
requires = { depth = "refined", vertex_precision = "precise" },
```

A row of OPTIONS > SYSTEM by its name and the value as the page writes it (the debug console's `system` lists both). Choosing the effect sets them and says so; the SYSTEM page stars them; changing one later turns the effect off with a notice. Under the PS1 graphics types no effect can be chosen.

## The depth

`fx_depth`, `fx_inv_depth`, `fx_view_pos`, `fx_normal` and the depth's lines and folds of `fx_lines` and `fx_outline` need DEPTH: REFINED with the float projection on a GPU renderer (ENHANCED has both); under any other depth they see none (0). The depth covers the scene's meshes (the stage's objects, the dancers, the companions), not the panorama, the floor, the shadows or the effects. An effect built on it says so with `requires`. The engine keeps the depth for a post stage only when its code names one of them, so effects that do not use it cost nothing.

A rim of light on the figures, where their faces turn away from the eye:

```glsl
vec3 fx_post(vec2 uv) {
	vec3 c = fx_src(uv);
	vec3 n = fx_normal(uv);
	float rim = fx_is_figure(fx_part(uv)) && n.z < 0.0 ? pow(1.0 + n.z, 3.0) : 0.0;
	return c + vec3(0.6, 0.7, 1.0) * rim;
}
```

## Vulkan

Both GPU back ends compile an effect's GLSL when it is chosen: OpenGL hands it to the driver, Vulkan to glslang, Khronos' reference compiler, built into the engine, which turns it into SPIR-V (`engine/src/gfx/shc.h`). An effect is its Lua file on either; there is nothing to build, and no tool or SDK to install. On both the compile runs on a thread of its own: the picture goes on without the effect until it is ready, and a round's loading page waits for it. Under OpenGL that thread has a context of its own on a hidden window, links the effect's programs there and hands them to the game's context as program binaries; where the system gives no second context or no program binaries (a phone, OpenGL ES 2.0), the driver links them where the effect is set. The first effect on a machine takes from a tenth of a second (a desktop) to about a second (a slow phone); the builds are then kept in the cache directory (`shader_cache/`, safe to empty), so the same text is not compiled again.

Write the GLSL that GLSL 3.30, ES 3.00 and 4.50 share, as the shipped effects do, so that it compiles on every renderer; glslang takes GLSL 4.50 whole, so a text that only Vulkan compiles fails under OpenGL. Its errors are glslang's, with the stage and the line counted from the stage's first: `the shade stage: line 3: 'nonsense' : undeclared identifier`. A text over 1 MB is refused.

## Writing one

1. Copy `crt.lua` (the whole screen) or `cel.lua` (the 3D picture) to a new name and change `name`.
2. Run the game with the debug console, choose the effect and change its GLSL.
3. Type `shaders reload` in the console: the files are read again and the chosen effects compile anew. `shaders` lists every effect and its kind.
4. A compile error is printed (`shaders: <id>: ...`, with the stage and the line counted from the stage's first) and the effect is dropped; fix it and reload.

## How heavy it is

The SHADERS page has a BENCHMARK button (Start) on its title band, on while an effect is chosen. After the player confirms, a screen times a fixed battle frame on their device, under the renderer in use, without effects and with the chosen ones (the post, screen and buffer passes included, at the window's size), saying at each step what it is doing and how far it is; BACK stops it. It ends with the frames a second with the effects and without, and whether they may run slowly: when the frame takes longer than 60 frames a second allow and the effects are at least a tenth of it. The effects stay as chosen: it is information, not a limit. The test takes about a second on a desktop and a few seconds on a handheld. Nothing is measured anywhere else.

The same test is how to see what an effect costs while writing it; the log also says `shader test: a battle frame at W x H takes A ms without shaders and B ms with them`.

Where the work is done decides the cost, most of all on a phone's or a handheld's GPU ([.claude/docs/engine/SHADERS.md "Cost"](../../.claude/docs/engine/SHADERS.md) has the numbers):

| Where | Runs | Cost |
|---|---|---|
| `vertex`, an outline's `code` | once a corner | next to nothing |
| `outline` | the outlined parts' faces a second time | small, and none on the pixels |
| `shade` | once a pixel of every polygon, the hidden ones under others too | each operation counts: keep it to a few |
| `post`, `screen`, a buffer | once a pixel of the window (a buffer: of its target) | a texel read is the dear part: one or two are fine, a dozen halve the frame rate of a slow GPU; a buffer at `scale = 0.25` costs a sixteenth |

## Limits

- The post stage's normals are the faces' own, from the depth (no smooth per-corner normals); there is no world position (the view's alone); a buffer keeps one frame of the past (its own); the whole stage, its sky and its sets are one part.
- The vertex stage and the outlines are the scene's alone, and the outlines the meshes' alone (not the floor, the shadows, the sky or the effects).
- The software renderer runs no effect, and neither does OpenGL ES 2.0.
- The PS1 graphics types (PS1 (ORIGINAL), PS1 (CUSTOM)) run no effect: the console had no programmable shading. The chosen effects are kept and run again under another type.
- A `--shot` reads the frame before the post and screen stages.
