/* bt_android.c — Bluetooth for netplay on Android: the platform's LE and classic APIs through JNI
 * (android/java/.../BustNet.java).
 *
 * The Java side owns the advertiser, the GATT server and client, the sockets and their threads; this side calls its static
 * methods from the game's thread and makes a connection a stream link through a pipe (the bytes drained from its buffer,
 * the bytes queued for its sender). The first Bluetooth row picked asks the player for the permissions the system needs
 * (Android 12+: nearby devices; 6 to 11: the location). .claude/docs/engine/NETPLAY.md "Bluetooth".
 */
#include "bt.h"

#if BUST_BT_ANDROID

#include <SDL3/SDL.h>
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "discover.h"
#include "stream_link.h"

/* BustNet's class, found through the activity's class loader (FindClass on this thread sees only the system's), kept. */
static jclass net_class(JNIEnv *const env)
{
	static jclass cls;
	if (cls || !env) {
		return cls;
	}
	jobject const act = (jobject)SDL_GetAndroidActivity();
	if (!act) {
		return NULL;
	}
	jclass const ac = (*env)->GetObjectClass(env, act);
	jmethodID const gcl = (*env)->GetMethodID(env, ac, "getClassLoader", "()Ljava/lang/ClassLoader;");
	jobject const loader = gcl ? (*env)->CallObjectMethod(env, act, gcl) : NULL;
	jclass const lc = (*env)->FindClass(env, "java/lang/ClassLoader");
	jmethodID const load = lc ? (*env)->GetMethodID(env, lc, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : NULL;
	jstring const name = (*env)->NewStringUTF(env, "io.opengroove.engine.BustNet");
	jobject const c = loader && load ? (*env)->CallObjectMethod(env, loader, load, name) : NULL;
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
	}
	if (c) {
		cls = (jclass)(*env)->NewGlobalRef(env, c);
		(*env)->DeleteLocalRef(env, c);
	}
	(*env)->DeleteLocalRef(env, name);
	if (lc) {
		(*env)->DeleteLocalRef(env, lc);
	}
	if (loader) {
		(*env)->DeleteLocalRef(env, loader);
	}
	(*env)->DeleteLocalRef(env, ac);
	(*env)->DeleteLocalRef(env, act);
	return cls;
}

static JNIEnv *env_of(void) { return (JNIEnv *)SDL_GetAndroidJNIEnv(); }

static jmethodID method(JNIEnv *const env, char const *const name, char const *const sig)
{
	jclass const c = net_class(env);
	jmethodID const m = c ? (*env)->GetStaticMethodID(env, c, name, sig) : NULL;
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
		return NULL;
	}
	return m;
}

static bool clear(JNIEnv *const env)
{
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
		return true;
	}
	return false;
}

static int call_int(char const *const name)
{
	JNIEnv *const env = env_of();
	jmethodID const m = env ? method(env, name, "()I") : NULL;
	int const v = m ? (int)(*env)->CallStaticIntMethod(env, net_class(env), m) : 0;
	return clear(env) ? 0 : v;
}

static bool call_bool_str(char const *const name, char const *const arg)
{
	JNIEnv *const env = env_of();
	jmethodID const m = env ? method(env, name, arg ? "(Ljava/lang/String;)Z" : "()Z") : NULL;
	if (!m) {
		return false;
	}
	jstring const s = arg ? (*env)->NewStringUTF(env, arg) : NULL;
	jboolean const v = arg ? (*env)->CallStaticBooleanMethod(env, net_class(env), m, s) : (*env)->CallStaticBooleanMethod(env, net_class(env), m);
	if (s) {
		(*env)->DeleteLocalRef(env, s);
	}
	return !clear(env) && v;
}

static void call_void(char const *const name)
{
	JNIEnv *const env = env_of();
	jmethodID const m = env ? method(env, name, "()V") : NULL;
	if (m) {
		(*env)->CallStaticVoidMethod(env, net_class(env), m);
		clear(env);
	}
}

