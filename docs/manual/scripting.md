# Scripting

Stage behaviours, dancer attack effects, menu actions and custom stage definitions are Lua 5.4 modules. The engine calls them through a small set of hooks, passes them the round's state in one `ctx` table, and gives them one API, the `bust.*` tables. The data that configures them is in [content.md](content.md); the research record's account is [CONTENT.md](../../.claude/docs/engine/CONTENT.md) "The Lua runtime".

## The runtime

- **One state.** The content runtime is one `lua_State` for the whole run, made when the content loads and made again when it reloads (a language change, an installed mod). Stage behaviours, effects, menu row scripts and custom stage definitions all run in it. An automation script (`--auto`) runs in a state of its own, as a coroutine resumed once per main-loop pass ([testing.md](testing.md)).
- **Libraries.** `base` (without `dofile` and `loadfile`), `table`, `string`, `math`, `utf8`, `coroutine` and `package`. There is no `io`, `os` or `debug` library and no native modules: the C searchers, `package.cpath` and `package.loadlib` are removed.
- **`require`** finds `.lua` files under the script roots only: each enabled mod's directory, the engine's scripts, the language's content directory, the content root ([content.md](content.md) "Where a module is found"). `stages.lasers` is `stages/lasers.lua` or `stages/lasers/init.lua`. A module returns a table of hooks.
- **Errors.** A failed call is reported with the module's name, the hook and Lua's message (`script stages.example: tick: stages/example.lua:12: ...`) and never stops the C core. The call yields no results; the instance stays and its later hooks still run. A module that does not load makes no instance, and the stage's other behaviours run without it. A release build has no debug console; its on-screen error line shows these once EXTRA > DEBUG > ERROR LINE turns it on ([testing.md](testing.md)).
- **Memory.** The state allocates small blocks from its own pool and runs the generational collector, so a game frame's short-lived tables are cheap. A steady hook should still allocate nothing ("The profiler" below): the collector's work is done inside whichever call allocates when it falls due, and a whole pass over the heap, due when the heap has doubled since the last one, is long enough on a slow processor to make a picture late. The engine runs a whole pass at the end of every round's load, so a round whose hooks make next to nothing never meets one in play.

The hot paths never call Lua except through the hooks below. Content is read into C registries at startup; a script reads it through the API, not by opening files.

## The host

One host (`engine/src/script/host.c`) holds every behaviour instance, a stage's and an effect's, in one registry, and calls every hook through one path. The two kinds differ only in their hooks and in the fields they add to `ctx`.

### Instances

An instance is made from a module and a parameter table:

- **A stage behaviour**: each `[behaviour]` section of the stage's data, or each entry of a custom stage's `behaviours`, in order, up to 64 a stage. `script = stages.<name>` names the module; the whole section, disc descriptors resolved, is `self.params`.
- **An effect**: a dancer's `[effect]` section, one instance per side that has one. `script = effects.<name>` names the module; the section is `self.params`, and `self.side` is the side (0 or 1).

Making an instance builds `self = { params = ... }`, adds the kind's fields and calls `init(self, ctx)`. `self` is the instance's own table: everything it keeps between calls goes there. The stage instances are made again at every round's start and freed with the round; an effect lives as long as its side's attack record. The modules (`stages.*`, `effects.*`) are unloaded with the round too, so a module's own locals start afresh in the next one; a module that must keep them sets `M.kept = true`.

For the attacks' look-ahead, the engine copies an effect: the copy has the same module and a deep copy of `self` (tables copied, other values shared), and its own copies of the effect's retained sets. The copy is stepped ahead while the effect itself does not move, so an effect must keep its whole state in `self`. The copy is made again every game frame over the one before: each table of `self` keeps the table that was made for it and has it made equal again, so the copies allocate nothing once they exist. A table of `self` that stays the same table from frame to frame (a pool filled at `init`, its entries switched on and off) costs the least; a table built anew every frame costs a new table in each copy too. The mechanism is in `.claude/docs/engine/CONTENT.md` "The state's copy".

### Hooks

A module defines the hooks it needs; a missing hook is skipped.

