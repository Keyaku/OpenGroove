/* android.c — the Android start-up (.claude/docs/engine/ANDROID.md): HOME/XDG in internal storage, the game data (the OBB that
 * bustpack obb writes, or what ports/android/push-data.sh pushed), the committed scripts copied out of the APK's assets,
 * then the engine on a large stack. */
#if defined(__ANDROID__)
#include "android.h"

#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <android/log.h>
#include <android/native_window_jni.h>
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

#include <EGL/egl.h>
#include <jni.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "../app/paths.h"
#include "../util/machine.h"

#if !BUST_MACHINE_PHONE
#error "the build names ports/android/src/android_machine.h as BUST_MACHINE_H (util/machine.h)"
#endif

int bust_android_display_modes(int (*out)[3], int const max)
{
	JNIEnv *const env = (JNIEnv *)SDL_GetAndroidJNIEnv();
	jobject const act = (jobject)SDL_GetAndroidActivity();
	if (!env || !act) {
		return 0;
	}
	int n = 0;
	jclass const cls = (*env)->GetObjectClass(env, act);   /* the app's class: FindClass on this thread sees only the system's */
	jmethodID const m = cls ? (*env)->GetStaticMethodID(env, cls, "displayModes", "()[I") : NULL;
	jintArray arr = m ? (jintArray)(*env)->CallStaticObjectMethod(env, cls, m) : NULL;
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env); arr = NULL;
	}
	if (arr) {
		jsize const len = (*env)->GetArrayLength(env, arr);
		jint *const v = (*env)->GetIntArrayElements(env, arr, NULL);
		for (jsize i = 0; v && i + 2 < len && n < max; i += 3, n++) {
			out[n][0] = v[i]; out[n][1] = v[i + 1]; out[n][2] = v[i + 2];
		}
		if (v) {
			(*env)->ReleaseIntArrayElements(env, arr, v, JNI_ABORT);
		}
		(*env)->DeleteLocalRef(env, arr);
	}
	if (cls) {
		(*env)->DeleteLocalRef(env, cls);
	}
	(*env)->DeleteLocalRef(env, act);
	return n;
}

void bust_android_set_frame_rate(void *const sdl_window, int hz)
{
	typedef int32_t (*set_rate_fn)(ANativeWindow *, float, int8_t);
	static set_rate_fn set_rate;
	static bool looked;
	if (!looked) {   /* API 30: dlsym, the APK's floor is lower */
		looked = true;
		void *const lib = dlopen("libandroid.so", RTLD_NOW);
		set_rate = lib ? (set_rate_fn)dlsym(lib, "ANativeWindow_setFrameRate") : NULL;
	}
	ANativeWindow *const nw = set_rate && sdl_window
		? SDL_GetPointerProperty(SDL_GetWindowProperties((SDL_Window *)sdl_window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, NULL) : NULL;
	if (!nw) {
		return;
	}
	if (hz <= 0) {   /* MAX: the screen's fastest mode */
		int modes[32][3];
		int const n = bust_android_display_modes(modes, 32);
		for (int k = 0; k < n; k++) {
			hz = modes[k][2] > hz ? modes[k][2] : hz;
		}
	}
	if (hz > 0) {
		int const r = set_rate(nw, (float)hz, 0);   /* ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT */
		SDL_Log("frame rate asked of the window: %d Hz (%d)", hz, r);
	}
}


/* A static method of the activity's class (BustActivity) taking nothing: `sig` "()Z" or "()V"; false when it is missing or
 * throws. */
static bool call_static(char const *const name, char const *const sig)
{
	JNIEnv *const env = (JNIEnv *)SDL_GetAndroidJNIEnv();
	jobject const act = (jobject)SDL_GetAndroidActivity();
	if (!env || !act) {
		return false;
	}
	bool r = false;
	jclass const cls = (*env)->GetObjectClass(env, act);   /* the app's class: FindClass on this thread sees only the system's */
	jmethodID const m = cls ? (*env)->GetStaticMethodID(env, cls, name, sig) : NULL;
	if (m && sig[2] == 'Z') {
		r = (*env)->CallStaticBooleanMethod(env, cls, m) != JNI_FALSE;
	} else if (m) {
		(*env)->CallStaticVoidMethod(env, cls, m);
	}
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env); r = false;
	}
	if (cls) {
		(*env)->DeleteLocalRef(env, cls);
	}
	(*env)->DeleteLocalRef(env, act);
	return r;
}

/* A static ()[I method's ints into out (at most max); the count. */
static int call_static_ints(char const *const name, int *const out, int const max)
{
	JNIEnv *const env = (JNIEnv *)SDL_GetAndroidJNIEnv();
	jobject const act = (jobject)SDL_GetAndroidActivity();
	if (!env || !act) {
		return 0;
	}
	int n = 0;
	jclass const cls = (*env)->GetObjectClass(env, act);
	jmethodID const m = cls ? (*env)->GetStaticMethodID(env, cls, name, "()[I") : NULL;
	jintArray arr = m ? (jintArray)(*env)->CallStaticObjectMethod(env, cls, m) : NULL;
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env); arr = NULL;
	}
	if (arr) {
		jsize const len = (*env)->GetArrayLength(env, arr);
		jint *const v = (*env)->GetIntArrayElements(env, arr, NULL);
		for (jsize i = 0; v && i < len && n < max; i++) {
			out[n++] = v[i];
		}
		if (v) {
			(*env)->ReleaseIntArrayElements(env, arr, v, JNI_ABORT);
		}
		(*env)->DeleteLocalRef(env, arr);
	}
	if (cls) {
		(*env)->DeleteLocalRef(env, cls);
	}
	(*env)->DeleteLocalRef(env, act);
	return n;
}

