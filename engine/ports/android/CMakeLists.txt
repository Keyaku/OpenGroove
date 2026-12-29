# The engine as libmain.so for the APK (build.sh drives this with the NDK's toolchain file).
#   -DSDL3_SRC=<SDL3 source tree>
#   -DBUST_VULKAN=OFF leaves the Vulkan back end out (the NDK carries its headers; glslang, its shader compiler, is
#   fetched into -DGLSLANG_DEPS and linked in: ../../glslang.cmake)
cmake_minimum_required(VERSION 3.10)
project(bust_android C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(ENGINE ${CMAKE_CURRENT_SOURCE_DIR}/../..)

set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
add_subdirectory(${SDL3_SRC} sdl3)

file(GLOB SRC ${ENGINE}/src/util/*.c ${ENGINE}/src/format/*.c ${ENGINE}/src/model/*.c ${ENGINE}/src/gfx/*.c
	${ENGINE}/src/game/*.c ${ENGINE}/src/app/*.c ${ENGINE}/src/pack/*.c ${ENGINE}/src/script/*.c ${ENGINE}/src/extract/*.c ${ENGINE}/src/emu/*.c ${ENGINE}/src/net/*.c ${ENGINE}/src/cheevos/*.c
	${ENGINE}/src/platform/*.c)
list(REMOVE_ITEM SRC ${ENGINE}/src/platform/debugd.c)

file(GLOB LUA_SRC ${ENGINE}/third_party/lua/*.c)
foreach(skip lua luac linit loslib liolib ldblib)
	list(REMOVE_ITEM LUA_SRC ${ENGINE}/third_party/lua/${skip}.c)
endforeach()
add_library(lua STATIC ${LUA_SRC})
target_include_directories(lua PUBLIC ${ENGINE}/third_party/lua)
target_compile_options(lua PRIVATE -w)
# Monocypher 4.0.2 (third_party/monocypher, BSD-2-Clause or CC0): netplay's encryption, as it ships
add_library(monocypher STATIC ${ENGINE}/third_party/monocypher/monocypher.c)
target_include_directories(monocypher PUBLIC ${ENGINE}/third_party/monocypher)
target_compile_options(monocypher PRIVATE -w)
# QR Code generator 1.8.0 (third_party/qrcodegen, MIT): a friend link drawn as a QR code, as it ships
add_library(qrcodegen STATIC ${ENGINE}/third_party/qrcodegen/qrcodegen.c)
target_include_directories(qrcodegen PUBLIC ${ENGINE}/third_party/qrcodegen)
target_compile_options(qrcodegen PRIVATE -w)
# miniupnpc 2.3.5 (third_party/miniupnpc, BSD-3-Clause): the router asked to forward the friends' port, as it ships
add_library(miniupnpc STATIC
	${ENGINE}/third_party/miniupnpc/addr_is_reserved.c
	${ENGINE}/third_party/miniupnpc/connecthostport.c
	${ENGINE}/third_party/miniupnpc/igd_desc_parse.c
	${ENGINE}/third_party/miniupnpc/minisoap.c
	${ENGINE}/third_party/miniupnpc/minissdpc.c
	${ENGINE}/third_party/miniupnpc/miniupnpc.c
	${ENGINE}/third_party/miniupnpc/miniwget.c
	${ENGINE}/third_party/miniupnpc/minixml.c
	${ENGINE}/third_party/miniupnpc/portlistingparse.c
	${ENGINE}/third_party/miniupnpc/receivedata.c
	${ENGINE}/third_party/miniupnpc/upnpcommands.c
	${ENGINE}/third_party/miniupnpc/upnpdev.c
	${ENGINE}/third_party/miniupnpc/upnperrors.c
	${ENGINE}/third_party/miniupnpc/upnpreplyparse.c)
target_include_directories(miniupnpc PUBLIC ${ENGINE}/third_party/miniupnpc)
target_compile_definitions(miniupnpc PUBLIC MINIUPNP_STATICLIB PRIVATE MINIUPNPC_SET_SOCKET_TIMEOUT MINIUPNPC_GET_SRC_ADDR
	$<IF:$<BOOL:${WIN32}>,_WIN32_WINNT=0x0601,_DEFAULT_SOURCE> $<$<BOOL:${APPLE}>:_DARWIN_C_SOURCE>)
target_compile_options(miniupnpc PRIVATE -w)

# RetroAchievements (src/cheevos): built in; -DBUST_RETROACHIEVEMENTS=OFF leaves it out (no client, no request, no row in
# EXTRA; rcheevos is not compiled)
option(BUST_RETROACHIEVEMENTS "RetroAchievements (rcheevos)" ON)
if(BUST_RETROACHIEVEMENTS)
	# rcheevos 12.5.0 (third_party/rcheevos, MIT): RetroAchievements' runtime, server API and client (src/cheevos/cheevos.h), as it ships
	file(GLOB RC_SRC ${ENGINE}/third_party/rcheevos/src/*.c ${ENGINE}/third_party/rcheevos/src/rapi/*.c ${ENGINE}/third_party/rcheevos/src/rcheevos/*.c
		${ENGINE}/third_party/rcheevos/src/rhash/*.c)
	add_library(rcheevos STATIC ${RC_SRC})
	target_include_directories(rcheevos PUBLIC ${ENGINE}/third_party/rcheevos/include ${ENGINE}/third_party/rcheevos/src)
	target_compile_definitions(rcheevos PRIVATE RC_DISABLE_LUA $<$<NOT:$<BOOL:${WIN32}>>:_DEFAULT_SOURCE> $<$<BOOL:${APPLE}>:_DARWIN_C_SOURCE>)
	target_compile_options(rcheevos PRIVATE -w)
endif()

include(${ENGINE}/version.cmake)
add_library(main SHARED ${SRC} ${BUST_VERSION_SRC})
target_include_directories(main PRIVATE ${ENGINE}/src ${CMAKE_CURRENT_SOURCE_DIR}/src)
# BUST_MACHINE_H: the machine's answers to the general code (src/util/machine.h)
target_compile_definitions(main PRIVATE BUST_GLES BUST_MACHINE_H="android_machine.h")
option(BUST_VULKAN "The Vulkan back end" ON)
if(BUST_VULKAN)
	target_compile_definitions(main PRIVATE BUST_VULKAN)
	include(${ENGINE}/glslang.cmake)
	target_link_libraries(main PRIVATE ${BUST_GLSLANG_LIBS})
	target_link_options(main PRIVATE -Wl,--gc-sections)
endif()
option(BUST_RELEASE "A release build: no debug tools, no log file" OFF)
if(BUST_RELEASE)
	target_compile_definitions(main PRIVATE BUST_RELEASE)
endif()
target_compile_options(main PRIVATE -Wall -Wno-unused-parameter)
option(BUST_LTO "The engine and Lua optimised as one program at the link" OFF)
if(BUST_LTO)
	set_property(TARGET main lua PROPERTY INTERPROCEDURAL_OPTIMIZATION ON)
endif()
target_link_libraries(main PRIVATE lua monocypher qrcodegen miniupnpc SDL3::SDL3 m log android EGL)
if(BUST_RETROACHIEVEMENTS)
	target_compile_definitions(main PRIVATE BUST_CHEEVOS)
	target_link_libraries(main PRIVATE rcheevos)
endif()
