/* battle_setup.h — loads a battle's stage, dancers and camera, round after round.
 *
 * The original does this in mode 13's stage 0 (`chart_move_build`,
 * decomp/b_8001be08_modes.c) through the scene loader
 * (decomp/f_8003586c_loader.c `loading_screen_step`): it picks the opponent
 * from the ladder, builds the loader's two selector bytes (`dancer | 0x10`
 * for costume B), loads the stage and both dancers' files, binds them and
 * builds the beat table. This module is the port's equivalent, split from the
 * rules (app/battle.c) and from the window loop (app/main.c):
 *
 *   per run     bust_setup_init / bust_setup_free: the disc, the renderer, the
 *               scene the app owns, the camera override
 *   per round   bust_setup_load_round: reads the battle's current opponent,
 *               stage and costumes, frees the previous round's stage, dancers,
 *               textures and sound bank and loads the new ones
 *   per frame   bust_setup_pose_dancers / bust_setup_step_camera
 *
 * Ownership: the scene's projection, camera implementation, placement and the
 * renderer are the app's; the stage, the two actors' meshes, animations and
 * textures, the stage's textures, the sound bank and the camera playhead are
 * this module's and are replaced on every load.
 */
#ifndef BUST_APP_BATTLE_SETUP_H
#define BUST_APP_BATTLE_SETUP_H

#include "../format/assets.h"
#include "../format/audio.h"
#include "../format/sfx.h"
#include "../game/attack.h"
#include "../game/camdir.h"
#include "../model/light.h"
#include "../model/stage_anim.h"
#include "battle.h"
#include "early_cues.h"
#include "scene.h"

/* Farther than this in one director step (world units) is a cut, not motion: its steps measure under 300 (FRIE, KAPO, HAM
 * rounds: 99.9 % under 240), its cuts 3000 and more. */
#define BUST_CAM_CUT_DIST 1000.0f