| kind | hook | when | arguments, result |
|---|---|---|---|
| stage | `init(self, ctx)` | once, when the round's instances are made | |
| stage | `tick(self, ctx)` | every tick | |
| stage | `frame(self, ctx, dt)` | every game frame: the even ticks | `dt` is 2, the ticks a game frame spans |
| stage | `before_lights(self, ctx)` | every game frame, after `frame`, before the lights' animation steps | |
| stage | `after_lights(self, ctx)` | every game frame, after the lights' animation | |
| stage | `camera(self, ctx)` | every tick, when the camera is placed | returns `ex, ey, ez, tx, ty, tz, roll` to place the camera this tick, or nothing |
| effect | `init(self, ctx)` | when the side's attack record is set up for the round | |
| effect | `event(self, ctx, arg, timer, ev)` | when the dancer's clip reaches an attack event (not in practice or the Dance View) | `arg` the event's argument, `timer` the clip's ticks left, `ev = { own, other, other_scale }`; returns a sound cue to play, or nil |
| effect | `frame(self, ctx, dt)` | every game frame, and for each step of the look-ahead copy | `dt` is 2 |
| effect | `hand(self, ctx, cmd)` | when the body runs a hand command | `cmd` the command |
| effect | `active(self)` | whenever the engine asks whether the effect is running | returns true while it is; no `ctx` |

Within one tick the stage hooks run in this order, each over every instance in its order: `tick`; then, on a game frame, `frame`, `before_lights`, the lights' animation, `after_lights`. The poses a script sets are the game frame's: they are cleared before `frame` runs, so `frame` poses its nodes every game frame. A `tick` hook may pose again on the odd tick; the later pose of a frame wins.

For `camera`, the first instance that returns six numbers places the camera; returning nothing leaves it to the camera director or the stage's path. `bust.stage.set_camera` holds the camera over both and over the hook until released.

### `ctx`

Every call's `ctx` has one shape. Each kind keeps one `ctx` table and updates it in place before each call, so a script copies whatever it keeps past the call; storing `ctx` or one of its subtables in `self` keeps a table that changes under it.

The round's fields:

| field | value |
|---|---|
| `tier` | the score tier, 0 to 2 |
| `tick` | the battle clock's tick |
| `gate` | the beat gate word (bits named by `bust.gate`) |
| `beat` | the song's beat count |
| `turn` | the chart's turn: 0 both players, 1 or 2 one player's |
| `section`, `section_name`, `section_beat` | the chart's current section (its place in `bust.stage.chart().sections`, 1 the first), its name, the beat within it |
| `dt` | 2 |
| `sub` | in a `draw` or `late_draw` hook, the draw's place between `tick` and the next tick (0 on a tick, under 1); 0 in the other hooks |
| `scores` | `{ p1, p2 }` |
| `human` | the human player's side |
| `camera` | `{ ex, ey, ez, tx, ty, tz, roll }`: the placement the director or the stage's path gave, before any script's |
| `practice`, `small` | a practice round; the stage's small world |
| `dancers` | `{ { x, y, z }, { x, y, z } }`: the dancers' positions as the scene placed them |
| `codes`, `costumes`, `ids` | the dancers' codes, costumes (`"A"`, `"B"`) and ids (-1 for the absent one in practice) |

A stage behaviour's `ctx` has only these. An effect's adds its own:

| field | value |
|---|---|
| `side` | the effect's side |
| `gate` | the attack's gate word, over the round's |
| `small` | the small-world flag of the call |
| `body`, `target`, `companion` | the bodies: `pos`, `home`, `flags`, `countdown`, `scale`, `head`, `chest`, `which` and more; `companion` nil without one |
| `art` | the overlay art of the attack: `uv`, `tex_u`, `tex_v`, `vec`, `common`, `rows`, `tab`, `cells`, `points` (shared by effects with the same art) |

## What runs in a draw

Hooks run on the tick. The engine draws many times a second, at any frame rate and between ticks, and the game's own scripts run in none of those draws. What a script shows, it hands to the engine as state the engine keeps and draws itself:

