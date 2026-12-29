/* sdl.h — the SDL3 window/audio backend. */
#ifndef BUST_PLATFORM_SDL_H
#define BUST_PLATFORM_SDL_H

#include "../app/mixer.h"
#include "../game/beat.h"
#include "../game/matcher.h"   /* the pad's buttons come from the game rules, so the two cannot drift */
#include "../util/bust_a_groove.h"
#include "../util/edit_keys.h"
#include "pad.h"

enum { BUST_FINGERS_MAX = 10 };

/* The device's sample rate. */
enum { BUST_AUDIO_RATE = 44100 };


/* How the picture is fitted into the window (app/settings.h bust_present_mode's values). */
typedef enum {
	BUST_FIT_FIT = 0,       /* as large as fits at the picture's shape */
	BUST_FIT_INTEGER,       /* the largest whole multiple of the framebuffer's height that fits (FIT when none does) */
	BUST_FIT_STRETCH        /* the whole window */
} bust_fit_mode;

/* The window (app/settings.h bust_window_type's values). */
typedef enum {
	BUST_WINDOW_WINDOWED = 0,
	BUST_WINDOW_BORDERLESS,  /* the desktop's size, no border */
	BUST_WINDOW_FULLSCREEN   /* the display switched to the window's size */
} bust_window_kind;

/* A key's flag in a set of key flags (keys_pressed, keys_down: one bit per key code). */
static inline bool bust_key_on(u8 const *keys, int k) { return (keys[k / 8] >> (k % 8)) & 1; }
static inline void bust_key_set(u8 *keys, int k, bool on)
{
	if (on) {
		keys[k / 8] |= (u8)(1u << (k % 8));
	} else {
		keys[k / 8] &= (u8)~(1u << (k % 8));
	}
}

enum { BUST_EDIT_KEYS_MAX = 32 };

