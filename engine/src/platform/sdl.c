#ifdef BUST_VULKAN   /* first: Vulkan's own handle types, before any SDL header declares its stand-ins */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <SDL3/SDL_vulkan.h>
#endif
#include "sdl.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#if defined(__unix__) || defined(__APPLE__)
#include <time.h>
#endif
#if defined(__linux__) && !defined(__ANDROID__)
#include <sys/xattr.h>
#include <unistd.h>
#endif

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

#include <SDL3/SDL.h>

#include "../app/settings.h"
#include "../format/music.h"
#include "../gfx/gfx_gl.h"
#ifdef BUST_VULKAN
#include "../gfx/gfx_vk.h"
#endif
#include "../util/pace.h"
#include "debugd.h"
#include "pad.h"
#if BUST_MACHINE_NO_VIDEO
#include "sdl_no_video.h"
#endif
#ifdef __ANDROID__
#include <android/log.h>

#include "android.h"
#include "../net/bt.h"
#endif

_Static_assert(sizeof ((bust_platform *)0)->keys_pressed == BUST_KEY_BYTES, "the key sets hold every key code, the mouse's too");

/* A machine of one window, the whole screen (util/machine.h): every window is made fullscreen and the window settings are
 * not applied */
#if !BUST_MACHINE_ONE_WINDOW
#define BUST_SDL_WINDOW_EXTRA 0
#elif defined(__APPLE__) && TARGET_OS_IPHONE
/* the screen's pixels, not its points: a Retina drawable (picture_rect's px_ratio maps the points the events give) */
#define BUST_SDL_WINDOW_EXTRA (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIGH_PIXEL_DENSITY)
#else
#define BUST_SDL_WINDOW_EXTRA SDL_WINDOW_FULLSCREEN
#endif
/* Where the platform's event pump sleeps and brings nothing the pads' state does not (a scheduler's turn at its end,
 * about a fifth of a millisecond), the machine gives BUST_PUMP_EVERY (util/machine.h): a read of the events updates the
 * pads and takes the queue without the pump, which runs once in that many reads (it frees what SDL's calls left for it).
 * 1: the pump at every read. */
/* A keyboard on the screen (BUST_MACHINE_SCREEN_KEYBOARD), shown when a field asks for it: a phone's; a machine whose text
 * input is the system's own dialog, which holds the program until it closes. Elsewhere the keys type from the start. */

/* ── Audio ─────────────────────────────────────────────────────────────────── */

/* A pad's state is read from SDL after an event of a pad or a joystick (a button, an axis, one plugged, mapped): SDL
 * changes a pad's state as it queues the event, and reading it is a query a button. Set where such events are dropped
 * unread, and at the start. */
static bool g_pads_stale = true;

/* The audio stream's lock (the callback's state). */
static void audio_lock(bust_platform *p);
static void audio_unlock(bust_platform *p);

/* The mix callback: the stream asks for `need` bytes more; the stream's lock is held while it runs. */
static void audio_callback(void *const user, SDL_AudioStream *const stream, int need, int const total)
{
	(void)total;
	bust_platform *const p = (bust_platform *)user;
	s16 buf[1024 * 2];
	while (need > 0) {
		u32 frames = (u32)need / (2 * sizeof(s16));
		if (frames == 0) {
			frames = 1;
		}
		if (frames > 1024) {
			frames = 1024;
		}
		bust_mixer_mix(&p->mix, buf, frames);
		SDL_PutAudioStreamData(stream, buf, (int)(frames * 2 * sizeof(s16)));
		need -= (int)(frames * 2 * sizeof(s16));
	}
	/* the music's position as written, and when (bust_platform_music_heard); the stream's lock is held */
	p->cb_music_pos = p->mix.music ? bust_music_position(p->mix.music) : -1.0;
	p->cb_ns = SDL_GetTicksNS();
#ifdef __ANDROID__
	/* the device's latency measured (AAudio's timestamp), here on the thread SDL closes the stream on */
	double dl;
	p->device_latency = bust_android_output_latency(&dl) ? dl : -1.0;
	if (p->device_latency >= 0.0) {
		p->last_latency = p->device_latency;
	}
	p->xruns = bust_android_output_xruns();
	p->out_device = bust_android_output_device();
#endif
}

/* The audio device: about 1024 frames a callback (desktops).
 * Android: the device at its own rate and burst (BustActivity.audioNative: AudioManager's output sample rate and frames
 * per buffer), the low-latency mode with an audio session of its own (SDL's AAudio backend patched by ports/android/build.sh):
 * a session keeps AAudio off MMAP, so the stream is the mixer's fast track, which a screen recording captures; an MMAP
 * stream goes past the mixer (silent in a recording, taken back when one ends). The mixer's 44.1 kHz stream is bound to
 * the device and converted by SDL. Measured on an Android test handheld: 28.4 ms of track latency against 111 ms for the mixer's
 * normal track. Without the device's numbers, the normal track as on a desktop. */
static void open_audio(bust_platform *const p)
{
	SDL_AudioSpec const want = { SDL_AUDIO_S16, 2, BUST_AUDIO_RATE };
	SDL_AudioStream *st = NULL;
#if SDL_PLATFORM_ANDROID
	SDL_SetHintWithPriority(SDL_HINT_AUDIO_DEVICE_STREAM_ROLE, "Game", SDL_HINT_DEFAULT);
	int rate = 0, burst = 0;
	if (bust_android_audio_native(&rate, &burst) && rate >= 8000 && burst >= 32 && burst <= 4096) {
		char frames[16];
		snprintf(frames, sizeof frames, "%d", burst);
		SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, frames);
		SDL_SetHintWithPriority(SDL_HINT_ANDROID_LOW_LATENCY_AUDIO, "1", SDL_HINT_DEFAULT);
		SDL_AudioSpec const dspec = { SDL_AUDIO_S16, 2, rate };
		SDL_AudioDeviceID const dev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &dspec);
		st = dev ? SDL_CreateAudioStream(&want, NULL) : NULL;
		if (st && (!SDL_SetAudioStreamGetCallback(st, audio_callback, p) || !SDL_BindAudioStream(dev, st))) {
			SDL_DestroyAudioStream(st); st = NULL;
		}
		if (st) {
			p->audio_dev = dev;
		} else if (dev) {
			SDL_CloseAudioDevice(dev);
		}
		bust_log("audio: %s, device %d Hz, %d frames a callback", st ? "low latency" : "the low-latency device did not open", rate, burst);
	}
	if (!st) {
		SDL_SetHintWithPriority(SDL_HINT_ANDROID_LOW_LATENCY_AUDIO, "0", SDL_HINT_DEFAULT);
	}
#endif
	if (!st) {
		SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "1024");
		st = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &want, audio_callback, p);
	}
	p->device_period = -1.0;
	if (st) {
		p->audio = st;
		SDL_ResumeAudioStreamDevice(st);
	}
}

/* The stream and the device opened for it. */
static void close_audio(bust_platform *const p)
{
#if SDL_PLATFORM_ANDROID
	if (p->audio) {
		SDL_LockAudioStream((SDL_AudioStream *)p->audio);   /* the callback's numbers */
		double const latency = p->last_latency;
		int const xruns = p->xruns;
		p->last_latency = 0.0;
		SDL_UnlockAudioStream((SDL_AudioStream *)p->audio);
		bust_log("audio: closing, output latency last measured %.0f ms, %d underruns", latency * 1000.0, xruns);
	}
#endif
	if (p->audio) {
		SDL_DestroyAudioStream((SDL_AudioStream *)p->audio);
	}
	if (p->audio_dev) {
		SDL_CloseAudioDevice((SDL_AudioDeviceID)p->audio_dev);
	}
	p->audio = NULL;
	p->audio_dev = 0;
}

#if SDL_PLATFORM_ANDROID
/* SDL sends the app's lifecycle events to event watches only, never to the queue */
static SDL_AtomicInt g_foreground_return;

/* The background work (bust_platform_background_work): its thread waits on g_bg_wake while the app is in front, and in the
 * background runs the work whenever it holds g_gate, which the engine's thread holds but in SDL's event pump (where SDL
 * holds it from the pause to the resume; it runs a frame or so after the pause before it stops there, the work waiting). */
static SDL_Mutex *g_gate;
static SDL_Semaphore *g_bg_wake;
static SDL_AtomicInt g_in_background;
static void (*g_bg_fn)(void *);
static void *g_bg_user;

static bool lifecycle_watch(void *const user, SDL_Event *const ev)
{
	(void)user;
	if (ev->type == SDL_EVENT_DID_ENTER_FOREGROUND) {
		SDL_SetAtomicInt(&g_foreground_return, 1);
	}
	if (ev->type == SDL_EVENT_DID_ENTER_BACKGROUND && g_bg_wake) {
		SDL_SetAtomicInt(&g_in_background, 1);
		SDL_SignalSemaphore(g_bg_wake);
	} else if (ev->type == SDL_EVENT_WILL_ENTER_FOREGROUND || ev->type == SDL_EVENT_DID_ENTER_FOREGROUND) {
		SDL_SetAtomicInt(&g_in_background, 0);
	}
	return true;
}

static int SDLCALL background_thread(void *const user)
{
	(void)user;
	for (;;) {
		SDL_WaitSemaphore(g_bg_wake);
		__android_log_print(ANDROID_LOG_INFO, "bust", "background: the work's thread woke");
		u32 runs = 0;
		u64 told = SDL_GetTicksNS();
		while (SDL_GetAtomicInt(&g_in_background)) {
			SDL_LockMutex(g_gate);
			if (SDL_GetAtomicInt(&g_in_background)) {
				g_bg_fn(g_bg_user);
				runs++;
			}
			SDL_UnlockMutex(g_gate);
			if (SDL_GetTicksNS() - told > SDL_NS_PER_SECOND * 5) {
				told = SDL_GetTicksNS();
				__android_log_print(ANDROID_LOG_INFO, "bust", "background: the work ran %u times", (unsigned)runs);
			}
			SDL_Delay(20);
		}
		__android_log_print(ANDROID_LOG_INFO, "bust", "background: in front again after %u runs of the work", (unsigned)runs);
	}
	return 0;
}

void bust_platform_background_work(void (*const fn)(void *), void *const user)
{
	if (g_gate || !fn) {
		return;
	}
	g_bg_wake = SDL_CreateSemaphore(0);
	g_gate = g_bg_wake ? SDL_CreateMutex() : NULL;
	if (!g_gate) {
		return;
	}
	g_bg_fn = fn;
	g_bg_user = user;
	SDL_LockMutex(g_gate);   /* the engine's thread: held but in the event pump */
	SDL_Thread *const t = SDL_CreateThread(background_thread, "bust_background", NULL);
	if (t) {
		SDL_DetachThread(t);
	}
}

void bust_platform_keep_running(char const *const text) { bust_android_keep_running(text); }

static void gate_open(void)
{
	if (g_gate) {
		SDL_UnlockMutex(g_gate);
	}
}

static void gate_close(void)
{
	if (g_gate) {
		SDL_LockMutex(g_gate);
	}
}
#else
void bust_platform_background_work(void (*const fn)(void *), void *const user) { (void)fn; (void)user; }
void bust_platform_keep_running(char const *const text) { (void)text; }
static void gate_open(void) {}
static void gate_close(void) {}
#endif

/* The windows' icon (bust_platform_set_icon), given to every window made after it is set: its pixels, kept by the
 * engine. A surface is made for each window and freed at once (SDL_SetWindowIcon keeps its own copy): an SDL surface
 * does not outlive SDL_Quit (bust_platform_close), which frees the pixel formats it points to, and the boot opens and
 * closes a window before the game's (boot_scripts' progress window). */
static u8 *g_icon_rgba;
static int g_icon_w, g_icon_h;

static void apply_icon(SDL_Window *const win)
{
	if (!win || !g_icon_rgba) {
		return;
	}
	SDL_Surface *const icon = SDL_CreateSurface(g_icon_w, g_icon_h, SDL_PIXELFORMAT_RGBA32);
	if (!icon) {
		return;
	}
	for (int y = 0; y < g_icon_h; y++) {
		memcpy((u8 *)icon->pixels + (size_t)y * (size_t)icon->pitch, g_icon_rgba + (size_t)y * (size_t)g_icon_w * 4, (size_t)g_icon_w * 4);
	}
	SDL_SetWindowIcon(win, icon);
	SDL_DestroySurface(icon);
}

void bust_platform_set_icon(bust_platform *const p, u8 const *const rgba, int w, int h)
{
	if (!rgba || w <= 0 || h <= 0) {
		return;
	}
	u8 *const px = malloc((size_t)w * (size_t)h * 4);
	if (!px) {
		return;
	}
	memcpy(px, rgba, (size_t)w * (size_t)h * 4);
	free(g_icon_rgba);
	g_icon_rgba = px;
	g_icon_w = w;
	g_icon_h = h;
	if (p && p->window) {
		apply_icon(p->window);
	}
}

/* A window of w x h (flags beyond the defaults), centred. A size past BUST_WINDOW_SIDE_MAX a side keeps its shape and
 * fits: no display is that large, and a surface beyond the graphics drivers' largest framebuffer is not refused by all
 * of them (Mesa's GL faults binding a context to one). */
static SDL_JoystickID vpad_id;
static SDL_Joystick *vpad;

bool bust_platform_vpad_open(char const *const name)
{
	if (vpad) {
		return true;
	}
	SDL_VirtualJoystickDesc d;
	SDL_INIT_INTERFACE(&d);
	d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
	d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;   /* every standard button, in order: joystick button i is gamepad button i */
	d.button_mask = (Uint32)((1ull << SDL_GAMEPAD_BUTTON_COUNT) - 1);
	d.name = name;
	vpad_id = SDL_AttachVirtualJoystick(&d);
	vpad = vpad_id ? SDL_OpenJoystick(vpad_id) : NULL;
	if (!vpad && vpad_id) {
		SDL_DetachVirtualJoystick(vpad_id);
		vpad_id = 0;
	}
	return vpad != NULL;
}

void bust_platform_vpad_set(u32 const held)
{
	static struct { u32 bit; int button; } const map[] = {
		{ BUST_PAD_CROSS, SDL_GAMEPAD_BUTTON_SOUTH }, { BUST_PAD_CIRCLE, SDL_GAMEPAD_BUTTON_EAST },
		{ BUST_PAD_SQUARE, SDL_GAMEPAD_BUTTON_WEST }, { BUST_PAD_TRIANGLE, SDL_GAMEPAD_BUTTON_NORTH },
		{ BUST_PAD_START, SDL_GAMEPAD_BUTTON_START }, { BUST_PAD_SELECT, SDL_GAMEPAD_BUTTON_BACK },
		{ BUST_PAD_UP, SDL_GAMEPAD_BUTTON_DPAD_UP }, { BUST_PAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN },
		{ BUST_PAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_LEFT }, { BUST_PAD_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT },
	};
	if (!vpad) {
		return;
	}
	for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
		SDL_SetJoystickVirtualButton(vpad, map[i].button, (held & map[i].bit) != 0);
	}
}

void bust_platform_vpad_close(void)
{
	if (vpad) {
		SDL_CloseJoystick(vpad);
		vpad = NULL;
	}
	if (vpad_id) {
		SDL_DetachVirtualJoystick(vpad_id);
		vpad_id = 0;
	}
}

char *bust_platform_clipboard_text(void)
{
	if (!SDL_HasClipboardText()) {
		return NULL;
	}
	char *const t = SDL_GetClipboardText();
	if (!t) {
		return NULL;
	}
	size_t const n = strlen(t);
	char *const copy = malloc(n + 1);
	if (copy) {
		memcpy(copy, t, n + 1);
	}
	SDL_free(t);
	return copy;
}

/* `kind`: 0 plain text, 1 a name (capitals), 2 a password (hidden as typed, where the system does that). */
static void text_keyboard(bust_platform *const p, bool const on, int const kind)
{
#if BUST_MACHINE_SCREEN_KEYBOARD
	SDL_Window *const win = p ? (SDL_Window *)p->window : NULL;
	if (!win) {
		return;
	}
	if (on) {   /* again after the player hid it */
		SDL_PropertiesID const pr = SDL_CreateProperties();
		SDL_SetNumberProperty(pr, SDL_PROP_TEXTINPUT_TYPE_NUMBER,
			kind == 1 ? SDL_TEXTINPUT_TYPE_TEXT_NAME : kind == 2 ? SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_HIDDEN : SDL_TEXTINPUT_TYPE_TEXT);
		SDL_SetNumberProperty(pr, SDL_PROP_TEXTINPUT_CAPITALIZATION_NUMBER, kind == 1 ? SDL_CAPITALIZE_LETTERS : SDL_CAPITALIZE_NONE);
		SDL_SetBooleanProperty(pr, SDL_PROP_TEXTINPUT_AUTOCORRECT_BOOLEAN, false);
		SDL_SetBooleanProperty(pr, SDL_PROP_TEXTINPUT_MULTILINE_BOOLEAN, false);
		SDL_StartTextInputWithProperties(win, pr);
		SDL_DestroyProperties(pr);
	} else if (SDL_TextInputActive(win)) {
		SDL_StopTextInput(win);
	}
#else
	(void)p;
	(void)on;
	(void)kind;
#endif
}