bool bust_android_desktop_mode(void) { return call_static("desktopMode", "()Z"); }

/* AAudio's own functions (libaaudio, Android 8.0 on), looked up once: the stream SDL publishes (ports/android/build.sh's patch)
 * is read with them. */
typedef int (*aa_timestamp_fn)(void *stream, int clockid, int64_t *frame_position, int64_t *time_ns);
typedef int64_t (*aa_frames_fn)(void *stream);
typedef int32_t (*aa_rate_fn)(void *stream);

bool bust_android_output_bluetooth(int const device)
{
	JNIEnv *const env = (JNIEnv *)SDL_GetAndroidJNIEnv();
	jobject const act = (jobject)SDL_GetAndroidActivity();
	if (!env || !act) {
		return false;
	}
	jclass const cls = (*env)->GetObjectClass(env, act);
	jmethodID const m = cls ? (*env)->GetStaticMethodID(env, cls, "audioBluetooth", "(I)Z") : NULL;
	bool on = m && (*env)->CallStaticBooleanMethod(env, cls, m, (jint)device);
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
		on = false;
	}
	if (cls) {
		(*env)->DeleteLocalRef(env, cls);
	}
	(*env)->DeleteLocalRef(env, act);
	return on;
}

int bust_android_output_device(void)
{
	static bool loaded;
	static aa_rate_fn device;   /* the same signature: an int32_t of the stream */
	if (!loaded) {
		loaded = true;
		void *const lib = dlopen("libaaudio.so", RTLD_NOW);
		if (lib) {
			device = (aa_rate_fn)dlsym(lib, "AAudioStream_getDeviceId");
		}
	}
	void *const st = SDL_GetPointerProperty(SDL_GetGlobalProperties(), "SDL.audio.aaudio.stream", NULL);
	return device && st ? (int)device(st) : 0;
}

int bust_android_output_xruns(void)
{
	static bool loaded;
	static aa_rate_fn xruns;   /* the same signature: an int32_t of the stream */
	if (!loaded) {
		loaded = true;
		void *const lib = dlopen("libaaudio.so", RTLD_NOW);
		if (lib) {
			xruns = (aa_rate_fn)dlsym(lib, "AAudioStream_getXRunCount");
		}
	}
	void *const st = SDL_GetPointerProperty(SDL_GetGlobalProperties(), "SDL.audio.aaudio.stream", NULL);
	return xruns && st ? (int)xruns(st) : 0;
}

bool bust_android_output_latency(double *const seconds)
{
	static int loaded;
	static aa_timestamp_fn timestamp;
	static aa_frames_fn written;
	static aa_rate_fn rate;
	if (!loaded) {
		loaded = 1;
		void *const lib = dlopen("libaaudio.so", RTLD_NOW);
		if (lib) {
			timestamp = (aa_timestamp_fn)dlsym(lib, "AAudioStream_getTimestamp");
			written = (aa_frames_fn)dlsym(lib, "AAudioStream_getFramesWritten");
			rate = (aa_rate_fn)dlsym(lib, "AAudioStream_getSampleRate");
		}
	}
	if (!timestamp || !written || !rate) {
		return false;
	}
	void *st = SDL_GetPointerProperty(SDL_GetGlobalProperties(), "SDL.audio.aaudio.stream", NULL);
	if (!st) {
		return false;
	}
	int64_t pos = 0, at = 0;
	if (timestamp(st, CLOCK_MONOTONIC, &pos, &at) != 0 || at <= 0) {
		return false;   /* none yet (the stream starting) */
	}
	int32_t const hz = rate(st);
	if (hz <= 0) {
		return false;
	}
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	int64_t const now_ns = (int64_t)now.tv_sec * 1000000000 + now.tv_nsec;
	/* the last frame written is heard (written - pos) frames after the frame `pos`, which was heard at `at` */
	double const s = (double)(written(st) - pos) / hz - (double)(now_ns - at) / 1e9;
	if (s < 0.0 || s > 1.0) {
		return false;
	}
	/* what SDL's ring holds ahead of the stream when it was not given the low-latency mode (ports/android/build.sh's patch) */
	*seconds = s + (double)SDL_GetNumberProperty(SDL_GetGlobalProperties(), "SDL.audio.aaudio.queued", 0) / hz;
	return true;
}

bool bust_android_audio_native(int *const rate, int *const frames)
{
	int v[2];
	if (call_static_ints("audioNative", v, 2) != 2 || v[0] <= 0 || v[1] <= 0) {
		return false;
	}
	*rate = v[0];
	*frames = v[1];
	return true;
}