- **Node poses.** `bust.mesh` functions pose the stage's nodes for the game frame.
- **Retained sets.** A script makes a set of records once (normally in `init`), changes records on the tick, and the engine draws every set in every draw with the original's arithmetic: `bust.scene` for a stage's sets, `bust.draw` for an effect's. A set's handle is nil when made outside an instance's call, and a nil handle changes nothing, so a script written for a missing set does nothing instead of failing. The sets are freed with the round's instances (a stage's) or with the effect.
- **Panorama lists.** The horizon band's quads are written, not asked for: `bust.stage.pano(layer, key, list)` keeps an instance's quad list for a band layer and half key until it is written again, and the panorama draws the lists of the first instance that wrote any. A write without a list (nil) repeats the one before, which costs a script nothing on a tick where no quad moved. `stages/horizon/quads.lua` has the quad format and helpers.

A stage behaviour may also define `draw(self, ctx)` and `late_draw(self, ctx)`. The engine calls `draw` in every draw of the scene, after the floor and before the shadows and the dancers, between the instance's sets drawn before and after; it calls `late_draw` after the scene, the attacks and the instance's late sets. `ctx.sub` is the draw's place between `ctx.tick` and the next tick. Inside them the `bust.immediate` functions draw a polygon where they are called; anywhere else they raise an error. The hooks are for what no set kind holds (a shape decided draw by draw, a strip with its own colours) and for motion of the script's own between ticks, and they cost the script's time in every draw, where a set costs none: a hook should allocate nothing (keep its tables and write them in place). A round whose behaviours have neither calls no Lua while drawing. The panorama has no hook: its lists are data, written with `bust.stage.pano` from any hook. The example mod's `show.lua` uses a set, `draw` and `late_draw`, each where it fits ([modding.md](modding.md)).

A stage's sets are drawn in the instances' order, each instance's sets in the order they were made; a set made with `after = true` after that instance's other sets, one with `late = true` at the late draw, after the scene and the attacks. An effect's sets are drawn into its own quad list through its projection.

### Smoothing between ticks

Under every graphics type but the PS1 ones the engine draws between ticks, and it does the smoothing so scripts stay tick-based:

- **Nodes.** A node posed at a game frame is drawn between its two last poses at the drawn time; a rigid turn of under a quarter turn follows its arc, any other change blends element by element, and a jump over 2000 units without a turn (a spawn) is not blended. Nodes standing still keep their exact pose.
- **Records.** A record moved on the tick (`billboard_at`, `line_at`) is drawn between its place at the update before and its place on this tick, for a gap of one or two ticks. A record placed anew (`billboard`, `line`) is not blended until it moves; `billboard_spawn` places a reused record without blending and blends its next move from there.
- **Rigs.** `rig_yaw_scale` set on the tick is drawn between, the turn the short way round.
- **Panorama quads.** A quad with `scroll = d` moves along the band by the drawn time, `(tick + sub) / d` band columns.

The game frame hooks run at the original's half rate (two ticks), while the dancers move every tick. A script whose motion looks stepped beside them can compute the frame's second tick in `tick` on the odd tick and pose again. `bust.stage.smooth()` says whether SMOOTH STAGE MOTION is on, for a script that samples between its own keys. The rules in full: [STAGES.md](../../.claude/docs/engine/STAGES.md) "Smooth stage motion".

## The API

The API is declared once, in `engine/src/script/api_list.h`: each function's table, name, arguments and description. The hosts register their functions from that list, `bust_a_groove --dump-api` prints it (one line a function: `bust.table.name(arguments)`, a tab, what it does), and `--check-mod` warns about a `bust.TABLE.NAME` call the list lacks. The research record lists every function by table: [CONTENT.md](../../.claude/docs/engine/CONTENT.md) "The API".

All instances see the same `bust` table. The functions belong to one host each: the effects' host (bodies, cues, the effect's random stream) or the stage's (nodes, lights, VRAM, panorama, camera); a function is meant for calls of its kind.

