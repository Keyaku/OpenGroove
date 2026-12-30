/* content.h — the content registries: what the scripts define, read once into C structs (CONTENT.md).
 *
 * The content scripts are generated from the disc's EXE by bust_content_extract into a directory outside the repo
 * (proprietary/scripts/pal by default) and are the source the engine reads; hand-written scripts on the module path come
 * first and may wrap or override them. */
#ifndef BUST_SCRIPT_CONTENT_H
#define BUST_SCRIPT_CONTENT_H

#include "../format/assets.h"
#include "../format/xa.h"
#include "../game/exe.h"
#include "../game/roster.h"
#include "../model/light.h"
#include "../model/stage_anim.h"
#include "script.h"

enum {
	BUST_CONTENT_STAGES = 12,   /* the disc's stages, ids 0..11 */
	BUST_CUSTOM_SLOTS = 9,      /* custom stages in new roster slots, ids 12.. (script/custom_stage.h): the debug stage and 8 */
	BUST_STAGES_MAX = BUST_CONTENT_STAGES + BUST_CUSTOM_SLOTS,
	BUST_CONTENT_CHARTS = 24 + 2 * BUST_CUSTOM_SLOTS,   /* the disc's 24 streams, then two per custom slot */
	BUST_CONTENT_CHART_CODES = 64,   /* the disc's longest stream has 13; an authored chart ([sections]) may take them all */
	BUST_CHART_SECTION_NAME = 16,
	BUST_DANCER_SOUNDS = 24,
};

/* A chart (the stream at 0x80051530[i]): the beat table's header and the move codes up to the -1 marker. */
typedef struct {
	int start_tick;      /* hw[0]: the tick of beat 0 */
	int total_ticks;     /* hw[1]: M, the ticks the N beats span */
	int beats;           /* hw[2]: N */
	int packed;          /* hw[3]: the first countdown is its low byte + 1 */
	u16 codes[BUST_CONTENT_CHART_CODES];
	int code_count;
	/* an authored chart's section names ([sections], .claude/docs/engine/CHARTS.md): [0] the lead-in's, [k] code k - 1's,
	 * [code_count + 1] the tail's; "" where none (every disc chart) */
	char names[BUST_CONTENT_CHART_CODES + 2][BUST_CHART_SECTION_NAME];
} bust_chart_def;

enum {
	BUST_CONTENT_FLOOR_TILES = 1024,
	BUST_CONTENT_FLOOR_SKIP = 0xff,
};

/* The stage's floor as its overlay builds it (computed by running the overlay's setup and frame functions,
 * extract/extract_floor.c): a grid of `cols` x `rows` square tiles of `step` from (x0, z0) on y = 0; per tile (row-major)
 * its four (u, v) at the corners (x0, z0) (x1, z0) (x0, z1) (x1, z1) and its CLUT row in the TIM, or
 * BUST_CONTENT_FLOOR_SKIP; one TIM; the colour a constant `rgb` (colour 0) or the GTE's NCDS of `normal` and base
 * colour `rgb` under the stage's light 0 (colour 1). */
typedef struct {
	bool present;
	s16 x0, z0, step;
	u8 cols, rows, colour;
	s8 tim;              /* the stage TIM; -1 - k: a custom stage's image k (app/custom_stage.h) */
	bool eye_above;      /* the overlay draws it only while the camera's eye y (0x80061474) is not negative */
	u8 rgb[3];
	s16 normal[3];
	/* the tiles' arrays, one block of 10 bytes a tile at `uv` (bust_floor_def_tiles; the definition's own) */
	u8 *uv;              /* 8 a tile */
	u8 *clut_rows;
	u8 *bins;            /* the tile's word +0x1e: the overlay links it at bin 4095 - word (FRIE 0x801e1be8) */
} bust_floor_def;

/* The block of a floor's `tiles` tiles, zeroed, in place of the one it had; false without memory (no arrays then). */
static inline bool bust_floor_def_tiles(bust_floor_def *const d, int const tiles)
{
	bust_free(d->uv);
	d->uv = tiles > 0 && tiles <= BUST_CONTENT_FLOOR_TILES ? bust_calloc((size_t)tiles, 10) : NULL;
	d->clut_rows = d->uv ? d->uv + 8 * (size_t)tiles : NULL;
	d->bins = d->uv ? d->uv + 9 * (size_t)tiles : NULL;
	return d->uv != NULL;
}

enum {
	BUST_CONTENT_RETARGETS = 8,
	BUST_CONTENT_TABLES = 24,
};
/* The overlay bytes a stage's disc descriptors read (CONTENT.md "Disc descriptors"), from the generated [disc_bytes]: runs at
 * their offset in this edition's overlay, so the descriptors resolve without opening the overlay. */