typedef struct {
	/* per run */
	bust_assets *assets;
	bust_renderer *r;
	bust_scene *scene;
	char costume_override;        /* 0: from the ladder; 'A' / 'B' forces both dancers */
	bool have_cam_override;
	bool cam_owned;            /* the free camera owns the camera: the director and the hooks run but place nothing */
	f32 cam_override[6];          /* eye, target */

	/* per round: what the last load put in place */
	bust_stage stage;
	bool stage_loaded;
	bust_stage_anim anim;     /* the stage's CLUT cycling (model/stage_anim.h) */
	bust_light_anim lights;   /* the stage overlay's light animation (model/light.h) */
	u32 pano_owned[8];
	struct { int image, clut; u32 tex; } composed[4];   /* the stage scripts' composed textures (freed with the stage) */
	bust_pano_def pano_def;  /* the stage's panorama (scene.pano_def points here) */
	bool stage_wind;          /* the stage scripts' wind on the dancers' dangling pieces (bust.stage.wind) */
	/* a stage script's offset on a dancer's drawn place (bust.dancer.offset: a platform under it): the one in force,
	 * the one before it and the tick it was set on (drawn between ticks from the one to the other) */
	vec3 dancer_offset[2], dancer_offset_prev[2];
	u32 dancer_offset_tick[2];
	struct { char path[48]; int index; u32 tex; } script_tex[4];   /* textures the stage scripts asked for by archive entry */
	bust_anim stage_anims[2];  /* clips a stage script loaded (bust.mesh.clips_load) */
	int stage_anim_count;
	u8 floor_rows[256];       /* a stage script's floor CLUT rows (bust.stage.floor_rows) */
        /* the panorama's composed textures (freed with the stage) */
	bust_cam_playhead cam_head;
	bust_camera_placement placement;
	/* a stage script's hold on the camera (bust.stage.set_camera): applied over the director and the path each step */
	bool script_cam_on;
	bust_camera_placement script_cam;
	/* The camera director (game/camdir.h): runs once per game frame (2 ticks); the placement is interpolated between
	 * its last two states so a render rate above 25 Hz stays smooth. */
	bust_camdir camdir;
	bool camdir_ok;
	bust_camdir_env cenv;
	/* what the director reads a game frame late (camdir_env_fill): the scores, the players' flags, the dancers' places
	 * and clips and the gate's result and finale bits as its last frame left them */
	struct { bool have; u32 gate; s32 score[2]; u16 flags[2]; s32 root[2][4], partner_root[2][3]; int clip[2]; } cam_late;
	bool dview;   /* the Dance View (the director's scene kind 4: a presentation, no beat-driven cuts) */
	/* the clip sounds sent early (early_cues.h): how many ticks, the caller's; 0 (the default) plays each as it passes */
	int sound_lead;
	bust_early_cues early[2];
	bust_rng early_rng;   /* their one-in-n rolls: the round's generator is rolled when the event passes, as ever */
	bust_rng cue_rng;   /* the dancers' rand() before a round is loaded; then the battle's shared stream (game_rng) */
	/* the dancers' attack effects (game/attack.h): their state, texture and art per side, the tick last stepped */
	bust_attack attack[2];
	/* Drawn between game frames: each attack's next frame run ahead on a copy (its own generator; no cue played, no
	 * dancer steered), and the tick of the frame drawn; the quads and the held prop are blended toward it. Drawing only. */
	bust_attack attack_next[2];
	bool attack_next_ok[2];
	bust_attack attack_mid[2];   /* drawn between ticks: the look ahead's first tick, the middle of the walk to attack_next */
	bool attack_mid_ok[2];
	u32 attack_frame_tick;
	int attack_ahead_span;   /* the ticks the look ahead ran (attack_next): 2 drawn between ticks, 1 drawn on them */
	u32 attack_tex[2];
	bust_attack_art attack_art[2];
	u32 attack_tick;
	u32 tick_posed;               /* the battle tick last posed on the tick itself (bust_setup_pose_dancers); ~0 none */
	bool draws_between;           /* the picture is drawn between ticks (the loop sets it): a pose on the tick is that mode's start */
	u32 gate_tick;                /* the battle tick whose gate word the attacks took (step_attacks); ~0 none */
	u32 attack_gate;              /* the gate bits seen since the effects' last game frame */
	u32 common_tex;               /* the shared effects sheet, uploaded when an effect first asks for it */
	/* the eye blink (each overlay's per-frame blink: hand commands 0x65..0x6a copy eye cells over the face): own TIM 1 of
	 * and 2 of each dancer's texture file as decoded (the copies' sources), the blink's state, its timer and the cell each copy group
	 * shows */
	/* the companions' placement (data/dancers FOLLOW: dancer_ctrl_tick's steering with the companion's own home and
	 * scale, the dancer's clip and keyframe): A_XFORM_T, A_POS, the rebase's clip start and keyframe */
	s32 comp_xform[2][3], comp_pos[2][3], comp_home[2][3];
	u32 comp_root_start[2];
	int comp_root_kf[2];
	bool comp_placed[2];
	u32 comp_tick[2];
	/* the companion's placement drawn between ticks (the smooth types): the last tick's (comp_last), the average of the
	 * last two ticks' (comp_avg) and the one before it (comp_avg_prev); comp_hist false until a tick has one */
	f32 comp_last[2][3], comp_avg[2][3], comp_avg_prev[2][3];
	bool comp_hist[2];
	bool comp_pinned[2];          /* the companion is not steered home (an attack's pin) */
	u32 comp_links[2];
	bool comp_sliding[2];
	s32 comp_slide_count[2];            /* the dancer's link count the placement last saw */             /* the tick the placement last stepped */
	bust_texture blink_sheet[2][3];   /* [side][own TIM]: 1 and 2 */
	bool blink_sheet_attack[2];   /* own TIM 1 is the attack texture (its copies' target) */
	int blink_state[2][2], blink_timer[2][2], blink_cell[2][3];   /* [side][blinker]: 0 the dancer's (groups 0x65, 0x68), 1 SYOW's second (0x6b) */
	/* the app's voice control for the effects' sounds: `vol_l` < 0 stops `slot`, else sets its levels (0..127) */
	void (*voice_ctl)(void *user, int slot, int vol_l, int vol_r);
	void *voice_plat;   /* the platform the voice operations reach (the app's bust_platform) */
	void *voice_user;
	u8 const *cut_sections[24];
	int cut_count;
	u8 const *stage_sections[24];
	int stage_count;
	bust_battle_state *battle;
	int cam_phase;                /* ticks into the current game frame (0 or 1) */
	vec3 cam_prev_eye, cam_prev_target;
	f32 cam_prev_roll;
	/* the director's last step was a cut (the eye or the target moved more than BUST_CAM_CUT_DIST): drawn between ticks,
	 * the new shot shows at once */
	bool cam_cut;
	vec3 cam_cur_eye, cam_cur_target;
	f32 cam_cur_roll;
	bust_sound_bank sound_bank;   /* the stage's SEDT (the banks the loader opens) */
	bust_sound_bank announcer;    /* DFS1/JOCYUS_E.DFS entry 0: the common cues, loaded once */
	bool announcer_loaded;
	bust_sound_bank voice[2][2];  /* each dancer's SEDT entries of its texture DFS */
	int voice_count[2];
	bust_sfx *sfx;                /* the cue player over the banks, in the loader's order */
	int stage_id;                 /* the opponent's id = stage = song */
	bool no_stage;        /* the last bust_setup_load_round failed because the opponent has no stage in the content */
	bool hook_cam_on;     /* a stage script's camera hook placed the camera this tick (hook_cam) */
	bust_camera_placement hook_cam;
	bool fell_back;       /* the last round's stage did not load (or it had none): it plays on the debug stage */
	char load_error[96];   /* why the last bust_setup_load_round returned false ("" when it loaded): the notice's line (no_stage: the character's name) */
	int round_salt;               /* the round index, for the stage bank pick */
	int round_mark;               /* the archives' mark before this round's loads (-1: none): released when the round goes */
	bust_archive *actor_ar[BUST_MAX_PLAYERS];   /* each dancer's model archive, kept while its mesh and clips point into it */
	int dancer_id[2];             /* moveset ids of the loaded dancers */
	int costume[2];               /* 0 = A, 1 = B */
	char mesh_path[2][96];        /* the mesh/animation file each actor came from */
	char texture_path[2][96];     /* the body atlas file */
} bust_battle_setup;