| table | purpose | main functions |
|---|---|---|
| `bust.math` | the executable's arithmetic, C integer semantics, matrices, random streams | `sin`, `cos`, `ratan2`, `sqrt0`, `idiv`, `imod`, `asr`, `s16`, `s32`, `u8`, `u16`, `rotate`, `rotate_xyz`, `rot_xyz`, `rotate_f`, `yaw_scale`, `mat_mul`, `mat_inv`, `transform`, `rand`, `rng`, `shared_rng` |
| `bust.mesh` | the stage mesh's nodes, their poses this frame, the stage's clips | `node_count`, `node_parent`, `root_node`, `node_translation`, `node_world`, `node_vertices`, `hinge`, `turn_y`, `set`, `spin`, `subtree`, `under`, `world`, `hide`, `clips_load`, `clip_count`, `clip_length`, `clip_pose` |
| `bust.dancer` | the bodies an effect acts on, the dancer's prop, a dancer's drawn place | `point`, `hand`, `to_view`, `prop`, `prop2`, `deform`, `pin`, `special`, `flag5`, `offset` |
| `bust.light` | the dancers' and the stage's lights | `get`, `set`, `column`, `on`, `turn_y`, `prop` |
| `bust.vram` | copies within and between the stage's textures, texture handles | `move_image`, `copy_block`, `clut_copy`, `clut_cyclers`, `texture`, `composed_texture` |
| `bust.sound` | sound cues and voices | `cue`, `voice`, `play` |
| `bust.view` | the camera's last drawn view and the frame's size | `project`, `project_camera`, `x_shift`, `screen_size`, `screen_lines` |
| `bust.stage` | the stage's state: floor, wind, panorama, clear colour, tables, camera, chart | `floor_grid`, `floor_rows`, `floor_row`, `wind`, `hold_panorama`, `release_panorama`, `pano`, `pano_form`, `hold_clear`, `release_clear`, `smooth`, `table`, `camera`, `set_camera`, `chart` |
| `bust.scene` | a stage's retained sets | `billboards`, `quads`, `lines`, `tris`, `flares`, `cones`, `rig` and their record functions |
| `bust.immediate` | polygons drawn at once, from a stage behaviour's `draw` or `late_draw` hook alone | `world_quad`, `colour_quad`, `sprite`, `screen_poly` |
| `bust.draw` | an effect's retained sets | `billboards`, `sprites`, `quads`, `bands`, `discs`, `ripples` and their record functions |
| `bust.gate` | the gate word's bit values | `beat`, `confirm`, `turn_mask`, `bar`, `code_edge`, `stream_end` |

### `bust.math`

Angles are 4096 a turn and fixed-point values 4096 = 1, as on the console. Matrices are tables of 12 numbers (3 rows of 4).

| function | does |
|---|---|
| `sin(a)`, `cos(a)`, `ratan2(y, x)`, `sqrt0(v)` | the executable's own sine, cosine, arctangent and integer square root, bit for bit |
| `idiv(a, b)`, `imod(a, b)`, `asr(a, n)` | C's truncating division and remainder (0 for `b = 0`), an arithmetic shift right |
| `s16(v)`, `s32(v)`, `u8(v)`, `u16(v)` | wrap a value to that C type |
| `rotate(rx, ry, rz, x, y, z, scale)`, `rotate_xyz(...)` | an offset through `RotMatrix` (or `Rx * Ry * Rz`) times `scale / 4096`, each component rounded as the executable rounds |
| `rot_xyz(rx, ry, rz, scale[, out])`, `rotate_f(rx, ry, rz, x, y, z)` | a rotation matrix; a float rotation, not rounded |
| `yaw_scale(rx, ry, rz, yaw, scale, dx, dz[, out])`, `mat_mul(a, b[, out])`, `mat_inv(m)`, `transform(m, x, y, z)` | a yaw and scale about a point, matrix product (into `out` without making a table), inverse, a point through a matrix |
| `rand()`, `rng(seed)`, `shared_rng()` | the effect's `rand()` stream; a stream of its own (`r:next()`, `r:set(state)`, `r:state()`); the game's one `rand()` stream (nil outside a battle) |

### `bust.mesh`

Nodes are numbered from 0, in the stage mesh's order. The pose functions apply to the current game frame and are called again each frame.

| function | does |
|---|---|
| `node_count()`, `node_parent(node)`, `root_node(slot)` | the node count (0 before the mesh loads), a parent (-1 a root), a root slot's node |
| `node_translation(node)`, `node_world(node)`, `node_vertices(node)` | the rest world translation and matrix; a data node's points `{ { x, y, z, pad }, ... }` (a glTF node named `points...`) |
| `hinge(node, rx, ry, rz[, parent])`, `spin(node, rx, ry, rz)`, `turn_y(node, angle)` | turn a node about its hinge, over its rest, or its rest about the world's y axis |
| `set(node, ...)`, `world(node, m)`, `subtree(node, m)`, `under(node, parent[, rx, ry, rz])` | place a node in the world, give it a matrix, move it and its subtree, put it under another node's pose |
| `hide(node)` | the node is not drawn this frame |
| `clips_load(entry)`, `clip_count(h)`, `clip_length(h, clip)`, `clip_pose(h, clip, keyframe, map, root_shift[, frac])` | a stage archive's clips, and nodes posed by one of them (`frac` samples between keys) |

### `bust.dancer`