enum {
	BUST_DISC_BYTES = 512,
	BUST_DISC_SPANS = 32,
};
typedef struct {
	u8 bytes[BUST_DISC_BYTES];
	struct { u32 off; u16 len, at; } span[BUST_DISC_SPANS];   /* overlay offset, length, position in `bytes` */
	int count;
} bust_disc_bytes;
enum {
	BUST_CONTENT_CYCLERS = 32,
	BUST_CONTENT_LAYERS = 4,        /* a stage's [layer] sections */
	BUST_CONTENT_LAYER_OVER = 8,    /* a layer's upper nodes */
	BUST_CONTENT_TEXEL_MOVES = 64,
	BUST_CONTENT_TABLE_MAX = 64,
};

/* A named array of overlay data a stage's own code reads (extract/extract_tables.c: the panoramas'). */
typedef struct {
	char name[24];
	int count;
	u16 v16[BUST_CONTENT_TABLE_MAX];
	u8 v8[BUST_CONTENT_TABLE_MAX];   /* the same values as bytes (the tables of bytes) */
} bust_table_def;

/* One light of a stage's initial set (scene_lights_set's arguments, extract/extract_lights.c): its colour matrix and back
 * colour, and either its direction as the two euler triples (has_dir 0) or as a matrix (has_dir 1). */
typedef struct {
	s16 lcm[9];
	u8 bk[3];
	int has_dir;
	s16 e0[3], e2[3];
	s16 dir[9];
} bust_light_def;

/* [0] and [1] the dancers' lights 1 and 2, [2] light 0, the stage context's. */
typedef struct {
	bool present;
	bust_light_def light[3];
} bust_lights_def;

/* The stage's sound banks (stage_load's rule): the SEDT entry, the banks always opened (bank 0 for the stages in the mask
 * 0xc07) and the banks one is picked from. */
typedef struct {
	bool present;
	int entry;
	int always[8], always_count;
	int pick[8], pick_count;
} bust_stage_sounds_def;

enum { BUST_CONTENT_MODULE_PARAMS = 32 };

/* A stage module's parameter (data/stages [module]: key = n or n n ...). */
typedef struct { u8 module, n; char key[20]; s32 v[12]; } bust_module_param;

typedef struct {
	int id;
	int base;            /* the disc stage whose data a custom slot borrows (camera, file, overlay); its own id for a disc stage
	                      * and for a stage of its own (no disc base, .claude/docs/engine/STAGES.md) */
	bool own;            /* a stage of its own: no disc file; its mesh, camera, chart, lights and floor all from its package */
	bool fallback;       /* the engine's debug stage: the fallback of a round whose stage is missing or fails; not a Story venue */
	char name[32];       /* a custom slot's display name ("" for a disc stage: its art names it) */
	char code[8];        /* the stage file's name part (ST_<code>.DFS); a custom slot's own code */
	char song[48];       /* the stage's song title in text (data/stages [stage] song; "" none): the BGM test's fallback where the art names it */
	char file[32];       /* the English stage file (0x80059a50[id]) */
	int master;          /* the stage's master volume (stage_volume_table 0x80054fc0; 0x50 the loudest and the default) */
	int alt_volume;      /* the CD volume factor of the alternate song, over the song's 0xe1 (beat_table_build 0x80025404..0x80025420) */
	int music_channel;   /* the XA channel: the stage id */
	int alt_channel;     /* the instrumental song: the stage id + 0x10 */
	int chart, alt_chart;   /* the chart ids: the stage id, + 12 with the alternate song (a custom slot: 24 + 2 k, + 1) */
	bust_floor_def floor;
	bust_lights_def lights;
	bust_lights_def lights_alt;   /* [lights_alt]: the set the setup takes when dancer slot 0 is the CPU (ROBO's), else not present */
	bust_stage_sounds_def sounds;
	u8 shadows;                    /* bust_shadows: who casts a planar shadow (render_driver 0x80031570) */
	u32 modules;                   /* 1 << bust_stage_module: the engine modules the stage runs (data/stages) */
	/* data/stages traits: world_div the world's scale divisor for the dancers (scale, steering radius, offsets);
	 * markers: the dancers home at node `node`'s first two vertices x scale / 4096 (dancer_ctrl_setup 0x800308a4) */
	int world_div;
	/* data/stages camera: `special` runs the camera director's special-stage rules (the EXE's stage-11 tests: the special
	 * dancer's paths, the nearer random distances, five / four picks); dview_cameras: the Dance View's extra rows, the
	 * stage camera bin's sections from `first` (count 0: none) */
	bool camera_special;
	int needs_clear;   /* data/stages needs_clear: the clear flag the versus picker needs (0 clear_a, 1 clear_b; -1 none; 0x800a34f0) */
	int stage_depth;   /* data/stages stage_depth: its faces' ordering-table buckets farther than the dancers' (ROBO's 0x24) */
	bool versus;       /* data/stages versus: the versus picker offers it at all (0: never, ROBO's: no bit 11 in 0x800a34f0) */
	struct { int first, count; } dview_cameras;
	int floor_sort;   /* data/stages floor_sort: the floor tiles' OT offset from their own depth (-1: the farthest bin) */
	struct { bool on; int node; s32 scale; } markers;
	/* the modules' parameters: a module entry { "name", key = n or { n, ... } } (bust_stage_module_param) */
	bust_module_param param[BUST_CONTENT_MODULE_PARAMS];
	int param_count;
	/* the scripted behaviours (data/stages [behaviour], script/stage_script.h): their modules,
	 * and each entry's index in the stage's list (its parameters are the entry's table) */
	char scripts[8][48];
	int script_entry[8];
	int script_count;
	u16 cue_remap[16][2];          /* the dancers' clip sound cues this stage plays as its own {cue, replacement} */
	int cue_remap_count;
	/* the overlay's light retargets: target values it copies for lights 1 and 2 on a trigger (extract/extract_lights.c) */
	bust_light_retarget retargets[BUST_CONTENT_RETARGETS];
	int retarget_count;
	bust_table_def *tables;         /* a block of table_count (BUST_CONTENT_TABLES at the most), the definition's own */
	int table_count;
	bust_disc_bytes disc;           /* the disc descriptors' bytes (extract/extract.c) */
	/* VRAM schedules a custom stage writes ([cycler], [texel_moves]): CLUT cycles and texel moves */
	bust_clut_cycler *cyclers;      /* a block of cycler_count (BUST_CONTENT_CYCLERS at the most), the definition's own */
	int cycler_count;
	/* data/stages [layer]: node `under` is painted under the nodes `over` whatever the sort says, under the REFINED
	 * depth (scene.h bust_scene.layers) */
	struct { int under, over[BUST_CONTENT_LAYER_OVER], over_count; } layers[BUST_CONTENT_LAYERS];
	int layer_count;
	bust_texel_move texel[BUST_CONTENT_TEXEL_MOVES];
	int texel_count;
} bust_stage_def;


