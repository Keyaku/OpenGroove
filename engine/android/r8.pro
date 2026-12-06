# R8's rules for the APK (build.sh): the libraries (Jetpack WindowManager and what it pulls in) are cut down to what the
# activity reaches; the activity's and SDL's classes stay whole, unrenamed and as javac made them, since native code calls
# them over JNI by name. Each AAR's own rules (its proguard.txt) and those inside the jars (META-INF/com.android.tools) apply too.
-dontobfuscate
-dontoptimize
-keepattributes SourceFile,LineNumberTable,Signature,InnerClasses,EnclosingMethod,*Annotation*
-keep class io.opengroove.engine.** { *; }
-keep class org.libsdl.app.** { *; }

# the device's own window library (AndroidManifest.xml uses-library), which WindowManager reaches only where the device has it
-dontwarn androidx.window.extensions.**
-dontwarn androidx.window.sidecar.**
# annotations kept for the compiler only, not in the package
-dontwarn androidx.annotation.**
-dontwarn org.jetbrains.annotations.**
