# Makefile — the Bust a Groove engine.
#
#   make            build build/bust_a_groove and its tools (needs SDL3: the window, the sound, the input, the clock and
#                   the threads; `SDL=1` is accepted and ignored), on every processor unless -j says otherwise
#   make all        the tests' binaries too
#   make DEBUGD=1   the debuggable build (src/platform/debugd.h)
#   make RELEASE=1  a release build (the debug tools off by default)
#   make test       build and run the self-tests (one alone: make build/test_test_NAME)
#   make test DISC=/path/to/disc/tree
#   make clean
#
# DISC points at the extracted disc tree (the directory holding BIN1, DFS1,
# PLAYER1E, PLAYER2, STAGEE, XA, STR). It is only needed by the tests that
# validate the loaders against the real data.

CC      ?= cc
DISC    ?= $(BUST_DISC)
# A job a processor when the command line gives no -j: the objects compile side by side and the tools link beside the game
ifeq (,$(filter -j% --jobserver%,$(MAKEFLAGS)))
MAKEFLAGS += -j$(shell getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
endif
# ccache, where it is installed, in front of the compiler: a file whose text and flags it has compiled before (another
# branch checked out and back, a `make clean`, a flag set returned to) is not compiled again. `make CCACHE=` goes without.
CCACHE  ?= $(shell command -v ccache 2>/dev/null)
CFLAGS  ?= -std=c11 -D_POSIX_C_SOURCE=200809L -O2 -g -Wall -Wextra -Wno-unused-parameter
LDFLAGS ?=
LDLIBS  ?= -lm
# the software renderer's threads (src/util/pool.c)
LDLIBS += -pthread
# the compiler's target, so that a cross-compiler (mingw-w64, zig cc -target ...-macos) builds for its own system
TARGET  := $(shell $(CC) -dumpmachine)
IS_MACOS := $(findstring apple,$(TARGET))$(findstring macos,$(TARGET))$(findstring darwin,$(TARGET))
IS_WINDOWS := $(findstring mingw,$(TARGET))$(findstring windows,$(TARGET))$(filter Windows_NT,$(OS))
# macOS hides its BSD types (u_int, used by <sys/sysctl.h>) and INADDR_LOOPBACK under strict POSIX
ifneq ($(IS_MACOS),)
CFLAGS += -D_DARWIN_C_SOURCE
endif

CFLAGS += $(shell pkg-config --cflags sdl3)
LDLIBS += $(shell pkg-config --libs sdl3)
# the debug console's control socket (src/platform/debugd.h, opened by --console) on the POSIX desktops
ifeq ($(IS_WINDOWS),)
CFLAGS += -DBUST_CONSOLE_SOCKET
LDLIBS += -pthread
else
# Winsock (src/net/sock.h: the netplay links, the Bluetooth sockets); bcrypt (src/net/crypto.c: the system's randomness);
# bthprops (src/net/bt_windows.c: the radio made discoverable while hosting); iphlpapi (miniupnpc: the interfaces' addresses);
# winhttp (src/cheevos/cheevos_http.c: RetroAchievements' requests)
LDLIBS += -lws2_32 -lbcrypt -lbthprops -liphlpapi -lwinhttp
# MinGW's threads runtime linked in: the release zip ships SDL3.dll alone, and without libwinpthread-1.dll beside it the
# program does not start
LDLIBS += -static-libgcc -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic
endif
# lld, where it is installed, links a development build on Linux: a fifth of the default linker's time on the game and on
# each of the tests' binaries. A release build keeps the compiler's own linker; `make LLD=` does too.
LLD ?= $(shell command -v ld.lld 2>/dev/null)
ifneq ($(LLD),)
ifeq ($(IS_MACOS)$(IS_WINDOWS)$(filter 1,$(RELEASE)),)
ifneq ($(findstring linux,$(TARGET)),)
LDFLAGS += -fuse-ld=lld
endif
endif
endif
# RELEASE=1: a release build: no debug tools (neither EXTRA > DEBUG nor --debug turns them on), the error line off until switched on
# (src/app/settings.h bust_debug_tools_on)
RELEASE ?= 0
ifeq ($(RELEASE),1)
CFLAGS += -DBUST_RELEASE
endif
# The Vulkan back end is built in (src/gfx/gfx_vk.h; needs the Vulkan headers, nothing to link: the functions come through
# SDL or libvulkan at run time); VULKAN=0 leaves it out
VULKAN  ?= 1
ifeq ($(VULKAN),1)
CFLAGS += -DBUST_VULKAN
# glslang, the back end's shader compiler (src/gfx/shc.h; C++, linked statically): tools/glslang.sh fetches its
# release and builds it into build/deps/glslang once (cmake, a C++ compiler, Python 3); GLSLANG=<prefix> names one
# built elsewhere (a cross build: its include/ and lib/), CXXLIB the C++ runtime it needs at the link
GLSLANG ?= build/deps/glslang
GLSLANG_LIBS := $(GLSLANG)/lib/libglslang.a $(GLSLANG)/lib/libglslang-default-resource-limits.a
# glslang is built a function a section (tools/glslang.sh): the link keeps only what the engine reaches
ifneq ($(IS_MACOS),)
CXXLIB ?= -lc++
LDFLAGS += -Wl,-dead_strip
else ifneq ($(IS_WINDOWS),)
CXXLIB ?= -Wl,-Bstatic -lstdc++ -Wl,-Bdynamic
LDFLAGS += -Wl,--gc-sections
else
CXXLIB ?= -lstdc++
LDFLAGS += -Wl,--gc-sections
endif
CFLAGS += -I$(GLSLANG)/include
LDLIBS := $(GLSLANG_LIBS) $(CXXLIB) $(LDLIBS)
endif
# DEBUGD=1 (tools/dev/build-frozen.sh): the debuggable build, src/platform/debugd.h (gdb attaches, a stall
# watchdog, a control socket); frame pointers and exported symbols for its backtraces
DEBUGD  ?= 0
ifeq ($(DEBUGD),1)
CFLAGS += -DBUST_DEBUGD -fno-omit-frame-pointer
LDFLAGS += -rdynamic
LDLIBS += -pthread
endif

SRC := $(wildcard src/util/*.c) $(wildcard src/format/*.c) $(wildcard src/model/*.c) \
       $(wildcard src/gfx/*.c) $(wildcard src/game/*.c) $(wildcard src/app/*.c) \
       $(wildcard src/pack/*.c) $(wildcard src/script/*.c) $(wildcard src/extract/*.c) $(wildcard src/emu/*.c) \
       $(wildcard src/net/*.c) $(wildcard src/cheevos/*.c)
SRC += $(wildcard src/platform/*.c)

# Lua 5.4 (third_party/lua, MIT), built as it ships with its own warning level; left out: the standalone interpreter and
# compiler and the libraries the runtime never opens (linit, os, io, debug).
LUA_SKIP := lua luac linit loslib liolib ldblib
LUA_SRC := $(filter-out $(patsubst %,third_party/lua/%.c,$(LUA_SKIP)),$(wildcard third_party/lua/*.c))
LUA_OBJ := $(patsubst third_party/lua/%.c,build/third_party/lua/%.o,$(LUA_SRC))
LUA_CFLAGS := -std=c11 -O2 -g -w
CFLAGS += -Ithird_party/lua
# the committed scripts' place in the source tree: the fallback when none sit beside the executable
CFLAGS += -DBUST_ENGINE_SCRIPTS_SOURCE='"$(CURDIR)/scripts"'

# Monocypher 4.0.2 (third_party/monocypher, BSD-2-Clause or CC0): netplay's encryption (src/net/crypto.h), as it ships.
MONO_OBJ := build/third_party/monocypher/monocypher.o
CFLAGS += -Ithird_party/monocypher

# QR Code generator 1.8.0 (third_party/qrcodegen, MIT): a friend link drawn as a QR code (app/netplay.c), as it ships.
QR_OBJ := build/third_party/qrcodegen/qrcodegen.o
CFLAGS += -Ithird_party/qrcodegen

# miniupnpc 2.3.5 (third_party/miniupnpc, BSD-3-Clause): the router asked to forward the friends' port (src/net/portmap.h), as it ships.
UPNP_SRC := $(addprefix third_party/miniupnpc/,addr_is_reserved.c connecthostport.c igd_desc_parse.c minisoap.c minissdpc.c miniupnpc.c miniwget.c minixml.c portlistingparse.c receivedata.c upnpcommands.c upnpdev.c upnperrors.c upnpreplyparse.c)
UPNP_OBJ := $(patsubst third_party/%.c,build/third_party/%.o,$(UPNP_SRC))
UPNP_CFLAGS := -DMINIUPNP_STATICLIB -DMINIUPNPC_SET_SOCKET_TIMEOUT -DMINIUPNPC_GET_SRC_ADDR $(if $(IS_WINDOWS),-D_WIN32_WINNT=0x0601,-D_DEFAULT_SOURCE -D_BSD_SOURCE)
CFLAGS += -Ithird_party/miniupnpc -DMINIUPNP_STATICLIB

# RetroAchievements (src/cheevos, .claude/docs/engine/RETROACHIEVEMENTS.md): built in; RETROACHIEVEMENTS=0 leaves it out (no
# client, no request, no row in EXTRA; rcheevos is not compiled)
RETROACHIEVEMENTS ?= 1
ifeq ($(RETROACHIEVEMENTS),1)
# rcheevos 12.5.0 (third_party/rcheevos, MIT): RetroAchievements' runtime, server API and client (src/cheevos/cheevos.h), as it ships.
RC_SRC := $(wildcard third_party/rcheevos/src/*.c third_party/rcheevos/src/rapi/*.c third_party/rcheevos/src/rcheevos/*.c third_party/rcheevos/src/rhash/*.c)
RC_OBJ := $(patsubst third_party/%.c,build/third_party/%.o,$(RC_SRC))
RC_CFLAGS := -Ithird_party/rcheevos/include -Ithird_party/rcheevos/src -DRC_DISABLE_LUA $(if $(IS_WINDOWS),,-D_DEFAULT_SOURCE)
CFLAGS += -Ithird_party/rcheevos/include -Ithird_party/rcheevos/src
CFLAGS += -DBUST_CHEEVOS
endif

# netplay's Bluetooth on macOS (src/net/bt_apple.m: CoreBluetooth); APPLE_BT=0 leaves it out (a cross build without Apple's SDK)
APPLE_BT ?= 1
ifneq ($(IS_MACOS),)
ifeq ($(APPLE_BT),1)
APPLE_OBJ := build/net/bt_apple.o
CFLAGS += -DBUST_APPLE_BT
LDLIBS += -framework Foundation -framework CoreBluetooth
endif
endif

OBJ := $(patsubst src/%.c,build/%.o,$(SRC)) $(LUA_OBJ) $(MONO_OBJ) $(QR_OBJ) $(UPNP_OBJ) $(RC_OBJ) $(APPLE_OBJ)
DEP := $(OBJ:.o=.d)

TESTS := $(patsubst tests/%.c,build/test_%,$(wildcard tests/*.c))
TEST_OBJ := $(patsubst tests/%.c,build/%.t.o,$(wildcard tests/*.c))
# The test objects' own dependencies must be tracked too, or a change to a
# test's header never rebuilds it. The test objects are also kept (not
# treated as intermediates), so make does not delete them and the
# dependency survives.
TEST_DEP := $(TEST_OBJ:.o=.d)
.SECONDARY: $(TEST_OBJ)

# The build flags are part of the object's identity: switching SDL on or off
# must rebuild, or the objects disagree about the struct layouts. build/.flags
# holds the flag set and is rewritten only when it changes; every object
# depends on it, so a change rebuilds them.
FLAG_SET := $(CC) $(CFLAGS) $(LDFLAGS) $(LDLIBS)
.PHONY: all game tests pack test test-nodata clean distclean flags FORCE fonts setup

# `make`: the game and its tools. The tests' binaries (234 of them, each the whole engine linked again) are built by
# `make test`, `make tests` or `make all`, or one by name (`make build/test_test_NAME`): a binary run by hand after a
# change to the engine is stale until then.
.DEFAULT_GOAL := game
game: build/bust_a_groove build/bustpack build/labeldump build/fontdump build/upscaledump $(if $(IS_WINDOWS),,build/opengroove-lobby) help-check fonts compile-commands
tests: $(TESTS)
all: game tests

# The open fonts (tools/fetch_fonts.sh: pinned, hash-checked, never in git; offline the build goes on without them).
.PHONY: fonts
fonts:
	@sh tools/fetch_fonts.sh build/fonts

# The menus' help texts against the help box (tools/check_help): an overflow is a warning, not an error. Run again when
# the checker, the help data or a language's texts change.
.PHONY: help-check
help-check: build/.help-check
build/.help-check: build/check_help scripts/data/menus/help.bdat $(wildcard scripts/lang/[a-z]_text.txt) | fonts
	@BUST_FONTS=build/fonts build/check_help scripts/data/menus/help.bdat $(wildcard scripts/lang/[a-z]_text.txt)
	@touch $@

build/check_help: build/tools/check_help.o $(filter-out build/app/main.o,$(OBJ))
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

build/tools/check_help.o: tools/check_help/main.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(CFLAGS) -MMD -MP -c $< -o $@

# The compilation database (build/compile_commands.json, for clangd and other tools): every source with the compiler and
# flags this build gives it. Made again with every build of the program; rewritten only when it changes.
TOOL_SRC := tools/check_help/main.c tools/spirv/main.c tools/fontdump/main.c tools/labeldump/main.c tools/upscaledump/main.c tools/bustpack/main.c tools/bustpack/bundle.c tools/lobby/main.c
compile-commands: build/.flags
	@CC='$(CC)' CFLAGS='$(subst ','\'',$(CFLAGS))' LUA_CFLAGS='$(LUA_CFLAGS)' TEST_CFLAGS='$(TEST_CFLAGS)' sh tools/compile_commands.sh build/compile_commands.json \
		CFLAGS $(SRC) $(TOOL_SRC) -- LUA_CFLAGS $(LUA_SRC) -- TEST_CFLAGS $(wildcard tests/*.c)
.PHONY: compile-commands

flags: build/.flags

build/.flags: FORCE
	@mkdir -p build
	@if [ "$$(cat $@ 2>/dev/null)" != "$(FLAG_SET)" ]; then \
		[ -f $@ ] && echo "the build flags changed; rebuilding"; \
		echo "$(FLAG_SET)" > $@; \
	fi

# The asset packer: `make pack` builds build/bustpack, which converts a disc tree to a
# pack (.claude/docs/engine/DISTRIBUTION.md). It links the legacy readers; the game does not.
pack: build/bustpack

# A Windows build carries the icon and version information (packaging/windows/opengroove.rc, the compiler's windres)
ifneq ($(IS_WINDOWS),)
# the cross-compiler's own windres (x86_64-w64-mingw32-gcc -> x86_64-w64-mingw32-windres), else windres on the PATH (MSYS2's
# CC is plain cc)
WINDRES ?= $(if $(filter %gcc,$(firstword $(CC))),$(patsubst %gcc,%windres,$(firstword $(CC))),windres)
RES_OBJ := build/opengroove_res.o
build/opengroove_res.o: ../packaging/windows/opengroove.rc ../packaging/windows/OpenGroove.ico
	@mkdir -p $(dir $@)
	$(WINDRES) -I../packaging/windows $< -O coff -o $@
endif

# The version the program prints (--version, the log's first line): BUST_VERSION, else a VERSION file beside this Makefile
# (the release jobs write the tag there), else `git describe`. build/version.c is rewritten only when it changes, so a new
# commit relinks the program and rebuilds nothing else.
BUST_VERSION ?= $(or $(shell cat VERSION 2>/dev/null),$(shell git describe --tags --always --dirty 2>/dev/null),unknown)
build/version.c: FORCE
	@mkdir -p build
	@v='const char bust_version[] = "$(BUST_VERSION)";'; [ "$$(cat $@ 2>/dev/null)" = "$$v" ] || echo "$$v" > $@

build/version.o: build/version.c
	$(CC) -c $< -o $@

build/bust_a_groove: $(OBJ) build/version.o $(RES_OBJ) | compile-commands
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

build/bustpack: build/tools/bustpack.o build/tools/bustpack_bundle.o $(filter-out build/app/main.o,$(OBJ))
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

# the netplay rendezvous server (tools/lobby, .claude/docs/engine/NETPLAY.md "The internet"): the lobby and the sockets only
build/opengroove-lobby: build/tools/lobby.o build/net/lobby.o build/net/rendezvous.o build/net/sock.o build/net/discover.o \
		build/net/udp_link.o build/net/group.o build/net/link.o build/util/bust_a_groove.o build/util/slow_io.o
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

build/tools/lobby.o: tools/lobby/main.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(CFLAGS) -MMD -MP -c $< -o $@

build/tools/bustpack_bundle.o: tools/bustpack/bundle.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(CFLAGS) -MMD -MP -c $< -o $@

# The installer at the head of a prepared package (tools/setup, `bustpack bundle`): `make setup` builds it for this
# system and, with a MinGW-w64 cross compiler, for Windows. Plain C with no library beyond the system's.
SETUP_CFLAGS := -std=c11 -O2 -Wall -Wextra -Wno-format-truncation
MINGW_CC ?= x86_64-w64-mingw32-gcc
setup: build/setup/opengroove-setup
	@if command -v $(MINGW_CC) > /dev/null 2>&1; then $(MAKE) --no-print-directory build/setup/opengroove-setup.exe; \
	else echo "setup: no $(MINGW_CC): the Windows installer is not built"; fi

build/setup/opengroove-setup: tools/setup/main.c
	@mkdir -p $(dir $@)
	$(CC) $(SETUP_CFLAGS) -D_DEFAULT_SOURCE -s -o $@ $<

build/setup/opengroove-setup.exe: tools/setup/main.c
	@mkdir -p $(dir $@)
	$(MINGW_CC) $(SETUP_CFLAGS) -mwindows -s -o $@ $< -lole32 -luuid -lshell32

# The label sheets as PNGs for tools/text/labels_ocr.py (.claude/docs/engine/LANGUAGES.md): `make build/labeldump`.
build/labeldump: build/tools/labeldump.o $(filter-out build/app/main.o,$(OBJ))
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

# A line of text through the engine's font reader into a PNG (.claude/docs/engine/FONTS.md "The reader"): `make build/fontdump`.
build/fontdump: build/tools/fontdump.o $(filter-out build/app/main.o,$(OBJ))
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

# A dumped texture through TEXTURE UPSCALING's scaler (.claude/docs/engine/SETTINGS.md "Texture upscaling"): `make build/upscaledump`.
build/upscaledump: build/tools/upscaledump.o $(filter-out build/app/main.o,$(OBJ))
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

build/tools/upscaledump.o: tools/upscaledump/main.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(CFLAGS) -MMD -MP -c $< -o $@

# The Vulkan back end's own shaders to SPIR-V with the engine's compiler (glslang), for tools/vk_spirv.sh: `make build/spirv`.
build/spirv: build/tools/spirv.o $(filter-out build/app/main.o,$(OBJ))
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

build/tools/spirv.o: tools/spirv/main.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(CFLAGS) -MMD -MP -c $< -o $@

build/tools/fontdump.o: tools/fontdump/main.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(CFLAGS) -MMD -MP -c $< -o $@

build/tools/labeldump.o: tools/labeldump/main.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(CFLAGS) -MMD -MP -c $< -o $@

build/tools/bustpack.o: tools/bustpack/main.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(CFLAGS) -MMD -MP -c $< -o $@

# glslang's headers and libraries before anything of the engine's compiles
build/deps/glslang/lib/libglslang.a: tools/glslang.sh glslang.cmake
	@echo "glslang: fetching and building it once (tools/glslang.sh)"
	@CC="$(CC)" sh tools/glslang.sh build/deps
ifeq ($(VULKAN),1)
build/.flags: | $(GLSLANG)/lib/libglslang.a
endif

build/%.o: src/%.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(CFLAGS) -MMD -MP -c $< -o $@

build/%.o: src/%.m build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(CFLAGS) -fobjc-arc -MMD -MP -c $< -o $@

build/third_party/lua/%.o: third_party/lua/%.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(LUA_CFLAGS) -c $< -o $@

build/third_party/monocypher/%.o: third_party/monocypher/%.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(LUA_CFLAGS) -c $< -o $@

build/third_party/qrcodegen/%.o: third_party/qrcodegen/%.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(LUA_CFLAGS) -c $< -o $@

build/third_party/miniupnpc/%.o: third_party/miniupnpc/%.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(LUA_CFLAGS) $(UPNP_CFLAGS) -w -c $< -o $@

build/third_party/rcheevos/%.o: third_party/rcheevos/%.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(LUA_CFLAGS) $(RC_CFLAGS) -c $< -o $@

# the POSIX calls the tests use that Windows lacks
TEST_CFLAGS := $(if $(IS_WINDOWS),-include tests/win_posix.h)
build/%.t.o: tests/%.c build/.flags
	@mkdir -p $(dir $@)
	$(CCACHE) $(CC) $(CFLAGS) $(TEST_CFLAGS) -MMD -MP -c $< -o $@

# The test binaries supply their own main(), so app/main.o is left out.
build/test_%: build/%.t.o $(filter-out build/app/main.o,$(OBJ))
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

# `make -j test`: the tests side by side, a job each (tests/run_test.sh: each in its own scratch directories, its log and
# its time in build/test-run/NAME), then the summary (tests/report.sh: the failures with their logs' ends, the slowest).
# TEST_ENV is given to every test: the OpenGL tests on the discrete GPU where a machine has two (DRI_PRIME=1 for a window;
# the off-screen contexts take it through the platform's own pick, platform/sdl.c bust_platform_gl_gpu_pick). The game's binary too: the tests do not link main.c, and a build break there must fail the
# suite.
TEST_ENV ?= DRI_PRIME=1
# the attack replays' captures, a job each (ATTACK_ONLY): together they were a single run of nearly two minutes
ATTACK_CAPTURES := FRIE HEAT STRI HAM KERY PINK KITY HIRO GAS KAPO ROBO SYOW PET SHOP
# the longest first, so that a run's end is not waiting on one started last (tests/report.sh lists the slowest)
TEST_SLOW := settings_sweep shader_benchmark cheevos_game game_data $(addprefix attack_replay_,$(ATTACK_CAPTURES)) beat_music round_reset stretch mdcodec disc_setup syow_replay robo_replay
TEST_NAMES := $(TEST_SLOW) $(filter-out attack_replay $(TEST_SLOW),$(patsubst build/test_test_%,%,$(TESTS)))

# The settings in combination (tests/settings_matrix.py): an all-pairs set of the SYSTEM rows and the shaders, and every
# graphics type x renderer x scene shader, each a round in the running game; before a merge or a release (minutes).
test-matrix: build/bust_a_groove
	python3 tests/settings_matrix.py $(DISC) $(MATRIX_ARGS)

test-run/%: build/test_test_% build/bust_a_groove
	@sh tests/run_test.sh $* $< "$(DISC)" $(TEST_ENV)
test-run/attack_replay_%: build/test_test_attack_replay
	@sh tests/run_test.sh attack_replay_$* $< "$(DISC)" $(TEST_ENV) ATTACK_ONLY=$*
test-run/gfx_gl_es1: build/test_test_gfx_gl
	@sh tests/run_test.sh gfx_gl_es1 $< "$(DISC)" $(TEST_ENV) BUST_GLES=1
test-run/gfx_gl_es2: build/test_test_gfx_gl
	@sh tests/run_test.sh gfx_gl_es2 $< "$(DISC)" $(TEST_ENV) BUST_GLES=2
# the same checks through the lite pipeline (gfx_gl.c: an ES 2.0 context's without highp fragment floats)
test-run/gfx_gl_lite: build/test_test_gfx_gl
	@sh tests/run_test.sh gfx_gl_lite $< "$(DISC)" $(TEST_ENV) BUST_GLES=2 BUST_GL_LITE=1
# the Vulkan back end on its own shaders as the engine's compiler builds them (BUST_VK_SHC=1, src/gfx/shc.h), not the
# SPIR-V the build carries: the same pictures, so the compiler is checked against the one the build used
test-run/gfx_vk_shc: build/test_test_gfx_vk
	@sh tests/run_test.sh gfx_vk_shc $< "$(DISC)" $(TEST_ENV) BUST_VK_SHC=1
test-run/gpu_mesh_shc: build/test_test_gpu_mesh
	@sh tests/run_test.sh gpu_mesh_shc $< "$(DISC)" $(TEST_ENV) BUST_VK_SHC=1
TEST_VARIANTS := gfx_gl_es1 gfx_gl_es2 gfx_gl_lite gfx_vk_shc gpu_mesh_shc

test: $(addprefix test-run/,$(TEST_NAMES) $(TEST_VARIANTS))
	@sh tests/report.sh $(TEST_NAMES) $(TEST_VARIANTS)

# The tests that need the disc tree, its extracted content or the battle RAM (CI has none): `make test-nodata` runs all
# the others, each of which must pass on a machine with no game data at all.
DATA_TESTS := art_font beat light_sets stage_depth stage_layers char_materials beat_music camera_rounds chart completion content custom_dancer dancer_pos data_check mesh_threads gpu_mesh gl_lite extract_dancer \
	extract_floor frontend frontend_draw icons kapo_replay light_anim light_replay loading_page mesh mod_files mods music \
	sound_page mod_page list_fit early_cues panorama pose pose_blend progression ref_sfx roster round_release round_reset script_camera \
	shadow_nodes sound_cues stage stage_fx char_packets char_pool chart_oracle kery_swap $(addprefix attack_replay_,$(ATTACK_CAPTURES))
NODATA_NAMES := $(filter-out $(DATA_TESTS),$(TEST_NAMES))

test-nodata: DISC :=
test-nodata: $(addprefix test-run/,$(NODATA_NAMES))
	@sh tests/report.sh $(NODATA_NAMES)

# build/deps (glslang, fetched and built once) outlives a clean; distclean takes it too
clean:
	@if [ -d build ]; then find build -mindepth 1 -maxdepth 1 ! -name deps -exec rm -rf {} +; fi
distclean:
	rm -rf build

-include $(DEP) $(TEST_DEP) $(wildcard build/tools/*.d)