void bust_android_set_gesture_exclusion(int const *const r, int const n)
{
	JNIEnv *const env = (JNIEnv *)SDL_GetAndroidJNIEnv();
	jobject const act = (jobject)SDL_GetAndroidActivity();
	if (!env || !act) {
		return;
	}
	jclass const cls = (*env)->GetObjectClass(env, act);
	jmethodID const m = cls ? (*env)->GetStaticMethodID(env, cls, "setGestureExclusion", "([I)V") : NULL;
	jintArray const arr = m ? (*env)->NewIntArray(env, 4 * n) : NULL;
	if (arr) {
		(*env)->SetIntArrayRegion(env, arr, 0, 4 * n, (jint const *)r);
		(*env)->CallStaticVoidMethod(env, cls, m, arr);
		(*env)->DeleteLocalRef(env, arr);
	}
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
	}
	if (cls) {
		(*env)->DeleteLocalRef(env, cls);
	}
	(*env)->DeleteLocalRef(env, act);
}
bool bust_android_take_stopped(void) { return call_static("takeStopped", "()Z"); }
void bust_android_move_to_back(void) { call_static("moveToBack", "()V"); }

void bust_android_keep_running(char const *const text)
{
	JNIEnv *const env = (JNIEnv *)SDL_GetAndroidJNIEnv();
	jobject const act = (jobject)SDL_GetAndroidActivity();
	if (!env || !act) {
		return;
	}
	jclass const cls = (*env)->GetObjectClass(env, act);
	jmethodID const m = cls ? (*env)->GetStaticMethodID(env, cls, "keepRunning", "(Ljava/lang/String;)V") : NULL;
	jstring const s = m && text ? (*env)->NewStringUTF(env, text) : NULL;
	if (m) {
		(*env)->CallStaticVoidMethod(env, cls, m, s);
	}
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
	}
	if (s) {
		(*env)->DeleteLocalRef(env, s);
	}
	if (cls) {
		(*env)->DeleteLocalRef(env, cls);
	}
	(*env)->DeleteLocalRef(env, act);
}

/* ── DISPLAY OUT's EXTEND: the presentation on an external display ──────────────────────────────────────────── */

/* The presentation's surface (BustActivity.GamePresentation) and the EGL surface the engine draws it through. The UI
 * thread hands the surface over and takes it away under the lock; the engine holds the lock while it draws into it, so
 * the EGL surface is destroyed (on the UI thread, at surfaceDestroyed) only between two of its frames. SDL freezes the
 * engine in its event pump, never in a frame, so the UI thread does not wait on a frozen engine. */
static pthread_mutex_t g_pres_lock = PTHREAD_MUTEX_INITIALIZER;
static ANativeWindow *g_pres_win;
static int g_pres_w, g_pres_h;
static EGLDisplay g_pres_dpy = EGL_NO_DISPLAY;
static EGLSurface g_pres_egl = EGL_NO_SURFACE;
static SDL_AtomicInt g_displays_changed;

JNIEXPORT void JNICALL Java_io_opengroove_engine_BustActivity_nativeDisplaysChanged(JNIEnv *const env, jclass const cls)
{
	(void)env; (void)cls;
	SDL_SetAtomicInt(&g_displays_changed, 1);
}

static SDL_AtomicInt g_outputs_changed;

JNIEXPORT void JNICALL Java_io_opengroove_engine_BustActivity_nativeOutputsChanged(JNIEnv *const env, jclass const cls)
{
	(void)env; (void)cls;
	SDL_SetAtomicInt(&g_outputs_changed, 1);
}

JNIEXPORT void JNICALL Java_io_opengroove_engine_BustActivity_nativePresentationSurface(JNIEnv *const env, jclass const cls, jobject const surface,
	jint const w, jint const h)
{
	(void)cls;
	ANativeWindow *const nw = surface ? ANativeWindow_fromSurface(env, surface) : NULL;
	pthread_mutex_lock(&g_pres_lock);
	if (nw != g_pres_win) {
		if (g_pres_egl != EGL_NO_SURFACE) {
			eglDestroySurface(g_pres_dpy, g_pres_egl);
		}
		g_pres_egl = EGL_NO_SURFACE;
		if (g_pres_win) {
			ANativeWindow_release(g_pres_win);
		}
		g_pres_win = nw;
	} else if (nw) {
		ANativeWindow_release(nw);   /* the same window: the reference this call took */
	}
	g_pres_w = nw ? w : 0;
	g_pres_h = nw ? h : 0;
	pthread_mutex_unlock(&g_pres_lock);
	SDL_SetAtomicInt(&g_displays_changed, 1);
}

/* ── The volume keys (BustActivity.dispatchKeyEvent): the media volume's new level for the engine's own bar ──────────── */

static SDL_AtomicInt g_volume;   /* (level << 16 | max) + 1 since the last take, 0 none */

JNIEXPORT void JNICALL Java_io_opengroove_engine_BustActivity_nativeVolumeChanged(JNIEnv *const env, jclass const cls, jint level, jint const max)
{
	(void)env; (void)cls;
	if (max <= 0) {
		return;
	}
	if (level < 0) {
		level = 0;
	}
	if (level > max) {
		level = max;
	}
	SDL_SetAtomicInt(&g_volume, (int)(((unsigned)level << 16 | ((unsigned)max & 0xffff)) + 1));
}

bool bust_android_take_volume(int *const level, int *const max)
{
	int const v = SDL_SetAtomicInt(&g_volume, 0);
	if (!v) {
		return false;
	}
	*level = (int)((unsigned)(v - 1) >> 16);
	*max = (v - 1) & 0xffff;
	return true;
}

/* ── A fold's hinge (BustActivity.foldChanged) ─────────────────────────────────────────────────────────────────── */

