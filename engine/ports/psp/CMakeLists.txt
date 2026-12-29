# The engine as a PSP program (build.sh drives this with the pspdev toolchain file): EBOOT.PBP.
# Left out: the Vulkan back end, RetroAchievements (its requests have no transport there), miniupnpc (the PSP's library
# lacks the interfaces' list and poll it needs: BUST_NO_UPNP) and the debug console's socket.
cmake_minimum_required(VERSION 3.10)
project(bust_psp C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
# -O3 where the toolchain's RelWithDebInfo gives -O2: a round's pass takes 6 % less of the processor
# (.claude/docs/engine/PSP.md "Measured")
string(REPLACE "-O2" "-O3" CMAKE_C_FLAGS_RELWITHDEBINFO "${CMAKE_C_FLAGS_RELWITHDEBINFO}")
set(ENGINE ${CMAKE_CURRENT_SOURCE_DIR}/../..)

file(GLOB SRC ${ENGINE}/src/util/*.c ${ENGINE}/src/format/*.c ${ENGINE}/src/model/*.c ${ENGINE}/src/gfx/*.c
	${ENGINE}/src/game/*.c ${ENGINE}/src/app/*.c ${ENGINE}/src/pack/*.c ${ENGINE}/src/script/*.c ${ENGINE}/src/extract/*.c ${ENGINE}/src/emu/*.c ${ENGINE}/src/net/*.c ${ENGINE}/src/cheevos/*.c
	${ENGINE}/src/platform/*.c)
list(REMOVE_ITEM SRC ${ENGINE}/src/platform/debugd.c)
# the machine's own: its start-up, its graphics chip's driver
file(GLOB PSP_SRC ${CMAKE_CURRENT_SOURCE_DIR}/src/*.c)

file(GLOB LUA_SRC ${ENGINE}/third_party/lua/*.c)
foreach(skip lua luac linit loslib liolib ldblib)
	list(REMOVE_ITEM LUA_SRC ${ENGINE}/third_party/lua/${skip}.c)
endforeach()
add_library(lua STATIC ${LUA_SRC})
target_include_directories(lua PUBLIC ${ENGINE}/third_party/lua)
# Lua stays at -O2 and out of the link-time optimisation below: psp-gcc 15.2 stops on lstate.c at -O3 there (an internal
# error); in it, the pass took 0.4 % less
target_compile_options(lua PRIVATE -w -O2)
# Monocypher 4.0.2 (third_party/monocypher, BSD-2-Clause or CC0): netplay's encryption, as it ships
add_library(monocypher STATIC ${ENGINE}/third_party/monocypher/monocypher.c)
target_include_directories(monocypher PUBLIC ${ENGINE}/third_party/monocypher)
target_compile_options(monocypher PRIVATE -w)
# QR Code generator 1.8.0 (third_party/qrcodegen, MIT): a friend link drawn as a QR code, as it ships
add_library(qrcodegen STATIC ${ENGINE}/third_party/qrcodegen/qrcodegen.c)
target_include_directories(qrcodegen PUBLIC ${ENGINE}/third_party/qrcodegen)
target_compile_options(qrcodegen PRIVATE -w)
include(${ENGINE}/version.cmake)
add_executable(bust_a_groove ${SRC} ${PSP_SRC} ${BUST_VERSION_SRC})
target_include_directories(bust_a_groove PRIVATE ${ENGINE}/src ${CMAKE_CURRENT_SOURCE_DIR}/src)
# BUST_MACHINE_H: the machine's answers to the general code (src/util/machine.h)
target_compile_definitions(bust_a_groove PRIVATE _POSIX_C_SOURCE=200809L BUST_MACHINE_H="psp_machine.h")
option(BUST_RELEASE "A release build: no debug tools, the log in a file" OFF)
if(BUST_RELEASE)
	target_compile_definitions(bust_a_groove PRIVATE BUST_RELEASE)
endif()
target_compile_options(bust_a_groove PRIVATE -Wall -Wno-unused-parameter)
# No errno from the maths functions (nothing reads it): a square root is then the processor's instruction, not the
# library's loop.
target_compile_options(bust_a_groove PRIVATE -fno-math-errno)
# The 32-bit integers are int, as on every other platform: this toolchain's are long, as wide but another type to the
# printf formats (%u, %d). Its headers take uint32_t and int32_t from these two macros.
target_compile_options(bust_a_groove PRIVATE -U__INT32_TYPE__ -D__INT32_TYPE__=int -U__UINT32_TYPE__ "-D__UINT32_TYPE__=unsigned int")
find_package(SDL3 REQUIRED CONFIG)
# atomic: the 64-bit atomics of src/util/pool.c, which a 32-bit MIPS has no instructions for
target_link_libraries(bust_a_groove PRIVATE lua monocypher qrcodegen SDL3::SDL3 atomic pthread m)
# The compiler's own library asks for the threads' (its thread-local storage: util/pool.c's and scene.c's; at -O3 the
# mutex around it too), which a link-time optimised link only finds out after the threads' library was read: they are
# asked for from the start.
target_link_options(bust_a_groove PRIVATE -Wl,-u,pthread_once -Wl,-u,pthread_key_create -Wl,-u,pthread_getspecific -Wl,-u,pthread_setspecific -Wl,-u,pthread_mutex_init -Wl,-u,pthread_mutex_lock -Wl,-u,pthread_mutex_unlock -Wl,-u,pthread_mutex_destroy)

# The whole program is optimised at the link where the toolchain can: a 333 MHz processor pays for every call between two
# files (a face of the frame goes through five of them).
include(CheckIPOSupported)
check_ipo_supported(RESULT BUST_IPO OUTPUT BUST_IPO_WHY LANGUAGES C)
if(BUST_IPO)
	set_property(TARGET bust_a_groove PROPERTY INTERPROCEDURAL_OPTIMIZATION ON)
else()
	message(STATUS "no link-time optimisation: ${BUST_IPO_WHY}")
endif()

# The doubles: this processor's floating-point unit is single precision alone, and the compiler's library works each
# double operation out through a general form; platform/softdouble.c has them under the library's names, which the link
# takes first. Never optimised at the link: the names are the compiler's own calls, made after that pass.
set_source_files_properties(${ENGINE}/src/platform/softdouble.c PROPERTIES COMPILE_DEFINITIONS BUST_SOFT_DOUBLE COMPILE_OPTIONS "-fno-lto")

# MEMSIZE 1: all the memory of a PSP-2000 and later; without it a program has the first model's 24 MB, too little for the
# content scripts
create_pbp_file(TARGET bust_a_groove TITLE "OpenGroove" VERSION 01.00 MEMSIZE 1)
