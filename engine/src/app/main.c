/* main.c — the engine entry point: a playable battle.
 *
 * Usage: bust_a_groove [--disc DIR] [--stage CODE] [--p1 CODE] [--p2 CODE] [--frames N]
 *            [--headless] [--shot FILE.png]
 *
 * The engine reads the original disc directly. `--disc` must point at the
 * extracted disc tree (the directory containing BIN1, DFS1, PLAYER1E,
 * PLAYER2, STAGEE, XA, STR).
 */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <sys/stat.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_process.h>

#include "../app/battle.h"
#include "../app/battle_setup.h"
#include "../app/bundled_pack.h"
#include "../app/cheevos_app.h"
#include "../app/cheevos_map.h"
#include "../app/cheevos_page.h"
#include "../app/packs.h"
#include "../app/packs_page.h"
#include "../app/dance_view.h"
#include "../app/debugctl.h"
#include "../app/disc_setup.h"
#include "../app/frontend_draw.h"
#include "../app/fx_state.h"
#include "../app/game_import.h"
#include "../app/hit.h"
#include "../app/hud.h"
#include "../app/icons.h"
#include "../app/option_page.h"
#include "../app/page_values.h"
#include "../app/paths.h"
#include "../app/progress.h"
#include "../app/renderer_bench.h"
#include "../app/round_loader.h"
#include "../app/run.h"
#include "../app/scene.h"
#include "../app/settings.h"
#include "../app/settings_console.h"
#include "../app/shaders.h"
#include "../app/slot_screen.h"
#include "../app/netplay.h"
#include "../script/play_key.h"
#include "../app/slots.h"
#include "../app/stage_behaviours.h"
#include "../app/touch_overlay.h"
#include "../format/assets.h"
#include "../format/audio.h"
#include "../format/discimg.h"
#include "../format/lang.h"
#include "../format/music.h"
#include "../format/sfx.h"
#include "../format/str.h"
#include "../game/animmap.h"
#include "../game/chart.h"
#include "../game/credits.h"
#include "../game/cue.h"
#include "../game/logos.h"
#include "../game/matcher.h"
#include "../game/music_fade.h"
#include "../game/netpace.h"
#include "../game/rebind.h"
#include "../game/region.h"
#include "../game/repeat.h"
#include "../game/roster.h"
#include "../game/stage_fx.h"
#include "../gfx/ff.h"
#include "../gfx/gfx.h"
#include "../gfx/upscale.h"
#include "../gfx/gfx_gl.h"
#include "../model/floor_tiles.h"
#include "../model/model.h"
#include "../model/stage.h"
#include "../net/udp_link.h"
#include "../pack/pack.h"
#include "../pack/png.h"
#include "../platform/debugd.h"
#include "../platform/pad.h"
#include "../platform/sdl.h"
#include "../script/api.h"
#include "../script/auto.h"
#include "../script/content.h"
#include "../script/custom_stage.h"
#include "../script/menu.h"
#include "../script/mod_check.h"
#include "../script/mod_files.h"
#include "../script/mod_settings.h"
#include "../script/page.h"
#include "../script/play_key.h"
#include "../script/script.h"
#include "../script/script_prof.h"
#include "../script/stage_script.h"
#include "../script/ui_style.h"
#include "../util/bust_a_groove.h"
#include "../util/math.h"
#include "../util/sect.h"
#include "audio_export.h"
#include "calibrate.h"
#include "chart_song.h"
#include "chip.h"
#include "console.h"
#include "debug_layer.h"
#include "fmv.h"
#include "font_text.h"
#include "hud_art.h"
#include "loading_page.h"
#include "manual_screen.h"
#include "pad_icons.h"
#include "practice_screen.h"
#include "save_mark.h"
#include "shader_test.h"
#include "template.h"
#include "translate.h"
#include "tutorial.h"
#include "tutorial_draw.h"
#include "ui_font.h"
#include "ui_probe.h"
#include "ui_sounds.h"
#include "view.h"
#include "volume_bar.h"
#ifdef BUST_VULKAN
#include "../gfx/gfx_vk.h"
#include "../gfx/vk_fx.h"
#endif
#if defined(__ANDROID__)
#include "../platform/android.h"
#elif defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if BUST_MACHINE_MAIN
/* the machine's own main runs it after its set-up (util/machine.h): android.c's SDL_main on a thread with a desktop-sized
 * stack, ios.c's after the storage set-up, a port's own */
#define main bust_engine_main
#endif

/* Poses the dancers, then hands the effects their posed head points and positions (fx kind 1 circles the head). */
/* Opens the settings page `name` over the slot in use; without one, slot 1 becomes a new game first (the page's settings and
 * the unlock belong to a save). */
static void open_page(bust_option_page *const pg, char const *name, bust_slots *const slots, bust_slot **slot, bust_progress **const progress,
	bust_run *const run)
{
	bool const settings_page = !strcmp(name, "system") || !strcmp(name, "controls") || !strcmp(name, BUST_PACKS_PAGE);   /* nothing of a save's: no slot is taken for them */
	if (!settings_page && !*slot && bust_slots_select(slots, 0)) {
		*slot = bust_slots_current(slots);
		if (*slot) {
			(*slot)->used = true;
		}
		*progress = *slot ? &(*slot)->progress : NULL;
		run->records = *progress ? &(*progress)->records : NULL;
		bust_battle_set_records(run->records);
	}
	bust_page_values_set_rebind(*slot ? &(*slot)->rebind : NULL);
	bust_page_values_set_input(*slot ? &(*slot)->input : NULL);
	if (*progress || settings_page) {
		bust_option_page_open(pg, name, *progress ? &(*progress)->mods : NULL, *progress ? &(*progress)->records : NULL);
	}
}

static void pose_dancers(bust_battle_setup *const setup, bust_battle_state *const b)
{
	bust_setup_pose_dancers(setup, b);
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		b->fx[p].has_head = bust_setup_head_point(setup, p, b->fx[p].head);
		for (int k = 0; k < 3; k++) {
			b->fx[p].root[k] = b->dancer[p].pos[k];
		}
	}
}

/* The build's version: the release tag, or `git describe` of the checkout (build/version.c, written by the build). */
extern char const bust_version[];

static void usage(void)
{
	printf("bust_a_groove — a from-scratch reimplementation of Bust a Groove's engine\n"
		"\n"
		"  --version      print the version and exit\n"
		"  --list-settings  print OPTIONS > SYSTEM's rows and the values each takes (the console's system names) and exit\n"
		"  --disc PATH    the disc, PAL, NTSC-U or Japanese: a dump (.cue, .bin, .iso; extracted once) or a disc tree (also a bare PATH,\n"
		"                 or $BUST_DISC; none: the last one)\n"
		"  --check-data        check the game data (--disc / --pack): a pack of another version or layout, content that is\n"
		"                      not whole; the DATA PROBLEM lines, exit 1 when there is one\n"
		"  --check-mod PATH    check a mod (a directory or a .zip): what it brings, what is missing; exit 1 on an error\n"
		"  --check-model FILE.glb  a dancer's model as the engine reads it: the rig, and what each of the 84 clip slots plays\n"
		"  --pack-mod DIR [ZIP]  check a mod's directory and write it as a .zip (DIR.zip)\n"
		"  --install-mod PATH  copy a mod (a .zip, or a directory packed) into the mods' place\n"
		"  --credits      open the credits directly\n"
		"  --fx KIND      start spark burst KIND (6..8) on player 0 at tick 500 (debug)\n"
		"  --dview ID     open the Dance View on dancer ID\n"
		"  --shot-frame N take the --shot on frame N (default 0)\n"
		"  --speed N|max  the game's speed (the console's speed): N game frames per wall-clock frame (1..16), max one a loop;\n"
		"                 above 1 the song stands and the battle's clock runs alone (a round is the same at any speed)\n"
		"  --ending ID    play dancer ID's ending movie (needs --disc) and exit\n"
		"  --pack FILE    asset pack made by bustpack (default: $BUST_PACK); replaces --disc for the game data\n"
		"  --stage CODE   stage code (default FRIE)\n"
		"  --p1 CODE      player 1 dancer code (default FRIE)\n"
		"  --p2 CODE      with --battle: the opponent (a single round; default the stage's dancer)\n"
		"  --single       with --battle: the round alone, no run after it (Free Play's end)\n"
		"  --announcer on|off  with --battle: the announcer over the setting\n"
		"  --variant A|B  force the costume of both dancers (default: the ladder picks)\n"
		"  --difficulty N 0 easy, 1 normal (default), 2 hard\n"
		"  --cue-debug    log every sound cue to stderr\n"
		"  --frames N     render N frames then exit (0 = forever)\n"
		"  --shot FILE    write a PNG screenshot of the first frame\n"
		"  --headless     run without a window (still renders)\n"
		"  --choose-disc  open the disc window first: import another disc, or switch to a pack already imported\n"
		"  --fmv NAME     play the movie STR/NAME.STR (--frames N --shot F.png dumps frame N headless)\n"
		"  --gl           draw with the OpenGL 3.3 back end (needs the SDL build; or BUST_RENDERER=gl/software)\n"
		"  --preset P     graphics preset: original (the console's look), ps1-custom, performance, enhanced or custom\n"
		"  --cam EX,EY,EZ,TX,TY,TZ  fix the camera (the path does not move it)\n"
		"  --projection P  original (default), enhanced (float) or perspective\n"
		"  --camera C       original (default) or lookat\n"
		"  --depth D        sort (default), refined (a depth buffer among each dancer's own faces) or buffer (a debug choice)\n"
		"  --lighting L     original (default), soft or off\n"
		"  --pick-slot      show the save-slot screen at start (otherwise the latest save loads; OPTIONS > SAVES opens it)\n"
		"  --settings FILE  read the settings from FILE\n"
		"  --lang N         the language, 0 E, 1 F, 2 G, 3 I, 4 S (the disc must carry it), 5 Japanese (the port's text; default: the settings')\n"
		"  --tr-dump FILE   write the port's strings that had no translation to FILE at exit (a translation template)\n"
		"  --touch-sim      play a touch device: the left mouse button is a finger, the keys ignored but Esc (back); or BUST_TOUCH_SIM=1\n"
		"  --debug on|off   the debug tools for this run (the freeze, the console, autoplay, the free camera, R; default on,\n"
		"                   EXTRA > DEBUG sets it for good; a release build has none)\n"
		"  --autoplay [low|good|best]  player 1 plays itself from the first battle (F5; default best); or BUST_AUTOPLAY=low|good|best|1\n"
		"  --net-host [PORT]   netplay: host a game on that UDP port (37373) at once (.claude/docs/engine/NETPLAY.md)\n"
		"  --net-join ADDRESS  netplay: join the game at ADDRESS[:PORT] at once (lan: the first one the local network's search finds)\n"
		"  --net-server HOST[:PORT]  netplay: the rendezvous server for rooms (else BUST_NET_SERVER, net.txt)\n"
		"  --net-room [CODE]   netplay: create a room on the rendezvous server at once (its code in the log), or join room CODE\n"
		"  --net-ctrl-host [PORT]  netplay: wait for a phone as a controller on that UDP port (37373) at once\n"
		"  --net-watch ADDRESS  netplay: watch the rounds of the host at ADDRESS[:PORT] at once\n"
		"  --net-bt-host    netplay: host over Bluetooth at once\n"
		"  --net-bt-join [NAME]  netplay: join over Bluetooth at once: the first nearby device offering the game (or the one named)\n"
		"  --net-ctrl-bt-join [NAME]  netplay: be the controller of the first nearby device waiting for one (or the one named)\n"
		"  --net-ctrl-join ADDRESS  netplay: be the controller of the device at ADDRESS[:PORT] at once\n"
		"  --net-friend [CODE|LINK]  netplay, for tests: the NETWORK screen open at once; asks that player to be friends and invites\n"
		"                  them, or (no code) accepts whoever asks and invites. BUST_DHT_BOOT=HOST:PORT,...: other bootstrap nodes\n"
		"  --ra-login USER RetroAchievements: logs in with the password in BUST_RA_PASSWORD and keeps the login (cheevos.txt beside\n"
		"                  the settings); later runs log in by themselves. Casual mode only\n"
		"  --net-auto      netplay, for tests: the select chooses by itself, two rounds (with --autoplay), the outcomes printed, then out\n"
		"  --net-auto-rounds N  with --net-auto: the rounds before EXIT (default 2; 0: REMATCH every time, until the other leaves)\n"
		"  --net-auto-quit select|leave[:PULSE]  with --net-auto: the network pause's BACK TO THE SELECT or LEAVE THE MATCH at that pulse of the first round (20)\n"
		"  --error-line on|off  the error line for this run (default as the debug tools; F8 toggles it)\n"
		"  --console        open the debug console's control socket (tools/dev/bustctl.py; or BUST_CONSOLE=1 / =PORT for TCP)\n"
		"  --music N        play the song N (0..39; 0..31 on the Japanese disc), -1 for none\n"
		"  --battle         skip the title and the selects, go straight in\n"
		"  --selftest       check the debug controls and exit\n"
		"  --auto FILE      run an automation script (Lua, src/script/auto.h; or BUST_AUTO); exits 1 on a failed expect\n"
		"  --music-wav FILE write the song N to a WAV file (stereo, 37.8 kHz; nothing else is loaded)\n"
		"  --xa-export DIR  write every XA track (the 40 songs and the extras) to DIR/music/ as WAV\n"
		"  --audio-wav FILE with --fmv: write the movie's soundtrack to a WAV file\n");
}

/* Writes a WAV file: a RIFF header and the PCM. */
static bool write_wav(char const *path, s16 const *pcm, u32 frames, u32 rate,
	u32 const channels)
{
	FILE *const f = fopen(path, "wb");
	if (!f) {
		return false;
	}
	u32 const data_bytes = frames * channels * 2;
	u32 const riff = 36 + data_bytes;
	u32 const rate_block = rate * channels * 2;
	u16 const block_align = (u16)(channels * 2);
	u16 const bits = 16;
	u16 const fmt = 1;
	u8 h[44];
	memcpy(h, "RIFF", 4);      wr32(h + 4, riff);
	memcpy(h + 8, "WAVEfmt ", 8); wr32(h + 16, 16);
	wr16(h + 20, fmt);         wr16(h + 22, (u16)channels);
	wr32(h + 24, rate);        wr32(h + 28, rate_block);
	wr16(h + 32, block_align); wr16(h + 34, bits);
	memcpy(h + 36, "data", 4); wr32(h + 40, data_bytes);
	fwrite(h, 1, 44, f);
	/* The samples go out little-endian whatever the host's order. */
	for (u32 i = 0; i < frames * channels; i++) {
		u8 b[2];
		wr16(b, (u16)pcm[i]);
		fwrite(b, 1, 2, f);
	}
	fclose(f);
	return true;
}

/* The draws a second, counted on the wall clock over windows of at least a second; the last window's rate is drawn on every
 * frame (not the game's 50 / 60 ticks: the draw rate follows FRAME RATE). */
static void show_fps(bust_renderer *r, bust_settings const *settings)
{
	static int count = 0, shown = -1;
	static u32 since = 0;
	if (!settings || !bust_settings_show_fps(settings)) {
		count = 0; shown = -1; since = 0; return;
	}
	u32 const now = bust_platform_ticks();
	if (shown < 0 && count == 0) {
		since = now;
	}
	count++;
	u32 const span = now - since;
	if (span >= 1000) {
		shown = (int)(((u64)(count - 1) * 1000u + span / 2) / span);   /* the draws after the window's first, over its span */
		count = 1;
		since = now;
	}
	if (shown >= 0) {
		bust_hud_fps(r, shown);
	}
}

/* Writes the framebuffer (0x00RRGGBB a pixel) as an RGBA PNG; its alpha byte is unused, the picture is opaque. */
static bool write_png(char const *path, u32 const *const pixels, int w, int h)
{
	size_t count = (size_t)w * (size_t)h, len = 0;
	u8 *rgba = bust_alloc(count * 4);
	if (!rgba) {
		return false;
	}
	for (size_t i = 0; i < count; i++) {
		rgba[i * 4] = (u8)(pixels[i] >> 16);
		rgba[i * 4 + 1] = (u8)(pixels[i] >> 8);
		rgba[i * 4 + 2] = (u8)pixels[i];
		rgba[i * 4 + 3] = 0xff;
	}
	u8 *png = bust_png_encode(rgba, (u32)w, (u32)h, 4, &len);
	bust_free(rgba);
	FILE *f = png ? fopen(path, "wb") : NULL;
	bool ok = f && fwrite(png, 1, len, f) == len;
	if (f && fclose(f) != 0) {
		ok = false;
	}
	bust_free(png);
	return ok;
}

/* What the settings' change handler acts on. */
typedef struct {
	bust_settings *settings;
	bust_renderer *gfx;
	bust_scene *scene;
	bool perspective;      /* the portable projection, not the original's */
} bust_settings_ctx;

/* The renderer's depth mode for the settings: REFINED is the scene's depth under the float projection (the stage's
 * faces tested too: gfx.h BUST_DEPTH_SCENE; the software rasteriser draws it as the dancers' alone), the dancers' under
 * the original's, whose depth is too coarse to tell two faces on one plane from two apart. */
static bust_depth_mode depth_mode_of(bust_settings const *s)
{
	if (bust_settings_depth(s) == BUST_DEPTH_KIND_BUFFER) {
		return BUST_DEPTH_BUFFER;
	}
	if (bust_settings_depth(s) != BUST_DEPTH_KIND_REFINED) {
		return BUST_DEPTH_SORT;
	}
	return bust_settings_projection(s) == BUST_PROJECTION_ENHANCED ? BUST_DEPTH_SCENE : BUST_DEPTH_DANCERS;
}

/* Fits the drawing space and the projection to the framebuffer's shape (see
 * view.h): the console's picture, with more of the world to the sides on a
 * wider screen. Called at start-up and after every resize. */
static void apply_view(bust_renderer *r, bust_scene *const scene, bool const perspective, bool const enhanced)
{
	bust_view v;
	bust_view_for(bust_gfx_pixel_width(r), bust_gfx_pixel_height(r), &v);
	bust_gfx_set_view(r, v.view_w, v.view_h);
	bust_gfx_set_view_y0(r, -v.y_shift);   /* narrower than 4:3: the console's 256 lines centred in the taller view */
	/* The floor and the sky project through the overlay's transform, so it
	 * takes the same shift: they must stay registered with the meshes. */
	bust_projection_destroy(&scene->overlay_projection);
	scene->overlay_projection = enhanced ? bust_projection_enhanced_overlay()
		: bust_projection_overlay();
	scene->overlay_projection.x_shift = v.x_shift;
	bust_projection_destroy(&scene->projection);
	if (perspective) {
		scene->projection = bust_projection_perspective_view(0.9f, 1.0f,
			v.view_w, BUST_VIEW_HEIGHT, v.unit_aspect);   /* centred on the 256 lines; a taller view shows more above and below */
	} else {
		scene->projection = enhanced ? bust_projection_enhanced() : bust_projection_original();
		scene->projection.x_shift = v.x_shift;
	}
	scene->gte_chain = !perspective && !enhanced;
	scene->camera.gte = scene->gte_chain;
}

/* Whether the meshes are handed to the renderer (scene.h bust_scene.gpu_mesh; the scene's own mesh pass takes them where
 * the renderer cannot): to a GPU's vertex shaders under every graphics type but the PS1 ones, whose picture is the
 * scene's pass's exactly, and to the fixed-function pipeline's own transform under every type (the same picture, gfx.h
 * bust_gfx_mesh_soft). BUST_GPU_MESH=0 / 1 forces it off / on whatever the type. */
static bool gpu_meshes_wanted(bust_settings const *settings, bust_renderer const *const r)
{
	static int forced = -2;
	if (forced == -2) {
		char const *const e = getenv("BUST_GPU_MESH");
		forced = e && *e ? (*e != '0') : -1;
	}
	return forced >= 0 ? forced != 0 : bust_gfx_mesh_soft(r) || !bust_settings_ps1_look(settings);
}

/* BUST_MESH_SKIP=0: the processor's mesh transform projects every point (gfx.h bust_gfx_set_mesh_skip). */
static void mesh_skip_env(bust_renderer *const r)
{
	char const *const e = getenv("BUST_MESH_SKIP");
	if (e && e[0] == '0') {
		bust_gfx_set_mesh_skip(r, false);
	}
}

/* BUST_SAVE_MARK=1: the saves' mark stays shown (app/save_mark.h), for a look at it and for the layout's checks. */
static void save_mark_env(void)
{
	char const *const e = getenv("BUST_SAVE_MARK");
	if (e && e[0] == '1') {
		bust_save_mark_begin();
	}
}

/* The battle's sound effects, and where they go: the round's player, else the front end's (the announcer's bank,
 * which holds the menus' cues such as the title's confirm 0x24; the original keeps that bank loaded throughout). */
typedef struct {
	bust_sfx *sfx;
	bust_sfx *fe;
} bust_sfx_ctx;

/* The battle asks for a cue (game/cue.h); the default player hands it here.
 * The VAG the original uses for each effect is not yet established, so the
 * score and the miss use the first two clips of the bank and the other cues
 * are dropped until the audio package maps them. */
static void battle_cue(void *const user, bust_cue const *const c)
{
	bust_sfx_ctx *ctx = (bust_sfx_ctx *)user;
	bust_sfx *sfx = ctx ? (ctx->sfx ? ctx->sfx : ctx->fe) : NULL;
	if (!sfx) {
		return;
	}
	/* The cue is looked up in the banks' cue tables (format/sfx.h); a cue no bank has is dropped, as the original's
	 * sfx_play returns -1. */
	BUST_SECT("cue", (void)(c->stereo ? bust_sfx_play_cue_ex(sfx, (u16)c->sfx_id, BUST_SFX_SIDE_ANY, c->voice_slot, c->volume, c->volume_r)
		: bust_sfx_play_cue(sfx, (u16)c->sfx_id, BUST_SFX_SIDE_ANY, c->voice_slot, c->volume)));
}

/* The SFX player hands a clip to the platform's mixer. */
static void sfx_play(void *const user, int slot, s16 const *pcm, u32 frames, u32 rate, int const volume)
{
	bust_platform_play_slot((bust_platform *)user, slot, pcm, frames, rate, volume);
}

static void sfx_play_ex(void *const user, int slot, s16 const *pcm, u32 frames, u32 rate, s32 const loop_start,
	int vol_l, int vol_r)
{
	bust_platform_play_voice((bust_platform *)user, slot, pcm, frames, rate, loop_start, vol_l, vol_r);
}

static void sfx_play_vag(void *const user, int const slot, u8 const *const vag, u32 const size, u32 const frames, u32 const rate,
	s32 const loop_start, int const vol_l, int const vol_r)
{
	bust_platform_play_vag((bust_platform *)user, slot, vag, size, frames, rate, loop_start, vol_l, vol_r);
}

/* The per-stage master volume (stage_volume_table, EXE 0x80054fc0; master_volume(v, v) = SPU main volume v / 127): 0x50 for the
 * loud stages, 0x32 for most, 0x1e for stage 2. The table gives the stages' relative levels; the engine's absolute
 * level is its own choice, SONG_VOLUME at the loudest (0x50). */
static int stage_master(int const stage_id)
{
	bust_stage_def const *const sd = bust_content_stage(bust_stage_base(stage_id));   /* a custom slot takes its base's levels */
	return sd && sd->master > 0 ? sd->master : 0x50;
}
static void set_sfx_players(bust_sfx *sfx, bust_platform *plat, int const stage_id)
{
	bust_sfx_set_master(sfx, stage_master(stage_id), 0x50);
	bust_sfx_set_player(sfx, sfx_play, plat);
	bust_sfx_set_player_ex(sfx, sfx_play_ex, plat);
	bust_sfx_set_player_vag(sfx, sfx_play_vag, plat);
}

/* An attack's voice operation on a named slot: a stop, or new volumes, which keep the factors of the cue playing there
 * (format/sfx.h bust_sfx_slot_volume). `user` is the round's setup. */
static void voice_ctl(void *const user, int slot, int vol_l, int vol_r)
{
	bust_battle_setup *s = (bust_battle_setup *)user;
	if (vol_l < 0) {
		bust_platform_stop_slot((bust_platform *)s->voice_plat, slot); return;
	}
	bust_sfx_slot_volume(s->sfx, slot, &vol_l, &vol_r);
	bust_platform_set_slot_volume((bust_platform *)s->voice_plat, slot, vol_l, vol_r);
}

static void stop_ambience(bust_platform *plat)
{
	bust_platform_stop_slot(plat, BUST_AMBIENCE_SLOT_L);
	bust_platform_stop_slot(plat, BUST_AMBIENCE_SLOT_R);
}

/* The ambience pair's level, hard left and hard right, with each slot's cue factors (bust_sfx_slot_volume). */
static void ambience_volume(bust_sfx const *sfx, bust_platform *plat, int const v)
{
	int l = v, r = 0;
	bust_sfx_slot_volume(sfx, BUST_AMBIENCE_SLOT_L, &l, &r);
	bust_platform_set_slot_volume(plat, BUST_AMBIENCE_SLOT_L, l, r);
	l = 0; r = v;
	bust_sfx_slot_volume(sfx, BUST_AMBIENCE_SLOT_R, &l, &r);
	bust_platform_set_slot_volume(plat, BUST_AMBIENCE_SLOT_R, l, r);
}

/* The crowd ambience (ambience_init 0x8002673c and the fader's writes): the pair of looping voices at
 * level 7, then the levels the fader gives; the voices stop with the round. */
static void run_ambience(bust_battle_state *const b, bust_sfx *sfx, bust_platform *plat, bool const quiet)
{
	/* the port's FEVER TIME SKIP: the loops fade out over AMB_FADE ticks at the round's end, from the level they are at,
	 * instead of the cut (the win that would have led into the finale ends here, and the cut was abrupt) */
	enum { AMB_FADE = 25 };
	static int amb_vol = BUST_AMBIENCE_BASE * 128 / 127, amb_fade = -1;
	if (b->amb_start) {
		b->amb_start = false;
		amb_vol = BUST_AMBIENCE_BASE * 128 / 127;
		amb_fade = -1;
		stop_ambience(plat);
		/* no crowd where nobody competes (the port's): practice, the Tutorial, the Dance View */
		if (sfx && b->rules && !b->practice && !quiet) {
			bust_sfx_play_cue_ex(sfx, BUST_AMBIENCE_CUE_L, BUST_SFX_SIDE_ANY, BUST_AMBIENCE_SLOT_L, BUST_AMBIENCE_BASE, 0);
			bust_sfx_play_cue_ex(sfx, BUST_AMBIENCE_CUE_R, BUST_SFX_SIDE_ANY, BUST_AMBIENCE_SLOT_R, 0, BUST_AMBIENCE_BASE);
		}
	}
	if (b->amb_level >= 0) {
		amb_vol = b->amb_level * 128 / 127;
		ambience_volume(sfx, plat, amb_vol);
		b->amb_level = -1;
	}
	if (b->phase != BUST_PHASE_DONE) {
		return;
	}
	if (!b->no_finale) {
		stop_ambience(plat); return;
	}
	if (amb_fade < 0) {
		amb_fade = AMB_FADE;
	}
	if (amb_fade > 0) {
		amb_fade--;
		ambience_volume(sfx, plat, amb_vol * amb_fade / AMB_FADE);
	}
	if (amb_fade == 0) {
		stop_ambience(plat);
	}
}

/* The window and the framebuffer's presentation, from the settings. */
static void apply_window(bust_platform *plat, bust_settings const *set)
{
	int fw = 0, fh = 0, ww = 0, wh = 0;
	bust_settings_resolution(set, &fw, &fh);
	bust_settings_window_size(set, &ww, &wh);
	bust_platform_set_window(plat, fw, fh, (bust_fit_mode)bust_settings_present_mode(set),
		(bust_window_kind)bust_settings_window_type(set), ww, wh);
}

/* Swaps the renderer while running: the window rebuilt for OpenGL or the SDL renderer, the GL back end attached (the
 * renderer's textures are kept in memory and replayed into it: bust_gfx_attach_gl) or detached. On failure the old
 * renderer comes back and the setting follows it. */
/* The software renderer's frames presented through a GL of their own (bust_gl_upload_frame, an asynchronous upload)
 * instead of SDL's renderer, for devices where SDL_UpdateTexture of a 2x frame is the frame's largest cost
 * (.claude/docs/engine/RESOURCES.md). Off by default: the desktop keeps SDL's (cheap there, with its sharp bilinear step).
 * BUST_PRESENT_GL=1 turns it on. NULL when not. */
static bust_gl *g_present_gl;

/* The fixed-function pipeline over the machine's own graphics chip (chip.h), which the renderer hands its polygons to
 * and which shows the frames. NULL on a machine without one, and under BUST_RENDERER=software: the rasteriser's frames
 * through SDL's renderer. */
static bust_ff *g_chip;

static bool present_through_gl(void)
{
	char const *e = getenv("BUST_PRESENT_GL");
	if (e && *e) {
		return *e == '1';
	}
#ifdef __ANDROID__
	return true;
#else
	return false;
#endif
}

#ifdef BUST_VULKAN
/* The Vulkan back end on the platform's (Vulkan) window: made, given the window's surface, attached; NULL when it does not
 * start. */
static bust_vk *vulkan_attach(bust_platform *plat, bust_renderer *r)
{
	unsigned n = 0;
	char const *const *ext = bust_platform_vk_extensions(&n);
	char err[256] = "";
	bust_vk *vk = bust_vk_create((bust_vk_getproc)bust_platform_vk_getproc(), ext, n, bust_gfx_pixel_width(r), bust_gfx_pixel_height(r), err, sizeof err);
	if (!vk) {
		bust_warnf("Vulkan back end: %s\n", err); return NULL;
	}
	void *surface = bust_platform_vk_surface(plat, bust_vk_instance(vk));
	if (!surface || !bust_vk_set_surface(vk, surface, err, sizeof err)) {
		bust_warnf("Vulkan: %s\n", err[0] ? err : "no surface on the window");
		bust_vk_destroy(vk);
		return NULL;
	}
	bust_gfx_attach_vk(r, vk);
	return vk;
}
#endif

/* The renderer running now (the active one). */
static int running_renderer(bust_renderer *r)
{
#ifdef BUST_VULKAN
	if (bust_gfx_vk(r)) {
		return BUST_RENDERER_VULKAN;
	}
#endif
	return bust_gfx_gl(r) ? BUST_RENDERER_GL : BUST_RENDERER_SOFTWARE;
}

/* Swaps the renderer while running: the window rebuilt for OpenGL, Vulkan or the SDL renderer, the back end attached (it
 * replays every texture the renderer keeps), the audio and the controllers kept. On a failure the one that ran comes back
 * and the setting follows it. */
static bool renderer_open(bust_platform *plat, bust_renderer *r, int const kind)
{
#ifdef BUST_VULKAN
	if (kind == BUST_RENDERER_VULKAN) {
		return bust_platform_reopen_vulkan(plat, "Bust a Groove") && vulkan_attach(plat, r);
	}
#endif
	bool const want_gl = kind == BUST_RENDERER_GL;
	if (!bust_platform_reopen_video(plat, "Bust a Groove", want_gl || present_through_gl())) {
		return false;
	}
	if (want_gl) {
		char err[256] = "";
		bust_gl *gl = bust_gl_create(bust_platform_gl_getproc, bust_gfx_pixel_width(r), bust_gfx_pixel_height(r), err, sizeof err);
		if (!gl) {
			bust_errorf("OpenGL back end: %s\n", err); return false;
		}
		bust_gfx_attach_gl(r, gl);
	} else if (present_through_gl()) {
		char err[256] = "";
		g_present_gl = bust_gl_create(bust_platform_gl_getproc, bust_gfx_pixel_width(r), bust_gfx_pixel_height(r), err, sizeof err);
		if (!g_present_gl) {
			bust_errorf("the present through GL: %s\n", err);
		}
	}
	return true;
}

static void renderer_close(bust_renderer *r)
{
	bust_gl *const old = bust_gfx_gl(r);
	if (old) {
		bust_gfx_attach_gl(r, NULL); bust_gl_destroy(old);
	}
#ifdef BUST_VULKAN
	bust_vk *const vk = bust_gfx_vk(r);
	if (vk) {
		bust_gfx_attach_vk(r, NULL); bust_vk_destroy(vk);
	}
#endif
	if (g_present_gl) {
		bust_gl_destroy(g_present_gl); g_present_gl = NULL;
	}
	bust_shaders_forget_backend();   /* the next back end may get this one's address: the effects are applied to it anew */
}

static void switch_renderer(bust_platform *plat, bust_renderer *r, bust_settings *const set)
{
	int const want = bust_settings_renderer(set), was = running_renderer(r);
	if (want == was) {
		bust_settings_set_active_renderer(set, want); return;
	}
	renderer_close(r);
	if (!renderer_open(plat, r, want)) {   /* back to what ran */
		renderer_close(r);
		if (!renderer_open(plat, r, was)) {
			bust_errorf("cannot reopen the window\n"); plat->quit = true; return;
		}
		bust_settings_set_renderer(set, was);
	}
	int const now = running_renderer(r);
	bust_settings_set_active_renderer(set, now);
#ifdef BUST_VULKAN
	if (now == BUST_RENDERER_VULKAN) {
		printf("renderer: Vulkan, %s\n", bust_vk_device_name(bust_gfx_vk(r))); return;
	}
#endif
	printf("renderer: %s%s\n", now != BUST_RENDERER_GL ? "software" : bust_gl_name(bust_gfx_gl(r)),
		g_present_gl ? " (presented through GL)" : "");
}

/* The display's modes into the settings (the window resolutions offered). */
static void give_display_modes(bust_platform *plat, bust_settings *const set)
{
	int m[BUST_DISPLAY_MODES_MAX][3], dw = 0, dh = 0;
	{   /* DISPLAY OUT: whether an external display is there (its modes are the output's while EXTEND shows it) */
		int em[BUST_EXTERNAL_MODES_MAX][3];
		int const ne = bust_platform_external_modes(plat, em, BUST_EXTERNAL_MODES_MAX);
		bust_display_mode ex[BUST_EXTERNAL_MODES_MAX];
		for (int i = 0; i < ne; i++) {
			ex[i].width = em[i][0]; ex[i].height = em[i][1]; ex[i].hz = em[i][2];
		}
		bust_settings_set_external(set, ex, ne);
	}
	bust_settings_set_output(set, bust_platform_output(plat));
	int n = bust_platform_display_modes(plat, m, BUST_DISPLAY_MODES_MAX, &dw, &dh);
	/* a phone turned: its screen is held the way its window now is, which the display's mode does not follow on every
	 * system (the sides swapped, so the frame is made for the screen's shape: an upright one keeps the picture on top) */
	if (bust_platform_mobile() && plat->drawable_w > 0 && plat->drawable_h > 0 && dw > 0 && dh > 0
		&& (plat->drawable_w > plat->drawable_h) != (dw > dh)) {
		int const t = dw; dw = dh; dh = t;
		for (int i = 0; i < n; i++) {
			int const u = m[i][0]; m[i][0] = m[i][1]; m[i][1] = u;
		}
	}
	bust_display_mode r[BUST_DISPLAY_MODES_MAX];
	for (int i = 0; i < n; i++) {
		r[i].width = m[i][0]; r[i].height = m[i][1]; r[i].hz = m[i][2];
	}
	bust_settings_set_display_modes(set, r, n, dw, dh);
	int hz[BUST_RENDER_RATES_MAX], k = bust_settings_rate_choices(set, hz, BUST_RENDER_RATES_MAX), ww = 0, wh = 0;
	char rates[128] = "";
	for (int i = 0, o = 0; i < k; i++) {
		if (o >= (int)sizeof rates - 8) {
			break;
		}
		o += snprintf(rates + o, sizeof rates - (size_t)o, " %d", hz[i]);
	}
	bust_settings_window_size(set, &ww, &wh);
	bust_log("display: output %d, %d modes, desktop %dx%d, window %dx%d (type %d), rates%s (drawn at %d)", bust_settings_output(set), n,
		dw, dh, ww, wh, bust_settings_window_type(set), rates, bust_settings_render_hz(set));
}

/* Applies a settings change to the engine: a resolution change resizes the
 * framebuffer, and the projection is rebuilt because its screen origin
 * depends on the display's size. */
static int apply_settings(void *const user, int const flags)
{
	bust_settings_ctx *ctx = (bust_settings_ctx *)user;
	if (!ctx || !ctx->settings) {
		return 0;
	}
	int w = 0, h = 0;
	bust_settings_resolution(ctx->settings, &w, &h);
	if (flags & BUST_SETTING_RESIZE) {
		bust_gfx_resize(ctx->gfx, w, h);
	}
	if (flags & (BUST_SETTING_RESIZE | BUST_SETTING_REPROJECT)) {
		apply_view(ctx->gfx, ctx->scene, ctx->perspective,
			bust_settings_projection(ctx->settings) == BUST_PROJECTION_ENHANCED);
	}
	return 1;
}

/* Shows the finished frame: through the GL back end when one is attached
 * (the pixels stay on the GPU), otherwise from the software framebuffer. */
/* DISPLAY OUT's EXTEND in force this pass: the picture goes to the external display, the phone's screen is the touch
 * controller (drawn into the GL back end's second target, end_frame) */
static bool g_extend;
/* The running scene shader's outlines handed to a renderer (gfx.h bust_gfx_set_outline); `on` false: none. */
static void scene_outline(bust_renderer *const r, bool const on)
{
	f32 w[BUST_SHADER_PARTS], rgb[3];
	bool marks = false;
	bool const any = on && bust_shaders_outline(w, rgb, &marks);
	bust_gfx_set_outline(r, any ? w : NULL, rgb, on && marks);
}

static u64 tl_present_us, tl_present_max;   /* BUST_TIMING_LOG: the presents' time this second */
/* Shows pixels (w x h, the frame's size): as a frame of the machine's chip when it has the screen, through the software
 * present's GL when there is one (g_present_gl), else through SDL's renderer. */
static void present_pixels(bust_platform *plat, u32 const *px, int w, int h)
{
	if (g_chip) {
		if (bust_ff_picture(g_chip, px, w, h)) {
			bust_chip_show(g_chip, plat);
		}
		return;
	}
	if (g_present_gl) {
		bust_gl_upload_frame(g_present_gl, px, w, h);
		bust_platform_present_gl(plat, g_present_gl);
	} else {
		bust_platform_present_sized(plat, px, w, h);   /* the frame's size, or the flat layer's */
	}
}

static void present_frame(bust_platform *plat, bust_renderer *r)
{
	u64 t0 = bust_platform_micros();
	bust_gl *gl = bust_gfx_gl(r);
	if (g_chip) {
		bust_chip_show(g_chip, plat);
	} else
#ifdef BUST_VULKAN
	if (bust_gfx_vk(r)) {
		bust_platform_present_vk(plat, bust_gfx_vk(r));
	} else
#endif
	if (gl && g_extend && bust_platform_present_gl_external(plat, gl)) {
		/* the picture on the external display, then the phone's touch controller (end_frame's second target) */
		bust_gl_use_aux(gl, true);
		bust_platform_present_gl(plat, gl);
		bust_gl_use_aux(gl, false);
	} else if (gl) {
		bust_platform_present_gl(plat, gl);
	} else {
		int w = 0, h = 0;
		u32 const *px = bust_gfx_present_pixels(r, &w, &h);
		present_pixels(plat, px, w, h);
	}
	u64 d = bust_platform_micros() - t0;
	tl_present_us += d;
	if (d > tl_present_max) {
		tl_present_max = d;
	}
}

/* The round is decided: say how it went, and record it in the slot's progress. */
/* The slots the engine autosaves (set once they are loaded). */
static bust_slots *g_autosave_slots;

/* The menus' description box (the port's accessibility help, scripts/data/menus/help.bdat): the screen and row under the cursor,
 * NULL screen when no menu is up. */
static char const *help_needed_by;    /* the shader that needs the row under the cursor's value (help_target), NULL none */

static char const *help_target(bust_frontend const *const fe, bool const fe_active, bust_option_page const *const opage,
	bust_slot_screen const *const slot_screen,
	bust_pause const *const pause, char const **const key)
{
	static char page_screen[48];
	static char const *const art_key[] = { "ladder", "versus", "practice", "option", "dance_view" };
	*key = NULL;
	help_needed_by = NULL;
	if (opage->open) {
		if (opage->asking || opage->covered) {
			return NULL;
		}
		char const *const lock = opage->cursor >= 0 && opage->cursor < opage->count ? opage->rows[opage->cursor].lock : NULL;
		if (lock) {   /* why it cannot change, in place of what it does */
			*key = lock;
			return "lock";
		}
		snprintf(page_screen, sizeof page_screen, "%s%s", opage->lists ? "" : "page:", opage->name);
		if (opage->key_capture >= 0) {
			*key = "CAPTURE";   /* what the capture waits for, the help on or off */
		} else if (opage->cursor >= 0 && opage->cursor < opage->count) {
			bust_page_row const *const row = &opage->rows[opage->cursor];
			*key = row->help[0] ? row->help : row->label;
			help_needed_by = row->needed ? bust_shaders_needing(row->setting) : NULL;
		}
		return page_screen;
	}
	if (slot_screen->open) {
		if (slot_screen->mode == BUST_SLOT_RESTORE) {
			*key = "RESTORE";   /* why it asks */
		}
		return "saves";
	}
	if (pause && pause->active) {
		if (pause->ask) {
			*key = pause->choice == 0 ? "YES" : "NO";
		} else if (pause->prompt) {
			*key = pause->choice == 0 ? pause->retry : pause->choice == 1 ? pause->exit : pause->quit;
		} else {
			*key = pause->choice == 0 ? pause->retry : pause->quit;
		}
		return "pause";
	}
	if (fe_active && fe->screen == BUST_FE_MENU && fe->menu_cursor >= 0 && fe->menu_cursor < fe->menu_count) {
		bust_fe_row const *row = &fe->menu_row[fe->menu_cursor];
		*key = row->art >= 0 && row->art < 5 ? art_key[row->art] : row->label;
		return fe->menu_name;
	}
	return NULL;
}

static char help_reported[64][48];   /* the overflowing texts reported since the box was last shown */
static int help_nrep;

/* The help box's text for the screen and row: drawn by frontend_draw (bust_fe_draw_help_box) at a fixed two lines; a text
 * that overflows is cut with "..." and reported once each time the box is shown (the help texts are checked at build time
 * too: tools/check_help.c). */
static void draw_menu_help(bust_renderer *r, char const *const screen, char const *const key, bool const bar)
{
	char text[512];
	if (!screen) {
		return;
	}
	int const effect = !strcmp(screen, "page:shaders") ? bust_shaders_by_name(key) : -1;
	/* an achievement's row: its description, the server's own text */
	bool const cheevo = !strcmp(screen, "page:" BUST_CHEEVOS_PAGE) && bust_cheevos_page_help(key, text, (int)sizeof text);
	/* a pack's row: its file and what its marks mean */
	bool const pack = !strcmp(screen, "page:" BUST_PACKS_PAGE) && bust_packs_page_help(key, text, (int)sizeof text);
	if (effect >= 0) {   /* a shader effect's row: its description and what it needs (app/shaders.h), in the language already */
		bust_shaders_help(effect, text, sizeof text);
	} else if (cheevo || pack) {
		/* written already */
	} else if (!bust_script_help(screen, key, text, (int)sizeof text)) {
		if (strcmp(screen, "lock") || !key) {
			return;
		}
		snprintf(text, sizeof text, "%s", key);   /* a row script's own reason */
	}
	if (effect < 0 && !cheevo) {   /* the language's sentence (lang/<letter>_text.txt), as written */
		char const *t = bust_tr_sentence(text);
		if (t != text) {
			snprintf(text, sizeof text, "%s", t);
		}
	}
	if (help_needed_by) {   /* a starred row: the shader that needs its value */
		size_t const k = strlen(text);
		snprintf(text + k, sizeof text - k, "%s%s %s", k ? "\n" : "", bust_tr_text("shaders.needed_by"), help_needed_by);
	}
	if (bust_fe_draw_help_box(r, text, bar)) {
		char id[48];
		snprintf(id, sizeof id, "%.20s/%.26s", screen, key ? key : "*");
		bool seen = false;
		for (int i = 0; i < help_nrep; i++) {
			if (seen) {
				break;
			}
			seen = !strcmp(help_reported[i], id);
		}
		if (!seen && help_nrep < 64) {
			snprintf(help_reported[help_nrep++], sizeof help_reported[0], "%s", id);
			bust_log("help: the text for %s overflows the box's %d lines (cut): \"%s\"", id, BUST_FE_HELP_LINES, text);
		}
	}
}

/* The help's toggle: when the box is turned on, the overflow reports start over (once per time the box is shown). */
static void help_shown(bool const on)
{
	if (on) {
		help_nrep = 0;
	}
}

/* The weighted order's places: each dancer's mean column in the content's four rows (1-based), then the file's; its spread
 * and custom stages' weight. */
static void story_places(bust_data const *d, f32 place[BUST_ROSTER_MAX], f32 *const spread, f32 *const custom_weight)
{
	for (int id = 0; id < BUST_ROSTER_MAX; id++) {
		int sum = 0, n = 0;
		for (int row = 0; row < 4; row++) {
			for (int col = 0; col < d->ladder_len[row]; col++) {
				if ((s8)d->ladder[row][col] == id) {
					sum += col + 1; n++;
				}
			}
		}
		place[id] = n ? (f32)sum / (f32)n : 6.0f;
	}
	*spread = 3.0f;
	*custom_weight = 3.0f;
	bust_script_story_order(place, spread, custom_weight);
}

/* Free Play's STORY CURVE: the score assumed for each earlier Story round won (+3 to the AI counter a round; the port's choice). */
enum { FREE_PLAY_TYPICAL_WIN = 45000 };

static void report_round(bust_battle_state const *const b, bust_progress *const g)
{
	int h = b->human;
	s32 const sc = b->ctx.score[h];
	static char const *const verdict[] = { "lost", "won", "won the last round: the run is cleared", "lost, retried (Start in the countdown)" };
	printf("round %s: score %d against %d, ladder cursor %d, next opponent %d, AI counter %d\n",
		verdict[b->result], sc, b->ctx.score[1 - h], b->ladder.cursor,
		b->rules && b->result == BUST_ROUND_NEXT ? bust_ladder_peek(&b->ladder, &b->data) : -1,
		b->ladder.ai_level);
	if (!g) {
		return;
	}
	g->songs_played++;
	if (b->result != BUST_ROUND_LOST && b->result != BUST_ROUND_RETRY) {
		g->songs_cleared++;
	}
	if (sc > g->best_score) {
		g->best_score = sc;
	}
	g->total_score += sc;
	if (b->rules && !b->versus && !b->free_play && !b->practice && !b->demo && (b->result == BUST_ROUND_NEXT || b->result == BUST_ROUND_CLEARED)) {
		g->story_wins++;
		g->story_win_score += sc;
	}
	if (b->ctx.ps[h].combo > g->best_combo) {
		g->best_combo = b->ctx.ps[h].combo;
	}
	if (g->last_dancer >= 0) {
		bust_dancer_progress *d = &g->dancer[g->last_dancer];
		d->played++;
		if (b->result != BUST_ROUND_LOST && b->result != BUST_ROUND_RETRY) {
			d->cleared++;
		}
		if (sc > d->best_score) {
			d->best_score = sc;
		}
		d->total_score += sc;
		if (b->ctx.ps[h].combo > d->best_combo) {
			d->best_combo = b->ctx.ps[h].combo;
		}
	}
}

/* Writes a song (0..39) to a stereo 37,800 Hz WAV: the whole of it, decoded
 * from the RAW XA sectors, without loading anything else. */
/* A disc image given as --disc (a .cue, a raw .bin or a cooked .iso: the player's dump as it is) is extracted once, every
 * language kept, to <data dir>/discs/<image name>/, and the engine runs from that tree (the edition is the tree's boot
 * file, game/region.h; its content goes to <data dir>/scripts/<image name>). A stamp file marks a finished extraction, so
 * an interrupted one is redone. Returns the tree, or NULL with a message. */
static char const *disc_from_image(char const *const image)
{
	size_t n = strlen(image);
	char const *const ext = n > 4 ? image + n - 4 : "";
	char e[5] = { 0 };
	for (int k = 0; k < 4 && ext[k]; k++) {
		e[k] = (char)tolower((unsigned char)ext[k]);
	}
	if (strcmp(e, ".cue") && strcmp(e, ".bin") && strcmp(e, ".iso")) {
		return image;
	}
	char const *base = image;
	for (char const *q = image; *q; q++) {
		if (*q == '/' || *q == '\\') {
			base = q + 1;
		}
	}
	static char tree[1200];
	snprintf(tree, sizeof tree, "%sdiscs/%.*s", bust_data_dir(), (int)(strlen(base) - 4), base);
	char stamp[1300];
	snprintf(stamp, sizeof stamp, "%s/.extracted", tree);
	FILE *sf = fopen(stamp, "r");
	if (sf) {
		fclose(sf); return tree;
	}
	char err[256];
	bust_discimg *d = bust_discimg_open(image, err, sizeof err);
	if (!d) {
		bust_errorf("cannot read the disc image %s: %s\n", image, err); return NULL;
	}
	if (!bust_discimg_is_raw(d)) {
		bust_warnf("%s is a cooked (2048-byte) image: it has no music or movies; use the .cue / .bin dump\n", image);
	}
	bust_infof("extracting %s to %s (once)...\n", image, tree);
	bust_discimg_stats st;
	bool ok = bust_make_dirs(tree) && bust_discimg_extract(d, tree, stderr, NULL, NULL, &st);
	bust_discimg_close(d);
	if (!ok) {
		bust_errorf("cannot extract %s to %s\n", image, tree); return NULL;
	}
	sf = fopen(stamp, "w");
	if (sf) {
		fclose(sf);
	}
	bust_infof("extracted %d files\n", st.files);
	return tree;
}

static int export_song(char const *const disc, int const song, char const *path)
{
	bust_music *const m = bust_music_create(disc);
	if (!m || !bust_music_play(m, song)) {
		bust_errorf("cannot play song %d (are the RAW XA files in %s/XA?)\n", song, disc);
		if (m) {
			bust_music_destroy(m);
		}
		return 1;
	}
	double const dur = bust_music_duration(m);
	u32 total = (u32)(dur * BUST_XA_RATE_37800);
	s16 *pcm = bust_alloc((size_t)total * 2 * sizeof(s16));
	int rc = 1;
	if (pcm) {
		u32 got = 0;
		while (got < total) {
			u32 chunk = total - got;
			if (chunk > 4096) {
				chunk = 4096;
			}
			u32 n = bust_music_read(m, pcm + got * 2, chunk);
			if (!n) {
				break;
			}
			got += n;
		}
		if (write_wav(path, pcm, got, BUST_XA_RATE_37800, 2)) {
			printf("wrote %s: song %d, %u frames, %.1f s\n", path, song, got,
				(double)got / BUST_XA_RATE_37800);
			rc = 0;
		} else {
			bust_errorf("cannot write %s\n", path);
		}
		bust_free(pcm);
	}
	bust_music_destroy(m);
	return rc;
}

/* Writes a movie's soundtrack to a stereo WAV. */
static int export_movie_audio(char const *path, char const *const wav)
{
	u32 frames = 0, rate = 0;
	s16 *pcm = bust_fmv_audio(path, &frames, &rate);
	if (!pcm) {
		bust_warnf("no audio in %s\n", path); return 1;
	}
	bool ok = write_wav(wav, pcm, frames, rate, 2);
	if (ok) {
		printf("wrote %s: %u frames at %u Hz, %.1f s\n", wav, frames, rate, (double)frames / rate);
	}
	bust_free(pcm);
	return ok ? 0 : 1;
}

/* The --fmv sink: dumps one frame to a PNG, or shows each frame in the window
 * at its time. */
typedef struct {
	char const *shot;
	u32 stop_at;             /* the frame to dump (0 = the last one allowed) */
	bust_platform *plat;
	u32 start_ticks;
	bool windowed;
} fmv_ctx;

static bool fmv_sink(void *const user, u32 const *const argb, int w, int h, double const seconds, u32 const index)
{
	fmv_ctx *const c = (fmv_ctx *)user;
	if (c->windowed) {
		/* Wait for the frame's time, then show it. */
		u32 const due = c->start_ticks + (u32)(seconds * 1000.0);
		u32 const now = bust_platform_ticks();
		if (due > now) {
			bust_platform_delay(due - now);
		}
		present_pixels(c->plat, argb, w, h);
		return !bust_platform_quit(c->plat);
	}
	if (c->shot && index == c->stop_at) {
		write_png(c->shot, argb, w, h);
		printf("wrote %s (frame %u, %.2f s)\n", c->shot, index, seconds);
		return false;
	}
	return true;
}

static int run_fmv(char const *const disc, char const *name, bool const headless, char const *const shot, int frames,
	char const *const audio_wav)
{
	char path[1600];
	size_t n = strlen(name);
	bool const has_ext = n > 4 && !strcmp(name + n - 4, ".STR");
	int k = snprintf(path, sizeof(path), "%s/STR/%s%s", disc, name, has_ext ? "" : ".STR");
	if (k < 0 || (size_t)k >= sizeof path) {
		bust_warnf("the movie's path is too long\n"); return 1;
	}
	if (audio_wav) {
		return export_movie_audio(path, audio_wav);
	}
	fmv_ctx ctx;
	memset(&ctx, 0, sizeof(ctx));
	ctx.shot = shot;
	ctx.stop_at = frames > 0 ? (u32)frames - 1 : 0;
	bust_fmv_stats st;
	bust_platform plat;
	if (!headless) {
		if (!bust_platform_open(&plat, "Bust a Groove", 320, 240)) {
			return 1;
		}
		bust_platform_set_window(&plat, 320, 240, BUST_FIT_INTEGER, BUST_WINDOW_WINDOWED, 640, 480);
		ctx.plat = &plat;
		ctx.windowed = true;
		/* The movie's audio, in stereo. */
		u32 af = 0, rate = 0;
		s16 *pcm = bust_fmv_audio(path, &af, &rate);
		if (pcm) {
			bust_platform_play_stereo(&plat, BUST_MIXER_SLOT_MOVIE, pcm, af, rate, 128);
			bust_free(pcm);
		}
		ctx.start_ticks = bust_platform_ticks();
	}
	if (!bust_fmv_play(path, fmv_sink, &ctx, &st)) {
		bust_errorf("cannot read the movie %s\n", path);
		return 1;
	}
	printf("movie %s: %u frames of %dx%d, %.1f s, %u undecodable, audio %u frames at %u Hz\n",
		name, st.frames, st.width, st.height, st.duration, st.errors, st.audio_frames, st.audio_rate);
	if (!headless) {
		bust_platform_close(&plat);
	}
	return st.errors ? 1 : 0;
}


typedef struct {
	bust_platform *plat;
	bust_renderer *r;
	u32 start_ticks;
	bust_input_map const *map;
	bool skipped;
	int lag;                 /* how much later than written the pictures are shown, ms (movie_lag) */
	u32 late, worst;         /* the pictures ready over MOVIE_LATE_MS after they were due, and the longest such, ms */
	u32 asked;               /* when the picture in hand was asked about (movie_late), before it was decoded */
	u32 cost[2];             /* what the last two pictures took from there to the screen, their waits apart, ms */
} ending_ctx;

/* The settings the movies and the logos read for SYSTEM > BACKGROUND (they run outside the main loop's pace_background). */
static bust_settings const *g_bg_settings;

/* The window in the background outside the main loop: without ACTIVE IN BACKGROUND everything holds (the sound paused)
 * until the window is back, and the returned time is how long it held; with it, MUTE IN BACKGROUND silences the output. */
static u32 hold_in_background(bust_platform *plat)
{
	if (!g_bg_settings) {
		return 0;
	}
	u32 held = 0;
	if (plat->background && !bust_settings_bg_active(g_bg_settings)) {
		u32 const t0 = bust_platform_ticks();
		bust_platform_set_audio_paused(plat, true);
		while (plat->background && !bust_platform_quit(plat)) {
			bust_platform_delay(50); bust_platform_poll_input(plat);
		}
		bust_platform_set_audio_paused(plat, false);
		held = bust_platform_ticks() - t0;
		bust_log("background: frozen %u ms", (unsigned)held);
	}
	bust_platform_set_hush(plat, plat->background && bust_settings_bg_mute(g_bg_settings));
	return held;
}

/* An upright phone's controller under the logos' and the movies' pictures (outside the main loop: its layout taken here,
 * as touch_buttons takes it): shown from the first frame on, as on every other screen. */
static bust_touch_overlay g_touch;              /* The volume's bar over the frame being drawn: every loop that draws one calls it before bust_gfx_end (the main loop's
 * end_frame, the movies, the logos, a load's black frame), so a volume key shows it at once wherever the game is. */
static void volume_bar(bust_renderer *r)
{
	bool const layer = g_touch.screen && g_touch.w > 0;
	bust_volume_bar_draw(r, layer ? g_touch.w : 0, layer ? g_touch.h : 0);
}

/* defined with the touch buttons below */
static bust_ascifont const *g_quit_font;
static bust_settings const *g_touch_settings;
static void controller_under(bust_platform *p, bust_renderer *r)
{
	bust_settings const *const set = g_touch_settings ? g_touch_settings : g_bg_settings;
	if (!set || !bust_settings_phone(set) || p->out_w <= 0 || p->out_h <= p->out_w || !bust_gfx_screen_layer(r) || p->pic_h <= 0) {
		return;
	}
	int const tw = 256, th = (int)((s64)256 * p->out_h / p->out_w);
	bust_touch_overlay_set_area((p->pic_y + p->pic_h) * th / p->out_h);
	float const ds = bust_platform_display_scale(p);
	bust_touch_overlay_set_density(ds > 0.0f ? 256.0f * ds / (float)p->out_w : 0.0f);
	bust_touch_overlay_set_controller(true, 1.0f);
	bust_touch_block blk[BUST_TOUCH_ITEMS];
	for (int k = 0; k < BUST_TOUCH_ITEMS; k++) {
		f32 v[3]; bust_settings_touch_block(set, 1, k, v); blk[k] = (bust_touch_block){ v[0], v[1], v[2] };
	}
	bust_touch_overlay_set_blocks(blk);
	g_touch.screen = true;
	g_touch.xs = 1.0f;
	/* the labels' squeeze onto the layer's square units, as touch_buttons sets it (left at 0 they drew half again as wide) */
	g_touch.text_xs = p->pic_w > 0 && bust_gfx_height(r) > 0 ? (f32)p->pic_h * (f32)bust_gfx_width(r) / ((f32)p->pic_w * (f32)bust_gfx_height(r)) : 1.0f;
	bust_touch_overlay_update(&g_touch, BUST_TOUCH_SHOW, NULL, 0, false, false, BUST_TOUCH_CTX_BATTLE, true, tw, th);
	bust_touch_overlay_draw(&g_touch, BUST_TOUCH_SHOW, r, g_quit_font);
}

/* The movie's sound goes to the mixer whole: its pictures wait for it to be heard, less what a picture takes to be shown. The
 * output and its latency are known only once it plays, and may change; a change under 20 ms is the measurement's noise. */
static int movie_lag(bust_platform *plat, int const lag)
{
	int const now = (int)lround((bust_platform_sound_lag(plat) - bust_platform_video_latency(plat)) * 1000.0);
	int const target = now < 0 ? 0 : now;
	if (target - lag < 20 && lag - target < 20) {
		return lag;
	}
	bust_log("movie: the pictures %d ms after the sound is mixed (%s)", target, bust_platform_bluetooth(plat) ? "Bluetooth" : "not Bluetooth");
	return target;
}

static void net_background(void);
static void cheevos_background(void);
struct app;
static void cheevos_mark(struct app *a, char const *why);

/* One movie frame: wait for its time, draw it as a picture, present, and watch
 * for Start or Cross (mode 28 lets the active player's Start skip it). */
/* An automation script (script/auto.h) on a screen outside the main loop (the logos, a movie): its step run with that
 * screen's name; true when it pressed what skips it there (START, CROSS or Esc), as a player's press does. */
static bust_battle_setup const *g_auto_setup;   /* for a movie's and the logos' view: what is held under them */
static bust_renderer *g_auto_r;

static bool auto_skip(char const *const screen)
{
	if (!bust_auto_active()) {
		return false;
	}
	bust_auto_view av;
	memset(&av, 0, sizeof av);
	av.screen = screen;
	av.setup = g_auto_setup;
	av.r = g_auto_r;
	av.micros = bust_platform_micros();
	bust_auto_input ai;
	bust_auto_step(&av, &ai);
	return (ai.pressed & (BUST_PAD_START | BUST_PAD_CROSS)) != 0 || strchr(ai.keys, BUST_KEY_ESCAPE) != NULL;
}

/* A movie's picture is 15 a second. One that would reach the screen over half a picture's time late is left out
 * (bust_fmv_late), so a machine that cannot decode every picture in its time stays with the movie's sound: when it would
 * get there is told from what the last two pictures took, the lesser (one long picture, a first draw, says nothing of
 * the next). Each one left out brings the next a picture's time nearer its hour, so pictures are always shown. */
enum { MOVIE_LATE_MS = 33 };

/* A movie's picture (its plane of w x h texels, which the texture takes: *rgba left NULL) as a direct texture of the
 * renderer's. */
static u32 movie_texture(bust_renderer *const r, u8 **const rgba, int const w, int const h)
{
	bust_texture t;
	memset(&t, 0, sizeof(t));
	t.w = (u32)w; t.h = (u32)h; t.direct = true;
	t.plain = true;   /* the decoder writes every texel with alpha 255 (format/mdec.h) */
	t.rgba = *rgba;
	*rgba = NULL;
	return bust_gfx_upload_texture(r, &t);
}

/* The picture over the frame, under what a movie keeps on top of it. */
static void movie_draw(ending_ctx *const c, u32 const tex, int const w, int const h)
{
	bust_gfx_begin(c->r, 0);
	bust_fe_draw_picture(c->r, tex, w, h);
	controller_under(c->plat, c->r);
	volume_bar(c->r);
	bust_gfx_end(c->r);
}

static bool ending_sink(void *const user, u8 **const rgba, int w, int h, double const seconds, u32 const index)
{
	(void)index;
	ending_ctx *const c = (ending_ctx *)user;
	net_background();
	cheevos_background();
	u32 const held = hold_in_background(c->plat);
	c->start_ticks += held;
	c->lag = movie_lag(c->plat, c->lag);
	u32 const due = c->start_ticks + (u32)c->lag + (u32)(seconds * 1000.0);
	u32 const now = bust_platform_ticks();
	if (due > now) {
		bust_platform_delay(due - now);
	} else if (now - due > MOVIE_LATE_MS) {
		c->late++;
		c->worst = now - due > c->worst ? now - due : c->worst;
	}
	u32 const waited = held + (bust_platform_ticks() - now);
	u32 tex = 0;
	BUST_SECT("movie texels", tex = movie_texture(c->r, rgba, w, h));
	BUST_SECT("movie draw", movie_draw(c, tex, w, h));
	if (tex) {
		bust_gfx_free_texture(c->r, tex);
	}
	BUST_SECT("movie show", present_frame(c->plat, c->r));
	bust_sect_pass();   /* BUST_SECT: a movie's picture is a pass */
	u32 const took = bust_platform_ticks() - c->asked;
	c->cost[1] = c->cost[0];
	c->cost[0] = took > waited ? took - waited : 0;
	u32 pad = bust_input_map_pad(c->map, c->plat->keys_pressed, true) | bust_platform_controller_buttons(c->plat);
	bool const esc = bust_key_on(c->plat->keys_pressed, BUST_KEY_ESCAPE);
	bool const tap = (c->plat->mouse_pressed & BUST_MOUSE_LEFT) != 0 || c->plat->back_pressed;   /* a touch skips as Start does */
	if ((pad & (BUST_PAD_START | BUST_PAD_CROSS)) || esc || tap || auto_skip("movie")) {
		c->skipped = true; return false;
	}
	return !bust_platform_quit(c->plat);
}

#if BUST_MACHINE_CLOCK
enum { CLOCK_RATE_FULL = 60 };   /* the rate a round is drawn at where the clock allows: bust_machine_clock_for's */
static int g_clock_asked;        /* the clock asked for last outside a movie (clock_start, clock_follow); 0: none yet */
static int g_clock_full;         /* the full rate's */
static bool g_clock_held;        /* BUST_CLOCK: the system holds its own, nothing more is asked */
#endif

/* A movie plays at the clock its frames need, above the one in force or under it, which comes back after it. Asked
 * for before the movie's sound starts: a system may hold the program while it changes its clock. */
static void movie_clock(bool const playing)
{
#if BUST_MACHINE_CLOCK
	if (!g_clock_held && g_clock_asked && bust_machine_clock_movie() != g_clock_asked) {
		(void)bust_machine_set_clock(playing ? bust_machine_clock_movie() : g_clock_asked);
	}
#else
	(void)playing;
#endif
}

static bool movie_late(void *const user, double const seconds)
{
	ending_ctx *const c = (ending_ctx *)user;
	u32 const due = c->start_ticks + (u32)c->lag + (u32)(seconds * 1000.0);
	c->asked = bust_platform_ticks();
	u32 const shown = c->asked + (c->cost[0] < c->cost[1] ? c->cost[0] : c->cost[1]);
	return shown > due && shown - due > MOVIE_LATE_MS;
}

/* A movie's sound for the mixer's stream voice (bust_mixer_stream_fn). */
static u32 movie_sound(void *const user, s16 *const out, u32 const frames, bool *const end)
{
	return bust_str_read_audio((bust_str *)user, out, frames, end);
}

/* Plays the movie STR/<name>.STR from the disc tree, skippable by Start or Cross.
 * False when the file is not there. The movie's sound plays in stereo. */
static bool play_movie(bust_platform *plat, bust_renderer *r, bust_input_map const *const map,
	bust_assets *assets, char const *name)
{
	/* STR/<name>.STR from the disc tree, or the pack's `file/STR/<name>.STR` (bustpack stores the raw sectors) */
	char rel[64];
	snprintf(rel, sizeof(rel), "STR/%s.STR", name);
	/* read as it plays, a second at a time, where the file allows it (a tree's, a pack's chunked entry); an older pack's
	 * entry whole */
	bust_io io;
	bust_str *str = bust_assets_movie_io(assets, rel, &io) ? bust_str_open_stream(&io) : NULL;
	if (!str) {
		size_t n = 0;
		bool entry = false;
		u8 *const data = bust_assets_read_movie(assets, rel, &n, &entry);
		str = entry ? bust_str_open_entry(data, n) : bust_str_open_owned(data, n);
	}
	if (!str) {
		return false;
	}
	ending_ctx ctx = { .plat = plat, .r = r, .map = map };
	if (g_bg_settings) {   /* the intro comes before the main loop, which hands it over every pass */
		bust_platform_set_bluetooth_delay(plat, bust_settings_bt_delay(g_bg_settings));
	}
	/* the sound's sectors are decoded by the mixer's voice as it plays them: the XA's two channels (MONO output folds
	 * them in the mixer) */
	movie_clock(true);
	u32 const rate = bust_str_audio_rate(str);
	if (rate) {
		bust_platform_play_stream(plat, BUST_MIXER_SLOT_MOVIE, movie_sound, str, rate, 128);
	}
	ctx.start_ticks = bust_platform_ticks();
	bust_fmv_stats st;
	bool ok = bust_fmv_play_planes(str, ending_sink, movie_late, &ctx, &st);
	movie_clock(false);
	/* The sound is the movie's: a skip (or the last picture) ends it. */
	bust_platform_stop_slot(plat, BUST_MIXER_SLOT_MOVIE);
	bust_str_close(str);
	bust_platform_reset_clock();   /* the loop's frame clock starts over: the movie's time is no catch-up (the title's fade-in) */
	char out[64] = "", late[64] = "";
	if (st.dropped) {
		snprintf(out, sizeof out, ", %u left out", (unsigned)st.dropped);
	}
	if (ctx.late) {
		snprintf(late, sizeof late, ", %u late (%u ms at most)", (unsigned)ctx.late, (unsigned)ctx.worst);
	}
	bust_log("movie %s: %u frames%s%s%s", name, st.frames, ctx.skipped ? " (skipped)" : "", out, late);
	return ok;
}

/* The settings' input map and the slot's rebind applied to a key set (`keys_pressed` or `keys_down`) and a controller mask
 * (presses or held buttons). The face buttons are rebound on top: the physical buttons become the logical ones the rules use. */
/* The controller's face positions through the rebind, the spare bottom button as the cross, Select / shoulders / triggers
 * passed through (BUST_PHYS_EXTRA_MASK). Without a rebind (no slot, player 2) the default one: square left, circle right,
 * triangle top, which on a DualShock 4 / DualSense is the console's own layout. */
static u32 map_ctrl(bust_rebind const *rebind, u32 const ctrl)
{
	bust_rebind def;
	if (!rebind) {
		bust_rebind_default(&def); rebind = &def;
	}
	u32 out = ctrl & (BUST_PAD_UP | BUST_PAD_DOWN | BUST_PAD_LEFT | BUST_PAD_RIGHT | BUST_PAD_START | BUST_PHYS_EXTRA_MASK);
	u32 const phys = ctrl & BUST_PHYS_FACE_MASK;
	out |= bust_rebind_press(rebind, phys) & (BUST_PAD_SQUARE | BUST_PAD_CIRCLE | BUST_PAD_TRIANGLE);
	/* the cross: the face position the rebind leaves free (the bottom by default; app/pad_icons.c draws the same one) */
	static u32 const pos[4] = { BUST_PHYS_FACE_BOTTOM, BUST_PHYS_FACE_RIGHT, BUST_PHYS_FACE_LEFT, BUST_PHYS_FACE_TOP };
	for (int k = 0; k < 4; k++) {
		bool used = false;
		for (int f = 0; f < BUST_FACE_COUNT; f++) {
			used |= rebind->pad[f] == (int)pos[k];
		}
		if (!used) {
			if (phys & pos[k]) {
				out |= BUST_PAD_CROSS;
			}
			break;
		}
	}
	return out;
}

/* Player 1's pad bits: the controller through map_ctrl and the slot's rebind (its Cross / Circle swapped under the Japanese
 * confirm on a menu), and the keyboard's actions (bust_input_map_pad: on a menu CONFIRM and BACK are the confirm and back
 * whatever the layout). The keyboard's moves are the input map's alone: the rebind's key half is not consulted. In play the
 * keyboard's PAUSE gives no Start here: the main loop presses it where the pause can open. */
static u32 map_pad(bust_input_map const *const map, bust_rebind const *const rebind, u8 const *keys, u32 const ctrl, bool const menu, bust_settings const *settings)
{
	u32 cpad = map_ctrl(rebind, ctrl);
	if (menu) {
		cpad = bust_settings_menu_buttons(settings, cpad);
	}
	u32 kpad = bust_input_map_pad(map, keys, menu);
	if (!menu) {
		kpad &= ~(u32)BUST_PAD_START;
	}
	return kpad | cpad;
}

/* Player 2: WASD and F G H T Y on the keyboard, and the second controller. */
static struct { char key; u32 button; } const p2keys[] = {
	{ 'w', BUST_PAD_UP }, { 's', BUST_PAD_DOWN }, { 'a', BUST_PAD_LEFT }, { 'd', BUST_PAD_RIGHT },
	{ 'f', BUST_PAD_SQUARE }, { 'g', BUST_PAD_CIRCLE }, { 'h', BUST_PAD_TRIANGLE },
	{ 't', BUST_PAD_CROSS }, { 'y', BUST_PAD_START }
};

/* True when one of player 2's keys was pressed this pass; *other a key that is not theirs. */
static bool p2_keys_pressed(u8 const *keys, size_t const n, bool *other)
{
	bool p2 = false;
	*other = false;
	for (size_t i = 0; i < n * 8; i++) {
		if (!bust_key_on(keys, (int)i)) {
			continue;
		}
		bool mine = false;
		for (size_t k = 0; k < sizeof p2keys / sizeof p2keys[0]; k++) {
			mine |= (size_t)(u8)p2keys[k].key == i;
		}
		if (mine) {
			p2 = true;
		} else {
			*other = true;
		}
	}
	return p2;
}

static u32 map_pad2(u8 const *keys, u32 const ctrl)
{
	u32 pad = map_ctrl(NULL, ctrl);   /* the second controller with the default face positions */
	for (size_t k = 0; k < sizeof(p2keys) / sizeof(p2keys[0]); k++) {
		if (bust_key_on(keys, p2keys[k].key)) {
			pad |= p2keys[k].button;
		}
	}
	return pad;
}

/* The five publisher logos (modes 1/2) at the game's rate (the vblank, BUST_TICK_HZ); Start skips them on both editions
 * (NTSC-U's adver_logo_step has no Start test). On NTSC-U the logo movie (STR\989STUDI.STR, mode 2's substate 0)
 * plays first. */
static void play_logos(bust_platform *plat, bust_renderer *r, bust_input_map const *const map, bust_fe_art *const art)
{
	bust_fe_art_ensure_screens(art, r);
	if (!art->logo[0]) {
		return;
	}
	bust_logos l;
	bust_logos_init(&l);
	u32 start = bust_platform_ticks();
	u32 frame = 0, next;
	while (!bust_logos_done(&l)) {
		bool const quit = bust_platform_quit(plat);
		cheevos_background();
		u32 const pad = bust_input_map_pad(map, plat->keys_pressed, true) | bust_platform_controller_buttons(plat);
		if (quit) {
			break;
		}
		bool const esc = bust_key_on(plat->keys_pressed, BUST_KEY_ESCAPE);
		bust_logos_tick(&l, (pad & BUST_PAD_START) != 0 || (bust_input_map_pad(map, plat->keys_pressed, true) & BUST_PAD_CROSS) || esc || (plat->mouse_pressed & BUST_MOUSE_LEFT) || plat->back_pressed
			|| auto_skip("logos"));
		bust_gfx_begin(r, 0);
		if (!bust_logos_done(&l)) {
			bust_fe_draw_logo(art, r, l.index, bust_logos_fade(&l));
		}
		controller_under(plat, r);
		volume_bar(r);
		bust_gfx_end(r);
		present_frame(plat, r);
		start += hold_in_background(plat);
		next = start + (u32)((f64)++frame * 1000.0 / BUST_TICK_HZ);
		u32 const now = bust_platform_ticks();
		if (next > now) {
			bust_platform_delay(next - now);
		}
	}
	bust_platform_reset_clock();   /* the logos' time is no catch-up for the loop after them */
}

/* Dancer `id`'s ending movie (mode 27/28); false when the dancer has none. */
static bool play_ending_movie(bust_platform *plat, bust_renderer *r, bust_input_map const *const map,
	bust_assets *assets, int id)
{
	bust_char_def const *const cd = bust_content_character_id(id);   /* its [dancer] ending (ADVER's table 0x800ae2bc) */
	if (!cd || !cd->ending[0]) {
		return false;
	}
	return play_movie(plat, r, map, assets, cd->ending);
}

/* The port's quit dialog (Esc), drawn over whatever the frame shows, before the frame's end; the touch buttons over it. */
/* Whether a select's target (a 1P slot, a versus cell) is player 1's cursor already. */
static bool fe_cell_is_cursor(bust_frontend const *const f, bust_hit_kind hk, int hi)
{
	if (hk == BUST_HIT_SELECT) {
		return f->free_play && f->fp_phase == 1 ? f->fp_slot == hi : f->slot == hi;
	}
	if (hk == BUST_HIT_VERSUS) {
		return f->v_cursor[0] == hi;
	}
	return false;
}

/* The song's beat from data/song_beats.bdat [beats: song bpm first] (a mod's first): its period and its first beat in
 * seconds; false when the table has no row for it. */
static bool song_beat(int const song, double *const period, double *const first)
{
	char path[1200], err[300] = "";
	bust_engine_file("data/song_beats.bdat", path, sizeof path);
	bdat *f = bdat_load(path, err, sizeof err);
	if (!f) {
		return false;
	}
	bool ok = false;
	int const sec = bdat_section(f, "beats");
	int const nrows = sec >= 0 && bdat_columns(f, sec) == 3 ? bdat_rows(f, sec) : 0;
	for (int i = 0; i < nrows && !ok; i++) {
		char num[16], bpm[32], at[32];
		if (bdat_row_text(f, sec, i, 0, num, sizeof num) && strtol(num, NULL, 0) == song && bdat_row_text(f, sec, i, 1, bpm, sizeof bpm)
			&& bdat_row_text(f, sec, i, 2, at, sizeof at) && strtod(bpm, NULL) > 0.0) {
			*period = 60.0 / strtod(bpm, NULL);
			*first = strtod(at, NULL);
			ok = true;
		}
	}
	bdat_free(f);
	return ok;
}

/* A song without its XA (a build without the disc): data/song_files.bdat [songs: song file] (a mod's first), the file a
 * FLAC or WAV relative to that table's directory; false when the table has no file for it or the file does not play. */
static bool play_song_file(bust_music *const m, int const song)
{
	char path[1200], err[300] = "";
	bust_engine_file("data/song_files.bdat", path, sizeof path);
	bdat *f = bdat_load(path, err, sizeof err);
	if (!f) {
		if (err[0]) {
			bust_errorf("music: %s\n", err);
		}
		return false;
	}
	bool ok = false;
	int const sec = bdat_section(f, "songs");
	int const nrows = sec >= 0 && bdat_columns(f, sec) == 2 ? bdat_rows(f, sec) : 0;
	for (int i = 0; i < nrows; i++) {
		if (ok) {
			break;
		}
		char num[16], file[512], full[1800];
		bdat_row_text(f, sec, i, 0, num, sizeof num);
		if (strtol(num, NULL, 0) != song || !bdat_row_text(f, sec, i, 1, file, sizeof file)) {
			continue;
		}
		char const *const slash = strrchr(path, '/');
		snprintf(full, sizeof full, "%.*s/%s", slash ? (int)(slash - path) : 1, slash ? path : ".", file);
		ok = bust_music_play_file(m, full);
		printf("music: song %d from %s%s\n", song, full, ok ? "" : " (does not play)");
	}
	bdat_free(f);
	return ok;
}

/* A screen's cue: the select bank's (0x100..), else the announcer bank's (bust_cue_play). */
static void play_ui_cue(bust_sfx *const sel_sfx, int const cue)
{
	if (cue >= 0x100) {
		if (sel_sfx) {
			bust_sfx_play_cue(sel_sfx, (u16)cue, BUST_SFX_SIDE_ANY, BUST_CUE_ANY_SLOT, BUST_CUE_VOLUME_DEFAULT);
		}
	} else if (cue) {
		/* the announcer bank's (the round's cue player); the engine's own front-end bank has the menus' (back, toggle) for a
		 * build without the disc */
		if (sel_sfx && bust_sfx_play_cue(sel_sfx, (u16)cue, BUST_SFX_SIDE_ANY, BUST_CUE_ANY_SLOT, BUST_CUE_VOLUME_DEFAULT)) {
			return;
		}
		bust_cue const c = { BUST_CUE_ANY_SLOT, (u16)cue, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 };
		bust_cue_play(&c);
	}
}

static void prompts_draw(bust_renderer *r);   /* the prompt up, the one place every prompt is drawn (after the app) */
static bust_ascifont const *g_quit_font;
static bust_fe_art const *g_bar_art;   /* the bar's art, for the touch screen's bar (touch_bar) */
static bool g_bar_no_back;             /* the title, the top menu, the pause: that bar has no BACK, which goes nowhere there */
static bust_touch_overlay g_touch;
static bust_touch_edit g_touch_edit;     /* the touch layout's editor (CONTROLS > TOUCH LAYOUT): open over the settings */
static bool g_touch_upright;             /* the editor's layout is the upright screen's */
static bool g_touch_swallow;             /* the editor just closed: the pointer's press and release under it are its, not the menu's */
/* The debug tools' touch buttons (debug_touch): shown this pass, each one's light, the fingers that went down on one (theirs
 * until they lift: neither the game's buttons nor the menus see them). */
static bool g_dbg_touch;
static bool g_dbg_lit[BUST_TOUCH_DEBUG_BUTTONS];
static bool g_dbg_press_console, g_dbg_press_freeze;   /* pressed, for the next read of the keys (debug_touch_keys) */
static s64 g_dbg_fingers[BUST_FINGERS_MAX];
static int g_dbg_finger_count;
static bool dbg_finger(s64 const id)
{
	for (int i = 0; i < g_dbg_finger_count; i++) {
		if (g_dbg_fingers[i] == id) {
			return true;
		}
	}
	return false;
}
static bool debug_touch_covers(int const x, int const y) { return g_dbg_touch && bust_touch_debug_hit(g_touch.w, g_touch.h, x, y) >= 0; }
static bool g_title_controller;          /* the controller is shown (upright, EXTEND): the title reads TOUCH SCREEN OR PRESS START */
static int g_touch_guide[4];             /* its guide in the buttons' space: where the picture's 4:3 middle is */
static bust_settings const *g_touch_settings;
static bool g_touch_first;               /* touch is the device's main input (bust_platform.touch_first) */

/* Whether a menu without a bar of its own has the touch screen's. Where touch is the main input every menu has one, as the
 * submenus do, whatever was pressed last: a controller in hand hides a battle's buttons, not the bar. On a desktop it comes
 * and goes with the touch buttons. TOUCH BUTTONS at HIDE leaves it out. */
static bool g_touch_bar_off;   /* this pass draws no bar: a Tutorial lesson is up (its confirm is the menus', its page has its own press line) */
static bool touch_bar_on(void)
{
	if (!g_bar_art || !g_touch_settings || g_touch.ctx != BUST_TOUCH_CTX_MENU || g_touch_bar_off) {
		return false;
	}
	int const mode = bust_settings_touch_buttons(g_touch_settings);
	return (g_touch_first && mode != BUST_TOUCH_HIDE) || bust_touch_overlay_visible(&g_touch, mode);
}

/* That bar (CONFIRM, BACK and the help in the middle). Called before the help is drawn and at the frame's end;
 * bust_fe_draw_bar draws one bar a frame. */
static void touch_bar(bust_renderer *r)
{
	if (touch_bar_on()) {
		bust_fe_draw_bar_ex(g_bar_art, r, NULL, g_bar_no_back ? NULL : bust_text("bar.back"), BUST_FE_ICON_BACK);
	}
}

/* A notice: a framed box of up to three lines over whatever screen is up, for a few seconds: what could not be loaded
 * (.claude/docs/engine/CONTENT.md "Fallbacks"). Drawn with the built-in font, so it needs no disc art. */
static char g_notice[4][72];
static u64 g_notice_until;
/* Its picture at the box's left (an achievement's badge), when it has one: the texels until the first draw takes them as
 * a texture (`fresh`), at its size and at half of it, and the renderer that texture is on. */
static struct { u8 *rgba[2]; int w, h; bool fresh; u32 tex[2]; bust_renderer *owner; } g_notice_pic;

/* The picture's texels taken over (RGBA, w x h); NULL: the next notice has none. */
static void notice_picture(u8 *const rgba, int const w, int const h)
{
	for (int k = 0; k < 2; k++) {
		bust_free(g_notice_pic.rgba[k]);
		g_notice_pic.rgba[k] = NULL;
	}
	g_notice_pic.rgba[0] = rgba;
	g_notice_pic.w = rgba ? w : 0;
	g_notice_pic.h = rgba ? h : 0;
	g_notice_pic.fresh = true;
	u8 *const half = rgba && w > 1 && h > 1 ? bust_alloc((size_t)(w / 2) * (size_t)(h / 2) * 4 + 4) : NULL;
	for (int y = 0; half && y < h / 2; y++) {   /* each texel the mean of four: what a low resolution shows of it */
		for (int x = 0; x < w / 2; x++) {
			u8 const *const p = rgba + ((size_t)(2 * y) * (size_t)w + (size_t)(2 * x)) * 4, *const q = p + (size_t)w * 4;
			for (int c = 0; c < 4; c++) {
				int const sum = p[c] + p[c + 4] + q[c] + q[c + 4];
				half[((size_t)y * (size_t)(w / 2) + (size_t)x) * 4 + (size_t)c] = (u8)(c == 3 ? (sum >= 510 ? 255 : 0) : sum / 4);
			}
		}
	}
	g_notice_pic.rgba[1] = half;
}

/* The picture drawn in the box, `size` lines tall at (x, y): the half-size one where the screen has no more pixels for it. */
static void notice_picture_draw(bust_renderer *const r, int const x, int const y, int const w, int const size)
{
	f32 ux, uy;
	bust_gfx_unit_pixels(r, &ux, &uy);
	int const k = g_notice_pic.rgba[1] && (f32)size * uy < 0.75f * (f32)g_notice_pic.h, pw = g_notice_pic.w >> k, ph = g_notice_pic.h >> k;
	if (!g_notice_pic.tex[k] && g_notice_pic.rgba[k]) {
		bust_texture t;
		memset(&t, 0, sizeof t);
		t.w = (u32)pw;
		t.h = (u32)ph;
		t.direct = true;
		t.rgba = bust_alloc((size_t)pw * (size_t)ph * 4);
		if (!t.rgba) {
			return;
		}
		memcpy(t.rgba, g_notice_pic.rgba[k], (size_t)pw * (size_t)ph * 4);
		g_notice_pic.tex[k] = bust_gfx_upload_texture(r, &t);
	}
	if (!g_notice_pic.tex[k]) {
		return;
	}
	bust_poly q;
	bust_poly_quad(&q, (f32)x, (f32)y, (f32)(x + w), (f32)(y + size));
	bust_poly_window(&q, g_notice_pic.tex[k], 0, 0, 0, (f32)pw, (f32)ph);
	bust_poly_flat(&q, 128, 128, 128, 0);
	bust_gfx_submit(r, &q);
}

/* The textures of the picture before, dropped as the notice changes or goes. */
static void notice_picture_sync(bust_renderer *const r)
{
	if (g_notice_pic.owner != r) {   /* another renderer: the textures were the old one's */
		g_notice_pic.tex[0] = g_notice_pic.tex[1] = 0;
		g_notice_pic.owner = r;
	}
	if (!g_notice_pic.fresh) {
		return;
	}
	g_notice_pic.fresh = false;
	for (int k = 0; k < 2; k++) {
		bust_gfx_free_texture(r, g_notice_pic.tex[k]);
		g_notice_pic.tex[k] = 0;
	}
}

/* Up to four lines: a title and three below it (NULL none). */
static void notice_set4(char const *const a, char const *const b, char const *const c, char const *const d)
{
	snprintf(g_notice[0], sizeof g_notice[0], "%.71s", a ? a : "");
	snprintf(g_notice[1], sizeof g_notice[1], "%.71s", b ? b : "");
	snprintf(g_notice[2], sizeof g_notice[2], "%.71s", c ? c : "");
	snprintf(g_notice[3], sizeof g_notice[3], "%.71s", d ? d : "");
	notice_picture(NULL, 0, 0);
	g_notice_until = bust_platform_micros() + 7000000u;
	bust_infof("notice: %s%s%s%s%s%s%s\n", g_notice[0], b ? " / " : "", g_notice[1], c ? " / " : "", g_notice[2], d ? " / " : "", g_notice[3]);
}

static void notice_set(char const *const a, char const *const b, char const *const c) { notice_set4(a, b, c, NULL); }

/* The sound of an achievement earned, made with the first thing the site's client tells (the set loaded, on a menu): its
 * sines are milliseconds of work, which an unlock inside a round would show. */
static bust_sound g_unlock_sound;

/* What the client tells, shown; an achievement earned is heard too, over whatever plays. */
static void cheevos_notice(bust_platform *const p, bust_cheevos_notice const *const n)
{
	notice_set4(n->lines[0], n->lines[1][0] ? n->lines[1] : NULL, n->lines[2][0] ? n->lines[2] : NULL, NULL);
	notice_picture(n->badge, n->badge_w, n->badge_h);
	if (!g_unlock_sound.pcm && !bust_ui_sound_unlock(&g_unlock_sound)) {
		return;
	}
	if (n->unlock) {
		bust_platform_play(p, g_unlock_sound.pcm, g_unlock_sound.frames, g_unlock_sound.rate, 128);
	}
}

static void notice_draw(bust_renderer *r)
{
	if (g_notice_until && bust_platform_micros() >= g_notice_until) {
		g_notice_until = 0;
	}
	if (!g_notice_until && g_notice_pic.rgba[0]) {
		notice_picture(NULL, 0, 0);
	}
	notice_picture_sync(r);
	if (!g_notice_until) {
		return;
	}
	int lines = 0, wide = 0;
	for (int i = 0; i < 4; i++) {
		if (g_notice[i][0]) {
			lines = i + 1; int n = (int)strlen(g_notice[i]);
			if (n > wide) {
				wide = n;
			}
		}
	}
	s16 const *const nb = bust_layv("notice.box");   /* padding x y, line pitch, text dy, the gap above the bottom, the font's cell */
	/* a picture stands left of the lines, as tall as three of them; a console line is 1.5 units wide */
	int const size = g_notice_pic.rgba[0] ? 3 * nb[2] : 0, pic_w = size ? size * g_notice_pic.w * 3 / (2 * g_notice_pic.h) : 0, beside = size ? pic_w + nb[0] / 2 : 0;
	if (size && lines < 3) {
		lines = 3;
	}
	int const w = bust_gfx_width(r), bw = wide * nb[5] + nb[0] + beside, bh = lines * nb[2] + nb[1], x = (w - bw) / 2, bar = bust_fe_bar_drawn() || touch_bar_on() ? BUST_FE_BAR_H : 0,
		y = bust_gfx_view_bottom(r) - bh - (nb[4] > bar + 4 ? nb[4] : bar + 4);   /* above the bottom bar */
	bust_gfx_draw_rect(r, x - 2, y - 2, bw + 4, bh + 4, 0x00e0b020u);   /* the stroke */
	bust_gfx_draw_rect(r, x, y, bw, bh, 0x00101018u);                   /* the fill */
	for (int i = 0; i < lines; i++) {
		bust_hud_text(r, x + beside + (bw - beside - (int)strlen(g_notice[i]) * nb[5]) / 2, y + nb[3] + i * nb[2], g_notice[i], i ? 0x00c0c0c0u : 0x00ffffffu);
	}
	if (size) {
		notice_picture_draw(r, x + nb[0] / 2, y + (bh - size) / 2, pic_w, size);
	}
}

static bust_console g_con;

/* An automation script's console lines (auto.h console(line)), run as typed, each answer printed. */
static void auto_console(char const *const lines)
{
	char line[BUST_CONSOLE_LINE], out[2048];
	char const *p = lines;
	while (*p) {
		char const *const nl = strchr(p, '\n');
		if (!nl) {
			break;
		}
		snprintf(line, sizeof line, "%.*s", (int)(nl - p), p);
		out[0] = 0;
		bust_console_exec(&g_con, line, out, sizeof out);
		printf("console: %s: %s\n", line, out);
		p = nl + 1;
	}
}

/* The error line (.claude/docs/engine/TESTING.md "The log"): the heaviest of the engine's recent messages (a warning or an
 * error, by the level its caller stated), the newest of equals, in red along the bottom for 10 s; not while the console is open (it lists
 * every message). It starts as the settings say (bust_error_line_on: on with the debug tools, --error-line, EXTRA > DEBUG);
 * F8 and the console's `errors` switch it for the run. */
#define ERROR_LINE_MICROS 10000000u
static struct { bool on, base; u32 seen; char text[BUST_LOG_LINE]; int level; u64 until; } g_errline;

/* The new log lines: into the console's log, and the heaviest as the error line. */
static void log_pump(void)
{
	u32 const count = bust_log_count();
	if (count - g_errline.seen > BUST_LOG_LINES) {
		g_errline.seen = count - BUST_LOG_LINES;
	}
	u64 const now = bust_platform_micros();
	if (g_errline.until && now >= g_errline.until) {
		g_errline.until = 0; g_errline.level = BUST_LOG_INFO;
	}
	for (; g_errline.seen < count; g_errline.seen++) {
		char line[BUST_LOG_LINE];
		int level = BUST_LOG_INFO;
		if (!bust_log_get(g_errline.seen, line, sizeof line, &level)) {
			continue;
		}
		bust_console_log(&g_con, line);
		/* the newest of the heaviest; a message's further lines (indented) do not replace its first */
		if (level >= BUST_LOG_WARNING && (level > g_errline.level || (level == g_errline.level && line[0] != ' '))) {
			snprintf(g_errline.text, sizeof g_errline.text, "%s", line);
			g_errline.level = level;
			g_errline.until = now + ERROR_LINE_MICROS;
		}
	}
}

/* A debug key's line (F8): a short line along the bottom, one above the error line, for 2 s */
static struct { char text[48]; u64 until; } g_dbgline;
static void debug_line_set(char const *const text)
{
	snprintf(g_dbgline.text, sizeof g_dbgline.text, "%.47s", text);   /* a longer one is cut */
	g_dbgline.until = bust_platform_micros() + 2000000u;
}

/* The line while it is up, NULL after its time. */
static char const *debug_line(void)
{
	if (g_dbgline.until && bust_platform_micros() >= g_dbgline.until) {
		g_dbgline.until = 0;
	}
	return g_dbgline.until ? g_dbgline.text : NULL;
}

static void error_line_draw(bust_renderer *r)
{
	log_pump();
	s16 const *const nb = bust_layv("notice.box");   /* the notice's font cell and line pitch */
	int const w = bust_gfx_width(r), cell = nb[5] > 0 ? nb[5] : 6, cols = (w - 8) / cell, h = nb[2] > 0 ? nb[2] : 10;
	/* a debug key's line, one above the error line's place; with the debug buttons on the screen it goes under their row
	 * instead (bust_touch_debug_draw): the picture's bottom left is under the D-pad and a thumb */
	if (!g_con.open && !g_dbg_touch) {
		if (debug_line()) {
			int const y = bust_gfx_view_bottom(r) - 2 * (h + 2) - 1;
			bust_gfx_draw_rect(r, 0, y - 1, (int)strlen(g_dbgline.text) * cell + 8, h + 2, 0x00101010u);
			bust_hud_text(r, 4, y + 1, g_dbgline.text, 0x00ffff60u);
		}
	}
	if (!g_errline.on || !g_errline.until || g_con.open) {
		return;
	}
	char shown[BUST_LOG_LINE];
	snprintf(shown, sizeof shown, "%.*s", cols > 0 && cols < BUST_LOG_LINE ? cols : BUST_LOG_LINE - 1, g_errline.text);
	int const y = bust_gfx_view_bottom(r) - h - 1;
	bust_gfx_draw_rect(r, 0, y - 1, w, h + 2, 0x00100808u);
	bust_hud_text(r, 4, y + 1, shown, 0x00ff3030u);
}

/* The console's box on the renderer's screen layer (console.h bust_console_draw): set each pass while it is open, with
 * the window's size; drawn as the frame closes. */
static bool g_con_screen;
static int g_con_w, g_con_h;
static bool g_ctrl_screen;   /* netplay's phone as a controller: its pad on the whole screen (ctrl_pass) */

/* The disc whose save icon the saves' mark shows (app/save_mark.h); NULL before a disc is read. */
static bust_assets *g_save_mark_assets;

static void end_frame(bust_renderer *r)
{
	bust_gfx_flat_begin(r);   /* what closes a frame is 2D (gfx.h, the flat layer) */
	notice_draw(r);
	error_line_draw(r);
	prompts_draw(r);
	(void)bust_save_mark_draw(r, g_save_mark_assets, bust_platform_ticks());
	bust_gl *gl = bust_gfx_gl(r);
	bool const controller = g_extend && gl;
	if (!controller) {
		touch_bar(r);
		if (g_touch_edit.open) {
			bust_touch_edit_draw_under(&g_touch_edit, r, g_touch.w, g_touch.h, g_touch_guide[0], g_touch_guide[1], g_touch_guide[2], g_touch_guide[3]);
		}
		if (g_touch_settings) {
			bust_touch_overlay_draw(&g_touch, g_touch_edit.open || g_ctrl_screen ? BUST_TOUCH_SHOW : bust_settings_touch_buttons(g_touch_settings), r,
				g_quit_font);
		}
		if (g_dbg_touch && !g_touch_edit.open && !(g_con_screen && g_con.open)) {
			bust_touch_debug_draw(r, g_quit_font, g_touch.w, g_touch.h, g_touch.text_xs, g_dbg_lit, debug_line());
		}
		if (g_touch_edit.open) {
			bust_touch_edit_draw_over(&g_touch_edit, r, g_quit_font, g_touch.w, g_touch.h, g_touch.text_xs);
		}
		volume_bar(r);
	}
	if (!g_con.open) {
		bust_console_release(r);   /* the closed box holds no pixels */
	}
	if (g_con_screen && g_con.open) {
		bust_console_draw(&g_con, r, g_con_w, g_con_h);
		if (g_dbg_touch && !controller) {   /* over the box */
			bust_touch_debug_draw(r, g_quit_font, g_touch.w, g_touch.h, g_touch.text_xs, g_dbg_lit, debug_line());
		}
	}
	bust_fe_frame_end(r);
	if (bust_gfx_poly_dump) {   /* the dump holds the frame's closing 2D too (the prompts, the notices, the bar) */
		fclose((FILE *)bust_gfx_poly_dump); bust_gfx_poly_dump = NULL;
	}
	BUST_SECT("frame end", bust_gfx_end(r));
	if (controller) {
		/* EXTEND: the picture stays in the main target for the external display; the phone's touch controller is a frame
		 * of its own in the second one, and the pointer reaches nothing of the picture */
		bust_hit_drop();
		bust_gl_use_aux(gl, true);
		bust_gfx_begin(r, 0x00000000u);
		bust_touch_overlay_draw(&g_touch, BUST_TOUCH_SHOW, r, g_quit_font);
		bust_volume_bar_draw(r, 0, 0);
		bust_gfx_end(r);
		bust_gl_use_aux(gl, false);
	}
	bust_hit_begin();   /* the mouse targets this frame registered are the ones the next input looks up */
}

/* The front-end's hook on a run's end: the screens that follow a run live in
 * overlays that are not reconstructed yet, so this only says how it ended. */
static void run_ended(void *const user, bust_run_result const *const res)
{
	(void)user;
	printf("run %s: dancer %s, %d rounds won, score %d, scene kind 0x%x%s%s%s\n",
		res->state == BUST_RUN_CLEARED ? "cleared" : "lost",
		bust_roster_codes[res->dancer], res->rounds_won, (int)res->total_score,
		res->scene_kind, res->newly_cleared ? ", first clear of this dancer" : "",
		res->unlocked5 ? ", unlock flag 5 set" : "", res->unlocked3 ? ", unlock flag 3 set" : "");
}

/* After a tick: says how a decided round went, then steps the run. Returns 1 when the next opponent's round is due (the
 * caller loads it: round_load_begin), 2 for the continue's retry (the caller restarts it over what is loaded:
 * restart_round), else 0. */
static int step_run(bust_run *const run, bust_battle_state *battle, bust_battle_setup const *const setup,
	bust_progress *const progress, bool *const round_reported)
{
	if (battle->phase == BUST_PHASE_DONE && !*round_reported) {
		*round_reported = true;
		report_round(battle, progress);
		if (g_autosave_slots) {
			bust_slots_autosave_begin(g_autosave_slots);   /* the winner's dance is drawn meanwhile */
		}
	}
	/* the port's: the decided round stays on screen for ROUND_LINGER ticks before the run steps on (the next stage's loading
	 * would otherwise come on the tick the finale ended); called once a tick */
	enum { ROUND_LINGER = 100 };
	static u32 lingered;
	/* the continue's Start (mode13_exit's retry) goes on at once and loads nothing: chart_move_build 0x8001f6f4 clears the
	 * gate's 0x800 and skips its substates 1 and 2 (the loading page, loading_screen_step 0x8003af7c, and its announcer);
	 * the engine does not linger there */
	bool const retry = battle->phase == BUST_PHASE_DONE && battle->result == BUST_ROUND_RETRY;
	if (battle->phase != BUST_PHASE_DONE) {
		lingered = 0;
	} else if (!retry && !battle->fin_skipped && lingered < ROUND_LINGER) {
		lingered++; return 0;
	}   /* a skipped finale: black, on at once */
	if (bust_run_update(run, battle) != BUST_RUN_STEP_NEXT_ROUND) {
		return 0;
	}
	(void)setup;
	*round_reported = false;
	lingered = 0;
	return retry ? 2 : 1;
}

/* The stage's background colour (stage_fx): the score tier ramps it on FRIE, KAPO greys at tier 2. */
static bust_stage_fx stage_fx;
/* BUST_TRACE=<file>: one line a main-loop iteration (tab-separated key=value): the screen, the battle's phase, tick,
 * beat, intro states and HUD, the music's position, the ladder's step and each dancer's command, clip and clip time. A
 * run's record for a bug that does not show in a screenshot (TESTING.md "Debugging a running build"). */
static bust_battle_setup const *g_trace_setup;   /* the camera for the trace line */
static bust_renderer const *g_trace_r;   /* with BUST_TRACE_DRAW: the renderer whose draw groups the trace line measures */
static bool g_trace_draw;
static int g_trace_fb[2];
static bool g_trace_held;   /* the pass drew nothing (the PS1 look's held picture): the trace's `held` */
static void trace_loop(int const loop, int elapsed, char const *const scr, bust_battle_state const *const b, double const music_s)
{
	static FILE *tf;
	static int on = -1;
	if (on < 0) {
		char const *p = getenv("BUST_TRACE");
		on = 0;
		if (p && *p) {
			tf = fopen(p, "w");
			on = tf != NULL;
		}
		if (on) {
			bust_infof("trace: %s\n", p);
		}
	}
	if (!on) {
		return;
	}
	fprintf(tf, "loop=%d\tus=%llu\tframes=%d\theld=%d\tscreen=%s\tmusic=%.3f", loop, (unsigned long long)bust_platform_micros(), elapsed,
		g_trace_held ? 1 : 0, scr, music_s);
	if (b) {
		fprintf(tf, "\tstage=%d\tladder=%d/%d\tphase=%d\ttick=%u\tbeat=%d\tintro=%d,%d\thud=%d\tfin=%d\tresult=%d\tfree=%d",
			b->stage, b->ladder.row, b->ladder.cursor, (int)b->phase, b->clock.tick, (int)b->ctx.beat_counter, b->intro[0], b->intro[1],
			bust_battle_hud_on(b), (int)b->fin_state, (int)b->result, b->free_play);
		fprintf(tf, "\tscore=%d,%d\ttier=%d\trng=%08x", (int)b->ctx.score[0], (int)b->ctx.score[1], bust_stage_tier(b->ctx.score[b->human]),
			b->ctx.rng.state);
		for (int p = 0; p < 2; p++) {
			bust_battle_dancer const *d = &b->dancer[p];
			fprintf(tf, "\tp%d=anim:%d,clip:%d,t:%d/%u,fin:%d,loop:%d,pos:%d/%d/%d,xf:%d/%d/%d,bl:%d/%d", p, d->anim, d->clip, (int)(b->clock.tick - d->start_tick),
				d->length, d->finished, d->looping, d->pos[0], d->pos[1], d->pos[2], d->xform_t[0], d->xform_t[1], d->xform_t[2], d->blend, d->blend_cap);
		}
		if (g_trace_setup) {
			bust_battle_setup const *s = g_trace_setup;
			fprintf(tf, "\tcam=%.0f/%.0f/%.0f>%.0f/%.0f/%.0f", (double)s->placement.eye.x, (double)s->placement.eye.y, (double)s->placement.eye.z,
				(double)s->placement.target.x, (double)s->placement.target.y, (double)s->placement.target.z);
			for (int p = 0; p < 2; p++) {   /* the drawn head (its motion per drawn frame shows the pose's rate) */
				s32 h[3];
				if (bust_setup_head_point(s, p, h)) {
					fprintf(tf, "\thead%d=%d/%d/%d", p, h[0], h[1], h[2]);
				}
			}
			for (int p = 0; p < 2; p++) {   /* the steering's home, and the body root as drawn (node 0's place in the world) */
				bust_battle_dancer const *d = &b->dancer[p];
				vec3 w;
				fprintf(tf, "\thome%d=%d/%d/%d", p, d->home[0], d->home[1], d->home[2]);
				if (p < s->scene->actor_count && !s->scene->actor_hidden[p] && bust_scene_node_point(s->scene, p, 0, v3(0.0f, 0.0f, 0.0f), &w)) {
					fprintf(tf, "\troot%d=%.1f/%.1f/%.1f", p, (double)w.x, (double)w.y, (double)w.z);
				}
			}
			if (g_trace_draw) {   /* the last drawn frame's boxes of the dancers' polygons, in the drawing space, and the frame's size */
				fprintf(tf, "\tfb=%dx%d", g_trace_fb[0], g_trace_fb[1]);
				for (int p = 0; p < 2; p++) {
					bust_gfx_measure m;
					if (bust_gfx_measured(g_trace_r, BUST_GROUP_DANCER1 + p, &m)) {
						fprintf(tf, "\tbox%d=%.1f/%.1f/%.1f/%.1f/%.1f/%.1f", p, (double)m.x0, (double)m.y0, (double)m.x1, (double)m.y1, m.sx / m.count, m.sy / m.count);
					}
				}
			}
		}
	}
	fputc('\n', tf);
	fflush(tf);
}

static u32 stage_clear(bust_scene const *const scene, int stage, int const tier)
{
	return scene->clear_held ? 0 : bust_stage_fx_clear(&stage_fx, stage, tier);
}
/* The debug free camera (F7): first person, WASD and the mouse (freecam_step). The eye's distance from the stage's centre is capped at FREECAM_MAX_DIST: farther, the floor's tiles leave the
 * depth window ((SZ >> 2) - 0x60 < 0x1000, scene.c) and dropped out, so the free camera turns that window off
 * (scene.depth_window_off) and may leave the stage. */
/* The free camera (F7, the port's debug): first person, an eye and a look direction (yaw about the world's up, pitch). */
typedef struct { f32 yaw, pitch; vec3 eye; bust_camera_placement before; } freecam;   /* before: the camera as it was switched on */
#define FREECAM_MAX_DIST 50000.0f   /* under the GTE's 16-bit SZ (65535) */

static vec3 freecam_dir(freecam const *const fc)
{
	return v3(cosf(fc->pitch) * sinf(fc->yaw), sinf(fc->pitch), cosf(fc->pitch) * cosf(fc->yaw));
}

/* The free camera starts from where the camera is, looking where it looked. */
static void freecam_from(freecam *const fc, bust_battle_setup const *const setup)
{
	vec3 e = setup->placement.eye, t = setup->placement.target, d = v3(t.x - e.x, t.y - e.y, t.z - e.z);
	f32 const len = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
	fc->eye = e;
	if (len < 1) {
		fc->yaw = 0; fc->pitch = 0; return;
	}
	fc->yaw = atan2f(d.x, d.z);
	fc->pitch = asinf(d.y / len);
}

/* The debug console (app/console.h), shared with the control socket's thread through bust_debugd_poll. */
static void console_cmd(void *const user, char const *line, char *const out, size_t const out_size)
{
	(void)user;
	bust_console_remote(&g_con, line, out, out_size);
}
/* The free camera's keys (platform/sdl.c key_code): W / S along the look, A / D sideways, Space / C (or Ctrl) up / down,
 * Shift faster; the arrows turn and look up / down beside the mouse. While it is on they are its alone (input_read). */
enum {
	FREECAM_LSHIFT = 249,
	FREECAM_RSHIFT = 253,
	FREECAM_LCTRL = 248,
	FREECAM_RIGHT = 128 + 79,   /* SDL_SCANCODE_RIGHT, LEFT, DOWN, UP */
	FREECAM_LEFT = 128 + 80,
	FREECAM_DOWN = 128 + 81,
	FREECAM_UP = 128 + 82,
};
static int const freecam_keys[] = { 'w', 'a', 's', 'd', ' ', 'c', FREECAM_LCTRL, FREECAM_LSHIFT, FREECAM_RSHIFT, FREECAM_RIGHT,
	FREECAM_LEFT, FREECAM_DOWN, FREECAM_UP };
#define FREECAM_MOUSE 0.0025f   /* radians a window point of the mouse's motion */
#define FREECAM_SPEED 1500.0f   /* units a second (the old 60 a game frame at 25 a second) */
#define FREECAM_TURN 1.5f       /* radians a second, the arrows */

/* One step of the free camera, first person as in a shooter: the mouse (mouse look, freecam_mouse_look) or the arrows turn
 * and look up / down, W / S move along the look, A / D sideways, Space / C up / down, Shift four times as fast. Left and
 * right are the view's own (its x axis), so they cannot come out mirrored. True when it moved. */
static bool freecam_step(bust_platform const *plat, int elapsed, freecam *const fc, bust_battle_setup *setup, bust_scene *const scene)
{
#define KHELD(k) bust_key_on(plat->keys_down, k)
	(void)elapsed;
	/* by the wall clock, not by the game's frames or the loop's passes: the same speed at any draw rate, in play and in the
	 * freeze (a step after a long gap, the camera just switched on or the loop held, moves nothing) */
	static u64 last_us;
	u64 const now = bust_platform_micros();
	f32 const dt = last_us && now - last_us < 250000u ? (f32)(now - last_us) / 1e6f : 0.0f;
	last_us = now;
	bool const shift = KHELD(FREECAM_LSHIFT) || KHELD(FREECAM_RSHIFT);
	f32 const st = FREECAM_TURN * dt, sp = FREECAM_SPEED * dt * (shift ? 4.0f : 1.0f);
	f32 const mx = plat->mouse_look ? plat->look_dx : 0.0f, my = plat->mouse_look ? plat->look_dy : 0.0f;
	bool moved = mx != 0.0f || my != 0.0f;
	for (size_t i = 0; i < sizeof freecam_keys / sizeof freecam_keys[0]; i++) {
		if (freecam_keys[i] != FREECAM_LSHIFT && freecam_keys[i] != FREECAM_RSHIFT && KHELD(freecam_keys[i])) {
			moved = true;
		}
	}
	/* the view's right in the world: the first row of the view's rotation, as the camera was built last */
	mat4 const *const vw = &scene->cam.view;
	vec3 right = v3(vw->m[0][0], 0.0f, vw->m[0][2]);
	f32 const rl = sqrtf(right.x * right.x + right.z * right.z);
	if (rl > 1e-6f) {
		right.x /= rl; right.z /= rl;
	}
	{   /* which way a yaw step turns: towards the view's right or its left */
		vec3 const f0 = freecam_dir(fc);
		freecam probe = *fc;
		probe.yaw += 0.01f;
		vec3 const f1 = freecam_dir(&probe);
		f32 const towards_right = (f1.x - f0.x) * right.x + (f1.z - f0.z) * right.z;
		f32 const sign = towards_right >= 0 ? 1.0f : -1.0f;   /* +yaw turns right when this is positive */
		f32 yaw = mx * FREECAM_MOUSE;
		if (KHELD(FREECAM_LEFT)) {
			yaw -= st;
		}
		if (KHELD(FREECAM_RIGHT)) {
			yaw += st;
		}
		fc->yaw += sign * yaw;
	}
	fc->pitch -= my * FREECAM_MOUSE;   /* the mouse away from the player looks up */
	if (KHELD(FREECAM_UP)) {
		fc->pitch += st;
	}
	if (KHELD(FREECAM_DOWN)) {
		fc->pitch -= st;
	}
	if (fc->pitch > 1.5f) {
		fc->pitch = 1.5f;
	}
	if (fc->pitch < -1.5f) {
		fc->pitch = -1.5f;
	}
	vec3 f = freecam_dir(fc);
	f32 const fwd = (KHELD('w') ? sp : 0.0f) - (KHELD('s') ? sp : 0.0f);
	f32 const side = (KHELD('d') ? sp : 0.0f) - (KHELD('a') ? sp : 0.0f);
	f32 const up = (KHELD(' ') ? sp : 0.0f) - (KHELD('c') || KHELD(FREECAM_LCTRL) ? sp : 0.0f);
#undef KHELD
	fc->eye.x += f.x * fwd + right.x * side;
	fc->eye.y += f.y * fwd + up;
	fc->eye.z += f.z * fwd + right.z * side;
	f32 r = sqrtf(fc->eye.x * fc->eye.x + fc->eye.y * fc->eye.y + fc->eye.z * fc->eye.z);
	if (r > FREECAM_MAX_DIST) {
		f32 k = FREECAM_MAX_DIST / r; fc->eye.x *= k; fc->eye.y *= k; fc->eye.z *= k;
	}
	setup->placement.eye = fc->eye;
	setup->placement.target = v3(fc->eye.x + f.x * 1000.0f, fc->eye.y + f.y * 1000.0f, fc->eye.z + f.z * 1000.0f);
	setup->placement.roll = 0.0f;
	bust_camera_build(&scene->cam, &scene->camera, &setup->placement);
	return moved;
}

static int stage_tier;

/* Starts the song of the stage the battle is on (or `forced`, the --music
 * option). The music channel is the stage id: the game's music opener takes
 * the channel straight from the stage id, and the channel names the XA file
 * (channel >> 3) and the interleave class (channel & 7). */
enum {
	SONG_VOLUME = 96,
	QUIT_DUCK_PERCENT = 25,   /* REALLY QUIT? on the menus: what plays drops to a quarter */
};
/* beat_table_build 0x800253d0: the round's CD volume is 0xe1 * cd_volume / 127, the alternate song's alt_volume * cd_volume /
 * 127 (0xe6; 0xcd and 0xd2 on two stages): the alternate song is played at alt_volume / 0xe1 of the song's level. */
static int round_base(int stage_id)
{
	bust_stage_def const *const sd = bust_content_stage(bust_stage_base(stage_id));
	int k = bust_battle_alt_song() && sd && sd->alt_volume > 0 ? sd->alt_volume : 0xe1;
	return SONG_VOLUME * stage_master(stage_id) / 0x50 * k / 0xe1;
}
static int song_base = SONG_VOLUME;   /* the base the fade scales; the finale song is 155/127 of it */
/* The XA driver's fade (xa_music_fade_start / xa_music_tick), run per game tick. */
static bust_music_fade music_fade;

static bust_loading_page loading_page;
static bust_fe_art *g_fe_art;   /* the menus' art: its screens' part is released while a round runs (round_load_begin) */

/* Every round's load (.claude/docs/engine/ARCHITECTURE.md "Loading"): a black frame, then the loading page at once while the round
 * loader's thread reads the round's archives and its song; the round is built and the song started when both the page and
 * the reads are done (the loading page block of the main loop). Only the page differs: the announcer's for a ladder, Free
 * Play or versus round and the title's demo battle, the plain NOW LOADING... for a practice and the Dance View (a retry loads nothing: restart_round). */
static bust_round_loader round_loader;
static bool round_pending;    /* the reads run, or the round waits to be built */
/* The built round's first frame drawn behind its loading page: 0 not, 1 to draw, 2 and up drawn, the page's frames since
 * (draw_loading waits for what the draws gave TEXTURE UPSCALING to scale, at most ROUND_PRIME_FRAMES). */
static int round_prime;
enum { ROUND_PRIME_FRAMES = 240 };
/* The round runs, its song with it, and the page still covers it: its first game frames, before the HUD
 * is up (battle.h BUST_ROUND_COVERED_TICKS). battle_frame closes the page. */
static bool round_covered;
static bool round_line;       /* the ladder's next round: its "round n" line after the build */
static bust_sfx *page_sfx;    /* the page's player while the round's own is not built: the announcer's bank and both dancers' voices */
static bust_sound_bank page_voices[4];   /* the dancers' voice banks it plays the name lines from (0x20xx) */
static int page_voice_count;
static int round_actors;      /* the dancers shown after the build at most (practice 1, a retry its former count), -1 all */
static bool round_dview;      /* the Dance View starts after the build */

static void drop_page_sfx(void)
{
	if (page_sfx) {
		bust_sfx_destroy(page_sfx); page_sfx = NULL;
	}
	for (int i = 0; i < page_voice_count; i++) {
		bust_sound_bank_free(&page_voices[i]);
	}
	page_voice_count = 0;
}

/* TEXTURE UPSCALING's AUTO: the scale for the 3D frame's size (upscale.h bust_upscale_auto), decided once and again as
 * each round loads, before its textures go up (round_load_begin), so a window resized mid-round sends no texture again; 0
 * until decided. The settings it reads (boot_renderer sets them). */
static int g_upscale_auto;
static bust_settings const *g_upscale_settings;

/* The scale the scene's textures are drawn at for the settings' TEXTURE UPSCALING. */
static int tex_scale_of(bust_settings const *const s, bust_renderer const *const r)
{
	int const v = bust_settings_tex_upscale(s);
	if (v != BUST_TEX_UPSCALE_AUTO) {
		return v < 2 ? 1 : v;
	}
	if (!g_upscale_auto) {
		int w = 0, h = 0;
		bust_settings_resolution(s, &w, &h);
		g_upscale_auto = bust_upscale_auto(w, h, bust_gfx_upscale_cap(r));
	}
	return g_upscale_auto;
}

static void round_load_begin(bust_battle_setup *setup, bust_battle_state const *battle, bust_assets *assets, bust_renderer *r,
	bust_platform *plat, bust_music *const music, int const forced_song, int const page_round, bool const announce)
{
	g_upscale_auto = 0;   /* AUTO decided again for the frame's size now */
	if (g_upscale_settings) {
		bust_gfx_set_upscale(r, tex_scale_of(g_upscale_settings, r));
	}
	bust_gfx_begin(r, 0x00000000u);   /* the black frame */
	bust_touch_overlay_set_on_menu(false);
	controller_under(plat, r);        /* an upright phone's controller stays through it (it flashed off between screens) */
	volume_bar(r);
	bust_gfx_end(r);
	present_frame(plat, r);
	if (!g_title_controller) {
		g_touch.ctx = BUST_TOUCH_CTX_NONE;   /* the page's from its first frame: the select's bar or the last round's buttons stood over that one */
	}
	bust_setup_round_out(setup);   /* the last round, before the next one's files are read beside it */
	char files[BUST_ROUND_FILES_MAX][BUST_SETUP_PATH_MAX], tex[2][BUST_SETUP_PATH_MAX];
	int ids[2] = { 0, 0 };
	int n = bust_setup_round_files(setup, battle, files, BUST_ROUND_FILES_MAX, ids, tex);
	drop_page_sfx();
	if (announce) {
		if (!bust_loading_page_open(&loading_page, assets, r, tex[0], tex[1], ids[0], ids[1], page_round)) {
			bust_loading_page_template(&loading_page, true);   /* no page art (no disc content): the names, 2 s */
		}
		/* the announcer's bank, then each dancer's voices (the name lines are theirs: the page is silent with the
		 * announcer's bank alone, since the rounds load on a thread) */
		bust_sound_bank const *banks[1 + 4];
		int sides[1 + 4], nb = 0;
		bust_sound_bank const *const ab = bust_setup_load_announcer(setup);
		if (ab) {
			banks[nb] = ab; sides[nb++] = BUST_SFX_SIDE_ANY;
		}
		for (int side = 0; side < 2; side++) {
			int const got = bust_setup_load_voices(setup, ids[side], tex[side], &page_voices[page_voice_count], 2);
			for (int k = 0; k < got; k++) {
				banks[nb] = &page_voices[page_voice_count + k]; sides[nb++] = side;
			}
			page_voice_count += got;
		}
		page_sfx = nb ? bust_sfx_create_banks(banks, sides, nb) : NULL;
		if (page_sfx) {
			set_sfx_players(page_sfx, plat, battle->stage);
		}
	} else if (bust_loading_page_open(&loading_page, assets, r, tex[0], tex[1], ids[0], ids[1], page_round)) {
		bust_loading_page_close(&loading_page, r);   /* the art is there: the plain page */
		bust_loading_page_open_plain(&loading_page);
	} else {
		bust_loading_page_template(&loading_page, false);   /* no page art: the names, only while the round loads */
	}
	bust_fe_art_release_screens(g_fe_art, r);   /* the title, logos, selects and credits: loaded again by the next screen */
	int const ch = forced_song >= 0 ? forced_song : bust_chart_alt_music_channel(battle->stage, bust_battle_alt_song());
	bust_round_loader_start(&round_loader, assets, music, ch >= 0 && ch < BUST_XA_SONGS ? ch : -1, files, n);
	bust_gfx_load_begin(r);   /* the renderer's share of the load, behind the same page */
	round_pending = true;
	round_prime = 0;
	round_covered = false;
	round_actors = -1;
	round_dview = false;
}

static void start_round_music_inner(bust_music *music, bust_platform *plat, int forced, int stage_id, int *playing);

/* The round's song, and the frame clock started over: a load just before it (the round's, or the song's file) stalls the
 * loop, and the frames it would count as passed put the battle's clock ahead of the song for the whole round (the clock
 * only follows the music forward: bust_battle_music_behind). A load of 2.2 s before the song's start makes
 * the next frame count 50 game frames, and the beat then runs 49 ticks ahead of the song to the round's end. */
/* The song held back while a round's first beat waits for a long ready clip (battle.h bust_battle_fit_intro): started, then
 * taken off the mixer until the clock reaches the wait (release_round_music), so it begins from its start. */
static bust_battle_state const *music_battle;
/* Seconds the round's song runs ahead of its clock (the Tutorial's first part, after its lessons: tutorial_hold); 0 from each
 * song's start. */
static double g_music_shift;
static bool music_held;
static bool finale_song_tried;   /* the finale's song opened, or found not to open ahead, this round */
static bool music_sped;   /* the round's song taken off the mixer by the console's speed (speed_music) */

static void start_round_music(bust_music *const music, bust_platform *plat, int const forced, int stage_id, int *const playing)
{
	bust_stage_fx_init(&stage_fx);
	stage_tier = 0;
	start_round_music_inner(music, plat, forced, stage_id, playing);
	g_music_shift = 0.0;
	music_held = false;
	music_sped = false;
	bust_battle_state const *const b = music_battle;
	if (music && b && forced != BUST_CREDITS_SONG && stage_id == b->stage && b->intro_delay > 0 && b->clock.tick < (u32)b->intro_delay) {
		bust_platform_set_music(plat, NULL);
		music_held = true;
	}
	bust_platform_reset_clock();
}

/* The console's speed above 1: the round's song stands off the mixer where it is, and the battle's clock runs alone (its
 * ticks are the round, the song only moves it: bust_battle_music_behind). Back at 1 the song is read forward, unheard, to
 * the clock and goes on, and the clock follows it again. */
static void speed_music(bust_music *const music, bust_platform *plat, bust_battle_state const *const b)
{
	bool const sped = g_con.speed != 1 && music && b->running && !music_held;
	if (sped == music_sped) {
		return;
	}
	music_sped = sped;
	if (sped) {
		bust_platform_set_music(plat, NULL); return;
	}
	if (!music) {
		return;
	}
	if (b->running && b->phase == BUST_PHASE_PLAY) {
		bust_music_skip_to(music, ((double)b->clock.tick - b->intro_delay) / BUST_TICKS_PER_SECOND);
	}
	bust_platform_set_music(plat, music);
}

/* The held song goes on when the round's clock reaches the wait. */
static void release_round_music(bust_music *const music, bust_platform *plat, bust_battle_state const *const b)
{
	if (!music_held || !music || !b || b->clock.tick < (u32)b->intro_delay) {
		return;
	}
	bust_platform_set_music(plat, music);
	music_held = false;
}

static void start_round_music_inner(bust_music *const music, bust_platform *plat, int const forced, int stage_id,
	int *const playing)
{
	if (forced < 0) {
		finale_song_tried = false;   /* a round's own song starts: its finale's is not open yet */
	}
	if (!music) {
		return;
	}
	bust_music_fade_reset(&music_fade);
	bust_custom_stage custom;   /* a custom stage's own song (script/custom_stage.h) */
	if (forced < 0 && bust_stage_code(stage_id)[0] && bust_custom_stage_get(bust_stage_code(stage_id), &custom) && custom.music[0]) {
		*playing = -1;
		bool ok = false;
		if (!strcmp(custom.music, "@chart")) {   /* the engine's own song on the stage's chart (app/chart_song.h) */
			bust_stage_def const *const sd = bust_content_stage(stage_id);
			u32 frames = 0;
			s16 *const pcm = sd ? bust_chart_song_make(&bust_content_get()->chart[bust_battle_alt_song() ? sd->alt_chart : sd->chart], BUST_TICK_HZ,
				BUST_XA_RATE_37800, &frames) : NULL;
			ok = pcm && bust_music_play_pcm(music, pcm, frames, BUST_XA_RATE_37800);
		} else {
			ok = bust_music_play_file(music, custom.music);
		}
		if (ok) {
			bust_platform_set_music(plat, music);
			song_base = SONG_VOLUME * stage_master(stage_id) / 0x50;   /* a custom song has no alternate */
			bust_platform_set_music_volume(plat, song_base);
			printf("music: %s (%.0f s)\n", custom.music, bust_music_duration(music));
		} else {
			bust_errorf("cannot play %s\n", custom.music);
		}
		return;
	}
	int const ch = forced >= 0 ? forced : bust_chart_alt_music_channel(stage_id, bust_battle_alt_song());
	*playing = ch;
	if (ch < 0 || ch >= BUST_XA_SONGS) {
		return;
	}
	u64 t0 = bust_platform_micros();
	bool const ok = bust_music_play(music, ch);
	if (getenv("BUST_TIMING_LOG")) {
		bust_infof("timing: the song's start took %.1f ms\n", (double)(bust_platform_micros() - t0) / 1000.0);
	}
	if (ok) {
		bust_platform_set_music(plat, music);
		song_base = round_base(stage_id);
		bust_platform_set_music_volume(plat, song_base);
		printf("music: song %d (file %d, channel %d, %.0f s)\n", ch,
			bust_xa_song_of(ch) ? bust_xa_song_of(ch)->file : 0, bust_xa_song_of(ch) ? bust_xa_song_of(ch)->channel : 0, bust_music_duration(music));
	} else {
		bust_errorf("cannot play the music\n");
	}
}

/* A practice begun (the select's dancer, RETRY on the result screen or the pause): mode22_setup then mode22_run's phases
 * 0 / 1, the stage, the intro and the song running at once under the start level select. */
static void practice_begin(bust_battle_state *battle, bust_battle_setup *const setup, bust_renderer *r, bust_platform *plat,
	bust_assets *assets, u32 const seed, int const dancer, int const level, bool const costume_b, bust_music *music, int const music_song, bool const retry,
	int *const music_playing, bust_sfx_ctx *const sfx_ctx)
{
	bust_platform_stop_voices(plat);
	bust_battle_free(battle);
	bust_battle_start_practice(battle, assets, seed, dancer, level);
	battle->ladder.alt_costume[battle->human] = costume_b ? 1 : 0;
	if (retry) {   /* the same dancer on the same stage: reset over what is loaded (restart_round) */
		bust_setup_reset_round(setup, battle);
		set_sfx_players(setup->sfx, plat, battle->stage);
		sfx_ctx->sfx = setup->sfx;
		start_round_music(music, plat, music_song, battle->stage, music_playing);
		return;
	}
	round_load_begin(setup, battle, assets, r, plat, music, music_song, -1, false);
	round_actors = 1;
}

/* A round played again (the pause's RETRY, Free Play's, the debug R): no load, as the original's retry (pause_menu: the
 * round's state set back over the stage in memory): bust_setup_reset_round puts back the stage's behaviours, lights,
 * texture animations and textures, the dancers, the camera and the song's start; the dancers shown stay. */
static void restart_round(bust_battle_state *battle, bust_battle_setup *const setup, bust_platform *plat, bust_music *music,
	int const music_song, int *const music_playing, bust_sfx_ctx *const sfx_ctx)
{
	bust_platform_stop_voices(plat);
	stop_ambience(plat);
	bust_battle_restart(battle);
	u64 t0 = bust_platform_micros();
	bust_setup_reset_round(setup, battle);
	if (getenv("BUST_TIMING_LOG")) {
		bust_infof("timing: the round's reset took %.2f ms\n", (double)(bust_platform_micros() - t0) / 1000.0);
	}
	set_sfx_players(setup->sfx, plat, battle->stage);
	sfx_ctx->sfx = setup->sfx;
	start_round_music(music, plat, music_song, battle->stage, music_playing);
}

/* The program's state: what the boot opens and the loop's passes share (one instance; pointers into it are handed out). */
typedef struct app {
	/* the command line and the environment (app_defaults, parse_args) */
	char const *disc;
	char const *pack_path;
	char const *stage_code;
	char const *p1;
	char const *p2;
	char variant;   /* 0: the ladder picks each costume */
	int difficulty_arg;
	int frames;
	char const *shot;
	f32 cam_override[6];
	bool have_cam_override;
	bool headless;
	bool choose_disc;   /* --choose-disc: the disc window first (SYSTEM's CHANGE DISC starts the program again with it) */
	bool use_gl;
	bool gl_arg;        /* --gl was given */
	bool use_vk;        /* BUST_RENDERER=vulkan (a VULKAN=1 build): the Vulkan back end (gfx_vk.h) */
	char const *preset;
	char const *fmv_name;
	char const *audio_wav;
	char const *xa_export;
	char const *projection;
	char const *camera_kind;
	char const *settings_path;
	char const *tr_dump;   /* --tr-dump FILE: the port strings asked for without a translation, written at exit (a template) */
	int lang_arg;   /* --lang N: the disc's language (0 E, 1 F, 2 G, 3 I, 4 S) over the settings' */
	int lang_first; /* no settings file yet: the system's language (bust_system_language) for the settings; -1 otherwise */
	char const *depth_mode;
	char const *lighting_mode;
	int music_song;
	bool pick_slot;   /* --pick-slot: show the slot screen at start (otherwise the latest save is loaded) */
	int skip_flow;
	bool check_data;      /* --check-data: the game data's check alone, the exit status its answer */
	bool data_noticed;    /* the game data's problems were put on the screen once */
	bool single_arg, p2_arg;   /* --single, --p2 given: --battle's round through the console's battle */
	int announcer_arg;        /* --announcer on|off (-1 the setting) */
	int debug_arg, error_line_arg;   /* --debug on|off, --error-line on|off (-1 the settings) */
	int fx_debug;   /* --fx KIND: start the burst on player 0 at tick 500 */
	bool credits_arg;   /* --credits: open the credits directly */
	int dview_arg;   /* --dview ID: open the Dance View on dancer ID (with --headless --shot to check it) */
	int shot_frame;   /* --shot-frame N: the frame the shot is taken on (default 0) */
	char auto_shot[512];   /* an automation script's shot(path), written once the loop's frame is drawn */
	u64 step_next_us;      /* the debug freeze's N held: when it steps again (bust_platform_micros) */
	u32 settings_seen;     /* the settings' revision loop_settings last applied */
	int speed_arg;   /* --speed N|max: the console's speed from the start (-1 not given) */
	int ending_arg;   /* --ending ID: play that dancer's ending movie and exit */
	char const *auto_path;
	char const *disc_arg;
	char net_link[128];      /* a friend link given (the command line, a drop, an Android VIEW): taken on the menus */
	int selftest;
	char const *music_wav;
	/* what the boot opens */
	bust_assets *assets;
	bool fe_active;   /* the front end runs (until a screen asks for a game; --battle starts without it) */
	bool fe_was;      /* fe_active at the last pass: the round goes out when the front end takes over */
	bust_slots *slots;
	char slot_dir[BUST_SLOT_DIR_MAX];
	bust_settings *settings;
	bust_slot_screen slot_screen;
	bust_option_page opage;   /* the settings page up: SYSTEM, CONTROLS, SOUND, GAME, CHEATS ... */
	bust_slot *slot;
	int scr_w;
	int scr_h;
	bust_renderer *r;
	bust_scene scene;
	bool perspective;
	bust_settings_ctx sctx;
	bool want_import, want_touch_layout, change_disc, restart_on_pack;   /* what a page's row asked for, done at its place in the pass */
	int human_id;
	int difficulty;
	bust_progress *progress;
	u32 run_seed;
	bust_battle_state battle;
	bust_run run;
	bust_battle_setup setup;
	bust_frontend fe;
	bust_fe_art fe_art;
	bust_calibrate calib;     /* the SOUND DELAY's calibration, over the port's SOUND page */
	bust_shader_test stest;   /* the SHADERS page's BENCHMARK, over the page */
	bust_manual manual;       /* the in-game manual, over the EXTRA list */
	bust_hud_art hud_art;
	int fe_notice;   /* ticks left on a "not available" note */
	int frame;   /* the loop's pass */
	u32 pass_us;   /* the last pass's own time, its pacing's wait left out (an automation's state().pass_us) */
	/* the window, the sound, the pads and the modes' state (the window's loop) */
	bust_platform plat;
	bust_sfx_ctx sfx_ctx;
	bust_sfx *sel_sfx;
	bust_music *music;
	int music_playing;
	int fe_song;   /* the front end's song now playing (-1 none, -2 not yet decided) */
	bool fe_song_failed;   /* fe_song did not play: not tried again until the screen's song changes */
	bool fe_beat;          /* fe_song has a beat (data/song_beats.bdat): its period and first beat, in seconds */
	double fe_beat_period, fe_beat_first;
	bool fe_fading;   /* the select's exit fade is running */
	int fe_faded_song;   /* the song that fade halted (not restarted while it is still the screen's song) */
	u32 pad_mask;
	bool round_reported;
	bust_debug_ctl dbg;
	bool paused;
	bool frozen;
	bool dbg_auto;
	int dbg_auto_level;   /* the autoplay's level (BUST_AUTO_*), F6 cycles it */
	int autoplay_arg;     /* --autoplay / BUST_AUTOPLAY: the level to start with, 0 none */
	bool dbg_freecam;
	bool dbg_freecam_was;
	int dbg_tier;
	freecam fc;
	bool dbg_hide;   /* the freeze's layer hidden (H); a step (N) re-freezes after its frame */
	bool dbg_refreeze;
	int dbg_step;
	u32 *dbg_clean;   /* the frozen picture without and with the layer (the software renderer's; GL's clean one is read back for the console) */
	u32 *dbg_info;
	u32 *con_px;      /* the console's picture: the frozen one with the box drawn over it */
	size_t dbg_px;
	bool dbg_retake;    /* the renderer or the frame's size changed (a setting from the console): the frozen picture is taken again */
	bool con_resume;   /* the console froze a running game: closing it resumes (opened in the debug freeze: stays frozen) */
	bust_dance_view dview;
	u32 dview_pad;   /* the Dance View's held buttons for the next frame */
	u32 dview_latch; /* those held in a pass since the last tick: a tap inside a tick reaches it */
	bool dview_left; /* the Dance View's own Start ended it on this pass's tick */
	int prac_state;   /* 1 is unused: the level select runs over the play (2) */
	int prac_level;
	int prac_choice;
	bool prac_costume;
	bust_credits credits;
	bool credits_active;
	int versus_state;   /* versus (mode 0x12): 0 off, 1 playing, 2 the port's end prompt */
	int free_state;   /* the port's Free Play: 0 off, 1 playing, 2 the end prompt */
	int free_opp;
	bool free_costume;
	int demo_state;   /* the attract battle (mode 7): 0 off, 1 playing */
	int demo_round;   /* round_counter 0x800684a0: the chart row of the next attract battle */
	u32 pad2_mask;   /* player 2's presses this frame (WASD + F G H T Y, controller 2) */
	u32 pad_held;   /* the buttons held now (the battle's pad history, the Dance View) */
	u32 pad2_held;
	u32 bat_latch;   /* presses the battle's next tick has not sampled yet (a tap between two ticks) */
	/* a prompt closed over a round: the buttons held then reach nothing until released (the press that answered it must not
	 * also act on the round, as Fever Time's skip), and the keyboard's CONFIRM of that pass neither */
	u32 held_block;
	bool prompt_closed;
	u32 bat_latch2;
	u64 bat_latch_us;   /* when the pass read the oldest press the latch holds (BUST_INPUT_LOG) */
	bust_pause pause;
	bust_pause view_dlg;
	bust_pause free_prompt;
	/* the port's Tutorial (app/tutorial.h): its director, its end prompt, the presses a lesson waits for (taken in the
	 * input's pass, read by the next draw's) */
	/* the port's loss prompt (ON LOSS PROMPT: RETRY / QUIT over a lost Story round), and its QUIT's way out: the main menu
	 * once GAME OVER has shown */
	bust_pause loss_prompt;
	bool loss_to_menu;
	bust_tutorial tut;
	bust_pause tut_prompt;
	bust_pause vs_prompt;    /* a versus round's end: REMATCH / EXIT, the winner's (pause_owner; player 1's on a draw) */
	u32 tut_pressed;
	bool tut_confirm;
	bool tut_begin;   /* the round being loaded is a Tutorial's: its first part starts with its song */
	/* the Tutorial's camera easing into its place (tutorial_camera): on, the place it left and its screen distance, the
	 * start (0: no ease), the place it goes to (the pair's or the solo's), the screen distance as drawn */
	bool tut_cam_on, tut_cam_pair;
	bust_camera_placement tut_cam_from;
	f32 tut_cam_from_h, tut_cam_h;
	u64 tut_cam_start;
	bool tut_wait;    /* a first-part lesson is over and the round waits for its place in the music (tutorial_hold) */
	double tut_wait_at, tut_wait_shift;   /* the heard position it goes on at, and the bars (in seconds) the song has gone on by then */
	bust_pause quit_dlg;
	bust_pause import_dlg;   /* an import that failed (Android): TRY AGAIN? over why and where to import later */
	/* netplay (app/netplay.h, .claude/docs/engine/NETPLAY.md "The app") */
	bust_pause net_dlg;      /* a network round's pause: CONTINUE / BACK TO THE SELECT / LEAVE THE MATCH, the round running on under it */
	bust_pause net_gone;     /* the other player went back to the select (net_gone_kind 1) or left (2): what next, the round stopped */
	int net_gone_kind;
	bool net_gone_host;      /* this device hosted the session that ended: its prompt offers to host again */
	bust_np_way net_gone_way;
	bust_netplay np;         /* the NETWORK screen, the link and the session */
	int net_state;           /* 0 none, 1 the select in lockstep, 2 a round (loading or playing), 3 its end (the other's choice awaited) */
	bool net_hold;           /* a round restarted in place waits for the start instant: no tick, no song */
	bool net_paused;         /* a drop: the round stopped (no tick, no song) until both devices go on (net_pause_begin) */
	bust_net_pace net_pace;  /* how far this device's song runs ahead of the other's (game/netpace.h) */
	bust_pad_log net_pads;   /* the presses made while the battle waits; */
	bool net_replay;         /* the ticks it makes up for take them, each tick its own moment's */
	bool net_slowed;         /* this device's song is played slower to meet the other's */
	u64 net_replay_us;       /* the moment the last of those ticks stood for */
	u64 net_stall_us;        /* when the battle began to wait for the other device's decision (0 not waiting) */
	u32 net_pause_tick;      /* the tick the round stopped at */
	char const *net_cut_arg; /* BUST_NET_CUT "TICK:MS": the test's drop, every datagram this device sends lost for MS from TICK */
	u64 net_cut_until;
	/* a phone as a controller (app/netplay.h): this device takes one as a pad (vpad), or is one (ctrl_screen) */
	bool vpad_on;
	u32 ctrl_sent;           /* the buttons last sent (the phone) */
	u16 watch_round;         /* a spectator: the host's round it watches (later rounds' items wait for it) */
	u64 ctrl_sent_us;
	char const *net_host_arg;   /* --net-host [PORT] */
	char const *net_join_arg;   /* --net-join ADDRESS */
	char const *net_server_arg; /* --net-server HOST[:PORT]: the rendezvous server (net/rendezvous.h) */
	bool net_auto;           /* --net-auto: the select chooses by itself, the round plays itself, then the session ends */
	char const *net_room_arg;   /* --net-room [CODE]: "" a room created at the boot, else that room joined */
	char const *net_ctrl_host_arg;   /* --net-ctrl-host [PORT]: wait for a phone as a controller */
	char const *net_ctrl_join_arg;   /* --net-ctrl-join ADDRESS: be one */
	char const *net_watch_arg;       /* --net-watch ADDRESS: a spectator of that host's rounds */
	char const *net_friend_arg;      /* --net-friend [CODE|LINK]: "" accepts whoever asks and invites */
	char const *ra_login_arg;        /* --ra-login USER: RetroAchievements, logged in by BUST_RA_PASSWORD */
	bust_cheevos_app *cheevos;       /* RetroAchievements (cheevos_app.h); NULL without a login */
	/* the console's memory the achievements read (cheevos_map.h): the game's part and the round's; the scene kind of what
	 * runs (the select's: 1 the ladder, 2 versus, 3 practice, 4 the Dance View; 0 for a round the original has not); the
	 * run used what the original has not (its kind is served as 0); the round's tick last taken */
	bust_cheevos_game ra_game;
	bust_cheevos_round ra_round;
	int ra_kind;
	bool ra_unfair;
	char const *ra_told;             /* the reason last told the player (cheevos_tell), NULL none */
	u32 ra_tick;
	bool net_bt_host;                /* --net-bt-host */
	bool net_bt_ctrl;                /* --net-ctrl-bt-join: the Bluetooth join is a controller's */
	char const *net_bt_join_arg;     /* --net-bt-join [NAME]: "" the first nearby device, else the one with that name */
	int net_auto_rounds;     /* --net-auto: the rounds played */
	int net_auto_max;        /* --net-auto-rounds: the rounds before EXIT (2; 0: REMATCH always) */
	int net_auto_quit;       /* --net-auto-quit: the network pause's choice in the first round, 1 BACK TO THE SELECT, 2 LEAVE THE MATCH */
	u32 net_auto_quit_pulse; /* at this pulse (20 by default) */
	bust_pause end_retry;
	bust_pause end_fever;
	bust_pause end_dlg;
	/* a prompt's choice that a round's code carries out (round_choice, at input_pause's place in the pass): the prompt it came
	 * from (the pause, the round end's prompt, Free Play's) and the choice */
	bust_pause const *choice_from;
	bust_pause_result choice;
	int pause_owner;   /* a versus round's pause: the player who opened it (0 / 1), whose buttons alone it reads */
	bool battle_drawn;   /* battle_frame drew the last pass: the PS1 look may hold that picture on a game frame's second tick */
	bool held;           /* this pass drew nothing (the PS1 look's held picture): the window keeps its picture, no present */
	bool quit_in_fe;   /* REALLY QUIT? opened over the front end: it closes when the front end gives way to a round */
	bust_practice_screen prac_screen;
	bool dview_quit;   /* the Dance View's dialog chose QUIT */
	int lang_loaded;   /* the LANGUAGE setting the running content was loaded for (-1 before the first pass) */
	int lang_reload;   /* 1: the wait screen is drawn this pass, the language is loaded at the next */
} app;

static void debug_touch_keys(app *a, bool console, bool freeze);

/* An automation script's finger: drawing space to framebuffer pixels, read by the next pump as the hardware's (the game's
 * pass and the debug freeze's alike). */
static void auto_touch(app *const a, bust_auto_input const *const ai)
{
	if (ai->touch) {
		int const gw = bust_gfx_width(a->r), gh = bust_gfx_height(a->r);
		bust_platform_inject_mouse(&a->plat, ai->touch, gw > 0 ? ai->touch_x * bust_gfx_pixel_width(a->r) / gw : 0,
			gh > 0 ? (ai->touch_y - bust_gfx_view_top(a->r)) * bust_gfx_pixel_height(a->r) / gh : 0);
	}
}

static app *g_prompt_app;   /* for end_frame's prompts_draw */

/* A screen of the port's is up over the menu (SAVES, a settings page, the manual, NETWORK): it takes the input and the drawing. */
/* RETROACHIEVEMENTS' page has a field being typed into (cheevos_page.h): the keyboard is the field's. */
/* The chosen folder as GAME DATA shows it: the system's name for it on Android, a desktop's path's last part. */
static void packs_folder_shown(app const *const a)
{
	char folder[64];
	if (!bust_platform_packs_folder(&a->plat, folder, sizeof folder)) {
		char const *const path = bust_packs_folder();
		char const *name = path;
		for (char const *q = path; *q; q++) {
			if ((*q == '/' || *q == '\\') && q[1]) {
				name = q + 1;
			}
		}
		snprintf(folder, sizeof folder, "%s", name);
		size_t const len = strlen(folder);
		if (len > 1 && (folder[len - 1] == '/' || folder[len - 1] == '\\')) {
			folder[len - 1] = 0;
		}
	}
	bust_packs_page_set_folder(folder);
}

static void packs_folder_forget(app const *const a)
{
	bust_platform_forget_folder(&a->plat);
	bust_packs_folder_set(NULL);
	packs_folder_shown(a);
}

/* A folder the system's picker gave: kept when it holds a pack, else forgotten and the player told. */
static void packs_folder_chosen(app const *const a)
{
	char path[1100];
	if (bust_platform_picked_folder(&a->plat, path, sizeof path)) {
		bust_packs_folder_set(path);
	}
	if (bust_packs_folder_count() == 0) {
		bust_infof("game data: no pack in the chosen folder\n");
		packs_folder_forget(a);
		notice_set(bust_tr_plain("NO PACK IN THAT FOLDER"), bust_tr_plain("THE FOLDER IS NOT KEPT"), NULL);
		return;
	}
	packs_folder_shown(a);
}

/* What GAME DATA's confirmed row asked (app/packs_page.h): the game again on another pack, the import, the folder. */
static void packs_asked(app *const a)
{
	char path[1200];
	bust_packs_ask const ask = bust_packs_page_take(path, sizeof path);
	if (ask == BUST_PACKS_ASK_PLAY) {
		if (!bust_packs_remember(path)) {
			bust_errorf("cannot remember %s as the disc\n", path); return;
		}
		bust_infof("game data: starting again on %s\n", path);
		a->restart_on_pack = true;
	} else if (ask == BUST_PACKS_ASK_IMPORT) {
		if (bust_platform_mobile()) {
			a->want_import = true;
		} else {
			a->change_disc = true;
		}
	} else if (ask == BUST_PACKS_ASK_FOLDER) {
		bust_platform_pick_folder(&a->plat);
	} else if (ask == BUST_PACKS_ASK_FORGET) {
		packs_folder_forget(a);
	}
}

static bool cheevos_typing(app const *const a)
{
	return a->opage.open && !strcmp(a->opage.name, BUST_CHEEVOS_PAGE) && bust_cheevos_page_typing() != 0;
}

static bool port_screen(app const *const a) { return a->slot_screen.open || a->opage.open || a->manual.open || a->np.open; }

/* netplay (app/netplay.h): the pass's work, the round's start, the select, leaving */
static void net_pass(app *a);
static void net_bg_work(void *user);
static void net_flush(app *a);
static void net_pause_end(app *a);
static void net_round_result(app *a);
static void ctrl_input(app *a);
static void ctrl_draw(app *a);
static void net_watch_over(app *a);
static void net_identity(app *a);
static bool net_start_ready(app *a);
static bool net_select(app const *a);
static u32 net_auto_press(app *a);
static void net_leave(app *a, char const *why);
static void net_end_choice(app *a, bool rematch);
static void net_to_select(app *a);
static void net_gone_answer(app *a, bool yes);

static app g_app;
static s32 g_heard_ahead;   /* the clock's lead over the heard clock after the last pass, in ticks (BUST_TIMING_LOG) */
static u64 tl_loop_start, tl_busy_us, tl_busy_max;   /* BUST_TIMING_LOG: the work outside the frame wait */
static u32 ui_ticks;   /* the lists' noise and animation clock, in game frames */

/* The command line's defaults and the environment's. */
static void app_defaults(app *const a)
{
	a->disc = getenv("BUST_DISC");
	a->pack_path = getenv("BUST_PACK");
	a->stage_code = "FRIE";
	a->p1 = "FRIE"; a->p2 = "FRIE";
	a->announcer_arg = -1;
	a->net_auto_max = 2;
	a->debug_arg = a->error_line_arg = -1;
	a->variant = 0;
	a->difficulty_arg = -1;
	a->frames = 0;
	a->shot = NULL;
	a->have_cam_override = false;
	a->headless = false;
	a->use_gl = false;
	a->preset = NULL;
	a->fmv_name = NULL;
	a->audio_wav = NULL;
	a->xa_export = NULL;
	a->projection = "original";
	a->camera_kind = "original";
	a->settings_path = NULL;
	a->tr_dump = NULL;
	a->lang_arg = -1;
	a->lang_first = -1;
	a->lang_loaded = -1;
	a->lang_reload = 0;
	a->depth_mode = NULL;
	a->lighting_mode = NULL;
	a->music_song = -1;
	a->pick_slot = false;
	a->skip_flow = 0;
	{   /* BUST_BATTLE as --battle: boot straight into a battle (CLI-less builds, benchmarks); read before boot_game sets
	     * fe_active from skip_flow */
		char const *const bb = getenv("BUST_BATTLE");
		if (bb && *bb && strcmp(bb, "0")) {
			a->skip_flow = 1;
		}
	}
	a->fx_debug = -1;
	a->credits_arg = false;
	a->dview_arg = -1;
	a->shot_frame = -1;
	a->ending_arg = -1;
	a->speed_arg = -1;
	a->auto_path = getenv("BUST_AUTO");
	a->disc_arg = NULL;
	a->selftest = 0;
	a->music_wav = NULL;
}

/* An autoplay level's word (low, good, best), or 0. */
static int autoplay_level_of(char const *s)
{
	return !s ? 0 : !strcmp(s, "low") ? BUST_AUTO_LOW : !strcmp(s, "good") ? BUST_AUTO_GOOD : !strcmp(s, "best") || !strcmp(s, "1") ? BUST_AUTO_BEST : 0;
}

static bool parse_args(app *const a, int const argc, char **argv)
{
	int i = 1;
	while (i < argc) {
		if (!strcmp(argv[i], "--disc") && i + 1 < argc) {
			a->disc = argv[++i];
		} else if (!strcmp(argv[i], "--pack") && i + 1 < argc) {
			a->pack_path = argv[++i];
		} else if (!strcmp(argv[i], "--stage") && i + 1 < argc) {
			a->stage_code = argv[++i];
		} else if (!strcmp(argv[i], "--p1") && i + 1 < argc) {
			a->p1 = argv[++i];
		} else if (!strcmp(argv[i], "--p2") && i + 1 < argc) {
			a->p2 = argv[++i]; a->p2_arg = true;
		} else if (!strcmp(argv[i], "--single")) {
			a->single_arg = true;
		} else if (!strcmp(argv[i], "--autoplay")) {
			int const l = i + 1 < argc ? autoplay_level_of(argv[i + 1]) : 0;
			a->autoplay_arg = l ? l : BUST_AUTO_BEST;
			if (l) {
				i++;
			}
		} else if (!strcmp(argv[i], "--net-host")) {
			a->net_host_arg = i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9' ? argv[++i] : "37373";
		} else if (!strcmp(argv[i], "--net-join") && i + 1 < argc) {
			a->net_join_arg = argv[++i];
		} else if (!strcmp(argv[i], "--net-server") && i + 1 < argc) {
			a->net_server_arg = argv[++i];
		} else if (!strcmp(argv[i], "--net-ctrl-host")) {
			a->net_ctrl_host_arg = i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9' ? argv[++i] : "37373";
		} else if (!strcmp(argv[i], "--net-ctrl-join") && i + 1 < argc) {
			a->net_ctrl_join_arg = argv[++i];
		} else if (!strcmp(argv[i], "--net-watch") && i + 1 < argc) {
			a->net_watch_arg = argv[++i];
		} else if (!strcmp(argv[i], "--ra-login") && i + 1 < argc) {
			a->ra_login_arg = argv[++i];
		} else if (!strcmp(argv[i], "--net-friend")) {
			a->net_friend_arg = i + 1 < argc && argv[i + 1][0] != '-' ? argv[++i] : "";
		} else if (!strcmp(argv[i], "--net-bt-host")) {
			a->net_bt_host = true;
		} else if (!strcmp(argv[i], "--net-bt-join") || !strcmp(argv[i], "--net-ctrl-bt-join")) {
			a->net_bt_ctrl = !strcmp(argv[i], "--net-ctrl-bt-join");
			a->net_bt_join_arg = i + 1 < argc && argv[i + 1][0] != '-' ? argv[++i] : "";
		} else if (!strcmp(argv[i], "--net-room")) {
			a->net_room_arg = i + 1 < argc && argv[i + 1][0] != '-' ? argv[++i] : "";
		} else if (!strcmp(argv[i], "--net-auto")) {
			a->net_auto = true;
		} else if (!strcmp(argv[i], "--net-auto-rounds") && i + 1 < argc) {
			a->net_auto_max = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "--net-auto-quit") && i + 1 < argc) {
			char const *const q = argv[++i];
			a->net_auto_quit = !strncmp(q, "select", 6) ? 1 : !strncmp(q, "leave", 5) ? 2 : 0;
			char const *const at = strchr(q, ':');
			a->net_auto_quit_pulse = at ? (u32)atoi(at + 1) : 20u;
		} else if (!strcmp(argv[i], "--announcer") && i + 1 < argc) {
			a->announcer_arg = !strcmp(argv[++i], "on") || !strcmp(argv[i], "1");
		} else if (!strcmp(argv[i], "--variant") && i + 1 < argc) {
			a->variant = argv[++i][0] == 'B' ? 'B' : 'A';
		} else if (!strcmp(argv[i], "--difficulty") && i + 1 < argc) {
			a->difficulty_arg = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "--cue-debug")) {
			bust_cue_debug = 1;
		} else if (!strcmp(argv[i], "--console")) {
			bust_debugd_start_socket(0);
		} else if (!strcmp(argv[i], "--debug") && i + 1 < argc) {
			a->debug_arg = !strcmp(argv[++i], "on") || !strcmp(argv[i], "1");
		} else if (!strcmp(argv[i], "--error-line") && i + 1 < argc) {
			a->error_line_arg = !strcmp(argv[++i], "on") || !strcmp(argv[i], "1");
		} else if (!strcmp(argv[i], "--touch-sim")) {
			bust_platform_set_touch_sim(true);
		} else if (!strcmp(argv[i], "--frames") && i + 1 < argc) {
			a->frames = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "--shot") && i + 1 < argc) {
			a->shot = argv[++i];
		} else if (!strcmp(argv[i], "--cam") && i + 1 < argc) {
			a->have_cam_override = sscanf(argv[++i], "%f,%f,%f,%f,%f,%f",
				&a->cam_override[0], &a->cam_override[1], &a->cam_override[2],
				&a->cam_override[3], &a->cam_override[4], &a->cam_override[5]) == 6;
		} else if (!strcmp(argv[i], "--headless")) {
			a->headless = true;
		} else if (!strcmp(argv[i], "--choose-disc")) {
			a->choose_disc = true;
		} else if (!strcmp(argv[i], "--gl")) {
			a->use_gl = a->gl_arg = true;
		} else if (!strcmp(argv[i], "--fmv") && i + 1 < argc) {
			a->fmv_name = argv[++i];
		} else if (!strcmp(argv[i], "--audio-wav") && i + 1 < argc) {
			a->audio_wav = argv[++i];
		} else if (!strcmp(argv[i], "--xa-export") && i + 1 < argc) {
			a->xa_export = argv[++i];
		} else if (!strcmp(argv[i], "--preset") && i + 1 < argc) {
			a->preset = argv[++i];
		} else if (!strcmp(argv[i], "--projection") && i + 1 < argc) {
			a->projection = argv[++i];
		} else if (!strcmp(argv[i], "--camera") && i + 1 < argc) {
			a->camera_kind = argv[++i];
		} else if (!strcmp(argv[i], "--settings") && i + 1 < argc) {
			a->settings_path = argv[++i];
		} else if (!strcmp(argv[i], "--lang") && i + 1 < argc) {
			a->lang_arg = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "--tr-dump") && i + 1 < argc) {
			a->tr_dump = argv[++i];
		} else if (!strcmp(argv[i], "--depth") && i + 1 < argc) {
			a->depth_mode = argv[++i];
		} else if (!strcmp(argv[i], "--lighting") && i + 1 < argc) {
			a->lighting_mode = argv[++i];
		} else if (!strcmp(argv[i], "--music") && i + 1 < argc) {
			a->music_song = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "--pick-slot")) {
			a->pick_slot = true;
		} else if (!strcmp(argv[i], "--battle")) {
			a->skip_flow = 1;
		} else if (!strcmp(argv[i], "--check-data")) {
			a->check_data = true;
		} else if (!strcmp(argv[i], "--credits")) {
			a->credits_arg = true;
		} else if (!strcmp(argv[i], "--fx") && i + 1 < argc) {
			a->fx_debug = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "--dview") && i + 1 < argc) {
			a->dview_arg = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "--shot-frame") && i + 1 < argc) {
			a->shot_frame = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "--speed") && i + 1 < argc) {
			char const *const v = argv[++i];
			a->speed_arg = !strcmp(v, "max") ? BUST_SPEED_MAX : atoi(v);
			if (strcmp(v, "max") && (a->speed_arg < 1 || a->speed_arg > BUST_SPEED_TOP)) {
				return false;
			}
		} else if (!strcmp(argv[i], "--ending") && i + 1 < argc) {
			a->ending_arg = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "--selftest")) {
			a->selftest = 1;
		} else if (!strcmp(argv[i], "--auto") && i + 1 < argc) {
			a->auto_path = argv[++i];
		} else if (!strcmp(argv[i], "--music-wav") && i + 1 < argc) {
			a->music_wav = argv[++i];
			if (a->music_song < 0) {
				a->music_song = 0;
			}
		} else if (!strncasecmp(argv[i], "opengroove://", 13)) {
			snprintf(a->net_link, sizeof a->net_link, "%s", argv[i]);   /* a friend link opened with the program */
		} else if (argv[i][0] != '-' && !a->disc_arg) {
			a->disc_arg = argv[i];   /* a dump or a tree given bare (dropped on the program) */
		} else {
			return false;
		}
		i++;
	}
	return true;
}

/* --selftest: the debug keys' logic, without a disc. */
static int boot_selftest(app const *const a)
{
	/* The self-test does not need the disc. */
	if (a->selftest) {
		bust_debug_ctl d;
		bust_debug_init(&d);
		bool self_paused = false;
		u8 keys[BUST_KEY_COUNT];
		memset(keys, 0, sizeof(keys));
		bust_key_set(keys, BUST_DEBUG_KEY_PAUSE, true);
		printf("self-test: F9 -> %s\n",
			bust_debug_poll(&d, keys, BUST_KEY_COUNT, &self_paused) == BUST_DEBUG_PAUSE
				? "pause" : "nothing");
		printf("self-test: paused = %s\n", self_paused ? "yes" : "no");
		memset(keys, 0, sizeof(keys));
		bust_key_set(keys, 'r', true);
		printf("self-test: R -> %s\n",
			bust_debug_poll(&d, keys, BUST_KEY_COUNT, &self_paused) == BUST_DEBUG_RESET
				? "reset" : "nothing");
		printf("self-test: R held -> %s\n",
			bust_debug_poll(&d, keys, BUST_KEY_COUNT, &self_paused) == BUST_DEBUG_RESET
				? "reset" : "nothing (the cooldown holds)");
		return 0;
	}
	return -1;
}

static char const *g_argv0;

/* The settings file: --settings DIR/settings.txt's directory, else the configuration directory's (as boot_assets reads it). */
static void settings_file(app const *const a, char *const out, size_t const n)
{
	if (a->settings_path) {
		char const *const slash = strrchr(a->settings_path, '/');
		snprintf(out, n, "%.*s/settings.txt", slash ? (int)(slash - a->settings_path) : 1, slash ? a->settings_path : ".");
	} else {
		snprintf(out, n, "%ssettings.txt", bust_config_dir());
	}
}

/* Starts the program again (SDL_CreateProcess, its own path from bust_exe_dir), with `arg` when given, for this one to
 * quit: SYSTEM's CHANGE DISC and the disc window's import. */
static bool relaunch(char const *const arg)
{
	char exe[1300];
	char const *base = g_argv0 ? g_argv0 : "bust_a_groove";
	for (char const *q = base; *q; q++) {
		if (*q == '/' || *q == '\\') {
			base = q + 1;
		}
	}
	snprintf(exe, sizeof exe, "%s%s", bust_exe_dir(g_argv0), base);
	char const *const args[3] = { exe, arg, NULL };
	SDL_Process *const pr = SDL_CreateProcess(args, false);
	if (!pr) {
		bust_errorf("cannot start %s again: %s\n", exe, SDL_GetError()); return false;
	}
	SDL_DestroyProcess(pr);   /* the handle only: the program runs on */
	return true;
}

/* Which disc: the one named, or the last one the game ran from (<data dir>/last_disc). */
static int boot_disc(app *const a)
{
	/* No disc named: the last one the game ran from (<data dir>/last_disc) */
	static char last_disc[1200];
	char last_path[1200];
	snprintf(last_path, sizeof last_path, "%slast_disc", bust_data_dir());
#if !BUST_MACHINE_PHONE && BUST_MACHINE_IMPORT
	/* a prepared package's pack (app/bundled_pack.h): installed on its first start and remembered as the disc */
	if (!a->disc && !a->pack_path && !a->headless && !a->auto_path && !a->shot) {
		bust_bundled_pack_install_desktop();
	}
#endif
	if (!a->disc && !a->pack_path) {
		FILE *const lf = fopen(last_path, "r");
		if (lf) {
			if (fgets(last_disc, sizeof last_disc, lf)) {
				last_disc[strcspn(last_disc, "\r\n")] = 0;
				if (bust_pack_path_is(last_disc)) {
					a->pack_path = last_disc;   /* a pack picked in the dialog or in GAME DATA's table */
				} else if (last_disc[0]) {
					a->disc = last_disc;
				}
			}
			fclose(lf);
		}
	}
	/* the platform's empty disc directory is no disc to come back to: the folders are looked through again */
	char const *const nodata = getenv("BUST_NODATA");
	if (a->disc == last_disc && nodata && !strcmp(last_disc, nodata)) {
		a->disc = NULL;
	}
	/* a remembered pack or tree that is gone is forgotten */
	if (a->disc == last_disc || a->pack_path == last_disc) {
		struct stat st;
		static char opened[1200];
		bool const pack = a->pack_path == last_disc;
		if (pack ? !bust_pack_path_open(last_disc, opened, sizeof opened) || stat(opened, &st) != 0 : stat(last_disc, &st) != 0) {
			bust_warnf("the remembered disc %s is gone\n", last_disc); a->disc = NULL; a->pack_path = NULL;
		} else if (pack && strcmp(opened, last_disc)) {
			a->pack_path = opened;   /* a pack of Android's chosen folder: read through its descriptor */
		}
	}
	static char picked[1200];
	if (!a->disc && !a->pack_path && bust_platform_packs_only()) {
		/* a phone has no disc window (nor a PSP): the packs' folders are looked through (app/packs.h), and with nothing there the
		 * game starts without content on the platform's empty disc directory and offers the import */
		static char found[1200];
		if (bust_packs_pick(found, sizeof found) && bust_pack_path_open(found, picked, sizeof picked)) {
			a->pack_path = picked;
		} else {
			a->disc = getenv("BUST_NODATA");
		}
	}
	/* A player's start with no disc known (or --choose-disc): the disc window (app/disc_setup.h). A pack picked there is
	 * played now; one just imported starts the program again on it (the import loaded its content in this process). */
	bool const player = !bust_platform_packs_only() && !a->headless && !a->auto_path && !a->shot && !getenv("BUST_NO_PICKER");
	bool const named = a->disc != last_disc && a->pack_path != last_disc && (a->disc || a->pack_path);
	if (player && !named && (a->choose_disc || (!a->disc && !a->pack_path))) {
		char sp[1200];
		settings_file(a, sp, sizeof sp);
		bust_make_dirs(bust_config_dir());
		bust_setup_result const r = bust_disc_setup_run(bust_exe_dir(g_argv0), sp, a->choose_disc, picked, sizeof picked);
		if (r != BUST_SETUP_CLOSED && bust_make_dirs(bust_data_dir())) {
			FILE *const lf = fopen(last_path, "w");   /* the pack is the default from now on */
			if (lf) {
				fprintf(lf, "%s\n", picked); fclose(lf);
			}
		}
		if (r == BUST_SETUP_IMPORTED && getenv("BUST_SETUP_DROP")) {
			bust_infof("setup: imported %s\n", picked); return 0;
		}   /* automation */
		if (r == BUST_SETUP_IMPORTED) {
			return relaunch(NULL) ? 0 : 1;
		}
		if (r == BUST_SETUP_PICKED) {
			a->pack_path = picked; a->disc = NULL;
		} else if (!a->choose_disc) {
			return 0;   /* the welcome closed: nothing to play */
		}
	}
	if (!a->disc && !a->pack_path) {
		bust_errorf("no disc: give your Bust a Groove dump (PAL or NTSC-U; a .cue / .bin, a cooked .iso, or an extracted tree):\n"
			"  bust_a_groove \"Bust a Groove.cue\"   (or --disc PATH, or $BUST_DISC); later runs reuse it\n");
		return 1;
	}
	if (!a->disc && (a->xa_export || a->fmv_name || a->music_wav)) {
		bust_errorf("that option reads the disc: give --disc\n");
		return 1;
	}
	if (!a->disc) {
		a->disc = "";   /* the pack holds the data; music and movies still read the disc */
	}
	if (a->disc[0]) {
		a->disc = disc_from_image(a->disc);
		if (!a->disc) {
			return 1;
		}
		char abs[1200];
		bust_absolute_path(a->disc, abs, sizeof abs);
		bool const empty = nodata && (!strcmp(a->disc, nodata) || !strcmp(abs, nodata));
		if (!empty && !a->headless && !a->auto_path && !a->shot && strcmp(abs, last_disc) && bust_make_dirs(bust_data_dir())) {   /* a player's run: remembered for one without a disc */
			FILE *const lf = fopen(last_path, "w");
			if (lf) {
				fprintf(lf, "%s\n", abs); fclose(lf);
			}
		}
	}
	return -1;
}

/* The modes that only read the disc and write a file. */
static int boot_exports(app const *const a)
{
	if (a->xa_export) {
		int const n = bust_audio_export_xa(a->disc, a->xa_export);
		if (n < 0) {
			bust_errorf("cannot read %s/XA (RAW sectors needed)\n", a->disc); return 1;
		}
		printf("wrote %d tracks to %s/music/\n", n, a->xa_export);
		return 0;
	}
	if (a->fmv_name) {
		return run_fmv(a->disc, a->fmv_name, a->headless, a->shot, a->frames, a->audio_wav);
	}
	if (a->music_wav) {
		return export_song(a->disc, a->music_song, a->music_wav);
	}
	return -1;
}

/* The language, then the assets and the edition they are. */
/* The windows' icon: the save's icon from the game data in `as`, else the engine's (app/icons.h bust_icon_window). */
static void window_icon(app *const a, bust_assets *const as)
{
	if (a->headless) {
		return;
	}
	bust_icon_image im;
	if (!bust_icon_window(as, 64, &im)) {
		return;
	}
	bust_platform_set_icon(&a->plat, im.rgba, im.w, im.h);
	bust_icon_free(&im);
}

static int boot_assets(app *const a)
{
	/* The disc's language comes before any asset: the settings file's, or --lang's */
	{
		char sp[1200];
		settings_file(a, sp, sizeof sp);
		bust_settings *const ls = bust_settings_create();
		a->lang_first = -1;
		if (ls && bust_settings_load(ls, sp)) {
			bust_lang_choose(bust_settings_language(ls));
		} else {
			a->lang_first = bust_system_language();   /* a first start: the system's language, no question */
			bust_lang_choose(a->lang_first);
		}
		bust_settings_destroy(ls);
		if (a->lang_arg >= 0) {
			bust_lang_choose(a->lang_arg);
		}
	}
	a->assets = (a->pack_path && a->disc && *a->disc) ? bust_assets_open_both(a->disc, a->pack_path)
		: a->pack_path ? bust_assets_open_pack_file(a->pack_path) : bust_assets_open(a->disc);
	if (!a->assets) {
		bust_errorf("cannot open %s\n", a->pack_path ? a->pack_path : a->disc); return 1;
	}
	window_icon(a, a->assets);
	/* The edition (game/region.h, detected as the assets opened): the Japanese edition carries English only */
	if (!bust_region_has_lang(bust_lang())) {
		bust_lang_set(0);
	}
	if (bust_region_detected()) {
		bust_log("disc: %s (%s)\n", bust_region_name(bust_region_get()), bust_region_exe_name(bust_region_get()));
	} else {
		bust_log("disc: none found (the PAL edition's rules and timing; the content's own data)\n");   /* a content-less run said PAL */
	}
	return -1;
}

/* The content scripts (extracted on a build's first run), the mods' files, the translations, the automation. */
static int boot_scripts(app *const a, char **argv)
{
	(void)argv;
	bust_modfiles_install();   /* the mods' textures replace the archives' (script/mod_files.h) */
	/* The first run of a build extracts the content from the disc (a few seconds): a window says so meanwhile. */
	bust_platform note_plat;
	bust_renderer *note_r = NULL;
	if (!a->headless && !a->check_data && !bust_content_up_to_date(a->assets) && bust_platform_open(&note_plat, "Bust a Groove", 512, 96)) {
		note_r = bust_gfx_create(512, 96);
		bust_gfx_begin(note_r, 0x00000000u);
		bust_gfx_end(note_r);
		bust_hud_text(note_r, 512 / 2 - 37 * 3, 34, bust_tr_text("notice.extracting_contents_from_disc_file"), 0x00ffffffu);
		bust_hud_text(note_r, 512 / 2 - 39 * 3, 54, "(ONCE FOR EVERY BUILD OF THE ENGINE)", 0x00909090u);
		for (int k = 0; k < 3; k++) {
			bust_platform_present(&note_plat, bust_gfx_pixels(note_r));   /* a few presents: the window maps */
		}
	}
	bool const content_ok = bust_content_ensure_default(a->assets);
	if (note_r) {
		bust_gfx_destroy(note_r); bust_platform_close(&note_plat);
	}
	if (!content_ok) {
		bust_errorf("cannot load the content scripts\n"); return 1;
	}
	bust_shaders_scan();   /* the shader effects (app/shaders.h) and the saved choice */
#ifdef BUST_VULKAN
	{   /* the effects' builds for Vulkan kept between runs (gfx/vk_fx.h): <cache dir>/shader_cache, made again when emptied */
		char dir[1100];
		snprintf(dir, sizeof dir, "%sshader_cache", bust_cache_dir());
		bust_vk_fx_cache_dir(bust_make_dirs(dir) ? dir : NULL);
	}
#endif
	{   /* the port's text in the language (app/translate.h) */
		int n = bust_tr_load(bust_content_engine_scripts());
		if (bust_lang_text_letter() != 'E') {
			bust_infof("language %c: %d translations\n", bust_lang_text_letter(), n);
		}
		bust_tr_record(a->tr_dump != NULL);
	}
	if (a->auto_path && *a->auto_path && !bust_auto_start(a->auto_path)) {
		return 1;
	}
	return -1;
}

/* The disc, the language and the content. Each boot step: -1 to go on, else the exit code. */
static int boot_content(app *const a, char **argv)
{
	if (a->disc_arg) {
		a->disc = a->disc_arg;
	}
	int rc = boot_selftest(a);
	bust_engine_dirs_init(argv[0]);   /* before the disc: the disc window's import packs the content scripts, which reads the engine's */
	if (rc < 0) {
		rc = boot_disc(a);
		bust_packs_set_loaded(a->pack_path);
#if defined(__APPLE__) && TARGET_OS_IPHONE
		bust_packs_page_set_system(false, false, true, false, true);   /* packs come through the Files app; no program starts another */
#elif !BUST_MACHINE_DIALOGS
		bust_packs_page_set_system(false, false, false, false, false);   /* the packs in the program's own folders, and no program starts another */
#else
		bust_packs_page_set_system(true, true, false, !bust_platform_mobile(), true);
#endif
		packs_folder_shown(a);
	}
	if (rc < 0) {
		rc = boot_exports(a);
	}
	if (rc < 0) {
		rc = boot_assets(a);
	}
	if (rc < 0) {
		rc = boot_scripts(a, argv);
	}
	return rc;
}

/* The processor's clock (util/machine.h BUST_MACHINE_CLOCK) is the system's: the program asks once for the one it wants,
 * and the settings are told the one in force and the lowest a round is drawn at FRAME RATE under. BUST_CLOCK=X asks for X
 * in the wanted one's place, as a system holding the clock there would answer (on a machine without clocks X is the one
 * told); BUST_CLOCK_ROUND=F gives the round's clock (F = X: a round measured at FRAME RATE under a clock too low for it). */
/* The clock follows the pictures a second the loop shows (FRAME RATE; the slow round's under a clock the system holds
 * low): the lowest clock that holds them is asked for when they change. Asked for the full rate's again, the system's
 * answer is the settings' clock anew. */
static void clock_follow(app *const a)
{
#if BUST_MACHINE_CLOCK
	if (g_clock_held || !g_clock_asked) {
		return;
	}
	int const hz = bust_settings_round_hz(a->settings);
	int const full = bust_machine_clock_for(CLOCK_RATE_FULL);
	int const want = bust_machine_clock_for(hz == BUST_RENDER_RATE_MAX ? CLOCK_RATE_FULL : hz);
	if (want == g_clock_asked) {
		return;
	}
	g_clock_asked = want;
	int const got = bust_machine_set_clock(want);
	if (want == full) {
		bust_settings_set_clock(a->settings, got, g_clock_full);
	}
	bust_log("processor: %d MHz asked for %d pictures a second, %d in force", want, hz, got);
#else
	(void)a;
#endif
}

/* The processor's clock at the start (util/machine.h BUST_MACHINE_CLOCK): the full rate's is asked for, and what the
 * system then tells is the clock a round's rate goes by (a system that holds a lower one slows the round); then the
 * clock of the rate in force. BUST_CLOCK=X stands for a system that holds X: X is asked for and nothing after it;
 * BUST_CLOCK_ROUND=F is the full rate's clock in the machine's place. */
static void clock_start(app *const a)
{
	int mhz = 0, full = 0;
#if BUST_MACHINE_CLOCK
	full = bust_machine_clock_for(CLOCK_RATE_FULL);
#endif
	char const *const held = getenv("BUST_CLOCK"), *const round = getenv("BUST_CLOCK_ROUND");
	if (held && atoi(held) > 0) {
		mhz = atoi(held);
	}
	if (round && atoi(round) > 0) {
		full = atoi(round);
	}
#if BUST_MACHINE_CLOCK
	g_clock_held = mhz > 0;
	g_clock_full = full;
	g_clock_asked = g_clock_held ? mhz : bust_machine_clock_for(CLOCK_RATE_FULL);
	mhz = bust_machine_set_clock(g_clock_asked);
#endif
	bust_settings_set_clock(a->settings, mhz, full);
	if (mhz > 0) {
		bust_log("processor: %d MHz, a round at FRAME RATE from %d", mhz, full);
	}
	clock_follow(a);
}

/* The save slots and the settings, with the command line's choices over them. */
static int boot_slots(app *const a)
{
	/* The slots: the save slots and the shared PC settings. The slots
	 * stand in for the original's Memory Card, which has no meaning
	 * here. */
	a->slots = bust_slots_create();
	if (!a->slots) {
		bust_errorf("no slots\n"); return 1;
	}
	/* The slots live in a directory: the one the player named, or the
	 * one under the config directory. */
	if (a->settings_path) {
		/* A file was named: its directory is the slot directory. */
		snprintf(a->slot_dir, sizeof(a->slot_dir), "%s", a->settings_path);
		char *const slash = strrchr(a->slot_dir, '/');
		if (slash) {
			*slash = 0;
		} else {
			snprintf(a->slot_dir, sizeof(a->slot_dir), ".");
		}
	} else {
		/* The XDG configuration directory, per the spec. */
		snprintf(a->slot_dir, sizeof(a->slot_dir), "%s", bust_config_dir());
	}
	a->slots->content = bust_play_key();   /* the content's own slots (script/play_key.h) */
	if (a->slots->content) {
		bust_log("slots: the modded content's own (content/%016llx)", (unsigned long long)a->slots->content);
	}
	if (!bust_slots_load(a->slots, a->slot_dir)) {
		bust_errorf("could not read the slots in %s\n", a->slot_dir);
	}
	/* The slot in use: the one the player named, or the first written. */
	if (a->settings_path) {
		/* The name may carry a slot: "slot2". */
		char const *base = strrchr(a->settings_path, '/');
		base = base ? base + 1 : a->settings_path;
		int n = 0;
		if (sscanf(base, "slot%d", &n) == 1 && n >= 0 && n < BUST_SLOT_COUNT) {
			bust_slots_select(a->slots, n);
		}
	}
	/* With no slot in use, the game starts on a fresh one, so the
	 * progression has somewhere to go. */
	if (a->slots->current < 0) {
		bust_slots_select(a->slots, 0);
		bust_slot *const fresh = bust_slots_current(a->slots);
		if (fresh) {
			fresh->used = true;
		}
	}
	a->settings = a->slots->settings;
	g_bg_settings = a->settings;
	if (a->lang_first > 0) {
		bust_settings_set_language(a->settings, a->lang_first);
	}
	if (a->preset) {
		if (!strcmp(a->preset, "original")) {
			bust_settings_set_preset(a->settings, BUST_PRESET_ORIGINAL);
		} else if (!strcmp(a->preset, "enhanced")) {
			bust_settings_set_preset(a->settings, BUST_PRESET_ENHANCED);
		} else if (!strcmp(a->preset, "performance")) {
			bust_settings_set_preset(a->settings, BUST_PRESET_PERFORMANCE);
		} else if (!strcmp(a->preset, "ps1-custom")) {
			bust_settings_set_preset(a->settings, BUST_PRESET_PS1_CUSTOM);
		} else if (!strcmp(a->preset, "custom")) {
			bust_settings_set_preset(a->settings, BUST_PRESET_CUSTOM);
		} else {
			bust_errorf("unknown preset '%s'\n", a->preset); return 1;
		}
	}
	if (a->difficulty_arg >= 0) {
		if (a->difficulty_arg >= BUST_DIFFICULTY_COUNT) {
			bust_errorf("difficulty is 0, 1 or 2\n"); return 1;
		}
		bust_settings_set_difficulty(a->settings, a->difficulty_arg);
	}
	bust_settings_set_fixed_set(a->settings, bust_chip_one_set());
	bust_menu_set_shaders(!bust_chip_one_set());
	clock_start(a);
	bust_settings_set_device(a->settings, bust_platform_mobile(), false);   /* before the renderer is chosen; the window's mode follows */
	a->use_gl = a->use_gl || bust_settings_renderer(a->settings) == BUST_RENDERER_GL;
#ifdef BUST_VULKAN
	if (bust_settings_renderer(a->settings) == BUST_RENDERER_VULKAN && !a->use_gl) {
		a->use_vk = true;
	}
#endif
	{   /* BUST_RENDERER=gl|software forces the back end for this run without changing the saved setting (as --gl, but
	     * either way): the only lever on a build with no command line. */
		char const *const re = getenv("BUST_RENDERER");
		if (re && *re) {
			a->use_gl = !strcmp(re, "gl") || !strcmp(re, "opengl") || !strcmp(re, "GL");
		}
#ifdef BUST_VULKAN
		if (re && *re) {
			a->use_vk = !strcmp(re, "vulkan") || !strcmp(re, "vk");   /* over a setting of VULKAN too */
		}
#endif
	}
	{   /* BUST_CONSOLE opens the control socket as --console: 1 (or on) the Unix socket, a port number TCP on 127.0.0.1 */
		char const *const cs = getenv("BUST_CONSOLE");
		if (cs && *cs && strcmp(cs, "0") && strcmp(cs, "off")) {
			bust_debugd_start_socket(atoi(cs));
		}
	}

	/* The save-slot screen. The original asked for a Memory Card here;
	 * the port asks for a slot, which is the same flow. */
	bust_slot_screen_open(&a->slot_screen, a->slots);
	memset(&a->opage, 0, sizeof a->opage);
	bust_page_values_set_settings(a->settings);   /* the GAME page's DIFFICULTY, PROMPTS and INTRO POSES */
	/* The engine loads the latest save on start (the original loads nothing on a fresh start and saves only from Options); the
	 * slot screen is shown on request. Progress is autosaved (round ends, slot changes, any other change within a second outside a round's play) and on the way out. */
	if (!a->pick_slot) {
		a->slot_screen.open = false;
	}
	/* a slot and its autosave copy each holding progress the other lacks (slots.h): the player chooses first */
	bust_slot_screen_open_restore(&a->slot_screen, a->slots, !a->pick_slot);
	g_autosave_slots = a->slots;

	/* The slot in use: it holds the progression and the bindings. */
	a->slot = bust_slots_current(a->slots);
	a->scr_w = 0; a->scr_h = 0;
	bust_settings_resolution(a->settings, &a->scr_w, &a->scr_h);
	return -1;
}

static bool work_gl_open(void *const plat) { return bust_platform_work_gl_open(plat); }

/* The renderer, the scene, the projection and the camera, the settings screen. */
static int boot_renderer(app *const a)
{
	/* Renderer. */
	a->r = bust_gfx_create(a->scr_w, a->scr_h);
	if (a->r) {
		bust_gfx_set_ps1_colour(a->r, bust_settings_ps1_colour(a->settings)); bust_gfx_set_dither(a->r, bust_settings_dither(a->settings));
		bust_gfx_set_frame16(a->r, bust_settings_colour_depth(a->settings) == BUST_COLOUR_16);
		/* before any texture goes up: a scene texture is then scaled once, at its upload behind the loading page */
		g_upscale_settings = a->settings;
		bust_gfx_set_upscale_method(a->r, g_con.up_method);
		bust_gfx_set_upscale(a->r, tex_scale_of(a->settings, a->r));
	}
	mesh_skip_env(a->r);
	save_mark_env();
	if (!a->r) {
		bust_errorf("no renderer\n"); return 1;
	}

	/* The scene. The stage and the dancers are loaded per round
	 * (battle_setup.h), so the scene starts empty. */
	bust_scene_init(&a->scene);

	/* The projection and the camera. The defaults reproduce the original's
	 * transform; the alternatives are the portable ones, for a target that
	 * is not the original. */
	a->perspective = !strcmp(a->projection, "perspective");
	if (!strcmp(a->projection, "enhanced")) {
		bust_slots_run_projection(a->slots, BUST_PROJECTION_ENHANCED);
	} else if (!a->perspective && strcmp(a->projection, "original")) {
		bust_errorf("unknown projection '%s'\n", a->projection);
		return 1;
	}
	if (!strcmp(a->camera_kind, "lookat")) {
		bust_camera_destroy(&a->scene.camera);
		a->scene.camera = bust_camera_lookat();
	} else if (strcmp(a->camera_kind, "original")) {
		bust_errorf("unknown camera '%s'\n", a->camera_kind);
		return 1;
	}

	/* The settings' change handler: applies a resolution change to the
	 * renderer and rebuilds the projection, which depends on the screen's
	 * size. */
	a->sctx = (bust_settings_ctx){ a->settings, a->r, &a->scene, a->perspective };
	bust_settings_set_change_handler(a->settings, apply_settings, &a->sctx);
	apply_view(a->r, &a->scene, a->perspective,
		bust_settings_projection(a->settings) == BUST_PROJECTION_ENHANCED);
	a->scene.persp_texture = bust_settings_texturing(a->settings) == BUST_TEXTURING_PERSPECTIVE
		&& bust_settings_projection(a->settings) == BUST_PROJECTION_ENHANCED;

	/* The settings pages edit the slot's own face buttons. */
	bust_page_values_set_rebind(a->slot ? &a->slot->rebind : NULL);
	bust_page_values_set_input(a->slot ? &a->slot->input : NULL);   /* and its own keys: what keys_map reads */

	/* The depth mode. The original sorts the primitives; a Z buffer
	 * resolves the depth per pixel, which is what a modern target wants.
	 * The command line sets the setting, which then rules. */
	if (a->lighting_mode) {
		if (!strcmp(a->lighting_mode, "original")) {
			bust_settings_set_lighting(a->settings, BUST_LIGHTING_ORIGINAL);
		} else if (!strcmp(a->lighting_mode, "off")) {
			bust_settings_set_lighting(a->settings, BUST_LIGHTING_OFF);
		} else if (!strcmp(a->lighting_mode, "soft")) {
			bust_settings_set_lighting(a->settings, BUST_LIGHTING_SOFT);
		} else {
			bust_errorf("unknown lighting mode '%s'\n", a->lighting_mode); return 1;
		}
	}
	if (a->depth_mode) {
		if (!strcmp(a->depth_mode, "buffer")) {
			bust_settings_set_depth(a->settings, BUST_DEPTH_KIND_BUFFER);
		} else if (!strcmp(a->depth_mode, "sort")) {
			bust_settings_set_depth(a->settings, BUST_DEPTH_KIND_SORT);
		} else if (!strcmp(a->depth_mode, "refined")) {
			bust_settings_set_depth(a->settings, BUST_DEPTH_KIND_REFINED);
		} else {
			bust_errorf("unknown depth mode '%s'\n", a->depth_mode);
			return 1;
		}
	}
	bust_gfx_set_depth_mode(a->r, depth_mode_of(a->settings));
	return -1;
}

/* The run and its first round (--stage / --p1): the one --battle plays, replaced by the flow otherwise. */
static bool boot_via_console_battle(app const *a);

static int boot_first_round(app *const a)
{
	/* The run: the human's dancer, the difficulty and the record. The stage the
	 * flow (or --stage) names is the first opponent; the ladder picks the rest. */
	int stage_id = bust_chart_stage_of(a->stage_code);
	if (stage_id < 0) {
		stage_id = 0;
	}
	a->human_id = bust_roster_id(a->p1);
	if (a->human_id < 0) {
		a->human_id = 0;
	}
	a->difficulty = bust_settings_difficulty(a->settings);
	a->progress = a->slot ? &a->slot->progress : NULL;
	bust_battle_set_mods(a->progress ? &a->progress->mods : NULL);   /* the slot's cheats / handicaps / challenges */
	bust_battle_set_records(a->progress ? &a->progress->records : NULL);   /* the level skip's condition */
	a->run_seed = 12345;
	bust_battle_set_alt_song(bust_settings_alt_song(a->settings));
	bust_battle_start(&a->battle, a->assets, a->run_seed, a->human_id, a->difficulty, stage_id);
	/* --battle: the stage's round is its own place in the run (ROBO's the last), not the first of a new one,
	 * with the counter a run brings there */
	if (a->skip_flow && a->battle.rules && bust_ladder_seek(&a->battle.ladder, &a->battle.data,
		a->battle.ladder.moveset[1 - a->battle.human], FREE_PLAY_TYPICAL_WIN)) {
		bust_battle_set_ai_level(&a->battle, a->battle.ladder.ai_level);
	}
	bust_run_start(&a->run, a->human_id, a->difficulty, a->progress ? &a->progress->records : NULL);
	bust_run_set_hook(&a->run, run_ended, NULL);

	/* The first round's stage, dancers and camera. */
	bust_setup_init(&a->setup, a->assets, a->r, &a->scene);
	g_auto_setup = &a->setup;
	g_auto_r = a->r;
	a->setup.costume_override = a->variant;
	a->setup.have_cam_override = a->have_cam_override;
	memcpy(a->setup.cam_override, a->cam_override, sizeof(a->cam_override));
	/* The round is loaded here only where the run plays it at once (--battle, --headless). Under the front end every
	 * round is loaded when it is asked for, behind its loading page (round_load_begin: a ladder's, the title's demo, a
	 * practice): one loaded here was read, decoded and uploaded for nothing, and held until the first of those. The
	 * console's battle (boot_via_console_battle) loads its own too. A boot round that does not load is fatal where it
	 * is all the run does. */
	bool const boot_round = a->headless || (a->skip_flow && !boot_via_console_battle(a));
	if (boot_round) {
		bust_gfx_load_begin(a->r); bust_gfx_load_wait(a->r);
	}   /* no page here: waited for */
	bust_shaders_set_blocking(boot_round);   /* and so are a chosen effect's builds: the round's first frame has it */
	{   /* an effect chosen later, under OpenGL: its programs linked on a thread, on a context of its own (shaders.h) */
		bust_shaders_gl_worker const worker = { work_gl_open, bust_platform_work_gl_current, bust_platform_work_gl_close, bust_platform_gl_getproc, &a->plat };
		bust_shaders_set_gl_worker(a->headless ? NULL : &worker);
	}
	bool const boot_round_ok = !boot_round || bust_setup_load_round(&a->setup, &a->battle);
	if (!boot_round_ok) {
		bust_errorf("cannot load the first round: %s\n", a->setup.load_error);
		if (a->skip_flow || a->headless) {
			return 1;
		}
	}
	/* the round loaded at boot (--stage / --p1, FRIE vs FRIE by default) is the one --battle plays; the flow replaces it */
	if (a->skip_flow || a->headless) {
		printf("stage %s: id %d, tempo %.1f BPM, %d bars; %s vs %s\n", bust_stage_code(a->battle.stage),
			a->battle.stage, bust_chart_bpm(a->battle.chart), bust_chart_bars(a->battle.chart),
			bust_roster_codes[a->setup.dancer_id[0]], bust_roster_codes[a->setup.dancer_id[1]]);
	}
	if (a->progress) {
		a->progress->last_stage = a->battle.stage;
		a->progress->last_dancer = a->human_id;
	}
	return -1;
}

/* The front end's, the option pages' and the HUD's art. */
/* The 1P select's own sounds (SELECT_<letter>.BPE entry 0: cues 0x100..0x103), played for the front end's select cues; again
 * on a language change (the bank is the language's). */
static bust_sound_bank g_sel_bank;
static void load_select_sounds(app *const a)
{
	if (a->sel_sfx) {
		bust_sfx_destroy(a->sel_sfx); a->sel_sfx = NULL; bust_sound_bank_free(&g_sel_bank);
	}
	int const mark = bust_assets_mark(a->assets);
	bust_archive *const sar = bust_assets_archive(a->assets, "DFS1/SELECT_E.BPE");
	if (sar && bust_archive_sounds(sar, 0, &g_sel_bank)) {
		a->sel_sfx = bust_sfx_create(&g_sel_bank);
		if (a->sel_sfx) {
			set_sfx_players(a->sel_sfx, &a->plat, -1);
		}
	}
	bust_assets_release_since(a->assets, mark);   /* the bank holds its clips' own bytes: the select's archive, opened for them, goes */
	/* without the disc's bank, the engine's own (app/ui_sounds.h: the same cues) */
	if (!a->sel_sfx && bust_ui_sounds_bank(&g_sel_bank)) {
		a->sel_sfx = bust_sfx_create(&g_sel_bank);
		if (a->sel_sfx) {
			set_sfx_players(a->sel_sfx, &a->plat, -1); printf("sound: the engine's front-end sounds (no select bank)\n");
		}
	}
}

/* The front end's cue player (bust_sfx_ctx.fe) on the announcer's bank, opened here if no round has; again after a
 * language change reloads the bank. */
static void load_fe_sounds(app *const a)
{
	if (a->sfx_ctx.fe) {
		bust_sfx_destroy(a->sfx_ctx.fe); a->sfx_ctx.fe = NULL;
	}
	bust_sound_bank const *const bank = bust_setup_load_announcer(&a->setup);
	a->sfx_ctx.fe = bank ? bust_sfx_create(bank) : NULL;
	if (a->sfx_ctx.fe) {
		set_sfx_players(a->sfx_ctx.fe, &a->plat, -1);
	}
}

static int boot_screen_art(app *const a)
{
	bust_fe_set_title_fade_out(true);   /* the port's fade-out from the title to the menu */
	bust_fe_init(&a->fe, a->progress ? &a->progress->records : NULL, true);   /* the keyboard gives player 2 a pad */
	int const fe_mark = bust_assets_mark(a->assets);   /* the front end's archives: decoded below, then given back */
	bust_fe_art_load(&a->fe_art, a->assets, a->r, !a->skip_flow);   /* a start into a round: its screens' art when one shows */
	g_fe_art = &a->fe_art;
	bust_hud_art_load(&a->hud_art, a->assets, a->r);
	bust_hud_set_art(&a->hud_art);
	bust_hud_set_font(&a->fe_art.font);
	/* the select's sounds from the archive its art just came from, while it is open: read and decoded once (the
	 * original loaded the bank after its language prompt; the port has none, the language being a setting) */
	load_select_sounds(a);
	load_fe_sounds(a);
	bust_assets_release_since(a->assets, fe_mark);   /* their textures and sounds are copies: the raw files are not needed */
	a->fe_notice = 0;
	return -1;
}

/* The slots, the settings, the renderer, the first round and the front end's art. */
/* The slot in use taken by the game: its progression, records, cheats and bindings. */
static void take_slot(app *const a)
{
	a->slot = bust_slots_current(a->slots);
	a->progress = a->slot ? &a->slot->progress : NULL;
	a->run.records = a->progress ? &a->progress->records : NULL;
	bust_battle_set_mods(a->progress ? &a->progress->mods : NULL);
	bust_battle_set_records(a->progress ? &a->progress->records : NULL);
	if (a->slot) {
		bust_page_values_set_rebind(&a->slot->rebind);
		bust_page_values_set_input(&a->slot->input);
	}
}

/* The content played changed (mods read again): what was played is saved to its slots, the new content's slots are read,
 * and its slot used last is taken (none: a fresh one in its first slot). */
static void content_slots(app *const a)
{
	u64 const key = bust_play_key();
	if (key == a->slots->content) {
		return;
	}
	if (bust_slots_changed(a->slots)) {
		bust_slots_autosave(a->slots);
	}
	bust_slots_set_content(a->slots, key);
	if (a->slots->current < 0) {
		bust_slots_select(a->slots, 0);
		bust_slot *const fresh = bust_slots_current(a->slots);
		if (fresh) {
			fresh->used = true;
		}
	}
	take_slot(a);
	bust_slot_screen_refresh(&a->slot_screen);
	bust_slot_screen_open_restore(&a->slot_screen, a->slots, true);
	bust_log("slots: the content's own (%s)", key ? "modded" : "the original");
}

static int boot_game(app *a)
{
	/* The front end runs until a screen asks for a game; --battle goes straight to the ladder with --p1. */
	a->fe_active = !a->skip_flow;
	int rc = boot_slots(a);
	if (rc < 0) {
		rc = boot_renderer(a);
	}
	if (rc < 0) {
		rc = boot_first_round(a);
	}
	if (rc < 0) {
		rc = boot_screen_art(a);
	}
	return rc;
}

/* BUST_POLY_DUMP's file: the variable's path, or with "auto" the automation shot's path + ".txt" (a dump per shot). */
static char const *poly_dump_path(app const *a, char const *const pd)
{
	static char path[600];
	if (strcmp(pd, "auto") || !a->auto_shot[0]) {
		return pd;
	}
	snprintf(path, sizeof path, "%s.txt", a->auto_shot);
	return path;
}

/* A battle's picture into the open frame: the stage and the dancers, the attacks, the stage scripts' late draw, then the HUD's
 * art when `hud`. Both loops draw it (the window's and the windowless build's). */
/* BUST_POLY_DUMP, read once (the draws check it every frame) */
static char const *poly_dump_env(void)
{
	static bool read;
	static char const *v;
	if (!read) {
		v = getenv("BUST_POLY_DUMP"); read = true;
	}
	return v;
}

static void draw_battle_scene(app *a, bool const hud)
{
	bust_gfx_begin(a->r, stage_clear(&a->scene, a->battle.stage, stage_tier));
	{
		char const *const pd = poly_dump_env();   /* debug: the shot frame's scene polygons, and the stage TIMs' texture ids */
		if (pd && *pd && ((a->shot && a->frame == a->shot_frame) || a->auto_shot[0])) {   /* or an automation shot()'s */
			bust_gfx_poly_dump = fopen(poly_dump_path(a, pd), "w");
			if (bust_gfx_poly_dump != NULL) {
				for (int i = 0; i < a->setup.stage.tim_count; i++) {
					fprintf((FILE *)bust_gfx_poly_dump, "T %d %u\n", i, a->setup.stage.tim_texture[i]);
				}
			}
		}
	}
	BUST_SECT("scene", bust_scene_render(&a->scene, a->r));
	bust_gfx_set_group(a->r, BUST_GROUP_EFFECTS);
	BUST_SECT("attacks", bust_setup_draw_attacks(&a->setup, a->r, &a->battle));
	bust_gfx_set_group(a->r, BUST_GROUP_STAGE);
	BUST_SECT("scripts late", bust_stage_scripts_draw_late(&a->setup, a->r));
	bust_gfx_set_group(a->r, BUST_GROUP_NONE);
	if (bust_gfx_poly_dump) {
		fprintf((FILE *)bust_gfx_poly_dump, "H\n");   /* the HUD's art after this line */
	}
	if (hud) {
		bust_gfx_flat_begin(a->r);   /* the HUD at the output's resolution (the flat layer) */
		bust_gfx_set_group(a->r, BUST_GROUP_HUD);
		BUST_SECT("hud", bust_hud_art_draw(&a->hud_art, a->r, &a->battle, a->settings); bust_hud_draw_text(a->r, &a->battle, a->settings));
		bust_gfx_set_group(a->r, BUST_GROUP_NONE);
		bust_gfx_flat_end(a->r);
	}
	if (bust_gfx_poly_dump) {
		fprintf((FILE *)bust_gfx_poly_dump, "O\n");   /* the overlays' after this line (closed by battle_frame) */
	}
}

/* The window (and the GL back end), sized and paced by the settings. */
#ifdef BUST_VULKAN
/* The Vulkan back end in a Vulkan window (BUST_RENDERER=vulkan); false when it does not start (the caller falls back). */
static bool open_vulkan(app *a)
{
	if (!bust_platform_open_vulkan(&a->plat, "Bust a Groove", a->scr_w, a->scr_h)) {
		return false;
	}
	bust_vk const *const vk = vulkan_attach(&a->plat, a->r);
	if (!vk) {
		bust_platform_close(&a->plat); return false;
	}
	printf("renderer: Vulkan, %s\n", bust_vk_device_name(vk));
	return true;
}
#endif

/* The window with the machine's graphics chip drawing into it (chip.h bust_chip_open); false: nothing open. */
static bool open_chip(app *a)
{
	g_chip = bust_chip_open(&a->plat, a->r, "Bust a Groove", a->scr_w, a->scr_h);
	if (!g_chip) {
		return false;
	}
	a->use_gl = false;   /* whatever the settings' file says: the chip has the screen */
	return true;
}

static int open_window(app *a)
{
	bust_gl *gl = NULL;
	/* Android: a network game goes on while the app is behind another; set up before any window (Vulkan's returns early) */
	bust_platform_background_work(net_bg_work, NULL);
#ifdef BUST_VULKAN
	if (!a->headless && a->use_vk) {
		if (open_vulkan(a)) {
			give_display_modes(&a->plat, a->settings);
			bust_settings_set_active_renderer(a->settings, BUST_RENDERER_VULKAN);
			bust_settings_resolution(a->settings, &a->scr_w, &a->scr_h);
			apply_window(&a->plat, a->settings);
			bust_platform_set_scale_mode(&a->plat, bust_settings_filter(a->settings));
			bust_platform_set_vsync(&a->plat, bust_settings_vsync(a->settings));
			bust_platform_set_render_rate(&a->plat, bust_settings_render_hz(a->settings));
			bust_platform_lock_to_game_rate(&a->plat, bust_settings_lock_rate(a->settings));
			return -1;
		}
		a->use_vk = false;   /* OpenGL instead (the software rasteriser where that does not start either); the setting follows, as after a switch that failed */
		a->use_gl = true;
		if (bust_settings_renderer(a->settings) == BUST_RENDERER_VULKAN) {
			bust_settings_set_renderer(a->settings, BUST_RENDERER_GL);
		}
	}
#endif
	bool const chip = !a->headless && open_chip(a);
	if (!a->headless && !chip && !(a->use_gl || present_through_gl() ? bust_platform_open_gl(&a->plat, "Bust a Groove", a->scr_w, a->scr_h)
			: bust_platform_open(&a->plat, "Bust a Groove", a->scr_w, a->scr_h))) {
		bust_errorf("cannot open a window\n");
		return 1;
	}
	if (!a->headless && a->use_gl) {
		char err[256] = "";
		gl = bust_gl_create(bust_platform_gl_getproc, a->scr_w, a->scr_h, err, sizeof(err));
		if (!gl) {   /* OpenGL does not start here: the software rasteriser in a plain window */
			bust_warnf("OpenGL back end: %s; drawing in software\n", err);
			bust_platform_close(&a->plat);
			a->use_gl = false;
			if (!bust_platform_open(&a->plat, "Bust a Groove", a->scr_w, a->scr_h)) {
				bust_errorf("cannot open a window\n"); return 1;
			}
		}
	}
	if (!a->headless && a->use_gl && gl) {
		bust_gfx_attach_gl(a->r, gl);
		printf("renderer: %s, %s\n", bust_gl_name(gl), bust_gl_driver(gl));
	} else if (!a->headless && present_through_gl()) {
		char err[256] = "";
		g_present_gl = bust_gl_create(bust_platform_gl_getproc, a->scr_w, a->scr_h, err, sizeof(err));
		if (!g_present_gl) {
			bust_errorf("the present through GL: %s\n", err); bust_platform_close(&a->plat); return 1;
		}
		printf("renderer: software (presented through GL)\n");
	}
	if (!a->headless) {
		give_display_modes(&a->plat, a->settings);
		bust_settings_set_active_renderer(a->settings, a->use_gl ? BUST_RENDERER_GL : BUST_RENDERER_SOFTWARE);
		bust_settings_resolution(a->settings, &a->scr_w, &a->scr_h);   /* the modes may change the framebuffer (the change handler resized it) */
	}
	{   /* BUST_FF: the fixed-function pipeline (gfx/ff.h) over its reference driver, under the software rasteriser: the
	     * layer's check on a desktop, the picture being the rasteriser's. `kinds`: with the driver's cap of that name. */
		char const *const fe = getenv("BUST_FF");
		if (fe && *fe && strcmp(fe, "0") && (!strcmp(fe, "held") ? bust_gfx_ff_reference_held(a->r, false) : bust_gfx_ff_reference(a->r, !strcmp(fe, "kinds")))) {
			printf("renderer: the fixed-function pipeline over its reference driver\n");
		}
	}
	apply_window(&a->plat, a->settings);
	if (g_chip) {   /* the first frame's place on the screen */
		bust_ff_caps const caps = bust_ff_capabilities(g_chip);
		bust_platform_present_bare(&a->plat, caps.screen_w, caps.screen_h);
		bust_ff_set_picture(g_chip, a->plat.pic_x, a->plat.pic_y, a->plat.pic_w, a->plat.pic_h);
	}
	/* The scaling mode, the vertical blank wait, and the render rate. */
	bust_platform_set_scale_mode(&a->plat, bust_settings_filter(a->settings));
	bust_platform_set_vsync(&a->plat, bust_settings_vsync(a->settings));
	bust_platform_set_render_rate(&a->plat, bust_settings_render_hz(a->settings));   /* Hz, not the setting's index */
	bust_platform_lock_to_game_rate(&a->plat, bust_settings_lock_rate(a->settings));
	return -1;
}

/* The controllers; --ending; the logos and the opening movie. */
static int open_pads_and_movies(app *a)
{
	/* The controllers, if there are any. The game plays without one. */
	int const nctrl = bust_platform_open_controllers(&a->plat);
	if (nctrl > 0) {
		char const *const cname = bust_platform_controller_name(&a->plat);
		printf("controller: %s\n", cname ? cname : "unknown");
	}

	if (a->ending_arg >= 0) {
		bust_input_map const *const emap = a->slot ? &a->slot->input : bust_settings_input_map(a->settings);
		bool const ok = play_ending_movie(&a->plat, a->r, emap, a->assets, a->ending_arg);
		bust_platform_close(&a->plat);
		return ok ? 0 : 1;
	}

	/* The opening movie plays before the title (modes 3/4) when the disc is at hand;
	 * the five publisher logos (modes 1/2) come first. */
	/* a session from the command line (--net-*) goes straight in: no logos, no opening movie */
	bool const net_cli = a->net_host_arg || a->net_join_arg || a->net_room_arg || a->net_ctrl_host_arg || a->net_ctrl_join_arg || a->net_watch_arg || a->net_friend_arg
		|| a->net_bt_host || a->net_bt_join_arg;
	if (a->fe_active && !a->headless && !net_cli) {
		/* the menus' font from the logos on: an upright phone's controller under them writes START and HELP with it */
		if (!g_quit_font && bust_ascifont_ready(&a->fe_art.font)) {   /* the disc's, or the open fonts standing in without it */
			g_quit_font = &a->fe_art.font;
		}
		bust_input_map const *const omap = a->slot ? &a->slot->input : bust_settings_input_map(a->settings);
		/* each is skipped when the disc or pack lacks it, or the PC settings switch it off */
		if (bust_settings_show_logos(a->settings) && bust_region_is_ntsc()) {
			play_movie(&a->plat, a->r, omap, a->assets, "989STUDI");
		}
		if (bust_settings_show_logos(a->settings)) {
			play_logos(&a->plat, a->r, omap, &a->fe_art);
		}
		if (bust_settings_show_intro(a->settings)) {
			play_movie(&a->plat, a->r, omap, a->assets, "OPENING");
		}
	}
	return -1;
}

/* --battle with --single, --p2, --announcer or a run's number as --stage N: the round goes through the console's battle
 * (its loading page, then its song), not the one loaded at boot. */
static bool boot_via_console_battle(app const *a)
{
	return a->skip_flow && (a->single_arg || a->p2_arg || a->announcer_arg >= 0 || (a->stage_code[0] >= '0' && a->stage_code[0] <= '9'));
}

/* The effect players and the music (the select's bank is loaded with the front end's art: boot_screen_art). */
static int open_sound(app *a)
{
	/* The sound effects go to the platform's mixer. The effect player belongs
	 * to the round (battle_setup.h), so it is re-attached after every load. */
	a->sfx_ctx.sfx = a->setup.sfx;   /* the front end's player (sfx_ctx.fe) stays */
	set_sfx_players(a->setup.sfx, &a->plat, a->battle.stage);
	a->setup.voice_ctl = voice_ctl;
	a->setup.voice_user = &a->setup;
	a->setup.voice_plat = &a->plat;
	bust_cue_set_sink(battle_cue, &a->sfx_ctx);

	/* The music. The player's ring buffer is mixed into the audio
	 * callback, so the song starts as soon as it is selected. */
	a->music = (a->pack_path && bust_assets_pack(a->assets)) ? bust_music_create_assets_disc(a->assets, a->disc) : bust_music_create(a->disc);
	a->music_playing = -1;
	a->fe_song = -2;
	a->fe_fading = false;
	a->fe_faded_song = -3;
	/* the boot round's song; a round the console's battle replaces starts its own after its loading page */
	if (!a->fe_active && !boot_via_console_battle(a)) {
		start_round_music(a->music, &a->plat, a->music_song, a->battle.stage, &a->music_playing);
	}
	a->frame = 0;
	a->pad_mask = 0;
	a->round_reported = false;
	return -1;
}

/* The dialogs' and the practice screen's words, in the language (at the start and after a language change). */
static void init_words(app *a)
{
	bust_exe exe;
	bool const have = bust_exe_open(&exe, a->assets);
	bust_loading_page_words(a->assets);
	bust_pause_init(&a->pause, have ? &exe : NULL);
	bust_pause_init_view(&a->view_dlg, have ? &exe : NULL);
	bust_pause_init_prompt(&a->free_prompt, have ? &exe : NULL);
	bust_pause_init_tutorial(&a->tut_prompt, have ? &exe : NULL);
	bust_pause_init_versus(&a->vs_prompt, have ? &exe : NULL);
	bust_pause_init_loss(&a->loss_prompt, have ? &exe : NULL);
	bust_pause_init_ask(&a->quit_dlg, have ? &exe : NULL);
	bust_pause_init_ask(&a->import_dlg, have ? &exe : NULL);
	bust_pause_init_end(&a->net_dlg, have ? &exe : NULL, false);   /* CONTINUE (BACK too) / BACK TO THE SELECT / LEAVE THE MATCH */
	snprintf(a->net_dlg.exit, sizeof a->net_dlg.exit, "%s", bust_text("net.to_select"));
	snprintf(a->net_dlg.quit, sizeof a->net_dlg.quit, "%s", bust_text("net.leave_row"));
	bust_pause_init_ask(&a->net_gone, have ? &exe : NULL);   /* its rows set as it opens (net_gone_open) */
	bust_pause_init_end(&a->end_retry, have ? &exe : NULL, false);
	bust_pause_init_end(&a->end_fever, have ? &exe : NULL, true);
	a->end_dlg = a->end_retry;
	bust_practice_screen_init(&a->prac_screen, have ? &exe : NULL);
}

/* The debug controls and every mode's state at rest; the dialogs' and the practice screen's words. */
static int init_modes(app *a)
{
	/* The debug controls: R resets the stage, P freezes the loop. */
	bust_debug_init(&a->dbg);
	a->paused = false; a->frozen = false;
	/* debug keys in a battle: F5 player 1 plays itself, F6 steps the stage's score tier (off, 0, 1, 2), F7 a free camera
	 * (WASD and the mouse, freecam_step; it also moves in the freeze) */
	a->dbg_auto = false; a->dbg_freecam = false; a->dbg_freecam_was = false;
	a->dbg_tier = -1;
	if (!a->dbg_auto_level) {
		a->dbg_auto_level = BUST_AUTO_BEST;
	}
	{   /* --autoplay or BUST_AUTOPLAY: on from the start at that level (the debug tools must be on, as for F5) */
		char const *const e = getenv("BUST_AUTOPLAY");
		int const l = a->autoplay_arg ? a->autoplay_arg : e && *e && strcmp(e, "0") ? (autoplay_level_of(e) ? autoplay_level_of(e) : BUST_AUTO_BEST) : 0;
		if (l) {
			a->dbg_auto = true; a->dbg_auto_level = l;
		}
	}
	bust_console_init(&g_con);
	if (a->speed_arg >= 0) {
		g_con.speed = a->speed_arg;
	}
	/* the box over the running game by default when someone plays; an automated, headless or capture run keeps the
	 * freeze (its scripts count on the tick standing while the console is open) */
	{ char const *const ae = getenv("BUST_AUTO"); g_con.live = !a->auto_path && !(ae && *ae) && !a->headless && !a->shot; }
	{   /* the console's lines kept between runs (not by a headless, automated or capture run) */
		char hp[600];
		snprintf(hp, sizeof hp, "%sconsole_history", bust_state_dir());
		if (!a->headless && !a->auto_path && !a->shot && bust_make_dirs(bust_state_dir())) {
			bust_console_history_file(&g_con, hp);
		}
	}
	g_con.error_line = &g_errline.on;
	g_errline.on = g_errline.base = bust_error_line_on(a->settings);
	g_trace_setup = &a->setup;
	g_con.autoplay = &a->dbg_auto;
	g_con.freecam = &a->dbg_freecam;
	g_con.tier = &a->dbg_tier;
	g_con.auto_level = &a->dbg_auto_level;
	a->fc = (freecam){ .eye = { 0, 752, -4000 } };
	a->dbg_hide = false; a->dbg_refreeze = false;
	a->dbg_step = 0;
	a->dbg_clean = NULL; a->dbg_info = NULL;
	a->dbg_px = 0;
	a->dbg_retake = false;
	bust_dview_load(&a->dview, a->assets, a->r);
	bust_fe_set_button_sheet(a->dview.ui);   /* the disc's own button pictures, for the manual and the Tutorial */
	a->dview_pad = 0;
	a->dview_latch = 0;
	a->dview_left = false;
	/* Practice (mode 0x16): 0 off, 1 start-level select, 2 playing, 3 result screen. */
	a->prac_state = 0; a->prac_level = 0; a->prac_choice = 0;
	a->prac_costume = false;
	a->credits_active = false;
	a->versus_state = 0;
	a->free_state = 0;
	a->free_opp = 0;
	a->free_costume = false;
	a->demo_state = 0;
	a->demo_round = 0;
	a->pad2_mask = 0;
	a->pad_held = 0; a->pad2_held = 0;
	a->bat_latch = 0; a->bat_latch2 = 0; a->net_replay = false;
	/* The round end's prompt (Esc from a song's end to the round's: .claude/docs/engine/MENUS.md "Esc and the prompts"): its two forms, and the
	 * one up. While it is up the game is frozen (no game frames, the mixer's FREEZE hold). */
	a->choice_from = NULL;
	a->choice = BUST_PAUSE_NONE;
	a->quit_in_fe = false;
	a->dview_quit = false;
	init_words(a);
	g_prompt_app = a;
	return -1;
}

/* --credits and --dview start in their screen. */
static int boot_direct_modes(app *a)
{
	if (a->credits_arg) {
		size_t dsz = 0;
		u8 const *dbi = bust_assets_file(a->assets, "BIN1/ENDING.DBI", &dsz);
		if (dbi && bust_credits_load(&a->credits, dbi, dsz)) {
			a->credits.ticks = 600;   /* a shot should show text, not the empty first screen */
			a->credits_active = true;
			a->fe_active = false;
		}
	}
	if (a->dview_arg >= 0 && a->dview_arg < BUST_ROSTER_MAX) {
		a->human_id = a->dview_arg;
		int const vstage = bust_battle_vs_stage(a->human_id);
		bust_battle_free(&a->battle);
		bust_battle_start(&a->battle, a->assets, a->run_seed, a->human_id, a->difficulty, vstage);
		bust_battle_set_dview(&a->battle);
		a->setup.dview = true;
		bust_setup_load_round(&a->setup, &a->battle);
		a->scene.actor_count = 1;
		bust_dview_start(&a->dview, &a->battle, &a->setup);
		a->fe_active = false;
	}
	return -1;
}

/* ── the benchmarks' battle frame: the renderer benchmark (renderer_bench.h) and the shader effects' cost ─────────── */

/* The frames a measurement draws: a warm-up and three timed rounds, each cut short by the clock on a slow machine. */
enum {
	BENCH_WARM = 30,
	BENCH_ROUNDS = 3,
	BENCH_FRAMES = 100,
	BENCH_ROUND_US = 200000,
	BENCH_TICKS = 600,
};

/* A fixed battle frame (FRIE against FRIE on FRIE's stage, 600 ticks in, as ENHANCED draws it), on a renderer of its own
 * that a measurement attaches its back end to. With a present size each frame is also presented off screen at that size
 * (a shader effect's post and screen stages run there). */
typedef struct {
	bust_battle_state b;
	bust_battle_setup s;
	bust_scene scn;
	bust_renderer *r;
	bust_gl *present_gl;
	struct bust_vk *present_vk;
	int present_w, present_h;
} bench_frame;
static bench_frame *g_bench;   /* NULL between measurements: the frame's round is held only while one runs */

/* The frame's battle run on by `n` ticks (BENCH_TICKS in all: the frame the measurements draw). */
static void bench_tick(int const n)
{
	for (int t = 0; t < n; t++) {
		bust_battle_tick(&g_bench->b);
		bust_setup_pose_dancers(&g_bench->s, &g_bench->b);
		bust_setup_step_camera(&g_bench->s, 1);
	}
}

/* Sets the frame up at w x h, its battle `ticks` in (BENCH_TICKS, or run on by bench_tick): false (nothing to free) when
 * the renderer or the round cannot be made. */
static bool bench_open(app *a, int const w, int const h, int const ticks)
{
	g_bench = bust_calloc(1, sizeof *g_bench);
	if (!g_bench) {
		return false;
	}
	g_bench->r = bust_gfx_create(w, h);
	if (!g_bench->r) {
		bust_free(g_bench);
		g_bench = NULL;
		return false;
	}
	bust_scene *const scn = &g_bench->scn;
	bust_scene_init(scn);
	apply_view(g_bench->r, scn, false, true);
	scn->persp_texture = true;
	scn->light_model = 1;
	scn->fog_enabled = false;
	scn->gpu_mesh = true;
	bust_gfx_set_depth_mode(g_bench->r, BUST_DEPTH_SCENE);
	bust_battle_start(&g_bench->b, a->assets, 7, bust_roster_id("FRIE"), 1, bust_chart_stage_of("FRIE"));
	bust_setup_init(&g_bench->s, a->assets, g_bench->r, scn);
	if (!bust_setup_load_round(&g_bench->s, &g_bench->b)) {
		bust_setup_free(&g_bench->s);
		bust_battle_free(&g_bench->b);
		bust_scene_free(scn);
		bust_gfx_destroy(g_bench->r);
		bust_free(g_bench);
		g_bench = NULL;
		return false;
	}
	g_bench->b.autoplay = 1;
	bench_tick(ticks);
	return true;
}

static void bench_close(void)
{
	if (!g_bench) {
		return;
	}
	bust_setup_free(&g_bench->s);
	bust_battle_free(&g_bench->b);
	bust_scene_free(&g_bench->scn);
	bust_gfx_destroy(g_bench->r);
	bust_free(g_bench);
	g_bench = NULL;
}

static void bench_draw(void)
{
	bust_renderer *const r = g_bench->r;
	bust_gfx_begin(r, 0);
	bust_scene_render(&g_bench->scn, r);
	bust_setup_draw_attacks(&g_bench->s, r, &g_bench->b);
	bust_gfx_end(r);
	if (g_bench->present_gl) {
		bust_gl_present_offscreen(g_bench->present_gl, g_bench->present_w, g_bench->present_h, true);
	}
#ifdef BUST_VULKAN
	if (g_bench->present_vk) {
		bust_vk_present_offscreen(g_bench->present_vk, g_bench->present_w, g_bench->present_h, true);
	}
#endif
}

/* Up to `most` frames, as many as BENCH_ROUND_US holds, the GPU's queue emptied at the end (a one-pixel read); the frames
 * drawn. The first four are waited for as well: what they took sets how many more fit, since OpenGL queues frames
 * without waiting for them and a clock read between two draws would not see a slow GPU. */
static int bench_frames(int const most)
{
	u32 px = 0;
	u64 const t0 = bust_platform_ticks_us();
	int n = 0;
	for (; n < 4; n++) {
		bench_draw();
	}
	bust_gfx_read_rect(g_bench->r, 0, 0, 1, 1, &px);
	u64 const four = bust_platform_ticks_us() - t0;
	u64 const fit = four ? (u64)BENCH_ROUND_US * 4u / four : (u64)most;
	int const limit = fit < 4u ? 4 : fit > (u64)most ? most : (int)fit;
	while (n < limit && bust_platform_ticks_us() - t0 < BENCH_ROUND_US) {
		bench_draw(); n++;
	}
	bust_gfx_read_rect(g_bench->r, 0, 0, 1, 1, &px);
	return n;
}

#ifdef BUST_VULKAN
/* A frame's time under the back end attached to the frame's renderer, in milliseconds: a few frames first (its shaders,
 * the meshes' upload), then BENCH_ROUNDS rounds of up to BENCH_FRAMES frames or BENCH_ROUND_US (bench_frames); the
 * fastest round counts (the others met something else on the machine). */
static f32 bench_time(void)
{
	f32 best = 0.0f;
	bench_frames(BENCH_WARM);
	for (int round = 0; round < BENCH_ROUNDS; round++) {
		u64 const t0 = bust_platform_ticks_us();
		int const n = bench_frames(BENCH_FRAMES);
		f32 const ms = (f32)(bust_platform_ticks_us() - t0) / 1000.0f / (f32)n;
		if (round == 0 || ms < best) {
			best = ms;
		}
	}
	return best > 0.0f ? best : 0.001f;   /* a time of 0 means "did not start" */
}
#endif

#ifdef _WIN32
/* a laptop with two GPUs: NVIDIA's and AMD's drivers give the process the discrete one when it exports these */
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
#endif

#ifdef BUST_VULKAN
/* The names a measurement is kept under: the renderer's kind with its driver and GPU. */
static void bench_gl_name(char *const out, size_t const n, bust_gl const *gl) { snprintf(out, n, "%s, %s", bust_gl_name(gl), bust_gl_driver(gl)); }
static void bench_vk_name(char *const out, size_t const n, bust_vk const *vk)
{
	snprintf(out, n, "Vulkan, %s, driver %u", bust_vk_device_name(vk), (unsigned)bust_vk_driver_version(vk));
}
#endif

/* ── The SHADERS page's BENCHMARK (app/shader_test.h) ──
 * What the chosen shader effects cost on this device, measured when the player asks for it (the page's BENCHMARK, then
 * YES) and nowhere else: the benchmarks' battle frame at the game's frame size, presented at the window's, under the
 * running renderer without the effects, with them, and without again (the first time may meet the GPU's clock still
 * rising). One step a pass, after the menus' frame has gone to the screen: the screen says what runs and how far the
 * test is, and BACK stops it between steps. The OpenGL measurement runs in the game's own context (a phone gives no
 * second window), Vulkan's on a device of its own. */
enum { ST_SHOW, ST_LOAD, ST_TICKS, ST_DEVICE, ST_BASE, ST_COMPILE, ST_WITH, ST_AGAIN, ST_END };   /* the steps */
enum {
	ST_SHOW_PASSES = 3,     /* the screen on display before the first step */
	ST_TICK_STEP = 150,     /* the battle's ticks a pass, up to the frame's 600 */
	ST_UNITS = 1 + 600 / 150 + 1 + 3 * (1 + BENCH_ROUNDS) + 1,   /* the progress: load, ticks, device, three timings, compile */
};
static struct {
	int step, sub, units, ticks;
	int w, h;
	bust_gl *gl;
	struct bust_vk *vk;
	bool side_vk;
	f32 best, base_ms, fx_ms;
	u32 t0;
} g_st;

/* The test's back end and frame given back, whatever step it stopped at. */
static void st_free(void)
{
	if (g_st.gl) {
		g_bench->present_gl = NULL;
		bust_gfx_attach_gl(g_bench->r, NULL);
		bust_gl_destroy(g_st.gl);
		g_st.gl = NULL;
	}
#ifdef BUST_VULKAN
	if (g_st.vk) {
		g_bench->present_vk = NULL;
		bust_gfx_attach_vk(g_bench->r, NULL);
		bust_vk_destroy(g_st.vk);
		g_st.vk = NULL;
	}
	if (g_st.side_vk) {
		bust_platform_side_vk_close();
		g_st.side_vk = false;
	}
#endif
	bench_close();
}

/* One pass of a timing: the warm-up, then a round a pass; true with the best round's frame time once all have run. */
static bool st_time(f32 *const out)
{
	if (g_st.sub == 0) {
		bench_frames(BENCH_WARM);
	} else {
		u64 const t0 = bust_platform_ticks_us();
		int const n = bench_frames(BENCH_FRAMES);
		f32 const ms = (f32)(bust_platform_ticks_us() - t0) / 1000.0f / (f32)n;
		g_st.best = g_st.sub == 1 || ms < g_st.best ? ms : g_st.best;
	}
	g_st.units++;
	if (++g_st.sub <= BENCH_ROUNDS) {
		return false;
	}
	g_st.sub = 0;
	*out = g_st.best > 0.0f ? g_st.best : 0.001f;
	return true;
}

/* The test's back end beside the game's: OpenGL in the game's context, Vulkan on a device of its own. */
static bool st_device(app *const a, char *const err, size_t const n)
{
	f32 st[BUST_GL_FX_STATE];
	bust_fx_watch watch;
	memset(&watch, 0, sizeof watch);
	bust_fx_state_round(&watch, &g_bench->b, st);
	g_bench->present_w = a->plat.out_w > 0 ? a->plat.out_w : a->plat.window_width;
	g_bench->present_h = a->plat.out_h > 0 ? a->plat.out_h : a->plat.window_height;
	if (bust_gfx_gl(a->r)) {
		g_st.gl = bust_gl_create(bust_platform_gl_getproc, g_st.w, g_st.h, err, n);
		if (g_st.gl) {
			bust_gfx_attach_gl(g_bench->r, g_st.gl);
			g_bench->present_gl = g_st.gl;
			bust_gl_set_fx_state(g_st.gl, st);
		}
		return g_st.gl != NULL;
	}
#ifdef BUST_VULKAN
	void *const gipa = bust_platform_side_vk_open();
	g_st.side_vk = gipa != NULL;
	g_st.vk = gipa ? bust_vk_create((bust_vk_getproc)gipa, NULL, 0, g_st.w, g_st.h, err, n) : NULL;
	if (g_st.vk) {
		bust_gfx_attach_vk(g_bench->r, g_st.vk);
		g_bench->present_vk = g_st.vk;
		bust_vk_set_fx_state(g_st.vk, st);
	}
	return g_st.vk != NULL;
#else
	return false;
#endif
}

/* The effects off on the test's back end, for the last timing. */
static void st_effects_off(void)
{
	if (g_st.gl) {
		bust_gl_set_effect(g_st.gl, NULL, NULL, 0);
		bust_gl_set_screen_effect(g_st.gl, NULL, NULL, 0);
	}
#ifdef BUST_VULKAN
	if (g_st.vk) {
		bust_vk_set_effect(g_st.vk, NULL, NULL, 0);
		bust_vk_set_screen_effect(g_st.vk, NULL, NULL, 0);
	}
#endif
	scene_outline(g_bench->r, false);
}

static void shader_test_open(app *const a)
{
	st_free();
	memset(&g_st, 0, sizeof g_st);
	g_st.w = bust_gfx_pixel_width(a->r);
	g_st.h = bust_gfx_pixel_height(a->r);
	g_st.t0 = bust_platform_ticks();
	bust_shader_test_open(&a->stest);
	a->opage.covered = true;
	if (g_st.w < 16 || g_st.h < 16 || !bust_shaders_testable()) {
		bust_shader_test_fail(&a->stest);
	}
}

/* The test's next step, after the menus' frame: one a pass, so the screen moves on between them. */
static void shader_test_step(app *const a)
{
	bust_shader_test *const t = &a->stest;
	if (!t->open || t->stage == BUST_STEST_DONE || t->stage == BUST_STEST_FAILED) {
		return;
	}
	char err[600] = "";
	bool ok = true;
	if (t->stop) {
		st_free();
		bust_shader_test_close(t);
		a->opage.covered = false;
		return;
	}
	int stage = t->stage;
	switch (g_st.step) {
	case ST_SHOW:
		g_st.step = ++g_st.sub >= ST_SHOW_PASSES ? ST_LOAD : ST_SHOW;
		g_st.sub = g_st.step == ST_LOAD ? 0 : g_st.sub;
		break;
	case ST_LOAD:
		ok = bench_open(a, g_st.w, g_st.h, 0);
		g_st.units++;
		g_st.step = ST_TICKS;
		break;
	case ST_TICKS:
		bench_tick(ST_TICK_STEP);
		g_st.ticks += ST_TICK_STEP;
		g_st.units++;
		g_st.step = g_st.ticks >= BENCH_TICKS ? ST_DEVICE : ST_TICKS;
		break;
	case ST_DEVICE:
		ok = st_device(a, err, sizeof err);
		g_st.units++;
		g_st.step = ST_BASE;
		stage = BUST_STEST_WITHOUT;
		break;
	case ST_BASE:
		if (st_time(&g_st.base_ms)) {
			g_st.step = ST_COMPILE;
			stage = BUST_STEST_COMPILING;
		}
		break;
	case ST_COMPILE:   /* the game's builds first (made on their thread, kept on disk): the test's back end reads them */
		if (bust_shaders_busy()) {
			break;
		}
		ok = bust_shaders_apply_to(g_st.gl, g_st.vk, err, sizeof err);
		scene_outline(g_bench->r, ok);
		g_st.units++;
		g_st.step = ST_WITH;
		stage = BUST_STEST_WITH;
		break;
	case ST_WITH:
		if (st_time(&g_st.fx_ms)) {
			st_effects_off();
			g_st.step = ST_AGAIN;
			stage = BUST_STEST_WITHOUT;
		}
		break;
	case ST_AGAIN: {
		f32 again = 0.0f;
		if (st_time(&again)) {
			g_st.base_ms = again < g_st.base_ms ? again : g_st.base_ms;
			g_st.step = ST_END;
		}
		break;
	}
	default:
		break;
	}
	if (!ok) {
		st_free();
		bust_warnf("shader test: not measured%s%s\n", err[0] ? ": " : "", err);
		bust_shader_test_fail(t);
		return;
	}
	if (g_st.step != ST_END) {
		bust_shader_test_progress(t, stage, g_st.units * 1000 / ST_UNITS);
		return;
	}
	st_free();
	bust_shader_cost const c = { g_st.base_ms, g_st.fx_ms };
	int const fps = (int)(1000.0f / c.fx_ms + 0.5f), fps0 = (int)(1000.0f / c.base_ms + 0.5f);
	bust_infof("shader test: a battle frame at %d x %d takes %.3f ms without shaders and %.3f ms with them (%d and %d frames a second; %u ms)\n",
		g_st.w, g_st.h, (double)c.base_ms, (double)c.fx_ms, fps0, fps, (unsigned)(bust_platform_ticks() - g_st.t0));
	bust_shader_test_result(t, fps, fps0, bust_bench_shader_slow(&c));
}

#ifdef BUST_VULKAN
/* Measures the benchmarks' battle frame at w x h under OpenGL and under Vulkan, each on a back end of its own beside the
 * game's window. False, nothing measured, where the system gives no second OpenGL context or has no Vulkan loader (there
 * is nothing to compare); a time of 0 and no name for a back end that did not start on what it was given. */
static bool bench_measure(app *a, int w, int h, bust_bench_result *const res)
{
	if (!bust_platform_side_gl_open(&a->plat)) {
		return false;
	}
	bust_platform_side_gl_close(&a->plat);
	void *gipa = bust_platform_side_vk_open();
	if (!gipa) {
		return false;
	}
	if (!bench_open(a, w, h, BENCH_TICKS)) {
		bust_platform_side_vk_close(); return false;
	}
	char err[256] = "";
	if (bust_platform_side_gl_open(&a->plat)) {
		bust_gl *gl = bust_gl_create(bust_platform_gl_getproc, w, h, err, sizeof err);
		if (gl) {
			bench_gl_name(res->gl_name, sizeof res->gl_name, gl);
			bust_gfx_attach_gl(g_bench->r, gl);
			res->gl_ms = bench_time();
			bust_gfx_attach_gl(g_bench->r, NULL);
			bust_gl_destroy(gl);
		}
		bust_platform_side_gl_close(&a->plat);
	}
	bust_vk *vk = bust_vk_create((bust_vk_getproc)gipa, NULL, 0, w, h, err, sizeof err);
	if (vk) {
		bench_vk_name(res->vk_name, sizeof res->vk_name, vk);
		bust_gfx_attach_vk(g_bench->r, vk);
		res->vk_ms = bench_time();
		bust_gfx_attach_vk(g_bench->r, NULL);
		bust_vk_destroy(vk);
	}
	bust_platform_side_vk_close();
	bench_close();
	return true;
}

/* After the window opened: the renderer ENHANCED draws with on this machine, from the benchmark's file when it holds
 * for this run's renderer, display mode and build, else measured now (a fraction of a second, once) and written
 * there. A plain run whose graphics type is ENHANCED measures (another type has no use for the answer: it is measured
 * at the first start under ENHANCED); a capture, a script, a run with a renderer forced or without a window does not
 * (BUST_RENDERER_BENCH=1 measures whatever the run and whatever the file says, =0 neither reads nor measures). */
static void renderer_benchmark(app *a)
{
	char const *const e = getenv("BUST_RENDERER_BENCH"), *const drv = getenv("SDL_VIDEODRIVER"), *const env_renderer = getenv("BUST_RENDERER");
	bool const force = e && *e && *e != '0', forced_renderer = (env_renderer && *env_renderer) || a->gl_arg;
	if (a->headless || (e && *e == '0')) {
		return;
	}
	bust_gl const *const gl = bust_gfx_gl(a->r);
	bust_vk const *const vk = bust_gfx_vk(a->r);
	if (!gl && !vk) {
		return;   /* no GPU renderer runs here */
	}
	char name[256], mode[160], path[BUST_SLOT_DIR_MAX + 32];
	if (vk) {
		bench_vk_name(name, sizeof name, vk);
	} else {
		bench_gl_name(name, sizeof name, gl);
	}
	int ww = 0, wh = 0;
	bust_settings_window_size(a->settings, &ww, &wh);
	/* the frame ENHANCED draws in this window: the window's own size (RENDER RESOLUTION MATCH) */
	bool const enhanced = bust_settings_preset(a->settings) == BUST_PRESET_ENHANCED;
	int const w = enhanced ? bust_gfx_pixel_width(a->r) : ww, h = enhanced ? bust_gfx_pixel_height(a->r) : wh;
	bust_bench_mode(mode, sizeof mode, w, h, bust_settings_render_hz(a->settings));
	size_t const dl = strlen(a->slot_dir);
	snprintf(path, sizeof path, "%s%s%s", a->slot_dir, dl && a->slot_dir[dl - 1] != '/' ? "/" : "", BUST_BENCH_FILE);
	bust_bench_result res;
	bool const have = bust_bench_load(path, &res) && bust_bench_holds(&res, vk != NULL, name, mode);
	if (!have || force) {
		bool const plain = enhanced && !a->shot && !a->frames && !(a->auto_path && *a->auto_path) && !forced_renderer
			&& !(drv && (!strcmp(drv, "offscreen") || !strcmp(drv, "dummy")));
		if ((!plain && !force) || w < 64 || h < 64) {
			return;
		}
		memset(&res, 0, sizeof res);
		snprintf(res.mode, sizeof res.mode, "%s", mode);
		u32 const t0 = bust_platform_ticks();
		if (!bench_measure(a, w, h, &res)) {
			return;
		}
		/* one that did not start decides nothing: the running renderer stands */
		res.renderer = res.gl_ms > 0.0f && res.vk_ms > 0.0f ? bust_bench_pick(res.gl_ms, res.vk_ms) : vk ? BUST_RENDERER_VULKAN : BUST_RENDERER_GL;
		bust_infof("renderer benchmark: a battle frame at %d x %d takes %.3f ms under OpenGL and %.3f ms under Vulkan: ENHANCED draws with %s (measured in %u ms, kept in %s)\n",
			w, h, (double)res.gl_ms, (double)res.vk_ms, res.renderer == BUST_RENDERER_VULKAN ? "Vulkan" : "OpenGL", (unsigned)(bust_platform_ticks() - t0), path);
		if (!bust_bench_save(path, &res)) {
			bust_warnf("renderer benchmark: %s could not be written\n", path);
		}
	}
	/* ENHANCED's renderer from now on; an ENHANCED run switches at its first pass (switch_renderer), but not one whose
	 * renderer was forced for the run */
	bust_settings_set_enhanced_renderer(forced_renderer ? NULL : a->settings, res.renderer);
}
#endif

/* The window, the controllers, the sound and the screens' state. */
static int boot_window(app *a)
{
	music_battle = &a->battle;   /* the round song's hold reads it (start_round_music) */
	if (bust_platform_mobile()) {
		bust_platform_set_orientation(bust_settings_orientation(a->settings) == BUST_ORIENT_PORTRAIT);
	}
	int rc = open_window(a);
#ifdef BUST_VULKAN
	if (rc < 0) {
		renderer_benchmark(a);
	}
#endif
	if (rc < 0) {
		rc = open_pads_and_movies(a);
	}
	if (rc < 0) {
		rc = open_sound(a);
	}
	if (rc < 0) {
		rc = init_modes(a);
	}
	if (rc < 0) {
		bust_save_mark_ready(a->r, a->assets);
		bust_assets_drop_files(a->assets);   /* the executable, read by the boot's loads: the next load's to read again */
		rc = boot_direct_modes(a);
	}
	return rc;
}

enum { LOOP_RUN, LOOP_SKIP, LOOP_QUIT };

/* The phone as the controller (EXTEND): its buttons grown toward a game pad's size, a d-pad of about 28 mm, never smaller
 * than the overlay's own and at most what fits the 256-line frame (the d-pad and its margins). The frame fills the
 * screen's height. */
static f32 controller_scale(bust_platform const *plat)
{
	int wmm = 0, hmm = 0;
	if (!bust_platform_screen_size(plat, &wmm, &hmm) || hmm <= 0) {
		return 1.0f;
	}
	f32 const mm_per_unit = (f32)hmm / 10.0f / 256.0f;
	int const dpad = bust_lay_i("touch.dpad", 0), edge = bust_lay_i("touch.edge", 0);
	if (dpad <= 0) {
		return 1.0f;
	}
	f32 s = 28.0f / ((f32)dpad * mm_per_unit);
	f32 const fit = (f32)(256 - 2 * edge) / (f32)(dpad + 2 * edge);
	if (s > fit) {
		s = fit;
	}
	return s < 1.0f ? 1.0f : s;
}

/* The window in the background (frozen or muted), the outputs, the gains and the rates. */
static void pace_console(app *a);
static bool round_up(app const *a);

/* The pictures a second a pass is drawn at: FRAME RATE, and while a round is up the round's own rate, which a processor
 * clock under the one a round needs lowers (settings.h bust_settings_round_hz). */
static int pass_hz(app const *a)
{
	return round_up(a) ? bust_settings_round_hz(a->settings) : bust_settings_render_hz(a->settings);
}

static int pace_background(app *a)
{
	bust_battle_set_alt_song(bust_settings_alt_song(a->settings));   /* read when a round begins */
	bust_platform_set_mono(&a->plat, bust_settings_mono(a->settings) != 0);
	/* SYSTEM > BACKGROUND: without ACTIVE IN BACKGROUND the whole loop freezes while the window is unfocused or
	 * minimised (the audio paused, the input read every 50 ms) and the frame clock starts over on the return, so no
	 * catch-up frames; with it, MUTE IN BACKGROUND silences the game there */
	{
		static bool bg_frozen;
		/* frozen until an event is waiting: the pass then runs, its present reads it (a focus change, a click, quit) */
		if (!a->headless && a->plat.background && !bust_settings_bg_active(a->settings) && !a->shot && !bust_platform_input_pending(&a->plat)) {
			if (!bg_frozen) {
				bg_frozen = true; bust_platform_set_audio_paused(&a->plat, true);
			}
			bust_platform_drop_motion(&a->plat);
			pace_console(a);   /* the control socket answers while frozen (a tunnelled console on an unfocused window) */
			bust_platform_delay(50);
			return LOOP_SKIP;
		}
		if (bg_frozen) {
			bg_frozen = false;
			if (!a->paused) {
				bust_platform_set_audio_paused(&a->plat, false);
			}
			bust_platform_reset_clock();
		}
	}
	if (!a->headless && bust_platform_mobile() && a->plat.drawable_w > 0 && a->plat.drawable_h > 0) {
		/* a phone turned (its window's shape flipped): the screen's sides again, once a turn */
		static int upright = -1;
		int const now = a->plat.drawable_h > a->plat.drawable_w;
		if (upright >= 0 && now != upright) {
			a->plat.displays_changed = true;
		}
		upright = now;
	}
	if (!a->headless && a->plat.displays_changed) {   /* an output plugged in or out: its modes, and where the picture goes */
		a->plat.displays_changed = false;
		give_display_modes(&a->plat, a->settings);
		apply_window(&a->plat, a->settings);
	}
	if (!a->headless && bust_platform_mobile()) {
		/* DISPLAY OUT: EXTEND follows the setting and the external display (GL only), at OUTPUT RESOLUTION's mode */
		int ow = 0, oh = 0;
		bust_settings_output_res(a->settings, &ow, &oh);
		bust_platform_set_extend(&a->plat, bust_gfx_gl(a->r) && bust_settings_extend(a->settings), ow, oh);
		bool const ext = bust_gfx_gl(a->r) && bust_platform_extended(&a->plat, NULL, NULL);
		if (ext != g_extend) {
			g_extend = ext;
			bust_touch_overlay_set_controller(ext, controller_scale(&a->plat));
		}
	}
	{
		bool const hush = !a->headless && a->plat.background && bust_settings_bg_mute(a->settings);
		int const skip_fade = a->battle.running ? bust_battle_skip_fade(&a->battle) : 0;   /* a skipped finale's fade-out */
		bust_platform_set_gains(&a->plat, g_con.mute_music || a->calib.open ? 0 : bust_settings_music_volume(a->settings) * (255 - skip_fade) / 255,
			g_con.mute_sfx ? 0 : bust_settings_sfx_volume(a->settings) * (255 - skip_fade) / 255);   /* the console's audio mutes */
		bust_platform_set_hush(&a->plat, hush);
		bust_platform_set_bluetooth_delay(&a->plat, bust_settings_bt_delay(a->settings));
		/* a Bluetooth output: the dancers' own sounds sent ahead by what it takes (ARCHITECTURE.md "The heard clock") */
		a->setup.sound_lead = a->headless || a->shot || !bust_platform_bluetooth(&a->plat) ? 0
			: (int)lround(bust_platform_sound_lag(&a->plat) * BUST_TICKS_PER_SECOND);
		static int bt_was = -1;
		int const bt = bust_platform_bluetooth(&a->plat);
		if (bt != bt_was) {   /* a headset came or went: the SOUND page's CALIBRATE follows */
			bt_was = bt;
			bust_menu_set_bluetooth(bust_platform_tells_bluetooth(), bt);
			bust_option_page_refresh(&a->opage);
		}
	}
	/* The game runs at the PAL frame rate, and the battle's beat
	 * clock counts those frames. */
	/* the settings screen's choices, live */
	if (a->plat.vsync != (bust_settings_vsync(a->settings) ? 1 : 0)) {
		bust_platform_set_vsync(&a->plat, bust_settings_vsync(a->settings) ? 1 : 0);
	}
	if (bust_platform_render_rate(&a->plat) != pass_hz(a)) {   /* Android asks the window anew at each call */
		bust_platform_set_render_rate(&a->plat, pass_hz(a));
	}
	clock_follow(a);
	/* a slowed round is drawn at its own rate, not the game's */
	bust_platform_lock_to_game_rate(&a->plat, bust_settings_lock_rate(a->settings) && !(round_up(a) && bust_settings_round_slowed(a->settings)));
	return LOOP_RUN;
}

static void console_battle(app *a);

/* The debug console's commands and its pause / step requests. */
static void pace_console(app *a)
{
	bust_debugd_beat("loop");
	g_con.battle = &a->battle;
	g_con.in_battle = !a->fe_active && !round_pending && !loading_page.active;   /* a round behind its loading page is not built yet */
	g_con.stage_tier = stage_tier;
	g_con.mods = a->progress ? &a->progress->mods : NULL;
	g_con.settings = a->settings;
	g_con.lua = bust_content_runtime() ? bust_script_state(bust_content_runtime()) : NULL;
	bust_debugd_poll(g_con.lua, console_cmd, NULL);
	if (g_con.want_pause >= 0) {
		if (!a->fe_active || !g_con.want_pause) {
			a->paused = g_con.want_pause == 1;
		}
		g_con.want_pause = -1;
	}
	if (g_con.want_step > 0) {
		if (!a->fe_active) {
			a->paused = false; a->frozen = false; a->dbg_step = g_con.want_step;
		}
		g_con.want_step = 0;
	}
	if (g_con.want_battle.on) {
		console_battle(a);
	}
	{   /* the error line follows its setting when that changes (EXTRA > DEBUG); F8 moves it in between */
		bool const base = bust_error_line_on(a->settings);
		if (base != g_errline.base) {
			g_errline.on = g_errline.base = base;
		}
	}
	if (!bust_debug_tools_on(a->settings) && (a->dbg_auto || a->dbg_freecam || a->dbg_tier >= 0)) {   /* switched off: their state goes */
		a->dbg_auto = false; a->dbg_freecam = false; a->dbg_tier = -1;
	}
	bool shared = false;   /* a copy made for the install (a share on Android): deleted after it */
#if defined(__ANDROID__)
	if (!a->plat.dropped[0]) {
		shared = bust_android_take_shared(a->plat.dropped, sizeof a->plat.dropped);
	}
#endif
#if defined(__ANDROID__)
	if (!a->net_link[0]) {
		bust_android_take_link(a->net_link, sizeof a->net_link);
	}
#endif
	if (!strncasecmp(a->plat.dropped, "opengroove://", 13)) {   /* a URL the system opened with the app (iOS) */
		snprintf(a->net_link, sizeof a->net_link, "%.127s", a->plat.dropped);
		a->plat.dropped[0] = 0;
	}
	if (a->net_link[0] && a->fe_active && !bust_netplay_live(&a->np)) {   /* a friend link: NETWORK opened on it */
		if (!a->np.open) {
			net_identity(a);
			bust_netplay_open(&a->np);
		}
		bust_netplay_link(&a->np, a->net_link);
		a->net_link[0] = 0;
	}
	if (a->plat.dropped[0]) {   /* a mod dropped on the window, or shared to the app: installed into the mods' place */
		char name[128] = "", err[400] = "";
		if (bust_mod_install(a->plat.dropped, bust_modfiles_root(), name, sizeof name, err, sizeof err)) {
			bust_infof("mods: installed %s into %s\n", name, bust_modfiles_root());
			g_con.want_mods = true;
			notice_set("MOD INSTALLED", name, a->fe_active ? NULL : "IT LOADS AFTER THIS ROUND");
		} else {
			bust_errorf("mods: %s\n", err);
			notice_set("NOT INSTALLED", "THE FILE IS NOT A MOD", "(A FOLDER OR A .ZIP WITH A MOD.BDAT)");
		}
		if (shared) {
			remove(a->plat.dropped);
		}
		a->plat.dropped[0] = 0;
	}
	if (g_con.want_mods && a->fe_active && (a->fe.screen == BUST_FE_TITLE || a->fe.screen == BUST_FE_MENU)) {
		/* the mods read again, on a screen that holds none of their content */
		g_con.want_mods = false;
		bust_modsettings_save();
		bust_modsettings_reset();
		bust_style_reset();
		bust_menu_files_reset();
		bust_modfiles_reset();
		if (!bust_content_reload(a->assets)) {
			bust_errorf("mods: the content did not load again\n");
		}
		bust_modfiles_install();
		content_slots(a);
	}
	if (g_con.want_end) {
		if (!a->fe_active) {
			bust_battle_force_end(&a->battle, g_con.want_end != 2);
			if (a->ra_kind && !a->ra_unfair) {
				cheevos_mark(a, "THE CONSOLE ENDED THE ROUND");
			}
			a->ra_unfair = true;
			if (g_con.want_end == 3) {
				a->battle.ctx.ps[a->battle.human].level = 6;
			}
		}
		g_con.want_end = 0;
	}
}

/* The autoplay's level words and F6's cycle (LOW, GOOD, BEST). */
static char const *auto_level_name(int l) { return l == BUST_AUTO_LOW ? "LOW " : l == BUST_AUTO_GOOD ? "GOOD " : "BEST "; }
static int auto_level_next(int l)
{
	l = l >= BUST_AUTO_BEST ? BUST_AUTO_LOW : l + 1;
	printf("debug: autoplay level %s\n", auto_level_name(l));
	return l;
}

/* Shows a still picture made here (the freeze's, the console over it) through whichever renderer has the window: the GPU
 * back ends take it into their colour target and present that, the software one shows the pixels. */
static void present_still(app *const a, u32 const *const px, int w, int h)
{
	bust_gl *const gl = bust_gfx_gl(a->r);
#ifdef BUST_VULKAN
	if (bust_gfx_vk(a->r)) {
		bust_vk_upload_frame(bust_gfx_vk(a->r), px, w, h);
		bust_platform_present_vk(&a->plat, bust_gfx_vk(a->r));
		return;
	}
#endif
	if (gl) {
		bust_gl_upload_frame(gl, px, w, h); bust_platform_present_gl(&a->plat, gl);
	} else {
		present_pixels(&a->plat, px, w, h);
	}
}

/* The debug freeze (P): nothing of the game runs, the audio device stops, the last picture stays with the debug layer drawn over it once; the wall-clock frames that pass are dropped. */
static void loop_settings(app *a, int elapsed);
static bool menus_up(app *a);
static void battle_picture(app *a, bool in_pause, bool held);
static bust_pause *prompt_up(app *a);
static void tutorial_solo(app *a);
static void start_tutorial(app *a);

/* The free camera switched on or off (F7 in play or in the freeze, the console's `freecam`; one place for all): on, it starts
 * where the camera is and keeps that placement; off, the camera goes back to it (in the freeze too, where nothing places
 * it again; in play the director, which ran on under it, places it from the next pass). True when it switched. */
static bool freecam_switch(app *const a)
{
	if (a->dbg_freecam == a->dbg_freecam_was) {
		return false;
	}
	a->dbg_freecam_was = a->dbg_freecam;
	if (a->dbg_freecam) {
		a->fc.before = a->setup.placement;
		freecam_from(&a->fc, &a->setup);
	} else {
		a->setup.placement = a->fc.before;
		bust_camera_build(&a->scene.cam, &a->scene.camera, &a->setup.placement);
	}
	printf("debug: free camera %s\n", a->dbg_freecam ? "on" : "off");
	return true;
}

/* Mouse look while the free camera is on, a menu or a prompt up or not (the mouse is the camera's, its buttons too:
 * platform/sdl.c): not under the console (typed into), nor without a window. Set once a pass, by the loop and the freeze
 * alike (set off by one and on by the other, relative mode went off and on each pass and its motion was lost). */
static void freecam_mouse_look(app *const a)
{
	bust_platform_set_mouse_look(&a->plat, a->dbg_freecam && !a->headless && !g_con.open && !a->plat.unfocused);
}


/* REALLY QUIT? or the round end's prompt: the prompts in the menus' font, over which the screen's own words and the sound
 * of what is under them stop. */
static bool menus_prompt_up(app const *const a)
{
	return a->quit_dlg.active || a->end_dlg.active || a->import_dlg.active;
}

/* The title or the top menu, no screen over it: where BACK has nowhere to go back to. */
static bool fe_at_root(app const *const a)
{
	return a->fe_active && !port_screen(a) &&
		(a->fe.screen == BUST_FE_TITLE || (a->fe.screen == BUST_FE_MENU && a->fe.menu_depth == 0));
}

/* The prompt a Free Play round ends on: the Tutorial's own (RESTART TUTORIAL / QUIT) on a Tutorial round. */
static bust_pause *round_end_prompt(app *const a) { return a->battle.tutorial ? &a->tut_prompt : &a->free_prompt; }

/* The prompt the menus' help box describes, if up: Free Play's end prompt, else the pause when `pause` says it is shown. */
static bust_pause *help_prompt(app *const a, bool const pause)
{
	return a->free_state == 2 ? round_end_prompt(a) : pause ? &a->pause : NULL;
}

/* The bindings in use: the save slot's, else the settings'. */
static bust_input_map const *keys_map(app const *const a)
{
	return a->slot ? &a->slot->input : bust_settings_input_map(a->settings);
}

/* This read's debug keys: the keys pressed less those an action is bound to (a bound key is the action's), none without
 * the debug tools (a release build, or EXTRA > DEBUG off). */
static void debug_keys(app const *const a, u8 *const out)
{
	memset(out, 0, sizeof a->plat.keys_pressed);
	if (!bust_debug_tools_on(a->settings)) {
		return;
	}
	bool pressed = false;
	for (size_t i = 0; i < sizeof a->plat.keys_pressed; i++) {
		pressed = pressed || a->plat.keys_pressed[i] != 0;
	}
	if (!pressed) {   /* most reads: no key's binding is looked up */
		return;
	}
	memcpy(out, a->plat.keys_pressed, sizeof a->plat.keys_pressed);
	bust_input_map const *const map = keys_map(a);
	for (int k = 0; k < BUST_KEY_COUNT; k++) {
		if (bust_input_map_bound(map, k)) {
			bust_key_set(out, k, false);
		}
	}
}

/* A round's debug keys, in play and in the freeze alike: F5 autoplay, F6 its tier, F7 the free camera (switched by
 * freecam_switch). True when F5 or F6 changed something. */
static bool debug_round_keys(app *const a, u8 const *const keys)
{
	bool changed = false;
	if (bust_key_on(keys, BUST_KEY_HID(62))) {
		a->dbg_auto = !a->dbg_auto; printf("debug: autoplay %s\n", a->dbg_auto ? "on" : "off"); changed = true;
	}
	if (bust_key_on(keys, BUST_KEY_HID(63))) {
		a->dbg_auto_level = auto_level_next(a->dbg_auto_level); changed = true;
	}
	if (bust_key_on(keys, BUST_KEY_HID(64))) {
		a->dbg_freecam = !a->dbg_freecam;
	}
	return changed;
}

/* The console's box is laid out on the window's pixels (the screen layer: g_con_screen) or the picture's (a composed
 * still): its text's font, the display's density on the window, and whether a touch keyboard takes the space's foot. */
static void console_space(app *const a, bool const screen, int const w, int const h)
{
	g_con_screen = screen;
	if (screen) {
		g_con_w = w; g_con_h = h;
	}
	g_con.font = bust_font_text_face(BUST_TF_JAPANESE);   /* DotGothic16: the fixed-pitch face among the engine's */
	g_con.density = screen ? bust_platform_display_scale(&a->plat) : 0.0f;
	g_con.keyboard_below = a->plat.touch_first;
	g_con.keep_top = 0;
	if (screen && g_dbg_touch && g_touch.h > 0) {   /* the debug buttons are drawn over the box: it stays below their row */
		int q[BUST_TOUCH_DEBUG_BUTTONS][4];
		bust_touch_debug_rects(g_touch.w, g_touch.h, q);
		for (int k = 0; k < BUST_TOUCH_DEBUG_BUTTONS; k++) {
			int const foot = q[k][2] ? ((q[k][1] + q[k][3]) * h + g_touch.h - 1) / g_touch.h : 0;
			g_con.keep_top = foot > g_con.keep_top ? foot : g_con.keep_top;
		}
	}
}

/* The open console's input, in the freeze and over the running game alike: the typed text, the editing keys in their
 * order, Enter, the system's clipboard (Ctrl-C / Ctrl-X out, Ctrl-V in) and the mouse, in the space the box is laid out
 * on. A click or a wheel notch the box takes is not the game's. */
static void console_edit(app *const a)
{
	bust_console *const c = &g_con;
	bust_console_type(c, a->plat.text);
	for (int i = 0; i < a->plat.edit_key_count; i++) {
		bust_console_edit(c, a->plat.edit_keys[i]);
	}
	if (bust_key_on(a->plat.keys_pressed, '\r')) {
		bust_console_edit(c, BUST_EDIT_ENTER);
	}
	if (c->want_paste) {
		char text[BUST_CONSOLE_LINE];
		bust_platform_clipboard_get(text, sizeof text);
		bust_console_type(c, text);
		c->want_paste = false;
	}
	if (c->clip_new) {
		bust_platform_clipboard_set(c->clip);
		c->clip_new = false;
	}
	int const w = g_con_screen ? g_con_w : bust_gfx_pixel_width(a->r), h = g_con_screen ? g_con_h : bust_gfx_pixel_height(a->r);
	int const x = g_con_screen ? a->plat.mouse_out_x : a->plat.mouse_x, y = g_con_screen ? a->plat.mouse_out_y : a->plat.mouse_y;
	if (bust_console_mouse(c, w, h, x, y, a->plat.mouse_pressed & BUST_MOUSE_LEFT, a->plat.mouse_held & BUST_MOUSE_LEFT,
			a->plat.mouse_released & BUST_MOUSE_LEFT, a->plat.mouse_wheel)) {
		a->plat.mouse_pressed = a->plat.mouse_released = a->plat.mouse_held = 0;
		a->plat.mouse_wheel = 0;
		a->plat.mouse_in = false;
	}
}

/* The freeze's and the console's pictures (the clean frame, the one with the debug layer, the console composed over one)
 * at `n` pixels, made again when the frame's size changed. */
static void dbg_pictures(app *a, size_t const n)
{
	if (n == a->dbg_px) {
		return;
	}
	bust_free(a->dbg_clean); bust_free(a->dbg_info); bust_free(a->con_px);
	a->dbg_clean = bust_alloc(n * 4); a->dbg_info = bust_alloc(n * 4); a->con_px = bust_alloc(n * 4); a->dbg_px = n;
}

/* The freeze is over: its pictures go, and what the renderer kept of their read-back and upload (three pictures of the
 * frame's size here, a fourth and two buffers of the GPU's there, otherwise held to the program's end). */
static void dbg_pictures_free(app *a)
{
	if (!a->dbg_px) {
		return;
	}
	bust_free(a->dbg_clean); bust_free(a->dbg_info); bust_free(a->con_px);
	a->dbg_clean = a->dbg_info = a->con_px = NULL;
	a->dbg_px = 0;
	bust_gfx_release_readback(a->r);
}

static int debug_freeze(app *a)
{
	/* the free camera still moves in the freeze: the frozen scene is drawn again from the new eye (no game
	 * state steps; the HUD is left out of the free camera's view, kept for a setting's or a debug key's redraw) */
	/* the debug keys work in the freeze too (F5 autoplay, F6 tier, F7 the free camera; H the layer): it sits over the game
	 * and its pause, not over the debug tools */
	bool rerender = false;
	/* Drawn again, not a still (a person's battle freeze on a GPU renderer): each picture is the frozen state drawn again and
	 * presented, the console on the screen layer by end_frame as when it is live (one box, one code path), and the
	 * free camera moves at the display's rate with no read-back a step. The stills (read back once: the software renderer,
	 * the front end, an automation's shots, which compare them) stay for the rest, the console composed over them as the
	 * live console is on the software renderer. */
	bool const direct = !a->fe_active && !bust_auto_active() && !a->headless && bust_gfx_screen_layer(a->r)
		&& a->plat.out_w > 0 && a->plat.out_h > 0;
	console_space(a, direct, a->plat.out_w, a->plat.out_h);
	bool draw_now = false;   /* direct: the picture is drawn and presented this pass */
	if (a->frozen && !g_con.open && !a->fe_active) {
		u8 dkeys[sizeof a->plat.keys_pressed];
		debug_keys(a, dkeys);
		rerender = debug_round_keys(a, dkeys);
	}
	if (!a->fe_active && freecam_switch(a)) {
		rerender = true;   /* F7 here, or the console's `freecam` */
	}
	/* the renderer or the frame's size changed under the freeze (a setting from the console): the scene drawn again by what
	 * now draws it, and the still picture taken again (read with the old width it would show as streaks) */
	if (a->frozen && a->dbg_retake) {
		rerender = true;
		if (a->fe_active) {
			a->frozen = false;
		}
	}
	{   /* the console's view switches (hud, light, shadows, fog, stage, dancers) show at once, not at the next game frame */
		static u32 view_seen;
		u32 const view = (u32)g_con.hide_hud | (u32)g_con.no_light << 1 | (u32)g_con.no_shadow << 2 | (u32)g_con.no_fog << 3
			| (u32)g_con.hide_stage << 4 | (u32)g_con.hide_dancer[0] << 5 | (u32)g_con.hide_dancer[1] << 6;
		if (view != view_seen) {
			view_seen = view;
			if (a->frozen) {
				loop_settings(a, 0); rerender = true;
			}
		}   /* the scene takes them there */
	}
	a->dbg_retake = false;
	freecam_mouse_look(a);
	bool const cam_moved = a->frozen && !a->fe_active && a->dbg_freecam && freecam_step(&a->plat, 1, &a->fc, &a->setup, &a->scene);
	if (direct && (cam_moved || rerender)) {
		draw_now = true;
	} else if (a->frozen && !a->fe_active && (cam_moved || rerender)) {
		battle_picture(a, a->pause.active || a->prac_state == 3, false);   /* as the battle's pass draws it */
		a->frozen = false;
	}
	static int dbg_redraw;   /* passes until the still picture is presented again (a newly frozen or changed one: now) */
	static u32 con_serial;   /* the console's change count at its last present */
	int const pw = bust_gfx_pixel_width(a->r), ph = bust_gfx_pixel_height(a->r);
	/* the console's key (the key under Esc, a script's `) opens or closes the box; Esc closes it */
	bool const con_key = a->plat.console_key || bust_key_on(a->plat.keys_pressed, '`') || g_con.want_close;   /* or its box's x */
	g_con.want_close = false;
	if (!a->frozen && direct) {
		a->frozen = true;
		dbg_redraw = 0;
		bust_platform_set_audio_paused(&a->plat, true);
	} else if (!a->frozen) {
		a->frozen = true;
		dbg_redraw = 0;
		bust_platform_set_audio_paused(&a->plat, true);
		/* one freeze for both layers (F9 then the console would be black under GL, the clean picture
		 * never read back): the picture without and with the debug layer are kept (GL reads them back), and what shows is
		 * chosen from them: the debug layer while F9's freeze is up and H has not hidden it, the console over that */
		size_t const n = (size_t)pw * (size_t)ph;
		dbg_pictures(a, n);
		if (a->dbg_clean) {
			memcpy(a->dbg_clean, bust_gfx_pixels(a->r), n * 4);
		}
		bust_debug_layer_draw(a->r, &a->battle, &a->setup, !a->fe_active, (int)a->fe.screen, a->frame);
		if (a->dbg_info) {
			memcpy(a->dbg_info, bust_gfx_pixels(a->r), n * 4);
		}
	}
	bool const con_toggled = con_key || (g_con.open && bust_key_on(a->plat.keys_pressed, 27));
	if (con_toggled) {
		dbg_redraw = 0;
		if (!g_con.open && !bust_key_on(a->plat.keys_pressed, 27)) {
			g_con.open = true; g_con.scroll = 0;
		} else if (g_con.open) {
			g_con.open = false;
			if (a->con_resume) {
				a->con_resume = false; a->paused = false;
			}   /* F9's freeze is not up: the game runs again */
		}
	}
	bool const typing = g_con.open;
	/* F9 with the console open: under the live console (a person's) it ends F9's freeze, the console staying open over the
	 * running game; else the debug layer's freeze comes up under the console or goes (closing the console then resumes) */
	if (typing && !con_toggled && bust_key_on(a->plat.keys_pressed, BUST_DEBUG_KEY_PAUSE) && !bust_input_map_bound(keys_map(a), BUST_DEBUG_KEY_PAUSE)) {
		if (g_con.live && !a->con_resume) {
			a->paused = false;
		} else {
			a->con_resume = !a->con_resume;
		}
		bust_key_set(a->plat.keys_pressed, BUST_DEBUG_KEY_PAUSE, false);   /* spent */
		dbg_redraw = 0;
	}
	if (typing && !con_toggled) {
		console_edit(a);
	}
	if (!typing && bust_key_on(a->plat.keys_pressed, 'h')) {
		a->dbg_hide = !a->dbg_hide; dbg_redraw = 0;
	}
	if (typing) {
		log_pump();   /* the engine's messages while the console is up */
	}
	if (typing && g_con.serial != con_serial) {
		dbg_redraw = 0;   /* typed, run, scrolled, or a socket line came */
	}
	/* the still picture is presented when it changed and twice a second (a window uncovered); between, only the input
	 * is read */
	/* the still picture: with the debug layer while F9's freeze is up and H has not hidden it */
	u32 const *const still = direct ? NULL : !a->con_resume && !a->dbg_hide ? a->dbg_info : a->dbg_clean;
	if (direct && (draw_now || dbg_redraw <= 0)) {
		dbg_redraw = 30;
		con_serial = g_con.serial;
		battle_picture(a, a->pause.active || a->prac_state == 3, false);   /* as the battle's pass draws it; the console on the screen layer */
		if (!a->con_resume && !a->dbg_hide) {
			bust_debug_layer_draw(a->r, &a->battle, &a->setup, true, (int)a->fe.screen, a->frame);
		}
		present_frame(&a->plat, a->r);
	} else if (direct) {
		dbg_redraw--; bust_platform_poll_input(&a->plat);
	} else if (dbg_redraw-- > 0) {
		bust_platform_poll_input(&a->plat);
	} else if (typing && still && a->con_px) {
		dbg_redraw = 30;
		con_serial = g_con.serial;
		memcpy(a->con_px, still, a->dbg_px * 4);
		bust_console_compose(&g_con, a->con_px, pw, ph);
		present_still(a, a->con_px, pw, ph);
	} else if (still) {
		dbg_redraw = 30;
		present_still(a, still, pw, ph);
	} else {
		dbg_redraw = 30; present_frame(&a->plat, a->r);
	}
	if (bust_auto_active()) {
		bust_auto_view av = { .loop = a->frame, .screen = typing ? "console" : "frozen", .battle = a->fe_active ? NULL : &a->battle, .setup = &a->setup };
		bust_auto_input ai;
		bust_auto_step(&av, &ai);
		if (ai.console[0]) {
			auto_console(ai.console);
		}
		auto_touch(a, &ai);
		for (char const *k = ai.keys; *k; k++) {
			bust_key_set(a->plat.keys_pressed, (u8)*k, true);
		}
		{   /* the script's typed text, read by the next pass as the system's */
			size_t n = strlen(a->plat.text), k = strlen(ai.text);
			if (n + k < sizeof a->plat.text) {
				memcpy(a->plat.text + n, ai.text, k + 1);
			}
		}
		if (ai.shot[0]) {   /* the picture presented in the freeze: the console's when it is open */
			u32 const *const px = typing ? a->con_px : still;
			if (px) {
				write_png(ai.shot, px, pw, ph);
			}
#ifdef BUST_VULKAN
			/* BUST_SHOT_SHOWN=FILE under Vulkan: the window's picture as a present draws it now (the still, uploaded) */
			char const *const shown = getenv("BUST_SHOT_SHOWN");
			if (px && shown && *shown && bust_gfx_vk(a->r)) {
				int sw = 0, sh = 0;
				u32 *sp = bust_platform_read_vk(&a->plat, bust_gfx_vk(a->r), &sw, &sh);
				if (sp) {
					write_png(shown, sp, sw, sh); printf("wrote %s (%d x %d)\n", shown, sw, sh); bust_free(sp);
				}
			}
#endif
		}
		if (ai.quit) {
			return LOOP_QUIT;
		}
	}
	if (!typing) {
		debug_touch_keys(a, false, true);   /* FREEZE's tap, as F9 */
		bust_debug_poll(&a->dbg, a->plat.keys_pressed, (int)sizeof(a->plat.keys_pressed) * 8, &a->paused);
	}
	if (g_con.want_pause == 0) {
		a->paused = false; g_con.want_pause = -1;
	}
	/* a step keeps the console open: the frames run under it, then the freeze takes the new picture */
	if (g_con.want_step > 0) {
		a->paused = false; a->frozen = false; a->dbg_step = g_con.want_step; g_con.want_step = 0;
	}
	if (a->restart_on_pack) {   /* GAME DATA's pack chosen and remembered: the program again, on it */
		a->restart_on_pack = false;
		if (a->auto_path) {   /* an automated run ends here: what it starts again on is the remembered pack, its log says which */
			bust_option_page_abandon(&a->opage);
			return LOOP_QUIT;
		}
		if (bust_platform_mobile()) {
			bust_option_page_abandon(&a->opage);
			if (!bust_platform_restart(&a->plat)) {
				return LOOP_QUIT;   /* iOS starts no program: the game closes, the player's next start is on the pack */
			}
		} else if (!BUST_MACHINE_DIALOGS || relaunch(NULL)) {   /* a machine that starts no program: the game closes, as on iOS */
			bust_option_page_abandon(&a->opage);
			return LOOP_QUIT;
		}
	}
	if (a->change_disc) {   /* SYSTEM's CHANGE DISC: the program again on the disc window, this one quits */
		a->change_disc = false;
		if (relaunch("--choose-disc")) {
			bust_option_page_abandon(&a->opage);
			return LOOP_QUIT;
		}
	}
	if (bust_platform_quit(&a->plat)) {
		return LOOP_QUIT;
	}
	if (!a->paused && a->dbg_step > 0) {
		a->frozen = false;
	} else if (!a->paused) {
		if (!g_con.live) {
			g_con.open = false;   /* the live console stays open over the running game */
		}
		a->con_resume = false;
		a->frozen = false;
		bust_platform_set_audio_paused(&a->plat, false);
		dbg_pictures_free(a);
	} else if (!typing && (bust_key_on(a->plat.keys_pressed, 'n') || (bust_key_on(a->plat.keys_down, 'n') && bust_platform_micros() >= a->step_next_us))) {
		/* N: one game frame, then frozen again (the audio stays stopped); held, another after 0.3 s, then every 0.1 s */
		a->step_next_us = bust_platform_micros() + (bust_key_on(a->plat.keys_pressed, 'n') ? 300000u : 100000u);
		a->paused = false;
		a->frozen = false;
		a->dbg_step = 1;
	}
	a->frame++;
	/* the freeze redraws one still picture: at about 60 a second, not as fast as the machine allows (a MAX frame rate
	 * without vsync would keep a core and the GPU busy while frozen); the free camera moving is drawn at the display's rate */
	bust_platform_delay(direct && cam_moved ? 1 : 16);
	return LOOP_SKIP;
	return LOOP_RUN;
}

/* The console's `live`: the box over the running game. Its keys are read here, before the game maps them (the
 * keyboard is the console's while it is open; the pads still reach the game): the console's key or Esc closes it. */
static void console_live_input(app *const a)
{
	if (a->plat.console_key || bust_key_on(a->plat.keys_pressed, '`') || bust_key_on(a->plat.keys_pressed, 27)) {
		g_con.open = false;
	} else {
		console_edit(a);
		if (g_con.want_close) {   /* its box's x */
			g_con.open = false;
		}
	}
	g_con.want_close = false;
	log_pump();
	a->plat.console_key = false;
	/* the keyboard is the console's, but for F9: the debug freeze comes up under the box (input_debug) */
	u8 const f9 = a->plat.keys_pressed[BUST_DEBUG_KEY_PAUSE / 8] & (u8)(1u << (BUST_DEBUG_KEY_PAUSE % 8));
	memset(a->plat.keys_pressed, 0, sizeof a->plat.keys_pressed);
	a->plat.keys_pressed[BUST_DEBUG_KEY_PAUSE / 8] = f9;
	memset(a->plat.keys_down, 0, sizeof a->plat.keys_down);
	a->plat.text[0] = 0;
	a->plat.edit_key_count = 0;
}

/* The live console's present: on a GPU renderer the box is in the frame already (end_frame, the screen layer);
 * the software renderer's picture gets it composed over it. */
static void present_live_console(app *a)
{
	if (g_con_screen) {
		present_frame(&a->plat, a->r); return;
	}
	int const pw = bust_gfx_pixel_width(a->r), ph = bust_gfx_pixel_height(a->r);
	size_t const n = (size_t)pw * (size_t)ph;
	dbg_pictures(a, n);
	u32 const *const px = bust_gfx_pixels(a->r);
	if (!px || !a->con_px) {
		present_frame(&a->plat, a->r); return;
	}
	memcpy(a->con_px, px, n * 4);
	bust_console_compose(&g_con, a->con_px, pw, ph);
	present_still(a, a->con_px, pw, ph);
}

/* The 3D scene is drawn between ticks: a smooth preset (all but PS1 (ORIGINAL)) in a played window, not a capture, a
 * headless run or the debug freeze. */
static bool g_help_moving;   /* the menus' help box is sliding (draw_frontend): every pass draws */

/* The PS1 look's own stepping: a 60 Hz edition's (NTSC-U, the Japanese), whose console drew a battle every second vblank,
 * 30 even pictures a second. On PAL the console's 25 would sit unevenly on a 60 Hz screen: there the PS1 look draws the
 * same 30 even pictures, each at its own moment between the ticks (ps1_second; ARCHITECTURE.md "The frame rate"). A
 * machine of one graphics set keeps that stepping at a FRAME RATE of 30 alone (settings.h bust_settings_console_pace). */

/* A round is up: its scene (scene_drawn) or practice's screens over its stage. */
static bool round_up(app const *a)
{
	return a->battle.running && !a->fe_active && !a->credits_active && !loading_page.active && !a->lang_reload;
}

/* The console's pace this pass: a round's own while one is up, the other screens' otherwise (a round a slow clock draws
 * at 30 has it on a machine of one graphics set while its menus, at FRAME RATE, do not). */
static bool console_pace(app const *a)
{
	return round_up(a) ? bust_settings_console_pace(a->settings) : bust_settings_console_pace_menus(a->settings);
}

static bool ps1_stepped(app const *a)
{
	return console_pace(a) && bust_region_vblank_hz() >= 55.0;
}

static bool scene_between_ticks(app const *a)
{
	/* dbg_refreeze: the pass of the freeze's last step, whose picture the freeze keeps (dbg_step is 0 by then) */
	return !ps1_stepped(a) && !a->headless && !a->shot && !a->paused && a->dbg_step == 0 && !a->dbg_refreeze && g_con.speed == 1;
}

/* A battle's pass the PS1 look holds: on a 60 Hz edition a game frame's second tick (`tick_second`, the console's); on PAL
 * every pass but one in each 30th of a second (2 at 60 Hz) */
static bool ps1_second(app const *a, bool const tick_second)
{
	if (!console_pace(a)) {
		return false;
	}
	int const rate = pass_hz(a);
	if (ps1_stepped(a)) {
		/* a pass of 30 a second runs a game frame's two ticks: each is a picture, whichever tick it ends on (held by
		 * the tick's parity, they would all be held while the passes end on second ticks) */
		return tick_second && (rate == BUST_RENDER_RATE_MAX || rate >= 45);
	}
	u32 const k = rate >= 45 ? (u32)((rate + 15) / 30) : 1u;
	return k > 1 && (a->frame % k) != 0;
}

/* The pass draws a round's 3D scene (battle_frame: a round and its pause, practice's play; the Dance View), the screens
 * that draw it between ticks. */
static bool scene_drawn(app const *a)
{
	return round_up(a) && a->prac_state != 1 && a->prac_state != 3;
}

/* A pass's start: the background freeze, the console, the frame wait and the debug freeze. */
static bool menus_up(app *a);

static void debug_touch(app *a);
static int loop_pace(app *a, int *const elapsed_out)
{
	{
		int go = pace_background(a);
		if (go != LOOP_RUN) {
			return go;
		}
	}
	if (a->fe_active && !a->fe_was) {
		bust_setup_round_out(&a->setup);   /* the menus are not held beside the last round's dancers, stage and files */
	}
	a->fe_was = a->fe_active;
	pace_console(a);
	if (tl_loop_start) {
		u64 const b = bust_platform_micros() - tl_loop_start; tl_busy_us += b;
		if (b > tl_busy_max) {
			tl_busy_max = b;
		}
	}
	bust_chip_pace(g_chip, &a->plat);
	int elapsed = bust_platform_wait_frame(&a->plat);
#ifdef BUST_VULKAN
	if (bust_gfx_vk(a->r)) {
		bust_vk_set_late(bust_gfx_vk(a->r), a->plat.frame_late);
	}
#endif
	/* the system's cursor is hidden over a round and its loading page; a prompt, practice's level select and result and
	 * the Dance View show it (a mouse that plays as a finger keeps it) */
	freecam_mouse_look(a);
	bool const buttons = g_dbg_touch && !bust_platform_mobile();   /* a desktop's debug buttons, for the mouse: never hidden */
	bust_platform_show_cursor(&a->plat, (buttons || ((a->fe_active || a->credits_active || menus_up(a) || a->dview.active || a->plat.touch_sim)
		&& !a->plat.pointer_idle)) && !a->plat.mouse_look);
	/* the lists' noise and animation clock: game frames (50 Hz) whatever the draw rate (the loop count made the noise
	 * jump on every draw, eye-straining at 144 Hz) */
	tl_loop_start = bust_platform_micros();
	/* A --shot-frame run is a capture, not play: one game frame per loop, so frame N is game frame N whatever the
	 * machine's draw rate (from the wall clock, a headless shot's frame 1000 would be about 33 s of game time); the lists'
	 * clock too (the wall clock's would make a capture's list screens differ run to run). */
	if (a->shot && a->shot_frame >= 0) {
		elapsed = 1;   /* the console's speed: N game frames for each of the wall clock's, or one a loop (max); a capture keeps its own */
	} else if (g_con.speed == BUST_SPEED_MAX) {
		elapsed = 1;
	} else if (g_con.speed > 1) {
		elapsed *= g_con.speed;
	}
	ui_ticks += (u32)(elapsed > 0 ? elapsed : 0);
	bust_tpl_set_clock(ui_ticks);
	if (a->end_dlg.active) {
		elapsed = 0;   /* the round end's prompt: the game is frozen under it */
	}
	if (a->dbg_step > 0) {
		elapsed = 1;
		if (--a->dbg_step == 0) {
			a->dbg_refreeze = true;
		}
	}   /* the freeze's step: one game frame */
	else if (a->dbg_refreeze) {   /* frozen again: no game frame, and the time the freeze held is not caught up later */
		a->dbg_refreeze = false;
		a->paused = true;
		elapsed = 0;
		bust_platform_reset_clock();
	}
	/* No game frame passed and no event came: the picture would be the last one again (the state moves only by game
	 * frames), so it is not drawn twice: at 144 Hz two draws in three would be repeats, 74% of the main thread in the
	 * rasteriser; under GL each repeat walks, lights and projects the whole scene again. The
	 * window keeps its last picture. The events are only peeked at: a pass that read them and drew nothing would lose them, as
	 * the input is read after the next present. The menus draw every pass under the smooth types, moving or not (one steady
	 * rate: a rate that rose while something moved and fell back after showed as uneven motion), and on the ticks alone under
	 * the PS1 types, as the console. */
	bool const menus = a->fe_active || a->credits_active || port_screen(a);
	if (!a->headless && !a->shot && !a->paused && elapsed == 0 && !a->plat.any_event && !bust_auto_active() &&
		!(scene_between_ticks(a) && (scene_drawn(a) || menus)) && !g_help_moving &&
		!bust_platform_input_pending(&a->plat)) {
		return LOOP_SKIP;   /* the events stay queued: the next drawn pass's present reads them */
	}
	debug_touch(a);   /* the debug buttons press their keys before the freeze or the pass reads them */
	/* The debug freeze (P): nothing of the game runs, the audio device stops, the last picture stays with the debug
	 * layer drawn over it once; the wall-clock frames that pass are dropped. */
	if (a->paused && !a->headless) {
		/* a setting changed under the freeze is applied now (the loop's own pass for it does not run while frozen), and
		 * the frozen tick drawn again with it */
		if (bust_settings_revision(a->settings) != a->settings_seen) {
			loop_settings(a, 0);
		}
		return debug_freeze(a);
	}
	*elapsed_out = elapsed;
	return LOOP_RUN;
}

/* BUST_TIMING_LOG=1: once a wall-clock second, the game frames advanced, the draws, the battle's tick and the music's position. */
static void timing_log(app *a, int elapsed)
{
	{
		/* BUST_TIMING_LOG=1: once a wall-clock second, the game frames advanced, the battle's tick and the music's
		 * position (the game must advance 50 frames a second whatever the display does). */
		static int tl = -1;
		static u32 tl_last = 0, tl_frames = 0, tl_draws = 0;
		if (tl < 0) {
			char const *const e = getenv("BUST_TIMING_LOG"); tl = e && *e;
		}
		if (tl) {
			u32 now = bust_platform_ticks();
			if (!tl_last) {
				tl_last = now;
			}
			tl_frames += (u32)elapsed;
			if (!a->held) {
				tl_draws++;   /* the pictures drawn (a held pass shows the last one again) */
			}
			if (elapsed > 2) {
				bust_warnf("timing: a stall of %d game frames (battle tick %u, music %.2f s)\n", elapsed, a->battle.clock.tick,
					a->music ? bust_music_position(a->music) : -1.0);
			}
			if (now - tl_last >= 1000) {
				bust_infof("timing: %u ms, %u game frames, %u draws, battle tick %u, music %.2f s\n", now - tl_last, tl_frames,
					tl_draws, a->battle.clock.tick, a->music ? bust_music_position(a->music) : -1.0);
				if (a->battle.running && !a->fe_active) {
					bust_infof("timing: heard clock: output %.1f ms, input %.1f ms, picture %.1f ms; the clock %d ticks past it\n",
						bust_platform_output_latency(&a->plat) * 1000.0, bust_platform_input_latency(&a->plat) * 1000.0,
						bust_platform_video_latency(&a->plat) * 1000.0, (int)g_heard_ahead);
				}
				bust_infof("timing: busy avg %.2f max %.2f ms, present avg %.2f max %.2f ms\n", tl_draws ? (f64)tl_busy_us / 1000.0 / tl_draws : 0.0,
					(f64)tl_busy_max / 1000.0, tl_draws ? (f64)tl_present_us / 1000.0 / tl_draws : 0.0, (f64)tl_present_max / 1000.0);
				{
					u64 pt[3];
					bust_platform_present_times(&a->plat, pt);
					if (!bust_gfx_gl(a->r) && !bust_gfx_vk(a->r) && tl_draws) {
						bust_infof("timing: present split: upload %.2f, copy %.2f, flip %.2f ms\n", (f64)pt[0] / 1000.0 / tl_draws,
							(f64)pt[1] / 1000.0 / tl_draws, (f64)pt[2] / 1000.0 / tl_draws);
					}
				}
				if (bust_gfx_gl(a->r) && tl_draws) {
					u32 gd = 0, gv = 0;
					bust_gl_take_stats(bust_gfx_gl(a->r), &gd, &gv);
					bust_infof("timing: GL %.1f draw calls and %.0f vertices a frame, frame %d x %d\n", (double)gd / tl_draws, (double)gv / tl_draws,
						bust_gfx_pixel_width(a->r), bust_gfx_pixel_height(a->r));
				}
			if (bust_gfx_mesh_drawn(a->r)) {
				bust_infof("timing: %d mesh faces on the GPU in the last frame\n", bust_gfx_mesh_drawn(a->r));
			}
			if (bust_gfx_upscale(a->r) > 1) {
				static int planes0, stale0;
				static u64 ns0, texels0;
				int planes, stale;
				u64 ns, texels;
				bust_gfx_upscale_counts(a->r, &planes, &stale);
				bust_gfx_upscale_cost(a->r, &ns, &texels);
				if (planes != planes0 || stale != stale0) {
					bust_infof("timing: upscaling: %d planes scaled (%d stale) in %.1f ms of the workers' time, %.0f thousand new texels sent\n", planes - planes0, stale - stale0,
						(f64)(ns - ns0) / 1e6, (f64)(texels - texels0) / 1e3);
				}
				planes0 = planes; stale0 = stale; ns0 = ns; texels0 = texels;
			}
#ifdef BUST_VULKAN
			if (bust_gfx_vk(a->r) && tl_draws) {
				u32 vd = 0, vv = 0;
				bust_vk_take_stats(bust_gfx_vk(a->r), &vd, &vv);
				bust_infof("timing: Vulkan %.1f draw calls and %.0f vertices a frame, frame %d x %d in %d bits\n", (double)vd / tl_draws, (double)vv / tl_draws,
					bust_gfx_pixel_width(a->r), bust_gfx_pixel_height(a->r), bust_gfx_frame16(a->r) ? 16 : 24);
				int sw, sh, views;
				long used, lost;
				if (bust_vk_store_info(bust_gfx_vk(a->r), &sw, &sh, &used, &lost, &views)) {
					u32 sd = 0, sr = 0;
					bust_vk_take_stored(bust_gfx_vk(a->r), &sd, &sr);
					bust_infof("timing: Vulkan store %d x %d, %d views ready in %.0f thousand texels (%.0f left behind), %.1f draws a frame from it, %u rectangles resolved\n",
						sw, sh, views, (double)used / 1e3, (double)lost / 1e3, (double)sd / tl_draws, sr);
				}
			}
#endif
			tl_busy_us = tl_busy_max = tl_present_us = tl_present_max = 0;
				tl_last = now; tl_frames = tl_draws = 0;
			}
		}
	}
}

/* The software renderer's flat layer is at most this many lines tall: every pixel of it is the CPU's (a menu's two
 * full-screen layers and 300 glyphs take 3.4 ms at 1280 x 720 on 16 threads and 8.9 ms on 2; 5.9 and 19.8 ms at
 * 1920 x 1080). A taller picture is drawn at its height over the smallest whole number that fits, and shown by whole
 * pixels. */
enum { BUST_FLAT_SOFTWARE_LINES = 720 };

/* The flat layer for this pass (gfx.h bust_gfx_set_flat_layer): the HUD and the menus at the output's resolution, the
 * picture's rectangle of the last present, under every graphics type but the PS1 ones (their whole picture is the
 * console's frame). None when the frame already has that size, unless the lettering is scaled: its edges are blended in
 * the layer's draw alone (gfx_vk.c, gfx_gl.c layer_covers). BUST_FLAT_LAYER=0 turns it off, 1 on under the PS1
 * types too. */
static void flat_layer_size(app *a)
{
	static int env = -1;
	if (env < 0) {
		char const *const e = getenv("BUST_FLAT_LAYER"); env = e && *e ? (*e == '0' ? 0 : 1) : 2;
	}
	int w = a->plat.pic_w, h = a->plat.pic_h;
	/* nor with the console's colour (15 bits and the dither are the frame's pixels) */
	bool const on = env == 1 || (env == 2 && !bust_settings_ps1_look(a->settings) && !bust_gfx_ps1_colour(a->r));
	/* the lettering scaled (below), under a back end that scales */
	int const cap = bust_gfx_upscale_cap(a->r);
	bool const round = a->dview.active || loading_page.active || (!a->fe_active && !a->credits_active);
	bool const text = bust_font_smoothed(a->settings, round, bust_gfx_gpu_weak(a->r)) && g_con.up_text >= 0;
	if (!on || w <= 0 || h <= 0 || (!(text && cap > 1 && bust_gfx_screen_layer(a->r)) && w == bust_gfx_pixel_width(a->r) && h == bust_gfx_pixel_height(a->r))) {
		w = h = 0;
	}
	if (h > BUST_FLAT_SOFTWARE_LINES && !bust_gfx_screen_layer(a->r)) {
		int const k = (h + BUST_FLAT_SOFTWARE_LINES - 1) / BUST_FLAT_SOFTWARE_LINES;
		w /= k;
		h /= k;
	}
	static int last_w = -1, last_h = -1;
	if (w != last_w || h != last_h) {
		if (w) {
			bust_log("flat layer: the HUD and the menus at %d x %d over a %d x %d frame", w, h, bust_gfx_pixel_width(a->r), bust_gfx_pixel_height(a->r));
		} else if (last_w > 0) {
			bust_log("flat layer: off");
		}
		last_w = w; last_h = h;
	}
	bust_gfx_set_flat_layer(a->r, w, h);
	/* the menus' icons as whole pictures where their 11 lines have the pixels (frontend_draw.h) */
	int const lines = h > 0 ? h : bust_gfx_pixel_height(a->r), units = bust_gfx_height(a->r);
	/* the lettering's scale, with FONT SMOOTHING on: TEXTURE UPSCALING's AUTO for the pixels the 2D parts are drawn at */
	int const letters = text ? bust_upscale_auto(w > 0 ? w : bust_gfx_pixel_width(a->r), lines, cap) : 1;
	static int last_letters = -1;
	if (letters != last_letters) {
		bust_log("lettering: %dX, %s", letters, round ? "a round" : "the menus"); last_letters = letters;
	}
	bust_gfx_set_upscale_text(a->r, letters, g_con.up_text < 0 ? 0 : g_con.up_text);
	bust_fe_set_icon_pictures(units > 0 && lines * BUST_FE_ICON_H >= BUST_FE_ICON_PICTURE_PX * units);
}

/* The frame the pass draws into: the base resolution for the 2D screens, the settings' for a screen with the stage under it. */
static void frame_size(app *a)
{
	{   /* The 2D screens (the title, the menus, the selects, the loading page, the credits) at the base resolution under
		 * the software renderer: their art is whole pixels, so a 2x frame only multiplies the pixels drawn (a slow GPU
		 * draws the menu at 19 frames a second at 2x); the present scales the smaller frame up. A
		 * screen with the stage under it (a battle, its pause, practice, the Dance View) keeps the full frame. */
		bool const flat = !a->dview.active && (a->fe_active || loading_page.active || a->credits_active);
		/* under GL too, and by whole texels whatever FILTER says: RENDER RESOLUTION is
		 * the 3D picture's, the menus are the art's own pixels scaled to the window */
		bust_platform_set_flat(&a->plat, flat);
		bust_ff_set_flat(g_chip, flat);
		int fw = 0, fh = 0;
		bust_settings_resolution(a->settings, &fw, &fh);
		int tw = fw, th = fh;
		/* the flat frame is as wide as the drawing space, one pixel per unit, and the present stretches it to the full
		 * frame's shape (the console's 512 x 256 for 4:3 does the same): a widescreen frame 256 lines tall at its own
		 * shape (455) would take a 683-unit space and drop a third of the art's columns (distorting the menus' text) */
		bust_view fv;
		bust_view_for(fw, fh, &fv);
		if (flat) {
			th = fv.view_h; tw = fv.view_w;
		}
		if (tw != bust_gfx_pixel_width(a->r) || th != bust_gfx_pixel_height(a->r)) {
			bust_gfx_resize(a->r, tw, th);
			apply_view(a->r, &a->scene, a->perspective, bust_settings_projection(a->settings) == BUST_PROJECTION_ENHANCED);
		}
		if (flat) {
			bust_gfx_set_view(a->r, fv.view_w, fv.view_h);
			bust_gfx_set_view_y0(a->r, -fv.y_shift);
			bust_platform_set_aspect(&a->plat, fv.picture_aspect);
		}
		/* the present's texture the size of the frame drawn, every frame: apply_window (a filter or a fit change on a
		 * menu) sets it to the full frame while the menu still draws the base one, and the smaller frame copied into the
		 * wider texture would wrap its rows (a doubled picture at the top) */
		bust_platform_set_frame_size(&a->plat, bust_gfx_pixel_width(a->r), bust_gfx_pixel_height(a->r));
	}
	flat_layer_size(a);
}

/* The settings that apply every pass, the frame's size, the timing log. */
/* LANGUAGE applied on SYSTEM, in place (.claude/docs/engine/LANGUAGES.md "Changing the language"): the language's content (extracted
 * when missing), the port's translations, the menus', option pages' and HUD's art, the dialogs' and practice's words. */
static void reload_language(app *const a)
{
	int const choice = bust_settings_language(a->settings);
	a->lang_loaded = choice;
	int const text_before = bust_lang_text(), disc_before = bust_lang();
	bust_lang_choose(choice);   /* Japanese: the disc's English, the text's Japanese */
	if (!bust_region_has_lang(bust_lang())) {
		bust_lang_set(0);
	}
	if (bust_lang() == disc_before && bust_lang_text() == text_before) {
		return;
	}
	u32 const t0 = bust_platform_ticks();
	if (!bust_content_reload(a->assets)) {
		bust_errorf("language %c: the content did not load\n", bust_lang_letter());
	}
	int const n = bust_tr_reload(bust_content_engine_scripts());
	bool const screens = a->fe_art.screens;   /* released under a round: not loaded behind it */
	bust_fe_art_free(&a->fe_art, a->r);
	bust_hud_art_free(&a->hud_art, a->r);
	int const mark = bust_assets_mark(a->assets);
	bust_fe_art_load(&a->fe_art, a->assets, a->r, screens);
	bust_hud_art_load(&a->hud_art, a->assets, a->r);
	bust_hud_set_art(&a->hud_art);
	bust_hud_set_font(&a->fe_art.font);
	bust_assets_release_since(a->assets, mark);
	init_words(a);
	/* the language's own voices (battle lines and the exit's voice): the announcer's
	 * bank and the select's */
	bust_platform_stop_voices(&a->plat);
	bust_setup_reload_announcer(&a->setup);
	load_select_sounds(a);
	load_fe_sounds(a);
	bust_log("language %c: loaded in %u ms, %d translations", bust_lang_letter(), (unsigned)(bust_platform_ticks() - t0), n);
}

/* The language change waits for the front end with no option page open (the screens whose art it reloads), then shows the
 * wait screen for one pass and loads. */
static void language_step(app *const a)
{
	if (a->lang_loaded < 0) {
		a->lang_loaded = bust_settings_language(a->settings);   /* --lang may differ from the file's */
	}
	if (a->lang_reload) {
		reload_language(a);
		a->lang_reload = 0;
	} else if (bust_settings_language(a->settings) != a->lang_loaded && a->fe_active) {
		a->lang_reload = 1;
	}
}

static void loop_settings(app *const a, int elapsed)
{
	timing_log(a, elapsed);
	language_step(a);

	/* A settings change takes effect here: the framebuffer is
	 * resized and the window follows it. */
	/* The display choices that need no rebuild are applied as they
	 * stand, every frame: the colour, the picture's shape and the
	 * scaling filter. */
	bust_gfx_set_ps1_colour(a->r, bust_settings_ps1_colour(a->settings));
	bust_gfx_set_frame16(a->r, bust_settings_colour_depth(a->settings) == BUST_COLOUR_16);
	bust_gfx_set_dither(a->r, bust_settings_dither(a->settings));
	bust_gfx_set_upscale_method(a->r, g_con.up_method);
	bust_settings_set_weak_gpu(a->settings, bust_gfx_gpu_weak(a->r));
	bust_gfx_set_upscale(a->r, tex_scale_of(a->settings, a->r));
	bust_gfx_set_upscale_dancers(a->r, g_con.up_dancers);
	bust_gfx_set_upscale_detail(a->r, g_con.up_whole);
	/* Perspective-correct textures need the float projection's distance. */
	a->scene.persp_texture = bust_settings_texturing(a->settings) == BUST_TEXTURING_PERSPECTIVE
		&& bust_settings_projection(a->settings) == BUST_PROJECTION_ENHANCED;
	a->scene.light_enabled = bust_settings_lighting(a->settings) != BUST_LIGHTING_OFF && !g_con.no_light;
	a->scene.light_model = bust_settings_lighting(a->settings) == BUST_LIGHTING_SOFT ? 1 : 0;
	bust_settings_set_frame_limit(a->settings, bust_gfx_max_frame(a->r));   /* the frame stays inside what the device holds */
	a->scene.gpu_mesh = gpu_meshes_wanted(a->settings, a->r);
	{   /* BUST_TRACE_DRAW=1: the trace's lines carry the dancers' boxes too */
		static int td = -1;
		if (td < 0) {
			char const *const e = getenv("BUST_TRACE_DRAW"); td = e && *e && *e != '0';
		}
		g_trace_draw = td;
		g_trace_r = a->r;
		bust_settings_resolution(a->settings, &g_trace_fb[0], &g_trace_fb[1]);
	}
	a->scene.measure_meshes = bust_auto_active() || g_trace_draw;   /* a script or the trace reads the groups' boxes (state().draw) */
	bust_gfx_set_measuring(a->r, a->scene.measure_meshes);
	a->scene.debug_hidden[0] = g_con.hide_dancer[0];
	a->scene.debug_hidden[1] = g_con.hide_dancer[1];
	a->scene.debug_no_shadow = g_con.no_shadow;
	a->scene.debug_no_stage = g_con.hide_stage;
	a->scene.depth_window_off = a->dbg_freecam;   /* the free camera may leave the stage (freecam_step) */
	a->scene.fog_enabled = bust_settings_fog(a->settings) == BUST_FOG_ORIGINAL && !g_con.no_fog;
	bust_gfx_set_depth_mode(a->r, depth_mode_of(a->settings));
	bust_platform_set_aspect(&a->plat,
		bust_settings_aspect(a->settings) == BUST_ASPECT_4_3 ? 4.0f / 3.0f : 0.0f);
	bust_platform_set_scale_mode(&a->plat, bust_settings_filter(a->settings));
	int changed = bust_settings_take_changes(a->settings);
	static bool orient_pending;
	if ((changed & BUST_SETTING_ORIENT) && bust_platform_mobile() && !a->headless) {
		orient_pending = true;
	}
	/* the window is made again only once no finger is down: a window gone under a finger never sends its lift, and the
	 * system then keeps the pointer pressed, so no later touch reached the game */
	if (orient_pending && (a->plat.finger_count > 0 || (a->plat.mouse_held & BUST_MOUSE_LEFT))) {
		changed &= ~BUST_SETTING_ORIENT;
	} else if (orient_pending) {
		changed |= BUST_SETTING_ORIENT;
	}
	if ((changed & BUST_SETTING_ORIENT) && bust_platform_mobile() && !a->headless) {
		orient_pending = false;
		/* ORIENTATION: the window made again with the new ways it may be held, the same renderer, the game running on */
		bust_platform_set_orientation(bust_settings_orientation(a->settings) == BUST_ORIENT_PORTRAIT);
		int const kind = running_renderer(a->r);
		renderer_close(a->r);
		if (!renderer_open(&a->plat, a->r, kind)) {
			bust_errorf("cannot reopen the window\n"); a->plat.quit = true;
		}
		bust_platform_set_scale_mode(&a->plat, bust_settings_filter(a->settings));
		bust_platform_set_vsync(&a->plat, bust_settings_vsync(a->settings));
		a->plat.displays_changed = true;   /* the screen's sides, the way it is held now */
		a->plat.finger_count = 0;   /* no finger carried over from the old window */
		changed |= BUST_SETTING_RESIZE;
	}
		if ((changed & BUST_SETTING_RESTART) && bust_settings_renderer(a->settings) != bust_settings_active_renderer(a->settings)) {
			switch_renderer(&a->plat, a->r, a->settings);
			bust_platform_set_scale_mode(&a->plat, bust_settings_filter(a->settings));
			bust_platform_set_vsync(&a->plat, bust_settings_vsync(a->settings));
			changed |= BUST_SETTING_RESIZE;   /* the new window takes its kind and size */
		}
	/* any setting changed under the freeze (the console's `system`): the frozen tick drawn again with it */
	if (bust_settings_revision(a->settings) != a->settings_seen) {
		a->settings_seen = bust_settings_revision(a->settings);
		if (a->paused) {
			a->dbg_retake = true;
		}
	}
	if (changed & (BUST_SETTING_RESIZE | BUST_SETTING_REPROJECT)) {
		a->dbg_retake = true;
		bust_settings_resolution(a->settings, &a->scr_w, &a->scr_h);
		apply_window(&a->plat, a->settings);
	}
	frame_size(a);
	{   /* the settings screen's confirmation countdown, in real time */
		static u32 last_ms;
		u32 now = bust_platform_ticks();
		bust_option_page_tick(&a->opage, last_ms ? (int)(now - last_ms) : 0);
		last_ms = now;
	}
}

/* The front end: its music and its screens. */
static void draw_frontend(app *a, int elapsed)
{
	bool help_shown = false;   /* the box still sliding out after the help was turned off (no bar) */
	bust_fe_art_ensure_screens(&a->fe_art, a->r);
	/* No battle runs behind the front end: whatever path left one, its crowd stops. */
	if (a->fe_song == -2) {
		stop_ambience(&a->plat);
	}
	/* The screens' music (one XA track each, English: 0x1e menu, 0x1f select, 0xc option and the other selects). */
	int const want = bust_fe_song(&a->fe);   /* the menu's song plays on under its lists and the screens they open */
	/* The select's exit fades its song out (0x50 ticks); a song the fade halted is not restarted. */
	if (a->fe.music_fade_request > 0) {
		bust_music_fade_start(&music_fade, (u8)a->fe.music_fade_request);
		a->fe.music_fade_request = 0;
		a->fe_fading = true;
	}
	for (int k = 0; k < elapsed && a->music && a->fe_fading; k++) {   /* one fade tick per game frame */
		int fv = song_base;
		bust_music_fade_step fs = bust_music_fade_tick(&music_fade, song_base, &fv);
		if (fs == BUST_FADE_RAMP) {
			bust_platform_set_music_volume(&a->plat, fv);
		} else {
			if (fs == BUST_FADE_HALT) {
				bust_music_stop(a->music);
			}
			bust_platform_set_music_volume(&a->plat, song_base);
			a->fe_fading = false;
			a->fe_faded_song = a->fe_song;
		}
	}
	if (want != a->fe_faded_song) {
		a->fe_faded_song = -3;
	}
	/* The original's menu and selects leave for the title when their song ends with no choice made (SELECT.DBI
	 * 0x8009d314 phase 3, SELECT2P.DBI 0x8009d298, ADVER's time-out; bust_fe_select_song_ended): the port does not:
	 * the song loops below and the player stays; only the title idles into the demo. */
	/* a song that did not play (no XA, no file) is not tried again until the screen's song changes */
	if (a->music && want != a->fe_faded_song && (want != a->fe_song || (want >= 0 && !a->fe_song_failed && bust_music_finished(a->music)))) {
		a->fe_song = want;
		a->fe_song_failed = false;
		/* the previous screen's fade belongs to its song: it must not halt this one */
		bust_music_fade_reset(&music_fade);
		a->fe_fading = false;
		a->fe_beat = false;
		if (want >= 0 && (bust_music_play(a->music, want) || play_song_file(a->music, want))) {
			a->fe_beat = song_beat(want, &a->fe_beat_period, &a->fe_beat_first);
			bust_platform_set_music(&a->plat, a->music);
			song_base = SONG_VOLUME;
			bust_platform_set_music_volume(&a->plat, song_base);
		} else {
			bust_music_stop(a->music);
			a->fe_song_failed = want >= 0;
		}
	}
	{   /* the name entry's place blinks to the song's beat: lit a beat, dark the next (none: its fixed rate) */
		double heard = 0.0;
		bool const beat = a->fe_beat && a->music && a->fe_song >= 0 && !a->fe_song_failed && !bust_music_finished(a->music)
			&& bust_platform_music_heard(&a->plat, &heard) && heard >= a->fe_beat_first;
		bust_fe_set_name_blink(beat ? (int)((long)((heard - a->fe_beat_first) / a->fe_beat_period) % 2 == 0) : -1);
		bust_fe_set_name_grid_off(bust_platform_name_keyboard_shown(&a->plat));
	}
	bust_gfx_begin(a->r, 0x00000000u);
	bust_gfx_flat_begin(a->r);   /* a 2D screen: all of it at the output's resolution */
	/* a list in the menus' look (PC SETTINGS, SAVES, an option page) clears the frame and draws its own noise: the
	 * menu under it is not drawn (it cost as much as the list again) */
	/* the main menu's rows and the titles in the cut letters (there is no MENU LETTERING row: CUSTOM always); English words only (none on the Japanese disc) */
	a->fe_art.custom_lettering = !bust_lang();
	{
		char const *const pd = poly_dump_env();   /* debug: the shot frame's front-end polygons */
	  if (pd && *pd && ((a->shot && a->frame == a->shot_frame) || a->auto_shot[0])) {
		bust_gfx_poly_dump = fopen(poly_dump_path(a, pd), "w");
	}
	}   /* or an automation shot()'s */
	{   /* the help box's room, before the lists lay out */
		char const *hk, *const hs = help_target(&a->fe, a->fe_active, &a->opage, &a->slot_screen, NULL, &hk);
		/* the port's: a toggle eases the room in or out over HELP_SLIDE_MS (smoothstep), the rows above closing up or opening
		 * with it and the box sliding in from under the frame's bottom; a new screen takes it at once */
		enum { HELP_SLIDE_MS = 200 };
		static char const *help_last;
		static f32 help_p;
		static u32 help_ms;
		u32 const now = bust_platform_ticks();
		int const full = bust_fe_help_box_height() + 3;
		/* the main menu leaving (a game chosen) or still coming in: the box slides out as the rows rise away (not during
		 * the confirm's sound, when nothing else moves yet), and in once its intro is done, the rows staying where they are */
		bool const leaving = a->fe_active && a->fe.screen == BUST_FE_MENU
			&& (a->fe.menu_intro.sub >= BUST_MENU_LEAVE_ROWS || !bust_menu_intro_done(&a->fe.menu_intro));
		bool const capture = a->opage.open && a->opage.key_capture >= 0;   /* its box shows the help on or off */
		bust_fe_set_bar_busy(capture);
		bool const set = hs && (bust_settings_menu_help(a->settings) || capture), on = set && !leaving;
		if (hs != help_last) {
			help_p = on ? 1.0f : 0.0f;
		} else {
			f32 const step = help_ms ? (f32)(now - help_ms) / HELP_SLIDE_MS : 1.0f;
			help_p = on ? (help_p + step > 1.0f ? 1.0f : help_p + step) : (help_p - step < 0.0f ? 0.0f : help_p - step);
		}
		help_last = hs;
		help_ms = now;
		g_help_moving = help_p > 0.0f && help_p < 1.0f;   /* timed by the clock: drawn every pass while it slides */
		f32 const ease = help_p * help_p * (3.0f - 2.0f * help_p);
		int const room = (int)((f32)full * ease + 0.5f);
		bust_fe_set_help_reserve(leaving && set ? full : room);
		bust_fe_set_help_slide(full - room);
		help_shown = hs && room > 0;
		/* SAVES: a used slot's dancers, or RENAME's name and completion, take the bar's middle, the help on or off
		 * (bust_fe_draw_dancer_icons, bust_slot_screen_bar_text) */
		char slot_text[64];
		bool const slot_bar = bust_slot_screen_icons_slot(&a->slot_screen) >= 0 || bust_slot_screen_bar_text(&a->slot_screen, slot_text, (int)sizeof slot_text);
		bust_fe_set_help_button(hs && !slot_bar ? bust_settings_menu_help(a->settings) != 0 : -1);
	}
	/* the touch screen's bar under the top menu and the 1P select too: they end above it */
	bust_fe_set_touch_title(bust_platform_mobile() && a->plat.has_touch ? (g_title_controller ? 2 : 1) : 0);
	bust_fe_set_title_push(!menus_prompt_up(a));
	g_bar_no_back = fe_at_root(a) && !menus_prompt_up(a);
	bust_fe_set_bar_hold(a->fe.screen == BUST_FE_VERSUS ? a->fe.v_exit_hold * 1000 / BUST_VS_EXIT_HOLD : 0);
	bust_fe_set_bar_room(touch_bar_on());
	bust_fe_set_sel_shown(&a->fe, bust_fe_sel_rows_above_bar(a->r));
	a->fe.sel_end_gap = bust_fe_sel_end_gap(a->r);
	bool const page_up = port_screen(a) || a->calib.open || a->stest.open;
	if (!(port_screen(a) && bust_ascifont_ready(&a->fe_art.font))) {
		bust_fe_draw(&a->fe, &a->fe_art, a->r);
		/* the template screens' plates and words (no disc art), in the frame over the static: a page opened over the menu
		 * (SAVES, an option page, the manual, CALIBRATE) covers them, so they are left out, as the art's menu is */
		if (!page_up) {
			bust_fe_draw_text(&a->fe, a->r, bust_fe_screen_art(&a->fe, &a->fe_art));
		}
	}
	bust_slot_screen_draw_art(&a->slot_screen, a->r, &a->fe_art, ui_ticks);
	bust_netplay_draw_art(&a->np, a->r, &a->fe_art, ui_ticks);
	if (a->manual.open && bust_ascifont_ready(&a->fe_art.font)) {
		bust_manual_draw(&a->manual, a->r, &a->fe_art, &a->hud_art, &a->fe, ui_ticks);
	}
	if (a->calib.open) {
		bust_calibrate_draw_art(&a->calib, a->r, &a->fe_art, ui_ticks, (f64)bust_platform_micros() / 1e6);
		a->opage.drawn_art = true;   /* the page is under it */
	} else if (a->stest.open) {
		bust_shader_test_draw_art(&a->stest, a->r, &a->fe_art, ui_ticks);
		a->opage.drawn_art = true;
	} else {
		bust_option_page_draw_art(&a->opage, a->r, &a->fe_art, ui_ticks);
	}
	{
		char const *hk, *hs = help_target(&a->fe, a->fe_active, &a->opage, &a->slot_screen, NULL, &hk);
		if (a->manual.open || a->np.open) {
			hs = NULL;   /* the manual has no rows to describe, nor has NETWORK */
		}
		touch_bar(a->r);
		bool const bar = bust_fe_bar_drawn();
		int const icons = bust_slot_screen_icons_slot(&a->slot_screen);
		char slot_text[64];
		if (bust_slot_screen_bar_text(&a->slot_screen, slot_text, (int)sizeof slot_text)) {
			bust_fe_draw_help_box(a->r, slot_text, bar);
		} else if (icons >= 0) {
			bust_fe_draw_dancer_icons(&a->fe_art, a->r, &a->slots->slots[icons].progress.records);
		} else if (bar ? bust_settings_menu_help(a->settings) != 0 || (a->opage.open && a->opage.key_capture >= 0) : help_shown) {
			draw_menu_help(a->r, hs, hk, bar);
		}
		bust_fe_set_help_slide(0);
	}
	end_frame(a->r);
	/* the plain lists are written after the frame's polygons: under a prompt they are left out, or they would cover it */
	if (menus_prompt_up(a)) {
		return;
	}
	if (a->fe_notice > 0) {
		a->fe_notice--;
		bust_hud_text(a->r, bust_gfx_width(a->r) / 2 + bust_lay_i("notice.unavailable", 0), bust_lay_i("notice.unavailable", 1), bust_tr_text("notice.not_available_yet"), 0x0000a0ffu);
	}
	bust_slot_screen_draw(&a->slot_screen, a->r);
	bust_option_page_draw(&a->opage, a->r);
	bust_shader_test_draw(&a->stest, a->r);   /* the BENCHMARK's screen in plain text when the disc's art did not draw it */
	if (!g_notice_pic.rgba[0]) {   /* a notice with a picture is an achievement's: there is a disc, and no template's words */
		notice_draw(a->r);   /* again over the template's words (they hid the notice: no dancers, the content-less build) */
	}
}

/* The credits: the staff list scrolling up over black. */
static void draw_credits(app *a)
{
	bust_fe_art_ensure_screens(&a->fe_art, a->r);
	bust_gfx_begin(a->r, 0x00000000u);
	bust_gfx_flat_begin(a->r);
	bust_fe_draw_credit_picture(&a->fe_art, a->r, a->credits.ticks);
	int const cx = bust_gfx_origin_x(a->r) + BUST_CREDITS_X;
	/* drawn between ticks: the scroll at the drawn time (a pixel a tick, half that on the Japanese disc) */
	f32 const dy = scene_between_ticks(a) && !a->credits.done ? bust_platform_game_fraction() / (f32)bust_edition_get()->credits_tick_div : 0.0f;
	for (int i = 0; i < a->credits.count; i++) {
		int y = bust_credits_line_y(&a->credits, i);
		if (y < -10 || y > BUST_GFX_HEIGHT) {
			continue;
		}
		bust_fe_draw_credit_text(&a->fe_art, a->r, cx + a->credits.line[i].x, (f32)y - dy, a->credits.line[i].text);
	}
	end_frame(a->r);
}

/* The round's reads are in memory: it is built on the drawing thread (its textures upload), behind its page. Between two
 * frames, never after a frame's end and before its present: the flat layer's polygons are drawn at the present with the
 * places their textures had in the GPU's atlas at the frame's end, and the build packs that atlas again (bust_gfx_repack).
 * False: it cannot be built, and the front end is up again. */
static bool loading_build(app *a)
{
	bust_round_loader_join(&round_loader);
	u64 const tb = bust_platform_micros();
	bool const round_ok = bust_setup_load_round(&a->setup, &a->battle);
	bust_pack_prefetch_drop(bust_assets_pack(a->assets));
	bust_assets_drop_files(a->assets);   /* the executable, whose tables the round's load read: not held through the round */
	if (round_ok) {
		bust_hud_warm_faces(a->r);   /* the prompts' icons: here, not in the pass that first shows one */
	}
	if (round_ok && bust_gfx_repack(a->r) && getenv("BUST_TIMING_LOG")) {   /* the atlas the round's textures crowded: here, not in its first frame */
		bust_infof("timing: the GPU atlas packed again behind the loading page\n");
	}
	bust_gfx_upscale_finish(a->r);   /* the page's lettering, sent again unsmoothed by the repack: smoothed before the page's next frame */
	if (!round_ok) {
		/* the round cannot be built (a stage's or a dancer's files are missing or broken): back to the main menu with
		 * a notice (the attract demo: to the title, silently); the game goes on */
		bool const was_demo = a->battle.demo;
		drop_page_sfx();
		bust_loading_page_close(&loading_page, a->r);
		round_pending = false;
		round_line = false;
		round_dview = false;
		a->dview.active = false;
		a->setup.dview = false;
		a->prac_state = a->versus_state = a->free_state = a->demo_state = 0;
		a->run.result.state = BUST_RUN_LOST;   /* the run is over, without its result screens */
		a->scene.actor_count = 0;
		bust_music_stop(a->music);
		a->music_playing = -1;
		bust_platform_stop_voices(&a->plat);
		bust_fe_init(&a->fe, a->progress ? &a->progress->records : NULL, true);
		if (!was_demo) {
			bust_fe_open_menu(&a->fe);
			if (a->setup.no_stage) {   /* a character without a stage: one line, its name and the words */
				char line[160];
				snprintf(line, sizeof line, "%s %s", a->setup.load_error, bust_tr_text("notice.has_no_stage"));
				notice_set(line, NULL, NULL);
			} else {
				notice_set(bust_tr_text("notice.this_round_cannot_be_loaded"), a->setup.load_error, bust_tr_text("notice.its_files_are_missing_or_broken"));
			}
		}
		a->fe_active = true;
		bust_gfx_begin(a->r, 0x00000000u);   /* this pass's picture: the page's art is gone */
		end_frame(a->r);
		return false;
	}
	set_sfx_players(a->setup.sfx, &a->plat, a->battle.stage);
	a->sfx_ctx.sfx = a->setup.sfx;
	drop_page_sfx();
	if (getenv("BUST_TIMING_LOG")) {
		bust_infof("timing: the round's reads took %.1f ms (on the loader's thread), its build %.1f ms\n",
			(double)round_loader.took_us / 1000.0, (double)(bust_platform_micros() - tb) / 1000.0);
	}
	if (round_line) {
		printf("round %d: stage %s, %s vs %s%s\n", (int)a->battle.round_index + 1, bust_stage_code(a->battle.stage),
			bust_roster_codes[a->setup.dancer_id[0]], bust_roster_codes[a->setup.dancer_id[1]], a->setup.costume[1] ? " (costume B)" : "");
	}
	if (round_actors >= 0 && round_actors < a->scene.actor_count) {
		a->scene.actor_count = round_actors;
	}
	if (round_dview) {
		bust_dview_start(&a->dview, &a->battle, &a->setup);
	}
	round_line = false;
	round_prime = 1;   /* the next pass draws its first frame behind the page, then waits for the planes */
	return true;
}

static void loading_frame(app *a)
{
	bust_gfx_begin(a->r, 0x00000000u);
	bust_gfx_flat_begin(a->r);
	bust_loading_page_draw(&loading_page, a->r, &a->fe_art.font);
	end_frame(a->r);
	bust_loading_page_draw_text(&loading_page, a->r);
}

/* The loading page before every round (round_load_begin); the round and its music start when it ends. */
static void draw_loading(app *a, int elapsed)
{
	if (round_prime == 1) {
		/* The round is built: its first frame, drawn and not shown (the page's frame below follows it). A round's first
		 * draw costs several times another's (the meshes' faces gathered, their records made for the GPU), which the page
		 * takes instead of the round's first frame. Under TEXTURE UPSCALING a texture is scaled by the palette rows its
		 * parts are drawn with, which a frame's draws tell (gfx.h bust_gfx_upscale_busy): the planes are made off this
		 * thread while the page stays up, and the round opens with them. With the HUD, which the round's first shown frame
		 * has: its gate (bust_battle_hud_on) is opened for this draw alone. */
		pose_dancers(&a->setup, &a->battle);
		u8 const intro = a->battle.intro[0];
		a->battle.intro[0] = BUST_INTRO_HUD;
		draw_battle_scene(a, !g_con.hide_hud && !round_dview);
		a->battle.intro[0] = intro;
		bust_gfx_end(a->r);
		round_prime = 2;
	} else if (round_prime >= 2 && (!bust_gfx_upscale_busy(a->r) || ++round_prime > ROUND_PRIME_FRAMES)) {
		if (getenv("BUST_TIMING_LOG") && bust_gfx_upscale(a->r) > 1) {
			int planes, stale;
			bust_gfx_upscale_counts(a->r, &planes, &stale);
			bust_infof("timing: the textures' planes waited for %d passes of the loading page (%d scaled so far, %d stale)\n", round_prime - 2, planes, stale);
		}
		round_prime = 0;
		round_pending = false;
	} else if (!round_prime && round_pending && loading_page.shown && bust_loading_page_done(&loading_page) && bust_round_loader_done(&round_loader)
		&& bust_gfx_load_done(a->r) && !bust_shaders_busy() && !loading_build(a)) {
		return;
	}
	loading_frame(a);
	if (!loading_page.shown && bust_gfx_upscale_busy(a->r)) {
		/* the page's first frame tells which of its lettering is to be smoothed (gfx.h bust_gfx_upscale_busy): a few small
		 * sheets, waited for, and the frame shown is the one drawn with them */
		bust_gfx_upscale_finish(a->r);
		loading_frame(a);
	}
	loading_page.shown = true;
	loading_page.frames -= elapsed;
	{
		bust_sfx *const ps = page_sfx ? page_sfx : a->setup.sfx;
		int const cue = bust_loading_page_announce(&loading_page, bust_platform_slot_playing(&a->plat, BUST_LOADING_ANNOUNCER_SLOT));
		if (cue >= 0 && !(ps && bust_sfx_play_cue(ps, (u16)cue, BUST_SFX_SIDE_ANY, BUST_LOADING_ANNOUNCER_SLOT, -1))) {
			loading_page.announce = 4;   /* no bank has the cue: nothing to wait for */
		}
	}
	if (bust_loading_page_done(&loading_page) && !round_pending && net_start_ready(a)) {   /* netplay: the page stays until both devices start the song */
		round_covered = a->prac_state != 1;   /* practice's level select stands before its play: no round's clock yet */
		if (!round_covered) {
			bust_loading_page_close(&loading_page, a->r);
		}
		start_round_music(a->music, &a->plat, a->music_song, a->battle.stage, &a->music_playing);
		if (a->net_state == 2) {
			bust_net_pace_reset(&a->net_pace);
			bust_session_playing(&a->np.session);
		}
		if (a->tut_begin && a->battle.tutorial) {
			tutorial_solo(a);
		}
		a->tut_begin = false;
	}
}

/* Practice: the level select and the result screen over the idle stage. */
/* Practice's level select and result, over its stage; false when it drew nothing (the PS1 look's held picture: they are
 * the battle mode's screens, drawn once a game frame as the round). */
static bool ps1_hold(app const *a, bool second);
static bool draw_practice_idle(app *a, int elapsed)   /* practice's level select before the play (prac_state 1) */
{
	static u32 steps, still;   /* the game frames' parity; the passes since one advanced (a held clock draws as usual) */
	steps += (u32)(elapsed > 0 ? elapsed : 0);
	still = elapsed > 0 ? 0 : still + 1;
	if (ps1_hold(a, ps1_second(a, (steps & 1u) && still < 4))) {
		return false;
	}
	a->battle_drawn = true;
	pose_dancers(&a->setup, &a->battle);
	bust_gfx_begin(a->r, 0x00000000u);
	bust_scene_render(&a->scene, a->r);
	bust_gfx_flat_begin(a->r);
	if (!a->pause.active) {
		bust_practice_screen_draw_level(&a->prac_screen, a->r, &a->fe_art.font, &a->hud_art, a->prac_level);
	}
	end_frame(a->r);   /* the pause, when it is up (prompts_draw) */
	return true;
}

/* BUST_INPUT_LOG=<file>: the human player's presses and what the judgement made of them, a line each (tab-separated
 * key=value). `press` names the buttons newly held at the tick that sampled them, `latched` those of them already
 * released (a tap kept by bat_latch), `wait_us` how long after the pass read the press the tick sampled it; `onset` is
 * the tick of the beat onset the clock waits for next and `prev` the last one. A `judge` line follows every change of
 * the player's state (combo, score, timing_err, energy, level, flags). A run's record for a missed input
 * (TESTING.md "Debugging a running build"). */
static void input_log(app const *a)
{
	static FILE *f;
	static int on = -1;
	static u32 prev_pad;
	static bust_player_state prev_ps;
	static s32 prev_score;
	if (on < 0) {
		char const *const p = getenv("BUST_INPUT_LOG");
		on = 0;
		if (p && *p) {
			f = fopen(p, "w");
			on = f != NULL;
		}
		if (on) {
			bust_infof("input log: %s\n", p);
		}
	}
	if (!on) {
		return;
	}
	bust_battle_state const *const b = &a->battle;
	bust_battle_ctx const *c = &b->ctx;
	int const h = b->human;
	u32 const pad = b->pad_held, edge = pad & ~prev_pad;
	prev_pad = pad;
	static struct { u32 bit; char const *name; } const names[] = {
		{ BUST_PAD_UP, "up" }, { BUST_PAD_DOWN, "down" }, { BUST_PAD_LEFT, "left" }, { BUST_PAD_RIGHT, "right" },
		{ BUST_PAD_CROSS, "cross" }, { BUST_PAD_CIRCLE, "circle" }, { BUST_PAD_SQUARE, "square" },
		{ BUST_PAD_TRIANGLE, "triangle" }, { BUST_PAD_START, "start" }, { BUST_PAD_SELECT, "select" } };
	u64 const now = bust_platform_micros();
	u32 const onset = bust_beat_time(&b->clock, b->clock.phase);
	u32 const last = b->clock.phase ? bust_beat_time(&b->clock, b->clock.phase - 1) : 0;
	if (edge) {
		fprintf(f, "press\tus=%llu\ttick=%u\tbeat=%d\tonset=%u\tprev=%u\tmusic=%.3f\tpress=", (unsigned long long)now,
			b->clock.tick, (int)c->beat_counter, onset, last, a->music ? bust_music_position(a->music) : -1.0);
		char const *sep = "";
		for (size_t i = 0; i < BUST_ARRAY_LEN(names); i++) {
			if (edge & names[i].bit) {
				fprintf(f, "%s%s", sep, names[i].name); sep = ",";
			}
		}
		u32 const gone = edge & a->bat_latch & ~a->pad_held;
		fprintf(f, "\tlatched=%s\twait_us=%llu\n", gone ? "yes" : "no",
			a->bat_latch && a->bat_latch_us ? (unsigned long long)(now - a->bat_latch_us) : 0uLL);
	}
	bust_player_state const *const ps = &c->ps[h];
	if (memcmp(ps, &prev_ps, sizeof *ps) || c->score[h] != prev_score) {
		fprintf(f, "judge\tus=%llu\ttick=%u\tbeat=%d\tonset=%u\tprev=%u\tcombo=%d\tscore=%d\ttiming_err=%u\tenergy=%d\tlevel=%d"
			"\tflags=0x%04x\tlast_move=0x%x\n", (unsigned long long)now, b->clock.tick, (int)c->beat_counter, onset, last, ps->combo,
			(int)c->score[h], ps->timing_err, ps->energy, ps->level, ps->flags, ps->last_move);
		prev_ps = *ps;
		prev_score = c->score[h];
	}
	fflush(f);
}

/* Netplay: a hold of the round's clock at least this long is logged, in microseconds. */
enum { NET_HELD_LOG_US = 100000 };

/* One game frame of a battle: the tick, the stage's tier and behaviours, the music's fades and requests; true when the run's next round began loading (the frames left are dropped). */
/* ── The port's Tutorial (app/tutorial.h; .claude/docs/engine/TUTORIAL.md) ── */

/* The first part's camera: in front of the human's dancer, or of both once the opponent has come in, at the director's
 * resting height and screen distance (camdir.c: eye (0, 0x2f0, 4000), GTE h 0x180). */
enum { TUT_EYE_Y = 0x2f0, TUT_SOLO_Z = 3400, TUT_PAIR_Z = 4000, TUT_GTE_H = 0x180 };
/* The looped song's crossfade, in seconds. */
#define TUT_LOOP_FADE 0.06

static bool tutorial_live(app const *const a)
{
	return a->tut.on && a->battle.tutorial != BUST_TUT_NONE && a->free_state != 0 && !a->fe_active;
}

/* The camera is the Tutorial's (not the director's). On a marker stage only in front of the human's giant, which stands
 * at the origin at its full size as a dancer at its home does; the director frames the giant with the small opponent on its
 * building once that one has come in, and the two small dancers of a round without a giant. */
static bool tutorial_cam(app const *const a)
{
	if (!tutorial_live(a) || !a->tut.cam_fixed) {
		return false;
	}
	return !a->battle.markers_on || (a->battle.dancer[a->battle.human].giant && !a->tut.cam_pair);
}

/* The Tutorial's camera eases into its place over TUT_CAM_EASE_US from wherever the camera was (the director's intro, the
 * solo shot when the opponent comes in), on the wall clock: a lesson stands the round's own. A headless run takes the
 * place at once. */
#define TUT_CAM_EASE_US 900000.0
static void tutorial_camera(app *const a)
{
	if (!tutorial_cam(a) || a->dbg_freecam) {
		a->tut_cam_on = false;
		return;
	}
	bust_battle_dancer const *const d = &a->battle.dancer[a->battle.human];
	f32 const x = a->tut.cam_pair ? 0.0f : (f32)d->home[0], y = (f32)(d->home[1] + TUT_EYE_Y);
	bust_camera_placement goal;
	goal.eye = v3(x, y, a->tut.cam_pair ? (f32)TUT_PAIR_Z : (f32)TUT_SOLO_Z);
	goal.target = v3(x, y, 0.0f);
	goal.roll = 0.0f;
	u64 const now = bust_platform_micros();
	if (!a->tut_cam_on || a->tut_cam_pair != a->tut.cam_pair) {
		/* taken from the director, or its place changed: from the camera as drawn */
		a->tut_cam_from = a->setup.placement;
		a->tut_cam_from_h = a->tut_cam_on ? a->tut_cam_h : (f32)a->scene.projection.h;
		a->tut_cam_start = a->headless ? 0 : now;
		a->tut_cam_on = true;
		a->tut_cam_pair = a->tut.cam_pair;
	}
	f32 k = a->tut_cam_start ? (f32)((double)(now - a->tut_cam_start) / TUT_CAM_EASE_US) : 1.0f;
	k = k >= 1.0f ? 1.0f : k * k * (3.0f - 2.0f * k);
	bust_camera_placement const *const f = &a->tut_cam_from;
	a->setup.placement.eye = v3(f->eye.x + (goal.eye.x - f->eye.x) * k, f->eye.y + (goal.eye.y - f->eye.y) * k, f->eye.z + (goal.eye.z - f->eye.z) * k);
	a->setup.placement.target = v3(f->target.x + (goal.target.x - f->target.x) * k, f->target.y + (goal.target.y - f->target.y) * k,
		f->target.z + (goal.target.z - f->target.z) * k);
	a->setup.placement.roll = f->roll * (1.0f - k);
	bust_camera_build(&a->scene.cam, &a->scene.camera, &a->setup.placement);
	a->tut_cam_h = a->tut_cam_from_h + ((f32)TUT_GTE_H - a->tut_cam_from_h) * k;
	a->scene.projection.h = (int)(a->tut_cam_h + 0.5f);
	a->scene.overlay_projection.h = a->scene.projection.h;
}

/* The music under a lesson. First part: it plays on, a little lower, and the round does not chase it afterwards: at the
 * press the round waits for the next place in the music a whole number of bars after where it stood (at least a beat
 * away), counted in on its last three beats, and from there the song counts as that many bars earlier (g_music_shift).
 * Second part, where the chart's place in the song matters: the mixer's FREEZE hold stands the song and the voices, and
 * the round goes on with them. Without a device that plays (a headless run) nothing is waited for. Every pass. */
enum { TUT_DUCK_PERCENT = 70 };

/* The press that ends a first-part lesson: where in the music the round goes on. */
static void tutorial_release(app *const a)
{
	double heard;
	if (a->battle.tutorial != BUST_TUT_SOLO || !a->music || a->headless || !bust_platform_music_heard(&a->plat, &heard)) {
		return;
	}
	double const bar = bust_beat_bar_seconds_of(&a->battle.clock), beat = bar / BUST_BEATS_PER_BAR;
	/* the music's place that is the standing tick's, then whole bars on until it is a beat or more away */
	double at = g_music_shift + ((double)a->battle.clock.tick - a->battle.intro_delay) / BUST_TICKS_PER_SECOND + bust_platform_input_latency(&a->plat);
	int bars = 0;
	while (at < heard + beat && bars < 100000) {
		at += bar;
		bars++;
	}
	a->tut_wait = bars > 0;
	a->tut_wait_at = at;
	a->tut_wait_shift = bar * bars;
}

/* The beats left of the wait (1 on its last beat; 0 when the round is not waiting). */
static int tutorial_count(app *const a)
{
	double heard;
	if (!a->tut_wait || !bust_platform_music_heard(&a->plat, &heard)) {
		return 0;
	}
	double const beat = bust_beat_bar_seconds_of(&a->battle.clock) / BUST_BEATS_PER_BAR, left = a->tut_wait_at - heard;
	return left <= 0.0 ? 0 : (int)(left / beat) + 1;
}

static void tutorial_hold(app *const a)
{
	static bool was;
	bool const live = tutorial_live(a);
	if (a->tut_wait) {
		double heard;
		if (!live || !bust_platform_music_heard(&a->plat, &heard) || heard >= a->tut_wait_at) {
			if (live) {
				g_music_shift += a->tut_wait_shift;   /* the song is that many bars on; the round is where it stood */
			}
			a->tut_wait = false;
		}
	}
	bool const hold = live && (a->tut.frozen || a->tut_wait);
	if (was && !hold) {
		bust_platform_reset_clock();   /* no catch-up frames for the time it stood */
	}
	if (hold && !prompt_up(a)) {
		if (a->battle.tutorial == BUST_TUT_SOLO) {
			bust_platform_set_audio_hold(&a->plat, BUST_MIXER_HOLD_DUCK, TUT_DUCK_PERCENT);
		} else {
			bust_platform_set_audio_hold(&a->plat, BUST_MIXER_HOLD_FREEZE, 0);
		}
	}
	was = hold;
}

/* The Tutorial's first part on the round as it stands (its start, or a restart): the human's dancer alone, the song's whole
 * bars looped under the endless clock, the director from its first step. */
static void tutorial_solo(app *const a)
{
	bust_tutorial_start(&a->tut, &a->battle, a->run_seed);
	a->tut_wait = false;
	a->scene.actor_dark[0] = a->scene.actor_dark[1] = 0;
	if (a->scene.actor_count > 1) {
		a->scene.actor_count = 1;
	}
	u32 const loop = bust_beat_loop_ticks(&a->battle.clock);
	if (a->music && loop) {
		double const t0 = ((double)bust_beat_time(&a->battle.clock, 0) - a->battle.intro_delay) / BUST_TICKS_PER_SECOND;
		bust_music_set_loop(a->music, t0, t0 + (double)loop / BUST_TICKS_PER_SECOND, TUT_LOOP_FADE);
	}
}

static void tutorial_event(app *const a, bust_tut_event const ev)
{
	switch (ev) {
	case BUST_TUT_EV_RELEASE:
		tutorial_release(a);
		break;
	case BUST_TUT_EV_RESUME:
		a->held_block = ~0u;   /* the press that took the lesson away is not the round's (until released: input_read) */
		break;
	case BUST_TUT_EV_ENEMY:
		a->scene.actor_count = 2;
		a->scene.actor_dark[1 - a->battle.human] = 0x80;   /* it comes out of the dark */
		break;
	case BUST_TUT_EV_DUEL:
		/* the second part: the round from its start over what is loaded (restart_round), against the opponent */
		bust_platform_stop_voices(&a->plat);
		stop_ambience(&a->plat);
		bust_battle_tutorial_duel(&a->battle);
		bust_setup_reset_round(&a->setup, &a->battle);
		set_sfx_players(a->setup.sfx, &a->plat, a->battle.stage);
		a->sfx_ctx.sfx = a->setup.sfx;
		start_round_music(a->music, &a->plat, a->music_song, a->battle.stage, &a->music_playing);
		bust_tutorial_duel(&a->tut, &a->battle);
		a->scene.actor_count = 2;
		a->scene.actor_dark[0] = a->scene.actor_dark[1] = 0;
		a->tut_wait = false;
		a->held_block = ~0u;
		break;
	default:
		break;
	}
}

/* RetroAchievements: a round of the original's own kind begins (the select's scene kind), or one the original has not
 * (0: Free Play, the Tutorial, a network round, the attract battle, a round the console or the command line started). */
static void cheevos_kind(app *const a, int const kind)
{
	a->ra_kind = kind;
	a->ra_unfair = false;
}

/* What the original has not and changes the play, as the player is told it: the debug tools' autoplay, a mod, the slot's
 * cheats and handicaps, Story's weighted order; NULL when nothing stands in the way. (The console's forced end marks the
 * run itself.) A new restriction is a line here. */
static char const *cheevos_unfair_why(app const *const a)
{
	if (a->dbg_auto) {
		return "DEBUG AUTOPLAY IS ON";
	}
	if (bust_modfiles_unfair() > 0) {
		return "A MOD IS INSTALLED";   /* one that changes more than texts and textures */
	}
	if (a->progress && bust_mods_any(&a->progress->mods)) {
		return "A CHEAT OR HANDICAP IS ON";
	}
	if (a->progress && a->progress->mods.stage_order != BUST_STAGE_ORDER_ORIGINAL) {
		return "WEIGHTED STAGE ORDER";
	}
	return NULL;
}

/* The player told, once a reason, that the run earns nothing: with a set loaded only (nothing to earn otherwise). */
static void cheevos_tell(app *const a, char const *const why)
{
	if (why != a->ra_told && why && bust_cheevos_app_state_of(a->cheevos) == BUST_CHEEVOS_APP_READY) {
		notice_set("RETROACHIEVEMENTS", bust_tr_plain("THIS RUN EARNS NO ACHIEVEMENTS"), bust_tr_plain(why));
	}
	a->ra_told = why;
}

/* The run in play earns nothing from here to its end. */
static void cheevos_mark(app *const a, char const *const why)
{
	a->ra_unfair = true;
	cheevos_tell(a, why);
}

/* The game's part of the console's memory as it stands (cheevos_map.h): the select sets the scene kind and clears the
 * costumes (SELECT's init), a round has the ladder's values; the screens between keep the last, as the console does.
 * What stands in the way of a fair run is told on the select already, where the player can still go back and change it. */
static void cheevos_game(app *const a)
{
	bust_cheevos_game *const g = &a->ra_game;
	char const *const why = cheevos_unfair_why(a);
	bust_cheevos_page_note(why);
	if (a->fe_active) {
		if (a->fe.screen == BUST_FE_SELECT || a->fe.screen == BUST_FE_VERSUS) {
			cheevos_kind(a, a->fe.screen == BUST_FE_VERSUS ? BUST_KIND_VERSUS : (int)a->fe.kind);
			g->alt_costume[0] = g->alt_costume[1] = 0;
			if (a->ra_kind) {
				cheevos_tell(a, why);
			}
		} else {
			a->ra_told = NULL;   /* the next select tells again */
		}
		g->difficulty = (u8)bust_settings_difficulty(a->settings);
	} else {
		bust_ladder const *const l = &a->battle.ladder;
		g->stage_id = g->loader_stage_id = (u8)l->stage_id;
		g->alt_costume[0] = l->alt_costume[0]; g->alt_costume[1] = l->alt_costume[1];
		g->moveset[0] = l->moveset[0]; g->moveset[1] = l->moveset[1];
		g->cursor = (u8)l->cursor;
		g->difficulty = (u8)l->difficulty;
		if (a->ra_kind && !a->ra_unfair && why) {
			cheevos_mark(a, why);
		}
	}
	g->scene_kind = a->ra_unfair ? 0 : (u16)a->ra_kind;
	g->prompts = bust_settings_show_prompt(a->settings) != 0;
}

/* The page's LOG IN (cheevos_page.h): on the client that runs, or on one started for it; never in an automated run but a
 * test's against its own server, as the start. */
static void cheevos_login(app *const a)
{
	char user[64], password[128];
	/* where the system has a dialog its password managers fill, the fields are typed there: a field's row opens it, its
	 * answer fills the page's fields and logs in */
	bust_cheevos_page_set_system_dialog(bust_platform_has_login_dialog(&a->plat) && !a->headless);
	if (bust_cheevos_page_take_dialog(user)) {
		bust_platform_login_dialog(&a->plat, "RetroAchievements", bust_tr_plain("USER"), bust_tr_plain("PASSWORD"), bust_tr_plain("LOG IN"), bust_tr_plain("BACK"), user);
	}
	if (bust_platform_take_login(&a->plat, user, password)) {
		bust_cheevos_page_set_login(user, password);
		memset(password, 0, sizeof password);
	}
	if (!bust_cheevos_page_take_login(user, password)) {
		return;
	}
	char const *const host = getenv("BUST_RA_HOST");
	if (a->headless || (bust_auto_active() && !(host && *host))) {
		bust_log("ra: no login in an automated run");
	} else if (a->cheevos) {
		bust_cheevos_app_login(a->cheevos, user, password);
	} else {
		a->cheevos = bust_cheevos_app_start(a->settings_path ? a->settings_path : bust_settings_default_path(), bust_version, user, password);
		bust_cheevos_page_bind(a->cheevos);
		if (!a->cheevos) {
			notice_set("RETROACHIEVEMENTS", bust_tr_plain("NO LOGIN FROM THIS DEVICE"), bust_tr_plain("IT HAS NO HTTPS CLIENT THE GAME CAN USE"));
		}
	}
	memset(password, 0, sizeof password);
}

/* After a tick of the round: the round's bytes, and the console's frame judged. */
static void cheevos_round_tick(app *const a)
{
	if (!a->cheevos) {
		return;
	}
	if (a->battle.clock.tick < a->ra_tick) {
		bust_cheevos_round_begin(&a->ra_round);
	}
	a->ra_tick = a->battle.clock.tick;
	bust_cheevos_round_tick(&a->ra_round, &a->battle);
	cheevos_game(a);
	bust_cheevos_app_tick(a->cheevos, &a->ra_game, &a->ra_round);
}

static bool battle_game_frame(app *a, bool const in_pause, int e)
{
	if (a->fx_debug >= 0 && a->battle.clock.tick == 500 && a->battle.ctx.ev_count < BUST_EVENTS_MAX) {
		bust_event *const ev = &a->battle.ctx.ev[a->battle.ctx.ev_count++];
		ev->type = BUST_EV_COMBO_EXPR; ev->player = 0; ev->arg = a->fx_debug;
	}
	/* the announcer's slot for the 1P ending's wait (the original waits for its line to finish) */
	a->battle.voice_reported = !a->headless;
	a->battle.voice_busy = !a->headless && bust_platform_slot_playing(&a->plat, BUST_CUE_REACTION_SLOT);
	if (in_pause) {
		a->battle.clock.tick++;
	} else if (a->dview.active) {
		/* the Dance View (modes 23 / 24): the round's pass with the VIEW overlay's hook in the battle's place */
		a->battle.roam = bust_settings_dancer_roam(a->settings);
		u32 const pad = a->dview_pad | a->dview_latch;
		a->dview_latch = 0;
		if (bust_dview_step(&a->dview, pad, &a->battle, &a->setup)) {
			a->dview_left = true;
			return true;
		}
		/* the song from its start again at its end: the round's opener asks no stop at the end (xa_open's flags 0,
		 * 0x80021988), and nothing here ends with the song as a battle does */
		if (a->music && !music_held && bust_music_finished(a->music)) {
			start_round_music(a->music, &a->plat, a->music_song, a->battle.stage, &a->music_playing);
		}
	} else {
		bust_battle_set_intro_poses(bust_settings_intro_poses(a->settings));
		a->battle.ctx.pad_scan_skip = bust_settings_press_early(a->settings);
		a->battle.roam = bust_settings_dancer_roam(a->settings);
		a->battle.no_finale = bust_settings_fever_skip(a->settings) != 0;   /* FEVER TIME SKIP: the win ends as any other */
		a->battle.loss_prompt = !bust_settings_loss_countdown(a->settings);   /* ON LOSS PROMPT: no countdown */
		BUST_SECT("game", bust_battle_tick(&a->battle));
		cheevos_round_tick(a);
		if (tutorial_live(a)) {
			bust_tutorial_tick(&a->tut, &a->battle);
		}
	}
	if (!in_pause && !a->fe_active) {
		input_log(a);
	}
	if (e == 0 && (a->bat_latch || a->bat_latch2)) {   /* the first tick sampled the latched presses: the next ones see the pad */
		a->bat_latch = a->bat_latch2 = 0;
		bust_battle_set_pad(&a->battle, a->pad_held);
		bust_battle_set_pad2(&a->battle, a->pad2_held);
	}
	stage_tier = bust_stage_tier(a->battle.ctx.score[a->battle.human]);
	{   /* debug: pin the score tier; "1,600:2" is tier 1, then 2 from battle tick 600 */
		static char const *ft = (char const *)1;   /* read once: the loop's every game frame */
		if (ft == (char const *)1) {
			ft = getenv("BUST_FORCE_TIER");
		}
		if (ft && *ft) {
			stage_tier = atoi(ft);
			for (char const *c = strchr(ft, ','); c; c = strchr(c + 1, ',')) {
				if ((u32)atoi(c + 1) <= a->battle.clock.tick && strchr(c, ':')) {
					stage_tier = atoi(strchr(c, ':') + 1);
				}
			}
		}
	}
	if (a->dbg_tier >= 0) {
		stage_tier = a->dbg_tier;   /* debug F6 */
	}
	BUST_SECT("stage fx", bust_stage_fx_tick(&stage_fx, a->battle.stage, stage_tier));
	/* The overlay's per-frame palette cycling runs once per game frame (2 ticks). */
	BUST_SECT("stage anim", bust_stage_anim_frame(&a->setup.anim, &a->setup.stage, a->r, (int)(a->battle.clock.tick / 2), stage_tier));
	/* The overlay's light code runs once per game frame with frame_dt = 2. */
	a->scene.pano.ticks = a->battle.clock.tick;
	a->scene.tier = stage_tier;
	/* stage objects at the dancers' 50 Hz (scene.h smooth_props), but under the PS1 look: the console's 25 */
	a->scene.smooth_props = !ps1_stepped(a);
	a->battle.render_smooth = a->scene.smooth_props;
	BUST_SECT("behaviours", bust_stage_behaviours_tick(&a->setup, &a->battle, a->r, stage_tier));   /* the stage's behaviours and the lights' frame */
	run_ambience(&a->battle, a->setup.sfx, &a->plat, a->dview.active || a->battle.tutorial != BUST_TUT_NONE);
	if (a->battle.music_fade_request > 0) {
		bust_music_fade_start(&music_fade, (u8)a->battle.music_fade_request);
		a->battle.music_fade_request = 0;
	}
	if (a->music && !finale_song_tried && a->battle.song_request < 0 && bust_battle_finale_near(&a->battle)) {
		/* the finale's song opened behind the round's once the round is heading for it, its first sectors made before
		 * its start; a round that never gets there holds one song */
		finale_song_tried = true;
		bust_music_prepare_streamed(a->music, BUST_BATTLE_FINALE_SONG);
	}
	if (a->battle.song_request >= 0) {
		/* The bonus finale's song: base volume * 155 / 127 (DS_FINALE_OPEN). */
		int played = a->music_playing;
		start_round_music(a->music, &a->plat, a->battle.song_request, a->battle.stage, &played);
		song_base = round_base(a->battle.stage) * 155 / 127;
		bust_platform_set_music_volume(&a->plat, song_base);
		a->battle.song_request = -1;
	}
	if (a->music) {
		int fv = song_base;
		bust_music_fade_step fs = bust_music_fade_tick(&music_fade, song_base, &fv);
		if (fs == BUST_FADE_RAMP) {
			bust_platform_set_music_volume(&a->plat, fv);
		} else if (fs == BUST_FADE_HALT) {
			bust_music_stop(a->music);
			a->battle.music_ended = true;
			bust_platform_set_music_volume(&a->plat, song_base);
		}
	}
	int const next = !in_pause && a->prac_state == 0 && a->versus_state == 0 && a->free_state == 0 && a->demo_state == 0 && !a->dview.active
		? step_run(&a->run, &a->battle, &a->setup, a->progress, &a->round_reported) : 0;
	if (next == 2) {
		restart_round(&a->battle, &a->setup, &a->plat, a->music, a->music_song, &a->music_playing, &a->sfx_ctx);
		return true;
	}
	if (next == 1) {
		/* The next opponent: its stage, dancers and song, after the loading page. The last round's song (the finale's)
		 * stops now: playing on, its position became the new round's clock (bust_battle_music_behind), which would start
		 * 18 s in, past the intro and without the HUD. */
		if (a->music) {
			bust_music_stop(a->music);
		}
		a->music_playing = -1;
		round_line = true;
		round_load_begin(&a->setup, &a->battle, a->assets, a->r, &a->plat, a->music, a->music_song, a->battle.ladder.cursor, bust_settings_announce(a->settings));
		return true;
	}
	return false;
}

/* A versus, Free Play or practice round that ended: the select, the prompt, the result screen. */
static void battle_round_ends(app *a)
{
	/* A versus round ended (its WINS / DRAW banner was the result phase): mode18_teardown leaves through mode 31 with
	 * overlay 3 and the next mode 0xf, the two-player select; there is no result screen. */
	/* The port's: the prompt over the stage first (REMATCH / EXIT), the winner's to answer, player 1's on a draw; EXIT is
	 * that leave. */
	if (a->versus_state == 1 && a->battle.phase == BUST_PHASE_DONE && a->net_state == 2 && a->np.watch) {
		net_watch_over(a);   /* a spectator: no prompt, its screen until the next round */
		return;
	}
	if (a->versus_state == 1 && a->battle.phase == BUST_PHASE_DONE) {
		a->versus_state = 2;
		if (a->net_state == 2) {
			net_round_result(a);
		}
		a->pause_owner = a->net_state ? a->np.session.side   /* netplay: each device's own player answers */
			: !(a->battle.ctx.ps[0].flags & 0x200) && (a->battle.ctx.ps[1].flags & 0x200) ? 1 : 0;
		bust_pause_open(&a->vs_prompt);
		a->vs_prompt.frames = BUST_PAUSE_LOCK_FRAMES;   /* no lock: the round is over */
	}
	/* A Free Play round ended: the prompt over the stage (RETRY / EXIT STAGE / QUIT). */
	a->battle.result_hidden = a->free_state == 2 || a->versus_state == 2;   /* the prompt replaces the winner's banner */
	if (a->free_state == 1 && a->battle.phase == BUST_PHASE_DONE) {
		a->free_state = 2;
		bust_pause_open(round_end_prompt(a));
		round_end_prompt(a)->frames = BUST_PAUSE_LOCK_FRAMES;   /* no lock: the round is over */
	}
	/* A lost Story round under ON LOSS PROMPT: the prompt over the stage (RETRY / QUIT), once the battle asks */
	if (a->battle.cd_state == 4 && !a->loss_prompt.active && a->choice == BUST_PAUSE_NONE && a->run.result.state == BUST_RUN_ACTIVE) {
		bust_pause_open(&a->loss_prompt);
	}
	if (a->battle.cd_state != 4) {
		a->loss_prompt.active = false;
	}
	/* The practice song ended: the result screen and its jingle (result_screen, first frame). */
	if (a->prac_state == 2 && a->battle.phase == BUST_PHASE_DONE) {
		s32 const tot = bust_practice_total(&a->battle);
		int const jingle = tot < 0x10e ? (tot < 200 ? 0x4c00 : 0x4c02) : 0x4c01;
		bust_cue const c = { BUST_CUE_REACTION_SLOT, jingle, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 };
		bust_cue_play(&c);
		bust_music_stop(a->music);
		a->prac_choice = 0;
		a->prac_state = 3;
	}
}

/* The continue countdown's two buttons, named under its digit (the port's: the original shows none): the one that dances
 * the stage again (Start) and the one that takes a digit off the count (Cross; Esc too). Each is a target. */
static void countdown_labels(app *const a)
{
	bust_renderer *const r = a->r;
	char const *const retry = bust_tr_id("hud.count.retry", "Retry"), *const faster = bust_tr_id("hud.count.faster", "Speed up");
	enum { GAP = 4, SEP = 18, FACE_W = 22, PLATE_H = 15 };
	int const sw = bust_fe_named_action(r, 0, 0, BUST_FE_ICON_APPLY, false), rw = bust_ui_text_width(retry), fw = bust_ui_text_width(faster);
	int const total = sw + GAP + rw + SEP + FACE_W + GAP + fw;
	int const y = bust_lay_i("hud.banner_y", 2) + 26;
	int x = bust_gfx_width(r) / 2 - total / 2;
	bust_gfx_tile(r, x - 8, y, total + 16, PLATE_H, 0xa0a0a0u, 0, BUST_BLEND_SUBTRACTIVE);
	int const x0 = x;
	bust_fe_named_action(r, x, y + 2, BUST_FE_ICON_APPLY, true);
	x += sw + GAP;
	bust_ui_text(r, x, y + 4, retry, 0xffffffu);
	x += rw;
	bust_hit_add(BUST_HIT_PAD, BUST_PAD_START, x0 - 8, y - 2, x + SEP / 2, y + PLATE_H + 2);
	x += SEP;
	int const x1 = x;
	if (!bust_hud_face(r, a->battle.human, x, y + 1, FACE_W, 13, 4, true)) {
		bust_fe_named_button(r, x + 3, y + 2, BUST_BTN_BOTTOM, true);
	}
	x += FACE_W + GAP;
	bust_ui_text(r, x, y + 4, faster, 0xffffffu);
	bust_hit_add(BUST_HIT_PAD, BUST_PAD_CROSS, x1 - SEP / 2, y - 2, x + fw + 8, y + PLATE_H + 2);
}

/* Practice's hint (the port's), centred along the bottom under the level plates: the pause's button, then what its pause
 * offers (RETRY, the MANUAL). Above the score display's gauge when that is on. A target: a tap is Start. */
static void practice_hint(app *const a)
{
	bust_renderer *const r = a->r;
	char const *const text = bust_tr_id("hud.practice.pause", "Retry or read the manual");
	enum { GAP = 4, PLATE_H = 13 };
	int const sw = bust_fe_named_action(r, 0, 0, BUST_FE_ICON_APPLY, false), tw = bust_ui_text_width(text);
	int const total = sw + GAP + tw;
	int y = bust_gfx_view_bottom(r) - PLATE_H - 1;
	if (bust_settings_show_score(a->settings)) {
		y -= bust_lay_i("hud.gauge", 1) + 2;
	}
	int x = bust_gfx_width(r) / 2 - total / 2;
	int const x0 = x;
	bust_gfx_tile(r, x - 6, y, total + 12, PLATE_H, 0xa0a0a0u, 0, BUST_BLEND_SUBTRACTIVE);
	bust_fe_named_action(r, x, y + 1, BUST_FE_ICON_APPLY, true);
	x += sw + GAP;
	bust_ui_text(r, x, y + 3, text, 0xffffffu);
	bust_hit_add(BUST_HIT_PAD, BUST_PAD_START, x0 - 6, y - 2, x + tw + 6, y + PLATE_H + 2);
}

/* What a battle draws over the scene and its HUD: the effects or the pause menu, the prompts, practice's panels, the demo's word, the help. */
static void battle_overlays(app *a, bool const in_pause)
{
	if (!in_pause) {
		bust_gfx_set_group(a->r, BUST_GROUP_EFFECTS);
		bust_hud_art_draw_fx_rings(a->r, &a->scene, &a->battle);
		bust_hud_art_draw_fx(&a->hud_art, a->r, &a->scene, &a->battle);
		bust_gfx_set_group(a->r, BUST_GROUP_NONE);
	}
	bust_gfx_flat_begin(a->r);   /* the rest is 2D, to the frame's end */
	if (a->dview.active) {
		bust_dview_draw(&a->dview, a->r);   /* the VIEW overlay's menu */
	}
	if (a->prac_state == 2 && bust_ascifont_ready(&a->fe_art.font) && !a->battle.practice_select && !in_pause) {   /* hidden with the HUD */
		bust_practice_screen_draw_play(&a->prac_screen, a->r, &a->fe_art.font, &a->battle);
		if (a->battle.phase == BUST_PHASE_PLAY && !g_con.hide_hud && bust_settings_show_hud(a->settings)) {
			practice_hint(a);
		}
	}
	if (tutorial_live(a) && !in_pause && !g_con.hide_hud) {
		/* the Tutorial: practice's beat bar a prompt row lower (the second row comes up in its place), and the lesson */
		if (bust_battle_hud_part(&a->battle, BUST_TUT_HUD_BAR, a->battle.human) && bust_battle_hud_on(&a->battle) && bust_settings_show_hud(a->settings)) {
			bust_practice_screen_draw_bar(a->r, &a->battle, bust_lay_i("hud.prompt", 1) - bust_lay_i("hud.prompt", 0));
		}
		bust_tutorial_draw(a->r, &a->tut, &a->battle, &a->hud_art);
		/* the count back into the round, on the wait's last three beats, where READY and GO! stand */
		int const count = tutorial_count(a);
		bool const intro = (s32)a->battle.clock.tick < (s32)bust_beat_time(&a->battle.clock, 0);   /* READY and GO! stand there */
		if (count >= 1 && count <= 3 && !a->tut.frozen && !intro && !bust_hud_art_draw_count(&a->hud_art, a->r, count)) {
			char const digit[2] = { (char)('0' + count), 0 };
			bust_hud_word(a->r, bust_gfx_width(a->r) / 2 - 3, bust_lay_i("hud.banner_y", 0), digit, 0x00ffffffu);
		}
	}
	if (!in_pause && a->battle.phase == BUST_PHASE_RESULT && a->battle.cd_state == 1 && !g_con.hide_hud) {
		countdown_labels(a);
	}
	if (a->net_state == 2 && a->np.session_on && a->np.session.clocks && !g_con.hide_hud && bust_settings_show_hud(a->settings)) {
		bust_hud_net_meter(a->r, (bust_session_rtt_now(&a->np.session) + 500u) / 1000u);   /* netplay's connection meter */
	}
	if (a->prac_state == 3 && !a->quit_dlg.active) {
		bust_practice_screen_draw_result(&a->prac_screen, a->r, &a->fe_art.font, a->battle.practice_total, bust_practice_rate(&a->battle),
			a->battle.practice_finish, bust_practice_total(&a->battle), a->prac_choice);
	}
	if (a->prac_state == 2 && bust_practice_select_shown(&a->battle) && !in_pause) {
		bust_practice_screen_draw_level(&a->prac_screen, a->r, &a->fe_art.font, &a->hud_art, a->battle.ctx.ps[a->battle.human].level);
	}
	if (a->demo_state == 1 && bust_ascifont_ready(&a->fe_art.font) && a->battle.clock.tick % 50 >= 25) {
		/* mode7_run: DEMONSTRATION (0x800555c0[language]) in font 2, palette 0, centred at y 0x80, on while
		 * music_clock % 50 >= 25 */
		char const *const demo_text = a->fe_art.demo_text[0] ? a->fe_art.demo_text : bust_label_raw("title.demo");
		int const dox = bust_gfx_origin_x(a->r), doy = bust_gfx_origin_y(a->r);
		bust_ascifont_draw(&a->fe_art.font, a->r, dox, doy, bust_lay_i("title.demo", 0) - bust_ascifont_width(demo_text, 2) / 2, bust_lay_i("title.demo", 1), demo_text, 2, 0);
	}
	/* Practice's MANUAL: the manual over the held round (its list frame covers the stage) */
	bool const manual = a->manual.open && !a->fe_active && bust_ascifont_ready(&a->fe_art.font);
	if (manual) {
		bust_manual_draw(&a->manual, a->r, &a->fe_art, &a->hud_art, &a->fe, ui_ticks);
	}
	{
		char const *hk, *hs = help_target(&a->fe, false, &a->opage, &a->slot_screen,
			help_prompt(a, in_pause), &hk);
		/* the HUD off (SHOW HUD): no HELP button over the stage; the console's `hud off` hides the prompt itself, and so its
		 * help box too. A settings screen over the round keeps both */
		bool const over = a->opage.open || a->slot_screen.open;
		if (manual || (g_con.hide_hud && !over)) {
			hs = NULL;   /* the manual has no rows to describe */
		}
		bool const button = hs && (over || bust_settings_show_hud(a->settings));
		bust_fe_set_help_reserve(hs && bust_settings_menu_help(a->settings) ? bust_fe_help_box_height() + 3 : 0);
		bust_fe_set_help_button(button ? bust_settings_menu_help(a->settings) != 0 : -1);
		/* the pause and the round's own prompts take no BACK (bust_pause_tick: only REALLY QUIT? and the round end's do), nor
		 * does Practice's result (practice_input: RETRY / QUIT), so their bar has none; the manual over Practice's pause has its BACK */
		bust_pause const *const up = prompt_up(a);
		g_bar_no_back = !manual && (up ? !up->ask && !up->end : a->prac_state == 3);
		touch_bar(a->r);
		bool const bar = bust_fe_bar_drawn();
		/* a screen over the stage with no band of its own (the pause, the Free Play prompt): the button in the corner */
		if (button) {
			bust_fe_draw_help_button(&a->fe_art, a->r, bust_gfx_origin_x(a->r), 0);
		}
		if (bust_settings_menu_help(a->settings)) {
			draw_menu_help(a->r, hs, hk, bar);
		}
	}
}

/* Netplay: the battle's clock was held for the other device's decision and makes up for it, a tick or more a pass. The next
 * tick samples the pad as it was at the moment the tick stands for, so that the presses made in the hold keep their
 * places in the bar. `left`: the ticks this pass still runs after it. */
static void net_held_pad(app *const a, int const left)
{
	double const tick_us = 1e6 / BUST_TICKS_PER_SECOND;
	double heard;
	double behind = left;   /* the ticks between that moment and now */
	if (!a->headless && a->music && bust_platform_music_heard(&a->plat, &heard) && heard > 0.0) {
		behind = (heard - g_music_shift - bust_platform_input_latency(&a->plat)) * BUST_TICKS_PER_SECOND + a->battle.intro_delay
			- (double)(a->battle.clock.tick + 1);
	}
	u64 const now = bust_platform_micros();
	bool const last = behind < 1.0;
	u64 at = last ? now : now - (u64)(behind * tick_us);
	at = at > a->net_replay_us ? at : a->net_replay_us;   /* never back: a button let go would read as pressed again */
	bust_battle_set_pad(&a->battle, bust_pad_log_tick(&a->net_pads, a->net_replay_us, at) | a->bat_latch);
	a->net_replay_us = at;
	if (last) {
		a->net_replay = false;
	}
}

/* A battle's pass: the game frames that passed, then the picture. */
/* The PS1 look: the console draws a battle (a round, practice, the Dance View) once a game frame (its main loop waits
 * VSync(clock_mode), every battle mode's init storing 2: decomp/overlays.md "The picture's rate"), so a pass that moved
 * the clock onto a game frame's second tick, or that draws again while the running clock is there (`second`), draws nothing and the last picture stays (the clock still runs; the dancers,
 * the camera and the stage are shown as the even tick left them, where the oracles match). A held clock (the pause, a
 * prompt) draws as usual; a capture and a headless run draw every tick. */
static bool ps1_hold(app const *a, bool const second)
{
	/* a step of the debug freeze is drawn whatever its pass: the freeze keeps that pass's picture */
	bool const stepping = a->dbg_step > 0 || a->dbg_refreeze;
	return second && console_pace(a) && !a->headless && !a->shot && a->battle_drawn && !a->end_dlg.active && !stepping;
}

/* The heard clock (.claude/docs/engine/ARCHITECTURE.md "The heard clock"): in a round's play the battle's clock is the music as it
 * reaches the speaker, less a press's latency, so a press made on the beat that is heard is read on that beat. The
 * frame clock alone ran it from the moment the song was written to the device, ahead of the sound by everything between
 * the mixer and the speaker. A pass whose game frames would put the clock more than a tick past that runs fewer of them
 * (the clock waits for the sound; it never goes back), one more than a tick behind runs one more (the frame clock and the
 * device's drift apart slowly). Off in a capture or a headless run, and without a device. */
static int heard_clock(app *a, int elapsed, bool const in_pause)
{
	g_heard_ahead = 0;
	if (a->headless || a->shot || in_pause || !a->music || music_held || a->end_dlg.active || !a->battle.running
		|| a->battle.phase != BUST_PHASE_PLAY) {
		return elapsed;
	}
	double heard;
	if (!bust_platform_music_heard(&a->plat, &heard) || heard <= 0.0) {
		return elapsed;
	}
	s32 const target = (s32)((heard - g_music_shift - bust_platform_input_latency(&a->plat)) * BUST_TICKS_PER_SECOND) + a->battle.intro_delay;
	s32 const ahead = (s32)a->battle.clock.tick + elapsed - target;
	g_heard_ahead = ahead;
	if (ahead > 1) {
		elapsed -= ahead - 1 < elapsed ? ahead - 1 : elapsed;
	} else if (ahead < -1) {
		elapsed++;   /* behind (the frame clock and the sound's drift apart): a game frame more, one a pass */
	}
	return elapsed;
}

/* A round's picture as it stands (the battle's pass, and the debug freeze drawing the frozen state again: one code): the
 * scene with its HUD (not under the pause, a held picture's excepted), the overlays and the prompt up, the finale's skip
 * fade, the frame's end, the debug keys' line, the settings screen over it. */
static void battle_picture(app *a, bool const in_pause, bool const held)
{
	if (a->scene.draw_sub > 0.0f) {   /* the lights at the drawn time, from the frame before's toward this one's (lagging a frame) */
		bust_scene_blend_lights(&a->scene, ((f32)(a->battle.clock.tick - a->scene.light_tick) + a->scene.draw_sub) * 0.5f);
	}
	draw_battle_scene(a, (!in_pause || held) && !g_con.hide_hud && !a->dview.active);
	bust_scene_unblend_lights(&a->scene);
	BUST_SECT("overlays", battle_overlays(a, in_pause && !held));
	int fade = 0;
	{   /* a skipped finale fades to black: the whole frame less a growing grey (the GPU's subtractive mode) */
		fade = bust_battle_skip_fade(&a->battle);
		if (fade > 0) {
			bust_poly p;
			bust_poly_quad(&p, 0.0f, (f32)bust_gfx_view_top(a->r), (f32)bust_gfx_width(a->r), (f32)bust_gfx_view_bottom(a->r));
			bust_poly_flat(&p, (u8)fade, (u8)fade, (u8)fade, 0);
			p.blend = BUST_BLEND_SUBTRACTIVE;
			bust_gfx_submit(a->r, &p);
		}
	}
	end_frame(a->r);
	if ((!in_pause || held) && !g_con.hide_hud && fade == 0 && !a->dview.active) {
		bust_hud_draw(a->r, &a->battle, a->settings);   /* the HUD goes with the fade */
	}
	/* the debug keys' state (F5 / F6 / F7), hidden with the HUD */
	if ((a->dbg_auto || a->dbg_freecam || a->dbg_tier >= 0) && !g_con.hide_hud && bust_settings_show_hud(a->settings)) {
		char dl[64];
		snprintf(dl, sizeof dl, "%s%s%s%s", a->dbg_auto ? bust_text("notice.auto") : "", a->dbg_auto ? auto_level_name(a->dbg_auto_level) : "", a->dbg_freecam ? bust_text("notice.free_cam") : "", a->dbg_tier >= 0 ? bust_text("notice.tier") : "");
		if (a->dbg_tier >= 0) {
			size_t n = strlen(dl); snprintf(dl + n, sizeof dl - n, "%d", a->dbg_tier);
		}
		bust_lay_frame const lf = bust_lay_frame_of(a->r);
		bust_hud_text(a->r, bust_lay_x("notice.debug_keys", 0, &lf) - (int)strlen(dl) * 3, bust_lay_y("notice.debug_keys", 1, &lf), dl, 0x0000ffffu);
	}
}

/* A round's pass; false when it drew nothing (the PS1 look's held picture). */
/* The director does not place the camera: the debug free camera, the Tutorial's fixed one, or the Dance View's own. */
static bool camera_held(app const *const a)
{
	return a->dbg_freecam || tutorial_cam(a) || (a->dview.active && bust_dview_places_camera(&a->dview));
}

/* The Dance View ends (view_mode_update's QUIT). */
static void dance_view_leave(app *const a)
{
	a->dview_quit = false;
	a->dview_left = false;
	a->dview_latch = 0;
	a->view_dlg.active = false;
	a->dview.active = false;
	a->setup.dview = false;
	bust_music_stop(a->music);
	a->scene.actor_count = 2;
	bust_fe_init(&a->fe, a->progress ? &a->progress->records : NULL, true);
	bust_fe_open_dance_view(&a->fe);   /* the port's: its own select, as the other modes' QUIT (the original: the title) */
	a->fe_active = true;
}

/* The page goes: the next pass draws the round. */
static void round_uncover(app *const a)
{
	round_covered = false;
	bust_loading_page_close(&loading_page, a->r);
}

/* Whether the page stays for another pass: the round's clock is in the ticks it covers, and runs (a round that something
 * holds is shown as it stands). */
static bool round_stays_covered(app const *const a, bool const held)
{
	return !held && (a->battle.running || a->dview.active) && !a->net_paused && !a->net_hold && !a->net_stall_us && a->battle.clock.tick < BUST_ROUND_COVERED_TICKS;
}

static bool battle_frame(app *a, int elapsed)
{
	/* The pause menu (mode substate 100, 0x8001f318): only the camera driver (0x80018634) and the stage's draw
	 * (0x80037af8) run besides the menu; the beat handler, the turn handlers (which draw the dancers) and the HUD stop.
	 * music_clock, a vblank count, goes on. */
	/* practice's result (the song ended) is drawn as the pause: the dancers gone, the stage and the camera going on (the
	 * port's: the original's result screen stands over the stage as it stopped) */
	/* the console's `hold`: the round stands as under the pause (the clock runs the camera and the stage on, the beat and
	 * the dancers stand, the music and the voices are held where they are), the dancers and the HUD still drawn and no
	 * prompt; on its release the clock goes back to where it stood, so the beat meets the song again */
	static bool held_was;
	static u32 held_tick;
	bool const held = g_con.hold && a->battle.running && !a->pause.active && a->prac_state != 3;
	if (held != held_was) {
		if (held) {
			held_tick = a->battle.clock.tick;
		} else {
			a->battle.clock.tick = held_tick; bust_platform_reset_clock();
		}
		bust_platform_set_audio_hold(&a->plat, held ? BUST_MIXER_HOLD_FREEZE : BUST_MIXER_HOLD_NONE, 0);
		held_was = held;
	}
	bool const in_pause = a->pause.active || a->prac_state == 3 || held || a->net_gone.active;   /* the other player's gone: the round stops */
	/* The Dance View is a round's pass like any other: its stage, sky, lights, scripts, camera and song run as a battle's
	 * do. What differs is the tick (battle_game_frame), the clock (its own, not the song's), who may place the camera
	 * (camera_held) and what is drawn over the scene (battle_picture). */
	bool const view = a->dview.active;
	if (view && a->dview_quit) {
		dance_view_leave(a);
		return true;
	}
	/* the Tutorial: the pass's presses and ticks to its director; a lesson up, no game frame passes */
	if (tutorial_live(a)) {
		tutorial_event(a, bust_tutorial_frame(&a->tut, &a->battle, a->pause.active ? 0 : elapsed, a->tut_pressed, a->tut_confirm));
	}
	a->tut_pressed = 0;
	a->tut_confirm = false;
	for (int p = 0; p < BUST_MAX_PLAYERS; p++) {   /* a dancer's fade out of the dark, half a second */
		int const d = a->scene.actor_dark[p] - 5 * (elapsed > 0 ? elapsed : 0);
		a->scene.actor_dark[p] = (u8)(d > 0 && tutorial_live(a) ? d : 0);
	}
	tutorial_hold(a);
	bool const lesson = tutorial_live(a) && (a->tut.frozen || a->tut_wait);
	a->scene.dancers_hidden = in_pause && !held;
	a->scene.broken = a->progress && a->progress->mods.broken;   /* CHEATS > BROKEN MODE: the bodies move, their meshes do not animate */

	/* Drawn between ticks (battle.h render_sub): the smooth presets draw the motion at the draw's own time, the part of a
	 * tick past the clock's; a capture, a headless run and the debug freeze draw on the ticks. */
	bool const between = scene_between_ticks(a);
	/* drawn between ticks only while the clock moves: a held clock (the round end's prompt, a stall) would draw a part of
	 * a tick it never reaches, then fall back to the tick */
	static bool clock_moving;
	u32 const clock_before = a->battle.clock.tick;
	/* The dancers play what the battle commanded; the keyframe follows the
	 * clock, so the dance is on the music's beat. Drawn between ticks they are posed after the clock moved, at the drawn
	 * time (posed before it, a game frame's pass would draw a tick back from the pass before). */
	if (!in_pause && !between) {
		BUST_SECT("pose", pose_dancers(&a->setup, &a->battle));
	}
	/* the debug freeze's step (N, the console's step): exactly its game frames, never forwarded to the music */
	bool const stepping = a->dbg_step > 0 || a->dbg_refreeze;
	speed_music(a->music, &a->plat, &a->battle);
	if (!stepping && !music_sped && !lesson && !view) {
		elapsed = heard_clock(a, elapsed, in_pause);
	}
	/* With music, the song's own position is the clock (the original builds the chart's beat table from the song's start,
	 * so the bar follows the music): after a stall the clock catches up by the ticks it fell behind, run in this pass. */
	if (a->music && !in_pause && !music_held && !music_sped && !stepping && !lesson && !view) {
		double heard;
		bool const live = !a->headless && !a->shot && bust_platform_music_heard(&a->plat, &heard);
		int const behind = bust_battle_music_behind(&a->battle, (live ? heard - bust_platform_input_latency(&a->plat) : bust_music_position(a->music)) - g_music_shift);
		if (behind > elapsed) {
			elapsed = behind;
		}
	}
	/* The beat clock advances by the frames that passed, so a slow
	 * frame does not lose time. */
	/* Every tick a pass runs is posed on the tick and moves the camera, in that order, the pass's last one too: the
	 * attacks' game frames, the clip events and the cue rolls take the game's one rand() after the stage's hooks of the
	 * same tick, and the camera's director takes its draws after them and reads that tick's dancers. Where a pass ends
	 * then changes nothing (the last tick's camera before the next pass's pose would swap the director's draws with the
	 * dancers' on a tick where both draw), so a round is the same at any draw rate and speed. The between-ticks pose
	 * below only draws the motion (the tick's attacks have stepped: battle_setup.c tick_posed). */
	a->setup.cam_owned = camera_held(a);
	a->setup.draws_between = between;
	int cam_stepped = 0;
	if (lesson) {
		elapsed = 0;
	}
	if (a->net_hold) {   /* netplay: a rematch waits for the instant both devices start the song */
		if (net_start_ready(a)) {
			a->net_hold = false;
			start_round_music(a->music, &a->plat, a->music_song, a->battle.stage, &a->music_playing);
			bust_net_pace_reset(&a->net_pace);
			bust_session_playing(&a->np.session);
		}
		elapsed = 0;
	}
	if (a->net_paused) {   /* netplay: a drop; both devices go on at the host's instant */
		u64 const go = bust_session_go_at(&a->np.session);
		if (go && bust_platform_micros() >= go) {
			net_pause_end(a);
		} else {
			elapsed = 0;
		}
	}
	for (int e = 0; e < elapsed; e++) {
		if (!in_pause && bust_battle_net_waits(&a->battle)) {
			bust_battle_tick(&a->battle);   /* netplay: the other side's decision is late; the clock holds (counted), the music runs on */
			if (!a->net_stall_us) {
				a->net_stall_us = bust_platform_micros();
				if (!a->net_replay) {   /* a press no tick has sampled goes into the log */
					a->net_replay_us = 0;
					bust_pad_log_clear(&a->net_pads);
					bust_pad_log_add(&a->net_pads, 1, a->pad_held, a->bat_latch);   /* the pad as the hold found it, for whichever tick is first */
					a->bat_latch = 0;
				}
			}
			break;
		}
		if (a->net_stall_us) {
			u64 const held = bust_platform_micros() - a->net_stall_us;
			if (held >= NET_HELD_LOG_US) {
				bust_log("net: the clock held %u ms at tick %u for the other side's decision", (unsigned)(held / 1000), a->battle.clock.tick);
			}
			a->net_stall_us = 0;
			a->net_replay = true;
		}
		if (a->net_replay) {
			net_held_pad(a, elapsed - 1 - e);
		}
		bool ended = false;
		BUST_SECT("tick", ended = battle_game_frame(a, in_pause, e));
		bust_sect_tag = a->battle.clock.tick;
		if (ended) {
			break;
		}
		a->battle.render_sub = 0.0f;
		if (!in_pause && a->battle.running) {
			BUST_SECT("pose", pose_dancers(&a->setup, &a->battle));
		}
		a->setup.cam_owned = camera_held(a);
		BUST_SECT("camera", bust_setup_step_camera(&a->setup, 1));
		cam_stepped++;
		tutorial_hold(a);
		if (tutorial_live(a) && a->tut.frozen) {   /* a lesson began on this tick: the round stands from here */
			elapsed = cam_stepped;
			break;
		}
	}
	if (a->dview_left) {
		dance_view_leave(a);
		return true;
	}
	if (elapsed > 0) {
		clock_moving = a->battle.clock.tick != clock_before;
	}
	if (a->end_dlg.active || (tutorial_live(a) && (a->tut.frozen || a->tut_wait))) {
		clock_moving = false;
	}
	/* under the pause too: its clock runs the camera and the stage on, drawn between ticks as in play (on the ticks alone
	 * they stepped at the game's rate) */
	a->battle.render_sub = between && clock_moving ? bust_platform_game_fraction() : 0.0f;
	{   /* what the shader effects see of the round, at the drawn time (app/fx_state.h) */
		static bust_fx_watch watch;
		f32 st[BUST_GL_FX_STATE];
		bust_fx_state_round(&watch, &a->battle, st);
		bust_shaders_set_state(st);
	}
	if (!in_pause && between && a->battle.running) {
		BUST_SECT("pose", pose_dancers(&a->setup, &a->battle));
	}
	a->scene.draw_sub = a->battle.render_sub;
	if (a->scene.draw_sub > 0.0f && a->scene.stage_world_on) {   /* a glTF set's own animation at the drawn time */
		bust_stage_world_at(&a->setup, (f64)a->battle.clock.tick + (f64)a->scene.draw_sub);
	}
	if (!view) {
		battle_round_ends(a);
	}
	/* The camera's playhead moves with the same clock (the ticks a round's restart broke off; else none: the eye's glide at
	 * the drawn time); the free camera owns the camera while it is on. */
	a->setup.cam_owned = camera_held(a);
	bust_setup_step_camera(&a->setup, elapsed - cam_stepped);
	tutorial_camera(a);
	if (view && bust_dview_places_camera(&a->dview) && !a->dbg_freecam) {
		bust_dview_camera(&a->dview, &a->setup);   /* its free orbit, or one of the port's own shots */
	}
	a->battle.autoplay = a->dbg_auto ? a->dbg_auto_level : BUST_AUTO_OFF;
	if (a->dbg_freecam) {
		freecam_step(&a->plat, elapsed, &a->fc, &a->setup, &a->scene);
	}
	release_round_music(a->music, &a->plat, &a->battle);
	if (round_covered) {
		loading_frame(a);
		if (!round_stays_covered(a, in_pause || lesson)) {
			round_uncover(a);
		}
		return true;
	}
	if (ps1_hold(a, ps1_second(a, (a->battle.clock.tick & 1u) && clock_moving))) {
		return false;
	}
	a->battle_drawn = true;
	BUST_SECT("picture", battle_picture(a, in_pause, held));
	return true;
}

/* Importing the game data (Android: .claude/docs/engine/ANDROID.md "Importing the game data"): the picker's answer starts the
 * import (app/game_import.h); while it runs the pass draws its progress over black and the menus take no input; when the
 * pack is in place the app starts again on it. Without game data at the start the picker is offered once. True while the
 * pass is the import's. */
static bool g_importing;
/* An import that failed: TRY AGAIN? (YES first: the picker again; NO: the menus), over NOT IMPORTED, why (a text key,
 * or NULL), and where an import is made later. BUST_IMPORT_FAIL=<key> opens it at the first front-end pass, as a failed
 * import with that reason would (the prompt's check off Android). */
static void import_failed(app *const a, char const *const reason)
{
	bust_pause *const d = &a->import_dlg;
	snprintf(d->title, sizeof d->title, "%s", bust_text("import.try_again"));
	snprintf(d->info[0], sizeof d->info[0], "%s", bust_text("import.failed"));
	snprintf(d->info[1], sizeof d->info[1], "%s", reason ? bust_text(reason) : "");
	snprintf(d->info[2], sizeof d->info[2], "%s", bust_text("import.later"));
	snprintf(d->info[3], sizeof d->info[3], "%s", bust_text("import.where"));
	snprintf(d->info[4], sizeof d->info[4], "%s", bust_text("import.row"));
	d->info_count = 5;
	bust_pause_open(d);
	d->choice = 0;
}
static bool import_pass(app *a)
{
	if (!BUST_MACHINE_IMPORT) {
		return false;
	}
	static bool offered, fail_env;
	static u64 done_at;
	if (!fail_env && a->fe_active) {
		fail_env = true;
		char const *const e = getenv("BUST_IMPORT_FAIL");
		if (e && *e) {
			import_failed(a, e);
		}
	}
	if (!offered && !a->headless && bust_platform_mobile() && !bust_region_detected() && a->fe_active) {
		offered = true;
		char dest[1100], work[1100], src[1100];
		if (bust_bundled_pack_find(src, sizeof src, NULL) && bust_platform_import_paths(&a->plat, dest, sizeof dest, work, sizeof work)) {
			bust_infof("import: the bundled pack into %s\n", dest);   /* a prepared package (app/bundled_pack.h): no picker */
			bust_import_start(BUST_IMPORT_BUNDLED, -1, BUST_BUNDLED_PACK_NAME, dest, work);
		} else {
			notice_set(bust_tr_text("import.none"), bust_tr_text("import.pick"), NULL);
			bust_platform_pick_game_data(&a->plat);
		}
	}
	if (a->want_import) {
		a->want_import = false;
		bust_platform_pick_game_data(&a->plat);
	}
	int fd = -1;
	char name[256];
	if (bust_platform_take_picked(&a->plat, &fd, name, sizeof name)) {
		char dest[1100], work[1100], src[64];
		if (fd < 0) {
			notice_set(bust_tr_text("import.none"), bust_tr_text("import.how"), NULL);
		} else if (!bust_platform_import_paths(&a->plat, dest, sizeof dest, work, sizeof work)) {
			bust_import_close_fd(fd);
		} else {
			snprintf(src, sizeof src, "fd:%d", fd);   /* the picked document, read through its descriptor (no path in shared storage) */
			bust_infof("import: %s into %s\n", name, dest);
			if (!bust_import_start(src, fd, name, dest, work)) {
				bust_import_close_fd(fd);
			}
		}
	}
	int done = 0, total = 0;
	char const *reason = NULL;
	bust_import_phase const ph = bust_import_status(&done, &total, &reason);
	if (ph == BUST_IMPORT_PHASE_IDLE) {
		g_importing = false; return false;
	}
	if (ph == BUST_IMPORT_PHASE_FAILED) {
		bust_errorf("import: %s\n", reason ? bust_text(reason) : "failed");
		import_failed(a, reason);
		bust_import_reset();
		g_importing = false;
		return false;
	}
	g_importing = true;
	char line[96] = "";
	if (ph == BUST_IMPORT_PHASE_PACKING && total > 0) {
		snprintf(line, sizeof line, "%s %d / %d", bust_tr_text("import.packing"), done, total);
	} else if (ph == BUST_IMPORT_PHASE_COPYING && total > 0) {
		snprintf(line, sizeof line, "%s %d / %d MB", bust_tr_text("import.copying"), done, total);
	} else {
		snprintf(line, sizeof line, "%s", bust_tr_text(ph == BUST_IMPORT_PHASE_DONE ? "import.done" : ph == BUST_IMPORT_PHASE_EXTRACTING ? "import.reading" : "import.checking"));
	}
	if (strcmp(g_notice[1], line) || !g_notice_until) {
		notice_set4(bust_tr_text("import.title"), line, bust_tr_text("import.wait"), bust_tr_text("import.language"));
	} else {
		g_notice_until = bust_platform_micros() + 7000000u;   /* the same words: kept up, not logged again */
	}
	g_touch.ctx = BUST_TOUCH_CTX_NONE;
	bust_gfx_begin(a->r, 0x00000000u);
	end_frame(a->r);
	if (ph == BUST_IMPORT_PHASE_DONE) {
		u64 const now = bust_platform_micros();
		if (!done_at) {
			done_at = now; bust_infof("import: done, starting again\n");
		} else if (now - done_at > 1500000u) {
			done_at = 0; bust_platform_restart(&a->plat);
		}
	}
	return true;
}

/* What the pass draws. */
static void loop_draw(app *a, int const elapsed)
{
	g_save_mark_assets = a->assets;
	if (import_pass(a)) {
		net_background();   /* a room or a link waiting on the other device stays alive; the select waits for the content */
		a->held = false; return;
	}
	net_pass(a);
	a->held = false;
	if (g_ctrl_screen) {
		ctrl_draw(a);
		return;
	}
	g_touch_bar_off = tutorial_live(a) && a->tut.frozen && !prompt_up(a);
	/* the manual over a round (Practice's MANUAL): its dancer cards' portraits, which the round's release took, while it is up
	 * (before the frame: an upload or a free inside one is not every back end's) */
	if (a->manual.open && !a->fe_active) {
		bust_fe_art_ensure_portraits(&a->fe_art, a->r);
	} else {
		bust_fe_art_release_portraits(&a->fe_art, a->r);
	}
	if (!a->fe_active) {
		a->fe_song = -2; a->fe_faded_song = -3; a->fe_fading = false;
	}
	if (a->lang_reload) {   /* the language's load follows at the next pass */
		char const *const wait = bust_ascifont_has(',', 2) ? bust_tr_text("notice.loading_please_hold") : bust_tr_text("notice.loading_please_hold_dot");
		bust_gfx_begin(a->r, 0);
		bust_gfx_flat_begin(a->r);
		bust_fe_draw_wait(&a->fe_art, a->r, &a->fe_art.font, ui_ticks, bust_tr(wait));
		end_frame(a->r);
		return;
	}
	a->battle.render_sub = 0.0f;   /* battle_frame's own: the other screens pose on the ticks */
	a->scene.draw_sub = 0.0f;
	a->fe.draw_sub = a->fe_active && scene_between_ticks(a) ? bust_platform_game_fraction() : 0.0f;   /* the menus' moves between ticks */
	if (round_covered && (a->fe_active || a->credits_active)) {
		round_uncover(a);   /* the round was left behind its page */
	}
	if (a->fe_active) {
		draw_frontend(a, elapsed);
		shader_test_step(a);   /* the BENCHMARK's next step, its screen's frame now shown */
	} else if (a->credits_active) {
		draw_credits(a);
	} else if (loading_page.active && !round_covered) {
		draw_loading(a, elapsed);
	} else if (a->prac_state == 1) {
		if (!draw_practice_idle(a, elapsed)) {
			a->held = true; return;
		}
	} else if (!battle_frame(a, elapsed)) {
		a->held = true; return;
	}   /* a held picture (the PS1 look): nothing drawn this pass */
	if (a->fe_active || a->credits_active || loading_page.active) {
		a->battle_drawn = false;   /* another screen: a round's first picture is never a hold */
	}
	show_fps(a->r, a->settings);   /* every screen's, over everything */
}

/* BUST_MEM_LOG=TICK: once, when a round's clock reaches TICK, the GPU memory the Vulkan back end holds, block by block
 * (RESOURCES.md "Memory"). */
static void mem_log(app *const a)
{
	static int at = -2;
	if (at == -2) {
		char const *const e = getenv("BUST_MEM_LOG");
		at = e && *e ? atoi(e) : -1;
	}
	if (at < 0 || a->fe_active || !a->battle.running || a->battle.clock.tick < (u32)at) {
		return;
	}
	at = -1;
#ifdef BUST_VULKAN
	bust_vk_memory_report(bust_gfx_vk(a->r));
#endif
}

/* BUST_GPU_MESH_CHECK=1: every 250 battle ticks the scene as it stands is drawn again with the mesh pass on the CPU and
 * with it on the GPU (scene.h bust_scene.gpu_mesh), and the two frames are compared: the log's `mesh check:` line counts
 * the pixels that differ (a path instead of 1 also keeps the first pair of frames that differs widely). One run, one state,
 * so it holds on a machine whose runs do not repeat (a device's sound clock);
 * tests/test_gpu_mesh.c is the same comparison for the suite. */
static void gpu_mesh_check(app *a)
{
	static int on = -1;
	static u32 next;
	if (on < 0) {
		char const *e = getenv("BUST_GPU_MESH_CHECK"); on = e && *e && *e != '0';
	}
	if (!on || a->fe_active || !a->battle.running || a->battle.clock.tick < next) {
		return;
	}
	next = a->battle.clock.tick + 250;
	bool const was = a->scene.gpu_mesh, measured = a->scene.measure_meshes;
	a->scene.gpu_mesh = true;
	if (!bust_gfx_mesh_capable(a->r)) {
		bust_infof("mesh check: this renderer has no GPU meshes\n"); a->scene.gpu_mesh = was; return;
	}
	size_t const n = (size_t)bust_gfx_pixel_width(a->r) * (size_t)bust_gfx_pixel_height(a->r);
	u32 *const cpu = bust_alloc(n * sizeof(u32));
	if (!cpu) {
		a->scene.gpu_mesh = was; return;
	}
	a->scene.measure_meshes = false;
	size_t d1 = 0, d12 = 0, d48 = 0;
	int faces = 0;
	for (int pass = 0; pass < 3; pass++) {   /* the CPU's twice (both compared frames follow a frame of this kind), then the GPU's */
		a->scene.gpu_mesh = pass == 2;
		bust_gfx_begin(a->r, 0);
		bust_scene_render(&a->scene, a->r);
		bust_setup_draw_attacks(&a->setup, a->r, &a->battle);
		bust_gfx_end(a->r);
		u32 const *const px = bust_gfx_pixels(a->r);
		if (pass == 1) {
			memcpy(cpu, px, n * sizeof(u32));
		}
		if (pass != 2) {
			continue;
		}
		faces = bust_gfx_mesh_drawn(a->r);
		for (size_t i = 0; i < n; i++) {
			int d = 0;
			for (int sh = 0; sh <= 16; sh += 8) {
				int e = (int)((cpu[i] >> sh) & 0xff) - (int)((px[i] >> sh) & 0xff);
				if (e < 0) {
					e = -e;
				}
				if (e > d) {
					d = e;
				}
			}
			d1 += d > 1;
			d12 += d > 12;
			d48 += d > 48;
		}
	}
	bust_infof("mesh check: tick %u, %d faces on the GPU: %u of %u pixels differ from the CPU's mesh pass by more than 1, %u by more than 12, %u by more than 48\n",
		a->battle.clock.tick, faces, (unsigned)d1, (unsigned)n, (unsigned)d12, (unsigned)d48);   /* %u: MinGW's printf has no %zu */
	{   /* BUST_GPU_MESH_CHECK=<path>: the first pair of frames that differs on a thousandth of the pixels, as <path>_cpu.png and <path>_gpu.png */
		static bool wrote;
		char const *const e = getenv("BUST_GPU_MESH_CHECK");
		if (!wrote && e && strlen(e) > 1 && d1 > n / 1000) {
			char path[600];
			snprintf(path, sizeof path, "%.580s_cpu.png", e);
			write_png(path, cpu, bust_gfx_pixel_width(a->r), bust_gfx_pixel_height(a->r));
			snprintf(path, sizeof path, "%.580s_gpu.png", e);
			write_png(path, bust_gfx_pixels(a->r), bust_gfx_pixel_width(a->r), bust_gfx_pixel_height(a->r));
			wrote = true;
		}
	}
	bust_free(cpu);
	a->scene.gpu_mesh = was;
	a->scene.measure_meshes = measured;
}

/* The drawn frame's notices and shots; true when a capture run ends here. */
static bool loop_finish(app *a)
{
	net_flush(a);
	if (!a->data_noticed && bust_content_data_problems()) {   /* once, over the first screen: the log has the lines */
		a->data_noticed = true;
		notice_set(bust_tr_text("notice.game_data_problem"), bust_tr_text("notice.made_for_another_version_or_not_whole"),
			bust_tr_text("notice.pack_or_import_the_game_data_again"));
	}
	if (a->fe.versus_locked) {   /* the 2 player row chosen with nobody to play it: what it needs */
		a->fe.versus_locked = false;
		notice_set(bust_tr_text("notice.versus_needs"), bust_tr_text("notice.versus_connect"), bust_tr_text("notice.versus_or_keyboard"));
	}
	if (a->fe.no_dancers) {
		a->fe.no_dancers = false;
		notice_set(bust_tr_text("notice.no_characters"), bust_tr_text("notice.no_game_data_was_found"), bust_tr_text("notice.point_the_game_at_a_disc_dump_or_a_pack"));
	}
	if (a->auto_shot[0]) {   /* the automation script's shot(path) */
		write_png(a->auto_shot, bust_gfx_pixels(a->r), bust_gfx_pixel_width(a->r), bust_gfx_pixel_height(a->r));
		printf("wrote %s\n", a->auto_shot);
#ifdef BUST_VULKAN
		/* BUST_SHOT_SHOWN set: the window's picture as a present draws it beside it, <path>.shown.png */
		char const *const beside = getenv("BUST_SHOT_SHOWN");
		if (beside && *beside && bust_gfx_vk(a->r)) {
			int sw = 0, sh = 0;
			u32 *const sp = bust_platform_read_vk(&a->plat, bust_gfx_vk(a->r), &sw, &sh);
			char path[sizeof a->auto_shot + 16];
			snprintf(path, sizeof path, "%s.shown.png", a->auto_shot);
			if (sp) {
				write_png(path, sp, sw, sh); printf("wrote %s (%d x %d)\n", path, sw, sh); bust_free(sp);
			}
		}
#endif
		a->auto_shot[0] = 0;
	}
	if (a->shot && a->frame == (a->shot_frame >= 0 ? a->shot_frame : a->fe_active && a->frames > 0 ? a->frames - 1 : 0)) {
		write_png(a->shot, bust_gfx_pixels(a->r), bust_gfx_pixel_width(a->r), bust_gfx_pixel_height(a->r));
		printf("wrote %s\n", a->shot);
		/* BUST_SHOT_SHOWN=FILE: what the software renderer shows as well, the flat layer's buffer when the frame has one
		 * (gfx.h): the shot itself is the frame read back, at the frame's resolution */
		char const *const shown = getenv("BUST_SHOT_SHOWN");
		if (shown && *shown && !bust_gfx_screen_layer(a->r)) {
			int sw = 0, sh = 0;
			u32 const *sp = bust_gfx_present_pixels(a->r, &sw, &sh);
			if (sp) {
				write_png(shown, sp, sw, sh); printf("wrote %s (%d x %d)\n", shown, sw, sh);
			}
		}
#ifdef BUST_VULKAN
		/* under Vulkan: the window's picture as a present draws it (a shader effect's post and screen stages, the layers) */
		if (shown && *shown && bust_gfx_vk(a->r)) {
			int sw = 0, sh = 0;
			u32 *sp = bust_platform_read_vk(&a->plat, bust_gfx_vk(a->r), &sw, &sh);
			if (sp) {
				write_png(shown, sp, sw, sh); printf("wrote %s (%d x %d)\n", shown, sw, sh); bust_free(sp);
			}
		}
#endif
		if (a->shot_frame >= 0) {
			return true;   /* a capture run ends with its shot */
		}
	}
	if ((a->shot && a->shot_frame >= 0) || g_con.speed == BUST_SPEED_MAX) {
		/* a capture, or a run of one game frame a loop: every texture plane wanted is in before the next frame, so the
		 * frames do not depend on the pace of TEXTURE UPSCALING's threads */
		bust_gfx_upscale_finish(a->r);
	}
	gpu_mesh_check(a);
	mem_log(a);
	return false;
}

/* What one pass's input steps hand on. */
typedef struct pass_input {
	bust_input_map const *map;   /* the slot's bindings */
	bool menu_ctx;               /* a screen that is a menu is up: CONFIRM / BACK act, the controller's Cross / Circle follow the setting */
	char const *scr;             /* the screen's name for the trace and the automation */
	bool can_pause_now;          /* PAUSE can open a pause: a battle's play, or the Dance View */
	bool touch_btn;              /* a touch button was pressed this pass (the mouse leaves that touch alone) */
} pass_input;

/* The present, then the pads, the keys and an automation script's presses into the pass's input; true to leave the loop. */

/* The touch buttons' space: on the GL renderer the screen layer (gfx.h bust_gfx_screen_begin; not under EXTEND, whose
 * controller is a frame of its own), the output's whole extent with
 * its short side 256 units, so the buttons keep the screen's edges and size whatever the picture's
 * aspect, fit or render resolution; else the drawing space. Sets g_touch.screen. */
static void touch_space(app const *a, int *w, int *h)
{
	int const ow = a->plat.out_w, oh = a->plat.out_h;
	g_touch.screen = !g_extend && bust_gfx_screen_layer(a->r) && ow > 0 && oh > 0 && a->plat.pic_w > 0 && a->plat.pic_h > 0 && a->plat.width > 0 && a->plat.height > 0;
	if (g_touch.screen) {
		if (ow >= oh) {
			*h = 256; *w = (int)((s64)256 * ow / oh);
		}   /* the short side 256 units: a portrait screen too */
		else {
			*w = 256; *h = (int)((s64)256 * oh / ow);
		}
	} else {
		*w = bust_gfx_width(a->r);
		*h = bust_gfx_height(a->r);
	}
}

/* A point in framebuffer pixels (the platform's fingers and mouse) in the touch buttons' space (touch_space). */
static void frame_to_touch(app const *a, int const fx, int const fy, int *const tx, int *const ty)
{
	if (g_touch.screen && g_touch.w > 0 && g_touch.h > 0) {
		f32 const ox = (f32)a->plat.pic_x + (f32)fx * (f32)a->plat.pic_w / (f32)a->plat.width;
		f32 const oy = (f32)a->plat.pic_y + (f32)fy * (f32)a->plat.pic_h / (f32)a->plat.height;
		*tx = (int)floorf(ox * (f32)g_touch.w / (f32)a->plat.out_w);
		*ty = (int)floorf(oy * (f32)g_touch.h / (f32)a->plat.out_h);
		return;
	}
	int const pw = bust_gfx_pixel_width(a->r) > 0 ? bust_gfx_pixel_width(a->r) : 1, ph = bust_gfx_pixel_height(a->r) > 0 ? bust_gfx_pixel_height(a->r) : 1;
	*tx = fx * bust_gfx_width(a->r) / pw;
	*ty = fy * bust_gfx_height(a->r) / ph;
}

/* The debug tools' touch buttons (EXTRA > DEBUG > DEBUG BUTTONS, touch_overlay.h bust_touch_debug_rects): a finger going
 * down on one presses what the keyboard would, before the freeze's pass or the game's reads the keys: CONSOLE the console's
 * key (the system's keyboard comes up with the box and goes with it), FREEZE F9, A/B the console's `ab` (its answer on
 * the debug line). Only on the screen layer: its units are square, the buttons' sizes the overlay's. Run on each event read
 * once (loop_pace); the keys it presses wait for the pass that reads the debug keys (debug_touch_keys): the freeze's, which
 * reads this read's, or input_debug, after the pass's present has read the events again. */
static void debug_touch_keys(app *const a, bool const console, bool const freeze)
{
	/* console, freeze: which of the two this read takes (the freeze reads them at two places) */
	if (console && g_dbg_press_console && g_con.open && !a->paused) {
		g_con.open = false;   /* the live box closes as its key closes it (console_live_input) */
		printf("debug: console closed\n");
	} else if (console && g_dbg_press_console) {
		a->plat.console_key = true;
	}
	if (freeze && g_dbg_press_freeze) {
		bust_key_set(a->plat.keys_pressed, BUST_DEBUG_KEY_PAUSE, true);
	}
	g_dbg_press_console = g_dbg_press_console && !console;
	g_dbg_press_freeze = g_dbg_press_freeze && !freeze;
}

/* A debug button pressed, by a finger or a desktop's mouse. */
static void debug_touch_press(app *const a, int const b)
{
	char ans[160];
	if (b == BUST_TOUCH_DEBUG_CONSOLE) {
		g_dbg_press_console = true;
	} else if (b == BUST_TOUCH_DEBUG_FREEZE) {
		g_dbg_press_freeze = true;
	} else if (b == BUST_TOUCH_DEBUG_AB) {
		bust_console_ab(&g_con, ans, sizeof ans);
		debug_line_set(ans);
		printf("debug: ab %s\n", ans);
	} else {
		bust_console_exec(&g_con, "upscale method next", ans, sizeof ans);   /* for the run */
		debug_line_set(ans);
		printf("debug: method %s\n", ans);
	}
}

static void debug_touch(app *const a)
{
	static bool keyboard;   /* the console's keyboard is up, brought by CONSOLE */
	bool const shown = bust_debug_touch_on(a->settings) && g_touch.screen && g_touch.w > 0 && g_touch.h > 0 && !g_touch_edit.open;
	if (keyboard && !g_con.open) {
		bust_platform_console_keyboard(&a->plat, false); keyboard = false;
	}
	/* the fingers held by a button: kept while down */
	int kept = 0;
	for (int k = 0; k < g_dbg_finger_count; k++) {
		for (int i = 0; i < a->plat.finger_count; i++) {
			if (a->plat.fingers[i].id == g_dbg_fingers[k] && !a->plat.fingers[i].ended) {
				g_dbg_fingers[kept++] = g_dbg_fingers[k]; break;
			}
		}
	}
	g_dbg_finger_count = kept;
	g_dbg_touch = shown;
	if (!shown) {
		g_dbg_finger_count = 0;
		return;
	}
	bool const desktop = !bust_platform_mobile();
	bust_touch_debug_show(desktop ? 1u << BUST_TOUCH_DEBUG_AB | 1u << BUST_TOUCH_DEBUG_METHOD : ~0u);
	if (desktop && (a->plat.mouse_pressed & BUST_MOUSE_LEFT) && !a->plat.mouse_touch) {   /* a mouse's click, which neither the menus nor a key it is bound to see */
		int tx = 0, ty = 0;
		frame_to_touch(a, a->plat.mouse_x, a->plat.mouse_y, &tx, &ty);
		int const b = bust_touch_debug_hit(g_touch.w, g_touch.h, tx, ty);
		if (b >= 0) {
			a->plat.mouse_pressed &= ~BUST_MOUSE_LEFT;
			bust_key_set(a->plat.keys_pressed, BUST_KEY_MOUSE(0), false);
			bust_key_set(a->plat.keys_down, BUST_KEY_MOUSE(0), false);
			debug_touch_press(a, b);
		}
	}
	for (int i = 0; i < a->plat.finger_count; i++) {
		if (!a->plat.fingers[i].began || g_dbg_finger_count >= BUST_FINGERS_MAX) {
			continue;
		}
		int tx = 0, ty = 0;
		frame_to_touch(a, a->plat.fingers[i].x, a->plat.fingers[i].y, &tx, &ty);
		int const b = bust_touch_debug_hit(g_touch.w, g_touch.h, tx, ty);
		if (b < 0) {
			continue;
		}
		g_dbg_fingers[g_dbg_finger_count++] = a->plat.fingers[i].id;
		if (b == BUST_TOUCH_DEBUG_CONSOLE && !g_con.open) {
			bust_platform_console_keyboard(&a->plat, true); keyboard = true;
		}
		debug_touch_press(a, b);
	}
	g_dbg_lit[BUST_TOUCH_DEBUG_CONSOLE] = g_con.open;
	g_dbg_lit[BUST_TOUCH_DEBUG_FREEZE] = a->paused && !(g_con.open && a->con_resume);
	g_dbg_lit[BUST_TOUCH_DEBUG_AB] = false;
	g_dbg_lit[BUST_TOUCH_DEBUG_METHOD] = false;
	if (a->paused && !a->headless) {
		/* the freeze's pass reads this read's console key, and F9 under the console; F9 alone after its present (debug_freeze) */
		debug_touch_keys(a, true, g_con.open);
	}
}

/* A point of the touch buttons' space in the drawing space (the automation's state().touch). */
static void touch_to_draw(app const *a, int const tx, int const ty, int *const dx, int *const dy)
{
	if (g_touch.screen && g_touch.w > 0 && g_touch.h > 0 && a->plat.pic_w > 0 && a->plat.pic_h > 0) {
		f32 const fx = ((f32)tx * (f32)a->plat.out_w / (f32)g_touch.w - (f32)a->plat.pic_x) * (f32)a->plat.width / (f32)a->plat.pic_w;
		f32 const fy = ((f32)ty * (f32)a->plat.out_h / (f32)g_touch.h - (f32)a->plat.pic_y) * (f32)a->plat.height / (f32)a->plat.pic_h;
		int const pw = bust_gfx_pixel_width(a->r) > 0 ? bust_gfx_pixel_width(a->r) : 1, ph = bust_gfx_pixel_height(a->r) > 0 ? bust_gfx_pixel_height(a->r) : 1;
		*dx = (int)lroundf(fx * (f32)bust_gfx_width(a->r) / (f32)pw);
		*dy = bust_gfx_view_top(a->r) + (int)lroundf(fy * (f32)bust_gfx_height(a->r) / (f32)ph);
		return;
	}
	*dx = tx;
	*dy = ty + bust_gfx_view_top(a->r);
}

/* The prompt up, if any: the quit dialog, the round end prompt, the Dance View's dialog, Free Play's end prompt, the pause
 * (in that order: the one over the others). Every prompt is one of these, read the same way by the keys, the pad and the
 * pointer. */
static bust_pause *prompt_up(app *a)
{
	if (a->import_dlg.active) {
		return &a->import_dlg;
	}
	if (a->net_gone.active) {
		return &a->net_gone;
	}
	if (a->net_dlg.active) {
		return &a->net_dlg;
	}
	if (a->quit_dlg.active) {
		return &a->quit_dlg;
	}
	if (a->end_dlg.active) {
		return &a->end_dlg;
	}
	if (a->view_dlg.active) {
		return &a->view_dlg;
	}
	if (a->free_state == 2) {
		return round_end_prompt(a);
	}
	if (a->versus_state == 2) {
		return &a->vs_prompt;
	}
	if (a->loss_prompt.active && !a->fe_active) {
		return &a->loss_prompt;
	}
	if (a->pause.active && !a->manual.open) {   /* Practice's MANUAL: the manual over it takes the input, the round held */
		return &a->pause;
	}
	return NULL;
}

/* Every prompt is drawn here, from end_frame (whatever drew the frame: a round, practice's select, the Dance View, the front
 * end): the one up (prompt_up), in its font (the menus' for REALLY QUIT? and the round end's prompt, the Dance View's for
 * the others), the pad's picture under the pause when a pad is gone. The console's `hud off` hides it, and then it takes no
 * input either (prompts_input). */
static void prompts_draw(bust_renderer *r)
{
	app *a = g_prompt_app;
	bust_pause const *const p = a ? prompt_up(a) : NULL;
	if (!p || g_con.hide_hud) {
		return;
	}
	bool const menus_font = p == &a->quit_dlg || p == &a->end_dlg || p == &a->import_dlg || p == &a->net_dlg || p == &a->net_gone;
	if (menus_font && !g_quit_font) {
		return;
	}
	bust_pause_draw(p, r, menus_font ? g_quit_font : &a->dview.font);
	if (p == &a->pause && a->pause.active && a->pause.no_pad) {
		bust_hud_art_draw_no_pad(&a->hud_art, r);
	}
	if ((p == &a->pause && a->versus_state == 1 && a->battle.versus) || p == &a->vs_prompt) {
		/* whose pause or end prompt it is, over the window's corner in the player's colour (the versus select's: yellow, red) */
		char const *const who = a->pause_owner ? "P2" : "P1";
		int const w = bust_ui_text_width(who) + 8, x = bust_gfx_origin_x(r) + (p == &a->vs_prompt ? (512 - w) / 2 : a->pause.x1 - bust_lay_i("pause.window", 1));
		int const y = bust_gfx_origin_y(r) + bust_lay_i("pause.window", 0) - BUST_UI_FONT_LINE - 4;
		bust_gfx_tile(r, x, y, w, BUST_UI_FONT_LINE + 2, 0xa0a0a0u, 0, BUST_BLEND_SUBTRACTIVE);
		bust_ui_text(r, x + 4, y + 1, who, a->pause_owner ? 0xff0000u : 0xffff00u);
	}
}

/* A menu or a prompt is up: the keyboard's CONFIRM and BACK are the menus', the pointer acts on its targets. */
static bool menus_up(app *a)
{
	return a->fe_active || port_screen(a) || prompt_up(a)
		|| (a->prac_state == 2 && bust_practice_select_shown(&a->battle)) || a->prac_state == 3
		|| (tutorial_live(a) && a->tut.frozen && a->tut.need == BUST_TUT_NEED_CONFIRM);   /* a lesson's page: the menus' confirm */
}

/* The screen shown, as a debug line of the log each time it changes: the automation's name (pass_input.scr) with the list,
 * page or dancer select's own name where there is one. */
static void log_screen(app const *a, char const *const scr)
{
	static char last[96];
	char now[96];
	char const *const part = a->slot_screen.open ? "" : a->calib.open ? "calibrate" : a->stest.open ? "benchmark" : a->opage.open ? a->opage.name
		: a->fe_active && a->fe.screen == BUST_FE_MENU ? a->fe.menu_name : "";
	snprintf(now, sizeof now, "%s%s%s", scr, part[0] ? " " : "", part);
	if (!strcmp(now, last)) {
		return;
	}
	memcpy(last, now, sizeof last);
	bust_debugf("screen: %s\n", now);
}

static bool input_read(app *a, pass_input *const in, int const elapsed)
{
	g_trace_held = a->held;
	bool const con_live = g_con.open && !a->paused;   /* the console's `live` box over the running game */
	console_space(a, !a->paused && bust_gfx_screen_layer(a->r) && a->plat.out_w > 0 && a->plat.out_h > 0, a->plat.out_w, a->plat.out_h);
	if (a->held) {
		bust_platform_poll_input(&a->plat);   /* a held picture: the window shows it still, only the events are read */
	} else if (con_live) {
		present_live_console(a);
	} else {
		BUST_SECT("present", present_frame(&a->plat, a->r));
	}
	if (con_live) {
		console_live_input(a);
	}
	/* The settings' input map turns the raw keys into
	 * button presses. */
	/* The bindings come from the slot in use, so each slot
	 * has its own. The face buttons are rebound on
	 * top: the physical buttons become the logical
	 * ones the rules use. */
	in->map = keys_map(a);
	/* the front end reads the slot in use's record (the selects' locks, the Dance View's choices): a slot loaded or made since
	 * (SAVES, a cheats page on no save) must replace the old one */
	a->fe.records = a->progress ? &a->progress->records : NULL;
	bust_rebind const *const rebind = a->slot ? &a->slot->rebind : NULL;
	/* Presses (what the menus read) and held buttons (what the battle samples into its pad
	 * history and the Dance View repeats from) go through the same mapping. Player 1 is the
	 * first controller when two are connected, every controller otherwise. */
	/* each player's own pad (platform/pad.h: a pad is a player's from its connection or first press, and stays so). A
	 * round with one human is player 1's pad alone (a second pad turned on does nothing), or player 2's while player
	 * 1's is gone; player 2's pad is the second player's in VERSUS and the front end. */
	int slot1 = bust_pad_player(&a->plat.pads, 0), slot2 = bust_pad_player(&a->plat.pads, 1);
	if (slot1 < 0 && !(a->fe_active || (a->battle.versus && !a->battle.net.on))) {   /* a network round: one human here */
		slot1 = slot2; slot2 = -1;
	}
	/* VERSUS is offered with a second player's input: two controllers, or a keyboard and a controller (the original's
	 * two pads); always with EXTRA > DEBUG > UNLOCK 2 PLAYER, which this engine's own builds (no NDEBUG) start with */
	if (a->fe_active) {
		bool const second = bust_platform_controller_count(&a->plat) >= 2 || (bust_platform_controller_count(&a->plat) >= 1 && bust_platform_has_keyboard())
			|| bust_versus_unlocked(a->settings) || bust_auto_active();
		bust_fe_set_two_pads(&a->fe, second);
	}
	/* a screen that is a menu: the keys' CONFIRM / BACK act, and the controller's Cross / Circle follow the confirm setting */
	in->menu_ctx = menus_up(a);
	/* a slot's name being typed: the keyboard is the name's alone (its keys are no buttons) */
	static u8 const no_keys[sizeof a->plat.keys_pressed];
	bool const typing_name = bust_slot_screen_typing(&a->slot_screen) || cheevos_typing(a);
	/* the free camera's keys are its own while it is on, whatever they are bound to, a menu up or not (as the mouse is) */
	u8 kp[sizeof a->plat.keys_pressed], kd[sizeof a->plat.keys_down];
	memcpy(kp, a->plat.keys_pressed, sizeof kp);
	memcpy(kd, a->plat.keys_down, sizeof kd);
	if (a->dbg_freecam) {
		for (size_t i = 0; i < sizeof freecam_keys / sizeof freecam_keys[0]; i++) {
			int const k = freecam_keys[i];
			bust_key_set(kp, k, false);
			bust_key_set(kd, k, false);
		}
	}
	a->pad_mask = map_pad(in->map, rebind, typing_name ? no_keys : kp,
		bust_platform_controller_buttons_of(&a->plat, slot1), in->menu_ctx, a->settings);
	a->pad_held = map_pad(in->map, rebind, typing_name ? no_keys : kd,
		bust_platform_controller_held_of(&a->plat, slot1), in->menu_ctx, a->settings);
	a->prompt_closed = false;
	a->held_block &= a->pad_held;
	a->pad_held &= ~a->held_block;
	a->pad_mask &= ~a->held_block;
	{   /* the icon set in force (app/pad_icons.h): AUTO follows the device used last, a pad's press or a key's; the mouse
		 * and touch never change it (a DualShock 4 / DualSense touchpad reads as a mouse, and a
		 * pointer is a quick way to pick, not a change of device) */
		static bool keyboard_last = true, seen_pad, touch_last, touch_init;
		bool any_key = false;
		for (size_t k = 0; k < sizeof a->plat.keys_pressed && !any_key; k++) {
			any_key = a->plat.keys_pressed[k] != 0;
		}
		bool const pad_press = bust_platform_controller_buttons_of(&a->plat, slot1) != 0;
		if (pad_press) {
			keyboard_last = false;
		} else if (any_key) {
			keyboard_last = true;
		}
		bool const pad_now = bust_platform_controller_count(&a->plat) > 0;
		/* a touch device starts as the touch screen; a finger makes it so again, a pad's or a key's press leaves it (a pad
		 * only plugged in does not: its icons once it is used) */
		if (!touch_init && a->plat.touch_first) {
			touch_init = true; touch_last = true;
		}
		if (pad_press || any_key) {
			touch_last = false;
		} else if (a->plat.touch_began) {
			touch_last = true;
		}
		if (pad_now && !seen_pad && !any_key && !touch_last) {
			keyboard_last = false;   /* a pad plugged in (or there at start): its icons */
		}
		seen_pad = pad_now;
		bust_padicons_set_hand(keyboard_last, bust_pad_active(&a->plat.pads), touch_last && a->plat.has_touch);
		bust_icons_scheme const sc = bust_padicons_resolve_now(a->settings);
		bust_padicons_set_scheme(&sc);
		/* the menus' bar and help: BACK is Circle (Cross under the Japanese confirm), at the slot's rebind position */
		bool const jp = bust_settings_menu_confirm(a->settings) == BUST_MENU_CONFIRM_CIRCLE;
		bust_fe_set_icon(BUST_FE_ICON_BACK, bust_key_name(bust_input_map_key(in->map, BUST_ACTION_BACK, 0)),
			bust_padicons_button_of(jp ? BUST_PAD_CROSS : BUST_PAD_CIRCLE, rebind));
		bust_fe_set_icon(BUST_FE_ICON_CONFIRM, bust_key_name(bust_input_map_key(in->map, BUST_ACTION_CONFIRM, 0)),
			bust_padicons_button_of(jp ? BUST_PAD_CIRCLE : BUST_PAD_CROSS, rebind));
		bust_fe_set_icon(BUST_FE_ICON_STOP, bust_key_name(bust_input_map_key(in->map, BUST_ACTION_TRIANGLE, 0)),
			bust_padicons_button_of(BUST_PAD_TRIANGLE, rebind));
		bust_fe_set_icon(BUST_FE_ICON_APPLY, bust_key_name(bust_input_map_key(in->map, BUST_ACTION_PAUSE, 0)), BUST_BTN_START);
		bust_fe_set_icon(BUST_FE_ICON_L1, bust_key_name(bust_input_map_key(in->map, BUST_ACTION_L1, 0)), BUST_BTN_L1);
		bust_fe_set_icon(BUST_FE_ICON_R1, bust_key_name(bust_input_map_key(in->map, BUST_ACTION_R1, 0)), BUST_BTN_R1);
		{   /* the screen's unsafe margins (a cutout, rounded corners) at the picture's sides, in drawing units: the bar keeps off them */
			int const pw = a->plat.pic_w > 0 ? a->plat.pic_w : 1, dw = bust_gfx_width(a->r);
			int const sl = a->plat.safe[0] - a->plat.pic_x, sr = a->plat.safe[2] - (a->plat.drawable_w - a->plat.pic_x - a->plat.pic_w);
			bust_fe_set_safe_x(sl > 0 ? sl * dw / pw : 0, sr > 0 ? sr * dw / pw : 0);
		}
		bust_fe_set_icon(BUST_FE_ICON_HELP, bust_key_name(bust_input_map_key(in->map, BUST_ACTION_SELECT, 0)), BUST_BTN_SELECT);
		/* the prompts' faces (by the step's nibble: triangle, circle, cross, square) */
		static u32 const face_bit[4] = { BUST_PAD_TRIANGLE, BUST_PAD_CIRCLE, BUST_PAD_CROSS, BUST_PAD_SQUARE };
		static int const face_action[4] = { BUST_ACTION_TRIANGLE, BUST_ACTION_CIRCLE, BUST_ACTION_CROSS, BUST_ACTION_SQUARE };
		static char const p2_face_key[4] = { 'h', 'g', 't', 'f' };   /* map_pad2's */
		int btn[4], btn2[4];
		char names[2][4][16];   /* bust_key_name's buffer is its own: each copied */
		char const *key[4], *key2[4];
		for (int k = 0; k < 4; k++) {
			btn[k] = bust_padicons_button_of(face_bit[k], rebind);
			snprintf(names[0][k], sizeof names[0][k], "%s", bust_key_name(bust_input_map_key(in->map, face_action[k], 0)));
			btn2[k] = bust_padicons_button_of(face_bit[k], NULL);   /* player 2's pad: the default rebind (map_pad2) */
			snprintf(names[1][k], sizeof names[1][k], "%s", bust_key_name(p2_face_key[k]));
			key[k] = names[0][k];
			key2[k] = names[1][k];
		}
		/* each side's player: in versus player 2 has their own device (pad 1, or their keys) and player 1 the first pad
		 * when there are two (map_pad); AUTO follows each one's last press. Otherwise the CPU's
		 * side shows the human's set, and so does a network round's other side: this device's one player uses its own
		 * set (a touch screen's, a pad's, the setting's), whatever side the session gave it. */
		bool const two_here = a->battle.versus && !a->battle.net.on;
		bust_icons_scheme sc1 = sc, sc2 = sc;
		static bool p1_keys = true, p2_keys = true;
		if (two_here) {
			bool other = false, p2k = p2_keys_pressed(a->plat.keys_pressed, sizeof a->plat.keys_pressed, &other);
			bool const pad1 = bust_platform_controller_buttons_of(&a->plat, slot2) != 0;
			bool const pad0 = bust_platform_controller_buttons_of(&a->plat, slot1) != 0;
			if (pad1) {
				p2_keys = false;
			} else if (p2k) {
				p2_keys = true;
			}
			if (pad0) {
				p1_keys = false;
			} else if (other) {
				p1_keys = true;
			}
			if (slot2 < 0) {
				p2_keys = true;   /* no second pad: player 2 is the keyboard */
			}
			if (slot1 < 0) {
				p1_keys = true;
			}
			sc1 = bust_padicons_resolve(a->settings, p1_keys, slot1 >= 0 ? &a->plat.pads.pads[slot1] : NULL);
			sc2 = bust_padicons_resolve(a->settings, p2_keys, slot2 >= 0 ? &a->plat.pads.pads[slot2] : NULL);
		} else {
			p1_keys = keyboard_last;
			p2_keys = slot2 < 0;
		}
		int h = a->battle.human == 1 ? 1 : 0;
		bust_hud_set_faces(h, &sc1, btn, key);
		if (two_here) {
			bust_hud_set_faces(1 - h, &sc2, btn2, key2);
		} else {
			bust_hud_set_faces(1 - h, &sc1, btn, key);
		}
	}
	a->pad2_mask = map_pad2(a->plat.keys_pressed, bust_platform_controller_buttons_of(&a->plat, slot2));
	a->pad2_held = map_pad2(a->plat.keys_down, bust_platform_controller_held_of(&a->plat, slot2));
	in->scr = a->import_dlg.active ? "import_prompt" : a->quit_dlg.active ? "quit" : a->end_dlg.active ? "end_prompt" : a->free_state == 2 ? "free_prompt" : a->versus_state == 2 ? "versus_prompt" : a->loss_prompt.active && !a->fe_active ? "loss_prompt" : a->credits_active ? "credits" : a->dview.active ? "dance_view" : a->slot_screen.open ? "saves" : a->manual.open ? "manual" : a->opage.open ? (a->opage.lists ? "options" : "page")
		: a->fe_active ? (a->fe.screen == BUST_FE_TITLE ? "title" : a->fe.screen == BUST_FE_MENU ? "menu"
			: a->fe.screen == BUST_FE_SELECT ? "select" : "versus")
		: loading_page.active ? "loading" : a->pause.active ? "pause" : a->prac_state == 3 ? "practice_result" : "battle";
	log_screen(a, in->scr);
	trace_loop(a->frame, elapsed, in->scr, a->fe_active ? NULL : &a->battle, a->music ? bust_music_position(a->music) : -1.0);
	/* an automation script (--auto, script/auto.h) presses buttons and keys through the same paths */
	if (bust_auto_active()) {
		bust_auto_view av = { .loop = a->frame, .screen = in->scr, .battle = a->fe_active ? NULL : &a->battle, .setup = &a->setup,
			.menu = a->fe_active && a->fe.screen == BUST_FE_MENU ? a->fe.menu_name : NULL, .menu_cursor = a->fe.menu_cursor };
		av.r = a->r;
		av.page = a->opage.open ? &a->opage : NULL;
		av.shader_test = a->stest.open ? &a->stest : NULL;
		av.pass_us = a->pass_us;
		av.micros = bust_platform_micros();
		av.select = a->fe_active && a->fe.screen == BUST_FE_SELECT;
		av.select_slot = a->fe.slot;
		av.select_opponent = bust_fe_second_pick(&a->fe) ? a->fe.fp_slot : -1;
		av.select_tutorial = a->fe.tutorial;
		av.select_roulette = bust_fe_roulette(&a->fe);
		struct bust_tutorial_view const tv = { a->tut.page, (int)a->tut.need, a->tut.fade, a->battle.tutorial, a->battle.tut_hud, a->tut.frozen };
		av.tutorial = tutorial_live(a) ? &tv : NULL;
		av.select_top = a->fe.sel_top;
		av.versus = a->fe_active && a->fe.screen == BUST_FE_VERSUS;
		av.versus_phase = a->fe.v_phase[0];
		av.versus_stage = a->fe.v_stage;
		av.versus_hold = a->fe.v_exit_hold;
		av.versus_tag = a->fe.v_leave[0];
		if (av.menu) {   /* the rows as frontend_draw lays them */
			int first, shown;
			int const pitch = bust_fe_menu_layout(&a->fe, &first, &shown);
			av.menu_bottom = bust_fe_menu_bottom(&a->fe);
			av.menu_last_y = bust_fe_menu_row0(&a->fe) + pitch * (shown - 1);
		}
		av.help = bust_settings_menu_help(a->settings) != 0;
		av.cheevos = a->cheevos ? bust_cheevos_app_count(a->cheevos) : -1;
		if (g_touch_settings) {   /* the touch buttons as last drawn (the drawing space's y) */
			bust_touch_button tb[BUST_TOUCH_BUTTONS_MAX];
			int nb = g_touch.screen ? bust_touch_overlay_layout_xs(g_touch.ctx, g_touch.can_pause, g_touch.w, g_touch.h, 1.0f, tb)
				: bust_touch_overlay_layout_xs(g_touch.ctx, g_touch.can_pause, bust_gfx_width(a->r), bust_gfx_height(a->r), g_touch.xs > 0 ? g_touch.xs : 1.0f, tb);
			av.touch_shown = bust_touch_overlay_visible(&g_touch, bust_settings_touch_buttons(g_touch_settings));
			av.touch_screen = g_touch.screen;
			if (g_touch.screen) {
				touch_to_draw(a, 0, 0, &av.screen_x0, &av.screen_y0);
				touch_to_draw(a, g_touch.w, g_touch.h, &av.screen_x1, &av.screen_y1);
			}
			for (int i = 0; i < nb && i < BUST_ARRAY_LEN(av.touch); i++) {
				u32 const bt = tb[i].bits;
				av.touch[i].name = bt == BUST_TOUCH_DPAD ? "dpad" : bt == BUST_TOUCH_PAUSE ? "pause" : bt == BUST_PAD_SELECT ? "select" : g_touch.ctx == BUST_TOUCH_CTX_PICK
					? "confirm" : g_touch.ctx == BUST_TOUCH_CTX_MENU ? (bt == BUST_PAD_CROSS ? "confirm" : "back") : bt == BUST_PAD_TRIANGLE ? "triangle" : bt == BUST_PAD_SQUARE ? "square"
					: bt == BUST_PAD_CIRCLE ? "circle" : "cross";
				int x0, y0, x1, y1;   /* the drawing space's (a screen layer's buttons may lie outside the picture) */
				touch_to_draw(a, tb[i].x, tb[i].y, &x0, &y0);
				touch_to_draw(a, tb[i].x + tb[i].w, tb[i].y + tb[i].h, &x1, &y1);
				av.touch[i].x = x0; av.touch[i].y = y0; av.touch[i].w = x1 - x0; av.touch[i].h = y1 - y0;
				av.touch_count = i + 1;
			}
			/* the bottom bar's buttons: the menus' CONFIRM / BACK on a touch screen (and with a mouse) */
			bust_fe_bar_button bb[4];
			int const nbb = bust_fe_bar_buttons(bb);
			for (int i = 0; i < nbb && av.touch_count < BUST_ARRAY_LEN(av.touch); i++) {
				av.touch[av.touch_count].name = bb[i].name;
				av.touch[av.touch_count].x = bb[i].x; av.touch[av.touch_count].y = bb[i].y;
				av.touch[av.touch_count].w = bb[i].w; av.touch[av.touch_count].h = bb[i].h;
				av.touch_count++;
			}
			if (g_dbg_touch) {   /* the debug buttons (debug_touch) */
				static char const *const dn[BUST_TOUCH_DEBUG_BUTTONS] = { "debug_console", "debug_freeze", "debug_ab", "debug_method" };
				int q[BUST_TOUCH_DEBUG_BUTTONS][4];
				bust_touch_debug_rects(g_touch.w, g_touch.h, q);
				for (int i = 0; i < BUST_TOUCH_DEBUG_BUTTONS && av.touch_count < BUST_ARRAY_LEN(av.touch); i++) {
					if (q[i][2] == 0) {
						continue;
					}
					int x0, y0, x1, y1;
					touch_to_draw(a, q[i][0], q[i][1], &x0, &y0);
					touch_to_draw(a, q[i][0] + q[i][2], q[i][1] + q[i][3], &x1, &y1);
					av.touch[av.touch_count].name = dn[i];
					av.touch[av.touch_count].x = x0; av.touch[av.touch_count].y = y0;
					av.touch[av.touch_count].w = x1 - x0; av.touch[av.touch_count].h = y1 - y0;
					av.touch_count++;
				}
			}
			int sl[8][5];   /* a list's sliders' tracks, top to bottom */
			int const nsl = bust_fe_list_sliders(sl, 8);
			for (int i = 0; i < nsl && av.touch_count < BUST_ARRAY_LEN(av.touch); i++) {
				av.touch[av.touch_count].name = "slider";
				av.touch[av.touch_count].x = sl[i][1]; av.touch[av.touch_count].y = sl[i][2];
				av.touch[av.touch_count].w = sl[i][3]; av.touch[av.touch_count].h = sl[i][4];
				av.touch_count++;
			}
		}
		bust_auto_input ai;
		bust_auto_step(&av, &ai);
		if (ai.console[0]) {
			auto_console(ai.console);
		}
		if (g_con.open && !a->paused && (ai.keys[0] || ai.text[0])) {
			/* the live console is open: the keyboard is its own, a script's keys and text too (none reaches the game) */
			for (char const *k = ai.keys; *k; k++) {
				bust_key_set(a->plat.keys_pressed, (u8)*k, true);
			}
			snprintf(a->plat.text, sizeof a->plat.text, "%s", ai.text);
			console_live_input(a);
			ai.keys[0] = 0;
			ai.text[0] = 0;
		}
		if (ai.shot[0]) {
			snprintf(a->auto_shot, sizeof a->auto_shot, "%s", ai.shot);
		}
		if (ai.page_open[0]) {   /* an options page, as its menu row opens it */
			open_page(&a->opage, ai.page_open, a->slots, &a->slot, &a->progress, &a->run);
		}
		if (a->opage.open && ai.page_tab) {
			bust_option_page_tab(&a->opage, ai.page_tab - 1);
		}
		if (a->opage.open && ai.page_point) {
			bust_option_page_point(&a->opage, ai.page_point - 1);
		}
		if (a->opage.open && ai.page_choose) {   /* a click on a value */
			bust_option_page_choose(&a->opage, ai.page_choose - 1, ai.page_value);
		}
		if (a->opage.open && ai.page_slide) {   /* a drag along a slider's track */
			bust_option_page_slide(&a->opage, ai.page_slide - 1, ai.page_permille);
		}
		if (a->opage.open && ai.page_close) {
			bust_option_page_abandon(&a->opage);
		}
		auto_touch(a, &ai);
		/* an automation run is the script's alone: a connected controller or the keyboard would make it nondeterministic */
		a->pad_mask = ai.pressed;
		a->pad_held = ai.held;
		a->pad2_mask = a->pad2_held = 0;
		/* the script's keys go through the input map's actions as the keyboard's do (map_pad); the pad bits it presses
		 * are a controller's, swapped on a menu below */
		u8 akeys[BUST_KEY_COUNT / 8] = { 0 };
		for (char const *k = ai.keys; *k; k++) {
			bust_key_set(akeys, (u8)*k, true);
		}
		for (size_t i = 0; i < sizeof akeys; i++) {
			a->plat.keys_pressed[i] |= akeys[i];
		}
		if (in->menu_ctx) {
			a->pad_mask = bust_settings_menu_buttons(a->settings, a->pad_mask);
		}
		a->pad_held = in->menu_ctx ? bust_settings_menu_buttons(a->settings, a->pad_held) : a->pad_held;
		if (!typing_name) {
			a->pad_mask |= map_pad(in->map, NULL, akeys, 0, in->menu_ctx, a->settings);
		}
		/* in versus the script's keys are player 2's too (WASD, F G H T Y), pressed for the frame */
		if ((a->fe_active && a->fe.screen == BUST_FE_VERSUS) || (!a->fe_active && a->battle.versus)) {
			a->pad2_mask = map_pad2(akeys, 0);
			if (in->menu_ctx) {
				a->pad2_mask = bust_settings_menu_buttons(a->settings, a->pad2_mask);
			}
		}
		{   /* the script's typed text, read below as the system's (a slot's name) */
			size_t n = strlen(a->plat.text), k = strlen(ai.text);
			if (n + k < sizeof a->plat.text) {
				memcpy(a->plat.text + n, ai.text, k + 1);
			}
		}
		if (ai.quit) {
			return true;
		}
	}
	if (bust_platform_quit(&a->plat)) {
		return true;
	}

	/* The menus' confirm (the PC settings): under the Japanese layout Circle confirms and Cross goes back, so the two
	 * bits trade places for every screen that is a menu, before any of them reads the pad. Player 1's controller is
	 * swapped in map_pad (the keys' CONFIRM / BACK are layout-free), an automation script's pad above; player 2 here. */
	if (in->menu_ctx) {
		a->pad2_mask = bust_settings_menu_buttons(a->settings, a->pad2_mask); a->pad2_held = bust_settings_menu_buttons(a->settings, a->pad2_held);
	}

	/* The hold-repeat of every screen that reads the frame's presses (game/repeat.h: the same counters as the front end's
	 * lists, which repeat from the held buttons themselves): a held direction presses again. */
	{
		static bust_dir_repeat nav_rep;
		/* the menus but those that repeat by themselves: the front end's lists while they have the input (no screen over
		 * them); a screen over the front end (a settings page, SAVES, a prompt) repeats here */
		bool const fe_reads = a->fe_active && !port_screen(a) && !prompt_up(a);
		bool const nav = !bust_auto_active() && menus_up(a) && !fe_reads;
		u32 dirs = BUST_PAD_UP | BUST_PAD_DOWN | BUST_PAD_LEFT | BUST_PAD_RIGHT, again = 0;
		/* counted in game frames: a pass with none (an event's at a high draw rate) takes a new press only */
		int const steps = elapsed > 0 ? elapsed : (a->pad_mask & dirs) ? 1 : 0;
		for (int k = 0; k < steps; k++) {
			again |= bust_dir_repeat_step(&nav_rep, k == 0 ? a->pad_mask & dirs : 0, nav ? a->pad_held & dirs : 0);
		}
		if (nav) {
			a->pad_mask |= again;
		}
	}

	/* Whether PAUSE (the keyboard's, the touch button) can open a pause now: in a battle's play, or the Dance View. */
	in->can_pause_now = !a->fe_active && !a->credits_active && !loading_page.active && !port_screen(a) &&
		((a->dview.active && !a->view_dlg.active) || (!a->dview.active && !a->pause.active && a->free_state != 2 && a->prac_state != 3 &&
		a->battle.phase == BUST_PHASE_PLAY &&
		(a->prac_state == 1 || a->prac_state == 2 || a->versus_state == 1 || a->free_state == 1 || a->run.result.state == BUST_RUN_ACTIVE)));
	return false;
}

/* The touch buttons (app/touch_overlay.h). */

static bool touch_buttons(app *a, pass_input *const in)
{
	/* The touch buttons (app/touch_overlay.h): the fingers in drawing space; another device's input hides them under AUTO,
	 * a touch shows them. In a menu CONFIRM / BACK press the menus' Cross / Circle (after the confirm swap); in a battle
	 * the d-pad and the face buttons are held as a pad's, and PAUSE presses Start only where a pause opens. */
	in->touch_btn = false;
	if (!bust_auto_active() || bust_auto_touches() || a->plat.touch_sim) {
		bust_settings_set_has_touch(a->settings, a->plat.has_touch);
		bust_settings_set_has_input(a->settings, bust_platform_has_keyboard(), bust_platform_controller_count(&a->plat) > 0);
		bust_settings_set_device(a->settings, bust_platform_mobile(), a->plat.desktop_mode);
		static bool touch_seen;   /* shown from the start where touch is the main input (AUTO) */
		if (!touch_seen && a->plat.touch_first) {
			bust_touch_overlay_init(&g_touch, true); touch_seen = true;
		}
		int tw = 0, th = 0;
		/* a phone held upright: the picture at the screen's top, the controller's own area below it */
		bool const upright = bust_settings_phone(a->settings) && !g_extend && a->plat.out_h > a->plat.out_w;
		a->plat.pic_top = upright;
		touch_space(a, &tw, &th);
		/* a hinge across the screen: the controller's area is the part below it, as an upright phone's below its picture */
		bool const folded = !g_extend && a->plat.hinge_across && a->plat.hinge[2] > 0;
		int const area_px = folded ? a->plat.hinge[1] + a->plat.hinge[3] : upright ? a->plat.pic_y + a->plat.pic_h : 0;
		bust_touch_overlay_set_area(area_px > 0 && g_touch.screen && a->plat.out_h > 0 ? area_px * th / a->plat.out_h : 0);
		{   /* a phone's buttons sized on the glass: the layer's units a point of the screen */
			int const sp = a->plat.out_w < a->plat.out_h ? a->plat.out_w : a->plat.out_h;
			float const ds = bust_platform_mobile() && g_touch.screen ? bust_platform_display_scale(&a->plat) : 0.0f;
			bust_touch_overlay_set_density(ds > 0.0f && sp > 0 ? 256.0f * ds / (float)sp : 0.0f);
		}
		bust_touch_finger tf[BUST_FINGERS_MAX];
		int nf = 0;   /* the fingers on a debug button are its own */
		for (int i = 0; i < a->plat.finger_count; i++) {
			if (dbg_finger(a->plat.fingers[i].id)) {
				continue;
			}
			tf[nf].id = a->plat.fingers[i].id;
			frame_to_touch(a, a->plat.fingers[i].x, a->plat.fingers[i].y, &tf[nf].x, &tf[nf].y);
			tf[nf].began = a->plat.fingers[i].began;
			nf++;
		}
		bool other = a->pad_mask != 0 || a->pad_held != 0;
		/* the title has no buttons: its PUSH START is the message, a tap anywhere starts (menu_mouse) */
		bool const title = a->fe_active && a->fe.screen == BUST_FE_TITLE && !a->quit_dlg.active;
		/* Practice's level select over the play: the battle's buttons it reads (LEFT / RIGHT, confirm, PAUSE), not the bar */
		bool const pick = a->prac_state == 2 && bust_practice_select_shown(&a->battle) && !prompt_up(a) && !a->manual.open;
		int tctx = title ? BUST_TOUCH_CTX_NONE : pick ? BUST_TOUCH_CTX_PICK : in->menu_ctx ? BUST_TOUCH_CTX_MENU
			: !a->fe_active && !a->credits_active && !loading_page.active ? BUST_TOUCH_CTX_BATTLE : BUST_TOUCH_CTX_NONE;
		bust_touch_overlay_set_confirm(bust_settings_menu_buttons(a->settings, BUST_PAD_CROSS));
		g_touch_settings = a->settings;
		g_touch_first = a->plat.touch_first;
		int tmode = bust_settings_touch_buttons(a->settings);
		/* The layout editor (CONTROLS > TOUCH LAYOUT): the two blocks shown over the dimmed screen, the fingers its own. It
		 * edits the layout of the way the screen is held now; DONE (or Back, Confirm, Start) keeps it. It needs the screen
		 * layer (the buttons' square units). */
		{   /* BUST_TOUCH_EDIT=1 (a test's): the editor opened at the first pass that has the buttons' space */
			static int env_edit = -1;
			if (env_edit < 0) {
				char const *const e = getenv("BUST_TOUCH_EDIT"); env_edit = e && *e == '1';
			}
			if (env_edit == 1 && g_touch.screen && tw > 0) {
				a->want_touch_layout = true; env_edit = 0;
			}
		}
		if (a->want_touch_layout) {
			a->want_touch_layout = false;
			if (g_touch.screen) {
				bust_touch_block cur[BUST_TOUCH_ITEMS];
				g_touch_upright = upright;
				for (int k = 0; k < BUST_TOUCH_ITEMS; k++) {
					f32 v[3]; bust_settings_touch_block(a->settings, upright, k, v); cur[k] = (bust_touch_block){ v[0], v[1], v[2] };
				}
				bust_touch_edit_open(&g_touch_edit, cur);
			}
		}
		bool editing = g_touch_edit.open && g_touch.screen;
		if (g_touch_edit.open && (!g_touch.screen || g_touch_upright != upright)) {
			g_touch_edit.done = true;   /* the layer went (a renderer change) or the screen was turned: what was placed is kept */
		}
		if (editing) {
			/* the fingers still down (one lifted this pass is listed once more, for a tap inside a frame: not a place to drag to) */
			bust_touch_finger ef[BUST_FINGERS_MAX];
			int en = 0;
			for (int k = 0; k < nf; k++) {
				for (int i = 0; i < a->plat.finger_count; i++) {
					if (a->plat.fingers[i].id == tf[k].id && !a->plat.fingers[i].ended) {
						ef[en++] = tf[k]; break;
					}
				}
			}
			bust_touch_edit_update(&g_touch_edit, ef, en, tw, th);
			if (a->pad_mask & (BUST_PAD_CIRCLE | BUST_PAD_CROSS | BUST_PAD_START)) {
				g_touch_edit.done = true;
			}
			if (upright) {
				g_touch_guide[0] = a->plat.pic_x * tw / a->plat.out_w; g_touch_guide[1] = a->plat.pic_y * th / a->plat.out_h;
				g_touch_guide[2] = a->plat.pic_w * tw / a->plat.out_w; g_touch_guide[3] = a->plat.pic_h * th / a->plat.out_h;
			} else {
				g_touch_guide[3] = th; g_touch_guide[2] = th * 4 / 3; g_touch_guide[0] = (tw - g_touch_guide[2]) / 2; g_touch_guide[1] = 0;
			}
		}
		if (g_touch_edit.open && g_touch_edit.done) {
			for (int k = 0; k < BUST_TOUCH_ITEMS; k++) {
				f32 const v[3] = { g_touch_edit.b[k].cx, g_touch_edit.b[k].cy, g_touch_edit.b[k].size };
				bust_settings_set_touch_block(a->settings, g_touch_upright, k, v);
			}
			g_touch_edit.open = false;
			editing = false;
			g_touch_swallow = true;
			a->pad_mask = 0;   /* the press that closed it is the editor's: it neither reaches the game nor hides the buttons (AUTO) */
			a->pad_held = 0;
			other = false;
		}
		{   /* the blocks in force: the editor's while it is open, else the stored ones for the way the screen is held */
			bust_touch_block blk[BUST_TOUCH_ITEMS];
			for (int k = 0; k < BUST_TOUCH_ITEMS; k++) {
				f32 v[3];
				bust_settings_touch_block(a->settings, upright, k, v);
				blk[k] = editing ? g_touch_edit.b[k] : (bust_touch_block){ v[0], v[1], v[2] };
			}
			bust_touch_overlay_set_blocks(g_touch.screen ? blk : NULL);
		}
		g_touch.text_xs = a->plat.pic_w > 0 && bust_gfx_height(a->r) > 0
			? (f32)a->plat.pic_h * (f32)bust_gfx_width(a->r) / ((f32)a->plat.pic_w * (f32)bust_gfx_height(a->r)) : 1.0f;
		if (g_extend || g_ctrl_screen) {   /* the phone is the controller: the battle's buttons everywhere, always shown, START at PAUSE's place */
			tctx = BUST_TOUCH_CTX_BATTLE;
			tmode = BUST_TOUCH_SHOW;
		}
		/* upright, the space under the picture is the controller: its buttons on every screen, always shown, START at PAUSE's
		 * place (as EXTEND's phone) */
		bust_touch_overlay_set_controller(g_extend || (upright && g_touch.screen), g_extend ? controller_scale(&a->plat) : 1.0f);
		if (upright && g_touch.screen && !g_extend) {
			tctx = BUST_TOUCH_CTX_BATTLE;
			tmode = BUST_TOUCH_SHOW;
		}
		if (editing) {   /* the blocks as a battle shows them, pressing nothing */
			tctx = BUST_TOUCH_CTX_BATTLE;
			tmode = BUST_TOUCH_SHOW;
		}
		if (g_touch.screen) {
			g_touch.xs = 1.0f;   /* the screen layer's units are square */
			/* the safe area's margins over the whole output, in the layer's units */
			int const ow = a->plat.out_w > 0 ? a->plat.out_w : 1, oh = a->plat.out_h > 0 ? a->plat.out_h : 1;
			bust_touch_overlay_set_insets(a->plat.safe[0] * tw / ow, a->plat.safe[1] * th / oh, a->plat.safe[2] * tw / ow, a->plat.safe[3] * th / oh);
		} else {
			bust_touch_overlay_set_shape(&g_touch, a->plat.pic_w, a->plat.pic_h, tw, th);
			/* the safe area's margins inside the picture, in drawing units */
			int const pw2 = a->plat.pic_w > 0 ? a->plat.pic_w : 1, ph2 = a->plat.pic_h > 0 ? a->plat.pic_h : 1;
			int const ww = a->plat.drawable_w, wh = a->plat.drawable_h;
			int const l = a->plat.safe[0] - a->plat.pic_x, t = a->plat.safe[1] - a->plat.pic_y;
			int const r = a->plat.safe[2] - (ww - a->plat.pic_x - a->plat.pic_w), b = a->plat.safe[3] - (wh - a->plat.pic_y - a->plat.pic_h);
			bust_touch_overlay_set_insets(l * tw / pw2, t * th / ph2, r * tw / pw2, b * th / ph2);
		}
		g_touch.side = a->battle.human == 1 ? 1 : 0;   /* the face buttons show the human's icon set (bust_hud_set_faces) */
		bool const as_controller = g_extend || g_ctrl_screen || (upright && g_touch.screen);
		bust_touch_overlay_set_on_menu(in->menu_ctx);
		g_title_controller = as_controller;
		bust_touch_overlay_update(&g_touch, tmode, tf, editing ? 0 : nf, a->plat.touch_began && nf > 0, other, tctx,
			editing || in->can_pause_now || as_controller, tw, th);   /* the editor shows START too */
		{   /* the shown battle buttons, in the window's pixels: the system's edge swipes leave them alone */
			int ex[BUST_TOUCH_BUTTONS_MAX][4], ne = 0;
			if ((tctx == BUST_TOUCH_CTX_BATTLE || tctx == BUST_TOUCH_CTX_PICK) && bust_touch_overlay_visible(&g_touch, tmode)) {
				bust_touch_button b[BUST_TOUCH_BUTTONS_MAX];
				int const nb = bust_touch_overlay_layout_xs(tctx, in->can_pause_now || g_extend, tw, th, g_touch.xs > 0 ? g_touch.xs : 1.0f, b);
				/* the buttons' space over the window's pixels: the whole output on the screen layer, else the picture */
				int const sx = g_touch.screen ? 0 : a->plat.pic_x, sy = g_touch.screen ? 0 : a->plat.pic_y;
				int const sw = g_touch.screen ? a->plat.out_w : a->plat.pic_w, sh = g_touch.screen ? a->plat.out_h : a->plat.pic_h;
				for (int i = 0; i < nb && ne < 8; i++, ne++) {
					ex[ne][0] = sx + b[i].x * sw / (tw > 0 ? tw : 1);
					ex[ne][1] = sy + b[i].y * sh / (th > 0 ? th : 1);
					ex[ne][2] = sx + (b[i].x + b[i].w) * sw / (tw > 0 ? tw : 1);
					ex[ne][3] = sy + (b[i].y + b[i].h) * sh / (th > 0 ? th : 1);
				}
			}
			bust_platform_set_gesture_exclusion(&a->plat, (int const (*)[4])ex, ne);
		}
		u32 tp = bust_touch_overlay_pressed(&g_touch);
		if (tctx == BUST_TOUCH_CTX_MENU) {
			if ((tp & BUST_PAD_CROSS) && a->fe_active && a->fe.screen == BUST_FE_TITLE) {
				tp |= BUST_PAD_START;
			}
			a->pad_mask |= tp;
		} else if (tctx == BUST_TOUCH_CTX_BATTLE || tctx == BUST_TOUCH_CTX_PICK) {
			/* the controller's buttons on a menu (upright, EXTEND) and a pick's: the confirm button as the settings have it, as a pad's */
			bool const menu = in->menu_ctx && !editing;
			a->pad_mask |= menu ? bust_settings_menu_buttons(a->settings, tp) : tp;
			a->pad_held |= menu ? bust_settings_menu_buttons(a->settings, bust_touch_overlay_held(&g_touch)) : bust_touch_overlay_held(&g_touch);
			if (bust_touch_overlay_pause(&g_touch) && (in->can_pause_now || as_controller)) {
				a->pad_mask |= BUST_PAD_START;
			}
		}
		in->touch_btn = tp || bust_touch_overlay_held(&g_touch) || bust_touch_overlay_pause(&g_touch);
		if (editing) {   /* nothing under the editor takes this pass's input */
			in->touch_btn = true;
			a->pad_mask = 0;
			a->pad_held = 0;
		}
		static int touch_log = -1;   /* BUST_TOUCH_LOG=1: each frame a finger is down, what the buttons gave */
		if (touch_log < 0) {
			touch_log = getenv("BUST_TOUCH_LOG") && getenv("BUST_TOUCH_LOG")[0] == '1';
		}
		if (touch_log && (a->plat.finger_count || in->touch_btn)) {
			bust_log("touch: screen %s ctx %d shown %d space %dx%d xs %.3f fingers %d (%d,%d) pressed %x held %x pause %d", in->scr, tctx,
				bust_touch_overlay_visible(&g_touch, tmode), tw, th, (double)g_touch.xs, nf, nf ? tf[0].x : -1,
				nf ? tf[0].y : -1, tp, bust_touch_overlay_held(&g_touch), bust_touch_overlay_pause(&g_touch));
		}
	}
	return false;
}

/* A front end screen plays its leave after a confirm: the main menu's rows rising away, the select's confirm. */
static bool fe_leaving(app const *a)
{
	if (!a->fe_active || port_screen(a)) {
		return false;
	}
	if (a->fe.screen == BUST_FE_MENU) {
		return bust_menu_leaving(&a->fe.menu_intro);
	}
	if (a->fe.screen == BUST_FE_SELECT) {
		return a->fe.sel_intro.leaving || a->fe.sel_intro.confirm;
	}
	return false;
}

enum { SWIPE_MIN = 24 };   /* how far (drawing space) a drag on a side of the 1P select goes sideways to be a swipe */

/* The mouse in the menus (the port's). */
static bool menu_mouse(app *a, pass_input const *const in, int const elapsed)
{
	/* The mouse in the menus (the port's): pointing at a row puts the cursor on it (silently: no move sound), pointing
	 * at nothing hides the cursor (app/hit.h); the keys, the pad and the wheel show it again wherever the pointer is. A
	 * left click (released without a drag) confirms the pointed row, or the cursor's when it shows; a drag (or a touch's)
	 * scrolls a list; the right button goes back, the middle one is Triangle, the wheel Up / Down. The targets are the
	 * last frame's (app/hit.h), in frame coordinates. */
	a->fe.v_exit_held = false;
	if (g_touch_edit.open) {
		return false;   /* the layout editor takes every finger: nothing under it scrolls or clicks */
	}
	static bool fresh_press;   /* the press tracking starts over after the editor */
	if (g_touch_swallow) {   /* until the pointer is up, the closing touch is the editor's */
		if (!(a->plat.mouse_held & BUST_MOUSE_LEFT) && !(a->plat.mouse_pressed & BUST_MOUSE_LEFT)) {
			g_touch_swallow = false;
		}
		fresh_press = true;
		return false;
	}
	if ((!bust_auto_active() || bust_auto_touches() || a->plat.touch_sim) && (menus_up(a) ||
		(a->dview.active && a->dview.menu && !a->dview.free_cam && !a->pause.active))) {
		static bool pressed_here, dragging;   /* a press seen on a menu: the release of one that began elsewhere (a movie's skip) is no click */
		static int drag_y0, drag_last;
		/* the 1P select: a drag belongs to the part it started on; on a side it is a swipe, one dancer each */
		static int drag_x0;
		static bust_fe_sel_zone zone;
		static bool swiped;
		bool const on_select = a->fe_active && a->fe.screen == BUST_FE_SELECT && !port_screen(a);
		int mx = a->plat.mouse_x * bust_gfx_width(a->r) / (bust_gfx_pixel_width(a->r) > 0 ? bust_gfx_pixel_width(a->r) : 1);
		int my = bust_gfx_view_top(a->r) + a->plat.mouse_y * bust_gfx_height(a->r) / (bust_gfx_pixel_height(a->r) > 0 ? bust_gfx_pixel_height(a->r) : 1);   /* the drawing space's y (a view taller than 256 starts above 0) */
		static int slider_row = -1;   /* a press that began on a slider holds it to the release, wherever the pointer goes */
		if (fresh_press) {
			pressed_here = false; dragging = false; fresh_press = false; slider_row = -1;
		}
		bool held = (a->plat.mouse_held & BUST_MOUSE_LEFT) != 0, pressed = (a->plat.mouse_pressed & BUST_MOUSE_LEFT) != 0;
		if (pressed) {
			bust_hit_kind pk;
			int pi;
			slider_row = bust_hit_find(mx, my, &pk, &pi) && pk == BUST_HIT_SLIDER ? pi : -1;
			dragging = false; pressed_here = true; drag_y0 = drag_last = my;
			drag_x0 = mx; swiped = false;
			zone = on_select ? bust_fe_sel_zone_at(a->r, mx, my) : BUST_FE_ZONE_NONE;
		} else if (!held && !(a->plat.mouse_released & BUST_MOUSE_LEFT)) {
			dragging = false;   /* the pass after the release (which itself is no click): the free pointer points again */
		}
		if (held && !pressed && a->plat.mouse_moved) {
			if (!dragging && (my - drag_y0 > 6 || drag_y0 - my > 6)) {
				dragging = true;
			}
			bool const side = on_select && (zone == BUST_FE_ZONE_LEFT || zone == BUST_FE_ZONE_RIGHT);
			int const dx = mx - drag_x0, adx = dx < 0 ? -dx : dx, ady = my > drag_y0 ? my - drag_y0 : drag_y0 - my;
			if (on_select && adx > 6) {
				dragging = true;   /* sideways too: no click at its end */
			}
			if (dragging && slider_row < 0 && (!on_select || zone == BUST_FE_ZONE_LIST)) {   /* a held slider's move scrolls nothing */
				bust_hit_add_drag(my - drag_last);
			}
			if (side && pressed_here && !swiped && adx >= SWIPE_MIN && adx > ady && !bust_hit_under_prompt()) {
				a->fe.sel_swipe[zone == BUST_FE_ZONE_RIGHT] = dx < 0 ? 1 : -1;   /* 1 to the left */
				swiped = true;
				bust_hit_set_cursor_hidden(false);
			}
			drag_last = my;
		}
		/* the release of a press that did not drag; from the release event, since a touch's tap can go down and up
		 * within one frame, when the held state never shows it */
		bool click = pressed_here && (a->plat.mouse_released & BUST_MOUSE_LEFT) && !dragging && slider_row < 0;   /* a slider's press acted already */
		if (a->plat.mouse_released & BUST_MOUSE_LEFT) {
			pressed_here = false;
		}
		/* a pointer on a touch button is the button's, not the menu's */
		int tmx = 0, tmy = 0;
		frame_to_touch(a, a->plat.mouse_x, a->plat.mouse_y, &tmx, &tmy);
		if (bust_touch_overlay_covers(&g_touch, bust_settings_touch_buttons(a->settings), tmx, tmy) || debug_touch_covers(tmx, tmy) || in->touch_btn) {
			if (a->plat.mouse_released & BUST_MOUSE_LEFT) {
				pressed_here = false;
			}
			if (pressed) {
				zone = BUST_FE_ZONE_NONE; swiped = true;
			}
			click = pressed = false;
		}
		bust_hit_kind hk = BUST_HIT_NONE;
		int hi = -1;
		/* a key's capture owns the mouse: its buttons are keys while it waits, and the one taken is no click after it. A
		 * press off the list cancels it: on the tabs or the title, or the bar's BACK; the bar's other buttons are off then,
		 * and a press there does nothing. Neither is a key. */
		if (a->opage.open && a->opage.key_capture >= 0 && (a->plat.mouse_pressed & BUST_MOUSE_LEFT) && a->plat.mouse_in) {
			bust_hit_kind ck = BUST_HIT_NONE;
			int ci = 0;
			bool const back = bust_hit_find(mx, my, &ck, &ci) && ck == BUST_HIT_PAD && ((u32)ci & BUST_PAD_BACK);
			int const side = bust_fe_list_area_side(my);
			if (back || side < 0) {
				a->opage.cue = 0;
				bust_option_page_cancel_capture(&a->opage);
				play_ui_cue(a->sel_sfx, a->opage.cue);
			}
			if (back || side != 0) {
				a->plat.keys_pressed[BUST_KEY_MOUSE(0) / 8] = 0;   /* the mouse's buttons (256..263): no key */
			}
		}
		bool const shut = a->opage.open && bust_option_page_pointer_shut(&a->opage, a->plat.mouse_held || a->plat.mouse_pressed || a->plat.mouse_released);
		if (shut) {
			click = pressed = held = false;
			slider_row = -1;
		}
		bool hit = !shut && a->plat.mouse_in && bust_hit_find(mx, my, &hk, &hi) && !bust_touch_overlay_covers(&g_touch, bust_settings_touch_buttons(a->settings), tmx, tmy)
			&& !debug_touch_covers(tmx, tmy);
		if (slider_row >= 0 && (held || pressed)) {
			hit = true;
			hk = BUST_HIT_SLIDER;
			hi = slider_row;
			if (pressed && a->opage.open && !a->calib.open && !a->stest.open) {
				bust_option_page_slide_sound(&a->opage, bust_platform_ticks_us());   /* the press */
			}
		} else if (slider_row >= 0) {
			if ((a->plat.mouse_released & BUST_MOUSE_LEFT) && a->opage.open && !a->calib.open && !a->stest.open) {
				bust_option_page_slide_sound(&a->opage, bust_platform_ticks_us());   /* the lift */
			}
			slider_row = -1;
		}
		/* the versus select's EXIT held: it leaves once its outline is full (bust_frontend.v_exit_hold); let go before that,
		 * a short press is the tap, a longer one nothing */
		static bool exit_press;
		bool const over_exit = hit && hk == BUST_HIT_PAD && hi == (int)BUST_PAD_BACK && a->fe_active && a->fe.screen == BUST_FE_VERSUS;
		/* a drag sideways from the stage's picture: the next stage to the left, the one before to the right, one a drag */
		/* a page row's too (a sound test's name): its row takes the cursor first; the release after it is no tap */
		static bool stage_press, swipe_spent;
		static int swipe_row;
		if (pressed) {
			exit_press = over_exit;
			stage_press = hit && hk == BUST_HIT_SWIPE;
			swipe_row = stage_press ? hi : 0;
			swipe_spent = false;
		}
		int const sdx = mx - drag_x0, sdy = my > drag_y0 ? my - drag_y0 : drag_y0 - my;
		u32 stage_swipe = 0;
		if (stage_press && held && (sdx >= SWIPE_MIN || -sdx >= SWIPE_MIN) && (sdx > sdy || -sdx > sdy)) {
			stage_press = false;
			swipe_spent = true;
			stage_swipe = sdx < 0 ? BUST_PAD_RIGHT : BUST_PAD_LEFT;
			if (swipe_row > 0 && a->opage.open && !a->calib.open && !a->stest.open) {
				bust_option_page_point(&a->opage, swipe_row - 1);
			}
		}
		a->fe.v_exit_held = exit_press && held && over_exit;
		if (a->fe.v_exit_hold > BUST_VS_EXIT_TAP) {
			click = false;
		}
		/* the pointer owns the cursor only after it pointed at a row on purpose: while the last input was the keys, the
		 * pad or the wheel, a pointer drifting over nothing leaves the highlighted row alone */
		static bool pointer_last;
		/* a click that confirmed a row holds the highlight on it through the screen's leave: the pointer neither moves
		 * nor hides it until the leave is over (or, for a row that starts none, a few frames on) */
		static bool click_hold, hold_left;
		static int hold_wait;
		if (click_hold) {
			if (fe_leaving(a)) {
				hold_left = true;
			} else {
				if (!hold_left) {
					hold_wait -= elapsed;
				}
				if (hold_left || hold_wait <= 0) {
					click_hold = false;
				}
			}
		}
		if (a->pad_mask) {
			/* no row highlighted (the pointer went off the list): Confirm and Back first bring the highlight back, on the
			 * last row pointed at, and act only at the next press */
			bool const title = a->fe_active && a->fe.screen == BUST_FE_TITLE;
			if (bust_hit_cursor_hidden() && !title && (a->pad_mask & (BUST_PAD_CROSS | BUST_PAD_CIRCLE))) {
				a->pad_mask &= ~(u32)(BUST_PAD_CROSS | BUST_PAD_CIRCLE);
			}
			bust_hit_set_cursor_hidden(false); pointer_last = false; click_hold = false;
			bust_hit_set_pointer_owns(false);
			if (!a->plat.touch_sim && !a->plat.mouse_touch) {
				bust_platform_pointer_idle(&a->plat);   /* the pad or the keys took over */
			}
		} else if (click_hold) {
			hit = false;
		} else if ((a->plat.mouse_moved || pressed) && !dragging) {
			/* a tab, a bar button or a chevron is no row: over one the rows show no cursor, as off them */
			bool const on_row = hit && hk != BUST_HIT_PAD && hk != BUST_HIT_TAB && hk != BUST_HIT_SCROLL && hk != BUST_HIT_SWIPE;
			if (on_row) {
				bust_hit_set_cursor_hidden(false); pointer_last = true;
				bust_hit_set_pointer_owns(true);
			} else if (pointer_last && !a->plat.mouse_touch && !shut) {
				bust_hit_set_cursor_hidden(true);   /* a mouse off every row; a finger has no hover: a drag or a tap off the rows keeps it */
			}
		}
		/* a click, as a touch, confirms only the row it lands on: a click elsewhere (the pause's or the result prompt's
		 * RETRY / QUIT highlighted) does not pick the highlighted row (the left button is no universal confirm) */
		bool confirm = click && hit;
		if (hit && ((a->plat.mouse_moved && (!dragging || slider_row >= 0)) || click || pressed)) {
			bust_pause *const pd = prompt_up(a) ? prompt_up(a) : &a->pause;
			switch (hk) {
			case BUST_HIT_MENU: case BUST_HIT_SELECT: case BUST_HIT_VERSUS:
				if (!bust_hit_points(hk, pressed || held, click)) {
					break;
				}
				/* a tap or a click on a dancer only picks it: the touch CONFIRM confirms (a second tap aimed at a neighbour
				 * must not); a mouse click on the dancer already picked confirms it */
				if (hk != BUST_HIT_MENU && (a->plat.mouse_touch || !click || !fe_cell_is_cursor(&a->fe, hk, hi))) {
					confirm = false;
				}
				/* a row that is not offered takes neither the cursor nor the confirm (it would choose the row under the cursor),
				 * but the 2 player row, which takes both and says what it needs (frontend.h versus_locked) */
				if (hk == BUST_HIT_MENU && !(hi < a->fe.menu_count && (a->fe.menu_row[hi].enabled || a->fe.menu_row[hi].action == BUST_FE_ACT_VERSUS))) {
					confirm = false;
				}
				if (a->fe_active && !port_screen(a)) {
					a->fe.point = hi;
				}
				break;
			case BUST_HIT_LIST: {   /* a heading or a locked row does not confirm the row under the cursor */
				bool on_row = true;
				if (a->calib.open) {
					on_row = bust_calibrate_point(&a->calib, hi);
				} else if (a->stest.open) {
					on_row = bust_shader_test_point(&a->stest, hi);
				} else if (a->slot_screen.open) {
					on_row = bust_slot_screen_point(&a->slot_screen, hi);
				} else if (a->np.open) {   /* NETWORK: its own cursor (a tap confirmed the row under it, not the tapped one) */
					on_row = bust_netplay_point(&a->np, hi);
				} else if (a->opage.open) {
					/* a finger selects as it taps, not as it lands: what the tap does depends on the row it found */
					a->opage.cue = 0;
					if (bust_option_page_key_row(&a->opage, hi)) {   /* a key row's label: no place, and a click there does nothing */
						if (click || !a->plat.mouse_touch) {
							bust_option_page_point_place(&a->opage, hi, -1);
						}
						on_row = false;
					} else {
						on_row = click ? bust_option_page_tap(&a->opage, hi, a->plat.mouse_touch) : !a->plat.mouse_touch && bust_option_page_point(&a->opage, hi);
					}
					if (a->opage.cue) {
						play_ui_cue(a->sel_sfx, a->opage.cue);   /* a sound test's step */
					}
				}
				confirm = confirm && on_row;
				break;
			}
			case BUST_HIT_SLIDER:
				if (pressed || held) {
					int const at = bust_fe_list_slider_at(hi, mx);
					if (a->calib.open) {
						bust_calibrate_slide(&a->calib, at);
					} else if (a->opage.open) {
						bust_option_page_slide(&a->opage, hi, at);
					}
				}
				confirm = false;   /* the press acted already */
				break;
			case BUST_HIT_OPTION:
				if (a->opage.open && !a->calib.open && !a->stest.open) {
					if (click) {
						a->opage.cue = 0;
						bust_option_page_choose(&a->opage, hi & 0xff, (hi >> 8) - 1);
						if (a->opage.cue) {
							play_ui_cue(a->sel_sfx, a->opage.cue);   /* a choice changed by a tap or a click sounds as a step */
						}
					} else if (!a->plat.mouse_touch) {
						bust_option_page_point_place(&a->opage, hi & 0xff, (hi >> 8) - 1);   /* a finger landing (a drag's start) leaves the cursor: its tap selects */
					}
				}
				confirm = false;   /* the click acted already */
				break;
			case BUST_HIT_PAUSE:
				if (pd->active && hi >= 0 && hi < 3) {
					pd->choice = hi;
				}
				break;
			case BUST_HIT_PAD:
				if (click) {
					a->pad_mask |= (u32)(u16)hi;
				}
				confirm = false;
				break;
			case BUST_HIT_STAGE:
				/* a stage's name: the mouse over it shows the stage, as it picks a row; a click on the stage shown confirms
				 * it (a finger's tap only shows it: the touch CONFIRM confirms) */
				if (a->fe_active && click && !a->plat.mouse_touch && a->fe.v_stage == hi) {
					a->pad_mask |= BUST_PAD_CROSS;
				} else if (a->fe_active && (click || !a->plat.mouse_touch)) {
					a->fe.v_stage_tap = hi;
				}
				confirm = false;
				break;
			case BUST_HIT_SWIPE:   /* index 0 the versus select's picture; else a page row's (index - 1): a tap is the row's */
				if (hi > 0 && a->opage.open && !a->calib.open && !a->stest.open && click && !swipe_spent) {
					a->opage.cue = 0;
					bust_option_page_tap(&a->opage, hi - 1, a->plat.mouse_touch);
					if (a->opage.cue) {
						play_ui_cue(a->sel_sfx, a->opage.cue);
					}
				}
				confirm = false;
				break;
			case BUST_HIT_TAB:
				if (click && a->manual.open) {
					if (bust_manual_tab(&a->manual, hi)) {
						play_ui_cue(a->sel_sfx, BUST_FE_SEL_CUE_MOVE);
					}
				} else if (click && bust_option_page_tab(&a->opage, hi)) {
					play_ui_cue(a->sel_sfx, BUST_FE_SEL_CUE_MOVE);
				}
				confirm = false;
				break;
			case BUST_HIT_SCROLL:
				if (click) {
					bust_hit_add_wheel(hi);
				}
				confirm = false;
				break;
			case BUST_HIT_COSTUME:
				if (click && a->fe_active) {
					bust_fe_costume_toggle(&a->fe);
				}
				confirm = false;
				break;
			case BUST_HIT_CHOICE:
				/* the practice result's RETRY (Left) / QUIT (Right): pointing picks it without a sound */
				if (a->prac_state == 3) {
					a->prac_choice = (hi & BUST_PAD_RIGHT) ? 1 : 0;
				}
				break;
			case BUST_HIT_DVIEW:
				if (a->dview.active && a->dview.menu && !a->dview.free_cam && hi >= 0 && hi <= 18) {
					a->dview.row = hi;   /* pointed at or clicked: the row is chosen */
					if (click && hi == 18) {
						a->dview_latch |= BUST_PAD_CROSS;   /* the camera row's own press: the free camera */
					}
				}
				confirm = false;
				break;
			default:
				break;
			}
		}
		a->pad_mask |= stage_swipe;
		if (confirm) {
			a->pad_mask |= BUST_PAD_CROSS;
			/* the name entry's keys start no leave: a quick second click is a second letter */
			click_hold = !bust_slot_screen_typing(&a->slot_screen); hold_left = false; hold_wait = 8; pointer_last = false;
			bust_hit_set_cursor_hidden(false);
		}
		if (click && a->fe_active && a->fe.screen == BUST_FE_TITLE) {
			a->pad_mask |= BUST_PAD_START;
		}
		if ((a->plat.mouse_pressed & BUST_MOUSE_RIGHT) || a->plat.back_pressed) {
			a->pad_mask |= BUST_PAD_BACK;
		}
		if (a->plat.mouse_pressed & BUST_MOUSE_MIDDLE) {
			a->pad_mask |= BUST_PAD_TRIANGLE;
		}
		/* the wheel scrolls the list shown, the selection stays. The Dance View's menu has no scrolling list: there the
		 * wheel steps the chosen row's value (down: the next), and under its free camera the distance */
		if (a->dview.active && !prompt_up(a)) {
			if (a->plat.mouse_wheel) {
				bust_dview_wheel(&a->dview, -a->plat.mouse_wheel);
			}
		} else if (a->plat.mouse_wheel) {
			bust_hit_add_wheel(-a->plat.mouse_wheel);
		}
		if (on_select) {
			static int sel_drag;   /* the dancer list scrolls with the front end's tick, not where it is drawn */
			if (pressed) {
				sel_drag = 0;
			}
			a->fe.sel_wheel += bust_hit_take_rows(BUST_FE_SEL_PITCH, &sel_drag);
		}
	}
	return false;
}

/* The touch buttons and the mouse in the menus. */
static bool input_pointer(app *const a, pass_input *const in, int const elapsed)
{
	if (touch_buttons(a, in)) {
		return true;
	}
	if (menu_mouse(a, in, elapsed)) {
		return true;
	}
	/* the credits end on a tap, as on Start */
	if (a->credits_active && (a->plat.mouse_pressed & BUST_MOUSE_LEFT)) {
		a->pad_mask |= BUST_PAD_START;
	}
	return false;
}

/* Every prompt takes its input here (the one up, prompt_up): the keys and the pad, Esc and the platform's back as its BACK
 * for REALLY QUIT? and the round end's prompt (the pause, Free Play's and the Dance View's dialog take none: Esc does
 * nothing over them), its cue played, the presses spent. Hidden by the console's `hud off` (prompts_draw), it takes nothing,
 * and the presses are spent all the same. What each prompt's choice does: here when it is the prompt's own (REALLY QUIT?'s
 * YES, the Dance View's QUIT, the round end's SKIP and its closing), else carried out by round_choice at input_pause's place
 * in the pass (RETRY, EXIT, QUIT: the pause's, the round end's and Free Play's are the same choices). Returns 1 when a
 * prompt was up, -1 for YES (the program ends), 0 when none was. */
static int prompts_input(app *const a, bool kb_esc, bool kb_back)
{
	bust_pause *const p = prompt_up(a);
	if (!p) {
		return 0;
	}
	/* the pause and Free Play's prompt are a round's: not under the front end, the credits, the Dance View, practice's
	 * result or a settings screen (those take the input) */
	bool const round_prompt = p == &a->pause || p == &a->free_prompt || p == &a->tut_prompt || p == &a->vs_prompt || p == &a->loss_prompt;
	if (round_prompt && (a->fe_active || a->credits_active || a->dview.active || a->prac_state == 3 || a->slot_screen.open)) {
		return 0;
	}
	bool const esc_backs = p == &a->quit_dlg || p == &a->end_dlg || p == &a->import_dlg || p == &a->net_dlg || p == &a->net_gone;
	bust_pause_result r = BUST_PAUSE_NONE;
	if (!g_con.hide_hud) {
		/* a versus round's pause and its end prompt read their owner's buttons alone: the other player neither moves nor
		 * answers them */
		bool const owned = (p == &a->pause && a->versus_state == 1 && a->battle.versus) || p == &a->vs_prompt;
		u32 const mine = owned && a->pause_owner == 1 && !a->net_state ? a->pad2_mask : a->pad_mask;
		r = bust_pause_tick(p, esc_backs && (kb_esc || kb_back) ? BUST_PAD_BACK : mine);
		if (p->cue) {
			bust_cue const c = { BUST_CUE_ANY_SLOT, p->cue, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 }; bust_cue_play(&c);
		}
		p->cue = 0;
	}
	/* the prompt took the buttons; SELECT stays for the help box's toggle (input_debug) where the prompt shows its button */
	a->pad_mask = p == help_prompt(a, true) ? a->pad_mask & BUST_PAD_SELECT : 0;
	a->pad2_mask = 0;
	a->pad_held = a->pad2_held = 0;
	if (p == &a->quit_dlg) {
		return r == BUST_PAUSE_YES ? -1 : 1;
	}
	if (p == &a->net_dlg) {
		if (r == BUST_PAUSE_RETRY) {
			net_to_select(a);
		} else if (r == BUST_PAUSE_QUIT) {
			net_leave(a, NULL);
		}
		return 1;
	}
	if (p == &a->net_gone) {
		if (r == BUST_PAUSE_YES || r == BUST_PAUSE_NO) {
			net_gone_answer(a, r == BUST_PAUSE_YES);
		}
		return 1;
	}
	if (p == &a->import_dlg) {
		if (r == BUST_PAUSE_YES || r == BUST_PAUSE_NO) {
			bust_infof("import: %s\n", r == BUST_PAUSE_YES ? "trying again" : "not trying again");
		}
		if (r == BUST_PAUSE_YES) {
			a->want_import = true;   /* the picker again (import_pass) */
		} else if (r == BUST_PAUSE_NO && a->fe_active && a->fe.screen == BUST_FE_TITLE) {
			bust_fe_open_menu(&a->fe);   /* NO: on to the main menu (the first start's picker opens over the title) */
		}
		return 1;
	}
	if (p == &a->pause && r == BUST_PAUSE_MANUAL) {
		/* Practice's MANUAL: the manual over the held round; the pause stays up under it, back when it closes */
		a->pause.active = true;
		if (bust_ascifont_ready(&a->fe_art.font)) {
			bust_manual_open(&a->manual);
		}
		bust_cue const c = { BUST_CUE_ANY_SLOT, a->manual.open ? BUST_PAUSE_CUE_SELECT : BUST_PAUSE_CUE_BACK, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 };
		bust_cue_play(&c);
		return 1;
	}
	if (p == &a->view_dlg) {
		if (r == BUST_PAUSE_QUIT) {
			a->dview_quit = true;
			bust_cue const c = { BUST_CUE_ANY_SLOT, BUST_PAUSE_CUE_SELECT, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 };
			bust_cue_play(&c);
		}
		return 1;
	}
	if (p == &a->end_dlg && !a->end_dlg.active) {   /* closed: the game runs again */
		a->held_block = ~0u;   /* until released (input_read) */
		a->prompt_closed = true;
		bust_platform_set_audio_hold(&a->plat, BUST_MIXER_HOLD_NONE, 0);
		bust_platform_reset_clock();   /* no catch-up frames for the time frozen */
		if (r == BUST_PAUSE_SKIP) {
			bust_battle_skip_finale(&a->battle);
		}
	}
	if (p == &a->end_dlg && r != BUST_PAUSE_RETRY && r != BUST_PAUSE_QUIT) {
		r = BUST_PAUSE_NONE;   /* CONTINUE, SKIP: done above */
	}
	if (r != BUST_PAUSE_NONE) {
		a->choice_from = p; a->choice = r;
	}
	return 1;
}

/* ESCAPE: the screen's prompt. */
static bool input_escape(app *const a, pass_input const *const in)
{

	/* ESCAPE (Esc) is the same everywhere: it opens the screen's prompt (.claude/docs/engine/MENUS.md "Esc and the prompts"). On the menus
	 * (the front end, its screens, the credits, the round's own menus) REALLY QUIT?, with what plays ducked; in a round's
	 * play the pause (as Start); from the song's end to the round's the round end prompt, the game frozen under it
	 * (CONTINUE / RETRY / QUIT, CONTINUE / SKIP / QUIT over Fever Time); in the Dance View its dialog; the attract battle
	 * ends to the title (as any button). While a prompt is
	 * up, Esc or BACK closes it as NO / CONTINUE. A loading page ignores Esc and Pause (they
	 * neither stop the loading nor open a prompt after it: a latched Esc would open one at the round's
	 * first frame). BACK where the front end has nowhere to go back to (the title, the top menu) asks REALLY
	 * QUIT? too. The window's close button quits at once. */
	g_quit_font = a->fe_art.font.tex ? &a->fe_art.font : &a->dview.font;
	g_bar_art = &a->fe_art;
	if (a->opage.open && a->opage.key_capture >= 0) {
		return false;   /* a key's capture takes every key, Esc (its cancel) and BACK's too */
	}
	{
		bool kb_back = bust_input_map_action(in->map, a->plat.keys_pressed, BUST_ACTION_BACK);
		bool kb_esc = bust_input_map_action(in->map, a->plat.keys_pressed, BUST_ACTION_ESCAPE);
		/* PAUSE (P) is Start only where a pause can open (map_pad keeps the keyboard's Start out of a battle) */
		if (bust_input_map_action(in->map, a->plat.keys_pressed, BUST_ACTION_PAUSE) && in->can_pause_now) {
			a->pad_mask |= BUST_PAD_START;
		}
		bool const fe_root = fe_at_root(a);
		/* A phone's own screen (bust_settings_phone): no REALLY QUIT?, Home is the way out; the system's Back at the title or
		 * the top menu sends the app behind the others (Android's root activity), elsewhere in the menus it goes back;
		 * in a round it does nothing (an edge swipe while playing the touch buttons is easily made; the pause has its
		 * button). A return from the background (not from the recent apps' list or the shade alone) pauses a round. */
		bool const phone = bust_settings_phone(a->settings);
		if (phone && a->plat.back_pressed && !in->menu_ctx) {
			a->plat.back_pressed = false;
		}
		bool esc_from_background = false;
		if (a->plat.resumed_from_stop) {
			a->plat.resumed_from_stop = false;
			if (!in->menu_ctx && !loading_page.active && a->demo_state == 0) {
				esc_from_background = !kb_esc;
				kb_esc = true;
			}
		}
		if (phone && fe_root && !a->quit_dlg.active && !a->import_dlg.active && (kb_esc || kb_back || a->plat.back_pressed)) {
			bust_platform_send_to_back(&a->plat);
			kb_esc = kb_back = false;
			a->pad_mask &= ~BUST_PAD_BACK;
		}
		/* the platform's back key goes back on a menu (above); anywhere else it is Esc */
		if (a->plat.back_pressed && !in->menu_ctx && !(a->dview.active && a->dview.menu && !a->dview.free_cam)) {
			kb_esc = true;
		}
		if (loading_page.active) {
			kb_esc = kb_back = false;   /* a loading screen takes no Esc */
		}
		if (bust_slot_screen_typing(&a->slot_screen) || cheevos_typing(a)) {
			kb_esc = kb_back = false;   /* a name being typed: Esc and the keys are the name's */
		}
		if (a->quit_dlg.active && a->quit_in_fe && !a->fe_active && !a->credits_active) {
			a->quit_dlg.active = false;   /* the selects ended under it */
		}
		int const taken = prompts_input(a, kb_esc, kb_back);
		if (taken < 0) {
			return true;   /* REALLY QUIT?'s YES */
		}
		if (taken) {
			/* a prompt took the keys, Esc among them */
		} else if (kb_esc || (kb_back && in->menu_ctx && fe_root)) {
			bool const round_menu = a->free_state == 2 || a->versus_state == 2 || a->prac_state == 3;   /* a round's own menus after it: REALLY QUIT? */
			/* a lost round's own screens: the countdown takes Esc as Cross (it speeds the count up; a phone back from the
			 * background does nothing there), its GAME OVER and the loss's prompt take nothing */
			int const cd = !a->fe_active && a->battle.running && a->battle.phase == BUST_PHASE_RESULT ? a->battle.cd_state : 0;
			bool const in_round = !a->fe_active && !a->credits_active && !loading_page.active && !port_screen(a) &&
				!round_menu;
			if (round_menu && !a->fe_active) {
				/* a round's own prompt after it (Free Play's, practice's result): still the round, its QUIT is the way out */
			} else if (kb_esc && a->manual.open && !a->fe_active) {
				a->pad_mask |= BUST_PAD_BACK;   /* the manual over Practice's pause: Esc closes it, back to the pause */
			} else if (kb_esc && cd == 1) {
				if (!esc_from_background) {
					a->pad_mask |= BUST_PAD_CROSS;
				}
			} else if (kb_esc && (cd == 2 || cd == 4)) {
				/* nothing */
			} else if (kb_esc && a->demo_state == 1) {
				a->pad_mask |= BUST_PAD_START;   /* the attract battle: Esc ends it as a button does, to the title */
			} else if (kb_esc && in_round && a->dview.active) {
				a->pad_mask |= BUST_PAD_START;   /* the Dance View's CANCEL / QUIT (once up, it takes Esc: prompts_input) */
			} else if (kb_esc && in_round && a->pause.active) {
				/* the pause is the prompt already */
			} else if (kb_esc && in->can_pause_now) {
				a->pad_mask |= BUST_PAD_START;
			} else if (kb_esc && in_round && a->demo_state == 0 && a->battle.phase != BUST_PHASE_PLAY) {
				a->end_dlg = bust_battle_in_finale(&a->battle) ? a->end_fever : a->end_retry;
				bust_pause_open(&a->end_dlg);
				bust_platform_set_audio_hold(&a->plat, BUST_MIXER_HOLD_FREEZE, 0);
				bust_cue const c = { BUST_CUE_ANY_SLOT, a->end_dlg.cue, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 };
				bust_cue_play(&c);
				a->pad_mask = a->pad2_mask = 0;
				a->pad_held = a->pad2_held = 0;
			} else if (phone && !in_round && a->demo_state == 0) {
				a->pad_mask |= BUST_PAD_BACK;   /* Esc on a phone's menus: back, never REALLY QUIT? */
			} else if (!in_round || a->demo_state != 0) {
				bust_pause_open(&a->quit_dlg);
				a->quit_in_fe = a->fe_active;
				bust_platform_set_audio_hold(&a->plat, BUST_MIXER_HOLD_DUCK, QUIT_DUCK_PERCENT);
				bust_cue const c = { BUST_CUE_ANY_SLOT, a->quit_dlg.cue, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 };
				bust_cue_play(&c);
				a->pad_mask = a->pad2_mask = 0;
				a->pad_held = a->pad2_held = 0;
			}
		}
		if (!menus_prompt_up(a) && !(g_con.hold && a->battle.running) && !(tutorial_live(a) && (a->tut.frozen || a->tut_wait))) {   /* the console's hold and a lesson's keep their own */
			bust_platform_set_audio_hold(&a->plat, BUST_MIXER_HOLD_NONE, 0);
		}
		bust_hit_set_under_prompt(prompt_up(a) != NULL);   /* every prompt: what is under it takes no pointer */
	}

	return false;
}

/* The PC shortcuts (.claude/docs/engine/MENUS.md "PC shortcuts"): Alt+Enter, and F11 while no action has it, switch between
 * windowed and the last full-screen type (BORDERLESS the first time); Alt+F4 quits (platform/sdl.c). The window follows
 * through the settings' change (apply_window), and the choice is saved as SYSTEM's WINDOW TYPE row. */
static void input_shortcuts(app *const a, pass_input const *const in)
{
	static int last_full = BUST_WINDOW_TYPE_BORDERLESS;
	int const f11 = BUST_KEY_HID(68);
	bool const capture = a->opage.open && a->opage.key_capture >= 0;
	bool const toggle = a->plat.fullscreen_toggle ||
		(!capture && bust_key_on(a->plat.keys_pressed, f11) && !bust_input_map_bound(in->map, f11));
	a->plat.fullscreen_toggle = false;
	if (!toggle || a->headless) {
		return;
	}
	int const t = bust_settings_window_type(a->settings);
	if (t == BUST_WINDOW_TYPE_WINDOWED) {
		bust_settings_set_window_type(a->settings, last_full);
	} else {
		last_full = t; bust_settings_set_window_type(a->settings, BUST_WINDOW_TYPE_WINDOWED);
	}
}

/* The debug keys, the autosave and the help box's toggle. */
static bool input_debug(app *const a, pass_input const *const in)
{
	debug_touch_keys(a, true, true);   /* the debug buttons' presses, as the keys' */
	input_shortcuts(a, in);
	/* The console's key (the key under Esc, or an unbound `): the box, anywhere, over a frozen game: the debug
	 * freeze's own state, which takes the next pass (closing it resumes). */
	if (!bust_debug_tools_on(a->settings)) {
		a->plat.console_key = false;   /* no console without the debug tools */
	}
	if (bust_debug_tools_on(a->settings) && !a->paused && (a->plat.console_key || (bust_key_on(a->plat.keys_pressed, '`') && !bust_input_map_bound(in->map, '`')))) {
		/* `live`: the game runs on under it (input_read reads its keys and draws it over each picture) */
		a->paused = !g_con.live;
		a->con_resume = !g_con.live;
		g_con.open = true;
		g_con.scroll = 0;
		/* the press is spent here: the freeze's pass reads this read's keys and text again (the key's own character) */
		a->plat.console_key = false;
		bust_key_set(a->plat.keys_pressed, '`', false);
		a->plat.text[0] = 0;
		printf("debug: console\n");
		return false;
	}
	/* The debug controls: R resets the stage, F9
	 * freezes the loop. They read the raw keys, so
	 * they work whatever the pad is bound to, and only in a
	 * battle (P also opens the PC settings from the option
	 * screen, which froze the next battle). */
	{
		/* not behind a loading page: R there restarted a round not built yet, its song under the page and again at the close */
		bool const in_battle = !a->fe_active && !port_screen(a)
			&& !round_pending && !loading_page.active;
		u8 dkeys[sizeof(a->plat.keys_pressed)];
		debug_keys(a, dkeys);
		if (!in_battle) {
			bust_key_set(dkeys, BUST_DEBUG_KEY_PAUSE, false);
			bust_key_set(dkeys, 'r', false);
			a->paused = false;
		}
		/* nor under a prompt (the pause, a round's end prompts): the round restarted behind it, the prompt left up */
		if (prompt_up(a)) {
			bust_key_set(dkeys, 'r', false);
		}
		bust_debug_action act = bust_debug_poll(&a->dbg, dkeys,
			(int)sizeof(dkeys) * 8, &a->paused);
		/* the press is spent: the freeze's pass reads this read's keys again, where F9 under the console would toggle again */
		if (act == BUST_DEBUG_PAUSE) {
			bust_key_set(a->plat.keys_pressed, BUST_DEBUG_KEY_PAUSE, false);
		}
		if (in_battle) {
			debug_round_keys(a, dkeys);
		}
		if (bust_key_on(dkeys, BUST_KEY_HID(65))) {   /* F8: said on screen too (a line that only shows on the next warning says nothing) */
			g_errline.on = !g_errline.on;
			printf("debug: error line %s\n", g_errline.on ? "on" : "off");
			debug_line_set(bust_tr_text(g_errline.on ? "notice.error_line_on" : "notice.error_line_off"));
		}
		freecam_switch(a);   /* F7, or the console's `freecam` */
		if (g_con.want_reset && in_battle) {
			act = BUST_DEBUG_RESET;
		}
		g_con.want_reset = false;
		if (act == BUST_DEBUG_RESET) {
			/* the round from the start, the stage with it */
			restart_round(&a->battle, &a->setup, &a->plat, a->music, a->music_song, &a->music_playing, &a->sfx_ctx);
			a->round_reported = false;
			printf("reset\n");
		}
	}


	/* Autosave whatever changed outside the explicit saves (a binding, a setting, an unlock), checked once a second of the wall
	 * clock, never while a round plays (its end saves): the check hashes everything a save holds. Only a change is saved,
	 * by the slots' writer thread; a write that failed is found here and is due again. */
	{
		static u64 last_check;
		u64 const now = bust_platform_micros();
		bool const playing = !a->fe_active && a->battle.running && a->battle.phase != BUST_PHASE_DONE;
		if (!playing && now - last_check >= 1000000u) {
			last_check = now;
			bust_slots_poll(a->slots);
			if (bust_slots_changed(a->slots)) {
				bust_slots_autosave_begin(a->slots);
			}
		}
	}

	/* SELECT shows or hides the menus' description box (not on the dancer selects, where SELECT is costume B, nor
	 * while a key or button is being bound) */
	if ((a->pad_mask & BUST_PAD_SELECT) && !(a->opage.open && a->opage.key_capture >= 0)) {
		char const *hk;
		if (help_target(&a->fe, a->fe_active, &a->opage, &a->slot_screen, help_prompt(a, true), &hk)) {
			bust_settings_set_menu_help(a->settings, !bust_settings_menu_help(a->settings));
			help_shown(bust_settings_menu_help(a->settings) != 0);
			a->pad_mask &= ~(u32)BUST_PAD_SELECT;
		}
	}
	return false;
}

/* The SOUND page's tests: a song's track (the label's XA channel: the labels are not in channel order), its stop (the
 * screen's own song starts again), a sound effect. */
static void sound_test(app *const a, int const event)
{
	if (event == BUST_PAGE_EV_PLAY_SONG) {
		int const ch = bust_content_get()->ui.opt_test_xa[bust_page_value_get(NULL, "test_song", 0)] + (bust_settings_alt_song(a->settings) ? 0x10 : 0);
		if (a->music && bust_music_play(a->music, ch)) {
			bust_platform_set_music(&a->plat, a->music);
			a->music_playing = ch;
		}
	} else if (event == BUST_PAGE_EV_STOP_SONG && a->music) {
		bust_music_stop(a->music);
		a->music_playing = -1;
		a->fe_song = -5;
	} else if (event == BUST_PAGE_EV_PLAY_SFX) {
		bust_cue const c = { BUST_CUE_ANY_SLOT, (u16)bust_page_value_get(NULL, "test_sfx", 0), BUST_CUE_VOLUME_DEFAULT, 0, false, 0 };
		bust_cue_play(&c);
		/* how long it plays: its own clip's length (half a second for one that has none to measure) */
		bust_sfx const *const bank = a->sfx_ctx.sfx ? a->sfx_ctx.sfx : a->sfx_ctx.fe;
		u32 frames = 0, rate = 0;
		int volume;
		s16 *const clip = bank ? bust_sfx_cue_clip(bank, (u16)c.sfx_id, &frames, &rate, &volume) : NULL;
		a->opage.sfx_ms = clip && rate ? (int)((u64)frames * 1000u / rate) : 500;
		free(clip);
	} else if (event == BUST_PAGE_EV_STOP_SFX) {
		bust_platform_stop_voices(&a->plat);
	}
}

/* A settings page and the save slots take the input first. */
static bool input_overlays(app *a)
{
	/* the manual: its pages, BACK closes it; the list under it gets nothing */
	if (a->manual.open) {
		static u32 manual_ticks;   /* the turn's slide runs on the menus' clock */
		bust_manual_tick(&a->manual, ui_ticks - manual_ticks > 20 ? 1 : (int)(ui_ticks - manual_ticks));
		manual_ticks = ui_ticks;
		if (bust_manual_input(&a->manual, a->pad_mask) && a->manual.cue) {
			play_ui_cue(a->sel_sfx, a->manual.cue);
		}
		a->pad_mask = 0;
		a->pad_held = a->pad2_held = 0;
		return false;
	}
	if (a->stest.open) {   /* the BENCHMARK's screen over the SHADERS page takes the input */
		if (bust_shader_test_input(&a->stest, a->pad_mask) && a->stest.cue) {
			play_ui_cue(a->sel_sfx, a->stest.cue);
		}
		a->pad_mask = 0;
		a->pad_held = a->pad2_held = 0;
		a->opage.covered = a->stest.open;
	}
	/* The save-slot screen takes the input first. */
	if (a->calib.open) {
		if (bust_calibrate_input(&a->calib, a->pad_mask) && a->calib.cue) {
			play_ui_cue(a->sel_sfx, a->calib.cue);
		}
		a->pad_mask = 0;
		a->pad_held = a->pad2_held = 0;
		bust_calibrate_tick(&a->calib, &a->plat, (f64)bust_platform_micros() / 1e6);
		a->opage.covered = a->calib.open;
	}
	{   /* RETROACHIEVEMENTS' login: the system's keyboard for the field being typed (a phone's or a tablet's shown, the
		 * password's hiding what is typed), put away when the typing ends; the page left forgets the password */
		static int was_field, raise_in;   /* raise_in: frames until the next field's keyboard, 0 none due */
		int const field = cheevos_typing(a) ? bust_cheevos_page_typing() : 0;
		if (field != was_field) {
			/* from one field to the other the keyboard goes down and comes back some frames later: a phone that is asked
			 * to hide and show in one frame ends with it hidden */
			if (was_field) {
				(was_field == 2 ? bust_platform_password_keyboard : bust_platform_console_keyboard)(&a->plat, false);
			}
			raise_in = !field ? 0 : was_field ? 12 : 1;
		}
		if (raise_in && !--raise_in) {
			(field == 2 ? bust_platform_password_keyboard : bust_platform_console_keyboard)(&a->plat, true);
		}
		if (field) {
			if (bust_cheevos_page_type(a->plat.text, bust_platform_edit_key(&a->plat, BUST_EDIT_BACKSPACE) || bust_key_on(a->plat.keys_pressed, '\b'),
					bust_key_on(a->plat.keys_pressed, '\r'), bust_key_on(a->plat.keys_pressed, 27))) {
				play_ui_cue(a->sel_sfx, BUST_FE_SEL_CUE_MOVE);
			}
			a->plat.text[0] = 0;
		} else if (!(a->opage.open && !strcmp(a->opage.name, BUST_CHEEVOS_PAGE))) {
			bust_cheevos_page_leave();
		}
		was_field = field;   /* the field the keyboard is up for: a change made by this pass is seen by the next */
	}
	if (a->opage.open) {
		if (bust_option_page_input(&a->opage, a->pad_mask, a->plat.keys_pressed, (int)sizeof(a->plat.keys_pressed) * 8)) {
			play_ui_cue(a->sel_sfx, a->opage.cue);
			a->pad_mask = 0;
			a->pad_held = a->pad2_held = 0;
		}
		int const event = a->opage.event;
		a->opage.event = BUST_PAGE_EV_NONE;
		if (event == BUST_PAGE_EV_CALIBRATE) {
			bust_calibrate_open(&a->calib, a->settings, a->sfx_ctx.sfx ? a->sfx_ctx.sfx : a->sfx_ctx.fe, (f64)bust_platform_micros() / 1e6);
			a->opage.covered = true;
		} else if (event == BUST_PAGE_EV_BENCHMARK) {
			shader_test_open(a);
		} else if (event == BUST_PAGE_EV_TOUCH_LAYOUT) {
			a->want_touch_layout = true;
		} else if (event == BUST_PAGE_EV_DISC) {   /* SYSTEM's GAME DATA: its page in SYSTEM's place */
			bust_option_page_abandon(&a->opage);
			open_page(&a->opage, BUST_PACKS_PAGE, a->slots, &a->slot, &a->progress, &a->run);
		} else if (event == BUST_PAGE_EV_PACKS) {
			packs_asked(a);
		} else {
			sound_test(a, event);
		}
		if (bust_platform_take_folder(&a->plat)) {   /* a folder of packs just chosen: GAME DATA reads it */
			packs_folder_chosen(a);
		}
		if (a->opage.changed) {   /* the slot's settings or record: saved, and the battles take them */
			a->opage.changed = false;
			if (a->progress) {
				bust_battle_set_mods(&a->progress->mods);
			}
			bust_slots_autosave_begin(a->slots);
		}
	}
	{   /* a phone's or a tablet's keyboard for a name: up as RENAME starts from a touch or when its name is tapped, put away
		 * when a question comes up or the name is left */
		static bool was_typing;
		bool const typing = bust_slot_screen_typing(&a->slot_screen) && !a->slot_screen.ask;
		if (typing && ((!was_typing && a->plat.mouse_touch) || a->slot_screen.keyboard)) {
			bust_platform_name_keyboard(&a->plat, true);
		} else if (!typing && was_typing) {
			bust_platform_name_keyboard(&a->plat, false);
		}
		a->slot_screen.keyboard = false;
		was_typing = typing;
	}
	if (a->slot_screen.open) {
		if (bust_slot_screen_typing(&a->slot_screen)) {
			bust_slot_screen_type(&a->slot_screen, a->plat.text, bust_platform_edit_key(&a->plat, BUST_EDIT_BACKSPACE),
				bust_key_on(a->plat.keys_pressed, '\r'), bust_key_on(a->plat.keys_pressed, 27));
			a->plat.text[0] = 0;
			if (a->slot_screen.cue) {
				play_ui_cue(a->sel_sfx, a->slot_screen.cue);
			}
			if (a->slot_screen.renamed) {
				bust_slots_save(a->slots, a->slot_dir);   /* the slot renamed may not be the one in use */
			}
		}
		if (bust_slot_screen_input(&a->slot_screen, a->pad_mask)) {
			play_ui_cue(a->sel_sfx, a->slot_screen.cue);
			a->pad_mask = 0;
			a->pad_held = a->pad2_held = 0;
			if (a->slot_screen.renamed) {
				bust_slots_save(a->slots, a->slot_dir);
			}
			if (a->slot_screen.taken) {   /* a new or copied save in use, the screen still up */
				a->slot_screen.taken = false;
				bust_slots_autosave(a->slots);
				take_slot(a);
			}
		}
		if (!a->slot_screen.open) {
			/* The player chose a slot: the game
			 * takes it, and so do the
			 * bindings. */
			int const pick = bust_slot_screen_choice(&a->slot_screen);
			if (pick >= 0) {
				bust_slots_select(a->slots, pick);
			}
			bust_slots_autosave(a->slots);
			take_slot(a);
		}
	}
	if (a->np.open) {   /* NETWORK (app/netplay.h) */
		if (bust_netplay_typing(&a->np)) {
			if (bust_netplay_type(&a->np, a->plat.text, bust_platform_edit_key(&a->plat, BUST_EDIT_BACKSPACE), bust_key_on(a->plat.keys_pressed, '\r'),
					bust_key_on(a->plat.keys_pressed, 27)) && a->np.cue) {
				play_ui_cue(a->sel_sfx, a->np.cue);
			}
			a->plat.text[0] = 0;
		}
		if (bust_netplay_input(&a->np, a->pad_mask)) {
			if (a->np.cue) {
				play_ui_cue(a->sel_sfx, a->np.cue);
			}
			a->pad_mask = 0;
			a->pad_held = a->pad2_held = 0;
		}
	}

	return false;
}

/* A finished run goes on at once. */
static bool input_run_end(app *a)
{
	/* A finished run goes on at once (mode13_exit after the GAME OVER tail or the twelfth win): lost, mode 31 {5}
	 * the title; cleared, kind 0x1b, the ending movie and the credits. */
	if (!a->fe_active && !a->credits_active && a->prac_state == 0 && a->versus_state == 0 && a->free_state == 0 && a->demo_state == 0 && !a->dview.active && a->run.result.state != BUST_RUN_ACTIVE &&
		!a->slot_screen.open) {
		/* A cleared run plays the dancer's ending movie first (modes 27/28);
		 * the credits that follow in the original are not reconstructed. */
		bust_music_stop(a->music);
		bool cleared = a->run.result.state == BUST_RUN_CLEARED;
		if (cleared) {
			bust_input_map const *const emap = a->slot ? &a->slot->input : bust_settings_input_map(a->settings);
			play_ending_movie(&a->plat, a->r, emap, a->assets, a->human_id);
		}
		/* A cleared run goes on to the credits (modes 25/26), then the title (mode 14 exit). */
		size_t dsz = 0;
		u8 const *dbi = cleared ? bust_assets_file(a->assets, "BIN1/ENDING.DBI", &dsz) : NULL;
		if (dbi && bust_credits_load(&a->credits, dbi, dsz)) {
			a->credits_active = true;
			start_round_music(a->music, &a->plat, BUST_CREDITS_SONG, 0, &a->music_playing);
		} else {
			bust_fe_init(&a->fe, a->progress ? &a->progress->records : NULL, true);   /* the keyboard gives player 2 a pad */
			if (a->loss_to_menu) {   /* the loss prompt's QUIT: the main menu, not the title */
				bust_fe_open_menu(&a->fe);
			}
			a->fe_active = true;
		}
		a->pad_mask = 0;
		a->pad_held = a->pad2_held = 0;
	}
	return false;
}

/* The options list's rows: the screen `ev` opens over the menu (which is there again when it closes); false when `ev` opens none. */
static bool open_menu_screen(app *const a, bust_fe_event ev)
{
	switch (ev) {
	case BUST_FE_OPEN_SAVES: bust_slot_screen_open(&a->slot_screen, a->slots); break;
	case BUST_FE_OPEN_NETWORK: net_identity(a); bust_netplay_open(&a->np); break;
	case BUST_FE_OPEN_MANUAL:
		if (bust_ascifont_ready(&a->fe_art.font)) {
			bust_manual_open(&a->manual);
		}
		if (!a->manual.open) {
			a->fe_notice = 100;   /* no disc font to draw it with, or no content */
		}
		break;
	case BUST_FE_OPEN_PAGE: open_page(&a->opage, a->fe.page, a->slots, &a->slot, &a->progress, &a->run); break;
	case BUST_FE_OPEN_PC_SETTINGS: open_page(&a->opage, "system", a->slots, &a->slot, &a->progress, &a->run); break;
	case BUST_FE_OPEN_CONTROLS: open_page(&a->opage, "controls", a->slots, &a->slot, &a->progress, &a->run); break;
	default: return false;
	}
	return true;
}

/* A Story run from the select: the ladder, its order, the first round's load. */
static void start_ladder(app *const a)
{
	cheevos_kind(a, BUST_KIND_LADDER);
	a->loss_to_menu = false;
	a->human_id = bust_fe_dancer(&a->fe);
	a->difficulty = bust_settings_difficulty(a->settings);
	a->run_seed += 7;
	bust_battle_free(&a->battle);
	bust_battle_start(&a->battle, a->assets, a->run_seed, a->human_id, a->difficulty, -1);
	if (a->progress && a->progress->mods.stage_order == BUST_STAGE_ORDER_WEIGHTED && a->battle.rules) {
		/* the port's weighted order, from its own rand (the battle's draws stay the original's) */
		f32 place[BUST_ROSTER_MAX], spread = 0, weight = 0;
		story_places(&a->battle.data, place, &spread, &weight);
		bust_rng orng;
		bust_rng_seed(&orng, a->run_seed * 2654435761u + 1);
		s8 order[BUST_LADDER_COLS], venue[BUST_LADDER_COLS];
		int const len = bust_ladder_weighted_order(&a->battle.data, place, spread, &orng, order);
		s16 custom[BUST_STAGES_MAX];
		int ncustom = 0;
		for (int id = BUST_CONTENT_STAGES; id < bust_content_stage_count(); id++) {
			if (ncustom >= BUST_STAGES_MAX) {
				break;
			}
			if (bust_content_stage(id) && bust_stage_base(id) >= 0 && !bust_content_stage(id)->fallback) {
				custom[ncustom++] = (s16)id;   /* not the debug stage */
			}
		}
		bust_ladder_weighted_venues(order, len, custom, ncustom, weight, &orng, venue);
		if (len > 0) {
			bust_battle_set_order(&a->battle, order, venue, len);
			printf("stage order (weighted):");
			for (int k = 0; k < len; k++) {
				if (venue[k] >= 0) {
					printf(" %s@%s", bust_roster_codes[order[k]], bust_stage_code(venue[k]));
				} else {
					printf(" %s", bust_roster_codes[order[k]]);
				}
			}
			printf("\n");
		}
	}
	/* the first opponent was picked before the costume was known: the mirror rule again (costume
	 * B would meet its mirror in B) */
	bust_battle_set_human_costume(&a->battle, a->fe.costume_b);
	bust_run_start(&a->run, a->human_id, a->difficulty, a->progress ? &a->progress->records : NULL);
	bust_run_set_hook(&a->run, run_ended, NULL);
	round_load_begin(&a->setup, &a->battle, a->assets, a->r, &a->plat, a->music, a->music_song, a->battle.ladder.cursor, bust_settings_announce(a->settings));
	a->round_reported = false;
	if (a->progress) {
		a->progress->last_stage = a->battle.stage; a->progress->last_dancer = a->human_id;
	}
	a->fe_active = false;
}

/* A scripted row (scripts/menus/<list>.lua): its function answers with the action to take. */
static void run_menu_script(app *const a)
{
	/* a scripted row (scripts/menus/<list>.lua): its function answers with the action to take */
	char target[BUST_FE_NAME_MAX];
	bust_fe_menu_ctx mctx = { a->fe.two_pads, false };
	if (a->progress) {
		for (int i = 0; i < bust_roster_count(); i++) {
			mctx.any_cleared |= a->progress->records.cleared[i] != 0;
		}
	}
	int const act = bust_script_menu_run(bust_fe_script_row(&a->fe), &mctx, target);
	if (act >= 0) {
		open_menu_screen(a, bust_fe_perform(&a->fe, act, target));
	}
}

/* The Dance View: the dancer on its own stage. */
static void start_dance_view(app *const a)
{
	cheevos_kind(a, BUST_KIND_DANCE_VIEW);
	/* The dancer on its own stage (12 and 13 use the models and stages of 5 and 3). */
	a->human_id = bust_fe_dancer(&a->fe);
	int const vstage = bust_battle_vs_stage(a->human_id);
	bust_battle_free(&a->battle);
	bust_battle_start(&a->battle, a->assets, a->run_seed, a->human_id, a->difficulty, vstage);
	a->battle.ladder.alt_costume[a->battle.human] = a->fe.costume_b ? 1 : 0;
	bust_battle_set_dview(&a->battle);
	a->setup.dview = true;
	round_load_begin(&a->setup, &a->battle, a->assets, a->r, &a->plat, a->music, a->music_song, -1, false);
	round_actors = 1;
	round_dview = true;
	a->fe_active = false;
}

/* A Free Play round against the chosen opponent, at the difficulty a Story run would bring it. */
static void start_free_play(app *const a)
{
	cheevos_kind(a, 0);
	a->human_id = bust_fe_dancer(&a->fe);
	a->free_opp = a->fe.fp_opponent;
	a->free_costume = a->fe.costume_b;
	a->run_seed += 7;
	bust_battle_free(&a->battle);
	bust_battle_start_free(&a->battle, a->assets, a->run_seed, a->human_id, a->free_opp, bust_settings_difficulty(a->settings));
	{
		/* the opponent's difficulty as a Story run would bring it (Runs.md): OFF leaves the first stage's */
		int const curve = a->progress ? a->progress->mods.free_play_curve : BUST_FP_CURVE_STORY;
		s32 won = FREE_PLAY_TYPICAL_WIN;
		if (curve == BUST_FP_CURVE_PAST && a->progress && a->progress->story_wins > 0) {
			won = a->progress->story_win_score / a->progress->story_wins;
		}
		if (curve != BUST_FP_CURVE_OFF && a->progress && a->progress->mods.stage_order == BUST_STAGE_ORDER_WEIGHTED) {
			f32 place[BUST_ROSTER_MAX], spread = 0, weight = 0;
			story_places(&a->battle.data, place, &spread, &weight);
			bust_battle_set_ai_level(&a->battle, bust_ladder_story_level_weighted(&a->battle.data,
				bust_settings_difficulty(a->settings), a->battle.stage, won, place, spread, 256));
		} else if (curve != BUST_FP_CURVE_OFF) {
			bust_battle_set_ai_level(&a->battle, bust_ladder_story_level(&a->battle.data, bust_settings_difficulty(a->settings),
				a->battle.stage, won));
		}
		printf("free play: stage %d, AI counter %d\n", a->battle.stage, a->battle.ladder.ai_level);
	}
	a->battle.ladder.alt_costume[0] = a->free_costume ? 1 : 0;
	if (a->free_costume && a->human_id == a->free_opp) {
		a->battle.ladder.alt_costume[1] = 0;
	}
	round_load_begin(&a->setup, &a->battle, a->assets, a->r, &a->plat, a->music, a->music_song, -1, bust_settings_announce(a->settings));
	a->round_reported = false;
	a->free_state = 1;
	a->fe_active = false;
}

/* The debug console's `battle` (and --battle --single / --p2): a round started from any screen, whatever was up left. By the
 * run's number N: the run's row's N-th opponent on its stage, the counter a run brings there; `single` (or a chosen p2) is
 * that round alone, Free Play's end; otherwise the run goes on from there. */
static void console_battle(app *const a)
{
	int const stage_req = g_con.want_battle.stage, number = g_con.want_battle.number, p1 = g_con.want_battle.p1;
	int opp = g_con.want_battle.p2;
	bool const single = g_con.want_battle.single || opp >= 0;
	int const announcer = g_con.want_battle.announcer;
	g_con.want_battle.on = false;
	cheevos_kind(a, 0);
	/* whatever is up goes: the freeze, the console, the screens and the dialogs */
	a->paused = false; a->frozen = false; a->con_resume = false; g_con.open = false;
	bust_platform_set_audio_paused(&a->plat, false);
	a->pause.active = false; a->quit_dlg.active = false; a->end_dlg.active = false; a->view_dlg.active = false; a->import_dlg.active = false;
	a->net_dlg.active = false;
	a->slot_screen.open = false;
	a->manual.open = false;
	bust_option_page_abandon(&a->opage);
	bust_calibrate_close(&a->calib);
	a->dview.active = false; a->setup.dview = false; a->credits_active = false;
	a->prac_state = a->versus_state = a->free_state = a->demo_state = 0;
	bust_platform_stop_voices(&a->plat);
	if (p1 >= 0) {
		a->human_id = p1;
	}
	if (a->human_id < 0 || a->human_id >= bust_roster_count()) {
		a->human_id = 0;
	}
	a->difficulty = bust_settings_difficulty(a->settings);
	a->run_seed += 7;
	int stage = stage_req;
	bust_battle_free(&a->battle);
	bust_battle_start(&a->battle, a->assets, a->run_seed, a->human_id, a->difficulty, -1);
	if (number > 0 && a->battle.rules) {   /* the run's N-th round in the row the run drew */
		bust_data const *const d = &a->battle.data;
		int const row = d->ladder_len[a->battle.ladder.row] ? a->battle.ladder.row : 0;
		if (number - 1 < d->ladder_len[row]) {
			int const o = (s8)d->ladder[row][number - 1];
			if (stage < 0) {
				stage = bust_dancer_stage(o);
			}
			if (single && opp < 0) {
				opp = o;
			}
		}
	}
	if (g_con.want_battle.tutorial) {
		/* the Tutorial on p1 with p2 standing by (the dancer after p1's when none is named) */
		a->fe.chosen = a->human_id;
		a->fe.fp_opponent = opp >= 0 ? opp : (a->human_id + 1) % 10;
		a->fe.costume_b = false;
		start_tutorial(a);
		return;
	}
	if (single) {
		if (opp < 0) {
			opp = stage >= 0 && bust_stage_dancer(stage) >= 0 ? bust_stage_dancer(stage) : a->battle.ladder.moveset[1 - a->battle.human];
		}
		bust_battle_free(&a->battle);
		bust_battle_start_free(&a->battle, a->assets, a->run_seed, a->human_id, opp, a->difficulty);
		if (stage >= 0 && stage != a->battle.stage) {
			bust_battle_set_stage(&a->battle, stage);
		}
		bust_battle_set_ai_level(&a->battle, bust_ladder_story_level(&a->battle.data, a->difficulty, a->battle.stage, FREE_PLAY_TYPICAL_WIN));
		a->free_opp = opp;
		a->free_costume = false;
		a->free_state = 1;
	} else {
		bust_battle_free(&a->battle);
		bust_battle_start(&a->battle, a->assets, a->run_seed, a->human_id, a->difficulty, stage);
		if (a->battle.rules && bust_ladder_seek(&a->battle.ladder, &a->battle.data, a->battle.ladder.moveset[1 - a->battle.human], FREE_PLAY_TYPICAL_WIN)) {
			bust_battle_set_ai_level(&a->battle, a->battle.ladder.ai_level);
		}
		bust_battle_set_human_costume(&a->battle, false);
		bust_run_start(&a->run, a->human_id, a->difficulty, a->progress ? &a->progress->records : NULL);
		bust_run_set_hook(&a->run, run_ended, NULL);
	}
	printf("console: battle %s, %s vs %s%s\n", bust_stage_code(a->battle.stage), bust_roster_codes[a->battle.ladder.moveset[a->battle.human]],
		bust_roster_codes[a->battle.ladder.moveset[1 - a->battle.human]], single ? " (single)" : "");
	round_load_begin(&a->setup, &a->battle, a->assets, a->r, &a->plat, a->music, a->music_song, single ? -1 : a->battle.ladder.cursor,
		announcer >= 0 ? announcer != 0 : bust_settings_announce(a->settings));
	a->round_reported = false;
	if (a->progress) {
		a->progress->last_stage = a->battle.stage; a->progress->last_dancer = a->human_id;
	}
	a->fe_active = false;
}

/* A Tutorial from the select (the port's): the human's dancer on its own stage, the roulette's opponent loaded with it;
 * the plain loading page, as practice's. */
static void start_tutorial(app *const a)
{
	cheevos_kind(a, 0);
	a->human_id = bust_fe_dancer(&a->fe);
	a->free_opp = a->fe.fp_opponent;
	a->free_costume = a->fe.costume_b;
	a->run_seed += 7;
	bust_battle_free(&a->battle);
	bust_battle_start_tutorial(&a->battle, a->assets, a->run_seed, a->human_id, a->free_opp);
	a->battle.ladder.alt_costume[0] = a->free_costume ? 1 : 0;
	if (a->free_costume && a->human_id == a->free_opp) {
		a->battle.ladder.alt_costume[1] = 0;
	}
	printf("tutorial: stage %s, %s with %s\n", bust_stage_code(a->battle.stage), bust_roster_codes[a->human_id], bust_roster_codes[a->free_opp]);
	round_load_begin(&a->setup, &a->battle, a->assets, a->r, &a->plat, a->music, a->music_song, -1, false);
	round_actors = 1;
	a->tut.on = false;
	a->tut_begin = true;
	a->round_reported = false;
	a->free_state = 1;
	a->fe_active = false;
}

/* A practice from the select. */
static void start_practice(app *const a)
{
	cheevos_kind(a, BUST_KIND_PRACTICE);
	a->human_id = bust_fe_dancer(&a->fe);
	a->prac_level = 0;
	a->prac_choice = 0;
	a->prac_costume = a->fe.costume_b;
	practice_begin(&a->battle, &a->setup, a->r, &a->plat, a->assets, a->run_seed, a->human_id, a->prac_level, a->prac_costume, a->music, a->music_song, false, &a->music_playing, &a->sfx_ctx);
	a->round_reported = false;
	a->prac_state = 2;
	a->fe_active = false;
}

/* Netplay (app/netplay.h, .claude/docs/engine/NETPLAY.md "The app"): the NETWORK screen's session in the game's flow. The
 * session past its handshake opens the versus select in lockstep; the select's end makes the round (the host's set-up: the
 * seed, the dancers, the costumes, the stage); the round's song starts at one instant on both devices; its end asks each
 * player REMATCH / EXIT and the two answers decide; leaving, or a session that closes, brings the NETWORK screen back. */

/* Who this device is, for the handshake: the edition, the content's play key, the clear and unlock flags, the slot's name. */
static void net_identity(app *const a)
{
	bust_msg_hello *const h = &a->np.hello;
	memset(h, 0, sizeof *h);
	h->edition = (u8)bust_region_get();
	u64 const key = bust_play_key();
	h->content = (u32)(key ^ (key >> 32));
	if (a->progress) {
		h->records[0] = a->progress->records.clear_a;
		h->records[1] = a->progress->records.clear_b;
		h->records[2] = a->progress->records.unlock5;
		h->records[3] = a->progress->records.unlock3;
	}
	snprintf(h->version, sizeof h->version, "%.23s", bust_version);
	char name[BUST_NET_NAME] = "";
	if (a->slots && a->slots->current >= 0) {
		bust_slots_slot_name(a->slots, a->slots->current, name, (int)sizeof name);
	}
	snprintf(h->name, sizeof h->name, "%.15s", name[0] ? name : "PLAYER");
	/* the rendezvous server: the command line's, the environment's, else net.txt's `server = HOST[:PORT]` beside the settings */
	char const *server = a->net_server_arg ? a->net_server_arg : getenv("BUST_NET_SERVER");
	char line[160] = "";
	if (!server || !*server) {
		char path[1200];
		char const *const sp = a->settings_path ? a->settings_path : bust_settings_default_path();
		char const *const slash = sp ? strrchr(sp, '/') : NULL;
		snprintf(path, sizeof path, "%.*snet.txt", slash ? (int)(slash - sp + 1) : 0, sp ? sp : "");
		FILE *const f = fopen(path, "r");
		while (f && fgets(line, sizeof line, f)) {
			char *k = line;
			while (*k == ' ' || *k == '\t') {
				k++;
			}
			if (!strncmp(k, "server", 6)) {
				char *v = strchr(k, '=');
				if (v) {
					v++;
					while (*v == ' ' || *v == '\t') {
						v++;
					}
					v[strcspn(v, " \t\r\n#")] = 0;
					server = v;
					break;
				}
			}
		}
		if (f) {
			fclose(f);
		}
	}
	snprintf(a->np.server, sizeof a->np.server, "%.95s", server ? server : "");
	a->net_cut_arg = getenv("BUST_NET_CUT");
	/* friends on the internet (the DHT): not in the command line's sessions, automated runs or BUST_NET_OFFLINE's */
	char const *const offline = getenv("BUST_NET_OFFLINE");
	a->np.no_presence = (a->net_auto && !a->net_friend_arg) || bust_auto_active() || (offline && *offline && *offline != '0') || BUST_NET_ADHOC;
	/* the encryption's identity: net_key beside the settings, made on first use */
	if (!a->np.identity_on) {
		char key_path[1200];
		char const *const sp = a->settings_path ? a->settings_path : bust_settings_default_path();
		char const *const slash = sp ? strrchr(sp, '/') : NULL;
		snprintf(key_path, sizeof key_path, "%.*snet_key", slash ? (int)(slash - sp + 1) : 0, sp ? sp : "");
		a->np.identity_on = bust_net_identity_load(&a->np.identity, key_path);
		/* the players met before: net_recent.txt beside it */
		snprintf(a->np.recent_path, sizeof a->np.recent_path, "%.*snet_recent.txt", slash ? (int)(slash - sp + 1) : 0, sp ? sp : "");
		bust_net_recent_load(&a->np.recents, a->np.recent_path);
		/* the friends (net_friends.txt) and the DHT's nodes from the last run (net_dht.txt) beside them */
		snprintf(a->np.friends_path, sizeof a->np.friends_path, "%.*snet_friends.txt", slash ? (int)(slash - sp + 1) : 0, sp ? sp : "");
		snprintf(a->np.dht_path, sizeof a->np.dht_path, "%.*snet_dht.txt", slash ? (int)(slash - sp + 1) : 0, sp ? sp : "");
	}
}

/* The other player's name, the tally against them and the session's check code, as a notice (the select's start, a
 * round's end). */
static void net_rival_notice(app *const a, bool const code)
{
	bust_net_recent const *const e = bust_netplay_rival(&a->np);
	char title[64], tally[64] = "", check[48] = "";
	snprintf(title, sizeof title, "%s %s", bust_tr_text("net.versus"), bust_netplay_peer(&a->np));
	if (e && (e->wins || e->losses || e->draws)) {
		if (e->draws) {
			snprintf(tally, sizeof tally, "%s  %u - %u - %u", bust_tr_text("net.won_lost_drawn"), (unsigned)e->wins, (unsigned)e->losses, (unsigned)e->draws);
		} else {
			snprintf(tally, sizeof tally, "%s  %u - %u", bust_tr_text("net.won_lost"), (unsigned)e->wins, (unsigned)e->losses);
		}
	}
	if (code && a->np.session.keyed) {
		snprintf(check, sizeof check, "%s  %03u %03u", bust_tr_text("net.check_code"), (unsigned)(a->np.session.keys.code / 1000),
			(unsigned)(a->np.session.keys.code % 1000));
	}
	notice_set(title, tally[0] ? tally : check[0] ? check : NULL, tally[0] && check[0] ? check : NULL);
}

/* A spectator's round over: its outcome logged (and printed for --net-auto), the round released, the NETWORK screen's
 * spectator page until the host's next round. */
static void net_watch_over(app *const a)
{
	bust_battle_state const *const b = &a->battle;
	printf("net watch round %d: scores %d - %d, gauges %d - %d, pulses %u, desyncs %u\n", a->net_auto_rounds + 1, b->ctx.score[0],
		b->ctx.score[1], b->ctx.gauge[0], b->ctx.gauge[1], b->net.pulse, b->net.desyncs);
	fflush(stdout);
	a->versus_state = 0;
	a->scene.actor_count = 2;
	if (a->music) {
		bust_music_stop(a->music);
	}
	bust_platform_stop_voices(&a->plat);
	stop_ambience(&a->plat);
	bust_battle_free(&a->battle);
	a->net_state = 0;
	bust_fe_init(&a->fe, a->progress ? &a->progress->records : NULL, true);
	bust_fe_open_menu(&a->fe);
	a->fe_active = true;
	bust_netplay_watch_screen(&a->np);
	if (a->net_auto && ++a->net_auto_rounds >= 2) {
		bust_log("net: --net-auto: watched two rounds");
		a->frames = a->frame + 1;
	}
}

/* A network round's end: the result for the tally (the scores are the same on both devices). */
static void net_round_result(app *const a)
{
	int const me = a->np.session.side, other = me ^ 1;
	s32 const mine = a->battle.ctx.score[me], theirs = a->battle.ctx.score[other];
	bust_netplay_round_result(&a->np, mine > theirs ? 1 : mine < theirs ? -1 : 0);
	net_rival_notice(a, false);
}

static bool net_select(app const *const a)
{
	return a->net_state == 1 && a->np.select_on && a->fe_active && a->fe.screen == BUST_FE_VERSUS && !port_screen(a);
}

/* The select in lockstep from its first tick, the lock's flags both devices' together. */
static void net_select_open(app *const a)
{
	bust_records none;
	bust_records_init(&none);
	bust_netplay_select_begin(&a->np, a->progress ? &a->progress->records : &none);
	bust_fe_init(&a->fe, &a->np.records, true);
	bust_fe_open_versus(&a->fe);
	a->fe_active = true;
	net_rival_notice(a, true);
	a->net_state = 1;
	a->net_hold = false;
	bust_log("net: the select with %s", bust_netplay_peer(&a->np));
}

/* The round of a set-up: loaded behind its page, or restarted in place over the same round (a rematch); its song waits for
 * the start instant either way. */
static void net_round_start(app *const a, bust_msg_round const *const r)
{
	bust_netplay *const np = &a->np;
	if (a->net_state == 1 && np->session.side == 1 && (a->fe.v_dancer[0] != r->dancer[0] || a->fe.v_dancer[1] != r->dancer[1]
		|| a->fe.v_stage_id != r->stage)) {
		bust_log("net: the select here ended on %d / %d on stage %d, the host's on %d / %d on %d: the host's", a->fe.v_dancer[0],
			a->fe.v_dancer[1], a->fe.v_stage_id, r->dancer[0], r->dancer[1], r->stage);
	}
	bust_battle_set_alt_song(r->alt_song != 0);
	bool const same = a->net_state >= 2 && a->battle.versus && a->battle.stage == r->stage && a->battle.ladder.moveset[0] == r->dancer[0]
		&& a->battle.ladder.moveset[1] == r->dancer[1];
	if (same) {
		bust_platform_stop_voices(&a->plat);
		stop_ambience(&a->plat);
		if (a->music) {
			bust_music_stop(a->music);
		}
		bust_battle_restart(&a->battle);
		bust_setup_reset_round(&a->setup, &a->battle);
		set_sfx_players(a->setup.sfx, &a->plat, a->battle.stage);
		a->sfx_ctx.sfx = a->setup.sfx;
		a->net_hold = true;
	} else {
		bust_battle_free(&a->battle);
		bust_battle_start_versus(&a->battle, a->assets, r->seed, r->dancer[0], r->dancer[1], r->costume[0], r->costume[1], r->stage);
		bust_battle_set_lead(&a->battle, r->lead != 0);
		if (!bust_battle_net_begin(&a->battle, np->watch ? -1 : np->session.side)) {   /* a spectator plays neither side */
			bust_log("net: no memory for the round's record");
			bust_session_leave(&np->session, BUST_NET_WHY_QUIT);   /* both devices leave: a round out of step is none (net_pass) */
		}
		bust_battle_net_mixed(&a->battle, np->session.mixed);
		round_load_begin(&a->setup, &a->battle, a->assets, a->r, &a->plat, a->music, a->music_song, -1, bust_settings_announce(a->settings));
	}
	a->round_reported = false;
	a->versus_state = 1;
	a->fe_active = false;
	a->net_state = 2;
	np->end_sent = false;
	a->vs_prompt.active = false;
}

/* The select ended (both devices on the same tick): the host sets the round up, the guest waits for it. */
static void net_versus(app *const a)
{
	cheevos_kind(a, 0);
	bust_netplay *const np = &a->np;
	bust_netplay_select_end(np);
	if (np->session.side == 1) {
		np->round_wait = true;   /* net_pass starts it with the host's set-up */
		return;
	}
	bust_msg_round r;
	memset(&r, 0, sizeof r);
	r.seed = (u32)bust_platform_micros() * 2654435761u | 1u;
	r.dancer[0] = (s8)a->fe.v_dancer[0];
	r.dancer[1] = (s8)a->fe.v_dancer[1];
	r.costume[0] = (u8)a->fe.v_costume[0];
	r.costume[1] = (u8)a->fe.v_costume[1];
	r.stage = (s8)a->fe.v_stage_id;
	r.alt_song = bust_settings_alt_song(a->settings) ? 1 : 0;
	r.lead = a->fe.v_picker == 1;
	bust_session_round(&np->session, &r);
	net_round_start(a, &np->session.setup);
}

/* The round's song may start: this device's round is built (LOADED sent) and the shared instant has come. */
static bool net_start_ready(app *const a)
{
	if (a->net_state != 2 || !a->np.session_on) {
		return true;
	}
	bust_session *const s = &a->np.session;
	bust_session_loaded(s);
	return s->start_at && bust_platform_micros() >= s->start_at;
}

/* This device leaves (its player's choice, the select's way out) or was left (`why`): the round or the select ends, the
 * NETWORK screen comes back. */
static void net_leave(app *const a, char const *const why)
{
	bool const round = a->net_state >= 2;
	bust_netplay_close(&a->np);
	a->net_state = 0;
	a->net_hold = false;
	a->net_dlg.active = false;
	a->net_gone.active = false;
	a->net_gone_kind = 0;
	if (round) {
		a->versus_state = 0;
		a->vs_prompt.active = false;
		a->scene.actor_count = 2;
		if (a->music) {
			bust_music_stop(a->music);
		}
		bust_platform_stop_voices(&a->plat);
		stop_ambience(&a->plat);
		bust_battle_free(&a->battle);
	}
	bust_fe_init(&a->fe, a->progress ? &a->progress->records : NULL, true);
	bust_fe_open_menu(&a->fe);
	a->fe_active = true;
	if (a->net_auto) {
		bust_log("net: --net-auto: done%s%s", why ? ": " : "", why ? why : "");
		a->frames = a->frame + 1;   /* the loop ends after this pass */
		return;
	}
	net_identity(a);
	bust_netplay_open(&a->np);
	if (why) {
		bust_netplay_message(&a->np, bust_text("net.stopped"), why);
	}
}

/* This player's answer at the round's end (REMATCH or EXIT); the other's decides with it (net_pass). */
static void net_end_choice(app *const a, bool const rematch)
{
	bust_session_end(&a->np.session, rematch);
	a->np.end_sent = true;
	a->net_state = 3;
	notice_set(bust_tr_text("net.waiting_for"), bust_netplay_peer(&a->np), NULL);
}

/* The session's select again, from a round's end or from the middle of one (the network pause's BACK TO THE SELECT, or its
 * prompt on the other device): the round's sound stopped, its prompts down, the select opened (its lockstep waits for the
 * other device's inputs until it opens its own). */
static void net_back_to_select(app *const a)
{
	bust_log("net: back to the select");
	a->versus_state = 0;
	a->vs_prompt.active = false;
	a->net_dlg.active = false;
	a->pause.active = false;
	a->net_paused = false;
	a->net_stall_us = 0;
	a->net_replay = false;
	if (a->music) {
		bust_music_stop(a->music);
	}
	bust_platform_stop_voices(&a->plat);
	stop_ambience(&a->plat);
	a->scene.actor_count = 2;
	bust_session_lobby(&a->np.session);
	net_select_open(a);
}

/* The network pause's BACK TO THE SELECT: the round's end answered EXIT at once (the other device's prompt asks its player
 * whether to follow) and the select opened here, waiting for the other's inputs. */
static void net_to_select(app *const a)
{
	bust_session_end(&a->np.session, false);
	net_back_to_select(a);
	notice_set(bust_tr_text("net.waiting_for"), bust_netplay_peer(&a->np), NULL);
}

/* The other player went back to the select from its round (kind 1) or left the session (2, `why` the reason): a prompt over
 * whatever is up, the round stopped under it. Kind 1: LEAVE THE MATCH or BACK TO THE SELECT (the first answer, and BACK's);
 * kind 2: CLOSE (out of network play) or, first, WAIT FOR ANOTHER PLAYER (a host: hosting again the same way) / BACK TO
 * NETWORK (a guest). */
static void net_gone_open(app *const a, int const kind, char const *const why)
{
	bust_pause *const p = &a->net_gone;
	bool const host = a->np.session.side == 0;
	a->net_gone_kind = kind;
	a->net_gone_host = host;
	a->net_gone_way = a->np.way;
	a->net_dlg.active = false;
	a->pause.active = false;
	bust_pause_open(p);
	snprintf(p->title, sizeof p->title, "%s", bust_text(kind == 1 ? "net.went_select" : "net.left_match"));
	snprintf(p->info[0], sizeof p->info[0], "%s", bust_netplay_peer(&a->np));
	p->info_count = 1;
	if (why && why[0]) {
		snprintf(p->info[1], sizeof p->info[1], "%.79s", why);
		p->info_count = 2;
	}
	snprintf(p->retry, sizeof p->retry, "%s", bust_text(kind == 1 ? "net.leave_row" : "net.close"));
	snprintf(p->quit, sizeof p->quit, "%s", bust_text(kind == 1 ? "net.to_select" : host ? "net.wait_another" : "net.back_network"));
	if (a->net_state >= 2) {   /* a round: it cannot go on without the other device */
		if (a->music) {
			bust_music_stop(a->music);
		}
		bust_platform_stop_voices(&a->plat);
	}
	g_notice_until = 0;
	bust_cue const c = { BUST_CUE_ANY_SLOT, p->cue, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 };
	bust_cue_play(&c);
	bust_log("net: %s %s%s%s", bust_netplay_peer(&a->np), kind == 1 ? "went back to the select" : "left", why && why[0] ? ": " : "",
		why ? why : "");
}

static void net_gone_answer(app *const a, bool const yes)
{
	int const kind = a->net_gone_kind;
	a->net_gone_kind = 0;
	if (kind == 1) {
		if (yes) {
			net_leave(a, NULL);
		} else {
			net_back_to_select(a);
		}
		return;
	}
	bool const host = a->net_gone_host;
	bust_np_way const way = a->net_gone_way;
	net_leave(a, NULL);   /* the session's end: the menus with NETWORK open */
	if (yes) {
		bust_netplay_close(&a->np);   /* CLOSE: the main menu */
	} else if (host) {
		bust_netplay_host_again(&a->np, way);
	}
}

/* Both answers in: both REMATCH, the round again (the host's new set-up); else both back to the select. */
static void net_end_check(app *const a)
{
	bust_netplay *const np = &a->np;
	bust_session *const s = &np->session;
	int const me = s->side;
	if (me == 1 && s->setup_got) {
		/* the host's new round came with (or before) its answer: the host sends one only once both answered REMATCH */
		bust_log("net: rematch");
		g_notice_until = 0;
		a->net_state = 2;
		np->round_wait = true;
		return;
	}
	if (!s->end_choice[me] || !s->end_choice[me ^ 1]) {
		return;
	}
	bool const rematch = s->end_choice[me] == 1 && s->end_choice[me ^ 1] == 1;
	s->end_choice[0] = s->end_choice[1] = 0;
	g_notice_until = 0;
	if (rematch) {
		bust_log("net: rematch");
		a->net_state = 2;
		if (me == 0) {
			bust_msg_round r = s->setup;
			r.seed = (u32)bust_platform_micros() * 2654435761u | 1u;
			bust_session_round(s, &r);
			net_round_start(a, &s->setup);
		} else {
			np->round_wait = true;
		}
		return;
	}
	net_back_to_select(a);
}

/* --net-auto: the select's presses (the guest moves to another dancer first; then confirm, the dancer and the stage). */
static u32 net_auto_press(app *const a)
{
	static u32 n;
	if (!a->net_auto) {
		return 0;
	}
	n++;
	if (n % 40 != 0) {
		return 0;
	}
	return a->np.session.side == 1 && (n / 40) % 6 < 2 ? BUST_PAD_RIGHT : BUST_PAD_CROSS;
}

/* --net-auto: the round's end answered (REMATCH until --net-auto-rounds, 2 by default, then EXIT), the outcome printed for
 * the test that runs the two devices (tools/dev/net_pair.sh). */
static void net_auto_pass(app *const a)
{
	if (a->net_auto_quit && a->net_state == 2 && a->versus_state == 1 && a->battle.net.pulse >= a->net_auto_quit_pulse && !a->net_gone.active) {
		int const q = a->net_auto_quit;
		a->net_auto_quit = 0;   /* once */
		bust_log("net: --net-auto-quit: %s at pulse %u", q == 1 ? "back to the select" : "leaving", a->battle.net.pulse);
		if (q == 1) {
			net_to_select(a);
		} else {
			net_leave(a, NULL);
		}
		return;
	}
	if (a->net_gone.active && a->net_gone_kind == 1) {   /* the other went back to the select: follow it */
		bust_log("net: --net-auto: following to the select");
		a->net_gone.active = false;
		net_gone_answer(a, false);
		return;
	}
	if (a->net_state == 2 && a->versus_state == 2 && a->vs_prompt.active) {
		bust_battle_state const *const b = &a->battle;
		char told[160];
		snprintf(told, sizeof told, "net round %d: side %d: scores %d - %d, gauges %d - %d, pulses %u, desyncs %u, late %u, held %u", a->net_auto_rounds + 1,
			a->np.session.side, b->ctx.score[0], b->ctx.score[1], b->ctx.gauge[0], b->ctx.gauge[1], b->net.pulse, b->net.desyncs,
			b->net.late_max, b->net.stall_ticks);
		printf("%s\n", told);
		fflush(stdout);
		bust_log("%s", told);   /* where no one reads the program's output (a PSP's) */
		a->vs_prompt.active = false;
		a->net_auto_rounds++;
		net_end_choice(a, !a->net_auto_max || a->net_auto_rounds < a->net_auto_max);
	}
	if (a->net_state == 1 && a->net_auto_max && a->net_auto_rounds >= a->net_auto_max) {
		net_leave(a, NULL);
	}
}

/* The battle's items for the other device, out now (after the pass's ticks: not a pass later). */
static void net_flush(app *const a)
{
	bust_netplay *const np = &a->np;
	if (!np->session_on || a->net_state < 2 || !a->battle.net.on) {
		return;
	}
	bust_net_out o;
	while (bust_battle_net_out(&a->battle, &o)) {
		if (o.kind == BUST_NET_OUT_WATCH) {
			bust_netplay_watchers_item(np, &o.watch);   /* the host's resolved pulse, for its spectators */
			continue;
		}
		if (o.kind == BUST_NET_OUT_DECISION) {
			bust_net_pace_here(&a->net_pace, o.decision.pulse, bust_platform_micros(), np->session.rtt_us);
		}
		bust_session_battle_out(&np->session, &o);
	}
	if (np->session.side == 0 && bust_netplay_watchers(np)) {
		bust_netplay_watchers_progress(np, bust_battle_net_ready(&a->battle));
	}
	bust_session_pump(&np->session, bust_platform_micros());
}

/* Whether netplay is up: the NETWORK screen, a room asked for, a session. The title's attract mode waits then. */
static bool net_busy(app const *const a)
{
	return a->np.open || a->np.session_on || a->np.rz_on || a->net_state || a->np.bt_hosting || a->np.bt_joining || a->np.bt_scanning;
}

/* A movie's frame or an import's pass (the game's own pass does not run): the rendezvous and the session pumped, so a room
 * or a link waiting on the other device stays alive. */
static void net_background(void)
{
	if (net_busy(&g_app)) {
		bust_netplay_pump(&g_app.np, bust_platform_micros());
	}
}

/* A movie's frame (the game's own pass does not run): RetroAchievements' pass on the memory as it stands, as the console's
 * frames go on under a movie: answers taken, unlocks sent, the conditions judged. What it has to tell waits for the main loop. */
static void cheevos_background(void)
{
	if (g_app.cheevos) {
		bust_cheevos_app_pass(g_app.cheevos, g_app.assets, bust_platform_micros(), bust_region_hz());
	}
}

/* The app behind another (Android: SDL holds the loop; bust_platform_background_work): the network pumped all the same, so
 * a session, a host's wait or a search goes on. A round stays where it is meanwhile: the other device's waits for it, as
 * for a drop (NETPLAY.md "A drop"), and both go on together once this one is back. */
static void net_bg_work(void *const user)
{
	(void)user;
	static u64 logged;
	if (net_busy(&g_app) && bust_platform_micros() - logged > 10000000u) {
		logged = bust_platform_micros();
		bust_log("net: in the background, the network kept running");
	}
	net_background();
}

/* A network game kept running while the app is behind another (Android: a foreground service and its notification): on
 * while a session, a host, a search or a room is, started from the pass (in front: Android refuses one started behind). */
static void net_keep(app *const a)
{
	static bool kept;
	bust_netplay const *const np = &a->np;
	bool const on = np->session_on || np->rz_on || np->lan_on || np->bt_hosting || np->bt_joining || np->bt_scanning || np->bt_relinking
		|| a->net_state;
	if (on != kept && !a->plat.background) {
		kept = on;
		bust_platform_keep_running(on ? bust_tr_text("net.kept") : NULL);
	}
}

/* A drop in the round (.claude/docs/engine/NETPLAY.md "A drop"): the battle waiting this long for the other device's
 * decision, or the other device stopped, stops the round here too: no tick, the song off, the dancers' sounds cut. */
enum { NET_PAUSE_US = 500000 };

static void net_pause_begin(app *const a)
{
	a->net_paused = true;
	a->net_pause_tick = a->battle.clock.tick;
	if (a->music) {
		bust_music_stop(a->music);
	}
	bust_platform_stop_voices(&a->plat);
	bust_session_pause(&a->np.session, a->net_pause_tick, (u32)(1000000.0 / BUST_TICKS_PER_SECOND + 0.5));
}

/* The host's instant has come: the song again from the stopped tick's place, the clock from now. */
static void net_pause_end(app *const a)
{
	a->net_paused = false;
	a->net_stall_us = 0;
	a->net_replay = false;
	bust_net_pace_reset(&a->net_pace);
	bust_session_resumed(&a->np.session);
	bust_battle_state const *const b = &a->battle;
	if (b->clock.tick < (u32)b->intro_delay) {
		start_round_music(a->music, &a->plat, a->music_song, b->stage, &a->music_playing);   /* held to the intro's end there */
	} else {
		start_round_music_inner(a->music, &a->plat, a->music_song, b->stage, &a->music_playing);
		bust_music_skip_to(a->music, ((double)b->clock.tick - b->intro_delay) / BUST_TICKS_PER_SECOND);
		if (music_sped) {
			bust_platform_set_music(&a->plat, NULL);   /* the console's speed: the song stays off until speed_music meets the clock */
		}
		bust_platform_reset_clock();
	}
	g_notice_until = 0;
	bust_log("net: the round goes on at tick %u", (unsigned)b->clock.tick);
}

/* While stopped: who is awaited and how long before the session gives up. */
static void net_pause_notice(app *const a)
{
	u64 const quiet = bust_session_quiet(&a->np.session);
	u64 const go = bust_session_go_at(&a->np.session);
	char title[96], line[96];
	snprintf(title, sizeof title, "%s %s", bust_tr_text("net.waiting_for"), bust_netplay_peer(&a->np));
	if (go) {
		snprintf(line, sizeof line, "%s", bust_tr_text("net.get_ready"));
	} else if (quiet > 1000000u) {
		u64 const left = quiet < BUST_SESSION_QUIET_US ? (BUST_SESSION_QUIET_US - quiet + 999999u) / 1000000u : 0;
		snprintf(line, sizeof line, "%s %u", bust_tr_text("net.lost_leaving"), (unsigned)left);
	} else {
		snprintf(line, sizeof line, "%s", bust_tr_text("net.connection_slow"));
	}
	if (strcmp(g_notice[0], title) || strcmp(g_notice[1], line) || !g_notice_until) {
		notice_set(title, line, NULL);
	} else {
		g_notice_until = bust_platform_micros() + 7000000u;
	}
}

/* BUST_NET_CUT "TICK:MS" (tests): from the round's TICK every datagram this device sends is lost for MS. */
static void net_cut(app *const a)
{
	char const *const cut = a->net_cut_arg;
	bust_link *const l = a->np.session.link;
	if (!cut || !l || !bust_udp_link_is(l)) {
		return;
	}
	u64 const now = bust_platform_micros();
	if (!a->net_cut_until && a->battle.clock.tick >= (u32)atoi(cut) && strchr(cut, ':')) {
		a->net_cut_until = now + (u64)atoi(strchr(cut, ':') + 1) * 1000u;
		bust_udp_link_set_loss(l, 1.0f);
		bust_log("net: BUST_NET_CUT: nothing sent from tick %u for %s ms", (unsigned)a->battle.clock.tick, strchr(cut, ':') + 1);
	} else if (a->net_cut_until > 1 && now >= a->net_cut_until) {
		a->net_cut_until = 1;   /* once */
		bust_udp_link_set_loss(l, 0.0f);
		bust_log("net: BUST_NET_CUT: sending again");
	}
}

/* A phone as a controller (app/netplay.h, .claude/docs/engine/NETPLAY.md "A phone as a controller"). The device that waits
 * for one makes its buttons a virtual pad (the controllers' list takes it as any other: the next player's); the phone shows
 * its pad on the whole screen and sends what it holds, its own game taking nothing. Either end leaving closes it. */
static void ctrl_pass(app *const a)
{
	bust_netplay *const np = &a->np;
	int const ctrl = bust_netplay_controller(np);
	if (ctrl == 1) {
		if (!a->vpad_on) {
			a->vpad_on = bust_platform_vpad_open("OpenGroove phone");
			bust_log("net: %s is a controller%s", bust_netplay_peer(np), a->vpad_on ? "" : ", but no virtual pad could be made");
			notice_set(bust_tr_text("net.ctrl_joined"), bust_netplay_peer(np), NULL);
		}
		static u32 logged;
		if (np->session.ctrl_held != logged) {
			logged = np->session.ctrl_held;
			bust_log("net: the controller holds 0x%04x", (unsigned)logged);
		}
		bust_platform_vpad_set(np->session.ctrl_held);
	} else if (ctrl == 2 && !g_ctrl_screen) {
		g_ctrl_screen = true;
		a->ctrl_sent = 0;
		a->ctrl_sent_us = 0;
		bust_log("net: this device is %s's controller", bust_netplay_peer(np));
	}
	if (np->session_on && np->session.controller && np->session.state == BUST_SESSION_CLOSED && (a->vpad_on || g_ctrl_screen)) {
		char why[96];
		snprintf(why, sizeof why, "%.95s", np->session.why_text);
		bool const phone = g_ctrl_screen;
		if (a->vpad_on) {
			bust_platform_vpad_close();
			a->vpad_on = false;
			notice_set(bust_tr_text("net.ctrl_left"), why, NULL);
		}
		g_ctrl_screen = false;
		bust_netplay_close(np);
		if (a->net_auto) {
			bust_log("net: --net-auto: the controller's session ended: %s", why);
			a->frames = a->frame + 1;
		} else if (phone) {
			net_identity(a);
			bust_netplay_open(np);
			bust_netplay_message(np, bust_text("net.stopped"), why);
		}
	}
}

/* The phone's buttons (its touch pad, its keys, a pad of its own) to the other device; BACK ends being its controller. */
static void ctrl_input(app *const a)
{
	bust_netplay *const np = &a->np;
	u32 held = (a->pad_held | (g_touch.pause_held ? BUST_PAD_START : 0)) & ~(u32)BUST_PAD_BACK;
	u64 const now = bust_platform_micros();
	static u64 auto_from;
	if (a->net_auto) {   /* the test: Cross held 0.1 s every 0.6 s, six times, then BACK */
		if (!auto_from) {
			auto_from = now;
		}
		u64 const t = (now - auto_from) / 1000u;
		held = t % 600u < 100u && t < 3600u ? BUST_PAD_CROSS : 0;
		if (t > 4000u) {
			a->pad_mask |= BUST_PAD_BACK;
		}
	}
	if (held != a->ctrl_sent || now - a->ctrl_sent_us > 250000u) {
		bust_session_ctrl_out(&np->session, held);
		a->ctrl_sent = held;
		a->ctrl_sent_us = now;
	}
	bool const back = a->plat.back_pressed || (a->pad_mask & BUST_PAD_BACK) || bust_key_on(a->plat.keys_pressed, 27);
	a->plat.back_pressed = false;   /* the system's Back (Android) is this screen's, not the menus' */
	if (back) {
		g_ctrl_screen = false;
		bust_netplay_close(np);
		if (a->net_auto) {
			bust_log("net: --net-auto: the controller left");
			a->frames = a->frame + 1;
		} else {
			net_identity(a);
			bust_netplay_open(np);
		}
	}
	a->pad_mask = a->pad2_mask = 0;
	a->pad_held = a->pad2_held = 0;
}

/* The phone's screen as a controller: whose it is, how to stop, the pad (end_frame draws it). */
static void ctrl_draw(app *const a)
{
	bust_gfx_begin(a->r, 0x00000000u);
	bust_gfx_flat_begin(a->r);
	char line[96];
	snprintf(line, sizeof line, "%s %s", bust_tr_text("net.ctrl_title"), bust_netplay_peer(&a->np));
	int const w = bust_gfx_width(a->r);
	bust_hud_text(a->r, (w - 6 * (int)strlen(line)) / 2, 12, line, 0x00ffffffu);
	snprintf(line, sizeof line, "%s", bust_tr_text("net.ctrl_back"));
	bust_hud_text(a->r, (w - 6 * (int)strlen(line)) / 2, 26, line, 0x00a0a0a0u);
	end_frame(a->r);
}

/* --net-bt-join: the first nearby device offering the game (or the named one), picked as soon as the search hears it. */
static void net_bt_pick(app *const a)
{
	bust_netplay *const np = &a->np;
	if (!a->net_bt_join_arg || !np->bt_scanning || np->bt_joining || np->session_on) {
		return;
	}
	static u64 from;
	u64 const now = bust_platform_micros();
	if (!from) {
		from = now;
	}
	bool const classic_too = now - from > 6000000u;   /* LE needs no pairing: a device heard by its inquiry alone waits 6 s */
	bust_bt_device heard[BUST_BT_DEVICES];
	int const n = bust_bt_nearby(heard, BUST_BT_DEVICES);
	for (int i = 0; i < n; i++) {
		if ((heard[i].le || classic_too) && (!a->net_bt_join_arg[0] || !strcmp(heard[i].name, a->net_bt_join_arg))) {
			bust_log("net: --net-bt-join: %s (%s%s%s, %d dBm)", heard[i].name, heard[i].le ? "LE" : "", heard[i].le && heard[i].classic ? ", " : "",
				heard[i].classic ? "classic" : "", heard[i].rssi);
			bust_bt_scan_stop();
			np->bt_scanning = false;
			np->bt_target = heard[i];
			np->bt_joining = true;
			return;
		}
	}
}

/* BUST_NET_GAP "TICK:MS" (tests): from the round's TICK this device's song stands still for MS, as after a gap in the sound:
 * from there it is that much behind the other device's. */
static bool net_gap(app const *const a)
{
	static u64 until;
	static int at = -1, ms;
	if (at < 0) {
		char const *const e = getenv("BUST_NET_GAP"), *const colon = e ? strchr(e, ':') : NULL;
		at = e ? atoi(e) : 0;
		ms = colon ? atoi(colon + 1) : 0;
	}
	u64 const now = bust_platform_micros();
	if (!until && ms > 0 && a->battle.clock.tick >= (u32)at) {
		until = now + (u64)ms * 1000u;
		bust_log("net: BUST_NET_GAP: the song stands still for %d ms from tick %u", ms, (unsigned)a->battle.clock.tick);
	}
	return now < until;
}

/* The round's songs on the two devices kept in step: the one ahead a little slower (game/netpace.h). */
static void net_pace_song(app *const a)
{
	double const speed = bust_net_pace_speed(&a->net_pace);
	if ((speed < 1.0) != a->net_slowed) {
		a->net_slowed = speed < 1.0;
		bust_log(a->net_slowed ? "net: this device's song is %u ms ahead of the other's: played slower" : "net: the songs are in step (%u ms)",
			(unsigned)(bust_net_pace_ahead(&a->net_pace) / 1000));
	}
	bust_platform_set_music_speed(&a->plat, net_gap(a) ? 0.0 : speed);
}

/* Every pass, before the drawing: the session, its turns, the other device's items into the battle. */
static void net_pass(app *const a)
{
	bust_netplay *const np = &a->np;
	net_keep(a);
	net_bt_pick(a);
	if (!np->open && !np->session_on && !np->rz_on && !a->net_state && !np->bt_hosting && !np->bt_joining) {
		return;
	}
	net_flush(a);
	bust_netplay_pump(np, bust_platform_micros());
	if ((a->net_state || (np->watch && a->net_auto)) && bust_netplay_closed(np)) {
		char why[96];
		snprintf(why, sizeof why, "%.95s", np->session.why_text);
		if (a->net_auto || np->watch || np->ctrl) {
			net_leave(a, why);
		} else {
			net_gone_open(a, 2, why);   /* a player's: its prompt over the select or the round, which stays until the answer */
		}
		return;
	}
	/* the other player chose BACK TO THE SELECT in its pause: its round's end answer came while this round plays */
	if (a->net_state == 2 && a->versus_state == 1 && a->battle.phase == BUST_PHASE_PLAY && !np->watch && !a->net_gone.active && np->session_on
		&& np->session.end_choice[np->session.side ^ 1] == 2 && !np->session.end_choice[np->session.side]) {
		net_gone_open(a, 1, NULL);
	}
	if (!np->session_on) {
		return;
	}
	bust_session *const s = &np->session;
	/* past the handshake: the select, once the menus are up with the content's roster (the first start makes it first); the
	 * lockstep waits for a device that opens it later */
	if (a->net_state == 0 && bust_netplay_live(np) && !np->session.controller && !np->watch && a->fe_active && !port_screen(a)
		&& (a->fe.screen == BUST_FE_TITLE || a->fe.screen == BUST_FE_MENU) && bust_fe_vs_cell_count() > 0) {
		net_select_open(a);
	}
	ctrl_pass(a);
	if (a->net_state == 3) {
		net_end_check(a);
	}
	if (np->round_wait && s->setup_got) {
		s->setup_got = false;
		np->round_wait = false;
		net_round_start(a, &s->setup);
	}
	if (np->watch && s->setup_got && a->net_state != 2 && a->fe_active) {   /* a spectator: the host's round, from its start */
		s->setup_got = false;
		np->open = false;
		a->watch_round = s->setup.round;
		bust_net_out o;
		while (bust_session_battle_peek(s, &o) && o.round < a->watch_round) {
			bust_session_battle_in(s, &o);   /* a round it did not watch: its items go */
		}
		bust_log("net: watching a round of %s", bust_netplay_peer(np));
		net_round_start(a, &s->setup);
	}
	if (a->net_state == 2 && s->side == 0 && !np->watch && s->state == BUST_SESSION_STARTING) {
		bust_netplay_watchers_round(np, &s->setup, s->start_at);   /* its spectators, before the song starts */
	}
	if (a->net_auto) {
		net_auto_pass(a);
	}
	if (a->net_state == 2 && s->state == BUST_SESSION_PLAYING && a->battle.running && !np->watch && !a->net_gone.active) {
		net_cut(a);
		u64 const now = bust_platform_micros();
		if (!a->net_paused && ((a->net_stall_us && now - a->net_stall_us > NET_PAUSE_US) || bust_session_pause_asked(s))) {
			net_pause_begin(a);
		}
		if (a->net_paused) {
			net_pause_notice(a);
		}
	}
	if (a->net_state >= 2 && a->battle.net.on) {
		bust_net_out o;
		while ((!np->watch || (bust_session_battle_peek(s, &o) && o.round == a->watch_round)) && bust_session_battle_in(s, &o)) {
			if (o.kind == BUST_NET_OUT_PAD) {
				bust_battle_net_pad(&a->battle, o.held);
			} else if (o.kind == BUST_NET_OUT_DECISION) {
				bust_battle_net_decision(&a->battle, &o.decision);
				bust_net_pace_there(&a->net_pace, o.decision.pulse, bust_platform_micros(), s->rtt_us);
			} else if (o.kind == BUST_NET_OUT_CHECK) {
				bust_battle_net_check(&a->battle, &o.check);
			} else if (o.kind == BUST_NET_OUT_WATCH) {
				bust_battle_net_watch(&a->battle, &o.watch);
			} else if (o.kind == BUST_NET_OUT_PROGRESS) {
				bust_battle_net_progress(&a->battle, o.tick);
			}
		}
	}
	if (a->net_state == 2 && a->battle.net.on && !np->watch) {
		net_pace_song(a);
	}
}

/* --net-host / --net-join / --net-room: straight into a session. */
static void net_boot(app *const a)
{
	if (!a->net_host_arg && !a->net_join_arg && !a->net_room_arg && !a->net_ctrl_host_arg && !a->net_ctrl_join_arg && !a->net_watch_arg && !a->net_friend_arg
		&& !a->net_bt_host && !a->net_bt_join_arg) {
		return;
	}
	net_identity(a);
	if (a->net_friend_arg) {
		if (!bust_netplay_friend_test(&a->np, a->net_friend_arg)) {
			bust_errorf("net: not a friend code: %s\n", a->net_friend_arg);
		}
		return;
	}
	if (a->net_bt_host || a->net_bt_join_arg) {
		char why[96] = "";
		a->np.way = BUST_NP_BLUETOOTH;
		a->np.ctrl = a->net_bt_ctrl ? 2 : 0;
		if (a->net_bt_host) {
			a->np.bt_hosting = bust_bt_host_start(a->np.hello.name, why, (int)sizeof why);
		} else {
			a->np.bt_scanning = bust_bt_scan_start(why, (int)sizeof why);
		}
		if (!a->np.bt_hosting && !a->np.bt_scanning) {
			bust_errorf("net: no Bluetooth %s: %s\n", a->net_bt_host ? "host" : "search", why);
		}
		return;
	}
	if (a->net_watch_arg) {
		a->np.watch = true;
		if (!bust_netplay_join_udp(&a->np, a->net_watch_arg)) {
			bust_errorf("net: cannot watch %s\n", a->net_watch_arg);
		}
		return;
	}
	if (a->net_ctrl_host_arg || a->net_ctrl_join_arg) {
		a->np.ctrl = a->net_ctrl_host_arg ? 1 : 2;
		bool const ok = a->net_ctrl_host_arg ? bust_netplay_host_udp(&a->np, (u16)atoi(a->net_ctrl_host_arg))
			: bust_netplay_join_udp(&a->np, a->net_ctrl_join_arg);
		if (a->net_ctrl_host_arg && bust_bt_state_now() == BUST_BT_READY) {   /* Bluetooth too, as the screen's LET A PHONE JOIN */
			char why[96] = "";
			a->np.bt_hosting = bust_bt_host_start(a->np.hello.name, why, (int)sizeof why);
		}
		if (!ok && !a->np.bt_hosting) {
			bust_errorf("net: cannot %s\n", a->net_ctrl_host_arg ? "wait for a controller" : "join as a controller");
		}
		return;
	}
	if (a->net_room_arg) {   /* the pairing's link starts the session (bust_netplay_pump) */
		char code[BUST_RZ_CODE + 1];
		bust_rz_code_clean(a->net_room_arg, code);
		a->np.rz_on = bust_rz_start(&a->np.rz, a->np.server, code[0] ? BUST_RZ_JOIN : BUST_RZ_CREATE, code[0] ? code : NULL, &a->np.hello);
		if (!a->np.rz_on) {
			bust_errorf("net: no room: %s\n", a->np.rz.error);
			bust_rz_stop(&a->np.rz);
		}
		return;
	}
	bool const ok = a->net_host_arg ? bust_netplay_host_udp(&a->np, (u16)atoi(a->net_host_arg))
		: !strcmp(a->net_join_arg, "lan") ? bust_netplay_join_lan(&a->np) : bust_netplay_join_udp(&a->np, a->net_join_arg);
	if (!ok) {
		bust_errorf("net: cannot %s %s\n", a->net_host_arg ? "host on" : "join", a->net_host_arg ? a->net_host_arg : a->net_join_arg);
	}
}

/* A versus round. */
static void start_versus(app *const a)
{
	if (a->net_state == 1) {
		net_versus(a);
		return;
	}
	cheevos_kind(a, BUST_KIND_VERSUS);
	bust_battle_free(&a->battle);
	bust_battle_start_versus(&a->battle, a->assets, a->run_seed, a->fe.v_dancer[0], a->fe.v_dancer[1], a->fe.v_costume[0], a->fe.v_costume[1], a->fe.v_stage_id);
	bust_battle_set_lead(&a->battle, a->fe.v_picker == 1);   /* the first to lock its dancer (the stage's picker): the giant's rule */
	round_load_begin(&a->setup, &a->battle, a->assets, a->r, &a->plat, a->music, a->music_song, -1, bust_settings_announce(a->settings));
	a->round_reported = false;
	a->versus_state = 1;
	a->fe_active = false;
}

/* The title idled out (0x5db ticks): the attract battle, mode 7. */
static void start_demo(app *const a)
{
	a->fe.demo_due = false;
	cheevos_kind(a, 0);   /* mode7_init zeroes the scene kind */
	a->demo_round = (a->demo_round + 1) & 3;   /* mode7_init: round_counter += 1, wraps at 4 */
	a->run_seed += 7;
	bust_music_stop(a->music);
	bust_battle_free(&a->battle);
	bust_battle_start_demo(&a->battle, a->assets, a->run_seed, a->demo_round);
	/* the announcer's page, as the original's (scene_kind 0 takes loading_screen_step's page and its announcer wait,
	 * without the round's name: mechanics/FrontEnd.md "What scene_kind changes after the select") */
	round_load_begin(&a->setup, &a->battle, a->assets, a->r, &a->plat, a->music, a->music_song, -1, bust_settings_announce(a->settings));
	a->round_reported = false;
	a->scene.actor_count = 2;
	a->demo_state = 1;
	a->fe_active = false;
}

/* The front end takes the input while it is up. */
static bool input_frontend(app *const a, int const elapsed)
{
	/* The front end takes the input while it is up. */
	/* A screen of the port's over the menu (the option pages, the PC settings, the saves) takes the input; the menu
	 * under it keeps ticking with none, so its noise moves on */
	if (a->fe_active && port_screen(a)) {
		bust_fe_set_held(&a->fe, 0);
		bust_fe_set_held2(&a->fe, 0);
		for (int k = 0; k < elapsed; k++) {
			bust_fe_tick2(&a->fe, 0, 0);
		}
	}
	if (a->fe_active && !port_screen(a)) {
		if (menus_prompt_up(a) && a->fe.screen == BUST_FE_TITLE) {
			a->fe.ticks = 0;   /* a question over the title: it waits for the answer, no idling out to the demo */
		}
		bust_fe_set_held(&a->fe, a->pad_held);
		bust_fe_set_held2(&a->fe, a->pad2_held);
		a->fe.sel_quick = !bust_settings_ps1_look(a->settings);   /* the console's swap under the PS1 look */
		/* One front-end tick per game frame that passed (50 a second): the presses go to the first, and a press made
		 * when no game frame passed waits for the next one. */
		static u32 fe_pend1, fe_pend2;
		fe_pend1 |= a->pad_mask; fe_pend2 |= a->pad2_mask;
		bust_fe_event ev = BUST_FE_NONE;
		/* netplay's select (app/netplay.h): this side's presses go out for a tick a few ahead, and a tick runs once both sides'
		 * inputs for it are in, so both devices step the same select */
		bool const lockstep = net_select(a);
		a->fe.v_leave_alone = lockstep;
		/* the way out held by this device's player (the bar's EXIT under a finger, BACK held): counted on this device alone,
		 * whatever side it plays, so either player may leave; the session's end takes the other device out */
		bool const local_exit = a->fe.v_exit_held || (a->pad_held & BUST_PAD_BACK);
		if (lockstep) {
			/* this player's taps (a cell, a stage's name) go with the input, applied on both devices before the tick */
			u8 point = a->fe.point >= 0 && a->fe.point < 255 ? (u8)(a->fe.point + 1) : 0;
			u8 stage = a->fe.v_stage_tap >= 0 && a->fe.v_stage_tap < 255 ? (u8)(a->fe.v_stage_tap + 1) : 0;
			a->fe.point = -1;
			a->fe.v_stage_tap = -1;
			for (int k = 0; k < elapsed; k++) {
				bust_netplay_select_local(&a->np, (u16)(fe_pend1 | net_auto_press(a)), (u16)a->pad_held, point, stage);
				fe_pend1 = 0;
				point = stage = 0;
			}
			fe_pend2 = 0;
		}
		/* netplay: the ticks this pass's time calls for, and a catch-up while behind (a burst of the other side's inputs is
		 * spread over the next passes, not drawn as one jump) */
		int const fe_ticks = lockstep ? bust_netplay_select_budget(&a->np, elapsed) : elapsed;
		for (int k = 0; k < fe_ticks; k++) {
			if (ev != BUST_FE_NONE) {
				break;
			}
			if (lockstep) {
				bust_session_fe in[2];
				if (!bust_netplay_select_next(&a->np, in)) {
					break;
				}
				fe_pend1 = in[0].pressed;
				fe_pend2 = in[1].pressed;
				bust_fe_set_held(&a->fe, in[0].held);
				bust_fe_set_held2(&a->fe, in[1].held);
				a->fe.point = -1;   /* the taps are the inputs' own, per side */
				a->fe.v_stage_tap = -1;
				a->fe.v_exit_held = local_exit;
				for (int p = 0; p < 2; p++) {
					if (in[p].point) {
						bust_fe_vs_point(&a->fe, p, in[p].point - 1);
					}
					if (in[p].stage) {
						bust_fe_vs_stage_point(&a->fe, p, in[p].stage - 1);
					}
				}
			}
			bool const tap = ((fe_pend1 | fe_pend2) & (BUST_PAD_UP | BUST_PAD_DOWN | BUST_PAD_LEFT | BUST_PAD_RIGHT)) != 0;
			ev = bust_fe_tick2(&a->fe, fe_pend1, fe_pend2);
			fe_pend1 = fe_pend2 = 0;
			if (a->fe.cue && a->fe.cue_bank == BUST_FE_BANK_SELECT) {
				/* the cursor's move sound on one voice. A direction's press sounds every time (restarting it); a held direction's
				 * repeats and a pointer's sweep sound only when the last has ended: once per sound's length, never a queue */
				bool const move = a->fe.cue_hover || (a->fe.cue == BUST_FE_SEL_CUE_MOVE && (a->fe.screen == BUST_FE_SELECT || a->fe.screen == BUST_FE_VERSUS));
				if (a->sel_sfx && !(move && !(tap && !a->fe.cue_hover) && bust_platform_slot_playing(&a->plat, BUST_MIXER_SLOT_HOVER))) {
					bust_sfx_play_cue(a->sel_sfx, (u16)a->fe.cue, BUST_SFX_SIDE_ANY, move ? BUST_MIXER_SLOT_HOVER : BUST_CUE_ANY_SLOT,
						BUST_CUE_VOLUME_DEFAULT);
				}
			} else if (a->fe.cue) {
				bust_cue const c = { BUST_CUE_ANY_SLOT, a->fe.cue, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 }; bust_cue_play(&c);
			}
		}
		a->pad_mask = 0;
		a->pad_held = a->pad2_held = 0;
		switch (ev) {
		case BUST_FE_START_LADDER: start_ladder(a); break;
		case BUST_FE_RUN_SCRIPT: run_menu_script(a); break;
		case BUST_FE_START_DANCE_VIEW: start_dance_view(a); break;
		case BUST_FE_START_FREE_PLAY: start_free_play(a); break;
		case BUST_FE_START_PRACTICE: start_practice(a); break;
		case BUST_FE_START_TUTORIAL: start_tutorial(a); break;
		case BUST_FE_START_VERSUS: start_versus(a); break;
		case BUST_FE_OPEN_VERSUS: a->fe_notice = 100; break;
		case BUST_FE_NONE: break;
		default: open_menu_screen(a, ev); break;
		}
		if (a->net_state == 1 && a->fe_active && a->fe.screen != BUST_FE_VERSUS) {
			net_leave(a, NULL);   /* the select's way out (both devices take it on the same tick): the session ends */
		}
		if (a->fe.demo_due && a->fe_active) {
			if (net_busy(a)) {
				a->fe.demo_due = false;   /* netplay waits or plays: the title stays up */
			} else {
				start_demo(a);
			}
		}
	}
	return false;
}

/* The credits end with Start, the end of the scroll or the song (mode 26's exit). */
static bool credits_input(app *const a, int const elapsed)
{
	/* The credits end with Start, the end of the scroll or the song (mode 26's exit). */
	if (a->credits_active) {
		for (int k = 0; k < elapsed; k++) {   /* one tick per game frame; the skip on the first */
			bust_credits_tick(&a->credits, k == 0 && (a->pad_mask & (BUST_PAD_START | BUST_PAD_CROSS)) != 0);
		}
		a->pad_mask = 0;
		a->pad_held = a->pad2_held = 0;
		bool const song = a->music && bust_music_duration(a->music) > 0.0;
		if (a->credits.done || (song && bust_music_finished(a->music)) || (!song && a->credits.scrolled)) {
			bust_music_stop(a->music);
			a->credits_active = false;
			bust_fe_init(&a->fe, a->progress ? &a->progress->records : NULL, true);
			a->fe_active = true;
		}
	}
	return false;
}

/* The attract battle ends (mode7_run / mode7_teardown). */
static bool demo_input(app *const a, pass_input const *const in)
{
	/* The attract battle ends (mode7_run / mode7_teardown): any button goes to the title, the music clock reaching
	 * 0x5dc (1500 ticks, 30 s) to the logos and the opening movie; on NTSC-U (0x708 ticks) straight to the movie
	 * (scene_arg_a 3, mode 3). */
	if (a->demo_state == 1) {
		/* any button: a pad's, or the keyboard's CONFIRM (Enter), which is an action and no pad button */
		bool const button = (a->pad_mask | a->pad2_mask) != 0 || bust_input_map_action(in->map, a->plat.keys_pressed, BUST_ACTION_CONFIRM);
		if (button || a->battle.clock.tick >= (u32)BUST_BY_REGION(0x5dc, 0x708) || a->battle.phase == BUST_PHASE_DONE) {   /* 30 s */
			a->demo_state = 0;
			bust_music_stop(a->music);
			stop_ambience(&a->plat);   /* the crowd's loops end with the attract battle */
			bust_battle_free(&a->battle);
			if (!button) {
				/* the movie's stream and pictures are not read beside the round and its song */
				bust_music_unload(a->music);
				bust_setup_round_out(&a->setup);
				if (bust_settings_show_logos(a->settings) && !bust_region_is_ntsc()) {
					play_logos(&a->plat, a->r, bust_settings_input_map(a->settings), &a->fe_art);
				}
				if (bust_settings_show_intro(a->settings)) {
					play_movie(&a->plat, a->r, bust_settings_input_map(a->settings), a->assets, "OPENING");
				}
			}
			bust_fe_init(&a->fe, a->progress ? &a->progress->records : NULL, true);
			a->fe_active = true;
			bust_platform_reset_clock();   /* the battle's teardown is no catch-up: the title fades in from black */
		}
		a->pad_mask = 0;
		a->pad_held = a->pad2_held = 0;
	}
	return false;
}

/* Practice's screens take the pad: the start level select over the play, and the result screen. */
static bool practice_input(app *const a)
{
	/* Practice screens take the pad: the start level select over the play (Left / Right, Cross; the first beat keeps
	 * the level shown; Start still pauses: mode22_run calls pause_check 0x800259b4 in phases 0 and 1 too), and the
	 * result screen's RETRY / QUIT. */
	if ((a->prac_state == 2 && a->battle.practice_select && !a->pause.active && !(a->pad_mask & BUST_PAD_START)) || a->prac_state == 3) {
		u32 const pm = a->pad_mask;
		a->pad_mask = 0;
		a->pad_held = a->pad2_held = 0;
		if (a->prac_state == 2) {
			int const cue = bust_battle_practice_input(&a->battle, pm);
			if (cue) {
				bust_cue const c = { BUST_CUE_ANY_SLOT, cue, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 }; bust_cue_play(&c);
			}
			a->prac_level = a->battle.ctx.ps[a->battle.human].level;   /* BACK does nothing here: the way out is the pause's QUIT */
		} else {
			int nc = a->prac_choice;
			if (pm & BUST_PAD_LEFT) {
				nc = 0;
			}
			if (pm & BUST_PAD_RIGHT) {
				nc = 1;
			}
			if (nc != a->prac_choice) {
				a->prac_choice = nc; bust_cue const c = { BUST_CUE_ANY_SLOT, 0x1f, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 }; bust_cue_play(&c);
			}
			if (pm & (BUST_PAD_START | BUST_PAD_CROSS)) {
				bust_cue const c = { BUST_CUE_ANY_SLOT, 0x24, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 }; bust_cue_play(&c);
				if (a->prac_choice == 0) {   /* RETRY: the practice again, its level select first */
					practice_begin(&a->battle, &a->setup, a->r, &a->plat, a->assets, a->run_seed, a->human_id, a->prac_level, a->prac_costume, a->music, a->music_song, true, &a->music_playing, &a->sfx_ctx);
					a->round_reported = false;
					a->prac_state = 2;
				} else {
					/* result_screen's QUIT: mode 31 {5}, the title; the port's main menu */
					bust_platform_stop_voices(&a->plat);
					bust_fe_init(&a->fe, a->progress ? &a->progress->records : NULL, true);
					bust_fe_open_menu(&a->fe);
					a->scene.actor_count = 2;
					a->fe_active = true;
					a->prac_state = 0;
				}
			}
		}
	}
	return false;
}

/* The Dance View takes the pad while it is on (R1 / R2 are Q / E). */
static bool dance_view_input(app *const a, pass_input const *const in)
{
	/* The Dance View takes the pad while it is on (R1 / R2 are Q / E). */
	a->dview_pad = 0;
	if (a->dview.active) {
		/* view_mode_update: Start opens the CANCEL / QUIT dialog; while it is up the view's own menu reads no
		 * input (the overlay tests 0x80097a8a) and the dance goes on */
		if (!a->view_dlg.active && (a->pad_mask & BUST_PAD_START)) {
			bust_pause_open(&a->view_dlg);   /* its input: prompts_input */
		}
		if (a->view_dlg.cue) {
			bust_cue const c = { BUST_CUE_ANY_SLOT, a->view_dlg.cue, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 }; bust_cue_play(&c); a->view_dlg.cue = 0;
		}
		{
			/* the Dance View finds its own edges and repeats. Its Cross is the menus' confirm: a controller's Cross and
			 * Circle follow the CONFIRM BUTTON setting, as in the menus (the keyboard's keys are its bindings') */
			u32 const kb = bust_input_map_pad(in->map, a->plat.keys_down, false), held = a->pad_held & ~(u32)(BUST_PAD_START | BUST_PHYS_EXTRA_MASK);
			a->dview_pad = a->view_dlg.active || a->dview_quit ? 0 : (held & kb) | bust_settings_menu_buttons(a->settings, held & ~kb);
		}
		if (!a->view_dlg.active && (bust_input_map_action(in->map, a->plat.keys_down, BUST_ACTION_L1) || (a->pad_held & ~bust_input_map_pad(in->map, a->plat.keys_down, false) & BUST_PHYS_R1))) {
			a->dview_pad |= BUST_DVIEW_R1;
		}
		if (!a->view_dlg.active && (bust_input_map_action(in->map, a->plat.keys_down, BUST_ACTION_R1) || (a->pad_held & BUST_PHYS_R2))) {
			a->dview_pad |= BUST_DVIEW_R2;
		}
		if (!a->view_dlg.active && !a->dview_quit) {
			/* on its menu the slot's menu bindings move it too, beside the battle's (MENU UP / DOWN / LEFT / RIGHT, CONFIRM) */
			if (a->dview.menu && !a->dview.free_cam) {
				a->dview_pad |= bust_input_map_pad(in->map, a->plat.keys_down, true) & (BUST_PAD_UP | BUST_PAD_DOWN | BUST_PAD_LEFT | BUST_PAD_RIGHT | BUST_PAD_CROSS);
			}
		}
		a->dview_latch |= a->dview_pad;
		a->pad_mask = 0;
		a->pad_held = a->pad2_held = 0;
	}
	return false;
}

/* The credits, the attract battle, practice and the Dance View. */
static bool input_modes(app *const a, pass_input const *const in, int const elapsed)
{
	if (credits_input(a, elapsed)) {
		return true;
	}
	if (demo_input(a, in)) {
		return true;
	}
	if (practice_input(a)) {
		return true;
	}
	if (dance_view_input(a, in)) {
		return true;
	}
	return false;
}

/* A round's prompt's choice (prompts_input): the pause's, the round end's (its RETRY and QUIT are the pause's) and Free
 * Play's end prompt's RETRY, EXIT STAGE and QUIT, one code for all three, `from` saying which prompt it came from. */
static void round_choice(app *const a, bust_pause const *const from, bust_pause_result const pr)
{
	if (from == &a->vs_prompt && a->net_state >= 2) {
		if (a->net_state == 2) {
			net_end_choice(a, pr == BUST_PAUSE_RETRY);   /* netplay: the other device's choice decides with it */
		}
		return;   /* answered already: the other's answer awaited */
	}
	if (from == &a->loss_prompt) {
		/* the loss's prompt: RETRY is the countdown's continue, QUIT its end (GAME OVER, then the main menu) */
		bust_battle_loss_answer(&a->battle, pr == BUST_PAUSE_RETRY);
		a->loss_to_menu = pr != BUST_PAUSE_RETRY;
		return;
	}
	bool const free_end = from == &a->free_prompt || from == &a->tut_prompt || from == &a->vs_prompt;
	if (!free_end) {
		bust_music_fade_reset(&music_fade); bust_platform_set_music_volume(&a->plat, song_base);
	}
	if (pr == BUST_PAUSE_RETRY && a->prac_state != 0) {
		/* Practice's RETRY (pause_menu 0x80025af4: beat_gate |= 0x800, fn_8003a07c, mode stage 0): the
		 * setup again, so the level select (menu_choice = 0) */
		practice_begin(&a->battle, &a->setup, a->r, &a->plat, a->assets, a->run_seed, a->human_id, a->prac_level, a->prac_costume, a->music, a->music_song, true, &a->music_playing, &a->sfx_ctx);
		a->round_reported = false;
		a->prac_state = 2;
		a->prac_choice = 0;
	} else if (pr == BUST_PAUSE_RETRY) {
		/* The round restarts: the song, the camera, the chart and the stage. */
		restart_round(&a->battle, &a->setup, &a->plat, a->music, a->music_song, &a->music_playing, &a->sfx_ctx);
		a->round_reported = false;
		if (from == &a->vs_prompt) {
			a->versus_state = 1;   /* the rematch */
		} else if (free_end) {
			a->free_state = 1;
		}
		if (a->battle.tutorial) {   /* the Tutorial from its first part */
			tutorial_solo(a);
		}
	} else if (pr == BUST_PAUSE_QUIT || pr == BUST_PAUSE_EXIT) {
		/* pause_menu's quit: mode 31 with (3, 0xf), the two-player select, in mode 0x12; else (5, 5), the title, which
		 * the port replaces with the main menu; Free Play's (the port's mode) goes back to its own select, as versus does.
		 * Free Play's end prompt: EXIT STAGE its select, QUIT the main menu. */
		bool const vs = a->versus_state != 0, free = a->free_state != 0 && !a->battle.tutorial;   /* the Tutorial: the main menu */
		a->tut.on = false;
		a->prac_state = 0;
		a->versus_state = 0;
		a->free_state = 0;
		a->scene.actor_count = 2;
		bust_music_stop(a->music);
		bust_platform_stop_voices(&a->plat);   /* the announcer and the dancers' voices end with the round */
		bust_fe_init(&a->fe, a->progress ? &a->progress->records : NULL, true);   /* the keyboard gives player 2 a pad */
		if (vs) {
			bust_fe_open_versus(&a->fe);
		} else if (free && (pr == BUST_PAUSE_EXIT || !free_end)) {
			bust_fe_open_free_play(&a->fe);
		} else {
			bust_fe_open_menu(&a->fe);
		}
		a->fe_active = true;
	}
}

/* A versus round is on: its pause is the player's who opened it (app.pause_owner). */
static bool versus_round(app const *const a) { return a->versus_state == 1 && a->battle.versus; }

/* The pause menu and the round end's prompt. */
static bool input_pause(app *const a)
{
	/* The pause menu takes the input while it is up; START opens it
	 * during a round (pause_check). The music stops with the clock. */
	/* pause_check's second test: no digital pad. Player 1's pad gone (it had one; a keyboard player never had) opens the pause
	 * as Start does, and the pause shows the pad's picture until a pad is back */
	static bool pad_lost_was;
	bool const pad_lost = a->plat.pads.owner_key[0][0] && bust_pad_player(&a->plat.pads, 0) < 0;
	a->pause.no_pad = pad_lost;
	if (!a->fe_active && !a->credits_active && !a->dview.active && a->prac_state != 3 && !a->slot_screen.open) {
		if (a->choice != BUST_PAUSE_NONE) {
			round_choice(a, a->choice_from, a->choice);
			a->choice_from = NULL;
			a->choice = BUST_PAUSE_NONE;
		} else if (prompt_up(a)) {
			/* a prompt is up: it took the input (prompts_input) */
		} else if (!a->dview.active && (((a->pad_mask | (versus_round(a) ? a->pad2_mask : 0)) & BUST_PAD_START) || (pad_lost && !pad_lost_was)) && a->battle.phase == BUST_PHASE_PLAY
			&& !(tutorial_live(a) && a->tut.frozen)   /* not over a lesson */
			&& !round_pending && !loading_page.active && (!a->music || a->music_playing >= 0) &&   /* not before the round's song starts (it would play under the pause) */
			(a->prac_state == 1 || a->prac_state == 2 || a->versus_state == 1 || a->free_state == 1 || a->run.result.state == BUST_RUN_ACTIVE)) {
			/* only while the stream plays: from its end Start is the countdown's continue or the finale's skip */
			/* pause_check 0x800259b4: the music fades over 0x3c (0x8003cc0c), every voice stops (0x80034f84), then cue 0x23 */
			/* the port's: in versus either player's Start opens it, and the pause is then that player's (player 1's when
			 * both press on one frame, or its pad is gone) */
			if (a->net_state == 2) {   /* netplay: the round runs on (the other device plays it); Start asks whether to leave */
				bust_pause_open(&a->net_dlg);
				bust_cue const nc = { BUST_CUE_ANY_SLOT, a->net_dlg.cue, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 };
				bust_cue_play(&nc);
				a->pad_mask = 0;
				a->pad_held = a->pad2_held = 0;
				pad_lost_was = pad_lost;
				return false;
			}
			a->pause_owner = versus_round(a) && !(a->pad_mask & BUST_PAD_START) && !(pad_lost && !pad_lost_was) ? 1 : 0;
			bust_pause_set_manual(&a->pause, a->prac_state == 1 || a->prac_state == 2);   /* Practice's: RETRY / MANUAL / QUIT */
			bust_pause_open(&a->pause);
			bust_music_fade_start(&music_fade, 0x3c);
			bust_platform_stop_voices(&a->plat);
			bust_cue const c = { BUST_CUE_ANY_SLOT, a->pause.cue, BUST_CUE_VOLUME_DEFAULT, 0, false, 0 };
			bust_cue_play(&c);
			a->pad_mask = 0;
			a->pad_held = a->pad2_held = 0;
		}
	}
	pad_lost_was = pad_lost;
	return false;
}

/* The battle's pads. */
static bool input_battle(app *const a, pass_input const *const in)
{
	/* The battle samples the held buttons into the pad history on
	 * every tick; the matcher reads it on the confirm pulse. */
	/* A press is kept until a tick has sampled it: the pad is read once a drawn pass and the battle ticks only on
	 * the passes a game frame passed, so a tap released before the next tick never showed as held (at 144 Hz two passes in three tick nothing). */
	if (tutorial_live(a) && a->tut.frozen) {
		/* a lesson is up: the presses are its own, the round samples none */
		a->tut_pressed |= a->pad_mask;
		a->tut_confirm |= (a->pad_mask & BUST_PAD_CROSS) != 0 || bust_input_map_action(in->map, a->plat.keys_pressed, BUST_ACTION_CONFIRM);
		a->bat_latch = a->bat_latch2 = 0;
		bust_battle_set_pad(&a->battle, 0);
		bust_battle_set_pad2(&a->battle, 0);
		return false;
	}
	if (a->net_stall_us || a->net_replay) {   /* netplay: the clock is held, or making up for a hold (net_held_pad) */
		bust_pad_log_add(&a->net_pads, bust_platform_micros(), a->pad_held, a->pad_mask);
	} else {
		if (!a->bat_latch && a->pad_mask) {
			a->bat_latch_us = bust_platform_micros();
		}
		a->bat_latch |= a->pad_mask;
	}
	a->bat_latch2 |= a->pad2_mask;
	/* the keyboard's CONFIRM is no play key, but it skips Fever Time as the face buttons do */
	if (bust_battle_in_finale(&a->battle) && !a->prompt_closed && bust_input_map_action(in->map, a->plat.keys_pressed, BUST_ACTION_CONFIRM)) {
		a->bat_latch |= BUST_PAD_CROSS;
	}
	bust_battle_set_pad(&a->battle, a->pad_held | a->bat_latch);
	bust_battle_set_pad2(&a->battle, a->pad2_held | a->bat_latch2);
	return false;
}

/* A drawn pass's end: the present and the input, and what the screens do with it; true to leave the loop. */
static bool loop_input(app *const a, int elapsed)
{
	if (a->headless) {
		if (a->fe_active) {
			for (int k = 0; k < elapsed; k++) {
				bust_fe_tick(&a->fe, 0);   /* no input: the title just runs */
			}
		}
		trace_loop(a->frame, elapsed, a->fe_active ? "front_end" : "battle", a->fe_active ? NULL : &a->battle, a->music ? bust_music_position(a->music) : -1.0);
		if (a->frames && a->frame + 1 >= a->frames) {
			return true;
		}
		return false;
	}
	if (g_importing) {   /* the import's screen: shown, the events read, nothing for the menus */
		present_frame(&a->plat, a->r);
		return bust_platform_quit(&a->plat);
	}
	pass_input in;
	memset(&in, 0, sizeof in);
	if (input_read(a, &in, elapsed)) {
		return true;
	}
	if (g_ctrl_screen) {   /* the phone as a controller: its buttons are the other device's, nothing here takes them */
		ctrl_input(a);
		return false;
	}
	return input_pointer(a, &in, elapsed)
		|| input_escape(a, &in)
		|| input_debug(a, &in)
		|| input_overlays(a)
		|| input_run_end(a)
		|| input_frontend(a, elapsed)
		|| input_modes(a, &in, elapsed)
		|| input_pause(a)
		|| input_battle(a, &in);
}

static void close_window(app *const a)
{
	if (!a->headless) {
		/* The GL back end goes first, while its context still exists. */
		bust_gl *const gl_end = bust_gfx_gl(a->r);   /* the running one (a switch may have replaced the first) */
		bust_gfx_attach_gl(a->r, NULL);
		bust_gl_destroy(gl_end);
		if (g_chip) {
			bust_gfx_attach_ff(a->r, NULL);
			bust_ff_destroy(g_chip);
			g_chip = NULL;
		}
#ifdef BUST_VULKAN
		bust_vk *const vk_end = bust_gfx_vk(a->r);
		bust_gfx_attach_vk(a->r, NULL);
		bust_vk_destroy(vk_end);
#endif
		bust_platform_close_controllers(&a->plat);
		bust_platform_close(&a->plat);
	}
}


/* The slots are written on the way out (they stand in for the original's Memory Card), then everything is released. */
static int app_close(app *a)
{
	/* What changed since the files were read or written goes out: the
	 * slots stand in for the original's Memory Card, the PC settings
	 * are shared in one file. An unchanged run writes nothing, so a
	 * second instance on the same directory keeps its own writes. */
	bust_option_page_abandon(&a->opage);   /* quitting with the settings open: what was not applied is not saved */
	if (a->slot) {
		a->slot->used = true;
	}
	if (bust_slots_save(a->slots, a->slot_dir)) {
		printf("slots: %s\n", a->slot_dir);
	} else {
		bust_errorf("could not write the slots in %s\n", a->slot_dir);
	}
	bust_slots_destroy(a->slots);
	if (a->tr_dump && !bust_tr_dump(a->tr_dump)) {
		bust_errorf("cannot write %s\n", a->tr_dump);
	}
	bust_tr_free();
	if (a->music) {
		bust_music_destroy(a->music);
	}
	bust_setup_free(&a->setup);
	bust_battle_free(&a->battle);
	bust_scene_free(&a->scene);
	bust_tpl_release(a->r);
	bust_font_text_release(a->r);
	bust_shaders_shutdown();   /* an effect's builds still being made on their thread */
	notice_picture(NULL, 0, 0);
	bust_free(g_unlock_sound.pcm);
	g_unlock_sound.pcm = NULL;
	bust_gfx_destroy(a->r);
	bust_assets_close(a->assets);
	return bust_auto_failures() ? 1 : 0;
}

static void print_finding(void *const user, int const level, char const *const line)
{
	(void)user;
	printf("%s%s\n", level == BUST_LOG_ERROR ? "error: " : level == BUST_LOG_WARNING ? "warning: " : "", line);
}

/* --check-mod PATH, --pack-mod DIR [ZIP], --install-mod PATH: the exit status, or -1 when the arguments ask for none.
 * A check exits 1 on an error, a pack checks first and refuses a mod with errors. */
static int mod_tool(int const argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "--dump-api")) {   /* the scripts' API, a line a function (script/api_list.h) */
		bust_api_dump(stdout);
		return 0;
	}
	if (argc < 3) {
		return -1;
	}
	char err[400] = "", name[128] = "";
	int errors = 0;
	if (!strcmp(argv[1], "--check-mod")) {
		return bust_console_mod_check(argv[2], print_finding, NULL, &errors) && !errors ? 0 : 1;
	}
	if (!strcmp(argv[1], "--check-model")) {
		return bust_model_check(argv[2], NULL, 0, print_finding, NULL, NULL) ? 0 : 1;
	}
	if (!strcmp(argv[1], "--pack-mod")) {
		if (!bust_console_mod_check(argv[2], print_finding, NULL, &errors) || errors) {
			printf("not packed: the mod has errors\n"); return 1;
		}
		char zip[1100], dir[1024];
		snprintf(dir, sizeof dir, "%s", argv[2]);
		size_t n = strlen(dir);
		while (n > 1 && dir[n - 1] == '/') {
			dir[--n] = 0;
		}
		if (argc > 3) {
			snprintf(zip, sizeof zip, "%s", argv[3]);
		} else {
			snprintf(zip, sizeof zip, "%.1000s.zip", dir);
		}
		int const files = bust_mod_pack(dir, zip, err, sizeof err);
		if (files < 0) {
			printf("error: %s\n", err); return 1;
		}
		printf("packed %d files into %s\n", files, zip);
		return 0;
	}
	if (!strcmp(argv[1], "--install-mod")) {
		if (!bust_mod_install(argv[2], bust_modfiles_root(), name, sizeof name, err, sizeof err)) {
			printf("error: %s\n", err); return 1;
		}
		printf("installed %s into %s\n", name, bust_modfiles_root());
		return 0;
	}
	return -1;
}

/* BUST_SCRIPT_PROF: the scripts' profile at the run's end (script/script_prof.h) */
static void script_prof_at_exit(void)
{
	static char t[16384];
	bust_script_prof_report(t, sizeof t);
	bust_log("script profile:");
	/* a line a call: the log's file is the one place a machine without a terminal shows it */
	for (char *line = t; line && *line;) {
		char *const end = strchr(line, '\n');
		if (end) {
			*end = 0;
		}
		bust_log("%s", line);
		line = end ? end + 1 : NULL;
	}
}

int main(int const argc, char **const argv)
{
	app *a = &g_app;
	g_argv0 = argv[0];
	bust_heap_setup();
	bust_debugd_start();   /* the debuggable build's hooks (make DEBUGD=1); nothing otherwise */
	app_defaults(a);
	if (argc == 2 && !strcmp(argv[1], "--version")) {
		printf("OpenGroove %s\n", bust_version);
		return 0;
	}
	if (argc == 2 && !strcmp(argv[1], "--list-settings")) {   /* OPTIONS > SYSTEM's rows and the values each takes, as the console's `system` names them, on a fresh file's settings (every row open): one row a line (tests/settings_matrix.py) */
		bust_settings *const fresh = bust_settings_create();
		static char rows[BUST_PAGE_ROWS][48], vals[64][48];
		int const nr = fresh ? bust_settings_console_names(fresh, NULL, rows, BUST_PAGE_ROWS) : 0;
		for (int i = 0; i < nr; i++) {
			int const nv = bust_settings_console_names(fresh, rows[i], vals, 64);
			printf("%s", rows[i]);
			for (int k = 0; k < nv; k++) {
				printf(" %s", vals[k]);
			}
			printf("\n");
		}
		bust_settings_destroy(fresh);
		return nr > 0 ? 0 : 1;
	}
	{   /* the mod tools: no disc, no window (.claude/docs/engine/CONTENT.md "Checking a mod") */
		int const rc = mod_tool(argc, argv);
		if (rc >= 0) {
			return rc;
		}
	}
	if (argc >= 2 && !strcmp(argv[1], "--ui-dump")) {   /* a settings page as numbers, no window (app/ui_probe.h) */
		char const *disc = ".", *pack = getenv("BUST_PACK");   /* a pack as the game's own start takes it: a phone has no disc tree */
		bool has_disc = false;
		for (int i = 2; i + 1 < argc; i++) {
			if (!strcmp(argv[i], "--disc")) {
				disc = argv[i + 1];
				has_disc = true;
			} else if (!strcmp(argv[i], "--pack")) {
				pack = argv[i + 1];
			}
		}
		bust_assets *const ua = pack && !has_disc ? bust_assets_open_pack_file(pack) : bust_assets_open(disc);
		int const rc = bust_ui_dump_main(ua, argc - 2, argv + 2, write_png);
		if (ua) {
			bust_assets_close(ua);
		}
		return rc;
	}
	if (!parse_args(a, argc, argv)) {
		usage(); return 1;
	}
	window_icon(a, NULL);   /* "OG" until the game data is open (the disc window's too) */
	bust_debug_override(a->debug_arg, a->error_line_arg);
	if (getenv("BUST_SCRIPT_PROF") && *getenv("BUST_SCRIPT_PROF") && *getenv("BUST_SCRIPT_PROF") != '0') {
		bust_script_prof_set(true);
		atexit(script_prof_at_exit);
	}
	if (!bust_log_has_file() && bust_make_dirs(bust_state_dir())) {   /* the run's log beside stderr: <state dir>/last_run.log */
		char lp[1200];
		snprintf(lp, sizeof lp, "%slast_run.log", bust_state_dir());
		bust_log_to_file(lp);
	}
	bust_log("OpenGroove %s", bust_version);
	if (a->headless && !a->frames) {
		a->frames = 1;   /* no input ends a windowless run: one frame unless --frames says more */
	}
	int rc = boot_content(a, argv);
	if (rc < 0 && a->check_data) {   /* the check ran with the content's load; its lines are in the log already */
		printf(bust_content_data_problems() ? "game data: %d problems\n" : "game data: as expected\n", bust_content_data_problems());
		return bust_content_data_problems() ? 1 : 0;
	}
	if (rc < 0) {   /* BUST_STRICT_DATA: a run does not go on with wrong game data (automation, a device's measurements) */
		char const *const strict = getenv("BUST_STRICT_DATA");
		if (bust_content_data_problems() && strict && *strict && *strict != '0') {
			bust_errorf("DATA PROBLEM: BUST_STRICT_DATA is set: stopping\n"); return 3;
		}
	}
	if (rc < 0) {
		rc = boot_game(a);
	}
	if (rc >= 0) {
		return rc;
	}
	bust_sect_start(bust_platform_micros);   /* before the window's boot: its movies' pictures are passes too */
	rc = boot_window(a);
	if (rc >= 0) {
		return rc;
	}
	net_boot(a);
	/* RetroAchievements: with a kept login or --ra-login only, and never in an automated run but a test's against its own
	 * server (BUST_RA_HOST) */
	char const *const ra_host = getenv("BUST_RA_HOST");
	if ((!bust_auto_active() || (ra_host && *ra_host)) && !a->headless) {
		a->cheevos = bust_cheevos_app_start(a->settings_path ? a->settings_path : bust_settings_default_path(), bust_version, a->ra_login_arg,
			getenv("BUST_RA_PASSWORD"));
		bust_cheevos_page_bind(a->cheevos);
	}
	/* --battle with --single, --p2, --announcer or a run's number as --stage N: the console's battle, as the first pass (after
	 * the window's boot, which starts the console afresh) */
	if (boot_via_console_battle(a)) {
		g_con.want_battle.on = true;
		g_con.want_battle.single = a->single_arg;
		g_con.want_battle.announcer = a->announcer_arg;
		g_con.want_battle.p1 = bust_roster_id(a->p1);
		g_con.want_battle.p2 = a->p2_arg ? bust_roster_id(a->p2) : -1;
		g_con.want_battle.number = a->stage_code[0] >= '0' && a->stage_code[0] <= '9' ? atoi(a->stage_code) : 0;
		g_con.want_battle.stage = g_con.want_battle.number ? -1 : bust_chart_stage_of(a->stage_code);
	}
	for (;;) {
		int elapsed = 0, go = LOOP_RUN;
		BUST_SECT("pace", go = loop_pace(a, &elapsed));
		if (go == LOOP_SKIP) {
			continue;
		}
		if (go == LOOP_QUIT) {
			break;
		}
		u64 const pass_t0 = bust_platform_micros();
		loop_settings(a, elapsed);
		{   /* the chosen shader effect (app/shaders.h), before the pass draws: off when a setting it needs changed */
			bust_shaders_enforce(a->settings);
			char nl[4][72];
			if (bust_shaders_take_notice(nl)) {
				notice_set4(nl[0], nl[1][0] ? nl[1] : NULL, nl[2][0] ? nl[2] : NULL, nl[3][0] ? nl[3] : NULL);
			}
			bust_gl *const sgl = bust_gfx_gl(a->r);
			f32 st[BUST_GL_FX_STATE];
			bust_fx_state_none(st);   /* off a round; a round's draw sets its own (battle_frame) */
			bust_shaders_set_state(st);
			bust_shaders_sync(sgl ? sgl : g_present_gl, bust_gfx_vk(a->r), (f64)bust_platform_micros() / 1e6);
			scene_outline(a->r, true);
		}
		cheevos_login(a);
		if (a->cheevos) {
			bust_cheevos_notice note;
			cheevos_game(a);
			bust_cheevos_app_serve(a->cheevos, &a->ra_game, NULL);
			bust_cheevos_app_pass(a->cheevos, a->assets, bust_platform_micros(), bust_region_hz());
			if (bust_cheevos_app_notice(a->cheevos, &note)) {
				cheevos_notice(&a->plat, &note);
			}
		}
		BUST_SECT("draw", loop_draw(a, elapsed));
		if (loop_finish(a)) {
			break;
		}
		bool leave = false;
		BUST_SECT("input", leave = loop_input(a, elapsed));
		if (leave) {
			break;
		}
		bust_sect_pass();
		a->pass_us = (u32)(bust_platform_micros() - pass_t0);
		a->frame++;
		if (a->frames && a->frame >= a->frames) {
			break;
		}
	}
	bust_netplay_quit(&a->np);
	bust_cheevos_page_bind(NULL);
	bust_cheevos_app_stop(a->cheevos);
	close_window(a);
	return app_close(a);
}