enum { BUST_CONTENT_HAND_SWAPS = 32 };

/* A hand swap: the clip command `cmd` relinks body node `parent`'s first child to node `child` (the dancer overlay's
 * char_event_a hook, computed by running it: extract/extract_hands.c). */
typedef struct {
	u16 cmd;
	u8 parent, child;
} bust_hand_def;

/* A shadow-list write: the command `cmd` (a clip's hand command, or the rig command of a carried companion's release) puts
 * body node `node` under shadow piece `piece` (the same hook, its byte stores into CharStruct + 0x36d2). */
enum { BUST_SHADOW_PIECES = 20 };
typedef struct {
	u32 cmd;
	u8 piece, node;
} bust_shadow_write;

/* An eye-blink copy: hand command `cmd` (0x65..0x6a, issued by the overlay's blink: state 0 open, 1 half, 2 closed, + 3
 * for the second copy) moves a w x h texel block from the dancer's own TIM `src_tim` at (sx, sy) to own TIM `dst_tim` at
 * (dx, dy) (MoveImage 0x8004d198 in VRAM, 4bpp: x in texels = halfwords x 4). */
enum { BUST_CONTENT_BLINKS = 16 };
typedef struct {
	u16 cmd;
	u8 src_tim, dst_tim;
	s16 sx, sy, w, h, dx, dy;
} bust_blink_copy;

/* The rig: the dancer's node tree as the loader and its overlay leave it, and what the hand commands change in it. Per
 * node: its first child and next sibling (node ids, -1 none), the node whose local matrix it uses (`mat`: the clip's
 * rotation of that node's group; WorkCel + 0x28) and the node whose rest values it carries (`rest`: its first 0x28 bytes,
 * the rest euler, scale and translation). A write sets one of those fields of a node when a hand command runs. */
enum {
	BUST_RIG_NODES = 64,
	BUST_RIG_WRITES = 192,
};
enum { BUST_RIG_CHILD = 0, BUST_RIG_SIBLING, BUST_RIG_MAT, BUST_RIG_REST };
typedef struct { s8 child, sibling, mat, rest; } bust_rig_node;
typedef struct { u32 cmd; u8 node, field; s8 value; } bust_rig_write;

/* A dancer: the files the loader opens (the EXE's tables 0x80059510.. / 0x80059970..: [costume][side], the texture file
 * in PLAYER1E / PLAYER3E, the mesh and animation file in PLAYER2 / PLAYER4) and the model scale (0x80055950[id]). */
