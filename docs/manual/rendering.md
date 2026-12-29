# Rendering

How the engine turns a round into pixels: the renderer interface and its three back ends, what one frame draws and in what order, the primitives the renderer accepts, the projection and the frame's size, the light models, the graphics settings, the shader effects, the meshes the GPU transforms itself, and the parts of the picture the scripts own.

The original's behaviour is the default at every step: the projection's integer arithmetic, the ordering table's buckets, the GTE's light pass, the 15-bit colour and its dither. Each step that departs from it (a float projection, a depth buffer, a softer light, drawing between the game's ticks, a higher resolution) is a setting. The research the defaults rest on is in [Rendering.md](../../.claude/docs/Rendering.md); the module layout is in [architecture](architecture.md).

## The parts

| Part | Files | Role |
|---|---|---|
| Renderer interface | `engine/src/gfx/gfx.h`, `gfx.c` | Textures, primitives, the sort, the culls, the flat layer, the GPU mesh pool; the software rasteriser |
| OpenGL back end | `gfx/gfx_gl.[ch]`, `gl_api.h`, `mesh_glsl.h` | OpenGL 3.3 core, OpenGL ES 3.0 and OpenGL ES 2.0 |
| Vulkan back end | `gfx/gfx_vk.[ch]`, `gfx/vk/` | Vulkan 1.3; its own shaders' SPIR-V built ahead of time into `gfx/vk/spirv.h` by `engine/tools/vk_spirv.sh` with the engine's compiler (glslang), which needs no Vulkan SDK |
| Shader compiler | `gfx/shc.[ch]`, `gfx/vk_fx.[ch]` | GLSL to SPIR-V for a shader effect's stages under Vulkan: glslang behind one call, the stages' assembly, the builds kept on disk |
| Texel kinds | `gfx/texels.[ch]` | What each 4 x 4 cell of a texture holds (transparent, opaque, STP), for the GPU back ends' ordered draw |
| Scene | `engine/src/app/scene.[ch]` | The sky, the stage mesh, the floor, the shadows, the dancers: projected, lit and submitted |
| Projection | `app/projection.[ch]`, `app/clip.c` | The pluggable projection, the near-plane cut |
| View | `app/view.[ch]` | The drawing space for a framebuffer of any shape |
| Camera | `app/camera.c` | The view matrix, in the original's integers or in floats |
| Models | `engine/src/model/` | Meshes and their face lists, the light arithmetic and animation, the floor tables, the panorama band |
| Retained sets | `engine/src/script/objects.[ch]` | The scripts' billboards, quads, lines and the rest, drawn by the engine |
| Shader effects | `app/shaders.c` | The effect files, their builds and the SHADERS page |

The scene never rasterises and the renderer never projects. The scene hands the renderer polygons whose corners are already in screen units, with a depth for the sort; the renderer orders them, culls them and draws them. A target that needs another projection replaces one function in the scene and nothing in the renderer.

## The renderer interface

A frame is bracketed by `bust_gfx_begin(r, clear_colour)` and `bust_gfx_end(r)`. Between them the caller submits polygons (`bust_gfx_submit`) and rectangles (`bust_gfx_draw_rect`); `bust_gfx_end` sorts what was submitted and draws it. The platform layer then presents the frame into the window at the picture's rectangle. `bust_gfx_pixels` and `bust_gfx_read_rect` read the finished frame back (screenshots, the debug console's stills, the automation's pixel reads).

### The drawing space

Everything is submitted in the drawing space, the console's units: 256 units tall, 512 wide at 4:3, each unit 2/3 as wide as it is tall (the console's 512 x 256 framebuffer shown at 4:3). `bust_gfx_set_view(r, view_w, view_h)` maps that space onto the framebuffer, x by `pixel_width / view_w` and y by `pixel_height / view_h`, so nothing above the renderer knows the framebuffer's size. A vertex keeps its fraction of a unit through the scaling: the original's integers stay exact, a float projection's sub-pixel positions are kept.

`bust_gfx_origin_x` and `bust_gfx_origin_y` give where the console's 512-wide frame sits in a wider or taller space; the HUD and the 2D screens lay themselves out from there ([LAYOUT.md](../../.claude/docs/engine/LAYOUT.md)). `bust_gfx_set_view_y0` moves the space's top edge, which a frame narrower than 4:3 uses to centre the 256 lines in a taller space.

### Textures

A texture is either indexed or direct:

- **Indexed:** an index plane of 4 or 8 bits a texel, and a bank of palette rows (CLUT rows) of RGB555 colours with the STP bit. A polygon picks the texture and the row, so one plane serves every palette the disc gives it. `bust_gfx_upload_tim` uploads a disc TIM this way.
- **Direct:** a 16-bit RGB555 plane (the movies, the last frame, PNG and JPEG images of mods), its STP bit kept.

A texel whose colour is 0 with the STP bit clear is transparent and is not written. A textured fragment is `texel * vertex_colour / 128`, the Gouraud colour first rounded to 8 bits, so a vertex colour of 128 shows the texture as it is and up to 255 brightens it.

The stage overlays change their textures while a round runs, and the interface has the console's operations for it: `bust_gfx_texture_set_clut_row` (palette cycling), `bust_gfx_texture_copy_block` (the GPU's MoveImage between two rectangles of one TIM), `bust_gfx_texture_write_block` (indices written into a plane). The renderer keeps a texture's first uploaded state at its first change, and `bust_gfx_texture_revert` puts it back, which is how a retried round starts with its textures as loaded without reading them again.

The texture id `BUST_GFX_FRAME_TEXTURE` is the previous finished frame. A polygon with it samples that frame, its u and v in drawing-space units (HIRO's live screen). The first frame that asks for it sees black.

### The primitive

A primitive is a `bust_poly`, a triangle or a quad:

| Field | Meaning |
|---|---|
| `nverts` | 3 or 4 |
| `x`, `y` | The corners in the drawing space |
| `u`, `v` | Texture coordinates, in texels |
| `vz` | The view distance of each corner, or 0. With every corner positive the texture and the colour are interpolated perspective-correct; at 0 the mapping is affine, as on the console |
| `r`, `g`, `b` | The corner colours |
| `depth` | Each corner's depth in the projection's units (larger is farther) |
| `sort_set`, `sort_depth` | A sort depth given by the caller in place of the corners' mean (a mesh face's ordering-table bucket) |
| `texture`, `clut_row` | The texture (0 untextured) and its palette row |
| `blend` | The blend mode |
| `double_sided`, `cull_cw` | No back-face test, or which winding is the front |
| `mask` | The GPU's mask bit: set and checked |
| `zgroup` | A dancer's or a companion's face, for the dancers' depth buffer |

Three initialisers build the 2D sprites: `bust_poly_quad` (four corners, opaque, colour 0x80, depth 0), `bust_poly_window` (the texture, the row and a texel window; a reversed u mirrors) and `bust_poly_flat` (one colour and one depth on every corner).

### Blend modes and the mask bit

The blend modes are the console GPU's four semi-transparency rates beside opaque:

| `bust_blend` | Result | The GPU's ABR |
|---|---|---|
| `BUST_BLEND_OPAQUE` | F | none |
| `BUST_BLEND_AVG` | 0.5 B + 0.5 F | 0 |
| `BUST_BLEND_ADDITIVE` | B + F | 1 |
| `BUST_BLEND_SUBTRACTIVE` | B - F | 2 |
| `BUST_BLEND_QUARTER` | B + F / 4 | 3 |