typedef struct {
	void *window;
	void *vk_window;   /* Android: the native window (an ANativeWindow) the Vulkan surface was made on */
	void *renderer;
	void *texture;
	int width, height;      /* the framebuffer's size */
	int window_width, window_height;
	bust_fit_mode fit;
	bust_window_kind kind;
	bool quit;
	/* The keys pressed since the last frame (the key's first down event, not
	 * the system's auto-repeat), one flag per key code, and the keys held now.
	 * The settings' input map turns these into button presses / held buttons. */
	u8 keys_pressed[33];   /* BUST_KEY_BYTES: the keyboard's 256 codes, then the mouse's buttons (app/settings.h BUST_KEY_MOUSE) */
	u8 keys_down[33];
	/* The text typed since the last frame (the system's text input, auto-repeat included; the debug console's) and the
	 * editing keys' presses with their auto-repeat (Backspace, Up, Down). */
	char text[128];
	bool any_event;   /* the last read of the events found any (the draw skip: an unchanged frame is not drawn again) */
	bool displays_changed;   /* a display came, went or changed, or the window moved to another: the modes and the output need reading again */
	bool background;   /* the window lost the focus or is minimised (ACTIVE IN BACKGROUND / MUTE IN BACKGROUND) */
	/* A mobile device: the app's window is desktop-like (Android free-form or split, a PC-type device, Samsung DeX) rather
	 * than the whole screen; read at the start and again on each window event */
	bool desktop_mode;
	/* The app came back from being fully in the background (Android onStop, iOS's background), not from a loss of focus
	 * alone (the recent apps' list, the notification shade): set at the return, cleared by its reader */
	bool resumed_from_stop;
	/* DISPLAY OUT's EXTEND asked for (Android): the game on the external display, the phone's screen the touch controller;
	 * the display mode id asked for (0 the display's own, -1 none) */
	bool extend;
	int extend_mode;
	/* The editing keys pressed since the last read, in their order, the system's repeats of a held one included
	 * (util/edit_keys.h BUST_EDIT_*: the arrows, Home, End, Backspace, Delete, the pages, Tab, and a letter held with Ctrl);
	 * Enter is not among them (keys_pressed's '\r', which a script presses too) */
	u16 edit_keys[BUST_EDIT_KEYS_MAX];
	int edit_key_count;
	bool console_key;   /* the key under Esc pressed this read (by its place, not its symbol): the debug console */
	/* The controllers' logical buttons now and at the previous frame, per pad; ctrl_polled: as last read from the pads
	 * (ctrl_held has a button tapped between two reads too). */
	u32 ctrl_held[4], ctrl_prev[4], ctrl_polled[4];
	/* The audio device: the mixer's stream, and the device opened for it apart (Android's low-latency one; 0: the stream's own) */
	void *audio;
	u32 audio_dev;
	/* The OpenGL context, when the window was opened with `open_gl`. */
	void *gl_context;
	/* The voices and the music, mixed in the device's callback; every
	 * other access takes the device's lock. */
	bust_mixer mix;
	/* How the framebuffer is scaled into the window, and whether to wait
	 * for the vertical blank. */
	int scale_mode;    /* the one in effect: user_scale_mode, or NEAREST on a flat screen */
	int user_scale_mode;
	bool flat;         /* a 2D screen (the menus): drawn at the base resolution and presented by whole texels, no filter */
	int vsync;
	/* LINEAR's sharp step: the frame by whole pixels into a target this many times its size, then the bilinear rest */
	void *sharp;
	int full_height;   /* the frame's height bust_platform_set_window set (INTEGER's unit): the 2D screens draw smaller */
	int sharp_w, sharp_h;
	/* The present's other streaming textures, used in turn with `texture` (BUST_PRESENT_TEXTURES, default 3): a frame's
	 * upload does not wait on the GPU still drawing the last one from the same texture. The renderer frees them. */
	/* bust_platform_present_sized's texture and its size (the flat layer's buffer, gfx.h) */
	void *sized;
	int sized_w, sized_h;
	void *ring[2];
	int ring_w[2], ring_h[2];
	int ring_next, ring_size;
	/* BUST_TIMING_LOG: the presents' upload (SDL_UpdateTexture), copy (the RenderCopy calls) and flip (SDL_RenderPresent,
	 * with any vsync wait), summed in microseconds since the last bust_platform_present_times */
	u64 t_upload, t_copy, t_flip;
	/* The picture's shape in the window: 0 fills it, else width / height
	 * (4/3 for the console's picture), with black bars for the rest. */
	float aspect;
	/* The render rate: the frames a second to draw, or zero for as many
	 * as the machine can. The game's own clock stays at 50 Hz. */
	int render_rate;
	double cb_music_pos;   /* the music's position after the last audio callback (-1: none), and when (SDL ticks, ns) */
	u64 cb_ns;
	double device_period;    /* two of the device's periods in seconds (bust_platform_output_latency), -1 not asked yet */
	double device_latency;   /* Android: the device's latency measured at the last callback (s), -1 not known */
	double last_latency;   /* Android: the last one measured on this stream (seconds; the log's) */
	int xruns;             /* Android: the stream's underruns so far, as AAudio counts them */
	int out_device;        /* Android: the output device the stream plays on (the callback's, under its lock) */
	int out_asked;         /* the device out_bluetooth was asked for */
	bool out_bluetooth;    /* the sound goes to a Bluetooth output */
	double bt_delay;       /* what the heard clock takes off there besides the measured latency (s) */
	/* Lock the draw rate to the game's own 50 Hz. */
	int lock_to_game_rate;
	bool frame_late;          /* bust_platform_wait_frame found the last frame's deadline already past: the machine, not the rate, paces the draws */
	bool blank_paced;         /* the passes wait on the screen's blanks elsewhere (a chip's driver: app/chip.c bust_chip_pace): bust_platform_wait_frame keeps no deadline */
	bool blank_slept;         /* and the pass before waited for one: the other threads had their time, and bust_platform_wait_frame gives none */
	/* The controllers. They are opened once, when the window opens, and
	 * the hot-plug events keep the list current: nothing polls. */
	bust_pads pads;
	/* The mouse, in framebuffer pixels (mouse_in false outside the picture): moved since the last frame, the buttons pressed
	 * since the last frame (BUST_MOUSE_*), the wheel's notches (positive away from the player). The picture's rectangle in
	 * the window's drawable pixels and the drawable / window ratio map the events. */
	int mouse_x, mouse_y;
	int mouse_out_x, mouse_out_y;   /* the same place in the output's drawable pixels (the screen layer's), the picture's bars included */
	bool mouse_in, mouse_moved;
	/* Mouse look (bust_platform_set_mouse_look): the pointer held by the window, hidden, its motion summed here since the last
	 * frame (window points) instead of moving the pointer */
	bool mouse_look;
	float look_dx, look_dy;
	/* After the window is made again (a renderer switch): its first motion events report where the pointer already was, not
	 * a move; mouse_moved waits until the pointer leaves the place it had (screen coordinates). */
	bool mouse_settle;
	float settle_x, settle_y;
	/* The window without the input focus: the pointer over it neither hovers nor clicks, and the click that brings the
	 * focus back is the window manager's, not the game's (its buttons, mouse_swallow, give no press, release or hold
	 * until they are up). */
	bool unfocused;
	u64 focus_at_us;        /* when the focus came back (bust_platform_ticks_us) */
	/* The pointer put aside (bust_platform_pointer_idle: a controller or the keys took over): hidden, no hover, until it
	 * travels BUST_POINTER_WAKE window points or clicks */
	bool pointer_idle;
	f32 idle_travel;
	u32 mouse_swallow;      /* the focusing click's buttons (BUST_MOUSE_*) */
	u32 mouse_pressed;
	u32 mouse_released;     /* the buttons released since the last frame: a touch's tap can go down and up inside one frame */
	bool back_pressed;      /* a back button or gesture (SDL's AC_BACK key), since the last frame */
	char dropped[1024];     /* a file or directory dropped on the window ("" none; the app clears it) */
	bool fullscreen_toggle; /* Alt+Enter was pressed (the app clears it). A key pressed with Ctrl, Alt or Super (GUI) held is a
	                         * shortcut's, never the game's: it sets no keys_pressed / keys_down bit (the modifier keys themselves do) */
	u32 mouse_held;         /* the buttons down now (BUST_MOUSE_*) */
	int mouse_wheel;
	int pic_x, pic_y, pic_w, pic_h;
	bool pic_top;          /* the picture at the output's top (below the safe margin), not its middle: an upright phone, the controller below */
	/* A fold's hinge or the gap between two screens, in drawable pixels (x, y, w, h; w and h 0: none): read at each present
	 * from Android's fold (bust_android_hinge) or $BUST_HINGE (a simulation on any screen). Across the output (a
	 * flip phone, a book-style one held wide half open, two screens one above the other) the picture fits above it and the
	 * controller has the part below; along it (a book held open) the picture fits the side before it. */
	int hinge[4];
	bool hinge_across;     /* the hinge runs across the output (the picture above it), else along it (the picture before it) */
	/* The window's safe area in drawable pixels (a display cutout's or the rounded corners' margins kept clear: SDL's
	 * SDL_GetWindowSafeArea), as the insets from each edge: left, top, right, bottom; read at each present */
	int safe[4];
	int drawable_w, drawable_h;   /* the window's size in pixels at the last present */
	int out_w, out_h;       /* the output's drawable pixels the picture is placed in (the window's; 0 before the first present) */
	float px_ratio_x, px_ratio_y;
	/* The touch screen's fingers (SDL's finger events; SDL also turns the first into the left mouse button), in framebuffer
	 * pixels: down now, gone down since the last frame (began), lifted since then (ended: still listed for that frame, so a
	 * tap inside one frame is seen). touch_began: a finger went down since the last frame; mouse_touch: the last mouse
	 * button event was a touch's; has_touch: a touch device exists (a desktop may report one it does not have, e.g.
	 * X11's virtual core touch); touch_first: touch is the device's main input (Android, iOS, the simulation), so the touch
	 * buttons show from the start under AUTO; elsewhere a first touch shows them. */
	struct { s64 id; int x, y; bool down, began, ended; } fingers[BUST_FINGERS_MAX];
	int finger_count;
	bool touch_began, mouse_touch, has_touch, touch_first;
	/* BUST_TOUCH_SIM=1 (or --touch-sim): the desktop plays a touch device. A touch screen is reported, the left mouse
	 * button is a finger (its press, drag and release; no hover), the other buttons, the wheel and the keyboard are
	 * ignored but Esc, which is the device's back button. Controllers work as on a device. */
	bool touch_sim;
	bool sim_left;          /* the simulation's left button: down (from its own events, so injected ones count too) */
} bust_platform;

