/* android_jni.c — see android_jni.h. */
#include "android_jni.h"

#if defined(__ANDROID__)
#include <SDL3/SDL.h>

jclass bust_android_class(JNIEnv *const env, char const *const dotted)
{
	jobject const act = env ? (jobject)SDL_GetAndroidActivity() : NULL;
	if (!act) {
		return NULL;
	}
	jclass cls = NULL;
	jclass const ac = (*env)->GetObjectClass(env, act);
	jmethodID const gcl = (*env)->GetMethodID(env, ac, "getClassLoader", "()Ljava/lang/ClassLoader;");
	jobject const loader = gcl ? (*env)->CallObjectMethod(env, act, gcl) : NULL;
	jclass const lc = (*env)->FindClass(env, "java/lang/ClassLoader");
	jmethodID const load = lc ? (*env)->GetMethodID(env, lc, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : NULL;
	jstring const name = (*env)->NewStringUTF(env, dotted);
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
#else
typedef int bust_android_jni_unused;   /* a translation unit is never empty */
#endif
