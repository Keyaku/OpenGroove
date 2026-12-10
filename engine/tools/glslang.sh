#!/bin/sh
# glslang.sh DEPS [cmake arguments] — glslang (the Vulkan back end's shader compiler: src/gfx/shc.h) for the Makefile:
# its release's source fetched once into DEPS and checked by SHA-256 (the version and the hash are glslang.cmake's),
# built as static libraries with only the GLSL front end and the SPIR-V writer, and installed into DEPS/glslang
# (include/, lib/libglslang.a, lib/libglslang-default-resource-limits.a). Needs cmake, a C++17 compiler and Python 3.
# A tree already built for this version is left as it is. The compilers are cmake's: $CC and $CXX, or the arguments.
# Built for size, a function a section: the engine's link drops what its one entry point never reaches (glslang runs
# once for an effect on a machine: the builds are kept, src/gfx/vk_fx.h).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
deps=$1; shift
v=$(sed -n 's/^set(BUST_GLSLANG_VERSION \(.*\))$/\1/p' "$HERE/../glslang.cmake")
sum=$(sed -n 's/^set(BUST_GLSLANG_SHA256 \(.*\))$/\1/p' "$HERE/../glslang.cmake")
src=$deps/glslang-$v
prefix=$deps/glslang
stamp="$v size"
[ -f "$prefix/lib/libglslang.a" ] && [ "$(cat "$prefix/version" 2>/dev/null)" = "$stamp" ] && exit 0
sha() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -c1-64; else shasum -a 256 "$1" | cut -c1-64; fi; }
mkdir -p "$deps"
if [ ! -f "$src/CMakeLists.txt" ]; then
	tgz=$deps/glslang-$v.tar.gz
	if [ ! -f "$tgz" ]; then
		curl -fsSL -o "$tgz.part" "https://github.com/KhronosGroup/glslang/archive/refs/tags/$v.tar.gz"
		mv "$tgz.part" "$tgz"
	fi
	[ "$(sha "$tgz")" = "$sum" ] || { rm -f "$tgz"; echo "glslang.sh: glslang-$v.tar.gz is not the release expected (its SHA-256 differs)" >&2; exit 1; }
	tar -xzf "$tgz" -C "$deps"
fi
gen=
command -v ninja >/dev/null 2>&1 && gen="-G Ninja"
rm -rf "$deps/glslang-build" "$prefix"
# shellcheck disable=SC2086
cmake -S "$src" -B "$deps/glslang-build" $gen -DCMAKE_BUILD_TYPE=Release -DENABLE_OPT=OFF -DENABLE_HLSL=OFF \
	-DENABLE_GLSLANG_BINARIES=OFF -DGLSLANG_TESTS=OFF -DBUILD_SHARED_LIBS=OFF \
	-DCMAKE_CXX_FLAGS="${CXXFLAGS:-} -Os -ffunction-sections -fdata-sections" \
	-DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib "$@" >/dev/null
cmake --build "$deps/glslang-build" --parallel >/dev/null
cmake --install "$deps/glslang-build" >/dev/null
echo "$stamp" > "$prefix/version"