/* --touch-sim: as BUST_TOUCH_SIM=1 (before the first event pump). */
void bust_platform_set_touch_sim(bool on);
/* The automation's finger (script/auto.h touch / lift): a left mouse button event at framebuffer pixel (fx, fy), pushed into
 * SDL's queue so the next event pump reads it as the hardware's (state 1 down, 2 up, 3 moved). */
void bust_platform_inject_mouse(bust_platform *p, int state, int fx, int fy);

#define BUST_MOUSE_LEFT 1u
#define BUST_MOUSE_RIGHT 2u
#define BUST_MOUSE_MIDDLE 4u

/* The system's open-file dialog (a desktop portal under Flatpak), before any window: TITLE on it, the files it offers
 * filtered by FILTER_NAME / FILTER_EXTS ("cue;bin;iso"). Waits for the choice; true with its path in OUT, false when
 * cancelled or when the system has no dialog. */
/* The system's on-screen keyboard for a name (capitals, no correction) shown (again, if the player hid it) or put away, on a
 * phone or a tablet; called on a change, not each frame. On the desktop the typed text is always on and this does nothing.
 * The text arrives in `text` as typed or pasted. */
void bust_platform_name_keyboard(bust_platform *p, bool on);
/* The same for the debug console's line: plain text, no capitals, no correction. */
void bust_platform_console_keyboard(bust_platform *p, bool on);
/* The same for a password: plain text the system hides as it is typed. */
void bust_platform_password_keyboard(bust_platform *p, bool on);
/* Whether the editing key `key` (BUST_EDIT_*, held with anything or nothing) was pressed since the last read. */
bool bust_platform_edit_key(bust_platform const *p, int key);
/* The system's clipboard: its text into out (cut at n - 1 bytes; "" when it holds none), and `text` put on it; false when
 * it cannot be. */