void bust_platform_name_keyboard(bust_platform *const p, bool const on) { text_keyboard(p, on, 1); }
void bust_platform_console_keyboard(bust_platform *const p, bool const on) { text_keyboard(p, on, 0); }
void bust_platform_password_keyboard(bust_platform *const p, bool const on) { text_keyboard(p, on, 2); }

bool bust_platform_name_keyboard_shown(bust_platform const *const p)
{
#if BUST_MACHINE_PHONE
	SDL_Window *const win = p ? (SDL_Window *)p->window : NULL;
	return win && SDL_ScreenKeyboardShown(win);
#else
	(void)p;
	return false;
#endif
}

static SDL_Window *make_window(char const *const title, int w, int h, SDL_WindowFlags const flags)
{
	bust_window_size_fit(&w, &h);
	SDL_PropertiesID const pr = SDL_CreateProperties();
	SDL_SetStringProperty(pr, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title);
	SDL_SetNumberProperty(pr, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED);
	SDL_SetNumberProperty(pr, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED);
	SDL_SetNumberProperty(pr, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, w);
	SDL_SetNumberProperty(pr, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, h);
	SDL_SetNumberProperty(pr, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, (Sint64)(flags | BUST_SDL_WINDOW_EXTRA));
	SDL_Window *const win = SDL_CreateWindowWithProperties(pr);
	SDL_DestroyProperties(pr);
	apply_icon(win);
#if !BUST_MACHINE_SCREEN_KEYBOARD
	if (win) {
		SDL_StartTextInput(win);   /* typed text (the console, the slot names); SDL2 had it on by default on the desktop */
	}
#endif
	return win;
}

/* A streaming texture for frames of w x h, scaled as `mode` (SDL3's textures are bilinear by default). */
static SDL_Texture *frame_texture(SDL_Renderer *r, int const w, int h, int const mode)
{
	SDL_Texture *t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
	if (t) {
		SDL_SetTextureScaleMode(t, mode == BUST_SCALE_LINEAR ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
	}
	return t;
}

/* The window's renderer: the accelerated one SDL picks, else software. */
static SDL_Renderer *make_renderer(SDL_Window *const w)
{
	SDL_Renderer *r = SDL_CreateRenderer(w, NULL);
	if (!r) {
		r = SDL_CreateRenderer(w, SDL_SOFTWARE_RENDERER);
	}
	return r;
}

static void log_pad(bust_pad const *pad, int slot);

/* Steam's overlay reads the keyboard and mouse only through Xlib's event calls (gameoverlayrenderer.so hooks
 * XCheckIfEvent, XPending, XNextEvent ... and dlsym, besides glXSwapBuffers and the Vulkan swapchain); it has no Wayland
 * input hooks. SDL 3.4 picks Wayland first on a compositor with fifo-v1, so under the overlay Shift+Tab never reached it
 * and, with it open, keys and clicks still went to the game. With the overlay preloaded the window goes through X11
 * (XWayland on a Wayland desktop), Wayland as the fallback; an SDL_VIDEO_DRIVER in the environment wins. */
static void video_driver_hint(void)
{
#if defined(__linux__) && !defined(__ANDROID__)
	char const *const pre = getenv("LD_PRELOAD");
	if (pre && strstr(pre, "gameoverlayrenderer")) {
		SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11,wayland", SDL_HINT_DEFAULT);
	}
#endif
}

typedef struct { int done; char *out; size_t n; } pick_state;

static void SDLCALL pick_done(void *const ud, char const *const *files, int filter)
{
	(void)filter;
	pick_state *s = ud;
	if (files && files[0]) {
		snprintf(s->out, s->n, "%s", files[0]); s->done = 1;
	} else {
		s->done = -1;   /* cancelled (files[0] NULL) or failed (files NULL) */
	}
}

void bust_platform_host_path(char *const path, size_t const n)
{
#if defined(__linux__) && !defined(__ANDROID__)
	if (!path || strncmp(path, "/run/", 5) || !strstr(path, "/doc/")) {
		return;
	}
	char host[1024];
	ssize_t const k = getxattr(path, "user.document-portal.host-path", host, sizeof host - 1);
	if (k <= 0) {
		return;
	}
	host[k] = 0;
	if (access(host, R_OK) == 0 && strlen(host) < n) {
		memcpy(path, host, strlen(host) + 1);
	}
#else
	(void)path;
	(void)n;
#endif
}

bool bust_platform_system_language(char out[3])
{
	int n = 0;
	SDL_Locale **l = SDL_GetPreferredLocales(&n);
	bool const ok = l && n > 0 && l[0] && l[0]->language && strlen(l[0]->language) >= 2;
	if (ok) {
		out[0] = l[0]->language[0]; out[1] = l[0]->language[1]; out[2] = 0;
	}
	SDL_free(l);
	return ok;
}

bool bust_platform_pick_file(char const *const title, char const *const filter_name, char const *const filter_exts, char *out, size_t n)
{
	video_driver_hint();
	if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
		return false;
	}
	pick_state s = { 0, out, n };
	SDL_DialogFileFilter filter = { filter_name, filter_exts };
	SDL_PropertiesID props = SDL_CreateProperties();
	SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, &filter);
	SDL_SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, 1);
	SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, title);
	SDL_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFILE, pick_done, &s, props);
	SDL_DestroyProperties(props);
	while (!s.done) {   /* the answer comes through the event loop (the portal's D-Bus reply) */
		SDL_Event e;
		while (SDL_PollEvent(&e)) {
			g_pads_stale = true;   /* a pad's events go unread here */
			if (e.type == SDL_EVENT_QUIT) {
				s.done = s.done ? s.done : -1;
			}
		}
		SDL_Delay(10);
	}
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	return s.done > 0;
}

void bust_window_size_fit(int *const w, int *h)
{
	if (*w < 1) {
		*w = 1;
	}
	if (*h < 1) {
		*h = 1;
	}
	int const big = *w > *h ? *w : *h;
	if (big <= BUST_WINDOW_SIDE_MAX) {
		return;
	}
	*w = (int)((long long)*w * BUST_WINDOW_SIDE_MAX / big);
	*h = (int)((long long)*h * BUST_WINDOW_SIDE_MAX / big);
	if (*w < 1) {
		*w = 1;
	}
	if (*h < 1) {
		*h = 1;
	}
}

/* What every open starts with, whatever the window's video: the hints and SDL itself. */
static bool open_start(bust_platform *const p)
{
	memset(p, 0, sizeof(*p));
	/* No periodic device scans (.claude/docs/engine/CONTROLLERS.md "No scans"). HIDAPI's libusb backend re-reads every USB device's
	 * configuration descriptor on the main thread when it re-scans, and a slow device (a card reader, a phone in debug mode)
	 * stalls the loop for 100-170 ms at each scan. Off on every platform (it serves Linux and
	 * the BSDs; hidraw / the OS's HID API serve the gamepads, the DualShock 4 included); hot-plugs come from udev, not
	 * polling; only controllers are enumerated. A hint set in the environment wins. */
	SDL_SetHintWithPriority(SDL_HINT_HIDAPI_LIBUSB, "0", SDL_HINT_DEFAULT);
	SDL_SetHintWithPriority(SDL_HINT_HIDAPI_UDEV, "1", SDL_HINT_DEFAULT);
	SDL_SetHintWithPriority(SDL_HINT_HIDAPI_ENUMERATE_ONLY_CONTROLLERS, "1", SDL_HINT_DEFAULT);
	/* Two pads SDL leaves off by default (.claude/docs/engine/CONTROLLERS.md): the Wii Remote and Wii U Pro (off in SDL for the
	 * DolphinBar's sake) and the 2015 Steam Controller over Bluetooth. Under Steam, Steam's own list of devices for SDL to
	 * ignore (SDL_GAMECONTROLLER_IGNORE_DEVICES) still keeps the pads Steam Input holds away from SDL. */
	SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_HIDAPI_WII, "1", SDL_HINT_DEFAULT);
#if defined(__ANDROID__)
	/* on Android 12 and later SDL's start asks for nearby devices for it (a dialog over the app's start, the one that also
	 * covers the local network on Android 17); the game asks for them on a Bluetooth row of NETWORK, so SDL reaches the
	 * Steam Controller only once the player has allowed them there, from the next start (SDL decides once, at its start) */
	if (SDL_GetAndroidSDKVersion() < 31 || bust_bt_permitted()) {
		SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_HIDAPI_STEAM, "1", SDL_HINT_DEFAULT);
	}
#elif !(defined(__APPLE__) && TARGET_OS_IPHONE)
	/* not on iOS: there SDL reaches the Steam Controller through CoreBluetooth, whose start asks the player to turn
	 * Bluetooth on (a dialog over the app's start whenever it is off); the system's own pads (DualShock 4, DualSense,
	 * Xbox, MFi) come through the GameController framework without it */
	SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_HIDAPI_STEAM, "1", SDL_HINT_DEFAULT);
#endif
#if BUST_MACHINE_NO_VIDEO
	if (!SDL_Init(SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
		bust_log("SDL_Init: %s", SDL_GetError());
		return false;
	}
#else
	video_driver_hint();
	if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
		bust_log("SDL_Init: %s", SDL_GetError());
		return false;
	}
	bust_log("video: %s", SDL_GetCurrentVideoDriver());
#endif
	return true;
}

/* What every open ends with once its window is up (twice the frame's size, as far as a window goes): the audio, the
 * controllers and the sizes. */
static void open_finish(bust_platform *const p, int const w, int h)
{
	/* The audio device. */
	p->device_latency = -1.0;
	p->device_period = -1.0;
	p->cb_music_pos = -1.0;
	bust_mixer_init(&p->mix, BUST_AUDIO_RATE);
	open_audio(p);
#if SDL_PLATFORM_ANDROID
	SDL_AddEventWatch(lifecycle_watch, NULL);
	p->desktop_mode = bust_android_desktop_mode();
#endif

	/* The controllers, once. The hot-plug events keep the list current, so
	 * nothing polls and nothing is opened per frame. */
	int const npads = bust_pad_open(&p->pads);
	if (npads > 0) {
		for (int i = 0; i < npads; i++) {
			log_pad(&p->pads.pads[i], i);
		}
	}

	p->width = w;
	p->height = h;
	p->window_width = w * 2;
	p->window_height = h * 2;
	bust_window_size_fit(&p->window_width, &p->window_height);
	p->fit = BUST_FIT_INTEGER;
	p->kind = BUST_WINDOW_WINDOWED;
}

bool bust_platform_open(bust_platform *const p, char const *const title, int const w, int h)
{
	if (!open_start(p)) {
		return false;
	}
	p->window = make_window(title, w * 2, h * 2, 0);
	if (!p->window) {
		bust_log("SDL_CreateWindow: %s", SDL_GetError());
		SDL_Quit();
		return false;
	}
	p->renderer = make_renderer((SDL_Window *)p->window);
	if (!p->renderer) {
		bust_log("SDL_CreateRenderer: %s", SDL_GetError());
		SDL_DestroyWindow((SDL_Window *)p->window);
		SDL_Quit();
		return false;
	}
	p->texture = frame_texture((SDL_Renderer *)p->renderer, w, h, p->scale_mode);
	if (!p->texture) {
		bust_log("SDL_CreateTexture: %s", SDL_GetError());
		SDL_DestroyRenderer((SDL_Renderer *)p->renderer);
		SDL_DestroyWindow((SDL_Window *)p->window);
		SDL_Quit();
		return false;
	}
	open_finish(p, w, h);
	return true;
}

static void pump_events(bust_platform *p);

/* The context gfx_gl.c's shaders need: OpenGL 3.3 core (`kind` 0), OpenGL ES 3.0 (1) or OpenGL ES 2.0 (2). */
static void gl_attributes(int const kind)
{
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, kind == 2 ? 2 : 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, kind ? 0 : 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, kind ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE);
	/* the window's own framebuffer takes the finished picture alone (the scene has its target, gfx_gl.c make_target):
	 * no depth buffer of the window's size, which SDL asks for by default (16 bits) */
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
	SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
}

/* A window with a GL context in p->window / p->gl_context: 3.3 core; where the driver has none (a Raspberry Pi 4's
 * V3D stops at desktop 3.1) ES 3.0, which the back end draws through alike; and where it has none of that either (a
 * Raspberry Pi 3's VideoCore IV) ES 2.0, the back end's plainer path. ES first under BUST_GLES (the build's define; or
 * the environment's BUST_GLES=1, to try that path on a desktop), ES 2.0 first under BUST_GLES=2. The window is made again
 * for each try: the profile is a window's attribute on some platforms. */
static void *probe_lib;

static void before_gl(void)
{
	bust_platform_gl_gpu_pick();
}

void *bust_platform_vk_probe_open(void)
{
#if defined(__linux__) && !defined(__ANDROID__)
	if (!probe_lib) {
		probe_lib = SDL_LoadObject("libvulkan.so.1");
	}
	return probe_lib ? (void *)SDL_LoadFunction((SDL_SharedObject *)probe_lib, "vkGetInstanceProcAddr") : NULL;
#else
	return NULL;
#endif
}

void bust_platform_vk_probe_close(void)
{
	if (probe_lib) {
		SDL_UnloadObject((SDL_SharedObject *)probe_lib);
	}
	probe_lib = NULL;
}

#if defined(__linux__) && !defined(__ANDROID__)
/* SDL's off-screen video driver draws on the EGL device it is given by index ($SDL_HINT_EGL_DEVICE, else the first),
 * whatever DRI_PRIME says: the index of the EGL device whose DRM node is the PCI device `pci` (0000:03:00.0) named to it.
 * A value already in the environment stands. */
static void egl_device_for(char const *const pci)
{
	char const *vd = SDL_getenv("SDL_VIDEO_DRIVER");
	if (!vd) {
		vd = SDL_getenv("SDL_VIDEODRIVER");
	}
	if (!vd || strcmp(vd, "offscreen") || SDL_getenv("SDL_HINT_EGL_DEVICE")) {
		return;
	}
	SDL_SharedObject *const lib = SDL_LoadObject("libEGL.so.1");
	if (!lib) {
		return;
	}
	typedef void *(*get_proc)(char const *);
	typedef unsigned (*query_devices)(int max, void **devices, int *count);   /* eglQueryDevicesEXT */
	typedef char const *(*query_string)(void *device, int name);              /* eglQueryDeviceStringEXT */
	get_proc const gpa = (get_proc)(void (*)(void))SDL_LoadFunction(lib, "eglGetProcAddress");
	query_devices qd = gpa ? (query_devices)gpa("eglQueryDevicesEXT") : NULL;
	query_string qs = gpa ? (query_string)gpa("eglQueryDeviceStringEXT") : NULL;
	void *dev[16];
	int n = 0;
	if (qd && qs && qd(16, dev, &n)) {
		for (int i = 0; i < n; i++) {
			char const *const node = qs(dev[i], 0x3233);   /* EGL_DRM_DEVICE_FILE_EXT: /dev/dri/cardN */
			char const *const card = node ? strrchr(node, '/') : NULL;
			if (!card) {
				continue;
			}
			char path[128], line[128];
			snprintf(path, sizeof path, "/sys/class/drm/%s/device/uevent", card + 1);   /* PCI_SLOT_NAME=0000:03:00.0 */
			FILE *f = fopen(path, "r");
			bool match = false;
			while (f && !match && fgets(line, sizeof line, f)) {
				match = !strncmp(line, "PCI_SLOT_NAME=", 14) && !strncmp(line + 14, pci, strlen(pci)) && (line[14 + strlen(pci)] == '\n' || !line[14 + strlen(pci)]);
			}
			if (f) {
				fclose(f);
			}
			if (!match) {
				continue;
			}
			char idx[8];
			snprintf(idx, sizeof idx, "%d", i);
			SDL_setenv_unsafe("SDL_HINT_EGL_DEVICE", idx, 1);
			break;
		}
	}
	SDL_UnloadObject(lib);
}
#endif

bool bust_platform_gl_device(char const *const mesa_device, bool const nvidia_offload)
{
#if defined(__linux__) && !defined(__ANDROID__)
	/* the off-screen driver's EGL device first (before the player's-choice test: a DRI_PRIME set by hand says nothing to it) */
	unsigned dom, bus, slot, fn;
	if (mesa_device && sscanf(mesa_device, "pci-%4x_%2x_%2x_%1x", &dom, &bus, &slot, &fn) == 4) {
		char pci[16];
		snprintf(pci, sizeof pci, "%04x:%02x:%02x.%x", dom, bus, slot, fn);
		egl_device_for(pci);
	}
#endif
	/* the player's own choice stands */
	if (SDL_getenv("DRI_PRIME") || SDL_getenv("__NV_PRIME_RENDER_OFFLOAD") || SDL_getenv("__GLX_VENDOR_LIBRARY_NAME")) {
		return false;
	}
	if (nvidia_offload) {
		SDL_setenv_unsafe("__NV_PRIME_RENDER_OFFLOAD", "1", 1);
		SDL_setenv_unsafe("__GLX_VENDOR_LIBRARY_NAME", "nvidia", 1);
		return true;
	}
	if (!mesa_device || !*mesa_device) {
		return false;
	}
	SDL_setenv_unsafe("DRI_PRIME", mesa_device, 1);
	return true;
}

