# Shader effects and light models

Effects on the picture, written as a Lua file with GLSL, picked under **EXTRA > SHADERS**. The OpenGL back end runs them (OpenGL 3.3 core or ES 3.0, the context's GLSL; not on an OpenGL ES 2.0 context, `ARCHITECTURE.md` "The OpenGL back end") and so does Vulkan, from a build made ahead of time ("Under Vulkan"); the software renderer has none (the page says NEEDS THE OPENGL OR VULKAN RENDERER). Not the original's: the original's look is the default, an effect is the player's choice.

## The two kinds

- **A scene shader** works on the 3D picture: the stage and the dancers. The HUD and the menus are left as they are. Cel shading is one (`cel.lua`).
- **A screen shader** works on the whole screen, the HUD and the menus too. A CRT television is one (`crt.lua`).

One of each can be on at once (cel shading on a CRT): the page lists them apart under SCENE and SCREEN (the page is the shaders' already), each with its own OFF, whose help line says what the category changes (the 3D picture alone; the whole screen, the HUD and the menus too: `help.bdat` `page:shaders`, keyed by the row's own help key, `bust_page_row.help`, as both rows are OFF), and each chosen effect's parameters under them. A file is one kind: a `screen` stage makes it a screen shader, `shade` and / or `post` a scene shader; a file with both kinds' stages is refused.

## The file

`engine/scripts/shaders/<id>.lua` (the engine's) or `<mod>/shaders/<id>.lua` (a mod's; the same id replaces the engine's), listed in name order. It returns a table:

| field | what |
|---|---|
| `name` | the page's label (up to 39 characters) |
| `description` | one line about it |
| `params` | up to 8 parameters: `{ id, label, values = { numbers, up to 8 }, labels = { texts }, default = number }`; each is the GLSL uniform `float fx_<id>` |
| `shade` / `shade_file` | a scene shader's shade stage, GLSL inline or a file beside the Lua one |
| `post` / `post_file` | a scene shader's post stage |
| `screen` / `screen_file` | a screen shader's stage |

The shipped templates are `cel.lua` (a scene shader, both stages) and `crt.lua` (a screen shader); `cel.lua`'s header describes the format for anyone copying it.

## The stages (`gfx/gfx_gl.h` `bust_gl_effect`)

- **shade** (scene): `vec3 fx_shade(vec3 c, vec3 shade, vec3 texel)`, per pixel of the 3D scene's polygons only: `c` the colour so far (the texel modulated by the shade, `texel * shade / 128`), `shade` the Gouraud colour, `texel` the texture's colour (the neutral 128 when untextured), all 0..255; it returns the colour 0..255, rounded and clamped, before the 15-bit colour and dither when PS1 COLOUR is on. The scene is what `bust_scene_render` submits (`gfx.h` `bust_gfx_set_scene`: the sky, the stage, its floor and scripts, the shadows, the dancers and their companions); the HUD, the effects' sprites and the menus are not.
- **post** (scene): `vec3 fx_post(vec2 uv)`, per pixel of the 3D frame as it is put on the window (at the window's resolution, after the fit), `uv` 0..1 from the picture's top left; it returns the colour 0..1. Given: `vec3 fx_src(vec2 uv)` the frame's colour, `float fx_scene(vec2 uv)` 1 on the scene's pixels (needs a shade stage, which marks them in the colour target's alpha; 1 everywhere without one), `vec2 fx_src_size` the frame's pixels, `vec2 fx_out_size` the picture's. It replaces the plain blit. The flat layer (`ARCHITECTURE.md` "The flat layer": the HUD and the menus under every graphics type but the PS1 ones) is drawn after it, untouched; where the HUD is in the frame (the PS1 types), `fx_scene` is what keeps a stage off it.
- **screen** (screen): `vec3 fx_screen(vec2 uv)`, per pixel of the whole picture on the window. The frame (a scene shader's post stage applied) and the flat layer are first composed at the window's resolution into a target of the picture's size (`gfx_gl.c` `out_target`), and the stage draws that to the window. Given as a post stage's: `fx_src` the composed picture (filtered), `fx_src_size` the 3D frame's pixels (a scanline's pitch), `fx_out_size` the picture's on the window, `fx_scene` 1. The touch buttons' screen layer stays over it.
- All: `float fx_time` (seconds, the wall clock) and the effect's own parameters.

**The engine side (OpenGL's; Vulkan's below).** `app/shaders.c` lists the files at start (`bust_shaders_scan`, after the content and the mods), keeps each kind's choice and its parameter values in `<config>/shaders.txt` (`effect <id>` the scene shader, `screen <id>` the screen shader, `param <id> <name> <value>`; an effect named on either line goes where its kind belongs), and before each pass `bust_shaders_sync` brings the GL back end to them: a new scene shader compiles four scene programs (palette / direct texture, with and without the 15-bit colour) and a post program (`bust_gl_set_effect`), a new screen shader its one program (`bust_gl_set_screen_effect`); a parameter's change only sets the uniforms. GLSL that does not compile is printed (`shaders: <id>: ...`) and that effect is dropped; the plain shaders stay. A renderer switch makes a new back end, which the next sync brings to the choices. The page (`option_page.c`, the name `shaders`): under each kind's heading OFF and its effects (actions `shader_off` / `shader_soff`, `shader_<i>`; the chosen one marked), then each chosen effect's parameters (options `shader_p<k>` the scene shader's, `shader_q<k>` the screen shader's).

**A known side effect:** under a shade stage the colour target's alpha is 0.5 off the scene, so the frame copy a polygon samples (`BUST_GFX_FRAME_TEXTURE`, HIRO's screen) reads those texels as STP clear (drawn opaque in a semi-transparent polygon) while an effect is on.

A mesh the GPU transforms itself (`ARCHITECTURE.md` "The GPU meshes") goes through the same fragment shaders, so a shade stage applies to it as to the scene's polygons (OpenGL links the stage with the meshes' vertex shader as well; Vulkan's mesh pipelines take the stage's module).

## Under Vulkan

Vulkan takes SPIR-V, and the engine has no shader compiler: an effect runs under Vulkan when `<id>.spv` is beside its `<id>.lua`, built by `engine/tools/vk_effect.py` (it needs `glslc`, the Vulkan SDK's or shaderc's):

```sh
engine/tools/vk_effect.py                       # every engine/scripts/shaders/*.lua
engine/tools/vk_effect.py <mod>/shaders/x.lua   # a mod's
```

- The tool reads the Lua file's stages and parameter ids, puts each stage's GLSL into the Vulkan back end's own shader (`src/gfx/vk/scene.frag` for a shade stage, `fx_post.glsl`, `fx_screen.glsl`: the same `fx_shade` / `fx_post` / `fx_screen`, `fx_src`, `fx_scene`, `fx_time`, `fx_src_size`, `fx_out_size`; a parameter `fx_<id>` is the k-th of eight floats) and compiles it as GLSL 450. The GLSL an effect is written in is the same for both back ends; what GLSL 3.30 / ES 3.00 and 4.50 share.
- The file: little-endian words, `BGFX`, the format's version (2; it counts the changes of what the scene's vertex shaders hand a shade stage, `scene.frag`'s inputs), the parameters' count, the stages' count; 32 bytes a parameter id; per stage its kind (0 shade, 1 post, 2 screen), the FNV-1a hash of its GLSL (carriage returns left out), its word count and its SPIR-V.
- The engine takes it only when it is that Lua file's build for this engine: the format's version, the same parameter ids in order, every stage there, each stage's hash the loaded GLSL's (`shaders.c` `load_spv`). A stale or partial file is reported once (`shaders: ... is not <id>.lua's build`) and the effect is OpenGL's alone. Run the tool again after changing an effect; `tests/test_shaders.c` fails when a shipped effect's build is stale.
- `bust_a_groove --pack-mod DIR` runs the tool on each `DIR/shaders/*.lua` before it writes the archive (`shaders.c` `bust_shaders_build_vulkan`; the tool is looked for at `../tools/vk_effect.py` from the executable, as the scripts are at `../scripts`). Without the tool, `python3` or `glslc`, the pack is written all the same with a warning for each effect left without a build. `tests/test_shaders.c` builds a copy of a shipped effect this way and gets the shipped build.
- An effect without a build stays the player's choice under Vulkan and is off (its row on the page is greyed); OpenGL runs it.
- The shipped `cel.spv` and `crt.spv` are committed, as the back end's own `spirv.h` is.

## Light models

LIGHTING (GRAPHICS) steps ORIGINAL, SOFT, OFF (`settings.h` `bust_lighting_kind`; the file's `lighting` 0 ORIGINAL, 1 OFF, 2 SOFT; a 3 reads as ORIGINAL). SOFT lights the same faces with the same lights as the original (the meshes' lit corners, `scene.c` `emit_face`, the dancers' and the stage meshes'; the floor keeps the original's), under either renderer:

- **SOFT** (`model/light.h` `bust_light_ncd_soft`): each light's dot product with the corner's normal wrapped past the terminator, `((d + 1) / 2)^2` in 4.12 (half Lambert), then the record's squarings, the colour matrix and the back colour as the original's NCDS. A side turned from a light keeps some of it: the bodies are rounder and brighter. Two cases keep the original's term, so that no channel of a lit corner is under the original's:
  - **A term past 1.0** (a normal longer than 1.0: the shiny records, `Rendering.md` "Shiny normal records") is the original's: the squarings make the highlight from it (on such a record facing a light, 255 where a term capped at 1.0 gives 86).
  - **A negative entry of the colour matrix** (a light that takes colour away: the KAPO stage's light 0 has rows `1024 -4608 -7680`, its dancers' lights a second column of about -1.0) multiplies the original's term: wrapped, the darkening would reach past the original's own edge.

Over every stage with every dancer as player 1 (168 pairs, battle frame 1500 at tier 2, OpenGL, 910 x 512, `BUST_FORCE_TIER=2`) SOFT is darker by more than 20 on a channel on no pixel of any pair; brighter on 838 to 354 307 pixels. Ten stages change mostly on the dancers (means of 2 400 to 28 000 pixels a pair); two light their sets: KITY's upper background (153 000 a pair, mean brightness 47.3 to 54.8 with FRIE) and KERY's background cylinder (134 000 a pair, mean brightness 102.7 to 133.8 with SYOW, every band of the frame). Their normals face as every stage's do: over the twelve stages' meshes (rest pose, `bust_mesh_faces`) each lit corner's shade-record normal against its face's winding normal is on the same side for every corner of KERY's and KITY's sets (2152 and 956), as on FRIE, HEAT, STRI, PINK, HIRO and KAPO; the few exceptions are elsewhere (30 corners of HAM's, 8 of SYOW's, 76 of GAS's). Inferred: the two sets brighten because their faces are turned from the lights, which half Lambert lights and the original leaves to the back colour. `--lighting original|soft|off` sets it for a run. The models are the scene's (`scene.c`), so every renderer draws them: the software rasteriser, OpenGL and Vulkan.

`tests/test_light_models.c`: SOFT is the original's facing a light (128 of a grey 128) and facing away (0), a quarter side-on where the original has none (32), nine sixteenths at 60 degrees (72 against 64), squared again by a squaring record (40); a shiny record's long normal facing the light gives the original's 255, and over its whole turn, as beside a light of negative colour, SOFT is never under the original; on a FRIE battle frame at tick 900 (software, 512 x 256) SOFT changes 64 386 pixels and raises the mean brightness 55.21 to 57.51 with no pixel darker than ORIGINAL's by more than 8, OFF changes 109 441, and each model's frame is the same on a second render.

## Checks

- `tests/test_gfx_gl.c` (needs a GL context; core, and ES with `BUST_GLES=1`): a shade stage colours the scene's quad alone, a parameter's change reaches it, a post stage presents, broken GLSL is refused and leaves the plain shaders, every shipped effect compiles (as one kind or the other), draws and presents. The two kinds against the flat layer, read from the window: a scene shader's post turns a white frame red and leaves the layer's green rectangle; a screen shader swaps red and blue on everything (a red rectangle of the layer comes out blue, half as bright at its parameter 0.5); both at once give a blue frame under the green layer; nothing is drawn outside the picture's rectangle; a broken screen stage is refused.
- `tests/test_gfx_vk.c` (needs a build with Vulkan, the default, and a Vulkan 1.3 device): the same checks from the builds of `tests/shaders/vkfx_scene.lua` and `vkfx_screen.lua`: the shade stage on the scene's quad alone and its parameter, words that are not SPIR-V refused; then, read from what a present draws (`bust_vk_present_read`), no effect, the scene shader, the screen shader and both against the flat layer with the same eight colours as OpenGL's, black outside the picture, and a red rectangle of the layer half blue at the screen shader's parameter 0.5.
- `tests/test_shaders.c`: the shipped files parse (parameters, values, labels, defaults; cel a scene shader, crt a screen shader), the page's rows by kind, one of each kind chosen together with its own parameters and kept across a scan, an older file's `effect crt` read as the screen shader.
- In the game, off screen, with `effect cel` and `screen crt` in `shaders.txt`: both compile and run (`shaders: cel on (scene shader)`, `shaders: crt on (screen shader)`), and `keys_menu.lua`, `keys_battle.lua`, `menu_options.lua`, `console.lua` and `tour.lua` pass.
- Neither a post nor a screen stage is in a `--shot` (it reads the frame before the present).