typedef struct {
	int id;
	char code[8];
	int scale;                     /* 4096 = 1.0 */
	char texture[2][2][32];        /* [costume A/B][player 1/2] */
	char mesh[2][2][32];
	bust_hand_def hands[BUST_CONTENT_HAND_SWAPS];
	int hand_count;
	s8 node_map[30];               /* WorkCel node -> clip node group, -1 = not clip-driven (the overlay's init) */
	u8 shadow_nodes[BUST_SHADOW_PIECES];   /* the body node each shadow piece follows after the init and post-build (+0x36d2) */
	int shadow_count;
	u8 head_nodes[2];              /* CharStruct + 0x36f2 / 0x36f3 after the init: the head node ids */
	bust_shadow_write shadow_writes[BUST_CONTENT_HAND_SWAPS];
	int shadow_write_count;
	int voices[4];                 /* the voice banks: SEDT entries of the texture file, opened in this order */
	u16 announce[2];               /* the announcer's name cues (0x80059bd0[id]): first as player 1, second as player 2 */
	u16 cue_chance[4][2];          /* clip sound cues played one time in n {cue, n} (anim_tick's rand() & 3 test) */
	int cue_chance_count;
	u16 cue_dview_off[4];          /* clip sound cues the Dance View does not play */
	/* the special move's voice (special_move_voice 0x80026bdc): one of `count` cues from `first` at random (count 0: none) */
	struct { u16 first; int count; } special_voice;
	/* the EXE's signature table row (0x80054e20, fn_80026ae4): one time in ten a scored move of that row's three queues
	 * reaction 0x19 (-1 none) */
	int signature_row;
	/* the steal's clip when the dancer is the attacker (bust_score_move_result): replaces the EXE's attack_anim entry and
	 * its expression (-1: the table's) */
	int steal_clip;
	/* the dancer the ladder's mirror rule takes this one for (the opponent's costume flips on a match; "" itself) */
	char mirror_as[8];
	char ending[16];               /* the ending movie (the ADVER overlay's table 0x800ae2bc; "" none: on to the credits) */
	int announce_p2;               /* which announce cue names the dancer as player 2 against another dancer (default 1) */
	int loading_name_x[2];         /* the loading page's name centres, player 1 and player 2 (default 0x180, 0x80) */
	int cue_dview_off_count;
	int aim_plus_scale;            /* the camera's aim height lifted by the placement scale (the placement init, 0x80032364) */
	/* the attack effect's art (game/attack.c): its texture's entry in the texture file, the frame table {u, v} the overlay
	 * reads, the texture's page origin; attack_tex -1 without a port */
	int attack_tex;
	bool attack_common;            /* the effect draws from the shared effects sheet instead (attack_tex -1) */
	u8 attack_uv[14][2];
	u8 attack_origin[2];
	s16 attack_vec[2][3];          /* model-space offsets through a node (STRI's beam ends) */
	u8 attack_rows[4];             /* a palette row per frame (STRI's sparks) */
	s16 attack_tab[14];            /* a per-dancer table of the overlay (GAS: the prop's height scale / 4) */
	s16 attack_cells[16][4];       /* {u, v, w, h} cells of the overlay (GAS's smoke) */
	s16 attack_points[4][3];       /* offsets through a node (GAS's smoke) */
	bust_blink_copy blinks[BUST_CONTENT_BLINKS];
	int blink_count;
	bool blink_b;                  /* the blink also runs in costume B (the overlays test CharStruct + 4) */
	u8 frame_rands;                /* rand() draws the overlay's per-frame makes after its blinkers, their results unused (HIRO 1) */
	u8 palette_copies[4][3];       /* {own TIM, source row, target row} copied at the round's start */
	int palette_copy_count;
	int voice_count;
	bool has_node_map;
	/* the companion's node map: the overlay's own init for it (SYOW's pet: dancer 12's init in her overlay, 0x801daa68) */
	bust_rig_node rig[BUST_RIG_NODES];
	int rig_count;                 /* 0: no rig (the file's tree and the hand swaps) */
	bust_rig_write rig_writes[BUST_RIG_WRITES];
	int rig_write_count;
	s8 companion_node_map[30];
	bool has_companion_node_map;
	/* the committed wiring (engine/scripts/data/dancers): the dancer's companion, a second body built from the
	 * model file's entry `entry` (dancer_build 0x80039524): `rig` the dancer whose scale (and, without its own map, node map)
	 * it takes; mode FOLLOW plays the dancer's clips at its own home (SYOW's pet), MIRROR copies the dancer's posed
	 * skeleton `offset` beside it and, on `pair_clip`, turns by `pair_turn` (KAPO's partner) */
	struct {
		bool on;
		char rig[8];
		int mode;
		int entry;
		s32 home[2];
		s32 offset;
		int pair_clip;
		s32 pair_turn;
		/* carried: hidden until hand command release_cmd with the dancer's combo at least release_combo (not in the Dance
		 * View): then the dancer's rig takes release_rig, the companion starts at node release_node's world point, cue
		 * release_cue, and drops: y -= (count - slide_lift) a frame (count += dt), x moves slide_x a tick outward */
		bool carried;
		u32 release_cmd, release_rig;
		int release_combo, release_node, release_cue;
		s32 slide_lift, slide_x;
	} companion;
	/* dangling pieces (FRIE's and KERY's own pose walkers, 0x801db468 / 0x801db618 -> 0x801dac68 / 0x801dae04): each
	 * piece node's y axis is aimed from a tip point up to its origin (plus 1 / (4k + 4) of the node before's), the tip
	 * held off the plane through `plane` (its z axis, offset by z / `div`) and kept above the floor, then put back
	 * ~197 units down the new axis; `wind`: pushed in -x on FRIE's stage once its third light set is on */
	struct {
		int kind;                  /* BUST_DANGLE_* */
		int count;
		struct { int node, plane, div; } piece[6];   /* plane -1: none */
		bool floor_first;          /* the floor clamp before the plane test (KERY), else on the new tip (FRIE) */
		bool wind;
		s32 tip;                   /* the tip's distance factor (0x1889: ~197 units; SYOW's 0x3113) */
		int chain;                 /* the node before's y axis weighs 1 / (chain x k + 4) */
		int ref;                   /* TAIL: the node whose z axis twists the aim (KITY 0); SPRING: the lean's node (SYOW 12) */
		s32 wind_push;             /* the wind's constant push (0x3c; SYOW's 0x140) and the sway's shift of the sine (8; SYOW's 6) */
		int wind_shift;
	} dangle;
	/* turning nodes (STRI's hook 0x801db648 / per-frame 0x801db9b8): hand command `on` starts node `node` turning about x
	 * from its rest rotation (its angle from 0, `rate` a tick), `off` stops it */
	struct { int count; struct { u32 on, off; int node; s32 rate; } node[2]; } spin;
	/* a hand command that copies one palette row of the dancer's own texture over another (STRI's 0x456..0x459 through
	 * MoveImage: a holstered gun's row blanked while it is in the hand, put back at a clip's start) */
	struct { int count; struct { u32 cmd; u8 source, target; } row[8]; } palette_swap;
	u32 clip_start[4];   /* data/dancers `clip_start`: hand commands every clip start issues (dancer_ctrl_tick 0x800319c8) */
	int clip_start_count;
	struct { bool on; u32 cmd; s32 amount; } camera_shake;   /* a hand command that shakes the camera (cam_shake 0x80061404) */
	/* the traits (data/dancers; .claude/docs/engine/CONTENT.md "Hand-written data") */
	struct { s32 x, y; } stand;    /* dancer_ctrl_setup 0x800308a4: the home's |x| (0x310 without the trait) and y */
	/* a couple (a mirror companion danced beside): on the markers x + marker_x; in the Dance View x -/+dance_view_x; the
	 * camera frames the midpoint with the partner partner_x outside; a prop dropped on it lands pair_shift outside; the combo
	 * effects take the couple's side shift (fx_start) */
	struct { bool on; s32 marker_x, dance_view_x, partner_x, pair_shift; } couple;
	/* the special dancer, when it is the giant (app/battle.h bust_battle_giant_rule: the CPU's in the original): stands at
	 * the origin on a marker stage, starts raise up, its anim ready_anim plays clip ready_clip from the ground; the giant
	 * casts the special-shadow stage's shadow and the stage's robots follow it */
	struct { bool on; int ready_anim, ready_clip; s32 raise; } special;
	/* the result shot (camera_select 0x80017a1c): on clip `clip` the cut picks between `swap` = 1 the far pair, 2 the far and
	 * both, 0 the second pair without swapping; clip -1: none */
	struct { int clip, swap; } result_shot;
	char select_name[24];          /* the 1P select's list name when the art has none ("" none) */
	char author[48];               /* who made the dancer (its file's `author`, else its mod's): shown by its picture in the selects ("" none) */
	char name[24];                 /* the dancer's name in text (data/dancers [dancer] name): the fallback where the art names it */
	/* the roster (.claude/docs/engine/CONTENT.md "The roster"): `stage` the code of the stage the dancer dances on where it has none
	 * of its own code (data/dancers; the original's mode22_init for the two secret dancers), `rules` the dancer whose rule
	 * rows it uses, `base` the dancer a custom one copies; stage_id the resolved stage (every dancer of the roster has one) */
	char stage[8], rules[8], base[8];
	int stage_id;
	bool props;                    /* the loader's prop chain (0x8003586c): the model file's entry 2 is a prop mesh */
	/* the record's unlock flags (game/records.h: 0 = unlock_char5 +0x12, 1 = unlock_char3 +0x13): the flag the dancer's clear
	 * sets once both clear flags are set, the flag the dancer needs to be picked (-1 none) */
	int sets_unlock, needs_unlock;
	/* the clear flag the dancer needs to be picked (0 clear_a, 1 clear_b; -1 none): the selects' lock masks 0x800a34ee */
	int needs_clear;
	/* the attack effect (data/dancers attack_effect): the script that runs it (script/effect.h); its parameters
	 * are the rest of the table, read by the script */
	struct { char script[48]; } attack_effect;
	/* as an effect's target (data/dancers target; game/attack.h bust_attack_body) */
	struct { bool beam_ground, squash_companion; s32 head_offset[3], prop_scale_add, squash_floor; } target;
	/* a glTF dancer (.claude/docs/engine/CONTENT.md "glTF dancers"): its body and clips from a .glb per costume (A, B; "" for both:
	 * the disc's mesh files), read with `model_unit` engine model units per glTF unit; `clip_anim` the [clips] table's
	 * animation name by clip slot ("" the slot's default; BUST_DANCER_CLIP_SLOTS slots, model/dancer_gltf.h) */
	char model[2][256];
	/* a glTF dancer's own sounds ([sounds: cue file volume], .claude/docs/engine/CONTENT.md "glTF dancers"): the cue ids its clips'
	 * voice events play, each a FLAC or WAVE, 0..127 */
	int sound_count;
	u16 sound_cue[BUST_DANCER_SOUNDS];
	u8 sound_volume[BUST_DANCER_SOUNDS];
	char sound_file[BUST_DANCER_SOUNDS][256];
	f32 model_unit;
	bool model_smooth;             /* [dancer] skinning = smooth: blended vertices (default rigid, as the original's bodies) */
	char clip_anim[84][32];
} bust_char_def;