void bust_platform_clipboard_get(char *out, size_t n);
bool bust_platform_clipboard_set(char const *text);
/* Whether the system's on-screen keyboard is up (a phone's or a tablet's; false on a desktop). */
bool bust_platform_name_keyboard_shown(bust_platform const *p);
/* The system clipboard's text (malloc'd, the caller frees it), NULL when it holds none (a netplay address pasted). */
char *bust_platform_clipboard_text(void);
/* Netplay's phone as a controller (app/netplay.h): a virtual gamepad the controllers' list takes as any other (the next
 * player's, its menus, its rebind); set: the game's pad bits (BUST_PAD_*) the phone holds, as the positions they are on a
 * pad (cross the bottom, circle the right, square the left, triangle the top; SELECT the back button). False when the
 * system gives none. */
bool bust_platform_vpad_open(char const *name);
void bust_platform_vpad_set(u32 held);
void bust_platform_vpad_close(void);
/* The system's first preferred language as two lower-case letters ("en"); false when it tells none. */
bool bust_platform_system_language(char out[3]);
bool bust_platform_pick_file(char const *title, char const *filter_name, char const *filter_exts, char *out, size_t n);
/* A file handed over by the document portal (a Flatpak's file dialog or drop: /run/user/<uid>/doc/<id>/<name>, that file
 * alone) becomes its host path when the sandbox reads that path (a .cue's .bin beside it); any other path stays. */
void bust_platform_host_path(char *path, size_t n);

/* The largest side of a window the platform asks for, and a size brought inside it with its shape kept
 * (bust_window_size_fit: every window made goes through it). */
enum { BUST_WINDOW_SIDE_MAX = 16384 };
void bust_window_size_fit(int *w, int *h);
/* The opens: SDL, a window of twice the frame's size with its video (the software path's renderer and frame texture, a
 * GL context, or a Vulkan window: each makes its own window and no other), the audio and the controllers. */
bool bust_platform_open(bust_platform *p, char const *title, int w, int h);
void bust_platform_present(bust_platform *p, u32 const *pixels);
/* The same for pixels of another size than the frame's (w x h: the renderer's flat layer, gfx.h, already at the
 * output's resolution): shown over the picture's rectangle by whole pixels, no filter. */
void bust_platform_present_sized(bust_platform *p, u32 const *pixels, int w, int h);

/* The OpenGL path: opens the window with a 3.3 core context current on the
 * calling thread; `gl_getproc` loads the entry points for gfx_gl.h; and
 * `present_gl` scales the renderer's frame into the window and swaps. */
bool bust_platform_open_gl(bust_platform *p, char const *title, int w, int h);
void *bust_platform_gl_getproc(char const *name);
/* The same with no video of SDL's at all: a graphics chip's own driver draws and shows the frames (gfx/ff.h, the machine's chip).
 * `present_bare` does a present's other work (the events, the picture's place in the driver's output of ow x oh pixels:
 * pic_x to pic_h; SDL's window there has a size of its own, not the screen's) and leaves the showing to the driver. */
bool bust_platform_open_bare(bust_platform *p, char const *title, int w, int h);
void bust_platform_present_bare(bust_platform *p, int ow, int oh);
/* Rebuilds the window for the other renderer (an OpenGL 3.3 core context when `gl`, else an SDL renderer and a streaming
 * texture of the framebuffer's size) at the window's current size, keeping the audio and the controllers. The window
 * comes back windowed: bust_platform_set_window puts its kind back. False (and no window) when it cannot be made. */
bool bust_platform_reopen_video(bust_platform *p, char const *title, bool gl);
/* The ways a phone's window may be held (SDL_HINT_ORIENTATIONS): wide, or upright. Read when a window is made: the caller
 * makes it again for a change to show. BUST_ORIENTATIONS in the environment (a test's) names SDL's own list instead. */
void bust_platform_set_orientation(bool portrait);
/* A hinge spec ($BUST_HINGE: "x,y,w,h" in drawable pixels, or "across F[,T]" / "along F[,T]": a separator at a fraction F of
 * the height / width, T pixels thick) in an output of ow x oh, kept when it cuts the output in two (bust_hinge_take); false
 * and zeros otherwise. */
bool bust_hinge_parse(char const *spec, int ow, int oh, int out[4], bool *across);
/* A hinge rectangle kept when it cuts the output in two: across (nine tenths of its width at least, output above and
 * below) or along (of its height, output left and right). */
bool bust_hinge_take(int const h[4], int ow, int oh, int out[4], bool *across);
/* The picture of shape `aspect` fitted to the part before the hinge: above it (across, at the top below the safe margin)
 * or left of it (along, centred). */
void bust_hinge_fit(int const hinge[4], bool across, int ow, int oh, float aspect, int safe_top, int *x, int *y, int *w, int *h);
/* The window's pixels a point of the display (SDL_GetWindowDisplayScale: 2 on most iPhones, an Android's density); 0 unknown. */
float bust_platform_display_scale(bust_platform *p);
struct bust_gl;
void bust_platform_present_gl(bust_platform *p, struct bust_gl *gl);
/* The GPU OpenGL draws on (bust_platform_gl_gpu_pick, run once before the process's first OpenGL window or context: every
 * one the platform makes, and a test's own made with SDL after calling it). A GL window gets the system's default GPU,
 * which on a machine with two is often the integrated one; the pick asks the system's Vulkan loader which GPUs there are
 * without a window (bust_platform_vk_probe_open: vkGetInstanceProcAddr, NULL where there is no loader to open that way;
 * _close after) and, when there is more than one and the pick is discrete, names it to the GL driver
 * (bust_platform_gl_device: Mesa's device, a PCI address `pci-DDDD_BB_DD_F` or ids `VVVV:DDDD`, or NVIDIA's own driver's
 * render offload; under SDL's off-screen driver the matching EGL device, $SDL_HINT_EGL_DEVICE). What the environment
 * already says is kept; $BUST_GL_GPU=0 leaves the system's default. */