void bust_platform_gl_gpu_pick(void)
{
	static bool done;
	if (done) {
		return;
	}
	done = true;
#ifdef BUST_VULKAN
	char const *const off = SDL_getenv("BUST_GL_GPU");
	if (off && off[0] == '0') {
		return;
	}
	void *const gipa = bust_platform_vk_probe_open();
	bust_vk_gpu g;
	if (gipa && bust_vk_best_gpu((bust_vk_getproc)gipa, &g) && g.count > 1 && g.discrete) {
		char dev[40];
		if (g.has_pci) {
			snprintf(dev, sizeof dev, "pci-%04x_%02x_%02x_%x", g.pci_domain, g.pci_bus, g.pci_dev, g.pci_fn);
		} else {
			snprintf(dev, sizeof dev, "%04x:%04x", g.vendor, g.device);
		}
		if (bust_platform_gl_device(dev, g.nvidia_driver)) {
			bust_infof("opengl: asking for %s (%s), the discrete GPU of %d\n", g.name, g.nvidia_driver ? "render offload" : dev, g.count);
		}
	}
	bust_platform_vk_probe_close();
#endif
}

/* The GL contexts to try, in order (0 3.3 core, 1 ES 3.0, 2 ES 2.0): ES 3.0 first under BUST_GLES (the build's define, or
 * the environment's BUST_GLES=1), ES 2.0 first under BUST_GLES=2 when `es2_first` allows it. */
static void gl_kind_order(int order[3], bool const es2_first)
{
	char const *const force = SDL_getenv("BUST_GLES");
	order[0] = 0; order[1] = 1; order[2] = 2;
#ifdef BUST_GLES
	order[0] = 1; order[1] = 0;
#else
	if (force && *force && *force != '0') {
		order[0] = 1; order[1] = 0;
	}
#endif
	if (es2_first && force && *force == '2') {
		order[0] = 2; order[1] = 1; order[2] = 0;
	}
}

static int gl_kind_made = -1;   /* the kind of the game's own context (gl_attributes): a worker's context is of the same */

static bool make_gl_window(bust_platform *p, char const *const title, int w, int h)
{
	before_gl();
	static char const *const name[3] = { "3.3 core", "ES 3.0", "ES 2.0" };
	int order[3];
	gl_kind_order(order, true);
	for (int attempt = 0; attempt < 3; attempt++) {
		int const kind = order[attempt];
		gl_attributes(kind);
		p->window = make_window(title, w, h, SDL_WINDOW_OPENGL);
		if (!p->window) {
			bust_log("SDL_CreateWindow (GL %s): %s", name[kind], SDL_GetError());
			continue;
		}
		p->gl_context = SDL_GL_CreateContext((SDL_Window *)p->window);
		if (p->gl_context) {
			gl_kind_made = kind;
			SDL_GL_SetSwapInterval(p->vsync ? 1 : 0);
			return true;
		}
		bust_log("SDL_GL_CreateContext (%s): %s", name[kind], SDL_GetError());
		SDL_DestroyWindow((SDL_Window *)p->window);
		p->window = NULL;
	}
	return false;
}

bool bust_platform_open_gl(bust_platform *p, char const *const title, int w, int h)
{
	/* The audio and the controllers come up exactly as for the software path; only the window's video differs: a GL
	 * context, and no SDL renderer or frame texture at any point. */
	if (!open_start(p)) {
		return false;
	}
	if (!make_gl_window(p, title, w * 2, h * 2)) {
		SDL_Quit(); return false;
	}
	open_finish(p, w, h);
	return true;
}

bool bust_platform_open_bare(bust_platform *const p, char const *const title, int const w, int const h)
{
	if (!open_start(p)) {
		return false;
	}
#if BUST_MACHINE_NO_VIDEO
	(void)title;   /* no window at all: the chip's driver has the screen */
#else
	p->window = make_window(title, w * 2, h * 2, 0);
	if (!p->window) {
		bust_log("SDL_CreateWindow: %s", SDL_GetError());
		SDL_Quit();
		return false;
	}
#endif
	open_finish(p, w, h);
	return true;
}

/* The window and its video gone before a new one (bust_platform_reopen_video, _reopen_vulkan): its size kept for the next
 * (a windowed one's as it is now, 1024 x 768 when there is none); the audio and the controllers stay. */
static void video_teardown(bust_platform *p, int *ww, int *wh)
{
	*ww = p->window_width;
	*wh = p->window_height;
	if (p->window && p->kind == BUST_WINDOW_WINDOWED) {
		SDL_GetWindowSize((SDL_Window *)p->window, ww, wh);
	}
	if (p->texture) {
		SDL_DestroyTexture((SDL_Texture *)p->texture);
	}
	p->sharp = p->ring[0] = p->ring[1] = p->sized = NULL;   /* the renderer frees its textures */
	if (p->renderer) {
		SDL_DestroyRenderer((SDL_Renderer *)p->renderer);
	}
	if (p->gl_context) {
		SDL_GL_DestroyContext((SDL_GLContext)p->gl_context);
	}
	if (p->window) {
		SDL_DestroyWindow((SDL_Window *)p->window);
	}
	p->texture = p->renderer = p->gl_context = p->window = NULL;
	p->kind = BUST_WINDOW_WINDOWED;
	if (*ww < 1 || *wh < 1) {
		*ww = 1024; *wh = 768;
	}
}

bool bust_platform_reopen_video(bust_platform *p, char const *const title, bool const gl)
{
	int ww, wh;
	video_teardown(p, &ww, &wh);
	if (gl) {
		if (!make_gl_window(p, title, ww, wh)) {
			return false;
		}
	} else {
		p->window = make_window(title, ww, wh, 0);
		if (p->window) {
			p->renderer = make_renderer((SDL_Window *)p->window);
		}
		if (p->renderer) {
			p->texture = frame_texture((SDL_Renderer *)p->renderer, p->width, p->height, p->scale_mode);
		}
		if (!p->texture) {
			bust_log("reopen: %s", SDL_GetError());
			p->sharp = p->ring[0] = p->ring[1] = p->sized = NULL;   /* the renderer frees its textures */
			if (p->renderer) {
				SDL_DestroyRenderer((SDL_Renderer *)p->renderer);
			}
			if (p->window) {
				SDL_DestroyWindow((SDL_Window *)p->window);
			}
			p->renderer = p->window = NULL;
			return false;
		}
	}
	p->window_width = ww;
	p->window_height = wh;
	SDL_GetGlobalMouseState(&p->settle_x, &p->settle_y);
	p->mouse_settle = true;
	p->unfocused = !(SDL_GetWindowFlags((SDL_Window *)p->window) & SDL_WINDOW_INPUT_FOCUS);
	p->mouse_swallow = 0;
	return true;
}

static void picture_rect(bust_platform *p, int ow, int oh);

/* The output's size in pixels and its safe area (a cutout, rounded corners), from the window's points to those pixels: every
 * back end's present sets them before it places the picture (the bar's margins and the touch overlay read them). */
static void window_frame(bust_platform *const p, int const dw, int const dh)
{
	p->drawable_w = dw;
	p->drawable_h = dh;
	SDL_Rect sa;
	int ww = 0, wh = 0;
	SDL_GetWindowSize((SDL_Window *)p->window, &ww, &wh);
	if (SDL_GetWindowSafeArea((SDL_Window *)p->window, &sa) && ww > 0 && wh > 0) {
		p->safe[0] = sa.x * dw / ww;
		p->safe[1] = sa.y * dh / wh;
		p->safe[2] = (ww - sa.x - sa.w) * dw / ww;
		p->safe[3] = (wh - sa.y - sa.h) * dh / wh;
	} else {
		memset(p->safe, 0, sizeof p->safe);
	}
}

static SDL_Window *work_window;
static SDL_GLContext work_context;