enum { BUST_COMPANION_FOLLOW = 1, BUST_COMPANION_MIRROR = 2 };
enum { BUST_DANGLE_PENDULUM = 1, BUST_DANGLE_TAIL, BUST_DANGLE_SPRING };

/* The move id -> clip tables (dancer_cmd's, EXE 0x80055884..; the same for every dancer): the command moves 0..35, the
 * 15 context alternates {base, alt, cond0, cond1} (the alternate plays when the current clip is cond0 or cond1), the
 * solos (ids 50-52, 60-62, 70-72 in that order), the states (ids 100..179; 0xff unused) and the two-part moves' clips
 * (ids 200+: (id + 0x38) & 0xff indexes them; 0xff unused). */
typedef struct {
	bool present;
	u8 command[36];
	u8 alt[15][4];
	u8 solo[9];
	u8 state[80];
	u8 pair_a[8], pair_b[8];
} bust_moves_def;

/* The frontend: the EXE's four UI fonts, the credits' font, the Dance View's text and layout (VIEW.DBI) and the option
 * screen's pages (ADVER.DBI's page handlers run for every discrete state). English (language 0) only. */
enum {
	BUST_FONT_GLYPHS = 160,
	BUST_VIEW_MOVES = 66,
	BUST_UI_STR = 32,
	BUST_OPT_PRIMS = 32768,   /* the Japanese pages draw their frames from ~300 small sprites a state */
	BUST_OPT_TEXTS = 2048,
	BUST_OPT_SFX = 37,   /* the SE TEST's values: the resident bank's cues 0..0x24 */
};

