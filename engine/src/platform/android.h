/* android.h — the Android start-up (android.c). */
#ifndef BUST_PLATFORM_ANDROID_H
#define BUST_PLATFORM_ANDROID_H

#if defined(__ANDROID__)
#include <stdbool.h>
#include <stddef.h>

/* The engine's main (app/main.c, renamed there). */
int bust_engine_main(int argc, char **argv);

/* Points HOME, XDG_*, BUST_DISC / BUST_PACK and BUST_ENGINE_SCRIPTS at the app's external storage and extracts the
 * committed scripts from the APK. Called by android.c's SDL_main before the engine starts. */
void bust_android_setup(void);

/* The screen's modes from the activity (BustActivity.displayModes: width, height, refresh rate rounded, in the current
 * orientation); the count, 0 when the call fails. */
int bust_android_display_modes(int (*out)[3], int max);
/* Asks Android for `hz` frames a second on the game's window (0: the screen's fastest mode): ANativeWindow_setFrameRate, API
 * 30+. A game with no rate of its own is held at the system's game default (60 Hz on Android 15) since the manifest names
 * the app a game; asking lifts it. */
void bust_android_set_frame_rate(void *sdl_window, int hz);

/* A desktop-like window (free-form or split, a PC-type device, Samsung DeX) rather than the phone's whole screen. */
bool bust_android_desktop_mode(void);
/* The output's latency now (AAudio's presentation timestamp on the stream SDL publishes: the last frame written reaches
 * the speaker this long from now), false when not known; to be called on the audio callback's thread. */
bool bust_android_output_latency(double *seconds);
/* The open AAudio stream's underruns so far; 0 with none open. On the audio callback's thread, as the latency. */
int bust_android_output_xruns(void);
/* The output device the open stream plays on (0 none), on the same thread; and whether that device is a Bluetooth one, asked
 * of the system (the main thread). */
int bust_android_output_device(void);
bool bust_android_output_bluetooth(int device);
/* The output's own sample rate and frames per buffer (AudioManager), the fast track's: false when unknown. */
bool bust_android_audio_native(int *rate, int *frames);
/* Whether the activity was stopped (fully in the background) since the last call; clears it. */
bool bust_android_take_stopped(void);
/* The rectangles (left, top, right, bottom in the window's pixels, n of them) the system's edge swipes leave alone. */
void bust_android_set_gesture_exclusion(int const *r, int n);
/* Sends the app behind the others, as Back does at a root activity (it keeps running, stopped). */
void bust_android_move_to_back(void);
/* A network game kept running in the background (a foreground service, its notification saying `text`), or no longer
 * (NULL). */
void bust_android_keep_running(char const *text);

/* DISPLAY OUT's EXTEND (BustActivity's presentation). A display came, went or changed, or the presentation's surface did,
 * since the last call (clears it). */
bool bust_android_take_displays_changed(void);
/* An audio output came or went since the last call. */
bool bust_android_take_outputs_changed(void);
/* The external display's modes: id, width, height, refresh rate (rounded), the current one first; the count, 0 without a
 * display that takes a presentation. */
int bust_android_external_modes(int (*out)[4], int max);
/* The presentation on with a display mode id (0: the display's own), or off (-1). */
void bust_android_set_presentation(int mode_id);
/* The presentation's surface size; false while it has none. */
bool bust_android_presentation_size(int *w, int *h);
/* Draws a frame on the presentation: `draw` runs with its EGL surface current (the GL context shared), then the frame is
 * swapped and the phone's surface made current again. False without a presentation surface. */
bool bust_android_present_external(void (*draw)(void *user, int w, int h), void *user);
/* Importing the game data: the system's document picker opened (its answer comes to bust_android_take_picked: a descriptor
 * this process owns and the file's name, or -1 when cancelled); the pack's place (the app's OBB) and a work directory;
 * the app started again in a new process. */
void bust_android_pick_game_data(void);
/* The folder of packs the player keeps (app/packs.h): the system's folder picker (the choice is kept by the app, with
 * the system's lasting leave to read it); whether one was just picked, once; the folder's name as shown ("" none); the
 * names of the packs in it (`.bustpak`, `.obb`); a pack of it opened for reading, the descriptor the caller's (-1 when
 * it cannot be). */
/* A login asked in a dialog of the system's widgets, its two fields marked for the autofill services (password
 * managers): `texts` holds the title, the fields' names, the buttons' (send, cancel) and the name to start with, a line
 * each. Its answer, once (the kept copy of the password wiped); a cancelled dialog gives none. */
void bust_android_login_dialog(char const *texts);
bool bust_android_take_login(char user[64], char password[128]);
void bust_android_pick_folder(void);
/* The chosen folder forgotten, the leave to read it given back. */
void bust_android_forget_folder(void);
bool bust_android_take_folder(void);
bool bust_android_packs_folder(char *name, size_t n);
int bust_android_packs_folder_list(char names[][256], int max);
int bust_android_packs_folder_open(char const *name);
bool bust_android_take_picked(int *fd, char *name, size_t name_size);
bool bust_android_import_paths(char *dest, size_t dest_size, char *work, size_t work_size);
void bust_android_restart(void);
/* The volume keys changed the media volume since the last call (the activity takes them, without the system's slider):
 * its level of max; clears it. */
bool bust_android_take_volume(int *level, int *max);
/* A mod zip shared to the app (BustActivity.takeShared): its path in the app's cache, once; the taker deletes the file. */
bool bust_android_take_shared(char *path, size_t size);
/* A friend link the app was opened with (opengroove://friend/...), taken once; false none. */
bool bust_android_take_link(char *link, size_t size);
/* The fold's hinge as the system reports it (BustActivity.foldChanged): x, y, w, h in the window's pixels; false: none. */
bool bust_android_hinge(int out[4]);
/* The phone's screen in tenths of a millimetre (from its density); 0 when unknown. */
int bust_android_screen_size(int *w_tenths_mm, int *h_tenths_mm);
#endif

#endif