static pthread_mutex_t g_hinge_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_hinge[4];

JNIEXPORT void JNICALL Java_io_opengroove_engine_BustActivity_nativeFoldChanged(JNIEnv *const env, jclass const cls, jint const x, jint const y, jint const w, jint const h)
{
	(void)env; (void)cls;
	pthread_mutex_lock(&g_hinge_lock);
	bool const changed = g_hinge[0] != x || g_hinge[1] != y || g_hinge[2] != w || g_hinge[3] != h;
	g_hinge[0] = x; g_hinge[1] = y; g_hinge[2] = w; g_hinge[3] = h;
	pthread_mutex_unlock(&g_hinge_lock);
	/* what the system reports, in the log: the engine keeps it only when it cuts the picture in two (bust_hinge_take) */
	if (changed && (w > 0 || h > 0)) {
		fprintf(stderr, "fold: %d,%d %dx%d\n", (int)x, (int)y, (int)w, (int)h);
	} else if (changed) {
		fprintf(stderr, "fold: none\n");
	}
}

bool bust_android_hinge(int out[4])
{
	pthread_mutex_lock(&g_hinge_lock);
	memcpy(out, g_hinge, sizeof g_hinge);
	pthread_mutex_unlock(&g_hinge_lock);
	return out[2] > 0 || out[3] > 0;
}

/* ── A mod shared to the app (BustActivity.takeShared) ────────────────────────────────────────────────────────── */

static pthread_mutex_t g_share_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_shared[1024];

JNIEXPORT void JNICALL Java_io_opengroove_engine_BustActivity_nativeModShared(JNIEnv *const env, jclass const cls, jstring const path)
{
	(void)cls;
	char const *const s = path ? (*env)->GetStringUTFChars(env, path, NULL) : NULL;
	if (!s) {
		return;
	}
	pthread_mutex_lock(&g_share_lock);
	if (g_shared[0]) {
		remove(g_shared);   /* one nobody took: the newer share wins */
	}
	snprintf(g_shared, sizeof g_shared, "%s", s);
	pthread_mutex_unlock(&g_share_lock);
	(*env)->ReleaseStringUTFChars(env, path, s);
}

bool bust_android_take_shared(char *const path, size_t const size)
{
	pthread_mutex_lock(&g_share_lock);
	bool const got = g_shared[0] != 0;
	if (got) {
		snprintf(path, size, "%s", g_shared); g_shared[0] = 0;
	}
	pthread_mutex_unlock(&g_share_lock);
	return got;
}

/* ── A friend link opened with the app (BustActivity.takeShared: VIEW of opengroove://) ───────────────────────────── */

static char g_link[128];

JNIEXPORT void JNICALL Java_io_opengroove_engine_BustActivity_nativeLinkOpened(JNIEnv *const env, jclass const cls, jstring const link)
{
	(void)cls;
	char const *const s = link ? (*env)->GetStringUTFChars(env, link, NULL) : NULL;
	if (!s) {
		return;
	}
	pthread_mutex_lock(&g_share_lock);
	snprintf(g_link, sizeof g_link, "%s", s);
	pthread_mutex_unlock(&g_share_lock);
	(*env)->ReleaseStringUTFChars(env, link, s);
}

bool bust_android_take_link(char *const link, size_t const size)
{
	pthread_mutex_lock(&g_share_lock);
	bool const got = g_link[0] != 0;
	if (got) {
		snprintf(link, size, "%s", g_link);
		g_link[0] = 0;
	}
	pthread_mutex_unlock(&g_share_lock);
	return got;
}

/* ── Importing the game data (BustActivity.pickGameData) ─────────────────────────────────────────────────────── */

static pthread_mutex_t g_pick_lock = PTHREAD_MUTEX_INITIALIZER;
static bool g_picked;
static int g_pick_fd = -1;
static char g_pick_name[256];

JNIEXPORT void JNICALL Java_io_opengroove_engine_BustActivity_nativeGameDataPicked(JNIEnv *const env, jclass const cls, jint const fd, jstring const name)
{
	(void)cls;
	pthread_mutex_lock(&g_pick_lock);
	if (g_picked && g_pick_fd >= 0) {
		close(g_pick_fd);   /* an answer nobody read */
	}
	g_picked = true;
	g_pick_fd = fd;
	g_pick_name[0] = 0;
	if (name) {
		char const *const s = (*env)->GetStringUTFChars(env, name, NULL);
		if (s) {
			snprintf(g_pick_name, sizeof g_pick_name, "%s", s); (*env)->ReleaseStringUTFChars(env, name, s);
		}
	}
	pthread_mutex_unlock(&g_pick_lock);
}

void bust_android_pick_game_data(void) { call_static("pickGameData", "()V"); }
void bust_android_pick_folder(void) { call_static("pickPacksFolder", "()V"); }
void bust_android_forget_folder(void) { call_static("forgetPacksFolder", "()V"); }

/* A static method of the activity's class taking `arg` (NULL: nothing) and returning a string, copied to out; false when
 * it is missing, throws or returns null. */