enum {
	BUST_OPT_SEMI = 0x80,
	BUST_OPT_FLAT = 0xff,
};
/* A textured rectangle: the palette's material `mat` (its CLUT column; 0 Titlebar, 3 the label sheet, 8.. the Option.tim
 * copies) and row, the texels' material `tmat` (the packet's draw-mode tpage: OPTION.DFS entry tmat + 1), texture window
 * (exclusive; u0 > u1 mirrors). */
typedef struct { s16 x, y, w, h; u16 u0, v0, u1, v1; u8 mat, row, tmat; } bust_opt_prim;
/* tmat's flag: the packet is semi-transparent (its draw mode's rate); mat BUST_OPT_FLAT: a flat quad, its colour u0, v0, u1 */
typedef struct { s16 x, y; char s[BUST_UI_STR]; u8 font, pal; } bust_opt_text;
typedef struct { u16 pfirst, pn, tfirst, tn; } bust_opt_state;

typedef enum {
	BUST_VIEW_S_ROUTE, BUST_VIEW_S_NO_FMT, BUST_VIEW_S_SPEED, BUST_VIEW_S_CAMERA, BUST_VIEW_S_RANDOM, BUST_VIEW_S_CAMERA2,
	BUST_VIEW_S_MOVE, BUST_VIEW_S_DISPLAY, BUST_VIEW_S_CROSS_LABEL, BUST_VIEW_S_ZOOM_OUT, BUST_VIEW_S_ZOOM_IN, BUST_VIEW_S_BACK,
	BUST_VIEW_LABELS
} bust_view_label;

