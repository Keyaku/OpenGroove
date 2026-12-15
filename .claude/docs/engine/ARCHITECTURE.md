# Engine architecture

A from-scratch C implementation of the Bust a Groove engine (the PAL disc `SCES_013.13` and the NTSC-U disc `SCUS_942.63`). It reads the original disc, or a pack made from it, directly; the content scripts are generated from the disc on the first run (`.claude/docs/engine/CONTENT.md`). No proprietary blobs are in the repo.

This document describes the engine's structure and algorithms in terms independent of the original hardware, so the design can be carried to another target. The platform-specific constants and their provenance live in the RE docs: `.claude/docs/Rendering.md` for the projection, the transform chain, the camera and the environment, and `.claude/docs/mechanics/Prompts.md` for the input sequences. Where the two disagree, the RE docs are the specification and the code is the bug. The battle's rules are in `.claude/docs/engine/BATTLE.md`.

## Design

The engine is a pipeline of four stages, each a separate translation unit with its own data model:

```
  source data ──> decode ──> model ──> scene ──> render ──> framebuffer
                     │          │         │         ▲
                     │          │         └──> rules ┘
                     │          └──> animation
                     └──> sound
```

| Stage | Responsibility | Output |
|---|---|---|
| **decode** | turn a byte container into typed records | meshes, textures, animation clips, sounds, camera paths |
| **model** | interpret the records: hierarchy, materials, animation curves | a posed skeleton with per-node transforms |
| **scene** | place the models, run the rules, build the camera | a list of drawable primitives for one frame |
| **render** | order, transform, shade and rasterise | pixels |

The stages never reach into each other's memory. The renderer takes primitives and knows nothing about meshes; the scene knows nothing about pixels. That boundary is what makes the renderer portable: replacing the rasteriser with another backend touches one directory. A GPU back end is also handed the meshes' faces as plain records to transform itself ("The GPU meshes"): the same boundary, the mesh pass moved across it.

### Decode

Source data arrives as **containers**: archives of named, size-prefixed entries. The decoder turns an entry into records with a known layout. Two kinds of container appear: those whose entries are whole files (textures, sounds) and those whose entries are a stream the model walks (geometry, animation).

The model layer consumes records in the *source's* units, not the engine's. Conversion happens once, where the data enters the world.

### Model

Three models, each with the same shape:

- **Skeleton**: a node array. Each node has a parent, a local transform, and a rest pose. Nodes are stored in traversal order, so a parent always precedes its children and a hierarchy can be resolved in one pass.
- **Mesh**: the node array plus, per node, vertex positions, faces, and the material reference for each face.
- **Clip**: named animation: a set of channels, each a curve over time, plus the set of skeleton nodes each channel drives.

A **material** names a texture and a palette row. Faces reference materials rather than textures directly, so a palette change does not require a re-upload.

### Scene

The scene is the frame's contents and the rules that change them.

Each frame:

1. advance the clock and the animation state;
2. pose every skeleton: each node's local transform is replaced by the channel values active at the current time, then composed down the hierarchy;
3. place the actors: a per-actor placement transform (position, orientation, scale) multiplies the posed skeleton;
4. build the camera: position, orientation, and the projection parameters;
5. collect the environment: the ground plane and the backdrop;
6. emit primitives.

**The ground rule.** A dancer whose wait clip's first frame, placed at its home y under its scale, holds its lowest drawn vertex more than 8 units over the floor (y 0) is lowered by that much (`bust_actor_ground_drop` in `app/scene.c`, applied in the placement; `load_actor` computes it, a marker stage clears it). Only SYOW is moved: 26.6 units (home y 0x38, feet 988 model units under the root at scale 122); every other dancer's wait pose is within -7..+0 of the floor. `tests/test_ground.c`.

**The transform chain** is a product of matrices, applied outermost-last:

```
  world  = projection_input · camera · placement · local_transform
```

Four matrices, in that order, each with one job. The projection input is whatever the renderer needs; the camera maps world to view; the placement maps an actor's local frame to the world; the local transform is the node's own.

This ordering is what makes the chain portable. A different target changes the projection input and the camera, and nothing else. The placement and the local transform are ordinary affine matrices with no platform assumptions.

### Projection

The projection maps a world-space vertex to a screen position and a view depth. It is an **interface**, not a fixed function, because it is the one part of the engine that must change for a different target:

```c
typedef struct {
    void (*project)(const bust_projection *p, const mat4 *world,
                    vec3 vertex, bust_projected *out, void *user);
    void (*destroy)(const bust_projection *p, void *user);
    void *user;
} bust_projection;
```

Implementations (`app/projection.h`):

| Implementation | What it does |
|---|---|
| `bust_projection_original()` | the original's transform exactly: an integer matrix multiply, a reciprocal divide (the GTE's UNR), a 12-bit saturation clamp; every vertex lands on a whole pixel and a polygon behind the camera is flung out by the saturation |
| `bust_projection_overlay()` | the same arithmetic at the stage overlay's screen scale (H = 256, the meshes use 384), for the floor and the sky |
| `bust_projection_enhanced()`, `_enhanced_overlay()` | the same transforms in floating point with no saturation: vertices keep their sub-pixel positions and the scene cuts polygons at the near plane (`clip.c`) before projecting, which the integer path never needed |
| `bust_projection_perspective()` | a plain perspective divide with a fixed field of view; no assumption about the original's arithmetic |

The scene holds one, and `--projection original|enhanced|perspective` selects it for the run (the settings' PROJECTION row is the saved choice). A projection that offers `to_view` and `project_view` takes the near-plane route, and it can also report each vertex's distance, which the renderer uses for perspective-correct texturing (`bust_poly.vz`; the console's GPU had no such divide). The **renderer never projects** a polygon: it receives screen coordinates and a depth, so the rasteriser is independent of how the coordinates were produced. That is what makes the plug cheap: a new target writes one function. The two projections the game ships with (the original's and the enhanced one) also exist as a vertex shader, for the meshes a GPU back end transforms itself (`bust_projection.gpu_kind`, "The GPU meshes"); a projection without that form is done here, on the CPU.

### Render

The renderer is a conventional scanline rasteriser with a few deliberate choices inherited from the original hardware. These are the **ORIGINAL preset's** behaviour (the settings' graphics type, below); ENHANCED turns the float projection and perspective-correct texturing on:

- **Affine texturing.** Texture coordinates interpolate linearly in screen space, not perspective-correctly. The original hardware does the same. A polygon that carries a perspective weight (`bust_poly.vz`, from the float projection) is interpolated perspective-correct instead.
- **Per-vertex colour.** Each vertex carries a shade; the fragment colour interpolates across the face. A textured fragment is `texture × vertex_shade`, with the neutral shade being 128.
- **Saturated screen coordinates.** Transformed vertices are clamped to the screen rectangle rather than wrapped or discarded.

In the ORIGINAL preset the rasteriser works in **integer screen space** (16-bit, 12-bit signed coordinates with a fixed-point subpixel grid), not floating point, so its output is bit-reproducible across platforms.

### Depth

The depth is not the renderer's business: the projection produces it, and the renderer only consumes it. This matters because the original has no Z buffer and a modern target usually does.

The projection's depth is a **16-bit fixed-point distance that grows with distance**, the way the original's hardware depth does. A nearer point has a *smaller* value. The renderer then either:

- **sorts** the primitives and paints them far to near, the way the original's ordering table works: the nearest is painted last and wins; or
- **resolves it per pixel** against a Z buffer, so the primitive order does not matter.