static bool call_static_string(char const *const name, char const *const arg, char *const out, size_t const n)
{
	JNIEnv *const env = (JNIEnv *)SDL_GetAndroidJNIEnv();
	jobject const act = (jobject)SDL_GetAndroidActivity();
	out[0] = 0;
	if (!env || !act) {
		return false;
	}
	bool ok = false;
	jclass const cls = (*env)->GetObjectClass(env, act);
	jmethodID const m = cls ? (*env)->GetStaticMethodID(env, cls, name, arg ? "(Ljava/lang/String;)Ljava/lang/String;" : "()Ljava/lang/String;") : NULL;
	jstring const js = arg && m ? (*env)->NewStringUTF(env, arg) : NULL;
	jstring const r = !m ? NULL : arg ? (jstring)(*env)->CallStaticObjectMethod(env, cls, m, js) : (jstring)(*env)->CallStaticObjectMethod(env, cls, m);
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
	} else if (r) {
		char const *const c = (*env)->GetStringUTFChars(env, r, NULL);
		if (c) {
			snprintf(out, n, "%s", c);
			(*env)->ReleaseStringUTFChars(env, r, c);
			ok = true;
		}
	}
	if (r) {
		(*env)->DeleteLocalRef(env, r);
	}
	if (js) {
		(*env)->DeleteLocalRef(env, js);
	}
	if (cls) {
		(*env)->DeleteLocalRef(env, cls);
	}
	(*env)->DeleteLocalRef(env, act);
	return ok;
}

bool bust_android_packs_folder(char *const name, size_t const n) { return call_static_string("packsFolderName", NULL, name, n) && name[0]; }

int bust_android_packs_folder_list(char names[][256], int const max)
{
	static char all[16384];
	int count = 0;
	if (!call_static_string("packsFolderList", NULL, all, sizeof all)) {
		return 0;
	}
	for (char const *l = all; l && *l && count < max;) {
		char const *const e = strchr(l, '\n');
		size_t const len = e ? (size_t)(e - l) : strlen(l);
		if (len > 0 && len < 256 && !memchr(l, '/', len)) {   /* a name, never a path */
			memcpy(names[count], l, len);
			names[count][len] = 0;
			count++;
		}
		l = e ? e + 1 : NULL;
	}
	return count;
}

int bust_android_packs_folder_open(char const *const name)
{
	char fd[32];
	if (!call_static_string("packsFolderOpen", name, fd, sizeof fd)) {
		return -1;
	}
	return fd[0] ? atoi(fd) : -1;
}

static atomic_int g_folder_picked;

JNIEXPORT void JNICALL Java_io_opengroove_engine_BustActivity_nativePacksFolderPicked(JNIEnv *const env, jclass const cls)
{
	(void)env; (void)cls;
	atomic_store(&g_folder_picked, 1);
}

bool bust_android_take_folder(void) { return atomic_exchange(&g_folder_picked, 0) != 0; }
void bust_android_restart(void) { call_static("restartApp", "()V"); }

/* The login a dialog of the system's gave (BustActivity.loginDialog), until it is taken; wiped then. */
static pthread_mutex_t g_login_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_login_user[64], g_login_pass[128];
static bool g_login_given;

JNIEXPORT void JNICALL Java_io_opengroove_engine_BustActivity_nativeLoginEntered(JNIEnv *const env, jclass const cls, jstring const user, jstring const password)
{
	(void)cls;
	char const *const u = user ? (*env)->GetStringUTFChars(env, user, NULL) : NULL;
	char const *const p = password ? (*env)->GetStringUTFChars(env, password, NULL) : NULL;
	pthread_mutex_lock(&g_login_lock);
	snprintf(g_login_user, sizeof g_login_user, "%s", u ? u : "");
	snprintf(g_login_pass, sizeof g_login_pass, "%s", p ? p : "");
	g_login_given = true;
	pthread_mutex_unlock(&g_login_lock);
	if (u) {
		(*env)->ReleaseStringUTFChars(env, user, u);
	}
	if (p) {
		(*env)->ReleaseStringUTFChars(env, password, p);
	}
}

void bust_android_login_dialog(char const *const texts)
{
	char none[8];
	call_static_string("loginDialog", texts, none, sizeof none);
}

bool bust_android_take_login(char user[64], char password[128])
{
	pthread_mutex_lock(&g_login_lock);
	bool const given = g_login_given;
	if (given) {
		memcpy(user, g_login_user, sizeof g_login_user);
		memcpy(password, g_login_pass, sizeof g_login_pass);
		memset(g_login_pass, 0, sizeof g_login_pass);
		g_login_given = false;
	}
	pthread_mutex_unlock(&g_login_lock);
	return given;
}

bool bust_android_take_picked(int *const fd, char *const name, size_t const name_size)
{
	pthread_mutex_lock(&g_pick_lock);
	bool const got = g_picked;
	if (got) {
		*fd = g_pick_fd;
		snprintf(name, name_size, "%s", g_pick_name);
		g_picked = false;
		g_pick_fd = -1;
	}
	pthread_mutex_unlock(&g_pick_lock);
	return got;
}

bool bust_android_import_paths(char *const dest, size_t const dest_size, char *const work, size_t const work_size)
{
	/* the packs' folder in the external files (a folder: the import names the pack by its edition), the work directory beside it */
	char const *ext = SDL_GetAndroidExternalStoragePath();
	if (!ext) {
		return false;
	}
	struct stat st;
	snprintf(dest, dest_size, "%s/packs/", ext);
	bust_make_dirs(dest);
	if (stat(dest, &st) != 0 || !S_ISDIR(st.st_mode)) {
		/* a device whose storage layer makes no directory there: the OBB directory, which the system made */
		char const *const obb = getenv("BUST_PACKS_EXTRA");
		if (!obb || !*obb) {
			return false;
		}
		snprintf(dest, dest_size, "%s/", obb);
	}
	snprintf(work, work_size, "%s/import", ext);
	return true;
}

