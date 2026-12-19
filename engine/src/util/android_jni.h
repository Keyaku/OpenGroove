/* android_jni.h — Android: one of the app's own Java classes for native code that calls its static methods.
 *
 * FindClass on a native thread sees the system's classes only; the app's are found through the activity's class loader.
 */
#ifndef BUST_UTIL_ANDROID_JNI_H
#define BUST_UTIL_ANDROID_JNI_H

#if defined(__ANDROID__)
#include <jni.h>

/* The class of this dotted name ("io.opengroove.engine.BustNet") as a global reference the caller keeps; NULL when it is
 * not there or the activity is gone. `env` is the calling thread's. */
jclass bust_android_class(JNIEnv *env, char const *name);
#endif

#endif
