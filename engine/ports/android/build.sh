#!/bin/sh
# build.sh — builds the engine's APK without Gradle: the NDK compiles libmain.so (and SDL3), javac the activity, R8 dexes
# it with the Java libraries it uses (Jetpack WindowManager, fetched and pinned below), aapt2 the manifest, zipalign +
# apksigner (the debug key) the package.
#
#   ports/android/build.sh          (install with ports/android/install.sh; it needs ANDROID_SERIAL)
#
# Environment: ANDROID_HOME (default ~/.local/share/android/sdk), NDK (default: the newest under $ANDROID_HOME/ndk),
# VERSION_CODE (the package's version code over the manifest's 1; an update needs a higher code), VERSION_NAME (default:
# the VERSION file beside the Makefile, else `git describe`, as the engine's own --version; a leading "v" dropped),
# ABIS (default "arm64-v8a"), SDL_VERSION (default 3.4.18; fetched into build/android-deps once), ICONS (the icons tree
# `bustpack icons --disc DIR --out ICONS` writes, .claude/docs/engine/DISTRIBUTION.md; default build/android/icons, the
# engine's own icon, made anew at each build), LTO (1: the engine and Lua optimised as one program at the link; about 2 % of
# the processor's work for 0.5 MB of library, .claude/docs/engine/RESOURCES.md mechanism 52; default 0).
# Output: build/android/bust_a_groove.apk. The game data is not in the APK: push it with ports/android/push-data.sh.
#
# A release: RELEASE=1 with KEYSTORE (your own key store; `keytool -genkeypair -v -keystore FILE -alias NAME -keyalg RSA
# -keysize 4096 -validity 10000` makes one) and its password in the environment variable KEYSTORE_PASS or in the file
# KEYSTORE_PASS_FILE (never on a command line); KEY_ALIAS names the key when the store holds several, KEY_PASS / KEY_PASS_FILE
# its own password when it differs. The package is then not debuggable and is written as build/android/bust_a_groove-release.apk.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE=$(cd "$HERE/../.." && pwd)
VERSION_NAME=${VERSION_NAME:-$(cat "$ENGINE/VERSION" 2>/dev/null || git -C "$ENGINE" describe --tags --always --dirty 2>/dev/null || true)}
VERSION_NAME=${VERSION_NAME#v}
SDK=${ANDROID_HOME:-$HOME/.local/share/android/sdk}
NDK=${NDK:-$(ls -d "$SDK"/ndk/* | sort -V | tail -1)}
BT=$(ls -d "$SDK"/build-tools/* | sort -V | tail -1)
PLATFORM=$(ls -d "$SDK"/platforms/android-* | sort -V | tail -1)
CMAKE_BIN=$(ls -d "$SDK"/cmake/*/bin 2>/dev/null | sort -V | tail -1)
# the SDK's CMake and Ninja, else the system's (both must then be on the PATH)
[ -n "$CMAKE_BIN" ] || CMAKE_BIN=$(dirname "$(command -v cmake)")
[ -x "$CMAKE_BIN/ninja" ] || NINJA=$(command -v ninja)
NINJA=${NINJA:-$CMAKE_BIN/ninja}
ABIS=${ABIS:-arm64-v8a}
MIN_SDK=21
SDL_VERSION=${SDL_VERSION:-3.4.18}
DEPS=$ENGINE/build/android-deps
SDL=$DEPS/SDL3-$SDL_VERSION
OUT=$ENGINE/build/android
RELEASE=${RELEASE:-0}
if [ "$RELEASE" = 1 ]; then
	[ -n "${KEYSTORE:-}" ] && [ -f "$KEYSTORE" ] || { echo "build.sh: RELEASE=1 needs KEYSTORE, your key store's file" >&2; exit 1; }
	[ -n "${KEYSTORE_PASS:-}" ] || [ -n "${KEYSTORE_PASS_FILE:-}" ] || { echo "build.sh: RELEASE=1 needs KEYSTORE_PASS or KEYSTORE_PASS_FILE" >&2; exit 1; }
fi
# the Android tools' debug key, where they keep it: $ANDROID_USER_HOME when set, else ~/.android
KEYSTORE=${KEYSTORE:-${ANDROID_USER_HOME:-$HOME/.android}/debug.keystore}
ICONS=${ICONS:-$OUT/icons}

if [ ! -d "$SDL" ]; then
	mkdir -p "$DEPS"
	curl -fL -o "$DEPS/SDL3-$SDL_VERSION.tar.gz" \
		"https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VERSION/SDL3-$SDL_VERSION.tar.gz"
	tar -xzf "$DEPS/SDL3-$SDL_VERSION.tar.gz" -C "$DEPS"
fi

# SDL's AAudio backend, patched (once, idempotently): a low-latency stream asks for an audio session of its own, which keeps
# AAudio off MMAP (AudioStreamBuilder: "MMAP not used because sessionId specified"), so the stream is the mixer's fast track
# and a screen recording captures it (.claude/docs/engine/ANDROID.md "Platform differences in the C code")
AA=$SDL/src/audio/aaudio
if ! grep -q 'AAUDIO_SESSION_ID_ALLOCATE' "$AA/SDL_aaudio.c"; then
	sed -i 's/^SDL_PROC_UNUSED(void, AAudioStreamBuilder_setSessionId,/SDL_PROC_OPTIONAL(void, AAudioStreamBuilder_setSessionId,/' "$AA/SDL_aaudiofuncs.h"
	sed -i 's/^\( *\)ctx\.AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);/&\n\1if (ctx.AAudioStreamBuilder_setSessionId) ctx.AAudioStreamBuilder_setSessionId(builder, AAUDIO_SESSION_ID_ALLOCATE);/' "$AA/SDL_aaudio.c"
	grep -q 'AAUDIO_SESSION_ID_ALLOCATE' "$AA/SDL_aaudio.c" || { echo "build.sh: SDL's AAudio patch did not apply" >&2; exit 1; }
fi
# ... and publishes its stream as the global property SDL.audio.aaudio.stream while it is open (withdrawn before each close),
# so the engine's audio callback reads AAudio's own presentation timestamp: the output's latency, measured
# (.claude/docs/engine/ANDROID.md "Platform differences in the C code")
if ! grep -q 'SDL.audio.aaudio.stream' "$AA/SDL_aaudio.c"; then
	sed -i 's/^\( *\)device->sample_frames = (int)ctx\.AAudioStream_getFramesPerDataCallback(hidden->stream);/\1SDL_SetPointerProperty(SDL_GetGlobalProperties(), "SDL.audio.aaudio.stream", recording ? NULL : hidden->stream);\n&/' "$AA/SDL_aaudio.c"
	sed -i 's/^\( *\)ctx\.AAudioStream_close(hidden->stream);/\1SDL_SetPointerProperty(SDL_GetGlobalProperties(), "SDL.audio.aaudio.stream", NULL);\n&/' "$AA/SDL_aaudio.c"
	[ "$(grep -c 'SDL.audio.aaudio.stream' "$AA/SDL_aaudio.c")" -ge 3 ] || { echo "build.sh: SDL's AAudio stream patch did not apply" >&2; exit 1; }
fi

# ... and holds enough sound ahead for a stream that was not given the low-latency mode (a Bluetooth output at 96 kHz). The
# system then takes a burst of several callbacks at once (960 frames, 4 callbacks of 240, against the 480 frames SDL's ring
# has ready): the rest of each burst was silence. The stream's buffer is cut to two bursts and
# a callback (its capacity follows the headset's reported delay: 7196 frames, 150 ms, of sound queued for nothing) and the
# ring holds that much, its fill is published as
# SDL.audio.aaudio.queued (frames; 0 in the low-latency mode), and the frames the system asked for and did not get are
# counted and logged (.claude/docs/engine/ANDROID.md "Platform differences in the C code")
if ! grep -q 'SDL.audio.aaudio.queued' "$AA/SDL_aaudio.c"; then
	sed -i 's/^SDL_PROC_UNUSED(\(aaudio_performance_mode_t, AAudioStream_getPerformanceMode,\|int32_t, AAudioStream_getFramesPerBurst,\|aaudio_result_t, AAudioStream_setBufferSizeInFrames,\)/SDL_PROC(\1/' "$AA/SDL_aaudiofuncs.h"
	sed -i \
		-e 's/^static aaudio_data_callback_result_t AAUDIO_dataCallback(/static SDL_AtomicInt bust_missed;\nstatic bool bust_wide;\nstatic int bust_buffer;\n\n&/' \
		-e 's/^\( *\)SDL_memset(&output\[size\], device->silence_value, (callback_bytes - size));/&\n\1SDL_AddAtomicInt(\&bust_missed, (int)((callback_bytes - size) \/ framesize));/' \
		-e 's/^\( *\)hidden->num_buffers = 3;/&\n\1bust_wide = !recording \&\& ctx.AAudioStream_getPerformanceMode(hidden->stream) != AAUDIO_PERFORMANCE_MODE_LOW_LATENCY;\n\1if (bust_wide) {\n\1    const int capacity = (int)ctx.AAudioStream_getBufferCapacityInFrames(hidden->stream);\n\1    const int want = SDL_min(capacity, 2 * (int)ctx.AAudioStream_getFramesPerBurst(hidden->stream) + device->sample_frames);\n\1    const int got = (int)ctx.AAudioStream_setBufferSizeInFrames(hidden->stream, want);\n\1    bust_buffer = got > 0 ? got : capacity;\n\1    hidden->num_buffers = SDL_max(3, (bust_buffer + device->sample_frames - 1) \/ device->sample_frames + 1);\n\1}\n\1SDL_Log("aaudio: %s, %d Hz, burst %d, buffer %d of %d, callback %d, ring of %d; %d frames missed by the stream before", bust_wide ? "normal mode" : "low latency", device->spec.freq, (int)ctx.AAudioStream_getFramesPerBurst(hidden->stream), bust_wide ? bust_buffer : (int)ctx.AAudioStream_getBufferCapacityInFrames(hidden->stream), (int)ctx.AAudioStream_getBufferCapacityInFrames(hidden->stream), device->sample_frames, hidden->num_buffers, SDL_SetAtomicInt(\&bust_missed, 0));/' \
		-e '/^static Uint8 \*AAUDIO_GetDeviceBuf/,/^}/s/^\( *\)return &hidden->mixbuf\[offset\];/\1SDL_SetNumberProperty(SDL_GetGlobalProperties(), "SDL.audio.aaudio.queued", bust_wide ? (Sint64)((hidden->processed_bytes - hidden->callback_bytes) \/ SDL_AUDIO_FRAMESIZE(device->spec)) : 0);\n&/' \
		"$AA/SDL_aaudio.c"
	[ "$(grep -c 'bust_wide' "$AA/SDL_aaudio.c")" -ge 5 ] && grep -q 'SDL_AddAtomicInt(&bust_missed' "$AA/SDL_aaudio.c" && grep -q 'SDL.audio.aaudio.queued' "$AA/SDL_aaudio.c" \
		|| { echo "build.sh: SDL's AAudio ring patch did not apply" >&2; exit 1; }
fi

# The Java libraries: Jetpack WindowManager (FoldTracker: a fold's hinge, two screens' gap) and its runtime dependencies as
# Gradle resolves them for window-java 1.4.0 (the last line whose minimum SDK is the app's 21), each pinned by its SHA-256;
# the annotation-only artifacts are left out. An AAR gives its classes.jar and its R8 rules (proguard.txt); none of them has
# resources that the classes the activity reaches use. Their manifest entries are in AndroidManifest.xml.
JLIBS=$DEPS/java
mkdir -p "$JLIBS"
while IFS=': ' read -r g a v e sha; do
	f=$JLIBS/$a-$v.$e
	if [ ! -f "$f" ]; then
		case $g in androidx.*) repo=https://dl.google.com/android/maven2 ;; *) repo=https://repo1.maven.org/maven2 ;; esac
		curl -fL -o "$f.part" "$repo/$(echo "$g" | tr . /)/$a/$v/$a-$v.$e"
		mv "$f.part" "$f"
	fi
	echo "$sha  $f" | sha256sum -c --quiet - || { rm -f "$f"; echo "build.sh: $a-$v.$e does not match its SHA-256" >&2; exit 1; }
	if [ "$e" = aar ]; then
		[ -f "$JLIBS/$a-$v.jar" ] || { unzip -p "$f" classes.jar > "$JLIBS/$a-$v.jar.part" && mv "$JLIBS/$a-$v.jar.part" "$JLIBS/$a-$v.jar"; }
		unzip -p "$f" proguard.txt > "$JLIBS/$a-$v.pro" 2>/dev/null || : > "$JLIBS/$a-$v.pro"
	fi
done <<'LIBS'
androidx.window:window:1.4.0:aar 7062ee9debb7bf3e8e5e8abd0d213f04aeb7c1f90fe83cad2d23f51626ab6109
androidx.window:window-java:1.4.0:aar eb3cdbf6dcb9efe5b8809779a8ed7331ac8998cb377fa02b72ba0916586af8b7
androidx.window:window-core-android:1.4.0:aar c6818f612fa0adee25de8583db0def3f609c3a6339204cd538a037fe38439fd3
androidx.core:core:1.8.0:aar 48c64a15ec3eb11bfb33339e5ceb70ec7f821bd2dfa2eb8675ebd5353317e792
androidx.collection:collection-jvm:1.4.2:jar 984ce9bd780055eafb8a105aca3f514686bf7b1b6272ec7c645a98ce40fc7db4
androidx.lifecycle:lifecycle-runtime:2.3.1:aar dd294f4a689c71ff877fd41f3b67a3a62f7760d44ce420e6130f1fc3569d8f00
androidx.lifecycle:lifecycle-common:2.3.1:jar 15848fb56db32f4c7cdc72b324003183d52a4884d6bf09be708ac7f587d139b5
androidx.versionedparcelable:versionedparcelable:1.1.1:aar 57e8d93260d18d5b9007c9eed3c64ad159de90c8609ebfc74a347cbd514535a4
androidx.concurrent:concurrent-futures:1.0.0:jar 5595a40e278a7b39fa78a09490e3d7f3faa95c7b01447148bd38b5ade0605c35
androidx.arch.core:core-common:2.1.0:jar fe1237bf029d063e7f29fe39aeaf73ef74c8b0a3658486fc29d3c54326653889
androidx.arch.core:core-runtime:2.1.0:aar dd77615bd3dd275afb11b62df25bae46b10b4a117cd37943af45bdcbf8755852
org.jetbrains.kotlin:kotlin-stdlib:1.9.24:jar 858b902696da9cf585ab9d98ffc1c2712269828354dfe9107e3711b084a36468
org.jetbrains.kotlinx:kotlinx-coroutines-core-jvm:1.7.3:jar 1ab3acc38f3e7355c4f9d1ec62107a46fa73c899f3070d055e5d4373dfe67e12
org.jetbrains.kotlinx:kotlinx-coroutines-android:1.7.3:jar 59fffb26bee12c32dadcfa5d420c2a7db85d3253518128b170efda726613256d
LIBS
JARS=$(ls "$JLIBS"/*.jar | tr '\n' ' ')

rm -rf "$OUT/apk" "$OUT/classes" "$OUT/dex"
mkdir -p "$OUT/apk/lib" "$OUT/apk/assets/scripts" "$OUT/classes" "$OUT/dex"

for abi in $ABIS; do
	b=$OUT/native-$abi
	"$CMAKE_BIN/cmake" -S "$HERE" -B "$b" -G Ninja -DCMAKE_MAKE_PROGRAM="$NINJA" \
		-DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
		-DANDROID_ABI="$abi" -DANDROID_PLATFORM="android-$MIN_SDK" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
		-DBUST_RELEASE="$([ "$RELEASE" = 1 ] && echo ON || echo OFF)" -DBUST_LTO="$([ "${LTO:-0}" = 1 ] && echo ON || echo OFF)" \
		-DSDL3_SRC="$SDL" -DGLSLANG_DEPS="$DEPS" -DSDL_CCACHE=OFF >/dev/null
	"$CMAKE_BIN/cmake" --build "$b" -j"$(nproc)"
	mkdir -p "$OUT/apk/lib/$abi"
	cp "$b/libmain.so" "$OUT/apk/lib/$abi/"
	cp "$(find "$b/sdl3" -name 'libSDL3.so' | head -1)" "$OUT/apk/lib/$abi/"
	# the strip keeps the APK small; the unstripped copies stay in $b for ndk-stack
	"$NDK"/toolchains/llvm/prebuilt/*/bin/llvm-strip "$OUT/apk/lib/$abi/"*.so
done

# the committed scripts as assets; android.c copies them out on start
(cd "$ENGINE/scripts" && find . -type f | sed 's|^\./||' | sort) > "$OUT/apk/assets/scripts.list"
cp -r "$ENGINE/scripts/." "$OUT/apk/assets/scripts/"
# the open fonts and their OFL texts (.claude/docs/engine/FONTS.md "Licensing"), copied out on start as the scripts are (fonts.list)
sh "$ENGINE/tools/fetch_fonts.sh" "$ENGINE/build/fonts" || true
mkdir -p "$OUT/apk/assets/fonts"
cp "$ENGINE/build/fonts/"*.ttf "$ENGINE/build/fonts/"*-OFL.txt "$OUT/apk/assets/fonts/" 2>/dev/null || true
(cd "$OUT/apk/assets/fonts" && ls) > "$OUT/apk/assets/fonts.list"
# glslang's licence (BSD-3-Clause and others), which a build carrying it must ship: the Vulkan back end's shader compiler
GLSLANG_LICENSE=$DEPS/glslang-$(sed -n 's/^set(BUST_GLSLANG_VERSION \(.*\))$/\1/p' "$ENGINE/glslang.cmake")/LICENSE.txt
if [ -f "$GLSLANG_LICENSE" ]; then
	mkdir -p "$OUT/apk/assets/licenses"
	cp "$GLSLANG_LICENSE" "$OUT/apk/assets/licenses/glslang.txt"
fi

javac -nowarn -source 8 -target 8 -encoding UTF-8 -classpath "$PLATFORM/android.jar:$(echo $JARS | tr ' ' :)" -d "$OUT/classes" \
	$(find "$SDL/android-project/app/src/main/java" "$HERE/java" -name '*.java') 2>&1 | grep -v '^warning\|^Note:\|^[0-9]* warning' || true
# R8 (in the build tools' d8.jar) dexes the classes with the libraries, keeping of those only what the classes reach
# (ports/android/r8.pro); the Java resources it passes on (META-INF/services: kotlinx.coroutines finds its Android dispatcher
# through ServiceLoader) go into the package as Gradle puts them
rm -f "$OUT/classes.jar"
(cd "$OUT/classes" && zip -q -r "$OUT/classes.jar" .)
java -cp "$BT/lib/d8.jar" com.android.tools.r8.R8 $([ "$RELEASE" = 1 ] && echo --release || echo --debug) --min-api $MIN_SDK \
	--lib "$PLATFORM/android.jar" --output "$OUT/dex" --pg-conf "$HERE/r8.pro" \
	$(for p in "$JLIBS"/*.pro; do [ -s "$p" ] && echo --pg-conf "$p"; done) "$OUT/classes.jar" $JARS 2>&1 \
	| grep -v '^Info\|^Warning: Resource\|^Proguard configuration rule does not match\|^  \|^}\|^-keep\|^\s*$' || true
[ -f "$OUT/dex/classes.dex" ] || { echo "build.sh: R8 made no classes.dex" >&2; exit 1; }

"$BT/aapt2" compile --dir "$HERE/res" -o "$OUT/res.zip"
# the launcher icon and the splash's bitmap: the icons tree's (game art when made from the disc: never committed)
if [ "$ICONS" = "$OUT/icons" ] || [ ! -d "$ICONS/android/res" ]; then
	make -C "$ENGINE" -s pack
	"$ENGINE/build/bustpack" icons --out "$ICONS" >/dev/null
fi
"$BT/aapt2" compile --dir "$ICONS/android/res" -o "$OUT/icons.zip"
"$BT/aapt2" link -o "$OUT/unsigned.apk" -I "$PLATFORM/android.jar" --manifest "$HERE/AndroidManifest.xml" \
	--min-sdk-version $MIN_SDK --target-sdk-version 34 $([ "$RELEASE" = 1 ] || echo --debug-mode) -A "$OUT/apk/assets" "$OUT/res.zip" "$OUT/icons.zip" \
	${VERSION_CODE:+--version-code "$VERSION_CODE"} ${VERSION_NAME:+--version-name "$VERSION_NAME"} \
	$([ -n "${VERSION_CODE:-}${VERSION_NAME:-}" ] && echo --replace-version)
cp "$OUT/dex/"classes*.dex "$OUT/apk/"
mkdir -p "$OUT/apk/META-INF"
cp -r "$OUT/dex/META-INF/services" "$OUT/apk/META-INF/"
# native libraries stored uncompressed (extractNativeLibs=false), 16 KiB-aligned by zipalign -P 16
(cd "$OUT/apk" && zip -q -0 -r "$OUT/unsigned.apk" lib && zip -q -r "$OUT/unsigned.apk" classes*.dex META-INF/services)
"$BT/zipalign" -f -P 16 4 "$OUT/unsigned.apk" "$OUT/aligned.apk"
# -J: apksigner's conscrypt loads a native library, which JDK 24+ warns about unless native access is enabled
if [ "$RELEASE" = 1 ]; then
	# the passwords reach apksigner by the environment or a file, not by its arguments (which other users can read)
	if [ -n "${KEYSTORE_PASS_FILE:-}" ]; then KS="file:$KEYSTORE_PASS_FILE"; else export KEYSTORE_PASS; KS=env:KEYSTORE_PASS; fi
	# without a password of its own the key takes the store's (apksigner's default; the same file named twice would be read twice)
	if [ -n "${KEY_PASS_FILE:-}" ]; then KP="file:$KEY_PASS_FILE"; elif [ -n "${KEY_PASS:-}" ]; then export KEY_PASS; KP=env:KEY_PASS; else KP=; fi
	APK=$OUT/bust_a_groove-release.apk
	"$BT/apksigner" -J-enable-native-access=ALL-UNNAMED sign --ks "$KEYSTORE" --ks-pass "$KS" ${KP:+--key-pass "$KP"} \
		${KEY_ALIAS:+--ks-key-alias "$KEY_ALIAS"} --out "$APK" "$OUT/aligned.apk"
	"$BT/apksigner" -J-enable-native-access=ALL-UNNAMED verify "$APK"
else
	APK=$OUT/bust_a_groove.apk
	"$BT/apksigner" -J-enable-native-access=ALL-UNNAMED sign --ks "$KEYSTORE" --ks-pass pass:android --key-pass pass:android \
		--out "$APK" "$OUT/aligned.apk"
fi
rm -f "$OUT/unsigned.apk" "$OUT/aligned.apk"
echo "built $APK"