bool bust_android_take_outputs_changed(void)
{
	return SDL_CompareAndSwapAtomicInt(&g_outputs_changed, 1, 0);
}

bool bust_android_take_displays_changed(void)
{
	return SDL_CompareAndSwapAtomicInt(&g_displays_changed, 1, 0);
}

int bust_android_external_modes(int (*out)[4], int const max)
{
	int v[4 * 64];
	int n = call_static_ints("externalModes", v, (int)(sizeof v / sizeof v[0])) / 4;
	if (n > max) {
		n = max;
	}
	for (int i = 0; i < n; i++) {
		for (int k = 0; k < 4; k++) {
			out[i][k] = v[4 * i + k];
		}
	}
	return n;
}

void bust_android_set_presentation(int const mode_id)
{
	JNIEnv *const env = (JNIEnv *)SDL_GetAndroidJNIEnv();
	jobject const act = (jobject)SDL_GetAndroidActivity();
	if (!env || !act) {
		return;
	}
	jclass const cls = (*env)->GetObjectClass(env, act);
	jmethodID const m = cls ? (*env)->GetStaticMethodID(env, cls, "setPresentation", "(I)V") : NULL;
	if (m) {
		(*env)->CallStaticVoidMethod(env, cls, m, (jint)mode_id);
	}
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
	}
	if (cls) {
		(*env)->DeleteLocalRef(env, cls);
	}
	(*env)->DeleteLocalRef(env, act);
}

bool bust_android_presentation_size(int *const w, int *const h)
{
	pthread_mutex_lock(&g_pres_lock);
	bool const on = g_pres_win != NULL && g_pres_w > 0 && g_pres_h > 0;
	if (w) {
		*w = on ? g_pres_w : 0;
	}
	if (h) {
		*h = on ? g_pres_h : 0;
	}
	pthread_mutex_unlock(&g_pres_lock);
	return on;
}

bool bust_android_present_external(void (*draw)(void *user, int w, int h), void *const user)
{
	pthread_mutex_lock(&g_pres_lock);
	if (!g_pres_win || g_pres_w <= 0 || g_pres_h <= 0) {
		pthread_mutex_unlock(&g_pres_lock); return false;
	}
	EGLDisplay dpy = eglGetCurrentDisplay();
	EGLContext const ctx = eglGetCurrentContext();
	EGLSurface const draw_s = eglGetCurrentSurface(EGL_DRAW), read_s = eglGetCurrentSurface(EGL_READ);
	if (dpy == EGL_NO_DISPLAY || ctx == EGL_NO_CONTEXT) {
		pthread_mutex_unlock(&g_pres_lock); return false;
	}
	if (g_pres_egl == EGL_NO_SURFACE) {
		/* the window's own config (SDL's), its pixel format given to the surface as SDL does for the phone's */
		EGLConfig cfg = (EGLConfig)SDL_EGL_GetCurrentConfig();
		EGLint format = 0;
		if (cfg && eglGetConfigAttrib(dpy, cfg, EGL_NATIVE_VISUAL_ID, &format)) {
			ANativeWindow_setBuffersGeometry(g_pres_win, 0, 0, format);
		}
		g_pres_egl = cfg ? eglCreateWindowSurface(dpy, cfg, g_pres_win, NULL) : EGL_NO_SURFACE;
		g_pres_dpy = dpy;
		if (g_pres_egl == EGL_NO_SURFACE) {
			__android_log_print(ANDROID_LOG_WARN, "bust", "presentation: no EGL surface (0x%x)", (unsigned)eglGetError());
			pthread_mutex_unlock(&g_pres_lock);
			return false;
		}
		if (eglMakeCurrent(dpy, g_pres_egl, g_pres_egl, ctx)) {
			eglSwapInterval(dpy, 1);   /* the external display paces the game */
		}
	}
	bool const ok = eglMakeCurrent(dpy, g_pres_egl, g_pres_egl, ctx) == EGL_TRUE;
	if (ok) {
		draw(user, g_pres_w, g_pres_h);
		eglSwapBuffers(dpy, g_pres_egl);
	}
	eglMakeCurrent(dpy, draw_s, read_s, ctx);
	pthread_mutex_unlock(&g_pres_lock);
	return ok;
}

int bust_android_screen_size(int *const w_tenths_mm, int *const h_tenths_mm)
{
	int v[2];
	if (call_static_ints("screenSize", v, 2) != 2) {
		return 0;
	}
	*w_tenths_mm = v[0];
	*h_tenths_mm = v[1];
	return 1;
}

/* Whether `dest` already holds exactly these bytes. */
static bool file_holds(char const *const dest, char const *const data, size_t const size)
{
	FILE *const f = fopen(dest, "rb");
	if (!f) {
		return false;
	}
	bool same = true;
	char buf[16384];
	size_t at = 0, n;
	while (same && (n = fread(buf, 1, sizeof buf, f)) > 0) {
		same = at + n <= size && memcmp(buf, data + at, n) == 0;
		at += n;
	}
	fclose(f);
	return same && at == size;
}