void bust_platform_gl_gpu_pick(void);
/* The icon of the windows (RGBA, rows top to bottom): set on `p`'s window when it has one (p may be NULL) and on every
 * window made after. Kept across the renderer's windows; where the system shows none (a phone), unused. */
void bust_platform_set_icon(bust_platform *p, u8 const *rgba, int w, int h);
/* For work on a thread beside the one that draws (an effect's programs linked ahead: app/shaders.c): a context of the
 * game's kind on a hidden window of its own. _open, on the main thread, makes it and leaves the game's own current there
 * (false where the system gives none: a phone, a driver with one context); the worker thread takes it with
 * _current(true) and lets it go with (false) before it ends; _close, on the main thread once that thread is joined,
 * destroys it. */
bool bust_platform_work_gl_open(bust_platform *p);
bool bust_platform_work_gl_current(bool on);
void bust_platform_work_gl_close(void);
#ifdef BUST_VULKAN
/* The Vulkan back end's window (gfx_vk.h): opened as for GL but a Vulkan window; the loader, the instance extensions the
 * window system needs and its surface on the back end's instance (a VkSurfaceKHR, NULL on failure); the present of a frame
 * into the window's swapchain at the picture's rectangle. */
struct bust_vk;
bool bust_platform_open_vulkan(bust_platform *p, char const *title, int w, int h);
/* The window made again as a Vulkan window (the renderer switch; as bust_platform_reopen_video for GL or software). */
bool bust_platform_reopen_vulkan(bust_platform *p, char const *title);
void *bust_platform_vk_getproc(void);
void *bust_platform_vk_probe_open(void);
void bust_platform_vk_probe_close(void);
bool bust_platform_gl_device(char const *mesa_device, bool nvidia_offload);
/* For work beside the game's window (the renderer benchmark, main.c): a second OpenGL context on a hidden window of its
 * own, made current (false where the system gives none), closed again with the game's own context made current; and the
 * Vulkan loader's vkGetInstanceProcAddr whatever the game's window is (NULL without a loader), given back with _close. */
bool bust_platform_side_gl_open(bust_platform *p);
void bust_platform_side_gl_close(bust_platform *p);
void *bust_platform_side_vk_open(void);
void bust_platform_side_vk_close(void);
char const *const *bust_platform_vk_extensions(unsigned *n);
void *bust_platform_vk_surface(bust_platform *p, void *instance);
void bust_platform_present_vk(bust_platform *p, struct bust_vk *vk);
/* What that present shows, the window's pixels (0xAARRGGBB, top row first; the caller frees them), drawn off the window
 * and read back: the frame, a shader effect's stages and the layers. NULL when it cannot be made. */
u32 *bust_platform_read_vk(bust_platform *p, struct bust_vk *vk, int *w, int *h);
#endif
bool bust_platform_quit(bust_platform const *p);
/* Stops (true) or resumes the audio device: every voice and the music hold where they are. */
void bust_platform_set_audio_paused(bust_platform *p, bool paused);
/* A millisecond clock and a sleep, for pacing a movie. */
u32 bust_platform_ticks(void);
/* The same clock in microseconds. */
u64 bust_platform_ticks_us(void);
/* A monotonic clock in microseconds (the timing log's busy and present times). */
u64 bust_platform_micros(void);
void bust_platform_delay(u32 ms);
/* Reads the input events without presenting a picture (a frame that shows nothing new). */
void bust_platform_poll_input(bust_platform *p);
/* Work done while the app is in the background and its loop is held (Android: SDL holds the engine's thread in its event
 * pump from the activity's pause to its resume): fn(user) about every 20 ms, on a thread of its own but never beside the
 * engine's code (a lock the engine's thread holds everywhere but in SDL's event pump). Nothing elsewhere: there the loop
 * itself goes on. Set once. */
void bust_platform_background_work(void (*fn)(void *user), void *user);
/* A network game kept running in the background (Android: a foreground service and its notification saying `text`), or no
 * longer (NULL). Nothing elsewhere. */
void bust_platform_keep_running(char const *text);
/* Whether an event that can change the picture is waiting, the queue left as it is (the next present reads it: a pass that
 * read the events and drew nothing lost them, since the input is read after each present). */
bool bust_platform_input_pending(bust_platform const *p);
/* The background freeze, every pass: the pads', sensors' and mouse's motion events dropped from the queue (nothing reads
 * them while frozen; the pads' state is read afresh on the return), so the wake-up events are never buried. */