| function | does |
|---|---|
| `point(which, node, x, y, z)`, `hand(which, cmd)`, `to_view(which, x, y, z)` | for an effect: a body's node-local point in the world, a hand command's result, a world point in the body's view |
| `prop(on, ...)`, `prop2(on, ...)` | the dancer's prop and its copy: shown, placed, scaled, turned |
| `deform(k, on, z, squash)`, `pin(k, v)` | the target's (or its companion's) z scale and squash; its steering pin |
| `special()`, `flag5(player)` | for a stage: the special dancer's place, a dancer's special-pose flag |
| `offset(player, x, y, z)` | moves a dancer's drawn place from the battle's until set again (a platform under it), drawn between ticks from the last offset to this one; the battle's own position does not move |

### `bust.light`

| function | does |
|---|---|
| `get(dancer)`, `set(dancer, bk, lcm)` | a dancer's light: back colour `{ r, g, b }` and colour matrix (9 values, row-major); `get` is nil while the lights are off |
| `column(light, column, r, g, b)` | one column (1 to 3) of a light's colour matrix: a dancer's light (1, 2) or the stage's (0) |
| `on()`, `turn_y(d)`, `prop(on)` | whether the stage's light animation runs; turn every light about y (call before the lights' frame); the light set's prop retarget |

### `bust.vram`

| function | does |
|---|---|
| `move_image(tim, sx, sy, w, h, dx, dy[, src_tim])` | the original's `MoveImage` onto a stage TIM's image, in VRAM halfwords from each image's origin |
| `copy_block(tim, sx, sy, dx, dy, w, h[, src_tim])` | a block of texture pixels within a TIM or from another |
| `clut_copy(src_tim, row, dst_tim[, dst_row])`, `clut_cyclers(on)` | copy a palette row; stop or restart the stage's palette cycling while a script copies rows itself |
| `texture(archive, entry)`, `composed_texture(image_tim, clut_tim)` | texture handles for the retained sets: an archive entry (or `"common"`, the shared effects sheet), a TIM's pixels with another's palette |

### `bust.sound`

| function | does |
|---|---|
| `cue(cue[, slot])`, `voice(slot, vol_l[, vol_r])` | for an effect: play a cue (slot -1 the first free), set a voice's volume |
| `play(slot, cue[, volume[, right]])` | for a stage: play a stage cue in a voice slot; with `right`, `volume` is the left channel's and the two play apart |

### `bust.view`

| function | does |
|---|---|
| `project(x, y, z)` | a world point through the overlay projection under the camera's last drawn view: `sx, sy, depth, behind, flag_error, otz`; only in the `frame` hook (nil in the others), for the original's on-screen tests |
| `project_camera(x, y, z)` | a world point through the mesh projection under the stage camera, at any hook |
| `x_shift()`, `screen_size()`, `screen_lines()` | what the projection adds to x on a frame wider than 512 (the frame spans `0 .. 512 + 2 * x_shift`); the drawing space's size; the original's display lines (256 PAL, 240 NTSC-U) |

### `bust.stage`