On a textured polygon only the texels with the STP bit set blend; the others are written opaque. An untextured polygon blends everywhere. A mesh face takes its mode from its record's ABR field.

A polygon with `mask` set skips every pixel that a masked polygon has already drawn this frame and marks the pixels it draws (the console's `SetDrawMask(1, 1)`): the shadows' pieces overlap and still darken the floor once. The GPU back ends keep the mask in the stencil.

### What a submission goes through

`bust_gfx_submit` applies the console GPU's rules before a polygon enters the frame's list, so every back end sees the same list:

1. **The size limit.** A polygon whose corners are more than 1023 units apart across or 511 down is dropped, as the console's GPU drops it. The original has no near-plane clip, and this rule is what removes the polygons that straddle the camera under the integer projection ([Rendering.md](../../.claude/docs/Rendering.md), "The depth and the ordering").
2. **The back-face test** (`bust_gfx_culled`), on the corners' winding in framebuffer pixels. Mesh faces all use one winding, as the original's packers test the sign of NCLIP the same way on every mesh; a double-sided polygon is never culled. The winding is the sign of the polygon's area summed in double precision. A sum in single precision decides it wherever that sum is larger than its own rounding error can be, and only a face seen nearly edge on goes through the doubles, which a processor without a double-precision unit computes in software.
3. **The draw group's box.** The caller tags what it submits with a group (`bust_gfx_set_group`: the stage, the floor, each shadow, each dancer and companion, the effects, the HUD), and each polygon widens its group's screen box. The automation's `state().draw` and the `BUST_POLY_DUMP` file read them ([testing](testing.md)).
4. **The off-screen test** (`bust_gfx_offscreen`). A polygon with every corner past one edge of the drawing space covers no pixel and is dropped, except one that shows the last frame, which keeps that frame coming.
5. **The key.** The polygon's sort key is its `sort_depth` when set, otherwise the mean of its corners' depths. The key is inverted so that a larger key is nearer.

A caller that has run the back-face test itself uses `bust_gfx_submit_front`, and the scene tests a mesh face for both culls before it lights it, so a dropped face costs no light pass.

### The sort and the depth modes

`bust_gfx_set_depth_mode` picks how depth resolves:

| Mode | Setting | What happens |
|---|---|---|
| `BUST_DEPTH_SORT` | DEPTH: SORTED | The original's painter's order: the list is sorted far to near and drawn in that order, the nearest painted last |
| `BUST_DEPTH_DANCERS` | DEPTH: REFINED, under the original's projection or in the software rasteriser | The sort, plus a depth buffer among the dancers' own faces (`zgroup`): a dancer's fragment is drawn when nearer than the dancer's fragment under it; every other polygon passes and puts its pixels back to the far plane, so against the stage, the floor, the shadows and the effects the sort's order stands |
| `BUST_DEPTH_SCENE` | DEPTH: REFINED, under the float projection on a GPU renderer | The sort, plus a depth test among every mesh face, the stage's included: a face is drawn where it is not behind what the faces painted before it left, and each face is a small step nearer than the one before it, so faces on one plane are painted in the sort's order. Opaque faces write the depth. Every other polygon (floor, shadows, effects, sprites, 2D) is painted in its place untested |
| `BUST_DEPTH_BUFFER` | `--depth buffer`, debugging only | A depth buffer over the whole scene: the opaque polygons in submission order, then the semi-transparent ones far to near, tested without writing the depth, then the 2D parts untested in the sort's order |

The sort is a stable radix sort on the keys: polygons of equal key keep their submission order. The scene relies on this to reproduce the console's ties ("Depth and ordering" below).

REFINED also applies a stage's layers: a stage's data can name a node that is painted under the other nodes of its object (`[layer]`, `under` and `over`). The faces of the `over` nodes that the sort would paint before the `under` node are painted straight after it, in the order the sort gave them, and the `under` node keeps its place against the rest of the scene. One stage uses it, for two bins whose dark inside the original's sort paints over their front from above.

REFINED exists because the original buckets a face on two of its corners, which lets a dancer's own limbs cross in the wrong order for a moment, a large ground face cover what stands on its far half, and the parts of one stage object cover each other ([Rendering.md](../../.claude/docs/Rendering.md), "Layers"); the whole-scene buffer is not offered because the stages layer coplanar faces whose look depends on the painting order ([SETTINGS.md](../../.claude/docs/engine/SETTINGS.md), "DEPTH: REFINED").

### The flat layer and the screen layer

The picture's 2D parts can be drawn at the output's resolution whatever the 3D frame's is. The app gives the layer's size each pass (`bust_gfx_set_flat_layer`: the picture's rectangle on the window, in pixels) and brackets the 2D parts with `bust_gfx_flat_begin` and `bust_gfx_flat_end`: a battle's HUD, what it draws over the scene (the pause, the prompts, practice's panels, the help), what closes a frame (notices, dialogs), and the whole of a 2D screen (the title, the menus, the selects, the loading page, the credits). Between the brackets the polygons and rectangles go to the layer, still in the drawing space and in the sort's order among themselves, and the back end draws them after the 3D picture at the window's own pixels.

- **OpenGL and Vulkan** draw the layer in the present, after the frame is scaled into the window; a semi-transparent piece blends with the picture under it.
- **The software rasteriser** stretches the finished frame by whole pixels into a buffer of the layer's size and rasterises the layer over it there (at most 720 lines tall; a taller picture is drawn at a whole fraction of its height).
- **A read-back** (a shot, a still) and a polygon that shows the last frame get the layer drawn into the frame as well, so they see the whole picture.

The layer is on under every graphics type but the PS1 ones, and off with the console's colour (the 15-bit colour and the dither belong to the frame's pixels) and when the frame already has the window's size. The disc's art keeps its own texels in the layer; what the engine rasterises itself (the open fonts' text, the pad icons) is made at the layer's pixels (`bust_gfx_unit_pixels`).

The screen layer (`bust_gfx_screen_begin`, OpenGL and Vulkan only) is the touch buttons': drawn after the picture is presented, straight into the window at its pixels, untouched by the render resolution, the aspect, the fit, the console's colour and the filter.

## The back ends

All three take the same primitive list after the sort and the culls, and draw the same picture: the GPU back ends differ from the software rasteriser only on single pixels along polygon edges, where the rasterisers break ties differently.

| | Software | OpenGL | Vulkan |
|---|---|---|---|
| Needs | nothing | OpenGL 3.3 core, OpenGL ES 3.0 or OpenGL ES 2.0 | Vulkan 1.3 (dynamic rendering, dynamic depth and stencil state, demote to helper invocation) |
| Render resolution | 1X or 2X | up to 8X, or the window's size | up to 8X, or the window's size |
| Indexed textures | the palette expanded per texture, looked up per texel | an atlas: index planes in one 8-bit integer texture, palette rows in one RGBA texture, looked up in the fragment shader | the same atlas design |
| Shader effects | no | 3.3 and ES 3.0 | from SPIR-V builds |
| GPU meshes | no | 3.3 and ES 3.0 | yes |
| Built | always | always | by default; `make VULKAN=0` leaves it out |

**The software rasteriser** (`gfx.c`) is the reference and the headless path. It walks each triangle's rows with integer edge functions on a 1/16-pixel grid, interpolates the texture and the Gouraud colour affinely (or perspective-correct for a polygon with `vz`), fetches texels nearest, and blends into a 0xAARRGGBB framebuffer. The frame is cut into bands of rows that a pool of threads takes in turn; each band draws the whole list in order clipped to its rows, so the output is bit-identical at any thread count. The pool has one thread per 512 x 256 pixels of the frame, at most the machine's processors; `BUST_RASTER_THREADS` forces a count. Flat-coloured screen sprites whose texels step one per pixel take a faster row walk.

**The OpenGL back end** (`gfx_gl.c`) receives the polygons in framebuffer pixels and draws them into an off-screen target of the framebuffer's size, which the present scales into the window. A batch is one texture and one blend; the atlas lets a frame's opaque polygons draw in a few batches. A semi-transparent textured batch draws in two passes (the STP-clear texels opaque, then the STP-set ones blended). The scene's fragment shader comes in four variants (palette or direct texture, with or without the console's colour) so no pixel pays for a branch it does not take. The context is OpenGL 3.3 core where the driver has it, else ES 3.0, else ES 2.0 (`BUST_GLES=1` or `2` puts an ES kind first). ES 2.0 runs a second set of float-only shaders and has neither shader effects nor GPU meshes.

**The lite pipeline.** The ES 2.0 shaders need high-precision floats in the fragment shader, which OpenGL ES 2.0 does not require of a GPU. Where a GPU has only the medium precision (a 16-bit float in practice), the OpenGL back end draws through the lite pipeline (`BUST_GL_LITE=1` forces it on any ES 2.0 context). It keeps no atlas and no palette on the GPU. Each indexed texture is held resolved, one texture of 16-bit texels for each palette row a frame draws it under, made when first drawn and updated from the engine's own copy when its texels or that row change. The fragment shader reads one texel at a coordinate the vertex shader prepared and does only arithmetic that 11 bits hold exactly, so the picture is the ES 2.0 path's except for a level of shading on some pixels. Texture upscaling is not applied there, and the GPU counts as a weak one, so the settings offer only OFF and AUTO for it. A batch is one texture under one palette row, which alone would take hundreds of draw calls a frame, so where the GPU allows it the pipeline also keeps a store: one texture of the views' texels, from which a frame's unblended polygons, the untextured ones included, are drawn in one batch. The store asks more of a texture coordinate than a 16-bit float holds, so the back end measures at start how wide a texture the GPU's interpolated coordinates place a texel in, and keeps the store only where that is 1024 texels or more (`BUST_GL_LITE_STORE=0` leaves it out). With the store a pixel whose centre lies exactly on the edge of two texels can take either of them. The details and the measurements are in [ARCHITECTURE.md](../../.claude/docs/engine/ARCHITECTURE.md) "The OpenGL back end".

**The fixed-function pipeline** (`gfx/ff.h`) is for a graphics chip that has no shaders. It is not a fourth back end of the table above: the software path does everything up to the pixels (projection, lighting, clipping, the sort), and the layer turns the sorted polygons into runs of faces (triangles and quads) under a state such a chip can set, handed to a small driver for the chip. A driver is a table of functions and capabilities: it takes the textures as they change, begins a frame (its size, its place on the chip's screen, the console's colour and dither), draws the runs, shows the frame, and can take a picture made outside the renderer (a still, a movie's frame) to show in a frame's place, without touching the frame. A texture larger than the chip can draw from is left out by the layer. The application asks one function for the machine's own chip and names none itself (`app/chip.c`), so a new chip is a driver file in its machine's port. A run has one texture and palette row, one of the console's blends and the kinds of texel it draws. A semi-transparent polygon over a texture that has both painted and blended texels becomes two runs, since a chip tests one condition a pass. The mapping is affine, the order is the painter's, and the 2D parts are drawn in the frame. The meshes (the stage, the dancers, the floor) take a shorter way than the other polygons: the renderer keeps each mesh's distinct points and shades, transforms every point once a frame with the console's integer arithmetic, drops the back faces before the sort, and lights a shade only when a drawn face uses it. A mesh's corners stay the integers the console's transform gives, up to the driver: the layer carries them as whole pixels of the drawing space with that space's scale, and a driver that takes such runs places each corner its own way (a driver that does not is given ordinary corners). The corners of a mesh's drawn faces are given to the layer once, before the sort. A driver that can keep them writes each one once, in its chip's own form and where the chip reads it, and a face in the sorted order is then the place of its corners; for a driver that cannot, the layer keeps them and gives the same faces as runs. A driver whose chip draws from floats hands out that memory, and the transform writes the corners there itself. The faces of a frame are of a few materials that take turns in the sorted order, so a state is made ready once (resolved by the layer, looked up by the driver) and the runs under it name it by a number until a texture or a palette changes. The result is the same picture, to the pixel, as the scene's own pass, at a fraction of its processor time. A driver whose screen has a fixed rate counts its blanks, and with VSYNC on the loop is paced by them in place of its own deadlines: a pass is a whole number of blanks, and a picture goes up that many blanks a pass after the last one at the soonest, so a picture drawn every other pass stays two blanks long whatever part of them its work takes. A driver with a frame buffer to spare puts a finished frame up at its blank by itself and the loop does not wait for it: a pass that runs over its blanks then costs one late picture, and the pictures after it have a blank to spare. What such a driver does with its screen is the layer's own unit (`gfx/ff_screen.h`), which a driver gives its screen's calls: the finished frames on their way up, the buffer the next frame is drawn in, and the wait for a blank, which returns at the first one to begin since the count was last read; a wait that passes over a blank makes the queued picture late with no pass run over. A corner's place on the screen, on the rasteriser's own steps, is the layer's too (`gfx/ff_place.h`). A reference driver draws the runs with the software rasteriser, which gives the software renderer's picture pixel for pixel and is how the layer is tested without a chip (`BUST_FF=1`). The PSP's graphics chip has the first real driver (`ports/psp/src/gu.c`, `platforms.md`). Details: `.claude/docs/engine/ARCHITECTURE.md` "The fixed-function pipeline".

**The GPU.** Vulkan picks its device itself: a discrete GPU first, then an integrated one (`BUST_VK_DEVICE` names another). An OpenGL window would get the system's default GPU, so before the first one the engine asks the Vulkan loader for the same pick and names it to the OpenGL driver (`.claude/docs/engine/VULKAN.md`); both renderers then draw on the same GPU. The start prints the renderer and its GPU.

**The Vulkan back end** (`gfx_vk.c`) follows the OpenGL back end's contract item for item: the same atlas, batches, two STP passes, mask bit, depth modes and colour modes. It links nothing: every function comes through the loader's `vkGetInstanceProcAddr`. A frame is recorded at `bust_vk_end` and waited for at the next use of its buffers, so the next frame is built while it draws. The meshes' pipelines are made on a thread during a round's loading page (`bust_gfx_load_begin`, `bust_gfx_load_done`), and the page does not close before they are ready. The back end's own details (the present, the rotated surfaces of phones, the validation layer) are in [VULKAN.md](../../.claude/docs/engine/VULKAN.md).

**The painter's order through the depth buffer.** Under DEPTH: SORTED with the original's projection, Vulkan (and OpenGL ES 3.0, or any OpenGL but ES 2.0 with `BUST_GL_ORDER=1`) draws the sorted list another way with the same pixels: each polygon's depth is its place in the order, and the polygons go to three lists by the kinds of texel they span (`texels.c`). The solid ones (no transparent texel) are drawn first by a shader that cannot discard, then the ones with transparent texels, both nearest first, then the blended ones in the painter's order against that depth. A tile-based GPU then shades each pixel's visible layer alone. Under Vulkan the untextured polygons are drawn by pipelines that read no texture: the palette pipelines read a neutral texel for them, and on such a GPU each read is a pass of its texture unit over the polygon. `BUST_VK_ORDER=0` keeps Vulkan on the painter's draws.

**The texel's wrap, only where a polygon needs it.** The scene's fragment shader wraps each texel into its texture, and few polygons ever leave theirs. Each index plane in the atlas has a ring of one texel around it that holds what the wrap would read there (the far edge's texel before an edge, the near edge's after it). Under Vulkan a polygon whose corners lie inside its texture is drawn by a pipeline without the wrap and reads the same texels; a polygon that leaves its texture, a direct texture and a filtered plane keep the wrap. These pipelines are made on a thread while the wrapping ones draw, so a load is no longer ([VULKAN.md](../../.claude/docs/engine/VULKAN.md) "A polygon inside its texture is drawn without the texel's wrap").

**One read a texel where the GPU is weak.** A palette texel takes two reads: the index from the atlas, then its colour from the palette. On a GPU the engine counts as weak (a tile-based phone or handheld GPU without the speed for the filters) the Vulkan back end keeps a second image, the store, with the colours themselves: for each texture and palette row the scene draws, the rectangle of texels its polygons span, resolved by a small pass in the frame's own commands. A polygon whose corners lie inside its texture then reads one texel from the store; the others, and every polygon until its rectangle is there, read the atlas as before, with the same pixels. Texels written into a texture are resolved again in the same frame, the written rectangle alone, and so is the whole rectangle of a palette row that changes, so animated art stays in the store. The image starts at 1024 x 512 texels (2 MB) and is made anew, larger, when the rectangles ask for more ([VULKAN.md](../../.claude/docs/engine/VULKAN.md) "A polygon inside its texture reads its texels resolved").

**A 16-bit frame.** COLOUR DEPTH: 16-BIT, under Vulkan, draws the scene into an image of 5, 6 and 5 bits a colour in place of 8 each. The shaders are the same: the GPU stores each colour at a level beside it, undithered, so a smooth shade shows bands the 24-bit frame does not. The frame is half the bytes to store at its end and to read at the present, which is what a tile-based GPU pays for when it draws more pixels than its screen has. A shader effect marks the scene in the frame's alpha, which such an image lacks, so the frame is the 24-bit one while an effect is on. No graphics type sets it ([VULKAN.md](../../.claude/docs/engine/VULKAN.md) "How it runs").

**The scene's depth, the tested faces first.** Under DEPTH: REFINED with the float projection (ENHANCED) the mesh faces are depth-tested among themselves and everything else is painted in the sort's order. Vulkan draws such a frame in two steps with the same pixels: first the tested faces' opaque texels by their own depth, each writing into the stencil the number of the run of painted polygons it followed in the sorted list (its wave); then every other polygon in the painter's order, each drawn only where the stencil's wave is under its own, that is over the faces painted before it and under those painted after. The faces that span no transparent texel go through the shader that cannot discard, so a tile-based GPU shades them once and nothing under them. On a PowerVR handheld this took a battle at 2560 x 1440 from 47 to 60 frames a second ([VULKAN.md](../../.claude/docs/engine/VULKAN.md) "The scene's depth, the tested faces first"). OpenGL paints such a frame in order.

**Choosing a back end.** SYSTEM > RENDERER picks SOFTWARE, OPENGL or VULKAN; the switch happens while running (`main.c` `switch_renderer`), and every texture the renderer keeps in memory is replayed into the new back end. Where Vulkan does not start the run goes on with OpenGL, and where OpenGL does not start either, with the software rasteriser; the setting follows what runs. ENHANCED measures OpenGL against Vulkan on a fixed battle frame at the frame's size once per machine, driver and window size, and draws with the faster ([SETTINGS.md](../../.claude/docs/engine/SETTINGS.md), "The renderer benchmark"). The platforms' defaults are in [platforms](platforms.md).

## A frame

A battle's frame (`main.c` `draw_battle_scene`, then `battle_overlays`) is submitted in this order; the sort then interleaves the 3D parts by depth.

```
bust_gfx_begin(clear colour of the stage's score tier)
  bust_scene_render                    the 3D scene (bust_gfx_set_scene on)
    panorama                           screen-space band, farthest depths
    stage mesh                         posed, lit by light 0, fogged
    floor                              tile grid, far layer (STRI: sorted)
    stage scripts' sets                retained objects, before / after phase
    shadows                            per dancer and companion
    dancers, then companions           posed, lit by lights 1 and 2, props
  attacks                              each side's attack effect quads
  stage scripts' late sets             retained objects, late phase
  [flat layer] HUD art and text
  dancers' effects                     sparks and rings
  [flat layer] pause, prompts, practice panels, help, dialogs
  finale skip fade                     full-screen subtractive quad
bust_gfx_end                           sort, cull, draw
present                                scale into the window, flat layer, screen layer
```

The other screens are simpler: a 2D screen is one flat-layer bracket after `bust_gfx_begin`; the Dance View and practice's level select draw the scene and then their menu in the layer.

### The clear colour and the sky

The frame clears to the stage's background colour, which steps or fades through three colours as the human player's score tier changes (`[module] clear_fade` or `clear_tier`, [STAGES.md](../../.claude/docs/engine/STAGES.md)).

Seven stages draw a horizon panorama (`emit_panorama`, `model/panorama.c`): a band of screen-space quads whose basis comes from the camera matrix (the view matrix without its x stretch), three far points projected through the overlay projection, the band scrolling sideways with the camera's yaw. The band repeats in halves that alternate an A and a B content, and the content is the stage script's panorama lists. Each layer goes to the farthest depths (0xfffe for the far band, one nearer for the near band), and within a band the quads go out last first, as the overlay links them into one ordering-table bin, strip by strip across the halves so that a strip scrolled into the next half lies under that half's nearer strips. The construction is in [overlay_stages.md](../../.claude/docs/decomp/overlay_stages.md) ("The horizon panorama"); the other five stages have their backdrops in their meshes ([Rendering.md](../../.claude/docs/Rendering.md), "The sky").

### The stage mesh

The stage's nodes carry their own world matrices. Under the original's projection the rest nodes are composed in the original's integers (`bust_scene.gte_chain`: `CompMatrix` of the integer view and each node's integer world, `model.c` `compute_world`), which keeps the original's matrix words and so its seams; under the float projection the chain is float ([Rendering.md](../../.claude/docs/Rendering.md), "The stage's integer matrix chain"). The stage scripts' poses are applied over the rest (`bust_scene.pose_ops`: hinges, children re-parented under a posed node, subtrees moved by a matrix, spins, set and world matrices, turns about y, hidden nodes); a hinge about x on a rest node is rebuilt in the original's integers, as the overlays rebuild it (`bust_mesh_gte_hinge_x`). A stage of its own made from a `.glb` plays its own animation into the nodes' worlds (`bust_scene.stage_world`).

The faces are lit by the stage's light 0 and fogged by depth ("Lighting" below), then emitted as mesh faces ("The mesh pass").

### The floor

The floor is not on the disc: each overlay builds a grid of textured quads on the y = 0 plane, world-fixed, and the engine draws the same grid from the extracted tables (`emit_floor`, `model/floor_tiles.c`, the stage's `[floor]` and `[floor_tiles]`). Every tile is one flat colour, light 0's NCDS colour of the floor's base colour. The tiles are ordered by a per-tile word the overlay sets when it builds the floor: a tile goes to the floor's far layer at depth `0xfff0 - 16 x word`, so the tiles draw far bin first, behind every face and over the panorama. A tile is drawn under the overlay's own tests: one tested corner's raw depth inside the drawer's window (`(SZ >> 2) - 0x60 < 0x1000`), and not all four corners off one side of the screen. Most stages skip the whole floor while the camera's eye is below y = 0 ([Rendering.md](../../.claude/docs/Rendering.md), "The floor is not drawn while the camera is below it").

The tiles go to the far layer (depth 0xfff0), behind everything but the sky. STRI's floor is the exception: each tile sorts at its own bin, `(SZ >> 2) + floor_sort` converted to depth units, among the stage's faces ([Rendering.md](../../.claude/docs/Rendering.md), "STRI's floor is depth-sorted"). The grid's corners are projected once a draw and shared by the four tiles around each, and a quad's corners go in the order 1, 3, 2, 0 so that the renderer's fan cuts it on the console's diagonal.

Under the original's projection and the sorted depth, with the GPU meshes on, the floor is a GPU mesh too (`floor_gpu`): a face a tile under one node, the view; a frame gives the tiles' colour, the palette rows that changed and each drawn tile's sort depth, and the depth test of a tile stays on the CPU.

### The shadows

Each dancer's planar shadow (`emit_shadows`) follows the original's `shadow_draw`: the dancer's type-4 shadow pieces, each placed under the body node its shadow list names, flattened onto y = 0 along row 0 of that dancer's own light direction (`x' = x - (p.x / p.y) y`, `z' = z - (p.z / p.y) y`), projected like any vertex, front faces only, as flat 0x30 grey in the subtractive mode with the mask bit, at depth 0xffe0 (after the floor, before everything else). No shadow is drawn while the camera's eye is at or below the floor or the light's y is not positive; STRI's stage draws none, ROBO's only the special dancer's ([Rendering.md](../../.claude/docs/Rendering.md), "The planar shadow (`shadow_draw`)"). A glTF dancer's shadow is its own marked faces, or its whole body, flattened the same way.

### The dancers and their companions

A dancer is drawn under its placement (position, yaw and the character's uniform scale; the console's x stretch and y flip are in the view matrix). Its nodes take the pose of the clip at the drawn time, the root motion and the rig's commands; the second root's chain and the default parts that an alternate hand replaces are hidden. Each node gets its light matrix from the dancer's light ("Lighting"), and the faces go through the mesh pass with `zgroup` set. A held prop is drawn after the body with the body's texture, unlit. Both dancers are drawn before either companion.

### The attacks, the late sets and the effects

The attacks are each side's attack effect (`bust_setup_draw_attacks`): screen quads that the effect's retained sets make through the scene's projection ("The scripts' retained sets"). They are submitted after the scene and sort among it by depth. Between ticks the quads are walked from this frame's place to the look-ahead copy's.

The stage scripts' late sets (`late = true`) come after the attacks. The dancers' sparks and rings (`hud_art.c`) are submitted with the overlays but belong to the frame, not to the flat layer, so they sort with the scene and take the render resolution.

## Depth and ordering

The console has no depth buffer: the GTE gives each vertex a 16-bit depth `SZ` (larger is farther), the packers link each polygon into a 4096-bin ordering table at a bucket made from two of its corners' depths, and the GPU walks the table from the far end. The engine keeps the same numbers ([Rendering.md](../../.claude/docs/Rendering.md), "The depth and the ordering"):

- **Depth units.** A projected vertex carries `sz` (the raw `SZ`) and `depth = SZ x 0x155 >> 12`, the GTE's depth scale. The renderer's keys are in depth units.
- **A mesh face's bucket.** A face sorts on the bucket of its packer's two corners, `(SZa + SZc) >> 3` of the raw depths: a triangle on its record's index bytes 1 and 2, a quad on bytes 1 and 3. The bucket goes to `sort_depth` as `bucket x 4 x 0x155 / 4096`. A mean of every corner would put a large roof triangle in front of a hand just above it ([Rendering.md](../../.claude/docs/Rendering.md), "The OT bucket and its ties").
- **Ties.** The packers link each packet at its bin's head, so a bin draws its packets in the reverse of their linking. The scene emits each mesh's faces last first and the sort is stable, which gives the same order. A composite pair (a gouraud underlay and its textured decal) stays underlay then decal; a dancer's decal sits one bucket nearer than its underlay.
- **Other polygons** sort on the mean of their corners' depths. An overlay's "n bins nearer" is `n / 3` depth units (`OT_NEARER`), since one bin is three depth units. The executable links a mesh's faces `0x60` slots below their bucket and its sprites `0x60` slots below their depth in the table an overlay gives them; the engine leaves that base out of the faces, so a script's set, which names its slot as the executable's code does (`bins`), is drawn `bins - 0x60` slots nearer than a face of the same depth ([Rendering.md](../../.claude/docs/Rendering.md), "The faces' base and a sprite's slot").

The fixed layers, farthest first:

| Depth | What |
|---|---|
| 0xfffe, 0xfffd | The panorama's far and near band |
| 0xfff0 | The floor (STRI: its tiles' bins); a stage of its own's `floor = true` faces |
| 0xffe0 | The shadows |
| projected | The stage, the dancers, the scripts' sets, the attacks, the effects |
| 0 | The 2D sprites, unless they give a depth |

Under a depth buffer the projection's depth is resolved per pixel instead. In a frame that draws GPU mesh faces the buffer holds `0.5 (1 - near / distance)` for the meshes and the polygons alike, and the fixed layers' depths go linearly into the buffer's other half, so the floor and the shadows stay behind every mesh (`gfx.h` `bust_gfx_mesh_depth`).

## The projection

A projection (`bust_projection`, `app/projection.h`) maps a vertex under its world matrix (the view and the placement already composed in) to a screen position in the drawing space, a depth and a raw `SZ`, and reports whether the vertex is behind the camera and whether it would set the GTE's error flag. The scene holds two: one for the meshes, the shadows and the scripts, and one for the overlay's environment (the panorama).

| Implementation | Setting | What it does |
|---|---|---|
| `bust_projection_original` | VERTEX PRECISION: PS1 (WOBBLE) | The GTE's transform in integers: the matrix product with the rotation as s16 (4096 = 1.0), the UNR reciprocal divide (`bust_gte_div`), IR1 and IR2 saturated to s16, the screen position saturated to [-1024, 1023]. Every vertex lands on a whole unit; a vertex behind the camera is flung out by the saturation |
| `bust_projection_overlay` | with the above | The same arithmetic for the overlays' own geometry path, SZ held at 1 or more |
| `bust_projection_enhanced`, `_enhanced_overlay` | VERTEX PRECISION: PRECISE | The same transform in floats, without saturation: positions keep their sub-pixel part, and each vertex's distance goes to `vz` for perspective-correct texturing. Polygons are cut at the near plane (z = 192, half the default H) before projecting (`app/clip.c`), since without the saturation a vertex behind the camera has no position |
| `bust_projection_perspective` | `--projection perspective` | A plain perspective divide with a fixed field of view; no assumption about the original's arithmetic |

The screen origin is (256, 128) and the projection distance H is the camera director's `gte_h`: 384 by default, and the current camera-path section's value while a section sets one (the `h` field of `bust_projection`, set each frame from `camdir_publish`). The constants and their evidence are in [Rendering.md](../../.claude/docs/Rendering.md) ("The GTE projection", "The camera path").

The view matrix is the camera's look-at with the console's x stretch on its first row: 6150 / 4096 on PAL, 6554 / 4096 on NTSC-U, whose 240 lines are brought into the 256-line frame by a 16/15 scale on y. Under the original's projection the camera builds the view in the original's integers (libgte's `RotMatrix`, the roll, `ApplyMatrixLV`), word for word with the real game's ([Rendering.md](../../.claude/docs/Rendering.md), "The builder in integers"); under the float projections it stays float.

### The frame's size and the x shift

The framebuffer and the drawing space follow the render resolution and the render aspect (`settings.c` `recompute_framebuffer`, `app/view.c`):

- **4:3** draws the console's shape, 512k x 256k pixels, anamorphic. RENDER RESOLUTION 1X is the console's own 512 x 256; MATCH takes the smallest k whose height reaches the window's.
- **Widescreen** draws square pixels at the window's shape: 256k lines tall at a multiple, or the window's own size under MATCH.

The drawing space is always 256 units tall and `view_w = picture_aspect x 384` units wide (the picture's aspect is the framebuffer's width over its height for square pixels, 4/3 for the console's shape). A wider picture shows more of the world to the sides at the same height, and the projection adds `x_shift = (view_w - 512) / 2` to every x so the 4:3 picture's centre stays in the middle. The shift is added after the saturation clamp, which stays the console's own.

| Framebuffer | Drawing space | x shift |
|---|---|---|
| 512 x 256 | 512 x 256 | 0 |
| 1440 x 1080 (4:3) | 512 x 256 | 0 |
| 1920 x 1080 (16:9) | 683 x 256 | 85 |
| 2560 x 1080 (21:9) | 910 x 256 | 199 |
| 1280 x 1024 (5:4) | 512 x 273 | 0 (y shift 8) |

A picture narrower than 4:3 keeps the 512 units and grows in height instead, the console's 256 lines centred in it. Both projections take the same shift, so the floor and the sky stay registered with the meshes. A resolution change resizes the framebuffer and rebuilds the projections between two frames (`main.c` `apply_view`).

## Lighting

The original lights every mesh corner in the GTE at run time, and the engine runs the same arithmetic on the CPU or in the GPU mesh shader (`model/light.[ch]`; [Rendering.md](../../.claude/docs/Rendering.md), "The light pass").

- **Three lights.** Light 0 lights the stage's lit faces and the floor; lights 1 and 2 light player 1 and player 2 and give each its shadow's direction. A light is a direction matrix, a colour matrix and a back (ambient) colour. The stage's `[lights]` set them, and `bust_light_anim` animates them as the original's `light_anim_update` does, with the overlays' retargets on score-tier changes extracted into `light_retargets` ([STAGES.md](../../.claude/docs/engine/STAGES.md), "States: the score tiers and the lights").
- **Per node.** A node's light matrix is the light's direction matrix times the node's composed rotation (`bust_actor_node_lights` for a dancer; the stage's from each node's world with its columns normalised). A corner is lit by the light matrix of the node that owns its normal record, so a face at a seam takes its neighbour's lit colour, as the original's light pass does.
- **The arithmetic.** NCDS: `ir = clamp(LLM . n >> 12, 0, 0x7fff)`, `c = clamp((BK x 16 x 4096 + LCM . ir) >> 12, 0, 0x7fff)`, `rgb = clamp(base x c >> 12, 0, 255)`. A shiny record squares its light term as many times as its colour word's top byte says, a narrowing highlight ([Rendering.md](../../.claude/docs/Rendering.md), "Shiny normal records").
- **The depth fog.** The original's NCDT uses the IR0 that the node's vertex transform left, the depth cue of the node's last vertex, for the whole node, toward a black far colour: fully lit up to depth 12288, black from 16384 (`node_fog`, `BUST_FOG_DQA` and `BUST_FOG_DQB`). Unlit faces are not fogged ([Rendering.md](../../.claude/docs/Rendering.md), "The stage light pass and the depth fog"). DEPTH FOG turns it off.
- **Unlit faces.** The flat-textured slots carry a literal colour and are never lit; a prop is drawn unlit.

LIGHTING picks the model:

| LIGHTING | Model |
|---|---|
| ORIGINAL | The GTE's NCDS as above |
| SOFT | The same lights and records with a wrapped term (`((d + 1) / 2)^2`, half Lambert): a side turned from a light keeps some of it. A term past 1.0 (the shiny records) and a light of negative colour keep the original's term, so no lit channel is darker than the original's ([SHADERS.md](../../.claude/docs/engine/SHADERS.md), "Light models") |
| OFF | Every corner at its record's base colour |

## Graphics settings

The graphics types (presets) set the rows below together; CUSTOM keeps any combination. The player's view of the rows is in [running](running.md) ("The graphics types"); the rows' rules are in [SETTINGS.md](../../.claude/docs/engine/SETTINGS.md).

| Row | Engine state | PS1 (ORIGINAL) | PERFORMANCE | ENHANCED |
|---|---|---|---|---|
| RENDERER | the back end attached | OpenGL | OpenGL | OpenGL or Vulkan, measured |
| RENDER RESOLUTION | the framebuffer's size | 1X | MATCH | MATCH |
| RENDER ASPECT | 4:3 or the window's shape | 4:3 | 4:3 | widescreen |
| COLOUR DEPTH | `bust_gfx_set_ps1_colour`, `bust_gfx_set_frame16` | 15-bit | 15-bit | 24-bit |
| DITHERING | `bust_gfx_set_dither` | on | off | off |
| UPSCALE FILTER | the present's filter | nearest | nearest | nearest |
| VERTEX PRECISION | the projection | integer | integer | float |
| TEXTURE CORRECTION | `bust_scene.persp_texture` | affine | affine | perspective |
| DEPTH | `bust_gfx_set_depth_mode` | sorted | sorted | refined |
| LIGHTING | `bust_scene.light_model`, `light_enabled` | original | original | soft |
| DEPTH FOG | `bust_scene.fog_enabled` | original | original | off |
| (motion) | drawing between ticks, GPU meshes | off | on | on |

- **Colour depth.** The console's colour reduces every fragment to 5 bits a channel (expanded back by bit replication), after the GPU's 4 x 4 ordered dither for the shaded polygons (textured, or with corner colours that differ); a flat untextured polygon is not dithered. The dither is keyed to the framebuffer's pixel, so it is the console's pattern at 512 x 256. DITHERING off truncates each channel to 5 bits. A graphics type gives the row its value (on under the PS1 types, off otherwise; CUSTOM keeps it) without locking it.
- **Texture upscaling** (TEXTURE UPSCALING: OFF, AUTO, 2X, 3X, 4X, a row of its own that the graphics types set, AUTO with ENHANCED and OFF with the others, off on a fresh file, applied at once; `bust_gfx_set_upscale`, the GPU back ends only). The 3D scene's indexed textures (the stage's, the dancers', their effects'; `bust_texture.scene` holds which) are held in the atlas at that many times their size. The 2D layer's lettering (the fonts, the HUD's sheet, the menus' sheets; `bust_gfx_lettering`) is scaled as well under FONT SMOOTHING (a row of its own, off on a fresh file: ON, OFF, or AUTO, which follows this setting but leaves the lettering as it is in a round on a weak GPU), by CONTOUR and at the scale the 2D parts' own pixels call for; its edges are blended with the picture under the layer by the share of each pixel they cover. The rest of the 2D art is drawn as it is. `src/gfx/upscale.c` makes the larger plane of palette indices: every new texel takes its texel's index or a neighbour's, so palette cycling, palette swaps and transparent texels behave as without it. The method, ADAPTIVE, treats each part of a texture by the kind of picture it holds, texel by texel: an edge between unlike colours is cut along its direction (the edge rules of the xBR family), like colours are run into one another by a filter in the fragment shader (shading, gradients and glows come out smooth, with no band given a contour), and detail the size of a texel is left uncut and run into what is around it: a speck among specks (the lights of a skyline, noise, small print) and the texels of a dither of two near colours. The class is each texel's own, so the shapes beside such detail are still cut. An edge the art drew smoothed, a texel or two of the mix of two flat colours between them, is drawn hard through those texels instead of as a soft halo, where the smoothing put it; a wider run (a glow, a soft shadow) stays shading. It compares colours under the palette rows each 4 x 4 cell of the texture is really drawn with, which it records from the draws, scales and filters the dancers' sheets by CONTOUR instead (its curved outlines suit their flat patches; a face or a hand swapped into a sheet goes up as it is and its cells are scaled again off the drawing thread), and treats texels written into the other textures while they are up (a stage's animation) as they are, so a write costs a copy. Under every method the planes are made on worker threads, never on the drawing thread, and a stage's written texels stay as they are: a texture goes up as a stand-in, and a round draws its first frame behind the loading page and waits there for the planes; once a texture's plane is up, a change scales only the cells it touched and the scaler's reach around them. A polygon is put on the opaque list or on the lists that test for transparent and semi-transparent texels by the kinds of the scaled plane's own texels, so a frame has as many draw calls with the setting as without. The engine holds five other methods for comparing, reached from the debug console alone (`upscale method`), which apply one rule to every texel: EDGE (the cuts alone), SCALE (the EPX rules), MMPX (EPX kept from thin lines), SMOOTH (EDGE's texels blended by a filter) and CONTOUR (each outline found along its own direction and drawn as a curve by a filter). The filters need Vulkan or desktop OpenGL; OpenGL ES draws the planes unfiltered, ADAPTIVE's as its cuts alone. So does a weak GPU, known by its driver's name, where the filter would take most of a frame; the row then offers OFF and AUTO alone and the help box says why. The scale and the filter's flag ride in the top bits of the texture's width, which the vertex shaders read. The texture's own plane stays in memory. At 4X a round's atlas takes 8 to 14 MB more. AUTO picks the scale from the 3D frame's shorter side (OFF under 720 lines, 2X under 1080, 3X under 1440, 4X above; at most 2X on a GPU whose textures stop at 4096 x 4096), decided as each round loads so that a resized window re-sends nothing mid-round. The evidence is in [SETTINGS.md](../../.claude/docs/engine/SETTINGS.md) "Texture upscaling".
- **Texture correction** needs the float projection's distances: it is perspective-correct only under PRECISE.
- **The filter.** The PS1 types draw a low-resolution frame that the present stretches to the window, nearest or linear; the other types draw at the window's resolution and present it nearest.
- **The PS1 types' motion.** A battle's picture changes once a game frame as on the console, nothing drawn between ticks, and the mesh pass stays on the CPU; under PS1 (ORIGINAL) the GRAPHICS rows are locked.

### Drawing between ticks

The game's state moves by whole ticks. Under every type but the PS1 ones a round is drawn at the draw's own time, the fraction of a tick past the last one (`bust_scene.draw_sub`), so every frame at a display's rate is a new picture. Only the drawing moves; the game's state, its cues and the oracles' numbers stay the ticks' ([ARCHITECTURE.md](../../.claude/docs/engine/ARCHITECTURE.md), "The frame rate"):

- the dancers' clips are sampled at the drawn time, their placement and the camera director's eye, target and roll glide between steps (a cut is shown at once);
- the stage nodes that a script posed are drawn between their last two poses (`bust_scene.smooth_props`, `bust_scene_stage_node_between`: each pose's rotation along its arc, its scale blended apart, a spawn not blended);
- the lights are drawn from the frame before's to this one's (`bust_scene_blend_lights`);
- the attacks and the dancers' effects are drawn between this frame's quads and a look-ahead copy's;
- the scripts' retained records moved on a tick are drawn between their two places.

The HUD, the palette cycles and the animated textures stay on the ticks.

## Shader effects

An effect is a Lua file with GLSL (`engine/scripts/shaders/<id>.lua`, or a mod's `shaders/`), picked under EXTRA > SHADERS ([SHADERS.md](../../.claude/docs/engine/SHADERS.md)); [Shaders](shaders.md) is the guide to writing one. One scene shader and one screen shader can be on together. An effect can name the SYSTEM settings it needs (`requires`): choosing it sets them, the SYSTEM page marks those rows with a star, and changing one of them turns the effect off with a notice ([SHADERS.md](../../.claude/docs/engine/SHADERS.md) "What an effect needs").

| Kind | Stage | Runs on |
|---|---|---|
| Scene shader | `vertex`: `void fx_vertex(inout vec3 shade, inout float light)` | Each corner of the 3D scene's polygons, in the polygons' and the meshes' vertex shaders: it may change the corner's Gouraud colour and its light, and hand the shade stage four values of its own (`fx_v`) |
| Scene shader | `shade`: `vec3 fx_shade(vec3 c, vec3 shade, vec3 texel)` | Each pixel of the 3D scene's polygons (what `bust_scene_render` submits under `bust_gfx_set_scene`: the sky, the stage, the floor, the scripts' sets, the shadows, the dancers), before the console's colour. `fx_part` says what the polygon is (the stage, the floor, a shadow, a dancer, a companion) and `fx_light` the strength of the light alone, apart from the base colour |
| Scene shader | `post`: `vec3 fx_post(vec2 uv)` | The 3D frame as it is put on the window, in place of the plain blit; `fx_scene` tells the scene's pixels apart and `fx_part` what each one shows, read from the frame's alpha; `fx_depth` the distance from the eye, read from the depth buffer under the REFINED depth (0 elsewhere). The flat layer is drawn after it |
| Scene shader | `outline`: widths by part, a colour, optional `vec4 fx_outline(vec4 line)` | Lines around the scene's parts, drawn with the parts' own faces: the GPU meshes' faces turned from the eye are drawn again, pushed out along each corner's outline normal by the line's width and filled with its colour, tested against the scene's depth as the faces are. No pass over the picture |
| Screen shader | `screen`: `vec3 fx_screen(vec2 uv)` | The whole picture: the frame and the flat layer composed at the window's resolution first. The touch buttons stay over it |

Every stage is compiled with the effects' library in front of its code (`engine/src/gfx/vk/fx_lib.glsl`: the parts by name, colour helpers, the relighting, the depth helpers and `fx_lines`, lines found in the picture), the same text for both back ends; the effect's own code starts at line 1 in error messages. The OpenGL back end compiles the stages into its own shaders at run time (3.3 or ES 3.0; not ES 2.0). Vulkan takes SPIR-V, which the engine's own compiler makes from the same GLSL when the effect is chosen (`gfx/shc.h`: GLSL to SPIR-V in C, no library; `gfx/vk_fx.c` puts a stage's code into the back end's own shader text and compiles the whole), with each parameter a specialisation constant of the pipelines. The debug console's `shaders reload` reads the files again and compiles the chosen effects anew. The software rasteriser runs no effect. A GPU mesh goes through the same fragment shaders, so a shade stage applies to it.

## The mesh pass and the GPU meshes

The mesh pass is each face of the stage, the dancers, the companions and their props: projected, culled, lit and submitted (`scene.c` `emit_mesh`, `emit_face`). It is most of a frame's CPU time when the CPU does it.

**On the CPU** (the PS1 types, the software rasteriser, OpenGL ES 2.0, and every case below that the GPU path excludes):

- A mesh's faces are decoded once per load into a face list (`model.c` `bust_mesh_faces`) and walked each frame, last first.
- A vertex record is projected once a pass and a shade record lit once a pass under the same node (thread-local caches); each node's matrix is turned into the projection's integers once (`bust_projection.matrix`, `project_im`).
- A face is tested for both culls before it is lit.
- A large mesh that one thread is measured slow at is cut into up to 16 contiguous pieces for the worker pool, and the pieces' polygons are submitted in order, so the list is the one a single thread makes (`BUST_MESH_THREADS` forces a count; not under the float projection, whose clipper keeps state between faces).

**On the GPU** (OpenGL 3.3, ES 3.0 and Vulkan, under every type but the PS1 ones; `BUST_GPU_MESH=0` or `1` forces it):

- **Upload once.** At a mesh's first draw its faces become records (`bust_mesh_rec`, 128 bytes a face): the face's four positions with their nodes, the four shade records and base colours, the four texels, the palette row, the texture's place in the atlas and each corner's outline normal (what an effect's outlines are pushed out along). A face is four vertices that carry nothing: the vertex shader reads the record of its vertex's number / 4, from a storage buffer under Vulkan and from an integer texture under OpenGL. One array holds every mesh of the round, written again only when a mesh loads, the back end changes, the atlas is repacked or a face's palette row is set.
- **A frame gives the nodes.** Per mesh, `bust_gfx_mesh_frame` hands over each node's matrix (in the projection's integers or as floats), its light matrix, its fog IR0 and whether it is hidden, plus the light's colour matrix and back colour and the light model: at most 336 nodes and 16 meshes a frame (`BUST_MESH_NODES_MAX`, `BUST_MESH_MAX`); a mesh past them goes through the CPU.
- **The vertex shader does the pass** (`gfx/vk/mesh.vert`, one source for both back ends). Under the original's projection it is the GTE's integer arithmetic, so every corner lands on the pixel `bust_projection_original` gives; under the float projection it places the corner in clip space with its distance as w and lets the GPU cut at the near plane (192). It runs the light pass (ORIGINAL or SOFT, with the fog), and each corner tests its whole face (the back face, the size limit, the dither rule), so a dropped face has every corner at one point outside the picture.
- **The sort is kept.** The CPU still makes each face's bucket from the two bucket vertices' `SZ` (`bust_projection_sz_im`, `_sz_view`) and submits the faces with `bust_gfx_mesh_faces`; the frame's sort orders mesh faces and polygons together, and a run of mesh faces in the sorted list goes to the back end in one call (`bust_gpu_frame_mesh_faces`) and is one draw from the mesh buffer. Under the whole-scene depth buffer no bucket is made, except for a mesh with semi-transparent faces.

**What stays on the CPU:** a glTF mesh (its float vertices, skinning and morphs), the free perspective projection, the float projection with affine textures, a polygon dump (`BUST_POLY_DUMP`), and everything that is not a mesh: the floor under a depth buffer or the float projection, the sky, the shadows, the scripts' sets, the attacks, the effects and the 2D parts, which stay polygons. While an automation script runs the CPU pass also runs, unsubmitted, to measure the draw groups. `BUST_GPU_MESH_CHECK=1` draws the scene both ways at intervals in a run and logs the pixels that differ ([ARCHITECTURE.md](../../.claude/docs/engine/ARCHITECTURE.md), "The GPU meshes").

## The scripts' retained sets

The game's scripts never draw in a draw (a mod's stage behaviour may, from a `draw` hook: [scripting.md](scripting.md) "What runs in a draw"). What a stage behaviour or an attack effect shows is a set of records it makes once (in `init`) and changes on the tick; the engine draws every set in every draw with the original's arithmetic, without running Lua and without allocating ([CONTENT.md](../../.claude/docs/engine/CONTENT.md), "Retained objects"). The API is in [scripting](scripting.md).

- **The stage's sets** (`bust.scene`): billboards, world quads, lines and tapers, gouraud triangles, flares, searchlight cones, and rigs (a stage node's rest frame turned and scaled, which other sets can ride or follow). They are drawn at the owning instance's place in the scene, after the floor and before the shadows, in the instances' order and each set in the order it was made; `after = true` puts a set after the instance's other sets, `late = true` in the late phase after the attacks.
- **The effects' sets** (`bust.draw`): billboards (the executable's plain and turned billboard quads), sprites, quads, bands, discs and ripples (strips of the last frame shifted for a shimmer). They are drawn into the effect's quad list through its projection, copied with the effect for the look-ahead that draws the attacks between ticks.
- **What a record holds for rendering:** its texture (a stage TIM, a texture handle, the shared effects sheet, or the last frame), palette row, blend mode and colours; and its depth, either as projected, or its slot in the executable's ordering table (`bins`, the slots below its depth: `0x60` is a mesh face's own depth, more is nearer, three slots a depth unit), or the executable's billboard bin (`depth = "ot"`). Each kind keeps the original's tests: the depth window `0x60 <= otz < 0x1060`, the GTE's error flag, the culls.
- **Between ticks** a record moved on a tick is drawn between its place at the update before and its current place; one placed anew is not blended until it moves again.

The scripts also reach the renderer in two other ways: the pose operations on the stage's nodes ("The stage mesh") and the panorama lists ("The clear colour and the sky"), both set on the tick, and the texture operations (palette rows, block copies, CLUT cycles) on their stage's images.

## Debugging the picture

- `BUST_POLY_DUMP=FILE` writes every polygon of the `--shot` frame as a text line (texture, row, blend, corners, depth, whether the frame culls it, the mesh node, face slot and shade records, the sort key), with the HUD's and the overlays' polygons after marker lines; a front-end frame's dump runs to the frame's end, its closing 2D (the prompts, the notices, the bar) included.
- The draw groups' boxes (`bust_gfx_measured`) give each part's screen extent and centroid for the automation scripts.
- `BUST_TIMING_LOG=1` prints the GPU back ends' draw calls and vertices, and the mesh faces drawn on the GPU.
- The debug console hides the stage, a dancer, the shadows, the light or the fog for a look at one part.

The tests that hold the renderers and the scene to the software rasteriser and to the real game's frames are in [testing](testing.md).