void bust_platform_drop_motion(bust_platform const *p);
/* The frame clock starts over from now: no catch-up frames for a time the loop was frozen (the background freeze). */
void bust_platform_reset_clock(void);
/* When the screen's last blank came (bust_platform_micros; 0 none): a loop paced by the blanks (bust_platform.blank_paced)
 * tells it after each one it waited for, and bust_platform_wait_frame reads the game's clock there. */
void bust_platform_blank_at(u64 us);
void bust_platform_close(bust_platform *p);

/* Sets the framebuffer's size (the frames presented from now on), how the picture is fitted into the window, and the
 * window: its kind and, windowed or fullscreen, its size (a fullscreen size is the display mode switched to; a windowed one
 * larger than the usable desktop is shrunk to fit). */
/* The framebuffer's size alone (the present's texture), the window left as it is: the 2D screens' base-resolution frame. */
void bust_platform_set_frame_size(bust_platform *p, int fb_w, int fb_h);
/* The presents' summed upload, copy and flip times (microseconds) since the last call, then zeroed. */
void bust_platform_present_times(bust_platform *p, u64 out[3]);
void bust_platform_set_window(bust_platform *p, int fb_w, int fb_h, bust_fit_mode fit, bust_window_kind kind,
	int win_w, int win_h);
/* The display's modes (width, height, refresh rate; duplicates dropped; at most max) and the desktop's size; the count, 0
 * without a display. */
int bust_platform_display_modes(bust_platform *p, int (*out)[3], int max, int *desktop_w, int *desktop_h);
/* Where the picture goes (app/settings.h bust_output): DESKTOP, or on a mobile device the device's screen (DEVICE), or
 * PRESENTATION when the window is on another display than the first. */
int bust_platform_output(bust_platform const *p);
/* DISPLAY OUT (Android): the external display's modes (width, height, refresh rate; at most max), 0 without one that takes a
 * presentation. */
enum { BUST_EXTERNAL_MODES_MAX = 32 };
int bust_platform_external_modes(bust_platform const *p, int (*out)[3], int max);
/* EXTEND on (the game at w x h on the external display, the mode of that size or the display's own) or off. */
void bust_platform_set_extend(bust_platform *p, bool on, int w, int h);
/* EXTEND is on and its surface is there (its size in w / h): the frames go to the external display. */
bool bust_platform_extended(bust_platform const *p, int *w, int *h);
/* The touch buttons' rectangles in the window's pixels (left, top, right, bottom; at most 8): Android's edge swipes (back,
 * home) leave them to the game. Sent only when they change; nothing elsewhere. */
void bust_platform_set_gesture_exclusion(bust_platform const *p, int const (*rects)[4], int n);
/* Importing the game data (Android): the system's document picker for the player's file (false where there is none); its
 * answer once (a descriptor the caller owns, -1 when cancelled, and the file's name); where the pack goes and a work
 * directory; the app started again (to read the new pack). */
bool bust_platform_pick_game_data(bust_platform const *p);
bool bust_platform_take_picked(bust_platform const *p, int *fd, char *name, size_t name_size);
bool bust_platform_import_paths(bust_platform const *p, char *dest, size_t dest_size, char *work, size_t work_size);
/* The app started again; false where the system starts no program (iOS): the caller closes the game instead. */
bool bust_platform_restart(bust_platform const *p);
/* A login asked in a dialog of the system's own whose fields its password managers fill (Android's autofill): whether
 * the system has one; the dialog opened with its texts (the title, the fields' names, the buttons', the name to start
 * with); its answer, once. */
bool bust_platform_has_login_dialog(bust_platform const *p);
void bust_platform_login_dialog(bust_platform const *p, char const *title, char const *user_label, char const *password_label, char const *send, char const *cancel,
	char const *user);
bool bust_platform_take_login(bust_platform const *p, char user[64], char password[128]);
/* The folder of packs the player keeps (app/packs.h): the system's folder picker opened (a desktop's dialog, Android's
 * document tree; BUST_PICK_FOLDER=<path>[:<path>...] answers for a desktop's without a dialog, a path a call); whether one was just chosen
 * (bust_platform_take_folder), then its path on a desktop, once (bust_platform_picked_folder; false on Android, which
 * keeps the tree itself: its name as shown is bust_platform_packs_folder's, false when none is chosen);
 * Android's forgotten. */
void bust_platform_pick_folder(bust_platform const *p);
void bust_platform_forget_folder(bust_platform const *p);
bool bust_platform_packs_folder(bust_platform const *p, char *name, size_t n);
bool bust_platform_take_folder(bust_platform const *p);
bool bust_platform_picked_folder(bust_platform const *p, char *path, size_t n);
/* The device's own screen in tenths of a millimetre (Android, from its density); false when unknown. */
bool bust_platform_screen_size(bust_platform const *p, int *w_tenths_mm, int *h_tenths_mm);
/* The finished GL frame on the external display, fitted; false when there is none (the caller presents it on the phone). */
bool bust_platform_present_gl_external(bust_platform *p, struct bust_gl *gl);
/* A phone or tablet build: 0 none (a desktop), 1 Android, 2 iOS (app/settings.h BUST_OS_*). One window, the system's
 * own way out (Home). */