Both are available and the mode is **runtime state**: `bust_gfx_set_depth_mode` (`BUST_DEPTH_SORT` / `BUST_DEPTH_BUFFER`), set from the settings' DEPTH row or `--depth sort|buffer`. Under the Z buffer the picture's 2D parts (what the app brackets with `bust_gfx_flat_begin`: the HUD, the prompts, the menus over a stage) are not tested, in a frame without a flat layer: their pieces share one depth, where the first of two would hide the second (the prompts' button icons behind their own strip). They are painted after the 3D polygons, in the sort's order (`gfx.c` `twod_last`, `bust_poly.no_depth`; all three renderers; `tests/gfx_scene.h`). The 3D polygons and mesh faces go out opaque first, in the submission order, then the semi-transparent ones far to near, which test the depth without writing it (`glDepthMask`, Vulkan's depth write, the software rasteriser's `z_keep`): each blends over what lies behind it, another semi-transparent one included (HIRO's disco ball beams, additive quads crossing each other at tier 2). The test passes on a tie (LEQUAL), so the later of two draws at one depth shows, as the sorted order paints it: KERY's cylinder draws each face twice at the same corners, a plain one and its textured semi-transparent copy. Against the sort, a tier-2 frame (battle frame 2000, `BUST_FORCE_TIER=2`) of each of the twelve stages under OpenGL differs on 0.002 % (FRIE) to 0.19 % (PINK) of the pixels. The difference is not only speed: the painter's algorithm cannot draw a translucent primitive in front of an opaque one correctly, which a Z buffer can.

The direction matters: a depth that grows toward the viewer reverses the draw order, and the symptom is the ground covering the characters.

## Conventions

**Angles** are a fixed number of units per revolution (4096 in this implementation), not degrees or radians. A rotation is a composition of three axis rotations in a fixed order; the code names the order in one place (`mat_rotate_ps1`).

**Spaces** and the scale between them:

| Space | Units | Notes |
|---|---|---|
| model | source units | meshes and clips, as stored |
| world | source units × a fixed downscale | the engine's working unit |
| stage | world, Y-down | the stage's own orientation |

The downscale is applied once, where a model enters the world. Everything downstream (the placement, the camera, the projection) is in world units.

**Material references** are an index into a per-stage material table, not into the texture list. A face carries the index; the table resolves it to a texture and a palette row.

**Screen sprites** are built with the three initialisers of `gfx/gfx.h`: `bust_poly_quad` (the corners, opaque, the neutral colour 0x80, depth 0), `bust_poly_window` (the texture, its palette row and its texel window; a reversed u mirrors) and `bust_poly_flat` (one colour and depth); a caller sets `blend` after them. The console's 512 x 240 frame sits at `bust_gfx_origin_x` / `bust_gfx_origin_y` of the drawing space. Only quads with four separate corners (the scene's projected ones, the loading page's gradient) fill a `bust_poly` by hand.

**Shared small readers:** an EXE string is `bust_exe_string` (`game/exe.h`); a 5-bit colour channel widens with `bust_expand5` (`util/bust_a_groove.h`); a PNG is written with `bust_png_encode` (`pack/png.h`), the `--shot` files included.

### The program

`app/main.c`: the state the boot opens and the passes share is one `app` (static, so the pointers handed out to the console, the settings' change handler and the cue sink stay valid). No function of the program's flow is over about 100 lines.

| step | function | what |
|---|---|---|
| command line | `app_defaults`, `parse_args` | the options into `app` |
| boot | `boot_content` | `boot_selftest`, `boot_disc`, `boot_exports` (`--xa-export`, `--fmv`, `--music-wav` end here), `boot_assets`, `boot_scripts` |
| | `boot_game` | `boot_slots`, `boot_renderer`, `boot_first_round`, `boot_screen_art` |
| | `boot_window` | `open_window`, `open_pads_and_movies`, `open_sound`, `init_modes`, `boot_direct_modes` (`--credits`, `--dview`) |
| a pass | `loop_pace` | `pace_background`, `pace_console`, the frame wait, `debug_freeze`; it can skip the pass or leave the loop |
| | `loop_settings` | the settings applied every pass, `frame_size`, `timing_log` |
| | `loop_draw` | one of `draw_frontend`, `draw_credits`, `draw_loading`, `draw_practice_idle`, `draw_dance_view`, `battle_frame` (`battle_game_frame` per game frame, `battle_round_ends`, `draw_battle_scene`, `battle_overlays`) |
| | `loop_finish` | the notices and the shots |
| | `loop_input` | `input_read` (the present, the pads, the automation), then `input_pointer` (`touch_buttons`, `menu_mouse`), `input_escape`, `input_debug`, `input_overlays`, `input_run_end`, `input_frontend`, `input_modes` (`credits_input`, `demo_input`, `practice_input`, `dance_view_input`), `input_pause`, `input_battle`, in that order; five values go from the first to the rest in a `pass_input` |
| end | `close_window`, `app_close` | the window; the slots saved, everything released |

Each boot step returns -1 to go on or the exit code. A front-end event is one function: `start_ladder`, `start_free_play`, `start_practice`, `start_versus`, `start_dance_view`, `start_demo`, `run_menu_script`, and `open_menu_screen` for the options list's rows (a scripted row's action goes through the same opener).

**One loop, one platform.** SDL3 is required: it is the window, the sound, the input, the clock and the loader's thread, and `--headless` is the same loop with no window opened (frames drawn and written with `--shot`; without `--frames` it draws one frame). `main.c` has no `BUST_WITH_SDL` conditionals.

### The pads

The game's pad has four face buttons (triangle, circle, cross, square: the original's move lists use all four), a D-pad and a start button. A PC pad has four face positions and a different label on each, so the port keeps two things apart:

- the **physical** buttons, by position: the platform reports them, and the pad's icon layout (`CONTROLLERS.md`) says which picture to draw;
- the **logical** buttons, the game's: what the rules and the prompts use.

The rebind maps one to the other, and it is applied to the press mask before the pad history is matched, so the rules never learn which pad the player is holding. The binding is per **save slot**, because it is how the player plays. The fourth face button's default keys are in `.claude/docs/engine/BATTLE.md` "Implementation notes" and `.claude/docs/engine/TESTING.md` (the key table).

### The frame rate

The *game* runs at the console's vblank rate and the **render** rate is the player's choice; the two are separate because the game is frame-rate independent: the beat clock counts *game* frames, so a 240 Hz display draws the same music at the same speed. The rates, the lock and the pacing are in `.claude/docs/engine/TESTING.md` "The frame rate" and `.claude/docs/engine/REGIONS.md` "The clock".

**The PS1 types' rate.** The console draws a battle (a round, practice, the Dance View) once a game frame and the front end every vblank (`../decomp/overlays.md` "The picture's rate"): 30 even pictures a second on a 60 Hz edition, 25 on PAL. Under PS1 (ORIGINAL) and PS1 (CUSTOM) (`bust_settings_ps1_look`) a battle shows 30 even pictures a second on every edition (`main.c` `ps1_hold`, `ps1_second`): a held pass draws nothing and presents nothing, the window keeping the last picture, and reads the input. On a 60 Hz edition (`ps1_stepped`) it is the console's own stepping: a pass that finds a running clock on a game frame's second tick is held (the Dance View, whose clock moves two ticks a step, and practice's level select and result by their steps' parity), the picture being the even tick's, where the oracles match, nothing drawn between ticks. On PAL the console's 25 would sit unevenly on a 60 Hz screen (a picture held 2 or 3 refreshes in turn, against steady music), so there the PS1 types draw the motion between ticks as the smooth types do and hold every pass but one in each 30th of a second (2 at 60 Hz): 30 even pictures, each showing the game at its own moment; the PAL game still ticks at its own 49.75 Hz, its data unchanged. A held clock (the round end prompt) draws as usual on a 60 Hz edition; a capture or a headless run draws every tick. The pause is no held clock: its tick runs the camera and the stage on (`battle_game_frame`), and under the smooth types it is drawn between ticks as play is (`render_sub`); drawn on the ticks alone, the camera and the stage stepped at the game's rate under it. `BUST_TIMING_LOG`'s draws count the pictures drawn and `BUST_TRACE`'s `held` marks the held passes: at 60 Hz every picture is held 2 refreshes, on NTSC-U but for the odd longer one (the console's 59.82 Hz slipping against the screen's 60).

**Drawing between ticks.** The game's state moves by whole ticks; under every graphics type but the PS1 ones a round's scene is drawn at the draw's own time, the part of a tick past the last one (`bust_platform_game_fraction`, `bust_battle_state.render_sub`, `bust_scene.draw_sub`), so every drawn frame at a display's rate is a new picture. A round draws every pass then (`main.c` `scene_between_ticks`, `scene_drawn`; the skip of repeated frames, `RESOURCES.md` item 5, holds for the other screens). What moves between ticks, all drawing only (the game's state, the cues and the oracles' numbers stay the ticks'):

- **The dancers' clips** are sampled at the drawn time (`bust_battle_dancer_pose_at`). The crossfade stays the tick's: each tick's output is the one drawing on the ticks gives (`bust_actor.rot_out`, which the next tick blends against), and a draw shows the clip at its time crossfaded from that output by 1 - (1 - w)^sub, which reaches the next tick's output as the draw reaches the tick (`scene.h` `draw_sub`). The dancers are posed after the pass's ticks, at the drawn time; a tick's first pose is on the tick itself, then the drawn one (below). `tests/test_pose_blend.c` (draws in between leave every tick's output as it was; a draw just before a tick shows that tick's pose), `tests/test_battle.c` `test_pose_between_ticks`.
- **The dancers' placement** (A_POS, which steps on the even ticks) goes from a step's start to its end over the two ticks after it.
- **A FOLLOW companion** (SYOW's pet, `battle_setup.c` `pose_companion`) samples the dancer's clip at the drawn time as the dancer does, and its placement is drawn between the averages of its last two ticks' (`companion_history`, `companion_drawn_place`): its root moves every tick and its drop out of the pouch every second tick, so the average moves evenly, continuous across ticks, a tick and a half late; a jump over 2000 units (a release, a rebase) is not blended. Measured over the pouch drop: each draw 15 to 39 units on, rising evenly, where it moved every second tick.
- **The camera director's eye, target and roll** (a step every two ticks) glide between its last two steps at the drawn time; a step that moves the eye or the target more than `BUST_CAM_CUT_DIST` (1000 units; its own steps stay under 300) is a cut, shown at once. The director reads the dancers' A_POS on the tick (`camdir_env_fill`), not their drawn places.
- **The stage scripts' posed objects** (`STAGES.md` "Smooth stage motion") go from the pose before to the new one over the ticks between the two (one or two) after it; the scripts' own sprites and particles, their retained sets, and their panorama lists are drawn the same way (`CONTENT.md` "Retained objects").
- **The dancers' effects** (sparks and rings, `game/fx.h`): each game frame also runs the next frame ahead on a copy (its own generator, no cue played: `battle.c` `fx_run_ahead`), and a draw shows each sprite between this frame's and the next's where the two lists match (same count, same cell). The game's effects are untouched: `tests/test_battle.c` `test_fx_ahead` (the copy lists the next frame's sprites within 8 units; drawing leaves the generator and the sprites as they were).
- **The attacks** (`game/attack.h`, with the props a dancer holds) are drawn from look-ahead copies too (`battle_setup.c` `attacks_ahead`; a scripted effect's state is a Lua table keyed by the attack, and a copy gets its own deep copy of it, `script/effect.c` `bust_effect_copy`; no cue played, nothing steered; `tests/test_attack.c` steps a copy and leaves the effect as it was). What the look ahead reads on a body (a flash at a hand, a held prop's parent) is the body itself there: the two dancers are posed that far on, tick by tick as the picture's poses are, standing where the picture will have them, and put back (`pose_ghost`, `bust_battle_dancer_pose_ahead`); a companion is not, and its point is carried on by its own move over the last game frame (`point_cache`).
  - Drawn between ticks, the copies are the next game frame (`attack_next`, two ticks on) and the tick between (`attack_mid`): a draw walks each quad and prop from this frame's place to the middle one's, then to the next frame's. An attack's quads are matched one by one when the counts differ (`same_quad`: the same slot of the other list, the same texture, palette row and blend, its first corner within its own size plus 64 pixels), so a spark born or gone leaves the others moving; a quad without a match stays on the tick. The attacks' game frame reads the bodies on the tick, at the walk's start: a tick's first pose is on the tick (`bust_setup_pose_dancers`, `pose_actors` at 0, `tick_posed`), then at the drawn time for the picture. That pose on the tick (the loop's, at `render_sub` 0, for every tick a pass runs) is still the between-ticks mode's (`draws_between`, set by the loop from the graphics type): read as an on-ticks draw, the look ahead spanned one tick and a prop walked in a frame's first tick and stood through its second (HAM's thrown prop, drawn at 144 Hz). The gate word they read (the beat and confirm pulses, `ctx.gate`, a tick long, kept for the next game frame) is taken once a tick (`step_attacks`, `gate_tick`), as the original reads it once a game frame: taken again by a later pose of the same tick, a pulse the frame had just used reached the next frame too, wherever a pass did not end on the tick (127 beat pulses against 81 over KAPO's first 2250 ticks at the two draw rates of speed 1 and 8; 64 each once taken once).
  - Drawn on the ticks (a pass a tick, `render_sub` 0), the copy is the frame's second tick itself, one tick on, and that tick shows the pieces at its places (`bust_battle_state.render_smooth` does the same for the sparks, half-way to the next frame).
  - The scripts project to whole pixels, as the console did. Under a projection that keeps parts of a pixel the corners get back the parts their projections dropped (`proj_parts`, `quad_parts`: a corner that is a projected point takes that point's; a sprite laid around its projected centre moves whole by the centre's), and the walk between frames is not rounded.
  - `tests/test_attack.c` "HIRO's flash at the hand under the smooth types": while the flash is held, its quad's centre against the drawn hand's point moves 0.08 pixels a draw (worst 0.19) drawn on the ticks and 0.09 (worst 0.96, in the swing's fastest part) at four draws a tick.
- **The hair and cloth** (dangles) step once a game frame from the pose on the tick; each piece is drawn turning from the step before's aim to this step's.
- **The lights' animation** is drawn from the frame before's lights to this frame's (`bust_scene_blend_lights`, put back after the draw).
- **A glTF set's own animation** is sampled at the drawn time (`bust_stage_world_at`).

**The same round at any draw rate.** A pass runs as many ticks as passed (or as the music's catch-up asks, "The clock after a load"), and each runs whole: every tick a pass runs, its last included, is posed on the tick and then steps the camera (`main.c`, the pass's tick loop), so the attacks' frames, the clip events and the cue rolls take the game's one rand() after the same tick's stage hooks, the camera's director takes its draws after them and reads that tick's dancers, and where a pass ends changes nothing (the last tick's camera stepped before the next pass's pose swapped the director's draws with the dancers' on a tick where both drew: another shot). What a tick steps reads the bodies on the tick (the tick's first pose, above), never at a draw's moment. Checked with `BUST_TRACE` (its `rng` field is the game's rand() state) on eight runs at once of one autoplayed round (passes of up to 30 ticks): the dancers, the score, the rand() state and the camera's director are equal on every tick. The picture on a tick is equal too: `scripts/auto/ab_shots.lua` captures of three runs of HAM's and PINK's rounds (ENHANCED; PINK's under the PS1 look too) and two of KITY's and FRIE's at TEXTURE UPSCALING 4X differ by 0 pixels; `tools/dev/ab_compare.py` still measures each side's own runs against one another as its noise.

- **The menus' moves**: the 1P select's curtains, sway and portrait slides, and the main menu's and the versus select's intros and leaves (their header, rows, name groups and cells, sway, fades and collapse) are drawn between the last tick's values and this tick's (`bust_fe_drawn_select`, `bust_fe_drawn_menu`, `bust_fe_drawn_vs`; within one sub-state, a state change is drawn as it is), and the menus (the front end, the option pages, SYSTEM, the saves, the credits) draw every pass under these types, moving or not, one steady rate (`main.c` `loop_pace`'s `menus`); under the PS1 types on a 60 Hz edition they draw on the ticks, as the console. The help box's slide is timed by the clock and draws every pass while it runs. The credits scroll at the drawn time (their lines at fractional heights) and draw every pass. `tests/test_frontend.c` (half-way between ticks a slide is half-way; on a tick it is the tick's).

On the ticks still: the HUD (its markers switch, its combo words shake by tick), the palette cycles and animated textures (steps by nature), and the lasers' beams (a sweep from the last frame's beam to this one's).

**The Dance View is a round's pass.** It runs through `battle_frame`, `battle_game_frame` and `battle_picture` as a battle does, so its stage, sky (the stage's clear colour), lights, scripts, ambience, camera and song (released at the intro's end, its volume the round's) are the battle's own code. Three things differ, each at one place: the tick is `bust_dview_step` in `bust_battle_tick`'s place (the VIEW overlay's hook: its menu and move player on the even ticks, the original's game frame of two vblanks; the clock and the dancer's placement every tick), the clock is its own and not the song's (no `heard_clock`, no catch-up to the music), and the camera may be the view's (`camera_held`, `bust_dview_camera`); the picture has its menu where the HUD is (`battle_overlays`). `bust_dview_start` gives the scene and the camera back from the round before (the pause's `dancers_hidden`, a held camera). DANCER WANDERING applies to its dancer as to a round's. Its song starts again at its end (the round's opener passes `xa_open` no stop-at-end flag, `0x80021988`; a battle ends with its song), and it has no crowd: `run_ambience` starts none in practice, the Tutorial or the Dance View (the port's rule for the last two). `tests/test_dance_view.c` holds the tick's rule: one clock tick a step, the menu on the even ones, a tap between two reaching the next.

### A run: per run, per round, per frame

A **run** is the ladder of up to twelve rounds from the first opponent to the end (`BATTLE.md` and `../mechanics/Runs.md` give the original's rules). The state is owned in three tiers, and the code that touches each is separate so a round can be reloaded without rebuilding the run and a frame never loads anything:

| tier | owner | state | lifetime |
|---|---|---|---|
| **per run** | `app/run.[ch]` `bust_run`, `game/ladder.c` `bust_ladder` (inside `bust_battle_state`), `game/records.c`, the slot | the human's dancer, the difficulty (read from the settings when the run starts), the ladder row and cursor, the AI counter, the rounds won and the score total, the clear record (the slot's), the RNG state (carried across rounds, never reseeded) | `bust_run_start` to the end (`BUST_RUN_LOST` / `BUST_RUN_CLEARED`) |
| **per round** | `app/battle.c` `begin_round`, `app/battle_setup.[ch]` `bust_battle_setup` | the beat clock, the chart stream, the rules context (`bust_battle_ctx`: scores, gauges, `PlayerState`, the pad histories), the dancers' clips, the HUD prompts, the reaction queue, the loaded stage, its textures and sound bank, the two actors (mesh, animation, texture, costume), the camera path's playhead | `bust_battle_next_round` (rules) plus `bust_setup_load_round` (assets), or `bust_battle_restart` (rules only) |
| **per frame** | `app/main.c` | the pad sample, `bust_battle_tick` once per game tick, `bust_setup_pose_dancers`, `bust_setup_step_camera`, the render | one render frame |

```
main loop ──> bust_battle_tick ──> (phase DONE) ──> bust_run_update ──┬─ NEXT_ROUND: bust_battle_next_round (ladder step, begin_round)
                                                                      │   then the round load (free old stage/actors, load the new)
                                                                      └─ ENDED: records (mode_record_clear), bust_run_result_fn hook;
                                                                         lost: the title; cleared: the ending movie and the credits
```

`bust_setup_load_round` reads only the battle's state: the stage id is `b->stage` (the opponent's id), the dancers are `b->ladder.moveset[0..1]` and the costume of each is `b->ladder.alt_costume[]` (the loader's selector byte `id | 0x10`, `game/roster.h`). `--variant` overrides both. The scene's projection, camera implementation and the renderer stay the app's; everything else a round owns is freed and reloaded, so memory does not grow with the ladder (textures are released with `bust_gfx_free_texture`; the renderer keeps the freed ids reserved; the round's archives are released with `bust_assets_release_since`, `.claude/docs/engine/RESOURCES.md`).

| file | purpose |
|---|---|
| `src/app/battle_setup.[ch]` | loads and frees a round's stage, dancers, textures, sound bank and camera; poses the dancers, steps the camera; resets a round in place |
| `src/app/round_loader.[ch]` | the loader thread (below) |
| `src/app/run.[ch]` | the run above the battle: steps the ladder when a round is decided, ends the run, fires `bust_run_result_fn` |
| `src/game/roster.[ch]` | the 14 dancer ids, their codes and the disc file names the loader's selector byte picks (costume, side) |
| `src/game/records.[ch]` | the clear/unlock record (`mode_record_clear`) and its bytes in the save block |
| `src/game/cue.[ch]`, `cue_sink.c` | the sound-cue interface the battle plays through (`bust_cue_play`); the default logs and forwards to the app's sink |

### The save slots

The original kept one save, on a Memory Card. The port has **six slots**: each holds its own progression (the scores, the songs played and cleared, the per-dancer tally) and its own input bindings. The **PC settings are shared** between them, because the resolution, the scaling and the volumes belong to the machine and not to a playthrough. Each content has its own six (`CONTENT.md` "The content's save slots"): the original content's beside the settings file, a modded content's in `content/<key>/` under that directory (`bust_slots_set_content`, `slots.c` `slot_dir`); the settings stay one file for all.

A slot is the original's own shape: a small block with the `BUST_A_GROOVE` signature and an XOR checksum, and the bytes the original puts in it are where the original puts them: the clear/unlock record at `+0x10..+0x21` and the **difficulty** at `+0x28` (`../mechanics/Runs.md`). The port's own counters and totals sit in the block's unused tail (`0x50..0xff`) under a format marker at `0xff`; a block without the marker loads with the record and difficulty at their defaults. The difficulty is also a shared setting the settings screen edits: choosing a slot loads the slot's value into it, leaving or saving a slot stores the setting into the slot.

**Names.** A slot's name is the player's (RENAME, `MENUS.md` "SAVES"), at most 10 characters, in the block's unused bytes `0x64..0x6d` (`BUST_SAVE_NAME_OFFSET`, NUL-padded; the totals end at `0x63`, the per-dancer scores start at `0x70`); all NUL is the default name `SLOT <n>`, and a block whose name holds a byte names cannot hold reads as the default. `bust_slots_set_name`, `bust_slots_slot_name`; `tests/test_slots.c`.

**Completion (`app/completion.[ch]`).** The SAVES list shows each slot's completion. Three sources, the first that answers: a mod's `completion.lua` (`CONTENT.md` "Mods"); the built-in formula, only when the content has the disc's whole set (dancers 0..13 and stages 0..11: `bust_completion_disc_set`); else unknown (`??%`). The built-in formula: every dancer of the roster (custom ones too) is one point once cleared (`records.cleared`, which opens its Dance View: `bust_fe_slot_open`), and a dancer with a lock (`needs_clear` / `needs_unlock`) one more once it can be picked (`bust_records_dancer_open`); the percentage is earned * 100 / points, rounded down, so 100 is every dancer cleared and a fresh slot is 0. On PAL: 14 dancers, 4 with a lock, 18 points (one dancer cleared: 5%). `tests/test_completion.c`.

**Autosave and auto-load.** The original saves only when the player goes Main Menu > Options > Memory card and loads nothing on a fresh start; the engine differs on purpose. `bust_slots_autosave` writes the slot in use and the shared settings through a temporary file and a rename (a crash cannot leave a half slot) and records the slot in a `last` marker file; `bust_slots_load` selects the marked slot (else the first written one), and `main` skips the slot screen at start (`--pick-slot`, or L on the main menu, opens it). It runs at round ends, on slot changes, on the way out, and otherwise only after a change: once a second of the wall clock outside a round's play, `bust_slots_changed` hashes (FNV-1a, `util/sink.h`) the bytes the autosave would write (the settings file, the slot's block, its `.keys` and roster files, which slot is in use) against the hash of what the files hold since the load or the last write, and `bust_slots_autosave` itself writes nothing when they are equal. The way out (`app_close`) and a rename call `bust_slots_save` on the directory loaded: the autosave, then any other slot whose block, `.keys` and roster hash (recorded per slot at load and at each write) differs from its files; an unchanged run writes nothing, so a second instance on the same directory keeps its writes. A slot taken from an interrupted autosave's `.tmp` counts as unwritten. `bust_slots_save` into another directory writes everything. `tests/test_slots.c` (`test_unchanged`).

