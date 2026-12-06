#!/usr/bin/env bash
# Builds and installs SDL3 from its release tarball on Ubuntu (the archive has no libsdl3-dev before 25.04), with the X11,
# Wayland, ALSA and PulseAudio back ends. SDL3_VERSION picks the release.
set -eu
v=${SDL3_VERSION:-3.4.18}
tmp=${RUNNER_TEMP:-/tmp}
sudo apt-get update
sudo apt-get install -y libvulkan-dev cmake ninja-build pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev \
	libxss-dev libxtst-dev libxfixes-dev libxkbcommon-dev libwayland-dev wayland-protocols libegl-dev libgl-dev libgles-dev \
	libasound2-dev libpulse-dev libudev-dev libdbus-1-dev
curl -fsSL "https://github.com/libsdl-org/SDL/releases/download/release-$v/SDL3-$v.tar.gz" | tar xz -C "$tmp"
cmake -S "$tmp/SDL3-$v" -B "$tmp/sdl3-build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DSDL_TEST_LIBRARY=OFF
cmake --build "$tmp/sdl3-build"
sudo cmake --install "$tmp/sdl3-build"
sudo ldconfig