int bust_platform_mobile(void);
/* A device with no disc window (app/disc_setup.h) and no dialogs to pick a disc in: a phone, a PSP. The packs' folders
 * are looked through at the start instead (app/packs.h). */
bool bust_platform_packs_only(void);
/* Sends the app behind the others, as a root activity's Back does on Android (it keeps running and comes back where it
 * was); nothing elsewhere. */
void bust_platform_send_to_back(bust_platform const *p);

/* The heard music (.claude/docs/engine/ARCHITECTURE.md "The heard clock"): the playing song's position as it reaches the speaker
 * now, in seconds (false without music or a device); the estimated latencies past the mixer (the samples SDL and the
 * device still hold), of a picture (drawn to shown) and of a press (made to read), in seconds. */
bool bust_platform_music_heard(bust_platform *p, double *seconds);
/* Whether the sound goes to a Bluetooth output now; whether this system can tell (Android alone: elsewhere the first is
 * false, but for BUST_BLUETOOTH=1). The second gives the SOUND page its BLUETOOTH section. */
bool bust_platform_bluetooth(bust_platform const *p);
bool bust_platform_tells_bluetooth(void);
/* SOUND DELAY: taken off the heard time (bust_platform_music_heard) while the output is a Bluetooth one. */
void bust_platform_set_bluetooth_delay(bust_platform *p, int ms);
double bust_platform_output_latency(bust_platform *p);
/* How long after it is mixed a sound is heard: the output latency and, on a Bluetooth output, SOUND DELAY (seconds). */
double bust_platform_sound_lag(bust_platform *p);
double bust_platform_video_latency(bust_platform const *p);
double bust_platform_input_latency(bust_platform const *p);

/* Queues a PCM buffer for playback. The buffer is copied. */
/* A voice with its own left and right levels (0..128) and an optional loop (`loop_start` >= 0): the crowd
 * ambience on slots 0x15 / 0x16 (hard left / hard right). A clip on the same slot is cut first. */
void bust_platform_play_voice(bust_platform *p, int slot, s16 const *pcm, u32 frames, u32 rate,
	s32 loop_start, int vol_l, int vol_r);
/* The same voice on a mono clip as the disc stores it: `size` bytes of SPU-ADPCM blocks holding `frames` samples, copied
 * and decoded by the mixer as they play (app/mixer.h bust_mixer_play_vag), so starting the clip decodes nothing. */
void bust_platform_play_vag(bust_platform *p, int slot, u8 const *vag, u32 size, u32 frames, u32 rate,
	s32 loop_start, int vol_l, int vol_r);
/* Sets the levels of the voice playing on `slot` (fn_800353b0). */
void bust_platform_set_slot_volume(bust_platform *p, int slot, int vol_l, int vol_r);
/* Cuts the voice on `slot`. */
void bust_platform_stop_slot(bust_platform *p, int slot);
/* Whether a voice still plays on `slot`. */
bool bust_platform_slot_playing(bust_platform *p, int slot);
/* The mixer's hold under a prompt (BUST_MIXER_HOLD_*, app/mixer.h): DUCK to `duck` percent, FREEZE, or NONE. */
void bust_platform_set_audio_hold(bust_platform *p, int hold, int duck);
/* Stops every sound voice (the movie's slot excepted). */
void bust_platform_stop_voices(bust_platform *p);

void bust_platform_play(bust_platform *p, s16 const *pcm, u32 frames, u32 rate,
	int volume);

/* A stereo buffer (interleaved left / right, `frames` frames), copied, on `slot`
 * (BUST_MIXER_SLOT_MOVIE for a movie's sound, cut by stop_slot when the movie stops). */
void bust_platform_play_stereo(bust_platform *p, int slot, s16 const *pcm, u32 frames, u32 rate,
	int volume);
/* A stream of stereo frames at `rate` on `slot`, read by the audio thread as it plays (app/mixer.h
 * bust_mixer_play_stream): a movie's sound, of which nothing is decoded ahead. `read` and `user` must stay good until
 * the slot is stopped (bust_platform_stop_slot returns with no call of `read` in flight). */
void bust_platform_play_stream(bust_platform *p, int slot, bust_mixer_stream_fn read, void *user, u32 rate, int volume);

/* The same on a voice slot: a clip already playing on `slot` is cut first (the
 * original's sfx_play_slot, e.g. slot 0x17, the announcer). */
void bust_platform_play_slot(bust_platform *p, int slot, s16 const *pcm, u32 frames, u32 rate,
	int volume);

/* Gives the platform the music player it mixes into the callback. The
 * platform does not own it. */
void bust_platform_set_music(bust_platform *p, struct bust_music *music);