typedef struct {
	bool present;
	/* the fonts: the cell height, the face {u base, v base, palette row base} and the glyphs {u, v, w} from 0x20 (u 0xff: none) */
	u8 font_cell[4];
	s16 font_face[4][3];
	u8 font_glyph[4][BUST_FONT_GLYPHS][3];
	u8 credit_glyph[96][4];        /* {u, v, w, h} from 0x20 (w 0: a gap) */
	s8 credit_emblem_off[45][2];   /* the extra codes 0xb1..0xdd: {dx, dy} of their picture from the pen (ENDING 0x8009ef14) */
	char view_move_name[BUST_VIEW_MOVES][BUST_UI_STR];
	u8 view_move_id[BUST_VIEW_MOVES], view_move_beats[BUST_VIEW_MOVES], view_preset_base[8];
	char view_label[BUST_VIEW_LABELS][BUST_UI_STR];
	s16 view_x_label, view_x_display, view_x_cross, view_x_onoff, view_x_onoff_free;
	s16 view_cam_pos[10];
	/* the option pages' sprites and texts: blocks of their counts (the international pages hold 1,436 sprites, the
	 * Japanese ones BUST_OPT_PRIMS' order), the content's own */
	bust_opt_prim *opt_prims;
	bust_opt_text *opt_texts;
	int opt_prim_count, opt_text_count;
	bust_opt_state opt_page0[4];   /* by cursor */
	bust_opt_state opt_page1[32];  /* cursor + 8 alt + 16 mono */
	bust_opt_state opt_page2[18];  /* cursor + 3 difficulty + 9 prompts */
	bust_opt_prim opt_tests[12][2];/* the test-music label by track (one or two sprites) */
	u8 opt_test_count[12];
	u8 opt_test_xa[12];            /* the test track's XA channel (+ 0x10 for the instrumental), by label */
	bust_opt_text opt_sfx[BUST_OPT_SFX];   /* the SE TEST's name by value (the value is the cue it plays) */
	bool opt_available;   /* the disc's option screen was extracted (not from the Japanese edition, whose ADVER is other
	                       * code: OPTIONS > SOUND then opens the port's page, data/menus/sound.bdat) */
} bust_ui_def;

/* The stage behaviours still in C (data/stages names them; the others are scripts, script/stage_script.h): panorama
 * (the horizon band's geometry and textures; its content is a script's), clear_fade (the clear colour blended through three colours with the tier), clear_tier (a clear colour from a tier on). */
typedef enum {
	BUST_MOD_PANORAMA, BUST_MOD_CLEAR_FADE, BUST_MOD_CLEAR_TIER,
	BUST_MODULES
} bust_stage_module;

/* Who casts a planar shadow on a stage: every dancer, no one, or only the special actors (CharStruct + 2 == 11, with the
 * flag + 5 set). */
typedef enum { BUST_SHADOWS_ALL, BUST_SHADOWS_NONE, BUST_SHADOWS_SPECIAL } bust_shadows;

typedef struct {
	bool loaded;
	bust_ui_def ui;
	bust_moves_def moves;
	bust_stage_def *stage[BUST_STAGES_MAX];   /* each a block of its own, NULL where none is defined: read through bust_content_stage_def */
	int stage_count;     /* the disc's twelve, then the custom slots */
	bust_chart_def chart[BUST_CONTENT_CHARTS];
	bust_char_def *character[BUST_ROSTER_MAX];   /* a defined dancer's, its own block; read through bust_content_dancer */
} bust_content;

/* Dancer `id`'s definition in the content: an empty one (no code) for an id it does not define. */
bust_char_def const *bust_content_dancer(bust_content const *c, int id);
/* Stage `id`'s definition in `c`, empty (no code) where it defines none. */
bust_stage_def const *bust_content_stage_def(bust_content const *c, int id);

/* The stage's light retargets (`*out` points at `count` records). */
int bust_content_light_retargets(char const *code, bust_light_retarget const **out);

/* A stage's named table (`count` entries), or NULL. */
u16 const *bust_content_table16(char const *stage_code, char const *name, int *count);
u8 const *bust_content_table8(char const *stage_code, char const *name, int *count);

/* Whether the stage with this code runs the module. */
bool bust_stage_has_module(char const *stage_code, bust_stage_module m);
/* Module m's parameter `key` on the stage: its values into out (at most max), the count; 0 when absent. */
int bust_stage_module_params(char const *stage_code, bust_stage_module m, char const *key, s32 *out, int max);
/* Its first value, or `def`. */
s32 bust_stage_module_param(char const *stage_code, bust_stage_module m, char const *key, s32 def);