**The autosave copy.** Every write of a slot (`bust_slots_autosave`, after the slot's own rename; `bust_slots_save`) writes the same block and `.keys` again as `slotN.bin.autosave` and `slotN.bin.autosave.keys` (not the roster file); ERASE removes them with the slot. `load_slot_files` checks each slot against its copy (`check_copy`): equal bytes (`slot_hash`: the packed block and the `.keys` bytes) leave both; a slot missing or refused (CRC, marker) is restored from the copy and its file written again; otherwise `progress_order` compares what only grows (the song counters, the best and total scores, the Story wins and their score, each dancer's played / best / total, the clear and unlock record's flags byte by byte): the side holding more and nothing less wins and the other file is written again from it; equal progress with other differences (the name, the bindings, the difficulty, the mods) keeps the slot and rewrites the copy; each holding progress the other lacks marks the slot (`bust_slots.conflict`), loaded as the slot holds it and its files left alone. A marked slot is asked about at start (and after a content switch, `content_slots`) on the SAVES screen's RESTORE question (`MENUS.md` "The SAVES screen"); `bust_slots_resolve` writes the slot from the copy (YES) or the copy from the slot (NO, BACK). Unanswered (the program closed first) it is asked again at the next start. Every repair and choice is logged (`slots: slot N ...`). `tests/test_slots.c` `test_copy`, `tests/test_slot_screen.c`.

### The beat clock and the music

The game's clock is the **vblank tick** of the disc's edition (PAL 49.75 Hz, a tick about 20.1 ms; NTSC-U 59.82 Hz: `.claude/docs/engine/REGIONS.md` "The clock"). The beat clock counts those ticks, and the stage's chart says when each beat falls. The chart's step is the stage's tempo, and it is **per stage**: the twelve stages run from 104 to 141 BPM.

The music and the chart are two views of the same tempo, and that is what ties them together. The stage id names the music channel, the channel names the XA file and the interleave class inside it, and the song that plays is the one whose beat is the stage's beat. The engine therefore takes the bar from the song's position when there is music, and from its own clock when there is not.

The music itself is CD-XA ADPCM, decoded from the disc's **raw** 2352-byte Mode 2 Form 2 sectors (all 18 sound groups, the predictor history carried across a channel's sectors). The disc's ISO keeps only 16 of each sector's 18 groups; a decode from it is the fallback and plays **1.125× fast**, so the music needs the raw `XA/DANCEXA*.XA` from `tools/formats/xa_raw_extract.py` (`formats/Audio.md`), or a pack. With the raw files the song's beat is the chart's tempo to 0.2%.