/* A String-returning method's text into out (false: null). */
static bool call_str(char const *const name, char *const out, int const cap)
{
	JNIEnv *const env = env_of();
	jmethodID const m = env ? method(env, name, "()Ljava/lang/String;") : NULL;
	jstring const s = m ? (jstring)(*env)->CallStaticObjectMethod(env, net_class(env), m) : NULL;
	if (clear(env) || !s) {
		return false;
	}
	char const *const c = (*env)->GetStringUTFChars(env, s, NULL);
	snprintf(out, (size_t)cap, "%s", c ? c : "");
	if (c) {
		(*env)->ReleaseStringUTFChars(env, s, c);
	}
	(*env)->DeleteLocalRef(env, s);
	return true;
}

bool bust_bt_permitted(void) { return call_int("btState") != 3; }

bust_bt_state bust_bt_state_now(void)
{
	int const s = call_int("btState");
	/* the permission missing: on, so the Bluetooth rows show; picking one asks for it (permission) */
	return s == 2 || s == 3 ? BUST_BT_READY : s == 1 ? BUST_BT_OFF : BUST_BT_ABSENT;
}

char const *bust_bt_backend(void) { return "Android (LE L2CAP, GATT, RFCOMM)"; }

/* What Bluetooth needs here granted; asked each time it is missing (the system stops showing its dialog after the player
 * has refused twice: then only the app's settings grant it), false (and the reason) until it is. */
static bool permission(char *const why, int const cap)
{
	if (call_int("btState") != 3) {
		return true;
	}
	call_void("btAsk");
	snprintf(why, (size_t)cap, "allow nearby devices for the game (or in its settings)");
	return false;
}

bool bust_bt_scan_start(char *const why, int const cap)
{
	if (!permission(why, cap)) {
		return false;
	}
	if (!call_bool_str("btScanStart", NULL)) {
		call_str("btError", why, cap);
		return false;
	}
	return true;
}

int bust_bt_nearby(bust_bt_device *const out, int const max)
{
	JNIEnv *const env = env_of();
	jmethodID const m = env ? method(env, "btNearby", "()[Ljava/lang/String;") : NULL;
	jobjectArray const arr = m ? (jobjectArray)(*env)->CallStaticObjectMethod(env, net_class(env), m) : NULL;
	if (clear(env) || !arr) {
		return 0;
	}
	bust_bt_device list[BUST_BT_DEVICES];
	int n = 0;
	jsize const len = (*env)->GetArrayLength(env, arr);
	for (jsize i = 0; i < len; i++) {
		jstring const s = (jstring)(*env)->GetObjectArrayElement(env, arr, i);
		char const *const c = s ? (*env)->GetStringUTFChars(env, s, NULL) : NULL;
		if (c) {
			/* "name\taddress\tflags\trssi" */
			bust_bt_device d;
			memset(&d, 0, sizeof(d));
			char const *const t1 = strchr(c, '\t');
			char const *const t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
			char const *const t3 = t2 ? strchr(t2 + 1, '\t') : NULL;
			if (t1 && t2) {
				snprintf(d.name, sizeof(d.name), "%.*s", (int)(t1 - c), c);
				snprintf(d.id, sizeof(d.id), "%.*s", (int)(t2 - t1 - 1), t1 + 1);
				int const flags = atoi(t2 + 1);
				d.le = (flags & 1) != 0;
				d.classic = (flags & 2) != 0;
				d.rssi = (s16)(t3 ? atoi(t3 + 1) : 0);
				d.seen_us = 1;
				n = bust_bt_list_heard(list, n, BUST_BT_DEVICES, &d);
			}
			(*env)->ReleaseStringUTFChars(env, s, c);
		}
		if (s) {
			(*env)->DeleteLocalRef(env, s);
		}
	}
	(*env)->DeleteLocalRef(env, arr);
	int const k = n < max ? n : max;
	memcpy(out, list, sizeof(out[0]) * (size_t)k);
	return k;
}

void bust_bt_scan_stop(void) { call_void("btScanStop"); }

bool bust_bt_host_start(char const *const name, char *const why, int const cap)
{
	if (!permission(why, cap)) {
		return false;
	}
	if (!call_bool_str("btHost", name && name[0] ? name : "PLAYER")) {
		call_str("btError", why, cap);
		return false;
	}
	return true;
}

