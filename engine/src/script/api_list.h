/* api_list.h — the scripts' engine API, declared once: every function of the bust.<table> tables, by topic (.claude/docs/engine/
 * CONTENT.md "The API"), with the host that implements it, its arguments and what it does. The hosts register their
 * functions from it (script/api.h bust_api_register), `--dump-api` prints it, the mod check flags a call to a name it lacks
 * and tools/dev/check_api_doc.py checks CONTENT.md lists it. A new function is added here and in its host, nowhere else. */
#ifndef BUST_SCRIPT_API_LIST_H
#define BUST_SCRIPT_API_LIST_H

/* BUST_API(owner, table, name, fn, arguments, what it does): owner the host (FX script/effect.c, STG script/stage_script.c,
 * OBJ and DRAW script/objects.c: the stage's sets and the effects', UI script/ui_style.c, SET script/mod_settings.c), table the bust.<table> it is in, name its name there,
 * fn its C function (f_<fn>). The tables: math (the EXE's arithmetic, matrices, rand() streams), mesh (the stage's nodes
 * and clips), dancer (the bodies, their props and places), light (the dancers' and the stage's lights), vram (copies within
 * and between the stage's textures), sound, view (the camera's last drawn view and the frame), immediate (polygons drawn at once from a stage behaviour's draw hooks), stage (the stage's state:
 * floor, panorama, clear, camera, chart), scene (the stage's retained sets), draw (the effects' retained sets), ui (a list style's drawing), settings (the settings, read). */