bool bust_platform_work_gl_open(bust_platform *p)
{
	if (work_context) {
		return true;
	}
	if (!p || !p->window || !p->gl_context || gl_kind_made < 0 || bust_platform_mobile()) {
		return false;   /* a phone has the one window */
	}
	gl_attributes(gl_kind_made);
	work_window = SDL_CreateWindow("", 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
	if (work_window) {
		work_context = SDL_GL_CreateContext(work_window);   /* current on this thread: given back just below */
	}
	if (!work_context && work_window) {
		SDL_DestroyWindow(work_window); work_window = NULL;
	}
	SDL_GL_MakeCurrent((SDL_Window *)p->window, (SDL_GLContext)p->gl_context);
	SDL_GL_SetSwapInterval(p->vsync ? 1 : 0);
	return work_context != NULL;
}

bool bust_platform_work_gl_current(bool const on)
{
	return work_context && SDL_GL_MakeCurrent(on ? work_window : NULL, on ? work_context : NULL);
}

void bust_platform_work_gl_close(void)
{
	if (work_context) {
		SDL_GL_DestroyContext(work_context);
	}
	if (work_window) {
		SDL_DestroyWindow(work_window);
	}
	work_context = NULL;
	work_window = NULL;
}

#ifdef BUST_VULKAN

/* The Vulkan library SDL loads, for a Vulkan window or by name: the system's, but on iOS, which has none, MoltenVK's
 * framework in the app's bundle (SDL's hint). A bundle without it, or an iOS older than the framework was built for, has
 * no Vulkan: the window is not made and the caller goes on with OpenGL. */
static void vulkan_library(void)
{
#ifdef SDL_PLATFORM_IOS
	char path[1024];
	char const *const base = SDL_GetBasePath();
	snprintf(path, sizeof path, "%sFrameworks/MoltenVK.framework/MoltenVK", base ? base : "");
	SDL_SetHint(SDL_HINT_VULKAN_LIBRARY, path);
#endif
}

bool bust_platform_open_vulkan(bust_platform *p, char const *const title, int w, int h)
{
	/* as bust_platform_open_gl: the window is a Vulkan one from the start, no other is made first */
	if (!open_start(p)) {
		return false;
	}
	vulkan_library();
	p->window = make_window(title, w * 2, h * 2, SDL_WINDOW_VULKAN);
	if (!p->window) {
		bust_log("SDL_CreateWindow (Vulkan): %s", SDL_GetError());
		SDL_Quit();
		return false;
	}
	open_finish(p, w, h);
	return true;
}

bool bust_platform_reopen_vulkan(bust_platform *p, char const *const title)
{
	/* bust_platform_reopen_video's, for a Vulkan window: the window and its video go, the audio and controllers stay */
	int ww, wh;
	video_teardown(p, &ww, &wh);
	vulkan_library();
	p->window = make_window(title, ww, wh, SDL_WINDOW_VULKAN);
	if (!p->window) {
		bust_log("reopen (Vulkan): %s", SDL_GetError()); return false;
	}
	p->window_width = ww;
	p->window_height = wh;
	return true;
}

void *bust_platform_vk_getproc(void) { return (void *)SDL_Vulkan_GetVkGetInstanceProcAddr(); }

static SDL_Window *side_window;
static SDL_GLContext side_context;

bool bust_platform_side_gl_open(bust_platform *p)
{
	(void)p;
	if (side_context) {
		return true;
	}
	before_gl();
	/* a context the back end's shaders compile on: 3.3 core, else ES 3.0 (ES first where the game's own is: BUST_GLES) */
	int order[3];
	gl_kind_order(order, false);
	for (int attempt = 0; attempt < 2; attempt++) {
		if (side_context) {
			break;
		}
		gl_attributes(order[attempt]);
		side_window = SDL_CreateWindow("", 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
		if (!side_window) {
			continue;
		}
		side_context = SDL_GL_CreateContext(side_window);
		if (!side_context) {
			SDL_DestroyWindow(side_window); side_window = NULL;
		}
	}
	if (!side_context) {   /* the game's own context stays the current one */
		if (p && p->window && p->gl_context) {
			SDL_GL_MakeCurrent((SDL_Window *)p->window, (SDL_GLContext)p->gl_context);
		}
		return false;
	}
	SDL_GL_SetSwapInterval(0);
	return true;
}

void bust_platform_side_gl_close(bust_platform *p)
{
	if (side_context) {
		SDL_GL_DestroyContext(side_context);
	}
	if (side_window) {
		SDL_DestroyWindow(side_window);
	}
	side_context = NULL;
	side_window = NULL;
	if (p && p->window && p->gl_context) {
		SDL_GL_MakeCurrent((SDL_Window *)p->window, (SDL_GLContext)p->gl_context);
		SDL_GL_SetSwapInterval(p->vsync ? 1 : 0);
	}
}

void *bust_platform_side_vk_open(void)
{
	vulkan_library();
	if (!SDL_Vulkan_LoadLibrary(NULL)) {
		return NULL;
	}
	void *const gipa = (void *)SDL_Vulkan_GetVkGetInstanceProcAddr();
	if (!gipa) {
		SDL_Vulkan_UnloadLibrary();
	}
	return gipa;
}

void bust_platform_side_vk_close(void) { SDL_Vulkan_UnloadLibrary(); }

char const *const *bust_platform_vk_extensions(unsigned *n)
{
	Uint32 c = 0;
	char const *const *e = SDL_Vulkan_GetInstanceExtensions(&c);
	*n = c;
	return e;
}

#if SDL_PLATFORM_ANDROID
static void *window_native(bust_platform *p)
{
	return SDL_GetPointerProperty(SDL_GetWindowProperties((SDL_Window *)p->window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, NULL);
}
#endif

void *bust_platform_vk_surface(bust_platform *p, void *instance)
{
	VkSurfaceKHR s = VK_NULL_HANDLE;
	if (!p->window || !SDL_Vulkan_CreateSurface((SDL_Window *)p->window, (VkInstance)instance, NULL, &s)) {
		bust_log("SDL_Vulkan_CreateSurface: %s", SDL_GetError());
		return NULL;
	}
#if SDL_PLATFORM_ANDROID
	p->vk_window = window_native(p);
#endif
	return (void *)s;
}

u32 *bust_platform_read_vk(bust_platform *p, struct bust_vk *const vk, int *w, int *h)
{
	int dw = p->window_width, dh = p->window_height;
	SDL_GetWindowSizeInPixels((SDL_Window *)p->window, &dw, &dh);
	if (dw <= 0 || dh <= 0) {
		return NULL;
	}
	picture_rect(p, dw, dh);
	u32 *px = bust_alloc((size_t)dw * dh * sizeof(u32));
	if (px && !bust_vk_present_read(vk, dw, dh, p->scale_mode == BUST_SCALE_LINEAR, p->pic_x, p->pic_y, p->pic_w, p->pic_h, px)) {
		bust_free(px); px = NULL;
	}
	*w = dw;
	*h = dh;
	return px;
}

#if SDL_PLATFORM_ANDROID
/* Android destroys the native window when the app leaves the screen and gives it another at the return. SDL makes OpenGL's
 * surface again, not Vulkan's: it is made here on the new window. The old surface holds a reference to its own window, so
 * the new one never has the same address. False: there is no window to present to. */
static bool vk_surface_current(bust_platform *p, struct bust_vk *vk)
{
	void *const now = window_native(p);
	if (!now) {
		return false;
	}
	if (now == p->vk_window) {
		return true;
	}
	void *surface = bust_platform_vk_surface(p, bust_vk_instance(vk));
	if (!surface) {
		return false;
	}
	char err[256] = "";
	if (!bust_vk_set_surface(vk, surface, err, sizeof err)) {
		bust_log("vulkan: the new window: %s", err);
		return false;
	}
	bust_log("vulkan: the surface made again on a new window");
	return true;
}
#endif

void bust_platform_present_vk(bust_platform *p, struct bust_vk *const vk)
{
	pump_events(p);
#if SDL_PLATFORM_ANDROID
	if (!vk_surface_current(p, vk)) {
		return;
	}
#endif
	int dw = p->window_width, dh = p->window_height;
	SDL_GetWindowSizeInPixels((SDL_Window *)p->window, &dw, &dh);
	window_frame(p, dw, dh);
	picture_rect(p, dw, dh);
	bust_vk_present(vk, dw, dh, p->scale_mode == BUST_SCALE_LINEAR, p->vsync != 0, p->pic_x, p->pic_y, p->pic_w, p->pic_h);
}
#endif

void bust_platform_present_bare(bust_platform *const p, int const ow, int const oh)
{
	pump_events(p);
	window_frame(p, ow, oh);
	picture_rect(p, ow, oh);
}

void *bust_platform_gl_getproc(char const *const name)
{
	return (void *)SDL_GL_GetProcAddress(name);
}

void bust_platform_present_gl(bust_platform *p, struct bust_gl *const gl)
{
	pump_events(p);
	int dw = p->window_width, dh = p->window_height;
	SDL_GetWindowSizeInPixels((SDL_Window *)p->window, &dw, &dh);
	window_frame(p, dw, dh);
	picture_rect(p, dw, dh);
#if defined(__APPLE__) && TARGET_OS_IPHONE
	SDL_PropertiesID const wp = SDL_GetWindowProperties((SDL_Window *)p->window);
	bust_gl_set_window_framebuffer(gl, (unsigned)SDL_GetNumberProperty(wp, SDL_PROP_WINDOW_UIKIT_OPENGL_FRAMEBUFFER_NUMBER, 0),
		(unsigned)SDL_GetNumberProperty(wp, SDL_PROP_WINDOW_UIKIT_OPENGL_RENDERBUFFER_NUMBER, 0));
#endif
	bust_gl_present(gl, dw, dh, p->scale_mode == BUST_SCALE_LINEAR, p->pic_x, p->pic_y, p->pic_w, p->pic_h);
	SDL_GL_SwapWindow((SDL_Window *)p->window);
}

#ifdef __ANDROID__
typedef struct { bust_platform *p; struct bust_gl *gl; } external_job;

/* The frame on the external display, fitted as on the phone's (the touch mapping's rectangle, pic_*, stays the phone's). */
static void draw_external(void *const user, int w, int h)
{
	external_job *j = (external_job *)user;
	int const px = j->p->pic_x, py = j->p->pic_y, pw = j->p->pic_w, ph = j->p->pic_h;
	picture_rect(j->p, w, h);
	bust_gl_present(j->gl, w, h, j->p->scale_mode == BUST_SCALE_LINEAR,
		j->p->pic_x, j->p->pic_y, j->p->pic_w, j->p->pic_h);
	j->p->pic_x = px; j->p->pic_y = py; j->p->pic_w = pw; j->p->pic_h = ph;
}
#endif

bool bust_platform_present_gl_external(bust_platform *const p, struct bust_gl *const gl)
{
#ifdef __ANDROID__
	if (!p->extend) {
		return false;
	}
	external_job j = { p, gl };
	return bust_android_present_external(draw_external, &j);
#else
	(void)p; (void)gl;
	return false;
#endif
}

int bust_platform_external_modes(bust_platform const *const p, int (*out)[3], int const max)
{
	(void)p;
	int n = 0;
#ifdef __ANDROID__
	int m[BUST_EXTERNAL_MODES_MAX][4];
	int const k = bust_android_external_modes(m, BUST_EXTERNAL_MODES_MAX);
	for (int i = 0; i < k && n < max; i++) {
		bool dup = false;
		for (int j = 0; j < n && !dup; j++) {
			dup = out[j][0] == m[i][1] && out[j][1] == m[i][2] && out[j][2] == m[i][3];
		}
		if (!dup) {
			out[n][0] = m[i][1]; out[n][1] = m[i][2]; out[n][2] = m[i][3]; n++;
		}
	}
#else
	(void)out; (void)max;
#endif
	return n;
}

void bust_platform_set_extend(bust_platform *const p, bool const on, int w, int h)
{
	if (!p) {
		return;
	}
#ifdef __ANDROID__
	int id = -1;
	if (on) {
		/* the mode of that size (the highest rate), else the display's own */
		int m[BUST_EXTERNAL_MODES_MAX][4], best = -1;
		int const k = bust_android_external_modes(m, BUST_EXTERNAL_MODES_MAX);
		for (int i = 0; i < k; i++) {
			if (m[i][1] == w && m[i][2] == h && (best < 0 || m[i][3] > m[best][3])) {
				best = i;
			}
		}
		id = k == 0 ? -1 : best >= 0 ? m[best][0] : 0;
	}
	if (id == p->extend_mode && on == p->extend) {
		return;
	}
	p->extend = on && id >= 0;
	p->extend_mode = id;
	bust_android_set_presentation(id);
	/* the external display paces the game (its surface swaps on its vsync); the phone's swap does not wait as well */
	if (p->gl_context) {
		SDL_GL_SetSwapInterval(p->extend ? 0 : (p->vsync ? 1 : 0));
	}
	p->displays_changed = true;
#else
	(void)on; (void)w; (void)h;
#endif
}

void bust_platform_set_gesture_exclusion(bust_platform const *const p, int const (*rects)[4], int n)
{
	(void)p;
#ifdef __ANDROID__
	static int last[8][4], last_n = -1;
	if (n > 8) {
		n = 8;
	}
	if (n == last_n && (n == 0 || !memcmp(last, rects, (size_t)n * sizeof last[0]))) {
		return;
	}
	last_n = n;
	if (n) {
		memcpy(last, rects, (size_t)n * sizeof last[0]);
	}
	bust_android_set_gesture_exclusion(&last[0][0], n);
#else
	(void)rects; (void)n;
#endif
}

bool bust_platform_pick_game_data(bust_platform const *const p)
{
	(void)p;
#ifdef __ANDROID__
	bust_android_pick_game_data();
	return true;
#else
	return false;
#endif
}

bool bust_platform_take_picked(bust_platform const *const p, int *const fd, char *const name, size_t const name_size)
{
	(void)p;
#ifdef __ANDROID__
	return bust_android_take_picked(fd, name, name_size);
#else
	(void)fd; (void)name; (void)name_size;
	return false;
#endif
}

bool bust_platform_import_paths(bust_platform const *const p, char *const dest, size_t const dest_size, char *const work, size_t const work_size)
{
	(void)p;
#ifdef __ANDROID__
	return bust_android_import_paths(dest, dest_size, work, work_size);
#else
	(void)dest; (void)dest_size; (void)work; (void)work_size;
	return false;
#endif
}

#if !BUST_MACHINE_PHONE
/* The folder the system's dialog gave (its callback may run on another thread), until it is taken. */
static SDL_Mutex *g_folder_lock;
static char g_folder_path[1100];
static bool g_folder_given;

static void folder_given(char const *const path)
{
	SDL_LockMutex(g_folder_lock);
	snprintf(g_folder_path, sizeof g_folder_path, "%s", path);
	g_folder_given = true;
	SDL_UnlockMutex(g_folder_lock);
}

static void SDLCALL folder_picked(void *const user, char const *const *const list, int const filter)
{
	(void)user; (void)filter;
	if (list && list[0]) {   /* NULL an error, an empty list a dialog closed: nothing changes */
		folder_given(list[0]);
	}
}
#endif

bool bust_platform_has_login_dialog(bust_platform const *const p)
{
	(void)p;
#ifdef __ANDROID__
	return true;
#else
	return false;
#endif
}

void bust_platform_login_dialog(bust_platform const *const p, char const *const title, char const *const user_label, char const *const password_label,
	char const *const send, char const *const cancel, char const *const user)
{
	(void)p;
#ifdef __ANDROID__
	char texts[512];
	snprintf(texts, sizeof texts, "%s\n%s\n%s\n%s\n%s\n%s", title, user_label, password_label, send, cancel, user);
	bust_android_login_dialog(texts);
#else
	(void)title; (void)user_label; (void)password_label; (void)send; (void)cancel; (void)user;
#endif
}

bool bust_platform_take_login(bust_platform const *const p, char user[64], char password[128])
{
	(void)p;
#ifdef __ANDROID__
	return bust_android_take_login(user, password);
#else
	(void)user; (void)password;
	return false;
#endif
}

void bust_platform_pick_folder(bust_platform const *const p)
{
#if defined(__ANDROID__)
	(void)p;
	bust_android_pick_folder();
#elif BUST_MACHINE_PHONE
	(void)p;
#else
	if (!g_folder_lock) {
		g_folder_lock = SDL_CreateMutex();
	}
	/* a run without a dialog: the folders it would give, one a call (':' between them), the last one from then on */
	char const *preset = getenv("BUST_PICK_FOLDER");
	if (preset && *preset) {
		static int calls;
		for (int k = 0; k < calls && strchr(preset, ':'); k++) {
			preset = strchr(preset, ':') + 1;
		}
		calls++;
		char one[1100];
		snprintf(one, sizeof one, "%.*s", (int)strcspn(preset, ":"), preset);
		folder_given(one);
	} else {
		SDL_ShowOpenFolderDialog(folder_picked, NULL, p ? (SDL_Window *)p->window : NULL, NULL, false);
	}
#endif
}

void bust_platform_forget_folder(bust_platform const *const p)
{
	(void)p;
#ifdef __ANDROID__
	bust_android_forget_folder();
#endif
}

bool bust_platform_packs_folder(bust_platform const *const p, char *const name, size_t const n)
{
	(void)p;
#ifdef __ANDROID__
	return bust_android_packs_folder(name, n);
#else
	name[0] = 0;
	(void)n;
	return false;
#endif
}

bool bust_platform_take_folder(bust_platform const *const p)
{
	(void)p;
#if defined(__ANDROID__)
	return bust_android_take_folder();
#elif BUST_MACHINE_PHONE
	return false;
#else
	if (!g_folder_lock) {
		return false;
	}
	SDL_LockMutex(g_folder_lock);
	bool const given = g_folder_given;
	SDL_UnlockMutex(g_folder_lock);
	return given;
#endif
}

bool bust_platform_picked_folder(bust_platform const *const p, char *const path, size_t const n)
{
	(void)p;
	path[0] = 0;
#if !BUST_MACHINE_PHONE
	if (g_folder_lock) {
		SDL_LockMutex(g_folder_lock);
		if (g_folder_given) {
			snprintf(path, n, "%s", g_folder_path);
			g_folder_given = false;
		}
		SDL_UnlockMutex(g_folder_lock);
	}
#else
	(void)n;
#endif
	return path[0] != 0;
}

bool bust_platform_restart(bust_platform const *const p)
{
	(void)p;
#ifdef __ANDROID__
	bust_android_restart();
	return true;
#else
	return false;
#endif
}

bool bust_platform_screen_size(bust_platform const *p, int *const w_tenths_mm, int *const h_tenths_mm)
{
	(void)p;
#ifdef __ANDROID__
	return bust_android_screen_size(w_tenths_mm, h_tenths_mm) != 0;
#else
	(void)w_tenths_mm; (void)h_tenths_mm;
	return false;
#endif
}

bool bust_platform_extended(bust_platform const *p, int *w, int *h)
{
#ifdef __ANDROID__
	return p && p->extend && bust_android_presentation_size(w, h);
#else
	(void)p; (void)w; (void)h;
	return false;
#endif
}

void bust_platform_set_frame_size(bust_platform *p, int const fb_w, int const fb_h)
{
	if (!p) {
		return;
	}
	/* the streaming texture is the framebuffer's size: a frame of another size copied into it showed only its top-left
	 * part (the picture overflowed the window after a resolution change) */
	if (p->texture && p->renderer && (fb_w != p->width || fb_h != p->height)) {
		SDL_Texture *t = frame_texture((SDL_Renderer *)p->renderer, fb_w, fb_h, p->scale_mode);
		if (t) {
			SDL_DestroyTexture((SDL_Texture *)p->texture);
			p->texture = t;
		} else {
			bust_log("SDL_CreateTexture: %s", SDL_GetError());
		}
	}
	p->width = fb_w;
	p->height = fb_h;
}

void bust_platform_set_window(bust_platform *p, int const fb_w, int const fb_h, bust_fit_mode const fit, bust_window_kind const kind,
	int const win_w, int const win_h)
{
	if (!p) {
		return;
	}
	bust_platform_set_frame_size(p, fb_w, fb_h);
	p->full_height = fb_h;
	p->fit = fit;
	int ww = win_w > 0 ? win_w : fb_w, wh = win_h > 0 ? win_h : fb_h;
	SDL_Window *w = (SDL_Window *)p->window;
	int ew = 0, eh = 0;
	if (bust_platform_extended(p, &ew, &eh)) {
		ww = ew; wh = eh;
	}   /* the external display's surface */
	else if (w && BUST_SDL_WINDOW_EXTRA) {
		SDL_GetWindowSize(w, &ww, &wh);
	} else if (w) {
		SDL_DisplayID di = SDL_GetDisplayForWindow(w);
		if (kind == BUST_WINDOW_FULLSCREEN) {
			SDL_DisplayMode got;
			if (di && SDL_GetClosestFullscreenDisplayMode(di, ww, wh, 0.0f, false, &got)) {
				SDL_SetWindowFullscreenMode(w, &got);
			}
			SDL_SetWindowFullscreen(w, true);
		} else if (kind == BUST_WINDOW_BORDERLESS) {
			SDL_SetWindowFullscreenMode(w, NULL);   /* the desktop's own mode */
			SDL_SetWindowFullscreen(w, true);
		} else {
			if (p->kind != BUST_WINDOW_WINDOWED) {
				SDL_SetWindowFullscreen(w, false);
			}
			/* a size larger than the usable desktop keeps its shape and fits (BUST_WINDOW_ANY: it does not, for a
			 * capture larger than the off-screen driver's 1024 x 768 desktop) */
			SDL_Rect usable;
			if (!SDL_getenv("BUST_WINDOW_ANY") && di && SDL_GetDisplayUsableBounds(di, &usable) && usable.w > 0 && usable.h > 0) {
				f32 f = (f32)usable.w * 0.95f / (f32)ww, fh = (f32)usable.h * 0.95f / (f32)wh;
				if (fh < f) {
					f = fh;
				}
				if (f < 1.0f) {
					ww = (int)((f32)ww * f); wh = (int)((f32)wh * f);
				}
			}
			SDL_SetWindowSize(w, ww, wh);
			SDL_SetWindowPosition(w, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
		}
		SDL_SyncWindow(w);   /* SDL3 applies a window's changes asynchronously: its size below is the new one */
		SDL_GetWindowSize(w, &ww, &wh);
	}
	p->kind = kind;
	p->window_width = ww;
	p->window_height = wh;
}

float bust_platform_display_scale(bust_platform *p)
{
	return p && p->window ? SDL_GetWindowDisplayScale((SDL_Window *)p->window) : 0.0f;
}

void bust_platform_set_orientation(bool const portrait)
{
	char const *const o = SDL_getenv("BUST_ORIENTATIONS");
	SDL_SetHint(SDL_HINT_ORIENTATIONS, o && *o ? o : portrait ? "Portrait" : "LandscapeLeft LandscapeRight");
}

int bust_platform_mobile(void)
{
#if BUST_MACHINE_PHONE
	return BUST_MACHINE_PHONE;
#else
	/* a desktop build as a phone, for the tests of a phone's layouts (BUST_MOBILE_SIM=1 Android's, 2 iOS's) */
	static int sim = -1;
	if (sim < 0) {
		char const *const e = SDL_getenv("BUST_MOBILE_SIM"); sim = e && (*e == '1' || *e == '2') ? *e - '0' : 0;
	}
	return sim;
#endif
}

bool bust_platform_packs_only(void)
{
	return BUST_MACHINE_PACKS_ONLY || bust_platform_mobile() != 0;
}

void bust_platform_send_to_back(bust_platform const *p)
{
	(void)p;
#ifdef __ANDROID__
	bust_android_move_to_back();
#endif
}

int bust_platform_output(bust_platform const *p)
{
	if (bust_platform_extended(p, NULL, NULL)) {
		return 2;   /* BUST_OUTPUT_PRESENTATION: the external display shows the game */
	}
#if BUST_MACHINE_PHONE
	SDL_DisplayID di = p && p->window ? SDL_GetDisplayForWindow((SDL_Window *)p->window) : 0;
	return di && di != SDL_GetPrimaryDisplay() ? 2 : 1;   /* BUST_OUTPUT_PRESENTATION : BUST_OUTPUT_DEVICE */
#else
	(void)p;
	return 0;   /* BUST_OUTPUT_DESKTOP */
#endif
}

int bust_platform_display_modes(bust_platform *p, int (*out)[3], int const max, int *const desktop_w, int *const desktop_h)
{
	SDL_DisplayID di = p && p->window ? SDL_GetDisplayForWindow((SDL_Window *)p->window) : 0;
	if (!di) {
		di = SDL_GetPrimaryDisplay();
	}
	SDL_DisplayMode const *const dm = SDL_GetDesktopDisplayMode(di);
	/* A phone's modes in pixels: SDL counts them in points (an iPhone's are half its pixels a side), and the picture
	 * drawn at the screen's size (RENDER RESOLUTION's MATCH) is drawn at its pixels. */
	f32 const px = bust_platform_mobile() && dm && dm->pixel_density > 0.0f ? dm->pixel_density : 1.0f;
	if (dm) {
		if (desktop_w) {
			*desktop_w = (int)((f32)dm->w * px + 0.5f);
		}
		if (desktop_h) {
			*desktop_h = (int)((f32)dm->h * px + 0.5f);
		}
	}
	int n = 0;
#ifdef __ANDROID__
	int ew = 0, eh = 0;
	if (bust_platform_extended(p, &ew, &eh)) {   /* the external display's modes; its surface is the desktop */
		if (desktop_w) {
			*desktop_w = ew;
		}
		if (desktop_h) {
			*desktop_h = eh;
		}
		n = bust_platform_external_modes(p, out, max);
		if (n > 0) {
			return n;
		}
	}
	if (di == SDL_GetPrimaryDisplay()) {
		n = bust_android_display_modes(out, max);
	}
	if (n > 0) {
		return n;
	}
#endif
	int count = 0;
	SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(di, &count);
	for (int i = 0; i < count; i++) {
		if (!modes || n >= max) {
			break;
		}
		/* the refresh rate in whole hertz, rounded: a 165 Hz panel reports 164.802, which truncation would show as 164 */
		SDL_DisplayMode const *const m = modes[i];
		int const hz = (int)(m->refresh_rate + 0.5f);
		int const mw = (int)((f32)m->w * px + 0.5f), mh = (int)((f32)m->h * px + 0.5f);
		bool dup = false;
		for (int j = 0; j < n; j++) {
			if (dup) {
				break;
			}
			dup = out[j][0] == mw && out[j][1] == mh && out[j][2] == hz;
		}
		if (!dup) {
			out[n][0] = mw; out[n][1] = mh; out[n][2] = hz; n++;
		}
	}
	SDL_free(modes);
	if (n == 0 && dm && max > 0) {
		out[0][0] = (int)((f32)dm->w * px + 0.5f); out[0][1] = (int)((f32)dm->h * px + 0.5f); out[0][2] = (int)(dm->refresh_rate + 0.5f); n = 1;
	}   /* a display with no fullscreen list: the desktop's mode */
	return n;
}

/* A key as the engine's key code (app/settings.h): the ASCII keys as their character, the others as 128 + their scancode
 * (the USB HID usage) below 128, the modifiers as 248..255; -1 for the rest. */
/* A mouse button's key code (app/settings.h BUST_KEY_MOUSE): left 256, right 257, middle 258, X1 259, X2 260, then the further
 * buttons; -1 past BUST_MOUSE_KEYS. */
static int mouse_key(int const button)
{
	static int const order[6] = { -1, 0, 2, 1, 3, 4 };   /* SDL: 1 left, 2 middle, 3 right, 4 X1, 5 X2 */
	int const n = button >= 1 && button <= 5 ? order[button] : button - 1;
	return n >= 0 && n < BUST_MOUSE_KEYS ? BUST_KEY_MOUSE(n) : -1;
}

static int key_code(SDL_KeyboardEvent const *const k)
{
	if (k->key < 128) {
		return (int)k->key;
	}
	int const sc = (int)k->scancode;
	if (sc > 0 && sc < 128) {
		return 128 + sc;
	}
	if (sc >= SDL_SCANCODE_LCTRL && sc <= SDL_SCANCODE_RGUI) {
		return 248 + (sc - SDL_SCANCODE_LCTRL);
	}
	return -1;
}

bool bust_hinge_parse(char const *spec, int const ow, int oh, int out[4], bool *across)
{
	int h[4] = { 0, 0, 0, 0 };
	if (spec && *spec) {
		float f = 0.0f, t = 0.0f;
		if (!strncmp(spec, "across", 6) && sscanf(spec + 6, " %f , %f", &f, &t) >= 1) {
			h[2] = ow; h[3] = (int)t; h[1] = (int)(f * (float)oh) - h[3] / 2;
		} else if (!strncmp(spec, "along", 5) && sscanf(spec + 5, " %f , %f", &f, &t) >= 1) {
			h[3] = oh; h[2] = (int)t; h[0] = (int)(f * (float)ow) - h[2] / 2;
		} else if (sscanf(spec, "%d , %d , %d , %d", &h[0], &h[1], &h[2], &h[3]) != 4) {
			memset(h, 0, sizeof h);
		}
	}
	return bust_hinge_take(h, ow, oh, out, across);
}

bool bust_hinge_take(int const h_in[4], int ow, int oh, int out[4], bool *const across)
{
	int h[4];
	memcpy(h, h_in, sizeof h);
	/* across: as wide as the output (nine tenths at least) with output above and below it; along: as tall, with output
	 * left and right of it. A line (no thickness) is a hinge too. */
	bool const a = h[2] >= h[3] && h[2] * 10 >= ow * 9 && h[1] > 0 && h[1] + h[3] < oh;
	bool const l = !a && h[3] > h[2] && h[3] * 10 >= oh * 9 && h[0] > 0 && h[0] + h[2] < ow;
	if (!a && !l) {
		memset(h, 0, sizeof h);
	}
	memcpy(out, h, sizeof h);
	*across = a;
	return a || l;
}

void bust_hinge_fit(int const hinge[4], bool const across, int ow, int oh, float const aspect, int const safe_top, int *const x, int *const y, int *w, int *h)
{
	int const aw = across ? ow : hinge[0], ah = across ? hinge[1] : oh;
	*w = aw; *h = ah;
	if ((float)aw / (float)ah > aspect) {
		*w = (int)((float)ah * aspect + 0.5f);
	} else {
		*h = (int)((float)aw / aspect + 0.5f);
	}
	*x = (aw - *w) / 2;
	*y = across ? (ah - *h > safe_top ? safe_top : ah - *h) : (ah - *h) / 2;
}

/* The hinge in force (bust_platform.hinge): Android's fold when the system reports one, else $BUST_HINGE. */
static void read_hinge(bust_platform *p, int ow, int oh)
{
#if defined(__ANDROID__)
	int h[4] = { 0, 0, 0, 0 };
	if (bust_android_hinge(h)) {
		bust_hinge_take(h, ow, oh, p->hinge, &p->hinge_across); return;
	}
#endif
	bust_hinge_parse(SDL_getenv("BUST_HINGE"), ow, oh, p->hinge, &p->hinge_across);
}

/* The picture's rectangle in an output of ow x oh drawable pixels, centred: STRETCH the whole output; FIT the largest of the
 * picture's shape (`aspect`, or the framebuffer's own when 0); INTEGER the largest whole multiple of the framebuffer's
 * height at that shape (FIT when not even one fits). */
static void picture_rect(bust_platform *p, int ow, int oh)
{
	p->pic_x = 0; p->pic_y = 0; p->pic_w = ow; p->pic_h = oh;
	p->out_w = ow; p->out_h = oh;
	float const aspect = p->aspect > 0.0f ? p->aspect : p->height > 0 ? (float)p->width / (float)p->height : 0.0f;
	if (p->fit != BUST_FIT_STRETCH && aspect > 0.0f && ow > 0 && oh > 0) {
		int w = ow, h = oh;
		if ((float)ow / (float)oh > aspect) {
			w = (int)((float)oh * aspect + 0.5f);
		} else {
			h = (int)((float)ow / aspect + 0.5f);
		}
		/* the multiples of the full frame's height: a 2D screen's base-resolution frame keeps the picture's size */
		int const ih = p->full_height > 0 ? p->full_height : p->height;
		if (p->fit == BUST_FIT_INTEGER && ih > 0 && h / ih >= 1) {
			int k = h / ih;
			h = k * ih;
			w = (int)((float)h * aspect + 0.5f);
		}
		p->pic_w = w;
		p->pic_h = h;
		p->pic_x = (ow - w) / 2;
		p->pic_y = (oh - h) / 2;
		/* an upright phone (or the app's say): the picture on top, from the first present on */
		if ((p->pic_top || (bust_platform_mobile() && oh > ow)) && h < oh) {
			p->pic_y = p->safe[1] < oh - h ? p->safe[1] : oh - h;
		}
	}
	read_hinge(p, ow, oh);
	if ((p->hinge[2] || p->hinge[3]) && aspect > 0.0f && p->fit != BUST_FIT_STRETCH) {   /* the picture before the hinge, never over the fold */
		bust_hinge_fit(p->hinge, p->hinge_across, ow, oh, aspect, p->safe[1], &p->pic_x, &p->pic_y, &p->pic_w, &p->pic_h);
	}
	/* the hinge in force, in the log whenever it or the output changes: what the layout made of the system's report */
	static int logged[6];
	int const now[6] = { p->hinge[0], p->hinge[1], p->hinge[2], p->hinge[3], ow, oh };
	if (memcmp(logged, now, sizeof now) && (p->hinge[2] || p->hinge[3] || logged[2] || logged[3])) {
		if (p->hinge[2] || p->hinge[3]) {
			fprintf(stderr, "hinge: %s at %d,%d %dx%d in %dx%d, picture %d,%d %dx%d\n", p->hinge_across ? "across" : "along",
				p->hinge[0], p->hinge[1], p->hinge[2], p->hinge[3], ow, oh, p->pic_x, p->pic_y, p->pic_w, p->pic_h);
		} else {
			fprintf(stderr, "hinge: none in %dx%d\n", ow, oh);
		}
	}
	memcpy(logged, now, sizeof now);
	int ww = ow, wh = oh;
	SDL_GetWindowSize((SDL_Window *)p->window, &ww, &wh);
	p->px_ratio_x = ww > 0 ? (float)ow / (float)ww : 1.0f;
	p->px_ratio_y = wh > 0 ? (float)oh / (float)wh : 1.0f;
}

/* A window position (in points) to framebuffer pixels; whether it is inside the picture. */
static bool window_to_frame(bust_platform const *p, float const wx, float const wy, int *const fx, int *const fy)
{
	if (p->pic_w <= 0 || p->pic_h <= 0) {
		return false;
	}
	float const dx = wx * p->px_ratio_x - (float)p->pic_x, dy = wy * p->px_ratio_y - (float)p->pic_y;
	*fx = (int)(dx * (float)p->width / (float)p->pic_w);
	*fy = (int)(dy * (float)p->height / (float)p->pic_h);
	return dx >= 0 && dy >= 0 && *fx < p->width && *fy < p->height;
}

/* A key down as a text field's editing key (util/edit_keys.h), onto the read's list: the editing keys with Ctrl and Shift
 * as held, the system's repeats too (Tab's aside), and a letter held with Ctrl alone. */
static void edit_key_event(bust_platform *const p, SDL_KeyboardEvent const *const k)
{
	static struct { SDL_Keycode sdl; int key; } const keys[] = {
		{ SDLK_BACKSPACE, BUST_EDIT_BACKSPACE }, { SDLK_DELETE, BUST_EDIT_DELETE }, { SDLK_LEFT, BUST_EDIT_LEFT },
		{ SDLK_RIGHT, BUST_EDIT_RIGHT }, { SDLK_HOME, BUST_EDIT_HOME }, { SDLK_END, BUST_EDIT_END }, { SDLK_UP, BUST_EDIT_UP },
		{ SDLK_DOWN, BUST_EDIT_DOWN }, { SDLK_PAGEUP, BUST_EDIT_PAGE_UP }, { SDLK_PAGEDOWN, BUST_EDIT_PAGE_DOWN },
		{ SDLK_TAB, BUST_EDIT_TAB },
	};
	if (k->mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) {
		return;   /* the system's shortcuts (Alt+Tab) */
	}
	int key = 0;
	for (size_t i = 0; i < BUST_ARRAY_LEN(keys); i++) {
		if (keys[i].sdl == k->key) {
			key = keys[i].key;
		}
	}
	bool const ctrl = (k->mod & SDL_KMOD_CTRL) != 0;
	if (!key && ctrl && k->key >= SDLK_A && k->key <= SDLK_Z) {
		key = 'a' + (int)(k->key - SDLK_A);
	}
	if (!key || (key == BUST_EDIT_TAB && k->repeat) || p->edit_key_count >= BUST_EDIT_KEYS_MAX) {
		return;
	}
	p->edit_keys[p->edit_key_count++] = (u16)(key | (ctrl ? BUST_EDIT_CTRL : 0) | (k->mod & SDL_KMOD_SHIFT ? BUST_EDIT_SHIFT : 0));
}

bool bust_platform_edit_key(bust_platform const *const p, int const key)
{
	for (int i = 0; i < p->edit_key_count; i++) {
		if ((p->edit_keys[i] & BUST_EDIT_KEY) == key) {
			return true;
		}
	}
	return false;
}

void bust_platform_clipboard_get(char *const out, size_t const n)
{
	if (!n) {
		return;
	}
	out[0] = 0;
	char *const text = SDL_GetClipboardText();   /* SDL's: an empty string when there is none */
	if (text) {
		snprintf(out, n, "%s", text);
		SDL_free(text);
	}
}

bool bust_platform_clipboard_set(char const *const text)
{
	if (!text) {
		return false;
	}
	if (!SDL_SetClipboardText(text)) {
		bust_warnf("clipboard: %s\n", SDL_GetError());
		return false;
	}
	return true;
}

static void mouse_at(bust_platform *p, float const wx, float const wy)
{
	p->mouse_out_x = (int)(wx * p->px_ratio_x);
	p->mouse_out_y = (int)(wy * p->px_ratio_y);
	p->mouse_in = window_to_frame(p, wx, wy, &p->mouse_x, &p->mouse_y);
}

/* A finger event: its entry found or added, its position in framebuffer pixels (SDL gives 0..1 of the window). */
static void finger_event(bust_platform *p, SDL_TouchFingerEvent const *const e, Uint32 const type)
{
	int i = 0;
	while (i < p->finger_count && p->fingers[i].id != (s64)e->fingerID) {
		i++;
	}
	if (i == p->finger_count) {
		if (type != SDL_EVENT_FINGER_DOWN || i >= BUST_FINGERS_MAX) {
			return;
		}
		p->finger_count++;
		memset(&p->fingers[i], 0, sizeof p->fingers[i]);
		p->fingers[i].id = (s64)e->fingerID;
	}
	int ww = 0, wh = 0;
	SDL_GetWindowSize((SDL_Window *)p->window, &ww, &wh);
	window_to_frame(p, e->x * (float)ww, e->y * (float)wh, &p->fingers[i].x, &p->fingers[i].y);
	if (type == SDL_EVENT_FINGER_DOWN) {
		p->fingers[i].down = true; p->fingers[i].began = true; p->touch_began = true;
	}
	if (type == SDL_EVENT_FINGER_UP) {
		p->fingers[i].down = false; p->fingers[i].ended = true;
	}
}

/* A pad as the log names it: the facts its icon rule is matched on (.claude/docs/engine/CONTROLLERS.md). */
static void log_pad(bust_pad const *const pad, int const slot)
{
	bust_log("controller %d: %s (type %s, usb %04x:%04x)", slot, pad->name, pad->type, pad->vendor, pad->product);
}

static void pump_events_inner(bust_platform *p, bool *device);

/* The events and the input state. A pass that takes longer than 30 ms is logged, with whether a controller came or went in
 * it (opening a pad can take that long, once; a pass that stalls without one points at a scan). */
static void pump_events(bust_platform *p)
{
	u64 const t0 = SDL_GetTicksNS();
	bool device = false;
	pump_events_inner(p, &device);
	u64 const ms = (SDL_GetTicksNS() - t0) / 1000000u;
	if (ms > 30) {
		bust_log("input: the event pump took %u ms%s", (unsigned)ms, device ? " (a controller was added or removed)" : "");
	}
}

/* A button pressed this soon after the focus came back is the click that brought it (the window manager's; some send the
 * focus event before the click, some after). */
#define FOCUS_CLICK_US 150000u

/* The touch simulation (bust_platform.touch_sim): true when the event is consumed here. The left button becomes finger
 * BUST_SIM_FINGER as well as the touch's left-button mouse SDL makes on a device; the rest of the mouse and the keyboard
 * are dropped, Esc being the back button. */
#define BUST_SIM_FINGER ((SDL_FingerID)0x51u)
static int g_touch_sim = -1;   /* -1: BUST_TOUCH_SIM not read yet */
void bust_platform_set_touch_sim(bool const on) { g_touch_sim = on; }
static bool sim_event(bust_platform *p, SDL_Event const *const ev)
{
	Uint32 const t = ev->type;
	if (t == SDL_EVENT_KEY_DOWN || t == SDL_EVENT_KEY_UP || t == SDL_EVENT_TEXT_INPUT) {
		if (t == SDL_EVENT_KEY_DOWN && !ev->key.repeat && ev->key.scancode == SDL_SCANCODE_ESCAPE) {
			p->back_pressed = true;
		}
		return true;
	}
	if (t == SDL_EVENT_MOUSE_WHEEL) {
		return true;
	}
	if ((t == SDL_EVENT_MOUSE_BUTTON_DOWN || t == SDL_EVENT_MOUSE_BUTTON_UP) && ev->button.button != SDL_BUTTON_LEFT) {
		return true;
	}
	if (t == SDL_EVENT_MOUSE_BUTTON_DOWN) {
		p->sim_left = true;
	}
	if (t == SDL_EVENT_MOUSE_BUTTON_UP) {
		p->sim_left = false;
	}
	if (t == SDL_EVENT_MOUSE_MOTION && !p->sim_left) {
		return true;   /* no hover on a touch screen */
	}
	if (t == SDL_EVENT_MOUSE_MOTION || t == SDL_EVENT_MOUSE_BUTTON_DOWN || t == SDL_EVENT_MOUSE_BUTTON_UP) {
		int ww = 0, wh = 0;
		SDL_GetWindowSize((SDL_Window *)p->window, &ww, &wh);
		float const x = t == SDL_EVENT_MOUSE_MOTION ? ev->motion.x : ev->button.x, y = t == SDL_EVENT_MOUSE_MOTION ? ev->motion.y : ev->button.y;
		SDL_TouchFingerEvent f;
		memset(&f, 0, sizeof f);
		f.fingerID = BUST_SIM_FINGER;
		f.x = ww > 0 ? x / (float)ww : 0.0f;
		f.y = wh > 0 ? y / (float)wh : 0.0f;
		Uint32 const ft = t == SDL_EVENT_MOUSE_BUTTON_DOWN ? SDL_EVENT_FINGER_DOWN : t == SDL_EVENT_MOUSE_BUTTON_UP ? SDL_EVENT_FINGER_UP
			: SDL_EVENT_FINGER_MOTION;
		finger_event(p, &f, ft);
	}
	return false;
}

void bust_platform_inject_mouse(bust_platform *p, int const state, int const fx, int const fy)
{
	if (!p || !p->window || p->width <= 0 || p->height <= 0 || p->pic_w <= 0 || p->pic_h <= 0) {
		return;
	}
	p->unfocused = false;   /* a script's pointer is a user's at a window in front (an off-screen one may never get the focus) */
	p->focus_at_us = 0;
	p->pointer_idle = false;   /* and a pointer moved on purpose */
	/* window_to_frame's inverse: framebuffer pixels to the window's points */
	float const wx = ((float)fx * (float)p->pic_w / (float)p->width + (float)p->pic_x) / (p->px_ratio_x > 0.0f ? p->px_ratio_x : 1.0f);
	float const wy = ((float)fy * (float)p->pic_h / (float)p->height + (float)p->pic_y) / (p->px_ratio_y > 0.0f ? p->px_ratio_y : 1.0f);
	SDL_Event e;
	memset(&e, 0, sizeof e);
	if (state == 3) {
		e.type = SDL_EVENT_MOUSE_MOTION;
		e.motion.windowID = SDL_GetWindowID((SDL_Window *)p->window);
		e.motion.x = wx; e.motion.y = wy;
		e.motion.state = SDL_BUTTON_LMASK;
	} else {
		e.type = state == 1 ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
		e.button.windowID = SDL_GetWindowID((SDL_Window *)p->window);
		e.button.button = SDL_BUTTON_LEFT;
		e.button.down = state == 1;
		e.button.clicks = 1;
		e.button.x = wx; e.button.y = wy;
	}
	SDL_PushEvent(&e);
#if BUST_MACHINE_PHONE
	{   /* a phone's touch is a finger too (SDL makes the mouse from it): the script's finger as the screen's own */
		int ww = 0, wh = 0;
		SDL_GetWindowSize((SDL_Window *)p->window, &ww, &wh);
		SDL_Event f;
		memset(&f, 0, sizeof f);
		f.type = state == 1 ? SDL_EVENT_FINGER_DOWN : state == 3 ? SDL_EVENT_FINGER_MOTION : SDL_EVENT_FINGER_UP;
		f.tfinger.touchID = 1;
		f.tfinger.fingerID = 0x51;
		f.tfinger.x = ww > 0 ? wx / (float)ww : 0.0f;
		f.tfinger.y = wh > 0 ? wy / (float)wh : 0.0f;
		f.tfinger.windowID = SDL_GetWindowID((SDL_Window *)p->window);
		SDL_PushEvent(&f);
	}
#endif
}

static void pump_events_inner(bust_platform *const p, bool *const device)
{
	SDL_Event ev;
	memset(p->keys_pressed, 0, sizeof(p->keys_pressed));
	p->text[0] = 0;
	p->edit_key_count = 0;
	p->console_key = false;
	p->mouse_moved = false;
	p->look_dx = p->look_dy = 0.0f;
	p->mouse_pressed = 0;
	p->mouse_released = 0;
	p->back_pressed = false;
	p->mouse_wheel = 0;
	p->any_event = false;
	p->touch_began = false;
	{   /* the fingers lifted last frame go; the others' flags are this frame's */
		int k = 0;
		for (int i = 0; i < p->finger_count; i++) {
			if (p->fingers[i].ended) {
				continue;
			}
			p->fingers[k] = p->fingers[i];
			p->fingers[k].began = false;
			k++;
		}
		p->finger_count = k;
	}
	{
		if (g_touch_sim < 0) {
			char const *const e = SDL_getenv("BUST_TOUCH_SIM"); g_touch_sim = e && *e && strcmp(e, "0");
		}
		if (g_touch_sim) {
			p->touch_sim = true;
		}
		int nt = 0;
		SDL_TouchID *touch = SDL_GetTouchDevices(&nt);
		SDL_free(touch);
		p->has_touch = nt > 0 || p->touch_sim;
#if BUST_MACHINE_PHONE
		p->touch_first = p->has_touch;
#else
		p->touch_first = p->touch_sim;
#endif
	}
#if SDL_PLATFORM_ANDROID
	/* the system can take an audio stream while the app is away and leave it disconnected; it is opened again on each
	 * return, in the pause state it had (the mixer's state is kept) */
	if (SDL_GetAtomicInt(&g_foreground_return)) {
		SDL_SetAtomicInt(&g_foreground_return, 0);
		bool const was_paused = p->audio && SDL_AudioStreamDevicePaused((SDL_AudioStream *)p->audio);
		close_audio(p);
		open_audio(p);   /* also where the stream failed to open before (no device at the start) */
		if (p->audio && was_paused) {
			SDL_PauseAudioStreamDevice((SDL_AudioStream *)p->audio);
		}
		if (bust_android_take_stopped()) {
			p->resumed_from_stop = true;
		}
		p->desktop_mode = bust_android_desktop_mode();
		bust_platform_reset_clock();   /* the time away is no game time */
	}
#endif
#ifdef __ANDROID__
	if (!p->audio) {
		p->out_bluetooth = false;
		p->out_asked = 0;
	}
	if (bust_android_take_outputs_changed()) {
		p->out_asked = -1;   /* a headset or a speaker came or went: asked again, whatever the stream's id was */
	}
	if (p->audio) {   /* is the output the sound goes to a Bluetooth one */
		audio_lock(p);
		int const dev = p->out_device;
		audio_unlock(p);
		if (dev != p->out_asked) {
			p->out_asked = dev;
			p->out_bluetooth = dev && bust_android_output_bluetooth(dev);
			bust_log("audio: output device %d, %s", dev, p->out_bluetooth ? "Bluetooth" : "not Bluetooth");
		}
	}
	if (bust_android_take_displays_changed()) {
		p->displays_changed = true;   /* an external display, or the presentation's surface */
	}
#endif
	u32 tap[4] = { 0, 0, 0, 0 };
	static u32 reads;
	bool const pumped = ++reads % BUST_PUMP_EVERY == 0;
	if (!pumped) {
		SDL_UpdateJoysticks();
	}
	for (;;) {
		gate_open();   /* SDL may hold this thread in here (Android, in the background): the background work runs meanwhile */
		bool const got = pumped ? SDL_PollEvent(&ev) : SDL_PeepEvents(&ev, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) > 0;
		gate_close();
		if (!got) {
			break;
		}
		Uint32 const t = ev.type;
		/* the events that draw a picture before the next game frame (a controller's axis motion streams every frame and
		 * changes nothing; its buttons are read from the polled state). A mouse motion alone waits for the next game frame:
		 * one per motion event redrew the same picture up to the draw rate (a hover follows within a game frame). */
		if (t == SDL_EVENT_KEY_DOWN || t == SDL_EVENT_KEY_UP || t == SDL_EVENT_TEXT_INPUT ||
			t == SDL_EVENT_MOUSE_BUTTON_DOWN || t == SDL_EVENT_MOUSE_BUTTON_UP || t == SDL_EVENT_MOUSE_WHEEL ||
			(t >= SDL_EVENT_WINDOW_FIRST && t <= SDL_EVENT_WINDOW_LAST) || t == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
			t == SDL_EVENT_GAMEPAD_BUTTON_UP || t == SDL_EVENT_QUIT) {
			p->any_event = true;
		}
		if (t >= SDL_EVENT_JOYSTICK_AXIS_MOTION && t < SDL_EVENT_FINGER_DOWN) {   /* the joysticks' events and the pads' */
			g_pads_stale = true;
		}
		if (t == SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED) {
			p->device_period = -1.0;   /* another device or format: its period is asked again */
		}
		if (t == SDL_EVENT_QUIT || t == SDL_EVENT_TERMINATING) {
			p->quit = true;
		}
		if (t == SDL_EVENT_DROP_FILE && ev.drop.data) {
			snprintf(p->dropped, sizeof p->dropped, "%s", ev.drop.data); p->any_event = true; continue;
		}
		if (p->touch_sim && sim_event(p, &ev)) {
			continue;
		}
#if defined(__APPLE__) && TARGET_OS_IPHONE
		/* iOS ends an app that draws with GL in the background: the loop holds here, the sound paused, until the app is
		 * back in front; the frame clock then starts over (no catch-up frames) */
		if (t == SDL_EVENT_DID_ENTER_BACKGROUND) {
			bool const was_paused = !p->audio || SDL_AudioStreamDevicePaused((SDL_AudioStream *)p->audio);
			if (!was_paused) {
				SDL_PauseAudioStreamDevice((SDL_AudioStream *)p->audio);
			}
			SDL_Event w;
			g_pads_stale = true;   /* the wait takes the pads' events with the rest */
			for (;;) {
				if (!SDL_WaitEventTimeout(&w, 100)) {
					continue;
				}
				if (w.type == SDL_EVENT_TERMINATING || w.type == SDL_EVENT_QUIT) {
					p->quit = true; break;
				}
				if (w.type == SDL_EVENT_WILL_ENTER_FOREGROUND || w.type == SDL_EVENT_DID_ENTER_FOREGROUND) {
					break;
				}
			}
			if (!was_paused) {
				SDL_ResumeAudioStreamDevice((SDL_AudioStream *)p->audio);
			}
			bust_platform_reset_clock();
			p->background = true;   /* the focus comes back with its own event */
			p->resumed_from_stop = true;
			p->any_event = true;
		}
#endif
		if (t == SDL_EVENT_FINGER_DOWN || t == SDL_EVENT_FINGER_UP || t == SDL_EVENT_FINGER_MOTION) {
			finger_event(p, &ev.tfinger, t);
			p->any_event = true;
		}
		if (t == SDL_EVENT_WINDOW_FOCUS_GAINED) {
			p->unfocused = false; p->focus_at_us = bust_platform_ticks_us();
		}
		if (t == SDL_EVENT_WINDOW_FOCUS_LOST) {
			p->unfocused = true; p->mouse_in = false;
		}
		bool const real_mouse = (t == SDL_EVENT_MOUSE_BUTTON_DOWN || t == SDL_EVENT_MOUSE_BUTTON_UP)
			&& ev.button.which != SDL_TOUCH_MOUSEID && !p->touch_sim;
		if (real_mouse && p->mouse_look) {
			continue;   /* mouse look: the buttons are the camera's, no menu's */
		}
		if (real_mouse) {   /* the focusing click: down while unfocused (its focus event can come after it) or just after */
			u32 const bit = ev.button.button == SDL_BUTTON_LEFT ? BUST_MOUSE_LEFT : ev.button.button == SDL_BUTTON_RIGHT
				? BUST_MOUSE_RIGHT : ev.button.button == SDL_BUTTON_MIDDLE ? BUST_MOUSE_MIDDLE : 0u;
			if (t == SDL_EVENT_MOUSE_BUTTON_DOWN && (p->unfocused || bust_platform_ticks_us() - p->focus_at_us < FOCUS_CLICK_US)) {
				p->mouse_swallow |= bit;
			}
			if (bit & p->mouse_swallow) {
				if (t == SDL_EVENT_MOUSE_BUTTON_UP) {
					p->mouse_swallow &= ~bit;
				}
				continue;
			}
		}
		if (p->unfocused && ev.type == SDL_EVENT_MOUSE_MOTION && ev.motion.which != SDL_TOUCH_MOUSEID && !p->touch_sim) {
			p->mouse_in = false;   /* no hover from a window in the back */
			continue;
		}
		if (p->unfocused && t == SDL_EVENT_MOUSE_WHEEL) {
			continue;
		}
		if (t == SDL_EVENT_MOUSE_MOTION && p->mouse_look && !p->unfocused && ev.motion.which != SDL_TOUCH_MOUSEID) {   /* the look's motion, no pointer */
			p->look_dx += ev.motion.xrel;
			p->look_dy += ev.motion.yrel;
			continue;
		}
		if (p->pointer_idle && t == SDL_EVENT_MOUSE_MOTION && ev.motion.which != SDL_TOUCH_MOUSEID && !p->touch_sim) {
			p->idle_travel += fabsf(ev.motion.xrel) + fabsf(ev.motion.yrel);
			if (p->idle_travel < BUST_POINTER_WAKE) {
				p->mouse_in = false; continue;
			}   /* a drift, not a move */
			p->pointer_idle = false;
		}
		if (real_mouse && t == SDL_EVENT_MOUSE_BUTTON_DOWN) {
			p->pointer_idle = false;   /* a click is on purpose */
		}
		if (t == SDL_EVENT_MOUSE_MOTION) {
			mouse_at(p, ev.motion.x, ev.motion.y);
			if (p->mouse_settle) {
				float gx = 0, gy = 0;
				SDL_GetGlobalMouseState(&gx, &gy);
				if (gx == p->settle_x && gy == p->settle_y) {
					continue;
				}
				p->mouse_settle = false;
			}
			p->mouse_moved = true;
		}
		if (t == SDL_EVENT_MOUSE_BUTTON_DOWN || t == SDL_EVENT_MOUSE_BUTTON_UP) {
			p->mouse_touch = ev.button.which == SDL_TOUCH_MOUSEID || p->touch_sim;
			int const mb = mouse_key(ev.button.button);   /* a real mouse's button as a key (bindable) */
			if (mb >= 0 && !p->mouse_touch) {
				bool const down = t == SDL_EVENT_MOUSE_BUTTON_DOWN;
				bust_key_set(p->keys_down, mb, down);
				if (down) {
					bust_key_set(p->keys_pressed, mb, true);
				}
			}
		}
		if (t == SDL_EVENT_MOUSE_BUTTON_DOWN) {
			mouse_at(p, ev.button.x, ev.button.y);
			if (ev.button.button == SDL_BUTTON_LEFT) {
				p->mouse_pressed |= BUST_MOUSE_LEFT;
			}
			if (ev.button.button == SDL_BUTTON_RIGHT) {
				p->mouse_pressed |= BUST_MOUSE_RIGHT;
			}
			if (ev.button.button == SDL_BUTTON_MIDDLE) {
				p->mouse_pressed |= BUST_MOUSE_MIDDLE;
			}
		}
		if (t == SDL_EVENT_MOUSE_BUTTON_UP) {
			if (ev.button.button == SDL_BUTTON_LEFT) {
				p->mouse_released |= BUST_MOUSE_LEFT;
			}
			if (ev.button.button == SDL_BUTTON_RIGHT) {
				p->mouse_released |= BUST_MOUSE_RIGHT;
			}
			if (ev.button.button == SDL_BUTTON_MIDDLE) {
				p->mouse_released |= BUST_MOUSE_MIDDLE;
			}
		}
		if (t == SDL_EVENT_KEY_DOWN && ev.key.scancode == SDL_SCANCODE_AC_BACK) {
			p->back_pressed = true; continue;
		}
		if (t == SDL_EVENT_MOUSE_WHEEL) {
			int const y = ev.wheel.integer_y;
			p->mouse_wheel += ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -y : y;
		}
		/* The controllers: a pad plugged in, unplugged, or remapped. The events carry the joystick instance id, so the list
		 * is current with no polling at all. */
		if (t == SDL_EVENT_GAMEPAD_ADDED || t == SDL_EVENT_GAMEPAD_REMOVED || t == SDL_EVENT_JOYSTICK_ADDED || t == SDL_EVENT_JOYSTICK_REMOVED) {
			*device = true;
		}
		if ((t == SDL_EVENT_GAMEPAD_ADDED || t == SDL_EVENT_GAMEPAD_REMOVED || t == SDL_EVENT_GAMEPAD_REMAPPED)
			&& bust_pad_event(&p->pads, (int)t, (s32)ev.gdevice.which) && t != SDL_EVENT_GAMEPAD_REMOVED) {
			int const k = bust_pad_slot_of(&p->pads, (s32)ev.gdevice.which);
			if (k >= 0) {
				log_pad(&p->pads.pads[k], k);
			}
		}
		if (t == SDL_EVENT_TEXT_INPUT) {   /* a paste too: what fits, cut at a character's start (the names take 10) */
			size_t const n = strlen(p->text), room = sizeof p->text - 1 - n;
			size_t k = strlen(ev.text.text);
			if (k > room) {
				k = room;
				while (k > 0 && ((u8)ev.text.text[k] & 0xc0) == 0x80) {
					k--;
				}
			}
			memcpy(p->text + n, ev.text.text, k);
			p->text[n + k] = 0;
		}
		if (t == SDL_EVENT_KEY_DOWN) {
			edit_key_event(p, &ev.key);
			/* the console's key: the one under Esc whatever it types (` US, \ Portuguese, ^ German, ² French) */
			if (ev.key.scancode == SDL_SCANCODE_GRAVE && !ev.key.repeat && !(ev.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) {
				p->console_key = true;
			}
		}
		/* a controller button down: kept as pressed for this read even when it is up again by the polled state below (a tap
		 * between two reads would be lost) */
		if (t == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
			int const slot = bust_pad_slot_of(&p->pads, (s32)ev.gbutton.which);
			if (slot >= 0 && slot < 4) {
				tap[slot] |= bust_pad_button_bit(ev.gbutton.button);
			}
		}
		if (t == SDL_EVENT_KEY_DOWN || t == SDL_EVENT_KEY_UP) {
			/* The raw key code goes to the settings' input map; the
			 * direct button mask stays for the default map. A press is
			 * the key's first down event: the system's auto-repeat is
			 * not one (the game repeats on its own timers). */
			int const kc = key_code(&ev.key);
			bool in = kc >= 0 && kc < (int)sizeof(p->keys_pressed) * 8;
			/* a chord (Ctrl, Alt or Super held with another key) is a shortcut: the PC ones here, the key itself not the
			 * game's (Alt+Enter must not confirm the menu row as Enter alone) */
			bool const modifier = ev.key.scancode >= SDL_SCANCODE_LCTRL && ev.key.scancode <= SDL_SCANCODE_RGUI;
			SDL_Keymod const chord = ev.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI);
			if (t == SDL_EVENT_KEY_DOWN && chord && !modifier) {
				in = false;
				if (!ev.key.repeat && (chord & SDL_KMOD_ALT) && !(chord & (SDL_KMOD_CTRL | SDL_KMOD_GUI))) {
					if (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER) {
						p->fullscreen_toggle = true;
					} else if (ev.key.key == SDLK_F4) {
						p->quit = true;
					}
				}
			}
			if (t == SDL_EVENT_KEY_DOWN) {
				if (in) {
					bust_key_set(p->keys_down, kc, true);
				}
				if (!ev.key.repeat && in) {
					bust_key_set(p->keys_pressed, kc, true);
				}
			} else if (in) {
				bust_key_set(p->keys_down, kc, false);
			}
		}
		/* Keys released while the window is not focused never send their up event. */
		/* a key or a button reaches only the focused window: the window is in front (the focus event can come after the
		 * click that brought it, and a freeze reading that click would drop it) */
		bool const was_bg = p->background;
		if (t == SDL_EVENT_KEY_DOWN || t == SDL_EVENT_MOUSE_BUTTON_DOWN || t == SDL_EVENT_TEXT_INPUT || t == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
			p->background = false;
		}
		if (t == SDL_EVENT_WINDOW_FOCUS_GAINED || t == SDL_EVENT_WINDOW_RESTORED || t == SDL_EVENT_WINDOW_SHOWN) {
			p->background = false;
#ifdef __ANDROID__
			bust_android_set_frame_rate(p->window, p->render_rate);   /* a surface made again takes no rate of the old one's */
#endif
		}
		if (t == SDL_EVENT_WINDOW_FOCUS_LOST || t == SDL_EVENT_WINDOW_MINIMIZED || t == SDL_EVENT_WINDOW_HIDDEN) {
			p->background = true;
		}
		if (p->background != was_bg) {   /* which event moved the window in or out of the background (event 0x%x: SDL_EventType) */
			bust_log("window: %s (event 0x%x)", p->background ? "background" : "foreground", (unsigned)t);
		}
		if ((t >= SDL_EVENT_DISPLAY_FIRST && t <= SDL_EVENT_DISPLAY_LAST) || t == SDL_EVENT_WINDOW_DISPLAY_CHANGED) {
			p->displays_changed = true;
		}
#ifdef __ANDROID__
		/* a window entering or leaving a free-form or split mode is resized */
		if (t == SDL_EVENT_WINDOW_RESIZED || t == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || t == SDL_EVENT_WINDOW_FOCUS_GAINED) {
			bool const d = bust_android_desktop_mode();
			if (d != p->desktop_mode) {
				p->desktop_mode = d; p->displays_changed = true;
			}
		}
#endif
		if (t == SDL_EVENT_WINDOW_FOCUS_LOST) {
			memset(p->keys_down, 0, sizeof(p->keys_down));
		}
	}
	{
		SDL_MouseButtonFlags const b = SDL_GetMouseState(NULL, NULL);
		p->mouse_held = (b & SDL_BUTTON_MASK(SDL_BUTTON_LEFT) ? BUST_MOUSE_LEFT : 0u) | (b & SDL_BUTTON_MASK(SDL_BUTTON_RIGHT) ? BUST_MOUSE_RIGHT : 0u) |
			(b & SDL_BUTTON_MASK(SDL_BUTTON_MIDDLE) ? BUST_MOUSE_MIDDLE : 0u);
		p->mouse_swallow &= p->mouse_held;   /* a swallowed button released outside the window sends no up event here */
		p->mouse_held &= ~p->mouse_swallow;
		if (p->touch_sim) {
			p->mouse_held = p->sim_left ? BUST_MOUSE_LEFT : 0u;
		}
	}
	/* The controllers' state after the events, and the previous one for the edges. */
	for (int i = 0; i < 4; i++) {
		if (g_pads_stale) {
			p->ctrl_polled[i] = bust_pad_buttons_of(&p->pads, i);
		}
		p->ctrl_prev[i] = p->ctrl_held[i];
		p->ctrl_held[i] = p->ctrl_polled[i] | tap[i];
		if (p->ctrl_held[i] & ~p->ctrl_prev[i]) {
			bust_pad_used(&p->pads, i);
		}
	}
	g_pads_stale = false;
}

void bust_platform_poll_input(bust_platform *const p)
{
	if (p) {
		pump_events(p);
	}
}

/* The types are looked for over the whole queue, not among its first events: a pad in use leaves dozens of its motion
 * events queued when the window loses focus, and a quit or a close request behind them was never seen by the background
 * freeze, which reads nothing (the game stayed frozen, closed by no window button and no SIGTERM). */
bool bust_platform_input_pending(bust_platform const *const p)
{
	(void)p;
	gate_open();
	SDL_PumpEvents();
	gate_close();
	return SDL_HasEvent(SDL_EVENT_QUIT) || SDL_HasEvents(SDL_EVENT_WINDOW_FIRST, SDL_EVENT_WINDOW_LAST) ||
		SDL_HasEvents(SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP) || SDL_HasEvent(SDL_EVENT_TEXT_INPUT) ||
		SDL_HasEvents(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_BUTTON_UP) || SDL_HasEvent(SDL_EVENT_MOUSE_WHEEL) ||
		SDL_HasEvents(SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_EVENT_GAMEPAD_BUTTON_UP) ||
		SDL_HasEvents(SDL_EVENT_GAMEPAD_ADDED, SDL_EVENT_GAMEPAD_REMOVED);
}

void bust_platform_drop_motion(bust_platform const *const p)
{
	(void)p;
	g_pads_stale = true;
	SDL_FlushEvent(SDL_EVENT_MOUSE_MOTION);
	SDL_FlushEvents(SDL_EVENT_JOYSTICK_AXIS_MOTION, SDL_EVENT_JOYSTICK_HAT_MOTION);
	SDL_FlushEvent(SDL_EVENT_JOYSTICK_UPDATE_COMPLETE);
	SDL_FlushEvent(SDL_EVENT_GAMEPAD_AXIS_MOTION);
	SDL_FlushEvents(SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN, SDL_EVENT_GAMEPAD_SENSOR_UPDATE);
	SDL_FlushEvent(SDL_EVENT_GAMEPAD_UPDATE_COMPLETE);
	SDL_FlushEvent(SDL_EVENT_SENSOR_UPDATE);
}

void bust_platform_set_audio_paused(bust_platform *const p, bool const paused)
{
	if (!p->audio) {
		return;
	}
	if (paused) {
		SDL_PauseAudioStreamDevice((SDL_AudioStream *)p->audio);
	} else {
		SDL_ResumeAudioStreamDevice((SDL_AudioStream *)p->audio);
	}
}

void bust_platform_present_times(bust_platform *p, u64 out[3])
{
	out[0] = p->t_upload; out[1] = p->t_copy; out[2] = p->t_flip;
	p->t_upload = p->t_copy = p->t_flip = 0;
}

/* The streaming texture this present uploads into: `texture` and the ring's, in turn. */
static SDL_Texture *present_texture(bust_platform *p)
{
	if (!p->ring_size) {
		char const *const e = getenv("BUST_PRESENT_TEXTURES");
		int const n = e && *e ? atoi(e) : 3;
		p->ring_size = n < 1 ? 1 : n > 3 ? 3 : n;
	}
	int i = p->ring_next;
	p->ring_next = (i + 1) % p->ring_size;
	if (i == 0) {
		return (SDL_Texture *)p->texture;
	}
	i--;
	if (!p->ring[i] || p->ring_w[i] != p->width || p->ring_h[i] != p->height) {
		if (p->ring[i]) {
			SDL_DestroyTexture((SDL_Texture *)p->ring[i]);
		}
		p->ring[i] = frame_texture((SDL_Renderer *)p->renderer, p->width, p->height, p->scale_mode);
		p->ring_w[i] = p->width;
		p->ring_h[i] = p->height;
		if (!p->ring[i]) {
			return (SDL_Texture *)p->texture;
		}
	}
	return (SDL_Texture *)p->ring[i];
}

void bust_platform_present(bust_platform *p, u32 const *const pixels)
{
	pump_events(p);
	u64 const t0 = bust_platform_micros();
	SDL_Texture *const tex = present_texture(p);
	SDL_UpdateTexture(tex, NULL, pixels, p->width * (int)sizeof(u32));
	u64 const t1 = bust_platform_micros();
	SDL_RenderClear((SDL_Renderer *)p->renderer);
	{
		int ow = p->window_width, oh = p->window_height;
		SDL_GetCurrentRenderOutputSize((SDL_Renderer *)p->renderer, &ow, &oh);
		window_frame(p, ow, oh);
		picture_rect(p, ow, oh);
	}
	{
		SDL_FRect const dst = { (float)p->pic_x, (float)p->pic_y, (float)p->pic_w, (float)p->pic_h };
		SDL_Renderer *rd = (SDL_Renderer *)p->renderer;
		/* LINEAR at 2x and more: the frame by whole pixels to the largest multiple that fits, then the bilinear stretch over
		 * the rest only (a 512 x 256 frame stretched 2.8x bilinearly in one step is a blur) */
		int const k = p->width > 0 && p->height > 0 ? (p->pic_w / p->width < p->pic_h / p->height ? p->pic_w / p->width : p->pic_h / p->height) : 0;
		bool const sharp = p->scale_mode == BUST_SCALE_LINEAR && k >= 2;
		if (sharp && (!p->sharp || p->sharp_w != k * p->width || p->sharp_h != k * p->height)) {
			if (p->sharp) {
				SDL_DestroyTexture((SDL_Texture *)p->sharp);
			}
			p->sharp = SDL_CreateTexture(rd, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, k * p->width, k * p->height);
			p->sharp_w = k * p->width;
			p->sharp_h = k * p->height;
			if (p->sharp) {
				SDL_SetTextureScaleMode((SDL_Texture *)p->sharp, SDL_SCALEMODE_LINEAR);
			}
		}
		if (sharp && p->sharp && SDL_SetRenderTarget(rd, (SDL_Texture *)p->sharp)) {
			SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
			SDL_RenderTexture(rd, tex, NULL, NULL);
			SDL_SetRenderTarget(rd, NULL);
			SDL_RenderTexture(rd, (SDL_Texture *)p->sharp, NULL, &dst);
			SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
		} else {
			SDL_RenderTexture(rd, tex, NULL, &dst);
		}
	}
	u64 const t2 = bust_platform_micros();
	SDL_RenderPresent((SDL_Renderer *)p->renderer);
	u64 const t3 = bust_platform_micros();
	p->t_upload += t1 - t0;
	p->t_copy += t2 - t1;
	p->t_flip += t3 - t2;
}

void bust_platform_present_sized(bust_platform *const p, u32 const *const pixels, int const w, int const h)
{
	if (!p || !pixels || w <= 0 || h <= 0) {
		return;
	}
	if (w == p->width && h == p->height) {
		bust_platform_present(p, pixels); return;
	}
	pump_events(p);
	SDL_Renderer *rd = (SDL_Renderer *)p->renderer;
	u64 const t0 = bust_platform_micros();
	if (!p->sized || p->sized_w != w || p->sized_h != h) {
		if (p->sized) {
			SDL_DestroyTexture((SDL_Texture *)p->sized);
		}
		p->sized = frame_texture(rd, w, h, BUST_SCALE_NEAREST);
		p->sized_w = w;
		p->sized_h = h;
		if (!p->sized) {
			return;
		}
	}
	SDL_UpdateTexture((SDL_Texture *)p->sized, NULL, pixels, w * (int)sizeof(u32));
	u64 const t1 = bust_platform_micros();
	SDL_RenderClear(rd);
	int ow = p->window_width, oh = p->window_height;
	SDL_GetCurrentRenderOutputSize(rd, &ow, &oh);
	window_frame(p, ow, oh);
	picture_rect(p, ow, oh);
	SDL_FRect const dst = { (float)p->pic_x, (float)p->pic_y, (float)p->pic_w, (float)p->pic_h };
	SDL_RenderTexture(rd, (SDL_Texture *)p->sized, NULL, &dst);
	u64 const t2 = bust_platform_micros();
	SDL_RenderPresent(rd);
	u64 const t3 = bust_platform_micros();
	p->t_upload += t1 - t0;
	p->t_copy += t2 - t1;
	p->t_flip += t3 - t2;
}

static void apply_scale_mode(bust_platform *p);

void bust_platform_set_scale_mode(bust_platform *const p, int const mode)
{
	if (!p) {
		return;
	}
	if (mode < 0 || mode > BUST_SCALE_LINEAR) {
		return;
	}
	p->user_scale_mode = mode;
	apply_scale_mode(p);
}

void bust_platform_set_flat(bust_platform *const p, bool const flat)
{
	if (!p || p->flat == flat) {
		return;
	}
	p->flat = flat;
	apply_scale_mode(p);
}

static void apply_scale_mode(bust_platform *const p)
{
	int const mode = p->flat ? BUST_SCALE_NEAREST : p->user_scale_mode;
	p->scale_mode = mode;
	if (!p->renderer) {
		return;
	}
	/* The linear mode asks the renderer to filter the stretch; the
	 * nearest mode asks it not to. */
	SDL_ScaleMode const sm = mode == BUST_SCALE_LINEAR ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST;
	SDL_SetTextureScaleMode((SDL_Texture *)p->texture, sm);
	for (int i = 0; i < 2; i++) {
		if (p->ring[i]) {
			SDL_SetTextureScaleMode((SDL_Texture *)p->ring[i], sm);
		}
	}
}

void bust_platform_set_aspect(bust_platform *const p, float const aspect)
{
	if (p) {
		p->aspect = aspect > 0.0f ? aspect : 0.0f;
	}
}

void bust_platform_set_vsync(bust_platform *const p, int const on)
{
	if (!p) {
		return;
	}
	p->vsync = on;
	if (p->gl_context) {
		SDL_GL_SetSwapInterval(on ? 1 : 0);
	}
	if (!p->renderer) {
		return;
	}
	SDL_SetRenderVSync((SDL_Renderer *)p->renderer, on ? 1 : 0);
}


void bust_platform_pointer_idle(bust_platform *const p)
{
	if (!p || p->pointer_idle) {
		return;
	}
	p->pointer_idle = true;
	p->idle_travel = 0.0f;
	p->mouse_in = false;
}

void bust_platform_show_cursor(bust_platform const *const p, bool const on)
{
	static int shown = -1;
	if (!p || shown == (int)on) {
		return;
	}
	shown = on;
	if (on) {
		SDL_ShowCursor();
	} else {
		SDL_HideCursor();
	}
}

void bust_platform_set_mouse_look(bust_platform *const p, bool const on)
{
	if (!p || p->mouse_look == on) {
		return;
	}
	if (p->window && !SDL_SetWindowRelativeMouseMode((SDL_Window *)p->window, on)) {
		return;
	}
	p->mouse_look = on;
	p->look_dx = p->look_dy = 0.0f;
}

bool bust_platform_quit(bust_platform const *const p) { return p->quit; }
u32 bust_platform_ticks(void) { return (u32)SDL_GetTicks(); }

u64 bust_platform_ticks_us(void) { return (u64)(SDL_GetTicksNS() / 1000u); }
u64 bust_platform_micros(void)
{
	/* nanoseconds since SDL's start (counter * 1000000 / frequency overflows: the frame wait would sleep for hours) */
	return SDL_GetTicksNS() / 1000u;
}
void bust_platform_delay(u32 const ms) { SDL_Delay(ms); }

void bust_platform_close(bust_platform *const p)
{
	close_audio(p);
	bust_mixer_free(&p->mix);
	if (p->gl_context) {
		SDL_GL_DestroyContext((SDL_GLContext)p->gl_context);
	}
	if (p->texture) {
		SDL_DestroyTexture((SDL_Texture *)p->texture);
	}
	p->sharp = p->ring[0] = p->ring[1] = p->sized = NULL;   /* the renderer frees its textures */
	if (p->renderer) {
		SDL_DestroyRenderer((SDL_Renderer *)p->renderer);
	}
	if (p->window) {
		SDL_DestroyWindow((SDL_Window *)p->window);
	}
	SDL_Quit();
	memset(p, 0, sizeof(*p));
}

/* The device's lock, when there is a device. */
static void audio_lock(bust_platform *const p)
{
	if (p->audio) {
		SDL_LockAudioStream((SDL_AudioStream *)p->audio);
	}
}

static void audio_unlock(bust_platform *const p)
{
	if (p->audio) {
		SDL_UnlockAudioStream((SDL_AudioStream *)p->audio);
	}
}

/* Copies the clip and starts it; the buffer it displaces is freed off the lock. */
static void play(bust_platform *const p, int const slot, s16 const *const pcm, u32 const frames, u32 const rate, bool const stereo,
	s32 const loop_start, int const vol_l, int const vol_r)
{
	if (!p || !p->audio || !pcm || !frames) {
		return;
	}
	size_t const n = (size_t)frames * (stereo ? 2 : 1);
	s16 *const copy = malloc(n * sizeof(s16));
	if (!copy) {
		return;
	}
	memcpy(copy, pcm, n * sizeof(s16));
	audio_lock(p);
	void *const old = bust_mixer_play(&p->mix, slot, copy, frames, rate, stereo, loop_start, vol_l, vol_r);
	audio_unlock(p);
	free(old);
}

void bust_platform_play_vag(bust_platform *const p, int const slot, u8 const *const vag, u32 const size, u32 const frames, u32 const rate,
	s32 const loop_start, int const vol_l, int const vol_r)
{
	if (!p || !p->audio || !vag || !size || !frames) {
		return;
	}
	u8 *const copy = malloc(size);
	if (!copy) {
		return;
	}
	memcpy(copy, vag, size);
	audio_lock(p);
	void *const old = bust_mixer_play_vag(&p->mix, slot, copy, size, frames, rate, loop_start, vol_l, vol_r);
	audio_unlock(p);
	free(old);
}

void bust_platform_play_slot(bust_platform *const p, int const slot, s16 const *const pcm, u32 const frames, u32 const rate,
	int volume)
{
	play(p, slot, pcm, frames, rate, false, -1, volume, volume);
}

void bust_platform_play_stereo(bust_platform *const p, int const slot, s16 const *const pcm, u32 const frames, u32 const rate,
	int volume)
{
	play(p, slot, pcm, frames, rate, true, -1, volume, volume);
}

void bust_platform_play_voice(bust_platform *const p, int const slot, s16 const *const pcm, u32 const frames, u32 const rate,
	s32 const loop_start, int const vol_l, int const vol_r)
{
	play(p, slot, pcm, frames, rate, false, loop_start, vol_l, vol_r);
}

void bust_platform_play_stream(bust_platform *const p, int const slot, bust_mixer_stream_fn const read, void *const user, u32 const rate,
	int const volume)
{
	if (!p || !p->audio || !read) {
		return;
	}
	audio_lock(p);
	void *const old = bust_mixer_play_stream(&p->mix, slot, read, user, rate, volume, volume);
	audio_unlock(p);
	free(old);
}

void bust_platform_set_slot_volume(bust_platform *const p, int const slot, int const vol_l, int const vol_r)
{
	if (!p) {
		return;
	}
	audio_lock(p);
	bust_mixer_set_slot_volume(&p->mix, slot, vol_l, vol_r);
	audio_unlock(p);
}

void bust_platform_stop_slot(bust_platform *const p, int const slot)
{
	if (!p) {
		return;
	}
	audio_lock(p);
	bust_mixer_stop_slot(&p->mix, slot);
	audio_unlock(p);
}

bool bust_platform_slot_playing(bust_platform *const p, int const slot)
{
	if (!p) {
		return false;
	}
	audio_lock(p);
	int const n = bust_mixer_active(&p->mix, slot);
	audio_unlock(p);
	return n > 0;
}

void bust_platform_set_audio_hold(bust_platform *const p, int const hold, int const duck)
{
	if (!p || (p->mix.hold == hold && p->mix.duck == duck)) {
		return;
	}
	audio_lock(p);
	bust_mixer_set_hold(&p->mix, hold, duck);
	audio_unlock(p);
}

void bust_platform_stop_voices(bust_platform *const p)
{
	if (!p) {
		return;
	}
	audio_lock(p);
	bust_mixer_stop_voices(&p->mix);
	audio_unlock(p);
}

void bust_platform_play(bust_platform *const p, s16 const *const pcm, u32 frames, u32 rate,
	int volume)
{
	bust_platform_play_slot(p, -1, pcm, frames, rate, volume);
}

/* The music player's lock: its main-thread calls take the audio device's. */
static void music_hook(void *const user, struct bust_music *const m, int const op)
{
	bust_platform *const p = (bust_platform *)user;
	if (op == BUST_MUSIC_LOCK) {
		audio_lock(p); return;
	}
	if (op == BUST_MUSIC_UNLOCK) {
		audio_unlock(p); return;
	}
	audio_lock(p);
	if (p->mix.music == m) {
		bust_mixer_set_music(&p->mix, NULL);
	}
	audio_unlock(p);
}

double bust_platform_output_latency(bust_platform *const p)
{
	if (!p || !p->audio) {
		return 0.0;
	}
	SDL_AudioStream *const st = (SDL_AudioStream *)p->audio;
	/* what SDL still holds of the mixer's output, then the device's buffer (two of its periods, inferred: SDL's backends
	 * double-buffer); the system's own share past the device (a sound server, the hardware) is not visible here */
	int const queued = SDL_GetAudioStreamQueued(st);
	double s = queued > 0 ? (double)queued / (2.0 * sizeof(s16) * BUST_AUDIO_RATE) : 0.0;
#ifdef __ANDROID__
	audio_lock(p);
	double const dl = p->device_latency;
	audio_unlock(p);
	if (dl >= 0.0) {
		return s + dl;   /* AAudio's own: everything from the device's buffer to the speaker */
	}
#endif
	/* Asked once and again when the device's format changes (bust_platform's event loop), not at every call: the question
	 * takes the device's lock, which a backend whose output call blocks (the PSP's) holds for a whole period, and the
	 * round asks at every game frame. */
	if (p->device_period < 0.0) {
		SDL_AudioSpec spec;
		int frames = 0;
		SDL_AudioDeviceID const dev = SDL_GetAudioStreamDevice(st);
		p->device_period = dev && SDL_GetAudioDeviceFormat(dev, &spec, &frames) && spec.freq > 0 && frames > 0 ? 2.0 * frames / spec.freq : 0.0;
	}
	return s + p->device_period;
}

double bust_platform_video_latency(bust_platform const *const p)
{
	/* a picture drawn now is presented at the next pass and shown at the vertical blank after it: about one and a half
	 * refreshes (inferred from the loop's order: draw, then the next pass's present) */
	int const hz = p && p->render_rate > 0 ? p->render_rate : 60;   /* MAX (0): a refresh taken as 60 Hz */
	return 1.5 / hz;
}

double bust_platform_input_latency(bust_platform const *const p)
{
	/* a press waits for the next pass's read: half a pass on average; a touch screen's events come a refresh later
	 * (inferred: the systems batch touches to the display's rate) */
	int const hz = p && p->render_rate > 0 ? p->render_rate : 60;   /* MAX (0): a refresh taken as 60 Hz */
	return (0.5 + (p && p->touch_first ? 1.0 : 0.0)) / hz;
}

bool bust_platform_music_heard(bust_platform *const p, double *const seconds)
{
	if (!p || !p->audio || !p->mix.music) {
		return false;
	}
	audio_lock(p);
	double const pos = p->cb_music_pos;
	u64 const at = p->cb_ns;
	audio_unlock(p);
	if (pos < 0.0 || !at) {
		return false;
	}
	/* the position written at the last callback, gone on at the wall clock's pace (the device plays in real time), less
	 * what is still between the mixer and the speaker */
	double since = (double)(SDL_GetTicksNS() - at) / 1e9;
	if (since > 0.25) {
		since = 0.25;   /* a callback that stopped coming (a paused device): no runaway */
	}
	*seconds = pos + since - bust_platform_sound_lag(p);
	return true;
}

double bust_platform_sound_lag(bust_platform *const p)
{
	return bust_platform_output_latency(p) + (p && bust_platform_bluetooth(p) ? p->bt_delay : 0.0);
}

bool bust_platform_bluetooth(bust_platform const *const p)
{
	static int forced = -1;   /* BUST_BLUETOOTH=1: a desktop run takes its output for a Bluetooth one (tests) */
	if (forced < 0) {
		char const *const e = SDL_getenv("BUST_BLUETOOTH");
		forced = e && *e && strcmp(e, "0");
	}
	return forced || (p && p->out_bluetooth);
}

bool bust_platform_tells_bluetooth(void)
{
#ifdef __ANDROID__
	return true;
#else
	return bust_platform_bluetooth(NULL);
#endif
}

void bust_platform_set_bluetooth_delay(bust_platform *const p, int const ms)
{
	if (p) {
		p->bt_delay = ms / 1000.0;
	}
}

void bust_platform_set_music(bust_platform *const p, struct bust_music *const music)
{
	if (!p) {
		return;
	}
	if (music) {
		bust_music_set_hook(music, music_hook, p);
	}
	audio_lock(p);
	bust_mixer_set_music(&p->mix, music);
	/* the last callback's position was the song before (a retry restarts the same stream): none until the next callback,
	 * or the round's clock would follow it forward and then wait for the new song to reach it */
	p->cb_music_pos = -1.0;
	p->cb_ns = 0;
	audio_unlock(p);
}

void bust_platform_set_music_volume(bust_platform *const p, int volume)
{
	if (!p) {
		return;
	}
	if (volume < 0) {
		volume = 0;
	}
	if (volume > 128) {
		volume = 128;
	}
	p->mix.music_volume = volume;
}

void bust_platform_set_music_speed(bust_platform *const p, double const speed)
{
	/* the mixer's own unit (2^-24); a speed is 1 or a little under (netpace.h), or 0 for a song held still */
	u32 const units = speed <= 0.0 ? 0u : speed >= 2.0 ? 2u * BUST_MIXER_SPEED_ONE : (u32)(speed * BUST_MIXER_SPEED_ONE + 0.5);
	if (p && p->mix.music_speed != units) {
		audio_lock(p);
		p->mix.music_speed = units;
		audio_unlock(p);
	}
}

void bust_platform_set_gains(bust_platform *const p, int const music, int const sfx)
{
	if (!p) {
		return;
	}
	p->mix.music_gain = music < 0 ? 0 : music > 100 ? 100 : music;
	p->mix.sfx_gain = sfx < 0 ? 0 : sfx > 100 ? 100 : sfx;
}

void bust_platform_set_hush(bust_platform *const p, bool const hush)
{
	if (p) {
		p->mix.hush = hush;
	}
}

void bust_platform_set_mono(bust_platform *const p, bool const mono)
{
	if (p) {
		p->mix.mono = mono;
	}
}

void bust_platform_set_render_rate(bust_platform *const p, int rate)
{
	if (!p) {
		return;
	}
	if (rate < 0) {
		rate = 0;
	}
	p->render_rate = rate;
#ifdef __ANDROID__
	bust_android_set_frame_rate(p->window, rate);
#endif
}

int bust_platform_render_rate(bust_platform const *const p)
{
	return p ? p->render_rate : BUST_FRAME_RATE;
}

void bust_platform_lock_to_game_rate(bust_platform *const p, int const on)
{
	if (!p) {
		return;
	}
	p->lock_to_game_rate = on ? 1 : 0;
}

/* the draws' next deadline, the game clock's last whole frame and the last blank's time (bust_platform_reset_clock
 * zeroes them) */
static u64 next_us;
static f64 last_game;
static f32 game_frac;   /* the part of a game frame passed since the last whole one, at the last wait */
static u64 blank_at;
f32 bust_platform_game_fraction(void) { return game_frac; }

void bust_platform_reset_clock(void) { next_us = 0; last_game = 0.0; game_frac = 0.0f; blank_at = 0; }

void bust_platform_blank_at(u64 const us) { blank_at = us; }

int bust_platform_wait_frame(bust_platform *const p)
{
	if (!p) {
		return 1;
	}

	/* The game's clock is the original's: the console's vblank, 49.75 frames a second (59.82 on NTSC-U). The *render*
	 * rate is the player's choice, and the game advances by whole game
	 * frames, so the battle's beat clock keeps the original's timing
	 * whatever the display does. */
	f64 const game_period = 1e6 / BUST_TICK_HZ;   /* microseconds, fractional: the console's vblank (game/beat.h) */
	/* The draws are paced in microseconds: whole milliseconds made 144 Hz a 6 ms period (166 draws a second). */
	u64 render_us = (u64)(game_period + 0.5);
	if (p->lock_to_game_rate) {
		/* Locked: one draw per game frame, so the draws are paced at the game's own rate whatever the render rate says
		 * (pacing them at another rate would run the game faster or slower). */
	} else if (p->render_rate == BUST_RENDER_UNLIMITED || p->blank_paced) {
		/* As fast as the machine can, or as the screen's blanks let the passes go: the game still advances on
		 * its own clock, so the beat does not speed up. */
		render_us = 0;
	} else if (p->render_rate > 0) {
		render_us = 1000000u / (u64)p->render_rate;
	}

	/* The deadlines advance by whole periods from the last one, so the time spent drawing is inside the period, not added
	 * to it. (A reset to `now` whenever the deadline has passed would run on every frame, as the deadline just waited for is
	 * always past: the period would become the period plus the frame's work, 44 draws a second at 50 Hz with 3 ms of work and
	 * fewer the heavier the screen.) Only a frame more than a whole period late moves the clock to now, without a burst
	 * of catch-up frames. */
	u64 const now_us = bust_platform_micros();
	if (render_us) {
		next_us = bust_pace_next(next_us, now_us, render_us);
		p->frame_late = next_us <= now_us;
		bust_debugd_wait(now_us, next_us, render_us);
		/* Sleep until shortly before the frame is due, then yield until it is: a sleep for the whole wait oversleeps by a
		 * scheduler slice (often 4..20 ms) when other processes keep the cores busy, and the draws stutter. With a
		 * nanosecond sleep the yield is the last 0.2 ms; with SDL's millisecond one, the last 2 ms (at 144 Hz that spin
		 * is 29% of a core). */
#if defined(__unix__) || defined(__APPLE__)
		if (next_us > now_us + 200) {
			u64 const d = next_us - now_us - 200;
			struct timespec const ts = { (time_t)(d / 1000000u), (long)(d % 1000000u) * 1000 };
			nanosleep(&ts, NULL);
		}
#else
		if (next_us > now_us + 2000) {
			SDL_Delay((u32)((next_us - now_us - 2000) / 1000));
		}
#endif
		while (bust_platform_micros() < next_us) {
			SDL_Delay(0);
		}
	} else {
		/* Uncapped: give the machine a moment, but do not wait a
		 * whole frame. A pass that slept until a blank has given it (where threads of one priority run until they
		 * wait, a pass that is late for its blank is the only one the others would wait behind). */
		if (!(p->blank_paced && p->blank_slept)) {
			SDL_Delay(0);
		}
		p->blank_slept = false;
		next_us = 0;
		p->frame_late = false;   /* no rate to be late for */
	}
	/* How many game frames passed. The game clock is a separate
	 * accumulator, so the beat keeps the original's timing. */
	/* The game's frames always come from the clock, locked or not: tying them to the draws ran the game at the draw rate
	 * (4.4x fast when the 50 Hz setting reached here as "unlimited", and slow whenever a draw and a vsync'd present took
	 * longer than a game frame). The lock only paces the draws (above).
	 * Paced by the screen's blanks, the clock is read as of the blank the pass follows (bust_platform_blank_at), the same
	 * for the passes run back to back after it (util/pace.h bust_pace_game_frames). */
	u64 const now = p->blank_paced && blank_at ? blank_at : bust_platform_micros();
	return bust_pace_game_frames(&last_game, now, game_period, &game_frac);
}

/* ── Controllers ──────────────────────────────────────────────────────────── */

int bust_platform_open_controllers(bust_platform *const p)
{
	if (!p) {
		return 0;
	}
	return bust_pad_open(&p->pads);
}

void bust_platform_close_controllers(bust_platform *const p)
{
	if (!p) {
		return;
	}
	bust_pad_close(&p->pads);
}

u32 bust_platform_controller_buttons_of(bust_platform const *const p, int const index)
{
	if (!p || index < 0 || index >= 4) {
		return 0;
	}
	return p->ctrl_held[index] & ~p->ctrl_prev[index];
}

u32 bust_platform_controller_buttons(bust_platform const *const p)
{
	u32 out = 0;
	for (int i = 0; i < 4; i++) {
		out |= bust_platform_controller_buttons_of(p, i);
	}
	return out;
}

u32 bust_platform_controller_held_of(bust_platform const *const p, int const index)
{
	if (!p || index < 0 || index >= 4) {
		return 0;
	}
	return p->ctrl_held[index];
}

u32 bust_platform_controller_held(bust_platform const *const p)
{
	u32 out = 0;
	for (int i = 0; i < 4; i++) {
		out |= bust_platform_controller_held_of(p, i);
	}
	return out;
}

int bust_platform_controller_count(bust_platform const *const p) { return p ? p->pads.count : 0; }

bool bust_platform_has_keyboard(void) { return SDL_HasKeyboard(); }

char const *bust_platform_controller_name(bust_platform const *const p)
{
	if (!p || p->pads.count == 0) {
		return NULL;
	}
	return p->pads.pads[0].name;
}