/* The pipe over BustNet's stream. */
static int pipe_write(void *const user, u8 const *const bytes, int const len)
{
	(void)user;
	JNIEnv *const env = env_of();
	jmethodID const m = env ? method(env, "streamWrite", "([BI)I") : NULL;
	if (!m) {
		return -1;
	}
	jbyteArray const a = (*env)->NewByteArray(env, len);
	(*env)->SetByteArrayRegion(env, a, 0, len, (jbyte const *)bytes);
	int const n = (int)(*env)->CallStaticIntMethod(env, net_class(env), m, a, (jint)len);
	(*env)->DeleteLocalRef(env, a);
	return clear(env) ? -1 : n;
}

static int pipe_read(void *const user, u8 *const bytes, int const cap)
{
	(void)user;
	JNIEnv *const env = env_of();
	jmethodID const m = env ? method(env, "streamRead", "([B)I") : NULL;
	if (!m) {
		return -1;
	}
	jbyteArray const a = (*env)->NewByteArray(env, cap);
	int const n = (int)(*env)->CallStaticIntMethod(env, net_class(env), m, a);
	if (n > 0) {
		(*env)->GetByteArrayRegion(env, a, 0, n, (jbyte *)bytes);
	}
	(*env)->DeleteLocalRef(env, a);
	return clear(env) ? -1 : n;
}

static void pipe_close(void *const user)
{
	(void)user;
	call_void("streamClose");
}

static bust_link *take(void)
{
	char what[96];
	if (!call_str("btTake", what, sizeof(what))) {
		return NULL;
	}
	bust_stream_pipe const p = { NULL, pipe_write, pipe_read, pipe_close };
	return bust_stream_link_pipe(&p, what);
}

bust_link *bust_bt_host_accept(void) { return take(); }

void bust_bt_host_stop(void) { call_void("btHostStop"); }

static char started[160];

bust_link *bust_bt_connect(bust_bt_device const *const d, bool *const done, char *const why, int const cap)
{
	*done = false;
	if (strcmp(started, d->id) != 0) {
		if (!permission(why, cap)) {
			*done = true;
			return NULL;
		}
		snprintf(started, sizeof(started), "%s", d->id);
		JNIEnv *const env = env_of();
		jmethodID const m = env ? method(env, "btConnect", "(Ljava/lang/String;I)Z") : NULL;
		bool ok = false;
		if (m) {
			jstring const a = (*env)->NewStringUTF(env, d->id);
			ok = (*env)->CallStaticBooleanMethod(env, net_class(env), m, a, (jint)((d->le ? 1 : 0) | (d->classic ? 2 : 0))) != 0;
			(*env)->DeleteLocalRef(env, a);
			ok = !clear(env) && ok;
		}
		if (!ok) {
			started[0] = 0;
			*done = true;
			call_str("btError", why, cap);
		}
		return NULL;
	}
	bust_link *const l = take();
	if (l) {
		started[0] = 0;
		*done = true;
		return l;
	}
	if (call_bool_str("btFailed", NULL)) {
		started[0] = 0;
		*done = true;
		call_str("btError", why, cap);
	}
	return NULL;
}

void bust_bt_connect_cancel(void)
{
	if (started[0]) {
		call_void("btConnectCancel");
	}
	started[0] = 0;
}

void bust_net_multicast(bool const on)
{
	JNIEnv *const env = env_of();
	jmethodID const m = env ? method(env, "multicast", "(Z)V") : NULL;
	if (m) {
		(*env)->CallStaticVoidMethod(env, net_class(env), m, (jboolean)on);
		clear(env);
	}
}

void bust_net_wifi_awake(bool const on)
{
	JNIEnv *const env = env_of();
	jmethodID const m = env ? method(env, "wifiAwake", "(Z)V") : NULL;
	if (m) {
		(*env)->CallStaticVoidMethod(env, net_class(env), m, (jboolean)on);
		clear(env);
	}
}

bool bust_net_gateway(char *const out, int const cap)
{
	JNIEnv *const env = env_of();
	jmethodID const m = env ? method(env, "gateway", "()Ljava/lang/String;") : NULL;
	out[0] = 0;
	if (m) {
		jstring const s = (jstring)(*env)->CallStaticObjectMethod(env, net_class(env), m);
		clear(env);
		char const *const t = s ? (*env)->GetStringUTFChars(env, s, NULL) : NULL;
		if (t) {
			snprintf(out, (size_t)cap, "%s", t);
			(*env)->ReleaseStringUTFChars(env, s, t);
		}
	}
	return out[0] != 0;
}

#endif