#define BUST_API_LIST \
	BUST_API(FX, math, sin, sin, "(a)", "the EXE's sine of a 4096-a-turn angle, 4096 = 1") \
	BUST_API(FX, math, cos, cos, "(a)", "the EXE's cosine") \
	BUST_API(FX, math, ratan2, ratan2, "(y, x)", "the EXE's ratan2: the angle of (x, y), 4096 a turn") \
	BUST_API(FX, math, sqrt0, sqrt0, "(v)", "the EXE's integer square root") \
	BUST_API(FX, math, idiv, idiv, "(a, b)", "C's division, truncated toward zero (0 for b = 0)") \
	BUST_API(FX, math, imod, imod, "(a, b)", "C's remainder, the dividend's sign (0 for b = 0)") \
	BUST_API(FX, math, asr, asr, "(a, n)", "an arithmetic shift right") \
	BUST_API(FX, math, s16, s16, "(v)", "v wrapped to a signed 16-bit value") \
	BUST_API(FX, math, s32, s32, "(v)", "v wrapped to a signed 32-bit value") \
	BUST_API(FX, math, u8, u8, "(v)", "v wrapped to an unsigned byte") \
	BUST_API(FX, math, u16, u16, "(v)", "v wrapped to an unsigned 16-bit value") \
	BUST_API(FX, math, rand, rand, "()", "the next value of the effect's rand() stream") \
	BUST_API(FX, math, rng, rng, "(seed)", "a rand() stream of its own: r:next(), r:set(state), r:state()") \
	BUST_API(FX, math, rotate, rotate, "(rx, ry, rz, x, y, z, scale)", "the offset x scale / 4096 through RotMatrix, each component rounded") \
	BUST_API(FX, math, rotate_xyz, rotate_xyz, "(rx, ry, rz, x, y, z, scale)", "as rotate, through Rx * Ry * Rz (the EXE's 0x8004bbb0)") \
	BUST_API(FX, math, shared_rng, shared_rng, "()", "the game's one rand() stream, nil without a battle") \
	BUST_API(STG, math, rotate_f, rotate_f, "(rx, ry, rz, x, y, z)", "(x, y, z) through RotMatrix (the engine's float rotation), not rounded") \
	BUST_API(STG, math, yaw_scale, yaw_scale, "(rx, ry, rz, yaw, scale, dx, dz[, out])", "RotMatrixY(yaw) then ScaleMatrix(scale / 4096) about the point r, moved by (dx, 0, dz) (the overlays' cosf /") \
	BUST_API(STG, math, mat_mul, mat_mul, "(a, b[, out])", "the product of two matrices, written into out when given (no table made)") \
	BUST_API(STG, math, mat_inv, mat_inv, "(m)", "the inverse of an affine matrix") \
	BUST_API(STG, math, transform, transform, "(m, x, y, z)", "the point through the matrix (f32)") \
	BUST_API(STG, math, rot_xyz, rot_xyz, "(rx, ry, rz, scale[, out])", "RotMatrix in x, y, z order x scale / 4096, no translation, written into out when given (no table made)") \
	BUST_API(STG, mesh, node_count, node_count, "()", "the stage mesh's nodes (0 before it loads)") \
	BUST_API(STG, mesh, hinge, hinge, "(node, rx, ry, rz[, parent])", "the node turned about its hinge, under the parent's pose when given") \
	BUST_API(STG, mesh, node_vertices, node_vertices, "(node)", "a type-3 (data) node's vertices { { x, y, z, pad }, ... }, or nil") \
	BUST_API(STG, mesh, turn_y, turn_y, "(node, angle)", "the node's rest turned about the world's y axis (scene.h BUST_POSE_TURN_Y)") \
	BUST_API(STG, mesh, set, set, "(node, { t = { x, y, z }, rot = { x, y, z }, scale = { x, y, z }, scale_div }) or (node, tx, ty, tz, rx, ry, rz[, sx, sy, sz[, scale_div]])", "the node's world (BUST_POSE_SET)") \
	BUST_API(STG, mesh, root_node, root_node, "(slot)", "the node of the mesh's root slot `slot`, or -1") \
	BUST_API(STG, mesh, node_translation, node_translation, "(node)", "the node's rest world translation, rounded { x, y, z }") \
	BUST_API(STG, mesh, clips_load, clips_load, "(entry)", "the clips of the stage archive's entry (negative: from the end, -1 the last)") \
	BUST_API(STG, mesh, clip_count, clip_count, "(handle)", "the clips a handle holds") \
	BUST_API(STG, mesh, clip_length, clip_length, "(handle, clip)", "its keyframes and its length in ticks (keyframes x rate)") \
	BUST_API(STG, mesh, clip_pose, clip_pose, "(handle, clip, keyframe, map, root_shift [, frac])", "stage nodes 0..#map-1 posed by the clip (node n takes the euler of group map[n]; node 0, a root, the root") \
	BUST_API(STG, mesh, hide, hide, "(node)", "the node is not drawn this frame") \
	BUST_API(STG, mesh, spin, spin, "(node, rx, ry, rz)", "RotMatrix over the rest linear part at the rest translation (BUST_POSE_SPIN)") \
	BUST_API(STG, mesh, node_world, node_world, "(node)", "its rest world matrix") \
	BUST_API(STG, mesh, subtree, subtree, "(node, m)", "the node and its subtree take m x their rest (BUST_POSE_SUBTREE)") \
	BUST_API(STG, mesh, under, under, "(node, parent[, rx, ry, rz])", "the node's local (its rotation replaced when given) under the parent's (-1 its own) world as posed this") \
	BUST_API(STG, mesh, world, world, "(node, m)", "the node's world is m (BUST_POSE_WORLD)") \
	BUST_API(STG, mesh, node_parent, node_parent, "(node)", "its parent node, -1 for a root") \
	BUST_API(FX, dancer, point, point, "(which, node, x, y, z) -> x, y, z", "a node-local point of a body in the world, nil when it cannot") \
	BUST_API(FX, dancer, hand, hand, "(which, cmd)", "the body's hand command's result") \
	BUST_API(FX, dancer, to_view, to_view, "(which, x, y, z)", "a world point in the body's view, or nil") \
	BUST_API(FX, dancer, prop, prop, "(on, px, py, pz, sx, sy, sz, rx, ry, rz)", "the dancer's prop: shown, placed, scaled and turned") \
	BUST_API(FX, dancer, prop2, prop2, "(on, px, py, pz, sx, sy, sz)", "the copy of the dancer's prop") \
	BUST_API(FX, dancer, deform, deform, "(k, on, z, squash)", "the target (1) or its companion (2): its z scale and y squash (4096 = 1)") \
	BUST_API(FX, dancer, pin, pin, "(k, v)", "the steering pin of the target (0) or its companion (1): 1 pinned, 2 restored") \
	BUST_API(STG, dancer, special, special, "()", "x, z and placement height (A_XFORM_T.y) of the special dancer (the later player's when both are), or nil") \
	BUST_API(STG, dancer, flag5, flag5, "(player)", "the dancer's flag 5 (a special pose's slot)") \
	BUST_API(STG, dancer, offset, dancer_offset, "(player, x, y, z)", "moves dancer `player` (1 or 2) by (x, y, z) from where the battle places it, until set again: the body, its") \
	BUST_API(STG, light, column, light_column, "(light, column, r, g, b)", "a column (1..3) of a light's colour matrix: a dancer's (1, 2), or the stage's light 0 (0") \
	BUST_API(STG, light, on, lights_on, "()", "whether the stage's light animation runs (the lights are on)") \
	BUST_API(STG, light, turn_y, lights_turn_y, "(d)", "every light's eulers turn about y by d while light 1's euler blend is idle (call before the lights' frame)") \
	BUST_API(STG, light, get, light, "(dancer[, bk, lcm])", "its light's back colour { r, g, b } and colour matrix (9, row-major), written into bk and lcm when given, or nil while the lights are off") \
	BUST_API(STG, light, set, set_light, "(dancer, bk, lcm)", "a dancer's light: back colour { r, g, b } and colour matrix (9, row-major)") \
	BUST_API(STG, light, prop, light_prop, "(on)", "the light set's prop retarget word (bust_light_anim_prop), while the lights run") \
	BUST_API(STG, vram, move_image, move_image, "(tim, sx, sy, w, h, dx, dy[, src_tim])", "the original's MoveImage onto a stage TIM's image from its own or src_tim's (one depth): VRAM halfwords from each image's origin") \
	BUST_API(STG, vram, copy_block, copy_block, "(tim, sx, sy, dx, dy, w, h[, src_tim])", "a block of the stage TIM's texture copied within it, or from another indexed stage TIM's texture as it stands") \
	BUST_API(STG, vram, clut_copy, clut_copy, "(src_tim, row, dst_tim[, dst_row])", "CLUT row `row` of a stage TIM as the TIM file holds it over row `dst_row` (default: the same row) of") \
	BUST_API(STG, vram, clut_cyclers, clut_cyclers, "(on)", "the stage's extracted CLUT cyclers run (true, the default) or stop, a script copying the rows itself") \
	BUST_API(STG, vram, texture, texture, "(archive, entry)", "a texture handle for screen_poly's `texture` (the entry with its own palette), or the shared effects sheet") \
	BUST_API(STG, vram, composed_texture, composed_texture, "(image_tim, clut_tim)", "a texture handle of a stage TIM's pixels with another's palette (freed with the stage), 0 on a failure") \
	BUST_API(FX, sound, cue, cue, "(cue[, slot])", "plays a sound cue (slot -1 the first free)") \
	BUST_API(FX, sound, voice, voice, "(slot, vol_l[, vol_r])", "sets a voice's volume") \
	BUST_API(STG, sound, play, cue, "(slot, cue)", "plays a stage sound cue in a voice slot (-1 the first free)") \
	BUST_API(STG, view, x_shift, x_shift, "()", "what the projection adds to x on a frame wider than the console's 512 (half the extra width), so the drawn") \
	BUST_API(STG, view, project, project, "(x, y, z)", "the world point through the overlay projection in this draw: sx, sy, depth, behind, flag_error, otz") \
	BUST_API(STG, view, screen_size, screen_size, "()", "the drawing space's width and height") \
	BUST_API(STG, view, screen_lines, screen_lines, "()", "the original's display lines, 256 on PAL, 240 on NTSC-U (game/region.h): a y in the original's screen is y *") \
	BUST_API(STG, view, project_camera, project_camera, "(x, y, z)", "the world point through the mesh projection under the stage camera: sx, sy (512-wide screen), depth, behind") \
	BUST_API(STG, immediate, world_quad, world_quad, "(p1, p2, p3, p4, u0, u1, v0, v1, tim, row[, blend[, shade]])", "from a draw or late_draw hook: a textured quad of world corners { x, y, z } in ring order, u0 at corners 1 and 4, v0 at corners 1 and 2") \
	BUST_API(STG, immediate, colour_quad, colour_quad, "(p1, p2, p3, p4, r, g, b[, blend]) or (p1, p2, p3, p4, colours[, blend])", "from a draw or late_draw hook: an untextured quad of world points in ring order (colours { { r, g, b } x 4 })") \
	BUST_API(STG, immediate, sprite, sprite, "(x, y, z, x1, x2, x3, x4, y1, y2, y3, y4, u0, u1, v0, v1, tim, row[, blend[, shade[, nearer]]])", "from a draw or late_draw hook: corner offsets from (x, y, z)'s screen point, u0 at corners 1 and 4, v0 at corners 1 and 2, nearer in OT bins") \
	BUST_API(STG, immediate, screen_poly, screen_poly, "{ x, y, u, v, colour or shade, depth, tim or texture or frame, row, blend }", "from a draw or late_draw hook: a screen polygon of 3 or 4 corners (colour { { r, g, b }, ... } a corner, depth one or a corner's)") \
	BUST_API(STG, stage, floor_grid, floor_grid, "()", "the floor's tiles across (0 without a floor)") \
	BUST_API(STG, stage, floor_rows, floor_rows, "(rows)", "the floor tiles' CLUT rows, grid order (row-major), or nil for the floor's own") \
	BUST_API(STG, stage, release_panorama, release_panorama, "()", "a held panorama (its after_wall) draws from now on") \
	BUST_API(STG, stage, pano, pano, "(layer, key, list)", "the instance's horizon panorama quads for a band layer and half key, kept until written again (a quad's scroll moves it with the drawn time)") \
	BUST_API(STG, stage, hold_panorama, hold_panorama, "()", "the panorama is not drawn until release_panorama()") \
	BUST_API(STG, stage, pano_form, pano_form, "(tall, scroll_div, scroll_mask)", "every band of the panorama in that form (model/panorama.h bust_pano_form)") \
	BUST_API(STG, stage, hold_clear, hold_clear, "()", "the stage's clear_tier colour is not applied from now on (the clear stays black)") \
	BUST_API(STG, stage, release_clear, release_clear, "()", "the stage's own clear colour again after hold_clear (KAPO's sky switched by the debug console)") \
	BUST_API(STG, stage, smooth, smooth, "()", "SMOOTH STAGE MOTION is on (scene.h smooth_props): a script may sample between its keys") \
	BUST_API(STG, stage, floor_row, floor_row, "(row)", "the CLUT row offset of every floor tile") \
	BUST_API(STG, stage, table, table, "(name)", "the stage's table of that name read from its overlay (extract/extract_tables.c), { v1, ... } (u16), or nil") \
	BUST_API(STG, stage, wind, wind, "(on)", "the stage's wind on the dancers' secondary motion") \
	BUST_API(STG, stage, chart, chart, "()", "the round's chart (.claude/docs/engine/CHARTS.md): beats, start_tick, total_ticks, ticks_per_beat, bpm and sections") \
	BUST_API(STG, stage, camera, camera, "() -> ex, ey, ez, tx, ty, tz, roll", "the camera's placement as last stepped (the director's, the stage path's, or the script's own while it holds") \
	BUST_API(STG, stage, set_camera, set_camera, "(ex, ey, ez, tx, ty, tz[, roll])", "the script holds the camera at this placement, in place of the director's cuts and the stage's path, until") \
	BUST_API(OBJ, scene, billboards, billboards, "(n[, opts])", "a set of n billboards the engine draws at the owning script's draw hook (CONTENT.md \"Retained objects\"); opts: bins, or { bins, otz, error, depth, turn, extent, anchor, rig, follow }; a handle") \
	BUST_API(OBJ, scene, billboard, billboard, "(set, i, x, y, z, u, v, w, h, scale, row, tim, texture, blend[, shade])", "billboard i of a set placed anew: its world point, texels, scale, CLUT row, stage TIM or texture and blend") \
	BUST_API(OBJ, scene, billboard_at, billboard_at, "(set, i, x, y, z[, turn[, a, b]])", "billboard i moved on this tick (drawn between its place before and this one), a turned set's turn and an extent set's extents with it") \
	BUST_API(OBJ, scene, billboard_extent, billboard_extent, "(set, i, a, b)", "an extent set's billboard i's extents, not blended") \
	BUST_API(OBJ, scene, billboard_turn, billboard_turn, "(set, i, turn)", "a turned set's billboard i's turn, not blended") \
	BUST_API(OBJ, scene, billboard_spawn, billboard_spawn, "(set, i, x, y, z[, turn[, a, b]])", "billboard i placed anew (a spawn): its next move blended from here after a move 1 or 2 ticks before") \
	BUST_API(OBJ, scene, billboard_swing, billboard_swing, "(set, i, cx, cz, rx, rz)", "a swing set's billboard i on the sines of its two angles") \
	BUST_API(OBJ, scene, billboard_scale, billboard_scale, "(set, i, scale)", "billboard i's scale (its half sizes from its texels' size)") \
	BUST_API(OBJ, scene, billboard_cell, billboard_cell, "(set, i, u, v, w, h)", "billboard i's texels") \
	BUST_API(OBJ, scene, billboard_depth, billboard_depth, "(set, i, less)", "a depth = \"ot\" set's billboard i drawn `less` bins nearer") \
	BUST_API(OBJ, scene, billboard_size, billboard_size, "(set, i, kx, ky)", "billboard i's half sizes kx / otz by ky / otz") \
	BUST_API(OBJ, scene, billboard_colour, billboard_colour, "(set, i, r, g, b)", "billboard i's colour") \
	BUST_API(OBJ, scene, billboard_row, billboard_row, "(set, i, row)", "billboard i's CLUT row") \
	BUST_API(OBJ, scene, billboard_texture, billboard_texture, "(set, i, tim, texture, blend)", "billboard i's stage TIM or texture and its blend") \
	BUST_API(OBJ, scene, billboard_show, billboard_show, "(set, i, on)", "billboard i drawn or not, as it is") \
	BUST_API(OBJ, scene, billboard_off, billboard_off, "(set, i)", "billboard i is not drawn") \
	BUST_API(OBJ, scene, quads, quads, "(n[, opts])", "a set of n world quads the engine draws at the owning script's draw hook; opts as billboards'; a handle") \
	BUST_API(OBJ, scene, quad, quad, "(set, i, p1, p2, p3, p4, u0, u1, v0, v1, tim, texture, row, blend[, back_u0, back_u1[, shade]])", "quad i of a set on: its corners, texels (another u range when it turns away), stage TIM or texture (\"frame\": the last frame), CLUT row and blend") \
	BUST_API(OBJ, scene, quad_row, quad_row, "(set, i, row)", "quad i's CLUT row") \
	BUST_API(OBJ, scene, quad_cell, quad_cell, "(set, i, u0, u1, v0, v1, tim, row)", "quad i's texels, stage TIM and CLUT row") \
	BUST_API(OBJ, scene, quad_shade, quad_shade, "(set, i, shade)", "quad i's grey") \
	BUST_API(OBJ, scene, quads_flip, quads_flip, "(set, du, dv, tim)", "every quad of the set drawn with its texels moved and from stage TIM tim (-1: its own)") \
	BUST_API(OBJ, scene, quad_colours, quad_colours, "(set, i, r, g, b, r2, g2, b2)", "quad i's top edge's colour and its bottom edge's (an untextured quad)") \
	BUST_API(OBJ, scene, quad_at, quad_at, "(set, i, p1, p2, p3, p4)", "quad i's corners moved on this tick (its colours and face point with them)") \
	BUST_API(OBJ, scene, quad_face, quad_face, "(set, i, x, y, z)", "quad i drawn only while the view's forward axis . the point >= 0") \
	BUST_API(OBJ, scene, quad_show, quad_show, "(set, i, on)", "quad i drawn or not, as it is") \
	BUST_API(OBJ, scene, quad_off, quad_off, "(set, i)", "quad i is not drawn") \
	BUST_API(OBJ, scene, lines, lines, "(n[, opts])", "a set of n lines the engine draws at the owning script's draw hook; opts as billboards' and style = \"taper\", width; a handle") \
	BUST_API(OBJ, scene, line, line, "(set, i, ax, ay, az, bx, by, bz, blend, r, g, b[, r2, g2, b2])", "line i placed anew between two world points, in one colour or from the first to the second") \
	BUST_API(OBJ, scene, line_at, line_at, "(set, i, ax, ay, az, bx, by, bz)", "line i's ends moved on this tick") \
	BUST_API(OBJ, scene, line_off, line_off, "(set, i)", "line i is not drawn") \
	BUST_API(OBJ, scene, tris, tris, "(n[, opts])", "a set of n gouraud triangles the engine draws (the nearest corner's otz, an optional edge line); a handle") \
	BUST_API(OBJ, scene, tri, tri, "(set, i, ax, ay, az, bx, by, bz, cx, cy, cz, blend, r1, g1, b1, r2, g2, b2, r3, g3, b3[, er, eg, eb])", "triangle i on: its corners and their colours, and its first edge's line colour") \
	BUST_API(OBJ, scene, tri_off, tri_off, "(set, i)", "triangle i is not drawn") \
	BUST_API(OBJ, scene, flares, flares, "(n[, { light, threshold, radius, aspect }])", "a lens flare and its n sparkles, drawn while the view's forward axis leans to the light; a handle") \
	BUST_API(OBJ, scene, flare_point, flare_point, "(set, i, x, y, z)", "sparkle i on at the world point") \
	BUST_API(OBJ, scene, cones, cones, "(n[, opts])", "n searchlight cones turning with the drawn time, their rings fading to a floor spot; a handle") \
	BUST_API(OBJ, scene, cone_show, cone_show, "(set, i, on)", "cone i drawn or not") \
	BUST_API(OBJ, scene, rig, rig, "(node)", "a rig on a stage node's rest frame, for sets drawn in its frame or following it; a handle") \
	BUST_API(OBJ, scene, rig_yaw_scale, rig_yaw_scale, "(rig, yaw, scale, dx, dz)", "the rig's yaw_scale about the node's rest point on this tick (smoothed between ticks)") \
	BUST_API(DRAW, draw, billboards, draw_billboards, "(n[, { turned = true }])", "an effect's set of n billboards (0x80035b50, or turned 0x80036c08) drawn into its quads every draw (CONTENT.md \"Retained objects\"); a handle") \
	BUST_API(DRAW, draw, billboard, draw_billboard, "(set, i, x, y, z, u, v, w, h, scale, bright, row[, opts])", "billboard i on, as bust.billboard takes them") \
	BUST_API(DRAW, draw, billboard_at, draw_billboard_at, "(set, i, x, y, z)", "billboard i's world point") \
	BUST_API(DRAW, draw, billboard_look, draw_billboard_look, "(set, i, u, v, w, h, scale, bright, row[, angle])", "billboard i's texels, scale, brightness, row and turn") \
	BUST_API(DRAW, draw, billboard_turn, draw_billboard_turn, "(set, i, angle)", "a turned set's billboard i's angle") \
	BUST_API(DRAW, draw, billboard_off, draw_billboard_off, "(set, i)", "billboard i is not drawn") \
	BUST_API(DRAW, draw, sprites, draw_sprites, "(n[, { mx, dx, bias, common, atlas }])", "an effect's set of n sprites: rectangles at a world point's screen point, half sizes numerators over its otz; a handle") \
	BUST_API(DRAW, draw, sprite, draw_sprite, "(set, i, x, y, z, kx, ky, u0, u1, v0, v1, shade, row, abr[, ya, yb[, mirror]])", "sprite i on: its point, half sizes kx / otz and ky / otz (y from ya to yb of it), texels") \
	BUST_API(DRAW, draw, sprite_shades, draw_sprite_shades, "(set, i, s0, s1, s2, s3)", "sprite i's corners' brightness") \
	BUST_API(DRAW, draw, sprite_off, draw_sprite_off, "(set, i)", "sprite i is not drawn") \
	BUST_API(DRAW, draw, quads, draw_quads, "(n[, { upto, bias, floor1, common, atlas }])", "an effect's set of n quads: four world corners projected at their otz's mean, or screen quads; a handle") \
	BUST_API(DRAW, draw, quad, draw_quad, "(set, i, x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, u0, u1, v0, v1, shade, row, abr[, flat[, view]])", "quad i on: its corners (0 1 / 2 3), texels, brightness") \
	BUST_API(DRAW, draw, quad_screen, draw_quad_screen, "(set, i, x0, y0, x1, y1, x2, y2, x3, y3, u0, u1, v0, v1, shade, row, abr, otz)", "quad i on as a screen quad: corners in pixels, its OT") \
	BUST_API(DRAW, draw, quad_back, draw_quad_back, "(set, i, u0, u1, v0, v1)", "quad i's texels when it turns away on the screen") \
	BUST_API(DRAW, draw, quad_off, draw_quad_off, "(set, i)", "quad i is not drawn") \
	BUST_API(DRAW, draw, bands, draw_bands, "(n[, { width }])", "an effect's set of n bands between two world points, width / otz wide at each end; a handle") \
	BUST_API(DRAW, draw, band, draw_band, "(set, i, ax, ay, az, bx, by, bz, ua, ub, v0, v1, row, abr)", "band i on between its two points") \
	BUST_API(DRAW, draw, band_off, draw_band_off, "(set, i)", "band i is not drawn") \
	BUST_API(DRAW, draw, discs, draw_discs, "(n[, { radius, aspect, bias }])", "an effect's set of n discs: 16 flat triangles round a world point, radius / otz across; a handle") \
	BUST_API(DRAW, draw, disc, draw_disc, "(set, i, x, y, z, r, g, b, r2, g2, b2, abr)", "disc i on at its point, the centre's colour to the rim's") \
	BUST_API(DRAW, draw, disc_off, draw_disc_off, "(set, i)", "disc i is not drawn") \
	BUST_API(DRAW, draw, ripples, draw_ripples, "(n, opts)", "an effect's set of n ripples: bands of the finished frame round a world point's screen x, rows shifted by a sine, with lines over them; a handle") \
	BUST_API(DRAW, draw, ripple, draw_ripple, "(set, i, x, y, z, phase, amp)", "ripple i on at the world point with its phase and amplitude") \
	BUST_API(DRAW, draw, ripple_off, draw_ripple_off, "(set, i)", "ripple i is not drawn") \
	BUST_API(SET, settings, get, settings_get, "(name)", "a mod's own setting (<mod>.<name>) or one of the engine's a script may read: a choice from 0 or the number; nil for another") \
	BUST_API(UI, ui, look, ui_look, "(key[, n])", "the first n numbers (1) of the look's `key`, 0 past its own") \
	BUST_API(UI, ui, has, ui_has, "(texels, palette)", "whether the disc's option art has that pair") \
	BUST_API(UI, ui, sprite, ui_sprite, "(texels, palette, row, x, y, u, v, w, h[, shade])", "a piece of the option art in palette row `row`, nothing without it") \
	BUST_API(UI, ui, pieces, ui_pieces, "(key, x, y)", "the look's `key` as packets: texels palette row, then dx dy w h u0 v0 u1 v1 each") \
	BUST_API(UI, ui, picture, ui_picture, "(texels, palette, x, y)", "the pick's value as the disc draws it") \
	BUST_API(UI, ui, fill, ui_fill, "(x, y, w, h, rgb)", "a flat rectangle") \
	BUST_API(UI, ui, pill, ui_pill, "(x, y, w, h[, rgb])", "a rounded plate in one colour") \
	BUST_API(UI, ui, section, ui_section, "(x, y, w[, shade])", "the GAME page's section plate, 16 high") \
	BUST_API(UI, ui, text, ui_text, "(s, x, y, font[, palette])", "text in one of the menus' fonts (0 to 3)") \
	BUST_API(UI, ui, width, ui_width, "(s, font)", "its width") \
	BUST_API(UI, ui, cell, ui_cell, "(font)", "its line's height") \
	BUST_API(UI, ui, fit, ui_fit, "(s, room, font)", "the text in capitals, cut to the room") \
	BUST_API(UI, ui, tick, ui_tick, "()", "the menus' clock, in ticks: a row that asks is drawn by its function again when it has moved on") \
	BUST_API(UI, ui, icon, ui_icon, "(button, x, y[, draw])", "the icon of \"confirm\" or \"stop\" in the set in force (none on a touch screen); its width; draw false measures") \
	BUST_API(UI, ui, tap_choice, ui_tap_choice, "(k, x0, y0, x1, y1)", "a click or a tap there picks the row's choice k") \
	BUST_API(UI, ui, tap_button, ui_tap_button, "(button, x0, y0, x1, y1)", "a click or a tap there presses \"confirm\" or \"stop\"") \
	BUST_API(UI, ui, tap_slider, ui_tap_slider, "(x, w, y0, y1, reach)", "the row's slider's track, for the pointer") \
	BUST_API(UI, ui, tap_row, ui_tap_row, "(x0, y0, x1, y1)", "the row's own target there, in place of the whole row (a part not to be tapped)") \
	BUST_API(UI, ui, clip, ui_clip, "([x0, x1])", "the drawings after it cut to the columns x0 to x1 (a strip that slides); without them, none") \
	BUST_API(UI, ui, tap_swipe, ui_tap_swipe, "(x0, y0, x1, y1)", "a drag sideways that starts there steps the row's value (to the left: the next); a tap there is the row's") \
	BUST_API(UI, ui, role, ui_role, "(name[, centred[, width[, height]]])", "what the row's next pieces are, for the UI record (\"name\", \"choice\"); centred: their plates hold their words in the middle; width and height: the size rules that decided them (\"fixed\", \"content\", \"shared\", \"fill\")") \
	BUST_API(UI, ui, open, ui_open, "(box[, w[, h]])", "opens a box of the row's layout tree, the open one's last child (the first: the root); its index. box: dir, width, height, w, h, pad, gap, align_x, align_y, float, ax, ay, fx, fy, dx, dy, scroll, share, clip") \
	BUST_API(UI, ui, close, ui_close, "()", "closes the open box") \
	BUST_API(UI, ui, leaf, ui_leaf, "(box[, w[, h]])", "a box without children, opened and closed; its index. w and h, given, take the place of the table's (one table for the boxes of a shape)") \
	BUST_API(UI, ui, layout, ui_layout, "(x, y, w, h)", "lays the tree out in that room, the root filling it; false when it was too big. The next ui.open begins another tree") \
	BUST_API(UI, ui, box, ui_box, "(index)", "x, y, w, h of a box of the tree laid out")

#endif