/* The dancer with this code ("HEAT", "GAS"), or NULL. */
bust_char_def const *bust_content_character(char const *code);
/* The dancer id's definition (the roster's code), or NULL. */
/* The stage a dancer dances on (its own, or its [dancer] stage); -1 for no dancer. */
int bust_dancer_stage(int id);
/* The dancer a stage is the home of (the opponent of a round forced onto it): the dancer of the stage's code, else of its
 * base's, else the first dancer dancing on it; -1 none. */
int bust_stage_dancer(int stage);
/* The dancer id the ladder's mirror rule compares (its [dancer] mirror_as, else the id itself). */
int bust_dancer_mirror_id(int id);
bust_char_def const *bust_content_character_id(int id);
/* The stage id's definition, or NULL. */
/* The stages: the disc's twelve and the custom slots after them. */
int bust_content_stage_count(void);
/* The engine's debug stage's id (.claude/docs/engine/STAGES.md: the fallback of a round whose stage is missing or fails), -1 none. */
int bust_debug_stage_id(void);
/* A stage id's code ("" out of range). */
char const *bust_stage_code(int id);
/* The disc stage a stage id's disc data comes from: itself for a disc stage, the base for a custom slot; -1 out of range. */
int bust_stage_base(int id);
bust_stage_def const *bust_content_stage(int id);
/* The text title of the song on XA channel `channel` (the stage id): its [stage] song, else the stage code ("" out of range). */
char const *bust_content_song_title(int channel);
/* The stage's world divisor (data/stages world_div): 1 without the trait or the content. */
int bust_stage_world_div(int id);
/* The stage's data/stages camera = special. */
bool bust_stage_camera_special(int id);

/* Counts the content loads (what is built from the registry is rebuilt when it changes). */
int bust_content_generation(void);
/* The registry the engine reads (zeroed until a load succeeds). */
bust_content const *bust_content_get(void);

/* The language's directory under a content root: <root>/language-e, language-f .. for the current language. */
void bust_content_language_dir(char const *root, char *out, size_t n);
/* A light retarget's trigger as the stage files name it; NULL past the last. */
char const *bust_light_trigger_name(int trigger);
/* The key prefix of light `i` (0..2) in a stage file, and the key of Dance View label `i` (0..BUST_VIEW_LABELS - 1) in the
 * frontend's: the names the extractor writes and the registry reads. */
char const *bust_light_key_name(int i);
char const *bust_view_label_key(int i);

/* Reads the content modules (`require "stages"`, the dancers from dancers/<code>.bdat) into the registry; false (registry unchanged) on an error. */
bool bust_content_load(bust_script *s);

/* The usual start: the scripts under `dir` (extracted there first when absent), loaded through a state whose roots are
 * the committed scripts `engine_scripts` (may be NULL) and `dir`. */
bool bust_content_ensure(bust_assets *assets, char const *engine_scripts, char const *dir);

/* bust_content_ensure with the default places: the content under $BUST_SCRIPTS, else the disc tree's sibling `scripts`
 * (proprietary/scripts/pal for proprietary/disc/pal: a tree in a `disc` directory of trees gets scripts/<tree>; other trees
 * <tree>/../scripts); the committed scripts under $BUST_ENGINE_SCRIPTS. True at once when loaded. */
bool bust_content_ensure_default(bust_assets *assets);
/* The language changed (bust_lang): the content is loaded again, the language's part extracted first when it is missing. */
bool bust_content_reload(bust_assets *assets);
/* Counts the runtimes made: a cache of the runtime's references compares it (a new state can reuse a freed one's address). */
unsigned bust_content_runtime_gen(void);
/* What bust_content_ensure found wrong with the game data (content.c data_check): a pack made by another version of the
 * engine or laid out another way, content scripts of another version, a content root that is not whole (dancers without
 * rigs, stages without floors). Each is also a `DATA PROBLEM:` line of the log. 0 when the data is as expected. */
int bust_content_data_problems(void);
char const *bust_content_data_problem(int i);

/* The content's format version this engine writes and reads. */
int bust_content_version(void);
/* The version of the content a pack carries (its content/version.bdat); -1 when it carries none. */
struct bust_pack;
int bust_content_pack_version(struct bust_pack *p);
/* Whether the default content directory holds this build's version (false: ensure_default will extract it first). */
bool bust_content_up_to_date(bust_assets *assets);

/* The content directory last ensured (the extracted scripts and fonts), or NULL. */
char const *bust_content_dir(void);
/* The state the content was loaded in; the flow scripts (menus) run in it. NULL before a load. */
bust_script *bust_content_runtime(void);
/* Where the committed scripts are (main sets it from the executable's place: engine/scripts). */
void bust_content_set_engine_scripts(char const *dir);
/* The committed scripts' directory as the content found it ($BUST_ENGINE_SCRIPTS, else the one main set, else ./scripts). */
char const *bust_content_engine_scripts(void);


#endif