**The clock after a load.** The battle's clock follows the song only forward (`bust_battle_music_behind`: a clock more than 5 ticks behind runs the ticks it is behind in the next pass, each through the whole tick, so the round is the one a machine without the stall plays; one ahead is left alone). A song's start that reads its XA file on the main thread takes seconds on slow storage, and the next frame would count the whole wait as game frames (capped at 1 s), leaving the beat about 50 ticks ahead of the song for the rest of the round. Two things prevent it: every song start resets the frame clock (`main.c` `start_round_music`, `bust_platform_reset_clock`), so no load before it counts as game time; and between battles the song's sectors are read ahead on the loader's thread (below), so its start takes milliseconds. `BUST_TIMING_LOG` shows the clock.

### The heard clock

What the player sees, hears and presses meet on one clock: the music as it reaches the speaker. A clock started at the moment the song is written to the audio device would lead the sound by everything between the mixer and the speaker (the samples SDL and the device hold, the system's mixer, the hardware: tens of milliseconds, more on phones), and the music alone only moves it forward.

In a round's play (`main.c` `heard_clock`) the target is

    tick = (heard music time - a press's latency) x the edition's tick rate + the intro's wait

where the heard music time is the song's position after the last audio callback, gone on at the wall clock's pace since, less the output latency (`platform/sdl.c` `bust_platform_music_heard`, `bust_platform_output_latency`: what SDL's stream still holds and two of the device's periods, inferred to be its double buffer; the system's share past the device is not visible through SDL, so a desktop's sound server adds what PRESS TIMING then takes up). A pass whose game frames would put the clock more than a tick past the target runs fewer of them, one more than a tick behind runs one more (the frame clock and the device drift apart slowly); the clock never goes back, and the catch-up after a stall (`bust_battle_music_behind`, more than 5 ticks behind) takes the same target. The ticks themselves are the edition's (PAL's 49.75 Hz): a tick is the unit the data is written in (the charts, the clips' rates, the timers, the per-frame easing), so only the clock's reference moves, not its rate.

A Bluetooth output is heard later than the system's timestamp says (on LDAC it leaves the headset's own delay out, `ANDROID.md`): the heard time is also less SOUND DELAY (`bust_settings_bt_delay`, the player's, set by CALIBRATE) while the open stream's device is a Bluetooth one (`bust_platform_bluetooth`: AAudio's device id, asked of `AudioManager` when it changes and whenever any output comes or goes, `BustActivity.audioBluetooth` and `OutputWatch`). It is the device the game's stream plays on that is asked about, so a speaker or a headset that connects or leaves turns the delay on or off, and a controller connected over Bluetooth has no part in it. One delay serves every Bluetooth output.

The sounds are not on that clock: one sent to the mixer at its tick is heard the output latency and SOUND DELAY later. On a Bluetooth output the dancers' clip sound events are therefore sent that long ahead (`app/early_cues.[ch]`, `bust_battle_setup.sound_lead` in ticks: the output latency plus SOUND DELAY): a clip under way tells its events. Those in a clip's first ticks come with its start, as early as they can; a sound already sent plays on if the clip is cut short. The round's generator is rolled when the event passes, as without it, and the early sounds roll on one of their own, so the round is the same one (`tests/test_early_cues.c`). Sounds a press or a result causes (the menus', the misses, the announcer's, the attacks') are not known ahead and stay late.

A press's latency is subtracted (`bust_platform_input_latency`: half a pass to be read, a refresh more on a touch screen, inferred: the systems batch touches to the display's rate), so a press made on the beat that is heard is read on that beat: the judgement scans back from a few ticks after the beat (`game/turn.c`) and can take an early press, not wait for a late one. The picture then trails the sound by about a picture's latency and a press's (`bust_platform_video_latency`: a picture drawn now is presented at the next pass and shown at the vertical blank after it, inferred, about one and a half refreshes; 33 ms on a 60 Hz desktop): the clock can be right for the presses or ahead for the pictures, and the presses win. Off in a capture and a headless run (the oracles and the replays tick on the frame clock), without music and while the song is held for a long intro. `BUST_TIMING_LOG` prints the three latencies and the clock's place against the target once a second.

The debug freeze's steps (N, the console's `step N`) run exactly their game frames: neither the heard clock nor the forward to the music after a stall applies on a step's pass, and the pass that freezes again runs none and restarts the frame clock (`main.c` `battle_frame` `stepping`, `loop_pace`; `scripts/auto/debug_freeze.lua`, `console.lua`). A step's last pass is drawn on its tick, not between two (`scene_between_ticks`: `dbg_refreeze`; the step's counter is 0 by then, and a smooth type drew that pass at the wall clock's part of a tick, so a capture at a tick showed the dancers at another moment each run: thousands of pixels at 910 x 512). `state().battle.sub` gives a script the part of a tick the scene was drawn at; `tests/test_debug_freeze.c` runs `debug_freeze.lua` under both renderers (six steps, each drawn at 0).