void bust_setup_init(bust_battle_setup *s, bust_assets *assets, bust_renderer *r,
	bust_scene *scene);

/* Loads the round the battle is on: the stage of `b->stage`, the dancers of
 * `b->ladder.moveset[]` with the costume the ladder chose. Everything the
 * previous load put in place is freed first. Returns false if the stage or
 * a dancer's files are missing (the scene is then left without that part). */
/* HIRO: the floor map's rows into the floor and the tile colours into the dancers' lights (after a frame step). */
/* GAS: writes each dancer's first light-colour column from the pools (0x1800 inside, 0x800 outside). */
/* The shared effects sheet (kyotu00 with the kyotu12 palette), uploaded on the first ask; 0 when it is missing. */
u32 bust_setup_common_texture(bust_battle_setup *s);
/* Entry `index` of the archive `path` with its own palette, uploaded on the first ask and kept to the setup's end; 0 when
 * missing. */
u32 bust_setup_archive_texture(bust_battle_setup *s, char const *path, int index);
/* Stage TIM `image_tim`'s pixels with TIM `clut_tim`'s palette, made on the first ask and freed with the stage; 0 on a
 * failure. */
u32 bust_setup_composed_texture(bust_battle_setup *s, int image_tim, int clut_tim);
/* The 16 entries of CLUT row `row` of a palette-only TIM of the stage archive. */
bool bust_setup_stage_clut_row(bust_battle_setup *s, int tim, int row, u16 out[16]);
enum { BUST_SETUP_PATH_MAX = 96 };
/* The announcer's bank (JOCYUS_E entry 0), loaded once and kept; NULL when the disc has none. */
bust_sound_bank const *bust_setup_load_announcer(bust_battle_setup *s);
/* The language changed in place: the announcer's bank of the new language (JOCYUS_<letter>.DFS) in place of the old one; the
 * round's cue player keeps pointing at it. */