| function | does |
|---|---|
| `floor_grid()`, `floor_rows(rows)`, `floor_row(row)` | the floor's tiles across; the tiles' palette rows (grid order, or nil for the floor's own); one row offset for every tile |
| `wind(on)` | the stage's wind on the dancers' secondary motion |
| `hold_panorama()`, `release_panorama()`, `pano(layer, key, list)`, `pano_form(tall, scroll_div, scroll_mask)` | hide and show the panorama; write the instance's quads for a band layer and half key; set every band's form |
| `hold_clear()`, `release_clear()` | stop and restore the stage's tier clear colour |
| `smooth()` | whether SMOOTH STAGE MOTION is on |
| `table(name)` | a named overlay table from the generated `[tables]` (`{ v1, ... }`), or nil |
| `camera()`, `set_camera(ex, ey, ez, tx, ty, tz[, roll])` | the camera's placement as last stepped; hold the camera there until `set_camera()` with no arguments (the hold ends with the round) |
| `chart()` | the round's chart: `beats`, `start_tick`, `total_ticks`, `ticks_per_beat`, `bpm` and `sections` ([CHARTS.md](../../.claude/docs/engine/CHARTS.md)) |

### `bust.scene`

A stage's retained sets. Each kind has a constructor that returns a handle and record functions taking `(set, i, ...)`, records numbered from 1. A constructor's options are a number (the `bins`: the slots below its depth the set takes in the executable's ordering table, `0x60` a mesh face's own depth) or a table: `bins`, `otz`, `error`, `depth`, `turn`, `extent`, `anchor`, `rig`, `follow`, `whole`, `after`, `late`, and per kind `near`, `cull`, `tri`, `style` (`"colour"`, `"world"`, `"taper"`), `width`, `camera`, `swing`, `ray`, `visible`, `f32`.

| kind | constructor | records |
|---|---|---|
| billboards: camera-facing rectangles at world points | `billboards(n[, opts])` | `billboard` (place anew), `billboard_at` (move on the tick), `billboard_spawn`, `billboard_turn`, `billboard_extent`, `billboard_swing`, `billboard_scale`, `billboard_size`, `billboard_cell`, `billboard_colour`, `billboard_depth`, `billboard_row`, `billboard_texture`, `billboard_show`, `billboard_off` |
| world quads: four world corners | `quads(n[, opts])` | `quad` (place anew), `quad_at` (move the corners on the tick), `quad_row`, `quad_cell`, `quad_shade`, `quad_colours`, `quad_face`, `quads_flip` (the whole set's texels), `quad_show`, `quad_off` |
| lines: one-pixel lines or tapering beams | `lines(n[, opts])` | `line`, `line_at`, `line_off` |
| triangles: gouraud, with an optional edge line | `tris(n[, opts])` | `tri`, `tri_off` |
| a lens flare and its sparkles | `flares(n[, opts])` | `flare_point` |
| searchlight cones turning with the drawn time | `cones(n[, opts])` | `cone_show` |
| rigs: a node's rest frame turned and scaled | `rig(node)` | `rig_yaw_scale`; a set made with `rig = h` is drawn in the rig's frame, one with `follow = h` moves with it |

### `bust.draw`

An effect's retained sets, drawn into the effect's quad list every draw and copied with the effect for the look-ahead.

| kind | constructor | records |
|---|---|---|
| billboards (the executable's billboard, or its rotated one with `turned = true`) | `billboards(n[, opts])` | `billboard`, `billboard_at`, `billboard_look`, `billboard_turn`, `billboard_off` |
| sprites: rectangles at a point's screen point | `sprites(n[, opts])` | `sprite`, `sprite_shades`, `sprite_off` |
| quads: four world corners, or screen quads | `quads(n[, opts])` | `quad`, `quad_screen`, `quad_back`, `quad_off` |
| bands between two world points | `bands(n[, opts])` | `band`, `band_off` |
| discs: 16 flat triangles round a point | `discs(n[, opts])` | `disc`, `disc_off` |
| ripples: bands of the finished frame shifted by a sine | `ripples(n, opts)` | `ripple`, `ripple_off` |

The arithmetic of every kind (the depth windows, the half sizes over the projected depth, the blends) is the original's, given in [CONTENT.md](../../.claude/docs/engine/CONTENT.md) "Retained objects".

### `bust.gate`

The bit values of `ctx.gate`: `beat`, `confirm`, `turn_mask`, `bar`, `code_edge`, `stream_end`. Test them with `&`: `(ctx.gate & bust.gate.beat) ~= 0`.

## C integer semantics

A script that ports the original's code must compute as C does on the console. Lua's integers are 64-bit, and its operators differ from C's:

| operation | Lua | C, and the API's equivalent |
|---|---|---|
| division | `//` floors: `-7 // 2` is -4 | truncates toward zero: `bust.math.idiv(-7, 2)` is -3 |
| remainder | `%` takes the divisor's sign: `-7 % 2` is 1 | takes the dividend's sign: `bust.math.imod(-7, 2)` is -1 |
| shift right | `>>` is logical on 64 bits | `sra` is arithmetic: `bust.math.asr(v, n)` |
| overflow | wraps at 64 bits | wraps at the type's width: `bust.math.s16`, `s32`, `u8`, `u16` after each step that can overflow |

The trigonometry, square root and arctangent of `bust.math` are the executable's own tables and routines, and `rotate` / `rotate_xyz` round as the console's matrix code does; a port that uses Lua's `math.sin` drifts from the original.

## The profiler

Every stage and effect hook call can be counted per module and hook: the calls, their time, and the bytes the Lua state allocated during them. `BUST_SCRIPT_PROF=1` turns it on from the start and logs the table, costliest first, when the run ends (module, hook, calls, total and per-call time, the longest call, bytes per call, the most a call allocated; `--frames N` ends a run after N passes of the loop). The debug console's `prof` shows the table, `prof on` / `prof off` switch it, `prof reset` empties it. Off, a hook pays one branch. A steady hook (a `tick` or `frame` that runs all round) should allocate nothing: a non-zero byte count there is a table made per call that could live in `self`. The ways the engine's own scripts do it: a pool of records made in `init` with every field they will ever hold (a table that gains a field later is laid out again) and marked free or in use, never replaced; a list kept in `self` with its count beside it; a function's results returned as several values instead of a table; the `out` argument of `rot_xyz`, `yaw_scale` and `mat_mul`, the tables `bust.light.get` writes into when given them, and the numeric form of `bust.mesh.set`; a retained set's record taken off once, when its particle ends, not at every frame it is free. What is read from the disc is asked for in `init`: a texture's first request (`bust.vram.texture`, `composed_texture`) reads and decodes it, which belongs to the round's load. A long call with few bytes is work: a spawn of many records in one frame, a search that starts over for each of them.

## A worked example

A stage of its own in a mod, with one behaviour: a pillar that turns about y, faster at each score tier, and a glow at each point of a data node from tier 1 on, brighter on the beat. The stage's definition names its data file (the geometry and the rest of the definition are as in [modding.md](modding.md)):

```lua
-- custom_stages.lua
local set = require("stages.spin.set")

return {
	SPIN = {
		name = "SPIN TEST",
		data = "spin.bdat",
		music = "@chart",
		geometry = function(bust) return set.geometry() end,
	},
}
```

`spin.bdat` holds the stage's chart and, among its sections, the behaviour. Every key but `script` is the instance's `self.params`; a stage of its own takes plain values, no disc descriptors.

```
[behaviour]
script = stages.spin.show
node = 1                 # the pillar
points = 2               # the data node whose points carry the glows
speed = 8 16 32          # 4096ths of a turn a tick, by tier
tim = 0                  # the stage image the glow is cut from
cell = 0 0 32 32         # its texels: u v w h
row = 0                  # palette row between beats
beat_row = 1             # palette row on the beat
```

`stages/spin/show.lua`:

```lua
-- The pillar turns about y at the tier's speed; the glows show from tier 1 and change row on the beat.
local M = {}

function M.init(self, ctx)
	local p = self.params
	self.angle = 0
	self.spins = p.node < bust.mesh.node_count()
	local points = bust.mesh.node_vertices(p.points)
	if not points then return end
	self.glows, self.count, self.shown, self.row = bust.scene.billboards(#points, 0x40), #points, false, p.row
	if not self.glows then return end
	for i, v in ipairs(points) do
		bust.scene.billboard(self.glows, i, v[1], v[2], v[3], p.cell[1], p.cell[2], p.cell[3], p.cell[4], 0x40, p.row, p.tim, 0, "additive")
		bust.scene.billboard_show(self.glows, i, false)
	end
end

-- every tick: the glows' row follows the gate word's beat bit
function M.tick(self, ctx)
	if not self.glows then return end
	local p = self.params
	local row = (ctx.gate & bust.gate.beat) ~= 0 and p.beat_row or p.row
	if row == self.row then return end
	self.row = row
	for i = 1, self.count do bust.scene.billboard_row(self.glows, i, row) end
end

-- every game frame: the pillar's turn, and the glows shown from tier 1
function M.frame(self, ctx, dt)
	local p = self.params
	self.angle = (self.angle + p.speed[ctx.tier + 1] * dt) & 0xfff
	if self.spins then bust.mesh.spin(p.node, 0, self.angle, 0) end
	local show = ctx.tier >= 1
	if self.glows and show ~= self.shown then
		self.shown = show
		for i = 1, self.count do bust.scene.billboard_show(self.glows, i, show) end
	end
end

return M
```

What the example relies on:

- `init` makes the set once and guards on what the stage may lack (the node, the data node); every later hook checks the handle.
- `tick` changes a record only when its row changes, and `frame` poses the pillar every game frame, since the poses are cleared before `frame`. Nothing is allocated after `init`.
- The pillar turns once a game frame (every two ticks); the engine draws it between its poses, so it turns smoothly at any frame rate.
- The script never draws. The engine draws the billboard set in every draw, and the pose through the scene.

`bust_a_groove --check-mod <mod>` compiles the module, follows the behaviour's `script` to it and flags any API name it does not know; `BUST_SCRIPT_PROF=1` shows what its hooks cost.