### Loading

Every round's load goes one way (`main.c` `round_load_begin`: a ladder round, the ladder's next round, Free Play, versus, a practice from the select, the Dance View, the title's demo battle): one black frame, then at once the loading page (the announcer's page for a ladder, Free Play or versus round and for the title's demo battle with ANNOUNCE BATTLERS on, the demo's without a round's name as the original's `scene_kind` 0 has it, `mechanics/FrontEnd.md` "What `scene_kind` changes after the select"; the plain NOW LOADING... page for a practice and the Dance View), and the round's reads on a thread of their own (`app/round_loader.[ch]`, an SDL thread): the song's sectors (`bust_music_prepare`, adopted by the next `bust_music_play` of a song in it) and the round's archives (`bust_setup_round_files`: the stage's, each dancer's mesh and texture DFS, G_COMM_E, JOCYUS_E until loaded; `bust_assets_prefetch`: a pack's entries into the pack's read-ahead store, `bust_pack_prefetch`, handed out once by `bust_pack_get`; an unpacked tree's files read once into the system's cache). The page's announcer plays from a player of its own, since the round's is not built yet: its name lines (`0x20xx`, the versus line `0x20f0` too) are cues of the dancers' own voice banks (`.claude/docs/mechanics/Cues.md`, the `PLAYER1E` row), so `round_load_begin` also reads both dancers' voice banks (`bust_setup_load_voices`) and the page's player is the announcer's bank then those. When the announcer is done and the reads are over, the main thread builds the round (`bust_setup_load_round`, from memory; its textures upload on the drawing thread) and starts the song. There is no fixed wait: a fast machine shows the black frame and the page for as long as the announcer speaks; a slow one keeps the page up until the reads end. The pack's reads are thread-safe (`pread` on POSIX, a lock around the seek and read elsewhere). What the build leaves to do waits for it too (`round_actors`: practice's one dancer; `round_dview`: the Dance View's start). `BUST_SLOW_IO` simulates a slow drive (`.claude/docs/engine/TESTING.md`).

**What a round needs is made behind its page.** The page closes and the round is built when the page's own time, the loader's reads and the renderer's share are all done (`main.c`: `bust_loading_page_done`, `bust_round_loader_done`, `bust_gfx_load_done`: the Vulkan back end's mesh pipelines, `VULKAN.md`). Work a round's first frames would otherwise stall on belongs there, not on a thread that may or may not have finished.

**Nothing is loaded for a round before it is asked for.** The start loads no round under the front end (`main.c` `boot_first_round`: only `--battle` without the console's battle, and `--headless`, play the round they boot with): the title's demo, a ladder's first round and the rest each load behind their page. `scripts/auto/title_demo.lua` idles the title into its demo and back.

**A retry loads nothing:** the pause's RETRY, Free Play's, practice's and the debug reset go through `bust_setup_reset_round` (`app/battle_setup.c`), no page: over the stage and dancers in memory it puts back what a round changes: the textures as uploaded (the renderer keeps a texture's pixels and palette at its first change, `bust_gfx_texture_revert`: the stage's palette cycling and texel moves, the scripts' writes, the blinks, the palette copies), the stage's CLUT cycling, the scripts' clips and floor rows, the panorama's hold / band form / clear, the markers, each dancer's and companion's live state (`actor_round_state`: the pose, the clip's events, the dangling pieces, the rig, the shadow list, the ground drop, the companion's home and placement, the blink state with the open eyes and the start's palette copies), the attacks, then the load's own tail (placement, shadows, lights, the stage's behaviours, camera, first clip). A different stage, dancer or costume falls back to the load. A retry restarts the song on the same stream: setting it clears the audio callback's last position (`bust_platform_set_music`), which otherwise read as the old song's for the first callback and pulled the round's clock forward to it (`bust_battle_music_behind`), then held it there for the new song to catch up. `tests/test_round_reset.c` checks that on all 12 stages and a practice, the reset round replays a round loaded again (same rand() stream at the restart) tick for tick over 1600 ticks (the poses, the camera, the lights, the stage's textures and a drawn frame every 100 ticks) with no texture uploaded. The load runs without the page for the command line's first round and `--dview` (before the loop runs) and for the title-to-menu change (the menus' assets).

### The view

The scene, the HUD and the screens are laid out in the original's *console space*: 256 units tall, 512 wide at 4:3 (the console's 512x256 framebuffer shown at 4:3), with units 2/3 as wide as they are tall. The renderer scales that space onto the framebuffer, so nothing above it knows the framebuffer's size. The ORIGINAL preset draws a 512x256 framebuffer; a wider framebuffer (ENHANCED fits the window's own shape, e.g. 683 units wide at 16:9) shows more width at the same height; `app/view.c` has the numbers, and the projection's `x_shift` keeps the 4:3 picture's centre at the screen's centre. A frame narrower than 4:3 keeps the 512 units and shows more height (`LAYOUT.md`). Where the screens draw in that space is data (`scripts/data/layout`, `LAYOUT.md`).

### Movies

`format/str.[ch]` reads an STR file (RAW 2352-byte sectors): it assembles frames from the video chunks and decodes the audio track with the XA decoder. `format/mdec.[ch]` decodes a frame's MDEC bitstream to ARGB (integer IDCT and colour, the MPEG-1 intra AC table). `app/fmv.[ch]` plays a movie into a sink callback with each frame's time (sector / 150 s); `main` has the `--fmv` tool's sinks (a PNG dump, a software window) and the game's (`play_movie`), which draws each frame through the active renderer, software or GL, and plays the XA track in stereo. The track goes to the mixer whole and the pictures wait for it to be heard: `bust_platform_sound_lag` (the output latency and, on a Bluetooth output, SOUND DELAY) less the picture's latency, followed while the movie plays (`movie_lag`; a change under 20 ms is ignored). The format and its verification are in `.claude/docs/formats/Str.md`.

### The OpenGL back end

The renderer's interface (`bust_gfx_submit`, `bust_gfx_end`, `bust_gfx_draw_rect`) has two back ends. The software rasteriser is the reference and the headless path; `gfx_gl.c` draws the same primitives with OpenGL 3.3 core, so a high resolution costs the GPU, not the CPU. The primitives arrive already projected into framebuffer pixels, which is why the GPU path keeps the original's affine texturing for free (no perspective divide). Culling, the sort and the size limit run before the split, in `gfx.c`, so both back ends see the same stream. The back end is attached with `bust_gfx_attach_gl`; textures uploaded before or after are mirrored into it.

**The last frame as a texture:** a batch's key is the engine texture id, `BUST_GPU_ATLAS` (`gpu_draw.h`, `0xffffffe0`, distinct from `BUST_GFX_FRAME_TEXTURE`'s `0xfffffff0`, checked by a static assert) for the atlas-held polygons, so the polygons that show the last frame (HIRO's live screen) sample it. The screen's pixels under GL equal the software renderer's (a `--gl` and a software `--shot` of HIRO's frame 299, offscreen).