void bust_setup_reload_announcer(bust_battle_setup *s);
/* A dancer's voice banks (its texture DFS's SEDT entries, the content's `voices`) into out[0..max-1], for the loading
 * page's player before the round is built: the announcer's name lines (0x20xx) are the dancers' cues, not the announcer
 * bank's. Returns the count; the caller frees them (bust_sound_bank_free). */
int bust_setup_load_voices(bust_battle_setup *s, int dancer, char const *tex_path, bust_sound_bank *out, int max);
/* What bust_setup_load_round will read for the round b holds, without loading: the archives (files, at most max; returns
 * the count) for a loader thread to read ahead, the dancers' ids and their texture DFS (the loading page's). */
int bust_setup_round_files(bust_battle_setup const *s, bust_battle_state const *b, char files[][BUST_SETUP_PATH_MAX], int max,
	int ids[2], char tex[2][BUST_SETUP_PATH_MAX]);
bool bust_setup_load_round(bust_battle_setup *s, bust_battle_state *b);
/* The round restarted over what is loaded (a retry, bust_battle_restart): no file read, no texture uploaded; the state a
 * round changes put back as the load left it. Loads the round when its stage or dancers are not the ones loaded. */
bool bust_setup_reset_round(bust_battle_setup *s, bust_battle_state *b);

/* Puts each dancer in the pose the battle's clock calls for. */
/* The Dance View's camera row: `sel` 0 the default, else a path section; `last` remembers the random pick. */
void bust_setup_dview_camera(bust_battle_setup *s, int sel, int *last);
bool bust_setup_camera_path_done(bust_battle_setup const *s);

void bust_setup_pose_dancers(bust_battle_setup *s, bust_battle_state const *b);
/* The head point the orbit effect (fx kind 1) circles: false while the dancer is not posed or hidden. */
bool bust_setup_head_point(bust_battle_setup const *s, int side, s32 out[3]);

/* Advances the stage camera's path by `ticks` game ticks and rebuilds the view. */
void bust_setup_step_camera(bust_battle_setup *s, int ticks);

/* Back to the first camera of the path (a round restarts). */
void bust_setup_reset_camera(bust_battle_setup *s);

/* The last round's dancers, stage and archives given back, its sounds left: what bust_setup_load_round does first, for a
 * caller that will not draw the round again and has the next one's files read meanwhile (the two rounds' files are not
 * held together). */
void bust_setup_round_out(bust_battle_setup *s);
/* Whether a round is held: a dancer's or a companion's texture, a stage loaded, or an archive opened since the round's
 * mark. */
bool bust_setup_round_held(bust_battle_setup const *s);

/* Frees the round's data (the scene's own parts stay the app's to free). */
void bust_setup_free(bust_battle_setup *s);

/* Draws the dancers' attack effects (game/attack.h) inside a gfx frame, after the scene. */
void bust_setup_draw_attacks(bust_battle_setup *s, bust_renderer *r, bust_battle_state const *b);

/* Side `side`'s attack event `arg` with `timer` ticks left, as a clip's type-0x10 event starts it (start_attacks: its
 * bodies, the other's, the game's rand()); for tests that start an effect without its clip. False without an effect. */
bool bust_setup_attack_event(bust_battle_setup *s, bust_battle_state const *b, int side, int arg, s32 timer);
/* The body atlas of a dancer's texture file (P_<X>A1 / B3): its first indexed 256 x 256 TIM with a CLUT, the one the
 * face flags' b1 rows index (extract_char_mesh.TEX_RES = 4 for every dancer). -1 when there is none. */
int bust_char_atlas_entry(bust_archive *tr);

#endif