/* An asset of the APK as a file of the app's storage. A file that holds the asset's bytes already is left alone: a start
 * writes nothing unless the package changed. */
static bool copy_asset(char const *const asset, char const *const dest)
{
	SDL_IOStream *const in = SDL_IOFromFile(asset, "rb");
	if (!in) {
		return false;
	}
	Sint64 const size = SDL_GetIOSize(in);
	char *const data = size >= 0 ? malloc((size_t)size + 1) : NULL;
	size_t got = 0;
	if (data) {
		size_t n;
		while (got < (size_t)size && (n = SDL_ReadIO(in, data + got, (size_t)size - got)) > 0) {
			got += n;
		}
	}
	SDL_CloseIO(in);
	if (!data || got != (size_t)size) {
		free(data); return false;
	}
	if (file_holds(dest, data, got)) {
		free(data); return true;
	}
	char dir[1024];
	snprintf(dir, sizeof dir, "%s", dest);
	char *const slash = strrchr(dir, '/');
	if (slash) {
		*slash = 0; bust_make_dirs(dir);
	}
	FILE *const out = fopen(dest, "wb");
	bool ok = out != NULL;
	if (out) {
		ok = fwrite(data, 1, got, out) == got;
		ok = fclose(out) == 0 && ok;
	}
	free(data);
	return ok;
}

/* <dir>.list: one path per line, relative to assets/<dir>/ (scripts, fonts). */
static void extract_list(char const *const dir, char const *const dest_root)
{
	char listname[64];
	snprintf(listname, sizeof listname, "%s.list", dir);
	SDL_IOStream *const in = SDL_IOFromFile(listname, "rb");
	if (!in) {
		__android_log_print(ANDROID_LOG_WARN, "bust", "no %s in the APK", listname); return;
	}
	Sint64 const size = SDL_GetIOSize(in);
	char *const list = size > 0 ? malloc((size_t)size + 1) : NULL;
	if (!list) {
		SDL_CloseIO(in); return;
	}
	size_t const got = SDL_ReadIO(in, list, (size_t)size);
	SDL_CloseIO(in);
	list[got] = 0;
	int count = 0;
	for (char *line = strtok(list, "\r\n"); line; line = strtok(NULL, "\r\n")) {
		if (!*line) {
			continue;
		}
		char asset[1024], dest[1024];
		snprintf(asset, sizeof asset, "%s/%s", dir, line);
		snprintf(dest, sizeof dest, "%s/%s", dest_root, line);
		if (copy_asset(asset, dest)) {
			count++;
		}
	}
	free(list);
	__android_log_print(ANDROID_LOG_INFO, "bust", "%d %s files extracted to %s", count, dir, dest_root);
}