**The context:** OpenGL 3.3 core; where the driver has none, OpenGL ES 3.0; and where it has none of that either, OpenGL ES 2.0 (`platform/sdl.c` `make_gl_window` tries the three in that order; `BUST_GLES=1` in the environment tries ES 3.0 first and `BUST_GLES=2` ES 2.0 first, the compile-time define `BUST_GLES` puts ES ahead of the desktop kind). The back end asks the context which it is (`glGetString(GL_VERSION)`; `bust_gl_name`). Desktop 3.3 and ES 3.0 run the same shaders behind their GLSL header: this is what a Raspberry Pi 4 needs, whose V3D driver stops at desktop OpenGL 3.1 and has ES 3.1. Checked on a desktop Mesa (llvmpipe, `BUST_GLES=1`): `tests/test_gfx_gl.c` passes on both kinds and a battle's frame is the same pixels on both.

**The OpenGL ES 2.0 path** (`gfx_gl.c` `es2`: a context whose version is ES 2.0, or `BUST_GLES=2` on one that can do more) draws the same picture with what ES 2.0 has. GLSL ES 1.00 has no integer textures, exact texel reads, flat varyings, integer attributes or bit operations, so a second set of shaders (`scene_vs_es2`, `scene_fs_es2`, `blit_*_es2`) does the same steps in floats: the index plane is a `LUMINANCE` texture read at the texel's centre, the palette entry a second read at its centre (the bound textures' sizes are the uniforms `uIndexSize` and `uPalH`), the polygon's constants (the texture's place, the palette) ordinary varyings rounded back to their integers, the dither's 4 x 4 matrix arithmetic on the pixel's two low bits each way. Around the shaders: no vertex array object (the layout is set before each draw, `scene_layout`; attributes bound by name), the blit's triangle from a buffer (`draw_cover`; no `gl_VertexID`), 16-bit indices where the driver has no `OES_element_index_uint` (a triangle past the 65 536th vertex of a draw is left out, said once), the depth and stencil as one packed renderbuffer at both attachment points (else 16 bits of depth and a stencil of its own, else the depth alone and no mask bit), a block copy's rows uploaded one at a time (no `GL_UNPACK_ROW_LENGTH`), a software frame uploaded without a pixel buffer, and the depth and stencil dropped at the frame's end through `EXT_discard_framebuffer` where it is there. The fragment shader needs `highp` floats (an atlas texel's address); a GPU without them fails the back end's start and the run goes on with the software rasteriser. Shader effects are not run there (`bust_gl_set_effect` refuses with the reason; the SHADERS page says NEEDS OPENGL ES 3.0, GL 3.3 OR VULKAN). Checked on a desktop Mesa reporting ES 2.0 (`MESA_GLES_VERSION_OVERRIDE=2.0 BUST_GLES=2`): `tests/test_gfx_gl.c` passes with every comparison against the software rasteriser within 1 (the suite runs it under `BUST_GLES=1` and `2` as well), a battle's frame at 455 x 256 and at 910 x 512 is the same pixels as desktop OpenGL's under two graphics types, and `keys_menu.lua`, `keys_battle.lua`, `tour.lua` and `touch_sim.lua` pass.