/* Sets the music's volume, 0..128. */
void bust_platform_set_music_volume(bust_platform *p, int volume);
/* The music's speed, a share of its own (1: as it is; netplay keeps two devices' songs in step with it: game/netpace.h). */
void bust_platform_set_music_speed(bust_platform *p, double speed);
/* The SOUND page's MUSIC and SFX volumes (0..100) over every song and sound but the movies'. */
void bust_platform_set_gains(bust_platform *p, int music, int sfx);
/* Silences the whole output, the movies' sound included (MUTE IN BACKGROUND); the voices and the song still advance. */
void bust_platform_set_hush(bust_platform *p, bool hush);
/* STEREO / MONO output (the option SOUND page's second row). */
void bust_platform_set_mono(bust_platform *p, bool mono);

/* The render rates the player can choose. Zero means "as fast as the
 * machine can", which is what a high-refresh display wants. */
enum { BUST_RENDER_UNLIMITED = 0 };

/* Sets the render rate: the number of frames a second to draw, or zero for
 * as many as possible. The game's own clock stays at BUST_FRAME_RATE. */
void bust_platform_set_render_rate(bust_platform *p, int rate);

/* Locks the *render* rate to the game's own 50 Hz.
 *
 * With the lock on, a frame is drawn only when the game clock says one has
 * passed, so a timing fault shows up as a timing fault and not as
 * something else. The lock is what the debug build uses. */
void bust_platform_lock_to_game_rate(bust_platform *p, int on);

/* The render rate in use. */
int bust_platform_render_rate(bust_platform const *p);

/* Waits until the next frame's time. Returns the number of *game* frames
 * that passed, which is 1 on a normal frame and more when the process fell
 * behind.
 *
 * At the original's 50 Hz, one render frame is one game frame. At a higher
 * render rate, several render frames pass for one game frame, and the
 * return value says how many game frames to advance - so the battle's beat
 * clock keeps the original's timing whatever the display does. */
int bust_platform_wait_frame(bust_platform *p);
/* The part of a game frame (0..1) that had passed beyond the whole frames bust_platform_wait_frame last returned: where
 * the draw sits between the last game frame and the next, for drawing motion between them. */
f32 bust_platform_game_fraction(void);

/* How the framebuffer is scaled into the window. The original's own look
 * is the soft one a television gave it; on a PC each mode is a choice. */
typedef enum {
	BUST_SCALE_NEAREST = 0,  /* hard pixels */
	BUST_SCALE_LINEAR        /* a bilinear stretch */
} bust_scale_mode;

/* Sets the scaling mode, and the vertical blank wait. */
void bust_platform_set_scale_mode(bust_platform *p, int mode);
/* A 2D screen is up (the title, the menus, the selects): its frame is presented with no filter (NEAREST) whatever the scaling
 * mode, which comes back with the 3D frame. */
void bust_platform_set_flat(bust_platform *p, bool flat);
/* Fits the picture to `aspect` (width / height), or fills the window for 0. */
void bust_platform_set_aspect(bust_platform *p, float aspect);
void bust_platform_set_vsync(bust_platform *p, int on);
/* Shows or hides the system's mouse cursor over the window (a change only when it differs). */
void bust_platform_show_cursor(bust_platform const *p, bool on);
/* Mouse look on or off: the window takes the pointer (SDL's relative mode, the cursor hidden) and its motion goes to
 * look_dx / look_dy, or gives it back. A change only when it differs. */
void bust_platform_set_mouse_look(bust_platform *p, bool on);
/* A controller or the keys took over: the pointer is hidden and hovers nothing until it moves on purpose (the travel
 * below, in window points, a few points of a resting hand's drift are not one) or clicks. */
#define BUST_POINTER_WAKE 32.0f
void bust_platform_pointer_idle(bust_platform *p);

/* ── Controllers ──────────────────────────────────────────────────────────── */

/* Opens the controllers that are already connected. Returns how many. The
 * game plays without one. */
int bust_platform_open_controllers(bust_platform *p);

/* Closes the controllers. */
void bust_platform_close_controllers(bust_platform *p);

/* The buttons pressed on the controllers since the last frame (held now, not
 * at the previous frame), as a mask of the BUST_PAD_* bits, over every pad. */
u32 bust_platform_controller_buttons(bust_platform const *p);

/* The same for controller `index` alone (the second player's pad in a versus round). */
u32 bust_platform_controller_buttons_of(bust_platform const *p, int index);

/* The buttons held now, over every pad / on controller `index` alone. */
u32 bust_platform_controller_held(bust_platform const *p);
u32 bust_platform_controller_held_of(bust_platform const *p, int index);

/* The number of connected controllers. */
int bust_platform_controller_count(bust_platform const *p);
/* Whether a keyboard is connected (SDL_HasKeyboard). */
bool bust_platform_has_keyboard(void);

/* The name of the first controller, or NULL if there is none. */
char const *bust_platform_controller_name(bust_platform const *p);

#endif