void bust_android_setup(void)
{
	/* the back button / gesture reaches the engine as a key (SDL_SCANCODE_AC_BACK) instead of closing the activity */
	SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
	char const *ext = SDL_GetAndroidExternalStoragePath();
	if (!ext) {
		ext = SDL_GetAndroidExternalStoragePath();   /* a fresh install's first call races the directory's creation */
	}
	if (!ext) {
		__android_log_print(ANDROID_LOG_WARN, "bust", "no external storage path: %s", SDL_GetError());
		ext = SDL_GetAndroidInternalStoragePath();
	}
	if (!ext) {
		return;
	}
	/* the engine's own files (settings, saves, the scripts) in internal storage: directories made under the
	 * external one can be unusable (EINVAL) through Android's storage layer; the external one keeps what adb
	 * pushes and pulls (the disc, the pack, the log) */
	char const *own = SDL_GetAndroidInternalStoragePath();
	if (!own) {
		own = ext;
	}
	char buf[1024];
	/* stdout and stderr go nowhere on Android. A development build's are files beside the data (adb pull them); a
	 * release's log is the engine's own messages in the same log.txt (util/bust_a_groove.c, at most 1 MB a run), for a
	 * player to share. The messages are in the system's log too. */
	snprintf(buf, sizeof buf, "%s/log.txt", ext);
#ifndef BUST_RELEASE
	if (freopen(buf, "w", stderr)) {
		setvbuf(stderr, NULL, _IONBF, 0);
	}
	snprintf(buf, sizeof buf, "%s/stdout.txt", ext);
	if (freopen(buf, "w", stdout)) {
		setvbuf(stdout, NULL, _IOLBF, 0);
	}
#else
	bust_log_to_file(buf);
#endif
	setenv("HOME", own, 0);
	snprintf(buf, sizeof buf, "%s/config", own);
	setenv("XDG_CONFIG_HOME", buf, 0);
	snprintf(buf, sizeof buf, "%s/data", own);
	setenv("XDG_DATA_HOME", buf, 0);
	/* what can be made again (app/paths.h bust_cache_dir): the app's cache directory, which the system's "Clear cache"
	 * empties and which it may empty itself when storage runs low */
	char const *const cache = SDL_GetAndroidCachePath();
	if (cache && *cache) {
		setenv("XDG_CACHE_HOME", cache, 0);
	}
	/* the packs' folders (app/packs.h): the app's own, in its external files (what a computer reaches over USB, and where
	 * an import writes), then its OBB directory (Android/obb/<package>, beside Android/data/<package>; readable by the
	 * app without a permission), where a pack named as an expansion file (bustpack obb: main.<version>.<package>.obb) is
	 * found as any other. Which pack is played is the engine's choice (the remembered one, else the first found). */
	struct stat st;
	snprintf(buf, sizeof buf, "%s/packs", ext);
	bust_make_dirs(buf);
	setenv("BUST_PACKS_DIR", buf, 0);
	char obb_dir[1024];
	snprintf(obb_dir, sizeof obb_dir, "%s", ext);
	char *const data = strstr(obb_dir, "/Android/data/");
	if (data) {
		char pkg[256];
		snprintf(pkg, sizeof pkg, "%s", data + strlen("/Android/data/"));
		char *const slash = strchr(pkg, '/');
		if (slash) {
			*slash = 0;
		}
		snprintf(data, sizeof obb_dir - (size_t)(data - obb_dir), "/Android/obb/%s", pkg);
		setenv("BUST_PACKS_EXTRA", obb_dir, 0);
		/* some devices let the app open its OBB by name but not list the folder: the names an OBB has there */
		char names[8 * 300];
		size_t at = 0;
		for (int v = 1; v <= 8 && at < sizeof names; v++) {
			at += (size_t)snprintf(names + at, sizeof names - at, "%smain.%d.%s.obb", v > 1 ? ":" : "", v, pkg);
		}
		setenv("BUST_PACKS_NAMES", names, 0);
	}
	/* the disc tree or a pack pushed by ports/android/push-data.sh: internal storage first, then the external one */
	char const *const roots[] = { own, ext };
	for (int i = 0; i < 2; i++) {
		snprintf(buf, sizeof buf, "%s/disc", roots[i]);
		if (stat(buf, &st) == 0 && S_ISDIR(st.st_mode)) {
			setenv("BUST_DISC", buf, 0);
		}
		snprintf(buf, sizeof buf, "%s/game.pack", roots[i]);
		if (stat(buf, &st) == 0) {
			setenv("BUST_PACK", buf, 0);
		}
	}
	/* no game data at all: an empty disc directory of the app's own, so the engine starts without its content (the
	 * content-less run, .claude/docs/engine/CONTENT.md "Fallbacks") and offers the import (.claude/docs/engine/ANDROID.md "Importing the
	 * game data") instead of exiting */
	snprintf(buf, sizeof buf, "%s/nodata", own);
	bust_make_dirs(buf);
	setenv("BUST_NODATA", buf, 0);
	/* debug: KEY=VALUE lines in env.txt, internal storage first (`run-as <package>` writes it where that works) then the external
	 * files directory (`adb shell` writes it), become environment variables, e.g. BUST_TIMING_LOG=1, BUST_TRACE=<file>; an
	 * Android app has no other way to be given them */
	char const *const env_roots[] = { own, ext };
	for (int i = 0; i < 2; i++) {
		snprintf(buf, sizeof buf, "%s/env.txt", env_roots[i]);
		FILE *const ef = fopen(buf, "r");
		if (!ef) {
			continue;
		}
		char line[512];
		while (fgets(line, sizeof line, ef)) {
			line[strcspn(line, "\r\n")] = 0;
			char *const eq = strchr(line, '=');
			if (line[0] && line[0] != '#' && eq && eq != line) {
				*eq = 0; setenv(line, eq + 1, 1);
			}
		}
		fclose(ef);
	}
	/* the content scripts extracted from the disc (CONTENT.md); the default is disc/../scripts */
	snprintf(buf, sizeof buf, "%s/scripts", own);
	setenv("BUST_SCRIPTS", buf, 0);
	snprintf(buf, sizeof buf, "%s/engine-scripts", own);
	extract_list("scripts", buf);
	setenv("BUST_ENGINE_SCRIPTS", buf, 0);
	snprintf(buf, sizeof buf, "%s/fonts", own);   /* the open fonts and their OFL texts (FONTS.md) */
	extract_list("fonts", buf);
	setenv("BUST_FONTS", buf, 0);
	if (chdir(own) != 0) {
		__android_log_print(ANDROID_LOG_WARN, "bust", "cannot chdir to %s", own);
	}
	__android_log_print(ANDROID_LOG_INFO, "bust", "storage %s, disc %s, pack %s", ext,
		getenv("BUST_DISC") ? getenv("BUST_DISC") : "(none)", getenv("BUST_PACK") ? getenv("BUST_PACK") : "(none)");
}

/* main keeps megabytes of locals (2.2 MiB measured at its frame); SDL's Java thread has about 1 MiB, so the engine
 * runs on its own thread with a desktop-sized stack. */
#define BUST_ANDROID_STACK (32u << 20)

typedef struct { int argc; char **argv; int ret; } main_args;

static void *engine_thread(void *const arg)
{
	main_args *const a = arg;
	a->ret = bust_engine_main(a->argc, a->argv);
	return NULL;
}

int SDL_main(int const argc, char *argv[])
{
	bust_android_setup();
	main_args a = { argc, argv, 1 };
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, BUST_ANDROID_STACK);
	pthread_t t;
	if (pthread_create(&t, &attr, engine_thread, &a) != 0) {
		__android_log_print(ANDROID_LOG_ERROR, "bust", "cannot start the engine thread");
		return 1;
	}
	pthread_join(t, NULL);
	pthread_attr_destroy(&attr);
	__android_log_print(ANDROID_LOG_INFO, "bust", "engine exited with %d", a.ret);
	return a.ret;
}
#endif