**What a frame costs:** a battle frame is 15 to 30 draw calls and about 10 400 vertices; the fragment shader takes 72% of the time and the engine's own code 4% (llvmpipe, 910 x 512): the cost is pixels filled, not geometry or driver calls. `BUST_TIMING_LOG=1` prints the draw calls, the vertices and the frame's size once a second under GL. So on a small GPU the setting that matters is RENDER RESOLUTION (1x is a quarter of 2x's pixels).

**The painter's order through the depth buffer** (`gpu_draw.c` `order_frame`, `gfx_gl.c` `draw_ordered`) is Vulkan's (`VULKAN.md` "The painter's order through the depth buffer"; under the scene's depth Vulkan alone orders the frame, by the tested faces' own depth and a wave in the stencil: `VULKAN.md` "The scene's depth, the tested faces first"): under the sort with the original's projection a polygon's depth is its place in the order, and the polygons go to three lists by the kinds of texel they span (`src/gfx/texels.c`, kept beside each texture where the frame can be ordered). The solid list is drawn first by programs built with `SOLID` (no transparency test: a tile-based GPU then shades the visible layer alone), the list with a transparent texel next, both nearest first, then the blended polygons in order; a mesh face carries its place to `mesh.vert` in its own stream (`aOrder`, attribute 13, under `uOrdered`). It is on under OpenGL ES 3.0, whose GPUs are the tile-based ones (the depth stays on chip and the solid list hides what lies behind it); desktop OpenGL keeps the painter's draws, since a desktop GPU pays the depth's traffic: on an integrated one at 4096 x 2048 one stage drew 12 % fewer frames a second ordered (1399 to 1235) and three others between 3 % fewer and 7 % more. `BUST_GL_ORDER=1` orders under any OpenGL but ES 2.0, `0` under none. Never under ES 2.0, nor under a shader effect's shade stage (its programs have no solid variant). On a phone's tile-based GPU at 2560 x 1440 the ordered frames hold 52.6 to 59.7 draws a second on twelve stages where the painter's held 38.8 to 59.6 (`RESOURCES.md` item 19). An ordered battle frame takes 14.9 to 75 draw calls on the twelve stages where the painter's draws took 13.7 to 490 (910 x 512), with the same pixels: `tests/test_gfx_gl.c` checks the kinds and the picture of every kind of polygon against the software rasteriser (under ES 3.0, or `BUST_GL_ORDER=1`).

**The shader's cost per pixel** (the pixels are unchanged: `tests/test_gfx_gl.c`):

- Four variants of the scene's fragment shader (`scene_defines`: palette or direct texture, with or without the console's colour) in place of one with branches: a GPU that runs both sides of a branch (the small tile-based ones, a software GL) would read three textures a pixel; a variant reads two (palette) or one (direct). An untextured polygon goes through the palette variant, reading one neutral texel of the atlas (`atlas_reserve_flat`: 128, which the modulation `texel * colour / 128` leaves as the colour), so it still shares the atlas's batch.
- What a polygon's pixels share is the vertex shader's (`scene_vs`, `vk/scene.vert`, `vk/mesh.vert`), handed over as flat floats: the texture's place and size, the size's reciprocal, the palette row's line in the palette texture, whether it is dithered, and the alphas the STP pass draws (a texel is drawn with its alpha in that range: one test in place of the pass's comparisons). A polygon whose palette row its texture does not have is dropped there too, every corner at one point outside the picture, as a culled mesh face is.
- The texel's wrap is in floats: an integer modulo is two integer divides a pixel, which GPUs without an integer divider emulate. It multiplies by the size's reciprocal and corrects with two selects (exact for these sizes: a quotient rounded across an integer is one size off), with no test for a texel already inside its texture: a GPU that runs both sides of a branch pays the test and the wrap. The wrapped texel and the texture's place are added as floats and converted once for the fetch.
- The modulation is not clamped to 255: the target's 8 bits, or the console's colour after it, stop it (a shader effect's shade stage is handed the clamped colour). Divides by constants are multiplies.
- The dither table is a constant, not built in every pixel.
- State is set only when it changes between batches (stencil, the pass uniform, the program).
- `glInvalidateFramebuffer` on the depth and stencil after the scene, when the context has it (ES 3.0, desktop 4.3): a tile-based GPU then does not write them back to memory.

**The software draw's threads** (`gfx.c` `draw_software`, `util/pool.c`): after the sort and the cull, one pass on the caller resolves each polygon's texture, builds its palette table and bounds its rows; then the framebuffer is cut into bands of rows (8 a thread, 8 rows at least) that the pool's threads take as each finishes. A band draws the whole list in order, clipped to its rows, so every pixel sees the same polygons in the same order as on one thread: **the output is bit-identical at any thread count**. Threads: one per 512 x 256 pixels of the frame (`BUST_RASTER_PIXELS_PER_THREAD`), at most the machine's processors; `BUST_RASTER_THREADS=N` forces N (1 = none). At the console's own size one thread is cheapest: the wake-ups and each band's walk of the whole list cost more than they save (`.claude/docs/engine/RESOURCES.md`).

### The GPU meshes

The mesh pass (each face of the stage, the dancers, their companions and props placed under its nodes, projected, tested, lit and submitted as a polygon: `scene.c` `emit_face`) is most of a GPU frame's CPU time when the CPU does it. Under every graphics type but the PS1 ones, with the OpenGL 3.3 / ES 3.0 or the Vulkan back end, the GPU does it (`gfx.h` "GPU meshes", `scene.c` `gpu_emit`, `gfx.c` `mesh_pool`); the picture is the CPU pass's.

- **A mesh is uploaded once.** At its first draw its faces become records (`bust_mesh_rec`, 128 bytes a face, in the order `emit_faces` walks them) in one array shared by every mesh of the round (`bust_gfx_mesh_create`). A record holds the whole face: the four positions with their nodes, the four shade records (normal, base colour, squarings, the node that lights each), the four texels, the palette row, the texture's place in the atlas, and each corner's outline normal (two bytes, the mean of the faces around its point: `SHADERS.md` "Outlines"). No vertex carries any of it: a face is four vertices by number alone, and the vertex shader reads the record of vertex number / 4 for corner number & 3 (`mesh.vert` `FACE`: 32 words as eight groups of four, a 16-bit pair to a word), from a storage buffer under Vulkan and from an integer texture 128 faces wide under OpenGL (ES 3.0 has no buffer a vertex shader can read). The tests on a face need all of its corners at each of them, so a vertex of its own would hold the face anyway: four copies of it, 432 bytes a face. The records are written again only when a mesh is loaded (`bust_mesh_generation`), the back end changes, a texture moves (an atlas repack: the back end's layout number, `bust_gpu_atlas` `layout`) or a face's palette row is set (`bust_gfx_mesh_rows`).
- **A frame gives the nodes.** Per mesh and draw: each node's matrix, its light matrix, the depth cue's IR0 and whether it is hidden (`bust_gfx_mesh_frame`), in three uniform blocks of 16 KB (336 nodes and 16 meshes a frame, `BUST_MESH_NODES_MAX`, `BUST_MESH_MAX`; a mesh past them is projected on the CPU). The matrices are the ones the CPU pass would use: the pose, the stage scripts' posed nodes and the motion drawn between ticks reach the GPU through them.
- **The vertex shader does the pass** (`src/gfx/vk/mesh.vert`, one source for both back ends: Vulkan compiles it, OpenGL takes it as the string `src/gfx/mesh_glsl.h`, both written by `tools/vk_spirv.sh`). Under the original's projection it is the GTE's arithmetic in integers: the matrix product's 64-bit sums in two halves, the UNR divide (the table's entry, `0x40000 / d`, by a float quotient set right by integer products: a GPU without an integer divider emulates a variable divide at length), the saturations, so every corner lands on the pixel `bust_projection_original` gives. Under the float projection it places the corner in clip space with its distance as w (perspective-correct texel and colour), and the GPU cuts the triangle at the projection's near plane (192 units) where `app/clip.c` cut the polygon. The light pass is `model/light.c`'s integers (ORIGINAL, SOFT, the depth cue). Each corner projects all of its face's corners to apply what `bust_gfx_submit` applies to a polygon: the back-face test on the whole face, the GPU's size limit (1023 x 511), and the dither's rule (textured, or the corners' colours differ). A face that is dropped has every corner at one point outside the picture.
- **The fragment shader is the polygons' own**, so the atlas, the palette, the blend modes, the STP passes, the console's colour and a shader effect's shade stage are shared.
- **The painter's order is kept.** The frame's sort orders items, a polygon or a mesh face (`gfx.c` `sort_entries`); the CPU still makes each face's ordering-table bucket, from the distance of the two vertices its packer buckets it on (one multiply-add row per bucket vertex, `bust_projection_sz_im` / `_sz_view`, the same numbers `emit_face` sorted by). A run of mesh faces in the sorted list is one draw from the mesh buffer, a run of polygons one from the frame's own vertices; both index one index buffer. Under `DEPTH: BUFFER` the frame is not sorted and no bucket is made: the faces go out in the mesh's own order, but for a mesh with semi-transparent faces, which keeps its buckets so they paint far to near after the opaque ones (`gpu_mesh.blended`).
- **The depth.** In a frame that draws mesh faces the depth buffer holds half of 1 - near / distance for the meshes (per pixel) and for the polygons (per corner, from their depth: `gfx.h` `bust_gfx_mesh_depth`), so `DEPTH: REFINED` and `BUFFER` compare the two kinds with each other. The buffer's other half is the layers' that are given a depth past every distance (the floor at 0xfff0, the shadows at 0xffe0), kept apart there (1 - near / distance alone puts both on one value), and below 17 depth units the units stay apart down to 0. Under the scene's depth (`SETTINGS.md` "DEPTH: REFINED") the stage's and the dancers' faces are tested together, each a step nearer than the one painted before it, and the polygons outside the group leave the depth alone. Under the dancers' depth a mesh face that is not a dancer's resets its pixels to the far plane as a polygon does, though its vertices carry their own depth (the near plane's cut needs it): its batches draw with the depth range folded onto 1 (`gfx_gl.c` `depth_range`; the viewport's depths under Vulkan).
- **The floor is a mesh of the same kind** (`scene.c` `floor_gpu`) under the original's projection and the sorted depth: its tiles are world-fixed, so a face a drawn tile is handed over once, under one node whose matrix is the view. A frame gives the tiles' colour as the mesh's own (`bust_mesh_frame.colour`, for the faces flagged `BUST_MVTX_MESH_COLOUR`), the palette rows that changed (`bust_gfx_mesh_rows`: a stage's row offset, a script's row map) and each drawn tile's sort depth; the overlay's depth test of a tile stays on the CPU (`floor_tile_depth`, one row of the view a tile), and the tiles past a side of the screen, which the CPU path leaves out, cover no pixel. Under a depth buffer the tiles stay polygons: a tile's depth is its layer's, not its distance, which is what a mesh face writes there. A grid floor's tiles were 15 % of the engine's frame as polygons. `BUST_GPU_FLOOR=0` keeps them polygons.
- **Not on the GPU:** a glTF mesh (its floats, blended vertices and morphs), the free perspective projection, the float projection with affine textures, a polygon dump (`BUST_POLY_DUMP`), and everything that is not a mesh or the floor (the sky, the shadows, the stage scripts' quads, the effects, the 2D parts), which stay polygons. The software rasteriser and OpenGL ES 2.0 have no such path. While an automation script runs, the CPU pass also runs to measure the draw groups (`bust_scene.measure_meshes`), its polygons not drawn.
- **The switch:** `bust_scene.gpu_mesh`, on under every type but PS1 (ORIGINAL) and PS1 (CUSTOM) (`main.c` `gpu_meshes_wanted`); `BUST_GPU_MESH=0` / `1` forces it for a run. `BUST_TIMING_LOG` prints the mesh faces the last frame drew through it.
- **The check in a run:** `BUST_GPU_MESH_CHECK=1` draws the scene as it stands every 250 battle ticks with the pass on the CPU and on the GPU and logs `mesh check: tick T, N faces on the GPU: ... pixels differ from the CPU's mesh pass` (`main.c` `gpu_mesh_check`; a path instead of 1 also keeps the first pair of frames that differs on a thousandth of the pixels, as `<path>_cpu.png` and `<path>_gpu.png`). It is the comparison for a machine whose runs do not repeat: where the round follows the sound's clock (a phone), the tick a capture's frame holds moves from run to run.
- **The check:** `tests/test_gpu_mesh.c` draws four stages (FRIE, KAPO, SYOW, GAS) at two moments through both back ends with the pass on the CPU and on the GPU, at 1024 x 512 with the drawing space at twice its size. Under the original's projection and the sort no pixel differs, 15-bit dithered or 24-bit, unlit, lit with the depth cue, or SOFT (OpenGL 3.3, ES 3.0 and Vulkan); under the float projection and the sort at most 5 of 524 288 differ by more than 1 (the polygons' edges); with the dancers' depth at most 44; with the whole depth buffer at most 55 (the meshes' depth is per pixel, the polygons' per corner). On Mesa's software OpenGL (llvmpipe) about a hundred pixels of a lit frame are one shade step apart under the original's projection: single pixels where a Gouraud shade's tie is rounded the other way, none by more than 12 (the test allows that much). The Khronos validation layer reports nothing over the test and over battles with the meshes on the GPU (`VULKAN.md`). In the game, a frame of each of the twelve stages under PERFORMANCE at 1536 x 768 is the same pixels with `BUST_GPU_MESH=0` and `1`, and under ENHANCED at 1280 x 720 10 to 80 pixels differ; with a shader effect's shade stage on (CEL SHADING), about 30.

### The flat layer

The picture's 2D parts are drawn at the output's resolution, whatever the frame's: RENDER RESOLUTION is the 3D picture's alone (`gfx.h` `bust_gfx_flat_begin`, `gfx.c`). The app gives the renderer the layer's size each pass, the picture's rectangle on the output in pixels (`main.c` `flat_layer_size`), and brackets what is 2D: a battle's HUD, what it draws over the scene after the dancers' effects (the pause, the prompts, practice's panels, the help), everything that closes a frame (`end_frame`: the notice, the dialogs, the touch bar), and the whole of a 2D screen (the title, the menus, the selects, the loading page, the credits; the Dance View's menu and practice's level select over their stage). Between the brackets polygons and rectangles go to the layer instead of the frame, still in the drawing space, in the frame's own order among themselves (the sort's, also under the depth buffer; rectangles under the polygons, a rectangle after `bust_gfx_end` over them), over the whole frame.

- **OpenGL** keeps the layer's vertices apart (`gpu_draw.h` `bust_gpu_frame` `flat_st`) and draws them in `bust_gl_present` after the picture, into the picture's rectangle of the window at its own pixels, with the scene's shaders: a semi-transparent piece (the pause's window, the finale's fade) blends with the picture under it. The touch buttons' screen layer follows.
- **Vulkan** does as OpenGL (the same `flat_st`, `VULKAN.md` "The flat layer").
- **Shader effects** (`SHADERS.md`): a scene shader works on the 3D frame, before the layer; a screen shader on the whole picture, the layer in it, for which the frame and the layer are first composed at the window's resolution.
- **The software renderer** stretches the finished frame by whole pixels into a buffer of the layer's size and rasterises the layer over it there (`flat_flush`; the same rasteriser and threads, its frame and entries swapped for the pass); that buffer is what is shown (`bust_gfx_present_pixels`, `sdl.c` `bust_platform_present_sized`). Every pixel of it is the CPU's, so the layer is at most 720 lines tall (`BUST_FLAT_SOFTWARE_LINES`): a taller picture is drawn at its height over the smallest whole number that fits and shown by whole pixels. A menu's load (two full-screen textured layers and 300 glyphs) takes 5.9 ms a frame at 1920 x 1080 on 16 threads and 19.8 ms on 2.
- **A read-back of the frame** (a shot, the debug freeze and the console's pictures, `bust_gfx_pixels` / `bust_gfx_read_rect`) and the polygons that show the last frame get the layer drawn into the frame as well, at the frame's resolution, once (`flat_bake`): they see the whole picture. For the polygons that show the last frame the Vulkan back end draws it only where they sample that frame (`flat_bake_box`, `VULKAN.md` "The flat layer"). A battle's and a menu's shots are the same pixels with the layer and without it, under both renderers (0 of 116 480 and 0 of 174 848 differ).
- **When:** under every graphics type but the PS1 ones, and not with the console's colour (15 bits and the dither are the frame's pixels); none when the frame already has the picture's size (MATCH), unless the lettering is scaled (`SETTINGS.md` "The lettering's edges"). `BUST_FLAT_LAYER=0` turns it off and `1` on whatever the type; the log says `flat layer: the HUD and the menus at W x H over a w x h frame`.
- **Not in the layer:** the dancers' effects and the attacks (the scene's). The disc's art keeps its own resolution: a glyph or a sprite is its texels, larger; only its place, its edges and a turned or scaled piece gain. What the engine rasterises itself is made at the layer's pixels (`bust_gfx_unit_pixels`): the open fonts' text (`FONTS.md` "The fallback fonts") and the pad icons' level, the menus drawing the buttons' whole pictures once they have the pixels (`CONTROLLERS.md` "The icons").
- Checks: `tests/test_gfx.c` `test_flat_layer` (the frame stretched under the layer, a rectangle and a polygon at four pixels a unit, half a unit two pixels wide, a rectangle after the end over them, the read-back) and `tests/test_gfx_gl.c` (the layer on the window inside the picture's rectangle, gone with the next frame, the read-back). `BUST_SHOT_SHOWN=FILE` beside `--shot` writes what the software renderer shows: a battle's 972 x 547 layer differs from the stretched in-frame shot on 6.2% of the pixels (the HUD's edges), a menu's on 0.4%.

### Settings

Everything a player can change is **runtime state**, not a compile-time constant. The store (`app/settings.[ch]`) holds:

| Setting | Effect |
|---|---|
| the graphics type (preset) | `ORIGINAL` (the console's look on the engine's own rasteriser: 512×256, nearest, 15-bit dithered colour, 4:3, affine textures, integer projection; its rows are locked), `PERFORMANCE` (the same look on the OpenGL renderer), `ENHANCED` (the window's own resolution, widescreen, a filtered picture, no dither, the float projection with perspective-correct textures, the painter's sorting with a depth buffer among the dancers' faces, the SOFT light model, no depth fog) or `CUSTOM` (anything else: changing one row by hand leaves a preset for CUSTOM, choosing CUSTOM again brings back the player's own values) |
| the render scale | the framebuffer's size: a multiple of 512×256 (software is capped at 2; OpenGL goes to 8) or the window's own size |
| the window | windowed / borderless / fullscreen, its size and the display aspect that filters the sizes offered |
| the presentation | fit (as large as fits at the picture's shape) or stretch; the filter (nearest, linear); the picture's shape (4:3 or filling the window) |
| the renderer | software or OpenGL; the projection, texturing, depth, lighting and fog rows |
| the colour | 15-bit colour with the GPU's dither (the dither is its own row) |
| the frame rate | the render rate (the display's own rates, or uncapped), the lock to the game clock, the vsync |
| the controller icon set | the pictures the menus and the HUD draw for the pad's buttons (`CONTROLLERS.md`) |
| the input map | the keys of each action (CONFIRM, BACK, PAUSE, ESCAPE, the directions, the moves, the shoulders, SELECT), two each; `input_map 3` and a `bind <action> <key> <key>` line per action in the settings file |
| the music and sound volumes | the mix levels |
| the display options | the HUD, the prompt, the frame counter, the touch buttons |
| the language | the disc's language, applied at the next start (`.claude/docs/engine/LANGUAGES.md`) |
| the difficulty | easy / normal / hard (default normal): the AI counter's seed and window; read when a run starts; `--difficulty N` |

The store raises **change flags** (resize, reproject, restart) and a change handler applies them. So a resolution change resizes the framebuffer between two frames, rather than needing a restart, and the projection is rebuilt because its screen origin depends on the display's size.

The settings save and load as a flat `key value` file, so they stay readable and editable.

## The renderer's PS1 features

- **The last frame as a texture** (`BUST_GFX_FRAME_TEXTURE`): the software back end copies the colour buffer at the next `bust_gfx_begin`; GL and Vulkan copy nothing: the colour target, which holds that frame, becomes the texture, and the image that was the texture becomes the target (GL attaches it to the FBO and samples the texture with v flipped; Vulkan swaps each image's descriptor sets: `gfx_gl.c` `bust_gl_end`, `gfx_vk.c` `bust_vk_end`). After 120 frames that show no last frame its image is freed, made again by the next that shows one (`FRAME_IDLE_FREE`). `tests/test_hiro_screen.c`, and `tests/test_gfx_vk.c` and `test_gfx_gl.c` over three frames against the software rasteriser and after the idle frames.
- **Semi-transparency:** the GPU's four blend modes; with the STP bit, only texels with bit 15 set blend (`BUST_BLEND_QUARTER` is the fourth mode). GL draws a semi-transparent textured batch in two passes. `tests/test_gfx.c` `test_stp`, `tests/test_gfx_gl.c`.
- **OT bins** (`OT_NEARER(depth, bins)`, `app/scene.c`): one ordering-table bin is 3 engine depth units, since the engine sorts by `SZ * 0x155 >> 12` and the GTE's OTZ is `0x155 * (SZ1 + SZ2 + SZ3) >> 12` (inferred from those two formulas; not checked against a captured OT).
- **The projection's H** travels in `bust_projection`, set from `camdir_publish` (`app/battle_setup.c`); the value is `Rendering.md`'s.

## Layout

| Path | Contents |
|---|---|
| `src/util/` | primitives, angle-based matrix math, file IO, the raster thread pool, frame pacing |
| `src/format/` | container readers, texture decoding, disc navigation and disc images, the XA music, movies, glTF |
| `src/model/` | skeleton, mesh and clip models; the stage model; the environment; the dancers' lighting (`light`, generated per-stage tables) and their shadow body-node lists (`shadow_nodes`) |
| `src/gfx/` | the renderer: ordering, transform, shading, software rasterisation and the OpenGL back end |
| `src/game/` | the rules: the EXE tables, the pad matcher, scoring, the AI, the opponent ladder, the beat clock and the per-stage chart, the roster, the records, the sound cues (see `BATTLE.md`), and the front end's logic |
| `src/app/` | scene assembly, the projection, the camera, the battle loop, the run and the round loader, the settings, the HUD, the screens |
| `src/pack/` | the asset pack and its codecs: inflate / deflate, PNG, FLAC, CRC (`engine/DISTRIBUTION.md`) |
| `src/script/` | the Lua runtime, the `.bdat` reader, the content registries, the stage and effect hosts, menus, automation, mods (`CONTENT.md`) |
| `src/extract/` | the content extractor: the disc and its EXE in, the content root's files out (`CONTENT.md` "Extraction") |
| `src/emu/` | the MIPS interpreter and overlay loader the extractors run the game's code in |
| `src/platform/` | the window, audio and input backend (SDL3), the debug daemon |
| `scripts/` | hand-written content: data, behaviours, automation, translations |
| `tools/`, `third_party/lua/` | `bustpack`, `check_help`, the pack cross-check; Lua 5.4 |
| `tests/` | self-tests, one per subsystem (`TESTING.md`) |
| `docs/` (the parent repo's) | the specifications |

## Build

```sh
make            # builds build/bust_a_groove (SDL3 through pkg-config and the Vulkan back end; `VULKAN=0` leaves Vulkan out; `SDL=1` is accepted and ignored)
make test       # builds and runs the self-tests
```

Requires a C11 compiler, libm, pthreads (`-pthread`: the raster pool) and SDL3 (`pkg-config sdl3`); with Vulkan, its headers and glslang (fetched and built by the build: `SHADERS.md` "The compiler"). CMake: `cmake -B build && cmake --build build`.

## Porting

| To change | Touch | Leave alone |
|---|---|---|
| the projection | `src/app/projection.c`: one function | everything else |
| the camera | `src/app/camera.c`: one function | everything else |
| the depth handling | `bust_gfx_set_depth_mode` | everything else |
| the rasteriser | `src/gfx/` | everything upstream |
| the platform | `src/platform/` | `src/gfx/`, `src/format/` |
| the source format | `src/format/` | the models, the rules, the renderer |
| the settings | `src/app/settings.c`, `src/app/options.c`, `src/app/staging.c`, `src/app/option_page.c` | everything else |

The three rules that keep this cheap: the renderer takes primitives and nothing else; the projection is behind an interface; and every unit conversion happens at a single boundary.
